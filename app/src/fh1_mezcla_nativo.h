// FH1-nx: FMOD's mixing kernels, written by hand (optimising-functions.md section 6). Header only: the hooks
// (fh1_mezcla_nativo.cpp) and the host test (tools/reverb_test) include it.
//
// The mixer thread's profile at stock clocks (2026-10-27, hotorder build): sub_82F496F8 8.8 %, sub_83000278 2.7 %,
// sub_83000350 2.7 %, after the reverb (sub_8300D580, fh1_reverb_nativo.h).
//
// sub_82F496F8(n = r3, y = r4, x = r5, out = r6, out2 = r7, a = r8, b = r9): a two-path IIR filter in blocks of 4
//   samples (4 outputs from the block's 4 x and 4 y samples, each splatted, times coefficient vectors at a/b+64..144,
//   plus the previous block's last outputs masked by a/b+48). The copy splats each scalar by storing it 4 times to
//   its stack and loading it back as a vector (32 stores and 8 vector loads a block, all volatile) and reloads the
//   12 coefficient vectors every block. The native splats in registers and loads the coefficients once; it runs the
//   copy when out or out2 could overwrite a coefficient (checked before anything is written).
// sub_83000278(src = r3, dst = r4, n = r5, f1, f2): mono into stereo, dst[2i] += src[i] * f1, dst[2i+1] += src[i] *
//   f2: 8 frames a block (VMX, gains rounded to float through the stack), then the rest one by one (double fma).
// sub_83000350(src = r3, dst = r4, n = r5, f1, f2): stereo into stereo, the same with src[2i], src[2i+1].
// sub_82FCD580(S = r3, in = r4, out = r5, frames = r6, channels = r7), 4.4 %: FMOD's biquad (lowpass/EQ), per
//   channel y = (b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2) / a0 with the coefficients at S+588..608, the states at
//   S+332/396/460/524 + 4c, and a global anti-denormal offset at 0x832C1008 added to every input sample and negated
//   after each frame. Mono, stereo (4 frames a pass, then the rest) and a channel-by-channel loop for any other
//   count or channel mask (channels off copied through); the copy reloads every coefficient and state from guest
//   memory for each sample. Each loop sums its terms in its own order (Orden below; the stereo rest even differs
//   between the two channels), divides by a0 (mono, per channel) or multiplies by 1/a0 (stereo), all single
//   precision as the generated code does it. The 6- and 8-channel loops with every channel on (not used by the
//   stereo mixer), buffers that overlap S+36..611 (the mask, states and coefficients) or the offset, and in and
//   out that overlap without being the same, run the copy. r3 = 0 on return, as the copy.
//
// AUDIT: the same loads and stores in the same order per block (so overlapping buffers behave the same), the same
// simde operations element for element (vmaddfp as simde_mm_fmadd_ps, vmulfp as simde_mm_mul_ps), the tails' fma in
// double rounded to float with the caller's double f1/f2 as the copy does. FPCR.FZ off (fixed FP mode, required).
// Not reproduced: the copies' stack below r1 and the volatile registers they leave (the callers, sub_82FAE0B8 and
// sub_82FAxxxx's two IIR calls, set every register they read afterwards). Built with -ffp-contract=off.

#pragma once

#include "fh1_nativo_comun.h"
#include "fh1_tu4_natives.h"

namespace fh1::mezcla {

using namespace fh1::cpu;

// sub_82F496F8: false when out/out2 may overlap the coefficients (the copy must run). Writes nothing.
inline bool IirPuede(const PPCContext& ctx) {
  const uint32_t n = ctx.r3.u32;
  if (n == 0) return true;
  const uint64_t bloques = ((uint64_t(n) - 1) >> 2) + 1;
  const uint32_t out = ctx.r6.u32 & ~0xFu, out2 = ctx.r7.u32 & ~0xFu;
  const uint32_t a = (ctx.r8.u32 + 48) & ~0xFu, b = (ctx.r9.u32 + 48) & ~0xFu;
  for (uint64_t o : {uint64_t(out), uint64_t(out2)}) {
    const uint64_t fin = o + 16 * bloques;
    if (Solapan(o, fin, a, uint64_t(a) + 112) || Solapan(o, fin, b, uint64_t(b) + 112)) return false;
  }
  return true;
}

template <typename M>
inline void IirCon(const PPCContext& ctx, const M& base) {
  const uint32_t n = ctx.r3.u32, y = ctx.r4.u32, x = ctx.r5.u32, out = ctx.r6.u32, out2 = ctx.r7.u32;
  const uint32_t a = ctx.r8.u32, b = ctx.r9.u32;
  simde__m128 v0 = LV(base, a + 16), v7 = LV(base, b + 16), v9 = LV(base, a + 32), v11 = LV(base, b + 32);
  if (n != 0) {
    const uint32_t bloques = ((n - 1) >> 2) + 1;
    const simde__m128 ma = LV(base, a + 48), mb = LV(base, b + 48), cero = simde_mm_setzero_ps();
    const simde__m128 a64 = LV(base, a + 64), a80 = LV(base, a + 80), a96 = LV(base, a + 96);
    const simde__m128 a112 = LV(base, a + 112), a128 = LV(base, a + 128), a144 = LV(base, a + 144);
    const simde__m128 b64 = LV(base, b + 64), b80 = LV(base, b + 80), b96 = LV(base, b + 96);
    const simde__m128 b112 = LV(base, b + 112), b128 = LV(base, b + 128), b144 = LV(base, b + 144);
    for (uint32_t k = 0; k < bloques; ++k) {
      const uint32_t xb = x + 16 * k, yb = y + 16 * k, ob = out + 16 * k, o2b = out2 + 16 * k;
      const simde__m128 x3 = simde_mm_set1_ps(Lf(base, xb + 12)), y3 = simde_mm_set1_ps(Lf(base, yb + 12));
      const simde__m128 x2 = simde_mm_set1_ps(Lf(base, xb + 8)), y2 = simde_mm_set1_ps(Lf(base, yb + 8));
      const simde__m128 y1 = simde_mm_set1_ps(Lf(base, yb + 4)), x1 = simde_mm_set1_ps(Lf(base, xb + 4));
      const simde__m128 x0 = simde_mm_set1_ps(Lf(base, xb)), y0 = simde_mm_set1_ps(Lf(base, yb));
      const simde__m128 s9 = Splat<3>(Sel(cero, v9, ma)), s7 = Splat<3>(Sel(cero, v11, mb));
      const simde__m128 s12 = Splat<3>(Sel(cero, v7, mb)), s0 = Splat<3>(Sel(cero, v0, ma));
      simde__m128 pb = simde_mm_mul_ps(x3, b64);
      simde__m128 pa = simde_mm_mul_ps(y3, a64);
      pb = simde_mm_fmadd_ps(x2, b80, pb);
      pa = simde_mm_fmadd_ps(y2, a80, pa);
      pa = simde_mm_fmadd_ps(y1, a96, pa);
      pb = simde_mm_fmadd_ps(x1, b96, pb);
      pa = simde_mm_fmadd_ps(y0, a112, pa);
      pb = simde_mm_fmadd_ps(x0, b112, pb);
      pa = simde_mm_fmadd_ps(s9, a128, pa);
      pb = simde_mm_fmadd_ps(s7, b128, pb);
      EV(base, ob, simde_mm_fmadd_ps(s0, a144, pa));
      v7 = simde_mm_fmadd_ps(s12, b144, pb);
      EV(base, o2b, v7);
      v9 = LV(base, yb);
      v11 = LV(base, xb);
      v0 = LV(base, ob);
    }
  }
  EV(base, a + 32, v9);
  EV(base, b + 32, v11);
  EV(base, a + 16, v0);
  EV(base, b + 16, v7);
}

inline void Iir(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint32_t n = ctx.r3.u32;
  const uint64_t bytes = n ? 16 * ((uint64_t(n - 1) >> 2) + 1) + 16 : 16;
  auto rango = [&](uint32_t p) { return Rango{p & ~0xFull, (p & ~0xFull) + bytes}; };
  const uint64_t a = (ctx.r8.u32 + 16) & ~0xFull, b = (ctx.r9.u32 + 16) & ~0xFull;
  ConMemoria(base,
             {rango(ctx.r4.u32), rango(ctx.r5.u32), rango(ctx.r6.u32), rango(ctx.r7.u32), Rango{a, a + 144},
              Rango{b, b + 144}},
             [&](const auto& m) { IirCon(ctx, m); });
}

// sub_83000278 (mono) and sub_83000350 (stereo).
template <bool kEstereo, typename M>
inline void MezclarCon(const PPCContext& ctx, const M& base) {
  uint32_t src = ctx.r3.u32, dst = ctx.r4.u32;
  const uint32_t n = ctx.r5.u32;
  const double f1 = ctx.f1.f64, f2 = ctx.f2.f64;
  const float g1 = float(f1), g2 = float(f2);
  const simde__m128 g = simde_mm_setr_ps(g1, g2, g1, g2);
  for (uint32_t k = 0, bloques = n >> 3; k < bloques; ++k) {
    if constexpr (kEstereo) {
      const simde__m128 s0 = LV(base, src), d0 = LV(base, dst);
      const simde__m128 r0 = simde_mm_fmadd_ps(s0, g, d0);
      const simde__m128 d16 = LV(base, dst + 16), d32 = LV(base, dst + 32), d48 = LV(base, dst + 48);
      EV(base, dst, r0);
      EV(base, dst + 16, simde_mm_fmadd_ps(LV(base, src + 16), g, d16));
      EV(base, dst + 32, simde_mm_fmadd_ps(LV(base, src + 32), g, d32));
      EV(base, dst + 48, simde_mm_fmadd_ps(LV(base, src + 48), g, d48));
      src += 64;
    } else {
      const simde__m128 s0 = LV(base, src), s16 = LV(base, src + 16);
      const simde__m128 d16 = LV(base, dst + 16), d0 = LV(base, dst), d32 = LV(base, dst + 32);
      const simde__m128 d48 = LV(base, dst + 48);
      const simde__m128 a = simde_mm_shuffle_ps(s0, s0, SIMDE_MM_SHUFFLE(3, 3, 2, 2));
      const simde__m128 b = simde_mm_shuffle_ps(s16, s16, SIMDE_MM_SHUFFLE(1, 1, 0, 0));
      const simde__m128 c = simde_mm_shuffle_ps(s16, s16, SIMDE_MM_SHUFFLE(3, 3, 2, 2));
      const simde__m128 d = simde_mm_shuffle_ps(s0, s0, SIMDE_MM_SHUFFLE(1, 1, 0, 0));
      EV(base, dst + 16, simde_mm_fmadd_ps(a, g, d16));
      EV(base, dst + 32, simde_mm_fmadd_ps(b, g, d32));
      EV(base, dst + 48, simde_mm_fmadd_ps(c, g, d48));
      EV(base, dst, simde_mm_fmadd_ps(d, g, d0));
      src += 32;
    }
    dst += 64;
  }
  for (uint32_t k = 0, resto = n & 7; k < resto; ++k) {
    const float s = Lf(base, src), d0 = Lf(base, dst);
    const float r0 = FmaD(s, f1, d0);
    const float d1 = Lf(base, dst + 4);
    Ef(base, dst, r0);
    Ef(base, dst + 4, FmaD(Lf(base, kEstereo ? src + 4 : src), f2, d1));
    src += kEstereo ? 8 : 4;
    dst += 8;
  }
}

template <bool kEstereo>
inline void Mezclar(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint64_t n = ctx.r5.u32, src = ctx.r3.u32 & ~0xFull, dst = ctx.r4.u32 & ~0xFull;
  ConMemoria(base, {Rango{src, src + n * (kEstereo ? 8 : 4) + 48}, Rango{dst, dst + n * 8 + 48}},
             [&](const auto& m) { MezclarCon<kEstereo>(ctx, m); });
}

// sub_82FCD580's term orders: which term starts the sum and in which order the other two are fused in.
enum class Orden { kA, kB, kC, kD, kE };
struct Biquad {
  float c588, c592, c596, c600, c604, c608;
};
template <Orden o>
inline float Suma(const Biquad& k, float xin, float x1, float x2, float y1, float y2) {
  float t;
  if constexpr (o == Orden::kA) {  // mono: b2 x2, b1 x1, b0 x
    t = k.c608 * x2;
    t = std::fma(x1, k.c604, t);
    t = std::fma(xin, k.c600, t);
  } else if constexpr (o == Orden::kB) {  // stereo by 4: b0 x, b1 x1, b2 x2
    t = k.c600 * xin;
    t = std::fma(x1, k.c604, t);
    t = std::fma(k.c608, x2, t);
  } else if constexpr (o == Orden::kC) {  // stereo rest, right: b1 x1, b0 x, b2 x2
    t = x1 * k.c604;
    t = std::fma(k.c600, xin, t);
    t = std::fma(k.c608, x2, t);
  } else if constexpr (o == Orden::kD) {  // stereo rest, left: b2 x2, b0 x, b1 x1
    t = k.c608 * x2;
    t = std::fma(k.c600, xin, t);
    t = std::fma(x1, k.c604, t);
  } else {  // any count: b1 x1, b2 x2, b0 x
    t = x1 * k.c604;
    t = std::fma(x2, k.c608, t);
    t = std::fma(xin, k.c600, t);
  }
  t = -std::fma(y1, k.c592, -t);
  return -std::fma(k.c596, y2, -t);
}

constexpr uint32_t kDesnormal = FH1_ADDR(0x832C1008);  // the shared offset

// What sub_82FCD580 would run: 0 the native can, 1 the copy must (6/8 channels all on, or overlaps). Writes nothing.
template <typename M>
inline bool BiquadPuede(const PPCContext& ctx, const M& m) {
  const uint32_t s = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32, marcos = ctx.r6.u32;
  const int32_t canales = ctx.r7.s32;
  const uint32_t mascara = L32(m, s + 36) >> 16;
  if (canales == 6 && (mascara & 63) == 63) return false;
  if (canales == 8 && (mascara & 0xFF) == 0xFF) return false;
  const uint64_t bytes = canales > 0 ? uint64_t(marcos) * uint64_t(canales) * 4 : 0;
  if (bytes == 0) return true;
  if (in != out && Solapan(in, uint64_t(in) + bytes, out, uint64_t(out) + bytes)) return false;
  for (uint64_t b : {uint64_t(in), uint64_t(out)}) {
    if (Solapan(b, b + bytes, uint64_t(s) + 36, uint64_t(s) + 612)) return false;
    if (Solapan(b, b + bytes, kDesnormal, kDesnormal + 4)) return false;
  }
  return true;
}

template <typename M>
inline void BiquadCon(const PPCContext& ctx, const M& m) {
  const uint32_t s = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32, marcos = ctx.r6.u32;
  const int32_t canales = ctx.r7.s32;
  const uint32_t mascara = L32(m, s + 36) >> 16;
  const Biquad k{Lf(m, s + 588), Lf(m, s + 592), Lf(m, s + 596), Lf(m, s + 600), Lf(m, s + 604), Lf(m, s + 608)};
  float off = Lf(m, kDesnormal);
  if (canales == 1 && (mascara & 1)) {
    if (marcos == 0) return;
    float x1 = Lf(m, s + 332), x2 = Lf(m, s + 396), y1 = Lf(m, s + 460), y2 = Lf(m, s + 524);
    for (uint32_t i = 0; i < marcos; ++i) {
      const float xin = Lf(m, in + 4 * i) + off;
      off = -off;
      const float y = Suma<Orden::kA>(k, xin, x1, x2, y1, y2) / k.c588;
      x2 = x1;
      x1 = xin;
      y2 = y1;
      y1 = y;
      Ef(m, out + 4 * i, y);
    }
    Ef(m, s + 332, x1);
    Ef(m, s + 396, x2);
    Ef(m, s + 460, y1);
    Ef(m, s + 524, y2);
    Ef(m, kDesnormal, off);
    return;
  }
  if (canales == 2 && (mascara & 3) == 3) {
    if (marcos == 0) return;
    float x1[2] = {Lf(m, s + 332), Lf(m, s + 336)}, x2[2] = {Lf(m, s + 396), Lf(m, s + 400)};
    float y1[2] = {Lf(m, s + 460), Lf(m, s + 464)}, y2[2] = {Lf(m, s + 524), Lf(m, s + 528)};
    const float inv = 1.0f / k.c588;
    const uint32_t por_cuatro = marcos & ~3u;
    for (uint32_t i = 0; i < marcos; ++i) {
      const float a = Lf(m, in + 8 * i) + off, b = Lf(m, in + 8 * i + 4) + off;
      off = -off;
      float ya, yb;
      if (i < por_cuatro) {
        ya = Suma<Orden::kB>(k, a, x1[0], x2[0], y1[0], y2[0]) * inv;
        yb = Suma<Orden::kB>(k, b, x1[1], x2[1], y1[1], y2[1]) * inv;
      } else {
        yb = Suma<Orden::kC>(k, b, x1[1], x2[1], y1[1], y2[1]) * inv;
        ya = Suma<Orden::kD>(k, a, x1[0], x2[0], y1[0], y2[0]) * inv;
      }
      x2[0] = x1[0];
      x1[0] = a;
      y2[0] = y1[0];
      y1[0] = ya;
      x2[1] = x1[1];
      x1[1] = b;
      y2[1] = y1[1];
      y1[1] = yb;
      Ef(m, out + 8 * i, ya);
      Ef(m, out + 8 * i + 4, yb);
    }
    for (int c = 0; c < 2; ++c) {
      Ef(m, s + 332 + 4 * c, x1[c]);
      Ef(m, s + 396 + 4 * c, x2[c]);
      Ef(m, s + 460 + 4 * c, y1[c]);
      Ef(m, s + 524 + 4 * c, y2[c]);
    }
    Ef(m, kDesnormal, off);
    return;
  }
  // Any other count or mask: channel by channel, the offset running on across channels.
  uint32_t bit = 1;
  const uint32_t lado = canales > 0 ? uint32_t(canales) : 0;
  for (uint32_t c = 0; c < lado; ++c, bit = (bit << 1) | (bit >> 31)) {
    if ((mascara & bit) == 0) {
      for (uint32_t i = 0; i < marcos; ++i) E32(m, out + 4 * (i * lado + c), L32(m, in + 4 * (i * lado + c)));
      continue;
    }
    if (marcos == 0) continue;
    const uint32_t o = 4 * c;
    float x1 = Lf(m, s + 332 + o), x2 = Lf(m, s + 396 + o), y1 = Lf(m, s + 460 + o), y2 = Lf(m, s + 524 + o);
    for (uint32_t i = 0; i < marcos; ++i) {
      const uint32_t a = 4 * (i * lado + c);
      const float xin = Lf(m, in + a) + off;
      off = -off;
      const float y = Suma<Orden::kE>(k, xin, x1, x2, y1, y2) / k.c588;
      x2 = x1;
      x1 = xin;
      y2 = y1;
      y1 = y;
      Ef(m, out + a, y);
    }
    Ef(m, s + 332 + o, x1);
    Ef(m, s + 396 + o, x2);
    Ef(m, s + 460 + o, y1);
    Ef(m, s + 524 + o, y2);
  }
  if (canales > 0) Ef(m, kDesnormal, off);
}

inline bool BiquadPuede(const PPCContext& ctx, uint8_t* base) { return BiquadPuede(ctx, MemGuest{base}); }

inline void Biquad_(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint64_t bytes = ctx.r7.s32 > 0 ? uint64_t(ctx.r6.u32) * uint64_t(ctx.r7.s32) * 4 : 0;
  ConMemoria(base,
             {Rango{ctx.r4.u32, ctx.r4.u32 + bytes}, Rango{ctx.r5.u32, ctx.r5.u32 + bytes},
              Rango{ctx.r3.u32 + 36ull, ctx.r3.u32 + 612ull}, Rango{kDesnormal, kDesnormal + 4ull}},
             [&](const auto& m) { BiquadCon(ctx, m); });
  ctx.r3.u64 = 0;
}

}  // namespace fh1::mezcla
