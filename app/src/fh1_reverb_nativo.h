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

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

extern "C" REX_FUNC(__imp__sub_8300C100);

namespace fh1::reverb {

constexpr uint32_t kTamEstado = 1452;  // the bytes of S the function reads or writes (S+4 .. S+1451)

inline uint8_t* Hp(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }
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

// fmadds where the generated code computes it as a double fma rounded to float.
inline float FmaD(float a, float b, float c) { return float(std::fma(double(a), double(b), double(c))); }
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
  if (s == 0 || uint64_t(s) + kTamEstado > 0xE0000000ull) return r.motivo = "S null or past 0xE0000000", false;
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
    if (fin > 0x100000000ull || ((r.dir[i] >= 0xE0000000u) != (fin - 1 >= 0xE0000000u))) {
      r.a = i;
      return r.motivo = "a range past 4 GB or across 0xE0000000", false;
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

  // 1. The input's offset.
  if (canales == 6 || canales == 8) {
    float k[12];
    const uint32_t orden6[3] = {0x8227EBC0, 0x8227EBD0, 0x8227EBB0};
    const uint32_t orden8[2] = {0x8227EBC0, 0x8227EBB0};
    const uint32_t grupos = marcos >> 2, palabras = canales == 6 ? 24 : 32;
    if (canales == 6) {
      for (int v = 0; v < 3; ++v)
        for (int w = 0; w < 4; ++w) k[v * 4 + w] = Lf(base, orden6[v] + 4 * w);
    } else {
      for (int v = 0; v < 2; ++v)
        for (int w = 0; w < 4; ++w) k[v * 4 + w] = Lf(base, orden8[v] + 4 * w);
    }
    for (uint32_t g = 0; g < grupos; ++g) {
      const uint32_t a = in + g * palabras * 4;
      for (uint32_t w = 0; w < palabras; ++w) {
        const float c = canales == 6 ? k[w % 12] : k[((w >> 3) & 1) * 4 + (w & 3)];
        Ef(base, a + 4 * w, Lf(base, a + 4 * w) + c);
      }
    }
  } else if (canales > 0) {
    const float k = 1.0000000036274937e-15f;  // the float at 0x8227EBA8 (0x26901D7D), folded as the copy does
    const uint32_t paso = uint32_t(canales) * 8;
    for (int32_t c = 0; c < canales; ++c) {
      if (marcos != 0) {
        uint32_t a = in + 4 * c;
        for (uint32_t i = 0, n = ((marcos - 1) >> 1) + 1; i < n; ++i, a += paso) Ef(base, a, Lf(base, a) + k);
      }
      if (marcos > 1) {
        uint32_t a = in + 4 * c + uint32_t(canales) * 4;
        for (uint32_t i = 0, n = ((marcos - 2) >> 1) + 1; i < n; ++i, a += paso) Ef(base, a, Lf(base, a) - k);
      }
    }
  }

  // 2. The mono downmix, called as the copy calls it (frame of 512 bytes).
  {
    const PPCRegister r1 = ctx.r1, r3 = ctx.r3, r4 = ctx.r4, r6 = ctx.r6, r7 = ctx.r7;
    const uint64_t lr = ctx.lr;
    const uint32_t marco = r1.u32 - 512;
    E32(base, marco, r1.u32);
    ctx.r1.u32 = marco;
    ctx.r3 = r3;
    ctx.r4 = r7;
    ctx.r5 = r6;
    ctx.r6 = r4;
    ctx.lr = 0x8300D7F0;
    __imp__sub_8300C100(ctx, base);
    ctx.r1 = r1;
    ctx.lr = lr;
    ctx.r12.u64 = lr;
  }

  // 3. The block's latches.
  {
    const uint32_t w = L32(base, s + 1220), m = L32(base, s + 1216);
    for (uint32_t i = 0; i < 9; ++i) {
      const uint32_t d = L32(base, s + 1128 + 4 * i), p = L32(base, s + 1164 + 4 * i);
      E32(base, s + 1224 + 4 * i, (d + w - 1) & m);
      if (d == p) {
        E8(base, s + 1200 + i, 0);
      } else {
        E8(base, s + 1200 + i, 1);
        E32(base, s + 1164 + 4 * i, d);
        E32(base, s + 1260 + 4 * i, (p + w - 1) & m);
      }
    }
  }
  for (uint32_t i = 0; i < 8; ++i) {
    const uint32_t o = 4 * i;
    const uint32_t wp = L32(base, s + 956 + o), d = L32(base, s + 788 + o), d2 = L32(base, s + 852 + o);
    const uint32_t m = L32(base, s + 924 + o), p = L32(base, s + 820 + o);
    E32(base, s + 988 + o, (wp + d - 1) & m);
    E32(base, s + 1052 + o, (wp + d2 - 1) & m);
    if (d == p) {
      E8(base, s + 916 + i, 0);
    } else {
      E8(base, s + 916 + i, 1);
      E32(base, s + 1020 + o, (wp + p - 1) & m);
      E32(base, s + 820 + o, d);
    }
    const uint32_t g_bits = L32(base, s + 508 + o);
    const float g = Lf(base, s + 508 + o), g_prev = Lf(base, s + 572 + o);
    E32(base, s + 540 + o, g_bits);
    uint32_t viejo = g_bits;
    if (!(g == g_prev)) {
      if (L8(base, s + 916 + i) == 0) {
        E8(base, s + 916 + i, 1);
        E32(base, s + 1020 + o,
            (L32(base, s + 956 + o) + L32(base, s + 820 + o) - 1) & L32(base, s + 924 + o));
      }
      viejo = L32(base, s + 572 + o);
      E32(base, s + 572 + o, L32(base, s + 540 + o));
    }
    E32(base, s + 604 + o, viejo);
    const uint32_t a_bits = L32(base, s + 76 + o);
    const float a = Lf(base, s + 76 + o), a_prev = Lf(base, s + 212 + o);
    E32(base, s + 116 + o, a_bits);
    Ef(base, s + 148 + o, 1.0f - a);
    if (a == a_prev) {
      E8(base, s + 108 + i, 0);
    } else {
      E8(base, s + 108 + i, 1);
      E32(base, s + 180 + o, L32(base, s + 212 + o));
      E32(base, s + 212 + o, L32(base, s + 116 + o));
    }
  }
  // value at a -> b; previous at c; on a change the old one goes to d, flag f = 1 and c = the value.
  auto parametro = [&](uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t f) {
    const uint32_t v = L32(base, s + a), p = L32(base, s + c);
    float fv, fp;
    std::memcpy(&fv, &v, 4);
    std::memcpy(&fp, &p, 4);
    E32(base, s + b, v);
    if (fv == fp) {
      E8(base, s + f, 0);
    } else {
      E32(base, s + d, p);
      E8(base, s + f, 1);
      E32(base, s + c, v);
    }
  };
  parametro(660, 668, 676, 672, 664);
  parametro(656, 684, 692, 688, 680);
  parametro(16, 24, 32, 28, 20);
  parametro(636, 644, 652, 648, 640);
  parametro(696, 704, 712, 708, 700);

  if (marcos == 0) return;

  // 4. The frames, on locals.
  const uint32_t mono = L32(base, s + 4);
  const bool fa = L8(base, s + 20) != 0, fb = L8(base, s + 640) != 0, fc = L8(base, s + 700) != 0;
  const bool fd = L8(base, s + 680) != 0, fe = L8(base, s + 664) != 0;
  const float a_n = Lf(base, s + 24), a_v = Lf(base, s + 28), b_n = Lf(base, s + 644), b_v = Lf(base, s + 648);
  const float c_n = Lf(base, s + 704), c_v = Lf(base, s + 708), d_n = Lf(base, s + 684), d_v = Lf(base, s + 688);
  const float e_n = Lf(base, s + 668), e_v = Lf(base, s + 672);
  float lp1 = Lf(base, s + 36), lp2 = Lf(base, s + 40);
  const bool biquad = !(Lf(base, s + 64) == 0.0f);
  const float q44 = Lf(base, s + 44), q48 = Lf(base, s + 48), q52 = Lf(base, s + 52), q56 = Lf(base, s + 56);
  const float q60 = Lf(base, s + 60);
  float q68 = Lf(base, s + 68), q72 = Lf(base, s + 72);
  const uint32_t m = L32(base, s + 1216), pre = L32(base, s + 1084);
  uint32_t w = L32(base, s + 1220), r0 = L32(base, s + 1224), r0v = L32(base, s + 1260);
  const bool f1200 = L8(base, s + 1200) != 0;
  const uint32_t ma = L32(base, s + 1428), ba = L32(base, s + 1396), mb = L32(base, s + 1432), bb = L32(base, s + 1400);
  uint32_t a1444 = L32(base, s + 1444), a1436 = L32(base, s + 1436);
  uint32_t a1448 = L32(base, s + 1448), a1440 = L32(base, s + 1440);
  const float g716 = Lf(base, s + 716);
  const uint32_t mt = L32(base, s + 1360), bt = L32(base, s + 1296);
  uint32_t pt[8];
  for (int k = 0; k < 8; ++k) pt[k] = L32(base, s + 1364 + 4 * k);
  const int32_t lineas = int32_t(L32(base, s + 720));
  uint32_t rl[8], rlv[8], rp[8], rpv[8], wp[8], cp[8], mk[8], bl[8];
  bool frl[8], f916[8], f108[8];
  float g540[8], g604[8], a116[8], a180[8], b148[8];
  for (uint32_t j = 0; j < 8; ++j) {
    const uint32_t o = 4 * j;
    rl[j] = L32(base, s + 1228 + o);
    rlv[j] = L32(base, s + 1264 + o);
    frl[j] = L8(base, s + 1201 + j) != 0;
    rp[j] = L32(base, s + 988 + o);
    rpv[j] = L32(base, s + 1020 + o);
    wp[j] = L32(base, s + 956 + o);
    cp[j] = L32(base, s + 1052 + o);
    mk[j] = L32(base, s + 924 + o);
    bl[j] = L32(base, s + 724 + o);
    f916[j] = L8(base, s + 916 + j) != 0;
    f108[j] = L8(base, s + 108 + j) != 0;
    g540[j] = Lf(base, s + 540 + o);
    g604[j] = Lf(base, s + 604 + o);
    a116[j] = Lf(base, s + 116 + o);
    a180[j] = Lf(base, s + 180 + o);
    b148[j] = Lf(base, s + 148 + o);
  }
  const uint32_t p500 = L32(base, s + 500), p504 = L32(base, s + 504);
  float st[8];
  for (int k = 0; k < 8; ++k) st[k] = Lf(base, p500 + 4 * k);
  float o504[24];
  const uint32_t lado = canales > 0 ? uint32_t(canales) : 0;
  const int32_t por_canal = canales > 0 ? 8 / canales : 0;
  const uint32_t de_out_a_in = in - out;

  for (uint32_t n = 0; n < marcos; ++n) {
    const float fn = float(n), fr = float(marcos - n);
    const float x = Lf(base, mono + 4 * n);
    const float a = fa ? Rampa(a_v, a_n, fn, fr, inv) : a_n;
    const float b = fb ? Rampa(b_v, b_n, fn, fr, inv) : b_n;
    const float c = fc ? Rampa(c_v, c_n, fn, fr, inv) : c_n;
    const float oma = 1.0f - a;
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
    Ef(base, pre + 4 * w, y);
    r0 = (r0 - 1) & m;
    const float d = fd ? Rampa(d_v, d_n, fn, fr, inv) : d_n;
    float e0 = Lf(base, pre + 4 * r0) * d;
    if (f1200) {
      r0v = (r0v - 1) & m;
      const float viejo = Lf(base, pre + 4 * r0v) * d;
      e0 = Rampa(viejo, e0, fn, fr, inv);
    }
    a1444 = (a1444 - 1) & ma;
    a1436 = (a1436 - 1) & ma;
    const float v9 = float(-std::fma(double(g716), double(e0), -double(Lf(base, ba + 4 * a1444))));
    Ef(base, ba + 4 * a1436, FmaD(g716, v9, e0));
    a1448 = (a1448 - 1) & mb;
    a1440 = (a1440 - 1) & mb;
    const float v4 = -std::fma(g716, v9, -Lf(base, bb + 4 * a1448));
    Ef(base, bb + 4 * a1440, std::fma(g716, v4, v9));
    float tap[8];
    tap[0] = v4;
    pt[0] = (pt[0] - 1) & mt;
    Ef(base, bt + 4 * pt[0], v4);
    for (int k = 1; k < 8; ++k) {
      pt[k] = (pt[k] - 1) & mt;
      tap[k] = Lf(base, bt + 4 * pt[k]);
    }
    for (int32_t j = 0; j < lineas; ++j) {
      rl[j] = (rl[j] - 1) & m;
      float v = Lf(base, pre + 4 * rl[j]);
      if (frl[j]) {
        rlv[j] = (rlv[j] - 1) & m;
        v = Rampa(Lf(base, pre + 4 * rlv[j]), v, fn, fr, inv);
      }
      const float e = fe ? Rampa(e_v, e_n, fn, fr, inv) : e_n;
      rp[j] = (rp[j] - 1) & mk[j];
      float acc = e * v;
      if (f916[j]) {
        rpv[j] = (rpv[j] - 1) & mk[j];
        const float m1 = Lf(base, bl[j] + 4 * rp[j]) * g540[j];
        const float m7 = Lf(base, bl[j] + 4 * rpv[j]) * g604[j];
        const float m9 = m1 * fn;
        acc = FmaD(std::fma(m7, fr, m9), inv, acc);
      } else {
        acc = FmaD(Lf(base, bl[j] + 4 * rp[j]), g540[j], acc);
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
    // The rotation pair (vmaddfp: v12 = {b,-b,b,-b}, v11 = {b,b,-b,-b}, v9 = {b} x4, v8 = {-b} x4).
    {
      const float nb = -b;
      const simde__m128 v12 = simde_mm_setr_ps(b, nb, b, nb), v11 = simde_mm_setr_ps(b, b, nb, nb);
      const simde__m128 v9 = simde_mm_set1_ps(b), v8 = simde_mm_set1_ps(nb);
      const simde__m128 x0 = simde_mm_loadu_ps(st), x1 = simde_mm_loadu_ps(st + 4);
      const simde__m128 y0 = simde_mm_fmadd_ps(v12, simde_mm_shuffle_ps(x0, x0, SIMDE_MM_SHUFFLE(2, 3, 0, 1)), x0);
      const simde__m128 z0 = simde_mm_fmadd_ps(v11, simde_mm_shuffle_ps(y0, y0, SIMDE_MM_SHUFFLE(1, 0, 3, 2)), y0);
      const simde__m128 y1 = simde_mm_fmadd_ps(v12, simde_mm_shuffle_ps(x1, x1, SIMDE_MM_SHUFFLE(2, 3, 0, 1)), x1);
      const simde__m128 z1 = simde_mm_fmadd_ps(v11, simde_mm_shuffle_ps(y1, y1, SIMDE_MM_SHUFFLE(1, 0, 3, 2)), y1);
      simde_mm_storeu_ps(o504 + 0, y0);
      simde_mm_storeu_ps(o504 + 4, y1);
      simde_mm_storeu_ps(o504 + 8, z0);
      simde_mm_storeu_ps(o504 + 12, z1);
      simde_mm_storeu_ps(o504 + 16, simde_mm_fmadd_ps(v9, z1, z0));
      simde_mm_storeu_ps(o504 + 20, simde_mm_fmadd_ps(v8, z0, z1));
    }
    for (int j = 0; j < 7; ++j) Ef(base, bl[j] + 4 * wp[j], o504[17 + j]);
    Ef(base, bl[7] + 4 * wp[7], o504[16]);
    // The channels.
    const uint32_t fila = out + 4 * n * lado;
    uint32_t bit = 1;
    for (uint32_t ch = 0; ch < lado; ++ch, bit = (bit << 1) | (bit >> 31)) {
      const uint32_t destino = fila + 4 * ch, fuente = destino + de_out_a_in;
      if ((mascara_canales & bit) == 0) {
        E32(base, destino, L32(base, fuente));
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
          d0 = Lf(base, bl[l] + 4 * cp[l]) + d0;
          cp[l1] = (cp[l1] - 1) & mk[l1];
          d1 = Lf(base, bl[l1] + 4 * cp[l1]) + d1;
          k += 2;
          l = l1 + lado;
        } while (k < por_canal - 1);
      }
      if (k < por_canal) {
        tl = tap[l];
        cp[l] = (cp[l] - 1) & mk[l];
        dl = Lf(base, bl[l] + 4 * cp[l]);
      }
      const float s1b = tl + s1, d1b = dl + d1;
      const float s_total = s1b + s0, d_total = d1b + d0;
      if (seco == 0.0) {
        Ef(base, destino, s_total + d_total);
      } else {
        const float mezcla = float(std::fma(double(Lf(base, fuente)), seco, double(s_total)));
        Ef(base, destino, mezcla + d_total);
      }
    }
  }

  Ef(base, s + 36, lp1);
  Ef(base, s + 40, lp2);
  Ef(base, s + 68, q68);
  Ef(base, s + 72, q72);
  E32(base, s + 1220, w);
  E32(base, s + 1224, r0);
  E32(base, s + 1260, r0v);
  E32(base, s + 1444, a1444);
  E32(base, s + 1436, a1436);
  E32(base, s + 1448, a1448);
  E32(base, s + 1440, a1440);
  for (int k = 0; k < 8; ++k) E32(base, s + 1364 + 4 * k, pt[k]);
  for (uint32_t j = 0; j < 8; ++j) {
    const uint32_t o = 4 * j;
    E32(base, s + 1228 + o, rl[j]);
    E32(base, s + 1264 + o, rlv[j]);
    E32(base, s + 988 + o, rp[j]);
    E32(base, s + 1020 + o, rpv[j]);
    E32(base, s + 956 + o, wp[j]);
    E32(base, s + 1052 + o, cp[j]);
  }
  for (int k = 0; k < 8; ++k) Ef(base, p500 + 4 * k, st[k]);
  for (int k = 0; k < 24; ++k) Ef(base, p504 + 4 * k, o504[k]);
}

}  // namespace fh1::reverb
