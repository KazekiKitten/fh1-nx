// FH1-nx: the scissor of a tiled pass drawn untiled. Direct3D 9 on the Xbox 360 cuts the viewport to each EDRAM tile and
// writes one scissor per tile, 0,0-0,0 for a tile the viewport does not touch (TU4 sub_82443A68). RenderDk draws the whole
// screen in the first tile's pass, so a viewport that starts below that tile came with an empty scissor and drew nothing:
// the lower of the tone map's two halves (rows 360-719) in the paint shop's layer editor, whose picture is made in three tiles.
#pragma once

#include <cmath>
#include <cstdint>

namespace fh1::nativo {

// True, with the viewport's rectangle in x0..y1 (guest pixels), for the first tile's empty scissor `tl`-`br` of a viewport
// that starts below the first row. One that starts at the first row touches every first tile: its empty scissor is the
// game's own scissor rectangle and stays.
inline bool TijeraBajoElPrimerMosaico(uint32_t tl, uint32_t br, float centro_x, float escala_x, float centro_y,
                                      float escala_y, int32_t& x0, int32_t& y0, int32_t& x1, int32_t& y1) {
  const float arriba = std::floor(centro_y - std::fabs(escala_y));
  if (tl || br || !(arriba > 0.0f)) {
    return false;
  }
  x0 = int32_t(std::floor(centro_x - std::fabs(escala_x)));
  y0 = int32_t(arriba);
  x1 = int32_t(std::ceil(centro_x + std::fabs(escala_x)));
  y1 = int32_t(std::ceil(centro_y + std::fabs(escala_y)));
  return true;
}

}  // namespace fh1::nativo
