// FH1-nx: hand-written natives of the game's vehicle physics (docs/native-plan.md, phase 1).
//
// sub_82D21DB0, the tyre forces (FuerzasNeumatico): one wheel's force and torque from its contact. The wheel object
// O (r3) holds its normal vector (O+192), its frame W (O+112, three rows), the tyre's tuning (O+6272-6512) and the
// contact's load; it reads a piecewise-linear curve from a table in the game's data (0x834AA384), the constant at
// 0x82000D28, and gravity (9.80665). It adds the force to the vector at r4 and the torque to the vector at r5, and
// stores six floats in O (6332, 6336, 7404, 8428, 9452, 10476). Its callers read nothing it leaves in volatile
// registers (both call sites reload what they use), so its visible effects are those memory writes and the three
// words it stores into its caller's parameter area (r1+20 O, +28 r4, +36 r5).
//
// Exactness: every operation is the generated copy's own, in its order, with its rounding: scalar floats are doubles
// rounded to single after each operation (double(float(x))); fmadds a float fma, fnmsubs a double fma rounded; the
// vector operations call the same simde and rex::ppc helpers as the generated code, on vectors in its lane order (the
// guest's word 0 in lane 3). What is gone: the guest stack round trips (the original compiler spilled its vectors and
// the wheel frame's rows below r1 and read them back; here they are the values themselves), the physical-view check
// on each of the ~280 memory accesses (each region is resolved once), and the context. It declines (the generated
// copy runs) for an unaligned wheel or stack, regions that cross a host mapping boundary, output vectors that overlap
// each other, the wheel or the stack frame, and outside fixed FP mode.
//
// tools/reverb_test/fisica_test.cpp compares it with the generated copy on random wheels, word for word.

#pragma once

#include "pinyon_shift_pch.h"

#include "fh1_fisica_nativo_campos.h"
#include "fh1_tu4_natives.h"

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
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace fh1::fisica {

using V = simde__m128;

// The guest's bytes at a host address: vectors through the generated code's VectorMaskL (lvx/stvx), words swapped.
// On AArch64, rev64 + ext #8 performs the exact 16-byte reversal in 2 cycles with zero constant-table load.
inline V LoadV(const uint8_t* h) {
#if defined(__aarch64__) || defined(_M_ARM64)
  const uint8x16_t b = vrev64q_u8(vld1q_u8(h));
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vextq_u8(b, b, 8)));
#else
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(h)),
                                                     simde_mm_load_si128((const simde__m128i*)rex::ppc::VectorMaskL)));
#endif
}
inline void StoreV(uint8_t* h, V v) {
#if defined(__aarch64__) || defined(_M_ARM64)
  const uint8x16_t b = vrev64q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v)));
  vst1q_u8(h, vextq_u8(b, b, 8));
#else
  simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(h),
                        simde_mm_shuffle_epi8(simde_mm_castps_si128(v), simde_mm_load_si128((const simde__m128i*)rex::ppc::VectorMaskL)));
#endif
}
inline uint32_t Load32(const uint8_t* h) {
  uint32_t v;
  std::memcpy(&v, h, 4);
  return __builtin_bswap32(v);
}
inline void Store32(uint8_t* h, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(h, &v, 4);
}
// lfs: the single's bits, widened as the generated code does (double(temp.f32)).
inline double LoadF(const uint8_t* h) {
  const uint32_t u = Load32(h);
  float f;
  std::memcpy(&f, &u, 4);
  return double(f);
}
inline uint32_t BitsF(double d) {
  const float f = float(d);
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return u;
}

// The scalar operations, as the generated code writes them.
inline double Fs(double x) { return double(float(x)); }  // frsp, and every single-precision result
inline double Fsel(double a, double b, double c) { return a >= 0.0 ? b : c; }
inline double FmaS(double a, double b, double c) { return rex::ppc::FmaddsSingle(a, b, c); }    // fmadds
inline double Fnms(double a, double b, double c) { return -rex::ppc::FmaddsSingle(a, b, -c); }  // fnmsubs
// lfs of a word an stvx put on the stack: the guest's word 0, the host's lane 3.
inline double Lane3(V v) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return double(vgetq_lane_f32(simde__m128_to_neon_f32(v), 3));
#else
  alignas(16) float f[4];
  simde_mm_store_ps(f, v);
  return double(f[3]);
#endif
}
// stfs to the stack, lvlx of it, vspltw 0: the single in every lane.
inline V SplatF(double d) { return simde_mm_castsi128_ps(simde_mm_set1_epi32(int(BitsF(d)))); }
// lvlx of a word in guest memory, vspltw 0: its bits in every lane.
inline V SplatW(const uint8_t* h) { return simde_mm_castsi128_ps(simde_mm_set1_epi32(int(Load32(h)))); }

// The vector operations, as the generated code writes them.
inline V Mul(V a, V b) { return simde_mm_mul_ps(a, b); }
inline V Add(V a, V b) { return simde_mm_add_ps(a, b); }
inline V Sub(V a, V b) { return simde_mm_sub_ps(a, b); }
inline V Fma(V a, V b, V c) { return simde_mm_fmadd_ps(a, b, c); }  // vmaddfp: a * b + c
inline V Nms(V a, V b, V c) {  // vnmsubfp: -(a * b - c)
  return simde_mm_xor_ps(simde_mm_fmsub_ps(a, b, c), simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))));
}
inline V Rsq(V x) {  // vrsqrtefp — matches generated REX_VRSQRTEFP (tools/vmx_float_macros.py)
#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(REX_VMX_FAST_ESTIMATES)
  const float32x4_t v = simde__m128_to_neon_f32(x);
  const float32x4_t e0 = vrsqrteq_f32(v);
  float32x4_t e = vmulq_f32(e0, vrsqrtsq_f32(vmulq_f32(v, e0), e0));
  e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e));
  const uint32x4_t special = vorrq_u32(vceqq_f32(e0, vdupq_n_f32(0.0f)),
                                       vceqq_f32(vabsq_f32(e0), vdupq_n_f32(__builtin_inff())));
  const V est = simde__m128_from_neon_f32(vbslq_f32(special, e0, e));
#else
  const V est = simde_mm_div_ps(simde_mm_set1_ps(1), simde_mm_sqrt_ps(x));
#endif
  return simde_mm_blendv_ps(est, simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7FC00000)),
                            simde_mm_cmplt_ps(x, simde_mm_setzero_ps()));
}
inline V Dot3(V a, V b) { return rex::ppc::simde_mm_vmsum3fp128(a, b); }  // vmsum3fp128
inline V Cmpeq(V a, V b) { return simde_mm_cmpeq_ps(a, b); }
inline V Sel(V a, V b, V m) {  // vsel: b where the mask is set, a elsewhere
  const simde__m128i mi = simde_mm_castps_si128(m);
  return simde_mm_castsi128_ps(simde_mm_or_si128(simde_mm_andnot_si128(mi, simde_mm_castps_si128(a)),
                                                 simde_mm_and_si128(mi, simde_mm_castps_si128(b))));
}
// vspltw (word 0: 0xFF, 1: 0xAA, 2: 0x55) and vpermwi (135: 0x78, 99: 0x9C), as shuffles of the host lanes.
#define FH1_SHUF(v, imm) simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v), (imm)))

// What sub_82D21DB0 writes, computed before anything is written (the verify mode compares it with the generated
// copy's writes).
struct Neumatico {
  V fuerza, par;  // the vectors at r4 and r5 (host lane order)
  uint32_t o6332, o6336, o7404, o8428, o9452, o10476;  // the singles' bits
};

// The host addresses the function touches, resolved once. False: decline.
struct Regiones21DB0 {
  uint8_t* o;   // the wheel, O .. O+10512
  uint8_t* a;   // r4's vector (16-byte aligned block)
  uint8_t* b;   // r5's vector
  uint8_t* sp;  // r1 (the three caller-area words)
  const uint8_t* tabla;   // 0x834AA384, four singles
  const uint8_t* k0d28;   // 0x82000D28
};

inline bool UnaRegion(uint32_t a, uint32_t n) {
  const uint64_t ultimo = uint64_t(a) + n - 1;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) == rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
}
inline uint8_t* Hp(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

inline bool Solapan(uint32_t a, uint32_t na, uint32_t b, uint32_t nb) {
  return uint64_t(a) < uint64_t(b) + nb && uint64_t(b) < uint64_t(a) + na;
}

inline bool Resolver21DB0(uint8_t* base, uint32_t o, uint32_t a, uint32_t b, uint32_t sp, Regiones21DB0& r) {
  constexpr uint32_t kO = Coche(10512) + 4, kPilaBajo = 544, kPilaAlto = 40;
  const uint32_t ab = a & ~0xFu, bb = b & ~0xFu;
  if ((o & 0xF) || (sp & 0xF) || !UnaRegion(o, kO) || !UnaRegion(ab, 16) || !UnaRegion(bb, 16) ||
      !UnaRegion(sp - kPilaBajo, kPilaBajo + kPilaAlto) || ab == bb || Solapan(ab, 16, o, kO) ||
      Solapan(bb, 16, o, kO) || Solapan(ab, 16, sp - kPilaBajo, kPilaBajo + kPilaAlto) ||
      Solapan(bb, 16, sp - kPilaBajo, kPilaBajo + kPilaAlto) || Solapan(o, kO, sp - kPilaBajo, kPilaBajo + kPilaAlto)) {
    return false;
  }
  r.o = Hp(base, o);
  r.a = Hp(base, ab);
  r.b = Hp(base, bb);
  r.sp = Hp(base, sp);
  r.tabla = Hp(base, FH1_ADDR(0x834AA384u));
  r.k0d28 = Hp(base, 0x82000D28u);
  return true;
}

// The computation, in the generated copy's order; the comments name the guest instructions' lines of the listing
// (generated code of sub_82D21DB0). Registers keep their guest names.
inline Neumatico FuerzasNeumatico(const Regiones21DB0& m, double* depurar = nullptr) {
  const uint8_t* o = m.o;
  const uint8_t* w = o + 112;  // r11: the wheel's frame, three rows
  const V cero = simde_mm_setzero_ps();  // v62 (vspltisw 0)
  const V v13 = simde_mm_set1_ps(0.5f);  // vcsxwfp128 of 1 by 1: 0.5
  const V fila0 = LoadV(w), fila1 = LoadV(w + 16), fila2 = LoadV(w + 32);

  V v63 = LoadV(o + 192);
  V v61 = Dot3(v63, v63);
  V v60 = LoadV(o + 6432);
  V v7 = fila0;
  V v59 = FH1_SHUF(v60, 0x55);
  V v58 = fila2;
  V v9 = FH1_SHUF(v60, 0xAA);
  V v57 = v58;
  V v2 = FH1_SHUF(v60, 0xFF);
  v60 = LoadV(o + 6480);
  V v11 = fila1;
  V v6 = v7;
  V v5 = Mul(v59, v58);
  v59 = FH1_SHUF(v60, 0x55);
  V v10 = v11;
  V v4 = FH1_SHUF(v60, 0xAA);
  V v3 = Mul(v59, v57);
  V v1 = FH1_SHUF(v60, 0xFF);
  double f0 = LoadF(o + 6304);
  double f13 = LoadF(o + 6276);
  V v0 = Rsq(v61);
  V v8 = v61;
  V v12 = Mul(v61, v13);
  double f3 = LoadF(o + 6284);
  v11 = Fma(v9, v11, v5);
  double f12 = LoadF(o + 6312);
  const V v31 = Cmpeq(v61, cero);
  double f2 = LoadF(o + 6288);
  double f11 = LoadF(o + 6320);
  v10 = Fma(v4, v10, v3);
  double f7 = Fs(f0 * f13);
  double f4 = Fs(f12 * f3);
  v61 = fila2;  // lvx from r1-416
  const double f31 = Fs(f11 * f2);
  v9 = Mul(v0, v0);
  v11 = Fma(v2, v7, v11);
  v10 = Fma(v1, v6, v10);
  v7 = Nms(v12, v9, v13);
  v0 = Fma(v0, v7, v0);
  v0 = Mul(v63, v0);
  v60 = fila2;  // r1-464
  v61 = Dot3(v63, v61);
  const double f30 = 0.0;
  f11 = LoadF(m.k0d28);
  const double f29 = -1.0;
  v12 = Sel(v0, v8, v31);
  v60 = Dot3(v12, v60);
  f0 = Lane3(v61);  // r1-528
  const V s320 = v60;  // r1-320
  double f1 = (f0 > f30) ? f11 : f29;

  // 103-169
  double f6 = std::fabs(f0);
  double f5 = LoadF(o + 6400);
  v61 = fila2;
  f12 = LoadF(m.tabla + 4);  // 0x834AA388
  f13 = LoadF(m.tabla + 0);  // 0x834AA384
  double f9 = Fs(f13 - f12);
  double f10 = LoadF(m.tabla + 8);
  double f8 = LoadF(m.tabla + 12);
  double f28 = Fs(f8 - f10);
  v60 = Dot3(v63, fila0);
  double f27 = Fsel(f9, f12, f13);
  f13 = Fsel(f9, f13, f12);
  f9 = Lane3(v60);
  const bool gt9 = f9 > f30;
  f13 = Fs(f13);
  f12 = Fs(f27);
  double f26 = Fs(f13 - f12);
  f27 = Fs(f6 - f12);
  f13 = Fs(f6 - f13);
  f12 = Fs(f12 - f6);
  f6 = Fs(f27 / f26);
  f6 = FmaS(f6, f28, f10);
  f13 = Fsel(f13, f8, f6);
  f13 = Fsel(f12, f10, f13);
  f13 = Fs(f13);
  f13 = Fs(f13 * f5);
  f13 = -f13;
  f13 = Fs(f13 * f0);
  f13 = Fs(f13 * f0);
  f13 = Fs(f13 * f1);
  f13 = Fs(f13 * f7);
  v60 = Mul(v61, SplatF(f13));
  f5 = gt9 ? f11 : f29;

  // 174-246
  v61 = fila0;
  v59 = v61;
  f13 = Fs(f9 * f9);
  f12 = LoadF(o + 6408);
  f10 = LoadF(o + 6412);
  f12 = -f12;
  f10 = -f10;
  f13 = Fs(f13 * f5);
  f13 = Fs(f13 * f7);
  f12 = Fs(f12 * f13);
  v58 = SplatF(f12);
  f13 = Fs(f10 * f13);
  v57 = SplatF(f13);
  v8 = Mul(v59, v57);
  v7 = Mul(v61, v58);
  v59 = Dot3(v63, fila1);  // r1-368
  v61 = Add(v7, v8);
  f8 = Lane3(v59);
  const bool gt8 = f8 > f30;
  v59 = Add(v60, v61);
  f6 = gt8 ? f11 : f29;

  // 247-360
  f10 = LoadF(o + 6424);
  f13 = LoadF(o + 6404);
  f28 = Fs(f10 - f11);
  f27 = -f13;
  f12 = Lane3(s320);
  f13 = 1.0;
  double f25 = LoadF(o + 6416);
  f26 = Fsel(f28, f13, f10);
  f27 = Fs(f27 * f8);
  f28 = Fsel(f28, f10, f13);
  f10 = 0.0;
  double f24 = -f25;
  v57 = Dot3(v63, fila1);
  f26 = Fs(f26);
  f8 = Fs(f27 * f8);
  f28 = Fs(f28);
  f27 = Fs(f12 - f26);
  f8 = Fs(f8 * f6);
  double f23 = Fs(f28 - f26);
  f6 = Fs(f26 - f12);
  f26 = Lane3(v57);
  f28 = Fs(f12 - f28);
  f8 = Fs(f8 * f7);
  v61 = SplatF(f8);
  f27 = Fs(f27 / f23);
  f8 = Fsel(f28, f13, f27);
  v58 = SplatF(f26);
  f8 = Fsel(f6, f10, f8);
  f8 = Fs(f8);
  v58 = Mul(fila1, v58);  // r1-256
  v61 = Mul(fila1, v61);  // r1-480
  f6 = LoadF(o + 6420);
  f7 = -f6;
  const int32_t r9 = int32_t(Load32(o + 6328));
  f8 = Fs(f8 * f0);
  v58 = Sub(v63, v58);
  v63 = Add(v59, v61);
  f8 = Fs(f8 * f0);
  v59 = Dot3(v58, v58);
  f28 = Fs(f24 * f8);
  f8 = Fs(f7 * f8);
  f28 = Fs(f28 * f4);
  f27 = Fs(f8 * f31);
  f8 = Lane3(v59);
  f26 = Fs(f8 * f24);
  f8 = Fs(f8 * f7);
  f7 = Fs(f26 * f3);
  f8 = Fs(f8 * f2);
  f7 = Fsel(f25, f28, f7);
  f6 = Fsel(f6, f27, f8);

  // 361-437
  if (r9 == 0) {
    f8 = LoadF(o + 6460);
    f3 = Fs(f8 - f11);
    f2 = LoadF(o + 6448);
    f27 = LoadF(o + 6452);
    f2 = -f2;
    f27 = -f27;
    f28 = LoadF(o + 6272);
    f26 = LoadF(o + 6456);
    f26 = -f26;
    v58 = fila2;  // r1-416
    v59 = fila0;  // r1-496
    f25 = Fsel(f3, f13, f8);
    f8 = Fsel(f3, f8, f13);
    f3 = Fs(f2 * f0);
    f2 = Fs(f27 * f9);
    f27 = Fs(f25);
    f8 = Fs(f8);
    f3 = Fs(f3 * f0);
    f2 = Fs(f2 * f9);
    f25 = Fs(f12 - f27);
    f24 = Fs(f8 - f27);
    f3 = Fs(f3 * f28);
    f2 = Fs(f2 * f28);
    f8 = Fs(f12 - f8);
    f27 = Fs(f27 - f12);
    f28 = Fs(f25 / f24);
    f3 = Fs(f3 * f1);
    v57 = SplatF(f3);
    f3 = Fs(f2 * f5);
    const V v56 = SplatF(f3);
    f8 = Fsel(f8, f13, f28);
    v58 = Mul(v58, v57);
    f8 = Fsel(f27, f10, f8);
    v59 = Mul(v59, v56);
    v57 = Add(v7, v58);
    f8 = Fs(f8);
    v58 = Add(v58, v59);
    v7 = Add(v57, v59);
    f8 = Fs(f8 * f26);
    v63 = Add(v63, v58);
    f8 = Fs(f8 * f0);
    f8 = Fs(f8 * f0);
    f8 = Fs(f8 * f4);
  } else {
    f8 = f30;
  }

  // 438-517
  const int32_t r8 = int32_t(Load32(o + 6324));
  if (r8 == 0) {
    f4 = LoadF(o + 6508);
    f3 = Fs(f4 - f11);
    f2 = LoadF(o + 6496);
    f2 = -f2;
    f27 = LoadF(o + 6500);
    f27 = -f27;
    f28 = LoadF(o + 6280);
    f26 = LoadF(o + 6504);
    f26 = -f26;
    v59 = fila2;  // r1-416
    f25 = Fsel(f3, f13, f4);
    f4 = Fsel(f3, f4, f13);
    v58 = fila0;  // r1-496
    f3 = Fs(f2 * f0);
    f2 = Fs(f27 * f9);
    f27 = Fs(f25);
    f4 = Fs(f4);
    f3 = Fs(f3 * f0);
    f9 = Fs(f2 * f9);
    f2 = Fs(f12 - f27);
    f25 = Fs(f4 - f27);
    f3 = Fs(f3 * f28);
    f9 = Fs(f9 * f28);
    f4 = Fs(f12 - f4);
    f12 = Fs(f27 - f12);
    f2 = Fs(f2 / f25);
    f3 = Fs(f3 * f1);
    v57 = SplatF(f3);
    f9 = Fs(f9 * f5);
    const V v56 = SplatF(f9);
    f9 = Fsel(f4, f13, f2);
    f12 = Fsel(f12, f10, f9);
    v59 = Mul(v59, v57);
    v58 = Mul(v58, v56);
    f12 = Fs(f12);
    v57 = Add(v8, v59);
    v59 = Add(v59, v58);
    f12 = Fs(f12 * f26);
    v8 = Add(v57, v58);
    v63 = Add(v63, v59);
    f12 = Fs(f12 * f0);
    f0 = Fs(f12 * f0);
    f12 = Fs(f0 * f31);
  } else {
    f12 = f30;
  }

  // 518-557
  bool sin_cambio = o[6660] == 0;
  if (!sin_cambio) {
    f0 = Fs(f12 + f8);
    f0 = Fs(f0 + f6);
    f0 = Fs(f0 + f7);
    sin_cambio = f0 > f30;
  }
  if (sin_cambio) {
    f0 = f11;
  } else {
    f0 = f30;
    for (uint32_t k = 0; k < 4; ++k) {
      f9 = LoadF(o + kRuedas + 732 + kPasoRueda * k);
      f0 = Fs(f0 + f9);
    }
    f9 = LoadF(o + 352);
    f5 = LoadF(o + 6668);
    f4 = LoadF(o + 6664);
    f5 = Fs(f5 * f9);
    f4 = Fs(f4 * f9);
    uint64_t g = 0x40239D0140000000ull;  // 9.80665, folded from 0x8223689C
    std::memcpy(&f9, &g, 8);
    f5 = Fs(f5 * f9);
    f9 = Fs(f4 * f9);
    f4 = Fs(f9 - f5);
    f3 = Fsel(f4, f5, f9);
    f9 = Fsel(f4, f9, f5);
    f5 = Fs(f3);
    f9 = Fs(f9);
    f4 = Fs(f0 - f5);
    f3 = Fs(f9 - f5);
    f9 = Fs(f0 - f9);
    f0 = Fs(f5 - f0);
    f5 = Fs(f4 / f3);
    f5 = FmaS(f5, f29, f11);
    f10 = Fsel(f9, f10, f5);
    f0 = Fsel(f0, f13, f10);
    f0 = Fs(f0);
  }

  // 558-792
  Neumatico r;
  f13 = Fs(f0 * f7);
  const V s544 = SplatF(f13);  // v59: lvlx of r1-544
  f13 = Fs(f0 * f6);           // stfs to r1-504
  f10 = Fs(f0 * f8);           // r1-508
  const V s504 = SplatF(f13);  // v58
  const V s508 = SplatF(f10);  // v57
  f9 = Fs(f0 * f12);           // r1-512
  const V s512 = SplatF(f9);   // v55
  f13 = LoadF(o + 6104);
  f10 = LoadF(o + 6464);
  f9 = Fs(f11 - f13);
  f5 = Fs(f11 - f13);
  v12 = s544;
  v61 = Add(v60, v61);
  v9 = s504;
  f4 = -f6;
  V v56 = FH1_SHUF(v10, 0x78);
  v0 = fila1;  // r1-480
  v59 = s512;
  v0 = Fma(v0, v12, v7);
  V v55 = FH1_SHUF(v11, 0x78);
  v60 = s508;
  f13 = FmaS(f9, f10, f13);
  v57 = FH1_SHUF(v11, 0x9C);
  f3 = LoadF(o + 6512);
  v11 = v56;
  f10 = Fs(f11 - f5);
  v6 = v56;
  f2 = -f7;  // fneg f2,f7 (665)
  v58 = FH1_SHUF(v10, 0x9C);
  f1 = Fs(f11 - f0);
  v12 = fila1;  // r1-256
  f9 = Fs(f11 - f13);
  v12 = Fma(v12, v9, v8);
  v56 = FH1_SHUF(v0, 0x78);
  v61 = Add(v61, v0);
  v9 = FH1_SHUF(v0, 0x9C);
  v0 = v55;
  f10 = FmaS(f10, f3, f5);
  v8 = v55;
  v55 = fila1;  // r1-368
  v60 = Mul(v55, v60);
  f13 = Fnms(f8, f13, f2);
  v3 = Mul(v57, v56);
  f0 = 0.5;  // folded from 0x82000D38
  const V v54 = fila1;  // r1-432
  v59 = Mul(v54, v59);
  f9 = Fnms(f9, f8, f4);
  v55 = FH1_SHUF(v12, 0x78);
  f11 = Fs(f11 - f10);
  v61 = Add(v61, v12);
  v10 = FH1_SHUF(v12, 0x9C);
  v4 = Mul(v58, v55);
  v56 = FH1_SHUF(v60, 0x78);
  v7 = FH1_SHUF(v60, 0x9C);
  f10 = Fnms(f12, f10, f9);
  v55 = FH1_SHUF(v59, 0x78);
  v5 = FH1_SHUF(v59, 0x9C);
  v2 = Mul(v57, v56);
  f13 = Fnms(f11, f12, f13);
  v1 = Mul(v58, v55);
  v61 = Add(v61, v60);
  v12 = Nms(v11, v10, v4);
  v11 = Nms(v0, v9, v3);
  f11 = Fs(f10 * f1);
  v61 = Add(v61, v59);
  f13 = Fs(f13 * f1);
  v10 = Nms(v6, v5, v1);
  v0 = Nms(v8, v7, v2);
  f11 = Fs(f11 * f0);
  r.o10476 = r.o9452 = BitsF(f11);
  v63 = Dot3(v63, v63);
  f0 = Fs(f13 * f0);
  r.o8428 = r.o7404 = BitsF(f0);
  f0 = Fs(f12 + f8);
  const V fuerza1 = v61;  // stvx to r4
  v8 = SplatW(o + 6512);
  v9 = SplatW(o + 6464);
  v0 = Fma(v0, v9, v11);
  v12 = Fma(v10, v8, v12);
  const V v30 = Cmpeq(v63, cero);
  v10 = v63;
  f0 = Fs(f0 + f6);
  V v62 = Add(v0, v12);
  f0 = Fs(f0 + f7);
  v0 = Rsq(v63);
  v12 = Mul(v63, v13);
  f0 = -f0;
  const V par1 = v62;  // stvx to r5
  v59 = fila2;
  v11 = Mul(v0, v0);
  v62 = LoadV(o + 6384);
  v9 = fila1;
  v8 = fila0;
  v61 = LoadV(o + 6368);
  v60 = FH1_SHUF(v61, 0x55);
  v57 = v59;
  v58 = FH1_SHUF(v62, 0x55);
  const V v13b = Nms(v12, v11, v13);
  v5 = FH1_SHUF(v61, 0xAA);
  v3 = FH1_SHUF(v62, 0xAA);
  v6 = v9;
  v1 = FH1_SHUF(v61, 0xFF);
  v7 = v8;
  v4 = Mul(v60, v57);
  const V v31b = FH1_SHUF(v62, 0xFF);
  v2 = Mul(v58, v59);
  v61 = fuerza1;  // lvx of r4
  v0 = Fma(v0, v13b, v0);
  v9 = Fma(v5, v9, v4);
  v6 = Fma(v3, v6, v2);
  v0 = Mul(v63, v0);
  v12 = Fma(v1, v8, v9);
  v11 = Fma(v31b, v7, v6);
  v62 = Add(v61, v12);
  v63 = FH1_SHUF(v12, 0x78);
  const V v13c = FH1_SHUF(v12, 0x9C);
  v12 = Sel(v0, v10, v30);
  v61 = FH1_SHUF(v11, 0x9C);
  r.fuerza = v62;  // stvx to r4
  v0 = FH1_SHUF(v11, 0x78);
  v62 = par1;  // lvx of r5
  f13 = Lane3(v12);  // r1-528
  v11 = Mul(v61, v63);
  v12 = Nms(v0, v13c, v11);
  v63 = Add(v62, v12);
  r.par = v63;  // stvx to r5
  r.o6332 = BitsF(f0);
  r.o6336 = BitsF(f13);
  if (depurar) {  // the test's view of the scalar registers at the end (tools/reverb_test/fisica_test.cpp)
    const double fin[] = {f0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12};
    std::memcpy(depurar, fin, sizeof(fin));
  }
  return r;
}

// The writes, as the generated copy leaves them.
inline void Escribir21DB0(const Regiones21DB0& m, uint32_t o, uint32_t a, uint32_t b, const Neumatico& r) {
  Store32(m.sp + 20, o);
  Store32(m.sp + 28, a);
  Store32(m.sp + 36, b);
  Store32(m.o + Coche(10476), r.o10476);
  Store32(m.o + Coche(9452), r.o9452);
  Store32(m.o + Coche(8428), r.o8428);
  Store32(m.o + 7404, r.o7404);
  StoreV(m.a, r.fuerza);
  StoreV(m.b, r.par);
  Store32(m.o + 6332, r.o6332);
  Store32(m.o + 6336, r.o6336);
}


// ---- sub_82D2B168: the wheels' moving averages (MediasRuedas)
//
// O (r3) the car: for the body (O+5616..5768) and each of the four wheels (stride 1024 from O+7164), averages of the
// last four samples of a dozen values, each a ring of four singles after its average, indexed by the byte at O+5820
// (0-3; it advances at the end). r4 the new samples: a vector (scaled by O+356 and stored at O+5616), then 14 singles
// a wheel from r4+56 on, copied into O first, and r4+32 into O+3096. It runs in the generated copy's order of loads,
// sums and stores (each sum: the new sample minus the one dropped, plus the four, in its order; times 0.25). Its only
// other writes are the two registers it saves below r1. It declines when the index byte is above 3 (a ring offset
// past the four slots, which the console never has) and for regions across a host mapping boundary or overlapping.

struct Regiones2B168 {
  uint8_t* o;
  uint8_t* p;  // r4 & ~15 ..
  uint32_t og, pg;
};

inline bool Resolver2B168(uint8_t* base, uint32_t o, uint32_t p4, Regiones2B168& r) {
  constexpr uint32_t kO = Coche(10496), kP = 288;
  const uint32_t pb = p4 & ~0xFu;
  if (!UnaRegion(o, kO) || !UnaRegion(pb, kP) || Solapan(o, kO, pb, kP)) return false;
  r.o = Hp(base, o);
  r.p = Hp(base, pb);
  r.og = o;
  r.pg = pb;
  return r.o[5820] <= 3;
}

inline void StoreF(uint8_t* h, double d) { Store32(h, BitsF(d)); }

// One average: s = (new - dropped) + x0 + x1 + x2 + x3, times 0.25, into `media`; then the new sample into the ring.
inline void Media(uint8_t* o, uint32_t nuevo, const uint32_t (&x)[4], uint32_t anillo, uint32_t desp) {
  const double n = LoadF(o + nuevo);
  double s = LoadF(o + anillo + desp);
  s = Fs(n - s);
  for (uint32_t k = 0; k < 4; ++k) s = Fs(s + LoadF(o + x[k]));
  s = Fs(s * 0.25);
  StoreF(o + anillo, s);
  StoreF(o + anillo + desp, n);
}

inline void MediasRuedas(const Regiones2B168& m, uint32_t p4) {
  uint8_t* o = m.o;
  auto P = [&](uint32_t g) { return m.p + (g - m.pg); };
  V v63 = LoadV(P(p4 & ~0xFu));
  const V v62 = SplatW(o + 356);
  v63 = Mul(v63, v62);
  StoreV(o + (((m.og + 5616) & ~0xFu) - m.og), v63);
  const uint32_t desp = (uint32_t(o[5820]) + 1) * 4;  // constant: no write before the end can reach O+5820
  Media(o, 5616, {5728, 5724, 5720, 5716}, 5712, desp);
  Media(o, 5620, {5748, 5744, 5740, 5736}, 5732, desp);
  Media(o, 5624, {5768, 5764, 5760, 5756}, 5752, desp);
  uint32_t r10 = p4 + 40;
  for (uint32_t k = 0; k < 4; ++k) {
    const uint32_t r = 7164 + kPasoRueda * k;
    static constexpr int32_t kDestinos[11] = {-24, -20, -16, 8, 32, 56, 144, 216, 244, 248, 252};
    for (uint32_t i = 0; i < 11; ++i) StoreF(o + r + kDestinos[i], LoadF(P(r10 + 16 + 4 * i)));
    r10 += 56;
    Media(o, r - 16, {r - 8, r - 4, r + 4, r + 0}, r - 12, desp);
    Media(o, r + 8, {r + 28, r + 24, r + 20, r + 16}, r + 12, desp);
    Media(o, r + 32, {r + 52, r + 48, r + 44, r + 40}, r + 36, desp);
    Media(o, r + 56, {r + 76, r + 72, r + 68, r + 64}, r + 60, desp);
    Media(o, r + 144, {r + 164, r + 160, r + 156, r + 152}, r + 148, desp);
    Media(o, r + 168, {r + 188, r + 184, r + 180, r + 176}, r + 172, desp);
    Media(o, r + 192, {r + 212, r + 208, r + 204, r + 200}, r + 196, desp);
    Media(o, r + 216, {r + 236, r + 232, r + 228, r + 224}, r + 220, desp);
  }
  o[5820] = uint8_t((o[5820] + 1) & 3);
  StoreF(o + 3096, LoadF(P(p4 + 32)));
}


// ---- sub_82D2F070: an impulse between two bodies (ImpulsoCuerpos)
//
// r3 a contact (O), r4 a small record: body pointers at +0 and +4, two scales at +8 and +12. The separation along the
// contact's frame of each body that has its flag (body+796) set (the body's point at +208 against O+176, crossed with
// O+208, plus O+192, dotted with O+128) gives the second term; the first is the bodies' positions' difference (+0).
// The impulse is added to body 0's +716 and +720 and taken from body 1's, scaled by 0.5 x (sum of their +428) unless
// the byte at O+5803 is set (1.0 then). In the generated copy's order of loads and stores (the two bodies may be one).
// Its only other writes are its own stack's. It declines when the record overlaps a body or the contact (the copy
// reads the body pointers again after its stores), and for regions across a host mapping boundary.

struct Regiones2F070 {
  uint8_t* o;
  uint8_t* rec;
  uint8_t* c0;
  uint8_t* c1;
  uint32_t og, c0g, c1g;
  const uint8_t* k0e40;
};

inline bool Resolver2F070(uint8_t* base, uint32_t o, uint32_t rec, Regiones2F070& r) {
  constexpr uint32_t kO = 5808, kC = Rueda(796) + 4;
  // The record is inside the car (sub_82D36DA8 passes O+5424 and O+5440): the native only reads both.
  if (!UnaRegion(o, kO) || !UnaRegion(rec, 16)) return false;
  r.rec = Hp(base, rec);
  const uint32_t c0 = Load32(r.rec), c1 = Load32(r.rec + 4);
  if (!UnaRegion(c0, kC) || !UnaRegion(c1, kC) || Solapan(c0, kC, rec, 16) || Solapan(c1, kC, rec, 16) ||
      Solapan(c0, kC, o, kO) || Solapan(c1, kC, o, kO)) {
    return false;
  }
  r.o = Hp(base, o);
  r.c0 = Hp(base, c0);
  r.c1 = Hp(base, c1);
  r.og = o;
  r.c0g = c0;
  r.c1g = c1;
  r.k0e40 = Hp(base, 0x82000E40u);
  return true;
}

// The separation term of one body (lines 34-66 and 74-106).
inline double SeparacionCuerpo(const Regiones2F070& m, const uint8_t* c, uint32_t cg) {
  const uint8_t* o = m.o;
  auto A = [&](uint32_t off) { return o + (((m.og + off) & ~0xFu) - m.og); };  // lvx: the 16-byte block
  V v62 = LoadV(c + (((cg + 208) & ~0xFu) - cg));
  V v63 = LoadV(A(176));
  v63 = Sub(v62, v63);
  v62 = LoadV(A(208));
  const V v59a = LoadV(A(128));  // stored at r1-96 and loaded back
  const V v60 = FH1_SHUF(v62, 0x9C);
  const V v0 = FH1_SHUF(v62, 0x78);
  const V v61 = LoadV(A(192));
  v62 = v59a;
  const V v59 = FH1_SHUF(v63, 0x78);
  const V v13 = FH1_SHUF(v63, 0x9C);
  V v12 = Mul(v60, v59);
  v12 = Nms(v0, v13, v12);
  v63 = Add(v12, v61);
  v63 = Dot3(v63, v62);
  return Lane3(v63);  // r1-128
}

inline void ImpulsoCuerpos(const Regiones2F070& m) {
  const uint8_t* o = m.o;
  uint8_t* rec = m.rec;
  double f12 = 1.0;  // folded from 0x82000D28
  if (o[5803] == 0) {
    double f0 = LoadF(m.c1 + 428);   // r4+4
    double f13 = LoadF(m.c0 + 428);  // r4+0
    f13 = Fs(f0 + f13);
    f0 = 0.5;  // folded from 0x82000D38
    f12 = Fs(f13 * f0);
  }
  uint8_t* c0 = m.c0;
  uint8_t* c1 = m.c1;
  double f13 = LoadF(c0 + 0);
  double f11 = LoadF(c1 + 0);
  double f0 = LoadF(m.k0e40);
  f13 = Fs(f13 - f11);
  if (c0[Rueda(796)] != 0) f0 = SeparacionCuerpo(m, c0, m.c0g);
  if (c1[Rueda(796)] != 0) {
    f11 = SeparacionCuerpo(m, c1, m.c1g);
    f0 = Fs(f0 - f11);
  }
  f11 = LoadF(rec + 8);
  f13 = Fs(f11 * f13);
  f11 = LoadF(c0 + 716);
  const double f10 = LoadF(rec + 12);
  f0 = Fs(f10 * f0);
  f11 = Fs(f13 + f11);
  StoreF(c0 + 716, f11);
  f0 = Fs(f0 * f12);
  f0 = -f0;
  f12 = LoadF(c1 + 716);
  f13 = Fs(f12 - f13);
  StoreF(c1 + 716, f13);
  f13 = LoadF(c0 + 720);
  f13 = Fs(f13 + f0);
  StoreF(c0 + 720, f13);
  f13 = LoadF(c1 + 720);
  f0 = Fs(f13 - f0);
  StoreF(c1 + 720, f0);
}


// ---- sub_82D1D4E8: a separation along a frame (SeparacionMarco), returned in f1
//
// r3 a wheel's frame block (read from r3-2752 to r3-2544), r4 an index into 1 KB records from r3 (P = r3 + r4 *
// 1024): P+4928's vector with its word 1 replaced by the single at P+3936 (the copy stores the vector on its stack,
// the single over it, and loads it back), transformed by the frame's three rows (r3-2656..), crossed with r3-2560,
// plus r3-2576, dotted with r3-2640; f1 = P+3940 minus that. Reached through the game's function table (no direct
// caller), whose callers read only f1 (the ABI's return); its only other writes are its own stack's.

struct Regiones1D4E8 {
  const uint8_t* f;  // r3 - 2752
  const uint8_t* p;  // P + 3936
  uint32_t fg, pg;
};

inline bool Resolver1D4E8(uint8_t* base, uint32_t r3, uint32_t r4, Regiones1D4E8& r) {
  const uint32_t f = r3 - 2752, pr = r3 + r4 * kPasoRueda + 3936;
  if (!UnaRegion(f, 208) || !UnaRegion(pr, Rueda(1008))) return false;
  r.f = Hp(base, f);
  r.p = Hp(base, pr);
  r.fg = f;
  r.pg = pr;
  return true;
}

inline double SeparacionMarco(const Regiones1D4E8& m) {
  auto F = [&](uint32_t off) { return m.f + (((m.fg + off) & ~0xFu) - m.fg); };  // lvx at r3-2752+off
  auto Pa = [&](uint32_t off) { return m.p + (((m.pg + off) & ~0xFu) - m.pg); };  // lvx at P+3936+off
  // The vector at P+4928 with its word 1 replaced by the single at P+3936 (stvx, stfs at +4, lvx).
  alignas(16) uint8_t pila[16];
  StoreV(pila, LoadV(Pa(Rueda(992))));
  StoreF(pila + 4, LoadF(m.p));
  V v63 = LoadV(pila);
  V v62 = FH1_SHUF(v63, 0x55);
  V v61 = LoadV(F(96 + 32));
  const V v11 = FH1_SHUF(v63, 0xAA);
  const V v10 = Mul(v62, v61);
  V v0 = LoadV(F(96 + 16));
  const V v9 = FH1_SHUF(v63, 0xFF);
  V v12 = LoadV(F(96));
  v63 = LoadV(F(192));
  const double f0 = LoadF(m.p + 4);  // P+3940
  v62 = FH1_SHUF(v63, 0x9C);
  const V v13 = FH1_SHUF(v63, 0x78);
  v63 = LoadV(F(176));
  v61 = LoadV(F(96 + 16));  // r3-2640, through r1-64
  v0 = Fma(v11, v0, v10);
  v0 = Fma(v9, v12, v0);
  const V v60 = FH1_SHUF(v0, 0x78);
  v0 = FH1_SHUF(v0, 0x9C);
  v12 = Mul(v62, v60);
  v12 = Nms(v13, v0, v12);
  v63 = Add(v12, v63);
  v63 = Dot3(v63, v61);
  const double f13 = Lane3(v63);
  return Fs(f0 - f13);
}

// ---- sub_82D123D0: which side of a four-plane box a point projects to (Planos)
//
// r3-r10 hold four planes by value, v1 the point. The point is pushed onto each plane it is behind, the results go to
// the vectors named by the stack words r1+100 and r1+108, and r3 returns 31 - cntlzw of the sign tests. The copy's only
// other writes are its register save area and r1-16, which nobody reads back.
struct ResultadoPlanos {
  V punto, normal;
  int64_t r3;
};
inline V Plano(uint64_t a, uint64_t b) {  // two doublewords stored and read back with lvx: guest word 0 in lane 3
  return simde_mm_castsi128_ps(simde_mm_set_epi32(int(a >> 32), int(uint32_t(a)), int(b >> 32), int(uint32_t(b))));
}
inline uint32_t Palabra0(V v) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return vgetq_lane_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(v)), 3);
#else
  return uint32_t(simde_mm_extract_epi32(simde_mm_castps_si128(v), 3));
#endif
}
inline V Y(V a, V b) { return simde_mm_and_ps(a, b); }
inline V YNo(V a, V b) { return simde_mm_andnot_ps(b, a); }  // vandc: a & ~b
inline uint32_t Rotl1(uint32_t x) { return (x << 1) | (x >> 31); }
// Core 4-plane projection taking pre-loaded plane vectors directly (avoids 8x bswap64 + lane reassembly in ChoqueCaja).
__attribute__((always_inline)) inline ResultadoPlanos PlanosDeVecs(V v1, V v0, V v13, V v12, V v8) {
  const V cero = simde_mm_setzero_ps();
  V d = Sub(FH1_SHUF(v0, 0x0), Dot3(v1, v0));
  const V m0 = simde_mm_cmpgt_ps(d, cero);
  V p = Sel(Fma(d, v0, v1), v1, m0);
  d = Sub(FH1_SHUF(v13, 0x0), Dot3(p, v13));
  const V m1 = simde_mm_cmpgt_ps(d, cero);
  p = Sel(Fma(d, v13, p), p, m1);
  d = Sub(FH1_SHUF(v12, 0x0), Dot3(p, v12));
  const V m2 = simde_mm_cmpgt_ps(d, cero);
  p = Sel(Fma(d, v12, p), p, m2);
  const uint32_t r10a = Palabra0(Y(Y(m0, m1), m2));
  d = Sub(FH1_SHUF(v8, 0x0), Dot3(p, v8));
  const V punto = Fma(d, v8, p);
  V n = Sub(v1, punto);
  n = Mul(n, Rsq(Dot3(n, n)));
  if (r10a != 0) {
    // r10a == 0xFFFFFFFF -> bit 3 of r11 is always 1 (r11 in [8..15]) -> 31 - clz(r11) == 3 always.
    return {punto, n, 3};
  }
  const V a = Dot3(n, v0), b = Dot3(n, v13), c = Dot3(n, v12);
  const V ab = simde_mm_cmpgt_ps(a, b), bc = simde_mm_cmpgt_ps(b, c), ca = simde_mm_cmpgt_ps(c, a);
  const uint32_t r9 = Palabra0(YNo(ca, bc));
  const uint32_t r8 = Palabra0(YNo(bc, ab));
  const uint32_t r11 = ((r9 & 1u) << 2) | ((r8 & 1u) << 1) | (Palabra0(YNo(ab, ca)) & 1u);
  return {punto, n, int64_t(31) - (r11 == 0 ? 32 : __builtin_clz(r11))};
}
// The same from the point and the eight doublewords (sub_82D123D0's native and host tests).
inline ResultadoPlanos PlanosDe(V v1, const uint64_t q[8]) {
  return PlanosDeVecs(v1, Plano(q[0], q[1]), Plano(q[2], q[3]), Plano(q[4], q[5]), Plano(q[6], q[7]));
}
inline ResultadoPlanos Planos(const PPCContext& ctx) {
  const uint64_t d[8] = {ctx.r3.u64, ctx.r4.u64, ctx.r5.u64, ctx.r6.u64, ctx.r7.u64, ctx.r8.u64, ctx.r9.u64, ctx.r10.u64};
  return PlanosDe(simde_mm_load_ps(ctx.v1.f32), d);
}

// ---- sub_82D145B8: a point of a body against a four-plane box, reported to a collector (ChoqueCaja)
//
// r3 the box object (O), r4 the collector (C). The point is the vector at (O+160)->+16 (its word 3 is a radius),
// taken through the 4x3 matrix at O+176 into the box's space (P). sub_82D123D0 pushes P onto the box's planes (the
// eight doublewords at O+16); then two tests in all four lanes: the push's normal against O+64's direction (only when
// it names side 0, 1 or 2: compared with that word of O+304), and P's slab test along O+64 between O+224 and O+288
// (with the cross terms from O+240, O+256, O+272), widened by max(radius, the constant at 0x834A9930). Only when every
// lane of both passes does it call the collector's members +4 and +8 (C's vtable).
//
// Until those calls the copy writes nothing but its own stack frame. So the native computes the tests and, with no
// contact, returns at once (r3 as the copy leaves it: sub_82D123D0's result); with a contact it hands the whole
// call to the copy, which computes it again and makes the two calls as it always did. Nothing of the calls is
// reproduced here. It declines unless O and r1 are 16-byte aligned (every lvx is then at its nominal address).
struct Regiones145B8 {
  const uint8_t* o;   // O .. O+320
  const uint8_t* p;   // the 16 bytes at ((O+160)-> + 16) & ~15
  const uint8_t* k2;  // 0x834A9930
};

inline bool Resolver145B8(uint8_t* base, uint32_t o, uint32_t sp, Regiones145B8& r) {
  if ((o & 0xF) || (sp & 0xF) || !UnaRegion(o, 320)) return false;
  r.o = Hp(base, o);
  const uint32_t pa = (Load32(r.o + 160) + 16) & ~0xFu;
  if (!UnaRegion(pa, 16)) return false;
  r.p = Hp(base, pa);
  r.k2 = Hp(base, FH1_ADDR(0x834A9930u));
  return true;
}

struct Choque145B8 {
  bool contacto;
  int64_t r3;  // sub_82D123D0's result
  V normal;    // v124 passed to collector vtable+4 and vtable+8
  V punto_c;   // v127 - margen * v124 passed as v1 to collector vtable+8
  V dist_c;    // vmsum3(punto - punto_c, v124) passed as v2 to collector vtable+8
};

inline Choque145B8 ChoqueCaja(const Regiones145B8& m) {
  const V cero = simde_mm_setzero_ps();
  const V crudo = LoadV(m.p);
  // Keep guest words 0-2 (host lanes 3,2,1), zero guest word 3 (host lane 0).
#if defined(__aarch64__) || defined(_M_ARM64)
  const V local = simde__m128_from_neon_f32(vsetq_lane_f32(0.0f, simde__m128_to_neon_f32(crudo), 0));
#else
  const V local = simde_mm_and_ps(crudo, simde_mm_castsi128_ps(simde_mm_set_epi32(-1, -1, -1, 0)));
#endif
  // P = local.x * M0 + (local.y * M1 + (M2 * local.z + M3)), in the copy's order.
  const V m3 = LoadV(m.o + 224);
  V v13 = Fma(LoadV(m.o + 208), FH1_SHUF(local, 0x55), m3);
  V v0 = Fma(FH1_SHUF(local, 0xAA), LoadV(m.o + 192), v13);
  const V P = Fma(FH1_SHUF(local, 0xFF), LoadV(m.o + 176), v0);
  const V eje = LoadV(m.o + 64);  // plane 3 (O+64..79) == v57
  // Inline PlanosDeVecs first 3 planes: when r10a != 0, lado == 3 always and we defer
  // plane-4 projection until a contact actually occurs (avoiding work on no-contact).
  const V pl0 = LoadV(m.o + 16);
  V d = Sub(FH1_SHUF(pl0, 0x0), Dot3(P, pl0));
  const V m0 = simde_mm_cmpgt_ps(d, cero);
  V p = Sel(Fma(d, pl0, P), P, m0);
  const V pl1 = LoadV(m.o + 32);
  d = Sub(FH1_SHUF(pl1, 0x0), Dot3(p, pl1));
  const V m1 = simde_mm_cmpgt_ps(d, cero);
  p = Sel(Fma(d, pl1, p), p, m1);
  const V pl2 = LoadV(m.o + 48);
  d = Sub(FH1_SHUF(pl2, 0x0), Dot3(p, pl2));
  const V m2 = simde_mm_cmpgt_ps(d, cero);
  p = Sel(Fma(d, pl2, p), p, m2);
  const uint32_t r10a = Palabra0(Y(Y(m0, m1), m2));
  int64_t r3_res;
  V punto_proy = cero;
  V v124 = eje;
  if (r10a != 0) {
    r3_res = 3;
  } else {
    d = Sub(FH1_SHUF(eje, 0x0), Dot3(p, eje));
    punto_proy = Fma(d, eje, p);
    V n = Sub(P, punto_proy);
    n = Mul(n, Rsq(Dot3(n, n)));
    const V a = Dot3(n, pl0), b = Dot3(n, pl1), c = Dot3(n, pl2);
    const V ab = simde_mm_cmpgt_ps(a, b), bc = simde_mm_cmpgt_ps(b, c), ca = simde_mm_cmpgt_ps(c, a);
    const uint32_t r9 = Palabra0(YNo(ca, bc));
    const uint32_t r8 = Palabra0(YNo(bc, ab));
    const uint32_t r11 = ((r9 & 1u) << 2) | ((r8 & 1u) << 1) | (Palabra0(YNo(ab, ca)) & 1u);
    r3_res = int64_t(31) - (r11 == 0 ? 32 : __builtin_clz(r11));
    if (r11 != 0) {
      v124 = n;
      const int32_t lado = int32_t(r3_res);
      const V lados = LoadV(m.o + 304);
      const V limite = lado == 0 ? FH1_SHUF(lados, 0xFF) : lado == 1 ? FH1_SHUF(lados, 0xAA) : FH1_SHUF(lados, 0x55);
      const V v62 = simde_mm_cmpge_ps(Dot3(n, eje), limite);
      // Dot3 and limite are both broadcast across all 4 lanes: if lane 3 is 0, v62 & v61 can never be all-ones.
      if (Palabra0(v62) == 0) {
        return {false, r3_res, cero, cero, cero};
      }
    }
  }
  const V radio = FH1_SHUF(crudo, 0x0);                    // vspltw128 v58,v63,3
  const V margen = rex::ppc::simde_mm_vmaxfp(radio, LoadV(m.k2));  // v125
  const V eje3 = FH1_SHUF(eje, 0x0);                       // v56
  V v61 = Sub(P, m3);
  const V v60a = LoadV(m.o + 256);
  const V v59 = LoadV(m.o + 240);
  const V v58 = FH1_SHUF(v60a, 0x9C);
  v13 = FH1_SHUF(v60a, 0x78);
  V v60 = Sub(P, LoadV(m.o + 288));
  const V v12 = LoadV(m.o + 272);
  const V v55 = FH1_SHUF(v61, 0x78);
  v0 = FH1_SHUF(v61, 0x9C);
  V v11 = Mul(v58, v55);
  v61 = Dot3(v60, eje);
  v11 = Nms(v13, v0, v11);
  v61 = Sub(v61, eje3);
  v0 = Add(v11, v59);
  v61 = Add(v61, margen);
  v0 = Fma(v12, v0, P);
  v60 = Dot3(v0, eje);
  v60 = Sub(v60, eje3);
  v60 = Sub(v60, margen);
  v61 = Mul(v61, v60);
  v61 = simde_mm_cmpge_ps(cero, v61);
  // v62 is already all-ones here; v61 is 0xFFFFFFFF or 0x00000000 per lane (identical across all 4 lanes).
  const bool todos = simde_mm_movemask_ps(v61) == 0xF;
  if (!todos) [[likely]] {
    return {false, r3_res, cero, cero, cero};
  }
  if (r10a != 0) {
    // Compute the deferred plane-4 projection only on actual contact.
    d = Sub(eje3, Dot3(p, eje));
    punto_proy = Fma(d, eje, p);
  }
  const V punto_c = Sub(P, Mul(margen, v124));
  const V dist_c = Dot3(Sub(punto_proy, punto_c), v124);
  return {true, r3_res, v124, punto_c, dist_c};
}

// The generated code's dispatch table (pinyon_shift_pch.h's REX_LOOKUP_FUNC; FH1's default.xex layout).
constexpr uint64_t kImagenBase = 0x82000000ull, kImagenTam = FH1_ADDR(0x1620000ull), kCodigoBase = FH1_ADDR(0x823E0000ull);
constexpr uint64_t kCodigoTam = FH1_ADDR(0xE0F59Cull), kReservaThunks = 0x10000ull;

inline void LlamarIndirecta(PPCContext& ctx, uint8_t* base, uint32_t destino) {
  PPCFunc* f = nullptr;
  if (uint64_t(uint32_t(destino - uint32_t(kCodigoBase))) < kCodigoTam + kReservaThunks) {
    f = *reinterpret_cast<PPCFunc**>(base + kImagenBase + kImagenTam + (uint64_t(destino - uint32_t(kCodigoBase)) * 2));
  }
  if (!f) {
    ctx.last_indirect_target = destino;
    f = rex::runtime::ResolveIndirectFunction(destino);
  }
  f(ctx, base);
}

// Dispatches the two collector virtual calls (+4 and +8) directly without falling back to the
// recompiled copy of sub_82D145B8 (eliminates recomputing the box transform + 4-plane projection).
inline bool DespacharContacto145B8(PPCContext& ctx, uint8_t* base, const Choque145B8& c) {
  const uint32_t sp = ctx.r1.u32;
  const uint32_t col = ctx.r4.u32;
  if (sp <= 128u || !UnaRegion(sp - 128u, 128u) || !UnaRegion(col, 4u)) return false;
  const uint32_t vt = Load32(Hp(base, col));
  if (!UnaRegion(vt, 12u)) return false;
  const uint32_t fn4 = Load32(Hp(base, vt + 4u));
  const uint64_t lr_orig = ctx.lr;
  const uint32_t sp_nuevo = sp - 128u;
  Store32(Hp(base, sp_nuevo), sp);
  ctx.r1.u64 = sp_nuevo;
  ctx.r3.u64 = col;
  simde_mm_store_ps(ctx.v1.f32, c.normal);
  ctx.lr = FH1_ADDR(0x82D147F4u);
  LlamarIndirecta(ctx, base, fn4);
  // Reload vtable after call 1 matching the recompiled code (lwz r11,0(r30); lwz r11,8(r11)).
  const uint32_t vt2 = Load32(Hp(base, col));
  const uint32_t fn8 = Load32(Hp(base, vt2 + 8u));
  ctx.r3.u64 = col;
  simde_mm_store_ps(ctx.v1.f32, c.punto_c);
  simde_mm_store_ps(ctx.v2.f32, c.dist_c);
  ctx.lr = FH1_ADDR(0x82D1481Cu);
  LlamarIndirecta(ctx, base, fn8);
  ctx.r1.u64 = sp;
  ctx.lr = lr_orig;
  return true;
}

// ---- sub_82D2EC70: a wheel's contact load (CargaContacto), around one virtual call
//
// r3 the car (O), r4 and r5 two vec3 outputs (zeroed first, the force and torque at the end), r6 an array of 56-byte
// records indexed by the wheel's slot (W+800), r7 the wheel (W). It zeroes its outputs, builds the contact's frame
// vectors on a 288-byte stack frame of its own, calls the car's member at (O+2768)->+576 (this = O+2768, r4 the
// wheel's slot, r5 and r6 two vectors on its frame), and from the returned f1 and the wheel's springs and tuning
// computes the load, the force and torque (r4, r5), W+676 and W+732, and the record's +44 and +48.
//
// The call is made as the generated copy makes it: the same frame (with its back chain), the same values on it, the
// same registers in the context (the arguments, the scratch and the non-volatile registers the copy holds there:
// r24-r31, f31, v126, v127, which it then restores, so they are saved here first and put back at the end). After the
// call everything the copy reads again is read again (the callee may change the wheel, the car or the vector at r6).
// It declines for regions across a host mapping boundary and outputs overlapping the wheel, the car or the frame.
// Not verifiable by running both (the call would run twice): tools/reverb_test/fisica_test.cpp checks it with a
// callee of its own that changes what the code after the call reads.

struct Regiones2EC70 {
  uint8_t* o;
  uint8_t* w;
  uint8_t* a;
  uint8_t* b;
  uint8_t* marco;  // r1 - 288
  uint32_t og, wg, ag, bg, marcog;
};

inline bool Resolver2EC70(uint8_t* base, const PPCContext& ctx, Regiones2EC70& r) {
  constexpr uint32_t kO = 5808, kW = Rueda(1008), kMarco = 288 + 120;
  const uint32_t o = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32, w = ctx.r7.u32, sp = ctx.r1.u32;
  const uint32_t ab = a & ~0xFu, bb = b & ~0xFu, marco = sp - 288;
  if ((sp & 0xF) || !UnaRegion(o, kO) || !UnaRegion(w, kW) || !UnaRegion(ab, 16) || !UnaRegion(bb, 16) ||
      !UnaRegion(marco, kMarco) || ab == bb || Solapan(ab, 16, o, kO) || Solapan(bb, 16, o, kO) ||
      Solapan(ab, 16, w, kW) || Solapan(bb, 16, w, kW) || Solapan(ab, 16, marco, kMarco) ||
      Solapan(bb, 16, marco, kMarco) || Solapan(o, kO, w, kW)) {
    return false;
  }
  r.o = Hp(base, o);
  r.w = Hp(base, w);
  r.a = Hp(base, ab);
  r.b = Hp(base, bb);
  r.marco = Hp(base, marco);
  r.og = o;
  r.wg = w;
  r.ag = a;
  r.bg = b;
  r.marcog = marco;
  return true;
}

inline void CargaContacto(PPCContext& ctx, uint8_t* base, const Regiones2EC70& m, double* depurar = nullptr) {
  uint8_t* o = m.o;
  uint8_t* w = m.w;
  auto Oa = [&](uint32_t off) { return o + (((m.og + off) & ~0xFu) - m.og); };
  auto Wa = [&](uint32_t off) { return w + (((m.wg + off) & ~0xFu) - m.wg); };
  uint8_t* const marco = m.marco;  // the new r1
  const uint32_t r1 = m.marcog, sp = r1 + 288;
  const uint32_t c = ctx.r6.u32;
  // What the copy saves and restores at its end.
  const PPCRegister e24 = ctx.r24, e25 = ctx.r25, e26 = ctx.r26, e27 = ctx.r27, e28 = ctx.r28, e29 = ctx.r29,
                    e30 = ctx.r30, e31 = ctx.r31;
  const PPCRegister ef31 = ctx.f31;
  const PPCVRegister ev126 = ctx.v126, ev127 = ctx.v127;

  const double f31a = 0.0;  // folded from 0x82000E40
  uint8_t* ha = Hp(base, m.ag);
  uint8_t* hb = Hp(base, m.bg);
  StoreF(ha + 8, f31a);
  StoreF(ha + 4, f31a);
  StoreF(ha + 0, f31a);
  StoreF(hb + 8, f31a);
  StoreF(hb + 4, f31a);
  StoreF(hb + 0, f31a);
  const V w816 = SplatW(w + Rueda(816));  // lvlx, splat of word 0
  const uint32_t ranura = Load32(w + Rueda(800));
  StoreF(w + 732, f31a);
  StoreF(w + 676, f31a);
  const uint32_t objeto = Load32(o + 2768);
  V v61 = LoadV(Oa(128));
  uint64_t r8 = 0, r9 = 0, r7 = 0, r11 = 0;
  std::memcpy(&r8, o + 120, 8);
  StoreV(marco + 144, v61);
  V v62 = LoadV(Wa(208));
  std::memcpy(&r9, o + 144, 8);
  const V v126 = LoadV(marco + 144);
  std::memcpy(&r7, o + 112, 8);
  v61 = LoadV(Oa(176));
  const uint32_t destino = Load32(Hp(base, objeto + 576));
  std::memcpy(&r11, o + 152, 8);
  StoreV(marco + 112, v126);
  V v63 = Mul(v126, w816);
  std::memcpy(marco + 136, &r8, 8);
  std::memcpy(marco + 168, &r11, 8);
  v63 = Sub(v62, v63);
  std::memcpy(marco + 128, &r7, 8);
  std::memcpy(marco + 160, &r9, 8);
  const V v127 = Sub(v63, v61);
  Store32(marco + 0, sp);  // stwu's back chain

  // The call, with the context as the copy leaves it.
  ctx.lr = FH1_ADDR(0x82D2ED58u);
  ctx.f31.f64 = f31a;
  ctx.r1.u64 = r1;
  ctx.r10.u64 = destino;
  ctx.r11.u64 = __builtin_bswap64(r11);
  ctx.r12.s64 = -96;
  ctx.r24.u64 = r1 + 160;
  ctx.r25.u64 = c;
  ctx.r26.s64 = 16;
  ctx.r27.s64 = 176;
  ctx.r28.u64 = m.bg;
  ctx.r29.u64 = m.ag;
  ctx.r3.u64 = m.og + 2768;
  ctx.r30.u64 = m.og;
  ctx.r31.u64 = m.wg;
  ctx.r4.u64 = ranura;
  ctx.r5.u64 = r1 + 128;
  ctx.r6.u64 = r1 + 112;
  ctx.r7.u64 = __builtin_bswap64(r7);
  ctx.r8.u64 = __builtin_bswap64(r8);
  ctx.r9.u64 = __builtin_bswap64(r9);
  simde_mm_store_ps(ctx.v126.f32, v126);
  simde_mm_store_ps(ctx.v127.f32, v127);
  simde_mm_store_ps(ctx.v61.f32, v61);
  simde_mm_store_ps(ctx.v62.f32, v62);
  simde_mm_store_ps(ctx.v63.f32, v63);
  LlamarIndirecta(ctx, base, destino);
  const double f1 = ctx.f1.f64;

  // 59-249: everything read again from memory (the callee may have changed it).
  double f13 = LoadF(w + 0);
  uint8_t b = o[5803];
  double f0 = LoadF(w + Rueda(860));
  f0 = Fs(f13 - f0);
  double f12 = LoadF(w + Rueda(828));
  double f8 = LoadF(w + Rueda(832));
  double f7 = LoadF(w + Rueda(840));
  double f11 = Fs(f8 * f1);
  double f10 = Fs(f7 * f1);
  double f9 = LoadF(w + 716);
  f12 = Fs(f0 * f12);
  f0 = Fsel(f1, f11, f10);
  double f6 = Fs(f9 + f12);
  if (b == 0) {
    f11 = LoadF(w + 428);
    f0 = Fs(f11 * f0);
  }
  f11 = LoadF(w + Rueda(844));
  const uint8_t b2 = w[Rueda(796)];
  f11 = -f11;
  f10 = LoadF(w + Rueda(836));
  double f5 = Fs(f11 - f10);
  double f4 = Fsel(f5, f11, f10);
  f5 = Fsel(f5, f10, f11);
  f4 = Fs(f4);
  f5 = Fs(f5);
  double f3 = Fs(f0 - f4);
  f0 = Fsel(f3, f4, f0);
  f4 = Fs(f0 - f5);
  f0 = Fsel(f4, f0, f5);
  f6 = Fs(f0 + f6);
  double f31 = f31a;
  if (b2 != 0) {
    v63 = LoadV(Wa(176));
    f5 = LoadF(w + 720);
    f9 = Fs(f9 + f12);
    // The vector at W+992 with its word 1 replaced by the single f13 (stvx to r1+96, stfs to r1+100, lvx).
    alignas(16) uint8_t t96[16];
    StoreV(t96, LoadV(Wa(Rueda(992))));
    StoreF(t96 + 4, f13);
    v62 = LoadV(t96);
    v61 = LoadV(Oa(192));
    const V v60 = LoadV(Oa(144));
    V v13 = LoadV(Oa(128));
    V v12 = LoadV(Oa(112));
    const V v59 = LoadV(Oa(208));
    StoreF(w + 732, f12);
    b = o[5803];
    const V v58 = FH1_SHUF(v59, 0x9C);
    const V v57 = FH1_SHUF(v62, 0x55);
    const V v11 = FH1_SHUF(v62, 0xAA);
    const V v9 = FH1_SHUF(v62, 0xFF);
    V v0 = FH1_SHUF(v59, 0x78);
    const V v10 = Mul(v57, v60);
    v13 = Fma(v11, v13, v10);
    v13 = Fma(v9, v12, v13);
    v62 = FH1_SHUF(v13, 0x78);
    v13 = FH1_SHUF(v13, 0x9C);
    v12 = Mul(v58, v62);
    v12 = Nms(v0, v13, v12);
    v0 = Add(v12, v61);
    v62 = Dot3(v0, v63);
    f0 = Lane3(v62);
    f0 = -f0;
    f13 = Fs(f8 * f0);
    f8 = Fs(f7 * f0);
    f13 = Fsel(f0, f13, f8);
    f13 = Fs(f13 + f5);
    if (b == 0) {
      f8 = LoadF(w + 428);
      f13 = Fs(f8 * f13);
    }
    f8 = LoadF(w + 724);
    uint64_t umbral = 0x3F1A36E2E0000000ull;  // folded from 0x82005070
    std::memcpy(&f7, &umbral, 8);
    if (f8 > f7) {
      f7 = -f0;
      f5 = LoadF(w + Rueda(852));
      f8 = Fs(f5 * f8);
      f5 = LoadF(w + Rueda(856));
      f0 = Fsel(f7, f31, f0);
      f12 = Fs(f8 + f12);
      StoreF(w + 732, f12);
      f9 = Fs(f8 + f9);
      f13 = FmaS(f0, f5, f13);
    }
    f12 = Fs(f11 - f10);
    f8 = LoadF(w + Rueda(880));
    f7 = LoadF(w + 120);
    v62 = FH1_SHUF(v127, 0x9C);
    v13 = FH1_SHUF(v127, 0x78);
    uint64_t g = 0xC0239D0140000000ull;  // -9.80665, folded from 0x82236CFC
    std::memcpy(&f0, &g, 8);
    f8 = Fs(f8 * f0);
    f0 = 1.0;  // folded from 0x82000D28
    f5 = Fs(f7 - f0);
    f4 = Fsel(f12, f11, f10);
    f12 = Fsel(f12, f10, f11);
    f11 = Fs(f4);
    f12 = Fs(f12);
    f10 = Fs(f13 - f11);
    f13 = Fsel(f10, f11, f13);
    f11 = Fs(f13 - f12);
    f13 = Fsel(f11, f13, f12);
    f13 = Fs(f13 + f9);
    f12 = Fs(f13 - f8);
    f12 = Fsel(f12, f13, f8);
    f13 = Fsel(f12, f12, f31);
    f13 = Fs(f13 * f7);
    StoreF(w + 676, f13);
    f13 = LoadF(Hp(base, FH1_ADDR(0x834AA248u) + 732));
    f0 = FmaS(f5, f13, f0);
    f0 = Fs(f0 * f12);
    v61 = Mul(v63, SplatF(f0));
    const V v60b = FH1_SHUF(v61, 0x78);
    StoreV(m.a, v61);
    v12 = FH1_SHUF(v61, 0x9C);
    V v11b = Mul(v62, v60b);
    v11b = Nms(v13, v12, v11b);
    StoreV(m.b, v11b);
    if (w[432] == 0) {
      f12 = LoadF(w + Rueda(952));
      f11 = LoadF(w + Rueda(948));
      f10 = LoadF(w + Rueda(944));
      f9 = LoadF(w + 24);
      f8 = LoadF(w + 120);
      const V v13s = SplatF(f1);  // r1+84 holds the single f1
      f13 = 1.0;  // folded from 0x82000DB8
      v0 = Fma(v126, v13s, v0);
      v62 = Dot3(v0, v63);
      f0 = Lane3(v62);
      f12 = Fs(f12 * f0);
      f11 = Fs(f11 * f0);
      f12 = -f12;
      f11 = -f11;
      f0 = Fsel(f0, f12, f11);
      f0 = FmaS(f10, f9, f0);
      f13 = Fsel(f0, f8, f13);
      f0 = f13 * f0;  // fmul: double
      f0 = Fs(f0);
      v63 = Mul(v63, SplatF(f0));
      v63 = Dot3(v63, v126);
      f31 = Lane3(v63);
    }
  }
  f13 = Fs(f31 - f6);
  f12 = LoadF(w + Rueda(880));
  uint32_t r11b = Load32(w + Rueda(800));
  f11 = LoadF(Hp(base, r1 + 116));  // the vector the callee got at r6, word 1
  r11b = r11b * 56;
  uint64_t g98 = 0x40239D0140000000ull;  // 9.80665, folded from 0x8223689C
  std::memcpy(&f0, &g98, 8);
  f13 = Fs(f13 / f12);
  r11b += c;
#if FH1_IS_TITLE_UPDATE_V4
  f0 = double(-std::fma(float(f11), float(f0), -float(f13)));  // as the copy: GCC fuses it, so an exact zero is +0
#else
  f0 = Fnms(f11, f0, f13);  // -0 there, +0 in the copy
#endif
  StoreF(Hp(base, r11b + 48), f0);
  if (depurar) {
    const double fin[] = {f0, f6, f11, f12, f13, f31};
    std::memcpy(depurar, fin, sizeof(fin));
  }
  r11b = Load32(w + Rueda(800)) * 56 + c;
  StoreF(Hp(base, r11b + 44), f1);

  // The copy's epilogue: r1 back, its saved registers restored.
  ctx.r1.u64 = sp;
  ctx.r24 = e24;
  ctx.r25 = e25;
  ctx.r26 = e26;
  ctx.r27 = e27;
  ctx.r28 = e28;
  ctx.r29 = e29;
  ctx.r30 = e30;
  ctx.r31 = e31;
  ctx.f31 = ef31;
  ctx.v126 = ev126;
  ctx.v127 = ev127;
}

#undef FH1_SHUF

}  // namespace fh1::fisica
