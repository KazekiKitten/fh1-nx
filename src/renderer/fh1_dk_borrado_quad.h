// FH1-nx: the XDK's clears. Direct3D 9's Clear on the Xbox 360 is a rectangle list whose vertices are pixel positions and a
// colour (7 floats: x y z r g b a); RenderDk::BorradoPorRectangulos gives the GPU the clear it stands for. Only what a
// clear reproduces bit by bit is taken: whole pixels, and values every target format holds without rounding.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace fh1::nativo {

constexpr uint64_t kHuellaVsBorrado = 0x9082EF4063102B45ull;  // position = the vertex, TEXCOORD0 = its colour
constexpr uint64_t kHuellaPsBorrado = 0xE728304D16E40D7Cull;  // colour 0 = TEXCOORD0

struct RectanguloBorrado {
  int32_t x0, y0, x1, y1;  // host pixels, right and bottom out
  float z;
  float color[4];
};

// +0.0 or 1.0: the same in every unorm and float format, whoever converts it (output merger or clear).
inline bool CeroOUno(float f) {
  const uint32_t b = std::bit_cast<uint32_t>(f);
  return b == 0u || b == 0x3F800000u;
}

// Direct3D clears a colour target that has no depth to clear by writing depth and stencil at the target's own EDRAM base:
// the 32 bits a D24S8 pixel leaves there are the colour. It gives z = (colour >> 8) - 1/16 over 2^24 - 1, below 0 for 0.
inline uint32_t ValorDeAlias(float z, uint8_t estencil) {
  const double d = z > 0.0f ? std::fmin(double(z), 1.0) : 0.0;
  return uint32_t(std::lround(d * 16777215.0 + 0.0625)) << 8 | estencil;
}

// Whether such a clear at EDRAM base 0 is carried over to the colour targets there. The scene's own (640 and 1280 wide, float
// or 10-bit) is not, its resolves clear it; an 8888 one is a side of a car's paint, which can be just as wide (a Beetle's).
inline bool AliasDeColorEnBaseCero(uint32_t formato_color, uint32_t pitch) {
  return formato_color <= 1 || (pitch != 640 && pitch != 1280);
}

// Whether a 4x rectangle that writes colour alone may stand for a 1x target of twice the pitch: only in the formats
// Direct3D does not clear through depth (5, 7 and 15). In any other it is drawn with the target's own surface, a 4x target.
inline bool ColorSoloPuedeSerGemelo(uint32_t formato_color) {
  return formato_color == 5 || formato_color == 7 || formato_color == 15;
}

// `v`: the three vertices as the shader reads them. The host pixel of a vertex is (v * escala + desplazamiento) * pase.
// `con_color`: the colour is written, so it has to be exact too. `z_exacta`: false takes any depth (ValorDeAlias).
inline bool LeerRectanguloBorrado(const float v[3][7], const float escala[2], const float desplazamiento[2], float pase,
                                  bool con_color, RectanguloBorrado& s, bool z_exacta = true) {
  for (int k = 2; k < 7; ++k) {
    const uint32_t b = std::bit_cast<uint32_t>(v[0][k]);
    if (b != std::bit_cast<uint32_t>(v[1][k]) || b != std::bit_cast<uint32_t>(v[2][k]) ||
        ((k == 2 ? z_exacta : con_color) && !CeroOUno(v[0][k]))) {
      return false;
    }
  }
  int32_t p[3][2];
  for (int i = 0; i < 3; ++i) {
    for (int e = 0; e < 2; ++e) {
      const float f = (v[i][e] * escala[e] + desplazamiento[e]) * pase;
      if (!(std::fabs(f) <= 16384.0f) || f != std::floor(f)) {
        return false;
      }
      p[i][e] = int32_t(f);
    }
  }
  // Three corners of a rectangle with sides along the axes: one vertex shares its column with one of the others and its row
  // with the other.
  bool recto = false;
  for (int c = 0; c < 3 && !recto; ++c) {
    const int a = (c + 1) % 3, b = (c + 2) % 3;
    recto = (p[c][0] == p[a][0] && p[c][1] == p[b][1]) || (p[c][0] == p[b][0] && p[c][1] == p[a][1]);
    if (recto) {
      s.x0 = p[a][0] < p[b][0] ? p[a][0] : p[b][0];
      s.x1 = p[a][0] < p[b][0] ? p[b][0] : p[a][0];
      s.y0 = p[a][1] < p[b][1] ? p[a][1] : p[b][1];
      s.y1 = p[a][1] < p[b][1] ? p[b][1] : p[a][1];
    }
  }
  s.z = v[0][2];
  for (int k = 0; k < 4; ++k) {
    s.color[k] = v[0][3 + k];
  }
  return recto && s.x1 > s.x0 && s.y1 > s.y0;
}

}  // namespace fh1::nativo
