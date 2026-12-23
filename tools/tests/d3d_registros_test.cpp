// FH1-nx Item 1B Host Verification:
// Differential bit-exact test of fh1_d3d_registros_nativo.h:
//   1. sub_82415EA8 (D3DDevice::FlushStateRegisters)
//   2. sub_82415D50 (D3DDevice::FlushFetchConstants)
//   3. sub_82450160 (Render-pass command-list walker + inlined sub_82C09C08)
// against their extracted recompiled __imp__sub_* implementations.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "fh1_d3d_registros_nativo.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_82413240);
extern "C" REX_FUNC(__imp__sub_82415EA8);
extern "C" REX_FUNC(__imp__sub_82415D50);
extern "C" REX_FUNC(__imp__sub_82450160);
extern "C" REX_FUNC(__imp__sub_82C09C08);
extern "C" REX_FUNC(__imp__sub_82435E78);
extern "C" REX_FUNC(__imp__sub_8243EB10);
extern "C" REX_FUNC(__imp__sub_82D65608);
extern "C" REX_FUNC(__imp__sub_8243FF70);
extern "C" REX_FUNC(__imp__sub_8243FEE0);
FH1_IEEE_STUB(sub_82415EA8)
FH1_IEEE_STUB(sub_82415D50)
FH1_IEEE_STUB(sub_82450160)
FH1_IEEE_STUB(sub_82C09C08)
FH1_IEEE_STUB(sub_82435E78)
FH1_IEEE_STUB(sub_8243EB10)
FH1_IEEE_STUB(sub_82D65608)
FH1_IEEE_STUB(sub_8243FF70)
FH1_IEEE_STUB(sub_8243FEE0)
FH1_IEEE_STUB(sub_824415F0)
FH1_IEEE_STUB(sub_8243FA20)
FH1_IEEE_STUB(sub_82441048)
FH1_IEEE_STUB(sub_824416C8)

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t addr) {
  std::fprintf(stderr, "Unexpected ResolveIndirectFunction(0x%08X)\n", addr);
  std::abort();
}
}  // namespace rex::runtime

namespace {

struct WrapCall {
  uint32_t kind;  // 0=824679E8, 1=8240CF68, 2=custom cb, 3=82D5C9D0, 4=82C00E50, 5=823E91C0, 6=82440CF8
  uint32_t a, b, c, d, e, f, r1_delta;
  bool operator==(const WrapCall&) const = default;
};

std::vector<WrapCall> g_calls;
uint8_t* g_base = nullptr;
constexpr uint32_t kStack = 0x70100000u;
constexpr uint32_t kMemBase = 0x40000000u;
constexpr uint32_t kArenaSize = 0x80000u;  // 512 KB
constexpr uint32_t kRingBase = kMemBase + 0x10000u;

constexpr uint32_t kCustomCb1 = 0x82451000u;
constexpr uint32_t kCustomCb2 = 0x82451040u;

inline void W8(uint8_t* b, uint32_t a, uint8_t v) { b[a] = v; }
inline void W16(uint8_t* b, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(b + a, &v, 2);
}
inline void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}
inline void W64(uint8_t* b, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(b + a, &v, 8);
}
inline void WF32(uint8_t* b, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  W32(b, a, u);
}
inline uint32_t R32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}

extern "C" REX_FUNC(__imp__sub_824679E8) {
  g_calls.push_back({0, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                     kStack - ctx.r1.u32});
  const uint32_t new_write = kRingBase + 0x4000u + (ctx.r7.u32 << 2);
  W32(base, ctx.r3.u32 + 52, kRingBase + 0x20000u);
  ctx.r3.u64 = new_write;
}

extern "C" REX_FUNC(__imp__sub_8240CF68) {
  g_calls.push_back({1, ctx.r3.u32, 0, 0, 0, 0, 0, kStack - ctx.r1.u32});
  const uint32_t new_write = kRingBase + 0x2000u;
  W32(base, ctx.r3.u32 + 56, kRingBase + 0x20000u);
  ctx.r3.u64 = new_write;
}

extern "C" REX_FUNC(rexcrt_memset) {
  std::memset(base + ctx.r3.u32, int(ctx.r4.u32 & 0xFFu), ctx.r5.u32);
}

extern "C" REX_FUNC(__imp__sub_82A7DBB8) {
  std::memcpy(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32);
}

extern "C" REX_FUNC(sub_82A7DBB8) { __imp__sub_82A7DBB8(ctx, base); }

extern "C" REX_FUNC(__imp__sub_82D5C9D0) {
  g_calls.push_back({3, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(__imp__sub_82C00E50) {
  g_calls.push_back({4, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(__imp__sub_823E91C0) {
  g_calls.push_back({5, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(sub_823E91C0) { __imp__sub_823E91C0(ctx, base); }

extern "C" REX_FUNC(__imp__sub_82440CF8) {
  // Capture stack struct passed via r6 (176 bytes from r6+0..+175) by hashing into call record.
  uint32_t h = 2166136261u;
  const uint32_t s = ctx.r6.u32;
  for (uint32_t off : {0u, 4u, 136u, 140u, 144u, 152u, 160u, 164u, 168u}) {
    h = (h ^ R32(base, s + off)) * 16777619u;
  }
  for (uint32_t i = 0; i < 128u; ++i) {
    h = (h ^ base[s + 8u + i]) * 16777619u;
  }
  h = (h ^ base[s + 172u]) * 16777619u;
  h = (h ^ base[s + 173u]) * 16777619u;
  uint32_t f1_bits, f2_bits;
  const float f1 = float(ctx.f1.f64), f2 = float(ctx.f2.f64);
  std::memcpy(&f1_bits, &f1, 4);
  std::memcpy(&f2_bits, &f2, 4);
  g_calls.push_back({6, ctx.r3.u32, ctx.r6.u32, f1_bits, f2_bits, h, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(sub_82440CF8) { __imp__sub_82440CF8(ctx, base); }

extern "C" REX_FUNC(__imp__sub_82CD08C8);

extern "C" REX_FUNC(__imp__sub_82526248) {
  const uint32_t obj = ctx.r3.u32;
  const uint32_t dt_lo = uint32_t(ctx.f1.u64);
  const uint32_t dt_hi = uint32_t(ctx.f1.u64 >> 32);
  g_calls.push_back({7, obj, dt_lo, dt_hi, 0, 0, 0, kStack - ctx.r1.u32});
  // Mutate obj+164 deterministically to simulate slow-path side effect.
  W32(base, obj + 164u, R32(base, obj + 168u));
}

// Reference sub_82526248 entry matching recomp.83.cpp:3156-3233 exact PPC comparisons.
extern "C" REX_FUNC(sub_82526248) {
  PPCCRRegister cr6{};
  PPCRegister f0{}, f11{}, f12{}, f13{};
  f11.f64 = double(REX_LOAD_F32(ctx.r3.u32 + 168));
  f12.f64 = double(REX_LOAD_F32(ctx.r3.u32 + 164));
  cr6.compare(f11.f64, f12.f64);
  if (cr6.eq) {
    f0.f64 = double(REX_LOAD_F32(ctx.r3.u32 + 160));
    REX_FABS(f13, f0);
    f0.u64 = 0x3F1A36E2E0000000ull;
    cr6.compare(f13.f64, f0.f64);
    if (!cr6.gt) return;
  }
  __imp__sub_82526248(ctx, base);
}

void MockCb1(PPCContext& ctx, uint8_t* base) {
  g_calls.push_back({2, kCustomCb1, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, kStack - ctx.r1.u32});
  // Mutate target memory deterministically to verify ordering.
  if (ctx.r3.u32 >= kMemBase && ctx.r3.u32 + 16 <= kMemBase + kArenaSize) {
    W32(base, ctx.r3.u32, R32(base, ctx.r3.u32) ^ ctx.r4.u32);
  }
}

void MockCb2(PPCContext& ctx, uint8_t* base) {
  g_calls.push_back({2, kCustomCb2, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, kStack - ctx.r1.u32});
  if (ctx.r3.u32 >= kMemBase && ctx.r3.u32 + 16 <= kMemBase + kArenaSize) {
    W32(base, ctx.r3.u32 + 4, R32(base, ctx.r3.u32 + 4) + ctx.r4.u32 + 1u);
  }
}

void RegisterDispatch(uint32_t addr, PPCFunc* fn) {
  auto** slot = reinterpret_cast<PPCFunc**>(
      g_base + fh1::d3d_registros::kImagenBase + fh1::d3d_registros::kImagenTam +
      (uint64_t(addr - uint32_t(fh1::d3d_registros::kCodigoBase)) * 2));
  *slot = fn;
}

bool TestFlushStates(std::mt19937_64& rng) {
  constexpr int kCases = 4000;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_regs = 0, total_wraps = 0;

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0xA5, kArenaSize);
    const uint32_t device = kMemBase + 0x100u;
    const uint32_t shadow = kMemBase + 0x4000u;
    const uint32_t write_init = kRingBase + 0x100u + (uint32_t(c & 3) * 4u);
    const bool force_wrap = (c % 13 == 0);
    const uint32_t limit = force_wrap ? (write_init + 0x20u) : (kRingBase + 0x20000u);

    for (uint32_t i = 0; i < 512u; i += 4u) W32(g_base, shadow + i, uint32_t(rng()));

    uint64_t mask;
    if (c == 0) mask = ~0ull;
    else if (c == 1) mask = 1ull;
    else if (c == 2) mask = 1ull << 63;
    else if (c == 3) mask = 0xAAAAAAAAAAAAAAAAull;
    else {
      mask = (c & 1) ? (rng() & rng()) : ((0xFFull << (rng() % 56)) | (1ull << (rng() % 64)));
      if (!mask) mask = 1ull << (c & 63);
    }
    total_regs += uint64_t(__builtin_popcountll(mask));

    const uint32_t reg_start = 0x2000u + uint32_t((c % 7) * 0x80u);
    W32(g_base, device + 48, write_init);
    W32(g_base, device + 52, limit);

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kArenaSize);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = device;
      ctx.r4.u64 = mask;
      ctx.r5.u64 = reg_start;
      ctx.r6.u64 = shadow;
      ctx.r26.u64 = 0xCAFEBABE11223344ull;
      ctx.r31.u64 = 0xDEADBEEF55667788ull;
      ctx.lr = 0x82416B24ull;
      g_calls.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82415EA8(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const auto ref_calls = g_calls;
    const auto ref_r1 = ctx.r1.u64, ref_lr = ctx.lr, ref_r26 = ctx.r26.u64, ref_r31 = ctx.r31.u64;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::ProcesarEstados(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();
    total_wraps += g_calls.size();

    if (g_calls != ref_calls || std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0 ||
        ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr || ctx.r26.u64 != ref_r26 || ctx.r31.u64 != ref_r31) {
      std::fprintf(stderr, "[FAIL] sub_82415EA8 case %d (mask=0x%016llx wrap=%d)\n", c,
                   (unsigned long long)mask, int(force_wrap));
      return false;
    }
  }
  std::printf("[PASS] D3DDevice::FlushStateRegisters sub_82415EA8: %d cases (%llu regs, %llu wraps) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_regs, (unsigned long long)total_wraps,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestFlushFetch(std::mt19937_64& rng) {
  constexpr int kCases = 4000;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_blocks = 0, total_wraps = 0;

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0x5A, kArenaSize);
    const uint32_t device = kMemBase + 0x100u;
    const uint32_t write_init = kRingBase + 0x100u + (uint32_t(c & 1) * 4u);
    const bool force_wrap = (c % 11 == 0);
    const bool force_seg_wrap = (c % 22 == 0);
    const uint32_t limit = force_wrap ? (write_init + 0x40u) : (kRingBase + 0x20000u);
    const uint32_t seg_limit = force_seg_wrap ? (kRingBase + 0x3000u) : (kRingBase + 0x20000u);

    for (uint32_t i = 0; i < 64u * 24u; i += 4u) W32(g_base, device + 1152u + i, uint32_t(rng()));

    uint64_t mask;
    if (c == 0) mask = ~0ull;
    else if (c == 1) mask = 1ull;
    else if (c == 2) mask = 1ull << 63;
    else if (c == 3) mask = 0xFFFFFFFF00000000ull;  // upper 32 bits (as called from sub_82416A00)
    else {
      mask = (rng() & rng() & 0xFFFFFFFF00000000ull);
      if (c % 5 == 0) mask |= rng();
      if (!mask) mask = 1ull << (32 + (c & 31));
    }
    total_blocks += uint64_t(__builtin_popcountll(mask));

    W32(g_base, device + 48, write_init);
    W32(g_base, device + 52, limit);
    W32(g_base, device + 56, seg_limit);

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kArenaSize);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = device;
      ctx.r4.u64 = mask;
      ctx.r26.u64 = 0x123456789ABCDEF0ull;
      ctx.r31.u64 = 0xFEDCBA9876543210ull;
      ctx.lr = 0x82416BBCull;
      g_calls.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82415D50(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const auto ref_calls = g_calls;
    const auto ref_r1 = ctx.r1.u64, ref_lr = ctx.lr, ref_r26 = ctx.r26.u64, ref_r31 = ctx.r31.u64;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::ProcesarFetch(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();
    total_wraps += g_calls.size();

    if (g_calls != ref_calls || std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0 ||
        ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr || ctx.r26.u64 != ref_r26 || ctx.r31.u64 != ref_r31) {
      std::fprintf(stderr, "[FAIL] sub_82415D50 case %d (mask=0x%016llx wrap=%d seg_wrap=%d align=%u)\n",
                   c, (unsigned long long)mask, int(force_wrap), int(force_seg_wrap), write_init & 7u);
      for (uint32_t i = 0; i < kArenaSize; ++i) {
        if (ref_mem[i] != g_base[kMemBase + i]) {
          std::fprintf(stderr, "  first diff at +0x%X: gen=0x%02X nat=0x%02X\n", i, ref_mem[i], g_base[kMemBase + i]);
          break;
        }
      }
      return false;
    }
  }
  std::printf("[PASS] D3DDevice::FlushFetchConstants sub_82415D50: %d cases (%llu 24B blocks, %llu wraps) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_blocks, (unsigned long long)total_wraps,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestCmdListWalker(std::mt19937_64& rng) {
  constexpr int kCases = 4000;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_nodes = 0;

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0, 0x4000u);
    const uint32_t self = kMemBase + 0x100u;
    const uint32_t hdr = (c == 0) ? 0u : (kMemBase + 0x300u);
    const uint32_t prev_hdr = (c % 3 == 0) ? hdr : (kMemBase + 0x340u);
    const uint8_t dirty152 = uint8_t(c % 5 == 0 ? 1 : 0);
    const uint32_t self140 = (c % 4 == 0) ? 0u : uint32_t(rng() & 0xFFFFu);
    const uint8_t flag = uint8_t(c & 1);

    W32(g_base, self + 56, hdr);
    W32(g_base, self + 60, prev_hdr);
    W32(g_base, self + 140, self140);
    W8(g_base, self + 152, dirty152);

    if (hdr) {
      W32(g_base, hdr + 8, uint32_t(rng()));
      const uint32_t n = uint32_t(rng() % 24);
      total_nodes += n;
      uint32_t first_node = n ? (kMemBase + 0x400u) : 0u;
      W32(g_base, hdr + 0, first_node);
      for (uint32_t i = 0; i < n; ++i) {
        const uint32_t node = kMemBase + 0x400u + i * 32u;
        const uint32_t next = (i + 1 < n) ? (node + 32u) : 0u;
        const int kind = int(rng() % 4);
        const uint32_t fn = (kind < 2) ? fh1::d3d_registros::kAddrAdd140
                                       : (kind == 2 ? kCustomCb1 : kCustomCb2);
        const uint32_t arg0 = (kind < 2) ? self : (kMemBase + 0x1000u + (i & 7) * 16u);
        const uint32_t arg1 = uint32_t(rng() & 0xFFu);
        W32(g_base, node + 0, fn);
        W32(g_base, node + 4, arg0);
        W32(g_base, node + 8, arg1);
        W8(g_base, node + 16, uint8_t(rng() & 1));
        W32(g_base, node + 20, next);
      }
    }

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + 0x4000u);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = self;
      ctx.r4.u64 = flag;
      ctx.lr = 0x82450500ull;
      g_calls.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82450160(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const auto ref_calls = g_calls;
    const auto ref_r3 = ctx.r3.u64, ref_r1 = ctx.r1.u64, ref_lr = ctx.lr;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + 0x4000u);

    std::memcpy(g_base + kMemBase, snap.data(), 0x4000u);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::ProcesarListaComandos(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (g_calls != ref_calls || ctx.r3.u64 != ref_r3 || ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr ||
        std::memcmp(ref_mem.data(), g_base + kMemBase, 0x4000u) != 0) {
      std::fprintf(stderr, "[FAIL] sub_82450160 case %d (ret gen=0x%llx nat=0x%llx, calls %zu vs %zu)\n",
                   c, (unsigned long long)ref_r3, (unsigned long long)ctx.r3.u64,
                   ref_calls.size(), g_calls.size());
      return false;
    }
  }
  std::printf("[PASS] RenderListWalker sub_82450160: %d cases (%llu nodes) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_nodes,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestShaderConstCopy(std::mt19937_64& rng) {
  constexpr int kCases = 4000;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_vec4 = 0;

  for (int c = 0; c < kCases; ++c) {
    constexpr uint32_t kSubArena = 0x8000u;
    std::memset(g_base + kMemBase, 0x3C, kSubArena);
    const uint32_t cache = kMemBase + 0x100u + uint32_t((c % 5) * 4u);  // aligned and unaligned cache
    const uint32_t slot = uint32_t(rng() % 64u);
    const uint32_t count = (c == 0) ? 0u : (c == 1 ? 1u : (c == 2 ? 4u : uint32_t(rng() % 48u)));
    const bool overlap = (c % 37 == 0 && count > 0);
    const uint32_t dst_approx = (cache + ((slot + 120u) << 4)) & ~0xFu;
    const uint32_t src = overlap ? (dst_approx + uint32_t((rng() % 32u)))
                                 : (kMemBase + 0x4000u + uint32_t(rng() % 31u));  // arbitrary byte alignment!
    const uint64_t dirty_init = rng();
    const uint64_t dirty_or = rng();
    total_vec4 += count;

    W64(g_base, cache, dirty_init);
    for (uint32_t i = 0; i < count * 16u + 32u; ++i) {
      g_base[src + i] = uint8_t(rng());
    }

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kSubArena);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = cache;
      ctx.r4.u64 = slot;
      ctx.r5.u64 = src;
      ctx.r6.u64 = count;
      ctx.r7.u64 = dirty_or;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82435E78(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kSubArena);

    std::memcpy(g_base + kMemBase, snap.data(), kSubArena);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::CopiarConstantesShader(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (std::memcmp(ref_mem.data(), g_base + kMemBase, kSubArena) != 0) {
      std::fprintf(stderr, "[FAIL] sub_82435E78 case %d (slot=%u count=%u src_align=%u overlap=%d)\n",
                   c, slot, count, src & 15u, int(overlap));
      return false;
    }
  }
  std::printf("[PASS] ShaderConstCopy sub_82435E78: %d cases (%llu vec4s) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_vec4,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestAabbDist(std::mt19937_64& rng) {
  constexpr int kCases = 10000;
  double ns_gen = 0.0, ns_nat = 0.0;
  std::uniform_real_distribution<float> coord_dist(-500.0f, 500.0f);
  std::uniform_real_distribution<float> thr_dist(-100.0f, 800.0f);
  const float specials[] = {0.0f, -0.0f, -1.0f, 1.0f, 100.0f,
                            std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity()};

  for (int c = 0; c < kCases; ++c) {
    const uint32_t obj = kMemBase + 0x100u;
    const uint32_t r9 = (c == 0) ? 0u : (kMemBase + 0x200u);
    const uint32_t pt = kMemBase + 0x300u + uint32_t((c & 3) * 4u);  // test unaligned r4 masked by & ~0xF
    W32(g_base, obj + 4u, r9);

    auto pick_thr = [&]() -> float {
      if (c % 17 == 0) return specials[rng() % 8];
      if (c % 5 == 0) return 0.0f;
      return thr_dist(rng);
    };

    if (r9) {
      WF32(g_base, r9 + 8u, pick_thr());
      WF32(g_base, r9 + 12u, pick_thr());
      for (int i = 0; i < 4; ++i) {
        const float a = (c % 23 == 0) ? specials[rng() % 8] : coord_dist(rng);
        const float b = (c % 23 == 0) ? specials[rng() % 8] : coord_dist(rng);
        WF32(g_base, r9 + 16u + i * 4u, std::min(a, b));
        WF32(g_base, r9 + 32u + i * 4u, std::max(a, b));
      }
      WF32(g_base, r9 + 52u, pick_thr());
      WF32(g_base, r9 + 56u, pick_thr());
    }
    const uint32_t pt_aligned = pt & ~0xFu;
    for (int i = 0; i < 4; ++i) {
      WF32(g_base, pt_aligned + i * 4u, (c % 29 == 0) ? specials[rng() % 8] : coord_dist(rng));
    }

    const uint32_t pass = uint32_t(c % 9u);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = obj;
      ctx.r4.u64 = pt;
      ctx.r5.u64 = pass;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_8243EB10(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const uint64_t ref_r3 = ctx.r3.u64;

    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::PruebaDistanciaAabb(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (ctx.r3.u64 != ref_r3) {
      std::fprintf(stderr, "[FAIL] sub_8243EB10 case %d (pass=%u gen=%llu nat=%llu)\n",
                   c, pass, (unsigned long long)ref_r3, (unsigned long long)ctx.r3.u64);
      return false;
    }
  }
  std::printf("[PASS] AabbLodCheck sub_8243EB10: %d cases bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestVisBitmap(std::mt19937_64& rng) {
  constexpr int kCases = 600;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_entries = 0;

  // Populate bucket lookup table at 0x82239998 (indices 0..31 -> buckets 0 or 1).
  constexpr uint32_t kViewBucketTable = 0x82239998u;
  for (uint32_t i = 0; i < 32u; ++i) {
    W32(g_base, kViewBucketTable + i * 4u, i & 1u);
  }

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0, kArenaSize);
    const uint32_t self = kMemBase + 0x1000u;
    const uint32_t sub0 = kMemBase + 0x200u;
    const uint32_t bmp = kMemBase + 0x8000u;
    const uint32_t bmp_len = 256u;
    const uint32_t tbl_hdr = kMemBase + 0x9000u;
    const uint32_t arr = kMemBase + 0x10000u;
    const uint32_t p0_pool = kMemBase + 0x50000u;
    const uint32_t p1_pool = kMemBase + 0x60000u;

    W32(g_base, self + 0u, sub0);
    W8(g_base, sub0 + 216u, uint8_t(rng()));
    W32(g_base, self + 8u, bmp);
    W32(g_base, self + 16u, bmp_len);
    W8(g_base, self + 20u, uint8_t(c % 3 == 0 ? 0 : 1));
    W8(g_base, self + 21u, uint8_t(c % 5 == 0 ? 0 : 1));
    W8(g_base, self + 22u, uint8_t(c % 7 == 0 ? 1 : 0));
    W8(g_base, self + 23u, uint8_t(c % 11 == 0 ? 1 : 0));
    W32(g_base, self + 28u, (c % 23 == 0) ? 0xFFFFFFFFu : uint32_t(c));
    W32(g_base, self + 44u, uint32_t(rng() % 8u));
    const uint32_t view_cnt = uint32_t(rng() % 16u);
    W32(g_base, self + 176u, view_cnt);
    for (uint32_t i = 0; i < 32u; ++i) {
      W32(g_base, self + 48u + i * 4u, uint32_t(rng() % 12u));
    }
    WF32(g_base, self + 9296u, float(int(rng() % 1000)) * 0.125f);
    W8(g_base, self + 9302u, uint8_t(rng()));
    WF32(g_base, self + 9320u, float(int(rng() % 1000)) * 0.25f);
    W32(g_base, self + 9376u, uint32_t(rng()));
    W32(g_base, self + 9380u, uint32_t(rng()));
    W32(g_base, self + 12228u, uint32_t(rng()));
    W32(g_base, self + 13844u, uint32_t(rng()));
    W32(g_base, self + 13848u, tbl_hdr);

    // Pre-fill bitmap with non-zero bytes to verify memset clears it.
    std::memset(g_base + bmp, 0xAA, bmp_len);

    const uint32_t count = (c == 0) ? 0u : uint32_t(rng() % 256u);
    total_entries += count;
    W32(g_base, tbl_hdr + 0u, arr);
    W16(g_base, tbl_hdr + 4u, uint16_t(count));

    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t entry = arr + (i << 8);
      const uint32_t flags = (rng() % 3 == 0) ? (0xB0000000u | uint32_t(rng())) : uint32_t(rng());
      W32(g_base, entry + 12u, flags);
      const uint32_t p0 = (rng() % 7 == 0) ? 0u : (p0_pool + i * 32u);
      W32(g_base, entry + 0u, p0);
      if (p0) {
        const uint32_t p1 = (rng() % 7 == 0) ? 0u : (p1_pool + i * 256u);
        W32(g_base, p0 + 16u, p1);
        if (p1) {
          W32(g_base, p1 + 132u, uint32_t(rng() % (bmp_len * 8u)));
        }
      }
    }

    const uint32_t flag = uint32_t(c & 1);
    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kArenaSize);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = self;
      ctx.r4.u64 = flag;
      ctx.lr = 0x82D65A00ull;
      g_calls.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82D65608(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const auto ref_calls = g_calls;
    const auto ref_r1 = ctx.r1.u64, ref_lr = ctx.lr;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::ConstruirMapaVisibilidad(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (g_calls != ref_calls || ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr ||
        std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0) {
      std::fprintf(stderr, "[FAIL] sub_82D65608 case %d (flag=%u count=%u calls=%zu vs %zu)\n",
                   c, flag, count, ref_calls.size(), g_calls.size());
      for (uint32_t i = 0; i < kArenaSize; ++i) {
        if (ref_mem[i] != g_base[kMemBase + i]) {
          std::fprintf(stderr, "  first diff at +0x%X: gen=0x%02X nat=0x%02X\n",
                       i, ref_mem[i], g_base[kMemBase + i]);
          break;
        }
      }
      return false;
    }
  }
  std::printf("[PASS] VisBitmapScatter sub_82D65608: %d cases (%llu entries) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_entries,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestObbClamp(std::mt19937_64& rng) {
  constexpr int kCases = 10000;
  double ns_gen = 0.0, ns_nat = 0.0;
  std::uniform_real_distribution<float> fdist(-100.0f, 100.0f);
  std::uniform_real_distribution<float> edist(-5.0f, 80.0f);

  for (int c = 0; c < kCases; ++c) {
    const uint32_t obb = kMemBase + 0x100u + uint32_t((c % 4) * 4u);  // test all 4-byte alignments!
    const uint32_t in_pt = kMemBase + 0x200u;
    const uint32_t out_pt = kMemBase + 0x300u;

    for (uint32_t i = 0; i < 12u; ++i) WF32(g_base, obb + i * 4u, fdist(rng));
    for (uint32_t i = 0; i < 3u; ++i) WF32(g_base, obb + 48u + i * 4u, edist(rng));
    for (uint32_t i = 0; i < 3u; ++i) WF32(g_base, in_pt + i * 4u, fdist(rng));
    std::memset(g_base + out_pt, 0xCC, 16u);

    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = obb;
      ctx.r4.u64 = in_pt;
      ctx.r5.u64 = out_pt;
      ctx.lr = 0x82440100ull;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_8243FF70(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const uint64_t ref_r3 = ctx.r3.u64;
    uint8_t ref_out[16];
    std::memcpy(ref_out, g_base + out_pt, 16u);

    std::memset(g_base + out_pt, 0xCC, 16u);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::AcotarPuntoObb(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (ctx.r3.u64 != ref_r3 || std::memcmp(ref_out, g_base + out_pt, 16u) != 0) {
      std::fprintf(stderr, "[FAIL] sub_8243FF70 case %d (ret gen=%llu nat=%llu align=%u)\n",
                   c, (unsigned long long)ref_r3, (unsigned long long)ctx.r3.u64, obb & 15u);
      for (int i = 0; i < 4; ++i) {
        uint32_t a, b;
        std::memcpy(&a, ref_out + i * 4, 4);
        std::memcpy(&b, g_base + out_pt + i * 4, 4);
        std::fprintf(stderr, "  word %d: gen=0x%08X nat=0x%08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b));
      }
      return false;
    }
  }
  std::printf("[PASS] ObbPointClamp sub_8243FF70: %d cases bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestD3dDrawClzMasks(std::mt19937_64& rng) {
  struct Group { uint32_t top_bit, count, first, shadow; };
  constexpr Group kGroups[] = {
      {11, 12, 0x2200, 10548}, {16, 5, 0x2180, 10528}, {57, 16, 0x2000, 10368},
      {41, 21, 0x2100, 10444}, {54, 21, 0x2280, 10596}, {45, 8, 0x2380, 10832},
      {37, 38, 0x2300, 10680}, {63, 64, 0x4000, 1920},
  };
  struct RunRec { uint32_t first, count, shadow; bool operator==(const RunRec&) const = default; };
  for (const auto& g : kGroups) {
    for (int c = 0; c < 1000; ++c) {
      uint64_t mask = (c == 0) ? 0ull : (c == 1 ? ~0ull : (c == 2 ? (1ull << g.top_bit) : rng()));
      std::vector<RunRec> ref, fast;
      // Reference bit-by-bit
      uint32_t i = 0;
      while (i < g.count) {
        if (!((mask >> (g.top_bit - i)) & 1)) { ++i; continue; }
        uint32_t end = i + 1;
        while (end < g.count && ((mask >> (g.top_bit - end)) & 1)) ++end;
        ref.push_back({g.first + i, end - i, g.shadow + i * 4u});
        i = end;
      }
      // CLZ version (exact algorithm in d3d_draw.cpp)
      uint64_t m = mask << (63u - g.top_bit);
      if (g.count < 64u) m &= ~uint64_t(0) << (64u - g.count);
      uint32_t j = 0;
      while (m) {
        const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(m));
        j += lz;
        m <<= lz;
        const uint64_t inv = ~m;
        const uint32_t run = (inv == 0) ? (g.count - j) : static_cast<uint32_t>(__builtin_clzll(inv));
        fast.push_back({g.first + j, run, g.shadow + j * 4u});
        j += run;
        m = (run >= 64u) ? 0ull : (m << run);
      }
      if (ref != fast) {
        std::fprintf(stderr, "[FAIL] d3d_draw CLZ Group (top=%u count=%u mask=0x%016llx)\n",
                     g.top_bit, g.count, (unsigned long long)mask);
        return false;
      }
    }
  }
  std::printf("[PASS] d3d_draw CLZ mask scanner: 8000 cases bit-exact\n");
  return true;
}

bool TestPropFastExitAndRbTree(std::mt19937_64& rng) {
  // Part A: exhaustive edge + random test of sub_82526248 stationary fast-exit vs PPC reference.
  const uint32_t obj_addr = kMemBase + 0x1000u;
  const uint32_t kEdgeBits[] = {
      0x00000000u,  // +0.0f
      0x80000000u,  // -0.0f
      0x38D1B717u,  // +0.0001f (exact threshold)
      0xB8D1B717u,  // -0.0001f (exact threshold)
      0x38D1B718u,  // nextafter(+0.0001f, +inf)
      0xB8D1B718u,  // nextafter(-0.0001f, -inf)
      0x38D1B716u,  // nextafter(+0.0001f, 0)
      0x00000001u,  // min positive subnormal
      0x80000001u,  // max negative subnormal
      0x3F800000u,  // +1.0f
      0xBF800000u,  // -1.0f
      0x7F800000u,  // +inf
      0xFF800000u,  // -inf
      0x7FC00000u,  // qNaN
      0xFFC00000u,  // -qNaN
      0x7F800001u,  // sNaN
  };
  int fast_exit_cases = 0;
  for (uint32_t b168 : kEdgeBits) {
    for (uint32_t b164 : kEdgeBits) {
      for (uint32_t b160 : kEdgeBits) {
        W32(g_base, obj_addr + 168u, b168);
        W32(g_base, obj_addr + 164u, b164);
        W32(g_base, obj_addr + 160u, b160);
        PPCContext ctx_ref{}, ctx_nat{};
        ctx_ref.r1.u64 = ctx_nat.r1.u64 = kStack;
        ctx_ref.r3.u64 = ctx_nat.r3.u64 = obj_addr;
        ctx_ref.f1.f64 = ctx_nat.f1.f64 = 1.0 / 30.0;
        g_calls.clear();
        sub_82526248(ctx_ref, g_base);
        auto calls_ref = g_calls;
        const uint32_t mem_ref = R32(g_base, obj_addr + 164u);

        W32(g_base, obj_addr + 168u, b168);
        W32(g_base, obj_addr + 164u, b164);
        W32(g_base, obj_addr + 160u, b160);
        g_calls.clear();
        fh1::d3d_registros::ActualizarObjetoRapido(ctx_nat, g_base);
        auto calls_nat = g_calls;
        const uint32_t mem_nat = R32(g_base, obj_addr + 164u);

        if (calls_ref != calls_nat || mem_ref != mem_nat) {
          std::fprintf(stderr,
                       "[FAIL] sub_82526248 mismatch (b168=0x%08x b164=0x%08x b160=0x%08x "
                       "ref=%zu nat=%zu)\n",
                       b168, b164, b160, calls_ref.size(), calls_nat.size());
          return false;
        }
        ++fast_exit_cases;
      }
    }
  }

  // Part B: RB-tree walker sub_825265B0 & iterator sub_82CD08C8 differential + perf benchmark.
  const int kSizes[] = {0, 1, 2, 3, 5, 7, 15, 31, 64, 127, 250, 500};
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_nodes = 0, total_moving = 0;

  for (int rep = 0; rep < 6; ++rep) {
    for (int n : kSizes) {
      const uint32_t tree_addr = kMemBase + 0x2000u;
      const uint32_t head_addr = kMemBase + 0x2100u;  // sentinel (_Isnil = 1)
      const uint32_t nodes_base = kMemBase + 0x3000u;
      const uint32_t objs_base = kMemBase + 0x20000u;

      // Clear sentinel & tree header.
      std::memset(g_base + tree_addr, 0, 0x200);
      W32(g_base, tree_addr + 4u, head_addr);
      g_base[head_addr + 45u] = 1;  // _Isnil = 1

      // Build a random BST shape of size n (mix of balanced, left-skewed, right-skewed, random).
      std::vector<uint32_t> node_addrs(n);
      for (int i = 0; i < n; ++i) {
        node_addrs[i] = nodes_base + uint32_t(i) * 64u;
        std::memset(g_base + node_addrs[i], 0, 64u);
        g_base[node_addrs[i] + 45u] = 0;  // _Isnil = 0
        W32(g_base, node_addrs[i] + 0u, head_addr);
        W32(g_base, node_addrs[i] + 4u, head_addr);
        W32(g_base, node_addrs[i] + 8u, head_addr);
        const uint32_t o = objs_base + uint32_t(i) * 256u;
        W32(g_base, node_addrs[i] + 40u, o);
      }

      if (n == 0) {
        W32(g_base, head_addr + 0u, head_addr);
        W32(g_base, head_addr + 4u, head_addr);
        W32(g_base, head_addr + 8u, head_addr);
      } else {
        // Recursive builder producing valid in-order indices 0..n-1 with varied shapes.
        auto build = [&](auto&& self, int lo, int hi, uint32_t parent) -> uint32_t {
          if (lo > hi) return head_addr;
          int mid;
          if (rep == 0) mid = (lo + hi) / 2;
          else if (rep == 1) mid = lo;
          else if (rep == 2) mid = hi;
          else mid = lo + int(rng() % uint64_t(hi - lo + 1));
          const uint32_t cur = node_addrs[mid];
          W32(g_base, cur + 4u, parent);
          const uint32_t l = self(self, lo, mid - 1, cur);
          const uint32_t r = self(self, mid + 1, hi, cur);
          W32(g_base, cur + 0u, l);
          W32(g_base, cur + 8u, r);
          return cur;
        };
        const uint32_t root = build(build, 0, n - 1, head_addr);
        W32(g_base, head_addr + 0u, node_addrs[0]);      // _Left = begin()
        W32(g_base, head_addr + 4u, root);               // _Parent = root
        W32(g_base, head_addr + 8u, node_addrs[n - 1]);  // _Right = rightmost
      }

      // Verify AvanzarNodoRb vs extracted __imp__sub_82CD08C8 at every node + sentinel.
      {
        const uint32_t iter_slot = kMemBase + 0x2080u;
        for (int i = 0; i <= n; ++i) {
          const uint32_t cur = (i < n) ? node_addrs[i] : head_addr;
          W32(g_base, iter_slot, cur);
          PPCContext c{};
          c.r3.u64 = iter_slot;
          __imp__sub_82CD08C8(c, g_base);
          const uint32_t ref_next = R32(g_base, iter_slot);
          const uint32_t nat_next = fh1::d3d_registros::AvanzarNodoRb(g_base, cur);
          if (ref_next != nat_next) {
            std::fprintf(stderr, "[FAIL] AvanzarNodoRb mismatch (n=%d rep=%d cur=0x%x ref=0x%x nat=0x%x)\n",
                         n, rep, cur, ref_next, nat_next);
            return false;
          }
        }
      }

      // Populate prop states (95% stationary, 5% moving or edge values).
      std::vector<uint32_t> saved_160(n), saved_164(n), saved_168(n);
      for (int i = 0; i < n; ++i) {
        if ((rng() % 20u) == 0u) {
          // Moving or edge case
          saved_168[i] = kEdgeBits[rng() % (sizeof(kEdgeBits) / sizeof(kEdgeBits[0]))];
          saved_164[i] = kEdgeBits[rng() % (sizeof(kEdgeBits) / sizeof(kEdgeBits[0]))];
          saved_160[i] = kEdgeBits[rng() % (sizeof(kEdgeBits) / sizeof(kEdgeBits[0]))];
        } else {
          // Stationary
          const float v = float(int(rng() % 100) - 50) * 0.25f;
          uint32_t vb;
          std::memcpy(&vb, &v, 4);
          saved_168[i] = vb;
          saved_164[i] = vb;
          saved_160[i] = (rng() & 1u) ? 0x00000000u : 0x38D1B716u;
        }
      }
      auto reset_objs = [&]() {
        for (int i = 0; i < n; ++i) {
          const uint32_t o = objs_base + uint32_t(i) * 256u;
          W32(g_base, o + 160u, saved_160[i]);
          W32(g_base, o + 164u, saved_164[i]);
          W32(g_base, o + 168u, saved_168[i]);
        }
      };

      const double dt = 0.03333333507180214;
      PPCContext ctx_ref{}, ctx_nat{};
      ctx_ref.r1.u64 = ctx_nat.r1.u64 = kStack;
      ctx_ref.r3.u64 = ctx_nat.r3.u64 = tree_addr;
      ctx_ref.f1.f64 = ctx_nat.f1.f64 = dt;
      ctx_ref.r31.u64 = ctx_nat.r31.u64 = 0xDEADBEEFCAFEBABEull;
      ctx_ref.f31.u64 = ctx_nat.f31.u64 = 0x3FF8000000000000ull;
      ctx_ref.lr = ctx_nat.lr = 0x823E329Cu;

      reset_objs();
      g_calls.clear();
      auto t0 = std::chrono::steady_clock::now();
      __imp__sub_825265B0(ctx_ref, g_base);
      auto t1 = std::chrono::steady_clock::now();
      ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
      auto calls_ref = g_calls;
      std::vector<uint32_t> mem_ref(n);
      for (int i = 0; i < n; ++i) mem_ref[i] = R32(g_base, objs_base + uint32_t(i) * 256u + 164u);

      reset_objs();
      g_calls.clear();
      auto t2 = std::chrono::steady_clock::now();
      fh1::d3d_registros::ActualizarArbolObjetos(ctx_nat, g_base);
      auto t3 = std::chrono::steady_clock::now();
      ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();
      auto calls_nat = g_calls;
      std::vector<uint32_t> mem_nat(n);
      for (int i = 0; i < n; ++i) mem_nat[i] = R32(g_base, objs_base + uint32_t(i) * 256u + 164u);

      if (calls_ref != calls_nat || mem_ref != mem_nat ||
          ctx_ref.r1.u64 != ctx_nat.r1.u64 || ctx_ref.lr != ctx_nat.lr ||
          ctx_ref.r31.u64 != ctx_nat.r31.u64 || ctx_ref.f31.u64 != ctx_nat.f31.u64) {
        std::fprintf(stderr,
                     "[FAIL] sub_825265B0 mismatch (n=%d rep=%d calls_ref=%zu calls_nat=%zu)\n",
                     n, rep, calls_ref.size(), calls_nat.size());
        return false;
      }
      total_nodes += uint64_t(n);
      total_moving += calls_ref.size();
    }
  }
  std::printf("[PASS] sub_82526248 fast-exit: %d edge combinations 0 diffs; "
              "sub_825265B0 + sub_82CD08C8: %llu nodes (%llu moving) 0 diffs  "
              "gen=%.1f us  nat=%.1f us  speedup=%.2fx\n",
              fast_exit_cases, (unsigned long long)total_nodes,
              (unsigned long long)total_moving, ns_gen / 1e3, ns_nat / 1e3, ns_gen / ns_nat);
  return true;
}

bool TestAabbRadiusList(std::mt19937_64& rng) {
  constexpr int kCases = 10000;
  double ns_gen = 0.0, ns_nat = 0.0;
  std::uniform_real_distribution<float> fdist(-200.0f, 200.0f);
  std::uniform_real_distribution<float> rdist(-10.0f, 150.0f);

  const uint32_t obj = kMemBase + 0x100u;
  const uint32_t aabb = kMemBase + 0x200u;
  const uint32_t lista = kMemBase + 0x300u;
  const uint32_t arr = kMemBase + 0x1000u;
  const uint32_t pt = kMemBase + 0x400u;

  W8(g_base, 0x832B9CC4u, 0x5Au);  // non-trivial hit byte
  W8(g_base, 0x832B9CC5u, 0xA5u);  // non-trivial miss byte

  for (int c = 0; c < kCases; ++c) {
    const bool null_aabb = (c == 0);
    const bool null_lista = (c == 1);
    const uint32_t count = (c == 2) ? 0u : uint32_t(1u + (rng() % 24u));
    W32(g_base, obj + 4u, null_aabb ? 0u : aabb);
    W32(g_base, obj + 124u, null_lista ? 0u : lista);
    W32(g_base, lista + 0u, arr);
    W32(g_base, lista + 12u, count);

    for (uint32_t k = 0; k < 4u; ++k) {
      float a = fdist(rng), b = fdist(rng);
      if (a > b) std::swap(a, b);
      if (c % 250 == 17 && k == 0) a = std::numeric_limits<float>::quiet_NaN();
      WF32(g_base, aabb + 16u + k * 4u, a);
      WF32(g_base, aabb + 32u + k * 4u, b);
      WF32(g_base, pt + k * 4u, fdist(rng));
    }
    for (uint32_t i = 0; i < count; ++i) {
      float r = rdist(rng);
      if (c % 250 == 19 && i == count / 2) r = std::numeric_limits<float>::quiet_NaN();
      else if (c % 250 == 23 && i == count - 1) r = 0.0f;
      WF32(g_base, arr + i * 92u + 60u, r);
    }

    PPCContext ctx_ref{}, ctx_nat{};
    ctx_ref.r1.u64 = ctx_nat.r1.u64 = kStack;
    ctx_ref.r3.u64 = ctx_nat.r3.u64 = obj;
    ctx_ref.r4.u64 = ctx_nat.r4.u64 = pt + uint32_t((c & 3) * 4u);

    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_824415F0(ctx_ref, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();

    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::PruebaDistanciaAabbLista(ctx_nat, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (ctx_ref.r3.u64 != ctx_nat.r3.u64) {
      std::fprintf(stderr, "[FAIL] sub_824415F0 case %d: gen=0x%llx nat=0x%llx\n",
                   c, (unsigned long long)ctx_ref.r3.u64, (unsigned long long)ctx_nat.r3.u64);
      return false;
    }
  }
  std::printf("[PASS] AabbRadiusList sub_824415F0: %d cases bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestFrustumAabb8And6(std::mt19937_64& rng) {
  // Set real rodata sign mask at 0x832AF770: {1.0f, 1.0f, -1.0f, 1.0f} big-endian.
  WF32(g_base, 0x832AF770u + 0u, 1.0f);
  WF32(g_base, 0x832AF770u + 4u, 1.0f);
  WF32(g_base, 0x832AF770u + 8u, -1.0f);
  WF32(g_base, 0x832AF770u + 12u, 1.0f);

  constexpr int kCases = 20000;
  double ns_gen8 = 0.0, ns_nat8 = 0.0;
  double ns_gen6 = 0.0, ns_nat6 = 0.0;
  std::uniform_real_distribution<float> pdist(-2.0f, 2.0f);
  std::uniform_real_distribution<float> ddist(-100.0f, 100.0f);
  std::uniform_real_distribution<float> bdist(-50.0f, 50.0f);

  const uint32_t planes6 = kMemBase + 0x500u;
  const uint32_t extra2 = kMemBase + 0x600u;
  const uint32_t out_flags = kMemBase + 0x700u;

  uint32_t hist8[3] = {}, hist6[3] = {};
  uint32_t flags_seen_mask = 0;

  for (int c = 0; c < kCases; ++c) {
    // Mix of realistic axis-aligned frustum boxes (inside/straddle/outside), random planes, 0/-0, NaN
    const bool realistic = (c % 2 == 0);
    float bmin[4], bmax[4];
    if (realistic) {
      // Standard frustum box [-10, 10]^3 in planes (outward normals)
      const float P[6][4] = {
          { 1.0f,  0.0f,  0.0f, -10.0f},
          {-1.0f,  0.0f,  0.0f, -10.0f},
          { 0.0f,  1.0f,  0.0f, -10.0f},
          { 0.0f, -1.0f,  0.0f, -10.0f},
          { 0.0f,  0.0f,  1.0f, -10.0f},
          { 0.0f,  0.0f, -1.0f, -10.0f},
      };
      for (int p = 0; p < 6; ++p) {
        for (int k = 0; k < 4; ++k) WF32(g_base, planes6 + p * 16u + k * 4u, P[p][k]);
      }
      // Extra 2 planes splitting the frustum at varied positions
      WF32(g_base, extra2 + 0u, pdist(rng));
      WF32(g_base, extra2 + 4u, pdist(rng));
      WF32(g_base, extra2 + 8u, pdist(rng));
      WF32(g_base, extra2 + 12u, bdist(rng) * 0.25f);
      WF32(g_base, extra2 + 16u, pdist(rng));
      WF32(g_base, extra2 + 20u, pdist(rng));
      WF32(g_base, extra2 + 24u, pdist(rng));
      WF32(g_base, extra2 + 28u, bdist(rng) * 0.25f);

      const float cx = (c % 6 == 0) ? 0.0f : bdist(rng) * 0.4f;
      const float cy = (c % 6 == 0) ? 0.0f : bdist(rng) * 0.4f;
      const float cz = (c % 6 == 0) ? 0.0f : bdist(rng) * 0.4f;
      const float ex = (c % 6 == 0) ? 2.0f : std::fabs(bdist(rng)) * 0.2f;
      const float ey = (c % 6 == 0) ? 2.0f : std::fabs(bdist(rng)) * 0.2f;
      const float ez = (c % 6 == 0) ? 2.0f : std::fabs(bdist(rng)) * 0.2f;
      bmin[3] = cx - ex; bmin[2] = cy - ey; bmin[1] = cz - ez; bmin[0] = 1.0f;
      bmax[3] = cx + ex; bmax[2] = cy + ey; bmax[1] = cz + ez; bmax[0] = 1.0f;
    } else {
      for (int p = 0; p < 6; ++p) {
        WF32(g_base, planes6 + p * 16u + 0u, pdist(rng));
        WF32(g_base, planes6 + p * 16u + 4u, pdist(rng));
        WF32(g_base, planes6 + p * 16u + 8u, pdist(rng));
        WF32(g_base, planes6 + p * 16u + 12u, ddist(rng));
      }
      for (int p = 0; p < 2; ++p) {
        WF32(g_base, extra2 + p * 16u + 0u, pdist(rng));
        WF32(g_base, extra2 + p * 16u + 4u, pdist(rng));
        WF32(g_base, extra2 + p * 16u + 8u, pdist(rng));
        WF32(g_base, extra2 + p * 16u + 12u, ddist(rng));
      }
      for (int k = 0; k < 4; ++k) {
        bmin[k] = bdist(rng);
        bmax[k] = bdist(rng);
      }
      // Inject edge values: exact 0.0, -0.0, NaN
      if (c % 333 == 1) bmin[2] = std::numeric_limits<float>::quiet_NaN();
      if (c % 333 == 2) WF32(g_base, planes6 + 32u + 12u, -0.0f);
      if (c % 333 == 3) {
        for (int p = 0; p < 6; ++p)
          for (int k = 0; k < 4; ++k) WF32(g_base, planes6 + p * 16u + k * 4u, 0.0f);
      }
    }

    const int32_t mode = (c & 1) ? 1 : int32_t((c >> 1) % 4);

    // --- Test sub_8243FA20 ---
    {
      PPCContext ctx_ref{}, ctx_nat{};
      auto init = [&](PPCContext& ctx) {
        ctx.r1.u64 = kStack;
        ctx.r3.u64 = planes6 + uint32_t((c & 3) * 4u);
        ctx.r4.u64 = extra2 + uint32_t(((c >> 2) & 3) * 4u);
        ctx.r5.s64 = mode;
        ctx.r7.u64 = out_flags;
        for (int k = 0; k < 4; ++k) {
          ctx.v1.f32[k] = bmin[k];
          ctx.v2.f32[k] = bmax[k];
        }
      };
      init(ctx_ref);
      init(ctx_nat);
      W32(g_base, out_flags, 0xDEADBEEFu);
      auto t0 = std::chrono::steady_clock::now();
      __imp__sub_8243FA20(ctx_ref, g_base);
      auto t1 = std::chrono::steady_clock::now();
      ns_gen8 += std::chrono::duration<double, std::nano>(t1 - t0).count();
      const uint32_t ref_flags = R32(g_base, out_flags);

      W32(g_base, out_flags, 0xDEADBEEFu);
      auto t2 = std::chrono::steady_clock::now();
      fh1::d3d_registros::ClasificarFrustumAabb8(ctx_nat, g_base);
      auto t3 = std::chrono::steady_clock::now();
      ns_nat8 += std::chrono::duration<double, std::nano>(t3 - t2).count();
      const uint32_t nat_flags = R32(g_base, out_flags);

      if (ctx_ref.r3.u64 != ctx_nat.r3.u64 || ref_flags != nat_flags) {
        std::fprintf(stderr,
                     "[FAIL] sub_8243FA20 case %d (mode=%d): r3 gen=%llu nat=%llu flags gen=0x%X nat=0x%X\n",
                     c, mode, (unsigned long long)ctx_ref.r3.u64, (unsigned long long)ctx_nat.r3.u64,
                     ref_flags, nat_flags);
        return false;
      }
      if (ctx_ref.r3.u32 < 3u) ++hist8[ctx_ref.r3.u32];
      if (ctx_ref.r3.u32 != 0u && ref_flags <= 40u) flags_seen_mask |= (1u << (ref_flags & 31u));
    }

    // --- Test sub_82441048 ---
    {
      PPCContext ctx_ref{}, ctx_nat{};
      auto init = [&](PPCContext& ctx) {
        ctx.r1.u64 = kStack;
        ctx.r3.u64 = planes6 + uint32_t((c & 3) * 4u);
        for (int k = 0; k < 4; ++k) {
          ctx.v1.f32[k] = bmin[k];
          ctx.v2.f32[k] = bmax[k];
        }
      };
      init(ctx_ref);
      init(ctx_nat);
      auto t0 = std::chrono::steady_clock::now();
      __imp__sub_82441048(ctx_ref, g_base);
      auto t1 = std::chrono::steady_clock::now();
      ns_gen6 += std::chrono::duration<double, std::nano>(t1 - t0).count();

      auto t2 = std::chrono::steady_clock::now();
      fh1::d3d_registros::ClasificarFrustumAabb6(ctx_nat, g_base);
      auto t3 = std::chrono::steady_clock::now();
      ns_nat6 += std::chrono::duration<double, std::nano>(t3 - t2).count();

      if (ctx_ref.r3.u64 != ctx_nat.r3.u64) {
        std::fprintf(stderr, "[FAIL] sub_82441048 case %d: r3 gen=%llu nat=%llu\n",
                     c, (unsigned long long)ctx_ref.r3.u64, (unsigned long long)ctx_nat.r3.u64);
        return false;
      }
      if (ctx_ref.r3.u32 < 3u) ++hist6[ctx_ref.r3.u32];
    }
  }
  std::printf("[PASS] FrustumAabb8 sub_8243FA20: %d cases (out=%u/hit=%u/in=%u, flags_mask=0x%X) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, hist8[0], hist8[1], hist8[2], flags_seen_mask,
              ns_gen8 / 1000.0, ns_nat8 / 1000.0, ns_gen8 / std::max(1.0, ns_nat8));
  std::printf("[PASS] FrustumAabb6 sub_82441048: %d cases (out=%u/hit=%u/in=%u) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, hist6[0], hist6[1], hist6[2],
              ns_gen6 / 1000.0, ns_nat6 / 1000.0, ns_gen6 / std::max(1.0, ns_nat6));
  return true;
}

bool TestComprobarObjetoSuperficie(std::mt19937_64& rng) {
  constexpr uint32_t kCb = 0x82451080u;
  static uint32_t s_ret = 0;
  static uint32_t s_seen_r3 = 0;
  static uint32_t s_seen_lr = 0;
  static uint32_t s_seen_bc = 0;
  static uint32_t s_calls = 0;
  auto mock_cb = [](PPCContext& ctx, uint8_t* base) {
    ++s_calls;
    s_seen_r3 = ctx.r3.u32;
    s_seen_lr = uint32_t(ctx.lr);
    s_seen_bc = R32(base, ctx.r1.u32);
    ctx.r3.u64 = s_ret;
    ctx.r11.u64 = 0xDEADBEEFull;
    ctx.r12.u64 = 0xCAFEBABEull;
  };
  RegisterDispatch(kCb, mock_cb);

  const uint32_t wrap = kMemBase + 0x200u;
  const uint32_t inner = kMemBase + 0x400u;
  const uint32_t vt = kMemBase + 0x600u;
  W32(g_base, vt + 52u, kCb);
  W32(g_base, inner + 0u, vt);

  constexpr int kCases = 2000;
  int n_null = 0, n_true = 0, n_false = 0;
  for (int i = 0; i < kCases; ++i) {
    const bool is_null = (i % 5 == 0);
    W32(g_base, wrap + 4u, is_null ? 0u : inner);
    const uint32_t ret_val = (i % 4 == 0) ? 0u
                             : (i % 4 == 1) ? 0x100u
                             : (i % 4 == 2) ? 1u
                                            : uint32_t(rng());

    s_ret = ret_val;
    s_calls = 0; s_seen_r3 = 0; s_seen_lr = 0; s_seen_bc = 0;
    PPCContext c_ref{};
    c_ref.r1.u32 = kStack;
    c_ref.r3.u32 = wrap;
    c_ref.lr = 0x82410777ull;
    __imp__sub_82413240(c_ref, g_base);
    const uint32_t rc_calls = s_calls, rc_r3 = s_seen_r3, rc_lr = s_seen_lr, rc_bc = s_seen_bc;

    s_calls = 0; s_seen_r3 = 0; s_seen_lr = 0; s_seen_bc = 0;
    PPCContext c_nat{};
    c_nat.r1.u32 = kStack;
    c_nat.r3.u32 = wrap;
    c_nat.lr = 0x82410777ull;
    fh1::d3d_registros::ComprobarObjetoSuperficie(c_nat, g_base);

    if (c_ref.r3.u64 != c_nat.r3.u64 || c_ref.r1.u32 != c_nat.r1.u32 || c_ref.lr != c_nat.lr ||
        rc_calls != s_calls || rc_r3 != s_seen_r3 || rc_lr != s_seen_lr || rc_bc != s_seen_bc) {
      std::fprintf(stderr, "[FAIL] sub_82413240 case %d (null=%d ret=0x%X): r3=0x%llx/0x%llx calls=%u/%u\n",
                   i, int(is_null), ret_val,
                   (unsigned long long)c_ref.r3.u64, (unsigned long long)c_nat.r3.u64,
                   rc_calls, s_calls);
      return false;
    }
    if (is_null) ++n_null;
    else if (c_ref.r3.u32 == 1u) ++n_true;
    else ++n_false;
  }

  // Host benchmark (non-null path returning 0)
  constexpr int kBench = 2000000;
  W32(g_base, wrap + 4u, inner);
  s_ret = 0u;
  PPCContext cb{};
  cb.r1.u32 = kStack;
  uint64_t sink = 0;
  auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    cb.r3.u32 = wrap;
    __imp__sub_82413240(cb, g_base);
    sink += cb.r3.u64;
  }
  auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kBench; ++i) {
    cb.r3.u32 = wrap;
    fh1::d3d_registros::ComprobarObjetoSuperficie(cb, g_base);
    sink += cb.r3.u64;
  }
  auto t2 = std::chrono::steady_clock::now();
  (void)sink;
  const double ms_ref = std::chrono::duration<double, std::milli>(t1 - t0).count();
  const double ms_nat = std::chrono::duration<double, std::milli>(t2 - t1).count();
  std::printf("[PASS] ComprobarObjetoSuperficie sub_82413240: %d cases (null=%d true=%d false=%d) bit-exact "
              "(gen=%.2f ms, native=%.2f ms, speedup=%.2fx)\n",
              kCases, n_null, n_true, n_false, ms_ref, ms_nat, ms_ref / std::max(0.001, ms_nat));
  return true;
}

bool TestCopiarVec16Nodo(std::mt19937_64& rng) {
  constexpr int kCases = 10000;
  double ns_gen = 0.0, ns_nat = 0.0;
  for (int c = 0; c < kCases; ++c) {
    const uint32_t obj = kMemBase + 0x100u;
    const uint32_t src_base = kMemBase + 0x200u + uint32_t((c & 3) * 4u);
    const uint32_t src_aligned = (src_base + 192u) & ~0xFu;
    const uint32_t dst_raw = (c % 19 == 0) ? src_aligned : (kMemBase + 0x500u + uint32_t((c & 3) * 4u));
    const uint32_t dst_aligned = dst_raw & ~0xFu;

    W32(g_base, obj + 16u, src_base);
    for (uint32_t i = 0; i < 16u; ++i) g_base[src_aligned + i] = uint8_t(rng());
    if (dst_aligned != src_aligned) std::memset(g_base + dst_aligned, 0xCC, 16u);

    std::vector<uint8_t> snap(g_base + dst_aligned, g_base + dst_aligned + 16u);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = dst_raw;
      ctx.r4.u64 = obj;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_824416C8(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const uint64_t ref_r10 = ctx.r10.u64;
    uint8_t ref_out[16];
    std::memcpy(ref_out, g_base + dst_aligned, 16u);

    std::memcpy(g_base + dst_aligned, snap.data(), 16u);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::CopiarVec16Nodo(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (ctx.r10.u64 != ref_r10 || std::memcmp(ref_out, g_base + dst_aligned, 16u) != 0) {
      std::fprintf(stderr, "[FAIL] sub_824416C8 case %d\n", c);
      return false;
    }
  }
  std::printf("[PASS] CopiarVec16Nodo sub_824416C8: %d cases bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return true;
}

bool TestEmpaquetarNodoRender(std::mt19937_64& rng) {
  constexpr int kCases = 10000;
  double ns_gen = 0.0, ns_nat = 0.0;
  int n_neg1 = 0, n_null = 0, n_full = 0;

  // Initialize .rdata constant 0x8223A6E0 = {127.0f, 127.0f, 127.0f, 127.0f}.
  for (uint32_t i = 0; i < 4u; ++i) WF32(g_base, 0x8223A6E0u + i * 4u, 127.0f);

  std::uniform_real_distribution<float> fdist(-2.5f, 2.5f);
  const float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, 2.0f, -2.0f, 0.5f, -0.5f,
                            std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity(), 1.0f / 254.0f};

  for (int c = 0; c < kCases; ++c) {
    const uint32_t self = kMemBase + 0x100u;
    const uint32_t arr = kMemBase + 0x1000u;
    const int32_t idx = (c == 0 || c % 29 == 0) ? -1 : int32_t(c % 4);
    W32(g_base, self + 8u, arr);

    const uint32_t node = (idx >= 0) ? (arr + uint32_t(idx) * 240u) : arr;
    std::memset(g_base + node, 0xA5, 240u);
    const uint32_t enabled = (c == 1 || c % 23 == 0) ? 0u : 1u;
    W32(g_base, node + 224u, enabled);
    // Initialize dead-read fields at 116, 120, 176, 180.
    WF32(g_base, node + 116u, fdist(rng));
    WF32(g_base, node + 120u, fdist(rng));
    WF32(g_base, node + 176u, fdist(rng));
    WF32(g_base, node + 180u, fdist(rng));

    auto pick_f = [&]() -> float {
      return (c % 11 == 0) ? specials[rng() % 12] : fdist(rng);
    };
    const float f1 = pick_f();
    const float v1[4] = {pick_f(), pick_f(), pick_f(), pick_f()};
    const float v2[4] = {pick_f(), pick_f(), pick_f(), pick_f()};

    std::vector<uint8_t> snap(g_base + node, g_base + node + 240u);
    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = self;
      ctx.r4.s64 = idx;
      ctx.r30.u64 = 0x1122334455667788ull;
      ctx.r31.u64 = 0x99AABBCCDDEEFF00ull;
      ctx.f1.f64 = double(f1);
      for (int i = 0; i < 4; ++i) {
        ctx.v1.f32[i] = v1[i];
        ctx.v2.f32[i] = v2[i];
      }
      ctx.lr = 0x8245C200ull;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_8245BFE0(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const uint64_t ref_r30 = ctx.r30.u64, ref_r31 = ctx.r31.u64, ref_r1 = ctx.r1.u64;
    std::vector<uint8_t> ref_mem(g_base + node, g_base + node + 240u);

    std::memcpy(g_base + node, snap.data(), 240u);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_registros::EmpaquetarNodoRender(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();

    if (ctx.r30.u64 != ref_r30 || ctx.r31.u64 != ref_r31 || ctx.r1.u64 != ref_r1 ||
        std::memcmp(ref_mem.data(), g_base + node, 240u) != 0) {
      std::fprintf(stderr, "[FAIL] sub_8245BFE0 case %d (idx=%d enabled=%u f1=%g)\n",
                   c, idx, enabled, f1);
      for (uint32_t i = 0; i < 240u; ++i) {
        if (ref_mem[i] != g_base[node + i]) {
          std::fprintf(stderr, "  first diff at node+%u: gen=0x%02X nat=0x%02X\n",
                       i, ref_mem[i], g_base[node + i]);
          break;
        }
      }
      return false;
    }
    if (idx == -1) ++n_neg1;
    else if (!enabled) ++n_null;
    else ++n_full;
  }
  std::printf("[PASS] EmpaquetarNodoRender sub_8245BFE0: %d cases (neg1=%d null=%d full=%d) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, n_neg1, n_null, n_full, ns_gen / 1000.0, ns_nat / 1000.0,
              ns_gen / std::max(1.0, ns_nat));
  return true;
}

}  // namespace

int main() {
  // Map enough address space to cover kMemBase, kStack, kViewBucketTable, rodata, and the indirect dispatch table.
  constexpr size_t kDispatchBase =
      size_t(fh1::d3d_registros::kImagenBase + fh1::d3d_registros::kImagenTam);
  constexpr size_t kDispatchSize =
      size_t((fh1::d3d_registros::kCodigoTam + fh1::d3d_registros::kReservaThunks) * 2);
  g_base = static_cast<uint8_t*>(
      mmap(nullptr, kDispatchBase + kDispatchSize + 0x100000ull, PROT_NONE,
           MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  if (mprotect(g_base + kMemBase, kArenaSize, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + (kStack - 0x10000u), 0x20000u, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + 0x82239000u, 0x2000u, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + 0x832AF000u, 0x1000u, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + 0x832B9000u, 0x1000u, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + kDispatchBase, kDispatchSize, PROT_READ | PROT_WRITE) != 0) {
    std::perror("mprotect");
    return 1;
  }

  RegisterDispatch(fh1::d3d_registros::kAddrAdd140, &__imp__sub_82C09C08);
  RegisterDispatch(kCustomCb1, &MockCb1);
  RegisterDispatch(kCustomCb2, &MockCb2);

  std::mt19937_64 rng(2026112601ull);
  if (!TestComprobarObjetoSuperficie(rng)) return 1;
  if (!TestFlushStates(rng)) return 1;
  if (!TestFlushFetch(rng)) return 1;
  if (!TestCmdListWalker(rng)) return 1;
  if (!TestShaderConstCopy(rng)) return 1;
  if (!TestAabbDist(rng)) return 1;
  if (!TestVisBitmap(rng)) return 1;
  if (!TestObbClamp(rng)) return 1;
  if (!TestD3dDrawClzMasks(rng)) return 1;
  if (!TestPropFastExitAndRbTree(rng)) return 1;
  if (!TestAabbRadiusList(rng)) return 1;
  if (!TestFrustumAabb8And6(rng)) return 1;
  if (!TestCopiarVec16Nodo(rng)) return 1;
  if (!TestEmpaquetarNodoRender(rng)) return 1;
  return 0;
}
