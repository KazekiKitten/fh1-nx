// FH1-nx: FMOD's SFX reverb, sub_8300D580, written by hand (porting guide 9, optimising-functions.md section 6).
//
// Header only: the hook (fh1_reverb_nativo.cpp) and the host test (tools/reverb_test) include it. The test runs it
// against the generated copy of the function on random states and compares every byte it can write.
//
// WHAT IT IS (from the listing; the caller is sub_82FBE8xx, the DSP unit's process callback)
//   sub_8300D580(S = r3, in = r4, out = r5, channels = r6, frames = r7, mask = r10 low 16 bits, dry = f2):
//   1. a tiny offset added to the input (+/- by frame, or by a 6/8-channel VMX pattern) against denormals;
//   2. sub_8300C100(S, frames, channels, in) mixes the input down to mono at S+4;
//   3. the delay lengths and parameters of this block are latched: a changed one sets a flag and keeps its old value,
//      and the sample loop ramps from the old to the new one over the block (old*(N-n) + new*n) / N;
//   4. per frame: two one-pole low passes and an optional biquad on the mono input, written into the pre-delay line
//      (S+1084); the early tap and two allpasses feed an 8-tap line (S+1296); 8 delay lines (S+724) are read,
//      filtered by one-pole low passes (state at [S+500]), mixed by a 4x4 rotation pair (VMX, out at [S+504]) and
//      fed back; each channel whose mask bit is set gets its taps and delay outputs, plus dry * input.
//   The original keeps every field of S in guest memory and reads it back each frame: about 600 PPC instructions a
//   frame with volatile byte-swapped loads, 19 % of FMOD's mixer thread on the console (2026-10-27 profile).
//
// OPTIMISATIONS
//   - S's fields used per frame (positions, masks, coefficients, flags, filter states) and the two small arrays at
//     [S+500] and [S+504] are host locals for the whole block, stored once at its end.
//   - Guest accesses are plain (not volatile) byte-swapped loads and stores; nothing goes through ctx.
//   - The channel loop's 8 / channels and its line bookkeeping are computed without the guest stack.
//
// AUDIT (what makes it observably identical to the copy)
//   - The same arithmetic in the same order: every fmuls/fadds/fsubs/fdivs is a float operation (exact: the copy's
//     double operation of two floats rounded to float gives the same bits); each fmadds/fnmsubs uses the form the
//     generated code uses at that instruction, a float fma or a double fma rounded to float (they can differ); the
//     six vmaddfp go through simde_mm_fmadd_ps as in the generated code. FPCR.FZ is off throughout (fixed FP mode,
//     ppc_fixed_fp_mode, which this requires; otherwise the copy runs). The file is built with -ffp-contract=off.
//   - The delay buffers, the input, the output and the mono buffer stay in guest memory and are read and written in
//     the copy's order, so it does not matter whether they overlap one another. What is cached must not overlap
//     anything: S's 1452 bytes and the two arrays are checked against every buffer before the first write, and an
//     overlap, a misaligned vector array or input, a line count over 8, or a range across 0xE0000000 runs the copy.
//   - Not reproduced: the copy's guest stack frame (dead below r1 on return) and the volatile registers it leaves
//     (its only caller sets r3 = 0 after the call and reads nothing else); the nonvolatile ones and lr are the
//     entry values, as in the copy. NaN payloads: both use the compiler's operand order for commutative operations.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include <simde/x86/fma.h>
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#include <rex/ppc/context.h>
#include <rex/ppc/fma_single.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_8300C100);

namespace fh1::reverb {

constexpr uint32_t kTamEstado = 1452;  // the bytes of S the function reads or writes (S+4 .. S+1451)

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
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
inline float Lf(uint8_t* base, uint32_t a) {
  const uint32_t v = L32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void Ef(uint8_t* base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  E32(base, a, v);
}
inline uint8_t L8(uint8_t* base, uint32_t a) { return *Hp(base, a); }
inline void E8(uint8_t* base, uint32_t a, uint8_t v) { *Hp(base, a) = v; }

// Direct host-pointer BE loads/stores for buffers already proven by Rangos_ not to cross 0xE0000000.
inline uint32_t L32p(const uint8_t* p, uint32_t idx) {
  uint32_t v;
  std::memcpy(&v, p + (size_t(idx) << 2), 4);
  return __builtin_bswap32(v);
}
inline void E32p(uint8_t* p, uint32_t idx, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p + (size_t(idx) << 2), &v, 4);
}
inline float Lfp(const uint8_t* p, uint32_t idx) {
  const uint32_t v = L32p(p, idx);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void Efp(uint8_t* p, uint32_t idx, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  E32p(p, idx, v);
}
inline uint32_t L32o(const uint8_t* p, uint32_t byte_off) {
  uint32_t v;
  std::memcpy(&v, p + byte_off, 4);
  return __builtin_bswap32(v);
}
inline void E32o(uint8_t* p, uint32_t byte_off, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p + byte_off, &v, 4);
}
inline float Lfo(const uint8_t* p, uint32_t byte_off) {
  const uint32_t v = L32o(p, byte_off);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void Efo(uint8_t* p, uint32_t byte_off, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  E32o(p, byte_off, v);
}

// Load 4 big-endian floats in PPC VMX lane order ([lane3=w0, lane2=w1, lane1=w2, lane0=w3]) for vmsum4fp128.
inline simde__m128 LoadVBe(const uint8_t* p) {
#if defined(__aarch64__) || defined(_M_ARM64)
  const uint8x16_t raw = vld1q_u8(p);
  const uint8x16_t rev64 = vrev64q_u8(raw);
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vextq_u8(rev64, rev64, 8)));
#else
  return simde_mm_set_ps(Lfp(p, 0), Lfp(p, 1), Lfp(p, 2), Lfp(p, 3));
#endif
}

#if defined(__aarch64__) || defined(_M_ARM64)
// Load/store 4 big-endian floats preserving natural lane order ([lane0=w0 .. lane3=w3]).
inline float32x4_t LoadF32x4Be(const uint8_t* p) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
}
inline void StoreF32x4Be(uint8_t* p, float32x4_t v) {
  vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v)));
}
#endif

// fmadds matching REX_FMADDS / REX_FMADDS_KNOWN in the generated code.
inline float FmaD(float a, float b, float c) {
#if defined(REX_FMADDS_DOUBLE_ROUNDING)
  return float(std::fma(double(a), double(b), double(c)));
#else
  return std::fmaf(a, b, c);
#endif
}
// A latched value's ramp at frame n of N: (old * (N - n) + n * new) / N, as the copy rounds it.
inline float Rampa(float viejo, float nuevo, float n, float resto, float inv) {
  const float t = n * nuevo;
  return std::fma(viejo, resto, t) * inv;
}

// The guest ranges the function touches. [0..3] are cached (S's two field blocks, [S+500], [S+504]); the rest stay
// in guest memory. S is two blocks, not one: the function never touches S+244 .. S+499 but for the two pointers, and
// FMOD places the [S+500] and [S+504] arrays there (S+0x198 and S+0xF8 on the console, 2026-10-27), so one block
// from S+4 to S+1451 overlapped them and every call was declined.
inline constexpr int kCacheados = 4;
inline constexpr uint32_t kCampos1 = 4, kFinCampos1 = 244;    // S+4 .. S+243: up to the [S+212] array of 8
inline constexpr uint32_t kCampos2 = 500, kFinCampos2 = 1452;  // S+500 .. S+1451
struct Rangos {
  static constexpr int kMax = kCacheados + 12 + 3;
  uint32_t dir[kMax];
  uint64_t bytes[kMax];
  int n = 0;
  const char* motivo = nullptr;  // why Rangos_ declined, for the log
  int a = -1, b = -1;            // the ranges it names
  void Poner(uint32_t a, uint64_t b) {
    dir[n] = a;
    bytes[n] = b;
    ++n;
  }
};

// Fills the ranges and says whether the native may run (it writes nothing).
inline bool Rangos_(PPCContext& ctx, uint8_t* base, Rangos& r) {
  const uint32_t s = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32;
  const int32_t canales = ctx.r6.s32;
  const uint32_t marcos = ctx.r7.u32;
  if (s == 0 || uint64_t(s) + kTamEstado > fh1::kFinLlano) {
    return r.motivo = "S null or in the views of physical memory", false;
  }
  const uint32_t p500 = L32(base, s + 500), p504 = L32(base, s + 504);
  if ((p500 | p504) & 0xF) return r.motivo = "[S+500] or [S+504] not 16-byte aligned", false;
  if ((canales == 6 || canales == 8) && (in & 0xF)) return r.motivo = "6/8-channel input not 16-byte aligned", false;
  if (int32_t(L32(base, s + 720)) > 8) return r.motivo = "more than 8 lines", false;
  r.Poner(s + kCampos1, kFinCampos1 - kCampos1);
  r.Poner(s + kCampos2, kFinCampos2 - kCampos2);
  r.Poner(p500, 32);
  r.Poner(p504, 96);
  auto linea = [&](uint32_t puntero, uint32_t mascara) {
    r.Poner(L32(base, s + puntero), (uint64_t(L32(base, s + mascara)) + 1) * 4);
  };
  linea(1084, 1216);
  linea(1296, 1360);
  linea(1396, 1428);
  linea(1400, 1432);
  for (uint32_t j = 0; j < 8; ++j) linea(724 + 4 * j, 924 + 4 * j);
  const uint64_t muestras = canales > 0 ? uint64_t(marcos) * uint64_t(canales) * 4 : 0;
  r.Poner(L32(base, s + 4), uint64_t(marcos) * 4);
  r.Poner(in, muestras);
  r.Poner(out, muestras);
  for (int i = 0; i < r.n; ++i) {
    const uint64_t fin = uint64_t(r.dir[i]) + r.bytes[i];
    if (r.bytes[i] == 0) continue;
    if (fin > 0x100000000ull ||
        rex::memory::detail::PhysicalHostOffset(r.dir[i]) !=
            rex::memory::detail::PhysicalHostOffset(uint32_t(fin - 1))) {
      r.a = i;
      return r.motivo = "a range past 4 GB or across two views", false;
    }
  }
  for (int i = 0; i < kCacheados; ++i) {
    for (int k = 0; k < r.n; ++k) {
      if (k == i || r.bytes[i] == 0 || r.bytes[k] == 0) continue;
      const uint64_t a0 = r.dir[i], a1 = a0 + r.bytes[i], b0 = r.dir[k], b1 = b0 + r.bytes[k];
      if (a0 < b1 && b0 < a1) {
        r.a = i;
        r.b = k;
        return r.motivo = "a cached range overlaps another", false;
      }
    }
  }
  return true;
}

// The function. The caller has checked fixed FP mode and Rangos_.
inline void Procesar(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint32_t s = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32;
  const int32_t canales = ctx.r6.s32;
  const uint32_t marcos = ctx.r7.u32;
  const uint32_t mascara_canales = ctx.r10.u32 & 0xFFFF;
  const double seco = ctx.f2.f64;
  const float inv = 1.0f / float(marcos);
  uint8_t* const sp = Hp(base, s);
  uint8_t* const in_p = (canales > 0 && marcos > 0) ? Hp(base, in) : nullptr;
  uint8_t* const out_p = (canales > 0 && marcos > 0) ? Hp(base, out) : nullptr;

  // 1. The input's offset.
  if (canales == 6 || canales == 8) {
    const uint32_t grupos = marcos >> 2;
#if defined(__aarch64__) || defined(_M_ARM64)
    if (canales == 6) {
      const float32x4_t k0 = LoadF32x4Be(Hp(base, FH1_ADDR(0x8227EBC0u)));
      const float32x4_t k1 = LoadF32x4Be(Hp(base, FH1_ADDR(0x8227EBD0u)));
      const float32x4_t k2 = LoadF32x4Be(Hp(base, FH1_ADDR(0x8227EBB0u)));
      for (uint32_t g = 0; g < grupos; ++g) {
        uint8_t* const gp = in_p + size_t(g) * 96u;
        StoreF32x4Be(gp + 0u, vaddq_f32(LoadF32x4Be(gp + 0u), k0));
        StoreF32x4Be(gp + 16u, vaddq_f32(LoadF32x4Be(gp + 16u), k1));
        StoreF32x4Be(gp + 32u, vaddq_f32(LoadF32x4Be(gp + 32u), k2));
        StoreF32x4Be(gp + 48u, vaddq_f32(LoadF32x4Be(gp + 48u), k0));
        StoreF32x4Be(gp + 64u, vaddq_f32(LoadF32x4Be(gp + 64u), k1));
        StoreF32x4Be(gp + 80u, vaddq_f32(LoadF32x4Be(gp + 80u), k2));
      }
    } else {
      const float32x4_t k0 = LoadF32x4Be(Hp(base, FH1_ADDR(0x8227EBC0u)));
      const float32x4_t k1 = LoadF32x4Be(Hp(base, FH1_ADDR(0x8227EBB0u)));
      for (uint32_t g = 0; g < grupos; ++g) {
        uint8_t* const gp = in_p + size_t(g) * 128u;
        StoreF32x4Be(gp + 0u, vaddq_f32(LoadF32x4Be(gp + 0u), k0));
        StoreF32x4Be(gp + 16u, vaddq_f32(LoadF32x4Be(gp + 16u), k0));
        StoreF32x4Be(gp + 32u, vaddq_f32(LoadF32x4Be(gp + 32u), k1));
        StoreF32x4Be(gp + 48u, vaddq_f32(LoadF32x4Be(gp + 48u), k1));
        StoreF32x4Be(gp + 64u, vaddq_f32(LoadF32x4Be(gp + 64u), k0));
        StoreF32x4Be(gp + 80u, vaddq_f32(LoadF32x4Be(gp + 80u), k0));
        StoreF32x4Be(gp + 96u, vaddq_f32(LoadF32x4Be(gp + 96u), k1));
        StoreF32x4Be(gp + 112u, vaddq_f32(LoadF32x4Be(gp + 112u), k1));
      }
    }
#else
    float k[12];
    const uint32_t orden6[3] = {FH1_ADDR(0x8227EBC0), FH1_ADDR(0x8227EBD0), FH1_ADDR(0x8227EBB0)};
    const uint32_t orden8[2] = {FH1_ADDR(0x8227EBC0), FH1_ADDR(0x8227EBB0)};
    const uint32_t palabras = canales == 6 ? 24 : 32;
    if (canales == 6) {
      for (int v = 0; v < 3; ++v)
        for (int w = 0; w < 4; ++w) k[v * 4 + w] = Lf(base, orden6[v] + 4 * w);
    } else {
      for (int v = 0; v < 2; ++v)
        for (int w = 0; w < 4; ++w) k[v * 4 + w] = Lf(base, orden8[v] + 4 * w);
    }
    for (uint32_t g = 0; g < grupos; ++g) {
      const uint32_t base_idx = g * palabras;
      for (uint32_t w = 0; w < palabras; ++w) {
        const float c = canales == 6 ? k[w % 12] : k[((w >> 3) & 1) * 4 + (w & 3)];
        Efp(in_p, base_idx + w, Lfp(in_p, base_idx + w) + c);
      }
    }
#endif
  } else if (canales > 0) {
    const float k = 1.0000000036274937e-15f;  // the float at 0x8227EBA8 (0x26901D7D), folded as the copy does
    const uint32_t paso_idx = uint32_t(canales) * 2;
    for (int32_t c = 0; c < canales; ++c) {
      if (marcos != 0) {
        uint32_t idx = uint32_t(c);
        for (uint32_t i = 0, n = ((marcos - 1) >> 1) + 1; i < n; ++i, idx += paso_idx)
          Efp(in_p, idx, Lfp(in_p, idx) + k);
      }
      if (marcos > 1) {
        uint32_t idx = uint32_t(c) + uint32_t(canales);
        for (uint32_t i = 0, n = ((marcos - 2) >> 1) + 1; i < n; ++i, idx += paso_idx)
          Efp(in_p, idx, Lfp(in_p, idx) - k);
      }
    }
  }

  // 2. The mono downmix (bit-exact inline of sub_8300C100, fallback only if mono overlaps in).
  {
    const uint32_t mono_addr = L32o(sp, 4);
    uint8_t* const mono_w = Hp(base, mono_addr);
    const uint64_t muestras = canales > 0 ? uint64_t(marcos) * uint64_t(canales) * 4ull : 0ull;
    const bool mono_overlap = (canales != 1) && (muestras != 0) && (marcos != 0) &&
                              (uint64_t(mono_addr) < uint64_t(in) + muestras) &&
                              (uint64_t(in) < uint64_t(mono_addr) + uint64_t(marcos) * 4ull);
    if (mono_overlap) [[unlikely]] {
      const PPCRegister r1 = ctx.r1, r3 = ctx.r3, r4 = ctx.r4, r6 = ctx.r6, r7 = ctx.r7;
      const uint64_t lr = ctx.lr;
      const uint32_t marco = r1.u32 - 512;
      E32(base, marco, r1.u32);
      ctx.r1.u32 = marco;
      ctx.r3 = r3;
      ctx.r4 = r7;
      ctx.r5 = r6;
      ctx.r6 = r4;
      ctx.lr = FH1_ADDR(0x8300D7F0);
      __imp__sub_8300C100(ctx, base);
      ctx.r1 = r1;
      ctx.lr = lr;
      ctx.r12.u64 = lr;
    } else if (canales == 1) {
      if (marcos != 0) std::memmove(mono_w, in_p, size_t(marcos) * 4u);
    } else if (canales == 6) {
      const simde__m128 v63 = simde_mm_set1_ps(1.0f);
      const simde__m128 v62 = simde_mm_set_ps(1.0f, 1.0f, 0.0f, 0.0f);
      const simde__m128 v61 = simde_mm_set_ps(0.0f, 0.0f, 1.0f, 1.0f);
      const uint32_t grupos = marcos >> 2;
      for (uint32_t g = 0; g < grupos; ++g) {
        const uint8_t* const gp = in_p + size_t(g) * 96u;
        const simde__m128 v0 = LoadVBe(gp + 0u);
        const simde__m128 v1 = LoadVBe(gp + 16u);
        const simde__m128 v2 = LoadVBe(gp + 32u);
        const simde__m128 v3 = LoadVBe(gp + 48u);
        const simde__m128 v4 = LoadVBe(gp + 64u);
        const simde__m128 v5 = LoadVBe(gp + 80u);
        const float f0 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v0, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v1, v62));
        const float f1 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v1, v61)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v2, v63));
        const float f2 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v3, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v4, v62));
        const float f3 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v4, v61)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v5, v63));
        Efp(mono_w, g * 4u + 0u, f0);
        Efp(mono_w, g * 4u + 1u, f1);
        Efp(mono_w, g * 4u + 2u, f2);
        Efp(mono_w, g * 4u + 3u, f3);
      }
    } else if (canales == 8) {
      const simde__m128 v63 = simde_mm_set1_ps(1.0f);
      const uint32_t grupos = marcos >> 2;
      for (uint32_t g = 0; g < grupos; ++g) {
        const uint8_t* const gp = in_p + size_t(g) * 128u;
        const simde__m128 v0 = LoadVBe(gp + 0u);
        const simde__m128 v1 = LoadVBe(gp + 16u);
        const simde__m128 v2 = LoadVBe(gp + 32u);
        const simde__m128 v3 = LoadVBe(gp + 48u);
        const simde__m128 v4 = LoadVBe(gp + 64u);
        const simde__m128 v5 = LoadVBe(gp + 80u);
        const simde__m128 v6 = LoadVBe(gp + 96u);
        const simde__m128 v7 = LoadVBe(gp + 112u);
        const float f0 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v0, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v1, v63));
        const float f1 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v2, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v3, v63));
        const float f2 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v4, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v5, v63));
        const float f3 = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v6, v63)) +
                         simde_mm_cvtss_f32(rex::ppc::simde_mm_vmsum4fp128(v7, v63));
        Efp(mono_w, g * 4u + 0u, f0);
        Efp(mono_w, g * 4u + 1u, f1);
        Efp(mono_w, g * 4u + 2u, f2);
        Efp(mono_w, g * 4u + 3u, f3);
      }
    } else if (marcos != 0) {
      for (uint32_t i = 0; i < marcos; ++i) {
        float acc = 0.0f;
        if (canales > 0) {
          const uint32_t base_idx = i * uint32_t(canales);
          for (int32_t c = 0; c < canales; ++c) {
            acc = acc + Lfp(in_p, base_idx + uint32_t(c));
          }
        }
        Efp(mono_w, i, acc);
      }
    }
  }

  // 3. The block's latches.
  {
    const uint32_t w = L32o(sp, 1220), m = L32o(sp, 1216);
    for (uint32_t i = 0; i < 9; ++i) {
      const uint32_t d = L32o(sp, 1128 + 4 * i), p = L32o(sp, 1164 + 4 * i);
      E32o(sp, 1224 + 4 * i, (d + w - 1) & m);
      if (d == p) {
        sp[1200 + i] = 0;
      } else {
        sp[1200 + i] = 1;
        E32o(sp, 1164 + 4 * i, d);
        E32o(sp, 1260 + 4 * i, (p + w - 1) & m);
      }
    }
  }
  for (uint32_t i = 0; i < 8; ++i) {
    const uint32_t o = 4 * i;
    const uint32_t wp = L32o(sp, 956 + o), d = L32o(sp, 788 + o), d2 = L32o(sp, 852 + o);
    const uint32_t m = L32o(sp, 924 + o), p = L32o(sp, 820 + o);
    E32o(sp, 988 + o, (wp + d - 1) & m);
    E32o(sp, 1052 + o, (wp + d2 - 1) & m);
    if (d == p) {
      sp[916 + i] = 0;
    } else {
      sp[916 + i] = 1;
      E32o(sp, 1020 + o, (wp + p - 1) & m);
      E32o(sp, 820 + o, d);
    }
    const uint32_t g_bits = L32o(sp, 508 + o);
    const float g = Lfo(sp, 508 + o), g_prev = Lfo(sp, 572 + o);
    E32o(sp, 540 + o, g_bits);
    uint32_t viejo = g_bits;
    if (!(g == g_prev)) {
      if (sp[916 + i] == 0) {
        sp[916 + i] = 1;
        E32o(sp, 1020 + o, (L32o(sp, 956 + o) + L32o(sp, 820 + o) - 1) & L32o(sp, 924 + o));
      }
      viejo = L32o(sp, 572 + o);
      E32o(sp, 572 + o, L32o(sp, 540 + o));
    }
    E32o(sp, 604 + o, viejo);
    const uint32_t a_bits = L32o(sp, 76 + o);
    const float a = Lfo(sp, 76 + o), a_prev = Lfo(sp, 212 + o);
    E32o(sp, 116 + o, a_bits);
    Efo(sp, 148 + o, 1.0f - a);
    if (a == a_prev) {
      sp[108 + i] = 0;
    } else {
      sp[108 + i] = 1;
      E32o(sp, 180 + o, L32o(sp, 212 + o));
      E32o(sp, 212 + o, L32o(sp, 116 + o));
    }
  }
  // value at a -> b; previous at c; on a change the old one goes to d, flag f = 1 and c = the value.
  auto parametro = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t f) {
    const uint32_t v = L32o(sp, a), p = L32o(sp, c);
    float fv, fp;
    std::memcpy(&fv, &v, 4);
    std::memcpy(&fp, &p, 4);
    E32o(sp, b, v);
    if (fv == fp) {
      sp[f] = 0;
    } else {
      E32o(sp, d, p);
      sp[f] = 1;
      E32o(sp, c, v);
    }
  };
  parametro(660, 668, 676, 672, 664);
  parametro(656, 684, 692, 688, 680);
  parametro(16, 24, 32, 28, 20);
  parametro(636, 644, 652, 648, 640);
  parametro(696, 704, 712, 708, 700);

  if (marcos == 0) return;

  // 4. The frames, on locals and direct host buffer pointers.
  const uint8_t* const mono_p = Hp(base, L32o(sp, 4));
  const bool fa = sp[20] != 0, fb = sp[640] != 0, fc = sp[700] != 0;
  const bool fd = sp[680] != 0, fe = sp[664] != 0;
  const float a_n = Lfo(sp, 24), a_v = Lfo(sp, 28), b_n = Lfo(sp, 644), b_v = Lfo(sp, 648);
  const float c_n = Lfo(sp, 704), c_v = Lfo(sp, 708), d_n = Lfo(sp, 684), d_v = Lfo(sp, 688);
  const float e_n = Lfo(sp, 668), e_v = Lfo(sp, 672);
  float lp1 = Lfo(sp, 36), lp2 = Lfo(sp, 40);
  const bool biquad = !(Lfo(sp, 64) == 0.0f);
  const float q44 = Lfo(sp, 44), q48 = Lfo(sp, 48), q52 = Lfo(sp, 52), q56 = Lfo(sp, 56);
  const float q60 = Lfo(sp, 60);
  float q68 = Lfo(sp, 68), q72 = Lfo(sp, 72);
  const uint32_t m = L32o(sp, 1216);
  uint8_t* const pre_p = Hp(base, L32o(sp, 1084));
  uint32_t w = L32o(sp, 1220), r0 = L32o(sp, 1224), r0v = L32o(sp, 1260);
  const bool f1200 = sp[1200] != 0;
  const uint32_t ma = L32o(sp, 1428), mb = L32o(sp, 1432);
  uint8_t* const ba_p = Hp(base, L32o(sp, 1396));
  uint8_t* const bb_p = Hp(base, L32o(sp, 1400));
  uint32_t a1444 = L32o(sp, 1444), a1436 = L32o(sp, 1436);
  uint32_t a1448 = L32o(sp, 1448), a1440 = L32o(sp, 1440);
  const float g716 = Lfo(sp, 716);
  const uint32_t mt = L32o(sp, 1360);
  uint8_t* const bt_p = Hp(base, L32o(sp, 1296));
  uint32_t pt[8];
  for (int k = 0; k < 8; ++k) pt[k] = L32o(sp, 1364 + 4 * k);
  const int32_t lineas = int32_t(L32o(sp, 720));
  uint32_t rl[8], rlv[8], rp[8], rpv[8], wp[8], cp[8], mk[8];
  uint8_t* bl_p[8];
  bool frl[8], f916[8], f108[8];
  float g540[8], g604[8], a116[8], a180[8], b148[8];
  bool sin_rampas = !fa && !fb && !fc && !fd && !fe && !f1200 && (lineas == 8);
  for (uint32_t j = 0; j < 8; ++j) {
    const uint32_t o = 4 * j;
    rl[j] = L32o(sp, 1228 + o);
    rlv[j] = L32o(sp, 1264 + o);
    frl[j] = sp[1201 + j] != 0;
    rp[j] = L32o(sp, 988 + o);
    rpv[j] = L32o(sp, 1020 + o);
    wp[j] = L32o(sp, 956 + o);
    cp[j] = L32o(sp, 1052 + o);
    mk[j] = L32o(sp, 924 + o);
    bl_p[j] = Hp(base, L32o(sp, 724 + o));
    f916[j] = sp[916 + j] != 0;
    f108[j] = sp[108 + j] != 0;
    g540[j] = Lfo(sp, 540 + o);
    g604[j] = Lfo(sp, 604 + o);
    a116[j] = Lfo(sp, 116 + o);
    a180[j] = Lfo(sp, 180 + o);
    b148[j] = Lfo(sp, 148 + o);
    if (frl[j] || f916[j] || f108[j]) sin_rampas = false;
  }
  uint8_t* const p500_p = Hp(base, L32o(sp, 500));
  uint8_t* const p504_p = Hp(base, L32o(sp, 504));
  float st[8];
  for (int k = 0; k < 8; ++k) st[k] = Lfp(p500_p, uint32_t(k));
  const uint32_t lado = canales > 0 ? uint32_t(canales) : 0;
  const int32_t por_canal = canales > 0 ? 8 / canales : 0;

  simde__m128 last_y0 = {}, last_y1 = {}, last_z0 = {}, last_z1 = {}, last_o0 = {}, last_o1 = {};

  auto correr = [&]<bool SinRampas>() {
    const float a_const = a_n;
    const float oma_const = 1.0f - a_n;
    const float b_const = b_n, nb_const = -b_n;
    const float c_const = c_n, d_const = d_n, e_const = e_n;
    const simde__m128 v12_const = simde_mm_setr_ps(b_const, nb_const, b_const, nb_const);
    const simde__m128 v11_const = simde_mm_setr_ps(b_const, b_const, nb_const, nb_const);
    const simde__m128 v9_const = simde_mm_set1_ps(b_const);
    const simde__m128 v8_const = simde_mm_set1_ps(nb_const);

#if defined(__aarch64__) || defined(_M_ARM64)
    const float32x4_t e_vec = vdupq_n_f32(e_const);
    const float32x4_t c_vec = vdupq_n_f32(c_const);
    const float32x4_t b148_v0 = vld1q_f32(b148 + 0);
    const float32x4_t b148_v1 = vld1q_f32(b148 + 4);
    const float32x4_t g540_v0 = vld1q_f32(g540 + 0);
    const float32x4_t g540_v1 = vld1q_f32(g540 + 4);
    const float32x4_t a116_v0 = vld1q_f32(a116 + 0);
    const float32x4_t a116_v1 = vld1q_f32(a116 + 4);
#if defined(REX_FMADDS_DOUBLE_ROUNDING)
    const float64x2_t g540_d0 = vcvt_f64_f32(vget_low_f32(g540_v0));
    const float64x2_t g540_d1 = vcvt_high_f64_f32(g540_v0);
    const float64x2_t g540_d2 = vcvt_f64_f32(vget_low_f32(g540_v1));
    const float64x2_t g540_d3 = vcvt_high_f64_f32(g540_v1);
    const float64x2_t a116_d0 = vcvt_f64_f32(vget_low_f32(a116_v0));
    const float64x2_t a116_d1 = vcvt_high_f64_f32(a116_v0);
    const float64x2_t a116_d2 = vcvt_f64_f32(vget_low_f32(a116_v1));
    const float64x2_t a116_d3 = vcvt_high_f64_f32(a116_v1);
#endif
    const float32x4_t nv12_const = simde__m128_to_neon_f32(v12_const);
    const float32x4_t nv11_const = simde__m128_to_neon_f32(v11_const);
    const float32x4_t nv9_const = vdupq_n_f32(b_const);
    const float32x4_t nv8_const = vdupq_n_f32(nb_const);
    const uint32x4_t u_one = vdupq_n_u32(1u);
    const uint32x4_t m_vec = vdupq_n_u32(m);
    const uint32x4_t mk_v0 = vld1q_u32(mk + 0);
    const uint32x4_t mk_v1 = vld1q_u32(mk + 4);
    uint32x4_t rl_v0 = vld1q_u32(rl + 0), rl_v1 = vld1q_u32(rl + 4);
    uint32x4_t rp_v0 = vld1q_u32(rp + 0), rp_v1 = vld1q_u32(rp + 4);
    uint32x4_t wp_v0 = vld1q_u32(wp + 0), wp_v1 = vld1q_u32(wp + 4);
    float32x4_t st_v0 = vld1q_f32(st + 0), st_v1 = vld1q_f32(st + 4);
    float32x4_t ny0_last = vdupq_n_f32(0.0f), ny1_last = vdupq_n_f32(0.0f);
    float32x4_t nz0_last = vdupq_n_f32(0.0f), nz1_last = vdupq_n_f32(0.0f);
    float32x4_t no0_last = vdupq_n_f32(0.0f), no1_last = vdupq_n_f32(0.0f);
#endif

    for (uint32_t n = 0; n < marcos; ++n) {
      float fn = 0.0f, fr = 0.0f;
      if constexpr (!SinRampas) {
        fn = float(n);
        fr = float(marcos - n);
      }
      const float x = Lfp(mono_p, n);
      const float a = SinRampas ? a_const : (fa ? Rampa(a_v, a_n, fn, fr, inv) : a_n);
      const float c = SinRampas ? c_const : (fc ? Rampa(c_v, c_n, fn, fr, inv) : c_n);
      const float oma = SinRampas ? oma_const : (1.0f - a);
      const float ax = a * x;
      lp1 = std::fma(lp1, oma, ax);
      const float t = lp1 * a;
      lp2 = std::fma(lp2, oma, t);
      float y = lp2;
      if (biquad) {
        const float v = std::fma(q44, lp2, q68);
        const float m3 = q56 * v, m2 = q60 * v;
        const float f1 = std::fma(q48, lp2, m3);
        const float n72 = std::fma(q52, lp2, m2);
        q68 = f1 + q72;
        q72 = n72;
        y = v;
      }
      w = (w - 1) & m;
      Efp(pre_p, w, y);
      r0 = (r0 - 1) & m;
      const float d = SinRampas ? d_const : (fd ? Rampa(d_v, d_n, fn, fr, inv) : d_n);
      float e0 = Lfp(pre_p, r0) * d;
      if constexpr (!SinRampas) {
        if (f1200) {
          r0v = (r0v - 1) & m;
          const float viejo = Lfp(pre_p, r0v) * d;
          e0 = Rampa(viejo, e0, fn, fr, inv);
        }
      }
      a1444 = (a1444 - 1) & ma;
      a1436 = (a1436 - 1) & ma;
#if defined(REX_FMADDS_DOUBLE_ROUNDING)
      const float v9 = float(-std::fma(double(g716), double(e0), -double(Lfp(ba_p, a1444))));
#else
      const float v9_raw = std::fmaf(g716, e0, -Lfp(ba_p, a1444));
      uint32_t v9_u;
      std::memcpy(&v9_u, &v9_raw, 4);
      v9_u ^= 0x80000000u;
      float v9;
      std::memcpy(&v9, &v9_u, 4);
#endif
      Efp(ba_p, a1436, FmaD(g716, v9, e0));
      a1448 = (a1448 - 1) & mb;
      a1440 = (a1440 - 1) & mb;
      const float v4 = -std::fma(g716, v9, -Lfp(bb_p, a1448));
      Efp(bb_p, a1440, std::fma(g716, v4, v9));
      float tap[8];
      tap[0] = v4;
      pt[0] = (pt[0] - 1) & mt;
      Efp(bt_p, pt[0], v4);
      for (int k = 1; k < 8; ++k) {
        pt[k] = (pt[k] - 1) & mt;
        tap[k] = Lfp(bt_p, pt[k]);
      }
#if defined(__aarch64__) || defined(_M_ARM64)
      if constexpr (SinRampas) {
        rl_v0 = vandq_u32(vsubq_u32(rl_v0, u_one), m_vec);
        rl_v1 = vandq_u32(vsubq_u32(rl_v1, u_one), m_vec);
        rp_v0 = vandq_u32(vsubq_u32(rp_v0, u_one), mk_v0);
        rp_v1 = vandq_u32(vsubq_u32(rp_v1, u_one), mk_v1);
        wp_v0 = vandq_u32(vsubq_u32(wp_v0, u_one), mk_v0);
        wp_v1 = vandq_u32(vsubq_u32(wp_v1, u_one), mk_v1);

        const float32x4_t v_lo = {Lfp(pre_p, vgetq_lane_u32(rl_v0, 0)), Lfp(pre_p, vgetq_lane_u32(rl_v0, 1)),
                                  Lfp(pre_p, vgetq_lane_u32(rl_v0, 2)), Lfp(pre_p, vgetq_lane_u32(rl_v0, 3))};
        const float32x4_t d_lo = {Lfp(bl_p[0], vgetq_lane_u32(rp_v0, 0)), Lfp(bl_p[1], vgetq_lane_u32(rp_v0, 1)),
                                  Lfp(bl_p[2], vgetq_lane_u32(rp_v0, 2)), Lfp(bl_p[3], vgetq_lane_u32(rp_v0, 3))};
        const float32x4_t v_hi = {Lfp(pre_p, vgetq_lane_u32(rl_v1, 0)), Lfp(pre_p, vgetq_lane_u32(rl_v1, 1)),
                                  Lfp(pre_p, vgetq_lane_u32(rl_v1, 2)), Lfp(pre_p, vgetq_lane_u32(rl_v1, 3))};
        const float32x4_t d_hi = {Lfp(bl_p[4], vgetq_lane_u32(rp_v1, 0)), Lfp(bl_p[5], vgetq_lane_u32(rp_v1, 1)),
                                  Lfp(bl_p[6], vgetq_lane_u32(rp_v1, 2)), Lfp(bl_p[7], vgetq_lane_u32(rp_v1, 3))};
#if defined(REX_FMADDS_DOUBLE_ROUNDING)
        float32x4_t acc0 = vmulq_f32(e_vec, v_lo);
        const float64x2_t f0a = vfmaq_f64(vcvt_f64_f32(vget_low_f32(acc0)), vcvt_f64_f32(vget_low_f32(d_lo)), g540_d0);
        const float64x2_t f0b = vfmaq_f64(vcvt_high_f64_f32(acc0), vcvt_high_f64_f32(d_lo), g540_d1);
        acc0 = vmulq_f32(c_vec, vcvt_high_f32_f64(vcvt_f32_f64(f0a), f0b));
        const float32x4_t bs0 = vmulq_f32(b148_v0, st_v0);
        const float64x2_t s0a = vfmaq_f64(vcvt_f64_f32(vget_low_f32(bs0)), vcvt_f64_f32(vget_low_f32(acc0)), a116_d0);
        const float64x2_t s0b = vfmaq_f64(vcvt_high_f64_f32(bs0), vcvt_high_f64_f32(acc0), a116_d1);
        st_v0 = vcvt_high_f32_f64(vcvt_f32_f64(s0a), s0b);

        float32x4_t acc1 = vmulq_f32(e_vec, v_hi);
        const float64x2_t f1a = vfmaq_f64(vcvt_f64_f32(vget_low_f32(acc1)), vcvt_f64_f32(vget_low_f32(d_hi)), g540_d2);
        const float64x2_t f1b = vfmaq_f64(vcvt_high_f64_f32(acc1), vcvt_high_f64_f32(d_hi), g540_d3);
        acc1 = vmulq_f32(c_vec, vcvt_high_f32_f64(vcvt_f32_f64(f1a), f1b));
        const float32x4_t bs1 = vmulq_f32(b148_v1, st_v1);
        const float64x2_t s1a = vfmaq_f64(vcvt_f64_f32(vget_low_f32(bs1)), vcvt_f64_f32(vget_low_f32(acc1)), a116_d2);
        const float64x2_t s1b = vfmaq_f64(vcvt_high_f64_f32(bs1), vcvt_high_f64_f32(acc1), a116_d3);
        st_v1 = vcvt_high_f32_f64(vcvt_f32_f64(s1a), s1b);
#else
        // Single-precision REX_FMADDS (FH1_GEN_FMA_SINGLE=ON): 10 NEON instructions for all 8 lines.
        const float32x4_t acc0 = vmulq_f32(c_vec, vfmaq_f32(vmulq_f32(e_vec, v_lo), d_lo, g540_v0));
        st_v0 = vfmaq_f32(vmulq_f32(b148_v0, st_v0), acc0, a116_v0);
        const float32x4_t acc1 = vmulq_f32(c_vec, vfmaq_f32(vmulq_f32(e_vec, v_hi), d_hi, g540_v1));
        st_v1 = vfmaq_f32(vmulq_f32(b148_v1, st_v1), acc1, a116_v1);
#endif

        // Native NEON 4x4 rotation directly on register-resident st_v0/st_v1.
        const float32x4_t y0 = vfmaq_f32(st_v0, nv12_const, vrev64q_f32(st_v0));
        const float32x4_t z0 = vfmaq_f32(y0, nv11_const, vextq_f32(y0, y0, 2));
        const float32x4_t y1 = vfmaq_f32(st_v1, nv12_const, vrev64q_f32(st_v1));
        const float32x4_t z1 = vfmaq_f32(y1, nv11_const, vextq_f32(y1, y1, 2));
        const float32x4_t o0 = vfmaq_f32(z0, nv9_const, z1);
        const float32x4_t o1 = vfmaq_f32(z1, nv8_const, z0);
        ny0_last = y0;
        ny1_last = y1;
        nz0_last = z0;
        nz1_last = z1;
        no0_last = o0;
        no1_last = o1;
        Efp(bl_p[0], vgetq_lane_u32(wp_v0, 0), vgetq_lane_f32(o0, 1));
        Efp(bl_p[1], vgetq_lane_u32(wp_v0, 1), vgetq_lane_f32(o0, 2));
        Efp(bl_p[2], vgetq_lane_u32(wp_v0, 2), vgetq_lane_f32(o0, 3));
        Efp(bl_p[3], vgetq_lane_u32(wp_v0, 3), vgetq_lane_f32(o1, 0));
        Efp(bl_p[4], vgetq_lane_u32(wp_v1, 0), vgetq_lane_f32(o1, 1));
        Efp(bl_p[5], vgetq_lane_u32(wp_v1, 1), vgetq_lane_f32(o1, 2));
        Efp(bl_p[6], vgetq_lane_u32(wp_v1, 2), vgetq_lane_f32(o1, 3));
        Efp(bl_p[7], vgetq_lane_u32(wp_v1, 3), vgetq_lane_f32(o0, 0));
      } else
#endif
      {
        if constexpr (SinRampas) {
          for (int32_t j = 0; j < 8; ++j) {
            rl[j] = (rl[j] - 1) & m;
            const float v = Lfp(pre_p, rl[j]);
            rp[j] = (rp[j] - 1) & mk[j];
            float acc = e_const * v;
            acc = FmaD(Lfp(bl_p[j], rp[j]), g540[j], acc);
            acc = c_const * acc;
            st[j] = FmaD(a116[j], acc, b148[j] * st[j]);
            wp[j] = (wp[j] - 1) & mk[j];
          }
        } else {
          for (int32_t j = 0; j < lineas; ++j) {
            rl[j] = (rl[j] - 1) & m;
            float v = Lfp(pre_p, rl[j]);
            if (frl[j]) {
              rlv[j] = (rlv[j] - 1) & m;
              v = Rampa(Lfp(pre_p, rlv[j]), v, fn, fr, inv);
            }
            const float e = fe ? Rampa(e_v, e_n, fn, fr, inv) : e_n;
            rp[j] = (rp[j] - 1) & mk[j];
            float acc = e * v;
            if (f916[j]) {
              rpv[j] = (rpv[j] - 1) & mk[j];
              const float m1 = Lfp(bl_p[j], rp[j]) * g540[j];
              const float m7 = Lfp(bl_p[j], rpv[j]) * g604[j];
              const float m9 = m1 * fn;
              acc = FmaD(std::fma(m7, fr, m9), inv, acc);
            } else {
              acc = FmaD(Lfp(bl_p[j], rp[j]), g540[j], acc);
            }
            acc = c * acc;
            if (f108[j]) {
              const float k = Rampa(a180[j], a116[j], fn, fr, inv);
              const float kx = k * acc;
              st[j] = std::fma(1.0f - k, st[j], kx);
            } else {
              st[j] = FmaD(a116[j], acc, b148[j] * st[j]);
            }
            wp[j] = (wp[j] - 1) & mk[j];
          }
        }
        // The rotation pair (vmaddfp: v12 = {b,-b,b,-b}, v11 = {b,b,-b,-b}, v9 = {b} x4, v8 = {-b} x4).
        alignas(16) float out8[8];
        {
          simde__m128 v12, v11, v9v, v8v;
          if constexpr (SinRampas) {
            v12 = v12_const;
            v11 = v11_const;
            v9v = v9_const;
            v8v = v8_const;
          } else if (!fb) {
            v12 = v12_const;
            v11 = v11_const;
            v9v = v9_const;
            v8v = v8_const;
          } else {
            const float b = Rampa(b_v, b_n, fn, fr, inv);
            const float nb = -b;
            v12 = simde_mm_setr_ps(b, nb, b, nb);
            v11 = simde_mm_setr_ps(b, b, nb, nb);
            v9v = simde_mm_set1_ps(b);
            v8v = simde_mm_set1_ps(nb);
          }
          const simde__m128 x0 = simde_mm_loadu_ps(st), x1 = simde_mm_loadu_ps(st + 4);
          const simde__m128 y0 = simde_mm_fmadd_ps(v12, simde_mm_shuffle_ps(x0, x0, SIMDE_MM_SHUFFLE(2, 3, 0, 1)), x0);
          const simde__m128 z0 = simde_mm_fmadd_ps(v11, simde_mm_shuffle_ps(y0, y0, SIMDE_MM_SHUFFLE(1, 0, 3, 2)), y0);
          const simde__m128 y1 = simde_mm_fmadd_ps(v12, simde_mm_shuffle_ps(x1, x1, SIMDE_MM_SHUFFLE(2, 3, 0, 1)), x1);
          const simde__m128 z1 = simde_mm_fmadd_ps(v11, simde_mm_shuffle_ps(y1, y1, SIMDE_MM_SHUFFLE(1, 0, 3, 2)), y1);
          const simde__m128 o0 = simde_mm_fmadd_ps(v9v, z1, z0);
          const simde__m128 o1 = simde_mm_fmadd_ps(v8v, z0, z1);
          last_y0 = y0;
          last_y1 = y1;
          last_z0 = z0;
          last_z1 = z1;
          last_o0 = o0;
          last_o1 = o1;
          simde_mm_store_ps(out8 + 0, o0);
          simde_mm_store_ps(out8 + 4, o1);
        }
        for (int j = 0; j < 7; ++j) Efp(bl_p[j], wp[j], out8[1 + j]);
        Efp(bl_p[7], wp[7], out8[0]);
      }
      // The channels.
      const uint32_t fila_idx = n * lado;
      uint32_t bit = 1;
      for (uint32_t ch = 0; ch < lado; ++ch, bit = (bit << 1) | (bit >> 31)) {
        const uint32_t sample_idx = fila_idx + ch;
        if ((mascara_canales & bit) == 0) {
          E32p(out_p, sample_idx, L32p(in_p, sample_idx));
          continue;
        }
        float s0 = 0.0f, s1 = 0.0f, d0 = 0.0f, d1 = 0.0f, tl = 0.0f, dl = 0.0f;
        int32_t k = 0;
        uint32_t l = ch;
        if (por_canal >= 2) {
          do {
            const uint32_t l1 = l + lado;
            s0 = s0 + tap[l];
            s1 = s1 + tap[l1];
            cp[l] = (cp[l] - 1) & mk[l];
            d0 = Lfp(bl_p[l], cp[l]) + d0;
            cp[l1] = (cp[l1] - 1) & mk[l1];
            d1 = Lfp(bl_p[l1], cp[l1]) + d1;
            k += 2;
            l = l1 + lado;
          } while (k < por_canal - 1);
        }
        if (k < por_canal) {
          tl = tap[l];
          cp[l] = (cp[l] - 1) & mk[l];
          dl = Lfp(bl_p[l], cp[l]);
        }
        const float s1b = tl + s1, d1b = dl + d1;
        const float s_total = s1b + s0, d_total = d1b + d0;
        if (seco == 0.0) {
          Efp(out_p, sample_idx, s_total + d_total);
        } else {
#if defined(REX_FMADDS_DOUBLE_ROUNDING)
          const float mezcla = float(std::fma(double(Lfp(in_p, sample_idx)), seco, double(s_total)));
#else
          const float mezcla = float(rex::ppc::FmaddsSingle(double(Lfp(in_p, sample_idx)), seco, double(s_total)));
#endif
          Efp(out_p, sample_idx, mezcla + d_total);
        }
      }
    }
#if defined(__aarch64__) || defined(_M_ARM64)
    if constexpr (SinRampas) {
      vst1q_u32(rl + 0, rl_v0);
      vst1q_u32(rl + 4, rl_v1);
      vst1q_u32(rp + 0, rp_v0);
      vst1q_u32(rp + 4, rp_v1);
      vst1q_u32(wp + 0, wp_v0);
      vst1q_u32(wp + 4, wp_v1);
      vst1q_f32(st + 0, st_v0);
      vst1q_f32(st + 4, st_v1);
      last_y0 = simde__m128_from_neon_f32(ny0_last);
      last_y1 = simde__m128_from_neon_f32(ny1_last);
      last_z0 = simde__m128_from_neon_f32(nz0_last);
      last_z1 = simde__m128_from_neon_f32(nz1_last);
      last_o0 = simde__m128_from_neon_f32(no0_last);
      last_o1 = simde__m128_from_neon_f32(no1_last);
    }
#endif
  };

  if (sin_rampas) {
    correr.template operator()<true>();
  } else {
    correr.template operator()<false>();
  }

  alignas(16) float o504[24];
  simde_mm_store_ps(o504 + 0, last_y0);
  simde_mm_store_ps(o504 + 4, last_y1);
  simde_mm_store_ps(o504 + 8, last_z0);
  simde_mm_store_ps(o504 + 12, last_z1);
  simde_mm_store_ps(o504 + 16, last_o0);
  simde_mm_store_ps(o504 + 20, last_o1);

  Efo(sp, 36, lp1);
  Efo(sp, 40, lp2);
  Efo(sp, 68, q68);
  Efo(sp, 72, q72);
  E32o(sp, 1220, w);
  E32o(sp, 1224, r0);
  E32o(sp, 1260, r0v);
  E32o(sp, 1444, a1444);
  E32o(sp, 1436, a1436);
  E32o(sp, 1448, a1448);
  E32o(sp, 1440, a1440);
  for (int k = 0; k < 8; ++k) E32o(sp, 1364 + 4 * k, pt[k]);
  for (uint32_t j = 0; j < 8; ++j) {
    const uint32_t o = 4 * j;
    E32o(sp, 1228 + o, rl[j]);
    E32o(sp, 1264 + o, rlv[j]);
    E32o(sp, 988 + o, rp[j]);
    E32o(sp, 1020 + o, rpv[j]);
    E32o(sp, 956 + o, wp[j]);
    E32o(sp, 1052 + o, cp[j]);
  }
  for (int k = 0; k < 8; ++k) Efp(p500_p, uint32_t(k), st[k]);
  for (int k = 0; k < 24; ++k) Efp(p504_p, uint32_t(k), o504[k]);
}

}  // namespace fh1::reverb
