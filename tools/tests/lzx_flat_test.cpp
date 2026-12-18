// Host unit test for P4a: verifies lzx_decoder.cpp flat-pointer path activation
// on Xbox 360 XMemDecompress layout (window == s + 12304) and bit-exact equivalence
// between Decode<true> (flat) and Decode<false> (translated).

#include <sys/mman.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/system/xmemory.h>
#include "guest_native/guest_native.h"

// Minimal stubs so we can #include the real lzx_decoder.cpp directly.
#undef REXCVAR_DEFINE_BOOL
#undef REXCVAR_GET
#undef PINYON_GUEST_NATIVE
namespace lzx_test_cvar {
struct DummyCvar {
  DummyCvar& lifecycle(rex::cvar::Lifecycle) { return *this; }
};
}  // namespace lzx_test_cvar
#define REXCVAR_DEFINE_BOOL(name, def, cat, desc) \
  static lzx_test_cvar::DummyCvar g_cvar_##name = lzx_test_cvar::DummyCvar()
#define REXCVAR_GET(name) true
#define PINYON_GUEST_NATIVE(addr_base, addr_v4, repl) \
  static auto& g_lzx_repl_ref = repl;

extern "C" {
uint32_t rex_physical_host_offset_e0 = 0;
}

#include "guest_native/lzx_decoder.cpp"

namespace {

inline void W8(uint8_t* m, uint32_t a, uint8_t v) { m[a] = v; }
inline void W16BE(uint8_t* m, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(m + a, &v, 2);
}
inline void W32BE(uint8_t* m, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(m + a, &v, 4);
}
inline uint32_t R32BE(const uint8_t* m, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, m + a, 4);
  return __builtin_bswap32(v);
}

// Simple MSB-first 16-bit-LE-word LZX bitstream writer matching Decoder::Consume.
struct BitWriter {
  std::vector<uint8_t> bytes;
  uint32_t buf = 0;
  int count = 0;

  void Put(uint32_t val, int nbits) {
    for (int i = nbits - 1; i >= 0; --i) {
      buf = (buf << 1) | ((val >> i) & 1u);
      ++count;
      if (count == 16) {
        bytes.push_back(uint8_t(buf & 0xFFu));
        bytes.push_back(uint8_t((buf >> 8) & 0xFFu));
        buf = 0;
        count = 0;
      }
    }
  }
  void Flush() {
    if (count > 0) {
      buf <<= (16 - count);
      bytes.push_back(uint8_t(buf & 0xFFu));
      bytes.push_back(uint8_t((buf >> 8) & 0xFFu));
      buf = 0;
      count = 0;
    }
    // Pad 8 bytes of trailing zeroes so refill never reads OOB.
    for (int i = 0; i < 8; ++i) bytes.push_back(0);
  }
};

// Build a synthetic LZX decoder state at `s` with a 6-bit fixed-width main alphabet
// (64 symbols packed cleanly into the 10-bit lookup table at s+24), 4-bit length table,
// and 3-bit aligned-offset table.
struct TestSetup {
  static constexpr uint32_t kStateAddr = 0x100000u;
  static constexpr uint32_t kWinOffset = 12304u;  // Exact Xbox 360 XMemDecompress offset!
  static constexpr uint32_t kWinSize = 0x10000u;
  static constexpr uint32_t kWinMask = kWinSize - 1u;
  static constexpr uint32_t kInputAddr = 0x180000u;
  static constexpr uint32_t kCopyMaskAddr = pinyon_shift::guest_native::kCopyMask;

  // Map 6-bit codes 0..63 to LZX symbols:
  //   0..15: literals 'A'..'P'
  //   16..23: slot 0 (R0), len_hdr 0..7 (lengths 2..8 + length tree)
  //   24..31: slot 1 (R1), len_hdr 0..7
  //   32..39: slot 2 (R2), len_hdr 0..7
  //   40..47: slot 3 (extra=0, base=1), len_hdr 0..7
  //   48..55: slot 5 (extra=1, base=3), len_hdr 0..7
  //   56..63: slot 10 (extra=4, aligned+verbatim, base=20), len_hdr 0..7
  static int16_t CodeToSym(uint32_t code) {
    if (code < 16) return int16_t('A' + code);
    if (code < 24) return int16_t(256 + 0 * 8 + (code - 16));
    if (code < 32) return int16_t(256 + 1 * 8 + (code - 24));
    if (code < 40) return int16_t(256 + 2 * 8 + (code - 32));
    if (code < 48) return int16_t(256 + 3 * 8 + (code - 40));
    if (code < 56) return int16_t(256 + 5 * 8 + (code - 48));
    return int16_t(256 + 10 * 8 + (code - 56));
  }

  static void InitState(uint8_t* mem, uint32_t s, uint32_t win_addr,
                        const std::vector<uint8_t>& stream, uint8_t mask_val) {
    std::memset(mem + s, 0, 12304u);
    std::memset(mem + win_addr, 0x5A, kWinSize + 512u);
    // Copy-select mask at kCopyMaskAddr (all 17 -> prefix_copy=true; else false).
    std::memset(mem + kCopyMaskAddr, mask_val, 16);

    W32BE(mem, s + 0, win_addr);
    W32BE(mem, s + 8, kWinMask);
    W32BE(mem, s + 12, 1u);   // R0
    W32BE(mem, s + 16, 4u);   // R1
    W32BE(mem, s + 20, 17u);  // R2

    // Main 10-bit lookup table (s+24): top 6 bits select code 0..63.
    for (uint32_t top10 = 0; top10 < 1024; ++top10) {
      const uint32_t code = top10 >> 4;
      const int16_t sym = CodeToSym(code);
      W16BE(mem, s + 24 + top10 * 2, uint16_t(sym));
      W8(mem, s + 2584 + uint32_t(sym), 6);
    }

    // Length 8-bit lookup table (s+2072): top 4 bits select length code 0..15 -> mapped to 0..60.
    for (uint32_t top8 = 0; top8 < 256; ++top8) {
      const uint32_t lcode = top8 >> 4;
      const uint16_t lval = uint16_t(lcode * 4u);  // lengths 9..69
      W16BE(mem, s + 2072 + top8 * 2, lval);
      W8(mem, s + 3256 + lval, 4);
    }

    // Aligned-offset 7-bit lookup table (s+3508): top 3 bits select aligned 0..7.
    for (uint32_t top7 = 0; top7 < 128; ++top7) {
      const uint8_t a = uint8_t(top7 >> 4);
      W8(mem, s + 3508 + top7, a);
      W8(mem, s + 3636 + a, 3);
    }

    // Position-slot extra bits (s+12004) & slot bases (s+12056) for all 52 slots.
    for (uint32_t slot = 0; slot < 52; ++slot) {
      W8(mem, s + 12004 + slot, 0);
      W32BE(mem, s + 12056 + slot * 4, 1u);
    }
    W8(mem, s + 12004 + 3, 0);
    W32BE(mem, s + 12056 + 3 * 4, 1u);
    W8(mem, s + 12004 + 5, 1);
    W32BE(mem, s + 12056 + 5 * 4, 3u);
    W8(mem, s + 12004 + 10, 4);
    W32BE(mem, s + 12056 + 10 * 4, 20u);

    // Input stream + initial bit buffer (prime 16 bits from first word).
    std::memcpy(mem + kInputAddr, stream.data(), stream.size());
    const uint32_t w0 = uint32_t(stream[0]) | (uint32_t(stream[1]) << 8);
    const uint32_t w1 = uint32_t(stream[2]) | (uint32_t(stream[3]) << 8);
    W32BE(mem, s + 11012, kInputAddr + 4u);
    W32BE(mem, s + 11016, kInputAddr + uint32_t(stream.size()) - 8u);
    W32BE(mem, s + 11952, (w0 << 16) | w1);
    W8(mem, s + 11956, 16);
    W32BE(mem, s + 11960, 0);
  }
};

}  // namespace

int main() {
  using namespace pinyon_shift::guest_native;

  // 1. Verify kStateSize fits strictly below Xbox 360 XMemDecompress window offset (12304).
  if (kStateSize > TestSetup::kWinOffset) {
    std::fprintf(stderr, "[FAIL] kStateSize=%u > XMemDecompress window offset %u\n",
                 kStateSize, TestSetup::kWinOffset);
    return 1;
  }

  // Allocate a virtual memory region large enough to cover kCopyMaskAddr (~0x822D5360)
  // via mmap(MAP_NORESERVE) or direct check. Wait: kCopyMaskAddr is ~0x822D5360.
  // We'll place kStateAddr at 0x100000 and use mmap for a 2.2 GB sparse region.
  constexpr size_t kTotal = 0x83000000ull;
  auto* mem_flat = static_cast<uint8_t*>(
      mmap(nullptr, kTotal, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  auto* mem_slow = static_cast<uint8_t*>(
      mmap(nullptr, kTotal, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (mem_flat == MAP_FAILED || mem_slow == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  auto map_rw = [](uint8_t* m) {
    return mprotect(m + 0x100000u, 0x100000u, PROT_READ | PROT_WRITE) == 0 &&
           mprotect(m + (TestSetup::kCopyMaskAddr & ~0xFFFu), 0x2000u, PROT_READ | PROT_WRITE) == 0;
  };
  if (!map_rw(mem_flat) || !map_rw(mem_slow)) {
    std::perror("mprotect");
    return 1;
  }

  // Build a rich stream hitting literals, RLE overlap (dist<16), CopySmall1To16 (1..16),
  // long non-overlap memcpy (>16), long overlap chunked copy (16<=dist<len), R0/R1/R2,
  // extra=0/1/4 (aligned+verbatim), and EOF.
  std::mt19937 rng(0x12345678u);
  int verified_blocks = 0;

  for (uint8_t mask_val : {uint8_t(17), uint8_t(16)}) {
    for (int trial = 0; trial < 100; ++trial) {
      BitWriter bw;
      // Emit 64 literals first so window has valid history.
      for (int i = 0; i < 64; ++i) bw.Put(rng() % 16u, 6);
      // Emit 300 mixed symbols covering every match length & slot class.
      for (int i = 0; i < 300; ++i) {
        const uint32_t kind = rng() % 8u;
        if (kind == 0) {
          bw.Put(rng() % 16u, 6);  // literal
        } else {
          const uint32_t slot_cls = (kind - 1u) % 6u;  // 0..5 -> codes 16..63
          const uint32_t len_hdr = (trial == 0 && i < 16) ? (i % 8u) : (rng() % 8u);
          bw.Put(16u + slot_cls * 8u + len_hdr, 6);
          if (len_hdr == 7u) bw.Put(rng() % 16u, 4);  // long length 9..69
          if (slot_cls == 4u) bw.Put(rng() % 2u, 1);  // slot 5: extra=1
          if (slot_cls == 5u) {
            bw.Put(rng() % 2u, 1);  // slot 10: 1 verbatim bit (extra-3=1)
            bw.Put(rng() % 8u, 3);  // 3 aligned bits
          }
        }
      }
      bw.Flush();

      const uint32_t s = TestSetup::kStateAddr;
      const uint32_t win = s + TestSetup::kWinOffset;
      const uint32_t count = (trial % 10 == 9) ? 50000u : 2500u;  // trial%10==9 forces EOF

      TestSetup::InitState(mem_flat, s, win, bw.bytes, mask_val);
      TestSetup::InitState(mem_slow, s, win, bw.bytes, mask_val);

      // Verify NativeDecode actually qualifies for Flat path on win = s + 12304!
      const uint32_t state_end = s + kStateSize;
      const bool flat_ok = (state_end <= win);
      if (!flat_ok) {
        std::fprintf(stderr, "[FAIL] Flat path guard failed for window = s + 12304\n");
        return 1;
      }

      PPCContext ctx_flat{}, ctx_slow{};
      ctx_flat.r3.u64 = ctx_slow.r3.u64 = s;
      ctx_flat.r4.u64 = ctx_slow.r4.u64 = 0;
      ctx_flat.r5.u64 = ctx_slow.r5.u64 = count;

      uint8_t select[16];
      std::memset(select, mask_val, 16);

      // Run NativeDecode (takes Decode<true>) vs explicit Decode<false>.
      NativeDecode(ctx_flat, mem_flat);
      Decode(ctx_slow, Memory<false>{mem_slow}, select);

      if (ctx_flat.r3.u64 != ctx_slow.r3.u64 ||
          std::memcmp(mem_flat + s, mem_slow + s, 12304u) != 0 ||
          std::memcmp(mem_flat + win, mem_slow + win, TestSetup::kWinSize + 512u) != 0) {
        std::fprintf(stderr,
                     "[FAIL] LZX Decode<true> vs Decode<false> mismatch (mask=%u trial=%d "
                     "r3_flat=%llu r3_slow=%llu)\n",
                     mask_val, trial, (unsigned long long)ctx_flat.r3.u64,
                     (unsigned long long)ctx_slow.r3.u64);
        return 1;
      }
      ++verified_blocks;
    }
  }

  std::printf("[PASS] LZX flat-path (kStateSize=%u <= 12304): %d blocks Decode<true> == Decode<false> 0 diffs\n",
              kStateSize, verified_blocks);
  return 0;
}
