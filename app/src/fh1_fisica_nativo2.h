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

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/fma_single.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>
#include <rex/system/xmemory.h>

extern "C" REX_FUNC(__imp__sub_823F3DF0);
extern "C" REX_FUNC(__imp__sub_82D2F348);
extern "C" REX_FUNC(__imp__sub_82D04C00);
extern "C" REX_FUNC(__imp__sub_82CFD280);
extern "C" REX_FUNC(__imp__sub_82CFDB38);
extern "C" REX_FUNC(__imp__sub_82D004E0);
extern "C" REX_FUNC(__imp__sub_82D03AB0);

namespace fh1::fisica2 {

constexpr uint64_t kImagenBase = 0x82000000ull;
constexpr uint64_t kImagenTam = 0x1620000ull;
constexpr uint64_t kCodigoBase = 0x823E0000ull;
constexpr uint64_t kCodigoTam = 0xE0F59Cull;
constexpr uint64_t kReservaThunks = 0x10000ull;

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__)
  return base + a;
#else
  if (a < 0xE0000000u) [[likely]] return base + a;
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

inline float Lf(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  return std::bit_cast<float>(u);
}

inline void Ef(uint8_t* base, uint32_t a, float v) { E32(base, a, std::bit_cast<uint32_t>(v)); }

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
    ctx.lr = 0x82D04C60u;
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
    ctx.lr = 0x82D04C80u;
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

  const uint32_t tabla_base = L32(base, r31 + 1008u);
  const uint32_t r29 = tabla_base + 1700u;
  const uint32_t r30 = tabla_base + 36u;

  uint32_t r23 = 0u;
  if (L8(base, r31 + 796u) != 0u && (r31 + 336u) != 0u) [[likely]] {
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
  ctx.lr = 0x82D2F418u;
  LlamarIndirecta(ctx, base, L32(base, vt0 + 1192u));
  const double vc1_f1 = ctx.f1.f64;

  constexpr uint32_t kTuningAddr = 0x834AA248u;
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
  const float f25_frac = (-std::fmaf(Lf(base, r29 + 16u), r27_f, -delta1)) * r29_inv;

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
  const float f24_frac = (-std::fmaf(Lf(base, r30 + 16u), r26_f, -delta2)) * r30_inv;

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
  ctx.lr = 0x82D2F634u;
  LlamarIndirecta(ctx, base, L32(base, vt1 + 180u));
  const uint32_t vc2_bool = ctx.r3.u32 & 0xFFu;

  if (vc2_bool != 0u && L8(base, kTuningAddr + 385u) != 0u) {
    const float k1p7 = F32Bits(0x3FD9999Au);
    float f12_w = (Lf(base, r28 + 5896u) - 5.0f) * F32Bits(0x3E2AAAABu);
    f12_w = ((f12_w - 1.0f) >= 0.0f) ? 1.0f : f12_w;
    if (f30_slip_x > k1p7) {
      if ((Lf(base, r31 + 12u) * f21_sgn) >= 0.0f) {
        f12_w = (f12_w >= 0.0f) ? f12_w : 0.0f;
        const float f13_ex = f30_slip_x - k1p7;
        const float f11_r = 1.0f - AbsBitF(Lf(base, r28 + 2772u) / Lf(base, r28 + 2852u));
        f12_w = f11_r * f12_w;
        f30_slip_x = -std::fmaf(f12_w, f13_ex, -f30_slip_x);
      }
    }
  }

  if (int32_t(L32(base, r28 + 6184u)) != 0 && f30_slip_x > 1.0f) {
    const float w12 = Lf(base, r31 + 12u);
    if ((w12 * f21_sgn) >= 0.0f) {
      const int32_t mode = int32_t(L32(base, r28 + 5288u));
      if (mode == 2 || r31 == L32(base, r28 + 5292u) || r31 == L32(base, r28 + 5296u)) {
        const float inv_s = 1.0f / f30_slip_x;
        const float w820 = Lf(base, r31 + 820u);
        f30_slip_x = 1.0f;
        const float d_inv = (inv_s - 1.0f) * f21_sgn;
        const float d_v = float(double(d_inv) * f20_abs);
        f20_abs = double(float(double(inv_s) * f20_abs));
        const float corr = d_v * w820;
        Ef(base, r31 + 12u, w12 + corr);
        const uint32_t p6144 = L32(base, r28 + 6144u);
        if (p6144 != 0u) {
          const uint32_t widx = L32(base, r31 + 800u);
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

  constexpr uint32_t kGravAddr = 0x8223689Cu;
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
  const float s1_frac = (-std::fmaf(Lf(base, r29 + 36u), s1_idx_f, -s1_delta)) * r29_s_inv;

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
  const float s2_frac = (-std::fmaf(Lf(base, r30 + 36u), s2_idx_f, -s2_delta)) * r30_s_inv;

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

    const int32_t widx1 = int32_t(L32(base, r31 + 800u));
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

  if (int32_t(L32(base, r31 + 800u)) >= 2) {
    const float s28_a = Lf(base, r23 + 28u);
    Ef(base, r14, Lf(base, r14) * s28_a);
    const float fx_c = Lf(base, r16);
    const float s28_b = Lf(base, r23 + 28u);
    Ef(base, r16, fx_c * s28_b);
  }

  if (int32_t(L32(base, r31 + 808u)) != 0) {
    const uint32_t vt2 = L32(base, r21);
    const float f16_surf = 1.0f - Lf(base, r23 + 36u);
    ctx.r3.u64 = r21;
    ctx.lr = 0x82D2FC44u;
    LlamarIndirecta(ctx, base, L32(base, vt2 + 344u));
    const double vc3_f1 = ctx.f1.f64;

    const float c6688 = Lf(base, r28 + 6688u);
    const float fy_pre = Lf(base, r14);
    float t3 = float(vc3_f1 - 10.0) * F32Bits(0x3DCCCCCDu);
    t3 = ((t3 - 1.0f) >= 0.0f) ? 1.0f : t3;
    t3 = (t3 >= 0.0f) ? t3 : 0.0f;
    t3 = t3 * f16_surf;
    const float scale3 = -std::fmaf(t3, c6688, -1.0f);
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

}  // namespace fh1::fisica2
