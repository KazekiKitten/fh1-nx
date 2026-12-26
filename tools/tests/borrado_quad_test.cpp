// FH1-nx: host test of the XDK clear rectangles (src/renderer/fh1_dk_borrado_quad.h): what is taken for a clear covers the
// same pixels, with the same values, as the two triangles the geometry shader makes of the three vertices.
#include <cstdio>
#include <limits>
#include <random>

#include "renderer/fh1_dk_borrado_quad.h"

using namespace fh1::nativo;

static int fallos = 0;
#define COMPROBAR(c)                                   \
  do {                                                 \
    if (!(c)) {                                        \
      std::printf("FAIL line %d: %s\n", __LINE__, #c); \
      ++fallos;                                        \
    }                                                  \
  } while (0)

int main() {
  const float uno[2] = {1.0f, 1.0f}, medio[2] = {0.5f, 0.5f};
  RectanguloBorrado s;
  // Full screen, Direct3D 9 pixel centres.
  float v[3][7] = {{-0.5f, -0.5f, 1, 0, 0, 0, 1}, {1279.5f, -0.5f, 1, 0, 0, 0, 1}, {-0.5f, 719.5f, 1, 0, 0, 0, 1}};
  COMPROBAR(LeerRectanguloBorrado(v, uno, medio, 1.0f, true, s));
  COMPROBAR(s.x0 == 0 && s.y0 == 0 && s.x1 == 1280 && s.y1 == 720 && s.z == 1.0f && s.color[3] == 1.0f);
  COMPROBAR(LeerRectanguloBorrado(v, uno, medio, 2.0f, true, s) && s.x1 == 2560);  // 4x rectangles on the 1x twin
  COMPROBAR(!LeerRectanguloBorrado(v, uno, medio, 0.8333f, true, s));               // a scale off the pixel grid
  // Values a clear could round another way, or that differ between vertices.
  for (const float malo : {0.5f, -0.0f, 2.0f, std::numeric_limits<float>::quiet_NaN()}) {
    for (int k = 2; k < 7; ++k) {
      float w[3][7];
      for (int i = 0; i < 21; ++i) w[i / 7][i % 7] = v[i / 7][i % 7];
      w[0][k] = w[1][k] = w[2][k] = malo;
      COMPROBAR(!LeerRectanguloBorrado(w, uno, medio, 1.0f, true, s));
      COMPROBAR(LeerRectanguloBorrado(w, uno, medio, 1.0f, false, s) == (k > 2));
    }
  }
  // Direct3D's colour clears through depth and stencil: the colour comes back whole, and any depth is taken.
  for (const uint32_t color : {0u, 1u, 0x100u, 0xFFu, 0xFF000000u, 0x80402010u, 0x00FFFFFFu, 0xFFFFFFFFu, 0x7FFFFF80u}) {
    const float z = float((double(color >> 8) - 0.0625) * (1.0 / 16777215.0));
    COMPROBAR(ValorDeAlias(z, uint8_t(color)) == color);
    float a[3][7];
    for (int i = 0; i < 21; ++i) a[i / 7][i % 7] = i % 7 == 2 ? z : v[i / 7][i % 7];
    COMPROBAR(LeerRectanguloBorrado(a, uno, medio, 1.0f, false, s, false) && s.z == z && s.x1 == 1280);
    COMPROBAR(LeerRectanguloBorrado(a, uno, medio, 1.0f, false, s) == CeroOUno(z));
  }
  uint32_t malos = 0;
  for (uint32_t c = 0; c < 1u << 24; ++c) {
    malos += ValorDeAlias(float((double(c) - 0.0625) * (1.0 / 16777215.0)), 0) != c << 8;
  }
  COMPROBAR(malos == 0);
  COMPROBAR(ValorDeAlias(std::numeric_limits<float>::quiet_NaN(), 7) == 7u && ValorDeAlias(2.0f, 0) == 0xFFFFFF00u);
  // A car's paint 640 or 1280 wide is cleared like any other; the scene (7e3 float, 2_10_10_10) keeps its own way.
  for (const uint32_t pitch : {320u, 640u, 920u, 1280u, 1800u}) {
    COMPROBAR(AliasDeColorEnBaseCero(0, pitch) && AliasDeColorEnBaseCero(1, pitch));
    for (const uint32_t formato : {2u, 3u, 10u, 12u}) {
      COMPROBAR(AliasDeColorEnBaseCero(formato, pitch) == (pitch != 640 && pitch != 1280));
    }
  }
  for (uint32_t formato = 0; formato < 16; ++formato) {
    COMPROBAR(ColorSoloPuedeSerGemelo(formato) == (formato == 5 || formato == 7 || formato == 15));
  }
  float w[3][7];
  for (int i = 0; i < 21; ++i) w[i / 7][i % 7] = v[i / 7][i % 7];
  w[1][3] = 1.0f;
  COMPROBAR(!LeerRectanguloBorrado(w, uno, medio, 1.0f, true, s));

  // Any three points: accepted only for a rectangle, and then its pixels are those the two triangles cover (centres
  // inside by the sign of the edges; the fourth vertex is a + b - c, c the right angle).
  std::mt19937 azar(1);
  int aceptados = 0;
  for (int vez = 0; vez < 200000; ++vez) {
    int p[3][2];
    float q[3][7] = {};
    for (int i = 0; i < 3; ++i) {
      for (int e = 0; e < 2; ++e) {
        p[i][e] = int(azar() % 5);
        q[i][e] = float(p[i][e]) - 0.5f;
      }
    }
    int c = -1;
    for (int k = 0; k < 3; ++k) {
      const int a = (k + 1) % 3, b = (k + 2) % 3;
      if ((p[a][0] - p[k][0]) * (p[b][0] - p[k][0]) + (p[a][1] - p[k][1]) * (p[b][1] - p[k][1]) == 0) c = k;
    }
    const bool ok = LeerRectanguloBorrado(q, uno, medio, 1.0f, true, s);
    const int area2 = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if (!ok) {
      // Refused: no area, or its sides are not along the axes.
      bool ejes = false;
      for (int k = 0; k < 3; ++k) {
        const int a = (k + 1) % 3, b = (k + 2) % 3;
        ejes |= (p[k][0] == p[a][0] && p[k][1] == p[b][1]) || (p[k][0] == p[b][0] && p[k][1] == p[a][1]);
      }
      COMPROBAR(!ejes || area2 == 0);
      continue;
    }
    ++aceptados;
    COMPROBAR(c >= 0 && area2 != 0);
    const int a = (c + 1) % 3, b = (c + 2) % 3;
    for (int y = 0; y < 5; ++y) {
      for (int x = 0; x < 5; ++x) {
        // Coordinates of the pixel's centre along the two sides from c, both in (0, 1) inside.
        const double ux = p[a][0] - p[c][0], uy = p[a][1] - p[c][1], vx = p[b][0] - p[c][0], vy = p[b][1] - p[c][1];
        const double dx = x + 0.5 - p[c][0], dy = y + 0.5 - p[c][1];
        const double t = (dx * ux + dy * uy) / (ux * ux + uy * uy), u = (dx * vx + dy * vy) / (vx * vx + vy * vy);
        const bool cubierto = t > 0 && t < 1 && u > 0 && u < 1;
        COMPROBAR(cubierto == (x >= s.x0 && x < s.x1 && y >= s.y0 && y < s.y1));
      }
    }
  }
  COMPROBAR(aceptados > 1000);
  std::printf(fallos ? "borrado_quad_test: %d FAILED\n" : "borrado_quad_test: all passed\n", fallos);
  return fallos != 0;
}
