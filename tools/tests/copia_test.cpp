// FH1-nx: host test of the repeat-copy record (src/renderer/fh1_dk_copia.h): a copy asked again with nothing written in
// between is skipped; any write to either image, a changed region or a swapped image makes it a new copy.
#include <cstdio>

#include "renderer/fh1_dk_copia.h"

using fh1::nativo::UltimaCopia;

static int fallos = 0;
#define COMPROBAR(c)                                              \
  do {                                                            \
    if (!(c)) {                                                   \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);            \
      ++fallos;                                                   \
    }                                                             \
  } while (0)

struct Img {
  uint64_t serie, escritura = 0;
  UltimaCopia ultima;
};

// The renderer's Copiar3D: skipped if it repeats, else the copy writes the destination and the record is saved.
static bool Copiar(Img& o, Img& d, uint64_t& contador, uint32_t x0 = 0, float escala = 1.0f) {
  const UltimaCopia::Copia c{o.serie, o.escritura, x0, 0, 64, 64, 0, 0, escala};
  if (d.ultima.Repite(d.serie, d.escritura, c)) {
    return false;
  }
  d.escritura = ++contador;
  const UltimaCopia::Copia hecha{o.serie, o.escritura, x0, 0, 64, 64, 0, 0, escala};
  d.ultima.Guardar(d.serie, d.escritura, hecha);
  return true;
}

int main() {
  uint64_t n = 0;
  Img a{1}, b{2};
  COMPROBAR(Copiar(a, b, n));    // the first copy is made
  COMPROBAR(!Copiar(a, b, n));   // the same again: skipped
  a.escritura = ++n;             // a draw into the source
  COMPROBAR(Copiar(a, b, n));    // copied again
  COMPROBAR(!Copiar(a, b, n));
  b.escritura = ++n;             // a clear of the destination
  COMPROBAR(Copiar(a, b, n));
  COMPROBAR(!Copiar(a, b, n));
  COMPROBAR(Copiar(a, b, n, 8));          // another region
  COMPROBAR(Copiar(a, b, n, 8, 0.5f));    // another scale
  Img c{3};
  COMPROBAR(Copiar(c, b, n));    // another source
  b.serie = 9;                   // the images were swapped: the record belongs to the old one
  COMPROBAR(Copiar(c, b, n));
  COMPROBAR(!Copiar(c, b, n));
  // SigueComo: the copy still equals its depth source while only stencil is written there (escritura moves, escritura_z not).
  uint64_t escritura_z = c.escritura;
  c.escritura = ++n;
  const auto sigue = [&] { return b.ultima.SigueComo(b.serie, b.escritura, c.serie, escritura_z, 64, 64); };
  COMPROBAR(sigue());
  COMPROBAR(!b.ultima.SigueComo(b.serie, b.escritura, c.serie, escritura_z, 64, 65));  // not all of it was copied
  COMPROBAR(!b.ultima.SigueComo(b.serie, b.escritura, a.serie, escritura_z, 64, 64));  // another depth target
  escritura_z = c.escritura;  // depth written after the copy
  COMPROBAR(!sigue());
  COMPROBAR(Copiar(c, b, n));
  COMPROBAR(sigue());
  b.escritura = ++n;  // the copy itself written
  COMPROBAR(!sigue());
  std::printf(fallos ? "copia_test: %d failed\n" : "copia_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
