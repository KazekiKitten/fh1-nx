// FH1-nx: Native physics/math & time-of-day hot functions (Item 4):
//   1. sub_823F3DF0 (Cody-Waite rational atan2, 69 call sites across physics/AI/camera/tyres)
//   2. sub_82D2F348 (Forza tire lookup & slip/camber force evaluator, 5.3% of Guest 82C0C8C8)
//   3. sub_82CFD280 / sub_82CFDB38 / sub_82D04C00 (Time-of-day active window check)
//
// Header only: included by both the hook TU (fh1_fisica_nativo2.cpp) and the host
// bit-exact differential test (tools/tests/fisica_nativo2_test.cpp).
//
// Compile the hook TU with -ffp-contract=off so every float/double operation and explicit
// std::fma/std::fmaf matches the recompiled Xenon PPC rounding bit for bit.

#pragma once

#include "pinyon_shift_pch.h"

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
#if defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

#include "fh1_mem_invitado.h"
#include "fh1_fisica_nativo_campos.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_823F3DF0);
extern "C" REX_FUNC(__imp__sub_82D2F348);
extern "C" REX_FUNC(__imp__sub_82D04C00);
extern "C" REX_FUNC(__imp__sub_82CFD280);
extern "C" REX_FUNC(__imp__sub_82CFDB38);
extern "C" REX_FUNC(__imp__sub_82D004E0);
extern "C" REX_FUNC(__imp__sub_82D03AB0);
extern "C" REX_FUNC(__imp__sub_82D2D730);
extern "C" REX_FUNC(__imp__sub_82D36DF8);
extern "C" REX_FUNC(__imp__sub_82D4A208);
extern "C" REX_FUNC(__imp__sub_82CB6308);
extern "C" REX_FUNC(__imp__sub_82D46AD0);
extern "C" REX_FUNC(__imp__sub_82CB7A88);
extern "C" REX_FUNC(__imp__sub_82CB6EA0);
extern "C" REX_FUNC(__imp__sub_82CB6AA0);
extern "C" REX_FUNC(__imp__sub_82CB5B60);
extern "C" REX_FUNC(__imp__sub_82D2F278);
extern "C" REX_FUNC(__imp__sub_82CB7AD8);
extern "C" REX_FUNC(__imp__sub_82D21BC8);
extern "C" REX_FUNC(__imp__sub_82D24150);
extern "C" REX_FUNC(__imp__sub_82D24208);
extern "C" REX_FUNC(__imp__sub_82CB7CF0);
extern "C" REX_FUNC(sub_82CB6308);
extern "C" REX_FUNC(sub_82CB7A88);

namespace fh1::fisica2 {

using fisica::kPasoRueda;
using fisica::kRuedas;
using fisica::Rueda;

constexpr uint64_t kImagenBase = 0x82000000ull;
constexpr uint64_t kImagenTam = FH1_ADDR(0x1620000ull);
constexpr uint64_t kCodigoBase = FH1_ADDR(0x823E0000ull);
constexpr uint64_t kCodigoTam = FH1_ADDR(0xE0F59Cull);
constexpr uint64_t kReservaThunks = 0x10000ull;
#if FH1_IS_TITLE_UPDATE_V4  // fh1_tu4_natives.h must follow the generated image
static_assert(kImagenTam == REX_IMAGE_SIZE && kCodigoBase == REX_CODE_BASE && kCodigoTam == REX_CODE_SIZE);
#endif

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
}

inline uint8_t L8(uint8_t* base, uint32_t a) { return *Hp(base, a); }
inline void E8(uint8_t* base, uint32_t a, uint8_t v) { *Hp(base, a) = v; }

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline uint64_t L64(uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, Hp(base, a), 8);
  return __builtin_bswap64(v);
}

inline void E64(uint8_t* base, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(Hp(base, a), &v, 8);
}

inline float Lf(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  return std::bit_cast<float>(u);
}

inline void Ef(uint8_t* base, uint32_t a, float v) { E32(base, a, std::bit_cast<uint32_t>(v)); }

using V = simde__m128;

inline V LoadV(uint8_t* base, uint32_t a) {
  const uint8_t* h = Hp(base, a & ~0xFu);
#if defined(__aarch64__) || defined(_M_ARM64)
  const uint8x16_t b = vrev64q_u8(vld1q_u8(h));
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vextq_u8(b, b, 8)));
#else
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
      simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(h)),
      simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline void StoreV(uint8_t* base, uint32_t a, V v) {
  uint8_t* h = Hp(base, a & ~0xFu);
#if defined(__aarch64__) || defined(_M_ARM64)
  const uint8x16_t b = vrev64q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v)));
  vst1q_u8(h, vextq_u8(b, b, 8));
#else
  simde_mm_storeu_si128(
      reinterpret_cast<simde__m128i*>(h),
      simde_mm_shuffle_epi8(
          simde_mm_castps_si128(v),
          simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline V LoadSplatF32(uint8_t* base, uint32_t a) { return simde_mm_set1_ps(Lf(base, a)); }

inline float Lane3(V v) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return vgetq_lane_f32(simde__m128_to_neon_f32(v), 3);
#else
  alignas(16) float f[4];
  simde_mm_store_ps(f, v);
  return f[3];
#endif
}

inline float Lane0(V v) {
#if defined(__aarch64__) || defined(_M_ARM64)
  return vgetq_lane_f32(simde__m128_to_neon_f32(v), 0);
#else
  alignas(16) float f[4];
  simde_mm_store_ps(f, v);
  return f[0];
#endif
}

inline V ToV(const PPCVRegister& r) { return simde_mm_load_ps(r.f32); }
inline void FromV(PPCVRegister& r, V v) { simde_mm_store_ps(r.f32, v); }
inline V VSel(V mask, V a, V b) {
  return simde_mm_castsi128_ps(REX_VSEL(simde_mm_castps_si128(mask), simde_mm_castps_si128(a),
                                        simde_mm_castps_si128(b)));
}
template <int Imm>
inline V VPermW(V v) {
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v), Imm));
}
inline V VMadd(V a, V b, V c) { return simde_mm_fmadd_ps(a, b, c); }
inline V VNmsub(V a, V b, V c) {
  return simde_mm_xor_ps(simde_mm_fmsub_ps(a, b, c),
                         simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))));
}

inline float F32Bits(uint32_t u) { return std::bit_cast<float>(u); }
inline double F64Bits(uint64_t u) { return std::bit_cast<double>(u); }

inline double AbsBit(double x) {
  return std::bit_cast<double>(std::bit_cast<uint64_t>(x) & 0x7FFFFFFFFFFFFFFFull);
}

inline double NegBit(double x) {
  return std::bit_cast<double>(std::bit_cast<uint64_t>(x) ^ 0x8000000000000000ull);
}

inline float NegBitF(float x) { return std::bit_cast<float>(std::bit_cast<uint32_t>(x) ^ 0x80000000u); }

inline float AbsBitF(float x) { return std::bit_cast<float>(std::bit_cast<uint32_t>(x) & 0x7FFFFFFFu); }

inline bool SignBit(double x) { return (std::bit_cast<uint64_t>(x) >> 63) != 0; }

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
// 1. Cody-Waite rational atan2 (sub_823F3DF0)
//    Generated: generated/default/pinyon_shift_recomp.92.cpp:223-415
//    Constants from .rdata @ 0x83297160 (bit-exact IEEE-754 double patterns).
// ---------------------------------------------------------------------------
inline double Atan2Exact(double y, double x) {
  const double kPiHalf = F64Bits(0x3FF921FB54442D18ull);
  const double kPi = F64Bits(0x400921FB54442D18ull);
  const double k2MinusSqrt3 = F64Bits(0x3FD126145E9ECD56ull);
  const double kSqrt3 = F64Bits(0x3FFBB67AE8584CAAull);
  const double kP0 = F64Bits(0xC02B60A651061CE2ull);
  const double kP1 = F64Bits(0xC034817FB9E2BCCBull);
  const double kP2 = F64Bits(0xC020FD3F5C8D6A63ull);
  const double kP3 = F64Bits(0xBFEACD7AD9B187BDull);
  const double kQ0 = F64Bits(0x4044887CBCC495A9ull);
  const double kQ1 = F64Bits(0x40558A12040B6DA5ull);
  const double kQ2 = F64Bits(0x404DCA0A320DA3D7ull);
  const double kQ3 = F64Bits(0x402E0C49E14AC710ull);
  static constexpr uint64_t kOffBits[4] = {
      0x0000000000000000ull,
      0x3FE0C152382D7366ull,
      0x3FF921FB54442D18ull,
      0x3FF0C152382D7366ull,
  };

  double r;
  if (x == 0.0) {
    if (y == 0.0) {
      if (!SignBit(x)) {
        return y;
      }
      return SignBit(y) ? NegBit(kPi) : kPi;
    }
    r = kPiHalf;
  } else {
    const double ax = AbsBit(x);
    const double ay = AbsBit(y);
    int idx = 0;
    double num = ay;
    double den = ax;
    if (ay > ax) {
      den = ay;
      num = ax;
      idx = 2;
    }
    double t = num / den;
    if (t > k2MinusSqrt3) {
      idx += 1;
      const double d = kSqrt3 + t;
      t = std::fma(kSqrt3, t, -1.0) / d;
    }
    const double s = t * t;
    double p = std::fma(kP3, s, kP2);
    double q = kQ3 + s;
    p = std::fma(p, s, kP1);
    q = std::fma(q, s, kQ2);
    p = std::fma(p, s, kP0);
    q = std::fma(q, s, kQ1);
    p = p * s;
    q = std::fma(q, s, kQ0);
    p = (p * t) / q;
    r = p + t;
    if (idx > 1) {
      r = NegBit(r);
    }
    r = F64Bits(kOffBits[idx]) + r;
  }

  const double pi_minus_r = kPi - r;
  double res = (x >= 0.0) ? r : pi_minus_r;
  if (SignBit(y)) {
    res = NegBit(res);
  }
  return res;
}

inline void Atan2(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_823F3DF0(ctx, base);
    return;
  }
  ctx.f1.f64 = Atan2Exact(ctx.f1.f64, ctx.f2.f64);
}

// ---------------------------------------------------------------------------
// 2. Time-of-day active window checks (sub_82CFD280, sub_82CFDB38, sub_82D04C00)
//    Generated:
//      sub_82CFD280: pinyon_shift_recomp.235.cpp:24286-24362 (offsets +280..+292)
//      sub_82CFDB38: pinyon_shift_recomp.111.cpp:24368-24444 (offsets +48..+60)
//      sub_82D04C00: pinyon_shift_recomp.67.cpp:23758-23852
// ---------------------------------------------------------------------------
inline uint32_t EnHorario(uint8_t* base, uint32_t obj, uint32_t off, double t) {
  const uint32_t h0 = L32(base, obj + off + 0u);
  const uint32_t m0 = L32(base, obj + off + 4u);
  const uint32_t h1 = L32(base, obj + off + 8u);
  const uint32_t m1 = L32(base, obj + off + 12u);
  const int32_t s0 = int32_t((h0 * 60u + m0) * 60u);
  const int32_t s1 = int32_t((h1 * 60u + m1) * 60u);
  const double start = double(float(double(int64_t(s0))));
  const double end = double(float(double(int64_t(s1))));
  if (start < end) {
    return (t > start && t < end) ? 1u : 0u;
  }
  if (t > start) return 1u;
  return (t < end) ? 1u : 0u;
}

inline void ComprobarHorario280(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = EnHorario(base, ctx.r3.u32, 280u, ctx.f1.f64);
}

inline void ComprobarHorario48(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = EnHorario(base, ctx.r3.u32, 48u, ctx.f1.f64);
}

inline void ActualizarEstadoHorario(PPCContext& ctx, uint8_t* base) {
  const uint32_t obj = ctx.r3.u32;
  if (L8(base, obj + 108u) == 0u) [[likely]] {
    return;
  }
  uint32_t p = L32(base, obj + 96u);
  uint32_t activo;
  if (p != 0u) {
    activo = EnHorario(base, p, 280u, ctx.f1.f64);
  } else {
    p = L32(base, obj + 100u);
    if (p == 0u) {
      return;
    }
    activo = EnHorario(base, p, 48u, ctx.f1.f64);
  }
  const uint8_t estado = L8(base, obj + 109u);
  if (activo == 0u && estado != 0u) [[unlikely]] {
    const uint32_t orig_r1 = ctx.r1.u32;
    const uint64_t orig_lr = ctx.lr;
    const uint32_t frame_r1 = orig_r1 - 96u;
    E32(base, frame_r1, orig_r1);
    ctx.r1.u32 = frame_r1;
    ctx.r3.u64 = obj;
    ctx.lr = FH1_ADDR(0x82D04C60u);
    __imp__sub_82D004E0(ctx, base);
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
  } else if (activo != 0u && estado == 0u) [[unlikely]] {
    const uint32_t orig_r1 = ctx.r1.u32;
    const uint64_t orig_lr = ctx.lr;
    const uint32_t frame_r1 = orig_r1 - 96u;
    E32(base, frame_r1, orig_r1);
    ctx.r1.u32 = frame_r1;
    ctx.r3.u64 = obj;
    ctx.lr = FH1_ADDR(0x82D04C80u);
    __imp__sub_82D03AB0(ctx, base);
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
  }
}

// ---------------------------------------------------------------------------
// 3. Forza tire lookup & slip/camber force evaluator (sub_82D2F348)
//    Generated: generated/default/pinyon_shift_recomp.105.cpp:27388-28904
//    Inlines sub_82D49550 (surface lookup) and Atan2Exact (sub_823F3DF0).
// ---------------------------------------------------------------------------
inline uint32_t BuscarSuperficie284(uint8_t* base, uint32_t mgr, uint32_t idx) {
  const uint32_t ini = L32(base, mgr + 48u);
  const uint32_t fin = L32(base, mgr + 52u);
  const int32_t diff = int32_t(fin - ini);
  const uint32_t cnt = uint32_t(rex::ppc::divw(diff, 284));
  if (idx < cnt) {
    return ini + idx * 284u;
  }
  return ini + cnt * 284u - 284u;
}

// fnmsubs, -(a * b - c), where the copy negates a double. GCC fuses the negation of a float into c - a * b, which gives +0
// where the copy gets -0: TU4's native negates the bits. The base game's stays as it is, macros so that its code does not move.
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_FNMSUBS(a, b, c) NegBitF(std::fmaf(a, b, -c))
#else
#define FH1_FNMSUBS(a, b, c) -std::fmaf(a, b, -c)
#endif

// The wheel turns the way it slides. The game skips on "below zero", so a NaN goes on; the base game's native skips a
// NaN too, and stays as it is.
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_GIRO_A_FAVOR(giro) !((giro) < 0.0f)
#else
#define FH1_GIRO_A_FAVOR(giro) (giro) >= 0.0f
#endif

inline void EvaluarFuerzasNeumatico(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82D2F348(ctx, base);
    return;
  }

  const uint32_t r28 = ctx.r3.u32;
  const uint32_t r31 = ctx.r4.u32;
  const uint32_t r16 = ctx.r9.u32;
  const uint32_t r14 = ctx.r10.u32;
  const double in_f1 = ctx.f1.f64;  // f23
  const double in_f2 = ctx.f2.f64;  // f31
  const double in_f3 = ctx.f3.f64;  // f30
  const double in_f4 = ctx.f4.f64;  // f29

  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 96u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  const uint32_t tabla_base = L32(base, r31 + Rueda(1008u));
  const uint32_t r29 = tabla_base + 1700u;
  const uint32_t r30 = tabla_base + 36u;

  uint32_t r23 = 0u;
  if (L8(base, r31 + Rueda(796u)) != 0u && (r31 + 336u) != 0u) [[likely]] {
    const uint32_t surf_idx = L8(base, r31 + 337u);
    const uint32_t mgr = L32(base, r28 + 368u);
    r23 = BuscarSuperficie284(base, mgr, surf_idx);
  }

  const uint32_t r21 = r28 + 2768u;
  const uint32_t vt0 = L32(base, r21);
  float f27_tmp = Lf(base, r31 + 108u) * Lf(base, r31 + 84u);
  const float f10_a = Lf(base, r31 + 104u) * Lf(base, r31 + 100u);
  f27_tmp = f27_tmp * Lf(base, r31 + 80u);
  f27_tmp = f27_tmp * Lf(base, r31 + 76u);
  const float f27_scale = f27_tmp * Lf(base, r23 + 4u);
  float f28_val = f10_a * f27_scale;

  // Virtual call 1: vtable + 1192
  ctx.r3.u64 = r21;
  ctx.lr = FH1_ADDR(0x82D2F418u);
  LlamarIndirecta(ctx, base, L32(base, vt0 + 1192u));
  const double vc1_f1 = ctx.f1.f64;

  constexpr uint32_t kTuningAddr = FH1_ADDR(0x834AA248u);
  float f10_val = float(double(float(vc1_f1 * double(Lf(base, r31 + 96u)))) * double(f27_scale));
  if (L8(base, r28 + 5807u) == 0u) {
    if (double(Lf(base, r31 + 728u)) > double(Lf(base, kTuningAddr + 344u))) {
      const float mul_tun = Lf(base, kTuningAddr + 352u);
      f28_val = mul_tun * f28_val;
      f10_val = mul_tun * f10_val;
    }
  }

  // Signs and absolute values of f2, f3, f4
  const double f27_abs = AbsBit(in_f2);
  double f20_abs = AbsBit(in_f4);
  const double f17_abs = AbsBit(in_f3);
  const float f7_sgn = (in_f2 >= 0.0) ? -1.0f : 1.0f;
  const float f21_sgn = (in_f4 >= 0.0) ? -1.0f : 1.0f;
  const float f18_sgn = (in_f3 >= 0.0) ? -1.0f : 1.0f;

  // Axis 0 lookup on r29 (longitudinal load)
  const float r29_lo = Lf(base, r29 + 0u);
  const float r29_hi = Lf(base, r29 + 12u);
  const float r29_inv = Lf(base, r29 + 20u);
  const uint32_t r29_n2 = L32(base, r29 + 24u) - 2u;
  const float r29_d = r29_lo - r29_hi;
  const float r29_max = (r29_d >= 0.0f) ? r29_lo : r29_hi;
  const float r29_min = (r29_d >= 0.0f) ? r29_hi : r29_lo;
  double cl1 = (double(float(in_f1 - double(r29_max))) >= 0.0) ? double(r29_max) : in_f1;
  cl1 = (double(float(cl1 - double(r29_min))) >= 0.0) ? cl1 : double(r29_min);
  const float cl1_saved = float(cl1);
  const float delta1 = float(cl1 - double(r29_lo));
  uint32_t r27_idx = uint32_t(rex::ppc::fctidz(double(r29_inv * delta1)));
  if (r27_idx >= r29_n2) r27_idx = r29_n2;
  const uint32_t r24_idx = r27_idx + 1u;
  const float r27_f = float(double(uint64_t(r27_idx)));
  const float f25_frac = (FH1_FNMSUBS(Lf(base, r29 + 16u), r27_f, delta1)) * r29_inv;

  // Axis 0 lookup on r30 (lateral load)
  const float r30_lo = Lf(base, r30 + 0u);
  const float r30_hi = Lf(base, r30 + 12u);
  const float r30_inv = Lf(base, r30 + 20u);
  const uint32_t r30_n2 = L32(base, r30 + 24u) - 2u;
  const float r30_d = r30_lo - r30_hi;
  const float r30_max = (r30_d >= 0.0f) ? r30_lo : r30_hi;
  const float r30_min = (r30_d >= 0.0f) ? r30_hi : r30_lo;
  double cl2 = (double(float(in_f1 - double(r30_max))) >= 0.0) ? double(r30_max) : in_f1;
  cl2 = (double(float(cl2 - double(r30_min))) >= 0.0) ? cl2 : double(r30_min);
  const float cl2_saved = float(cl2);
  const float delta2 = float(cl2 - double(r30_lo));
  uint32_t r26_idx = uint32_t(rex::ppc::fctidz(double(r30_inv * delta2)));
  if (r26_idx >= r30_n2) r26_idx = r30_n2;
  const uint32_t r22_idx = r26_idx + 1u;
  const float r26_f = float(double(uint64_t(r26_idx)));
  const float f24_frac = (FH1_FNMSUBS(Lf(base, r30 + 16u), r26_f, delta2)) * r30_inv;

  const uint32_t r20_ptr = r30 + r26_idx * 808u;
  const uint32_t r19_ptr = r30 + r22_idx * 808u;
  const uint32_t r18_ptr = r29 + r27_idx * 808u;
  const uint32_t r17_ptr = r29 + r24_idx * 808u;

  const float surf12 = Lf(base, r23 + 12u);
  const float surf20 = Lf(base, r23 + 20u);
  const double v_denom = (double(float(f27_abs - 6.0)) >= 0.0) ? f27_abs : 6.0;
  const float f7_slip = float(f20_abs / v_denom);

  const float f11_surf = std::fmaf(surf12, 0.0f, 1.0f);
  const float f19_val = f11_surf * f28_val;
  const float f11_saved = f11_surf * f10_val;

  const float r20_48 = Lf(base, r20_ptr + 48u);
  const float f28_lat = std::fmaf(Lf(base, r19_ptr + 48u) - r20_48, f24_frac, r20_48);

  const float r18_48 = Lf(base, r18_ptr + 48u);
  const float f26_lon = std::fmaf(Lf(base, r17_ptr + 48u) - r18_48, f25_frac, r18_48);

  Ef(base, r31 + 652u, f7_slip);

  const float f13_rad = surf20 * F32Bits(0x3C8EFA35u);
  const float f0_blend = std::fmaf((f13_rad / f28_lat) - 1.0f, surf12, 1.0f);
  const float f13_lon_scale = f0_blend * f26_lon;
  const float f29_lat_scale = f0_blend * f28_lat;
  float f30_slip_x = f7_slip / f13_lon_scale;

  // Virtual call 2: vtable + 180
  const uint32_t vt1 = L32(base, r21);
  ctx.r3.u64 = r21;
  ctx.lr = FH1_ADDR(0x82D2F634u);
  LlamarIndirecta(ctx, base, L32(base, vt1 + 180u));
  const uint32_t vc2_bool = ctx.r3.u32 & 0xFFu;

  if (vc2_bool != 0u && L8(base, kTuningAddr + 385u) != 0u) {
    const float k1p7 = F32Bits(0x3FD9999Au);
    float f12_w = (Lf(base, r28 + 5896u) - 5.0f) * F32Bits(0x3E2AAAABu);
    f12_w = ((f12_w - 1.0f) >= 0.0f) ? 1.0f : f12_w;
    if (f30_slip_x > k1p7) {
      if (FH1_GIRO_A_FAVOR(Lf(base, r31 + 12u) * f21_sgn)) {
        f12_w = (f12_w >= 0.0f) ? f12_w : 0.0f;
        const float f13_ex = f30_slip_x - k1p7;
        const float f11_r = 1.0f - AbsBitF(Lf(base, r28 + 2772u) / Lf(base, r28 + 2852u));
        f12_w = f11_r * f12_w;
        f30_slip_x = FH1_FNMSUBS(f12_w, f13_ex, f30_slip_x);
      }
    }
  }

  if (int32_t(L32(base, r28 + 6184u)) != 0 && f30_slip_x > 1.0f) {
    const float w12 = Lf(base, r31 + 12u);
    if (FH1_GIRO_A_FAVOR(w12 * f21_sgn)) {
      const int32_t mode = int32_t(L32(base, r28 + 5288u));
      if (mode == 2 || r31 == L32(base, r28 + 5292u) || r31 == L32(base, r28 + 5296u)) {
        const float inv_s = 1.0f / f30_slip_x;
        const float w820 = Lf(base, r31 + Rueda(820u));
        f30_slip_x = 1.0f;
        const float d_inv = (inv_s - 1.0f) * f21_sgn;
        const float d_v = float(double(d_inv) * f20_abs);
        f20_abs = double(float(double(inv_s) * f20_abs));
        const float corr = d_v * w820;
        Ef(base, r31 + 12u, w12 + corr);
        const uint32_t p6144 = L32(base, r28 + 6144u);
        if (p6144 != 0u) {
          const uint32_t widx = L32(base, r31 + Rueda(800u));
          const uint32_t dst = p6144 + widx * 20u + 132u;
          Ef(base, dst, Lf(base, dst) + corr);
        }
      }
    }
  }

  // Lateral slip angle (3-way slip_sq branch with Atan2Exact)
  const double f13_sq = double(float(f17_abs * f17_abs));
  const double f31_sq = rex::ppc::FmaddsSingle(f27_abs, f27_abs, f13_sq);
  float f31_slip_y;
  if (f31_sq > 1.0) {
    const float ang = float(Atan2Exact(f17_abs, f27_abs));
    f31_slip_y = ang / f29_lat_scale;
  } else if (f31_sq < double(F32Bits(0x3EFAE147u))) {
    f31_slip_y = float(f17_abs * double(F32Bits(0x3FB6DB6Eu)));
  } else {
    const float f16_lin = float(f17_abs * double(F32Bits(0x3FB6DB6Eu)));
    const float ang = float(Atan2Exact(f17_abs, f27_abs));
    const float f10_rt = float(std::sqrt(f31_sq));
    const float f11_ang = ang / f29_lat_scale;
    const float prod = (f11_ang - f16_lin) * (f10_rt - F32Bits(0x3F333333u));
    f31_slip_y = std::fmaf(prod, F32Bits(0x40555555u), f16_lin);
  }

  constexpr uint32_t kGravAddr = FH1_ADDR(0x8223689Cu);
  const float grav = Lf(base, kGravAddr);
  const float mass_g0 = Lf(base, r28 + 352u) * grav;
  const float load4 = float(in_f1 * 4.0);
  Ef(base, r31 + 628u, (f31_slip_y * f29_lat_scale) * f18_sgn);
  Ef(base, r31 + 152u, load4 / mass_g0);

  const float comb_sq = std::fmaf(f31_slip_y, f31_slip_y, f30_slip_x * f30_slip_x);
  const float comb_rt = std::sqrtf(comb_sq);
  const float kEps = F32Bits(0x38D1B717u);
  const float f29_comb = ((kEps - comb_rt) >= 0.0f) ? kEps : comb_rt;
  const float inv_comb = 1.0f / f29_comb;

  // Longitudinal 2D + camber trilinear lookup (r29)
  const float r29_s_lo = Lf(base, r29 + 28u);
  const float r29_s_hi = Lf(base, r29 + 32u);
  const float r29_s_inv = Lf(base, r29 + 40u);
  const uint32_t r29_s_n2 = L32(base, r29 + 44u) - 2u;
  const float r29_s_d = r29_s_lo - r29_s_hi;
  const float r29_s_max = (r29_s_d >= 0.0f) ? r29_s_lo : r29_s_hi;
  const float r29_s_min = (r29_s_d >= 0.0f) ? r29_s_hi : r29_s_lo;
  float s1 = f29_comb * f26_lon;
  s1 = ((s1 - r29_s_max) >= 0.0f) ? r29_s_max : s1;
  s1 = ((s1 - r29_s_min) >= 0.0f) ? s1 : r29_s_min;
  const float s1_delta = s1 - r29_s_lo;
  uint32_t s1_idx = uint32_t(rex::ppc::fctidz(double(r29_s_inv * s1_delta)));
  if (s1_idx >= r29_s_n2) s1_idx = r29_s_n2;
  const float s1_idx_f = float(double(uint64_t(s1_idx)));
  const float s1_frac = (FH1_FNMSUBS(Lf(base, r29 + 36u), s1_idx_f, s1_delta)) * r29_s_inv;

  const float surf32 = Lf(base, r23 + 32u);
  const float w88 = Lf(base, r31 + 88u);
  const float w92 = Lf(base, r31 + 92u);
  const float cam_lon = ((w88 - surf32) >= 0.0f) ? w88 : surf32;
  const float cam_lat = ((w92 - surf32) >= 0.0f) ? w92 : surf32;

  const float f2_lat_in = f29_comb * f28_lat;
  const float f5_lon_dir = inv_comb * f30_slip_x;

  {
    const uint32_t row0 = r27_idx * 202u;
    const uint32_t row1 = r24_idx * 202u;
    const uint32_t c0 = s1_idx;
    const uint32_t c1 = s1_idx + 1u;
    const float a00 = Lf(base, r29 + ((row0 + c0 + 14u) << 2));
    const float a01 = Lf(base, r29 + ((row0 + c1 + 14u) << 2));
    const float a10 = Lf(base, r29 + ((row1 + c0 + 14u) << 2));
    const float a11 = Lf(base, r29 + ((row1 + c1 + 14u) << 2));
    const float b00 = Lf(base, r29 + ((row0 + c0 + 114u) << 2));
    const float b01 = Lf(base, r29 + ((row0 + c1 + 114u) << 2));
    const float b10 = Lf(base, r29 + ((row1 + c0 + 114u) << 2));
    const float b11 = Lf(base, r29 + ((row1 + c1 + 114u) << 2));

    const float i_a0 = std::fmaf(a01 - a00, s1_frac, a00);
    const float i_b0 = std::fmaf(b01 - b00, s1_frac, b00);
    const float i_a1 = std::fmaf(a11 - a10, s1_frac, a10);
    const float i_b1 = std::fmaf(b11 - b10, s1_frac, b10);

    const float i_0 = std::fmaf(i_b0 - i_a0, cam_lon, i_a0);
    const float i_1 = std::fmaf(i_b1 - i_a1, cam_lon, i_a1);
    const float mu_lon = std::fmaf(i_1 - i_0, f25_frac, i_0);

    const float fx = (((mu_lon * f5_lon_dir) * cl1_saved) * f21_sgn) * f19_val;
    Ef(base, r16, fx);
    Ef(base, r31 + 144u, mu_lon);

    const float fx_re = Lf(base, r16);
    const float mass_g1 = Lf(base, r28 + 352u) * grav;
    Ef(base, r31 + 136u, (fx_re * 4.0f) / mass_g1);
  }

  // Lateral 2D + camber trilinear lookup (r30)
  const float r30_s_lo = Lf(base, r30 + 28u);
  const float r30_s_hi = Lf(base, r30 + 32u);
  const float r30_s_inv = Lf(base, r30 + 40u);
  const uint32_t r30_s_n2 = L32(base, r30 + 44u) - 2u;
  const float r30_s_d = r30_s_lo - r30_s_hi;
  const float r30_s_max = (r30_s_d >= 0.0f) ? r30_s_lo : r30_s_hi;
  const float r30_s_min = (r30_s_d >= 0.0f) ? r30_s_hi : r30_s_lo;
  float s2 = ((f2_lat_in - r30_s_max) >= 0.0f) ? r30_s_max : f2_lat_in;
  s2 = ((s2 - r30_s_min) >= 0.0f) ? s2 : r30_s_min;
  const float s2_delta = s2 - r30_s_lo;
  uint32_t s2_idx = uint32_t(rex::ppc::fctidz(double(r30_s_inv * s2_delta)));
  if (s2_idx >= r30_s_n2) s2_idx = r30_s_n2;
  const float s2_idx_f = float(double(uint64_t(s2_idx)));
  const float s2_frac = (FH1_FNMSUBS(Lf(base, r30 + 36u), s2_idx_f, s2_delta)) * r30_s_inv;

  const float f11_lat_dir = inv_comb * f31_slip_y;

  {
    const uint32_t row0 = r26_idx * 202u;
    const uint32_t row1 = r22_idx * 202u;
    const uint32_t c0 = s2_idx;
    const uint32_t c1 = s2_idx + 1u;
    const float a00 = Lf(base, r30 + ((row0 + c0 + 14u) << 2));
    const float a01 = Lf(base, r30 + ((row0 + c1 + 14u) << 2));
    const float a10 = Lf(base, r30 + ((row1 + c0 + 14u) << 2));
    const float a11 = Lf(base, r30 + ((row1 + c1 + 14u) << 2));
    const float b00 = Lf(base, r30 + ((row0 + c0 + 114u) << 2));
    const float b01 = Lf(base, r30 + ((row0 + c1 + 114u) << 2));
    const float b10 = Lf(base, r30 + ((row1 + c0 + 114u) << 2));
    const float b11 = Lf(base, r30 + ((row1 + c1 + 114u) << 2));

    const float i_a0 = std::fmaf(a01 - a00, s2_frac, a00);
    const float i_b0 = std::fmaf(b01 - b00, s2_frac, b00);
    const float i_a1 = std::fmaf(a11 - a10, s2_frac, a10);
    const float i_b1 = std::fmaf(b11 - b10, s2_frac, b10);

    const float i_0 = std::fmaf(i_b0 - i_a0, cam_lat, i_a0);
    const float i_1 = std::fmaf(i_b1 - i_a1, cam_lat, i_a1);
    const float mu_lat = std::fmaf(i_1 - i_0, f24_frac, i_0);

    const float fy = (((mu_lat * f11_lat_dir) * cl2_saved) * f18_sgn) * f11_saved;
    Ef(base, r14, fy);
    Ef(base, r31 + 140u, mu_lat);

    const int32_t widx1 = int32_t(L32(base, r31 + Rueda(800u)));
    const float fy_re = Lf(base, r14);
    const float mass_g2 = Lf(base, r28 + 352u) * grav;
    Ef(base, r31 + 132u, (fy_re * 4.0f) / mass_g2);

    if (widx1 >= 2) {
      const float c6116 = Lf(base, r28 + 6116u);
      const float c6120 = Lf(base, r28 + 6120u);
      const float c6128 = Lf(base, r28 + 6128u);
      const float c6124 = Lf(base, r28 + 6124u);
      const float c6112 = Lf(base, r28 + 6112u);
      const float abs_v = AbsBitF(f31_slip_y);
      const float abs_2772 = AbsBitF(Lf(base, r28 + 2772u));
      const float fy_cur = Lf(base, r14);

      const float d1 = c6116 - c6120;
      const float lo1 = (d1 >= 0.0f) ? c6120 : c6116;
      const float hi1 = (d1 >= 0.0f) ? c6116 : c6120;
      const float d2 = c6124 - c6128;
      const float lo2 = (d2 >= 0.0f) ? c6128 : c6124;
      const float hi2 = (d2 >= 0.0f) ? c6124 : c6128;

      const float t1 = std::fmaf((abs_v - lo1) / (hi1 - lo1), 1.0f - c6112, c6112);
      const float t2 = (abs_2772 - lo2) / (hi2 - lo2);
      float w_a = ((abs_2772 - hi2) >= 0.0f) ? 1.0f : t2;
      float w_b = ((abs_v - hi1) >= 0.0f) ? 1.0f : t1;
      w_a = ((lo2 - abs_2772) >= 0.0f) ? 0.0f : w_a;
      w_b = ((lo1 - abs_v) >= 0.0f) ? c6112 : w_b;
      const float scale_r = std::fmaf(w_a, 1.0f - w_b, w_b);
      Ef(base, r14, scale_r * fy_cur);
    }
  }

  if (int32_t(L32(base, r31 + Rueda(800u))) >= 2) {
    const float s28_a = Lf(base, r23 + 28u);
    Ef(base, r14, Lf(base, r14) * s28_a);
    const float fx_c = Lf(base, r16);
    const float s28_b = Lf(base, r23 + 28u);
    Ef(base, r16, fx_c * s28_b);
  }

  if (int32_t(L32(base, r31 + Rueda(808u))) != 0) {
    const uint32_t vt2 = L32(base, r21);
    const float f16_surf = 1.0f - Lf(base, r23 + 36u);
    ctx.r3.u64 = r21;
    ctx.lr = FH1_ADDR(0x82D2FC44u);
    LlamarIndirecta(ctx, base, L32(base, vt2 + 344u));
    const double vc3_f1 = ctx.f1.f64;

    const float c6688 = Lf(base, r28 + 6688u);
    const float fy_pre = Lf(base, r14);
    float t3 = float(vc3_f1 - 10.0) * F32Bits(0x3DCCCCCDu);
    t3 = ((t3 - 1.0f) >= 0.0f) ? 1.0f : t3;
    t3 = (t3 >= 0.0f) ? t3 : 0.0f;
    t3 = t3 * f16_surf;
    const float scale3 = -std::fmaf(t3, c6688, -1.0f);  // written so in the copy too: fused in both
    Ef(base, r14, scale3 * fy_pre);
    Ef(base, r16, Lf(base, r16) * scale3);
  }

  // Final epilogue writes to r31
  const float r18_52 = Lf(base, r18_ptr + 52u);
  const float r17_52 = Lf(base, r17_ptr + 52u);
  const float pk_lon = (std::fmaf(r17_52 - r18_52, f25_frac, r18_52) * cl1_saved) * f19_val;
  Ef(base, r31 + 436u, pk_lon);

  const float r20_52 = Lf(base, r20_ptr + 52u);
  const float r19_52 = Lf(base, r19_ptr + 52u);
  const float pk_lat = (std::fmaf(r19_52 - r20_52, f24_frac, r20_52) * cl2_saved) * f11_saved;

  Ef(base, r31 + 492u, f30_slip_x * f21_sgn);
  Ef(base, r31 + 516u, f31_slip_y * f18_sgn);
  Ef(base, r31 + 440u, pk_lat);
  Ef(base, r31 + 444u, Lf(base, r16));
  E8(base, r31 + 433u, 1u);
  Ef(base, r31 + 468u, Lf(base, r14));
  Ef(base, r31 + 604u, f29_comb);
  Ef(base, r31 + 704u, NegBitF(float(double(f18_sgn) * f17_abs)));
  Ef(base, r31 + 708u, NegBitF(float(double(f7_sgn) * f27_abs)));
  Ef(base, r31 + 712u, NegBitF(float(double(f21_sgn) * f20_abs)));

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

// ---------------------------------------------------------------------------
// 4. Wheel-ground contact & suspension raycast update (sub_82D2D730)
//    Generated: generated/default/pinyon_shift_recomp.14.cpp:26325-27524
//    Inlines sub_82D49550 (surface lookup) via BuscarSuperficie284.
//    0 loops, 1 virtual call (vtable+572), 7 external helper calls.
//    Eliminates 416B frame spills/reloads for 18 GPRs + 7 FPRs + v127 and
//    replaces ~30 guest-stack vector/scalar round-trips with host registers.
// ---------------------------------------------------------------------------
inline void ActualizarContactoSuspension(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82D2D730(ctx, base);
    return;
  }

  const uint32_t r28 = ctx.r3.u32;
  const uint32_t r14 = ctx.r4.u32;
  const uint32_t r31 = r28 + (r14 * kPasoRueda + kRuedas);
  const uint32_t r15 = r31 + Rueda(796u);

  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 416u;

  const float f30 = 0.0f;
  // Clear contact normal output slots on guest stack frame (r1+112..127)
  Ef(base, frame_r1 + 112u, f30);
  E32(base, frame_r1 + 116u, 0u);
  E32(base, frame_r1 + 120u, 0u);
  E32(base, frame_r1 + 124u, 0u);
  Ef(base, frame_r1 + 84u, f30);
  Ef(base, frame_r1 + 88u, f30);

  if (L8(base, r15) == 0u) {
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
    return;
  }

  const uint32_t r10 = r31 + 336u;
  Ef(base, r31 + 724u, f30);
  E8(base, r31 + 432u, 0u);

  const uint32_t r9 = r28 + 16u;
  const uint32_t r11_mat = r9 + 96u;
  const double f13_24 = double(Lf(base, r31 + 24u));
  const double f12_956 = double(Lf(base, r31 + Rueda(956u)));
  const double f11_868 = double(Lf(base, r31 + Rueda(868u)));
  const double f0_816 = double(Lf(base, r31 + Rueda(816u)));
  const double f28 = REX_FADDS(f11_868, f12_956);
  const double f0_rad = REX_FSUBS(f0_816, f13_24);

  const V v61_m2 = LoadV(base, r11_mat + 32u);
  const V v0_m1 = LoadV(base, r11_mat + 16u);
  const V v12_m0 = LoadV(base, r11_mat);
  const uint64_t r18_p = L64(base, r28 + 112u);
  const uint64_t r17_p = L64(base, r28 + 120u);
  const V v60_128 = LoadV(base, r28 + 128u);
  const double f25 = double(Lf(base, r31 + 0u));
  const double f29 = double(Lf(base, r31 + 48u));
  const double f10_824 = double(Lf(base, r31 + Rueda(824u)));
  const double f13_off = REX_FSUBS(F64Bits(0x3FB9999980000000ull), f29);
  const double f8 = REX_FSUBS(f28, f0_rad);
  const double f9 = REX_FSUBS(f25, f0_rad);
  const double f12_992 = double(Lf(base, r31 + Rueda(992u)));
  const double f11_1000 = double(Lf(base, r31 + Rueda(1000u)));
  const float f13_mid = float(REX_FADDS(f8, f10_824));

  const uint32_t r3_hit = L32(base, r10 + 4u);
  const V v58_176 = LoadV(base, r9 + 160u);
  const V v56_nrm = LoadV(base, r10 + 16u);
  const V v57_origin = LoadV(base, r3_hit);

  // Transform start/end suspension probe points by car basis matrix (v12_m0, v0_m1, v61_m2).
  // Guest big-endian stack vectors: lane3=word0=f12_992, lane2=word1=p_y, lane1=word2=f11_1000, lane0=word3=0.
  const float p0_x = float(f12_992);
  const float p0_y = f13_mid;
  const float p0_z = float(f11_1000);
  const float p1_y = float(REX_FADDS(f9, f10_824));
  const V vp_a = simde_mm_set_ps(p0_x, p0_y, p0_z, 0.0f);
  const V vp_b = simde_mm_set_ps(p0_x, p1_y, p0_z, 0.0f);
  const V v_p0_m = VMadd(
      VPermW<0xFF>(vp_a), v12_m0,
      VMadd(VPermW<0xAA>(vp_a), v0_m1, simde_mm_mul_ps(VPermW<0x55>(vp_a), v61_m2)));
  const V v_p1_ok = VMadd(
      VPermW<0xFF>(vp_b), v12_m0,
      VMadd(VPermW<0xAA>(vp_b), v0_m1, simde_mm_mul_ps(VPermW<0x55>(vp_b), v61_m2)));

  const V v61_splat = simde_mm_set1_ps(float(f10_824));
  const V v60_splat = simde_mm_set1_ps(float(f29));
  const V v53_splat = simde_mm_set1_ps(float(f13_off));
  // Generated code: stw r10,100(r1) (r10=r31+336) and stw r29,92(r1) (r29=0).
  const V v8_splat = simde_mm_castsi128_ps(simde_mm_set1_epi32(int32_t(r10)));
  const V v9_splat = simde_mm_setzero_ps();

  const V v59_dot = rex::ppc::simde_mm_vmsum3fp128(v56_nrm, v60_128);
  const V v62_thr = LoadV(base, FH1_ADDR(0x834A9AF0u));
  const V v63_neg = simde_mm_xor_ps(LoadV(base, FH1_ADDR(0x834A9A10u)), simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000u))));
  const V v2_miss = LoadV(base, FH1_ADDR(0x834A99D0u));
  const V v1_one = simde_mm_set1_ps(1.0f);
  const V v55_zero = simde_mm_setzero_ps();

  const V v12_w0 = simde_mm_add_ps(v_p0_m, v58_176);
  const V v58_w1 = simde_mm_add_ps(v_p1_ok, v58_176);
  const V v59_d0 = simde_mm_sub_ps(
      simde_mm_sub_ps(rex::ppc::simde_mm_vmsum3fp128(simde_mm_sub_ps(v12_w0, v57_origin), v56_nrm),
                      v61_splat),
      v60_splat);
  const V v61_d1 = simde_mm_sub_ps(
      simde_mm_sub_ps(rex::ppc::simde_mm_vmsum3fp128(simde_mm_sub_ps(v58_w1, v57_origin), v56_nrm),
                      v61_splat),
      v60_splat);

  const V v62_c0 = simde_mm_cmpge_ps(v59_dot, v62_thr);
  const V v63_c1 = simde_mm_cmpge_ps(v59_d0, v63_neg);
  const V v57_gt0 = simde_mm_cmpgt_ps(v59_d0, v55_zero);
  const V v4_den = simde_mm_sub_ps(v59_d0, v61_d1);
  const V v61_c2 = simde_mm_cmpgt_ps(v53_splat, v61_d1);
  const V v61_gt4 = simde_mm_cmpgt_ps(v4_den, v55_zero);

  const V v0_hit = simde_mm_and_ps(simde_mm_and_ps(v62_c0, v61_c2), v63_c1);
  const V v30_out = VSel(v0_hit, v9_splat, v8_splat);
  const V v31_d0 = VSel(v0_hit, v55_zero, v59_d0);
  const V v9_d1 = VSel(v0_hit, v55_zero, v61_d1);

  const V v6_seg = simde_mm_sub_ps(v58_w1, v12_w0);
  // Reciprocal estimate + 2 Newton-Raphson steps matching exact generated REX_VREFP macro.
  const V v13_e0 = REX_VREFP(v4_den);
  const V v13_e1 = VMadd(v13_e0, VNmsub(v4_den, v13_e0, v1_one), v13_e0);
  const V v8_nan = simde_mm_cmpeq_ps(v13_e1, v13_e1);
  const V v13_e2 = VMadd(v13_e1, VNmsub(v4_den, v13_e1, v1_one), v13_e1);
  const V v11_inv = VSel(v8_nan, v13_e0, v13_e2);
  const V v13_t = VSel(simde_mm_and_ps(v57_gt0, v61_gt4), v55_zero, simde_mm_mul_ps(v59_d0, v11_inv));
  const V v11_res = VSel(v0_hit, v2_miss, v13_t);
  const V v12_pt = VMadd(v13_t, v6_seg, v12_w0);
  const V v127_hit = VSel(v0_hit, v55_zero, v12_pt);

  // Save the exact frame values that downstream callees / branches read.
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;
  E32(base, frame_r1 + 92u, 0u);
  Ef(base, frame_r1 + 96u, float(f13_off));
  E32(base, frame_r1 + 100u, r10);
  E32(base, frame_r1 + 104u, r15);
  E64(base, frame_r1 + 144u, r18_p);
  E64(base, frame_r1 + 152u, r17_p);
  StoreV(base, frame_r1 + 160u, v60_128);
  E64(base, frame_r1 + 176u, L64(base, r28 + 144u));
  E64(base, frame_r1 + 184u, L64(base, r28 + 152u));
  StoreV(base, frame_r1 + 128u, v30_out);
  Ef(base, frame_r1 + 80u, Lane3(v11_res));
  Ef(base, frame_r1 + 84u, Lane3(v31_d0));
  Ef(base, frame_r1 + 88u, Lane3(v9_d1));

  uint32_t r18_obj = std::bit_cast<uint32_t>(Lane0(v30_out));
  if (r18_obj == 0u) {
    E8(base, r15, 0u);
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
    return;
  }

  const uint32_t surf_idx = L8(base, r18_obj + 1u);
  const uint32_t mgr = L32(base, r28 + 368u);
  const V v63_len2 = rex::ppc::simde_mm_vmsum3fp128(LoadV(base, r28 + 192u), LoadV(base, r28 + 192u));
  StoreV(base, frame_r1 + 112u, v127_hit);
  StoreV(base, frame_r1 + 128u, v63_len2);

  double f31_w;
  {
    const double f0_l = double(Lane3(v63_len2));
    const double c1 = F64Bits(0x3FF0000000000000ull);
    const double c2 = F64Bits(0x401528F5C0000000ull);
    const double c3 = F64Bits(0x3FCDD63AA0000000ull);
    const double f8_w = REX_FSUBS(f0_l, c1);
    const double f12_w = REX_FSUBS(f0_l, c2);
    const double f11_w = REX_FMULS(f8_w, c3);
    const double f0_m = REX_FSUBS(c1, f0_l);
    const double f13_w = (f12_w >= 0.0) ? c1 : f11_w;
    f31_w = REX_FRSP_SINGLE((f0_m >= 0.0) ? 0.0 : f13_w);
  }

  const uint32_t r17_surf = BuscarSuperficie284(base, mgr, surf_idx);
  const uint32_t r22_tun = FH1_ADDR(0x834AA248u);
  double f26_v = 0.0;
  double f27_v = 0.0;
  double f11_hit_d = f29;

  if (L8(base, r28 + 5821u) >= L32(base, r22_tun + 380u)) {
    ctx.r3.u64 = frame_r1 + 128u;
    ctx.r4.u64 = r17_surf + 164u;
    ctx.f1.f64 = double(Lf(base, frame_r1 + 112u));
    ctx.f2.f64 = double(Lf(base, frame_r1 + 120u));
    ctx.lr = FH1_ADDR(0x82D2DB14u);
    __imp__sub_82D4A208(ctx, base);
    const uint32_t p3 = ctx.r3.u32;
    const double d0 = REX_FMULS(double(Lf(base, p3 + 0u)), f31_w);
    const double d4 = REX_FMULS(double(Lf(base, p3 + 4u)), f31_w);
    const double d8 = REX_FMULS(double(Lf(base, p3 + 8u)), f31_w);
    Ef(base, frame_r1 + 112u, float(d0));
    Ef(base, frame_r1 + 116u, float(d4));
    Ef(base, frame_r1 + 120u, float(d8));
    f26_v = d4;
    f27_v = d8;
    f11_hit_d = d0;
  }

  double f31_d1 = double(Lane3(v9_d1));
  double f13_res;
  if (f29 != f11_hit_d) {
    const double f0_diff = REX_FSUBS(f11_hit_d, f29);
    const double f10_d0 = double(Lane3(v31_d0));
    const double f12_eps = F64Bits(0x3F947AE140000000ull);
    const double f13_n1 = REX_FSUBS(f31_d1, f0_diff);
    const double f0_n0 = REX_FSUBS(f10_d0, f0_diff);
    if (f13_n1 < f12_eps && !(f0_n0 < F64Bits(0xBFD3333340000000ull))) {
      Ef(base, frame_r1 + 84u, float(f0_n0));
      f31_d1 = f13_n1;
      if (f0_n0 > 0.0) {
        f13_res = REX_FDIVS(f0_n0, REX_FSUBS(f0_n0, f13_n1));
      } else {
        f13_res = 0.0;
      }
    } else {
      r18_obj = 0u;
      f13_res = double(Lane3(v11_res));
    }
  } else {
    if (f31_d1 > double(Lf(base, 0x82000C60u))) {
      r18_obj = 0u;
    }
    f13_res = double(Lane3(v11_res));
  }

  if (r18_obj == 0u) {
    E8(base, r15, 0u);
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
    return;
  }

  const uint8_t b432 = (f31_d1 > F64Bits(0x3F747AE140000000ull)) ? 1u : 0u;
  const double c1_0 = double(Lf(base, 0x82000D28u));
  const double f12_sp = REX_FSUBS(f25, f28);
  const double f10_cl = REX_FSUBS(f13_res, c1_0);
  const double f9_r31_0 = double(Lf(base, r31 + 0u));
  Ef(base, r31 + 48u, float(f11_hit_d));
  E8(base, r31 + 432u, b432);
  const double f11_r31_24 = double(Lf(base, r31 + 24u));
  double f0_t = (f10_cl >= 0.0) ? c1_0 : f13_res;
  f0_t = (f0_t >= 0.0) ? f0_t : 0.0;
  f0_t = REX_FSUBS(REX_FMADDS(f12_sp, f0_t, f28), f9_r31_0);
  const double f13_neg = NegBit(f0_t);
  f0_t = (f13_neg >= 0.0) ? 0.0 : f0_t;
  Ef(base, r31 + 24u, float(REX_FADDS(f0_t, f11_r31_24)));

  const uint32_t r29_nrm = r31 + 176u;
  if (L8(base, r22_tun + 384u) != 0u) {
    FromV(ctx.v1, v127_hit);
    ctx.r3.u64 = r29_nrm;
    ctx.r4.u64 = r18_obj;
    ctx.lr = FH1_ADDR(0x82D2DC50u);
    sub_82CB6308(ctx, base);
  } else {
    StoreV(base, r29_nrm, LoadV(base, r18_obj + 16u));
  }

  ctx.r3.u64 = r17_surf;
  ctx.lr = FH1_ADDR(0x82D2DC64u);
  __imp__sub_82D46AD0(ctx, base);
  if ((ctx.r3.u32 & 0xFFu) != 0u) {
    V v1_tilt;
    if (L8(base, r28 + 5821u) >= L32(base, r22_tun + 380u)) {
      Ef(base, frame_r1 + 128u, float(NegBit(f27_v)));
      Ef(base, frame_r1 + 132u, 0.0f);
      Ef(base, frame_r1 + 136u, float(f26_v));
      Ef(base, frame_r1 + 140u, 0.0f);
      StoreV(base, frame_r1 + 112u, LoadV(base, frame_r1 + 128u));
      ctx.r3.u64 = frame_r1 + 112u;
      ctx.f1.f64 = F64Bits(0x3FE3333340000000ull);
      ctx.lr = FH1_ADDR(0x82D2DCB0u);
      sub_82CB7A88(ctx, base);
      v1_tilt = LoadV(base, frame_r1 + 112u);
      StoreV(base, r31 + 192u, v1_tilt);
    } else {
      v1_tilt = LoadV(base, r31 + 192u);
      StoreV(base, frame_r1 + 112u, v1_tilt);
    }
    FromV(ctx.v1, v1_tilt);
    ctx.r3.u64 = frame_r1 + 144u;
    ctx.lr = FH1_ADDR(0x82D2DCD4u);
    __imp__sub_82CB6EA0(ctx, base);
    ctx.r3.u64 = r29_nrm;
    ctx.r4.u64 = frame_r1 + 144u;
    FromV(ctx.v1, LoadV(base, r29_nrm));
    ctx.lr = FH1_ADDR(0x82D2DCE4u);
    __imp__sub_82CB6AA0(ctx, base);
  }

  const double f0_24 = double(Lf(base, r31 + 24u));
  const double f13_956 = double(Lf(base, r31 + Rueda(956u)));
  if (f0_24 > f13_956) {
    const double f12_ex = REX_FSUBS(f0_24, f13_956);
    const double f11_0 = double(Lf(base, r31 + 0u));
    Ef(base, r31 + 24u, float(f13_956));
    const double f0_868 = double(Lf(base, r31 + Rueda(868u)));
    const double f13_0 = REX_FADDS(f12_ex, f11_0);
    Ef(base, r31 + 0u, float(f13_0));
    if (f13_0 > f0_868) {
      Ef(base, r31 + 724u, float(REX_FSUBS(f13_0, f0_868)));
      Ef(base, r31 + 0u, float(f0_868));
    }
    const uint32_t r21_vt = r28 + 2768u;
    ctx.r3.u64 = frame_r1 + 128u;
    ctx.r4.u64 = r21_vt;
    ctx.r5.u64 = r14;
    ctx.lr = FH1_ADDR(0x82D2DD3Cu);
    LlamarIndirecta(ctx, base, L32(base, L32(base, r21_vt) + 572u));

    const V v63_nrm = LoadV(base, r29_nrm);
    const V v62_dot = rex::ppc::simde_mm_vmsum3fp128(LoadV(base, frame_r1 + 128u), v63_nrm);
    StoreV(base, frame_r1 + 128u, v62_dot);
    const double f12_dot = double(Lane3(v62_dot));
    if (f12_dot < F64Bits(0xBFE0000000000000ull) && f31_d1 < double(Lf(base, FH1_ADDR(0x822368D8u)))) {
      const V v62_128 = LoadV(base, r28 + 128u);
      const V v63_d2 = rex::ppc::simde_mm_vmsum3fp128(v63_nrm, v62_128);
      StoreV(base, frame_r1 + 160u, v62_128);
      StoreV(base, frame_r1 + 112u, v63_d2);
      const double f0_03 = F64Bits(0x3FD3333340000000ull);
      const double f9_d2 = double(Lane3(v63_d2));
      const double f10_den = (REX_FSUBS(f0_03, f9_d2) >= 0.0) ? f0_03 : f9_d2;
      const double f13_div = REX_FDIVS(F64Bits(0xBFF0000000000000ull), f10_den);
      const double f0_add = REX_FADDS(f12_dot, F64Bits(0x3FE0000000000000ull));
      const double f11_4 = double(Lf(base, r31 + 4u));
      Ef(base, r31 + 4u, float(REX_FMADDS(f13_div, f0_add, f11_4)));
    }
  }

  const double f0_84 = NegBit(double(Lf(base, frame_r1 + 84u)));
  const double f13_724 = double(Lf(base, r31 + 724u));
  E8(base, r15, 1u);
  const double f0_pos = (NegBit(f0_84) >= 0.0) ? 0.0 : f0_84;
  Ef(base, r31 + 724u, float(REX_FADDS(f0_pos, f13_724)));
  ctx.r3.u64 = r31 + 336u;
  ctx.r4.u64 = r18_obj;
  ctx.lr = FH1_ADDR(0x82D2DE34u);
  __imp__sub_82CB5B60(ctx, base);

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

// ---------------------------------------------------------------------------
// 5. Full wheel force & torque evaluator (sub_82D36DF8)
//    Generated: generated/default/pinyon_shift_recomp.86.cpp:25493-26734
//    Inlines sub_82D49550 (BuscarSuperficie284) and calls already-native
//    EvaluarFuerzasNeumatico (sub_82D2F348).
//    0 loops, 1 virtual call (vtable+1192), 7 external helper calls.
//    Eliminates 608B frame spills/reloads for 6 GPRs + 18 FPRs + v125..v127
//    and all scalar/FP intermediate stack round-trips.
// ---------------------------------------------------------------------------
inline void EvaluarFuerzasRuedaCompleta(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82D36DF8(ctx, base);
    return;
  }

  const uint32_t r29 = ctx.r3.u32;
  const uint32_t r27 = ctx.r4.u32;
  const uint32_t r26 = ctx.r5.u32;
  const uint32_t r31 = ctx.r6.u32;
  const double in_f1_dt = double(float(ctx.f1.f64));  // stored as stfs f1, 660(r1)

  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 608u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  if (L8(base, r31 + Rueda(796u)) == 0u) {
    ctx.r3.u64 = r31;
    ctx.lr = FH1_ADDR(0x82D36E5Cu);
    __imp__sub_82D2F278(ctx, base);
    Ef(base, r27 + 8u, 0.0f);
    Ef(base, r27 + 4u, 0.0f);
    Ef(base, r27 + 0u, 0.0f);
    Ef(base, r26 + 8u, 0.0f);
    Ef(base, r26 + 4u, 0.0f);
    Ef(base, r26 + 0u, 0.0f);
#if FH1_IS_TITLE_UPDATE_V4  // its new counter: calls with contact since the last one without
    E32(base, r31 + 768u, 0u);
#endif
    ctx.r1.u32 = orig_r1;
    ctx.lr = orig_lr;
    return;
  }

#if FH1_IS_TITLE_UPDATE_V4
  E32(base, r31 + 768u, L32(base, r31 + 768u) + 1u);
#endif
  const V v127_nrm = LoadV(base, r31 + 176u);
  StoreV(base, frame_r1 + 192u, v127_nrm);
  const uint32_t r30_surf = BuscarSuperficie284(base, L32(base, r29 + 368u), L8(base, r31 + 337u));

  const V v63_car_pos = LoadV(base, r29 + 176u);
  const double f13_676 = double(Lf(base, r31 + 676u));
  const double f0_700 = double(Lf(base, r31 + 700u));
  const double f0_sum = REX_FADDS(f0_700, f13_676);
  const double f28_load = (NegBit(f0_sum) >= 0.0) ? 0.0 : f0_sum;

  const V v62_816 = LoadSplatF32(base, r31 + Rueda(816u));
  const V v61_256 = LoadV(base, r31 + 256u);
  const V v60_208 = LoadV(base, r31 + 208u);
  const V v59_208c = LoadV(base, r29 + 16u + 176u);
  const V v58_224c = LoadV(base, r29 + 16u + 192u);

  const V v62_arm = simde_mm_sub_ps(simde_mm_sub_ps(v60_208, simde_mm_mul_ps(v61_256, v62_816)),
                                    v63_car_pos);
  const V v126_ry = VPermW<0x78>(v62_arm);
  const V v125_rz = VPermW<0x9C>(v62_arm);
  const V v61_wy = VPermW<0x9C>(v58_224c);
  const V v0_wz = VPermW<0x78>(v58_224c);
  const V v1_vel = simde_mm_add_ps(VNmsub(v0_wz, v125_rz, simde_mm_mul_ps(v61_wy, v126_ry)), v59_208c);

  FromV(ctx.v1, v1_vel);
  FromV(ctx.v2, v127_nrm);
  ctx.r3.u64 = frame_r1 + 272u;
  ctx.lr = FH1_ADDR(0x82D36F58u);
  __imp__sub_82CB7AD8(ctx, base);

  ctx.r3.u64 = r29;
  ctx.r4.u64 = frame_r1 + 192u;
  ctx.r5.u64 = r31;
  ctx.r6.u64 = frame_r1 + 208u;
  ctx.r7.u64 = frame_r1 + 256u;
  ctx.lr = FH1_ADDR(0x82D36F70u);
  __imp__sub_82D21BC8(ctx, base);

  const double f0_12 = double(Lf(base, r31 + 12u));
  const double f13_816 = double(Lf(base, r31 + Rueda(816u)));
  const V v62_ws = simde_mm_set1_ps(float(REX_FMULS(f0_12, f13_816)));
  const V v127_t = LoadV(base, frame_r1 + 208u);
  const V v63_pt = LoadV(base, frame_r1 + 272u);
  const V v61_lat = LoadV(base, frame_r1 + 256u);

  const V v60_dot1 = rex::ppc::simde_mm_vmsum3fp128(v63_pt, v127_t);
  const V v61_dot2 = rex::ppc::simde_mm_vmsum3fp128(v63_pt, v61_lat);
  const V v63_rel = simde_mm_sub_ps(v63_pt, simde_mm_mul_ps(v127_t, v62_ws));
  const V v63_dot3 = rex::ppc::simde_mm_vmsum3fp128(v63_rel, v127_t);

  StoreV(base, frame_r1 + 192u, v60_dot1);
  StoreV(base, frame_r1 + 208u, v61_dot2);
  StoreV(base, frame_r1 + 240u, v63_dot3);

  const double f29_vs = double(Lane3(v63_dot3));
  const double f30_vl = double(Lane3(v60_dot1));
  const double f31_va = double(Lane3(v61_dot2));

  ctx.r3.u64 = r29;
  ctx.f0.f64 = REX_FMULS(f0_12, f29_vs);
  if (!(ctx.f0.f64 < 0.0)) {
    ctx.lr = FH1_ADDR(0x82D36FE8u);
    __imp__sub_82D24150(ctx, base);
  } else {
    ctx.lr = FH1_ADDR(0x82D36FF0u);
    __imp__sub_82D24208(ctx, base);
  }
  Ef(base, r31 + 104u, float(ctx.f1.f64));

  // Call already-native EvaluarFuerzasNeumatico (sub_82D2F348)
  ctx.r3.u64 = r29;
  ctx.r4.u64 = r31;
  ctx.r9.u64 = frame_r1 + 168u;
  ctx.r10.u64 = frame_r1 + 180u;
  ctx.f1.f64 = f28_load;
  ctx.f2.f64 = f30_vl;
  ctx.f3.f64 = f31_va;
  ctx.f4.f64 = f29_vs;
  ctx.lr = FH1_ADDR(0x82D37020u);
  EvaluarFuerzasNeumatico(ctx, base);

  StoreV(base, r31 + 752u, v127_t);
  StoreV(base, r31 + 736u, v61_lat);

  const uint32_t r21_vt = r29 + 2768u;
  const double f29_80 = double(Lf(base, r31 + 80u));
  const double f28_76 = double(Lf(base, r31 + 76u));
  ctx.r3.u64 = r21_vt;
  ctx.lr = FH1_ADDR(0x82D37054u);
  LlamarIndirecta(ctx, base, L32(base, L32(base, r21_vt) + 1192u));
  const double vc_f1 = ctx.f1.f64;

  // Surface rolling/friction & aligning torque math (kept purely in host registers)
  const double s60 = double(Lf(base, r30_surf + 60u));
  const double s64 = double(Lf(base, r30_surf + 64u));
  const double s68 = double(Lf(base, r30_surf + 68u));
  const double s72 = double(Lf(base, r30_surf + 72u));
  const double s76 = double(Lf(base, r30_surf + 76u));
  const double s80 = double(Lf(base, r30_surf + 80u));
  const double s84 = double(Lf(base, r30_surf + 84u));
  const double s88 = double(Lf(base, r30_surf + 88u));
  const double s92 = double(Lf(base, r30_surf + 92u));
  const double s96 = double(Lf(base, r30_surf + 96u));
  const double s100 = double(Lf(base, r30_surf + 100u));
  const double s104 = double(Lf(base, r30_surf + 104u));
  const double s108 = double(Lf(base, r30_surf + 108u));
  const double s112 = double(Lf(base, r30_surf + 112u));
  const double s116 = double(Lf(base, r30_surf + 116u));
  const double s120 = double(Lf(base, r30_surf + 120u));

  const double abs_vl = AbsBit(f30_vl);
  const double abs_va = AbsBit(f31_va);
  const double k1_0 = F64Bits(0x3FF0000000000000ull);
  const double k0_0 = 0.0;
  const double k0_25 = F64Bits(0x3FD0000000000000ull);
  const double k4_0 = F64Bits(0x4010000000000000ull);
  const double k57_3 = F64Bits(0x404CA5DC00000000ull);

  const double f8_a = REX_FSUBS(s60, s72);
  const double f21_lo = (f8_a >= 0.0) ? s72 : s60;
  const double f8_hi = (f8_a >= 0.0) ? s60 : s72;
  const double f23_a = REX_FRSP_SINGLE(f21_lo);
  const double f12_a = REX_FRSP_SINGLE(f8_hi);
  const double f10_a = f23_a;
  const double f11_a = f12_a;

  const double f1_b = REX_FSUBS(s84, s88);
  const double f5_lo = REX_FRSP_SINGLE((f1_b >= 0.0) ? s88 : s84);
  const double f14_hi = REX_FRSP_SINGLE((f1_b >= 0.0) ? s84 : s88);
  const double f25_lo = f5_lo;
  const double f3_hi = f14_hi;

  const double f16_c = REX_FSUBS(s108, s112);
  const double f25_c = REX_FRSP_SINGLE((f16_c >= 0.0) ? s112 : s108);
  const double f27_c = REX_FRSP_SINGLE((f16_c >= 0.0) ? s108 : s112);

  // Curve 1: (abs_vl, [s60..s72] -> [s68..s80])
  double c1 = REX_FMADDS(REX_FDIVS(REX_FSUBS(abs_vl, f23_a), REX_FSUBS(f12_a, f23_a)),
                         REX_FSUBS(s80, s68), s68);
  c1 = (REX_FSUBS(abs_vl, f12_a) >= 0.0) ? s80 : c1;
  const double f28_c1 = (REX_FSUBS(f23_a, abs_vl) >= 0.0) ? s68 : c1;

  // Curve 2: (abs_va, [s60..s72] -> [s64..s76])
  double c2 = REX_FMADDS(REX_FDIVS(REX_FSUBS(abs_va, f10_a), REX_FSUBS(f11_a, f10_a)),
                         REX_FSUBS(s76, s64), s64);
  c2 = (REX_FSUBS(abs_va, f11_a) >= 0.0) ? s76 : c2;
  const double f25_c2 = (REX_FSUBS(f10_a, abs_va) >= 0.0) ? s64 : c2;

  // Curve 3: (abs_vl, [s84..s88] -> [s100..s104])
  double c3 = REX_FMADDS(REX_FDIVS(REX_FSUBS(abs_vl, f5_lo), REX_FSUBS(f14_hi, f5_lo)),
                         REX_FSUBS(s104, s100), s100);
  c3 = (REX_FSUBS(abs_vl, f14_hi) >= 0.0) ? s104 : c3;
  const double f12_c3 = REX_FRSP_SINGLE((REX_FSUBS(f5_lo, abs_vl) >= 0.0) ? s100 : c3);

  // Curve 4: (abs_va, [s84..s88] -> [s92..s96])
  double c4 = REX_FMADDS(REX_FDIVS(REX_FSUBS(abs_va, f25_lo), REX_FSUBS(f3_hi, f25_lo)),
                         REX_FSUBS(s96, s92), s92);
  c4 = (REX_FSUBS(abs_va, f3_hi) >= 0.0) ? s96 : c4;
  const double f10_c4 = REX_FRSP_SINGLE((REX_FSUBS(f25_lo, abs_va) >= 0.0) ? s92 : c4);

  const double f5_s = REX_FMULS(REX_FMULS(f28_76, f29_80), double(Lf(base, r31 + 104u)));
  const double f7_s = REX_FMULS(REX_FMULS(vc_f1, f28_76), f29_80);
  const double f29_628 = double(Lf(base, r31 + 628u));
  const double f6_deg = REX_FMULS(f29_628, k57_3);
  const double f7_absd = AbsBit(f6_deg);

  // Curve 5: (|f6_deg|, [s108..s112] -> [s116..s120])
  double c5 = REX_FMADDS(REX_FDIVS(REX_FSUBS(f7_absd, f25_c), REX_FSUBS(f27_c, f25_c)),
                         REX_FSUBS(s120, s116), s116);
  c5 = (REX_FSUBS(f7_absd, f27_c) >= 0.0) ? s120 : c5;
  const double f13_c5 = REX_FRSP_SINGLE((REX_FSUBS(f25_c, f7_absd) >= 0.0) ? s116 : c5);

  const double f25_w1 = (REX_FSUBS(abs_vl, k4_0) >= 0.0) ? k1_0 : REX_FMULS(abs_vl, k0_25);
  const double f11_w1 = (REX_FSUBS(abs_vl, k4_0) >= 0.0) ? k1_0 : REX_FMULS(abs_vl, k0_25);
  const double f11_w1c = REX_FRSP_SINGLE((NegBit(abs_vl) >= 0.0) ? k0_0 : f11_w1);
  double f0_w2 = (REX_FSUBS(abs_va, k4_0) >= 0.0) ? k1_0 : REX_FMULS(abs_va, k0_25);
  f0_w2 = REX_FRSP_SINGLE((NegBit(abs_va) >= 0.0) ? k0_0 : f0_w2);

  const double f26_r = (REX_FSUBS(abs_va, k4_0) >= 0.0) ? k1_0 : REX_FMULS(abs_va, k0_25);
  const double f24_t1 = REX_FMULS(f11_w1c, f12_c3);
  const double f27_t2 = REX_FMULS(f13_c5, REX_FMULS(f0_w2, f10_c4));

  const double r28_356 = double(Lf(base, FH1_ADDR(0x834AA248u) + 356u));
  const double f16_160 = double(Lf(base, r31 + 160u));

  ctx.f1.f64 = f16_160;
  ctx.f2.f64 = f24_t1;
  ctx.f3.f64 = REX_FMULS(r28_356, in_f1_dt);
  ctx.lr = FH1_ADDR(0x82D37388u);
  __imp__sub_82CB7CF0(ctx, base);

  const double f0_step1 = ctx.f1.f64;
  const double f0_cl1 = (REX_FSUBS(f0_step1, f24_t1) >= 0.0) ? f24_t1 : f0_step1;
  Ef(base, r31 + 160u, float(f0_cl1));

  ctx.f1.f64 = double(Lf(base, r31 + 156u));
  ctx.f2.f64 = f27_t2;
  ctx.f3.f64 = REX_FMULS(r28_356, in_f1_dt);
  ctx.lr = FH1_ADDR(0x82D373ACu);
  __imp__sub_82CB7CF0(ctx, base);

  const double f1_step2 = ctx.f1.f64;
  const double f10_s = REX_FRSP_SINGLE((NegBit(abs_va) >= 0.0) ? k0_0 : f26_r);
  const double f9_s = REX_FRSP_SINGLE((NegBit(abs_vl) >= 0.0) ? k0_0 : f25_w1);
  const double f7_s2 = REX_FRSP_SINGLE(f25_c2);
  const double f3_s2 = REX_FRSP_SINGLE(f28_c1);

  const double sgn_va = (f31_va >= 0.0) ? 1.0 : -1.0;
  const double sgn_vl = (f30_vl >= 0.0) ? 1.0 : -1.0;

  const double fx_raw = double(Lf(base, frame_r1 + 168u));
  const double fz_raw = double(Lf(base, frame_r1 + 180u));
  const double f4_fx = REX_FDIVS(fx_raw, f5_s);
  const double f5_fz = REX_FDIVS(fz_raw, f7_s);
  Ef(base, frame_r1 + 96u, float(f4_fx));
  Ef(base, frame_r1 + 80u, float(f5_fz));

  const double f10_drag = REX_FMULS(REX_FMULS(REX_FMULS(REX_FMULS(f10_s, f7_s2), sgn_va), f7_s), f28_load);
  const double f9_rr = REX_FMULS(REX_FMULS(REX_FMULS(REX_FMULS(f9_s, f3_s2), sgn_vl), f5_s), f28_load);
  const double f28_160 = double(Lf(base, r31 + 160u));
  const double f5_160 = REX_FMULS(REX_FMULS(f28_160, sgn_vl), f28_load);
  const double f7_156 = (REX_FSUBS(f1_step2, f27_t2) >= 0.0) ? f27_t2 : f1_step2;
  Ef(base, r31 + 156u, float(f7_156));
  const double f9_156 = REX_FMULS(REX_FMULS(f7_156, sgn_va), f28_load);
  const double f8_neg = NegBit(f5_160);
  const double f10_fin = REX_FADDS(NegBit(f10_drag), fz_raw);
  const double f13_fin = NegBit(f9_156);
  const double f0_fin = REX_FADDS(NegBit(f9_rr), fx_raw);

  // Assemble force vector v13 and torque vector v12 (exact order matching generated code lines 26588-26630).
  // Note: at line 26502, generated code loads v63 from r1+256 (v61_lat), while v127 stays r1+208 (v127_t).
  const V v13_exact = VMadd(v127_t, simde_mm_set1_ps(float(f0_fin)),
                            simde_mm_mul_ps(v61_lat, simde_mm_set1_ps(float(f10_fin))));
  const V v12_part = VMadd(v127_t, simde_mm_set1_ps(float(f8_neg)),
                           simde_mm_mul_ps(v61_lat, simde_mm_set1_ps(float(f13_fin))));
  const V v11_part = VMadd(v127_t, simde_mm_set1_ps(float(f4_fx)),
                           simde_mm_mul_ps(v61_lat, simde_mm_set1_ps(float(f5_fz))));
  const V v63_torq_in = simde_mm_add_ps(v11_part, v12_part);
  const V v12_torque = VNmsub(v126_ry, VPermW<0x9C>(v63_torq_in),
                              simde_mm_mul_ps(v125_rz, VPermW<0x78>(v63_torq_in)));

  StoreV(base, r27, v13_exact);
  StoreV(base, r26, v12_torque);
  const V v128_c = LoadV(base, r29 + 128u);
  const V v_dot_out = rex::ppc::simde_mm_vmsum3fp128(v12_torque, v128_c);
  Ef(base, r31 + 148u, Lane3(v_dot_out));

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

}  // namespace fh1::fisica2
