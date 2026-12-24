// FH1-nx: the first tile's scissor of a tiled pass drawn untiled (fh1_dk_tijera.h), against what the guest writes.
#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "renderer/fh1_dk_tijera.h"

static int fallos = 0;
#define COMPROBAR(c) \
  do { if (!(c)) { ++fallos; std::printf("line %d: %s\n", __LINE__, #c); } } while (0)

struct Rect { int32_t x0, y0, x1, y1; };

// TU4 sub_82443A68: the clip rectangle cut to one tile, zeros when nothing is left.
static void Guest(Rect c, Rect t, uint32_t& tl, uint32_t& br) {
  Rect r{std::max(c.x0, t.x0), std::max(c.y0, t.y0), std::min(c.x1, t.x1), std::min(c.y1, t.y1)};
  if (r.x0 >= r.x1 || r.y0 >= r.y1) r = {};
  tl = uint32_t(r.y0) << 16 | uint32_t(r.x0);
  br = uint32_t(r.y1) << 16 | uint32_t(r.x1);
}

// CalcularEncuadre's scissor in the first tile's pass. False: the draw is dropped.
static bool Untiled(Rect vp, Rect clip, Rect tile, Rect& s) {
  uint32_t tl, br;
  Guest(clip, tile, tl, br);
  s = {int32_t(tl & 0x7FFF), int32_t(tl >> 16), int32_t(br & 0x7FFF), int32_t(br >> 16)};
  s.y1 = std::max(s.y1, 720);
  const float w = float(vp.x1 - vp.x0) * 0.5f, h = float(vp.y1 - vp.y0) * 0.5f;
  fh1::nativo::TijeraBajoElPrimerMosaico(tl, br, float(vp.x0) + w, w, float(vp.y0) + h, -h, s.x0, s.y0, s.x1, s.y1);
  return s.x0 < s.x1 && s.y0 < s.y1;
}

int main() {
  const Rect alta{0, 0, 1280, 360}, baja{0, 360, 1280, 720}, entera{0, 0, 1280, 720};
  // The guest's 4x (first tile 256 rows) and 2x (512 rows) scenarios.
  for (int32_t alto : {256, 512}) {
    const Rect tile{0, 0, 1280, alto};
    Rect s;
    COMPROBAR(Untiled(alta, alta, tile, s) && s.x0 == 0 && s.y0 == 0 && s.x1 == 1280 && s.y1 >= 360);
    COMPROBAR(Untiled(baja, baja, tile, s) && s.x0 == 0 && s.y0 <= 360 && s.x1 == 1280 && s.y1 == 720);
    COMPROBAR(Untiled(entera, entera, tile, s) && s.y0 == 0 && s.y1 == 720);
  }
  // The editor's case, exactly: the tone map's lower half.
  Rect s;
  COMPROBAR(Untiled(baja, baja, {0, 0, 1280, 256}, s) && s.y0 == 360 && s.y1 == 720);
  // A viewport on the right, below the first tile.
  COMPROBAR(Untiled({640, 512, 1280, 720}, {640, 512, 1280, 720}, {0, 0, 1280, 256}, s) && s.x0 == 640 && s.x1 == 1280 &&
            s.y0 == 512 && s.y1 == 720);
  // The game's own empty scissor rectangle in a viewport from the first row: still nothing.
  COMPROBAR(!Untiled(entera, {0, 0, 0, 0}, {0, 0, 1280, 256}, s));
  std::printf(fallos ? "tijera_test: %d FAILED\n" : "tijera_test: all passed\n", fallos);
  return fallos != 0;
}
