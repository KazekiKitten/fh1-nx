// FH1-nx: host test of LeerUso's varying masks (src/renderer/fh1_dk_shaders.cpp): the pixel shader's input locations, the
// vertex shader's output locations and its zero outputs, which a draw's constants 905 and 906 are made from. A pixel shader
// input left out of the mask would be dropped from the vertex shader (the katamari-nx black screen): qualifiers must count.
#include <cmath>
#include <cstdio>
#include <string>

#include "renderer/fh1_dk_shaders.h"

static int fallos = 0;
#define COMPROBAR(c)                                      \
  do {                                                    \
    if (!(c)) {                                           \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);    \
      ++fallos;                                           \
    }                                                     \
  } while (0)

int main() {
  const std::string ps =
      "#version 460\n// banjo-dk ubo=0x3 ssbo=0x0 tex=0\n"
      "layout(location = 0) in vec4 in_var_TEXCOORD0;\n"
      "layout(location = 2) in vec4 in_var_TEXCOORD2;\n"
      "layout(location = 5) centroid in vec4 in_var_TEXCOORD5;\n"
      "layout(location = 7) flat in vec4 in_var_TEXCOORD7;\n"
      "layout(location = 9) noperspective centroid in vec2 in_var_X;\n"
      "layout(location = 18) in vec4 in_var_NORMAL0;\n"
      "layout(location = 0) out vec4 out_var_SV_Target0;\n"
      "layout(binding = 0) uniform sampler2D dk_tex_b0;\n";
  fh1::deko::UsoShader uso;
  COMPROBAR(fh1::deko::LeerUso(ps, uso));
  COMPROBAR(uso.lee == ((1u << 0) | (1u << 2) | (1u << 5) | (1u << 7) | (1u << 9) | (1u << 18)));
  COMPROBAR(uso.escribe == 1u);  // the pixel shader's colour output is location 0
  const std::string vs =
      "#version 460\n// banjo-vszero=0x4\n// banjo-dk ubo=0x5 ssbo=0x0 tex=0 vin=0,5\n"
      "layout(location = 0) in vec4 in_var_POSITION0;\n"
      "layout(location = 0) out vec4 out_var_TEXCOORD0;\n"
      "layout(location = 2) out vec4 out_var_TEXCOORD2;\n"
      "layout(location = 25) out float out_var_POINTSIZE;\n"
      "layout(location = 40) out vec4 too_high;\n";
  COMPROBAR(fh1::deko::LeerUso(vs, uso));
  COMPROBAR(uso.escribe == ((1u << 0) | (1u << 2) | (1u << 25)));
  COMPROBAR(uso.escribe_cero == 0x4u);
  // ConstanteDeAlfa: only an alpha that is one whole constant.
  const auto alfa = [](const char* a) {
    return fh1::deko::ConstanteDeAlfa("bool dk_alpha_pass(uint f, float a, float r)\n x = dk_alpha_pass(g_UboShared.v[34u].w, " +
                                      std::string(a) + ", _9);\n");
  };
  COMPROBAR(alfa("g_UboPixel.v[57u].x") == 57 * 4);
  COMPROBAR(alfa("g_UboPixel.v[255u].w") == 255 * 4 + 3);
  COMPROBAR(alfa("g_UboPixel.v[57u].x * _3") == -1);
  COMPROBAR(alfa("g_UboPixel.v[_3].x") == -1);
  COMPROBAR(alfa("g_UboPixel.v[256u].x") == -1);
  COMPROBAR(alfa("1.0") == -1);
  COMPROBAR(fh1::deko::ConstanteDeAlfa("dk_alpha_pass(g_UboShared.v[34u].w, g_UboPixel.v[5") == -1);
  COMPROBAR(fh1::deko::ConstanteDeAlfa("void main() {}") == -1);
  // PasaPruebaAlfa is the shaders' dk_alpha_pass (mix() picks its last argument when the condition holds).
  const float nan = std::nanf("");
  for (uint32_t f = 0; f < 8; ++f) {
    for (float a : {0.0f, 0.0626f, 0.0627f, 1.0f, -1.0f, nan}) {
      for (float r : {0.0f, 0.0627f, 1.0f}) {
        uint32_t m = a == r ? 2u : 5u;
        m = a > r ? 4u : m;
        m = a < r ? 1u : m;
        const bool shader = m == 5u ? (f & 5u) == 5u : (f & m) != 0;
        COMPROBAR(!fh1::deko::PasaPruebaAlfa(f, a, r) || shader);        // never says "passes" where the shader discards
        COMPROBAR(a != a || fh1::deko::PasaPruebaAlfa(f, a, r) == shader);
      }
    }
  }
  std::printf(fallos ? "uso_test: %d failed\n" : "uso_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
