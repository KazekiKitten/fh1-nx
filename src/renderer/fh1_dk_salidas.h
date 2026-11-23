// FH1-nx - deko3d renderer: the colour channels of a pixel shader's outputs that nothing receives (constant 901, renut-nx's
// banjo_gpu_output_trim). A host test is in tools/tests/salidas_test.cpp.
#pragma once

#include <cstdint>

namespace fh1::nativo {

// Per output k (4 bits each, bit c = channel c): the channels the draw leaves unwritten, which the shader may then output as
// zero. `claves[k]` is nonzero when output k has a colour target, `mascaras` the write masks of those targets (4 bits each),
// `salidas` the outputs the shader writes (bit k) and `mezclas[k]` the target's RB_BLENDCONTROL. A target that blends keeps
// all its channels (the blend reads the source); outputs go to target slots 0.. in order, so a draw whose targets are not the
// first ones is left alone.
inline uint32_t RecorteDeSalidas(const uint64_t claves[4], uint32_t mascaras, uint32_t salidas, const uint32_t mezclas[4]) {
  bool hueco = false;
  for (uint32_t i = 0; i < 4; ++i) {
    if (!claves[i]) {
      hueco = true;
    } else if (hueco) {
      return 0;
    }
  }
  uint32_t recorte = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    if (!((salidas >> i) & 0x1)) {
      continue;
    }
    if (!claves[i]) {
      recorte |= 0xFu << (i * 4);  // an output no target receives
      continue;
    }
    const uint32_t mascara = (mascaras >> (i * 4)) & 0xF;
    const uint32_t m = mezclas[i] & 0x1FFF1FFF;
    const bool color_directo = (m & 0x1F) == 1 && ((m >> 8) & 0x1F) == 0 && ((m >> 5) & 0x7) == 0;
    const bool alfa_directo = ((m >> 16) & 0x1F) == 1 && ((m >> 24) & 0x1F) == 0 && ((m >> 21) & 0x7) == 0;
    const bool mezcla = ((mascara & 0x7) && !color_directo) || ((mascara & 0x8) && !alfa_directo);
    if (!mezcla) {
      recorte |= (~mascara & 0xFu) << (i * 4);
    }
  }
  return recorte;
}

}  // namespace fh1::nativo
