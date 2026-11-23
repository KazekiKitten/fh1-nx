// FH1-nx: host test of the speculative variant pacing (src/renderer/fh1_dk_ritmo.h).
#include <cstdio>

#include "renderer/fh1_dk_ritmo.h"

using namespace fh1::nativo;

static int fallos = 0;
#define COMPROBAR(c)                                      \
  do {                                                    \
    if (!(c)) {                                           \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);    \
      ++fallos;                                           \
    }                                                     \
  } while (0)

int main() {
  constexpr uint64_t ms = 1'000'000ull;
  // The first compile may start at once (the last one is time 0, a second after boot).
  COMPROBAR(PuedeCompilar(0, 0, 1000 * ms, 0));
  // Not within 500 ms of the last one, whatever is in flight.
  COMPROBAR(!PuedeCompilar(1, 1, 1100 * ms, 1000 * ms));
  COMPROBAR(!PuedeCompilar(0, 0, 1499 * ms, 1000 * ms));
  COMPROBAR(PuedeCompilar(1, 1, 1500 * ms, 1000 * ms));
  // Never more than kCompilacionesEnVuelo queued and unfinished.
  COMPROBAR(PuedeCompilar(5, 0, 5000 * ms, 0));
  COMPROBAR(!PuedeCompilar(6, 0, 5000 * ms, 0));
  COMPROBAR(PuedeCompilar(105, 100, 5000 * ms, 0));  // counters that have grown: the difference counts
  COMPROBAR(!PuedeCompilar(106, 100, 5000 * ms, 0));
  COMPROBAR(!PuedeCompilar(106, 100 - 1, 5000 * ms, 0));
  // The settings are what the notes say.
  COMPROBAR(kTextosPorCuadro == 2 && kCodigoLlenoPorMil == 800 && kEntreCompilacionesNs == 500 * ms);
  std::printf(fallos ? "ritmo_test: %d failed\n" : "ritmo_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
