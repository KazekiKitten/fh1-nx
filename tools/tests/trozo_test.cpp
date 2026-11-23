// FH1-nx: host test of the image heap's free lists (src/renderer/fh1_dk_trozo.h): first fit, splitting, joining, and which chunk may be
// released. tools/tests/run_trozo_test.sh.
#include <cstdio>

#include "renderer/fh1_dk_trozo.h"

using namespace fh1::deko::trozo;

static int fallos = 0;
#define COMPROBAR(c)                                              \
  do {                                                            \
    if (!(c)) {                                                   \
      std::printf("FALLO %s:%d: %s\n", __FILE__, __LINE__, #c);   \
      ++fallos;                                                   \
    }                                                             \
  } while (0)

int main() {
  const uint32_t kTrozo = 32u << 20;
  Libres l = {{0, kTrozo}};
  COMPROBAR(Vacio(l, kTrozo));

  uint32_t a = 1, b = 1, c = 1;
  COMPROBAR(Tomar(l, 4096, 256, a) && a == 0);
  COMPROBAR(!Vacio(l, kTrozo));
  COMPROBAR(Tomar(l, 8192, 256, b) && b == 4096);
  COMPROBAR(Tomar(l, 100, 4096, c) && c == 12288);  // aligned up: the 4 KiB gap before it stays free

  // Everything given back, in any order, joins into one run again: the chunk can be released.
  Devolver(l, b, 8192);
  COMPROBAR(!Vacio(l, kTrozo));
  Devolver(l, a, 4096);
  COMPROBAR(!Vacio(l, kTrozo));  // c is still in use
  Devolver(l, c, 100);
  COMPROBAR(Vacio(l, kTrozo));

  // A request that does not fit takes nothing; one that fits exactly takes the whole run.
  uint32_t x = 0;
  COMPROBAR(!Tomar(l, kTrozo + 256, 256, x));
  COMPROBAR(Vacio(l, kTrozo));
  COMPROBAR(Tomar(l, kTrozo, 256, x) && x == 0 && l.empty());
  Devolver(l, 0, kTrozo);
  COMPROBAR(Vacio(l, kTrozo));

  // Runs that do not touch stay apart; the middle one joins both when it comes back.
  Libres m;
  Devolver(m, 0, 100);
  Devolver(m, 200, 100);
  COMPROBAR(m.size() == 2);
  Devolver(m, 100, 100);
  COMPROBAR(m.size() == 1 && m[0].first == 0 && m[0].second == 300);

  if (fallos) {
    std::printf("%d failures\n", fallos);
    return 1;
  }
  std::printf("trozo_test: all passed\n");
  return 0;
}
