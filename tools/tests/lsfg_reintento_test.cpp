// Host test of fh1_dk_lsfg_reintento.h, one call of Espera a frame as lsfg::Planned makes.
#include "renderer/fh1_dk_lsfg_reintento.h"

#include <cstdio>
#include <vector>

using fh1::deko::lsfg::Reintento;

static int fallos = 0;
#define COMPROBAR(x) ((x) ? (void)0 : (void)(++fallos, std::printf("FAILED line %d: %s\n", __LINE__, #x)))

int main() {
  constexpr uint64_t s = 1'000'000'000ull, cuadro = s / 30;
  // Always failing: the tries of ten minutes.
  const auto intentos = [&](bool permanente) {
    Reintento r;
    std::vector<uint64_t> en;
    for (uint64_t t = 100 * s; t < 700 * s; t += cuadro) {
      if (!r.Espera(1, t)) {
        en.push_back((t - 100 * s + s / 2) / s);
        r.Fallo(1, permanente, t);
      }
    }
    return en;
  };
  COMPROBAR(intentos(true).size() == 1);
  COMPROBAR((intentos(false) == std::vector<uint64_t>{0, 5, 15, 35, 75, 135, 195, 255, 315, 375, 435, 495, 555}));

  Reintento r;
  COMPROBAR(!r.Espera(1, 0));  // nothing failed yet
  COMPROBAR(r.Fallo(1, true, s) == 0);
  COMPROBAR(r.Espera(1, 1000 * s));
  COMPROBAR(!r.Espera(2, 2 * s));  // other settings: at once
  COMPROBAR(r.Fallo(2, false, 2 * s) == 5);
  COMPROBAR(r.Fallo(2, false, 8 * s) == 10);
  r.Olvidar();  // it worked, or the player turned it off
  COMPROBAR(!r.Espera(2, 8 * s));
  COMPROBAR(r.Fallo(2, false, 9 * s) == 5);
  std::printf(fallos ? "lsfg_reintento_test: %d FAILED\n" : "lsfg_reintento_test: OK\n", fallos);
  return fallos != 0;
}
