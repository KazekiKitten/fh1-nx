// FH1-nx: host test of the colour output trim (src/renderer/fh1_dk_salidas.h): only channels nothing receives are trimmed.
#include <cstdio>

#include "renderer/fh1_dk_salidas.h"

using fh1::nativo::RecorteDeSalidas;

static int fallos = 0;
#define COMPROBAR(c)                                      \
  do {                                                    \
    if (!(c)) {                                           \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);    \
      ++fallos;                                           \
    }                                                     \
  } while (0)

// RB_BLENDCONTROL: colour source ONE (1), destination ZERO (0), ADD (0); the alpha's the same in bits 16-28.
constexpr uint32_t kDirecta = (1u << 0) | (0u << 8) | (1u << 16) | (0u << 24);
constexpr uint32_t kAlfa = (6u << 0) | (7u << 8) | (1u << 16) | (0u << 24);  // SRC_ALPHA, 1 - SRC_ALPHA: blended

int main() {
  const uint64_t uno[4] = {1, 0, 0, 0}, dos[4] = {1, 1, 0, 0}, hueco[4] = {0, 1, 0, 0}, ninguno[4] = {0, 0, 0, 0};
  const uint32_t directas[4] = {kDirecta, kDirecta, kDirecta, kDirecta};
  const uint32_t mezcla0[4] = {kAlfa, kDirecta, kDirecta, kDirecta};
  // RGBA written, opaque: nothing to trim.
  COMPROBAR(RecorteDeSalidas(uno, 0xF, 0x1, directas) == 0);
  // RGB only: the alpha of output 0 (bit 3).
  COMPROBAR(RecorteDeSalidas(uno, 0x7, 0x1, directas) == 0x8);
  // Two targets, the second RG only: its B and A (bits 2, 3 of the second nibble).
  COMPROBAR(RecorteDeSalidas(dos, 0x3F, 0x3, directas) == 0xC0);
  COMPROBAR(RecorteDeSalidas(dos, 0x37, 0x3, directas) == 0xC8);  // output 0 (RGB) loses A, output 1 (RG) loses B and A
  // A blended target keeps every channel (the blend reads the source).
  COMPROBAR(RecorteDeSalidas(uno, 0x7, 0x1, mezcla0) == 0);
  // The colour of an alpha-tested draw with no target at all: the whole output.
  COMPROBAR(RecorteDeSalidas(ninguno, 0, 0x1, directas) == 0xF);
  // An output the shader does not write has nothing to trim.
  COMPROBAR(RecorteDeSalidas(ninguno, 0, 0, directas) == 0);
  COMPROBAR(RecorteDeSalidas(dos, 0xFF, 0x2, directas) == 0);
  // Targets that are not the first slots: left alone.
  COMPROBAR(RecorteDeSalidas(hueco, 0xF0, 0x3, directas) == 0);
  // The blend skip.
  using fh1::nativo::SaltoDeMezcla;
  const uint32_t alfa_normal = (6u << 0) | (7u << 8) | (6u << 16) | (7u << 24);  // SRC_ALPHA / 1-SRC_ALPHA, both
  const uint32_t aditiva = (6u << 0) | (1u << 8) | (6u << 16) | (1u << 24);     // SRC_ALPHA / ONE: the target keeps at alpha 0
  const uint32_t multiplica = (8u << 0) | (0u << 8) | (1u << 16) | (0u << 24);  // DST_COLOR / ZERO: not skipped
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0xF, alfa_normal) == 1);
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0xF, aditiva) == 1);
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0xF, multiplica) == 0);
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0xF, kDirecta) == 0);  // not blended
  COMPROBAR(SaltoDeMezcla(true, 7, false, 0xF, alfa_normal) == 0);  // a float target does not clamp
  COMPROBAR(SaltoDeMezcla(false, 0, false, 0xF, alfa_normal) == 0);  // several targets
  COMPROBAR(SaltoDeMezcla(true, 0, true, 0xF, alfa_normal) == 0);  // depth or stencil written: the discard would skip it
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0x8, alfa_normal) == 1);  // only the alpha channel: source alpha <= 0 keeps it
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0, alfa_normal) == 0);
  // Source colour as the destination factor: mode 2 (the whole source 0).
  const uint32_t inv_color = (1u << 0) | (5u << 8) | (1u << 16) | (0u << 24);  // ONE / 1-SRC_COLOR, alpha direct
  COMPROBAR(SaltoDeMezcla(true, 0, false, 0x7, inv_color) == 2);
  std::printf(fallos ? "salidas_test: %d failed\n" : "salidas_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
