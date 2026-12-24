// FH1-nx: the record of the last copy made into an image (RenderDk::CopiaRepetida, fh1_nativo_omitir_resueltas_repetidas).
// A host test is in tools/tests/copia_test.cpp, so this has no deko3d in it.
#pragma once

#include <cstdint>

namespace fh1::nativo {

struct UltimaCopia {
  bool viva = false;
  uint64_t origen = 0, origen_escritura = 0, destino_escritura = 0;
  uint64_t destino_serie = 0;  // the image this record belongs to: an intercambio puts another one in its place
  uint32_t x0 = 0, y0 = 0, ancho = 0, alto = 0, dx = 0, dy = 0;
  float escala = 1.0f;

  // What a copy is: the source's serial number and write stamp, the region and the scale.
  struct Copia {
    uint64_t origen_serie, origen_escritura;
    uint32_t x0, y0, ancho, alto, dx, dy;
    float escala;
  };

  // The same copy into the same image, with neither image written since: the destination already holds those texels.
  bool Repite(uint64_t serie_destino, uint64_t escritura_destino, const Copia& c) const {
    return viva && destino_serie == serie_destino && origen == c.origen_serie && origen_escritura == c.origen_escritura &&
           destino_escritura == escritura_destino && x0 == c.x0 && y0 == c.y0 && ancho == c.ancho && alto == c.alto &&
           dx == c.dx && dy == c.dy && escala == c.escala;
  }
  // `escritura_destino` as this copy leaves the image.
  void Guardar(uint64_t serie_destino, uint64_t escritura_destino, const Copia& c) {
    viva = true;
    destino_serie = serie_destino;
    origen = c.origen_serie;
    origen_escritura = c.origen_escritura;
    destino_escritura = escritura_destino;
    x0 = c.x0;
    y0 = c.y0;
    ancho = c.ancho;
    alto = c.alto;
    dx = c.dx;
    dy = c.dy;
    escala = c.escala;
  }
  // The image still holds, texel for texel from 0,0, what the depth target `serie_z` holds: a whole copy of it, not
  // written since, and no depth written into the target since (`escritura_z`: its last depth write).
  bool SigueComo(uint64_t serie_destino, uint64_t escritura_destino, uint64_t serie_z, uint64_t escritura_z,
                 uint32_t ancho_z, uint32_t alto_z) const {
    return viva && destino_serie == serie_destino && destino_escritura == escritura_destino && origen == serie_z &&
           escritura_z <= origen_escritura && !x0 && !y0 && !dx && !dy && ancho >= ancho_z && alto >= alto_z &&
           escala == 1.0f;
  }
};

}  // namespace fh1::nativo
