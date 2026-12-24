// FH1-nx: Native Xbox 360 D3D9 & render-thread front-end replacements:
//   1. sub_82415EA8 (D3DDevice::FlushStateRegisters, 96 call sites)
//   2. sub_82415D50 (D3DDevice::FlushFetchConstants, 9 call sites)
//   3. sub_82450160 (Render-pass command-list walker, 1.7% of Guest 825A6320)
//   4. sub_82435E78 (Unaligned shader-constant block upload + dirty-mask OR, 108 call sites, 1.17%)
//   5. sub_8243EB10 (AABB-vs-Point squared-distance LOD/culling check, 1.24%)
//   6. sub_82D65608 (Visibility bitmap scatter + render-view setup, 1.72%)
//   7. sub_8243FF70 (OBB local-space transform + clamp + world transform, inlines sub_8243FEE0, 1.03%)
//   8. sub_82526248 (World-prop update fast stationary exit, 3.7% of Main)
//   9. sub_825265B0 (World-prop RB-tree walker + inline stationary check + prefetch, 4.8%+ of Main)
//
// Header only: included by both the hook TU (fh1_d3d_registros_nativo.cpp) and the host
// bit-exact equivalence test (tools/tests/d3d_registros_test.cpp).
//
// Every function preserves bit-exact big-endian guest memory, ring-buffer PM4 bytes,
// return values, and wrap/callback behavior against its extracted __imp__sub_* reference.

#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <simde/x86/fma.h>
#include <simde/x86/sse4.1.h>
#include <simde/x86/ssse3.h>

#include <rex/ppc/context.h>
#include <rex/ppc/fma_single.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_82413240);
extern "C" REX_FUNC(__imp__sub_82415EA8);
extern "C" REX_FUNC(__imp__sub_82415D50);
extern "C" REX_FUNC(__imp__sub_82450160);
extern "C" REX_FUNC(__imp__sub_824679E8);
extern "C" REX_FUNC(__imp__sub_8240CF68);
extern "C" REX_FUNC(__imp__sub_82435E78);
extern "C" REX_FUNC(__imp__sub_8243EB10);
extern "C" REX_FUNC(__imp__sub_82D65608);
extern "C" REX_FUNC(__imp__sub_8243FF70);
extern "C" REX_FUNC(__imp__sub_82526248);
extern "C" REX_FUNC(__imp__sub_825265B0);
extern "C" REX_FUNC(__imp__sub_82D5C9D0);
extern "C" REX_FUNC(__imp__sub_82C00E50);
extern "C" REX_FUNC(__imp__sub_823E91C0);
extern "C" REX_FUNC(__imp__sub_82A7DBB8);
extern "C" REX_FUNC(__imp__sub_82440CF8);
extern "C" REX_FUNC(__imp__sub_824415F0);
extern "C" REX_FUNC(__imp__sub_8243FA20);
extern "C" REX_FUNC(__imp__sub_82441048);
extern "C" REX_FUNC(__imp__sub_824416C8);
extern "C" REX_FUNC(__imp__sub_8245BFE0);
extern "C" REX_FUNC(rexcrt_memset);

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace fh1::d3d_registros {

// FH1 default.xex indirect dispatch table layout (matches pinyon_shift_pch.h REX_LOOKUP_FUNC).
constexpr uint64_t kImagenBase = 0x82000000ull;
constexpr uint64_t kImagenTam = FH1_ADDR(0x1620000ull);
constexpr uint64_t kCodigoBase = FH1_ADDR(0x823E0000ull);
constexpr uint64_t kCodigoTam = FH1_ADDR(0xE0F59Cull);
constexpr uint64_t kReservaThunks = 0x10000ull;
constexpr uint32_t kAddrAdd140 = FH1_ADDR(0x82C09C08u);

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
  return ultimo <= 0xFFFFFFFFull;
#else
  if (ultimo < fh1::kFinLlano) [[likely]] return true;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) ==
             rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
#endif
}

inline uint8_t L8(uint8_t* base, uint32_t a) {
  return *Hp(base, a);
}

inline void E8(uint8_t* base, uint32_t a, uint8_t v) {
  *Hp(base, a) = v;
}

inline uint16_t L16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, Hp(base, a), 2);
  return __builtin_bswap16(v);
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline uint64_t L64(uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, Hp(base, a), 8);
  return __builtin_bswap64(v);
}

inline double Lf32(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return double(f);
}

inline float Lf32Raw(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline void E64(uint8_t* base, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(Hp(base, a), &v, 8);
}

inline simde__m128 LoadV(const uint8_t* h) {
#if defined(__aarch64__)
  uint8x16_t raw = vld1q_u8(h);
  uint8x16_t rev64 = vrev64q_u8(raw);
  uint8x16_t rev128 = vextq_u8(rev64, rev64, 8);
  return vreinterpretq_f32_u8(rev128);
#else
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
      simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(h)),
      simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline void StoreV(uint8_t* h, simde__m128 v) {
#if defined(__aarch64__)
  uint8x16_t rev64 = vrev64q_u8(vreinterpretq_u8_f32(v));
  uint8x16_t rev128 = vextq_u8(rev64, rev64, 8);
  vst1q_u8(h, rev128);
#else
  simde_mm_storeu_si128(
      reinterpret_cast<simde__m128i*>(h),
      simde_mm_shuffle_epi8(
          simde_mm_castps_si128(v),
          simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline float NegBitsF(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u ^= UINT32_C(0x80000000);
  std::memcpy(&f, &u, 4);
  return f;
}

inline double FmaS(double a, double b, double c) { return rex::ppc::FmaddsSingle(a, b, c); }

inline double NegBits(double d) {
  uint64_t u;
  std::memcpy(&u, &d, 8);
  u ^= UINT64_C(0x8000000000000000);
  std::memcpy(&d, &u, 8);
  return d;
}

inline void LlamarIndirecta(PPCContext& ctx, uint8_t* base, uint32_t destino) {
  PPCFunc* f = nullptr;
  if (uint64_t(uint32_t(destino - uint32_t(kCodigoBase))) < kCodigoTam + kReservaThunks) [[likely]] {
    f = *reinterpret_cast<PPCFunc**>(base + kImagenBase + kImagenTam +
                                     (uint64_t(destino - uint32_t(kCodigoBase)) * 2));
  }
  if (!f) [[unlikely]] {
    ctx.last_indirect_target = destino;
    f = rex::runtime::ResolveIndirectFunction(destino);
  }
  f(ctx, base);
}

// ---------------------------------------------------------------------------
// 0. D3D9 resource/surface readiness wrapper (sub_82413240, 3.0% of Guest 825A6320)
//    Generated: generated/default/pinyon_shift_recomp.186.cpp:199-254 (56 lines)
//    sub_82413240(wrapper = r3) -> r3 (uint8_t: 1 if inner!=0 && vtable+52 returns 0, else 0)
//
//    Skips the 96-byte guest stack frame when inner pointer *(r3+4) is null and
//    uses inline indirect dispatch table lookup when non-null.
// ---------------------------------------------------------------------------
inline void ComprobarObjetoSuperficie(PPCContext& ctx, uint8_t* base) {
  const uint32_t obj = L32(base, ctx.r3.u32 + 4u);
  if (obj == 0u) [[unlikely]] {
    ctx.r3.u64 = 0u;
    return;
  }
  const uint32_t r1_orig = ctx.r1.u32;
  const uint64_t saved_lr = ctx.lr;
  const uint32_t sp = r1_orig - 96u;
  E32(base, sp, r1_orig);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = obj;
  ctx.lr = FH1_ADDR(0x82413268u);
  LlamarIndirecta(ctx, base, L32(base, L32(base, obj) + 52u));
  ctx.r3.u64 = ((ctx.r3.u32 & 0xFFu) == 0u) ? 1u : 0u;
  ctx.r1.u32 = r1_orig;
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 1. D3DDevice::FlushStateRegisters (sub_82415EA8)
//    Generated: generated/default/pinyon_shift_recomp.207.cpp:182-337
//    sub_82415EA8(device = r3, mask = r4, reg = r5, shadow = r6) -> void
// ---------------------------------------------------------------------------
inline void ProcesarEstados(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    __imp__sub_82415EA8(ctx, base);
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
      const uint32_t sp = r1_orig - 144u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  do {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    shadow_m4 += (lz << 2);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run_count = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t reg_base = reg + lz;
    const uint32_t run_bytes = run_count << 2;
    const uint32_t need_end = write + run_bytes;

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = run_count;
      ctx.r8.u64 = 1u;
      ctx.lr = FH1_ADDR(0x82415F14);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += run_bytes;
      reg = reg_base + run_count;
      mask = (run_count >= 64u) ? 0ull : (mask << run_count);
      continue;
    }

    const uint32_t hdr = ((run_count - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + run_bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + run_bytes);
    if (non_overlap && UnaRegion(src_addr, run_bytes) && UnaRegion(dst_addr, run_bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), run_bytes);
    } else {
      for (uint32_t i = 0; i < run_count; ++i) {
        uint32_t raw;
        std::memcpy(&raw, Hp(base, src_addr + (i << 2)), 4);
        std::memcpy(Hp(base, dst_addr + (i << 2)), &raw, 4);
      }
    }

    shadow_m4 += run_bytes;
    write += run_bytes;
    reg = reg_base + run_count;
    mask = (run_count >= 64u) ? 0ull : (mask << run_count);
  } while (mask != 0);

  E32(base, device + 48, write);

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 2. D3DDevice::FlushFetchConstants (sub_82415D50)
//    Generated: generated/default/pinyon_shift_recomp.78.cpp:214-459
//    sub_82415D50(device = r3, mask = r4) -> void
// ---------------------------------------------------------------------------
inline void ProcesarFetch(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    __imp__sub_82415D50(ctx, base);
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t device = ctx.r3.u32;
  uint32_t reg = 18432u;  // 0x4800 (XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0)
  uint32_t shadow_m4 = device + 1152u - 4u;
  uint32_t write = L32(base, device + 48);

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 144u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  constexpr uint32_t kNopWord = 0x80000000u;

  while (true) {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t reg_base = reg + lz * 6u;
    const uint32_t run_blocks = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    shadow_m4 += lz * 24u;
    const uint32_t run_dwords = run_blocks * 6u;
    const uint32_t run_bytes = run_dwords << 2;
    const uint32_t need_end = write + ((run_dwords + 5u) << 2);

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = run_dwords;
      ctx.r8.u64 = 6u;
      ctx.lr = FH1_ADDR(0x82415DCC);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += run_bytes;
      reg = reg_base + run_dwords;
      mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
      if (mask != 0) {
        continue;
      }
      // Wrap exit (loc_82415DCC tail -> loc_82415E04):
      const uint32_t seg_limit = L32(base, device + 56);
      E32(base, device + 48, write);
      if (write > seg_limit) {
        ctx.r3.u64 = device;
        ctx.lr = FH1_ADDR(0x82415E04);
        __imp__sub_8240CF68(ctx, base);
        write = ctx.r3.u32;
      }
      E32(base, write + 4u, 0x00025000u);
      E32(base, write + 8u, 0u);
      E32(base, write + 12u, 0u);
      E32(base, write + 16u, 0u);
      write += 16u;
      E32(base, device + 48, write);
      break;
    }

    // Fast path (loc_82415E30): 8-byte alignment NOP + Type-0 header + raw 24-byte blocks.
    E32(base, write + 4u, kNopWord);
    write += (write & 7u);
    const uint32_t hdr = ((run_dwords - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + run_bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + run_bytes);
    if (non_overlap && UnaRegion(src_addr, run_bytes) && UnaRegion(dst_addr, run_bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), run_bytes);
    } else {
      for (uint32_t b = 0; b < run_blocks; ++b) {
        uint8_t tmp[24];
        const uint32_t s = src_addr + b * 24u;
        const uint32_t d = dst_addr + b * 24u;
        std::memcpy(tmp, Hp(base, s), 8);
        std::memcpy(tmp + 8, Hp(base, s + 8u), 8);
        std::memcpy(tmp + 16, Hp(base, s + 16u), 8);
        std::memcpy(Hp(base, d), tmp, 8);
        std::memcpy(Hp(base, d + 8u), tmp + 8, 8);
        std::memcpy(Hp(base, d + 16u), tmp + 16, 8);
      }
    }

    shadow_m4 += run_bytes;
    write += run_bytes;
    reg = reg_base + run_dwords;
    mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
    if (mask == 0) {
      // Fast exit (loc_82415E54 tail): two 64-bit stores of (37ULL << 44) = 0x0002500000000000.
      constexpr uint64_t kFlushTrailer = UINT64_C(0x0002500000000000);
      E32(base, device + 48, write + 16u);
      E64(base, write + 4u, kFlushTrailer);
      E64(base, write + 12u, kFlushTrailer);
      break;
    }
  }

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 3. Render-pass command-list walker (sub_82450160, 1.7% of Guest 825A6320)
//    Generated: generated/default/pinyon_shift_recomp.153.cpp:413-705
//    sub_82450160(self = r3, flag = r4.u8) -> r3 (uint32_t / -1)
//
//    Eliminates 30+ byte-swapped guest stack accesses per linked-list node and
//    inlines the hot special-cased callback sub_82C09C08 (*(arg0+140) += arg1)
//    without indirect dispatch or guest stack frame overhead.
// ---------------------------------------------------------------------------
inline void ProcesarListaComandos(PPCContext& ctx, uint8_t* base) {
  const uint32_t self = ctx.r3.u32;
  const uint8_t flag = ctx.r4.u8;
  const uint32_t hdr = L32(base, self + 56u);
  if (hdr == 0) [[unlikely]] {
    ctx.r3.s64 = -1;
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t ret = L32(base, hdr + 8u);
  bool changed = (L32(base, self + 60u) != hdr);
  if (!changed && L8(base, self + 152u) != 0) {
    changed = true;
    E8(base, self + 152u, 0);
  }

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 128u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  for (uint32_t node = L32(base, hdr + 0u); node != 0; node = L32(base, node + 20u)) {
    // The lists hold some 500 nodes, built one after the other in one buffer (32 to 208 bytes each): these two lines have
    // 91 % of the nodes four or more ahead. The link itself only gives the next one, too late.
    __builtin_prefetch(Hp(base, node + 256u), 0, 3);
    __builtin_prefetch(Hp(base, node + 320u), 0, 3);
    const uint32_t fn = L32(base, node + 0u);
    if (fn == kAddrAdd140) {
      // Exact inline of sub_82C09C08(arg0, arg1): *(uint32_t*)(arg0 + 140) += arg1;
      const uint32_t arg0 = L32(base, node + 4u);
      const uint32_t arg1 = L32(base, node + 8u);
      E32(base, arg0 + 140u, L32(base, arg0 + 140u) + arg1);
      E32(base, node + 8u, 0u);
      continue;
    }
    const bool cond_a = (L32(base, self + 140u) == 0u && L8(base, node + 16u) == 0u);
    if ((changed || cond_a) && (!flag || !cond_a)) {
      push_frame();
      ctx.r3.u64 = L32(base, node + 4u);
      ctx.r4.u64 = L32(base, node + 8u);
      ctx.r11.u64 = fn;
      ctx.lr = FH1_ADDR(0x8245032C);
      LlamarIndirecta(ctx, base, fn);
    }
  }

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
  ctx.r3.u64 = ret;
}

// ---------------------------------------------------------------------------
// 4. Unaligned shader-constant block upload + dirty-mask OR (sub_82435E78)
//    Generated: generated/default/pinyon_shift_recomp.65.cpp:223-392
//    sub_82435E78(cache = r3, slot = r4, src = r5, count_vec4 = r6, dirty_mask = r7)
//
//    Replaces 120-line lvlx128/lvrx128 + VectorMaskL/R shuffle + REX_BSWAP128 loop
//    with a direct byte-preserving memcpy into (r3 + ((r4 + 120) << 4)) & ~0xFu.
// ---------------------------------------------------------------------------
inline void CopiarConstantesShader(PPCContext& ctx, uint8_t* base) {
  const uint32_t cache = ctx.r3.u32;
  const uint32_t count = ctx.r6.u32;
  if (count > 0x0FFFFFFFu) [[unlikely]] {
    __imp__sub_82435E78(ctx, base);
    return;
  }
  const uint32_t nbytes = count << 4;
  if (nbytes != 0) [[likely]] {
    const uint32_t src = ctx.r5.u32;
    const uint32_t dst_raw = cache + static_cast<uint32_t>((ctx.r4.u32 + 120u) << 4);
    const uint32_t dst = dst_raw & ~0xFu;
    const bool non_overlap =
        (uint64_t(dst) >= uint64_t(src) + nbytes) ||
        (uint64_t(src) >= uint64_t(dst) + nbytes);
    if (!non_overlap || !UnaRegion(src, nbytes) || !UnaRegion(dst, nbytes) ||
        !UnaRegion(cache, 8u)) [[unlikely]] {
      __imp__sub_82435E78(ctx, base);
      return;
    }
    std::memcpy(Hp(base, dst), Hp(base, src), nbytes);
  } else if (!UnaRegion(cache, 8u)) [[unlikely]] {
    __imp__sub_82435E78(ctx, base);
    return;
  }
  E64(base, cache, L64(base, cache) | ctx.r7.u64);
}

// ---------------------------------------------------------------------------
// 5. AABB-vs-Point squared-distance LOD/culling check (sub_8243EB10)
//    Generated: generated/default/pinyon_shift_recomp.46.cpp:520-752
//    sub_8243EB10(obj = r3, point_vec4 = r4, pass_type = r5) -> r3 (0 or 1)
//
//    Eliminates duplicate AABB clamp + vmsum3fp128 computation and guest stack
//    (-16(r1)) roundtrip while preserving exact PPC fcmpu/NaN/vmsum3fp semantics.
// ---------------------------------------------------------------------------
inline void PruebaDistanciaAabb(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_8243EB10(ctx, base);
    return;
  }
  const uint32_t r9 = L32(base, ctx.r3.u32 + 4u);
  if (r9 == 0) {
    ctx.r3.s64 = 0;
    return;
  }

  const uint32_t pt_addr = ctx.r4.u32 & ~0xFu;
  const uint32_t pass = ctx.r5.u32;
  bool have_d2 = false;
  double d2 = 0.0;

  auto calc_dist2 = [&]() -> double {
    if (!have_d2) {
      const simde__m128 pt = LoadV(Hp(base, pt_addr));
      const simde__m128 bmax = LoadV(Hp(base, (r9 + 32u) & ~0xFu));
      const simde__m128 bmin = LoadV(Hp(base, (r9 + 16u) & ~0xFu));
      const simde__m128 clamped =
          rex::ppc::simde_mm_vmaxfp(bmin, rex::ppc::simde_mm_vminfp(bmax, pt));
      const simde__m128 diff = simde_mm_sub_ps(clamped, pt);
      const simde__m128 sum = rex::ppc::simde_mm_vmsum3fp128(diff, diff);
      d2 = double(simde_mm_cvtss_f32(sum));
      have_d2 = true;
    }
    return d2;
  };

  const double thr6 = Lf32(base, r9 + 8u);
  if (!(thr6 < 0.0) && pass == 6u) {
    const double t2 = double(float(thr6 * thr6));
    if (calc_dist2() > t2) {
      ctx.r3.s64 = 0;
      return;
    }
  } else {
    const double thr5 = Lf32(base, r9 + 12u);
    if (!(thr5 < 0.0) && pass <= 5u) {
      const double t2 = double(float(thr5 * thr5));
      if (calc_dist2() > t2) {
        ctx.r3.s64 = 0;
        return;
      }
    }
  }

  const double lo = Lf32(base, r9 + 52u);
  const double hi = Lf32(base, r9 + 56u);
  if (lo == 0.0 && hi == 0.0) {
    ctx.r3.s64 = 0;
    return;
  }
  if (lo < 0.0 && hi < 0.0) {
    ctx.r3.s64 = 1;
    return;
  }

  const double dist2 = calc_dist2();
  if (!(lo < 0.0)) {
    const double lo2 = double(float(lo * lo));
    if (dist2 < lo2) {
      ctx.r3.s64 = 0;
      return;
    }
  }
  if (hi < 0.0) {
    ctx.r3.s64 = 1;
    return;
  }
  const double hi2 = double(float(hi * hi));
  ctx.r3.s64 = (dist2 > hi2) ? 0 : 1;
}

// ---------------------------------------------------------------------------
// 6. Visibility bitmap scatter + render-view setup (sub_82D65608)
//    Generated: generated/default/pinyon_shift_recomp.18.cpp:27196-27710
//    sub_82D65608(self = r3, multi_view = r4.u8) -> void
//
//    23/25 profile samples live in the 256-byte-strided visibility scatter loop:
//    hoists array & bitmap bases, merges 3 bit checks into (flags & 0xB0000000),
//    eliminates per-entry 8-byte stack lookup table, and prefetches 4 entries ahead.
// ---------------------------------------------------------------------------
inline void ConstruirMapaVisibilidad(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82D65608(ctx, base);
    return;
  }
  const uint64_t saved_lr = ctx.lr;
  const uint32_t self = ctx.r3.u32;
  const uint32_t flag = ctx.r4.u32;
  const uint32_t r1_orig = ctx.r1.u32;
  const uint32_t sp = r1_orig - 336u;
  E32(base, sp, r1_orig);
  ctx.r1.u32 = sp;

  if (L8(base, self + 20u) == 0u || L8(base, self + 21u) == 0u) {
    ctx.r4.u64 = L32(base, self + 12228u);
    ctx.r3.u64 = L32(base, self + 13844u);
    ctx.lr = FH1_ADDR(0x82D65648);
    __imp__sub_82D5C9D0(ctx, base);
  }

  if (static_cast<int32_t>(L32(base, self + 28u)) == -1) {
    ctx.r1.u32 = r1_orig;
    ctx.lr = saved_lr;
    return;
  }

  double f30 = 1.0;
  double f31 = 1.0;
  uint32_t f30_bits = 0x3F800000u;
  uint32_t f31_bits = 0x3F800000u;
  if (L8(base, self + 23u) != 0u || L8(base, self + 22u) != 0u) {
    f31 = 0.5;
    f30 = 2.0;
    f31_bits = 0x3F000000u;
    f30_bits = 0x40000000u;
  }

  const uint32_t bmp = L32(base, self + 8u);
  const uint32_t bmp_len = L32(base, self + 16u);
  if (UnaRegion(bmp, bmp_len)) [[likely]] {
    if (bmp_len) std::memset(Hp(base, bmp), 0, bmp_len);
  } else {
    ctx.r3.u64 = bmp;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = bmp_len;
    ctx.lr = FH1_ADDR(0x82D65698);
    rexcrt_memset(ctx, base);
  }

  const uint32_t tbl_hdr = L32(base, self + 13848u);
  const uint32_t count = L16(base, tbl_hdr + 4u);
  if (count != 0u) {
    const uint32_t arr = L32(base, tbl_hdr + 0u);
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t entry = arr + (i << 8);
      if (i + 4u < count) {
        __builtin_prefetch(Hp(base, entry + (4u << 8)), 0, 1);
      }
      const uint32_t flags = L32(base, entry + 12u);
      if ((flags & 0xB0000000u) != 0xB0000000u) continue;
      const uint32_t p0 = L32(base, entry + 0u);
      if (!p0) continue;
      const uint32_t p1 = L32(base, p0 + 16u);
      if (!p1) continue;
      const int32_t bit = static_cast<int32_t>(L32(base, p1 + 132u));
      const uint32_t byte_off = static_cast<uint32_t>(bit >> 3);
      *Hp(base, bmp + byte_off) |= static_cast<uint8_t>(1u << (bit & 7));
    }
  }

  auto load_store_f32 = [&](uint32_t dst_addr, uint32_t src_addr) {
    const float v = float(Lf32(base, src_addr));
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    E32(base, dst_addr, bits);
  };

  if ((flag & 0xFFu) != 0u) {
    uint32_t p = self + 13832u;
    for (uint32_t k = 0; k < 2u; ++k) {
      E32(base, p + 384u, f30_bits);
      E32(base, p + 388u, f31_bits);
      E32(base, p + 208u, self + 1440u);
      E32(base, p + 212u, self + 8096u);
      E32(base, p + 368u, 0xFFFFFFFFu);
      E32(base, p + 360u, self + 7584u);
      load_store_f32(p + 372u, self + 9296u);
      E8(base, p + 380u, L8(base, self + 9302u));
      E8(base, p + 381u, L8(base, L32(base, self + 0u) + 216u));
      E32(base, p + 348u, 0xFFFFFFFFu);
      load_store_f32(p + 376u, self + 9320u);
      E32(base, p + 352u, 0u);
      p += 344u;
      E32(base, p, 0u);
    }

    constexpr uint32_t kViewBucketTable = FH1_ADDR(0x82239998u);
    if (L32(base, self + 176u) > 0u) {
      uint32_t i = 0;
      do {
        const uint32_t val = L32(base, self + 48u + (i << 2));
        const uint32_t idx = L32(base, kViewBucketTable + (val << 2));
        const uint32_t dst = self + 14036u + idx * 344u;
        const uint32_t cnt = L32(base, dst + 140u);
        E32(base, dst + ((cnt + 3u) << 2), val);
        E32(base, dst + 140u, cnt + 1u);
        if (val == L32(base, self + 44u)) {
          E32(base, dst + 164u, val);
        }
        const int32_t sval = static_cast<int32_t>(val);
        if (sval >= 0 && sval <= 5) {
          if (static_cast<int32_t>(L32(base, dst + 144u)) == -1) {
            E32(base, dst + 144u, val);
            E32(base, dst + 148u, 1u);
          } else {
            E32(base, dst + 148u, L32(base, dst + 148u) + 1u);
          }
        }
        ++i;
      } while (i < L32(base, self + 176u));
    }

    for (uint32_t k = 0; k < 2u; ++k) {
      ctx.r3.u64 = self + 14372u + k * 344u;
      ctx.r4.u64 = 1u;
      ctx.lr = FH1_ADDR(0x82D65874);
      __imp__sub_82C00E50(ctx, base);
    }
    for (uint32_t k = 0; k < 2u; ++k) {
      ctx.r3.u64 = self + 14376u + k * 344u;
      ctx.r4.s64 = -1;
      ctx.lr = FH1_ADDR(0x82D65894);
      __imp__sub_823E91C0(ctx, base);
    }
  } else {
    E32(base, sp + 96u, self + 1440u);
    E32(base, sp + 100u, self + 8096u);
    E32(base, sp + 248u, self + 7584u);
    load_store_f32(sp + 260u, self + 9296u);
    E8(base, sp + 268u, L8(base, self + 9302u));
    E32(base, sp + 256u, L32(base, self + 44u));
    load_store_f32(sp + 264u, self + 9320u);
    E8(base, sp + 269u, L8(base, L32(base, self + 0u) + 216u));
    if (UnaRegion(sp + 104u, 128u) && UnaRegion(self + 48u, 128u)) [[likely]] {
      std::memcpy(Hp(base, sp + 104u), Hp(base, self + 48u), 128u);
    } else {
      ctx.r3.u64 = sp + 104u;
      ctx.r4.u64 = self + 48u;
      ctx.r5.u64 = 128u;
      ctx.lr = FH1_ADDR(0x82D658F8);
      __imp__sub_82A7DBB8(ctx, base);
    }
    E32(base, sp + 232u, L32(base, self + 176u));
    E32(base, sp + 236u, L32(base, self + 9376u));
    E32(base, sp + 240u, L32(base, self + 9380u));
    ctx.r3.u64 = self;
    ctx.r6.u64 = sp + 96u;
    ctx.f1.f64 = f30;
    ctx.f2.f64 = f31;
    ctx.lr = FH1_ADDR(0x82D65924);
    __imp__sub_82440CF8(ctx, base);
  }

  ctx.r1.u32 = r1_orig;
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 7. OBB local-space transform + clamp + world transform (sub_8243FF70)
//    Generated: generated/default/pinyon_shift_recomp.177.cpp:502-734
//    Inlines:   sub_8243FEE0 (pinyon_shift_recomp.4.cpp:255-340)
//    sub_8243FF70(obb = r3, in_pt = r4, out_pt = r5) -> r3 (0 or 1 clamped)
//
//    Eliminates guest stack frame, sub_8243FEE0 context spill/reload, and 6x
//    lvlx128/lvrx128 + VectorMaskL/R + vsldoi/vrlimi matrix-load shuffles.
// ---------------------------------------------------------------------------
inline void AcotarPuntoObb(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_8243FF70(ctx, base);
    return;
  }
  const uint32_t obb = ctx.r3.u32;
  const uint32_t in_pt = ctx.r4.u32;
  const uint32_t out_pt = ctx.r5.u32;
  __builtin_prefetch(Hp(base, obb), 0, 1);
  __builtin_prefetch(Hp(base, obb + 64u), 0, 1);

  // Step 1: exact inline of sub_8243FEE0 (world -> OBB local) in pure single-precision float.
  // Every operand is a finite/IEEE single loaded from f32, so std::fmaf is bit-exact to FmaddsSingle.
  const float tx = Lf32Raw(base, obb + 36u);
  const float ty = Lf32Raw(base, obb + 40u);
  const float tz = Lf32Raw(base, obb + 44u);
  const float dx = Lf32Raw(base, in_pt + 0u) - tx;
  const float dy = Lf32Raw(base, in_pt + 4u) - ty;
  const float dz = Lf32Raw(base, in_pt + 8u) - tz;

  const float m0 = Lf32Raw(base, obb + 0u);
  const float m1 = Lf32Raw(base, obb + 4u);
  const float m2 = Lf32Raw(base, obb + 8u);
  const float m3 = Lf32Raw(base, obb + 12u);
  const float m4 = Lf32Raw(base, obb + 16u);
  const float m5 = Lf32Raw(base, obb + 20u);
  const float m6 = Lf32Raw(base, obb + 24u);
  const float m7 = Lf32Raw(base, obb + 28u);
  const float m8 = Lf32Raw(base, obb + 32u);

  const float f3 = m4 * dy;
  const float f12_0 = m2 * dz;
  const float f13_0 = m7 * dy;
  const float f11_1 = std::fmaf(m3, dx, f3);
  const float f12_1 = std::fmaf(m1, dy, f12_0);
  const float f13_1 = std::fmaf(m6, dx, f13_0);
  float ly = std::fmaf(m5, dz, f11_1);
  float lx = std::fmaf(dx, m0, f12_1);
  float lz = std::fmaf(m8, dz, f13_1);

  // Step 2: clamp local coordinates to [-ext, +ext] (exact NaN/sign semantics).
  uint32_t clamped = 0;
  const float ex = Lf32Raw(base, obb + 48u);
  const float nex = NegBitsF(ex);
  if (lx < nex) {
    lx = nex;
    clamped = 1;
  } else if (lx > ex) {
    lx = ex;
    clamped = 1;
  }

  const float ey = Lf32Raw(base, obb + 52u);
  const float ney = NegBitsF(ey);
  if (ly < ney) {
    ly = ney;
    clamped = 1;
  } else if (ly > ey) {
    ly = ey;
    clamped = 1;
  }

  const float ez = Lf32Raw(base, obb + 56u);
  const float nez = NegBitsF(ez);
  if (lz < nez) {
    lz = nez;
    clamped = 1;
  }
  if (lz > ez) {
    lz = ez;
    clamped = 1;
  }

  if (clamped == 0) {
    ctx.r3.u64 = 0;
    return;
  }

  // Step 3: transform clamped local point back to world space via exact 3x vmaddfp.
  // Lane layout: [w, z, y, x] (PPC word 0 in lane 3).
  const simde__m128 row0 = simde_mm_set_ps(m0, m1, m2, 0.0f);
  const simde__m128 row1 = simde_mm_set_ps(m3, m4, m5, 0.0f);
  const simde__m128 row2 = simde_mm_set_ps(m6, m7, m8, 0.0f);
  const simde__m128 trans = simde_mm_set_ps(tx, ty, tz, 1.0f);

  const simde__m128 vx = simde_mm_set1_ps(lx);
  const simde__m128 vy = simde_mm_set1_ps(ly);
  const simde__m128 vz = simde_mm_set1_ps(lz);

  simde__m128 acc = simde_mm_fmadd_ps(row2, vz, trans);
  acc = simde_mm_fmadd_ps(vy, row1, acc);
  const simde__m128 res = simde_mm_fmadd_ps(vx, row0, acc);

  StoreV(Hp(base, out_pt & ~0xFu), res);
  ctx.r3.u64 = 1;
}

// Bit-exact stationary predicate for sub_82526248:
//   f11 = *(f32*)(obj + 168); f12 = *(f32*)(obj + 164);
//   if (f11 == f12) && !(fabs(*(f32*)(obj + 160)) > 0x3F1A36E2E0000000) -> early exit.
// Preserves IEEE NaN semantics: NaN at +164/+168 makes (f11 == f12) false (slow path);
// NaN at +160 makes (abs_f0 > kEps) false -> !(false) == true (early exit, matching ble cr6).
inline bool EsObjetoEstacionario(uint8_t* base, uint32_t obj) {
  const double f11 = Lf32(base, obj + 168u);
  const double f12 = Lf32(base, obj + 164u);
  if (f11 != f12) [[unlikely]] return false;
  constexpr double kEps = std::bit_cast<double>(UINT64_C(0x3F1A36E2E0000000));
  const double abs_f0 = std::fabs(Lf32(base, obj + 160u));
  return !(abs_f0 > kEps);
}

// Bit-exact MSVC std::_Tree::_Inc (sub_82CD08C8):
//   node layout: +0 _Left, +4 _Parent, +8 _Right, +45 _Isnil.
inline uint32_t AvanzarNodoRb(uint8_t* base, uint32_t nodo) {
  if (L8(base, nodo + 45u) != 0) [[unlikely]] return nodo;
  uint32_t der = L32(base, nodo + 8u);
  if (L8(base, der + 45u) == 0) {
    uint32_t izq = L32(base, der + 0u);
    while (L8(base, izq + 45u) == 0) {
      der = izq;
      izq = L32(base, izq + 0u);
    }
    return der;
  }
  uint32_t padre = L32(base, nodo + 4u);
  while (L8(base, padre + 45u) == 0 && nodo == L32(base, padre + 8u)) {
    nodo = padre;
    padre = L32(base, padre + 4u);
  }
  return padre;
}

// -----------------------------------------------------------------------------
// 8. sub_82526248: World-prop update fast stationary exit (3.7% of Main)
// -----------------------------------------------------------------------------
// Avoids loading/spilling 28 PPCContext SIMD vectors and pushing a 352B stack
// frame when the prop is stationary (95%+ of calls).
inline void ActualizarObjetoRapido(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82526248(ctx, base);
    return;
  }
  if (EsObjetoEstacionario(base, ctx.r3.u32)) [[likely]] return;
  __imp__sub_82526248(ctx, base);
}

// -----------------------------------------------------------------------------
// 9. sub_825265B0: World-prop RB-tree update loop (8.5% of Main combined)
// -----------------------------------------------------------------------------
// Walks the RB-tree in native registers, inlining the stationary check and
// overlapping the L2/DRAM fetch of obj+160..168 with the RB-tree pointer chase.
// Falls back to __imp__sub_82526248 only for moving objects and re-advances the
// iterator afterwards so any hypothetical tree mutation stays exact.
inline void ActualizarArbolObjetos(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_825265B0(ctx, base);
    return;
  }
  const uint32_t arbol = ctx.r3.u32;
  const double dt = ctx.f1.f64;
  uint32_t fin = L32(base, arbol + 4u);
  uint32_t nodo = L32(base, fin + 0u);
  const uint64_t saved_lr = ctx.lr;
  const uint32_t saved_r1 = ctx.r1.u32;

  while (nodo != fin) {
    const uint32_t obj = L32(base, nodo + 40u);
    if (obj >= 0x10000u) [[likely]] {
      __builtin_prefetch(Hp(base, obj + 160u), 0, 0);
    }
    const uint32_t siguiente = AvanzarNodoRb(base, nodo);
    if (siguiente != fin) [[likely]] {
      __builtin_prefetch(Hp(base, siguiente), 0, 0);
    }
    if (EsObjetoEstacionario(base, obj)) [[likely]] {
      nodo = siguiente;
      continue;
    }
    ctx.r1.u32 = saved_r1 - 112u;
    ctx.r3.u64 = obj;
    ctx.f1.f64 = dt;
    ctx.lr = FH1_ADDR(0x825265E8u);
    __imp__sub_82526248(ctx, base);
    ctx.r1.u32 = saved_r1;
    fin = L32(base, arbol + 4u);
    nodo = AvanzarNodoRb(base, nodo);
  }
  ctx.lr = saved_lr;
}

inline simde__m128i VselI(simde__m128i mask, simde__m128i a, simde__m128i b) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return simde__m128i_from_neon_u8(
      vbslq_u8(simde__m128i_to_neon_u8(mask), simde__m128i_to_neon_u8(b), simde__m128i_to_neon_u8(a)));
#else
  return simde_mm_or_si128(simde_mm_andnot_si128(mask, a), simde_mm_and_si128(mask, b));
#endif
}

// -----------------------------------------------------------------------------
// 10. sub_824415F0: AABB-vs-Point squared-distance radius-list check
//     Generated: generated/default/pinyon_shift_recomp.30.cpp:433-549
//     sub_824415F0(obj = r3, point_vec4 = r4) -> r3 (L8(0x832B9CC4) hit / L8(0x832B9CC5) miss)
//
//     Eliminates REX_LOOP_BARRIER() per-iteration base-pointer & -16(r1) stack
//     reloads, skips SIMD work on count == 0, and prefetches 4 entries ahead.
// -----------------------------------------------------------------------------
inline void PruebaDistanciaAabbLista(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_824415F0(ctx, base);
    return;
  }
  const uint32_t obj = ctx.r3.u32;
  const uint32_t aabb = L32(base, obj + 4u);
  if (aabb == 0u) {
    ctx.r3.u64 = L8(base, FH1_ADDR(0x832B9CC5u));
    return;
  }
  const uint32_t lista = L32(base, obj + 124u);
  if (lista == 0u) {
    ctx.r3.u64 = L8(base, FH1_ADDR(0x832B9CC5u));
    return;
  }
  const uint32_t count = L32(base, lista + 12u);
  if (count == 0u) {
    ctx.r3.u64 = L8(base, FH1_ADDR(0x832B9CC5u));
    return;
  }
  const simde__m128 pt = LoadV(Hp(base, ctx.r4.u32 & ~0xFu));
  const simde__m128 bmax = LoadV(Hp(base, (aabb + 32u) & ~0xFu));
  const simde__m128 bmin = LoadV(Hp(base, (aabb + 16u) & ~0xFu));
  const simde__m128 clamped =
      rex::ppc::simde_mm_vmaxfp(bmin, rex::ppc::simde_mm_vminfp(bmax, pt));
  const simde__m128 diff = simde_mm_sub_ps(clamped, pt);
  const simde__m128 sum = rex::ppc::simde_mm_vmsum3fp128(diff, diff);
  const double d2 = double(simde_mm_cvtss_f32(sum));

  const uint32_t arr = L32(base, lista + 0u);
  uint32_t entry = arr;
  for (uint32_t i = 0; i < count; ++i, entry += 92u) {
    if (i + 4u < count) {
      __builtin_prefetch(Hp(base, entry + 4u * 92u + 60u), 0, 1);
    }
    const double rad = Lf32(base, entry + 60u);
    const double rad2 = double(float(rad * rad));
    // Matches PPC `fcmpu cr6, f0, f13; ble cr6, hit` (!cr6.gt): true on d2 <= rad2 OR NaN.
    if (!(d2 > rad2)) {
      ctx.r3.u64 = L8(base, FH1_ADDR(0x832B9CC4u));
      return;
    }
  }
  ctx.r3.u64 = L8(base, FH1_ADDR(0x832B9CC5u));
}

// -----------------------------------------------------------------------------
// 11. sub_8243FA20: 6+2 plane frustum-vs-AABB classifier
//     Generated: generated/default/pinyon_shift_recomp.115.cpp:277-763
//     sub_8243FA20(planes6 = r3, extra2 = r4, mode = r5, out_flags = r7, v1, v2) -> r3 (0/1/2)
//
//     Pre-multiplies v1/v2 by sign mask (0x832AF770) with w=1.0f once, early-outs on
//     any outside plane (d_hi > 0), skips d_lo once straddling (acc == 1), and avoids
//     all guest stack round-trips.
// -----------------------------------------------------------------------------
inline void ClasificarFrustumAabb8(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t planes = ctx.r3.u32 & ~0xFu;
  const simde__m128 sign = LoadV(Hp(base, FH1_ADDR(0x832AF770u)));
  const simde__m128 ones = simde_mm_set1_ps(1.0f);
  const simde__m128 zero = simde_mm_setzero_ps();
  const simde__m128 v1 = simde_mm_load_ps(ctx.v1.f32);
  const simde__m128 v2 = simde_mm_load_ps(ctx.v2.f32);
  const simde__m128i a_i = simde_mm_castps_si128(simde_mm_blend_ps(ones, simde_mm_mul_ps(v1, sign), 14));
  const simde__m128i b_i = simde_mm_castps_si128(simde_mm_blend_ps(ones, simde_mm_mul_ps(v2, sign), 14));

  uint32_t acc = 0;
  const uint8_t* const pbase = Hp(base, planes);
  for (uint32_t k = 0; k < 6u; ++k) {
    const simde__m128 p = LoadV(pbase + (k << 4));
    const simde__m128i m = simde_mm_castps_si128(simde_mm_cmpge_ps(simde_mm_mul_ps(p, sign), zero));
    const simde__m128 q_hi = simde_mm_castsi128_ps(VselI(m, b_i, a_i));
    if (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_hi)) > 0.0f) {
      ctx.r3.s64 = 0;
      return;
    }
    if (acc == 0u) {
      const simde__m128 q_lo = simde_mm_castsi128_ps(VselI(m, a_i, b_i));
      if (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_lo)) >= 0.0f) {
        acc = 1u;
      }
    }
  }

  ctx.r3.s64 = (acc == 1u) ? 1 : 2;

  auto test_extra = [&](uint32_t addr) -> uint32_t {
    const simde__m128 p = LoadV(Hp(base, addr));
    const simde__m128i m = simde_mm_castps_si128(simde_mm_cmpge_ps(simde_mm_mul_ps(p, sign), zero));
    const simde__m128 q_hi = simde_mm_castsi128_ps(VselI(m, b_i, a_i));
    if (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_hi)) > 0.0f) {
      return 3u;
    }
    const simde__m128 q_lo = simde_mm_castsi128_ps(VselI(m, a_i, b_i));
    return (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_lo)) >= 0.0f) ? 1u : 0u;
  };

  const uint32_t extra = ctx.r4.u32 & ~0xFu;
  const uint32_t r10 = test_extra(extra);
  uint32_t out_flags = 0;
  if (r10 == 3u) {
    out_flags = 2u;
  } else if (ctx.r5.s32 == 1) {
    out_flags = (r10 == 0u) ? 8u : 0u;
  } else {
    const uint32_t r11 = test_extra(extra + 16u);
    if (r11 == 0u) {
      out_flags = 32u;
    } else {
      const uint32_t v = ((r11 == 1u) ? 32u : 0u) | ((r10 == 1u) ? 2u : 0u) | 8u;
      out_flags = (v == 42u) ? 0u : v;
    }
  }
  E32(base, ctx.r7.u32, out_flags);
}

// -----------------------------------------------------------------------------
// 12. sub_82441048: 6-plane frustum-vs-AABB classifier
//     Generated: generated/default/pinyon_shift_recomp.247.cpp:303-670
//     sub_82441048(planes6 = r3, v1, v2) -> r3 (0 outside / 1 intersect / 2 inside)
// -----------------------------------------------------------------------------
inline void ClasificarFrustumAabb6(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t planes = ctx.r3.u32 & ~0xFu;
  const simde__m128 sign = LoadV(Hp(base, FH1_ADDR(0x832AF770u)));
  const simde__m128 ones = simde_mm_set1_ps(1.0f);
  const simde__m128 zero = simde_mm_setzero_ps();
  const simde__m128 v1 = simde_mm_load_ps(ctx.v1.f32);
  const simde__m128 v2 = simde_mm_load_ps(ctx.v2.f32);
  const simde__m128i a_i = simde_mm_castps_si128(simde_mm_blend_ps(ones, simde_mm_mul_ps(v1, sign), 14));
  const simde__m128i b_i = simde_mm_castps_si128(simde_mm_blend_ps(ones, simde_mm_mul_ps(v2, sign), 14));

  uint32_t acc = 0;
  const uint8_t* const pbase = Hp(base, planes);
  for (uint32_t k = 0; k < 6u; ++k) {
    const simde__m128 p = LoadV(pbase + (k << 4));
    const simde__m128i m = simde_mm_castps_si128(simde_mm_cmpge_ps(simde_mm_mul_ps(p, sign), zero));
    const simde__m128 q_hi = simde_mm_castsi128_ps(VselI(m, b_i, a_i));
    if (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_hi)) > 0.0f) {
      ctx.r3.s64 = 0;
      return;
    }
    if (acc == 0u) {
      const simde__m128 q_lo = simde_mm_castsi128_ps(VselI(m, a_i, b_i));
      if (simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(p, q_lo)) >= 0.0f) {
        acc = 1u;
      }
    }
  }
  ctx.r3.s64 = (acc == 1u) ? 1 : 2;
}

// -----------------------------------------------------------------------------
// 13. sub_824416C8: 16-byte vector copy from *(r4 + 16) + 192 -> r3
//     Generated: generated/default/pinyon_shift_recomp.61.cpp:322-338 (17 lines, pure leaf)
//     Eliminates double REX_BSWAP128 on lvx128 + stvx128.
// -----------------------------------------------------------------------------
inline void CopiarVec16Nodo(PPCContext& ctx, uint8_t* base) {
  const uint32_t r11 = L32(base, ctx.r4.u32 + 16u);
  ctx.r10.s64 = 192;
  const uint32_t src = (r11 + 192u) & ~0xFu;
  const uint32_t dst = ctx.r3.u32 & ~0xFu;
  if (!UnaRegion(src, 16u) || !UnaRegion(dst, 16u)) [[unlikely]] {
    __imp__sub_824416C8(ctx, base);
    return;
  }
  std::memmove(Hp(base, dst), Hp(base, src), 16u);
}

// -----------------------------------------------------------------------------
// 14. sub_8245BFE0: Pack/clamp render-node attributes & broadcast 4x byte mask
//     Generated: generated/default/pinyon_shift_recomp.26.cpp:623-900 (278 lines, pure leaf)
//     Eliminates guest stack roundtrips and redundant BE/LE conversions.
// -----------------------------------------------------------------------------
inline void EmpaquetarNodoRender(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode() || (ctx.r1.u32 & 0xFu) != 0u) [[unlikely]] {
    __imp__sub_8245BFE0(ctx, base);
    return;
  }
  if (ctx.r4.s32 == -1) {
    return;
  }
  const uint32_t r11 = L32(base, ctx.r3.u32 + 8u) + static_cast<uint32_t>(ctx.r4.u32 * 240u);
  // The caller goes through some 300 of these in order (every step 240 bytes in the census trace): the lines read, two ahead.
  __builtin_prefetch(Hp(base, r11 + 480u + 116u), 1, 3);
  __builtin_prefetch(Hp(base, r11 + 480u + 176u), 1, 3);
  __builtin_prefetch(Hp(base, r11 + 480u + 224u), 1, 3);
  if (L32(base, r11 + 224u) == 0u) {
    return;
  }

  // Store f1 to r11 + 216 (big-endian float32).
  {
    const float f1s = float(ctx.f1.f64);
    uint32_t bits;
    std::memcpy(&bits, &f1s, 4);
    E32(base, r11 + 216u, bits);
  }

  // Build v60 = {v2.f32[3], v2.f32[2], v2.f32[1], float(f1 * 0.5)} (matching stack shuffle).
  const float f0s = float(ctx.f1.f64 * 0.5);
  const simde__m128 v60 = simde_mm_set_ps(f0s, ctx.v2.f32[1], ctx.v2.f32[2], ctx.v2.f32[3]);
  const simde__m128 neg_one = simde_mm_set1_ps(-1.0f);
  const simde__m128 pos_one = simde_mm_set1_ps(1.0f);
  const simde__m128 scale = LoadV(Hp(base, FH1_ADDR(0x8223A6E0u)));  // {127.0f, 127.0f, 127.0f, 127.0f}

  const simde__m128 clamped =
      rex::ppc::simde_mm_vminfp(pos_one, rex::ppc::simde_mm_vmaxfp(neg_one, v60));
  const simde__m128 rounded = simde_mm_round_ps(
      simde_mm_mul_ps(clamped, scale), SIMDE_MM_FROUND_TO_NEAREST_INT | SIMDE_MM_FROUND_NO_EXC);
  const simde__m128i i32 = rex::ppc::simde_mm_vctsxs(rounded);
  const simde__m128i i16 = simde_mm_packs_epi32(i32, i32);
  const simde__m128i i8 = simde_mm_packs_epi16(i16, i16);
  const simde__m128i splat = simde_mm_shuffle_epi32(i8, 0xFF);
  const uint32_t packed = static_cast<uint32_t>(simde_mm_extract_epi32(splat, 3));
  const uint8_t b0 = static_cast<uint8_t>((packed >> 24) & 0xFFu);
  const uint8_t b1 = static_cast<uint8_t>((packed >> 16) & 0xFFu);
  const uint8_t b2 = static_cast<uint8_t>((packed >> 8) & 0xFFu);
  const uint8_t b3 = static_cast<uint8_t>(packed & 0xFFu);

  // Store v1 at (r11 + 192) & ~0xF (big-endian 16 bytes).
  StoreV(Hp(base, (r11 + 192u) & ~0xFu), simde_mm_load_ps(ctx.v1.f32));

  // Broadcast {v1.f32[3], v1.f32[2], v1.f32[1], w3} and packed bytes {b0, b1, b2, b3} to 3 slots.
  // Slot 0 uses 1.0f; slots 1 and 2 overwrite -36(r1) with f120*f116 and f180*f176 respectively.
  uint32_t w0, w1, w2;
  std::memcpy(&w0, &ctx.v1.f32[3], 4);
  std::memcpy(&w1, &ctx.v1.f32[2], 4);
  std::memcpy(&w2, &ctx.v1.f32[1], 4);
  const float p1 = Lf32Raw(base, r11 + 120u) * Lf32Raw(base, r11 + 116u);
  const float p2 = Lf32Raw(base, r11 + 180u) * Lf32Raw(base, r11 + 176u);
  uint32_t w3_1, w3_2;
  std::memcpy(&w3_1, &p1, 4);
  std::memcpy(&w3_2, &p2, 4);
  const uint32_t w3s[3] = {0x3F800000u, w3_1, w3_2};
  const uint32_t offs[3] = {16u, 76u, 136u};

  for (int s = 0; s < 3; ++s) {
    const uint32_t off = offs[s];
    E32(base, r11 + off + 0u, w0);
    E32(base, r11 + off + 4u, w1);
    E32(base, r11 + off + 8u, w2);
    E32(base, r11 + off + 12u, w3s[s]);
    E8(base, r11 + off + 20u, b0);
    E8(base, r11 + off + 21u, b1);
    E8(base, r11 + off + 22u, b2);
    E8(base, r11 + off + 23u, b3);
  }
}

}  // namespace fh1::d3d_registros
