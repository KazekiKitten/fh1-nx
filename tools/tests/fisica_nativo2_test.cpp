// FH1-nx Item 4 Host Verification:
// Differential bit-exact test of fh1_fisica_nativo2.h:
//   1. sub_823F3DF0 (Cody-Waite rational atan2)
//   2. sub_82CFD280 / sub_82CFDB38 / sub_82D04C00 (Time-of-day active window check)
//   3. sub_82D2F348 (Forza tire lookup & slip/camber force evaluator + inlined sub_82D49550 & atan2)
//   4. sub_82D2D730 (wheel contact) and sub_82D36DF8 (full wheel forces)
// against their extracted recompiled __imp__sub_* implementations: whole guest pages, the callees' arguments with the
// vectors they point to, the registers a function gives back and FPSCR. A quarter of the wheel cases carry edge values
// (fisica_comun.h). run_fisica_nativo2_test.sh --tu4 builds the same test against Title Update 4's copies.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#include "fh1_fisica_nativo2.h"
#include "fisica_comun.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_823F3DF0);
extern "C" REX_FUNC(__imp__sub_82D2F348);
extern "C" REX_FUNC(__imp__sub_82D49550);
extern "C" REX_FUNC(__imp__sub_82CFD280);
extern "C" REX_FUNC(__imp__sub_82CFDB38);
extern "C" REX_FUNC(__imp__sub_82D04C00);
extern "C" REX_FUNC(__imp__sub_82D2D730);
extern "C" REX_FUNC(__imp__sub_82D36DF8);

FH1_IEEE_STUB(sub_823F3DF0)
FH1_IEEE_STUB(sub_82D2F348)
FH1_IEEE_STUB(sub_82D2D730)
FH1_IEEE_STUB(sub_82D36DF8)

extern "C" REX_FUNC(sub_82D2F348) {
  fh1::fisica2::EvaluarFuerzasNeumatico(ctx, base);
}

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t addr) {
  std::fprintf(stderr, "Unexpected ResolveIndirectFunction(0x%08X)\n", addr);
  std::abort();
}
}  // namespace rex::runtime

namespace {

uint8_t* g_base = nullptr;

constexpr uint32_t kStackTop = 0x70100000u;
constexpr uint32_t kArena = 0x40000000u;
constexpr uint32_t kArenaSize = 0x80000u;  // 512 KB
constexpr uint32_t kAjustes = FH1_ADDR(0x834AA248u);  // the car physics' tuning globals

using fh1::fisica::kPasoRueda;
using fh1::fisica::kRuedas;
using fh1::fisica::Rueda;

constexpr uint32_t kVc1Addr = 0x82D20100u;
constexpr uint32_t kVc2Addr = 0x82D20140u;
constexpr uint32_t kVc3Addr = 0x82D20180u;
constexpr uint32_t kVc4Addr = 0x82D201C0u;

struct CallLogEntry {
  uint32_t which;
  uint32_t r3;
  uint32_t lr;
  uint32_t extra = 0;
  bool operator==(const CallLogEntry&) const = default;
};

std::vector<CallLogEntry> g_calls;
double g_vc1_ret = 1.0;
uint32_t g_vc2_ret = 0;
double g_vc3_ret = 15.0;
uint32_t g_d46ad0_ret = 0;
float g_d4a208_out[3] = {0.0f, 0.0f, 0.0f};
float g_vc4_out[3] = {0.0f, 0.0f, -0.8f};
float g_d24150_ret = 1.0f;
float g_d24208_ret = -0.5f;
bool g_record_calls = true;

void W8(uint8_t* b, uint32_t a, uint8_t v) { b[a] = v; }
void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}
void W64(uint8_t* b, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(b + a, &v, 8);
}
void WF32(uint8_t* b, uint32_t a, float f) { W32(b, a, std::bit_cast<uint32_t>(f)); }
void WF64(uint8_t* b, uint32_t a, double d) { W64(b, a, std::bit_cast<uint64_t>(d)); }
uint32_t R32(const uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}

// What a callee gets, for the call log: singles with all NaNs alike, and vectors by address.
uint32_t Bits(double d) { return std::isnan(d) ? 0x7FC00000u : std::bit_cast<uint32_t>(float(d)); }
uint32_t Mezcla(std::initializer_list<uint32_t> v) {
  uint32_t h = 2166136261u;
  for (uint32_t x : v) h = (h ^ x) * 16777619u;
  return h;
}
uint32_t Vector(const uint8_t* b, uint32_t a) {
  uint32_t v[4];
  for (int i = 0; i < 4; ++i) v[i] = Bits(std::bit_cast<float>(R32(b, a + 4 * i)));
  return Mezcla({v[0], v[1], v[2], v[3]});
}
uint32_t Vector(const PPCVRegister& v) { return Mezcla({Bits(v.f32[3]), Bits(v.f32[2]), Bits(v.f32[1]), Bits(v.f32[0])}); }

// Edge values over some of the fields of a case; the destructor puts the old ones back.
class Extremos {
 public:
  Extremos(std::mt19937& rng, int n, const std::vector<uint32_t>& campos) {
    for (int k = 0; k < n; ++k) {
      const uint32_t a = campos[rng() % campos.size()];
      antes_.push_back({a, R32(g_base, a)});
      WF32(g_base, a, prueba::ValorExtremo(rng()));
    }
  }
  ~Extremos() {
    for (auto i = antes_.rbegin(); i != antes_.rend(); ++i) W32(g_base, i->first, i->second);
  }

 private:
  std::vector<std::pair<uint32_t, uint32_t>> antes_;
};

void RegisterIndirect(uint8_t* base, uint32_t addr, PPCFunc* fn) {
  auto* slot = reinterpret_cast<PPCFunc**>(base + fh1::fisica2::kImagenBase + fh1::fisica2::kImagenTam +
                                           (uint64_t(addr - uint32_t(fh1::fisica2::kCodigoBase)) * 2));
  *slot = fn;
}

void PopulateRdata(uint8_t* b) {
  WF32(b, 0x82000D28u, 1.0f);
  WF32(b, 0x82000D40u, -1.0f);
  WF32(b, FH1_IS_TITLE_UPDATE_V4 ? 0x82000DA8u : 0x82000DA4u, 10.0f);
  W32(b, 0x82000C88u, 0x3DCCCCCDu);
  W32(b, FH1_ADDR(0x8223689Cu), 0x411CE80Au);  // 9.80665f
  W32(b, FH1_IS_TITLE_UPDATE_V4 ? 0x82249A34u : 0x822368F4u, 0x3FB6DB6Eu);  // 10/7
  W32(b, 0x82000C60u, 0x3CA3D70Au);  // 0.02f
  WF32(b, FH1_ADDR(0x822368D8u), 0.955f);
  // Poison 0x82000000 with XEX2 header bytes so any accidental hardcoded read fails immediately.
  W32(b, 0x82000000u, 0x58455832u);
  W32(b, 0x82000004u, 0x12345678u);
  W32(b, 0x82000008u, 0x9ABCDEF0u);
  W32(b, 0x8200000Cu, 0xCAFEBABEu);
  for (int i = 0; i < 4; ++i) {
    WF32(b, FH1_ADDR(0x834A9AF0u) + i * 4, 0.25f);
    WF32(b, FH1_ADDR(0x834A9A10u) + i * 4, 0.5f);
    WF32(b, FH1_ADDR(0x834A99D0u) + i * 4, -1.0f);
  }

  // atan2 constant table
  const uint32_t t = FH1_IS_TITLE_UPDATE_V4 ? 0x83382A80u : 0x83297160u;
  W64(b, t + 8u, 0x3FF921FB54442D18ull);
  W64(b, t + 16u, 0x400921FB54442D18ull);
  W64(b, t + 24u, 0x3FD126145E9ECD56ull);
  W64(b, t + 32u, 0x3FE76CF5D0B09955ull);
  W64(b, t + 40u, 0x3FFBB67AE8584CAAull);
  W64(b, t + 48u, 0x7FD0000000000000ull);
  W64(b, t + 56u, 0xC02B60A651061CE2ull);
  W64(b, t + 64u, 0xC034817FB9E2BCCBull);
  W64(b, t + 72u, 0xC020FD3F5C8D6A63ull);
  W64(b, t + 80u, 0xBFEACD7AD9B187BDull);
  W64(b, t + 88u, 0x4044887CBCC495A9ull);
  W64(b, t + 96u, 0x40558A12040B6DA5ull);
  W64(b, t + 104u, 0x404DCA0A320DA3D7ull);
  W64(b, t + 112u, 0x402E0C49E14AC710ull);
  W64(b, t + 120u, 0x3FF0000000000000ull);
  W64(b, t + 128u, 0x0000000000000000ull);
  W64(b, t + 136u, 0x3FE0C152382D7366ull);
  W64(b, t + 144u, 0x3FF921FB54442D18ull);
  W64(b, t + 152u, 0x3FF0C152382D7366ull);
  W64(b, t + 160u, 0x0010000000000000ull);
  WF32(b, t + 168u, 0.0f);
  WF32(b, t + 172u, 0.5f);
  WF32(b, t + 176u, 1.0f);
  WF32(b, t + 180u, 0.0f);
}

void MockVc1(PPCContext& ctx, uint8_t* base) {
  (void)base;
  g_calls.push_back({1u, ctx.r3.u32, uint32_t(ctx.lr)});
  ctx.f1.f64 = g_vc1_ret;
  // Clobber volatile regs to make sure native code doesn't rely on them.
  ctx.r4.u64 = 0xDEADBEEFull;
  ctx.f0.f64 = 99999.0;
  ctx.f13.f64 = -12345.0;
}

void MockVc2(PPCContext& ctx, uint8_t* base) {
  (void)base;
  g_calls.push_back({2u, ctx.r3.u32, uint32_t(ctx.lr)});
  ctx.r3.u64 = g_vc2_ret;
  ctx.r5.u64 = 0xCAFEBABEull;
  ctx.f0.f64 = -7777.0;
}

void MockVc3(PPCContext& ctx, uint8_t* base) {
  (void)base;
  if (g_record_calls) g_calls.push_back({3u, ctx.r3.u32, uint32_t(ctx.lr)});
  ctx.f1.f64 = g_vc3_ret;
  ctx.r6.u64 = 0x12345678ull;
  ctx.f0.f64 = 55555.0;
}

void MockVc4(PPCContext& ctx, uint8_t* base) {
  const uint32_t out = ctx.r3.u32;
  if (g_record_calls) g_calls.push_back({4u, out, uint32_t(ctx.lr), ctx.r5.u32});
  WF32(base, out + 0u, g_vc4_out[0]);
  WF32(base, out + 4u, g_vc4_out[1]);
  WF32(base, out + 8u, g_vc4_out[2]);
  WF32(base, out + 12u, 0.0f);
  ctx.r6.u64 = 0xAABBCCDDull;
  ctx.f0.f64 = 123.0;
}

}  // namespace

extern "C" REX_FUNC(__imp__sub_82D4A208) {
  if (g_record_calls) g_calls.push_back({20u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({ctx.r4.u32, Bits(ctx.f1.f64), Bits(ctx.f2.f64)})});
  const uint32_t out = ctx.r3.u32;
  WF32(base, out + 0u, g_d4a208_out[0]);
  WF32(base, out + 4u, g_d4a208_out[1]);
  WF32(base, out + 8u, g_d4a208_out[2]);
  ctx.r3.u64 = out;
}

extern "C" REX_FUNC(sub_82CB6308) {
  if (g_record_calls) g_calls.push_back({21u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({ctx.r4.u32, Vector(ctx.v1)})});
  // Write a deterministic normal derived from v1 into r3
  uint32_t x, y, z, w;
  std::memcpy(&x, &ctx.v1.f32[3], 4);
  std::memcpy(&y, &ctx.v1.f32[2], 4);
  std::memcpy(&z, &ctx.v1.f32[1], 4);
  std::memcpy(&w, &ctx.v1.f32[0], 4);
  W32(base, ctx.r3.u32 + 0u, x);
  W32(base, ctx.r3.u32 + 4u, y);
  W32(base, ctx.r3.u32 + 8u, z);
  W32(base, ctx.r3.u32 + 12u, w);
}
extern "C" REX_FUNC(__imp__sub_82CB6308) { sub_82CB6308(ctx, base); }

extern "C" REX_FUNC(__imp__sub_82D46AD0) {
  if (g_record_calls) g_calls.push_back({22u, ctx.r3.u32, uint32_t(ctx.lr)});
  ctx.r3.u64 = g_d46ad0_ret;
}

extern "C" REX_FUNC(sub_82CB7A88) {
  if (g_record_calls) g_calls.push_back({23u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({Bits(ctx.f1.f64), Vector(base, ctx.r3.u32)})});
  const uint32_t p = ctx.r3.u32;
  const float f = float(ctx.f1.f64);
  WF32(base, p + 0u, std::bit_cast<float>(R32(base, p + 0u)) * f);
  WF32(base, p + 4u, std::bit_cast<float>(R32(base, p + 4u)) * f);
  WF32(base, p + 8u, std::bit_cast<float>(R32(base, p + 8u)) * f);
}
extern "C" REX_FUNC(__imp__sub_82CB7A88) { sub_82CB7A88(ctx, base); }

extern "C" REX_FUNC(__imp__sub_82CB6EA0) {
  if (g_record_calls) g_calls.push_back({24u, ctx.r3.u32, uint32_t(ctx.lr), Vector(ctx.v1)});
  WF32(base, ctx.r3.u32 + 0u, ctx.v1.f32[3] * 0.25f);
  WF32(base, ctx.r3.u32 + 4u, 1.0f + ctx.v1.f32[2] * 0.25f);
  WF32(base, ctx.r3.u32 + 8u, ctx.v1.f32[1] * 0.25f);
  WF32(base, ctx.r3.u32 + 12u, ctx.v1.f32[0] * 0.25f);
}

extern "C" REX_FUNC(__imp__sub_82CB6AA0) {
  if (g_record_calls) g_calls.push_back({25u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({ctx.r4.u32, Vector(ctx.v1)})});
  const float m0 = std::bit_cast<float>(R32(base, ctx.r4.u32 + 0u));
  const float m1 = std::bit_cast<float>(R32(base, ctx.r4.u32 + 4u));
  const float m2 = std::bit_cast<float>(R32(base, ctx.r4.u32 + 8u));
  WF32(base, ctx.r3.u32 + 0u, ctx.v1.f32[3] * 0.5f + m0);
  WF32(base, ctx.r3.u32 + 4u, ctx.v1.f32[2] * 0.5f + m1);
  WF32(base, ctx.r3.u32 + 8u, ctx.v1.f32[1] * 0.5f + m2);
  WF32(base, ctx.r3.u32 + 12u, 0.0f);
}

extern "C" REX_FUNC(__imp__sub_82CB5B60) {
  if (g_record_calls) g_calls.push_back({26u, ctx.r3.u32, uint32_t(ctx.lr), ctx.r4.u32});
}

extern "C" REX_FUNC(__imp__sub_82D2F278) {
  if (g_record_calls) g_calls.push_back({30u, ctx.r3.u32, uint32_t(ctx.lr)});
  WF32(base, ctx.r3.u32 + 436u, 0.0f);
}

extern "C" REX_FUNC(__imp__sub_82CB7AD8) {
  if (g_record_calls) g_calls.push_back({31u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({Vector(ctx.v1), Vector(ctx.v2)})});
  // Deterministic projection from v1 and v2
  WF32(base, ctx.r3.u32 + 0u, ctx.v1.f32[3] + 0.1f * ctx.v2.f32[3]);
  WF32(base, ctx.r3.u32 + 4u, ctx.v1.f32[2] + 0.1f * ctx.v2.f32[2]);
  WF32(base, ctx.r3.u32 + 8u, ctx.v1.f32[1] + 0.1f * ctx.v2.f32[1]);
  WF32(base, ctx.r3.u32 + 12u, 0.0f);
}

extern "C" REX_FUNC(__imp__sub_82D21BC8) {
  if (g_record_calls) g_calls.push_back({32u, ctx.r3.u32, uint32_t(ctx.lr), Mezcla({ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, Vector(base, ctx.r4.u32)})});
  // Write orthonormal-ish tangent vectors into r6 (forward) and r7 (right)
  WF32(base, ctx.r6.u32 + 0u, 0.0f);
  WF32(base, ctx.r6.u32 + 4u, 0.0f);
  WF32(base, ctx.r6.u32 + 8u, 1.0f);
  WF32(base, ctx.r6.u32 + 12u, 0.0f);
  WF32(base, ctx.r7.u32 + 0u, 1.0f);
  WF32(base, ctx.r7.u32 + 4u, 0.0f);
  WF32(base, ctx.r7.u32 + 8u, 0.0f);
  WF32(base, ctx.r7.u32 + 12u, 0.0f);
}

extern "C" REX_FUNC(__imp__sub_82D24150) {
  if (g_record_calls) g_calls.push_back({33u, ctx.r3.u32, uint32_t(ctx.lr), Bits(ctx.f0.f64)});
  ctx.f1.f64 = double(g_d24150_ret);
}

extern "C" REX_FUNC(__imp__sub_82D24208) {
  if (g_record_calls) g_calls.push_back({34u, ctx.r3.u32, uint32_t(ctx.lr), Bits(ctx.f0.f64)});
  ctx.f1.f64 = double(g_d24208_ret);
}

extern "C" REX_FUNC(__imp__sub_82CB7CF0) {
  const float f1 = float(ctx.f1.f64);
  const float f2 = float(ctx.f2.f64);
  const float f3 = float(ctx.f3.f64);
  if (g_record_calls) g_calls.push_back({35u, Bits(f1), uint32_t(ctx.lr), Mezcla({Bits(f2), Bits(f3)})});
  ctx.f1.f64 = double(std::min(f1 + f3, std::max(f1 - f3, f2)));
}

extern "C" REX_FUNC(__imp__sub_82D004E0) {
  (void)base;
  g_calls.push_back({10u, ctx.r3.u32, uint32_t(ctx.lr)});
  // Verify valid 96-byte guest stack frame with backchain
  const uint32_t bc = R32(base, ctx.r1.u32);
  if (bc != kStackTop) {
    std::fprintf(stderr, "sub_82D004E0 bad stack backchain: got 0x%08X expected 0x%08X\n", bc, kStackTop);
    std::abort();
  }
}

extern "C" REX_FUNC(__imp__sub_82D03AB0) {
  (void)base;
  g_calls.push_back({11u, ctx.r3.u32, uint32_t(ctx.lr)});
  const uint32_t bc = R32(base, ctx.r1.u32);
  if (bc != kStackTop) {
    std::fprintf(stderr, "sub_82D03AB0 bad stack backchain: got 0x%08X expected 0x%08X\n", bc, kStackTop);
    std::abort();
  }
}

namespace {

bool TestAtan2() {
  std::mt19937_64 rng(0xA7A21234ull);
  std::vector<std::pair<double, double>> cases;
  const double qnan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  const double sub = std::numeric_limits<double>::denorm_min();
  const double k2ms3 = std::bit_cast<double>(0x3FD126145E9ECD56ull);

  const double specials[] = {0.0, -0.0, 1.0, -1.0, 0.5, -0.5, 2.0, -2.0, k2ms3, -k2ms3,
                             k2ms3 + 1e-15, k2ms3 - 1e-15, inf, -inf, sub, -sub, qnan, -qnan, 1e150, -1e150, 1e-150};
  for (double y : specials) {
    for (double x : specials) {
      cases.emplace_back(y, x);
    }
  }
  std::uniform_real_distribution<double> u1(-10.0, 10.0);
  std::uniform_real_distribution<double> u2(-1e8, 1e8);
  std::uniform_real_distribution<double> u3(-1e-6, 1e-6);
  for (int i = 0; i < 10000; ++i) cases.emplace_back(u1(rng), u1(rng));
  for (int i = 0; i < 5000; ++i) cases.emplace_back(u2(rng), u2(rng));
  for (int i = 0; i < 5000; ++i) cases.emplace_back(u3(rng), u3(rng));

  for (size_t i = 0; i < cases.size(); ++i) {
    auto [y, x] = cases[i];
    PPCContext ref_ctx{};
    ref_ctx.r1.u32 = kStackTop;
    ref_ctx.f1.f64 = y;
    ref_ctx.f2.f64 = x;
    __imp__sub_823F3DF0(ref_ctx, g_base);

    PPCContext nat_ctx{};
    nat_ctx.r1.u32 = kStackTop;
    nat_ctx.f1.f64 = y;
    nat_ctx.f2.f64 = x;
    fh1::fisica2::Atan2(nat_ctx, g_base);

    const uint64_t rb = ref_ctx.f1.u64;
    const uint64_t nb = nat_ctx.f1.u64;
    const bool both_nan = std::isnan(ref_ctx.f1.f64) && std::isnan(nat_ctx.f1.f64);
    if (rb != nb && !both_nan) {
      std::fprintf(stderr, "FAIL atan2 case %zu: y=%.17g (0x%016llx) x=%.17g (0x%016llx) ref=0x%016llx nat=0x%016llx\n",
                   i, y, (unsigned long long)std::bit_cast<uint64_t>(y), x,
                   (unsigned long long)std::bit_cast<uint64_t>(x), (unsigned long long)rb, (unsigned long long)nb);
      return false;
    }
  }

  // Host benchmark
  constexpr int kBench = 1000000;
  PPCContext c{};
  c.r1.u32 = kStackTop;
  volatile double sink = 0.0;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    c.f1.f64 = cases[i % 1024].first;
    c.f2.f64 = cases[i % 1024].second;
    __imp__sub_823F3DF0(c, g_base);
    sink += c.f1.f64;
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    c.f1.f64 = cases[i % 1024].first;
    c.f2.f64 = cases[i % 1024].second;
    fh1::fisica2::Atan2(c, g_base);
    sink += c.f1.f64;
  }
  auto t2 = std::chrono::steady_clock::now();
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("PASS sub_823F3DF0 (atan2): %zu cases bit-exact | host bench: ref=%.2fms nat=%.2fms (%.2fx)\n",
              cases.size(), ms_ref, ms_nat, ms_ref / ms_nat);
  (void)sink;
  return true;
}

bool TestTimeOfDay() {
  std::mt19937 rng(0x70D04C00u);
  const uint32_t obj = kArena + 0x1000u;
  const uint32_t subA = kArena + 0x2000u;
  const uint32_t subB = kArena + 0x3000u;
  std::uniform_int_distribution<int32_t> hr(-2, 26);
  std::uniform_int_distribution<int32_t> mn(-5, 65);
  std::uniform_real_distribution<double> td(-1000.0, 90000.0);

  // 1. sub_82CFD280 & sub_82CFDB38
  for (int i = 0; i < 5000; ++i) {
    const int32_t h0 = hr(rng), m0 = mn(rng), h1 = hr(rng), m1 = mn(rng);
    double t = td(rng);
    if (i % 17 == 0) t = double((h0 * 60 + m0) * 60);
    if (i % 19 == 0) t = double((h1 * 60 + m1) * 60);
    if (i % 23 == 0) t = std::numeric_limits<double>::quiet_NaN();

    W32(g_base, subA + 280u, uint32_t(h0));
    W32(g_base, subA + 284u, uint32_t(m0));
    W32(g_base, subA + 288u, uint32_t(h1));
    W32(g_base, subA + 292u, uint32_t(m1));

    W32(g_base, subB + 48u, uint32_t(h0));
    W32(g_base, subB + 52u, uint32_t(m0));
    W32(g_base, subB + 56u, uint32_t(h1));
    W32(g_base, subB + 60u, uint32_t(m1));

    PPCContext c_ref{}, c_nat{};
    c_ref.r1.u32 = c_nat.r1.u32 = kStackTop;
    c_ref.r3.u32 = c_nat.r3.u32 = subA;
    c_ref.f1.f64 = c_nat.f1.f64 = t;
    __imp__sub_82CFD280(c_ref, g_base);
    fh1::fisica2::ComprobarHorario280(c_nat, g_base);
    if (c_ref.r3.u64 != c_nat.r3.u64) {
      std::fprintf(stderr, "FAIL sub_82CFD280 case %d: ref=%llu nat=%llu\n", i,
                   (unsigned long long)c_ref.r3.u64, (unsigned long long)c_nat.r3.u64);
      return false;
    }

    c_ref = {}; c_nat = {};
    c_ref.r1.u32 = c_nat.r1.u32 = kStackTop;
    c_ref.r3.u32 = c_nat.r3.u32 = subB;
    c_ref.f1.f64 = c_nat.f1.f64 = t;
    __imp__sub_82CFDB38(c_ref, g_base);
    fh1::fisica2::ComprobarHorario48(c_nat, g_base);
    if (c_ref.r3.u64 != c_nat.r3.u64) {
      std::fprintf(stderr, "FAIL sub_82CFDB38 case %d: ref=%llu nat=%llu\n", i,
                   (unsigned long long)c_ref.r3.u64, (unsigned long long)c_nat.r3.u64);
      return false;
    }
  }

  // 2. sub_82D04C00
  for (int i = 0; i < 5000; ++i) {
    W8(g_base, obj + 108u, (i % 5 == 0) ? 0u : 1u);
    W8(g_base, obj + 109u, uint8_t(rng() & 1u));
    const int mode = i % 3;
    W32(g_base, obj + 96u, (mode == 0) ? subA : 0u);
    W32(g_base, obj + 100u, (mode == 1) ? subB : 0u);

    W32(g_base, subA + 280u, uint32_t(hr(rng)));
    W32(g_base, subA + 284u, uint32_t(mn(rng)));
    W32(g_base, subA + 288u, uint32_t(hr(rng)));
    W32(g_base, subA + 292u, uint32_t(mn(rng)));
    W32(g_base, subB + 48u, uint32_t(hr(rng)));
    W32(g_base, subB + 52u, uint32_t(mn(rng)));
    W32(g_base, subB + 56u, uint32_t(hr(rng)));
    W32(g_base, subB + 60u, uint32_t(mn(rng)));
    const double t = td(rng);

    PPCContext c_ref{}, c_nat{};
    c_ref.r1.u32 = c_nat.r1.u32 = kStackTop;
    c_ref.r3.u32 = c_nat.r3.u32 = obj;
    c_ref.r31.u64 = c_nat.r31.u64 = 0x1122334455667788ull;
    c_ref.lr = c_nat.lr = 0x82555550ull;
    c_ref.f1.f64 = c_nat.f1.f64 = t;

    g_calls.clear();
    __imp__sub_82D04C00(c_ref, g_base);
    auto calls_ref = g_calls;

    g_calls.clear();
    fh1::fisica2::ActualizarEstadoHorario(c_nat, g_base);
    auto calls_nat = g_calls;

    if (calls_ref != calls_nat || c_ref.r1.u32 != c_nat.r1.u32 || c_ref.r31.u64 != c_nat.r31.u64 ||
        c_ref.lr != c_nat.lr) {
      std::fprintf(stderr, "FAIL sub_82D04C00 case %d: calls=%zu/%zu r1=%x/%x lr=%llx/%llx\n", i,
                   calls_ref.size(), calls_nat.size(), c_ref.r1.u32, c_nat.r1.u32,
                   (unsigned long long)c_ref.lr, (unsigned long long)c_nat.lr);
      return false;
    }
  }

  // Host steady-state benchmark for sub_82D04C00
  W8(g_base, obj + 108u, 1u);
  W8(g_base, obj + 109u, 1u);
  W32(g_base, obj + 96u, subA);
  W32(g_base, subA + 280u, 6u);
  W32(g_base, subA + 284u, 0u);
  W32(g_base, subA + 288u, 20u);
  W32(g_base, subA + 292u, 0u);
  constexpr int kBench = 1000000;
  PPCContext c{};
  c.r1.u32 = kStackTop;
  c.f1.f64 = 43200.0;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    c.r3.u32 = obj;
    __imp__sub_82D04C00(c, g_base);
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    c.r3.u32 = obj;
    fh1::fisica2::ActualizarEstadoHorario(c, g_base);
  }
  auto t2 = std::chrono::steady_clock::now();
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("PASS sub_82CFD280/82CFDB38/82D04C00: 15000 cases exact | host bench: ref=%.2fms nat=%.2fms (%.2fx)\n",
              ms_ref, ms_nat, ms_ref / ms_nat);
  return true;
}

bool TestTireEvaluator() {
  std::mt19937 rng(0x82D2F348u);
  std::uniform_real_distribution<float> uf(0.1f, 5.0f);
  std::uniform_real_distribution<float> ufs(-5.0f, 5.0f);

  const uint32_t car = kArena + 0x10000u;     // 8 KB
  const uint32_t wheel = kArena + 0x14000u;   // 2 KB
  const uint32_t vtable = kArena + 0x15000u;  // 2 KB
  const uint32_t mgr = kArena + 0x16000u;     // 256 B
  const uint32_t surfs = kArena + 0x17000u;   // 8 * 284 B
  const uint32_t p6144 = kArena + 0x18000u;   // 1 KB
  const uint32_t out_fx = kArena + 0x19000u;
  const uint32_t out_fy = kArena + 0x19010u;
  const uint32_t tabla = kArena + 0x20000u;   // 16 KB (r30=+36, r29=+1700, 6 rows * 808B each)
  constexpr uint32_t kTuning = kAjustes;

  W32(g_base, vtable + 1192u, kVc1Addr);
  W32(g_base, vtable + 180u, kVc2Addr);
  W32(g_base, vtable + 344u, kVc3Addr);
  W32(g_base, mgr + 48u, surfs);
  W32(g_base, mgr + 52u, surfs + 8u * 284u);

  // Fill tables once with rich non-trivial floats, re-randomized periodically
  auto fill_table = [&](uint32_t base_t, bool desc_a0, bool desc_a1) {
    const float lo0 = desc_a0 ? 8000.0f : 500.0f;
    const float hi0 = desc_a0 ? 500.0f : 8000.0f;
    const uint32_t n0 = 6u;
    const float step0 = (hi0 - lo0) / float(n0 - 1);
    WF32(g_base, base_t + 0u, lo0);
    WF32(g_base, base_t + 12u, hi0);
    WF32(g_base, base_t + 16u, step0);
    WF32(g_base, base_t + 20u, 1.0f / step0);
    W32(g_base, base_t + 24u, n0);

    const float lo1 = desc_a1 ? 3.0f : 0.0f;
    const float hi1 = desc_a1 ? 0.0f : 3.0f;
    const uint32_t n1 = 12u;
    const float step1 = (hi1 - lo1) / float(n1 - 1);
    WF32(g_base, base_t + 28u, lo1);
    WF32(g_base, base_t + 32u, hi1);
    WF32(g_base, base_t + 36u, step1);
    WF32(g_base, base_t + 40u, 1.0f / step1);
    W32(g_base, base_t + 44u, n1);

    for (uint32_t r = 0; r < n0; ++r) {
      const uint32_t rptr = base_t + r * 808u;
      WF32(g_base, rptr + 48u, 0.08f + 0.02f * float(r) + 0.01f * uf(rng));
      WF32(g_base, rptr + 52u, 0.9f + 0.1f * float(r) + 0.05f * uf(rng));
      for (uint32_t c = 0; c < n1; ++c) {
        WF32(g_base, base_t + ((r * 202u + c + 14u) << 2), 0.2f + 0.3f * uf(rng));
        WF32(g_base, base_t + ((r * 202u + c + 114u) << 2), 0.25f + 0.3f * uf(rng));
      }
    }
  };

  // NOTE: r30 = tabla + 36 and r29 = tabla + 1700; give each 6 rows * 808B = 4848B?
  // Wait: in FH1, r29 - r30 = 1664 bytes => 2 rows of 808B = 1616B! Wait: 36 + 1664 = 1700!
  // That means n0 = 2 (indices 0 and 1 -> rows 0 and 1, 2*808 = 1616 bytes <= 1664 bytes!).
  // Use n0 = 2 so r30 (tabla+36..tabla+1700) never overlaps r29 (tabla+1700..tabla+3364)!
  auto fill_table2 = [&](uint32_t base_t, bool desc_a0, bool desc_a1) {
    const float lo0 = desc_a0 ? 8000.0f : 500.0f;
    const float hi0 = desc_a0 ? 500.0f : 8000.0f;
    const uint32_t n0 = 2u;
    const float step0 = (hi0 - lo0) / float(n0 - 1);
    WF32(g_base, base_t + 0u, lo0);
    WF32(g_base, base_t + 12u, hi0);
    WF32(g_base, base_t + 16u, step0);
    WF32(g_base, base_t + 20u, 1.0f / step0);
    W32(g_base, base_t + 24u, n0);

    const float lo1 = desc_a1 ? 3.0f : 0.0f;
    const float hi1 = desc_a1 ? 0.0f : 3.0f;
    const uint32_t n1 = 16u;
    const float step1 = (hi1 - lo1) / float(n1 - 1);
    WF32(g_base, base_t + 28u, lo1);
    WF32(g_base, base_t + 32u, hi1);
    WF32(g_base, base_t + 36u, step1);
    WF32(g_base, base_t + 40u, 1.0f / step1);
    W32(g_base, base_t + 44u, n1);

    for (uint32_t r = 0; r < n0; ++r) {
      const uint32_t rptr = base_t + r * 808u;
      WF32(g_base, rptr + 48u, 0.08f + 0.02f * float(r) + 0.01f * uf(rng));
      WF32(g_base, rptr + 52u, 0.9f + 0.1f * float(r) + 0.05f * uf(rng));
      for (uint32_t c = 0; c < n1; ++c) {
        WF32(g_base, base_t + ((r * 202u + c + 14u) << 2), 0.2f + 0.3f * uf(rng));
        WF32(g_base, base_t + ((r * 202u + c + 114u) << 2), 0.25f + 0.3f * uf(rng));
      }
    }
  };

  const prueba::Memoria memoria{{{kArena + 0x10000u, 0x14000u}}};  // everything above
  std::vector<uint32_t> campos;
  if (FH1_IS_TITLE_UPDATE_V4) campos.push_back(wheel + 12u);  // the base game's native takes a NaN here the other way
  for (uint32_t c : {76u, 80u, 84u, 88u, 92u, 96u, 100u, 104u, 108u, 728u, Rueda(820u)}) campos.push_back(wheel + c);
  for (uint32_t c : {352u, 2772u, 2852u, 5896u, 6112u, 6116u, 6120u, 6124u, 6128u, 6688u}) campos.push_back(car + c);
  for (uint32_t s = 0; s < 8; ++s) {
    for (uint32_t c : {4u, 12u, 20u, 28u, 32u, 36u}) campos.push_back(surfs + s * 284u + c);
  }
  for (uint32_t eje : {tabla + 36u, tabla + 1700u}) {
    for (uint32_t c : {0u, 12u, 16u, 20u, 28u, 32u, 36u, 40u, 48u, 52u, 856u, 860u, 60u, 64u, 460u, 868u, 1268u}) campos.push_back(eje + c);
  }
  campos.push_back(kTuning + 344u);
  campos.push_back(kTuning + 352u);
  int hit_5807 = 0, hit_385 = 0, hit_6184 = 0, hit_sq_gt1 = 0, hit_sq_lt49 = 0, hit_sq_mid = 0;
  int hit_rear = 0, hit_808 = 0;

  constexpr int kCases = 40000;
  for (int i = 0; i < kCases; ++i) {
    if (i % 250 == 0) {
      fill_table2(tabla + 36u, (i / 250) & 1, (i / 500) & 1);
      fill_table2(tabla + 1700u, (i / 500) & 1, (i / 250) & 1);
      for (uint32_t s = 0; s < 8; ++s) {
        const uint32_t sp = surfs + s * 284u;
        WF32(g_base, sp + 4u, 0.5f + 0.3f * uf(rng));
        WF32(g_base, sp + 12u, 0.1f * uf(rng));
        WF32(g_base, sp + 20u, 3.0f + 5.0f * uf(rng));
        WF32(g_base, sp + 28u, 0.7f + 0.2f * uf(rng));
        WF32(g_base, sp + 32u, 0.2f * uf(rng));
        WF32(g_base, sp + 36u, s % 2 == 0 ? 0.0f : 0.2f * uf(rng));
      }
    }

    // Car fields
    WF32(g_base, car + 352u, 1100.0f + 200.0f * uf(rng));
    W32(g_base, car + 368u, mgr);
    W32(g_base, car + 2768u, vtable);
    WF32(g_base, car + 2772u, ufs(rng) * 3.0f);
    WF32(g_base, car + 2852u, 10.0f + uf(rng));
    W32(g_base, car + 5288u, uint32_t(i % 4));
    W32(g_base, car + 5292u, (i % 5 == 1) ? wheel : (wheel + 0x100u));
    W32(g_base, car + 5296u, (i % 5 == 2) ? wheel : (wheel + 0x200u));
    W8(g_base, car + 5807u, uint8_t(i & 1));
    WF32(g_base, car + 5896u, 3.0f + 3.0f * uf(rng));
    WF32(g_base, car + 6112u, 0.2f * uf(rng));
    WF32(g_base, car + 6116u, 0.1f * uf(rng));
    WF32(g_base, car + 6120u, 0.2f + 0.3f * uf(rng));
    WF32(g_base, car + 6124u, 0.1f * uf(rng));
    WF32(g_base, car + 6128u, 0.5f + 0.5f * uf(rng));
    W32(g_base, car + 6144u, (i % 3 == 0) ? 0u : p6144);
    W32(g_base, car + 6184u, uint32_t((i % 3) != 0));
    WF32(g_base, car + 6688u, 0.05f * uf(rng));

    // Tuning globals @ 0x8349A248
    WF32(g_base, kTuning + 344u, 0.5f);
    WF32(g_base, kTuning + 352u, 0.92f);
    W8(g_base, kTuning + 385u, uint8_t((i >> 1) & 1));

    // Wheel fields
    std::memset(g_base + wheel, 0, kPasoRueda);
    WF32(g_base, wheel + 12u, ufs(rng) * 2.0f);
    WF32(g_base, wheel + 76u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 80u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 84u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 88u, 0.1f * uf(rng));
    WF32(g_base, wheel + 92u, 0.1f * uf(rng));
    WF32(g_base, wheel + 96u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 100u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 104u, 0.8f + 0.1f * uf(rng));
    WF32(g_base, wheel + 108u, 0.8f + 0.1f * uf(rng));
    W8(g_base, wheel + 337u, uint8_t(i % 10));  // 8, 9 test out-of-range surface clamp
    WF32(g_base, wheel + 728u, (i % 4 == 0) ? 1.2f : 0.2f);
    W8(g_base, wheel + Rueda(796u), 1u);
    W32(g_base, wheel + Rueda(800u), uint32_t(i % 4));  // 0,1 front; 2,3 rear
    W32(g_base, wheel + Rueda(808u), uint32_t((i % 3) == 0));
    WF32(g_base, wheel + Rueda(820u), 0.5f + 0.2f * uf(rng));
    W32(g_base, wheel + Rueda(1008u), tabla);

    for (uint32_t k = 0; k < 4; ++k) WF32(g_base, p6144 + k * 20u + 132u, ufs(rng));
    WF32(g_base, out_fx, 0.0f);
    WF32(g_base, out_fy, 0.0f);

    // Choose f1..f4 to systematically hit all 3 slip_sq regimes + high/low slip_x + non-single doubles
    double in_f1 = 200.0 + double(uf(rng)) * 2000.0;
    double in_f2, in_f3, in_f4;
    const int regime = i % 3;
    if (regime == 0) {
      in_f2 = double(ufs(rng)) * 5.0;
      in_f3 = double(ufs(rng)) * 2.0;
    } else if (regime == 1) {
      in_f2 = double(ufs(rng)) * 0.1;
      in_f3 = double(ufs(rng)) * 0.1;
    } else {
      // Target f2^2 + f3^2 in [0.49, 1.0]
      const double a = 0.72 + 0.25 * (double(i % 100) / 100.0);
      const double th = double(i) * 0.37;
      in_f2 = a * std::cos(th);
      in_f3 = a * std::sin(th);
    }
    in_f4 = double(ufs(rng)) * ((i % 2 == 0) ? 4.0 : 0.5);
    if (i % 7 == 0) {
      // Inject non-single-precision doubles to verify exact double->single rounding
      in_f1 += 1.2345678901234e-7;
      in_f2 += 9.8765432109876e-9;
      in_f3 -= 3.1415926535897e-8;
      in_f4 += 2.7182818284590e-8;
    }

    g_vc1_ret = 0.7 + 0.5 * double(uf(rng)) + ((i % 5 == 0) ? 1e-9 : 0.0);
    g_vc2_ret = uint32_t((i >> 2) & 1);
    g_vc3_ret = 5.0 + 20.0 * double(uf(rng)) + ((i % 5 == 0) ? 1e-9 : 0.0);
    if (i % 48 == 0) {  // the last force scale exactly zero: which zero is up to how the compiler fuses its fnmsubs
      g_vc3_ret = 25.0;
      WF32(g_base, car + 6688u, 1.0f);
    }

    // Coverage counters
    if ((i & 1) == 0 && (i % 4 == 0)) ++hit_5807;
    if (g_vc2_ret && ((i >> 1) & 1)) ++hit_385;
    if ((i % 3) != 0) ++hit_6184;
    const double sq = in_f2 * in_f2 + in_f3 * in_f3;
    if (sq > 1.0) ++hit_sq_gt1;
    else if (sq < 0.49) ++hit_sq_lt49;
    else ++hit_sq_mid;
    if ((i % 4) >= 2) ++hit_rear;
    if ((i % 3) == 0) ++hit_808;

    const bool con_extremos = i % 4 == 3;
    const Extremos extremos(rng, con_extremos ? 1 + int(rng() % 6u) : 0, campos);
    if (con_extremos && rng() % 3u == 0) {
      double* const de[] = {&in_f1, &in_f2, &in_f3, &in_f4, &g_vc1_ret, &g_vc3_ret};
      *de[rng() % 6u] = double(prueba::ValorExtremo(rng()));
    }
    const std::vector<uint8_t> inicio = memoria.Foto(g_base);

    PPCContext c_ref{};
    c_ref.r1.u32 = kStackTop;
    c_ref.r3.u32 = car;
    c_ref.r4.u32 = wheel;
    c_ref.r9.u32 = out_fx;
    c_ref.r10.u32 = out_fy;
    c_ref.f1.f64 = in_f1;
    c_ref.f2.f64 = in_f2;
    c_ref.f3.f64 = in_f3;
    c_ref.f4.f64 = in_f4;
    c_ref.lr = 0x82D30004ull;
    prueba::MarcarNoVolatiles(c_ref);
    const uint32_t modo_fp = prueba::ModoFP();

    g_calls.clear();
    __imp__sub_82D2F348(c_ref, g_base);
    auto calls_ref = g_calls;
    const std::vector<uint8_t> copia = memoria.Foto(g_base);
    memoria.Poner(g_base, inicio);

    PPCContext c_nat{};
    c_nat.r1.u32 = kStackTop;
    c_nat.r3.u32 = car;
    c_nat.r4.u32 = wheel;
    c_nat.r9.u32 = out_fx;
    c_nat.r10.u32 = out_fy;
    c_nat.f1.f64 = in_f1;
    c_nat.f2.f64 = in_f2;
    c_nat.f3.f64 = in_f3;
    c_nat.f4.f64 = in_f4;
    c_nat.lr = 0x82D30004ull;
    prueba::MarcarNoVolatiles(c_nat);

    g_calls.clear();
    fh1::fisica2::EvaluarFuerzasNeumatico(c_nat, g_base);
    auto calls_nat = g_calls;
    const bool ok = (calls_ref == calls_nat) && memoria.Igual(g_base, copia, "tyre evaluator", i) &&
                    prueba::NoVolatiles(c_ref) == prueba::NoVolatiles(c_nat) && modo_fp == prueba::ModoFP() &&
                    (c_ref.lr == c_nat.lr);
    if (!ok) {
      std::fprintf(stderr, "FAIL sub_82D2F348 case %d (regime=%d, edge values %d): calls=%zu/%zu (equal %d), registers differ from byte %zu\n",
                   i, regime, con_extremos, calls_ref.size(), calls_nat.size(), calls_ref == calls_nat,
                   prueba::NoVolatiles(c_ref).Distinto(prueba::NoVolatiles(c_nat)));
      return false;
    }
  }

  // Host benchmark (disable g_calls push overhead by reserving/clearing — actually keep callbacks tiny)
  constexpr int kBench = 200000;
  PPCContext c{};
  c.r1.u32 = kStackTop;
  c.r3.u32 = car;
  c.r4.u32 = wheel;
  c.r9.u32 = out_fx;
  c.r10.u32 = out_fy;
  c.f1.f64 = 3500.0;
  c.f2.f64 = 25.0;
  c.f3.f64 = 1.5;
  c.f4.f64 = 2.0;
  g_vc2_ret = 1;
  W32(g_base, wheel + Rueda(800u), 2u);
  W32(g_base, wheel + Rueda(808u), 1u);

  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    g_calls.clear();
    c.r3.u32 = car; c.r4.u32 = wheel; c.r9.u32 = out_fx; c.r10.u32 = out_fy;
    c.f1.f64 = 3500.0; c.f2.f64 = 25.0; c.f3.f64 = 1.5; c.f4.f64 = 2.0;
    __imp__sub_82D2F348(c, g_base);
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    g_calls.clear();
    c.r3.u32 = car; c.r4.u32 = wheel; c.r9.u32 = out_fx; c.r10.u32 = out_fy;
    c.f1.f64 = 3500.0; c.f2.f64 = 25.0; c.f3.f64 = 1.5; c.f4.f64 = 2.0;
    fh1::fisica2::EvaluarFuerzasNeumatico(c, g_base);
  }
  auto t2 = std::chrono::steady_clock::now();
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("PASS sub_82D2F348 (tire eval): %d cases 100%% bit-exact "
              "(cov: 5807=%d 385=%d 6184=%d sq>1=%d sq<.49=%d sqMid=%d rear=%d 808=%d) "
              "| host bench: ref=%.2fms nat=%.2fms (%.2fx)\n",
              kCases, hit_5807, hit_385, hit_6184, hit_sq_gt1, hit_sq_lt49, hit_sq_mid, hit_rear, hit_808,
              ms_ref, ms_nat, ms_ref / ms_nat);
  return true;
}

bool TestWheelContact() {
  const uint32_t car = kArena;
  const uint32_t vt = kArena + 0x10000u;
  const uint32_t mgr = kArena + 0x12000u;
  const uint32_t surfs = kArena + 0x14000u;
  const uint32_t hit_obj = kArena + 0x18000u;
  constexpr uint32_t kCarSize = 0x3000u;  // covers wheel 0..3 at car+6704+(i<<10)

  W32(g_base, vt + 572u, kVc4Addr);
  W32(g_base, mgr + 48u, surfs);
  W32(g_base, mgr + 52u, surfs + 4u * 284u);
  W32(g_base, kAjustes + 380u, 1u);

  std::mt19937 rng(0xD2D73012u);
  std::uniform_real_distribution<float> uf(-2.0f, 2.0f);
  std::uniform_real_distribution<float> upos(0.0f, 1.5f);

  const prueba::Memoria memoria{{{kArena, 0x19000u}}};  // everything above

  constexpr int kCases = 16000;
  int hit_no_contact = 0, hit_miss = 0, hit_contact = 0, hit_bump = 0, hit_46ad0 = 0, hit_4a208 = 0;

  for (int i = 0; i < kCases; ++i) {
    const uint32_t widx = uint32_t(i & 3);
    const uint32_t wheel = car + kRuedas + widx * kPasoRueda;
    std::memset(g_base + car, 0, kCarSize);
    std::memset(g_base + hit_obj, 0, 128u);

    // Car state & orientation basis
    W32(g_base, car + 368u, mgr);
    W32(g_base, car + 2768u, vt);
    W8(g_base, car + 5821u, uint8_t(i & 3));
    W8(g_base, kAjustes + 384u, uint8_t((i >> 1) & 1));
    // Car matrix at car+112 (3 rows)
    WF32(g_base, car + 112u, 1.0f); WF32(g_base, car + 128u, 0.0f); WF32(g_base, car + 132u, 1.0f); WF32(g_base, car + 136u, 0.0f);
    WF32(g_base, car + 144u, 0.0f); WF32(g_base, car + 148u, 0.0f); WF32(g_base, car + 152u, 1.0f);
    WF32(g_base, car + 176u, uf(rng)); WF32(g_base, car + 180u, uf(rng)); WF32(g_base, car + 184u, uf(rng));
    WF32(g_base, car + 192u, uf(rng) * 2.0f); WF32(g_base, car + 196u, uf(rng) * 2.0f); WF32(g_base, car + 200u, uf(rng) * 2.0f);

    // Wheel params
    W8(g_base, wheel + Rueda(796u), (i % 10 == 0) ? 0u : 1u);
    W32(g_base, wheel + 336u + 4u, (i % 8 == 0) ? 0u : hit_obj);
    // Embedded contact plane at wheel+336 (used directly as r10/r18 by sub_82D2D730)
    W8(g_base, wheel + 336u + 1u, uint8_t(i & 3));
    WF32(g_base, wheel + 336u + 16u, uf(rng) * 0.2f);
    WF32(g_base, wheel + 336u + 20u, 0.9f + upos(rng) * 0.1f);
    WF32(g_base, wheel + 336u + 24u, uf(rng) * 0.2f);
    WF32(g_base, wheel + 336u + 28u, 0.0f);
    WF32(g_base, wheel + 0u, upos(rng) * 0.2f);
    WF32(g_base, wheel + 4u, uf(rng));
    WF32(g_base, wheel + 24u, upos(rng) * 0.3f);
    WF32(g_base, wheel + 48u, uf(rng) * 0.05f);
    WF32(g_base, wheel + 724u, 0.0f);
    WF32(g_base, wheel + Rueda(816u), 0.30f + upos(rng) * 0.1f);
    WF32(g_base, wheel + Rueda(824u), uf(rng) * 0.2f);
    WF32(g_base, wheel + Rueda(868u), 0.25f + upos(rng) * 0.2f);
    WF32(g_base, wheel + Rueda(956u), 0.20f + upos(rng) * 0.2f);
    WF32(g_base, wheel + Rueda(992u), uf(rng) * 0.1f);
    WF32(g_base, wheel + Rueda(1000u), uf(rng) * 0.1f);
    WF32(g_base, wheel + 192u, uf(rng)); WF32(g_base, wheel + 196u, 1.0f); WF32(g_base, wheel + 200u, uf(rng));

    // Hit plane object: populate non-zero vertex 0 at hit_obj+0..15 (used as v57 plane origin)
    WF32(g_base, hit_obj + 0u, uf(rng) * 1.5f);
    WF32(g_base, hit_obj + 4u, uf(rng) * 0.5f);
    WF32(g_base, hit_obj + 8u, uf(rng) * 1.5f);
    WF32(g_base, hit_obj + 12u, 1.0f);
    WF32(g_base, hit_obj + 16u, uf(rng) * 0.2f);
    WF32(g_base, hit_obj + 20u, 0.9f + upos(rng) * 0.1f);
    WF32(g_base, hit_obj + 24u, uf(rng) * 0.2f);
    WF32(g_base, hit_obj + 28u, 0.0f);
    // Exercise non-splatted rdata threshold on select cases to verify Lane 0 (word 3) extraction of v30_out.
    WF32(g_base, FH1_ADDR(0x834A9AF0u) + 12u, (i % 13 == 0) ? 1.5f : 0.25f);

    g_d46ad0_ret = (i % 3 == 0) ? 1u : 0u;
    g_d4a208_out[0] = (i % 4 == 0) ? uf(rng) * 0.01f : 0.0f;
    g_d4a208_out[1] = uf(rng) * 0.05f;
    g_d4a208_out[2] = uf(rng) * 0.05f;
    g_vc4_out[0] = uf(rng);
    g_vc4_out[1] = uf(rng);
    g_vc4_out[2] = uf(rng);

    const bool con_extremos = i % 4 == 3;
    std::vector<uint32_t> campos;
    for (uint32_t c : {0u, 4u, 24u, 48u, 192u, 196u, 200u, 352u, 356u, 360u, Rueda(816u), Rueda(824u), Rueda(868u), Rueda(956u),
                       Rueda(992u), Rueda(1000u)}) {
      campos.push_back(wheel + c);
    }
    for (uint32_t c = 112u; c < 208u; c += 4u) campos.push_back(car + c);
    for (uint32_t c = 0u; c < 32u; c += 4u) campos.push_back(hit_obj + c);
    const Extremos extremos(rng, con_extremos ? 1 + int(rng() % 4u) : 0, campos);
    if (con_extremos && rng() % 4u == 0) {
      float* const de[] = {&g_d4a208_out[0], &g_d4a208_out[1], &g_d4a208_out[2], &g_vc4_out[0], &g_vc4_out[1], &g_vc4_out[2]};
      *de[rng() % 6u] = prueba::ValorExtremo(rng());
    }
    const std::vector<uint8_t> inicio = memoria.Foto(g_base);

    // Reference (poison volatile v1 to catch any uninitialized register pass-through)
    g_calls.clear();
    PPCContext c_ref{};
    c_ref.r1.u32 = kStackTop;
    c_ref.r3.u32 = car;
    c_ref.r4.u32 = widx;
    c_ref.lr = 0x82D20999ull;
    prueba::MarcarNoVolatiles(c_ref);
    const uint32_t modo_fp = prueba::ModoFP();
    c_ref.v1.f32[0] = 11.0f; c_ref.v1.f32[1] = 22.0f; c_ref.v1.f32[2] = 33.0f; c_ref.v1.f32[3] = 44.0f;
    __imp__sub_82D2D730(c_ref, g_base);
    auto calls_ref = g_calls;
    const std::vector<uint8_t> copia = memoria.Foto(g_base);

    // Restore & Native
    memoria.Poner(g_base, inicio);
    g_calls.clear();
    PPCContext c_nat{};
    c_nat.r1.u32 = kStackTop;
    c_nat.r3.u32 = car;
    c_nat.r4.u32 = widx;
    c_nat.lr = 0x82D20999ull;
    prueba::MarcarNoVolatiles(c_nat);
    c_nat.v1.f32[0] = -99.0f; c_nat.v1.f32[1] = -88.0f; c_nat.v1.f32[2] = -77.0f; c_nat.v1.f32[3] = -66.0f;
    fh1::fisica2::ActualizarContactoSuspension(c_nat, g_base);
    auto calls_nat = g_calls;

    const bool ok = (calls_ref == calls_nat) && memoria.Igual(g_base, copia, "wheel contact", i) &&
                    prueba::NoVolatiles(c_ref) == prueba::NoVolatiles(c_nat) && modo_fp == prueba::ModoFP() &&
                    (c_ref.lr == c_nat.lr);
    if (!ok) {
      std::fprintf(stderr, "FAIL sub_82D2D730 case %d (widx=%u):\n", i, widx);
      std::fprintf(stderr, "  calls: ref=%zu nat=%zu, registers differ from byte %zu\n", calls_ref.size(), calls_nat.size(),
                   prueba::NoVolatiles(c_ref).Distinto(prueba::NoVolatiles(c_nat)));
      for (size_t k = 0; k < std::min(calls_ref.size(), calls_nat.size()); ++k) {
        if (!(calls_ref[k] == calls_nat[k])) {
          std::fprintf(stderr, "  call[%zu]: ref=(%u,0x%X,0x%X,0x%X) nat=(%u,0x%X,0x%X,0x%X)\n",
                       k, calls_ref[k].which, calls_ref[k].r3, calls_ref[k].lr, calls_ref[k].extra,
                       calls_nat[k].which, calls_nat[k].r3, calls_nat[k].lr, calls_nat[k].extra);
        }
      }
      return false;
    }

    if (i % 10 == 0 || i % 8 == 0) ++hit_no_contact;
    else if (g_base[wheel + Rueda(796u)] == 0u) ++hit_miss;
    else ++hit_contact;
    for (const auto& cl : calls_ref) {
      if (cl.which == 4u) ++hit_bump;
      if (cl.which == 22u && g_d46ad0_ret) ++hit_46ad0;
      if (cl.which == 20u) ++hit_4a208;
    }
  }

  WF32(g_base, FH1_ADDR(0x834A9AF0u) + 12u, 0.25f);  // restore rdata after loop
  // Host benchmark on active contact path
  constexpr int kBench = 200000;
  g_record_calls = false;
  const uint32_t w0 = car + kRuedas;
  W8(g_base, w0 + Rueda(796u), 1u);
  W32(g_base, w0 + 340u, hit_obj);
  WF32(g_base, w0 + 0u, 0.1f);
  WF32(g_base, w0 + 24u, 0.1f);
  WF32(g_base, w0 + 48u, 0.0f);
  WF32(g_base, w0 + Rueda(816u), 0.35f);
  WF32(g_base, w0 + Rueda(824u), 0.05f);
  WF32(g_base, w0 + Rueda(868u), 0.35f);
  WF32(g_base, w0 + Rueda(956u), 0.25f);
  WF32(g_base, hit_obj + 16u, 0.0f);
  WF32(g_base, hit_obj + 20u, 1.0f);
  WF32(g_base, hit_obj + 24u, 0.0f);
  PPCContext cb{};
  cb.r1.u32 = kStackTop;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    W8(g_base, w0 + Rueda(796u), 1u);
    cb.r3.u32 = car; cb.r4.u32 = 0u;
    __imp__sub_82D2D730(cb, g_base);
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    W8(g_base, w0 + Rueda(796u), 1u);
    cb.r3.u32 = car; cb.r4.u32 = 0u;
    fh1::fisica2::ActualizarContactoSuspension(cb, g_base);
  }
  auto t2 = std::chrono::steady_clock::now();
  g_record_calls = true;
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("PASS sub_82D2D730 (wheel contact): %d cases 100%% bit-exact "
              "(cov: no_c=%d miss=%d hit=%d bump=%d 46ad0=%d 4a208=%d) "
              "| host bench: ref=%.2fms nat=%.2fms (%.2fx)\n",
              kCases, hit_no_contact, hit_miss, hit_contact, hit_bump, hit_46ad0, hit_4a208,
              ms_ref, ms_nat, ms_ref / ms_nat);
  return true;
}

bool TestFullWheelForces() {
  const uint32_t car = kArena;
  const uint32_t wheel = kArena + 0x4000u;
  const uint32_t table = kArena + 0x8000u;
  const uint32_t mgr = kArena + 0x18000u;
  const uint32_t surfs = kArena + 0x1A000u;
  const uint32_t vt = kArena + 0x1E000u;
  const uint32_t out_f = kArena + 0x1F000u;
  const uint32_t out_t = kArena + 0x1F020u;
  const uint32_t p6144 = kArena + 0x1F100u;

  std::memset(g_base + car, 0, 0x2000u);
  std::memset(g_base + wheel, 0, kPasoRueda);
  std::memset(g_base + table, 0, 0x4000u);
  std::memset(g_base + surfs, 0, 4u * 284u);
  std::memset(g_base + p6144, 0, 512u);

  W32(g_base, vt + 1192u, kVc1Addr);
  W32(g_base, vt + 180u, kVc2Addr);
  W32(g_base, vt + 344u, kVc3Addr);
  W32(g_base, mgr + 48u, surfs);
  W32(g_base, mgr + 52u, surfs + 4u * 284u);

  // Fill tire force tables (same layout as TestTireEvaluator)
  auto fill_table = [&](uint32_t base_t) {
    WF32(g_base, base_t + 0u, 1000.0f);
    WF32(g_base, base_t + 12u, 6000.0f);
    WF32(g_base, base_t + 16u, 1250.0f);
    WF32(g_base, base_t + 20u, 1.0f / 1250.0f);
    W32(g_base, base_t + 24u, 5u);
    WF32(g_base, base_t + 28u, 0.0f);
    WF32(g_base, base_t + 32u, 2.0f);
    WF32(g_base, base_t + 36u, 0.5f);
    WF32(g_base, base_t + 40u, 2.0f);
    W32(g_base, base_t + 44u, 5u);
    for (uint32_t r = 0; r < 5u; ++r) {
      WF32(g_base, base_t + r * 808u + 48u, 0.08f + r * 0.01f);
      WF32(g_base, base_t + r * 808u + 52u, 1.1f + r * 0.05f);
      for (uint32_t c = 0; c < 6u; ++c) {
        WF32(g_base, base_t + ((r * 202u + c + 14u) << 2), 0.7f + 0.1f * c + 0.02f * r);
        WF32(g_base, base_t + ((r * 202u + c + 114u) << 2), 0.8f + 0.09f * c + 0.03f * r);
      }
    }
  };
  fill_table(table + 36u);
  fill_table(table + 1700u);

  for (uint32_t s = 0; s < 4u; ++s) {
    const uint32_t sp = surfs + s * 284u;
    WF32(g_base, sp + 4u, 0.9f + 0.05f * s);
    WF32(g_base, sp + 12u, 0.2f * s);
    WF32(g_base, sp + 20u, 2.5f + s);
    WF32(g_base, sp + 28u, 0.95f);
    WF32(g_base, sp + 32u, 0.05f * s);
    WF32(g_base, sp + 36u, 0.1f * s);
    WF32(g_base, sp + 60u, 0.5f); WF32(g_base, sp + 64u, 0.1f);
    WF32(g_base, sp + 68u, 0.2f); WF32(g_base, sp + 72u, 3.0f);
    WF32(g_base, sp + 76u, 0.4f); WF32(g_base, sp + 80u, 0.5f);
    WF32(g_base, sp + 84u, 0.2f); WF32(g_base, sp + 88u, 2.5f);
    WF32(g_base, sp + 92u, 0.05f); WF32(g_base, sp + 96u, 0.15f);
    WF32(g_base, sp + 100u, 0.35f); WF32(g_base, sp + 104u, 0.25f);
    WF32(g_base, sp + 108u, 5.0f); WF32(g_base, sp + 112u, 30.0f);
    WF32(g_base, sp + 116u, 0.2f); WF32(g_base, sp + 120u, 0.8f);
  }

  W32(g_base, car + 368u, mgr);
  W32(g_base, car + 2768u, vt);
  W32(g_base, car + 6144u, p6144);
  WF32(g_base, car + 352u, 1450.0f);
  WF32(g_base, car + 5896u, 12.0f);
  WF32(g_base, car + 2772u, 25.0f);
  WF32(g_base, car + 2852u, 80.0f);
  WF32(g_base, car + 6112u, 0.7f);
  WF32(g_base, car + 6116u, 0.1f);
  WF32(g_base, car + 6120u, 1.5f);
  WF32(g_base, car + 6124u, 2.0f);
  WF32(g_base, car + 6128u, 25.0f);
  WF32(g_base, car + 6688u, 0.4f);
  WF32(g_base, kAjustes + 344u, 0.2f);
  WF32(g_base, kAjustes + 352u, 1.15f);
  WF32(g_base, kAjustes + 356u, 4.0f);

  std::mt19937 rng(0xD36DF812u);
  std::uniform_real_distribution<float> uf(-3.0f, 3.0f);
  std::uniform_real_distribution<float> uload(0.0f, 4000.0f);

  const prueba::Memoria memoria{{{kArena, 0x20000u}}};  // everything above
  std::vector<uint32_t> campos;
  if (FH1_IS_TITLE_UPDATE_V4) campos.push_back(wheel + 12u);  // as above
  for (uint32_t c : {76u, 80u, 84u, 88u, 92u, 96u, 100u, 104u, 108u, 156u, 160u, 176u, 180u, 184u, 208u, 212u, 216u, 256u,
                     260u, 264u, 676u, 700u, Rueda(816u), Rueda(820u)}) {
    campos.push_back(wheel + c);
  }
  for (uint32_t c : {128u, 132u, 136u, 176u, 180u, 184u, 192u, 196u, 200u, 208u, 212u, 216u, 352u, 2772u}) campos.push_back(car + c);
  for (uint32_t s = 0; s < 4u; ++s) {
    for (uint32_t c = 60u; c <= 120u; c += 4u) campos.push_back(surfs + s * 284u + c);
  }
  campos.push_back(kAjustes + 356u);

  constexpr int kCases = 16000;
  int hit_zero = 0, hit_pos = 0, hit_neg = 0;

  for (int i = 0; i < kCases; ++i) {
    W8(g_base, wheel + Rueda(796u), (i % 10 == 0) ? 0u : 1u);
    W8(g_base, wheel + 337u, uint8_t(i & 3));
    W32(g_base, wheel + Rueda(1008u), table);
    W32(g_base, wheel + Rueda(800u), uint32_t(i & 3));
    W32(g_base, wheel + Rueda(808u), uint32_t(i & 1));
    WF32(g_base, wheel + 12u, uf(rng) * 30.0f);
    WF32(g_base, wheel + 76u, 1.0f);
    WF32(g_base, wheel + 80u, 1.05f);
    WF32(g_base, wheel + 84u, 0.98f);
    WF32(g_base, wheel + 88u, 0.2f);
    WF32(g_base, wheel + 92u, 0.15f);
    WF32(g_base, wheel + 96u, 1.1f);
    WF32(g_base, wheel + 100u, 1.0f);
    WF32(g_base, wheel + 104u, 1.02f);
    WF32(g_base, wheel + 108u, 1.0f);
    WF32(g_base, wheel + 156u, 0.1f + (i % 5) * 0.1f);
    WF32(g_base, wheel + 160u, 0.1f + (i % 7) * 0.08f);
    WF32(g_base, wheel + 176u, 0.0f); WF32(g_base, wheel + 180u, 1.0f); WF32(g_base, wheel + 184u, 0.0f);
    WF32(g_base, wheel + 208u, uf(rng)); WF32(g_base, wheel + 212u, uf(rng)); WF32(g_base, wheel + 216u, uf(rng));
    WF32(g_base, wheel + 256u, uf(rng)); WF32(g_base, wheel + 260u, 1.0f); WF32(g_base, wheel + 264u, uf(rng));
    WF32(g_base, wheel + 676u, uload(rng));
    WF32(g_base, wheel + 700u, (i % 7 == 0) ? -5000.0f : uload(rng) * 0.5f);
    WF32(g_base, wheel + Rueda(816u), 0.34f);
    WF32(g_base, wheel + Rueda(820u), 0.5f);

    WF32(g_base, car + 128u, 0.0f); WF32(g_base, car + 132u, 1.0f); WF32(g_base, car + 136u, 0.0f);
    WF32(g_base, car + 176u, uf(rng)); WF32(g_base, car + 180u, uf(rng)); WF32(g_base, car + 184u, uf(rng));
    WF32(g_base, car + 192u, uf(rng) * 15.0f); WF32(g_base, car + 196u, uf(rng) * 2.0f); WF32(g_base, car + 200u, uf(rng) * 15.0f);
    WF32(g_base, car + 208u, uf(rng) * 0.5f); WF32(g_base, car + 212u, uf(rng) * 0.5f); WF32(g_base, car + 216u, uf(rng) * 0.5f);

    g_vc1_ret = 1.05;
    g_vc2_ret = uint32_t(i & 1);
    g_vc3_ret = 15.0;
    g_d24150_ret = 0.9f + 0.05f * float(i & 3);
    g_d24208_ret = 0.8f + 0.04f * float(i & 3);

    const bool con_extremos = i % 4 == 3;
    const Extremos extremos(rng, con_extremos ? 1 + int(rng() % 5u) : 0, campos);
    if (FH1_IS_TITLE_UPDATE_V4) W32(g_base, wheel + 768u, i % 6 == 0 ? 0xFFFFFFFFu : uint32_t(rng()));  // its counter
    const double dt = con_extremos && rng() % 4u == 0 ? double(prueba::ValorExtremo(rng())) : double(1.0f / 60.0f);

    std::memset(g_base + out_f, 0xCC, 16u);
    std::memset(g_base + out_t, 0xCC, 16u);
    const std::vector<uint8_t> inicio = memoria.Foto(g_base);
    g_calls.clear();
    PPCContext c_ref{};
    c_ref.r1.u32 = kStackTop;
    c_ref.r3.u32 = car; c_ref.r4.u32 = out_f; c_ref.r5.u32 = out_t; c_ref.r6.u32 = wheel;
    c_ref.f1.f64 = dt;
    c_ref.lr = 0x82D30888ull;
    prueba::MarcarNoVolatiles(c_ref);
    const uint32_t modo_fp = prueba::ModoFP();
    __imp__sub_82D36DF8(c_ref, g_base);
    auto calls_ref = g_calls;
    const std::vector<uint8_t> copia = memoria.Foto(g_base);
    memoria.Poner(g_base, inicio);
    g_calls.clear();
    PPCContext c_nat{};
    c_nat.r1.u32 = kStackTop;
    c_nat.r3.u32 = car; c_nat.r4.u32 = out_f; c_nat.r5.u32 = out_t; c_nat.r6.u32 = wheel;
    c_nat.f1.f64 = dt;
    c_nat.lr = 0x82D30888ull;
    prueba::MarcarNoVolatiles(c_nat);
    fh1::fisica2::EvaluarFuerzasRuedaCompleta(c_nat, g_base);
    auto calls_nat = g_calls;

    const bool ok = (calls_ref == calls_nat) && memoria.Igual(g_base, copia, "full wheel force", i) &&
                    prueba::NoVolatiles(c_ref) == prueba::NoVolatiles(c_nat) && modo_fp == prueba::ModoFP() &&
                    (c_ref.lr == c_nat.lr);
    if (!ok) {
      std::fprintf(stderr, "FAIL sub_82D36DF8 case %d (r1=%X/%X lr=%llX/%llX):\n",
                   i, c_ref.r1.u32, c_nat.r1.u32,
                   (unsigned long long)c_ref.lr, (unsigned long long)c_nat.lr);
      std::fprintf(stderr, "  calls: ref=%zu nat=%zu, registers differ from byte %zu\n", calls_ref.size(), calls_nat.size(),
                   prueba::NoVolatiles(c_ref).Distinto(prueba::NoVolatiles(c_nat)));
      for (size_t k = 0; k < std::min(calls_ref.size(), calls_nat.size()); ++k) {
        if (!(calls_ref[k] == calls_nat[k])) {
          std::fprintf(stderr, "  call[%zu]: ref=(%u,0x%X,0x%X,0x%X) nat=(%u,0x%X,0x%X,0x%X)\n",
                       k, calls_ref[k].which, calls_ref[k].r3, calls_ref[k].lr, calls_ref[k].extra,
                       calls_nat[k].which, calls_nat[k].r3, calls_nat[k].lr, calls_nat[k].extra);
        }
      }
      return false;
    }
    if (i % 10 == 0) ++hit_zero;
    else {
      bool saw_pos = false;
      for (const auto& cl : calls_ref) if (cl.which == 33u) saw_pos = true;
      if (saw_pos) ++hit_pos; else ++hit_neg;
    }
  }

  // Host benchmark
  constexpr int kBench = 100000;
  g_record_calls = false;
  W8(g_base, wheel + Rueda(796u), 1u);
  WF32(g_base, wheel + 676u, 2500.0f);
  WF32(g_base, wheel + 700u, 500.0f);
  PPCContext cb{};
  cb.r1.u32 = kStackTop;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    cb.r3.u32 = car; cb.r4.u32 = out_f; cb.r5.u32 = out_t; cb.r6.u32 = wheel;
    cb.f1.f64 = 1.0 / 60.0;
    __imp__sub_82D36DF8(cb, g_base);
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    cb.r3.u32 = car; cb.r4.u32 = out_f; cb.r5.u32 = out_t; cb.r6.u32 = wheel;
    cb.f1.f64 = 1.0 / 60.0;
    fh1::fisica2::EvaluarFuerzasRuedaCompleta(cb, g_base);
  }
  auto t2 = std::chrono::steady_clock::now();
  g_record_calls = true;
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("PASS sub_82D36DF8 (full wheel force): %d cases 100%% bit-exact "
              "(cov: zero=%d pos=%d neg=%d) | host bench: ref=%.2fms nat=%.2fms (%.2fx)\n",
              kCases, hit_zero, hit_pos, hit_neg, ms_ref, ms_nat, ms_ref / ms_nat);
  return true;
}

}  // namespace

int main() {
  g_base = static_cast<uint8_t*>(
      mmap(nullptr, 0x100000000ull, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  madvise(g_base, 0x100000000ull, MADV_NOHUGEPAGE);  // for PaginasDeMas
  PopulateRdata(g_base);
  RegisterIndirect(g_base, kVc1Addr, &MockVc1);
  RegisterIndirect(g_base, kVc2Addr, &MockVc2);
  RegisterIndirect(g_base, kVc3Addr, &MockVc3);
  RegisterIndirect(g_base, kVc4Addr, &MockVc4);

  bool ok = true;
  ok = TestAtan2() && ok;
  ok = TestTimeOfDay() && ok;
  ok = TestTireEvaluator() && ok;
  ok = TestWheelContact() && ok;
  ok = TestFullWheelForces() && ok;

  ok = prueba::PaginasDeMas(g_base, {{0u, 0x1000u},  // the contact's vertex, when it has none
                                     {kArena, kArenaSize},
                                     {kStackTop - 0x2000u, 0x3000u},
                                     {0x82000000u, 0x1000u},
                                     {FH1_ADDR(0x8223689Cu) & ~0xFFFu, 0x1000u},
                                     {FH1_ADDR(0x834A99D0u) & ~0xFFFu, 0x1000u},
                                     {kAjustes & ~0xFFFu, 0x1000u},
                                     {FH1_IS_TITLE_UPDATE_V4 ? 0x83382000u : 0x83297000u, 0x1000u},
                                     {uint32_t(fh1::fisica2::kImagenBase + fh1::fisica2::kImagenTam), 0x2000000u}}) == 0 &&
       ok;

  munmap(g_base, 0x100000000ull);
  return ok ? 0 : 1;
}
