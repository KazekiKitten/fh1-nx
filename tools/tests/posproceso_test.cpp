// FH1-nx: host test of the colour grade (Posproceso, src/renderer/fh1_ajustes_graficos.h) and the LIGHTING page's rows
// (app/src/fh1_menu_filas.h). Argument: fh1_ajustes_graficos.cpp, whose cvars must allow and default to the rows' values.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "fh1_menu_filas.h"
#include "renderer/fh1_ajustes_graficos.h"

using fh1::ajustes::Posproceso;

static int fallos = 0;
#define COMPROBAR(c)                                      \
  do {                                                    \
    if (!(c)) {                                           \
      std::printf("FAIL line %d: %s\n", __LINE__, #c);    \
      ++fallos;                                           \
    }                                                     \
  } while (0)

int main(int argc, char** argv) {
  // Neutral: the table keeps the game's ramp bit for bit and the shader has no work.
  const Posproceso neutro;
  COMPROBAR(!neutro.activo && !neutro.PorPixel() && !neutro.Extras());
  for (int i = 0; i < 1024; ++i) {
    const float x = float(i) / 1023.0f;
    for (int c = 0; c < 3; ++c) COMPROBAR(neutro.Canal(c, x) == x);
  }

  // Each value alone. Only saturation and the extras are per pixel; only the extras keep SMAA from its fused output.
  auto con = [](float Posproceso::* campo, float valor) {
    Posproceso p;
    p.activo = true;
    p.*campo = valor;
    return p;
  };
  auto cerca = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
  const Posproceso contraste = con(&Posproceso::contraste, 1.4f), brillo = con(&Posproceso::brillo, 0.2f),
                   gamma = con(&Posproceso::gamma, 1.3f), calida = con(&Posproceso::temperatura, 1.0f);
  COMPROBAR(cerca(contraste.Canal(0, 0.5f), 0.5f) && cerca(contraste.Canal(0, 0.75f), 0.85f));
  COMPROBAR(contraste.Canal(0, 0.0f) < 1e-3f && contraste.Canal(0, 1.0f) == 1.0f);  // clamped
  COMPROBAR(cerca(brillo.Canal(1, 0.5f), 0.7f) && brillo.Canal(1, 0.9f) == 1.0f);
  COMPROBAR(gamma.Canal(2, 0.5f) > 0.58f && gamma.Canal(2, 1.0f) == 1.0f && gamma.Canal(2, 0.0f) < 1e-3f);
  COMPROBAR(cerca(calida.Canal(0, 0.5f), 0.6f) && cerca(calida.Canal(1, 0.5f), 0.5f) && cerca(calida.Canal(2, 0.5f), 0.4f));
  for (const Posproceso& p : {contraste, brillo, gamma, calida}) COMPROBAR(!p.PorPixel());
  const Posproceso saturacion = con(&Posproceso::saturacion, 1.5f), vineta = con(&Posproceso::vineta, 0.3f);
  COMPROBAR(saturacion.PorPixel() && !saturacion.Extras() && cerca(saturacion.Canal(0, 0.3f), 0.3f));
  COMPROBAR(vineta.PorPixel() && vineta.Extras());

  // Every value of the page is one its cvar allows (another one is refused), and each row can go back to the default.
  std::ifstream entrada(argc > 1 ? argv[1] : "");
  const std::string fuente{std::istreambuf_iterator<char>(entrada), std::istreambuf_iterator<char>()};
  auto definicion = [&](const std::string& cvar) {
    const size_t i = fuente.find("REXCVAR_DEFINE_STRING(" + cvar + ",");
    return i == std::string::npos ? std::string() : fuente.substr(i, fuente.find("});", i) - i);
  };
  for (const auto& fila : fh1nx::menu::kIluminacion) {
    int por_defecto = 0;
    for (const auto& opcion : fila.opciones) {
      if (!opcion.etiqueta) continue;
      bool todos = true;
      for (const auto& [cvar, literal] : opcion.valores) {
        if (!cvar) continue;
        const std::string d = definicion(cvar);
        const size_t permitidos = d.find(".allowed({");
        if (permitidos == std::string::npos || d.find(literal, permitidos) == std::string::npos) {
          std::printf("FAIL %s: %s does not allow %s\n", fila.etiqueta, cvar, literal);
          ++fallos;
        }
        todos = todos && d.find(std::string(cvar) + ", " + literal + ",") != std::string::npos;
      }
      por_defecto += todos;
    }
    COMPROBAR(por_defecto == 1);
  }
  std::printf(fallos ? "posproceso_test: %d failed\n" : "posproceso_test: all passed\n", fallos);
  return fallos ? 1 : 0;
}
