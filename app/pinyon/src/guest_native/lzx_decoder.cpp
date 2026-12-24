// Native replacement of the title's LZX block decoder (#431).
//
// sub_830F2210 (v4 sub_831B4090) decodes LZX symbols into the window until
// `count` bytes are written: a 10-bit main-tree table with an overflow tree,
// literals, matches with a length tree, position slots with verbatim and
// aligned-offset extra bits, the three repeated offsets, and window copies
// in 16-byte chunks. It runs on the streaming worker threads and took a fifth
// of one in races on desktop and the Odin: the recompiled loop keeps every
// register in the context. This port keeps the decoder state in locals and
// writes guest memory exactly as the original does, including the chunked
// copy's 16-byte loads and stores and the masked final store.
//
// Decoder state (r3), as the function uses it:
//   +0 window, +8 window mask, +12/+16/+20 repeated offsets R0-R2,
//   +24 main-tree table (1,024 16-bit entries for the top 10 bits),
//   +2072 length-tree table (256 entries), +2584 main-tree code lengths,
//   +3256 length-tree code lengths, +3508 aligned-offset table (128 bytes),
//   +3636 aligned-offset code lengths, +3644 / +9020 main / length overflow
//   trees, +11012 input pointer, +11016 input end, +11952 bit buffer,
//   +11956 bits left (signed byte), +11960 window position on return,
//   +12004 extra bits per position slot, +12056 position slot bases.
// Arguments: r4 window position, r5 bytes to decode. Returns r3 = bytes
// decoded past the request, or -1 when the input ran out (state not saved).

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/system/xmemory.h>

#include "fh1_guest_address.h"
#include "guest_native/guest_native.h"

REXCVAR_DEFINE_BOOL(pinyon_shift_native_lzx_decoder, true, "Pinyon Shift",
                    "Run the title's LZX block decoder (streaming workers) as native code "
                    "(#431)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace pinyon_shift::guest_native {
namespace {

// The final copy's byte-select constant.
constexpr uint32_t kCopyMask = pinyon_shift::fh1::kTitleUpdateV4 ? 0x822E8480u : 0x822D5360u;

// Guest memory. Flat: every address this call touches has the same physical
// view offset, already folded into `base`.
template <bool Flat>
struct Memory {
  uint8_t* base;
  static bool SameView(uint32_t a, uint32_t b) {
    return rex::memory::detail::PhysicalHostOffset(a) ==
           rex::memory::detail::PhysicalHostOffset(b);
  }
  uint8_t* host(uint32_t address) const {
    if constexpr (Flat) return base + address;
    return base + address + rex::memory::detail::PhysicalHostOffset(address);
  }
  uint32_t u8(uint32_t address) const { return *host(address); }
  int32_t s16(uint32_t address) const {
    uint16_t value;
    std::memcpy(&value, host(address), 2);
    return static_cast<int16_t>(std::byteswap(value));
  }
  uint32_t u32(uint32_t address) const {
    uint32_t value;
    std::memcpy(&value, host(address), 4);
    return std::byteswap(value);
  }
  void store8(uint32_t address, uint32_t value) const {
    *host(address) = static_cast<uint8_t>(value);
  }
  void store32(uint32_t address, uint32_t value) const {
    const uint32_t swapped = std::byteswap(value);
    std::memcpy(host(address), &swapped, 4);
  }
  uint32_t u16le(uint32_t address) const {
    if constexpr (Flat) {
      uint16_t value;
      std::memcpy(&value, base + address, 2);
      if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
      }
      return value;
    }
    return (u8(address + 1) << 8) | u8(address);
  }
  // An unaligned 16-byte access may straddle the 0xE0000000 boundary only in
  // theory; byte by byte keeps the per-byte translation exact.
  void load16(uint32_t address, uint8_t* out) const {
    if (Flat || SameView(address, address + 15)) {
      std::memcpy(out, host(address), 16);
    } else {
      for (uint32_t i = 0; i < 16; ++i) out[i] = *host(address + i);
    }
  }
  void store16(uint32_t address, const uint8_t* in) const {
    if (Flat || SameView(address, address + 15)) {
      std::memcpy(host(address), in, 16);
    } else {
      for (uint32_t i = 0; i < 16; ++i) *host(address + i) = in[i];
    }
  }
};

inline uint32_t Slw(uint32_t value, uint32_t amount) {
  return (amount & 0x20) ? 0 : value << (amount & 0x1F);
}
inline uint32_t Srw(uint32_t value, uint32_t amount) {
  return (amount & 0x20) ? 0 : value >> (amount & 0x1F);
}
inline int32_t Extsb(int32_t value) { return static_cast<int8_t>(value); }

// Overlap-safe exact copy of 1..16 bytes (all source loads complete before destination stores).
inline void CopySmall1To16(uint8_t* dst, const uint8_t* src, uint32_t length) {
  if (length >= 8) {
    uint64_t lo, hi;
    std::memcpy(&lo, src, 8);
    std::memcpy(&hi, src + length - 8, 8);
    std::memcpy(dst, &lo, 8);
    std::memcpy(dst + length - 8, &hi, 8);
  } else if (length >= 4) {
    uint32_t lo, hi;
    std::memcpy(&lo, src, 4);
    std::memcpy(&hi, src + length - 4, 4);
    std::memcpy(dst, &lo, 4);
    std::memcpy(dst + length - 4, &hi, 4);
  } else {
    const uint8_t b0 = src[0];
    const uint8_t b1 = src[length >> 1];
    const uint8_t b2 = src[length - 1];
    dst[0] = b0;
    dst[length >> 1] = b1;
    dst[length - 1] = b2;
  }
}

template <bool Flat>
struct Decoder {
  const Memory<Flat>& m;
  uint32_t state;
  uint32_t input;      // r30 (used when !Flat)
  const uint8_t* in_ptr;  // direct host pointer (used when Flat)
  uint32_t bits;       // r10
  int32_t bits_left;   // r8

  // Consumes `length` bits and refills 16 when the count drops to zero or
  // below, as each of the original's refill sites does.
  [[gnu::always_inline]] void Consume(uint32_t length) {
    bits_left = Extsb(bits_left - static_cast<int32_t>(length));
    bits = Slw(bits, length);
    if (bits_left > 0) [[likely]] return;
    uint32_t word;
    if constexpr (Flat) {
      uint16_t raw;
      std::memcpy(&raw, in_ptr, 2);
      if constexpr (std::endian::native == std::endian::big) {
        raw = std::byteswap(raw);
      }
      word = raw;
      in_ptr += 2;
      if ((reinterpret_cast<uintptr_t>(in_ptr) & 62u) == 0u) [[unlikely]] {
        __builtin_prefetch(in_ptr + 64, 0, 0);
      }
    } else {
      word = m.u16le(input);
      input += 2;
    }
    const uint32_t shift = static_cast<uint32_t>(-bits_left);
    bits_left = Extsb(bits_left + 16);
    bits |= Slw(word, shift);
  }

  // Walks an overflow tree from a negative table entry.
  [[gnu::always_inline]] int32_t Walk(int32_t entry, uint32_t bit, uint32_t tree) const {
    if constexpr (Flat) {
      const uint8_t* const tp = m.base + tree;
      while (entry < 0) {
        const uint32_t set = (bit & bits) ? 1u : 0u;
        bit >>= 1;
        const uint32_t index = set - (static_cast<uint32_t>(entry) << 1);
        uint16_t raw;
        std::memcpy(&raw, tp + ((index << 1) & ~1u), 2);
        entry = static_cast<int16_t>(std::byteswap(raw));
      }
      return entry;
    } else {
      while (entry < 0) {
        const uint32_t set = (bit & bits) ? 1u : 0u;
        bit >>= 1;
        const uint32_t index = set - (static_cast<uint32_t>(entry) << 1);
        entry = m.s16(tree + ((index << 1) & ~1u));
      }
      return entry;
    }
  }
};

inline int32_t LoadS16BE(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return static_cast<int16_t>(std::byteswap(v));
}

inline uint32_t LoadU32BE(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return std::byteswap(v);
}

template <bool Flat>
void Decode(PPCContext& ctx, const Memory<Flat>& m, const uint8_t* select) {
  const uint32_t s = ctx.r3.u32;
  uint64_t position = ctx.r4.u64;
  const uint64_t end = ctx.r4.u64 + ctx.r5.u64;
  const uint32_t input_end = m.u32(s + 11016);
  const uint32_t window = m.u32(s + 0);
  const uint32_t mask = m.u32(s + 8);
  const uint32_t init_input = m.u32(s + 11012);
  Decoder<Flat> d{m, s, init_input, Flat ? (m.base + init_input) : nullptr,
                  m.u32(s + 11952), static_cast<int32_t>(m.u8(s + 11956))};
  const uint8_t* const in_end_ptr = Flat ? (m.base + input_end) : nullptr;
  const uint8_t* const sp = Flat ? (m.base + s) : nullptr;
  const uint32_t repeats = s + 12;
  uint32_t r0 = m.u32(repeats);
  uint32_t r1 = m.u32(repeats + 4);
  uint32_t r2 = m.u32(repeats + 8);

  // When select[0..15] are all 17, (select[i] > 16 - ((length-1)&15) + i) holds iff
  // i < length for every length in 1..16 — an exact `length`-byte prefix copy.
  bool prefix_copy = Flat;
  if constexpr (Flat) {
    for (uint32_t i = 0; i < 16; ++i) {
      if (select[i] != 17u) {
        prefix_copy = false;
        break;
      }
    }
  }
  uint8_t* const win_ptr = Flat ? m.base + window : nullptr;

  while (static_cast<int32_t>(position) < static_cast<int32_t>(end)) {
    int32_t symbol;
    if constexpr (Flat) {
      symbol = LoadS16BE(sp + 24 + ((d.bits >> 22) << 1));
    } else {
      symbol = m.s16(s + 24 + ((d.bits >> 22) << 1));
    }
    if (symbol < 0) [[unlikely]] {
      symbol = d.Walk(symbol, 0x00200000, s + 3644);
    }
    const bool eof = Flat ? (d.in_ptr >= in_end_ptr) : (d.input >= input_end);
    if (eof) [[unlikely]] {
      m.store32(repeats, r0);
      m.store32(repeats + 4, r1);
      m.store32(repeats + 8, r2);
      ctx.r3.u64 = ~0ull;
      return;
    }
    const uint32_t sym_bits = Flat ? sp[2584 + symbol] : m.u8(s + 2584 + symbol);
    d.Consume(sym_bits);
    const int32_t match = symbol - 256;
    if (match < 0) {
      if constexpr (Flat) {
        win_ptr[static_cast<uint32_t>(position)] = static_cast<uint8_t>(match);
      } else {
        m.store8(window + static_cast<uint32_t>(position), static_cast<uint32_t>(match));
      }
      position += 1;
      continue;
    }
    int32_t length_header = match & 7;
    if (length_header == 7) {
      int32_t length = Flat ? LoadS16BE(sp + 2072 + ((d.bits >> 24) << 1))
                            : m.s16(s + 2072 + ((d.bits >> 24) << 1));
      if (length < 0) [[unlikely]] {
        length = d.Walk(length, 0x00800000, s + 9020);
      }
      const uint32_t len_bits = Flat ? sp[3256 + length] : m.u8(s + 3256 + length);
      d.Consume(len_bits);
      length_header = length + 7;
    }
    const int32_t slot = Extsb(match >> 3);
    uint32_t offset;
    if (slot <= 2) {
      if (slot == 0) {
        offset = r0;
      } else if (slot == 1) {
        offset = r1;
        r1 = r0;
        r0 = offset;
      } else {
        offset = r2;
        r2 = r0;
        r0 = offset;
      }
    } else {
      const uint32_t slot_base_off = static_cast<uint32_t>(slot + 3014) * 4;
      const uint32_t extra = Flat ? sp[12004 + static_cast<uint32_t>(slot)]
                                  : m.u8(s + 12004 + static_cast<uint32_t>(slot));
      if (extra >= 3) {
        uint32_t verbatim = 0;
        if (extra != 3) {
          verbatim = Srw(d.bits, 35 - extra);
          d.bits_left = Extsb(Extsb(d.bits_left) - static_cast<int32_t>(extra) + 3);
          d.bits = Slw(d.bits, extra - 3);
          if (d.bits_left <= 0) d.Consume(0);
        }
        const int32_t aligned = static_cast<int8_t>(
            Flat ? sp[3508 + (d.bits >> 25)] : m.u8(s + 3508 + (d.bits >> 25)));
        const uint32_t slot_base =
            Flat ? LoadU32BE(sp + slot_base_off) : m.u32(s + slot_base_off);
        const uint32_t align_bits = Flat ? sp[3636 + static_cast<uint32_t>(aligned)]
                                         : m.u8(s + 3636 + static_cast<uint32_t>(aligned));
        d.Consume(align_bits);
        offset = slot_base + (verbatim << 3) + static_cast<uint32_t>(aligned);
      } else if (extra != 0) {
        const uint32_t verbatim = Srw(d.bits, 32 - extra);
        d.Consume(extra);
        const uint32_t slot_base =
            Flat ? LoadU32BE(sp + slot_base_off) : m.u32(s + slot_base_off);
        offset = slot_base + verbatim;
      } else {
        offset = Flat ? LoadU32BE(sp + slot_base_off) : m.u32(s + slot_base_off);
      }
      r2 = r1;
      r1 = r0;
      r0 = offset;
    }
    uint32_t length = static_cast<uint32_t>(length_header + 2);
    const uint32_t pos32 = static_cast<uint32_t>(position);
    uint32_t source = (pos32 - offset) & mask;
    const uint32_t distance = pos32 - source;
    if (distance < length && distance < 16) [[unlikely]] {
      if constexpr (Flat) {
        uint8_t* dst = win_ptr + pos32;
        const uint8_t* src = win_ptr + source;
        for (uint32_t i = 0; i < length; ++i) dst[i] = src[i];
        position += length;
      } else {
        for (; length; --length) {
          m.store8(window + static_cast<uint32_t>(position), m.u8(window + source));
          ++source;
          ++position;
        }
      }
      continue;
    }
    if constexpr (Flat) {
      if (prefix_copy) [[likely]] {
        uint8_t* dst = win_ptr + pos32;
        const uint8_t* src = win_ptr + source;
        if (length > 16) {
          if (distance >= length && (source - pos32) >= length) [[likely]] {
            std::memcpy(dst, src, length);
            position += length;
            continue;
          }
          const uint32_t chunks = ((length - 17) >> 4) + 1;
          for (uint32_t i = 0; i < chunks; ++i) {
            uint8_t chunk[16];
            std::memcpy(chunk, src, 16);
            std::memcpy(dst, chunk, 16);
            src += 16;
            dst += 16;
          }
          position += chunks * 16;
          length -= chunks * 16;
        }
        CopySmall1To16(dst, src, length);
        position += length;
        continue;
      }
    }
    uint8_t chunk[16];
    if (static_cast<int32_t>(length) > 16) {
      const uint32_t chunks = ((length - 17) >> 4) + 1;
      for (uint32_t i = 0; i < chunks; ++i) {
        m.load16(window + source, chunk);
        m.store16(window + static_cast<uint32_t>(position), chunk);
        source += 16;
        position += 16;
      }
      length -= chunks * 16;
    }
    // The last 1-16 bytes: a 16-byte store that keeps the destination's own
    // bytes where the select constant says so.
    uint8_t destination[16];
    m.load16(window + source, chunk);
    m.load16(window + static_cast<uint32_t>(position), destination);
    const uint32_t shift = (length - 1) & 15;
    for (uint32_t i = 0; i < 16; ++i) {
      const uint8_t permute = static_cast<uint8_t>(16 - shift + i);
      if (select[i] > permute) destination[i] = chunk[i];
    }
    m.store16(window + static_cast<uint32_t>(position), destination);
    position += length;
  }
  m.store32(repeats, r0);
  m.store32(repeats + 4, r1);
  m.store32(repeats + 8, r2);
  m.store8(s + 11956, static_cast<uint32_t>(d.bits_left));
  m.store32(s + 11952, d.bits);
  m.store32(s + 11012, Flat ? static_cast<uint32_t>(d.in_ptr - m.base) : d.input);
  m.store32(s + 11960, mask & static_cast<uint32_t>(position));
  ctx.r3.u64 = position - end;
}

// The state object (tables up to the 51/52 LZX position-slot bases at +12056..+12263;
// Xbox 360 XMemDecompress places `window` immediately after the struct at s + 12304).
constexpr uint32_t kStateSize = 12056 + 52 * 4;

bool NativeDecode(PPCContext& ctx, uint8_t* base) {
  const Memory<false> m{base};
  uint8_t select[16];
  m.load16(kCopyMask, select);
  const uint32_t s = ctx.r3.u32;
  const uint32_t window = m.u32(s);
  const uint32_t window_end =
      window + std::max(m.u32(s + 8) + 1 + 16, ctx.r4.u32 + ctx.r5.u32 + 257 + 16);
  const uint32_t input = m.u32(s + 11012);
  const uint32_t input_end_raw = m.u32(s + 11016);
  const uint32_t input_end = input_end_raw + 2;
  const uint64_t offset = rex::memory::detail::PhysicalHostOffset(s);
  const uint32_t state_end = s + kStateSize;
  const bool window_disjoint_from_state = (window_end <= s) || (state_end <= window);
  using M = Memory<false>;
  if (state_end > s && window_disjoint_from_state &&
      M::SameView(s, state_end) && M::SameView(s, window) &&
      M::SameView(s, window_end) && M::SameView(s, input) && M::SameView(s, input_end) &&
      window_end > window && input_end_raw <= 0xFFFFFFFDu && input_end > input) {
    Decode(ctx, Memory<true>{base + offset}, select);
  } else {
    Decode(ctx, m, select);
  }
  return true;
}

// For verify mode: the window from the start position to the longest
// overshoot (a 257-byte match and a 16-byte final store), the repeated
// offsets and the input/bit state.
size_t DecoderWrites(const PPCContext& ctx, uint8_t* base, GuestRange* ranges) {
  const Memory<false> m{base};
  const uint32_t s = ctx.r3.u32;
  ranges[0] = {m.u32(s) + ctx.r4.u32, ctx.r5.u32 + 257 + 16};
  ranges[1] = {s + 12, 12};
  ranges[2] = {s + 11012, 11964 - 11012};
  return 3;
}

bool DecoderEnabled() { return REXCVAR_GET(pinyon_shift_native_lzx_decoder); }

Replacement lzx_decoder_replacement = {
    .name = "lzx.decode",
    .guest_address = pinyon_shift::fh1::kTitleUpdateV4 ? 0x831B4090u : 0x830F2210u,
    .guest_code_size = 1068,
    .guest_code_fnv1a = pinyon_shift::fh1::kTitleUpdateV4 ? 0x5585AE27357C0B90ull : 0xBCA488A38A5F9C6Eull,
    .returns = kReturnR3,
    .enabled = DecoderEnabled,
    .native = NativeDecode,
    .written = DecoderWrites,
};

}  // namespace
}  // namespace pinyon_shift::guest_native

PINYON_GUEST_NATIVE(830F2210, 831B4090, ::pinyon_shift::guest_native::lzx_decoder_replacement)
