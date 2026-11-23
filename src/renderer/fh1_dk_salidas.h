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

// Constant 900 (renut-nx's banjo_gpu_blend_skip): 1 or 2 when the pixel shader may discard the pixels the blend would not
// change, 0 for none. The host clamps a UNORM target's source and its factors to [0, 1] before the blend, so a source alpha
// of 0 or less is 0 there (mode 1) and a source of 0 or less in every channel is 0 (mode 2); the target keeps its value where
// the source term is 0, the destination factor is 1 at that source, and the operation is ADD, on every channel written.
// `unico`: one colour target and no other; `formato`: its RB_COLOR_INFO format (UNORM ones only: 0, 1, 2, 10); `prof`:
// the draw writes depth or stencil (the discard would skip them); `mascara`: its write mask; `mezcla`: its RB_BLENDCONTROL.
// Xenos factors: 0 zero, 1 one, 5 one minus source colour, 6 source alpha, 7 one minus source alpha, 16 alpha saturate.
inline uint32_t SaltoDeMezcla(bool unico, uint32_t formato, bool prof, uint32_t mascara, uint32_t mezcla) {
  if (!unico || prof || !(formato == 0 || formato == 1 || formato == 2 || formato == 10) || !mascara) {
    return 0;
  }
  const uint32_t m = mezcla & 0x1FFF1FFF;
  const uint32_t fuente_c = m & 0x1F, op = (m >> 5) & 0x7, destino_c = (m >> 8) & 0x1F;
  const uint32_t fuente_a = (m >> 16) & 0x1F, op_a = (m >> 21) & 0x7, destino_a = (m >> 24) & 0x1F;
  const bool color_directo = fuente_c == 1 && destino_c == 0 && op == 0;
  const bool alfa_directo = fuente_a == 1 && destino_a == 0 && op_a == 0;
  const bool rgb = (mascara & 0x7) != 0, alfa = (mascara & 0x8) != 0;
  if (!((rgb && !color_directo) || (alfa && !alfa_directo))) {
    return 0;  // not blended
  }
  (void)fuente_a;
  if (alfa && !(op_a == 0 && (destino_a == 1 || destino_a == 7))) {
    return 0;
  }
  if (!rgb) {
    return 1;
  }
  if (op != 0) {
    return 0;
  }
  const bool fuente_cero_con_alfa_cero = fuente_c == 0 || fuente_c == 6 || fuente_c == 16;
  const bool destino_uno_con_alfa_cero = destino_c == 1 || destino_c == 7;
  if (fuente_cero_con_alfa_cero && destino_uno_con_alfa_cero) {
    return 1;
  }
  if (destino_uno_con_alfa_cero || destino_c == 5) {
    return 2;
  }
  return 0;
}

}  // namespace fh1::nativo
