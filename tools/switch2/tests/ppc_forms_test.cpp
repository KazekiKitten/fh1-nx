// The SDK's exact forms of PPC instructions (rex/ppc) against the ones the code generator writes, and where the ones that
// compute host addresses themselves read on the Switch 2 (one copy of physical memory). Built for the Switch 2's CPU and run in Unicorn by run_ppc_forms_test.py. Returns the number of
// differences; g_first holds the first one's test, inputs and results.
#include <rex/ppc/byte_loops.h>
#include <rex/ppc/float_be.h>
#include <rex/ppc/fma_single.h>
#include <rex/ppc/memcalls.h>
#include <rex/ppc/vec_batch1.h>
#include <rex/ppc/vec_lane.h>
#include <rex/ppc/vec_unaligned_loads.h>

extern "C" uint64_t g_first[8], g_checks;
uint64_t g_first[8], g_checks;

namespace {
uint64_t g_state = 0x9E3779B97F4A7C15ull, g_bad;

uint64_t Random() {
  g_state ^= g_state << 13;
  g_state ^= g_state >> 7;
  g_state ^= g_state << 17;
  return g_state;
}

void Check(uint64_t test, uint64_t got, uint64_t want, uint64_t a, uint64_t b = 0, uint64_t c = 0) {
  ++g_checks;
  if (got == want) return;
  if (!g_bad++) {
    const uint64_t v[6] = {test, got, want, a, b, c};
    for (int i = 0; i < 6; ++i) g_first[i] = v[i];
  }
}

uint64_t D(double v) { return v != v ? 0x7FF8ull << 48 : __builtin_bit_cast(uint64_t, v); }  // one NaN: payloads apart
float Single(uint32_t i) {
  static const uint32_t kSpecial[] = {0,          0x80000000, 1,          0x807FFFFF, 0x00800000, 0x3F800000, 0xBF800001,
                                      0x7F7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000, 0x34000000, 0x4B000001, 0x3F7FFFFF};
  const uint32_t n = sizeof(kSpecial) / 4;
  const uint32_t r = uint32_t(Random());
  // Half of the random ones near 1, so that sums and products meet.
  return __builtin_bit_cast(float, i < n ? kSpecial[i] : (r & 1) ? r : (r & 0x83FFFFFFu) | 0x3C000000u);
}
// The reference: the exact result rounded once, from the double fused multiply-add rounded to odd (Boldo, Melquiond).
double OnceRounded(double a, double b, double c) {
  const double r = __builtin_fma(a, b, c);
  const double p = a * b, s = p + c, t = s - p, e = (p - (s - t)) + (c - t);  // a * b is exact for singles
  if (e == 0 || e != e || r == 0) return double(float(r));
  uint64_t bits = __builtin_bit_cast(uint64_t, s);
  if (!(bits & 1)) bits += ((e > 0) == (s > 0)) ? 1 : -1ull;
  return double(float(__builtin_bit_cast(double, bits)));
}
// CopyConst against a byte copy, at every distance the callers let through (dst at or before src, or apart).
template <uint32_t N>
void CheckCopy() {
  static uint8_t got[800], want[800];
  for (int32_t distance = -300; distance <= 0; ++distance) {
    for (int i = 0; i < 800; ++i) got[i] = want[i] = uint8_t(Random() >> 24);
    rex::ppc::CopyConst<N>(got + 320 + distance, got + 320);
    for (uint32_t i = 0; i < N; ++i) want[320 + distance + i] = want[320 + i];
    uint64_t bad = 0;
    for (int i = 0; i < 800; ++i) bad += got[i] != want[i];
    Check(17, bad, 0, N, uint64_t(int64_t(distance)));
  }
}
// 0xC0000000 and 0xE0000000 (which starts one page late) are views of 0xA0000000's memory.
void CheckAddresses() {
  static const uint32_t kEa[] = {0x10000,    0x82000000, 0x9FFFFFFF, 0xA0000000, 0xBFFFFFFF,
                                 0xC0000000, 0xC0001234, 0xDFFFFFFF, 0xE0000000, 0xE0001000, 0xFFCFFFFF};
  const auto* base = reinterpret_cast<const uint8_t*>(0x1000000000ull);
  for (const uint32_t ea : kEa) {
    const uint64_t want = ea >= 0xE0000000 ? uint64_t(ea) - 0x40000000 + 0x1000 : ea >= 0xC0000000 ? ea - 0x20000000 : ea;
    Check(18, uint64_t(rex::ppc::VecHost(base, ea) - base), want, ea);
    Check(19, uint64_t(rex::ppc::ByteHost(base, ea) - base), want, ea);
  }
}
// The loads and loops themselves, through the 0xC0000000 view.
void CheckTextLoops() {
  alignas(4096) static uint8_t page[8192];
  const uint32_t ea = 0xC0000000;
  const uint8_t* base = page - 0xA0000000ull;
  for (uint32_t n = 0; n < 2000; ++n) {
    const uint32_t a = uint32_t(Random() % 3000), b = 4096 + uint32_t(Random() % 3000), same = uint32_t(Random() % 60);
    for (uint32_t i = 0; i < 80; ++i) page[a + i] = page[b + i] = uint8_t(1 + Random() % 255);
    page[b + same] = uint8_t(page[a + same] ^ 1);
    Check(20, rex::ppc::SkipEqualText(base, ea + a, ea + b), same, a, b);
    Check(21, rex::ppc::SkipEqualBytes(base, ea + a, ea + b, 80), same, a, b);
    page[a + same] = 0;
    Check(22, rex::ppc::SkipText(base, ea + a), same, a);
    uint8_t got[16];
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(got), rex::ppc::LoadBlockUnaligned(base, ea + a));
    for (uint32_t i = 0; i < 16; ++i) Check(23, got[i], page[a + i], a, i);
    const uint32_t w = a & ~3u;
    uint32_t lanes[4];
    simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(lanes), rex::ppc::LoadWordSplat(base, ea + w));
    for (const uint32_t lane : lanes)
      Check(24, lane, uint32_t(page[w]) << 24 | page[w + 1] << 16 | page[w + 2] << 8 | page[w + 3], w);
  }
}
}  // namespace

extern "C" uint64_t run_tests() {
  for (uint32_t i = 0; i < 60000; ++i) {
    const uint32_t k = i < 2744 ? i : 99999;  // 14^3: every triple of the special values first
    const double a = Single(k == 99999 ? k : k % 14), b = Single(k == 99999 ? k : k / 14 % 14),
                 c = Single(k == 99999 ? k : k / 196);
    Check(1, D(rex::ppc::FmaddsSingleKnown(a, b, c)), D(OnceRounded(a, b, c)), D(a), D(b), D(c));
    Check(2, D(rex::ppc::FmaddsSingle(a, b, c)), D(OnceRounded(a, b, c)), D(a), D(b), D(c));
    const double w = a * 1.0000000001;  // not a single: the double form
    if (!rex::ppc::IsExactSingle(w)) {
      Check(7, D(rex::ppc::FmaddsSingle(w, b, c)), D(double(float(__builtin_fma(w, b, c)))), D(w), D(b), D(c));
    }
    alignas(16) uint32_t x[4], y[4], got[4];
    for (auto& v : x) v = uint32_t(Random());
    for (auto& v : y) v = uint32_t(Random());
    uint8_t bytes[9];
    const uint64_t big = Random();
    for (int j = 0; j < 8; ++j) bytes[1 + j] = uint8_t(big >> (56 - 8 * j));
    Check(8, __builtin_bit_cast(uint64_t, rex::ppc::DoubleFromBigEndian(bytes + 1)), big, big);
    rex::ppc::FloatToBigEndian(bytes + 1, __builtin_bit_cast(float, x[0]));
    Check(9, uint32_t(bytes[1]) << 24 | bytes[2] << 16 | bytes[3] << 8 | bytes[4], x[0], x[0]);
    rex::ppc::DoubleToBigEndian(bytes + 1, __builtin_bit_cast(double, big));
    Check(3, __builtin_bit_cast(uint64_t, rex::ppc::DoubleFromBigEndian(bytes + 1)), big, big);
    Check(4, __builtin_bit_cast(uint32_t, rex::ppc::FloatFromBigEndian(bytes + 1)), uint32_t(big >> 32), big);
    uint16_t h[8];
    __builtin_memcpy(h, x, 16);
    for (uint32_t j = 0; j < 8; ++j) {
      Check(10, rex::ppc::VecLaneU16(h, j), h[j], j);
      if (j < 4) Check(11, rex::ppc::VecLaneU32(x, j), x[j], j);
    }
    const auto vx = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(x));
    const auto vy = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(y));
    const auto store = [&](simde__m128i v) { simde_mm_store_si128(reinterpret_cast<simde__m128i*>(got), v); };
    store(rex::ppc::VecSrw(vx, vy));
    for (int j = 0; j < 4; ++j) Check(12, got[j], x[j] >> (y[j] & 31), x[j], y[j]);
    store(rex::ppc::VecSraw(vx, vy));
    for (int j = 0; j < 4; ++j) Check(13, got[j], uint32_t(int32_t(x[j]) >> (y[j] & 31)), x[j], y[j]);
    store(rex::ppc::VecSllv31(vx, simde_mm_and_si128(vy, simde_mm_set1_epi32(31))));
    for (int j = 0; j < 4; ++j) Check(14, got[j], x[j] << (y[j] & 31), x[j], y[j]);
    const auto fixed = [&]<int n>() {
      store(simde_mm_castps_si128(rex::ppc::VcfsxN<n>(vx)));
      for (int j = 0; j < 4; ++j)
        Check(15, got[j], __builtin_bit_cast(uint32_t, float(int32_t(x[j])) / float(uint32_t(1) << n)), x[j], n);
      store(simde_mm_castps_si128(rex::ppc::VcfuxN<n>(vx)));
      for (int j = 0; j < 4; ++j)
        Check(16, got[j], __builtin_bit_cast(uint32_t, float(x[j]) / float(uint32_t(1) << n)), x[j], n);
    };
    fixed.operator()<1>();
    fixed.operator()<7>();
    fixed.operator()<15>();
    fixed.operator()<31>();
  }
  CheckAddresses();
  CheckTextLoops();
  CheckCopy<5>();
  CheckCopy<31>();
  CheckCopy<64>();
  CheckCopy<65>();
  CheckCopy<84>();
  CheckCopy<96>();
  CheckCopy<129>();
  CheckCopy<249>();
  CheckCopy<256>();
  return g_bad;
}
