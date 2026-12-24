// FH1-nx: D3DDevice::FlushFloatConstants (sub_824168B0), written by hand.
//
// Header only: the hook (fh1_d3d_constantes_nativo.cpp) and the host test
// (tools/tests/d3d_constantes_test.cpp) include it.
//
// WHAT IT IS (from generated/default/pinyon_shift_recomp.173.cpp:238-510):
//   sub_824168B0(device = r3, mask = r4, reg = r5, shadow = r6) -> void
//   Flushes every contiguous run of set bits in the 64-bit dirty constant mask `mask`
//   (each bit = 4 float4 constants = 16 dwords = 64 bytes) from the device's shadow array
//   (`shadow`) into the GPU command ring (`write = L32(device + 48)`, limit `L32(device + 52)`):
//     - If `write + (reg_count + 3) * 4 >= limit`, delegates that run to `__imp__sub_824679E8`.
//     - Otherwise emits 0..3 alignment NOP words (`0x80000000`) so the payload starts 16-byte
//       aligned, writes the PM4 Type-0 header `((reg_count - 1) << 16) | reg_base`, and copies
//       `run_blocks * 64` raw bytes verbatim from shadow to ring.
//     - Writes the updated ring pointer back to `device + 48`.
//
// WHY IT WAS HOT:
//   Called twice per draw call (VS & PS constants) on the Game Render thread (825A6320),
//   including recorded command buffers and tiled passes. The recompiled loop saved 10 GPRs,
//   pushed a 176-byte guest stack frame unconditionally, used volatile guest loads/stores,
//   and ran EIGHT 128-bit byte-swaps (REX_BSWAP128 on load AND on store) per 64 bytes just
//   to copy raw bytes unchanged from shadow to ring!
//
// OPTIMISATIONS:
//   - Lazy guest stack frame pushed only on the rare (<1%) ring-wrap call to __imp__sub_824679E8.
//   - Single std::memcpy(ring, shadow, run_blocks * 64) for 16-byte aligned flat-region runs
//     (zero byte-swaps, zero volatile overhead, full NEON LDP/STP bandwidth).
//   - Exact masked-address 16-byte fallback if shadow or ring is ever non-16-byte aligned or
//     crosses a physical memory view boundary.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_824168B0);
extern "C" REX_FUNC(__imp__sub_824679E8);

namespace fh1::d3d_constantes {

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) == rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline void Procesar(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    // Generated code is a do-while; delegate degenerate mask == 0 to preserve exact behavior.
    __imp__sub_824168B0(ctx, base);
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t device = ctx.r3.u32;
  uint32_t reg = ctx.r5.u32;
  uint32_t shadow_m4 = ctx.r6.u32 - 4u;
  uint32_t write = L32(base, device + 48);

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 176u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  constexpr uint32_t kNopWord = 0x80000000u;

  do {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    shadow_m4 += (lz << 6);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run_blocks = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t reg_base = reg + (lz << 4);
    const uint32_t reg_count = run_blocks << 4;
    const uint32_t need_end = write + ((reg_count + 3u) << 2);

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = reg_count;
      ctx.r8.u64 = 16u;
      ctx.lr = FH1_ADDR(0x82416934);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += (reg_count << 2);
      reg = reg_base + reg_count;
      mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
      continue;
    }

    // Pad with 0..3 NOP words so the Type-0 payload starts 16-byte aligned (exact match to loc_82416950).
    switch (write & 0xFu) {
      case 4u:
        write += 4u;
        E32(base, write, kNopWord);
        break;
      case 0u:
        E32(base, write + 4u, kNopWord);
        E32(base, write + 8u, kNopWord);
        write += 8u;
        break;
      case 12u:
        E32(base, write + 4u, kNopWord);
        E32(base, write + 8u, kNopWord);
        E32(base, write + 12u, kNopWord);
        write += 12u;
        break;
      default:
        break;
    }

    // PM4 Type-0 header: count - 1 in high 16 bits, register index in low 16 bits.
    const uint32_t hdr = ((reg_count - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t bytes = run_blocks << 6;
    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool aligned16 = ((src_addr | dst_addr) & 0xFu) == 0u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + bytes);

    if (aligned16 && non_overlap && UnaRegion(src_addr, bytes) && UnaRegion(dst_addr, bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), bytes);
    } else {
      // Exact masked-address 16-byte vector copy matching lvx128/stvx128 at offsets +4,+20,+36,+52.
      uint32_t s = shadow_m4;
      uint32_t d = write;
      for (uint32_t b = 0; b < run_blocks; ++b) {
        uint8_t v0[16], v1[16], v2[16], v3[16];
        std::memcpy(v0, Hp(base, (s + 4u) & ~0xFu), 16);
        std::memcpy(v1, Hp(base, (s + 20u) & ~0xFu), 16);
        std::memcpy(v2, Hp(base, (s + 36u) & ~0xFu), 16);
        std::memcpy(v3, Hp(base, (s + 52u) & ~0xFu), 16);
        std::memcpy(Hp(base, (d + 4u) & ~0xFu), v0, 16);
        std::memcpy(Hp(base, (d + 20u) & ~0xFu), v1, 16);
        std::memcpy(Hp(base, (d + 36u) & ~0xFu), v2, 16);
        std::memcpy(Hp(base, (d + 52u) & ~0xFu), v3, 16);
        s += 64u;
        d += 64u;
      }
    }

    shadow_m4 += bytes;
    write += bytes;
    reg = reg_base + reg_count;
    mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
  } while (mask != 0);

  E32(base, device + 48, write);

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

}  // namespace fh1::d3d_constantes
