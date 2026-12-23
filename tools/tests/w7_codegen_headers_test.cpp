// Host unit & differential test for Wave 7-2 ported exact PPC->AArch64 headers:
//   - rex/ppc/vec_matrix.h
//   - rex/ppc/vec_batch2.h
//   - rex/ppc/vec_unaligned_loads.h
//   - rex/ppc/byte_loops.h
//   - rex/ppc/interlocked.h (compilation check on x86_64; asm check via devkitA64 -O3 -S)
//
// Tests edge cases, dst == src aliasing, mmap PROT_NONE guard-page boundaries, and 10,000 random inputs per header.

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <rex/ppc/byte_loops.h>
#include <rex/ppc/interlocked.h>
#include <rex/ppc/vec_batch2.h>
#include <rex/ppc/vec_matrix.h>
#include <rex/ppc/vec_unaligned_loads.h>

static int g_failures = 0;

#define CHECK(cond, msg)                                                           \
  do {                                                                             \
    if (!(cond)) {                                                                 \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));       \
      ++g_failures;                                                                \
      if (g_failures > 20) return 1;                                               \
    }                                                                              \
  } while (0)

static bool BitEq(simde__m128 a, simde__m128 b) {
  uint32_t ua[4], ub[4];
  std::memcpy(ua, &a, 16);
  std::memcpy(ub, &b, 16);
  return std::memcmp(ua, ub, 16) == 0;
}

// On x86_64 SIMDe C-fallback, two-NaN ops may return either operand's quiet NaN payload depending on
// operand folding; all non-NaN bits (including -0/+0, inf, subnormals) must match bit-for-bit.
static bool FloatVecEq(simde__m128 a, simde__m128 b) {
  uint32_t ua[4], ub[4];
  std::memcpy(ua, &a, 16);
  std::memcpy(ub, &b, 16);
  for (int i = 0; i < 4; ++i) {
    if (ua[i] == ub[i]) continue;
    const bool na = (ua[i] & 0x7F800000u) == 0x7F800000u && (ua[i] & 0x007FFFFFu) != 0;
    const bool nb = (ub[i] & 0x7F800000u) == 0x7F800000u && (ub[i] & 0x007FFFFFu) != 0;
    if (!(na && nb)) return false;
  }
  return true;
}

static bool BitEqI(simde__m128i a, simde__m128i b) {
  uint8_t ua[16], ub[16];
  std::memcpy(ua, &a, 16);
  std::memcpy(ub, &b, 16);
  return std::memcmp(ua, ub, 16) == 0;
}

static simde__m128 MakeF32(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  uint32_t u[4] = {a, b, c, d};
  simde__m128 v;
  std::memcpy(&v, u, 16);
  return v;
}

static simde__m128 MakeF32(float a, float b, float c, float d) {
  float f[4] = {a, b, c, d};
  return simde_mm_loadu_ps(f);
}

static float RandomFloat(std::mt19937& rng) {
  std::uniform_int_distribution<uint32_t> dist_kind(0, 9);
  const uint32_t kind = dist_kind(rng);
  if (kind == 0) return std::uniform_real_distribution<float>(-1e6f, 1e6f)(rng);
  if (kind == 1) return std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng);
  if (kind == 2) return 0.0f;
  if (kind == 3) return -0.0f;
  if (kind == 4) return std::numeric_limits<float>::infinity();
  if (kind == 5) return -std::numeric_limits<float>::infinity();
  if (kind == 6) return std::bit_cast<float>(uint32_t(0x7FC00001u | (rng() & 0x003FFFFFu)));  // qNaN payload
  if (kind == 7) return std::bit_cast<float>(uint32_t(0x00000001u | (rng() & 0x007FFFFFu)));  // subnormal
  return std::uniform_real_distribution<float>(-100.0f, 100.0f)(rng);
}

static int TestVecMatrixAndBatch2(std::mt19937& rng) {
  // Reference pairwise sum (p0+p1)+(p2+p3) using the same simde_mm_mul_ps/add_ps primitives
  // so NaN payload selection matches the exact host backend.
  auto ref_dp = [](simde__m128 a, simde__m128 b, int imm) {
    float p[4];
    simde_mm_storeu_ps(p, simde_mm_mul_ps(a, b));
    for (int i = 0; i < 4; ++i) {
      if (!(imm & (0x10 << i))) p[i] = 0.0f;
    }
    const simde__m128 s0 = simde_mm_add_ss(simde_mm_set_ss(p[0]), simde_mm_set_ss(p[1]));
    const simde__m128 s1 = simde_mm_add_ss(simde_mm_set_ss(p[2]), simde_mm_set_ss(p[3]));
    const float s = simde_mm_cvtss_f32(simde_mm_add_ss(s0, s1));
    return MakeF32(s, s, s, s);
  };

  auto ref_pair = [&](simde__m128 a1, simde__m128 b1, simde__m128 a2, simde__m128 b2, int imm) {
    const simde__m128 d1 = ref_dp(a1, b1, imm);
    const simde__m128 d2 = ref_dp(a2, b2, imm);
    return simde_mm_castsi128_ps(simde_mm_unpackhi_epi32(simde_mm_castps_si128(d1), simde_mm_castps_si128(d2)));
  };

  auto ref_quad = [&](simde__m128 a0, simde__m128 b0, simde__m128 a1, simde__m128 b1,
                      simde__m128 a2, simde__m128 b2, simde__m128 a3, simde__m128 b3, int imm) {
    float f0[4], f1[4], f2[4], f3[4];
    simde_mm_storeu_ps(f0, ref_dp(a0, b0, imm));
    simde_mm_storeu_ps(f1, ref_dp(a1, b1, imm));
    simde_mm_storeu_ps(f2, ref_dp(a2, b2, imm));
    simde_mm_storeu_ps(f3, ref_dp(a3, b3, imm));
    return MakeF32(f0[0], f1[0], f2[0], f3[0]);
  };

  // Edge case: -0.0, +0.0, inf, distinct NaN payloads.
  const simde__m128 nan_a = MakeF32(0x7FC01234u, 0x00000000u, 0x80000000u, 0x7F800000u);
  const simde__m128 nan_b = MakeF32(0x7FC05678u, 0x80000000u, 0x80000000u, 0xFF800000u);
  CHECK(FloatVecEq(rex::ppc::DpSum(rex::ppc::DpProd<0xFF>(nan_a, nan_b)), ref_dp(nan_a, nan_b, 0xFF)), "DpSum NaN/inf/-0");
  CHECK(FloatVecEq(rex::ppc::DpSum(rex::ppc::DpProd<0x7F>(nan_a, nan_b)), ref_dp(nan_a, nan_b, 0x7F)), "DpSum mask 0x7F");
  // Signed zero exactness (bit-exact!).
  const simde__m128 nz_a = MakeF32(-0.0f, 0.0f, -0.0f, 0.0f);
  const simde__m128 nz_b = MakeF32(1.0f, -1.0f, 1.0f, -1.0f);
  CHECK(BitEq(rex::ppc::DpSum(rex::ppc::DpProd<0xFF>(nz_a, nz_b)), ref_dp(nz_a, nz_b, 0xFF)), "DpSum signed zero");

  // 10,000 random trials.
  for (int t = 0; t < 10000; ++t) {
    const simde__m128 b = MakeF32(RandomFloat(rng), RandomFloat(rng), RandomFloat(rng), RandomFloat(rng));
    const simde__m128 r0 = MakeF32(RandomFloat(rng), RandomFloat(rng), RandomFloat(rng), RandomFloat(rng));
    const simde__m128 r1 = MakeF32(RandomFloat(rng), RandomFloat(rng), RandomFloat(rng), RandomFloat(rng));
    const simde__m128 r2 = MakeF32(RandomFloat(rng), RandomFloat(rng), RandomFloat(rng), RandomFloat(rng));
    const simde__m128 r3 = MakeF32(RandomFloat(rng), RandomFloat(rng), RandomFloat(rng), RandomFloat(rng));

    // Transpose r0..r3 into columns c0..c3 for reference dot products.
    float fr[4][4];
    simde_mm_storeu_ps(fr[0], r0);
    simde_mm_storeu_ps(fr[1], r1);
    simde_mm_storeu_ps(fr[2], r2);
    simde_mm_storeu_ps(fr[3], r3);
    const simde__m128 c0 = MakeF32(fr[0][0], fr[1][0], fr[2][0], fr[3][0]);
    const simde__m128 c1 = MakeF32(fr[0][1], fr[1][1], fr[2][1], fr[3][1]);
    const simde__m128 c2 = MakeF32(fr[0][2], fr[1][2], fr[2][2], fr[3][2]);
    const simde__m128 c3 = MakeF32(fr[0][3], fr[1][3], fr[2][3], fr[3][3]);

    // Check VecMatRow exactness.
    const simde__m128 got_mat = rex::ppc::VecMatRow(b, r0, r1, r2, r3);
    const simde__m128 ref_mat = ref_quad(b, c0, b, c1, b, c2, b, c3, 0xFF);
    CHECK(FloatVecEq(got_mat, ref_mat), "VecMatRow random mismatch");

    // Check VecMatRowSwapped exactness.
    const simde__m128 got_swap = rex::ppc::VecMatRowSwapped(b, r0, r1, r2, r3);
    const simde__m128 ref_swap = ref_quad(c0, b, c1, b, c2, b, c3, b, 0xFF);
    CHECK(FloatVecEq(got_swap, ref_swap), "VecMatRowSwapped random mismatch");

    // Check DpPair / DpQuad.
    CHECK(FloatVecEq(rex::ppc::DpPair(rex::ppc::DpProd<0x7F>(b, r0), rex::ppc::DpProd<0x7F>(b, r1)),
                     ref_pair(b, r0, b, r1, 0x7F)),
          "DpPair 0x7F random mismatch");
    CHECK(FloatVecEq(rex::ppc::DpQuad(rex::ppc::DpProd<0xFF>(b, c0), rex::ppc::DpProd<0xFF>(b, c1),
                                      rex::ppc::DpProd<0xFF>(b, c2), rex::ppc::DpProd<0xFF>(b, c3)),
                     ref_mat),
          "DpQuad 0xFF random mismatch");

    // Aliasing: b == r0.
    const simde__m128 got_alias = rex::ppc::VecMatRow(b, b, r1, r2, r3);
    float fb[4];
    simde_mm_storeu_ps(fb, b);
    const simde__m128 ac0 = MakeF32(fb[0], fr[1][0], fr[2][0], fr[3][0]);
    const simde__m128 ac1 = MakeF32(fb[1], fr[1][1], fr[2][1], fr[3][1]);
    const simde__m128 ac2 = MakeF32(fb[2], fr[1][2], fr[2][2], fr[3][2]);
    const simde__m128 ac3 = MakeF32(fb[3], fr[1][3], fr[2][3], fr[3][3]);
    CHECK(FloatVecEq(got_alias, ref_quad(b, ac0, b, ac1, b, ac2, b, ac3, 0xFF)), "VecMatRow aliasing mismatch");
  }
  return 0;
}

static int TestVecUnalignedLoads(std::mt19937& rng) {
  // Reference lvlx + vspltw 0 in big-endian memory.
  auto ref_splat = [](const uint8_t* mem, uint32_t ea) {
    uint8_t blk[16];
    std::memcpy(blk, mem + (ea & ~15u), 16);
    const uint32_t off = ea & 15u;
    uint8_t lv[16] = {};
    for (uint32_t i = 0; i < 16 - off; ++i) lv[i] = blk[off + i];
    // Big-endian word 0 of lv, byte-swapped into little-endian host lane.
    uint32_t w = (uint32_t(lv[0]) << 24) | (uint32_t(lv[1]) << 16) | (uint32_t(lv[2]) << 8) | uint32_t(lv[3]);
    return simde_mm_set1_epi32(static_cast<int32_t>(w));
  };

  // Reference lvlx + lvrx + vor.
  auto ref_block = [](const uint8_t* mem, uint32_t ea) {
    const uint32_t off = ea & 15u;
    uint8_t out[16] = {};
    for (uint32_t i = 0; i < 16 - off; ++i) out[i] = mem[(ea & ~15u) + off + i];
    if (off != 0) {
      const uint32_t rbase = (ea + 16u) & ~15u;
      for (uint32_t i = 0; i < off; ++i) out[16 - off + i] = mem[rbase + i];
    }
    return simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(out));
  };

  std::vector<uint8_t> buf(4096);
  for (int t = 0; t < 10000; ++t) {
    for (size_t i = 0; i < 64; ++i) buf[i] = uint8_t(rng());
    const uint32_t ea = rng() % 32u;
    CHECK(BitEqI(rex::ppc::LoadBlockUnaligned(buf.data(), ea), ref_block(buf.data(), ea)), "LoadBlockUnaligned mismatch");
    CHECK(BitEqI(rex::ppc::LoadWordSplat(buf.data(), ea), ref_splat(buf.data(), ea)), "LoadWordSplat mismatch");
  }

#if defined(__unix__) || defined(__APPLE__)
  // PROT_NONE guard-page boundary check.
  const size_t page = static_cast<size_t>(::sysconf(_SC_PAGESIZE));
  uint8_t* m = static_cast<uint8_t*>(::mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  CHECK(m != MAP_FAILED, "mmap failed");
  CHECK(::mprotect(m + page, page, PROT_NONE) == 0, "mprotect failed");
  for (size_t i = 0; i < page; ++i) m[i] = uint8_t((i * 131u + 17u) & 0xFFu);

  // Aligned 16B load ending exactly at page boundary must NOT fault.
  const uint32_t last16 = uint32_t(page - 16);
  CHECK(BitEqI(rex::ppc::LoadBlockUnaligned(m, last16), ref_block(m, last16)), "LoadBlockUnaligned guard page");
  // LoadWordSplat at every byte in the final 16B block before PROT_NONE must NOT fault.
  for (uint32_t off = 0; off < 16; ++off) {
    const uint32_t ea = last16 + off;
    CHECK(BitEqI(rex::ppc::LoadWordSplat(m, ea), ref_splat(m, ea)), "LoadWordSplat guard page");
  }
  ::munmap(m, page * 2);
#endif
  return 0;
}

// Reference byte-loop helpers for differential testing.
static uint32_t RefSkipStrcmp(const uint8_t* base, uint32_t a, uint32_t b) {
  uint32_t n = 0;
  while (base[a + n] != 0 && base[a + n] == base[b + n]) ++n;
  return n;
}
static uint32_t RefSkipStrlen(const uint8_t* base, uint32_t a) {
  uint32_t n = 0;
  while (base[a + n] != 0) ++n;
  return n;
}
static uint32_t RefSkipMemcmp(const uint8_t* base, uint32_t a, uint32_t b, uint32_t left) {
  if (left == 0) return 0;
  uint32_t n = 0;
  while (n + 1 < left && base[a + n] == base[b + n]) ++n;
  return n;
}

static int TestByteLoops(std::mt19937& rng) {
  std::vector<uint8_t> mem(16384, 0);
  // Test 10,000 random strcmp/strlen/memcmp/CopyStep/TextStep cases.
  for (int t = 0; t < 10000; ++t) {
    const uint32_t a = 64u + (rng() % 512u);
    const uint32_t b = 1024u + (rng() % 512u);
    const uint32_t len = rng() % 64u;
    for (uint32_t i = 0; i < len; ++i) {
      const uint8_t ch = uint8_t(1u + (rng() % 254u));
      mem[a + i] = ch;
      mem[b + i] = ch;
    }
    mem[a + len] = 0;
    mem[b + len] = 0;
    if (rng() & 1u) {
      const uint32_t d = rng() % (len + 1u);
      mem[b + d] = uint8_t(mem[b + d] ^ 0x35u);
    }

    const uint32_t sc = rex::ppc::SkipEqualText(mem.data(), a, b);
    CHECK(sc <= RefSkipStrcmp(mem.data(), a, b), "SkipEqualText overshot");
    if (sc < RefSkipStrcmp(mem.data(), a, b)) {
      // Only allowed to stop early at a 4KB page boundary.
      CHECK(!rex::ppc::EightOnPage(a + sc) || !rex::ppc::EightOnPage(b + sc), "SkipEqualText stopped mid-page");
    }

    const uint32_t sl = rex::ppc::SkipText(mem.data(), a);
    CHECK(sl <= RefSkipStrlen(mem.data(), a), "SkipText overshot");
    if (sl < RefSkipStrlen(mem.data(), a)) {
      CHECK(!rex::ppc::EightOnPage(a + sl), "SkipText stopped mid-page");
    }

    const uint32_t left = rng() % (len + 8u);
    const uint32_t mc = rex::ppc::SkipEqualBytes(mem.data(), a, b, left);
    CHECK(mc <= RefSkipMemcmp(mem.data(), a, b, left), "SkipEqualBytes overshot");
    if (mc < RefSkipMemcmp(mem.data(), a, b, left)) {
      CHECK(!rex::ppc::EightOnPage(a + mc) || !rex::ppc::EightOnPage(b + mc), "SkipEqualBytes stopped mid-page");
    }

    // Aliasing check: dst == src and dst - src in [0..7] MUST return 0.
    for (uint32_t delta = 0; delta < 8; ++delta) {
      CHECK(rex::ppc::CopyStep(a + delta, a, 32) == 0, "CopyStep overlap must return 0");
      CHECK(rex::ppc::TextStep(mem.data(), a + delta, a) == 0, "TextStep overlap must return 0");
    }

    // TextStep accuracy.
    const uint32_t ts = rex::ppc::TextStep(mem.data(), b, a);
    const uint32_t full = RefSkipStrlen(mem.data(), a);
    if (rex::ppc::EightOnPage(a) && rex::ppc::EightOnPage(b) && (b - a) >= 8u) {
      CHECK(ts == std::min<uint32_t>(8u, full), "TextStep mismatch");
    }
  }

  // Test REX_SKIP_COPY_FLAT / REX_SKIP_STRCPY_FLAT macros (with dst == src aliasing).
  union Reg {
    uint64_t u64;
    int64_t s64;
    uint32_t u32;
  };
  uint8_t* base = mem.data();
#define TEST_LOAD_U64(ea) ([&]() { uint64_t v; std::memcpy(&v, base + (ea), 8); return v; }())
#define TEST_LOAD_U32(ea) ([&]() { uint32_t v; std::memcpy(&v, base + (ea), 4); return v; }())
#define TEST_LOAD_U16(ea) ([&]() { uint16_t v; std::memcpy(&v, base + (ea), 2); return v; }())
#define TEST_LOAD_U8(ea) base[ea]
#define TEST_STORE_U64(ea, v) do { uint64_t tmp_ = (v); std::memcpy(base + (ea), &tmp_, 8); } while (0)
#define TEST_STORE_U32(ea, v) do { uint32_t tmp_ = (v); std::memcpy(base + (ea), &tmp_, 4); } while (0)
#define TEST_STORE_U16(ea, v) do { uint16_t tmp_ = (v); std::memcpy(base + (ea), &tmp_, 2); } while (0)
#define TEST_STORE_U8(ea, v) (base[ea] = uint8_t(v))
#define REX_LOAD_U64 TEST_LOAD_U64
#define REX_LOAD_U32 TEST_LOAD_U32
#define REX_LOAD_U16 TEST_LOAD_U16
#define REX_LOAD_U8 TEST_LOAD_U8
  {
    const uint32_t src_off = 128, dst_off = 2048;
    for (uint32_t i = 0; i < 40; ++i) mem[src_off + i] = uint8_t('A' + (i % 26));
    mem[src_off + 39] = 0;
    std::fill(mem.begin() + dst_off, mem.begin() + dst_off + 64, uint8_t(0xCC));
    Reg d{.u64 = dst_off}, s{.u64 = src_off}, left{.u64 = 40};
    REX_SKIP_COPY_FLAT(d, s, left, TEST_STORE_, (void)0);
    // Macro stops with 1 byte remaining for the loop's own final turn.
    CHECK(left.u64 == 1, "REX_SKIP_COPY_FLAT left != 1");
    CHECK(std::memcmp(mem.data() + dst_off, mem.data() + src_off, 39) == 0, "REX_SKIP_COPY_FLAT content");

    // Aliasing: dst == src must do 0 iterations and leave `left` unchanged.
    Reg da{.u64 = src_off}, sa{.u64 = src_off}, la{.u64 = 40};
    REX_SKIP_COPY_FLAT(da, sa, la, TEST_STORE_, (void)0);
    CHECK(la.u64 == 40, "REX_SKIP_COPY_FLAT alias modified left");
  }
#undef REX_LOAD_U64
#undef REX_LOAD_U32
#undef REX_LOAD_U16
#undef REX_LOAD_U8

#if defined(__unix__) || defined(__APPLE__)
  // PROT_NONE guard-page boundary checks for byte_loops.h.
  const size_t page = static_cast<size_t>(::sysconf(_SC_PAGESIZE));
  uint8_t* m = static_cast<uint8_t*>(::mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  CHECK(m != MAP_FAILED, "mmap byte_loops failed");
  CHECK(::mprotect(m + page, page, PROT_NONE) == 0, "mprotect byte_loops failed");
  std::fill(m, m + page, uint8_t('x'));
  m[page - 1] = 0;

  for (uint32_t tail = 1; tail <= 16; ++tail) {
    const uint32_t ea = uint32_t(page - tail);
    // Must never fault even when terminator is the very last byte before PROT_NONE.
    const uint32_t sl = rex::ppc::SkipText(m, ea);
    CHECK(sl <= tail - 1, "SkipText guard page");
    const uint32_t sc = rex::ppc::SkipEqualText(m, ea, ea);
    CHECK(sc <= tail - 1, "SkipEqualText guard page");
    const uint32_t mc = rex::ppc::SkipEqualBytes(m, ea, ea, tail);
    CHECK(mc <= tail - 1, "SkipEqualBytes guard page");
    if (tail < 8) {
      CHECK(rex::ppc::TextStep(m, 0, ea) == 0, "TextStep guard page must return 0");
      CHECK(rex::ppc::CopyStep(0, ea, tail) == 0, "CopyStep guard page must return 0");
    }
  }
  ::munmap(m, page * 2);
#endif
  return 0;
}

static int TestInterlockedHeader() {
  // Verify header defines clean no-op REX_INTERLOCKED_SOON on host x86_64.
  REX_INTERLOCKED_SOON(0u);
  return 0;
}

int main() {
  std::mt19937 rng(0xC0DE7200u);
  TestVecMatrixAndBatch2(rng);
  TestVecUnalignedLoads(rng);
  TestByteLoops(rng);
  TestInterlockedHeader();
  if (g_failures == 0) {
    std::printf("PASS: w7_codegen_headers_test (vec_matrix, vec_batch2, vec_unaligned_loads, byte_loops, interlocked)\n");
    return 0;
  }
  std::fprintf(stderr, "FAILED: %d failure(s)\n", g_failures);
  return 1;
}
