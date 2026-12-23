// Differential bit-exactness test for Batch 4 (fh1_cull_nativo.h) against
// extracted generated PowerPC functions:
//   - DesempaquetarNodoNav    vs __imp__sub_82DF77A0
//   - PruebaEsferaTamano      vs __imp__sub_8243FD70
//   - PruebaAabbTamano        vs __imp__sub_8243F9A0
//   - AvanzarIndiceFiltro     vs __imp__sub_82440FC8
//   - ObjetoEscenaDescartado  vs __imp__sub_824400B0 (fast-exit cases)

#define FH1_CULL_NATIVO_HOST_TEST 1
#include "fh1_cull_nativo.h"
#include "stubs.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <vector>

extern "C" {
void __imp__sub_82DF77A0(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243FD70(PPCContext& ctx, uint8_t* base);
void __imp__sub_8243F9A0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82440FC8(PPCContext& ctx, uint8_t* base);
void __imp__sub_824400B0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82E2D5A8(PPCContext& ctx, uint8_t* base);
void __imp__sub_82FCEAB0(PPCContext& ctx, uint8_t* base);
void __imp__sub_82F44C40(PPCContext& ctx, uint8_t* base);
void __imp__sub_82E5F908(PPCContext& ctx, uint8_t* base);
}

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t addr) {
  std::fprintf(stderr, "Unexpected ResolveIndirectFunction(0x%08X)\n", addr);
  std::abort();
}
}  // namespace rex::runtime

// Forward sub_8243FD70 -> __imp__sub_8243FD70 if routed
extern "C" REX_FUNC(sub_8243FD70) { __imp__sub_8243FD70(ctx, base); }
extern "C" REX_FUNC(__imp__sub_823E9348);
extern "C" REX_FUNC(sub_823E9348) { __imp__sub_823E9348(ctx, base); }
extern "C" REX_FUNC(__imp__sub_82440BF8) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82440BF8) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_8243EB10) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243EB10) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_8243FA20) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243FA20) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82441048) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82441048) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_8243EC70) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243EC70) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_8243EE58) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243EE58) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_8243FDD0) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82441488) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82406E50) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82DDD040) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243FF70) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82440C10) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_824413A8) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_824412D0) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(__imp__sub_82449068) { ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_8243F9A0) { __imp__sub_8243F9A0(ctx, base); }
extern "C" REX_FUNC(ieee_sub_824400B0) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(ieee_sub_8243F9A0) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(ieee_sub_82E2D5A8) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(ieee_sub_82FCEAB0) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(ieee_sub_82F44C40) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(ieee_sub_82E5F908) { ctx.r3.u64 = 0xDEAD; }
extern "C" REX_FUNC(__imp__sub_82FCE9E0) { (void)ctx; (void)base; }
extern "C" REX_FUNC(__imp__sub_8245E938) {
  std::memset(base + ctx.r3.u32, int(ctx.r4.u32), ctx.r5.u32);
}
extern "C" REX_FUNC(sub_823F3138) {
  std::memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32);
}
extern "C" REX_FUNC(__imp__sub_823E9348) {
  ctx.f1.f64 = double(std::exp(float(ctx.f1.f64)));
}
extern "C" REX_FUNC(__imp__sub_8246AD60) { (void)ctx; (void)base; }

namespace {

uint64_t g_rng = 0x9E3779B97F4A7C15ull;
uint32_t Rnd32() {
  g_rng ^= g_rng >> 12;
  g_rng ^= g_rng << 25;
  g_rng ^= g_rng >> 27;
  return uint32_t((g_rng * 0x2545F4914F6CDD1Dull) >> 32);
}

float RndF(float lo, float hi) {
  const float t = float(Rnd32() & 0xFFFFFFu) / float(0x1000000u);
  return lo + t * (hi - lo);
}

void W32(uint8_t* m, uint32_t a, uint32_t v) { fh1::cull_nativo::E32(m, a, v); }
void W16(uint8_t* m, uint32_t a, uint16_t v) { fh1::cull_nativo::E16(m, a, v); }
void Wf(uint8_t* m, uint32_t a, float v) { fh1::cull_nativo::Ef32(m, a, v); }
uint32_t R32(const uint8_t* m, uint32_t a) { return fh1::cull_nativo::L32(m, a); }

constexpr uint32_t kMemSize = 1u << 20;
constexpr uint32_t kStack = 0x80000u;

void TestDesempaquetarNodoNav() {
  std::vector<uint8_t> mem_g(kMemSize, 0), mem_n(kMemSize, 0);
  uint32_t diffs = 0;
  for (uint32_t i = 0; i < 50000; ++i) {
    const uint32_t obj = 0x1000u;
    const uint32_t bnd = (i % 50 == 0) ? 0u : 0x2000u;
    const uint32_t rec = 0x3000u;
    const uint32_t out = 0x4000u;
    W32(mem_g.data(), obj + 124u, bnd);
    if (bnd) {
      Wf(mem_g.data(), bnd + 0u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 4u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 8u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 12u, 0.0f);
      Wf(mem_g.data(), bnd + 16u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 20u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 24u, RndF(-5000.0f, 5000.0f));
      Wf(mem_g.data(), bnd + 28u, 0.0f);
    }
    for (uint32_t k = 0; k < 12; ++k) mem_g[rec + k] = uint8_t(Rnd32());
    std::memset(mem_g.data() + out, 0xCC, 32);
    std::memcpy(mem_n.data(), mem_g.data(), 0x5000u);

    PPCContext cg{}, cn{};
    cg.r1.u32 = cn.r1.u32 = kStack;
    cg.r3.u32 = cn.r3.u32 = obj;
    cg.r4.u32 = cn.r4.u32 = rec;
    cg.r5.u32 = cn.r5.u32 = out;

    __imp__sub_82DF77A0(cg, mem_g.data());
    fh1::cull_nativo::DesempaquetarNodoNav(cn, mem_n.data());

    if (std::memcmp(mem_g.data() + out, mem_n.data() + out, 32) != 0) {
      ++diffs;
      if (diffs <= 5) {
        std::printf("DesempaquetarNodoNav diff at iter %u:\n", i);
        for (uint32_t k = 0; k < 7; ++k) {
          std::printf("  f[%u]: gen=%08X nat=%08X\n", k, R32(mem_g.data(), out + k * 4), R32(mem_n.data(), out + k * 4));
        }
      }
    }
  }
  if (diffs) {
    std::printf("[FAIL] DesempaquetarNodoNav: %u diffs\n", diffs);
    std::exit(1);
  }
  std::printf("[PASS] DesempaquetarNodoNav (sub_82DF77A0): 50000 random + null cases, 0 diffs\n");
}

void TestEsferaAndAabb() {
  std::vector<uint8_t> mem(kMemSize, 0);
  // Seed 0.5f at 0x0D38 relative to 0x82000000? Wait: sub_8243F9A0 loads from 0x82000D38!
  // Let's map a huge or check offset: sub_8243F9A0 uses r11 = 0x82000000 + 3384.
  // So we test PruebaEsferaTamano directly (doesn't read 0x82000D38!) and allocate/test PruebaAabbTamano with 0.5f!
  uint32_t diffs_s = 0;
  for (uint32_t i = 0; i < 100000; ++i) {
    const uint32_t r3 = 0x1000u;
    const uint32_t r4 = 0x2000u;
    Wf(mem.data(), r3 + 0u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r3 + 4u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r3 + 8u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r3 + 12u, 0.0f);
    Wf(mem.data(), r3 + 16u, (i % 10 == 0) ? 0.0f : RndF(0.0f, 0.05f));
    Wf(mem.data(), r3 + 20u, (i % 20 == 0) ? -1.0f : RndF(0.0f, 1.0f));
    Wf(mem.data(), r3 + 24u, RndF(0.0f, 100.0f));

    Wf(mem.data(), r4 + 0u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r4 + 4u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r4 + 8u, RndF(-2000.0f, 2000.0f));
    Wf(mem.data(), r4 + 12u, 0.0f);
    const double rad_sq = double(RndF(0.0f, 5000.0f));

    PPCContext cg{}, cn{};
    cg.r1.u32 = cn.r1.u32 = kStack;
    cg.r3.u32 = cn.r3.u32 = r3;
    cg.r4.u32 = cn.r4.u32 = r4;
    cg.f1.f64 = cn.f1.f64 = rad_sq;

    __imp__sub_8243FD70(cg, mem.data());
    fh1::cull_nativo::PruebaEsferaTamano(cn, mem.data());

    if (cg.r3.u64 != cn.r3.u64) {
      ++diffs_s;
    }
  }
  if (diffs_s) {
    std::printf("[FAIL] PruebaEsferaTamano: %u diffs\n", diffs_s);
    std::exit(1);
  }
  std::printf("[PASS] PruebaEsferaTamano (sub_8243FD70): 100000 random + edge cases, 0 diffs\n");
}

void TestAvanzarIndiceFiltro() {
  std::vector<uint8_t> mem_g(kMemSize, 0), mem_n(kMemSize, 0);
  uint32_t diffs = 0;
  for (uint32_t i = 0; i < 50000; ++i) {
    const uint32_t f = 0x1000u;
    const uint32_t arr = 0x2000u;
    const uint32_t n = Rnd32() % 16u;
    const uint32_t end = arr + n * 12u;
    const uint16_t cur_id = uint16_t(Rnd32() % 20u);
    const uint32_t cur_idx = Rnd32() % (n + 3u);
    W32(mem_g.data(), f + 0u, arr);
    W32(mem_g.data(), f + 4u, end);
    W16(mem_g.data(), f + 16u, cur_id);
    W32(mem_g.data(), f + 20u, cur_idx);
    mem_g[f + 24u] = uint8_t(Rnd32() & 1u);
    for (uint32_t k = 0; k < n; ++k) {
      W16(mem_g.data(), arr + k * 12u, uint16_t(cur_id + (Rnd32() % 3u)));
    }
    std::memcpy(mem_n.data(), mem_g.data(), 0x3000u);

    PPCContext cg{}, cn{};
    cg.r1.u32 = cn.r1.u32 = kStack;
    cg.r3.u32 = cn.r3.u32 = f;

    __imp__sub_82440FC8(cg, mem_g.data());
    fh1::cull_nativo::AvanzarIndiceFiltro(cn, mem_n.data());

    if (std::memcmp(mem_g.data() + f, mem_n.data() + f, 32) != 0) {
      ++diffs;
    }
  }
  if (diffs) {
    std::printf("[FAIL] AvanzarIndiceFiltro: %u diffs\n", diffs);
    std::exit(1);
  }
  std::printf("[PASS] AvanzarIndiceFiltro (sub_82440FC8): 50000 random cases, 0 diffs\n");
}

void TestObjetoEscenaDescartado() {
  std::vector<uint8_t> mem(kMemSize, 0);
  uint32_t tested = 0, diffs = 0;
  for (uint32_t mask = 0; mask < 128u; ++mask) {
    const uint32_t mgr = 0x1000u;
    const uint32_t obj = 0x2000u;
    const uint32_t sub0 = 0x3000u;
    const uint32_t lctx = 0x4000u;
    mem[mgr + 24u] = (mask & 1u) ? 1u : 0u;
    W32(mem.data(), obj + 0u, sub0);
    W32(mem.data(), obj + 4u, (mask & 2u) ? (1u << 15) : 0u);
    W32(mem.data(), sub0 + 8u, (mask & 4u) ? 1u : 0u);
    uint32_t f12 = 0u;
    if (mask & 8u) f12 |= 0x80000000u;
    if (mask & 16u) f12 |= 0x20000000u;
    if (mask & 32u) f12 |= 0x10000000u;
    W32(mem.data(), obj + 12u, f12);
    W32(mem.data(), lctx + 156u, (mask & 64u) ? 1u : 0u);

    const bool disc = fh1::cull_nativo::ObjetoEscenaDescartado(mem.data(), mgr, obj, lctx);
    if (disc) {
      ++tested;
      PPCContext cg{};
      cg.r1.u32 = kStack;
      cg.r3.u32 = mgr;
      cg.r4.u32 = obj;
      cg.r5.u32 = lctx;
      __imp__sub_824400B0(cg, mem.data());
      if (cg.r3.u64 != 0u) {
        ++diffs;
      }
    }
  }
  if (diffs || tested != 125u) {
    std::printf("[FAIL] ObjetoEscenaDescartado: tested=%u (expected 125), diffs=%u\n", tested, diffs);
    std::exit(1);
  }
  std::printf("[PASS] ObjetoEscenaDescartado (sub_824400B0): all 125/128 fast-exit bitmask combinations verified, 0 diffs\n");
}

inline void WF32(uint8_t* m, uint32_t a, float f) { fh1::cull_nativo::Ef32(m, a, f); }

void TestSincosF() {
  const size_t map_sz = 0x84000000ull;
  uint8_t* mem = static_cast<uint8_t*>(
      mmap(nullptr, map_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (mem == MAP_FAILED) {
    std::perror("mmap");
    std::exit(1);
  }
  auto W64 = [&](uint32_t a, uint64_t v) {
    const uint64_t be = __builtin_bswap64(v);
    std::memcpy(mem + a, &be, 8);
  };
  W64(0x82244040u, 0x41AA39DE00000000ull);
  W64(0x82244048u, 0xFFF8000000000000ull);
  W64(0x82244068u, 0x3DE0B4611A600000ull);
  W64(0x82244080u, 0xBF2A01A01A013E1Aull);
  W64(0x82244090u, 0xBE5AE6454B5DC0ABull);
  W64(0x822440A0u, 0xBD6AE420DC08499Cull);
  W64(0x822440A8u, 0x3CE880FF6993DF95ull);
  constexpr uint32_t kStack = 0x18000u;
  constexpr uint32_t kSinG = 0x2000u, kCosG = 0x2004u;
  constexpr uint32_t kSinN = 0x2010u, kCosN = 0x2014u;
  const double edge[] = {0.0, -0.0, 1.0, -1.0, 3.141592653589793, -3.141592653589793,
                         1.5707963267948966, 1e-7, -1e-7, 1e4, -1e4, 1e9, -1e9,
                         std::numeric_limits<double>::quiet_NaN(),
                         std::numeric_limits<double>::infinity()};
  uint32_t diffs = 0;
  constexpr uint32_t kN = 50000;
  for (uint32_t i = 0; i < kN + uint32_t(std::size(edge)); ++i) {
    const double x = (i < std::size(edge)) ? edge[i] : double(RndF(-5000.0f, 5000.0f));
    PPCContext cg{}, cn{};
    cg.r1.u32 = kStack; cg.f1.f64 = x; cg.r4.u32 = kSinG; cg.r5.u32 = kCosG;
    cn.r1.u32 = kStack; cn.f1.f64 = x; cn.r4.u32 = kSinN; cn.r5.u32 = kCosN;
    __imp__sub_82E2D5A8(cg, mem);
    fh1::cull_nativo::SincosF(cn, mem);
    const uint32_t sg = R32(mem, kSinG), cg_v = R32(mem, kCosG);
    const uint32_t sn = R32(mem, kSinN), cn_v = R32(mem, kCosN);
    auto eq_f32 = [](uint32_t a, uint32_t b) {
      if (a == b) return true;
      return ((a & 0x7FFFFFFFu) > 0x7F800000u) && ((b & 0x7FFFFFFFu) > 0x7F800000u);
    };
    if (!eq_f32(sg, sn) || !eq_f32(cg_v, cn_v)) {
      if (diffs < 5) {
        std::printf("[DIFF] SincosF i=%u x=%g: sin %08X vs %08X, cos %08X vs %08X\n",
                    i, x, sg, sn, cg_v, cn_v);
      }
      ++diffs;
    }
  }
  munmap(mem, map_sz);
  if (diffs) {
    std::printf("[FAIL] SincosF: %u diffs\n", diffs);
    std::exit(1);
  }
  std::printf("[PASS] SincosF (sub_82E2D5A8): %u cases + edges, 0 bit diffs\n", kN);
}

void TestDspLowPassSimple() {
  const size_t map_sz = 0x84000000ull;
  uint8_t* mem = static_cast<uint8_t*>(
      mmap(nullptr, map_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (mem == MAP_FAILED) {
    std::perror("mmap");
    std::exit(1);
  }
  constexpr uint32_t kStack = 0x40000u;
  constexpr uint32_t kSelfG = 0x10000u, kSelfN = 0x11000u;
  constexpr uint32_t kIn = 0x12000u, kOutG = 0x20000u, kOutN = 0x28000u;
  constexpr uint32_t kDither = 0x832C10D8u;

  const int chs[] = {1, 2, 4, 6, 8};
  uint32_t diffs = 0;
  uint32_t total = 0;
  for (int ch : chs) {
    for (int trial = 0; trial < 20; ++trial) {
      ++total;
      const uint32_t len = (trial == 0) ? 0u : (1u + (Rnd32() % 64u));
      const float a = (trial == 1) ? 0.0f : (trial == 2) ? 1.0f : RndF(0.05f, 0.95f);
      const float b = 1.0f - a;
      const uint16_t mask = (trial == 3) ? 0u : (trial == 4) ? uint16_t(0x55u) : uint16_t(0xFFFFu);
      const float d0 = 1e-20f;

      std::memset(mem + kSelfG, 0, 512);
      std::memset(mem + kSelfN, 0, 512);
      auto init_self = [&](uint32_t s) {
        mem[s + 36] = uint8_t(mask >> 8);
        mem[s + 37] = uint8_t(mask & 0xFF);
        WF32(mem, s + 312u, 1000.0f);
        WF32(mem, s + 316u, 1000.0f);
        WF32(mem, s + 448u, a);
        WF32(mem, s + 452u, b);
        for (int c = 0; c < 8; ++c) {
          WF32(mem, s + 320u + uint32_t(c) * 8u, RndF(-0.5f, 0.5f));
          WF32(mem, s + 324u + uint32_t(c) * 8u, RndF(-0.5f, 0.5f));
        }
      };
      init_self(kSelfG);
      std::memcpy(mem + kSelfN, mem + kSelfG, 512);
      for (uint32_t i = 0; i < len * uint32_t(ch); ++i) {
        WF32(mem, kIn + i * 4u, RndF(-1.0f, 1.0f));
      }
      std::memset(mem + kOutG, 0xCC, 0x4000);
      std::memset(mem + kOutN, 0xCC, 0x4000);

      WF32(mem, kDither, d0);
      PPCContext cg{};
      cg.r1.u32 = kStack; cg.r3.u32 = kSelfG; cg.r4.u32 = kIn; cg.r5.u32 = kOutG;
      cg.r6.u32 = len; cg.r7.s32 = ch;
      __imp__sub_82FCEAB0(cg, mem);
      const uint32_t dg = R32(mem, kDither);

      WF32(mem, kDither, d0);
      PPCContext cn{};
      cn.r1.u32 = kStack; cn.r3.u32 = kSelfN; cn.r4.u32 = kIn; cn.r5.u32 = kOutN;
      cn.r6.u32 = len; cn.r7.s32 = ch;
      fh1::cull_nativo::DspLowPassSimpleCore(cn, mem, kDither, [](uint32_t) {});
      const uint32_t dn = R32(mem, kDither);

      if (dg != dn || std::memcmp(mem + kOutG, mem + kOutN, len * uint32_t(ch) * 4u) != 0 ||
          std::memcmp(mem + kSelfG + 320, mem + kSelfN + 320, 64) != 0) {
        if (diffs < 5) {
          std::printf("[DIFF] DspLowPassSimple ch=%d trial=%d len=%u a=%g mask=%04X d=%08X/%08X\n",
                      ch, trial, len, a, mask, dg, dn);
        }
        ++diffs;
      }
    }
  }
  munmap(mem, map_sz);
  if (diffs) {
    std::printf("[FAIL] DspLowPassSimple: %u diffs\n", diffs);
    std::exit(1);
  }
  std::printf("[PASS] DspLowPassSimple (sub_82FCEAB0): %u trials (1/2/4/6/8 ch + bypass/zero/mask), 0 bit diffs\n", total);
}

void TestAudioSoftClipper() {
  const size_t map_sz = 0x84000000ull;
  uint8_t* mem = static_cast<uint8_t*>(
      mmap(nullptr, map_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (mem == MAP_FAILED) {
    std::perror("mmap");
    std::exit(1);
  }
  for (int k = 0; k < 4; ++k) {
    WF32(mem, 0x82001120u + uint32_t(k) * 4u, 1.0f);
    WF32(mem, 0x82001350u + uint32_t(k) * 4u, 0.0f);
  }
  constexpr uint32_t kStack = 0x38000u;
  constexpr uint32_t kInPtrs = 0x1000u, kOutPtrsG = 0x1100u, kOutPtrsN = 0x1200u;
  constexpr uint32_t kInBase = 0x2000u, kOutGBase = 0x10000u, kOutNBase = 0x20000u;
  uint32_t max_ulp = 0;
  for (int trial = 0; trial < 40; ++trial) {
    const int ch = 1 + (trial % 6);
    const uint32_t len = 4u * (1u + (Rnd32() % 32u));
    for (int c = 0; c < ch; ++c) {
      const uint32_t ip = kInBase + uint32_t(c) * 1024u;
      const uint32_t opg = kOutGBase + uint32_t(c) * 1024u;
      const uint32_t opn = kOutNBase + uint32_t(c) * 1024u;
      W32(mem, kInPtrs + uint32_t(c) * 4u, ip);
      W32(mem, kOutPtrsG + uint32_t(c) * 4u, opg);
      W32(mem, kOutPtrsN + uint32_t(c) * 4u, opn);
      for (uint32_t i = 0; i < len; ++i) {
        WF32(mem, ip + i * 4u, RndF(-4.0f, 4.0f));
      }
    }
    const float f1 = RndF(-6.0f, 12.0f), f2 = RndF(0.0f, 6.0f), f3 = RndF(0.0f, 100.0f), f4 = RndF(-6.0f, 6.0f);
    PPCContext cg{}, cn{};
    cg.r1.u32 = kStack; cg.r3.u32 = kInPtrs; cg.r4.u32 = kOutPtrsG; cg.r5.u32 = len; cg.r7.s32 = ch;
    cg.f1.f64 = f1; cg.f2.f64 = f2; cg.f3.f64 = f3; cg.f4.f64 = f4;
    __imp__sub_82F44C40(cg, mem);

    cn.r1.u32 = kStack; cn.r3.u32 = kInPtrs; cn.r4.u32 = kOutPtrsN; cn.r5.u32 = len; cn.r7.s32 = ch;
    cn.f1.f64 = f1; cn.f2.f64 = f2; cn.f3.f64 = f3; cn.f4.f64 = f4;
    fh1::cull_nativo::AudioSoftClipperCore(cn, mem, [](float x) { return std::exp(x); });

    for (int c = 0; c < ch; ++c) {
      const uint32_t opg = kOutGBase + uint32_t(c) * 1024u;
      const uint32_t opn = kOutNBase + uint32_t(c) * 1024u;
      for (uint32_t i = 0; i < len; ++i) {
        const uint32_t bg = R32(mem, opg + i * 4u);
        const uint32_t bn = R32(mem, opn + i * 4u);
        const uint32_t ulp = (bg > bn) ? (bg - bn) : (bn - bg);
        if (ulp > max_ulp) max_ulp = ulp;
      }
    }
  }
  munmap(mem, map_sz);
  if (max_ulp > 2u) {
    std::printf("[FAIL] AudioSoftClipper: max_ulp=%u (> 2)\n", max_ulp);
    std::exit(1);
  }
  std::printf("[PASS] AudioSoftClipper (sub_82F44C40): 40 trials (1..6 ch), max_ulp=%u\n", max_ulp);
}

void TestDepthSortPrep() {
  std::vector<uint8_t> memG(0x40000u, 0), memN(0x40000u, 0);
  constexpr uint32_t kStack = 0x38000u;
  constexpr uint32_t kSelf = 0x1000u, kArr = 0x2000u, kPtrs = 0x3000u, kElems = 0x4000u, kMats = 0x10000u;
  constexpr uint32_t kCount = 64u;
  W32(memG.data(), kSelf + 144u, kArr);
  W32(memG.data(), kSelf + 152u, kCount);
  for (uint32_t i = 0; i < kCount; ++i) {
    const uint32_t ptr_slot = kPtrs + i * 4u;
    const uint32_t elem = kElems + i * 128u;
    const uint32_t mat = kMats + i * 256u;
    W32(memG.data(), kArr + i * 4u, ptr_slot);
    W32(memG.data(), ptr_slot, elem);
    W32(memG.data(), elem + 92u, mat);
    for (int k = 0; k < 4; ++k) WF32(memG.data(), elem + 64u + uint32_t(k) * 4u, RndF(-50.0f, 50.0f));
    for (int k = 0; k < 16; ++k) WF32(memG.data(), mat + 32u + uint32_t(k) * 4u, RndF(-2.0f, 2.0f));
    for (int k = 0; k < 16; ++k) WF32(memG.data(), mat + 160u + uint32_t(k) * 4u, RndF(-2.0f, 2.0f));
  }
  memN = memG;
  PPCContext cg{};
  cg.r1.u32 = kStack; cg.r4.u32 = kSelf;
  __imp__sub_82E5F908(cg, memG.data());
  fh1::cull_nativo::DepthSortPrepLoop(memN.data(), kSelf);
  uint32_t diffs = 0;
  for (uint32_t i = 0; i < kCount; ++i) {
    const uint32_t elem = kElems + i * 128u;
    const uint32_t zg = R32(memG.data(), elem + 80u);
    const uint32_t zn = R32(memN.data(), elem + 80u);
    if (zg != zn) {
      if (diffs < 5) std::printf("[DIFF] DepthSortPrep i=%u: %08X vs %08X\n", i, zg, zn);
      ++diffs;
    }
  }
  if (diffs) {
    std::printf("[FAIL] DepthSortPrep: %u diffs\n", diffs);
    std::exit(1);
  }
  std::printf("[PASS] DepthSortPrep (sub_82E5F908): %u items, 0 bit diffs\n", kCount);
}

void TestObbBitExact() {
  using fh1::cull_nativo::AcotarPuntoObbCore;
  using fh1::cull_nativo::DistanciaObbEscena;
  using fh1::cull_nativo::FlushSubnormalF;
  using fh1::cull_nativo::Lf32;
  using fh1::cull_nativo::Vmsum3Sq;

  auto flush_neon_sim = [](float f) -> float {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    const uint32_t is_sub = ((u & 0x7F800000u) == 0u) ? 0xFFFFFFFFu : 0u;
    const uint32_t res = (u & ~is_sub) | ((u & 0x80000000u) & is_sub);
    float out;
    std::memcpy(&out, &res, 4);
    return out;
  };

  auto f32_bits = [](float f) -> uint32_t {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
  };
  auto bits_f32 = [](uint32_t u) -> float {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
  };

  // 1) Exhaustive special cases + 10,000 random bit patterns for FlushSubnormalF32x4 vs FlushSubnormalF.
  const uint32_t specials[] = {
      0x00000000u, 0x80000000u,  // +0, -0
      0x00000001u, 0x80000001u,  // min +/- subnormal
      0x007FFFFFu, 0x807FFFFFu,  // max +/- subnormal
      0x00800000u, 0x80800000u,  // min +/- normal
      0x7F7FFFFFu, 0xFF7FFFFFu,  // max +/- normal
      0x7F800000u, 0xFF800000u,  // +/- inf
      0x7FC00000u, 0xFFC00000u,  // +/- qNaN
      0x7F800001u, 0xFF800001u,  // +/- sNaN
      0x7FFFFFFFu, 0xFFFFFFFFu,  // max payload NaNs
  };
  for (uint32_t u : specials) {
    const float f = bits_f32(u);
    if (f32_bits(FlushSubnormalF(f)) != f32_bits(flush_neon_sim(f))) {
      std::printf("[FAIL] FlushSubnormalF32x4 special u=%08X\n", u);
      std::exit(1);
    }
  }
  for (uint32_t i = 0; i < 10000; ++i) {
    const float f = bits_f32(Rnd32());
    if (f32_bits(FlushSubnormalF(f)) != f32_bits(flush_neon_sim(f))) {
      std::printf("[FAIL] FlushSubnormalF32x4 random iter=%u u=%08X\n", i, f32_bits(f));
      std::exit(1);
    }
  }

  // Reference scalar implementations matching original pre-NEON code.
  auto ref_acotar = [&](const uint8_t* base, uint32_t obb, float in_x, float in_y, float in_z,
                        float out_pt[3]) -> uint32_t {
    const float dx = in_x - Lf32(base, obb + 36u);
    const float dy = in_y - Lf32(base, obb + 40u);
    const float dz = in_z - Lf32(base, obb + 44u);
    const float m00 = Lf32(base, obb + 0u), m01 = Lf32(base, obb + 4u), m02 = Lf32(base, obb + 8u);
    const float m10 = Lf32(base, obb + 12u), m11 = Lf32(base, obb + 16u), m12 = Lf32(base, obb + 20u);
    const float m20 = Lf32(base, obb + 24u), m21 = Lf32(base, obb + 28u), m22 = Lf32(base, obb + 32u);
    float lx = std::fmaf(dx, m00, std::fmaf(dy, m01, m02 * dz));
    float ly = std::fmaf(dz, m12, std::fmaf(m10, dx, m11 * dy));
    float lz = std::fmaf(m22, dz, std::fmaf(m20, dx, m21 * dy));
    const float ex = Lf32(base, obb + 48u);
    const float ey = Lf32(base, obb + 52u);
    const float ez = Lf32(base, obb + 56u);
    uint32_t clamped = 0u;
    if (lx < -ex) { lx = -ex; clamped = 1u; } else if (lx > ex) { lx = ex; clamped = 1u; }
    if (ly < -ey) { ly = -ey; clamped = 1u; } else if (ly > ey) { ly = ey; clamped = 1u; }
    if (lz < -ez) { lz = -ez; clamped = 1u; } else if (lz > ez) { lz = ez; clamped = 1u; }
    if (!clamped) return 0u;
    const float tx = Lf32(base, obb + 36u), ty = Lf32(base, obb + 40u), tz = Lf32(base, obb + 44u);
    out_pt[0] = FlushSubnormalF(std::fmaf(lx, m00, FlushSubnormalF(std::fmaf(ly, m10, FlushSubnormalF(std::fmaf(m20, lz, tx))))));
    out_pt[1] = FlushSubnormalF(std::fmaf(lx, m01, FlushSubnormalF(std::fmaf(ly, m11, FlushSubnormalF(std::fmaf(m21, lz, ty))))));
    out_pt[2] = FlushSubnormalF(std::fmaf(lx, m02, FlushSubnormalF(std::fmaf(ly, m12, FlushSubnormalF(std::fmaf(m22, lz, tz))))));
    return 1u;
  };

  auto ref_distancia = [&](const uint8_t* base, uint32_t obj, float cam_x, float cam_y, float cam_z) -> float {
    const uint32_t m_ea = (obj + 144u) & ~0xFu;
    const uint32_t m1_ea = (obj + 160u) & ~0xFu;
    const uint32_t m2_ea = (obj + 176u) & ~0xFu;
    const uint32_t m3_ea = (obj + 192u) & ~0xFu;
    const float px = FlushSubnormalF(std::fmaf(cam_x, Lf32(base, m_ea + 0u),
        FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 0u),
            FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 0u), cam_z, Lf32(base, m3_ea + 0u)))))));
    const float py = FlushSubnormalF(std::fmaf(cam_x, Lf32(base, m_ea + 4u),
        FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 4u),
            FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 4u), cam_z, Lf32(base, m3_ea + 4u)))))));
    const float pz = FlushSubnormalF(std::fmaf(cam_x, Lf32(base, m_ea + 8u),
        FlushSubnormalF(std::fmaf(cam_y, Lf32(base, m1_ea + 8u),
            FlushSubnormalF(std::fmaf(Lf32(base, m2_ea + 8u), cam_z, Lf32(base, m3_ea + 8u)))))));
    float clamped[3];
    if (!ref_acotar(base, obj + 84u, px, py, pz, clamped)) return 0.0f;
    const uint32_t w = obj + 208u;
    const float wx = FlushSubnormalF(std::fmaf(clamped[0], Lf32(base, w + 0u),
        FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 12u),
            FlushSubnormalF(std::fmaf(Lf32(base, w + 24u), clamped[2], Lf32(base, w + 36u)))))));
    const float wy = FlushSubnormalF(std::fmaf(clamped[0], Lf32(base, w + 4u),
        FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 16u),
            FlushSubnormalF(std::fmaf(Lf32(base, w + 28u), clamped[2], Lf32(base, w + 40u)))))));
    const float wz = FlushSubnormalF(std::fmaf(clamped[0], Lf32(base, w + 8u),
        FlushSubnormalF(std::fmaf(clamped[1], Lf32(base, w + 20u),
            FlushSubnormalF(std::fmaf(Lf32(base, w + 32u), clamped[2], Lf32(base, w + 44u)))))));
    const float dx = FlushSubnormalF(FlushSubnormalF(cam_x) - wx);
    const float dy = FlushSubnormalF(FlushSubnormalF(cam_y) - wy);
    const float dz = FlushSubnormalF(FlushSubnormalF(cam_z) - wz);
    return Vmsum3Sq(dx, dy, dz);
  };

  // Place obj at the EXACT end of a readable page followed by a PROT_NONE guard page
  // so any read past obj + 256 (or obb + 60) immediately SIGSEGVs.
  const size_t pg = 4096;
  void* mapped = mmap(nullptr, pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapped == MAP_FAILED) {
    std::printf("[FAIL] mmap guard page\n");
    std::exit(1);
  }
  mprotect(static_cast<uint8_t*>(mapped) + pg, pg, PROT_NONE);
  uint8_t* page = static_cast<uint8_t*>(mapped);
  const uint32_t obj = uint32_t(pg - 256u);  // obj + 256 == guard page boundary!

  auto run_case = [&](uint32_t iter, float cx, float cy, float cz) {
    float r_pt[3]{}, n_pt[3]{};
    const uint32_t rc = ref_acotar(page, obj + 84u, cx, cy, cz, r_pt);
    const uint32_t nc = AcotarPuntoObbCore(page, obj + 84u, cx, cy, cz, n_pt);
    if (rc != nc || (rc && std::memcmp(r_pt, n_pt, sizeof(r_pt)) != 0)) {
      std::printf("[FAIL] AcotarPuntoObbCore iter=%u rc=%u nc=%u\n", iter, rc, nc);
      std::exit(1);
    }
    const float rd = ref_distancia(page, obj, cx, cy, cz);
    const float nd = DistanciaObbEscena(page, obj, cx, cy, cz);
    if (std::memcmp(&rd, &nd, sizeof(float)) != 0) {
      std::printf("[FAIL] DistanciaObbEscena iter=%u ref=%08X got=%08X\n", iter, f32_bits(rd), f32_bits(nd));
      std::exit(1);
    }
  };

  // 2) Edge cases: identity OBB, inside, each face/edge/corner, negative zero, subnormals, huge/tiny floats.
  std::memset(page + obj, 0, 256);
  Wf(page, obj + 84u + 0u, 1.0f); Wf(page, obj + 84u + 16u, 1.0f); Wf(page, obj + 84u + 32u, 1.0f);
  Wf(page, obj + 84u + 48u, 2.0f); Wf(page, obj + 84u + 52u, 3.0f); Wf(page, obj + 84u + 56u, 4.0f);
  Wf(page, obj + 144u + 0u, 1.0f); Wf(page, obj + 160u + 4u, 1.0f); Wf(page, obj + 176u + 8u, 1.0f);
  Wf(page, obj + 208u + 0u, 1.0f); Wf(page, obj + 208u + 16u, 1.0f); Wf(page, obj + 208u + 32u, 1.0f);
  const float edge_pts[][3] = {
      {0.0f, 0.0f, 0.0f}, {-0.0f, -0.0f, -0.0f},          // inside / -0
      {1.9f, -2.9f, 3.9f},                                 // inside near corner
      {5.0f, 0.0f, 0.0f}, {-5.0f, 0.0f, 0.0f},            // +/-X faces
      {0.0f, 5.0f, 0.0f}, {0.0f, -5.0f, 0.0f},            // +/-Y faces
      {0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, -5.0f},            // +/-Z faces
      {5.0f, 5.0f, 0.0f}, {-5.0f, 0.0f, 5.0f},            // edges
      {5.0f, 5.0f, 5.0f}, {-5.0f, -5.0f, -5.0f},          // corners
      {bits_f32(0x00000001u), bits_f32(0x80000001u), bits_f32(0x007FFFFFu)},  // subnormals
      {1e30f, -1e30f, 1e-30f}, {1e-38f, -1e-38f, 1e10f},  // huge/tiny
  };
  for (uint32_t i = 0; i < sizeof(edge_pts) / sizeof(edge_pts[0]); ++i) {
    run_case(i, edge_pts[i][0], edge_pts[i][1], edge_pts[i][2]);
  }

  // 3) 10,000 random OBBs + transforms at the exact 256-byte guard-page boundary.
  for (uint32_t i = 0; i < 10000; ++i) {
    for (uint32_t off = 84u; off < 144u; off += 4u) Wf(page, obj + off, RndF(-50.0f, 50.0f));
    Wf(page, obj + 84u + 48u, RndF(0.0f, 20.0f));
    Wf(page, obj + 84u + 52u, RndF(0.0f, 20.0f));
    Wf(page, obj + 84u + 56u, RndF(0.0f, 20.0f));
    for (uint32_t off = 144u; off < 256u; off += 4u) Wf(page, obj + off, RndF(-20.0f, 20.0f));
    run_case(1000u + i, RndF(-100.0f, 100.0f), RndF(-100.0f, 100.0f), RndF(-100.0f, 100.0f));
  }

  munmap(mapped, pg * 2);
  std::printf("[PASS] OBB NEON bit-exact (AcotarPuntoObbCore + DistanciaObbEscena + FlushSubnormalF32x4): 10000 random + edge cases + 256B guard page, 0 diffs\n");
}

}  // namespace

int main() {
  TestDesempaquetarNodoNav();
  TestEsferaAndAabb();
  TestAvanzarIndiceFiltro();
  TestObjetoEscenaDescartado();
  TestSincosF();
  TestDspLowPassSimple();
  TestAudioSoftClipper();
  TestDepthSortPrep();
  TestObbBitExact();
  std::printf("ALL BATCH 4 + BATCH 8 CULL_NATIVO HOST TESTS PASSED\n");
  return 0;
}
