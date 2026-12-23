// FH1-nx Item 3 Host Verification:
// Differential test of fh1_fmod_nativo.h:
//   1. sub_8301CC08 (FMOD_Resampler_Linear)
//   2. sub_82FAE0B8 (FMOD::DSPConnectionI::mix)
//   3. sub_8302A1B8 (FMOD MPEG Layer-3 polyphase synthesis windowing)
// against their extracted recompiled __imp__sub_* implementations.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "fh1_fmod_nativo.h"
#include "stubs.h"

extern "C" {
REX_FUNC(__imp__sub_8301CC08);
REX_FUNC(__imp__sub_82FAE0B8);
REX_FUNC(__imp__sub_82FAB740);
REX_FUNC(__imp__sub_82FAC780);
REX_FUNC(__imp__sub_82FAC840);
REX_FUNC(__imp__sub_83000278);
REX_FUNC(__imp__sub_83000350);
REX_FUNC(__imp__sub_83000428);
REX_FUNC(__imp__sub_830005E8);
REX_FUNC(__imp__sub_830007F0);
REX_FUNC(__imp__sub_830009B8);
REX_FUNC(__imp__sub_83000BE0);
REX_FUNC(__imp__sub_83000D20);
REX_FUNC(__imp__sub_8302A1B8);

REX_FUNC(rexcrt_memset) {
  std::memset(base + ctx.r3.u32, int(ctx.r4.u32 & 0xFF), ctx.r5.u32);
  ctx.r3.u64 = ctx.r3.u32;
}
volatile unsigned long long g_rex_flush_flow_checked = 0;
void RexFlushFlowMismatch(int) noexcept {}
}

FH1_IEEE_STUB(sub_8301CC08)
FH1_IEEE_STUB(sub_82FAE0B8)
FH1_IEEE_STUB(sub_82FAB740)
FH1_IEEE_STUB(sub_83000278)
FH1_IEEE_STUB(sub_83000350)
FH1_IEEE_STUB(sub_8302A1B8)

namespace {

uint8_t* g_base = nullptr;
constexpr uint32_t kStack = 0x70100000u;
constexpr uint32_t kArena = 0x40000000u;
constexpr uint32_t kArenaSize = 0x100000u;  // 1 MB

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
inline void Wf(uint8_t* b, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  W32(b, a, u);
}
inline uint16_t R16(const uint8_t* b, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, b + a, 2);
  return __builtin_bswap16(v);
}
inline uint32_t R32(const uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}
inline uint64_t R64(const uint8_t* b, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, b + a, 8);
  return __builtin_bswap64(v);
}
inline float Rf(const uint8_t* b, uint32_t a) {
  uint32_t u = R32(b, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline uint16_t FloatToF16D3D(float f) {
  // Simple finite normal/zero half-float encoder for test matrices.
  if (f == 0.0f) return 0;
  uint32_t bits;
  std::memcpy(&bits, &f, 4);
  uint32_t sign = (bits >> 16) & 0x8000u;
  int32_t exp = int32_t((bits >> 23) & 0xFFu) - 127 + 15;
  uint32_t mant = (bits >> 13) & 0x03FFu;
  if (exp <= 0) return uint16_t(sign);
  if (exp >= 31) exp = 30;
  return uint16_t(sign | (uint32_t(exp) << 10) | mant);
}

// ============================================================================
// TEST 1: FMOD_Resampler_Linear (sub_8301CC08)
// ============================================================================
bool TestResampler(std::mt19937_64& rng) {
  const uint32_t in_addr = kArena + 0x1000u;
  const uint32_t out_addr_base = kArena + 0x40000u;
  const uint32_t pos_addr = kArena + 0x80000u;
  const uint32_t spd_addr = kArena + 0x80010u;

  std::uniform_real_distribution<float> fdist(-1.0f, 1.0f);
  const int channels_list[] = {1, 2, 4, 6};
  const int lengths_list[] = {0, 1, 2, 3, 5, 16, 63, 128};
  const uint64_t speeds_list[] = {
      0x0000000080000000ull,  // 0.5x
      0x0000000100000000ull,  // 1.0x
      0x000000015F71C3A5ull,  // ~1.3728x
      0x0000000200000000ull,  // 2.0x
      0x000000003A9F12B7ull,  // ~0.229x
  };

  int total_cases = 0;
  int max_ulp = 0;
  float max_abs = 0.0f;
  for (uint32_t fmt = 1; fmt <= 5; ++fmt) {
    for (int ch : channels_list) {
      for (int len : lengths_list) {
        for (int s_idx = 0; s_idx < 5; ++s_idx) {
          ++total_cases;
          const uint32_t out_addr = out_addr_base + uint32_t((total_cases & 3) * 16);
          const uint64_t spd = speeds_list[s_idx];
          const uint64_t pos0 = (uint64_t(rng() % 5) << 32) | (rng() & 0xFFFFFFFFull);

          // Fill input buffer generously (at least 600 frames).
          const uint32_t in_frames = 600u;
          if (fmt == 1) {
            for (uint32_t i = 0; i < in_frames * uint32_t(ch); ++i)
              W8(g_base, in_addr + i, uint8_t(rng() & 0xFF));
          } else if (fmt == 2) {
            for (uint32_t i = 0; i < in_frames * uint32_t(ch); ++i)
              W16(g_base, in_addr + i * 2u, uint16_t(rng() & 0xFFFF));
          } else if (fmt == 3) {
            for (uint32_t i = 0; i < in_frames * uint32_t(ch) * 3u; ++i)
              W8(g_base, in_addr + i, uint8_t(rng() & 0xFF));
          } else if (fmt == 4) {
            for (uint32_t i = 0; i < in_frames * uint32_t(ch); ++i)
              W32(g_base, in_addr + i * 4u, uint32_t(rng()));
          } else {
            for (uint32_t i = 0; i < in_frames * uint32_t(ch); ++i)
              Wf(g_base, in_addr + i * 4u, fdist(rng));
          }

          const uint32_t out_bytes = uint32_t(len) * uint32_t(ch) * 4u;
          std::memset(g_base + out_addr, 0xCC, out_bytes + 32u);
          W64(g_base, pos_addr, pos0);
          W64(g_base, spd_addr, spd);

          PPCContext ctx_gen{};
          ctx_gen.r1.u64 = kStack;
          ctx_gen.r3.u64 = out_addr;
          ctx_gen.r4.u64 = uint32_t(len);
          ctx_gen.r5.u64 = in_addr;
          ctx_gen.r6.u64 = fmt;
          ctx_gen.r7.u64 = pos_addr;
          ctx_gen.r8.u64 = spd_addr;
          ctx_gen.r9.u64 = uint32_t(ch);
          __imp__sub_8301CC08(ctx_gen, g_base);

          std::vector<uint8_t> gen_out(g_base + out_addr, g_base + out_addr + out_bytes + 32u);
          const uint64_t gen_pos = R64(g_base, pos_addr);

          std::memset(g_base + out_addr, 0xCC, out_bytes + 32u);
          W64(g_base, pos_addr, pos0);
          W64(g_base, spd_addr, spd);

          PPCContext ctx_nat{};
          ctx_nat.r1.u64 = kStack;
          ctx_nat.r3.u64 = out_addr;
          ctx_nat.r4.u64 = uint32_t(len);
          ctx_nat.r5.u64 = in_addr;
          ctx_nat.r6.u64 = fmt;
          ctx_nat.r7.u64 = pos_addr;
          ctx_nat.r8.u64 = spd_addr;
          ctx_nat.r9.u64 = uint32_t(ch);
          fh1::fmod::ResamplerLinear(ctx_nat, g_base);

          const uint64_t nat_pos = R64(g_base, pos_addr);
          if (nat_pos != gen_pos) {
            std::fprintf(stderr, "FAIL ResamplerLinear pos fmt=%u ch=%d len=%d: gen=%016llx nat=%016llx\n",
                         fmt, ch, len, (unsigned long long)gen_pos, (unsigned long long)nat_pos);
            return false;
          }
          if (std::memcmp(gen_out.data() + out_bytes, g_base + out_addr + out_bytes, 32u) != 0) {
            std::fprintf(stderr, "FAIL ResamplerLinear sentinel bytes fmt=%u ch=%d len=%d\n", fmt, ch, len);
            return false;
          }
          for (uint32_t j = 0; j < uint32_t(len) * uint32_t(ch); ++j) {
            uint32_t gbits, nbits;
            std::memcpy(&gbits, gen_out.data() + j * 4u, 4);
            std::memcpy(&nbits, g_base + out_addr + j * 4u, 4);
            gbits = __builtin_bswap32(gbits);
            nbits = __builtin_bswap32(nbits);
            if (gbits != nbits) {
              float gf, nf;
              std::memcpy(&gf, &gbits, 4);
              std::memcpy(&nf, &nbits, 4);
              const float diff = std::fabs(gf - nf);
              const int32_t ulp = std::abs(int32_t(gbits) - int32_t(nbits));
              if (diff > 1e-6f && ulp > 2) {
                std::fprintf(stderr,
                             "FAIL ResamplerLinear fmt=%u ch=%d len=%d idx=%u: gen=%08X (%.9g) nat=%08X (%.9g) ulp=%d\n",
                             fmt, ch, len, j, gbits, gf, nbits, nf, ulp);
                return false;
              }
              if (ulp > max_ulp) max_ulp = ulp;
              if (diff > max_abs) max_abs = diff;
            }
          }
        }
      }
    }
  }

  // Benchmark: 512-sample PCM16 stereo (dominant FMOD mixer call).
  constexpr int kBenchIters = 5000;
  for (uint32_t i = 0; i < 4096u; ++i) W16(g_base, in_addr + i * 2u, uint16_t(rng() & 0xFFFF));
  W64(g_base, spd_addr, 0x000000013A9F12B7ull);
  auto bench = [&](bool native) {
    auto t0 = std::chrono::steady_clock::now();
    for (int it = 0; it < kBenchIters; ++it) {
      W64(g_base, pos_addr, 0x0000000012345678ull);
      PPCContext ctx{};
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = out_addr_base;
      ctx.r4.u64 = 512u;
      ctx.r5.u64 = in_addr;
      ctx.r6.u64 = 2u;
      ctx.r7.u64 = pos_addr;
      ctx.r8.u64 = spd_addr;
      ctx.r9.u64 = 2u;
      if (native) fh1::fmod::ResamplerLinear(ctx, g_base);
      else __imp__sub_8301CC08(ctx, g_base);
    }
    auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::nano>(t1 - t0).count() / kBenchIters;
  };
  const double ns_gen = bench(false);
  const double ns_nat = bench(true);
  std::printf("[PASS] ResamplerLinear (sub_8301CC08): %d cases (max_ulp=%d, max_abs=%.2e) | 512x2 PCM16 host gen=%.0f ns, nat=%.0f ns (%.2fx)\n",
              total_cases, max_ulp, max_abs, ns_gen, ns_nat, ns_gen / std::max(1.0, ns_nat));
  return true;
}

// ============================================================================
// TEST 2: FMOD::DSPConnectionI::mix (sub_82FAE0B8)
// ============================================================================
bool TestMixConnection(std::mt19937_64& rng) {
  const uint32_t self = kArena + 0x1000u;
  const uint32_t rows_base = kArena + 0x2000u;  // target(+40), levels(+72), delta(+104)
  const uint32_t in_addr_base = kArena + 0x10000u;
  const uint32_t out_addr_base = kArena + 0x40000u;

  std::uniform_real_distribution<float> fdist(-1.0f, 1.0f);
  std::uniform_real_distribution<float> gdist(-0.9f, 0.9f);

  struct CaseSpec {
    int outch, inch;
    int mode;  // 0=full, 1=diag/id, 2=col0, 3=ramp, 4=silent, 5=null_in
    uint32_t len;
  };
  std::vector<CaseSpec> specs;
  const std::pair<int, int> pairs[] = {
      {2, 1}, {2, 2}, {6, 1}, {6, 2}, {6, 6}, {8, 1}, {8, 2}, {8, 8}, {4, 3}, {3, 5}, {1, 1}, {2, 6}
  };
  for (auto [o, i] : pairs) {
    for (int mode = 0; mode <= 5; ++mode) {
      for (uint32_t len : {0u, 1u, 3u, 17u, 64u}) {
        specs.push_back({o, i, mode, len});
      }
    }
  }

  int total_cases = 0;
  int max_ulp = 0;
  float max_abs = 0.0f;
  for (const auto& sp : specs) {
    ++total_cases;
    const uint32_t in_addr = (sp.mode == 5) ? 0u : (in_addr_base + uint32_t((total_cases & 3) * 16));
    const uint32_t out_addr = out_addr_base + uint32_t(((total_cases >> 2) & 3) * 16);

    // Build DSPConnectionI struct.
    std::memset(g_base + self, 0, 256);
    std::memset(g_base + rows_base, 0, 0x2000);
    W16(g_base, self + 36u, uint16_t(sp.outch));
    W16(g_base, self + 38u, uint16_t(sp.inch));
    for (int r = 0; r < sp.outch; ++r) {
      const uint32_t target_r = rows_base + uint32_t(r) * 64u;
      const uint32_t levels_r = rows_base + 0x400u + uint32_t(r) * 64u;
      const uint32_t delta_r = rows_base + 0x800u + uint32_t(r) * 64u;
      W32(g_base, self + 40u + uint32_t(r) * 4u, target_r);
      W32(g_base, self + 72u + uint32_t(r) * 4u, levels_r);
      W32(g_base, self + 104u + uint32_t(r) * 4u, delta_r);
      for (int c = 0; c < sp.inch; ++c) {
        float tval = gdist(rng);
        float lval = gdist(rng);
        float dval = gdist(rng) * 0.01f;
        if (sp.mode == 1) {
          tval = (r == c) ? 1.0f : 0.0f;
          lval = (r == c) ? ((sp.outch == 2 || sp.outch == 6 || sp.outch == 8) ? gdist(rng) : 1.0f) : 0.0f;
          if (sp.outch == sp.inch && (sp.outch == 6 || sp.outch == 8)) lval = (r == c) ? 1.0f : 0.0f;
        } else if (sp.mode == 2) {
          tval = (c == 0) ? gdist(rng) : 0.0f;
          lval = (c == 0) ? gdist(rng) : 0.0f;
        }
        W16(g_base, target_r + uint32_t(c) * 2u, FloatToF16D3D(tval));
        W16(g_base, levels_r + uint32_t(c) * 2u, FloatToF16D3D(lval));
        W16(g_base, delta_r + uint32_t(c) * 2u, FloatToF16D3D(dval));
      }
    }
    const uint16_t ramp = (sp.mode == 3) ? uint16_t((total_cases & 1) ? 7u : 100u) : 0u;
    const float vol = (sp.mode == 4) ? 1e-7f : ((sp.mode == 1 && sp.outch == sp.inch) ? 1.0f : 0.75f);
    W16(g_base, self + 144u, ramp);
    Wf(g_base, self + 148u, vol);

    const uint32_t in_words = sp.len * uint32_t(sp.inch);
    const uint32_t out_words = sp.len * uint32_t(sp.outch);
    if (in_addr) {
      for (uint32_t i = 0; i < in_words; ++i) Wf(g_base, in_addr + i * 4u, fdist(rng));
    }
    std::vector<float> init_out(out_words);
    for (uint32_t i = 0; i < out_words; ++i) init_out[i] = fdist(rng);

    auto save_self_and_rows = [&]() {
      std::vector<uint8_t> s(256 + 0x2000);
      std::memcpy(s.data(), g_base + self, 256);
      std::memcpy(s.data() + 256, g_base + rows_base, 0x2000);
      return s;
    };
    auto restore_self_and_rows = [&](const std::vector<uint8_t>& s) {
      std::memcpy(g_base + self, s.data(), 256);
      std::memcpy(g_base + rows_base, s.data() + 256, 0x2000);
    };
    const auto saved_state = save_self_and_rows();

    for (uint32_t i = 0; i < out_words; ++i) Wf(g_base, out_addr + i * 4u, init_out[i]);
    PPCContext ctx_gen{};
    ctx_gen.r1.u64 = kStack;
    ctx_gen.r3.u64 = self;
    ctx_gen.r4.u64 = out_addr;
    ctx_gen.r5.u64 = in_addr;
    ctx_gen.r6.u64 = uint32_t(sp.outch);
    ctx_gen.r7.u64 = uint32_t(sp.inch);
    ctx_gen.r8.u64 = sp.len;
    __imp__sub_82FAE0B8(ctx_gen, g_base);

    std::vector<uint8_t> gen_out(g_base + out_addr, g_base + out_addr + out_words * 4u);
    const auto gen_state = save_self_and_rows();

    restore_self_and_rows(saved_state);
    for (uint32_t i = 0; i < out_words; ++i) Wf(g_base, out_addr + i * 4u, init_out[i]);
    PPCContext ctx_nat{};
    ctx_nat.r1.u64 = kStack;
    ctx_nat.r3.u64 = self;
    ctx_nat.r4.u64 = out_addr;
    ctx_nat.r5.u64 = in_addr;
    ctx_nat.r6.u64 = uint32_t(sp.outch);
    ctx_nat.r7.u64 = uint32_t(sp.inch);
    ctx_nat.r8.u64 = sp.len;
    fh1::fmod::MixConnection(ctx_nat, g_base);

    const auto nat_state = save_self_and_rows();
    if (ctx_nat.r3.u32 != ctx_gen.r3.u32 || nat_state != gen_state) {
      std::fprintf(stderr, "FAIL MixConnection state outch=%d inch=%d mode=%d len=%u r3 gen=%u nat=%u ramp0=%u\n",
                   sp.outch, sp.inch, sp.mode, sp.len, ctx_gen.r3.u32, ctx_nat.r3.u32, ramp);
      std::fprintf(stderr, "  init: lvl0=0x%04X dlt0=0x%04X lvl1=0x%04X dlt1=0x%04X\n",
                   R16(saved_state.data() + 256, 0x400), R16(saved_state.data() + 256, 0x800),
                   R16(saved_state.data() + 256, 0x440), R16(saved_state.data() + 256, 0x840));
      std::fprintf(stderr, "  gen : lvl0=0x%04X dlt0=0x%04X lvl1=0x%04X dlt1=0x%04X rem=%u\n",
                   R16(gen_state.data() + 256, 0x400), R16(gen_state.data() + 256, 0x800),
                   R16(gen_state.data() + 256, 0x440), R16(gen_state.data() + 256, 0x840),
                   R16(gen_state.data(), 144));
      std::fprintf(stderr, "  nat : lvl0=0x%04X dlt0=0x%04X lvl1=0x%04X dlt1=0x%04X rem=%u\n",
                   R16(nat_state.data() + 256, 0x400), R16(nat_state.data() + 256, 0x800),
                   R16(nat_state.data() + 256, 0x440), R16(nat_state.data() + 256, 0x840),
                   R16(nat_state.data(), 144));
      return false;
    }
    for (uint32_t j = 0; j < out_words; ++j) {
      uint32_t gbits, nbits;
      std::memcpy(&gbits, gen_out.data() + j * 4u, 4);
      std::memcpy(&nbits, g_base + out_addr + j * 4u, 4);
      gbits = __builtin_bswap32(gbits);
      nbits = __builtin_bswap32(nbits);
      if (gbits != nbits) {
        float gf, nf;
        std::memcpy(&gf, &gbits, 4);
        std::memcpy(&nf, &nbits, 4);
        const float diff = std::fabs(gf - nf);
        const int32_t ulp = std::abs(int32_t(gbits) - int32_t(nbits));
        if (diff > 1e-6f && ulp > 2) {
          std::fprintf(stderr,
                       "FAIL MixConnection outch=%d inch=%d mode=%d len=%u idx=%u: gen=%08X (%.9g) nat=%08X (%.9g) ulp=%d\n",
                       sp.outch, sp.inch, sp.mode, sp.len, j, gbits, gf, nbits, nf, ulp);
          return false;
        }
        if (ulp > max_ulp) max_ulp = ulp;
        if (diff > max_abs) max_abs = diff;
      }
    }
  }

  // Benchmark: 2x2 diagonal & 6x2 full at 512 samples.
  auto bench_mix = [&](int outch, int inch, bool diag, const char* label) {
    W16(g_base, self + 36u, uint16_t(outch));
    W16(g_base, self + 38u, uint16_t(inch));
    W16(g_base, self + 144u, 0u);
    Wf(g_base, self + 148u, 0.8f);
    for (int r = 0; r < outch; ++r) {
      const uint32_t tr = rows_base + uint32_t(r) * 64u;
      const uint32_t lr = rows_base + 0x400u + uint32_t(r) * 64u;
      W32(g_base, self + 40u + uint32_t(r) * 4u, tr);
      W32(g_base, self + 72u + uint32_t(r) * 4u, lr);
      for (int c = 0; c < inch; ++c) {
        const float v = (diag && r != c) ? 0.0f : 0.5f;
        W16(g_base, tr + uint32_t(c) * 2u, FloatToF16D3D(v));
        W16(g_base, lr + uint32_t(c) * 2u, FloatToF16D3D(v));
      }
    }
    constexpr int kBenchIters = 5000;
    auto run = [&](bool native) {
      auto t0 = std::chrono::steady_clock::now();
      for (int it = 0; it < kBenchIters; ++it) {
        PPCContext ctx{};
        ctx.r1.u64 = kStack;
        ctx.r3.u64 = self;
        ctx.r4.u64 = out_addr_base;
        ctx.r5.u64 = in_addr_base;
        ctx.r6.u64 = uint32_t(outch);
        ctx.r7.u64 = uint32_t(inch);
        ctx.r8.u64 = 512u;
        if (native) fh1::fmod::MixConnection(ctx, g_base);
        else __imp__sub_82FAE0B8(ctx, g_base);
      }
      auto t1 = std::chrono::steady_clock::now();
      return std::chrono::duration<double, std::nano>(t1 - t0).count() / kBenchIters;
    };
    const double ng = run(false), nn = run(true);
    std::printf("       bench %s (512): host gen=%.0f ns, nat=%.0f ns (%.2fx)\n",
                label, ng, nn, ng / std::max(1.0, nn));
  };

  std::printf("[PASS] MixConnection (sub_82FAE0B8): %d cases (max_ulp=%d, max_abs=%.2e)\n",
              total_cases, max_ulp, max_abs);
  bench_mix(2, 2, true, "2x2 diag");
  bench_mix(2, 2, false, "2x2 full");
  bench_mix(6, 2, false, "6x2 full");
  return true;
}

// ============================================================================
// TEST 3: FMOD MPEG Layer-3 Polyphase Synthesis Window (sub_8302A1B8)
// ============================================================================
bool TestMpegSynthWindow(std::mt19937_64& rng) {
  // Exact 128-byte permute tables from default.xex at 0x832C6A80..0x832C6AFF.
  static const uint8_t kPermTables[128] = {
      0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x00, 0x01, 0x02, 0x03,
      0x10, 0x11, 0x12, 0x13, 0x0C, 0x0D, 0x0E, 0x0F, 0x08, 0x09, 0x0A, 0x0B, 0x04, 0x05, 0x06, 0x07,
      0x14, 0x15, 0x16, 0x17, 0x10, 0x11, 0x12, 0x13, 0x0C, 0x0D, 0x0E, 0x0F, 0x08, 0x09, 0x0A, 0x0B,
      0x18, 0x19, 0x1A, 0x1B, 0x14, 0x15, 0x16, 0x17, 0x10, 0x11, 0x12, 0x13, 0x0C, 0x0D, 0x0E, 0x0F,
      0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
      0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13,
      0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
      0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B,
  };
  std::memcpy(g_base + 0x832C6A80u, kPermTables, sizeof(kPermTables));

  const uint32_t decwin_base = kArena + 0x10000u;
  const uint32_t b0_addr = kArena + 0x20000u;
  const uint32_t out_addr_base = kArena + 0x30000u;
  W32(g_base, 0x834DFAC8u, decwin_base);

  std::uniform_real_distribution<float> fdist(-0.35f, 0.35f);
  std::uniform_real_distribution<float> clip_dist(-1.5f, 1.5f);

  int total_cases = 0;
  int max_f32_neon_lsb_diff = 0;
  int f32_neon_diff_count = 0;
  int f32_neon_total_samples = 0;

  for (int trial = 0; trial < 20; ++trial) {
    // Fill decwin (512 + 64 floats) and b0 (17 * 16 floats).
    const bool clip_trial = (trial >= 16);
    for (uint32_t i = 0; i < 600u; ++i) Wf(g_base, decwin_base + i * 4u, fdist(rng));
    for (uint32_t i = 0; i < 17u * 16u; ++i)
      Wf(g_base, b0_addr + i * 4u, clip_trial ? clip_dist(rng) : fdist(rng));

    for (uint32_t bo = 0; bo <= 15u; ++bo) {
      for (int stride : {1, 2, 3}) {
        ++total_cases;
        const uint32_t out_addr = out_addr_base + ((stride == 1) ? 0u : uint32_t((total_cases & 3) * 2));
        const uint32_t out_span = 256u;

        std::memset(g_base + out_addr_base, 0x5A, out_span);
        PPCContext ctx_gen{};
        ctx_gen.r1.u64 = kStack;
        ctx_gen.r3.u64 = b0_addr;
        ctx_gen.r4.u64 = bo;
        ctx_gen.r5.u64 = uint32_t(stride);
        ctx_gen.r6.u64 = out_addr;
        __imp__sub_8302A1B8(ctx_gen, g_base);
        std::vector<uint8_t> gen_out(g_base + out_addr_base, g_base + out_addr_base + out_span);

        std::memset(g_base + out_addr_base, 0x5A, out_span);
        PPCContext ctx_nat{};
        ctx_nat.r1.u64 = kStack;
        ctx_nat.r3.u64 = b0_addr;
        ctx_nat.r4.u64 = bo;
        ctx_nat.r5.u64 = uint32_t(stride);
        ctx_nat.r6.u64 = out_addr;
        fh1::fmod::MpegSynthWindow(ctx_nat, g_base);

        if (std::memcmp(gen_out.data(), g_base + out_addr_base, out_span) != 0) {
          for (uint32_t j = 0; j < 32u; ++j) {
            const uint32_t off = (out_addr - out_addr_base) + j * uint32_t(stride) * 2u;
            const int16_t gs = int16_t(R16(gen_out.data(), off));
            const int16_t ns = int16_t(R16(g_base + out_addr_base, off));
            if (gs != ns) {
              std::fprintf(stderr, "FAIL MpegSynthWindow trial=%d bo=%u stride=%d sample=%u: gen=%d nat=%d\n",
                           trial, bo, stride, j, int(gs), int(ns));
              return false;
            }
          }
          std::fprintf(stderr, "FAIL MpegSynthWindow sentinel bytes trial=%d bo=%u stride=%d\n", trial, bo, stride);
          return false;
        }

        // Also simulate the Switch AArch64 float32-FMA NEON reduction to measure max int16 LSB drift.
        if (stride == 1) {
          const uint32_t w0_addr = decwin_base + ((16u - bo) << 2);
          const uint32_t w2_start = w0_addr + 2048u + ((bo - 16u) << 3);
          const bool rem0 = ((w2_start & 0xFu) == 0u);
          for (uint32_t i = 0; i < 16u; ++i) {
            float acc[4] = {0, 0, 0, 0};
            for (uint32_t c = 0; c < 4u; ++c) {
              for (int lane = 0; lane < 4; ++lane) {
                float w = Rf(g_base, w0_addr + i * 128u + c * 16u + uint32_t(lane) * 4u);
                float b = Rf(g_base, b0_addr + i * 64u + c * 16u + uint32_t(lane) * 4u);
                acc[lane] = (c == 0) ? (w * b) : std::fma(w, b, acc[lane]);
              }
            }
            float s = (acc[0] - acc[1]) + (acc[2] - acc[3]);
            int16_t q = fh1::fmod::QuantS16(s);
            int16_t gs = int16_t(R16(gen_out.data(), i * 2u));
            int d = std::abs(int(q) - int(gs));
            if (d > max_f32_neon_lsb_diff) max_f32_neon_lsb_diff = d;
            if (d > 0) ++f32_neon_diff_count;
            ++f32_neon_total_samples;
          }
          for (uint32_t m = 0; m < 15u; ++m) {
            float acc[4] = {0, 0, 0, 0};
            const uint32_t wp = w2_start - m * 128u;
            const uint32_t bp = b0_addr + (15u - m) * 64u;
            for (uint32_t c = 0; c < 4u; ++c) {
              float wv[4] = {
                  Rf(g_base, wp - 16u - c * 16u + 0u),
                  Rf(g_base, wp - 16u - c * 16u + 4u),
                  Rf(g_base, wp - 16u - c * 16u + 8u),
                  Rf(g_base, wp - 16u - c * 16u + 12u),
              };
              float wp_ord[4] = {
                  rem0 ? wv[1] : wv[3],
                  wv[2],
                  rem0 ? wv[3] : wv[1],
                  wv[0],
              };
              for (int lane = 0; lane < 4; ++lane) {
                float b = Rf(g_base, bp + c * 16u + uint32_t(lane) * 4u);
                acc[lane] = (c == 0) ? (wp_ord[lane] * b) : std::fma(wp_ord[lane], b, acc[lane]);
              }
            }
            float s = -((acc[0] + acc[1]) + (acc[2] + acc[3]));
            int16_t q = fh1::fmod::QuantS16(s);
            int16_t gs = int16_t(R16(gen_out.data(), (17u + m) * 2u));
            int d = std::abs(int(q) - int(gs));
            if (d > max_f32_neon_lsb_diff) max_f32_neon_lsb_diff = d;
            if (d > 0) ++f32_neon_diff_count;
            ++f32_neon_total_samples;
          }
        }
      }
    }
  }

  // Benchmark: 10000 calls at bo=7, stride=2.
  constexpr int kBenchIters = 10000;
  auto bench = [&](bool native) {
    auto t0 = std::chrono::steady_clock::now();
    for (int it = 0; it < kBenchIters; ++it) {
      PPCContext ctx{};
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = b0_addr;
      ctx.r4.u64 = uint32_t(it & 15);
      ctx.r5.u64 = 2u;
      ctx.r6.u64 = out_addr_base;
      if (native) fh1::fmod::MpegSynthWindow(ctx, g_base);
      else __imp__sub_8302A1B8(ctx, g_base);
    }
    auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::nano>(t1 - t0).count() / kBenchIters;
  };
  const double ns_gen = bench(false);
  const double ns_nat = bench(true);
  std::printf("[PASS] MpegSynthWindow (sub_8302A1B8): %d cases 100%% bit-exact (host) | sim-NEON max_lsb=%d (%d/%d samples +/-1) | host gen=%.0f ns, nat=%.0f ns (%.2fx)\n",
              total_cases, max_f32_neon_lsb_diff, f32_neon_diff_count, f32_neon_total_samples,
              ns_gen, ns_nat, ns_gen / std::max(1.0, ns_nat));
  if (max_f32_neon_lsb_diff > 1) {
    std::fprintf(stderr, "FAIL MpegSynthWindow sim-NEON max LSB diff %d > 1!\n", max_f32_neon_lsb_diff);
    return false;
  }
  return true;
}

// ============================================================================
// TEST 2b: FMOD::DSPConnectionI::mixRamp (sub_82FAB740)
// ============================================================================
bool TestRampMix(std::mt19937_64& rng) {
  const uint32_t self = kArena + 0x2000u;
  const uint32_t out_addr = kArena + 0x10000u;
  const uint32_t in_addr = kArena + 0x20000u;
  const uint32_t tgt_base = kArena + 0x2F000u;
  const uint32_t lvl_base = kArena + 0x30000u;
  const uint32_t dlt_base = kArena + 0x31000u;

  std::uniform_real_distribution<float> fdist(-2.0f, 2.0f);
  const float special_floats[] = {
      0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 1e-6f, -1e-6f,
      1e-38f, 1e-42f, -1e-42f,  // subnormals
      65504.0f, -65504.0f, 65536.0f, -100000.0f,  // f16 max / saturation
      std::numeric_limits<float>::infinity(),
      -std::numeric_limits<float>::infinity(),
      std::numeric_limits<float>::quiet_NaN(),
      -std::numeric_limits<float>::quiet_NaN(),
  };

  auto rand_f16_bits = [&](bool allow_special) -> uint16_t {
    if (allow_special && (rng() % 8 == 0)) {
      const uint16_t specials[] = {
          0x0000u, 0x8000u, 0x0001u, 0x8001u, 0x03FFu,  // zero / subnormal
          0x0400u, 0x3C00u, 0xBC00u, 0x7BFFu, 0xFBFFu,  // min normal / +-1 / +-65504
          0x7C00u, 0xFC00u, 0x7E00u, 0xFFFFu,           // +-inf / NaN
      };
      return specials[rng() % (sizeof(specials) / sizeof(specials[0]))];
    }
    return FloatToF16D3D(fdist(rng));
  };

  auto rand_f32 = [&](bool allow_special) -> float {
    if (allow_special && (rng() % 12 == 0)) {
      return special_floats[rng() % (sizeof(special_floats) / sizeof(special_floats[0]))];
    }
    return fdist(rng);
  };

  // Also test PackF16D3D standalone across special values and 100k random floats
  // against the scalar REX_VPKD3D_FLOAT16_4 formula.
  for (int i = 0; i < 100000; ++i) {
    uint32_t bits = (i < int(sizeof(special_floats) / sizeof(special_floats[0])))
                        ? [&]() { uint32_t u; std::memcpy(&u, &special_floats[i], 4); return u; }()
                        : uint32_t(rng());
    float f;
    std::memcpy(&f, &bits, 4);
    const uint16_t got = fh1::fmod::PackF16D3D(f);
    // Exact scalar REX_VPKD3D_FLOAT16_4 reference:
    uint32_t absu = bits & 0x7FFFFFFFu;
    float absf;
    std::memcpy(&absf, &absu, 4);
    uint8_t exp = (absf != absf || absf > 65504.0f) ? 0xFF : uint8_t((bits & 0x7F800000u) >> 23);
    uint16_t mant = exp != 0xFF ? uint16_t((bits & 0x007FE000u) >> 13) : 0;
    uint16_t ref = exp != 0xFF
                       ? (exp > 0x70 ? uint16_t(((exp - 0x70) << 10) + mant)
                                     : (0x71 - exp > 31 ? uint16_t(0)
                                                        : uint16_t((0x400 + mant) >> (0x71 - exp))))
                       : uint16_t(0x7FFF);
    ref |= uint16_t((bits & 0x80000000u) >> 16);
    if (got != ref) {
      std::fprintf(stderr, "FAIL PackF16D3D bits=0x%08X got=0x%04X ref=0x%04X\n", bits, got, ref);
      return false;
    }
  }

  constexpr int kVectors = 12000;
  int p4_hits = 0;
  int zero_len_hits = 0;
  for (int v = 0; v < kVectors; ++v) {
    const int32_t outch = int32_t((rng() % 8) + 1);
    const int32_t inch = int32_t((rng() % 16) + 1);
    const int32_t max_out = std::max(outch, int32_t((rng() % 8) + 1));
    const int32_t max_in = std::max(inch, int32_t((rng() % 16) + 1));

    // Cover len == 0, ramp_n < len, ramp_n == len, ramp_n > len, ramp_s16 == 0.
    uint32_t len = 0;
    uint16_t ramp_rem = 0;
    const uint32_t mode = uint32_t(v % 6);
    if (mode == 0) {
      len = uint32_t((rng() % 32) + 1);
      ramp_rem = uint16_t(len);  // triggers Phase 4!
    } else if (mode == 1) {
      len = uint32_t((rng() % 32) + 1);
      ramp_rem = uint16_t(len + (rng() % 32) + 1);  // ramp_n < ramp_rem
    } else if (mode == 2) {
      len = uint32_t((rng() % 32) + 1);
      ramp_rem = uint16_t((rng() % len) + 1);  // ramp_n > ramp_rem
    } else if (mode == 3) {
      len = 0;
      ramp_rem = uint16_t(rng() % 8);
      ++zero_len_hits;
    } else if (mode == 4) {
      len = uint32_t((rng() % 16) + 1);
      ramp_rem = 0;
    } else {
      len = uint32_t((rng() % 64) + 1);
      ramp_rem = uint16_t((rng() % 64) + 1);
    }
    if (uint16_t(ramp_rem - uint16_t(len)) == 0) ++p4_hits;

    const bool allow_special = (v % 3 == 0);
    const float vol = rand_f32(allow_special);

    std::vector<uint8_t> init_self(256, 0);
    std::vector<uint8_t> init_out(std::max<uint32_t>(4, len * uint32_t(outch) * 4u));
    std::vector<uint8_t> init_in(std::max<uint32_t>(4, len * uint32_t(inch) * 4u));
    std::vector<uint8_t> init_tgt(8 * 32, 0);
    std::vector<uint8_t> init_lvl(8 * 32, 0);
    std::vector<uint8_t> init_dlt(8 * 32, 0);

    W16(init_self.data(), 36u, uint16_t(max_out));
    W16(init_self.data(), 38u, uint16_t(max_in));
    W16(init_self.data(), 144u, ramp_rem);
    Wf(init_self.data(), 148u, vol);
    for (int32_t o = 0; o < max_out; ++o) {
      W32(init_self.data(), 40u + uint32_t(o) * 4u, tgt_base + uint32_t(o) * 32u);
      W32(init_self.data(), 72u + uint32_t(o) * 4u, lvl_base + uint32_t(o) * 32u);
      W32(init_self.data(), 104u + uint32_t(o) * 4u, dlt_base + uint32_t(o) * 32u);
      for (int32_t i = 0; i < max_in; ++i) {
        W16(init_tgt.data(), uint32_t(o) * 32u + uint32_t(i) * 2u, rand_f16_bits(allow_special));
        W16(init_lvl.data(), uint32_t(o) * 32u + uint32_t(i) * 2u, rand_f16_bits(allow_special));
        W16(init_dlt.data(), uint32_t(o) * 32u + uint32_t(i) * 2u, rand_f16_bits(allow_special));
      }
    }
    for (uint32_t k = 0; k < len * uint32_t(outch); ++k) {
      Wf(init_out.data(), k * 4u, rand_f32(allow_special));
    }
    for (uint32_t k = 0; k < len * uint32_t(inch); ++k) {
      Wf(init_in.data(), k * 4u, rand_f32(allow_special));
    }

    auto load_state = [&]() {
      std::memcpy(g_base + self, init_self.data(), init_self.size());
      std::memcpy(g_base + out_addr, init_out.data(), init_out.size());
      std::memcpy(g_base + in_addr, init_in.data(), init_in.size());
      std::memcpy(g_base + tgt_base, init_tgt.data(), init_tgt.size());
      std::memcpy(g_base + lvl_base, init_lvl.data(), init_lvl.size());
      std::memcpy(g_base + dlt_base, init_dlt.data(), init_dlt.size());
    };

    // Run generated __imp__sub_82FAB740
    load_state();
    PPCContext gctx{};
    gctx.r1.u64 = kStack;
    gctx.r3.u64 = self;
    gctx.r4.u64 = out_addr;
    gctx.r5.u64 = in_addr;
    gctx.r6.u64 = uint32_t(outch);
    gctx.r7.u64 = uint32_t(inch);
    gctx.r8.u64 = len;
    __imp__sub_82FAB740(gctx, g_base);
    std::vector<uint8_t> gen_self(g_base + self, g_base + self + init_self.size());
    std::vector<uint8_t> gen_out(g_base + out_addr, g_base + out_addr + init_out.size());
    std::vector<uint8_t> gen_lvl(g_base + lvl_base, g_base + lvl_base + init_lvl.size());
    std::vector<uint8_t> gen_dlt(g_base + dlt_base, g_base + dlt_base + init_dlt.size());

    // Run native fh1::fmod::RampMix
    load_state();
    PPCContext nctx{};
    nctx.r1.u64 = kStack;
    nctx.r3.u64 = self;
    nctx.r4.u64 = out_addr;
    nctx.r5.u64 = in_addr;
    nctx.r6.u64 = uint32_t(outch);
    nctx.r7.u64 = uint32_t(inch);
    nctx.r8.u64 = len;
    fh1::fmod::RampMix(nctx, g_base);

    const bool same =
        nctx.r3.u64 == gctx.r3.u64 &&
        std::memcmp(g_base + self, gen_self.data(), init_self.size()) == 0 &&
        std::memcmp(g_base + out_addr, gen_out.data(), init_out.size()) == 0 &&
        std::memcmp(g_base + lvl_base, gen_lvl.data(), init_lvl.size()) == 0 &&
        std::memcmp(g_base + dlt_base, gen_dlt.data(), init_dlt.size()) == 0;
    if (!same) {
      std::fprintf(stderr,
                   "FAIL RampMix v=%d outch=%d inch=%d max_out=%d max_in=%d len=%u old_rem=%u "
                   "r3=%llu/%llu self=%d out=%d lvl=%d dlt=%d\n",
                   v, outch, inch, max_out, max_in, len, ramp_rem,
                   (unsigned long long)nctx.r3.u64, (unsigned long long)gctx.r3.u64,
                   std::memcmp(g_base + self, gen_self.data(), init_self.size()) == 0,
                   std::memcmp(g_base + out_addr, gen_out.data(), init_out.size()) == 0,
                   std::memcmp(g_base + lvl_base, gen_lvl.data(), init_lvl.size()) == 0,
                   std::memcmp(g_base + dlt_base, gen_dlt.data(), init_dlt.size()) == 0);
      return false;
    }
  }

  // Test overlap fallback returns false from RampMixDirect (so caller falls back cleanly).
  {
    const bool ok_overlap = fh1::fmod::RampMixDirect(g_base, self, out_addr, out_addr, 2, 2, 16);
    if (ok_overlap) {
      std::fprintf(stderr, "FAIL RampMixDirect did not reject overlapping out/in!\n");
      return false;
    }
  }

  // Benchmark: outch=2, inch=6, len=256.
  constexpr int kBenchIters = 2000;
  auto bench = [&](bool native) {
    W16(g_base, self + 36u, 2u);
    W16(g_base, self + 38u, 6u);
    Wf(g_base, self + 148u, 0.75f);
    for (int o = 0; o < 2; ++o) {
      W32(g_base, self + 40u + uint32_t(o) * 4u, tgt_base + uint32_t(o) * 32u);
      W32(g_base, self + 72u + uint32_t(o) * 4u, lvl_base + uint32_t(o) * 32u);
      W32(g_base, self + 104u + uint32_t(o) * 4u, dlt_base + uint32_t(o) * 32u);
      for (int i = 0; i < 6; ++i) {
        W16(g_base, tgt_base + uint32_t(o) * 32u + uint32_t(i) * 2u, FloatToF16D3D(0.5f));
        W16(g_base, lvl_base + uint32_t(o) * 32u + uint32_t(i) * 2u, FloatToF16D3D(0.25f));
        W16(g_base, dlt_base + uint32_t(o) * 32u + uint32_t(i) * 2u, FloatToF16D3D(0.001f));
      }
    }
    auto t0 = std::chrono::steady_clock::now();
    for (int it = 0; it < kBenchIters; ++it) {
      W16(g_base, self + 144u, 256u);
      PPCContext ctx{};
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = self;
      ctx.r4.u64 = out_addr;
      ctx.r5.u64 = in_addr;
      ctx.r6.u64 = 2u;
      ctx.r7.u64 = 6u;
      ctx.r8.u64 = 256u;
      if (native) fh1::fmod::RampMix(ctx, g_base);
      else __imp__sub_82FAB740(ctx, g_base);
    }
    auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::nano>(t1 - t0).count() / kBenchIters;
  };
  const double ns_gen = bench(false);
  const double ns_nat = bench(true);
  std::printf("[PASS] RampMix (sub_82FAB740): %d vectors (p4=%d, zero_len=%d) + 100000 PackF16D3D 100%% bit-exact | gen=%.0f ns, nat=%.0f ns (%.2fx)\n",
              kVectors, p4_hits, zero_len_hits, ns_gen, ns_nat, ns_gen / std::max(1.0, ns_nat));
  return true;
}

}  // namespace

int main() {
  void* mem = mmap(nullptr, 0x100000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (mem == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  g_base = static_cast<uint8_t*>(mem);
  auto commit = [](uint32_t addr, size_t size) {
    if (mprotect(g_base + addr, size, PROT_READ | PROT_WRITE) != 0) {
      std::perror("mprotect");
      std::abort();
    }
  };
  commit(kArena, kArenaSize);
  commit(kStack - 0x10000u, 0x20000u);
  commit(0x82000000u, 0x1620000u);

  // Exact default.xex .rdata vector constants checked/returned by host RexRoCheckV128:
  auto write_v128 = [](uint32_t addr, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3) {
    W32(g_base, addr + 0u, w0);
    W32(g_base, addr + 4u, w1);
    W32(g_base, addr + 8u, w2);
    W32(g_base, addr + 12u, w3);
  };
  write_v128(0x82001120u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
  write_v128(0x82232ED0u, 0xBF800000u, 0xBF800000u, 0xBF800000u, 0xBF800000u);
  write_v128(0x8227EEB0u, 0x3F000000u, 0x3F000000u, 0x3F000000u, 0x3F000000u);
  write_v128(0x8227EFE0u, 0x3F800000u, 0xBF800000u, 0x3F800000u, 0xBF800000u);

  std::mt19937_64 rng(0xF00DF00D49ull);
  bool ok = true;
  ok &= TestResampler(rng);
  ok &= TestMixConnection(rng);
  ok &= TestRampMix(rng);
  ok &= TestMpegSynthWindow(rng);
  return ok ? 0 : 1;
}
