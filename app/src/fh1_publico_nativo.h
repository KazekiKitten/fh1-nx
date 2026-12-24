// FH1-nx: the trackside crowd's shadow blobs, the first loop of sub_82E08A00 (TU4 sub_82ECAB38, the same code).
//
// Every frame, for every crowd block in range, the loop unpacks each 12-byte person, tests the distance, whether the
// person faces the camera and the frustum, and appends the survivors' foot positions to a list of 1,250. At a race
// start it is about half of that thread's time (82E217A0 / TU4 82EE37A0: 7 to 9 ms of CPU a frame).
//
// The generated function stays: it calls sub_82441048 for the block's own box right before the loop, and skips the loop
// when that returns 0. So that hook knows the call by its return address, runs this loop and returns 0.
//
// Why it is cheaper: a person's heading is one byte, so its sine and cosine come from a table filled by the game's own
// functions, and the six frustum planes choose their box corner once a block instead of once a person. The arithmetic is
// the generated code's, operation by operation; a product of two floats is exact in double, so fma changes nothing there.
#pragma once

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fh1_d3d_registros_nativo.h"

extern "C" REX_FUNC(__imp__sub_823FEC10);  // cos
extern "C" REX_FUNC(sub_823F0E78);         // sin

namespace fh1::publico {

using d3d_registros::E32;
using d3d_registros::Hp;
using d3d_registros::L16;
using d3d_registros::L32;
using d3d_registros::Lf32Raw;
using d3d_registros::UnaRegion;

inline void Ef(uint8_t* base, uint32_t a, float f) { E32(base, a, std::bit_cast<uint32_t>(f)); }

struct Rumbos {
  std::atomic<bool> lista{false};
  float seno[256], coseno[256];
};
inline Rumbos g_rumbos;

// The game's own sine and cosine of the 256 headings sub_82DF77A0 can return. f1 is free: the caller's call clobbers it.
[[gnu::noinline]] inline void LlenarRumbos(PPCContext& ctx, uint8_t* base) {
  const float inv255 = std::bit_cast<float>(0x3B808081u), dos_pi = std::bit_cast<float>(0x40C90FDBu);
  for (int k = 0; k < 256; ++k) {
    const float a = float(k) * inv255;
    const double rumbo = double(a * dos_pi);
    ctx.f1.f64 = rumbo;
    __imp__sub_823FEC10(ctx, base);
    g_rumbos.coseno[k] = float(ctx.f1.f64);
    ctx.f1.f64 = rumbo;
    sub_823F0E78(ctx, base);
    g_rumbos.seno[k] = float(ctx.f1.f64);
  }
  g_rumbos.lista.store(true, std::memory_order_release);
}

// ctx as sub_82E08A00 has it at 82E08BAC. false: nothing done, the generated loop has to run.
inline bool RecorrerSombras(PPCContext& ctx, uint8_t* base) {
  const uint32_t modelos = ctx.r29.u32, vista = ctx.r3.u32, marco = ctx.r1.u32;
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] return false;
  // A generator run that kept these in locals would leave ctx without them.
  if (ctx.r27.u32 != vista || ctx.r16.u32 + 1728u != vista || modelos == 0u) [[unlikely]] return false;
  const uint32_t datos = L32(base, modelos + 124u);
  if (datos == 0u) [[unlikely]] return false;
  const uint32_t n = L32(base, datos + 32u), personas = L32(base, datos + 36u);
  if (n > 0x100000u || !UnaRegion(personas, n * 12u)) [[unlikely]] return false;
  if (n == 0u) return true;
  if (!g_rumbos.lista.load(std::memory_order_acquire)) [[unlikely]] LlenarRumbos(ctx, base);

  // sub_82DF77A0's scale: the block's bounds, in 65535ths.
  const uint32_t minimo = datos & ~0xFu, maximo = (datos + 16u) & ~0xFu;
  const float inv65535 = std::bit_cast<float>(0x37800080u);
  const float min_x = Lf32Raw(base, minimo), min_y = Lf32Raw(base, minimo + 4u), min_z = Lf32Raw(base, minimo + 8u);
  const float lado_x = Lf32Raw(base, maximo) - min_x, lado_y = Lf32Raw(base, maximo + 4u) - min_y,
              lado_z = Lf32Raw(base, maximo + 8u) - min_z;
  const float cam_x = ctx.v124.f32[3], cam_y = ctx.v124.f32[2], cam_z = ctx.v124.f32[1];
  const double cerca = ctx.f27.f64, lejos = ctx.f28.f64;

  // Each plane's corner of the person's box (half width a, height b), as sub_82441048 picks it; two planes a vector.
  const float a = Lf32Raw(base, FH1_ADDR(0x832B9B84u)), b = Lf32Raw(base, FH1_ADDR(0x832B9B88u));
  alignas(16) float ex[3][4] = {}, ey[3][4] = {}, ez[3][4] = {};
  alignas(16) double px[3][2], py[3][2], pz[3][2], pw[3][2];
  for (uint32_t k = 0; k < 6u; ++k) {
    const uint32_t p = (vista & ~0xFu) + k * 16u, v = k / 2u, l = k % 2u;
    const float x = Lf32Raw(base, p), y = Lf32Raw(base, p + 4u), z = Lf32Raw(base, p + 8u);
    ex[v][l] = x >= 0.0f ? -a : a;
    ey[v][l] = y >= 0.0f ? 0.0f : b;
    ez[v][l] = -z >= 0.0f ? a : -a;
    px[v][l] = x, py[v][l] = y, pz[v][l] = z, pw[v][l] = Lf32Raw(base, p + 12u);
  }
  // The dot products are narrowed to float before the test: this is the first double that does not end as 0.
  constexpr double kPositivo = 0x1p-126 - 0x1p-150;

  const uint32_t desvio[2] = {FH1_ADDR(0x834AD420u), FH1_ADDR(0x834ACA60u)};  // by the person's byte 7
  float dx[2], dy[2], dz[2];
  for (int t = 0; t < 2; ++t) {
    dx[t] = Lf32Raw(base, desvio[t]), dy[t] = Lf32Raw(base, desvio[t] + 4u), dz[t] = Lf32Raw(base, desvio[t] + 8u);
  }

  const uint32_t lista = ctx.r25.u32 + 0x40000u - 22064u;
  uint32_t usados = L32(base, lista + 15804u);
  float x = 0.0f, y = 0.0f, z = 0.0f;
  int ultimo_rumbo = -1;
  const uint8_t* p = Hp(base, personas);
  for (uint32_t i = 0; i < n; ++i, p += 12) {
    uint64_t r;
    std::memcpy(&r, p, 8);
    r = __builtin_bswap64(r);
    x = std::fmaf(lado_x, float(int32_t(r >> 48)) * inv65535, min_x);
    y = std::fmaf(lado_y, float(int32_t((r >> 32) & 0xFFFFu)) * inv65535, min_y);
    z = std::fmaf(lado_z, float(int32_t((r >> 16) & 0xFFFFu)) * inv65535, min_z);
    const double vx = cam_x - x, vy = cam_y - y, vz = cam_z - z;
    const double dist = double(float(std::fma(vy, vy, std::fma(vz, vz, vx * vx))));
    if (dist < cerca || dist > lejos) continue;
    const int rumbo = int((r >> 8) & 0xFFu);
    ultimo_rumbo = rumbo;
    const float s = g_rumbos.seno[rumbo], c = g_rumbos.coseno[rumbo];
    if (!(std::fma(double(c), vz, double(s) * vx) >= kPositivo)) continue;

    const simde__m128 x4 = simde_mm_set1_ps(x), y4 = simde_mm_set1_ps(y), z4 = simde_mm_set1_ps(z);
    simde__m128d fuera = simde_mm_setzero_pd();
    for (int v = 0; v < 3; ++v) {
      const simde__m128d qx = simde_mm_cvtps_pd(simde_mm_add_ps(x4, simde_mm_load_ps(ex[v])));
      const simde__m128d qy = simde_mm_cvtps_pd(simde_mm_add_ps(y4, simde_mm_load_ps(ey[v])));
      const simde__m128d qz = simde_mm_cvtps_pd(simde_mm_add_ps(z4, simde_mm_load_ps(ez[v])));
      const simde__m128d xz = simde_mm_fmadd_pd(qz, simde_mm_load_pd(pz[v]), simde_mm_mul_pd(qx, simde_mm_load_pd(px[v])));
      const simde__m128d yw = simde_mm_fmadd_pd(qy, simde_mm_load_pd(py[v]), simde_mm_load_pd(pw[v]));
      fuera = simde_mm_or_pd(fuera, simde_mm_cmpge_pd(simde_mm_add_pd(xz, yw), simde_mm_set1_pd(kPositivo)));
    }
    const simde__m128i cortes = simde_mm_castpd_si128(fuera);
    if (!simde_mm_testz_si128(cortes, cortes)) continue;

    if (int32_t(usados) >= 1250) break;  // full: the generated loop ends here too
    const int t = (r & 0xFFu) != 0u ? 1 : 0;
    const uint32_t sitio = lista + usados * 12u + 804u;
    Ef(base, sitio, x + std::fmaf(c, dx[t], std::fmaf(s, dz[t], 0.0f)));
    Ef(base, sitio + 4u, y + std::fmaf(0.0f, dx[t], std::fmaf(0.0f, dz[t], dy[t])));
    Ef(base, sitio + 8u, z + std::fmaf(-s, dx[t], std::fmaf(c, dz[t], 0.0f)));
    E32(base, lista + 15804u, ++usados);
  }

  // The function's third loop reads these stack words when a looping group has no bounds of its own.
  Ef(base, marco + 80u, x);
  Ef(base, marco + 84u, y);
  Ef(base, marco + 88u, z);
  Ef(base, marco + 92u, 0.0f);
  if (ultimo_rumbo >= 0) {
    Ef(base, marco + 96u, g_rumbos.seno[ultimo_rumbo]);
    Ef(base, marco + 100u, 0.0f);
    Ef(base, marco + 104u, g_rumbos.coseno[ultimo_rumbo]);
    Ef(base, marco + 108u, 0.0f);
  }
  return true;
}

// The hook's side: the block's own frustum test, and for a visible block the loop, reported as "not visible" (0) so that
// the generated function goes on after its copy of it.
inline void ClasificarBloque(PPCContext& ctx, uint8_t* base) {
  const PPCRegister planos = ctx.r3;
  d3d_registros::ClasificarFrustumAabb6(ctx, base);
  if (ctx.r3.u32 == 0u) return;
  const PPCRegister visible = ctx.r3;
  ctx.r3 = planos;
  const bool hecho = RecorrerSombras(ctx, base);
  ctx.r3 = visible;
  if (hecho) ctx.r3.u64 = 0;
}

}  // namespace fh1::publico
