// FH1-nx: Batch 4 hot guest-native rewrites with Base Disc + Title Update 4 parity.
//
// Functions (all strictly bit-exact, compiled with -ffp-contract=off):
//   - DesempaquetarNodoNav    : Base sub_82DF77A0 / TU4 sub_82EB99E0  (AI/crowd 12B record unpacker)
//   - PruebaEsferaTamano      : Base sub_8243FD70 / TU4 sub_8246FE78  (sphere screen-size cull leaf)
//   - PruebaAabbTamano        : Base sub_8243F9A0 / TU4 sub_8246FAA8  (AABB->sphere fused cull leaf)
//   - EvaluarObjetoEscena     : Base sub_824400B0 / TU4 sub_824701B8  (zero-frame fast-exit wrapper)
//   - AvanzarIndiceFiltro     : Base sub_82440FC8 / TU4 sub_824710D0  (filter cursor step)
//   - RecorrerObjetosEscena   : Base sub_82440CF8 / TU4 sub_82470E00  (2-stage prefetch + inlined fast-exit)
//   - ActualizarSistemaHorario: Base sub_82D0BAE0 / TU4 sub_82DCD8D0  (inlined TOD loop + 8-ahead prefetch)

#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include <rex/ppc/context.h>
#include <rex/ppc/function.h>
#include <rex/ppc/intrinsics.h>
#include "fh1_mem_invitado.h"

#if defined(PINYON_SHIFT_TITLE_UPDATE_V4) || (defined(FH1_IS_TITLE_UPDATE_V4) && FH1_IS_TITLE_UPDATE_V4)
#define FH1_CULL_TU4 1
#else
#define FH1_CULL_TU4 0
#endif

#ifndef FH1_CULL_NATIVO_HOST_TEST
#if FH1_CULL_TU4
extern "C" {
void __imp__RtlEnterCriticalSection(PPCContext& ctx, uint8_t* base);
void __imp__RtlLeaveCriticalSection(PPCContext& ctx, uint8_t* base);
void rexcrt_memmove(PPCContext& ctx, uint8_t* base);

void __imp__sub_82EB99E0(PPCContext& ctx, uint8_t* base);
void __imp__sub_8246FE78(PPCContext& ctx, uint8_t* base);
void __imp__sub_8246FAA8(PPCContext& ctx, uint8_t* base);
void __imp__sub_824701B8(PPCContext& ctx, uint8_t* base);
void __imp__sub_824710D0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82470E00(PPCContext& ctx, uint8_t* base);
void __imp__sub_82DCD8D0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82416F58(PPCContext& ctx, uint8_t* base);
void __imp__sub_8246EF60(PPCContext& ctx, uint8_t* base);
void __imp__sub_82A98600(PPCContext& ctx, uint8_t* base);

// TU4 callees of sub_82470E00
void sub_82411850(PPCContext& ctx, uint8_t* base);
void sub_8246F4B8(PPCContext& ctx, uint8_t* base);
void sub_82552708(PPCContext& ctx, uint8_t* base);
void sub_82EBDC20(PPCContext& ctx, uint8_t* base);
void sub_82E22D08(PPCContext& ctx, uint8_t* base);
void sub_82E1E268(PPCContext& ctx, uint8_t* base);
void sub_827E20B8(PPCContext& ctx, uint8_t* base);

// TU4 callees of sub_82DCD8D0 + sub_82DC6750 + sub_82416F58
void sub_82DC9958(PPCContext& ctx, uint8_t* base);
void sub_82DCC748(PPCContext& ctx, uint8_t* base);
void sub_82DC2330(PPCContext& ctx, uint8_t* base);
void sub_82DC5600(PPCContext& ctx, uint8_t* base);
void sub_82DC67E8(PPCContext& ctx, uint8_t* base);
void sub_824128D0(PPCContext& ctx, uint8_t* base);
void sub_82C953F8(PPCContext& ctx, uint8_t* base);
void sub_82414440(PPCContext& ctx, uint8_t* base);
void sub_82DC5810(PPCContext& ctx, uint8_t* base);
void sub_82488B88(PPCContext& ctx, uint8_t* base);
void sub_82DC7090(PPCContext& ctx, uint8_t* base);

// TU4 callees of sub_8246EF60 + sub_824701B8
void sub_8246F430(PPCContext& ctx, uint8_t* base);
void sub_82478260(PPCContext& ctx, uint8_t* base);
void sub_824714B0(PPCContext& ctx, uint8_t* base);
void sub_82471590(PPCContext& ctx, uint8_t* base);
void sub_824715F0(PPCContext& ctx, uint8_t* base);
void sub_82E9F610(PPCContext& ctx, uint8_t* base);
void sub_824713D8(PPCContext& ctx, uint8_t* base);
void sub_82478728(PPCContext& ctx, uint8_t* base);
void sub_8246ED78(PPCContext& ctx, uint8_t* base);
void sub_82EEC158(PPCContext& ctx, uint8_t* base);
void sub_8246FED8(PPCContext& ctx, uint8_t* base);
void sub_82436E00(PPCContext& ctx, uint8_t* base);

// Batch 8 TU4 natives & callees
void __imp__sub_82EEF5B8(PPCContext& ctx, uint8_t* base);
void __imp__sub_8308FBA8(PPCContext& ctx, uint8_t* base);
void __imp__sub_83005CD0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82F21568(PPCContext& ctx, uint8_t* base);
void sub_8308FAD8(PPCContext& ctx, uint8_t* base);
void sub_824193F8(PPCContext& ctx, uint8_t* base);
void sub_8249A5E8(PPCContext& ctx, uint8_t* base);
}
#else
extern "C" {
void __imp__RtlEnterCriticalSection(PPCContext& ctx, uint8_t* base);
void __imp__RtlLeaveCriticalSection(PPCContext& ctx, uint8_t* base);
void rexcrt_memmove(PPCContext& ctx, uint8_t* base);

void __imp__sub_82DF77A0(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243FD70(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243F9A0(PPCContext& ctx, uint8_t* base);
void __imp__sub_824400B0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82440FC8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82440CF8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D0BAE0(PPCContext& ctx, uint8_t* base);
void __imp__sub_823E6F88(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243EE58(PPCContext& ctx, uint8_t* base);
void __imp__sub_829DB690(PPCContext& ctx, uint8_t* base);

// Base callees of sub_82440CF8
void __imp__sub_823E1840(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243F3B0(PPCContext& ctx, uint8_t* base);
void __imp__sub_824E4218(PPCContext& ctx, uint8_t* base);
void __imp__sub_82DFBA00(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D60780(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D5BE58(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D6E950(PPCContext& ctx, uint8_t* base);

// Base callees of sub_82D0BAE0 + sub_82D04C00 + sub_823E6F88
void __imp__sub_82D07B68(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D0A958(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D004E0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D03AB0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D04C98(PPCContext& ctx, uint8_t* base);
void __imp__sub_823E2940(PPCContext& ctx, uint8_t* base);
void __imp__sub_82CD08C8(PPCContext& ctx, uint8_t* base);
void __imp__sub_823E44B0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D03CC0(PPCContext& ctx, uint8_t* base);
void __imp__sub_824594A0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82D05540(PPCContext& ctx, uint8_t* base);

// Base callees of sub_8243EE58 + sub_824400B0
void __imp__sub_8243F328(PPCContext& ctx, uint8_t* base);
void __imp__sub_82448BA0(PPCContext& ctx, uint8_t* base);
void __imp__sub_824413A8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82441488(PPCContext& ctx, uint8_t* base);
void __imp__sub_824414E8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82DDD040(PPCContext& ctx, uint8_t* base);
void __imp__sub_824412D0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82449068(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243EC70(PPCContext& ctx, uint8_t* base);
void __imp__sub_82B52C18(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243FDD0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82406E50(PPCContext& ctx, uint8_t* base);

// Batch 8 Base natives & callees
void __imp__sub_82E2D5A8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82FCEAB0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82F44C40(PPCContext& ctx, uint8_t* base);
void __imp__sub_82E5F908(PPCContext& ctx, uint8_t* base);
void __imp__sub_82FCE9E0(PPCContext& ctx, uint8_t* base);
void __imp__sub_823E9348(PPCContext& ctx, uint8_t* base);
void __imp__sub_8246AD60(PPCContext& ctx, uint8_t* base);
}
#endif
#endif

namespace fh1::cull_nativo {

// Smoothed draw-pressure scale for distant micro-props (1.0f = exact/off, >1.0f only above heavy draw threshold).
inline std::atomic<float> g_presion_escala{1.0f};

inline uint8_t* Hp(uint8_t* base, uint32_t a) { return fh1::Host(base, a); }
inline const uint8_t* Hp(const uint8_t* base, uint32_t a) { return fh1::Host(base, a); }

inline uint8_t L8(const uint8_t* base, uint32_t a) { return *Hp(base, a); }

inline uint16_t L16(const uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, Hp(base, a), 2);
  return __builtin_bswap16(v);
}

inline uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline uint64_t L64(const uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, Hp(base, a), 8);
  return __builtin_bswap64(v);
}

inline float Lf32(const uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline void E8(uint8_t* base, uint32_t a, uint8_t v) { *Hp(base, a) = v; }

inline void E16(uint8_t* base, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(Hp(base, a), &v, 2);
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline void Ef32(uint8_t* base, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  E32(base, a, u);
}

inline float F32Bits(uint32_t u) {
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline float FlushSubnormalF(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  if ((u & 0x7F800000u) == 0u) {
    u &= 0x80000000u;
    std::memcpy(&f, &u, 4);
  }
  return f;
}

#if defined(__aarch64__)
inline float32x4_t LoadF32x4Be(const uint8_t* p) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
}

// Loads exactly 12 bytes (3 big-endian floats) without reading past p + 12; lane 3 is 0.0f.
inline float32x4_t LoadF32x3Be(const uint8_t* p) {
  const uint8x8_t lo = vrev32_u8(vld1_u8(p));
  uint32_t hi = 0u;
  std::memcpy(&hi, p + 8, 4);
  hi = __builtin_bswap32(hi);
  const uint32x2_t hi2 = vset_lane_u32(hi, vdup_n_u32(0u), 0);
  return vreinterpretq_f32_u32(vcombine_u32(vreinterpret_u32_u8(lo), hi2));
}

inline float32x4_t FlushSubnormalF32x4(float32x4_t v) {
  const uint32x4_t u = vreinterpretq_u32_f32(v);
  const uint32x4_t exp_mask = vdupq_n_u32(0x7F800000u);
  const uint32x4_t sign_mask = vdupq_n_u32(0x80000000u);
  const uint32x4_t is_sub = vceqzq_u32(vandq_u32(u, exp_mask));
  return vreinterpretq_f32_u32(vbslq_u32(is_sub, vandq_u32(u, sign_mask), u));
}
#endif

// Bit-exact match to rex::ppc::simde_mm_vmsum3fp128(v, v) lane 0.
// Accumulates (x*x + z*z) + y*y in double precision, narrows to float,
// flushes subnormals to signed zero, and maps finite->inf overflow to qNaN.
inline float Vmsum3Sq(float x, float y, float z) {
  const double dx = double(x) * double(x);
  const double dy = double(y) * double(y);
  const double dz = double(z) * double(z);
  const double acc = (dx + dz) + dy;
  float r = float(acc);
  uint32_t u;
  std::memcpy(&u, &r, 4);
  if ((u & 0x7F800000u) == 0u) {
    u &= 0x80000000u;
    std::memcpy(&r, &u, 4);
  } else if ((u & 0x7FFFFFFFu) == 0x7F800000u && std::isfinite(acc)) {
    return std::numeric_limits<float>::quiet_NaN();
  }
  return r;
}

// ---------------------------------------------------------------------------
// 4C. Quantized 12-byte nav/crowd node unpacker
//     Base: sub_82DF77A0  |  TU4: sub_82EB99E0
// ---------------------------------------------------------------------------
inline void DesempaquetarNodoNav(PPCContext& ctx, uint8_t* base) {
  const uint32_t bounds = L32(base, ctx.r3.u32 + 124u);
  if (bounds == 0u) [[unlikely]] {
    return;
  }
  const uint32_t r4 = ctx.r4.u32;
  const uint32_t r5 = ctx.r5.u32;

  const uint32_t min_ea = bounds & ~0xFu;
  const uint32_t max_ea = (bounds + 16u) & ~0xFu;

  // Matches vsubfp128 + vmaddfp with VMX FTZ mode enabled.
  const float min_x = FlushSubnormalF(Lf32(base, min_ea + 0u));
  const float min_y = FlushSubnormalF(Lf32(base, min_ea + 4u));
  const float min_z = FlushSubnormalF(Lf32(base, min_ea + 8u));
  const float max_x = FlushSubnormalF(Lf32(base, max_ea + 0u));
  const float max_y = FlushSubnormalF(Lf32(base, max_ea + 4u));
  const float max_z = FlushSubnormalF(Lf32(base, max_ea + 8u));

  const float span_x = FlushSubnormalF(max_x - min_x);
  const float span_y = FlushSubnormalF(max_y - min_y);
  const float span_z = FlushSubnormalF(max_z - min_z);

  const float kInv65535 = F32Bits(0x37800080u);  // 1.0f / 65535.0f (0x820B20C8)
  const float kInv255 = F32Bits(0x3B808081u);    // 1.0f / 255.0f   (0x82000D2C)
  const float kTwoPi = F32Bits(0x40C90FDBu);     // 2*pi            (0x82000D1C)

  const float tx = float(int32_t(L16(base, r4 + 0u))) * kInv65535;
  const float ty = float(int32_t(L16(base, r4 + 2u))) * kInv65535;
  const float tz = float(int32_t(L16(base, r4 + 4u))) * kInv65535;

  const float ox = FlushSubnormalF(std::fmaf(span_x, tx, min_x));
  const float oy = FlushSubnormalF(std::fmaf(span_y, ty, min_y));
  const float oz = FlushSubnormalF(std::fmaf(span_z, tz, min_z));

  Ef32(base, r5 + 0u, ox);
  Ef32(base, r5 + 4u, oy);
  Ef32(base, r5 + 8u, oz);

  const float a6 = float(L8(base, r4 + 6u)) * kInv255;
  Ef32(base, r5 + 12u, a6 * kTwoPi);
  Ef32(base, r5 + 16u, float(L8(base, r4 + 9u)) * kInv255);
  Ef32(base, r5 + 20u, float(L8(base, r4 + 10u)) * kInv255);
  Ef32(base, r5 + 24u, float(L8(base, r4 + 11u)) * kInv255);
  E8(base, r5 + 28u, L8(base, r4 + 7u));
}

// ---------------------------------------------------------------------------
// 4E-1. Sphere screen-size cull leaf
//       Base: sub_8243FD70  |  TU4: sub_8246FE78
// ---------------------------------------------------------------------------
inline uint64_t PruebaEsferaTamanoCore(const uint8_t* base, uint32_t r3, float cx, float cy, float cz,
                                       double radius_sq_f64) {
  const float threshold = Lf32(base, r3 + 20u);
  if (threshold < 0.0f) [[unlikely]] {
    return 1u;
  }
  const uint32_t r3a = r3 & ~0xFu;
  const float dx = FlushSubnormalF(FlushSubnormalF(cx) - FlushSubnormalF(Lf32(base, r3a + 0u)));
  const float dy = FlushSubnormalF(FlushSubnormalF(cy) - FlushSubnormalF(Lf32(base, r3a + 4u)));
  const float dz = FlushSubnormalF(FlushSubnormalF(cz) - FlushSubnormalF(Lf32(base, r3a + 8u)));
  const float dist_sq = Vmsum3Sq(dx, dy, dz);

  const double scale = double(Lf32(base, r3 + 16u));
  const double rad_scale = double(Lf32(base, r3 + 24u));
  double lhs = double(float(scale * double(dist_sq)));
  const double rhs = double(float(rad_scale * radius_sq_f64));
  // Dynamic draw-pressure micro-prop cull: strictly active only when prior frame exceeded draw budget
  // (presion > 1.0f), object is > 50 m from camera (dist_sq > 2500), and bounding radius < 3 m (radius_sq < 9).
  // Never affects menus, cutscenes, showrooms, player/nearby AI cars, roads, buildings, bridges, or landmarks.
  const float presion = g_presion_escala.load(std::memory_order_relaxed);
  if (presion > 1.0f && dist_sq > 2500.0f && radius_sq_f64 < 9.0) [[unlikely]] {
    lhs *= double(presion);
  }
  return (lhs > rhs) ? 0u : 1u;
}

inline void PruebaEsferaTamano(PPCContext& ctx, uint8_t* base) {
  const uint32_t r3 = ctx.r3.u32;
  const float threshold = Lf32(base, r3 + 20u);
  if (threshold < 0.0f) [[unlikely]] {
    ctx.r3.u64 = 1u;
    return;
  }
  const uint32_t r4a = ctx.r4.u32 & ~0xFu;
  const float cx = Lf32(base, r4a + 0u);
  const float cy = Lf32(base, r4a + 4u);
  const float cz = Lf32(base, r4a + 8u);
  ctx.r3.u64 = PruebaEsferaTamanoCore(base, r3, cx, cy, cz, ctx.f1.f64);
}

// ---------------------------------------------------------------------------
// 4E-2. AABB -> bounding sphere fused screen-size cull leaf
//       Base: sub_8243F9A0  |  TU4: sub_8246FAA8
// ---------------------------------------------------------------------------
inline void PruebaAabbTamano(PPCContext& ctx, uint8_t* base) {
  const uint32_t r3 = ctx.r3.u32;
  const float threshold = Lf32(base, r3 + 20u);
  if (threshold < 0.0f) [[unlikely]] {
    ctx.r3.u64 = 1u;
    return;
  }
  const uint32_t r4a = ctx.r4.u32 & ~0xFu;
  const uint32_t r5a = ctx.r5.u32 & ~0xFu;
  const float min_x = Lf32(base, r4a + 0u);
  const float min_y = Lf32(base, r4a + 4u);
  const float min_z = Lf32(base, r4a + 8u);
  const float hx = (Lf32(base, r5a + 0u) - min_x) * 0.5f;
  const float hy = (Lf32(base, r5a + 4u) - min_y) * 0.5f;
  const float hz = (Lf32(base, r5a + 8u) - min_z) * 0.5f;
  const float cx = min_x + hx;
  const float cy = min_y + hy;
  const float cz = min_z + hz;
  const float rad_sq = Vmsum3Sq(hx, hy, hz);
  ctx.r3.u64 = PruebaEsferaTamanoCore(base, r3, cx, cy, cz, double(rad_sq));
}

// ---------------------------------------------------------------------------
// 4E-3. Scene object visibility evaluator fast-exit predicate
//       Base: sub_824400B0  |  TU4: sub_824701B8
// ---------------------------------------------------------------------------
inline bool ObjetoEscenaDescartado(const uint8_t* base, uint32_t mgr, uint32_t obj, uint32_t list_ctx) {
  if (L8(base, mgr + 24u) == 0u && ((L32(base, obj + 4u) >> 15) & 1u) != 0u) {
    return true;
  }
  const uint32_t sub0 = L32(base, obj + 0u);
  if ((L32(base, sub0 + 8u) & 1u) != 0u) {
    return true;
  }
  const uint32_t flags = L32(base, obj + 12u);
  if ((flags & 0xB0000000u) != 0xB0000000u) {
    return true;
  }
  if (int32_t(L32(base, list_ctx + 156u)) <= 0) {
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// 4E-4. Filter cursor increment (replaces per-object divw(..., 12))
//       Base: sub_82440FC8  |  TU4: sub_824710D0
// ---------------------------------------------------------------------------
inline void AvanzarIndiceFiltroCore(uint8_t* base, uint32_t f) {
  const uint16_t next_id = uint16_t(L16(base, f + 16u) + 1u);
  E16(base, f + 16u, next_id);
  uint32_t idx = L32(base, f + 20u);
  const uint32_t begin = L32(base, f + 0u);
  const uint32_t end = L32(base, f + 4u);
  const int32_t diff = int32_t(end - begin);
  const uint32_t count = (diff >= 0) ? (uint32_t(diff) / 12u) : uint32_t(rex::ppc::divw(diff, 12));
  E8(base, f + 24u, 0u);
  if (idx >= count) [[likely]] {
    return;
  }
  while (idx < count) {
    if (L16(base, begin + idx * 12u) != next_id) [[likely]] {
      return;
    }
    ++idx;
    E32(base, f + 20u, idx);
    E8(base, f + 24u, 1u);
  }
}

inline void AvanzarIndiceFiltro(PPCContext& ctx, uint8_t* base) {
  AvanzarIndiceFiltroCore(base, ctx.r3.u32);
}

// ---------------------------------------------------------------------------
// Track 3 helpers: OBB point clamp (sub_8243FF70/82470078) + LOD tier check
// (sub_82440C10/82470D18) + FP16 D3D pack/unpack + vrsqrte normalize
// ---------------------------------------------------------------------------
inline float UnpackF16D3D(uint16_t h) {
  const uint32_t exp = uint32_t(h) & 0x7C00u;
  uint32_t u;
  if (exp == 0u) {
    u = (uint32_t(h) & 0x8000u) << 16;
  } else {
    u = ((uint32_t(h) & 0x8000u) << 16) | ((exp + 0x1C000u) << 13) | ((uint32_t(h) & 0x03FFu) << 13);
  }
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline uint16_t PackF16D3D(float f) {
  uint32_t w;
  std::memcpy(&w, &f, 4);
  const uint32_t abs_u = w & 0x7FFFFFFFu;
  float abs_f;
  std::memcpy(&abs_f, &abs_u, 4);
  const uint8_t exp = (abs_f != abs_f || abs_f > 65504.0f) ? 0xFFu : uint8_t((w & 0x7F800000u) >> 23);
  const uint16_t mant = (exp != 0xFFu) ? uint16_t((w & 0x7FE000u) >> 13) : 0u;
  uint16_t out;
  if (exp == 0xFFu) {
    out = 0x7FFFu;
  } else if (exp > 0x70u) {
    out = uint16_t(((uint32_t(exp) - 0x70u) << 10) + mant);
  } else if (0x71u - exp > 31u) {
    out = 0u;
  } else {
    out = uint16_t((0x400u + mant) >> (0x71u - exp));
  }
  out |= uint16_t((w & 0x80000000u) >> 16);
  return out;
}

inline float VrsqrteScalar(float x) {
  const simde__m128 vx = simde_mm_set1_ps(x);
  const simde__m128 est = simde_mm_blendv_ps(
      simde_mm_rsqrt_ps(vx), simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7FC00000)),
      simde_mm_cmplt_ps(vx, simde_mm_setzero_ps()));
  return simde_mm_cvtss_f32(est);
}

inline void VrsqrteNorm3(float x, float y, float z, float w, float out[4]) {
  const float len_sq = Vmsum3Sq(x, y, z);
  if (len_sq == 0.0f) {
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    return;
  }
  const float r0 = VrsqrteScalar(len_sq);
  const float half = 0.5f;
  const float h_lsq = FlushSubnormalF(len_sq * half);
  const float r0_sq = FlushSubnormalF(r0 * r0);
  // vnmsubfp(h_lsq, r0_sq, half) = -(h_lsq * r0_sq - half)
  const float err = FlushSubnormalF(-std::fmaf(h_lsq, r0_sq, -half));
  const float r1 = FlushSubnormalF(std::fmaf(r0, err, r0));
  out[0] = FlushSubnormalF(x * r1);
  out[1] = FlushSubnormalF(y * r1);
  out[2] = FlushSubnormalF(z * r1);
  out[3] = FlushSubnormalF(w * r1);
}

// Pure C++ bit-exact OBB clamp (Base sub_8243FF70 + sub_8243FEE0 / TU4 sub_82470078).
// Returns 1 if clamped (and writes world-space clamped point to out_pt[3]), 0 if already inside.
inline uint32_t AcotarPuntoObbCore(const uint8_t* base, uint32_t obb, float in_x, float in_y, float in_z,
                                   float out_pt[3]) {
#if defined(__aarch64__)
  const uint8_t* p = Hp(base, obb);
  const float32x4_t v0 = LoadF32x4Be(p + 0u);   // (m00, m01, m02, m10)
  const float32x4_t v1 = LoadF32x4Be(p + 16u);  // (m11, m12, m20, m21)
  const float32x4_t v2 = LoadF32x4Be(p + 32u);  // (m22, tx,  ty,  tz )
  const float32x4_t v3 = LoadF32x3Be(p + 48u);  // (ex,  ey,  ez,  0  ) — exact 12B read, never past obb + 60
  const float m00 = vgetq_lane_f32(v0, 0), m01 = vgetq_lane_f32(v0, 1), m02 = vgetq_lane_f32(v0, 2);
  const float m10 = vgetq_lane_f32(v0, 3), m11 = vgetq_lane_f32(v1, 0), m12 = vgetq_lane_f32(v1, 1);
  const float m20 = vgetq_lane_f32(v1, 2), m21 = vgetq_lane_f32(v1, 3), m22 = vgetq_lane_f32(v2, 0);
  const float tx = vgetq_lane_f32(v2, 1), ty = vgetq_lane_f32(v2, 2), tz = vgetq_lane_f32(v2, 3);
  const float ex = vgetq_lane_f32(v3, 0), ey = vgetq_lane_f32(v3, 1), ez = vgetq_lane_f32(v3, 2);
  const float dx = in_x - tx;
  const float dy = in_y - ty;
  const float dz = in_z - tz;
#else
  const float dx = in_x - Lf32(base, obb + 36u);
  const float dy = in_y - Lf32(base, obb + 40u);
  const float dz = in_z - Lf32(base, obb + 44u);
  const float m00 = Lf32(base, obb + 0u), m01 = Lf32(base, obb + 4u), m02 = Lf32(base, obb + 8u);
  const float m10 = Lf32(base, obb + 12u), m11 = Lf32(base, obb + 16u), m12 = Lf32(base, obb + 20u);
  const float m20 = Lf32(base, obb + 24u), m21 = Lf32(base, obb + 28u), m22 = Lf32(base, obb + 32u);
  const float ex = Lf32(base, obb + 48u);
  const float ey = Lf32(base, obb + 52u);
  const float ez = Lf32(base, obb + 56u);
#endif
  // Exact FMA evaluation order of sub_8243FEE0:
  float lx = std::fmaf(dx, m00, std::fmaf(dy, m01, m02 * dz));
  float ly = std::fmaf(dz, m12, std::fmaf(m10, dx, m11 * dy));
  float lz = std::fmaf(m22, dz, std::fmaf(m20, dx, m21 * dy));

  uint32_t clamped = 0u;
  if (lx < -ex) {
    lx = -ex;
    clamped = 1u;
  } else if (lx > ex) {
    lx = ex;
    clamped = 1u;
  }
  if (ly < -ey) {
    ly = -ey;
    clamped = 1u;
  } else if (ly > ey) {
    ly = ey;
    clamped = 1u;
  }
  if (lz < -ez) {
    lz = -ez;
    clamped = 1u;
  } else if (lz > ez) {
    lz = ez;
    clamped = 1u;
  }
  if (!clamped) {
    return 0u;
  }
  // Exact vmaddfp order of sub_8243FF70 lines 700-706 (trans + lz*row2 + ly*row1 + lx*row0).
#if defined(__aarch64__)
  const float32x4_t row1 = vextq_f32(v0, v1, 3);   // (m10, m11, m12, m20)
  const float32x4_t row2 = vextq_f32(v1, v2, 2);   // (m20, m21, m22, tx )
  const float32x4_t trans = vextq_f32(v2, v3, 1);  // (tx,  ty,  tz,  ex )
  const float32x4_t acc0 = FlushSubnormalF32x4(vfmaq_f32(trans, row2, vdupq_n_f32(lz)));
  const float32x4_t acc1 = FlushSubnormalF32x4(vfmaq_f32(acc0, row1, vdupq_n_f32(ly)));
  const float32x4_t acc2 = FlushSubnormalF32x4(vfmaq_f32(acc1, v0, vdupq_n_f32(lx)));
  out_pt[0] = vgetq_lane_f32(acc2, 0);
  out_pt[1] = vgetq_lane_f32(acc2, 1);
  out_pt[2] = vgetq_lane_f32(acc2, 2);
#else
  const float tx = Lf32(base, obb + 36u), ty = Lf32(base, obb + 40u), tz = Lf32(base, obb + 44u);
  out_pt[0] = FlushSubnormalF(
      std::fmaf(lx, m00, FlushSubnormalF(std::fmaf(ly, m10, FlushSubnormalF(std::fmaf(m20, lz, tx))))));
  out_pt[1] = FlushSubnormalF(
      std::fmaf(lx, m01, FlushSubnormalF(std::fmaf(ly, m11, FlushSubnormalF(std::fmaf(m21, lz, ty))))));
  out_pt[2] = FlushSubnormalF(
      std::fmaf(lx, m02, FlushSubnormalF(std::fmaf(ly, m12, FlushSubnormalF(std::fmaf(m22, lz, tz))))));
#endif
  return 1u;
}

// Pure C++ bit-exact LOD tier check (Base sub_82440C10 / TU4 sub_82470D18).
inline uint32_t EvaluarTierLodCore(uint32_t flags, float dist_sq, float lod_bias, float d0, float d1, float d2,
                                   uint8_t flag7, int32_t& out_tier) {
  if ((flags & 0x3800u) == 0u) {
    return 0u;
  }
  if ((flags >> 31) != 0u) {
    return 0u;
  }
  const float k100 = 100.0f;
  const float k20 = 20.0f;
  const float k00625 = 0.0625f;       // 0x3FB0000000000000
  const float k00125 = F32Bits(0x3C4CCCCDu);  // 0.0125f = 0x3F899999A0000000
  const float c_hi = (lod_bias - k100) >= 0.0f ? k100 : lod_bias;
  const float c_lo = (c_hi - k20) >= 0.0f ? c_hi : k20;
  const float span = -std::fmaf(d1, k00625, -d1);
  const float rate = span * k00125;
  const float adj_d1 = -std::fmaf(rate, c_lo - k20, -d1);

  if (!(dist_sq < d2)) {
    out_tier = 3;
    if (((flags >> 13) & 1u) != 0u && ((flags >> 14) & 1u) == 0u) {
      return 0u;
    }
    return 1u;
  }
  if (!(dist_sq < adj_d1)) {
    out_tier = 2;
    return (((flags >> 13) & 1u) != 0u) ? 0u : 1u;
  }
  if (dist_sq < d0 && flag7 == 0u) {
    out_tier = 0;
    return (((flags >> 11) & 1u) != 0u) ? 0u : 1u;
  }
  out_tier = 1;
  return (((flags >> 12) & 1u) != 0u) ? 0u : 1u;
}

// Helper: 3D distance squared from cam_pos to closest point on scene-object OBB (used twice in EvaluarObjetoEscena).
inline float DistanciaObbEscena(const uint8_t* base, uint32_t obj, float cam_x, float cam_y, float cam_z) {
  // Transform cam_pos by 4x3 matrix at obj+144..208 (4 aligned vec4s: m0, m1, m2, m3).
  const uint32_t m_ea = (obj + 144u) & ~0xFu;
  const uint32_t m1_ea = (obj + 160u) & ~0xFu;
  const uint32_t m2_ea = (obj + 176u) & ~0xFu;
  const uint32_t m3_ea = (obj + 192u) & ~0xFu;
#if defined(__aarch64__)
  const float32x4_t m0 = LoadF32x4Be(Hp(base, m_ea));
  const float32x4_t m1 = LoadF32x4Be(Hp(base, m1_ea));
  const float32x4_t m2 = LoadF32x4Be(Hp(base, m2_ea));
  const float32x4_t m3 = LoadF32x4Be(Hp(base, m3_ea));
  const float32x4_t p_acc0 = FlushSubnormalF32x4(vfmaq_f32(m3, m2, vdupq_n_f32(cam_z)));
  const float32x4_t p_acc1 = FlushSubnormalF32x4(vfmaq_f32(p_acc0, m1, vdupq_n_f32(cam_y)));
  const float32x4_t p_acc2 = FlushSubnormalF32x4(vfmaq_f32(p_acc1, m0, vdupq_n_f32(cam_x)));
  const float px = vgetq_lane_f32(p_acc2, 0);
  const float py = vgetq_lane_f32(p_acc2, 1);
  const float pz = vgetq_lane_f32(p_acc2, 2);
  float clamped[3];
  if (!AcotarPuntoObbCore(base, obj + 84u, px, py, pz, clamped)) {
    return 0.0f;
  }
  // Transform clamped point back to world space by 4x3 matrix at obj+208..256 (12 unaligned floats).
  const uint32_t w = obj + 208u;
  const float32x4_t r0 = LoadF32x4Be(Hp(base, w + 0u));
  const float32x4_t r1 = LoadF32x4Be(Hp(base, w + 12u));
  const float32x4_t r2 = LoadF32x4Be(Hp(base, w + 24u));
  const float32x4_t r3 = LoadF32x3Be(Hp(base, w + 36u));  // exact 12B read, never past w + 48 = obj + 256
  const float32x4_t w_acc0 = FlushSubnormalF32x4(vfmaq_f32(r3, r2, vdupq_n_f32(clamped[2])));
  const float32x4_t w_acc1 = FlushSubnormalF32x4(vfmaq_f32(w_acc0, r1, vdupq_n_f32(clamped[1])));
  const float32x4_t w_v = FlushSubnormalF32x4(vfmaq_f32(w_acc1, r0, vdupq_n_f32(clamped[0])));
  const float32x4_t cam_v = {cam_x, cam_y, cam_z, 0.0f};
  const float32x4_t d_v = FlushSubnormalF32x4(vsubq_f32(FlushSubnormalF32x4(cam_v), w_v));
  return Vmsum3Sq(vgetq_lane_f32(d_v, 0), vgetq_lane_f32(d_v, 1), vgetq_lane_f32(d_v, 2));
#else
  const float px = FlushSubnormalF(std::fmaf(
      cam_x, Lf32(base, m_ea + 0u),
      FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 0u),
                                FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 0u), cam_z, Lf32(base, m3_ea + 0u)))))));
  const float py = FlushSubnormalF(std::fmaf(
      cam_x, Lf32(base, m_ea + 4u),
      FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 4u),
                                FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 4u), cam_z, Lf32(base, m3_ea + 4u)))))));
  const float pz = FlushSubnormalF(std::fmaf(
      cam_x, Lf32(base, m_ea + 8u),
      FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 8u),
                                FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 8u), cam_z, Lf32(base, m3_ea + 8u)))))));
  float clamped[3];
  if (!AcotarPuntoObbCore(base, obj + 84u, px, py, pz, clamped)) {
    return 0.0f;
  }
  // Transform clamped point back to world space by 4x3 matrix at obj+208..256 (12 unaligned floats).
  const uint32_t w = obj + 208u;
  const float wx = FlushSubnormalF(std::fmaf(
      clamped[0], Lf32(base, w + 0u),
      FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 12u),
                                FlushSubnormalF(std::fmaf(Lf32(base, w + 24u), clamped[2], Lf32(base, w + 36u)))))));
  const float wy = FlushSubnormalF(std::fmaf(
      clamped[0], Lf32(base, w + 4u),
      FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 16u),
                                FlushSubnormalF(std::fmaf(Lf32(base, w + 28u), clamped[2], Lf32(base, w + 40u)))))));
  const float wz = FlushSubnormalF(std::fmaf(
      clamped[0], Lf32(base, w + 8u),
      FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 20u),
                                FlushSubnormalF(std::fmaf(Lf32(base, w + 32u), clamped[2], Lf32(base, w + 44u)))))));
  const float dx = FlushSubnormalF(FlushSubnormalF(cam_x) - wx);
  const float dy = FlushSubnormalF(FlushSubnormalF(cam_y) - wy);
  const float dz = FlushSubnormalF(FlushSubnormalF(cam_z) - wz);
  return Vmsum3Sq(dx, dy, dz);
#endif
}

// ---------------------------------------------------------------------------
// Track 3A. Pure-leaf animation track dequantizer (16-bit floats + 48-bit quats)
//           Base: sub_829DB690  |  TU4: sub_82A98600
// ---------------------------------------------------------------------------
inline void DescuantizarAnimCore(uint8_t* base, uint32_t track_ctx, uint32_t frame_idx, int32_t count,
                                 uint32_t out_floats, uint32_t out_quats, uint32_t lut256_addr,
                                 uint32_t qtable16_addr) {
  const uint32_t hdr = L32(base, track_ctx + 4u);
  const int32_t hdr_len = int32_t(L32(base, hdr + 8u)) >> 2;
  const uint32_t data_base = L32(base, hdr + 12u);
  uint32_t f_src = data_base + (frame_idx << 1);
  uint32_t q_src = data_base + ((uint32_t(hdr_len) + frame_idx * 3u) << 1);

  if (out_floats != 0u) {
    const double f11 = double(Lf32(base, hdr + 4u));
    const double r0 = double(float(1.0 / f11));
    const double r1 = (-std::fma(f11, r0, -1.0) + 1.0) * r0;
    const double r2 = (-std::fma(f11, r1, -1.0) + 1.0) * r1;
    const float inv_scale = float(r2 >= 0.0 ? r2 : std::numeric_limits<double>::infinity());

    uint32_t dst = out_floats;
    int32_t i = 0;
    const int32_t n4 = count - 3;
    for (; i < n4; i += 4) {
      const uint16_t u0 = L16(base, f_src + 0u);
      const uint16_t u1 = L16(base, f_src + 2u);
      const uint16_t u2 = L16(base, f_src + 4u);
      const uint16_t u3 = L16(base, f_src + 6u);
      f_src += 8u;
      const float v0 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(u0) >> 6) & 0x3FFFFFCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(u0) << 2) & 0x3FCu))) *
                       inv_scale;
      const float v1 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(u1) >> 6) & 0x3FFFFFCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(u1) << 2) & 0x3FCu))) *
                       inv_scale;
      const float v2 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(u2) >> 6) & 0x3FFFFFCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(u2) << 2) & 0x3FCu))) *
                       inv_scale;
      const float v3 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(u3) >> 6) & 0x3FFFFFCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(u3) << 2) & 0x3FCu))) *
                       inv_scale;
      Ef32(base, dst + 0u, v0);
      Ef32(base, dst + 4u, v1);
      Ef32(base, dst + 8u, v2);
      Ef32(base, dst + 12u, v3);
      dst += 16u;
    }
    for (; i < count; ++i) {
      const uint16_t u = L16(base, f_src);
      f_src += 2u;
      const float v = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(u) >> 6) & 0x3FFFFFCu)), 256.0f,
                                Lf32(base, lut256_addr + ((uint32_t(u) << 2) & 0x3FCu))) *
                      inv_scale;
      Ef32(base, dst, v);
      dst += 4u;
    }
  }

  if (out_quats != 0u && count > 0) {
    const uint16_t qflags = L16(base, hdr + 2u);
    const float kInv32767 = F32Bits(0x38000100u);  // 0x3F00002000000000 as f64
    float scale[4];
    float offset[4];
    for (uint32_t k = 0; k < 4u; ++k) {
      const uint32_t off = ((uint32_t(qflags) >> (k * 4u)) & 0xFu) * 8u;
      scale[k] = Lf32(base, qtable16_addr + off) * kInv32767;
      offset[k] = Lf32(base, qtable16_addr + off + 4u);
    }

    uint32_t q_dst = out_quats;
    for (int32_t i = 0; i < count; ++i) {
      const uint16_t w0 = L16(base, q_src + 0u);
      const uint16_t w1 = L16(base, q_src + 2u);
      const uint16_t w2 = L16(base, q_src + 4u);
      q_src += 6u;

      const uint32_t largest = ((uint32_t(w1) >> 14) & 2u) | ((uint32_t(w2) >> 15) & 1u);
      const uint32_t i1 = (largest + 1u) & 3u;
      const uint32_t i2 = (largest + 2u) & 3u;
      const uint32_t i3 = (largest + 3u) & 3u;

      const float r0 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(w0) >> 6) & 0x1FCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(w0) << 2) & 0x3FCu)));
      const float r1 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(w1) >> 6) & 0x1FCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(w1) << 2) & 0x3FCu)));
      const float r2 = std::fmaf(Lf32(base, lut256_addr + ((uint32_t(w2) >> 6) & 0x1FCu)), 256.0f,
                                 Lf32(base, lut256_addr + ((uint32_t(w2) << 2) & 0x3FCu)));

      const float q1 = std::fmaf(r0, scale[i1], offset[i1]);
      const float q2 = std::fmaf(r1, scale[i2], offset[i2]);
      const float q3 = std::fmaf(r2, scale[i3], offset[i3]);

      Ef32(base, q_dst + i1 * 4u, q1);
      Ef32(base, q_dst + i2 * 4u, q2);
      Ef32(base, q_dst + i3 * 4u, q3);

      const float sum_sq = std::fmaf(q3, q3, std::fmaf(q2, q2, q1 * q1));
      const double rem = double(float(1.0 - double(sum_sq)));
      double y = (rem < 0.0) ? std::numeric_limits<double>::quiet_NaN() : (1.0 / std::sqrt(rem));
      y = (-std::fma(rem * y, y, -3.0) * y) * 0.5;
      y = (-std::fma(rem * y, y, -3.0) * y) * 0.5;
      y = (-std::fma(rem * y, y, -3.0) * y) * 0.5;
      float ql = float(double(float(y)) * rem);
      if ((w0 & 0x8000u) != 0u) {
        ql = -ql;
      }
      Ef32(base, q_dst + largest * 4u, ql);
      q_dst += 16u;
    }
  }
}

inline void DescuantizarAnim(PPCContext& ctx, uint8_t* base) {
#if FH1_CULL_TU4
  constexpr uint32_t kLut256 = 0x83378220u;
  constexpr uint32_t kQTable16 = 0x820D5960u;
#else
  constexpr uint32_t kLut256 = 0x8328C900u;
  constexpr uint32_t kQTable16 = 0x820C3F30u;
#endif
  DescuantizarAnimCore(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.s32, ctx.r6.u32, ctx.r7.u32, kLut256, kQTable16);
}

#ifndef FH1_CULL_NATIVO_HOST_TEST

inline void LlamarIndirectaCull(PPCContext& ctx, uint8_t* base, uint32_t destino) {
#if FH1_CULL_TU4
  constexpr uint64_t kImagenBase = 0x82000000ull;
  constexpr uint64_t kImagenTam = 0x1730000ull;
  constexpr uint64_t kCodigoBase = 0x82410000ull;
  constexpr uint64_t kCodigoTam = 0xEAA19Cull;
#else
  constexpr uint64_t kImagenBase = 0x82000000ull;
  constexpr uint64_t kImagenTam = 0x1620000ull;
  constexpr uint64_t kCodigoBase = 0x823E0000ull;
  constexpr uint64_t kCodigoTam = 0xE0F59Cull;
#endif
  constexpr uint64_t kReservaThunks = 0x10000ull;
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
// Track 3B. Full native scene object visibility evaluator
//           Base: sub_824400B0  |  TU4: sub_824701B8
// ---------------------------------------------------------------------------
inline void EvaluarObjetoEscenaCore(PPCContext& ctx, uint8_t* base, uint32_t r26, uint32_t r31, uint32_t r23) {
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 192u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  // Scratch slots on frame_r1 (offsets >= 112 leave 0..111 for linkage + 84(r1) arg):
  //   +104: u32 out_lod (passed via 84(r1) to sub_8243FDD0)
  //   +112: vec4 aabb_max (16B)
  //   +128: vec4 aabb_min (16B)
  //   +144: u32 obj_id_tmp (passed to sub_82441488)
  const uint32_t kSlotLod = frame_r1 + 104u;
  const uint32_t kSlotMax = frame_r1 + 112u;
  const uint32_t kSlotMin = frame_r1 + 128u;
  const uint32_t kSlotObjId = frame_r1 + 144u;

  auto EmitirSub = [&](uint32_t bucket_idx, uint32_t pass_idx, uint32_t lod_val) {
    E32(base, kSlotObjId, L32(base, r31 + 8u));
    ctx.r3.u64 = L32(base, r26 + 13844u);
    ctx.r4.u64 = bucket_idx;
    ctx.r5.u64 = pass_idx;
    ctx.r6.u64 = kSlotObjId;
    ctx.r7.u64 = L32(base, r31 + 0u);
    ctx.r8.u64 = lod_val;
#if FH1_CULL_TU4
    ctx.lr = 0x82470C70u;
    sub_82471590(ctx, base);
#else
    ctx.lr = 0x82440BC8u;
    __imp__sub_82441488(ctx, base);
#endif
  };

  uint32_t r22 = 0u;
  for (int32_t r14 = 0; r14 < int32_t(L32(base, r23 + 156u)); ++r14) {
    const uint32_t views_arr = L32(base, r23 + 148u);
    const int32_t r30 = int32_t(L32(base, views_arr + uint32_t(r14) * 4u));
    const uint32_t r8 = L32(base, r31 + 4u);
    const uint32_t bit24 = (r8 >> 24) & 1u;
    if (r30 > 5) {
      if (bit24 != 0u) continue;
    } else {
      if (bit24 == 0u) continue;
    }
    if (((r8 >> 23) & 1u) != 0u && r30 != 24) {
      continue;
    }

    if (r30 == 24) {
      E32(base, kSlotLod, 0u);
      const uint32_t f_word = r8;
      const bool b_hi = (f_word & 0x08000004u) == 0x08000004u;
      const bool b_lo = (f_word & 0x04000004u) == 0x04000004u;
      const bool r24 = b_lo && !b_hi;

      if ((f_word & 0x3800u) != 0u && (b_hi || r24)) {
        const uint32_t cam_ptr = (L32(base, r23 + 152u) + 144u) & ~0xFu;
        float dist_sq = 0.0f;
        if ((L32(base, r31 + 12u) & 0x08000000u) != 0u) {
          dist_sq = DistanciaObbEscena(base, r31, Lf32(base, cam_ptr + 0u), Lf32(base, cam_ptr + 4u),
                                       Lf32(base, cam_ptr + 8u));
        }
        const float lim = (Lf32(base, r26 + 12176u) + 1.0f) * Lf32(base, r26 + 12160u);
        if (dist_sq > (lim * lim)) {
          continue;
        }
        int32_t tier_tmp = -1;
        if (EvaluarTierLodCore(f_word, dist_sq, Lf32(base, r23 + 164u), Lf32(base, r31 + 56u),
                               Lf32(base, r31 + 60u), Lf32(base, r31 + 64u), L8(base, r23 + 173u), tier_tmp) != 0u) {
          continue;
        }
      }

      // Build Z-negated/swapped AABB into kSlotMin (min) and kSlotMax (max) for frustum/shadow callees.
      const float min_x = Lf32(base, r31 + 32u), min_y = Lf32(base, r31 + 36u), min_z = Lf32(base, r31 + 40u);
      const float max_x = Lf32(base, r31 + 44u), max_y = Lf32(base, r31 + 48u), max_z = Lf32(base, r31 + 52u);
      Ef32(base, kSlotMin + 0u, min_x);
      Ef32(base, kSlotMin + 4u, min_y);
      Ef32(base, kSlotMin + 8u, -max_z);
      Ef32(base, kSlotMin + 12u, 0.0f);
      Ef32(base, kSlotMax + 0u, max_x);
      Ef32(base, kSlotMax + 4u, max_y);
      Ef32(base, kSlotMax + 8u, -min_z);
      Ef32(base, kSlotMax + 12u, 0.0f);

      const uint32_t cull_slot = r26 + ((L32(base, r26 + 36u) + 253u) << 5);
      const float sph_cx = Lf32(base, r31 + 20u);
      const float sph_cy = Lf32(base, r31 + 24u);
      const float sph_cz = Lf32(base, r31 + 28u);
      const double sph_r2 = double(Lf32(base, r31 + 16u));

      if (b_hi) {
        if (PruebaEsferaTamanoCore(base, cull_slot, sph_cx, sph_cy, sph_cz, sph_r2) != 0u) {
          ctx.r3.u64 = r26 + 10240u;
          ctx.r4.u64 = L32(base, r26 + 12224u);
          ctx.r5.u64 = kSlotMin;
          ctx.r6.u64 = kSlotMax;
#if FH1_CULL_TU4
          ctx.lr = 0x8247050Cu;
          sub_824714B0(ctx, base);
#else
          ctx.lr = 0x82440414u;
          __imp__sub_824413A8(ctx, base);
#endif
          const uint32_t mask = ctx.r3.u32;
          if (mask != 0u) {
            uint32_t n_cas = L32(base, r26 + 12224u);
            bool bounds_updated = false;
            uint32_t r28_b = L32(base, r26 + 13844u) + 2560u;
            uint32_t r29_c = r26 + 10288u;
            for (uint32_t c = 0u; c < n_cas; ++c) {
              if ((c < 32u) && ((mask & (1u << c)) != 0u)) {
                EmitirSub(c + 24u, 0u, 0u);
                if (L8(base, r29_c + 436u) == 0u && !bounds_updated) {
                  ctx.r3.u64 = kSlotMin;
                  ctx.r4.u64 = kSlotMax;
                  ctx.r5.u64 = r29_c;
                  ctx.r6.u64 = r28_b;
                  ctx.r7.u64 = r28_b + 4u;
#if FH1_CULL_TU4
                  ctx.lr = 0x82470590u;
                  sub_82E9F610(ctx, base);
#else
                  ctx.lr = 0x82440498u;
                  __imp__sub_82DDD040(ctx, base);
#endif
                  bounds_updated = true;
                }
              }
              n_cas = L32(base, r26 + 12224u);
              r28_b += 8u;
              r29_c += 496u;
            }
            r22 = 1u;
          }
        }
      }

      if (r24) {
        if (PruebaEsferaTamanoCore(base, cull_slot, sph_cx, sph_cy, sph_cz, sph_r2) != 0u) {
          uint32_t n_lights = L32(base, r26 + 13840u);
          uint32_t r28_b = L32(base, r26 + 13844u) + 2592u;
          uint32_t r29_l = r26 + 12636u;
          for (uint32_t l = 0u; l < n_lights; ++l) {
            ctx.r3.u64 = kSlotMin;
            ctx.r4.u64 = kSlotMax;
            ctx.r5.u64 = r29_l - 204u;
            ctx.r6.u64 = 6u;
            ctx.r7.u64 = l;
            ctx.r8.u64 = 1u;
#if FH1_CULL_TU4
            ctx.lr = 0x82470634u;
            sub_824713D8(ctx, base);
#else
            ctx.lr = 0x8244053Cu;
            __imp__sub_824412D0(ctx, base);
#endif
            if ((ctx.r3.u32 & 0xFFu) != 0u) {
              EmitirSub(l + 28u, 0u, 0u);
              if (L8(base, r29_l) == 0u) {
                ctx.r3.u64 = kSlotMin;
                ctx.r4.u64 = kSlotMax;
                ctx.r5.u64 = r29_l - 396u;
                ctx.r6.u64 = r28_b;
                ctx.r7.u64 = r28_b + 4u;
#if FH1_CULL_TU4
                ctx.lr = 0x82470684u;
                sub_82E9F610(ctx, base);
#else
                ctx.lr = 0x8244058Cu;
                __imp__sub_82DDD040(ctx, base);
#endif
              }
              const uint32_t n_l2 = L32(base, r26 + 13840u);
              if (l < n_l2 - 1u) {
                ctx.r3.u64 = kSlotMin;
                ctx.r4.u64 = kSlotMax;
                ctx.r5.u64 = r29_l - 268u;
                ctx.f1.f64 = double(Lf32(base, r29_l - 4u));
#if FH1_CULL_TU4
                ctx.lr = 0x824706A8u;
                sub_82478728(ctx, base);
#else
                ctx.lr = 0x824405B0u;
                __imp__sub_82449068(ctx, base);
#endif
                if ((ctx.r3.u32 & 0xFFu) != 0u) {
                  break;
                }
              }
              r22 = 1u;
            }
            n_lights = L32(base, r26 + 13840u);
            r29_l += 400u;
            r28_b += 8u;
          }
        }
      }
      continue;
    }

    // r30 != 24
    if (r30 >= 15) {
      if (((r8 >> 5) & 1u) == 0u) continue;
      E32(base, frame_r1 + 84u, kSlotLod);
      ctx.r3.u64 = r26;
      ctx.r4.u64 = r31;
      ctx.r5.u64 = L32(base, r23 + 0u) + uint32_t(r30) * 192u;
      ctx.r6.u64 = L32(base, r23 + 4u) + (uint32_t(r30) << 5);
      ctx.r7.u64 = uint32_t(r30);
      ctx.r8.u64 = 0u;
      ctx.r9.u64 = 0u;
      ctx.r10.u64 = L8(base, r23 + 172u);
#if FH1_CULL_TU4
      ctx.lr = 0x8247071Cu;
      sub_8246FED8(ctx, base);
#else
      ctx.lr = 0x82440624u;
      __imp__sub_8243FDD0(ctx, base);
#endif
      if ((ctx.r3.u32 & 0xFFu) == 0u) continue;
      EmitirSub(uint32_t(r30), 0u, L32(base, kSlotLod));
      r22 = 1u;
      continue;
    }

    // r30 < 15
    bool keep = true;
    bool is_678 = false;
    if (r30 == 6 || r30 == 7 || r30 == 8) {
      is_678 = true;
      if (((r8 >> 3) & 1u) == 0u) {
        if ((L32(base, r31 + 12u) & 0x02000000u) == 0u || ((r8 >> 4) & 1u) != 0u) {
          keep = false;
        }
      }
    }

    bool is_0_5 = false;
    if (r30 >= 0 && r30 <= 5) {
      is_0_5 = true;
      const float max_d2 = Lf32(base, r23 + 168u);
      if (!(max_d2 > 0.0f)) {
        keep = false;
      } else if (((r8 >> 6) & 1u) == 0u) {
        const uint32_t view_m = L32(base, r23 + 0u) + uint32_t(r30) * 192u;
        const float cx = Lf32(base, view_m + 160u);
        const float cy = Lf32(base, view_m + 164u);
        const float cz = -Lf32(base, view_m + 168u);
        const float min_x = Lf32(base, r31 + 32u), min_y = Lf32(base, r31 + 36u), min_z = Lf32(base, r31 + 40u);
        const float max_x = Lf32(base, r31 + 44u), max_y = Lf32(base, r31 + 48u), max_z = Lf32(base, r31 + 52u);
        // Exact vminfp/vmaxfp clamp of camera pos to AABB:
        const simde__m128 vc = simde_mm_set_ps(cx, cy, cz, 0.0f);
        const simde__m128 vmax_v = simde_mm_set_ps(max_x, max_y, max_z, 0.0f);
        const simde__m128 vmin_v = simde_mm_set_ps(min_x, min_y, min_z, 0.0f);
        const simde__m128 vcl = rex::ppc::simde_mm_vmaxfp(vmin_v, rex::ppc::simde_mm_vminfp(vmax_v, vc));
        alignas(16) float cl[4];
        simde_mm_store_ps(cl, vcl);
        const float dx = cx - cl[3], dy = cy - cl[2], dz = cz - cl[1];
        if (Vmsum3Sq(dx, dy, dz) > max_d2) {
          keep = false;
        }
      }
    }

    int32_t tier = -1;
    if ((r8 & 0x3800u) != 0u && keep) {
      const uint32_t cam_ptr = (L32(base, r23 + 152u) + (uint32_t(r30) << 4)) & ~0xFu;
      float dist_sq = 0.0f;
      if ((L32(base, r31 + 12u) & 0x08000000u) != 0u) {
        dist_sq = DistanciaObbEscena(base, r31, Lf32(base, cam_ptr + 0u), Lf32(base, cam_ptr + 4u),
                                     Lf32(base, cam_ptr + 8u));
      }
      if (is_0_5 || is_678) {
        const float d1 = Lf32(base, r31 + 60u);
        if (dist_sq < d1) dist_sq = d1;
      }
      bool skip_lod = false;
      if (r30 == 11) {
#if FH1_CULL_TU4
        ctx.lr = 0x82470998u;
        sub_82436E00(ctx, base);
#else
        ctx.lr = 0x824408A0u;
        __imp__sub_82406E50(ctx, base);
#endif
        const uint32_t obj11 = ctx.r3.u32;
        const uint32_t fn32 = L32(base, L32(base, obj11) + 32u);
        ctx.lr = 0x824408B0u;
        LlamarIndirectaCull(ctx, base, fn32);
        const uint32_t env = ctx.r3.u32;
        if (L8(base, env + 4001u) != 0u && Lf32(base, env + 3960u) < F32Bits(0x3F7D70A4u)) {
          const float lim = (Lf32(base, r26 + 12176u) + 1.0f) * Lf32(base, r26 + 12160u);
          if (dist_sq > (lim * lim)) {
            skip_lod = true;
          }
        }
      }
      if (skip_lod) {
        keep = false;
      } else {
        const uint32_t f_cur = (r30 == 11) ? L32(base, r31 + 4u) : r8;
        const uint32_t lod_bits = f_cur & 0x3800u;
        const uint32_t rej = EvaluarTierLodCore(f_cur, dist_sq, Lf32(base, r23 + 164u), Lf32(base, r31 + 56u),
                                                Lf32(base, r31 + 60u), Lf32(base, r31 + 64u), L8(base, r23 + 173u),
                                                tier);
        keep = (rej == 0u);
        if (!keep && lod_bits != 0x3800u && tier < 2 && tier != -1) {
          const uint32_t next_bit = ((~lod_bits + 1u) >> 1) & (lod_bits >> 1);
          if (next_bit == (1u << (uint32_t(tier) + 11u))) {
            const uint32_t sub0 = L32(base, r31 + 0u);
            const uint32_t sub16 = L32(base, sub0 + 16u);
            if (sub16 != 0u) {
              const uint32_t idx0 = L32(base, sub16 + 132u);
              const uint32_t arr52 = L32(base, L32(base, r26 + 0u) + 52u);
              const uint32_t idx1 = uint32_t(int32_t(idx0) + int16_t(L16(base, arr52 + idx0 * 28u + 16u)));
              if (idx1 != idx0) {
                const uint32_t slot14 = L16(base, arr52 + idx1 * 28u + 14u);
                const uint32_t target = L32(base, L32(base, L32(base, r26 + 4u)) + (slot14 << 2));
                const uint8_t bmask = uint8_t(1u << (idx1 & 7u));
                const bool bit_set = (L8(base, L32(base, r26 + 8u) + uint32_t(int32_t(idx1) >> 3)) & bmask) != 0u;
                ctx.r3.u64 = target;
                const uint32_t fn52 = L32(base, L32(base, target) + 52u);
                ctx.lr = 0x82440A1Cu;
                LlamarIndirectaCull(ctx, base, fn52);
                if ((ctx.r3.u32 & 0xFFu) != 0u || !bit_set) {
                  keep = true;
                }
              }
            }
          }
        }
      }
    } else if (is_0_5 || is_678) {
      keep = false;
    }

    if (!keep) continue;

    E32(base, frame_r1 + 84u, kSlotLod);
    ctx.r3.u64 = r26;
    ctx.r4.u64 = r31;
    ctx.r5.u64 = L32(base, r23 + 0u) + uint32_t(r30) * 192u;
    ctx.r6.u64 = L32(base, r23 + 4u) + (uint32_t(r30) << 5);
    ctx.r7.u64 = uint32_t(r30);
    ctx.r8.u64 = r26 + 192u;
    ctx.r9.u64 = L32(base, r26 + 224u);
    ctx.r10.u64 = L8(base, r23 + 172u);
#if FH1_CULL_TU4
    ctx.lr = 0x82470B84u;
    sub_8246FED8(ctx, base);
#else
    ctx.lr = 0x82440A8Cu;
    __imp__sub_8243FDD0(ctx, base);
#endif
    if ((ctx.r3.u32 & 0xFFu) == 0u) continue;

    if ((L32(base, r31 + 4u) & 0x10000000u) == 0x10000000u) {
      EmitirSub(uint32_t(r30), 2u, L32(base, kSlotLod));
      r22 = 1u;
      continue;
    }
    {
      const uint32_t lod_val = L32(base, kSlotLod);
      if ((L32(base, r31 + 4u) & 0x02000000u) == 0x02000000u) {
        EmitirSub(uint32_t(r30), 2u, lod_val);
        r22 = 1u;
      }
      const uint32_t f0 = L32(base, r31 + 4u);
      if (((f0 >> 2) & 1u) != 0u || f0 == 0u) {
        EmitirSub(uint32_t(r30), 0u, lod_val);
        r22 = 1u;
      }
      if (((L32(base, r31 + 4u) >> 1) & 1u) != 0u) {
        EmitirSub(uint32_t(r30), 1u, lod_val);
        r22 = 1u;
      }
      if (((L32(base, r31 + 4u) >> 7) & 1u) != 0u) {
        EmitirSub(uint32_t(r30), 3u, lod_val);
        r22 = 1u;
      }
      if (((L32(base, r31 + 4u) >> 8) & 1u) != 0u) {
        EmitirSub(uint32_t(r30), 4u, lod_val);
        r22 = 1u;
      }
    }
  }

  ctx.r3.u64 = r22;
  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

inline void EvaluarObjetoEscenaRapido(PPCContext& ctx, uint8_t* base) {
  if (ObjetoEscenaDescartado(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32)) {
    ctx.r3.u64 = 0;
    return;
  }
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
#if FH1_CULL_TU4
    __imp__sub_824701B8(ctx, base);
#else
    __imp__sub_824400B0(ctx, base);
#endif
    return;
  }
  EvaluarObjetoEscenaCore(ctx, base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
}

// ---------------------------------------------------------------------------
// Track 3C. Dynamic object visibility evaluator (zero-frame fast-exit + inlined helpers)
//           Base: sub_8243EE58  |  TU4: sub_8246EF60
// ---------------------------------------------------------------------------
inline void MarcarVisibilidadDinamico(uint8_t* base, uint32_t r28, uint32_t slot, uint8_t val) {
  if (L8(base, r28 + slot + 76u) == val) {
    return;
  }
  E8(base, r28 + 54u, 1u);
  E8(base, r28 + slot + 76u, val);
  const uint32_t cnt = L32(base, r28 + 108u);
  E32(base, r28 + 108u, val != 0u ? (cnt + 1u) : (cnt - 1u));
}

inline void EvaluarObjetoDinamico(PPCContext& ctx, uint8_t* base) {
  const uint32_t r31 = ctx.r3.u32;
  const uint32_t r21 = ctx.r4.u32;
  const uint32_t r30 = ctx.r5.u32;
  const uint32_t r29 = ctx.r6.u32;
  const uint32_t r27 = ctx.r7.u32;

  // Zero-frame fast-exit when object already has its cull record (L32(r21+8) != 0)
  // and the requested view bit in L32(r28+68) is cleared (very common!).
  uint32_t r28 = L32(base, r21 + 8u);
  if (r28 != 0u) [[likely]] {
    const uint32_t mask = (r30 < 32u) ? (1u << r30) : 0u;
    if ((L32(base, r28 + 68u) & mask) == 0u) {
      return;
    }
  }

  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 256u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  if (r28 == 0u) [[unlikely]] {
    ctx.r3.u64 = r21;
#if FH1_CULL_TU4
    ctx.lr = 0x8246EF90u;
    sub_8246F430(ctx, base);
#else
    ctx.lr = 0x8243EE88u;
    __imp__sub_8243F328(ctx, base);
#endif
    r28 = ctx.r3.u32;
    if (r28 == 0u) {
      ctx.r1.u32 = orig_r1;
      ctx.lr = orig_lr;
      return;
    }
    const uint32_t mask = (r30 < 32u) ? (1u << r30) : 0u;
    if ((L32(base, r28 + 68u) & mask) == 0u) {
      ctx.r1.u32 = orig_r1;
      ctx.lr = orig_lr;
      return;
    }
  }

  // Scratch slots on frame_r1:
  //   +112: u8  flag_out (passed via 92(r1) to sub_8243EC70)
  //   +116: u32 lod_out  (passed via 84(r1) to sub_8243EC70)
  //   +128: vec4 aabb_max (Z swapped/negated)
  //   +144: vec4 aabb_min (Z swapped/negated)
  //   +160: 20B draw entry for sub_824414E8
  const uint32_t kSlotFlag = frame_r1 + 112u;
  const uint32_t kSlotLod = frame_r1 + 116u;
  const uint32_t kSlotMax = frame_r1 + 128u;
  const uint32_t kSlotMin = frame_r1 + 144u;
  const uint32_t kSlotEntry = frame_r1 + 160u;

  auto EmitirEntry = [&](uint32_t bucket_addr, uint32_t lod_val, uint8_t flag_val) {
    E32(base, kSlotEntry + 0u, 0u);
    E32(base, kSlotEntry + 4u, r21);
    Ef32(base, kSlotEntry + 8u, 0.0f);
    E32(base, kSlotEntry + 12u, lod_val);
    E8(base, kSlotEntry + 16u, flag_val);
    ctx.r3.u64 = bucket_addr;
    ctx.r4.u64 = kSlotEntry;
#if FH1_CULL_TU4
    ctx.lr = 0x8246F0FCu;
    sub_824715F0(ctx, base);
#else
    ctx.lr = 0x8243EFF4u;
    __imp__sub_824414E8(ctx, base);
#endif
  };

  if (r30 == 24u) {
    const uint32_t bbox_obj = L32(base, r28 + 4u);
    const uint32_t min_src = (bbox_obj + 16u) & ~0xFu;
    const uint32_t max_src = (bbox_obj + 32u) & ~0xFu;
    // Copy both vec4s and swap+negate Z (+8) between min (144) and max (128).
    Ef32(base, kSlotMin + 0u, Lf32(base, min_src + 0u));
    Ef32(base, kSlotMin + 4u, Lf32(base, min_src + 4u));
    Ef32(base, kSlotMin + 8u, -Lf32(base, max_src + 8u));
    Ef32(base, kSlotMin + 12u, Lf32(base, min_src + 12u));
    Ef32(base, kSlotMax + 0u, Lf32(base, max_src + 0u));
    Ef32(base, kSlotMax + 4u, Lf32(base, max_src + 4u));
    Ef32(base, kSlotMax + 8u, -Lf32(base, min_src + 8u));
    Ef32(base, kSlotMax + 12u, Lf32(base, max_src + 12u));

    if ((L32(base, r28 + 72u) & (1u << 24)) != 0u) {
      const uint32_t n_cas_init = L32(base, r31 + 12224u);
      for (uint32_t c = 0u; c < n_cas_init; ++c) {
        MarcarVisibilidadDinamico(base, r28, c + 24u, 0u);
      }
      const uint32_t cull_slot = r31 + ((L32(base, r31 + 36u) + 253u) << 5);
      ctx.r3.u64 = cull_slot;
      ctx.r4.u64 = kSlotMin;
      ctx.r5.u64 = kSlotMax;
      ctx.f1.f64 = double(Lf32(base, r31 + 12232u));
#if FH1_CULL_TU4
      ctx.lr = 0x8246F070u;
      sub_82478260(ctx, base);
#else
      ctx.lr = 0x8243EF68u;
      __imp__sub_82448BA0(ctx, base);
#endif
      if ((ctx.r3.u32 & 0xFFu) != 0u) {
        const uint32_t bb = L32(base, r28 + 4u);
        ctx.r3.u64 = r31 + 10240u;
        ctx.r4.u64 = L32(base, r31 + 12224u);
        ctx.r5.u64 = bb + 16u;
        ctx.r6.u64 = bb + 32u;
#if FH1_CULL_TU4
        ctx.lr = 0x8246F0A0u;
        sub_824714B0(ctx, base);
#else
        ctx.lr = 0x8243EF98u;
        __imp__sub_824413A8(ctx, base);
#endif
        const uint32_t mask = ctx.r3.u32;
        if (mask != 0u) {
          uint32_t n_cas = L32(base, r31 + 12224u);
          bool updated = false;
          uint32_t b_off = 1920u;
          uint32_t r29_b = L32(base, r31 + 13844u) + 2560u;
          uint32_t r30_c = r31 + 10288u;
          for (uint32_t c = 0u; c < n_cas; ++c) {
            if ((c < 32u) && ((mask & (1u << c)) != 0u)) {
              EmitirEntry(L32(base, r31 + 13844u) + b_off, 0u, 1u);
              if (L8(base, r30_c + 436u) == 0u && !updated) {
                const uint32_t bb2 = L32(base, r28 + 4u);
                ctx.r3.u64 = bb2 + 16u;
                ctx.r4.u64 = bb2 + 32u;
                ctx.r5.u64 = r30_c;
                ctx.r6.u64 = r29_b;
                ctx.r7.u64 = r29_b + 4u;
#if FH1_CULL_TU4
                ctx.lr = 0x8246F140u;
                sub_82E9F610(ctx, base);
#else
                ctx.lr = 0x8243F038u;
                __imp__sub_82DDD040(ctx, base);
#endif
                updated = true;
              }
              MarcarVisibilidadDinamico(base, r28, c + 24u, 1u);
            }
            n_cas = L32(base, r31 + 12224u);
            b_off += 80u;
            r29_b += 8u;
            r30_c += 496u;
          }
        }
      }
    }

    if ((L32(base, r28 + 72u) & (1u << 28)) != 0u) {
      uint32_t n_lights = L32(base, r31 + 13840u);
      for (uint32_t l = 0u; l < n_lights; ++l) {
        MarcarVisibilidadDinamico(base, r28, l + 28u, 0u);
      }
      const uint32_t cull_slot = r31 + ((L32(base, r31 + 36u) + 253u) << 5);
      ctx.r3.u64 = cull_slot;
      ctx.r4.u64 = kSlotMin;
      ctx.r5.u64 = kSlotMax;
      PruebaAabbTamano(ctx, base);
      if ((ctx.r3.u32 & 0xFFu) != 0u) {
        n_lights = L32(base, r31 + 13840u);
        uint32_t b_off = 2240u;
        uint32_t r26_b = L32(base, r31 + 13844u) + 2592u;
        uint32_t r30_l = r31 + 12636u;
        for (uint32_t l = 0u; l < n_lights; ++l) {
          const uint32_t bb = L32(base, r28 + 4u);
          ctx.r3.u64 = bb + 16u;
          ctx.r4.u64 = bb + 32u;
          ctx.r5.u64 = r30_l - 204u;
          ctx.r6.u64 = 6u;
          ctx.r7.u64 = l;
          ctx.r8.u64 = 1u;
#if FH1_CULL_TU4
          ctx.lr = 0x8246F228u;
          sub_824713D8(ctx, base);
#else
          ctx.lr = 0x8243F120u;
          __imp__sub_824412D0(ctx, base);
#endif
          if ((ctx.r3.u32 & 0xFFu) != 0u) {
            EmitirEntry(L32(base, r31 + 13844u) + b_off, 0u, 1u);
            if (L8(base, r30_l) == 0u) {
              const uint32_t bb2 = L32(base, r28 + 4u);
              ctx.r3.u64 = bb2 + 16u;
              ctx.r4.u64 = bb2 + 32u;
              ctx.r5.u64 = r30_l - 396u;
              ctx.r6.u64 = r26_b;
              ctx.r7.u64 = r26_b + 4u;
#if FH1_CULL_TU4
              ctx.lr = 0x8246F290u;
              sub_82E9F610(ctx, base);
#else
              ctx.lr = 0x8243F188u;
              __imp__sub_82DDD040(ctx, base);
#endif
            }
            MarcarVisibilidadDinamico(base, r28, l + 28u, 1u);
            const uint32_t nl2 = L32(base, r31 + 13840u);
            if (l < nl2 - 1u) {
              const uint32_t bb3 = L32(base, r28 + 4u);
              ctx.r3.u64 = bb3 + 16u;
              ctx.r4.u64 = bb3 + 32u;
              ctx.r5.u64 = r30_l - 268u;
              ctx.f1.f64 = double(Lf32(base, r30_l - 4u));
#if FH1_CULL_TU4
              ctx.lr = 0x8246F2DCu;
              sub_82478728(ctx, base);
#else
              ctx.lr = 0x8243F1D4u;
              __imp__sub_82449068(ctx, base);
#endif
              if ((ctx.r3.u32 & 0xFFu) != 0u) {
                break;
              }
            }
          }
          n_lights = L32(base, r31 + 13840u);
          b_off += 80u;
          r30_l += 400u;
          r26_b += 8u;
        }
      }
    }
  } else {
    // r30 != 24
    E8(base, kSlotFlag, 0u);
    E32(base, kSlotLod, 0u);
    E32(base, frame_r1 + 84u, kSlotLod);
    E32(base, frame_r1 + 92u, kSlotFlag);
    E8(base, frame_r1 + 103u, uint8_t(r27));
    ctx.r3.u64 = r31;
    ctx.r4.u64 = r28;
    ctx.r5.u64 = L32(base, r29 + 0u) + r30 * 192u;
    ctx.r6.u64 = L32(base, r29 + 4u) + (r30 << 5);
    ctx.r7.u64 = r30;
    ctx.r8.u64 = r31 + 192u;
    ctx.r9.u64 = L32(base, r31 + 224u);
    ctx.r10.u64 = L8(base, r29 + 172u);
#if FH1_CULL_TU4
    ctx.lr = 0x8246F358u;
    sub_8246ED78(ctx, base);
#else
    ctx.lr = 0x8243F250u;
    __imp__sub_8243EC70(ctx, base);
#endif
    if ((ctx.r3.u32 & 0xFFu) != 0u) {
      MarcarVisibilidadDinamico(base, r28, r30, 1u);
      const uint32_t lod_val = L32(base, kSlotLod);
      if (r30 == 9u) {
        ctx.r3.u64 = r28;
        ctx.r4.u64 = lod_val;
#if FH1_CULL_TU4
        ctx.lr = 0x8246F388u;
        sub_82EEC158(ctx, base);
#else
        ctx.lr = 0x8243F280u;
        __imp__sub_82B52C18(ctx, base);
#endif
      }
      ctx.r3.u64 = r28;
      const uint32_t fn20 = L32(base, L32(base, r28) + 20u);
      ctx.lr = 0x8243F294u;
      LlamarIndirectaCull(ctx, base, fn20);
      const uint32_t pass_mask = ctx.r3.u32;
      const uint8_t flag_val = L8(base, kSlotFlag);
      for (uint32_t p = 0u; p < 5u; ++p) {
        if ((pass_mask & (1u << p)) != 0u) {
          const uint32_t bucket_addr = L32(base, r31 + 13844u) + ((r30 * 5u + p) << 4);
          EmitirEntry(bucket_addr, lod_val, flag_val);
        }
      }
    } else {
      MarcarVisibilidadDinamico(base, r28, r30, 0u);
      if (r30 == 9u) {
        ctx.r3.u64 = r28;
        ctx.r4.u64 = 0u;
#if FH1_CULL_TU4
        ctx.lr = 0x8246F41Cu;
        sub_82EEC158(ctx, base);
#else
        ctx.lr = 0x8243F314u;
        __imp__sub_82B52C18(ctx, base);
#endif
      }
    }
  }

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

// ---------------------------------------------------------------------------
// Track 3D. ParticleSystem::Update (zero divwu, direct FP16, inlined AABB min/max)
//           Base: sub_823E6F88  |  TU4: sub_82416F58
// ---------------------------------------------------------------------------
inline void ActualizarParticulas(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
#if FH1_CULL_TU4
    __imp__sub_82416F58(ctx, base);
#else
    __imp__sub_823E6F88(ctx, base);
#endif
    return;
  }
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t r30 = ctx.r3.u32;
  const double dt_d = ctx.f1.f64;
  const float dt = float(dt_d);
  const float dt_flushed = FlushSubnormalF(dt);

  const uint32_t frame_r1 = orig_r1 - 384u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  // Scratch slots on frame_r1:
  //   +100: u8  emitter_done
  //   +128: vec4 mode2_norm
  //   +208: vec4 emitter_pos / mode2_zero
  //   +240: vec4 mode2_1110
  //   +256: vec4 mode2_vel
  //   +272: vec4 mode2_pos
  //   +288..351: mat4x4 rot_mat (written by sub_824594A0)
  const uint32_t kCsAddr = r30 + 152u;
  uint32_t active_count = 0u;

  ctx.r3.u64 = kCsAddr;
  ctx.lr = 0x823E6FCCu;
  __imp__RtlEnterCriticalSection(ctx, base);

  const bool any_list0 = ((L32(base, r30 + 80u) - L32(base, r30 + 76u)) & 0xFFFFFFFCu) != 0u;
  const bool any_list1 = ((L32(base, r30 + 64u) - L32(base, r30 + 60u)) & 0xFFFFFFFCu) != 0u;
  const bool any_part = L32(base, r30 + 56u) != 0u;
  if (!any_list0 && !any_list1 && !any_part) {
    goto salir_particulas;
  }

  // Emitter pre-update
  {
    ctx.r3.u64 = r30;
    ctx.r5.u64 = 1u;
    ctx.f1.f64 = dt_d;
#if FH1_CULL_TU4
    ctx.lr = 0x82416FE8u;
    sub_824128D0(ctx, base);
#else
    ctx.lr = 0x823E7018u;
    __imp__sub_823E2940(ctx, base);
#endif
  }

  // Adaptive rate scaler (self+376 vs mgr+8668)
  {
    const uint32_t mgr = L32(base, r30 + 148u);
    float rate = Lf32(base, r30 + 376u);
    const float max_rate = Lf32(base, mgr + 8668u);
    if (max_rate < rate) {
      rate = max_rate;
    }
    Ef32(base, r30 + 376u, rate);

    const uint32_t budget_u = (L8(base, mgr + 8665u) != 0u) ? L32(base, r30 + 300u) : L32(base, r30 + 296u);
    const uint32_t emitted_u = L32(base, r30 + 304u);
    const float budget_f = float(double(int64_t(uint64_t(budget_u))));
    const float emitted_f = float(double(int64_t(uint64_t(emitted_u))));
    const float per_sec = budget_f / Lf32(base, r30 + 396u);
    const float thresh = (per_sec * dt) * F32Bits(0x3F666666u);  // 0.9f (0x3FECCCCCC0000000)
    if (emitted_f > thresh) {
      // Exact double multiply by 0.9 (0x3FEE666666666666) then frsp.
      const double k09 = []() {
        double d;
        const uint64_t u = UINT64_C(0x3FEE666666666666);
        std::memcpy(&d, &u, 8);
        return d;
      }();
      Ef32(base, r30 + 376u, float(double(rate) * k09));
    } else if (rate < max_rate) {
      Ef32(base, r30 + 376u, rate * F32Bits(0x3F833333u));  // 1.025f (0x3FF0666660000000)
    }
    E32(base, r30 + 304u, 0u);
  }

  // Emitter list 0 (r30+76..80)
  {
    uint32_t cur = L32(base, r30 + 76u);
    while (cur != L32(base, r30 + 80u)) {
      const uint32_t em = L32(base, cur);
      if (em != 0u) {
        E8(base, frame_r1 + 100u, 0u);
        ctx.r3.u64 = em;
        ctx.r5.u64 = r30 + 40u;
        ctx.r7.u64 = frame_r1 + 100u;
        ctx.f1.f64 = dt_d;
        ctx.f2.f64 = double(Lf32(base, r30 + 376u));
#if FH1_CULL_TU4
        ctx.lr = 0x824170FCu;
        sub_82414440(ctx, base);
#else
        ctx.lr = 0x823E712Cu;
        __imp__sub_823E44B0(ctx, base);
#endif
        const uint32_t spawned = ctx.r3.u32;
        if (spawned != 0u) {
          const uint32_t em_pos = (em + 96u) & ~0xFu;
          std::memcpy(Hp(base, frame_r1 + 208u), Hp(base, em_pos), 16u);
          ctx.r3.u64 = r30;
          ctx.r4.u64 = spawned;
          ctx.r5.u64 = frame_r1 + 208u;
          ctx.f1.f64 = 1.0;
          ctx.f2.f64 = 1.0;
          ctx.f3.f64 = 1.0;
#if FH1_CULL_TU4
          ctx.lr = 0x82417128u;
          sub_82DC5810(ctx, base);
#else
          ctx.lr = 0x823E7158u;
          __imp__sub_82D03CC0(ctx, base);
#endif
        }
        if (L8(base, frame_r1 + 100u) != 0u) {
          const uint32_t end_p = L32(base, r30 + 80u);
          const uint32_t bytes = uint32_t(int32_t(end_p - (cur + 4u)) >> 2) << 2;
          if (bytes != 0u) {
            std::memmove(Hp(base, cur), Hp(base, cur + 4u), bytes);
          }
          E32(base, r30 + 80u, end_p - 4u);
          const uint32_t dtor = L32(base, L32(base, em));
          ctx.r3.u64 = em;
          ctx.r4.u64 = 1u;
          ctx.lr = 0x823E71B0u;
          LlamarIndirectaCull(ctx, base, dtor);
          continue;
        }
      }
      cur += 4u;
    }
  }

  // Emitter list 1 (r30+60..64)
  {
    uint32_t cur = L32(base, r30 + 60u);
    while (cur != L32(base, r30 + 64u)) {
      const uint32_t em = L32(base, cur);
      if (em != 0u) {
        E8(base, frame_r1 + 100u, 0u);
        ctx.r3.u64 = em;
        ctx.r5.u64 = r30 + 40u;
        ctx.r7.u64 = frame_r1 + 100u;
        ctx.f1.f64 = dt_d;
        ctx.f2.f64 = double(Lf32(base, r30 + 376u));
#if FH1_CULL_TU4
        ctx.lr = 0x824171DCu;
        sub_82414440(ctx, base);
#else
        ctx.lr = 0x823E720Cu;
        __imp__sub_823E44B0(ctx, base);
#endif
        const uint32_t spawned = ctx.r3.u32;
        if (spawned != 0u) {
          const uint32_t em_pos = (em + 96u) & ~0xFu;
          std::memcpy(Hp(base, frame_r1 + 208u), Hp(base, em_pos), 16u);
          ctx.r3.u64 = r30;
          ctx.r4.u64 = spawned;
          ctx.r5.u64 = frame_r1 + 208u;
          ctx.f1.f64 = 1.0;
          ctx.f2.f64 = 1.0;
          ctx.f3.f64 = 1.0;
#if FH1_CULL_TU4
          ctx.lr = 0x82417208u;
          sub_82DC5810(ctx, base);
#else
          ctx.lr = 0x823E7238u;
          __imp__sub_82D03CC0(ctx, base);
#endif
        }
        if (L8(base, em + 145u) != 0u) {
          const uint32_t end_p = L32(base, r30 + 64u);
          const uint32_t bytes = uint32_t(int32_t(end_p - (cur + 4u)) >> 2) << 2;
          if (bytes != 0u) {
            std::memmove(Hp(base, cur), Hp(base, cur + 4u), bytes);
          }
          E32(base, r30 + 64u, end_p - 4u);
          const uint32_t dtor = L32(base, L32(base, em));
          ctx.r3.u64 = em;
          ctx.r4.u64 = 1u;
          ctx.lr = 0x823E7284u;
          LlamarIndirectaCull(ctx, base, dtor);
          continue;
        }
      }
      cur += 4u;
    }
  }

  // Modifiers virtual update loop (r30+16..20, vtable+4)
  {
    uint32_t cur = L32(base, r30 + 16u);
    while (cur != L32(base, r30 + 20u)) {
      const uint32_t mod = L32(base, cur);
      if (mod != 0u) {
        const uint32_t fn4 = L32(base, L32(base, mod) + 4u);
        ctx.r3.u64 = mod;
        ctx.r5.u64 = r30 + 40u;
        ctx.f1.f64 = dt_d;
        ctx.lr = 0x823E72E4u;
        LlamarIndirectaCull(ctx, base, fn4);
      }
      cur += 4u;
    }
  }

  // Loop 1: Hot particle integration, AABB bounds, fade ramps, orientation, child emitter sync.
  {
    const uint32_t count = L32(base, r30 + 56u);
    if (count != 0u) {
      const uint32_t arr = L32(base, r30 + 40u);
      const uint32_t head = L32(base, r30 + 48u);
      const uint32_t cap = L32(base, r30 + 52u);
      uint32_t idx = (cap != 0u) ? (head % cap) : head;

      const float life_denom = (Lf32(base, r30 + 428u) + 1.0f) * Lf32(base, r30 + 396u);
      const float r488 = Lf32(base, r30 + 488u);
      const float r484 = Lf32(base, r30 + 484u);
      const float r496 = Lf32(base, r30 + 496u);
      const float r504 = Lf32(base, r30 + 504u);
      const float r492 = Lf32(base, r30 + 492u);
      const float r500 = Lf32(base, r30 + 500u);
      const int32_t orient_mode = int32_t(L32(base, r30 + 212u));
      const int32_t orient_sub = int32_t(L32(base, r30 + 216u));
      const int32_t child_mode = int32_t(L32(base, r30 + 220u));
      const float kPi = F32Bits(0x40490FDBu);      // 0x400921FB60000000
      const float kEps = F32Bits(0x3A83126Fu);     // 0.001f (0x3F50624DE0000000)
      const float kHalf = 0.5f;                    // 0x82000D38

      const uint32_t aux_ptr_check = L32(base, r30 + 256u);
      const bool sync_child = (child_mode == 3 && aux_ptr_check != 0u);
      const uint32_t aux_arr = sync_child ? L32(base, r30 + 260u) : 0u;
      const uint32_t aux_cap = sync_child ? L32(base, r30 + 272u) : 0u;
      uint32_t aux_idx = sync_child ? ((aux_cap != 0u) ? (L32(base, r30 + 268u) % aux_cap) : L32(base, r30 + 268u)) : 0u;

      const uint32_t min_ea = (r30 + 112u) & ~0xFu;
      const uint32_t max_ea = (r30 + 128u) & ~0xFu;
      float min_x = Lf32(base, min_ea + 0u), min_y = Lf32(base, min_ea + 4u), min_z = Lf32(base, min_ea + 8u);
      float max_x = Lf32(base, max_ea + 0u), max_y = Lf32(base, max_ea + 4u), max_z = Lf32(base, max_ea + 8u);

      for (uint32_t i = 0u; i < count; ++i) {
        const uint32_t p = arr + (idx << 6);
        if (i + 2u < count && cap != 0u) {
          uint32_t next_idx = idx + 2u;
          if (next_idx >= cap) next_idx -= cap;
          __builtin_prefetch(Hp(base, arr + (next_idx << 6)), 1, 1);
        }

        const uint8_t st = L8(base, p + 60u);
        if ((st & 3u) == 3u) {
          ++active_count;
          const uint32_t p_ea = p & ~0xFu;
          const float vx = UnpackF16D3D(L16(base, p + 16u));
          const float vy = UnpackF16D3D(L16(base, p + 18u));
          const float vz = UnpackF16D3D(L16(base, p + 20u));
          const float vw = UnpackF16D3D(L16(base, p + 22u));

          const float px = FlushSubnormalF(std::fmaf(vx, dt_flushed, FlushSubnormalF(Lf32(base, p_ea + 0u))));
          const float py = FlushSubnormalF(std::fmaf(vy, dt_flushed, FlushSubnormalF(Lf32(base, p_ea + 4u))));
          const float pz = FlushSubnormalF(std::fmaf(vz, dt_flushed, FlushSubnormalF(Lf32(base, p_ea + 8u))));
          const float pw = FlushSubnormalF(std::fmaf(vw, dt_flushed, FlushSubnormalF(Lf32(base, p_ea + 12u))));
          Ef32(base, p_ea + 0u, px);
          Ef32(base, p_ea + 4u, py);
          Ef32(base, p_ea + 8u, pz);
          Ef32(base, p_ea + 12u, pw);

          // Exact fsel AABB min/max (sub_82478730 / sub_823E47B8).
          min_x = (min_x - px) >= 0.0f ? px : min_x;
          min_y = (min_y - py) >= 0.0f ? py : min_y;
          min_z = (min_z - pz) >= 0.0f ? pz : min_z;
          max_x = (max_x - px) >= 0.0f ? max_x : px;
          max_y = (max_y - py) >= 0.0f ? max_y : py;
          max_z = (max_z - pz) >= 0.0f ? max_z : pz;

          const uint16_t rot_vel_h = L16(base, p + 56u);
          const float rot_vel = UnpackF16D3D(rot_vel_h);
          const float rot_ang = std::fmaf(rot_vel, dt, UnpackF16D3D(L16(base, p + 54u)));
          E16(base, p + 54u, PackF16D3D(rot_ang));

          const float age = UnpackF16D3D(L16(base, p + 36u));
          const float max_age = UnpackF16D3D(L16(base, p + 40u));
          const float t_age = (max_age / life_denom) * age;

          if (r488 > 0.0f && !(t_age < r484) && !(t_age > (r484 + r488))) {
            float u = (t_age - r484) / r488;
            u = (u - 1.0f) >= 0.0f ? 1.0f : u;
            u = (u >= 0.0f) ? u : 0.0f;
            const float a0 = UnpackF16D3D(L16(base, p + 46u));
            const float a1 = UnpackF16D3D(L16(base, p + 42u));
            E16(base, p + 32u, PackF16D3D(std::fmaf(a1 - a0, u, a0)));
          }
          if (r496 > 0.0f && !(t_age < (r504 - r496)) && !(t_age > r504)) {
            float u = (r504 - t_age) / r496;
            u = (u - 1.0f) >= 0.0f ? 1.0f : u;
            u = (u >= 0.0f) ? u : 0.0f;
            const float a0 = UnpackF16D3D(L16(base, p + 50u));
            const float a1 = UnpackF16D3D(L16(base, p + 42u));
            E16(base, p + 32u, PackF16D3D(std::fmaf(u, a1 - a0, a0)));
          }
          if (r492 > 0.0f && !(t_age < r484) && !(t_age > (r492 + r484))) {
            float u = (t_age - r484) / r492;
            u = (u - 1.0f) >= 0.0f ? 1.0f : u;
            u = (u >= 0.0f) ? u : 0.0f;
            const float a0 = UnpackF16D3D(L16(base, p + 48u));
            const float a1 = UnpackF16D3D(L16(base, p + 44u));
            E16(base, p + 34u, PackF16D3D(std::fmaf(a1 - a0, u, a0)));
          }
          if (r500 > 0.0f && !(t_age < (r504 - r500)) && !(t_age > r504)) {
            float u = (r504 - t_age) / r500;
            u = (u - 1.0f) >= 0.0f ? 1.0f : u;
            u = (u >= 0.0f) ? u : 0.0f;
            const float a0 = UnpackF16D3D(L16(base, p + 52u));
            const float a1 = UnpackF16D3D(L16(base, p + 44u));
            E16(base, p + 34u, PackF16D3D(std::fmaf(a1 - a0, u, a0)));
          }

          if (orient_mode != 1) {
            if (orient_sub == 1) {
              float nv[4];
              VrsqrteNorm3(vx, vy, vz, vw, nv);
              const float oy = FlushSubnormalF(FlushSubnormalF((-nv[1]) * kPi) * kHalf);
              const float oz = FlushSubnormalF(FlushSubnormalF(nv[2] * kPi) * kHalf);
              E16(base, p + 24u, 0u);
              E16(base, p + 26u, PackF16D3D(oy));
              E16(base, p + 28u, PackF16D3D(oz));
              E16(base, p + 30u, 0u);
            } else if (orient_sub == 0 && rot_vel > kEps) {
              const float ang = (dt / Lf32(base, r30 + 432u)) * kPi;
              ctx.r3.u64 = frame_r1 + 288u;
              ctx.f1.f64 = double(ang);
#if FH1_CULL_TU4
              ctx.lr = 0x82417864u;
              sub_82488B88(ctx, base);
#else
              ctx.lr = 0x823E7894u;
              __imp__sub_824594A0(ctx, base);
#endif
              const float ox = UnpackF16D3D(L16(base, p + 24u));
              const float oy = UnpackF16D3D(L16(base, p + 26u));
              const float oz = UnpackF16D3D(L16(base, p + 28u));
              const uint32_t m0 = (frame_r1 + 288u) & ~0xFu;
              const uint32_t m1 = (frame_r1 + 304u) & ~0xFu;
              const uint32_t m2 = (frame_r1 + 320u) & ~0xFu;
              const uint32_t m3 = (frame_r1 + 336u) & ~0xFu;
              for (uint32_t k = 0u; k < 4u; ++k) {
                const uint32_t ko = k * 4u;
                float acc = FlushSubnormalF(
                    std::fmaf(FlushSubnormalF(Lf32(base, m2 + ko)), oz, FlushSubnormalF(Lf32(base, m3 + ko))));
                acc = FlushSubnormalF(std::fmaf(oy, FlushSubnormalF(Lf32(base, m1 + ko)), acc));
                acc = FlushSubnormalF(std::fmaf(ox, FlushSubnormalF(Lf32(base, m0 + ko)), acc));
                E16(base, p + 24u + k * 2u, PackF16D3D(acc));
              }
            }
          }

          if (sync_child) {
            const uint32_t child = L32(base, aux_arr + (aux_idx << 2));
            if (child != 0u && L32(base, child + 16u) == 0xFEEDBEEFu) {
              const uint32_t dst_ea = (child + 96u) & ~0xFu;
              Ef32(base, dst_ea + 0u, vx);
              Ef32(base, dst_ea + 4u, vy);
              Ef32(base, dst_ea + 8u, vz);
              Ef32(base, dst_ea + 12u, vw);
            }
          }
        }

        if (cap != 0u) {
          if (++idx == cap) idx = 0u;
        } else {
          ++idx;
        }
        if (sync_child) {
          if (aux_cap != 0u) {
            if (++aux_idx == aux_cap) aux_idx = 0u;
          } else {
            ++aux_idx;
          }
        }
      }

      if (active_count != 0u) {
        Ef32(base, min_ea + 0u, min_x);
        Ef32(base, min_ea + 4u, min_y);
        Ef32(base, min_ea + 8u, min_z);
        Ef32(base, min_ea + 12u, 0.0f);
        Ef32(base, max_ea + 0u, max_x);
        Ef32(base, max_ea + 4u, max_y);
        Ef32(base, max_ea + 8u, max_z);
        Ef32(base, max_ea + 12u, 0.0f);
      }
    }
  }

  // Centroid camera distance (loc_823E7978)
  {
    const uint32_t b0 = L32(base, r30 + 76u), e0 = L32(base, r30 + 80u);
    const uint32_t b1 = L32(base, r30 + 60u), e1 = L32(base, r30 + 64u);
    const int32_t total_em = (int32_t(e1 - b1) >> 2) + (int32_t(e0 - b0) >> 2);
    if (total_em != 0) {
      float sx = 0.0f, sy = 0.0f, sz = 0.0f;
      for (uint32_t p = b0; p != e0; p += 4u) {
        const uint32_t pos = (L32(base, p) + 64u) & ~0xFu;
        sx = FlushSubnormalF(sx + FlushSubnormalF(Lf32(base, pos + 0u)));
        sy = FlushSubnormalF(sy + FlushSubnormalF(Lf32(base, pos + 4u)));
        sz = FlushSubnormalF(sz + FlushSubnormalF(Lf32(base, pos + 8u)));
      }
      for (uint32_t p = b1; p != e1; p += 4u) {
        const uint32_t pos = (L32(base, p) + 64u) & ~0xFu;
        sx = FlushSubnormalF(sx + FlushSubnormalF(Lf32(base, pos + 0u)));
        sy = FlushSubnormalF(sy + FlushSubnormalF(Lf32(base, pos + 4u)));
        sz = FlushSubnormalF(sz + FlushSubnormalF(Lf32(base, pos + 8u)));
      }
      const float inv_n = FlushSubnormalF(1.0f / float(double(int64_t(total_em))));
      const uint32_t cam = (L32(base, r30 + 148u) + 8288u) & ~0xFu;
      const float dx = FlushSubnormalF(FlushSubnormalF(sx * inv_n) - FlushSubnormalF(Lf32(base, cam + 0u)));
      const float dy = FlushSubnormalF(FlushSubnormalF(sy * inv_n) - FlushSubnormalF(Lf32(base, cam + 4u)));
      const float dz = FlushSubnormalF(FlushSubnormalF(sz * inv_n) - FlushSubnormalF(Lf32(base, cam + 8u)));
      const float d2 = Vmsum3Sq(dx, dy, dz);
      const float dist = (d2 == 0.0f) ? 0.0f : FlushSubnormalF(d2 * VrsqrteScalar(d2));
      Ef32(base, r30 + 144u, dist);
    }
  }

  // Loop 2: Lifetime + TTL expiration pass (zero divwu, direct FP16).
  {
    const uint32_t count = L32(base, r30 + 56u);
    if (count != 0u) {
      const uint32_t arr = L32(base, r30 + 40u);
      const uint32_t head = L32(base, r30 + 48u);
      const uint32_t cap = L32(base, r30 + 52u);
      uint32_t idx = (cap != 0u) ? (head % cap) : head;
      uint32_t expired = 0u;

      for (uint32_t i = 0u; i < count; ++i) {
        const uint32_t p = arr + (idx << 6);
        if (i + 3u < count && cap != 0u) {
          uint32_t next_idx = idx + 3u;
          if (next_idx >= cap) next_idx -= cap;
          __builtin_prefetch(Hp(base, arr + (next_idx << 6)), 1, 1);
        }

        const float life0 = UnpackF16D3D(L16(base, p + 36u));
        const float max_age = UnpackF16D3D(L16(base, p + 40u));
        const float life1 = (dt / max_age) + life0;
        E16(base, p + 36u, PackF16D3D(life1));
        if (!(life1 < 1.0f)) {
          E8(base, p + 60u, uint8_t(L8(base, p + 60u) & 0xFEu));
        }

        const float ttl1 = UnpackF16D3D(L16(base, p + 58u)) - dt;
        E16(base, p + 58u, PackF16D3D(ttl1));
        if (!(ttl1 > 0.0f)) {
          ++expired;
        }

        if (cap != 0u) {
          if (++idx == cap) idx = 0u;
        } else {
          ++idx;
        }
      }

      if (expired != 0u) {
        const int32_t child_mode = int32_t(L32(base, r30 + 220u));
        const uint32_t child_sys = L32(base, r30 + 256u);
        if (child_mode == 2 && child_sys != 0u) {
          std::memset(Hp(base, frame_r1 + 208u), 0, 16u);
          Ef32(base, frame_r1 + 240u, 1.0f);
          Ef32(base, frame_r1 + 244u, 1.0f);
          Ef32(base, frame_r1 + 248u, 1.0f);
          Ef32(base, frame_r1 + 252u, 0.0f);
          uint32_t e_idx = (cap != 0u) ? (head % cap) : head;
          for (uint32_t e = 0u; e < expired; ++e) {
            const uint32_t p = arr + (e_idx << 6);
            std::memcpy(Hp(base, frame_r1 + 272u), Hp(base, (p & ~0xFu)), 16u);
            const float vx = UnpackF16D3D(L16(base, p + 16u));
            const float vy = UnpackF16D3D(L16(base, p + 18u));
            const float vz = UnpackF16D3D(L16(base, p + 20u));
            const float vw = UnpackF16D3D(L16(base, p + 22u));
            Ef32(base, frame_r1 + 256u, vx);
            Ef32(base, frame_r1 + 260u, vy);
            Ef32(base, frame_r1 + 264u, vz);
            Ef32(base, frame_r1 + 268u, vw);
            float nv[4];
            VrsqrteNorm3(vx, vy, vz, vw, nv);
            Ef32(base, frame_r1 + 128u, nv[0]);
            Ef32(base, frame_r1 + 132u, nv[1]);
            Ef32(base, frame_r1 + 136u, nv[2]);
            Ef32(base, frame_r1 + 140u, nv[3]);

            ctx.r3.u64 = L32(base, r30 + 256u);
            ctx.r4.u64 = frame_r1 + 272u;
            ctx.r5.u64 = frame_r1 + 128u;
            ctx.r6.u64 = frame_r1 + 240u;
            ctx.r7.u64 = frame_r1 + 256u;
            ctx.r9.u64 = frame_r1 + 208u;
            ctx.f1.f64 = 1.0;
            ctx.f2.f64 = 1.0;
            ctx.f3.f64 = 1.0;
            ctx.f4.f64 = 1.0;
#if FH1_CULL_TU4
            ctx.lr = 0x82417CA0u;
            sub_82DC7090(ctx, base);
#else
            ctx.lr = 0x823E7CD0u;
            __imp__sub_82D05540(ctx, base);
#endif
            if (cap != 0u) {
              if (++e_idx == cap) e_idx = 0u;
            } else {
              ++e_idx;
            }
          }
        } else if (child_mode == 3 && child_sys != 0u) {
          const uint32_t aux_arr = L32(base, r30 + 260u);
          const uint32_t aux_head = L32(base, r30 + 268u);
          const uint32_t aux_cap = L32(base, r30 + 272u);
          uint32_t a_idx = (aux_cap != 0u) ? (aux_head % aux_cap) : aux_head;
          for (uint32_t e = 0u; e < expired; ++e) {
            const uint32_t slot_addr = aux_arr + (a_idx << 2);
            const uint32_t ch = L32(base, slot_addr);
            if (ch != 0u) {
              E8(base, ch + 145u, 1u);
              E32(base, slot_addr, 0u);
            }
            if (aux_cap != 0u) {
              if (++a_idx == aux_cap) a_idx = 0u;
            } else {
              ++a_idx;
            }
          }
        }

        // Advance main ring
        {
          const uint32_t cur_head = L32(base, r30 + 48u);
          const uint32_t cur_cap = L32(base, r30 + 52u);
          const int32_t rem_cnt = int32_t(L32(base, r30 + 56u) - expired);
          E32(base, r30 + 56u, rem_cnt < 0 ? 0u : uint32_t(rem_cnt));
          const uint32_t sum = cur_head + expired;
          E32(base, r30 + 48u, cur_cap != 0u ? (sum % cur_cap) : sum);
        }
        // Advance aux ring
        if (L32(base, r30 + 220u) != 0u) {
          const uint32_t a_head = L32(base, r30 + 268u);
          const uint32_t a_cap = L32(base, r30 + 272u);
          const int32_t rem_a = int32_t(L32(base, r30 + 276u) - expired);
          E32(base, r30 + 276u, rem_a < 0 ? 0u : uint32_t(rem_a));
          const uint32_t sum = a_head + expired;
          E32(base, r30 + 268u, a_cap != 0u ? (sum % a_cap) : sum);
        }

        // Notify modifiers (vtable+16)
        {
          uint32_t n_mods = uint32_t(int32_t(L32(base, r30 + 20u) - L32(base, r30 + 16u)) >> 2);
          for (uint32_t m = 0u; m < n_mods; ++m) {
            const uint32_t mod = L32(base, L32(base, r30 + 16u) + (m << 2));
            if (mod != 0u) {
              const uint32_t fn16 = L32(base, L32(base, mod) + 16u);
              ctx.r3.u64 = mod;
              ctx.r4.u64 = expired;
              ctx.lr = 0x823E7E3Cu;
              LlamarIndirectaCull(ctx, base, fn16);
            }
            n_mods = uint32_t(int32_t(L32(base, r30 + 20u) - L32(base, r30 + 16u)) >> 2);
          }
        }
        // Notify renderer (self+36, vtable+24)
        {
          const uint32_t rnd = L32(base, r30 + 36u);
          if (rnd != 0u) {
            const uint32_t fn24 = L32(base, L32(base, rnd) + 24u);
            ctx.r3.u64 = rnd;
            ctx.r4.u64 = expired;
            ctx.lr = 0x823E7E7Cu;
            LlamarIndirectaCull(ctx, base, fn24);
          }
        }
      }
    }
  }

salir_particulas:
  ctx.r3.u64 = kCsAddr;
  ctx.lr = 0x823E7E84u;
  __imp__RtlLeaveCriticalSection(ctx, base);
  ctx.r3.u64 = active_count;
  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

// ---------------------------------------------------------------------------
// 4E-5. Scene object list traversal with 2-stage prefetch & inlined fast-exit
//       Base: sub_82440CF8  |  TU4: sub_82470E00
// ---------------------------------------------------------------------------
inline void RecorrerObjetosEscena(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
#if FH1_CULL_TU4
    __imp__sub_82470E00(ctx, base);
#else
    __imp__sub_82440CF8(ctx, base);
#endif
    return;
  }
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t r31 = ctx.r3.u32;
  const uint32_t r30 = ctx.r6.u32;
  const double f31 = ctx.f1.f64;
  const double f2_in = ctx.f2.f64;
  const uint32_t r5_in = ctx.r5.u32;
  const uint32_t r24 = r30 + 8u;

  const uint32_t frame_r1 = orig_r1 - 256u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  // Match exact PPC unsigned/signed carry logic:
  //   r10 = *(u32*)(r30 + 8); r23 = ((int32_t)r10 <= 5) ? 1 : 0;
  // Let's verify: r11=5, r9=0, r8=(r10>>31), ca=(5u >= r10), r11 = r8 + 0 + ca.
  //   If r10 < 0 (signed): r8=1, ca=0 -> 1.
  //   If 0 <= r10 <= 5: r8=0, ca=1 -> 1.
  //   If r10 > 5 (signed): r8=0, ca=0 -> 0.
  const uint32_t r10_init = L32(base, r30 + 8u);
  const uint32_t r23 = ((r10_init >> 31) + (5u >= r10_init ? 1u : 0u)) & 0xFFu;
  const uint32_t obj_hdr = L32(base, r31 + 13848u);
  const uint32_t r25 = L16(base, obj_hdr + 4u);

  uint32_t r4_arg = 0u;
  if (r23 != 0u) {
    if (L8(base, r31 + 9384u) != 0u) {
      r4_arg = ((r25 << 1) & 0x1FFFEu) + 1u;
    } else {
      const float v = float(int32_t(L32(base, r31 + 9388u))) * float(f31);
      r4_arg = uint32_t(rex::ppc::fctiwz(double(v)));
    }
  }

  const uint32_t r22 = r31 + 9360u;
  const uint32_t filter_addr = frame_r1 + 96u;
  ctx.r3.u64 = filter_addr;
  ctx.r4.u64 = r4_arg;
  ctx.r5.u64 = r5_in;
  ctx.r6.u64 = obj_hdr;
  ctx.r7.u64 = r22;
  ctx.f1.f64 = double(float(double(Lf32(base, r31 + 9392u)) * f2_in));
#if FH1_CULL_TU4
  ctx.lr = 0x82470EA4u;
  sub_82411850(ctx, base);
#else
  ctx.lr = 0x82440D9Cu;
  __imp__sub_823E1840(ctx, base);
#endif

  if (r25 != 0u) {
    const uint32_t arr0 = L32(base, L32(base, r31 + 13848u));
    __builtin_prefetch(Hp(base, arr0), 0, 1);
    __builtin_prefetch(Hp(base, arr0 + 128u), 0, 1);
  }

  ctx.r3.u64 = r31;
  ctx.r4.u64 = r30;
#if FH1_CULL_TU4
  ctx.lr = 0x82470ECCu;
  sub_8246F4B8(ctx, base);
#else
  ctx.lr = 0x82440DC4u;
  __imp__sub_8243F3B0(ctx, base);
#endif

  // Linked list pass (r31 + 13860).
  const uint32_t list_ptr = L32(base, r31 + 13860u);
  if (list_ptr != 0u && L32(base, list_ptr + 4u) != 0u) {
    uint32_t sentinel = L32(base, list_ptr + 0u);
    uint32_t node = L32(base, sentinel + 0u);
    while (node != sentinel) {
      ctx.r3.u64 = L32(base, node + 8u);
#if FH1_CULL_TU4
      ctx.lr = 0x82470EF8u;
      sub_82552708(ctx, base);
#else
      ctx.lr = 0x82440DF0u;
      __imp__sub_824E4218(ctx, base);
#endif
      if ((ctx.r3.u32 & 0xFFu) == 0u) {
        ctx.r3.u64 = L32(base, node + 8u);
#if FH1_CULL_TU4
        ctx.lr = 0x82470F08u;
        sub_82EBDC20(ctx, base);
#else
        ctx.lr = 0x82440E00u;
        __imp__sub_82DFBA00(ctx, base);
#endif
        const uint32_t r27 = ctx.r3.u32;
        if (r27 != 0u) {
          int32_t cnt = int32_t(L32(base, r30 + 136u));
          for (int32_t idx = 0; idx < cnt; ++idx) {
            ctx.r3.u64 = r31;
            ctx.r4.u64 = r27;
            ctx.r5.u64 = L32(base, r24 + uint32_t(idx) * 4u);
            ctx.r6.u64 = r30;
            ctx.r7.u64 = 0u;
            EvaluarObjetoDinamico(ctx, base);
            cnt = int32_t(L32(base, r30 + 136u));
          }
        }
      }
      sentinel = L32(base, L32(base, r31 + 13860u));
      node = L32(base, node + 0u);
    }
  }

  // Hot object array loop: 256-byte scene objects at arr[0 .. r25-1].
  if (r25 != 0u) {
    uint32_t arr = L32(base, L32(base, r31 + 13848u));
    const uint8_t mgr_flag24 = L8(base, r31 + 24u);
    for (uint32_t i = 0u; i < r25; ++i) {
      uint32_t r10 = L32(base, r30 + 136u);
      uint32_t r9 = r24;
      if (r23 != 0u && L8(base, frame_r1 + 120u) == 0u) {
        const uint32_t r11 = L32(base, r30 + 144u);
        r9 = r30 + ((r11 + 2u) << 2);
        r10 = r10 - r11;
      }

      const uint32_t obj = arr + (i << 8);
      // Two-stage software prefetch:
      //   +3/+5 objects ahead for the 256-byte object header
      //   +1 object ahead for obj->sub0 + 8 (pointer chase inside ObjetoEscenaDescartado)
      if (i + 3u < r25) {
        __builtin_prefetch(Hp(base, obj + 768u), 0, 1);
      }
      if (i + 1u < r25) {
        const uint32_t next_sub0 = L32(base, obj + 256u);
        if (next_sub0 != 0u) {
          __builtin_prefetch(Hp(base, next_sub0 + 8u), 0, 1);
        }
      }

      E32(base, r30 + 148u, r9);
      E32(base, r30 + 156u, r10);

      // Inlined fast-exit of sub_824400B0 / sub_824701B8: skips 576B frame + 23 reg saves on culled objects.
      bool discarded = false;
      if (int32_t(r10) <= 0) {
        discarded = true;
      } else if (mgr_flag24 == 0u && ((L32(base, obj + 4u) >> 15) & 1u) != 0u) {
        discarded = true;
      } else if ((L32(base, obj + 12u) & 0xB0000000u) != 0xB0000000u) {
        discarded = true;
      } else {
        const uint32_t sub0 = L32(base, obj + 0u);
        if ((L32(base, sub0 + 8u) & 1u) != 0u) {
          discarded = true;
        }
      }

      if (!discarded) {
        // Prefetch rest of visible 256B object before full native evaluation.
        __builtin_prefetch(Hp(base, obj + 64u), 0, 1);
        __builtin_prefetch(Hp(base, obj + 128u), 0, 1);
        EvaluarObjetoEscenaCore(ctx, base, r31, obj, r30);
        arr = L32(base, L32(base, r31 + 13848u));
      }

      AvanzarIndiceFiltroCore(base, filter_addr);
    }
  }

  // Post-loop bucket trim (when r23 != 0 && *(u8*)(r31 + 9384) != 0).
  if (r23 != 0u && L8(base, r31 + 9384u) != 0u) {
    const float v = float(int32_t(L32(base, r31 + 9388u))) * float(f31);
    const int32_t limit = int32_t(rex::ppc::fctiwz(double(v)));
    uint32_t n_buckets = L32(base, r30 + 144u);
    for (uint32_t b = 0u; b < n_buckets; ++b) {
      const uint32_t base_idx = L32(base, r30 + 140u);
      const uint32_t buckets_arr = L32(base, r31 + 13844u);
      const uint32_t off = (b + base_idx) * 80u;
      const uint32_t b_ptr = buckets_arr + off;
      const uint32_t b_begin = L32(base, b_ptr + 0u);
      const uint32_t b_end = L32(base, b_ptr + 4u);
      const int32_t count = rex::ppc::divw(int32_t(b_end - b_begin), 20);
      if (count > limit) {
        const uint32_t r22a = r22 & ~0xFu;
        ctx.r3.u64 = b_begin;
        ctx.r4.u64 = b_end;
        ctx.r5.u64 = uint32_t(count);
        ctx.r6.u64 = L64(base, r22a + 0u);
        ctx.r7.u64 = L64(base, r22a + 8u);
#if FH1_CULL_TU4
        ctx.lr = 0x82471098u;
        sub_82E22D08(ctx, base);
        ctx.r3.u64 = L32(base, r31 + 13844u) + off;
        ctx.r4.u64 = uint32_t(limit);
        ctx.lr = 0x824710A8u;
        sub_82E1E268(ctx, base);
#else
        ctx.lr = 0x82440F90u;
        __imp__sub_82D60780(ctx, base);
        ctx.r3.u64 = L32(base, r31 + 13844u) + off;
        ctx.r4.u64 = uint32_t(limit);
        ctx.lr = 0x82440FA0u;
        __imp__sub_82D5BE58(ctx, base);
#endif
      }
      n_buckets = L32(base, r30 + 144u);
    }
  }

  ctx.r3.u64 = filter_addr;
#if FH1_CULL_TU4
  ctx.lr = 0x824710C0u;
  sub_827E20B8(ctx, base);
#else
  ctx.lr = 0x82440FB8u;
  __imp__sub_82D6E950(ctx, base);
#endif

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

// ---------------------------------------------------------------------------
// 4D. Time-of-day scheduler update with inlined ActualizarEstadoHorario
//     and 8-ahead software prefetch over pointer array [8676..8680)
//     Base: sub_82D0BAE0  |  TU4: sub_82DCD8D0
// ---------------------------------------------------------------------------
inline uint32_t EnHorarioLocal(const uint8_t* base, uint32_t obj, uint32_t off, double t) {
  const uint32_t a = obj + off;
  if (L8(base, a + 10u) == 0u) [[likely]] {
    return 1u;
  }
  const int32_t s0 = int32_t(L32(base, a + 0u)) * 3600 + int32_t(L32(base, a + 4u)) * 60 + int32_t(L8(base, a + 8u));
  const double start = double(float(double(int64_t(s0))));
  const int32_t s1 = int32_t(L32(base, a + 12u)) * 3600 + int32_t(L32(base, a + 16u)) * 60 + int32_t(L8(base, a + 20u));
  const double end = double(float(double(int64_t(s1))));
  if (start < end) {
    return (t > start && t < end) ? 1u : 0u;
  }
  if (t > start) return 1u;
  return (t < end) ? 1u : 0u;
}

inline void ActualizarSistemaHorario(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
#if FH1_CULL_TU4
    __imp__sub_82DCD8D0(ctx, base);
#else
    __imp__sub_82D0BAE0(ctx, base);
#endif
    return;
  }
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t r30 = ctx.r3.u32;
  const double f31 = ctx.f1.f64;

  const uint32_t frame_r1 = orig_r1 - 128u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;

  if (L8(base, r30 + 8664u) != 0u) [[unlikely]] {
    ctx.r3.u64 = r30;
    ctx.r4.u64 = 1u;
#if FH1_CULL_TU4
    ctx.lr = 0x82DCD908u;
    sub_82DC9958(ctx, base);
    ctx.r3.u64 = r30;
    ctx.r4.u64 = r30 + 8632u;
    ctx.r5.u64 = L32(base, r30 + 8660u);
    ctx.r6.u64 = 1u;
    ctx.lr = 0x82DCD91Cu;
    sub_82DCC748(ctx, base);
#else
    ctx.lr = 0x82D0BB14u;
    __imp__sub_82D07B68(ctx, base);
    ctx.r3.u64 = r30;
    ctx.r4.u64 = r30 + 8632u;
    ctx.r5.u64 = L32(base, r30 + 8660u);
    ctx.r6.u64 = 1u;
    ctx.lr = 0x82D0BB28u;
    __imp__sub_82D0A958(ctx, base);
#endif
    E8(base, r30 + 8664u, 0u);
  }

  Ef32(base, r30 + 8152u, float(f31));

#if FH1_CULL_TU4
  // TU4 added an extra dt == 0.0f pass over the list at r30 + 8036.
  if (f31 == 0.0) [[unlikely]] {
    uint32_t sentinel = L32(base, r30 + 8036u);
    uint32_t node = L32(base, sentinel + 0u);
    E32(base, frame_r1 + 80u, node);
    while (node != sentinel) {
      const uint32_t item = L32(base, node + 40u);
      if (item != 0u) {
        const int32_t a = int32_t(L32(base, item + 80u) - L32(base, item + 76u)) >> 2;
        const int32_t b = int32_t(L32(base, item + 64u) - L32(base, item + 60u)) >> 2;
        const int32_t c = int32_t(L32(base, item + 56u));
        if (a + b + c != 0) {
          ctx.r3.u64 = item;
          ctx.lr = 0x82DCD988u;
          sub_82DC67E8(ctx, base);
        }
      }
      ctx.r3.u64 = frame_r1 + 80u;
      ctx.lr = 0x82DCD990u;
      sub_82C953F8(ctx, base);
      sentinel = L32(base, r30 + 8036u);
      node = L32(base, frame_r1 + 80u);
    }
  }
#endif

  if (f31 > 0.0) [[likely]] {
    const float accum = float(f31 + double(Lf32(base, r30 + 8744u)));
    Ef32(base, r30 + 8744u, accum);

    uint32_t ptr = L32(base, r30 + 8676u);
    uint32_t end = L32(base, r30 + 8680u);
    double tod = double(Lf32(base, r30 + 8624u));

    while (ptr != end) {
      if (ptr + 32u < end) {
        const uint32_t next_obj = L32(base, ptr + 32u);
        if (next_obj != 0u) {
          __builtin_prefetch(Hp(base, next_obj + 96u), 0, 1);
        }
      }
      const uint32_t obj = L32(base, ptr);
      ptr += 4u;
      if (L8(base, obj + 108u) == 0u) [[likely]] {
        continue;
      }
      uint32_t p = L32(base, obj + 96u);
      uint32_t activo;
      if (p != 0u) {
        activo = EnHorarioLocal(base, p, 280u, tod);
      } else {
        p = L32(base, obj + 100u);
        if (p == 0u) {
          continue;
        }
        activo = EnHorarioLocal(base, p, 48u, tod);
      }
      const uint8_t estado = L8(base, obj + 109u);
      if (activo == 0u && estado != 0u) [[unlikely]] {
        const uint32_t sub_r1 = frame_r1 - 96u;
        E32(base, sub_r1, frame_r1);
        ctx.r1.u32 = sub_r1;
        ctx.r3.u64 = obj;
#if FH1_CULL_TU4
        ctx.lr = 0x82DC67B0u;
        sub_82DC2330(ctx, base);
#else
        ctx.lr = 0x82D04C60u;
        __imp__sub_82D004E0(ctx, base);
#endif
        ctx.r1.u32 = frame_r1;
        end = L32(base, r30 + 8680u);
        tod = double(Lf32(base, r30 + 8624u));
      } else if (activo != 0u && estado == 0u) [[unlikely]] {
        const uint32_t sub_r1 = frame_r1 - 96u;
        E32(base, sub_r1, frame_r1);
        ctx.r1.u32 = sub_r1;
        ctx.r3.u64 = obj;
#if FH1_CULL_TU4
        ctx.lr = 0x82DC67D0u;
        sub_82DC5600(ctx, base);
#else
        ctx.lr = 0x82D04C80u;
        __imp__sub_82D03AB0(ctx, base);
#endif
        ctx.r1.u32 = frame_r1;
        end = L32(base, r30 + 8680u);
        tod = double(Lf32(base, r30 + 8624u));
      }
    }

    // Second loop: active list at r30 + 8036.
    uint32_t sentinel = L32(base, r30 + 8036u);
    uint32_t node = L32(base, sentinel + 0u);
    E32(base, frame_r1 + 80u, node);
    while (node != sentinel) {
      const uint32_t item = L32(base, node + 40u);
      if (item != 0u) {
        const int32_t a = int32_t(L32(base, item + 80u) - L32(base, item + 76u)) >> 2;
        const int32_t b = int32_t(L32(base, item + 64u) - L32(base, item + 60u)) >> 2;
        const int32_t c = int32_t(L32(base, item + 56u));
        ctx.r3.u64 = item;
        ctx.f1.f64 = f31;
        if (a + b + c != 0) {
          ActualizarParticulas(ctx, base);
          ctx.r3.u64 = item;
#if FH1_CULL_TU4
          ctx.lr = 0x82DCDA38u;
          sub_82DC67E8(ctx, base);
#else
          ctx.lr = 0x82D0BBD4u;
          __imp__sub_82D04C98(ctx, base);
#endif
        } else {
          ctx.r5.u64 = 0u;
#if FH1_CULL_TU4
          ctx.lr = 0x82DCDA44u;
          sub_824128D0(ctx, base);
#else
          ctx.lr = 0x82D0BBE0u;
          __imp__sub_823E2940(ctx, base);
#endif
        }
      }
      ctx.r3.u64 = frame_r1 + 80u;
#if FH1_CULL_TU4
      ctx.lr = 0x82DCDA4Cu;
      sub_82C953F8(ctx, base);
#else
      ctx.lr = 0x82D0BBE8u;
      __imp__sub_82CD08C8(ctx, base);
#endif
      sentinel = L32(base, r30 + 8036u);
      node = L32(base, frame_r1 + 80u);
    }
  }

  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

#endif  // FH1_CULL_NATIVO_HOST_TEST

// ---------------------------------------------------------------------------
// Batch 8A: Bit-exact Cody-Waite sincosf (Base sub_82E2D5A8 / TU4 sub_82EEF5B8)
// ---------------------------------------------------------------------------
inline double DFromBits(uint64_t u) {
  double d;
  std::memcpy(&d, &u, sizeof(d));
  return d;
}
inline uint64_t BitsFromD(double d) {
  uint64_t u;
  std::memcpy(&u, &d, sizeof(u));
  return u;
}

inline void SincosF(PPCContext& ctx, uint8_t* base) {
  const double x = ctx.f1.f64;
  const uint64_t ax_bits = BitsFromD(x) & ~UINT64_C(0x8000000000000000);
  const double ax = DFromBits(ax_bits);
  const double sign = (x >= 0.0) ? 1.0 : -1.0;

  const double kInvPi = DFromBits(UINT64_C(0x3FD45F306DC9C883));
  const double kPiHi  = DFromBits(UINT64_C(0x400921FB54400000));
  const double kPiLo  = DFromBits(UINT64_C(0x3DE0B4611A600000));
  const double kC9    = DFromBits(UINT64_C(0x3CE880FF6993DF95));
  const double kC8    = DFromBits(UINT64_C(0xBD6AE420DC08499C));
  const double kC7    = DFromBits(UINT64_C(0x3DE6123C686AD430));
  const double kC6    = DFromBits(UINT64_C(0xBE5AE6454B5DC0AB));
  const double kC5    = DFromBits(UINT64_C(0x3EC71DE3A524F063));
  const double kC4    = DFromBits(UINT64_C(0xBF2A01A01A013E1A));
  const double kC3    = DFromBits(UINT64_C(0x3F811111111110B0));
  const double kC2    = DFromBits(UINT64_C(0xBFC5555555555555));
  const double kLimit = DFromBits(UINT64_C(0x41AA39DE00000000));
  const double kNan   = DFromBits(UINT64_C(0xFFF8000000000000));

  const double n = double(rex::ppc::fctid(kInvPi * ax));
  const double nh = n - 0.5;
  double us = -std::fma(kPiHi, n, -ax);
  double uc = -std::fma(kPiHi, nh, -ax);
  const int64_t odd = rex::ppc::fctidz(n) & 1;
  us = -std::fma(kPiLo, n, -us);
  uc = -std::fma(kPiLo, nh, -uc);

  const double us2 = us * us;
  const double uc2 = uc * uc;

  double ps = std::fma(kC9, us2, kC8);
  double pc = std::fma(kC9, uc2, kC8);
  ps = std::fma(ps, us2, kC7);
  pc = std::fma(pc, uc2, kC7);
  ps = std::fma(ps, us2, kC6);
  pc = std::fma(pc, uc2, kC6);
  ps = std::fma(ps, us2, kC5);
  pc = std::fma(pc, uc2, kC5);
  ps = std::fma(ps, us2, kC4);
  pc = std::fma(pc, uc2, kC4);
  ps = std::fma(ps, us2, kC3);
  pc = std::fma(pc, uc2, kC3);
  ps = std::fma(ps, us2, kC2);
  pc = std::fma(pc, uc2, kC2);

  double s = (1.0 + ps * us2) * us;
  double c = (1.0 + pc * uc2) * uc;
  if (odd != 0) {
    s = -s;
    c = -c;
  }
  s *= sign;

  const double over = ax - kLimit;
  const double res_c = (over >= 0.0) ? kNan : c;
  double res_s = (over >= 0.0) ? kNan : s;
  if (ax_bits == 0) {
    res_s = x;
  }
  Ef32(base, ctx.r4.u32, float(res_s));
  Ef32(base, ctx.r5.u32, float(res_c));
}

// ---------------------------------------------------------------------------
// Batch 8B: FMOD DSPLowPassSimple::readInternal
//           Base: sub_82FCEAB0  |  TU4: sub_8308FBA8
// ---------------------------------------------------------------------------
inline float Lf32Raw(const uint8_t* p) {
  uint32_t u;
  std::memcpy(&u, p, 4);
  u = __builtin_bswap32(u);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void Ef32Raw(uint8_t* p, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u = __builtin_bswap32(u);
  std::memcpy(p, &u, 4);
}
#if defined(__aarch64__)
inline float32x4_t LoadBe4(const uint8_t* p) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
}
inline void StoreBe4(uint8_t* p, float32x4_t v) {
  vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v)));
}
inline float32x2_t LoadBe2(const uint8_t* p) {
  return vreinterpret_f32_u8(vrev32_u8(vld1_u8(p)));
}
inline void StoreBe2(uint8_t* p, float32x2_t v) {
  vst1_u8(p, vrev32_u8(vreinterpret_u8_f32(v)));
}
#endif

template <typename UpdateCoeffFn>
inline void DspLowPassSimpleCore(PPCContext& ctx, uint8_t* base, uint32_t dither_addr,
                                 UpdateCoeffFn&& update_coeff) {
  const uint32_t self = ctx.r3.u32;
  const uint32_t inbuf = ctx.r4.u32;
  const uint32_t outbuf = ctx.r5.u32;
  const uint32_t length = ctx.r6.u32;
  const int32_t channels = ctx.r7.s32;

  if (inbuf == 0u) {
    ctx.r3.s64 = 0;
    return;
  }

  const float target_cutoff = Lf32(base, self + 316u);
  const float cur_cutoff = Lf32(base, self + 312u);
  if (!(cur_cutoff == target_cutoff)) {
    Ef32(base, self + 312u, target_cutoff);
    update_coeff(self);
  }

  const float a = Lf32(base, self + 448u);
  const uint16_t mask = L16(base, self + 36u);
  const uint32_t ch_mask = (uint32_t(channels) & 0x20u) ? ~0u : ((1u << (uint32_t(channels) & 0x3Fu)) - 1u);

  if (a == 1.0f || (mask & ch_mask) == 0u) {
    const uint32_t bytes = uint32_t(int32_t(length) * channels) << 2;
    if (bytes && inbuf != outbuf) {
      std::memmove(Hp(base, outbuf), Hp(base, inbuf), bytes);
    }
    ctx.r3.s64 = 0;
    return;
  }

  if (a == 0.0f) {
    const uint32_t bytes = uint32_t(int32_t(length) * channels) << 2;
    if (bytes) {
      std::memset(Hp(base, outbuf), 0, bytes);
    }
    if (channels > 0) {
      std::memset(Hp(base, self + 320u), 0, size_t(channels) * 8u);
    }
    ctx.r3.s64 = 0;
    return;
  }

  const float b = Lf32(base, self + 452u);
  const uint8_t* in_p = Hp(base, inbuf);
  uint8_t* out_p = Hp(base, outbuf);

  if (channels == 1 && (mask & 1u) == 1u) {
    float s0 = Lf32(base, self + 320u);
    float s1 = Lf32(base, self + 324u);
    if (length != 0u) {
      float d = Lf32(base, dither_addr);
      for (uint32_t i = 0; i < length; ++i) {
        const float x = Lf32Raw(in_p + i * 4u) + d;
        d = -d;
        s0 = std::fmaf(x, a, b * s0);
        s1 = std::fmaf(b, s1, a * s0);
        Ef32Raw(out_p + i * 4u, s1);
      }
      Ef32(base, dither_addr, d);
    }
    Ef32(base, self + 320u, s0);
    Ef32(base, self + 324u, s1);
    ctx.r3.s64 = 0;
    return;
  }

  if (channels == 2 && (mask & 3u) == 3u) {
    float s0_0 = Lf32(base, self + 320u);
    float s1_0 = Lf32(base, self + 324u);
    float s0_1 = Lf32(base, self + 328u);
    float s1_1 = Lf32(base, self + 332u);
    if (length != 0u) {
      float d = Lf32(base, dither_addr);
#if defined(__aarch64__)
      float32x2_t vs0 = {s0_0, s0_1};
      float32x2_t vs1 = {s1_0, s1_1};
      for (uint32_t i = 0; i < length; ++i) {
        const float32x2_t x = vadd_f32(LoadBe2(in_p + i * 8u), vdup_n_f32(d));
        d = -d;
        vs0 = vfma_n_f32(vmul_n_f32(vs0, b), x, a);
        vs1 = vfma_n_f32(vmul_n_f32(vs0, a), vs1, b);
        StoreBe2(out_p + i * 8u, vs1);
      }
      s0_0 = vget_lane_f32(vs0, 0);
      s0_1 = vget_lane_f32(vs0, 1);
      s1_0 = vget_lane_f32(vs1, 0);
      s1_1 = vget_lane_f32(vs1, 1);
#else
      for (uint32_t i = 0; i < length; ++i) {
        const float x0 = Lf32Raw(in_p + i * 8u) + d;
        const float x1 = Lf32Raw(in_p + i * 8u + 4u) + d;
        d = -d;
        s0_0 = std::fmaf(x0, a, b * s0_0);
        s0_1 = std::fmaf(x1, a, b * s0_1);
        s1_0 = std::fmaf(b, s1_0, a * s0_0);
        s1_1 = std::fmaf(b, s1_1, a * s0_1);
        Ef32Raw(out_p + i * 8u, s1_0);
        Ef32Raw(out_p + i * 8u + 4u, s1_1);
      }
#endif
      Ef32(base, dither_addr, d);
    }
    Ef32(base, self + 320u, s0_0);
    Ef32(base, self + 324u, s1_0);
    Ef32(base, self + 328u, s0_1);
    Ef32(base, self + 332u, s1_1);
    ctx.r3.s64 = 0;
    return;
  }

  if (channels == 6 && (mask & 0x3Fu) == 0x3Fu) {
    float s0[6], s1[6];
    for (int c = 0; c < 6; ++c) {
      s0[c] = Lf32(base, self + 320u + uint32_t(c) * 8u);
      s1[c] = Lf32(base, self + 324u + uint32_t(c) * 8u);
    }
    if (length != 0u) {
      float d = Lf32(base, dither_addr);
#if defined(__aarch64__)
      float32x4_t vs0_lo = {s0[0], s0[1], s0[2], s0[3]};
      float32x4_t vs1_lo = {s1[0], s1[1], s1[2], s1[3]};
      float32x2_t vs0_hi = {s0[4], s0[5]};
      float32x2_t vs1_hi = {s1[4], s1[5]};
      for (uint32_t i = 0; i < length; ++i) {
        const uint8_t* ip = in_p + i * 24u;
        uint8_t* op = out_p + i * 24u;
        const float32x4_t x_lo = vaddq_f32(LoadBe4(ip), vdupq_n_f32(d));
        const float32x2_t x_hi = vadd_f32(LoadBe2(ip + 16u), vdup_n_f32(d));
        d = -d;
        vs0_lo = vfmaq_n_f32(vmulq_n_f32(vs0_lo, b), x_lo, a);
        vs0_hi = vfma_n_f32(vmul_n_f32(vs0_hi, b), x_hi, a);
        vs1_lo = vfmaq_n_f32(vmulq_n_f32(vs0_lo, a), vs1_lo, b);
        vs1_hi = vfma_n_f32(vmul_n_f32(vs0_hi, a), vs1_hi, b);
        StoreBe4(op, vs1_lo);
        StoreBe2(op + 16u, vs1_hi);
      }
      vst1q_f32(s0, vs0_lo);
      vst1q_f32(s1, vs1_lo);
      vst1_f32(s0 + 4, vs0_hi);
      vst1_f32(s1 + 4, vs1_hi);
#else
      for (uint32_t i = 0; i < length; ++i) {
        const uint8_t* ip = in_p + i * 24u;
        uint8_t* op = out_p + i * 24u;
        const float dd = d;
        d = -d;
        for (int c = 0; c < 6; ++c) {
          const float x = Lf32Raw(ip + c * 4) + dd;
          s0[c] = std::fmaf(x, a, b * s0[c]);
          s1[c] = std::fmaf(b, s1[c], a * s0[c]);
          Ef32Raw(op + c * 4, s1[c]);
        }
      }
#endif
      Ef32(base, dither_addr, d);
    }
    for (int c = 0; c < 6; ++c) {
      Ef32(base, self + 320u + uint32_t(c) * 8u, s0[c]);
      Ef32(base, self + 324u + uint32_t(c) * 8u, s1[c]);
    }
    ctx.r3.s64 = 0;
    return;
  }

  if (channels == 8 && (mask & 0xFFu) == 0xFFu) {
    float s0[8], s1[8];
    for (int c = 0; c < 8; ++c) {
      s0[c] = Lf32(base, self + 320u + uint32_t(c) * 8u);
      s1[c] = Lf32(base, self + 324u + uint32_t(c) * 8u);
    }
    if (length != 0u) {
      float d = Lf32(base, dither_addr);
#if defined(__aarch64__)
      float32x4_t vs0_0 = vld1q_f32(s0);
      float32x4_t vs1_0 = vld1q_f32(s1);
      float32x4_t vs0_1 = vld1q_f32(s0 + 4);
      float32x4_t vs1_1 = vld1q_f32(s1 + 4);
      for (uint32_t i = 0; i < length; ++i) {
        const uint8_t* ip = in_p + i * 32u;
        uint8_t* op = out_p + i * 32u;
        const float32x4_t vd = vdupq_n_f32(d);
        const float32x4_t x0 = vaddq_f32(LoadBe4(ip), vd);
        const float32x4_t x1 = vaddq_f32(LoadBe4(ip + 16u), vd);
        d = -d;
        vs0_0 = vfmaq_n_f32(vmulq_n_f32(vs0_0, b), x0, a);
        vs0_1 = vfmaq_n_f32(vmulq_n_f32(vs0_1, b), x1, a);
        vs1_0 = vfmaq_n_f32(vmulq_n_f32(vs0_0, a), vs1_0, b);
        vs1_1 = vfmaq_n_f32(vmulq_n_f32(vs0_1, a), vs1_1, b);
        StoreBe4(op, vs1_0);
        StoreBe4(op + 16u, vs1_1);
      }
      vst1q_f32(s0, vs0_0);
      vst1q_f32(s1, vs1_0);
      vst1q_f32(s0 + 4, vs0_1);
      vst1q_f32(s1 + 4, vs1_1);
#else
      for (uint32_t i = 0; i < length; ++i) {
        const uint8_t* ip = in_p + i * 32u;
        uint8_t* op = out_p + i * 32u;
        const float dd = d;
        d = -d;
        for (int c = 0; c < 8; ++c) {
          const float x = Lf32Raw(ip + c * 4) + dd;
          s0[c] = std::fmaf(x, a, b * s0[c]);
          s1[c] = std::fmaf(b, s1[c], a * s0[c]);
          Ef32Raw(op + c * 4, s1[c]);
        }
      }
#endif
      Ef32(base, dither_addr, d);
    }
    for (int c = 0; c < 8; ++c) {
      Ef32(base, self + 320u + uint32_t(c) * 8u, s0[c]);
      Ef32(base, self + 324u + uint32_t(c) * 8u, s1[c]);
    }
    ctx.r3.s64 = 0;
    return;
  }

  // General N-channel / partial-mask fallback (exact match with loc_82FCEFDC).
  if (channels > 0) {
    float d = Lf32(base, dither_addr);
    const uint32_t stride = uint32_t(channels) * 4u;
    uint32_t bit = 1u;
    for (int32_t c = 0; c < channels; ++c) {
      const uint8_t* ip = in_p + uint32_t(c) * 4u;
      uint8_t* op = out_p + uint32_t(c) * 4u;
      if ((mask & bit) == 0u) {
        for (uint32_t i = 0; i < length; ++i) {
          std::memcpy(op + i * stride, ip + i * stride, 4);
        }
      } else {
        float s0 = Lf32(base, self + 320u + uint32_t(c) * 8u);
        float s1 = Lf32(base, self + 324u + uint32_t(c) * 8u);
        for (uint32_t i = 0; i < length; ++i) {
          const float x = Lf32Raw(ip + i * stride) + d;
          d = -d;
          s0 = std::fmaf(x, a, b * s0);
          s1 = std::fmaf(b, s1, a * s0);
          Ef32Raw(op + i * stride, s1);
        }
        Ef32(base, self + 320u + uint32_t(c) * 8u, s0);
        Ef32(base, self + 324u + uint32_t(c) * 8u, s1);
      }
      bit = (bit << 1) | (bit >> 31);
    }
    Ef32(base, dither_addr, d);
  }
  ctx.r3.s64 = 0;
}

// ---------------------------------------------------------------------------
// Batch 8C: Audio soft-clipper / waveshaper
//           Base: sub_82F44C40  |  TU4: sub_83005CD0
// ---------------------------------------------------------------------------
template <typename ExpFn>
inline void AudioSoftClipperCore(PPCContext& ctx, uint8_t* base, ExpFn&& exp_fn) {
  const uint32_t in_ptrs = ctx.r3.u32;
  const uint32_t out_ptrs = ctx.r4.u32;
  const uint32_t length = ctx.r5.u32;
  const int32_t channels = ctx.r7.s32;
  const float f1_in = float(ctx.f1.f64);
  const float f2_in = float(ctx.f2.f64);
  const float f3_in = float(ctx.f3.f64);
  const float f4_in = float(ctx.f4.f64);

  const float kLn10Over20 = float(DFromBits(UINT64_C(0x3FBD791C60000000)));
  const float k001 = float(DFromBits(UINT64_C(0x3F847AE140000000)));

  const float g1 = exp_fn(f1_in * kLn10Over20);
  const float g4 = exp_fn(f4_in * kLn10Over20);
  const float g2 = exp_fn((f2_in * 4.0f) * kLn10Over20);

  const float wet_mix = f3_in * k001;
  const float dry_mix = 1.0f - wet_mix;
  const float k_drive = g2 * g1;
  const float k_wet = wet_mix * g4;
  const float k_dry = dry_mix * g4;

  if (channels <= 0 || length == 0u) {
    return;
  }

  const uint32_t vec_iters = ((length - 1u) >> 2) + 1u;
  for (int32_t ch = 0; ch < channels; ++ch) {
    const uint32_t ip_addr = L32(base, in_ptrs + uint32_t(ch) * 4u) & ~0xFu;
    const uint32_t op_addr = L32(base, out_ptrs + uint32_t(ch) * 4u) & ~0xFu;
    const uint8_t* ip = Hp(base, ip_addr);
    uint8_t* op = Hp(base, op_addr);
#if defined(__aarch64__)
    const float32x4_t v_drive = vdupq_n_f32(k_drive);
    const float32x4_t v_dry = vdupq_n_f32(k_dry);
    const float32x4_t v_wet = vdupq_n_f32(k_wet);
    const float32x4_t v_one = vdupq_n_f32(1.0f);
    for (uint32_t i = 0; i < vec_iters; ++i) {
      const float32x4_t x = LoadBe4(ip + i * 16u);
      const float32x4_t v13 = vmulq_f32(x, v_drive);
      const float32x4_t v6 = vmulq_f32(x, v_dry);
      const float32x4_t ax = vabsq_f32(v13);
      const float32x4_t num = vmulq_f32(v13, vaddq_f32(ax, v_one));
      const float32x4_t den = vfmaq_f32(v_one, v13, v13);
      const float32x4_t wet = vdivq_f32(num, den);
      const float32x4_t res = vfmaq_f32(v6, v_wet, wet);
      StoreBe4(op + i * 16u, res);
    }
#else
    for (uint32_t i = 0; i < vec_iters * 4u; ++i) {
      const float x = Lf32Raw(ip + i * 4u);
      const float v13 = x * k_drive;
      const float v6 = x * k_dry;
      const float ax = std::fabs(v13);
      const float den = std::fmaf(v13, v13, 1.0f);
      const float wet = v13 * ((ax + 1.0f) * (1.0f / den));
      const float res = std::fmaf(k_wet, wet, v6);
      Ef32Raw(op + i * 4u, res);
    }
#endif
  }
}

// ---------------------------------------------------------------------------
// Batch 8D: View-projection depth sort prep
//           Base: sub_82E5F908  |  TU4: sub_82F21568
// ---------------------------------------------------------------------------
inline void DepthSortPrepLoop(uint8_t* base, uint32_t self) {
  const uint32_t arr = L32(base, self + 144u);
  const uint32_t count = L32(base, self + 152u);
  for (uint32_t i = 0; i < count; ++i) {
    if (i + 2u < count) {
      const uint32_t p_next = L32(base, arr + (i + 2u) * 4u);
      __builtin_prefetch(Hp(base, p_next), 0, 1);
    }
    const uint32_t ptr_elem = L32(base, arr + i * 4u);
    const uint32_t elem = L32(base, ptr_elem);
    const uint32_t mat_obj = L32(base, elem + 92u);
    const uint32_t vec_ea = (elem + 64u) & ~0xFu;
    const uint32_t m1_ea = (mat_obj + 32u) & ~0xFu;
    const uint32_t m2_ea = (mat_obj + 160u) & ~0xFu;

#if defined(__aarch64__)
    const float32x4_t v = LoadBe4(Hp(base, vec_ea));
    const float32x4_t r0 = LoadBe4(Hp(base, m1_ea));
    const float32x4_t r1 = LoadBe4(Hp(base, ((mat_obj + 48u) & ~0xFu)));
    const float32x4_t r2 = LoadBe4(Hp(base, ((mat_obj + 64u) & ~0xFu)));
    const float32x4_t r3 = LoadBe4(Hp(base, ((mat_obj + 80u) & ~0xFu)));
    float32x4_t t = vmulq_laneq_f32(r0, v, 0);
    t = vfmaq_laneq_f32(t, r1, v, 1);
    t = vfmaq_laneq_f32(t, r2, v, 2);
    t = vfmaq_laneq_f32(t, r3, v, 3);

    const float m0z = Lf32Raw(Hp(base, m2_ea + 8u));
    const float m1z = Lf32Raw(Hp(base, ((mat_obj + 176u) & ~0xFu) + 8u));
    const float m2z = Lf32Raw(Hp(base, ((mat_obj + 192u) & ~0xFu) + 8u));
    const float m3z = Lf32Raw(Hp(base, ((mat_obj + 208u) & ~0xFu) + 8u));
    float z = vgetq_lane_f32(t, 0) * m0z;
    z = std::fmaf(vgetq_lane_f32(t, 1), m1z, z);
    z = std::fmaf(vgetq_lane_f32(t, 2), m2z, z);
    z = std::fmaf(vgetq_lane_f32(t, 3), m3z, z);
    Ef32(base, elem + 80u, z);
#else
    const float vx = Lf32Raw(Hp(base, vec_ea + 0u));
    const float vy = Lf32Raw(Hp(base, vec_ea + 4u));
    const float vz = Lf32Raw(Hp(base, vec_ea + 8u));
    const float vw = Lf32Raw(Hp(base, vec_ea + 12u));
    const uint32_t m1_0 = m1_ea;
    const uint32_t m1_1 = (mat_obj + 48u) & ~0xFu;
    const uint32_t m1_2 = (mat_obj + 64u) & ~0xFu;
    const uint32_t m1_3 = (mat_obj + 80u) & ~0xFu;
    float t[4];
    for (int lane = 0; lane < 4; ++lane) {
      const uint32_t lo = uint32_t(lane) * 4u;
      float acc = vx * Lf32Raw(Hp(base, m1_0 + lo));
      acc = std::fmaf(vy, Lf32Raw(Hp(base, m1_1 + lo)), acc);
      acc = std::fmaf(vz, Lf32Raw(Hp(base, m1_2 + lo)), acc);
      acc = std::fmaf(vw, Lf32Raw(Hp(base, m1_3 + lo)), acc);
      t[lane] = acc;
    }
    const float m0z = Lf32Raw(Hp(base, m2_ea + 8u));
    const float m1z = Lf32Raw(Hp(base, ((mat_obj + 176u) & ~0xFu) + 8u));
    const float m2z = Lf32Raw(Hp(base, ((mat_obj + 192u) & ~0xFu) + 8u));
    const float m3z = Lf32Raw(Hp(base, ((mat_obj + 208u) & ~0xFu) + 8u));
    float z = t[0] * m0z;
    z = std::fmaf(t[1], m1z, z);
    z = std::fmaf(t[2], m2z, z);
    z = std::fmaf(t[3], m3z, z);
    Ef32(base, elem + 80u, z);
#endif
  }
}

#ifndef FH1_CULL_NATIVO_HOST_TEST
inline void DspLowPassSimple(PPCContext& ctx, uint8_t* base) {
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
#if FH1_CULL_TU4
  constexpr uint32_t kDitherAddr = 0x833ACBC8u;
  DspLowPassSimpleCore(ctx, base, kDitherAddr, [&](uint32_t self) {
    const uint32_t frame_r1 = orig_r1 - 128u;
    E32(base, frame_r1, orig_r1);
    ctx.r1.u32 = frame_r1;
    ctx.r3.u64 = self;
    ctx.lr = 0x8308FBECu;
    sub_8308FAD8(ctx, base);
    ctx.r1.u32 = orig_r1;
  });
#else
  constexpr uint32_t kDitherAddr = 0x832C10D8u;
  DspLowPassSimpleCore(ctx, base, kDitherAddr, [&](uint32_t self) {
    const uint32_t frame_r1 = orig_r1 - 128u;
    E32(base, frame_r1, orig_r1);
    ctx.r1.u32 = frame_r1;
    ctx.r3.u64 = self;
    ctx.lr = 0x82FCEAF4u;
    __imp__sub_82FCE9E0(ctx, base);
    ctx.r1.u32 = orig_r1;
  });
#endif
  ctx.lr = orig_lr;
}

inline void AudioSoftClipper(PPCContext& ctx, uint8_t* base) {
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t frame_r1 = orig_r1 - 128u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;
  AudioSoftClipperCore(ctx, base, [&](float x) -> float {
    ctx.f1.f64 = double(x);
#if FH1_CULL_TU4
    ctx.lr = 0x83005D10u;
    sub_824193F8(ctx, base);
#else
    ctx.lr = 0x82F44C80u;
    __imp__sub_823E9348(ctx, base);
#endif
    return float(ctx.f1.f64);
  });
  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}

inline void DepthSortPrep(PPCContext& ctx, uint8_t* base) {
  const uint32_t orig_r1 = ctx.r1.u32;
  const uint64_t orig_lr = ctx.lr;
  const uint32_t self = ctx.r4.u32;
  DepthSortPrepLoop(base, self);
  const uint32_t frame_r1 = orig_r1 - 128u;
  E32(base, frame_r1, orig_r1);
  ctx.r1.u32 = frame_r1;
  ctx.r3.u64 = L32(base, self + 144u);
  ctx.r4.u64 = L32(base, self + 152u);
  ctx.r5.u64 = 4u;
#if FH1_CULL_TU4
  ctx.r6.u64 = 0x82F1E0F8u;
  ctx.lr = 0x82F21694u;
  sub_8249A5E8(ctx, base);
#else
  ctx.r6.u64 = 0x82E5C4D0u;
  ctx.lr = 0x82E5FA34u;
  __imp__sub_8246AD60(ctx, base);
#endif
  ctx.r3.s64 = 1;
  ctx.r1.u32 = orig_r1;
  ctx.lr = orig_lr;
}
#endif

}  // namespace fh1::cull_nativo
