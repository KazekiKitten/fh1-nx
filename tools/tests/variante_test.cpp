// FH1-nx: host test of the variant hash and its memo (src/renderer/fh1_dk_variante.h): the memo gives what the walk gives,
// for any list of values, shader and inputs' key; a repeated draw hits it; changing a declared constant's value, the key or
// the shader changes the variant; constants the shader does not declare, or at their default, do not.
#include <cstdio>
#include <random>
#include <vector>

#include "renderer/fh1_dk_variante.h"

using fh1::deko::ConstanteEspecializacion;
using fh1::deko::MemoVariantes;
using fh1::deko::VarianteDeValores;

static int fallos = 0;
#define COMPROBAR(c)                                      \
  do {                                                    \
    if (!(c)) {                                           \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);    \
      ++fallos;                                           \
    }                                                     \
  } while (0)

struct Sombreador {};

int main() {
  const std::vector<ConstanteEspecializacion> declaradas = {{908, 0}, {903, 8}, {1003, 2}, {1010, 2}, {932, 0}};
  const Sombreador a, b;
  MemoVariantes<Sombreador> memo;

  // The default variant: every declared constant at its default value, no key.
  const std::vector<ConstanteEspecializacion> por_defecto = {{908, 0}, {903, 8}, {1003, 2}, {1010, 2}, {932, 0}};
  COMPROBAR(VarianteDeValores(declaradas, por_defecto, 0) == 0);
  // A constant the shader does not declare changes nothing; one that differs changes the variant.
  std::vector<ConstanteEspecializacion> otra = por_defecto;
  otra.push_back({999, 5});
  COMPROBAR(VarianteDeValores(declaradas, otra, 0) == 0);
  otra[1].valor = 7;
  const uint64_t v7 = VarianteDeValores(declaradas, otra, 0);
  COMPROBAR(v7 != 0);
  otra[1].valor = 5;
  COMPROBAR(VarianteDeValores(declaradas, otra, 0) != v7);
  COMPROBAR(VarianteDeValores(declaradas, por_defecto, 0x1234) != 0);  // the inputs' key alone is a variant
  COMPROBAR(VarianteDeValores(declaradas, por_defecto, 0x1234) != VarianteDeValores(declaradas, por_defecto, 0x1235));

  // The memo equals the walk, and repeats hit.
  std::mt19937 rng(1);
  for (int i = 0; i < 5000; ++i) {
    std::vector<ConstanteEspecializacion> valores = {{908, 0}};
    for (uint32_t id : {903u, 1003u, 1010u, 932u, 999u}) {
      if (rng() & 1) valores.push_back({id, uint32_t(rng() % 4)});
    }
    const uint64_t clave = (rng() % 3) ? 0 : (uint64_t(rng()) << 8 | 1);
    const Sombreador* s = (rng() & 1) ? &a : &b;
    const uint64_t esperado = VarianteDeValores(declaradas, valores, clave);
    COMPROBAR(memo.Variante(s, declaradas, valores, clave) == esperado);
    const uint64_t antes = memo.aciertos();
    COMPROBAR(memo.Variante(s, declaradas, valores, clave) == esperado);
    COMPROBAR(memo.aciertos() == antes + 1);
  }
  // The same values for two shaders with different declarations are not mixed up.
  const std::vector<ConstanteEspecializacion> pocas = {{908, 0}};
  const std::vector<ConstanteEspecializacion> valores = {{908, 0}, {903, 7}};
  const uint64_t con_903 = memo.Variante(&a, declaradas, valores, 0);
  const uint64_t sin_903 = memo.Variante(&b, pocas, valores, 0);
  COMPROBAR(con_903 != sin_903);
  COMPROBAR(memo.Variante(&a, declaradas, valores, 0) == con_903);
  std::printf(fallos ? "variante_test: %d failed\n" : "variante_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
