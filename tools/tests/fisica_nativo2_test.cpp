// FH1-nx Item 4 Host Verification:
// Differential bit-exact test of fh1_fisica_nativo2.h:
//   1. sub_823F3DF0 (Cody-Waite rational atan2)
//   2. sub_82CFD280 / sub_82CFDB38 / sub_82D04C00 (Time-of-day active window check)
//   3. sub_82D2F348 (Forza tire lookup & slip/camber force evaluator + inlined sub_82D49550 & atan2)
// against their extracted recompiled __imp__sub_* implementations.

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
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_823F3DF0);
extern "C" REX_FUNC(__imp__sub_82D2F348);
extern "C" REX_FUNC(__imp__sub_82D49550);
extern "C" REX_FUNC(__imp__sub_82CFD280);
extern "C" REX_FUNC(__imp__sub_82CFDB38);
extern "C" REX_FUNC(__imp__sub_82D04C00);

FH1_IEEE_STUB(sub_823F3DF0)
FH1_IEEE_STUB(sub_82D2F348)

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

constexpr uint32_t kVc1Addr = 0x82D20100u;
constexpr uint32_t kVc2Addr = 0x82D20140u;
constexpr uint32_t kVc3Addr = 0x82D20180u;

struct CallLogEntry {
  uint32_t which;
  uint32_t r3;
  uint32_t lr;
  bool operator==(const CallLogEntry&) const = default;
};

std::vector<CallLogEntry> g_calls;
double g_vc1_ret = 1.0;
uint32_t g_vc2_ret = 0;
double g_vc3_ret = 15.0;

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

void RegisterIndirect(uint8_t* base, uint32_t addr, PPCFunc* fn) {
  auto* slot = reinterpret_cast<PPCFunc**>(base + fh1::fisica2::kImagenBase + fh1::fisica2::kImagenTam +
                                           (uint64_t(addr - uint32_t(fh1::fisica2::kCodigoBase)) * 2));
  *slot = fn;
}

void PopulateRdata(uint8_t* b) {
  WF32(b, 0x82000D28u, 1.0f);
  WF32(b, 0x82000D40u, -1.0f);
  WF32(b, 0x82000DA4u, 10.0f);
  W32(b, 0x82000C88u, 0x3DCCCCCDu);
  W32(b, 0x8223689Cu, 0x411CE80Au);  // 9.80665f
  W32(b, 0x822368F4u, 0x3FB6DB6Eu);  // 10/7

  // atan2 constant table @ 0x83297160
  const uint32_t t = 0x83297160u;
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
  g_calls.push_back({3u, ctx.r3.u32, uint32_t(ctx.lr)});
  ctx.f1.f64 = g_vc3_ret;
  ctx.r6.u64 = 0x12345678ull;
  ctx.f0.f64 = 55555.0;
}

}  // namespace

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
  constexpr uint32_t kTuning = 0x834AA248u;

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

  std::vector<uint8_t> snap_wheel(2048), snap_p6144(1024);
  int hit_5807 = 0, hit_385 = 0, hit_6184 = 0, hit_sq_gt1 = 0, hit_sq_lt49 = 0, hit_sq_mid = 0;
  int hit_rear = 0, hit_808 = 0;

  constexpr int kCases = 5000;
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
        WF32(g_base, sp + 36u, 0.2f * uf(rng));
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
    std::memset(g_base + wheel, 0, 1024);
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
    W8(g_base, wheel + 796u, 1u);
    W32(g_base, wheel + 800u, uint32_t(i % 4));  // 0,1 front; 2,3 rear
    W32(g_base, wheel + 808u, uint32_t((i % 3) == 0));
    WF32(g_base, wheel + 820u, 0.5f + 0.2f * uf(rng));
    W32(g_base, wheel + 1008u, tabla);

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
    g_vc3_ret = 5.0 + 4.0 * double(uf(rng)) + ((i % 5 == 0) ? 1e-9 : 0.0);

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

    // Snapshot initial state
    std::memcpy(snap_wheel.data(), g_base + wheel, 2048);
    std::memcpy(snap_p6144.data(), g_base + p6144, 1024);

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
    c_ref.r28.u64 = 0xAABBCCDDEEFF0011ull;
    c_ref.f25.u64 = 0x3FF123456789ABCDull;

    g_calls.clear();
    __imp__sub_82D2F348(c_ref, g_base);
    auto calls_ref = g_calls;
    const uint32_t fx_ref = R32(g_base, out_fx);
    const uint32_t fy_ref = R32(g_base, out_fy);
    std::vector<uint8_t> wheel_ref(g_base + wheel, g_base + wheel + 1024);
    std::vector<uint8_t> p6144_ref(g_base + p6144, g_base + p6144 + 1024);

    // Restore initial state
    std::memcpy(g_base + wheel, snap_wheel.data(), 2048);
    std::memcpy(g_base + p6144, snap_p6144.data(), 1024);
    WF32(g_base, out_fx, 0.0f);
    WF32(g_base, out_fy, 0.0f);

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
    c_nat.r28.u64 = 0xAABBCCDDEEFF0011ull;
    c_nat.f25.u64 = 0x3FF123456789ABCDull;

    g_calls.clear();
    fh1::fisica2::EvaluarFuerzasNeumatico(c_nat, g_base);
    auto calls_nat = g_calls;
    const uint32_t fx_nat = R32(g_base, out_fx);
    const uint32_t fy_nat = R32(g_base, out_fy);

    bool ok = (calls_ref == calls_nat) && (fx_ref == fx_nat) && (fy_ref == fy_nat) &&
              (std::memcmp(wheel_ref.data(), g_base + wheel, 1024) == 0) &&
              (std::memcmp(p6144_ref.data(), g_base + p6144, 1024) == 0) &&
              (c_ref.r1.u32 == c_nat.r1.u32) && (c_ref.lr == c_nat.lr) &&
              (c_ref.r28.u64 == c_nat.r28.u64) && (c_ref.f25.u64 == c_nat.f25.u64);
    if (!ok) {
      std::fprintf(stderr, "FAIL sub_82D2F348 case %d (regime=%d):\n", i, regime);
      std::fprintf(stderr, "  calls=%zu/%zu fx=0x%08X/0x%08X fy=0x%08X/0x%08X\n",
                   calls_ref.size(), calls_nat.size(), fx_ref, fx_nat, fy_ref, fy_nat);
      for (size_t off = 0; off < 1024; off += 4) {
        uint32_t a, b;
        std::memcpy(&a, wheel_ref.data() + off, 4);
        std::memcpy(&b, g_base + wheel + off, 4);
        if (a != b) {
          std::fprintf(stderr, "  wheel+%zu: ref=0x%08X nat=0x%08X\n", off, __builtin_bswap32(a), __builtin_bswap32(b));
        }
      }
      for (size_t off = 0; off < 1024; off += 4) {
        uint32_t a, b;
        std::memcpy(&a, p6144_ref.data() + off, 4);
        std::memcpy(&b, g_base + p6144 + off, 4);
        if (a != b) {
          std::fprintf(stderr, "  p6144+%zu: ref=0x%08X nat=0x%08X\n", off, __builtin_bswap32(a), __builtin_bswap32(b));
        }
      }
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
  W32(g_base, wheel + 800u, 2u);
  W32(g_base, wheel + 808u, 1u);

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

}  // namespace

int main() {
  g_base = static_cast<uint8_t*>(
      mmap(nullptr, 0x100000000ull, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  PopulateRdata(g_base);
  RegisterIndirect(g_base, kVc1Addr, &MockVc1);
  RegisterIndirect(g_base, kVc2Addr, &MockVc2);
  RegisterIndirect(g_base, kVc3Addr, &MockVc3);

  bool ok = true;
  ok = TestAtan2() && ok;
  ok = TestTimeOfDay() && ok;
  ok = TestTireEvaluator() && ok;

  munmap(g_base, 0x100000000ull);
  return ok ? 0 : 1;
}
