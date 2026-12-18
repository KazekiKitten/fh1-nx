// FH1-nx Phase 2 Host Verification:
// Differential bit-exact test of fh1_streamer_nativo.h (sub_82E47EA0) against
// extracted recompiled __imp__sub_82E47EA0 across 5,000 randomized circular doubly-linked lists
// (including empty lists, 1-node lists, 0% / 50% / 100% purge rates, and list-length sweeps).

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#define FH1_STREAMER_TEST_MOCK_CEE0 1
#include "fh1_streamer_nativo.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_82E47EA0);
extern "C" REX_FUNC(__imp__sub_82E4CF90);
FH1_IEEE_STUB(sub_82E47EA0)
FH1_IEEE_STUB(sub_82E4CF90)

namespace {

struct CallLog {
  uint32_t tag;
  uint32_t a;
  uint32_t b;
  uint32_t c;
  uint32_t r1_delta;
  bool operator==(const CallLog&) const = default;
};

std::vector<CallLog> g_log;
uint8_t* g_base = nullptr;
constexpr uint32_t kStack = 0x70100000u;
constexpr uint32_t kMemBase = 0x40000000u;
constexpr uint32_t kArenaSize = 0x40000u;  // 256 KB
constexpr uint32_t kLocalArena = kMemBase + 0x30000u;
uint32_t g_local_alloc = 0;

inline uint32_t R32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}
inline void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}

extern "C" REX_FUNC(__imp__sub_824A5C78) {
  g_log.push_back({1, ctx.r3.u32, 0, 0, kStack - ctx.r1.u32});
  ctx.r3.u64 = 0xDEADBEEFull;
  ctx.r10.u64 = 0x12345678ull;
}

extern "C" REX_FUNC(__imp__sub_823FD208) {
  g_log.push_back({2, ctx.r3.u32, 0, 0, kStack - ctx.r1.u32});
  W32(base, ctx.r3.u32 + 0, 0xFEEEFEEEu);
  W32(base, ctx.r3.u32 + 4, 0xFEEEFEEEu);
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__sub_8247F018) {
  g_log.push_back({10, ctx.r3.u32, ctx.r4.u32, 0, kStack - ctx.r1.u32});
  const uint32_t lhead = kLocalArena + g_local_alloc;
  g_local_alloc += 0x20u;
  W32(base, lhead + 0, lhead);
  W32(base, lhead + 4, lhead);
  W32(base, ctx.r3.u32 + 0, lhead);
  W32(base, ctx.r3.u32 + 4, 0);
}

extern "C" REX_FUNC(__imp__RtlEnterCriticalSection) {
  g_log.push_back({11, ctx.r3.u32, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(__imp__RtlLeaveCriticalSection) {
  g_log.push_back({12, ctx.r3.u32, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(__imp__sub_82E4CEE0) {
  const uint32_t obj = R32(base, ctx.r4.u32);
  // Deterministic accept/reject based on obj address + byte 42.
  const uint8_t accept = base[obj + 42] & 1u;
  g_log.push_back({13, ctx.r3.u32, ctx.r4.u32, accept, kStack - ctx.r1.u32});
  // Optional side effect: sometimes mutate byte 41 to test re-read correctness.
  if (base[obj + 43] == 1u) {
    base[obj + 41] = 4u;
  }
  ctx.r3.u64 = accept;
}
extern "C" REX_FUNC(sub_82E4CEE0) { __imp__sub_82E4CEE0(ctx, base); }
extern "C" REX_FUNC(__imp__sub_82E4CB78) {}
extern "C" REX_FUNC(__imp__sub_82E49C08) {}
extern "C" REX_FUNC(__imp__sub_82E48580) {}
extern "C" REX_FUNC(__imp__sub_82E43730) {}
extern "C" REX_FUNC(__imp__sub_82E43EA8) {}
extern "C" REX_FUNC(__imp__sub_82E49848) {}
extern "C" REX_FUNC(__imp__sub_823F7808) {}
extern "C" REX_FUNC(__imp__sub_823F7668) {}

extern "C" REX_FUNC(__imp__sub_82544510) {
  const uint32_t list_p = ctx.r3.u32;
  const uint32_t lhead = ctx.r4.u32;
  const uint32_t slot = ctx.r5.u32;
  g_log.push_back({14, list_p, lhead, slot, kStack - ctx.r1.u32});
  const uint32_t lnode = kLocalArena + g_local_alloc;
  g_local_alloc += 0x20u;
  const uint32_t prev = R32(base, lhead + 4);
  W32(base, lnode + 0, lhead);
  W32(base, lnode + 4, prev);
  W32(base, lnode + 8, R32(base, slot));
  W32(base, prev + 0, lnode);
  W32(base, lhead + 4, lnode);
  W32(base, list_p + 4, R32(base, list_p + 4) + 1u);
}

extern "C" REX_FUNC(__imp__sub_824AFB20) {
  g_log.push_back({15, ctx.r3.u32, ctx.r4.u32, 0, kStack - ctx.r1.u32});
  W32(base, ctx.r3.u32, R32(base, ctx.r4.u32));
}

extern "C" REX_FUNC(__imp__sub_82E4A4E0) {
  g_log.push_back({16, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(__imp__sub_82DE7330) {
  g_log.push_back({17, ctx.r3.u32, R32(base, ctx.r3.u32), 0, kStack - ctx.r1.u32});
  W32(base, ctx.r3.u32, 0);
}

extern "C" REX_FUNC(__imp__sub_82D8E600) {
  g_log.push_back({18, ctx.r3.u32, 0, 0, kStack - ctx.r1.u32});
}

extern "C" REX_FUNC(sub_82E47EA0) {
  g_log.push_back({19, ctx.r3.u32, ctx.r4.u32, 0, kStack - ctx.r1.u32});
  fh1::streamer_purga::Procesar(ctx, base);
}

int TestPurge() {
  std::mt19937 rng(20261125);
  constexpr int kCases = 5000;
  double ns_gen = 0.0, ns_nat = 0.0;
  double ns_gen_m0 = 0.0, ns_nat_m0 = 0.0;
  uint64_t total_nodes = 0, total_purged = 0;

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0, kArenaSize);
    const uint32_t list_ptr = kMemBase + 0x100u;
    const uint32_t head = kMemBase + 0x200u;
    const uint32_t count = (c < 10) ? uint32_t(c) : uint32_t(rng() % 64);
    const uint32_t mode = uint32_t(c % 5);

    W32(g_base, list_ptr + 0, head);
    W32(g_base, list_ptr + 4, count);

    std::vector<uint32_t> nodes(count);
    for (uint32_t i = 0; i < count; ++i) {
      nodes[i] = kMemBase + 0x1000u + i * 0x40u;
      const uint32_t obj = kMemBase + 0x10000u + i * 0x80u;
      W32(g_base, nodes[i] + 8, obj);
      uint8_t b40 = uint8_t(rng() % 8);
      uint8_t b41 = uint8_t(rng() % 8);
      if (mode == 0) {
        if (b40 == 6) b40 = 1;
        if (b40 == 4 && b41 == 4) b41 = 3;
      } else if (mode == 1) {
        if ((rng() % 20) != 0) {
          b40 = 2;
          b41 = 0;
        } else {
          b40 = (rng() & 1) ? 6 : 4;
          b41 = 4;
        }
      } else if (mode == 4) {
        b40 = (rng() & 1) ? 6 : 4;
        b41 = 4;
      }
      g_base[obj + 40] = b40;
      g_base[obj + 41] = b41;
    }

    if (count == 0) {
      W32(g_base, head + 0, head);
      W32(g_base, head + 4, head);
    } else {
      W32(g_base, head + 0, nodes[0]);
      W32(g_base, head + 4, nodes[count - 1]);
      for (uint32_t i = 0; i < count; ++i) {
        W32(g_base, nodes[i] + 0, (i + 1 < count) ? nodes[i + 1] : head);
        W32(g_base, nodes[i] + 4, (i > 0) ? nodes[i - 1] : head);
      }
    }
    total_nodes += count;

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = list_ptr;
      ctx.r28.u64 = 0x1111111122222222ull;
      ctx.r29.u64 = 0x3333333344444444ull;
      ctx.r30.u64 = 0x5555555566666666ull;
      ctx.r31.u64 = 0x7777777788888888ull;
      ctx.lr = 0x82E4D088ull;
      g_log.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82E47EA0(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    const double dg = std::chrono::duration<double, std::nano>(t1 - t0).count();
    ns_gen += dg;
    if (mode == 0) ns_gen_m0 += dg;
    const auto ref_log = g_log;
    const auto ref_r1 = ctx.r1.u64;
    const auto ref_lr = ctx.lr;
    const auto ref_r28 = ctx.r28.u64, ref_r29 = ctx.r29.u64, ref_r30 = ctx.r30.u64, ref_r31 = ctx.r31.u64;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::streamer_purga::Procesar(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    const double dn = std::chrono::duration<double, std::nano>(t3 - t2).count();
    ns_nat += dn;
    if (mode == 0) ns_nat_m0 += dn;

    total_purged += g_log.size() / 2;

    if (g_log != ref_log) {
      std::fprintf(stderr, "[FAIL] sub_82E47EA0 case %d: call log mismatch (gen=%zu nat=%zu)\n",
                   c, ref_log.size(), g_log.size());
      return 1;
    }
    if (std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0) {
      std::fprintf(stderr, "[FAIL] sub_82E47EA0 case %d: memory mismatch\n", c);
      return 1;
    }
    if (ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr ||
        ctx.r28.u64 != ref_r28 || ctx.r29.u64 != ref_r29 ||
        ctx.r30.u64 != ref_r30 || ctx.r31.u64 != ref_r31) {
      std::fprintf(stderr, "[FAIL] sub_82E47EA0 case %d: callee-saved register mismatch\n", c);
      return 1;
    }
  }

  std::printf("[PASS] Streamer purge sub_82E47EA0: %d random lists (%llu nodes, %llu purged) bit-exact "
              "(all: gen=%.1f us nat=%.1f us %.2fx | 0%%-match: gen=%.1f us nat=%.1f us %.2fx)\n",
              kCases, (unsigned long long)total_nodes, (unsigned long long)total_purged,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat),
              ns_gen_m0 / 1000.0, ns_nat_m0 / 1000.0, ns_gen_m0 / std::max(1.0, ns_nat_m0));
  return 0;
}

int TestScan() {
  std::mt19937 rng(20261127);
  constexpr int kCases = 4000;
  double ns_gen = 0.0, ns_nat = 0.0;
  double ns_gen_m0 = 0.0, ns_nat_m0 = 0.0;
  uint64_t total_nodes = 0, total_dispatched = 0;

  W32(g_base, 0x834B36A8u, 0xCAFEBABEu);

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0, kArenaSize);
    const uint32_t self = kMemBase + 0x100u;
    const uint32_t head = kMemBase + 0x400u;
    const uint32_t count = (c < 12) ? uint32_t(c) : uint32_t(rng() % 64);
    const uint32_t mode = uint32_t(c % 5);  // 0: 0% b41==0, 1: 5%, 2: 25%, 3: 75%, 4: 100%

    W32(g_base, self + 108, 0x13572468u ^ uint32_t(c));
    W32(g_base, self + 112, head);
    W32(g_base, self + 116, count);

    std::vector<uint32_t> nodes(count);
    for (uint32_t i = 0; i < count; ++i) {
      nodes[i] = kMemBase + 0x1000u + i * 0x40u;
      const uint32_t obj = kMemBase + 0x10000u + i * 0x80u;
      W32(g_base, nodes[i] + 8, obj);
      uint8_t b40 = uint8_t(rng() % 8);
      uint8_t b41 = uint8_t(1u + (rng() % 7u));
      if (mode == 1 && (rng() % 20) == 0) b41 = 0;
      else if (mode == 2 && (rng() % 4) == 0) b41 = 0;
      else if (mode == 3 && (rng() % 4) != 0) b41 = 0;
      else if (mode == 4) b41 = 0;
      g_base[obj + 40] = b40;
      g_base[obj + 41] = b41;
      g_base[obj + 42] = uint8_t(rng() & 1u);
      g_base[obj + 43] = uint8_t((rng() % 5) == 0 ? 1u : 0u);
    }

    if (count == 0) {
      W32(g_base, head + 0, head);
      W32(g_base, head + 4, head);
    } else {
      W32(g_base, head + 0, nodes[0]);
      W32(g_base, head + 4, nodes[count - 1]);
      for (uint32_t i = 0; i < count; ++i) {
        W32(g_base, nodes[i] + 0, (i + 1 < count) ? nodes[i + 1] : head);
        W32(g_base, nodes[i] + 4, (i > 0) ? nodes[i - 1] : head);
      }
    }
    total_nodes += count;

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    PPCContext ctx{};
    auto setup = [&]() {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = self;
      ctx.r26.u64 = 0xAAAAAAAAAAAAAAAAull;
      ctx.r27.u64 = 0xBBBBBBBBBBBBBBBBull;
      ctx.r28.u64 = 0x1111111122222222ull;
      ctx.r29.u64 = 0x3333333344444444ull;
      ctx.r30.u64 = 0x5555555566666666ull;
      ctx.r31.u64 = 0x7777777788888888ull;
      ctx.lr = 0x82E4B500ull;
      g_log.clear();
      g_local_alloc = 0;
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82E4CF90(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    const double dg = std::chrono::duration<double, std::nano>(t1 - t0).count();
    ns_gen += dg;
    if (mode == 0) ns_gen_m0 += dg;
    const auto ref_log = g_log;
    const auto ref_r3 = ctx.r3.u64;
    const auto ref_r1 = ctx.r1.u64;
    const auto ref_lr = ctx.lr;
    const auto ref_r26 = ctx.r26.u64, ref_r27 = ctx.r27.u64;
    const auto ref_r28 = ctx.r28.u64, ref_r29 = ctx.r29.u64, ref_r30 = ctx.r30.u64, ref_r31 = ctx.r31.u64;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::streamer_purga::ProcesarEscaneo(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    const double dn = std::chrono::duration<double, std::nano>(t3 - t2).count();
    ns_nat += dn;
    if (mode == 0) ns_nat_m0 += dn;

    for (const auto& e : g_log) {
      if (e.tag == 16) ++total_dispatched;
    }

    if (g_log != ref_log) {
      std::fprintf(stderr, "[FAIL] sub_82E4CF90 case %d: call log mismatch (gen=%zu nat=%zu)\n",
                   c, ref_log.size(), g_log.size());
      return 1;
    }
    if (std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0) {
      std::fprintf(stderr, "[FAIL] sub_82E4CF90 case %d: memory mismatch\n", c);
      return 1;
    }
    if (ctx.r3.u64 != ref_r3 || ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr ||
        ctx.r26.u64 != ref_r26 || ctx.r27.u64 != ref_r27 ||
        ctx.r28.u64 != ref_r28 || ctx.r29.u64 != ref_r29 ||
        ctx.r30.u64 != ref_r30 || ctx.r31.u64 != ref_r31) {
      std::fprintf(stderr, "[FAIL] sub_82E4CF90 case %d: register mismatch (r3=%llu vs %llu)\n",
                   c, (unsigned long long)ctx.r3.u64, (unsigned long long)ref_r3);
      return 1;
    }
  }

  std::printf("[PASS] Streamer scan  sub_82E4CF90: %d random lists (%llu nodes, %llu dispatched) bit-exact "
              "(all: gen=%.1f us nat=%.1f us %.2fx | 0%%-match: gen=%.1f us nat=%.1f us %.2fx)\n",
              kCases, (unsigned long long)total_nodes, (unsigned long long)total_dispatched,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat),
              ns_gen_m0 / 1000.0, ns_nat_m0 / 1000.0, ns_gen_m0 / std::max(1.0, ns_nat_m0));
  return 0;
}

}  // namespace

int main() {
  g_base = static_cast<uint8_t*>(
      mmap(nullptr, 0x90000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  if (mprotect(g_base + kMemBase, kArenaSize, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + (kStack - 0x10000u), 0x20000u, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + 0x834B3000u, 0x1000u, PROT_READ | PROT_WRITE) != 0) {
    std::perror("mprotect");
    return 1;
  }

  if (TestPurge() != 0) return 1;
  if (TestScan() != 0) return 1;
  return 0;
}
