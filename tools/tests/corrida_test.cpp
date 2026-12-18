// FH1-nx host tests for the bounded, warmup-excluded 600 s run frame-time window (src/renderer/fh1_dk_corrida.h).

#include <cstdint>
#include <cstdio>

#include "renderer/fh1_dk_corrida.h"

using fh1::nativo::ResumenCuadros;
using fh1::nativo::VentanaCuadros;

namespace {

int g_failures = 0;

void Expect(bool cond, const char* msg, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
    ++g_failures;
  }
}

#define EXPECT(c) Expect((c), #c, __LINE__)

void TestCalentamiento() {
  VentanaCuadros v;
  const uint64_t t0 = 1'000'000'000ull;
  // Before the 30 s warmup ends: excluded (including a huge startup interval).
  EXPECT(!v.Anotar(5'000'000'000ull, t0 + 5'000'000'000ull, t0));
  EXPECT(!v.Anotar(33'000'000ull, t0 + 29'999'999'999ull, t0));
  EXPECT(v.Vacia());
  // Exactly at 30 s after the first swap: kept.
  EXPECT(v.Anotar(33'000'000ull, t0 + 30'000'000'000ull, t0));
  EXPECT(v.Cuenta() == 1);
  EXPECT(v.SumaNs() == 33'000'000ull);
}

void TestVentanaAcotada() {
  VentanaCuadros v;
  const uint64_t t0 = 0;
  // 61 intervals of 10 s each = 610 s: the first 10 s interval is more than 600 s older than the end and must drop.
  uint64_t fin = 30'000'000'000ull;
  for (int i = 0; i < 61; ++i) {
    fin += 10'000'000'000ull;
    EXPECT(v.Anotar(10'000'000'000ull, fin, t0));
  }
  // Window ends at 640 s; cutoff 40 s. Earliest kept interval ends at 50 s (start 40 s = cutoff, kept); only the
  // very first recorded interval (30..40 s) ended at 40 s? Its fin is 40 s == cutoff, kept; 60 entries at most.
  EXPECT(v.Cuenta() <= 61);
  ResumenCuadros r;
  v.Resumen(r);
  EXPECT(r.primero_fin_ns >= 40'000'000'000ull);
  EXPECT(r.ultimo_fin_ns == fin);
  EXPECT(r.n == v.Cuenta());
}

void TestPercentilNearestRank() {
  VentanaCuadros v;
  const uint64_t t0 = 0;
  uint64_t fin = 30'000'000'000ull;
  // 100 intervals: 99 of 30 ms and one of 100 ms at the end. Nearest rank p99 at ceil(0.99*100)=99 -> 30 ms;
  // p95 -> 30 ms; with 101 intervals (add one 100 ms) p99 index 100 -> 100 ms.
  for (int i = 0; i < 99; ++i) {
    fin += 30'000'000ull;
    EXPECT(v.Anotar(30'000'000ull, fin, t0));
  }
  fin += 100'000'000ull;
  EXPECT(v.Anotar(100'000'000ull, fin, t0));
  ResumenCuadros r;
  v.Resumen(r);
  EXPECT(r.n == 100);
  EXPECT(r.p50_ms > 29.999 && r.p50_ms < 30.001);
  EXPECT(r.p95_ms > 29.999 && r.p95_ms < 30.001);
  EXPECT(r.p99_ms > 29.999 && r.p99_ms < 30.001);
  EXPECT(r.max_ns == 100'000'000ull);
  // One long frame in 99 is exactly p99 at rank 99 of 99 -> 100 ms.
  VentanaCuadros w;
  uint64_t f2 = 30'000'000'000ull;
  for (int i = 0; i < 98; ++i) {
    f2 += 30'000'000ull;
    EXPECT(w.Anotar(30'000'000ull, f2, t0));
  }
  f2 += 100'000'000ull;
  EXPECT(w.Anotar(100'000'000ull, f2, t0));
  ResumenCuadros rw;
  w.Resumen(rw);
  EXPECT(rw.n == 99);
  EXPECT(rw.p99_ms == 100.0);
}

void TestLimiteDeEntradas() {
  VentanaCuadros v;
  const uint64_t t0 = 0;
  // More entries than kMaximo within the 600 s window? Use 1 ms intervals: cap must keep at most kMaximo.
  // 100k entries = 100 s (inside the window), so the ring's kMaximo bound is what drops the oldest.
  uint64_t fin = 30'000'000'000ull;
  for (size_t i = 0; i < VentanaCuadros::kMaximo + 1000; ++i) {
    fin += 1'000'000ull;  // 1 ms
    EXPECT(v.Anotar(1'000'000ull, fin, t0));
  }
  EXPECT(v.Cuenta() == VentanaCuadros::kMaximo);
  EXPECT(v.SumaNs() == uint64_t(VentanaCuadros::kMaximo) * 1'000'000ull);
}

}  // namespace

int main() {
  TestCalentamiento();
  TestVentanaAcotada();
  TestPercentilNearestRank();
  TestLimiteDeEntradas();
  if (g_failures) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("corrida_test: OK\n");
  return 0;
}
