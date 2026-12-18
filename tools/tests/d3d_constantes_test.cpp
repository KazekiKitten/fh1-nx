// FH1-nx Phase 3 Host Verification:
// Differential bit-exact test of fh1_d3d_constantes_nativo.h (D3DDevice::FlushFloatConstants,
// sub_824168B0) against extracted recompiled __imp__sub_824168B0 across 5,000 randomized
// 64-bit dirty constant masks, all 4 ring alignments (write & 0xF = 0,4,8,12), unaligned edge
// cases, and ring-wrap calls into __imp__sub_824679E8.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "fh1_d3d_constantes_nativo.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_824168B0);
FH1_IEEE_STUB(sub_824168B0)

namespace {

struct WrapCall {
  uint32_t device, write, reg_base, shadow_m4, reg_count, stride, r1_delta;
  bool operator==(const WrapCall&) const = default;
};

std::vector<WrapCall> g_wraps;
uint8_t* g_base = nullptr;
constexpr uint32_t kStack = 0x70100000u;
constexpr uint32_t kMemBase = 0x40000000u;
constexpr uint32_t kArenaSize = 0x40000u;  // 256 KB
constexpr uint32_t kRingBase = kMemBase + 0x10000u;

inline void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}

extern "C" REX_FUNC(__imp__sub_824679E8) {
  g_wraps.push_back({ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                     kStack - ctx.r1.u32});
  // Simulate segment reset to kRingBase + 0x4000 with plenty of limit.
  const uint32_t new_write = kRingBase + 0x4000u + (ctx.r7.u32 << 2);
  W32(base, ctx.r3.u32 + 52, kRingBase + 0x20000u);
  ctx.r3.u64 = new_write;
}

}  // namespace

int main() {
  g_base = static_cast<uint8_t*>(
      mmap(nullptr, 0x80000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  if (mprotect(g_base + kMemBase, kArenaSize, PROT_READ | PROT_WRITE) != 0 ||
      mprotect(g_base + (kStack - 0x10000u), 0x20000u, PROT_READ | PROT_WRITE) != 0) {
    std::perror("mprotect");
    return 1;
  }

  std::mt19937_64 rng(2026112503ull);
  constexpr int kCases = 5000;
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_blocks = 0, total_wraps = 0;

  for (int c = 0; c < kCases; ++c) {
    std::memset(g_base + kMemBase, 0xA5, kArenaSize);
    const uint32_t device = kMemBase + 0x100u;
    const uint32_t shadow = kMemBase + 0x4000u + ((c % 25 == 0) ? 4u : 0u);  // 4% unaligned shadow edge test
    const uint32_t write_init = kRingBase + 0x100u + (uint32_t(c & 3) * 4u);
    const bool force_wrap = (c % 17 == 0);
    const uint32_t limit = force_wrap ? (write_init + 0x80u) : (kRingBase + 0x20000u);

    // Fill 4096-byte shadow with deterministic non-trivial pattern.
    for (uint32_t i = 0; i < 4096u; i += 4u) {
      W32(g_base, shadow + i, uint32_t(rng()));
    }

    uint64_t mask;
    if (c == 0) mask = ~0ull;                    // all 64 bits set
    else if (c == 1) mask = 1ull;                // LSB only
    else if (c == 2) mask = 1ull << 63;          // MSB only
    else if (c == 3) mask = 0xAAAAAAAAAAAAAAAAull;  // alternating
    else if (c == 4) mask = 0x5555555555555555ull;
    else {
      // Mix sparse (1-4 runs) and dense masks matching real D3D draws.
      const int kind = c % 4;
      if (kind == 0) mask = rng();
      else if (kind == 1) mask = (1ull << (rng() % 64)) | (1ull << (rng() % 64));
      else if (kind == 2) mask = (0xFull << (rng() % 60));
      else mask = rng() & rng();
      if (mask == 0) mask = 1ull << (c & 63);
    }
    total_blocks += uint64_t(__builtin_popcountll(mask));

    const uint32_t reg_start = (c & 1) ? 0x4000u : 0x4400u;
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
      ctx.r22.u64 = 0x1111222233334444ull;
      ctx.r31.u64 = 0x9999888877776666ull;
      ctx.lr = 0x829EBF78ull;
      g_wraps.clear();
    };

    setup();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_824168B0(ctx, g_base);
    auto t1 = std::chrono::steady_clock::now();
    ns_gen += std::chrono::duration<double, std::nano>(t1 - t0).count();
    const auto ref_wraps = g_wraps;
    const auto ref_r1 = ctx.r1.u64, ref_lr = ctx.lr, ref_r22 = ctx.r22.u64, ref_r31 = ctx.r31.u64;
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + kArenaSize);

    std::memcpy(g_base + kMemBase, snap.data(), kArenaSize);
    setup();
    auto t2 = std::chrono::steady_clock::now();
    fh1::d3d_constantes::Procesar(ctx, g_base);
    auto t3 = std::chrono::steady_clock::now();
    ns_nat += std::chrono::duration<double, std::nano>(t3 - t2).count();
    total_wraps += g_wraps.size();

    if (g_wraps != ref_wraps) {
      std::fprintf(stderr, "[FAIL] case %d: wrap call mismatch (gen=%zu nat=%zu)\n",
                   c, ref_wraps.size(), g_wraps.size());
      return 1;
    }
    if (std::memcmp(ref_mem.data(), g_base + kMemBase, kArenaSize) != 0) {
      for (uint32_t i = 0; i < kArenaSize; ++i) {
        if (ref_mem[i] != g_base[kMemBase + i]) {
          std::fprintf(stderr, "[FAIL] case %d (mask=0x%016llx, align=%u, wrap=%d): mem diff at +0x%X: gen=0x%02X nat=0x%02X\n",
                       c, (unsigned long long)mask, write_init & 0xFu, int(force_wrap), i,
                       ref_mem[i], g_base[kMemBase + i]);
          return 1;
        }
      }
    }
    if (ctx.r1.u64 != ref_r1 || ctx.lr != ref_lr || ctx.r22.u64 != ref_r22 || ctx.r31.u64 != ref_r31) {
      std::fprintf(stderr, "[FAIL] case %d: callee-saved register mismatch\n", c);
      return 1;
    }
  }

  std::printf("[PASS] D3DDevice::FlushFloatConstants sub_824168B0: %d cases (%llu 64B blocks, %llu wraps) bit-exact "
              "(gen=%.1f us, native=%.1f us, speedup=%.2fx)\n",
              kCases, (unsigned long long)total_blocks, (unsigned long long)total_wraps,
              ns_gen / 1000.0, ns_nat / 1000.0, ns_gen / std::max(1.0, ns_nat));
  return 0;
}
