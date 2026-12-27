// FH1-nx: the settings menu's saving rules on fh1nx.toml (docs/superpowers/plans/2026-11-05-switch-settings-menu.md,
// Task 1). config::GetValue/SetValue are what HostConfig writes with; these cases pin what the menu relies on: a setting
// edited in place, its comments and neighbours untouched, a commented-out line never taken for the setting.
//
//   bash tools/tests/run_host_config_fh1nx_test.sh   (builds this with host_config.cpp and runs it on the toml files)

#include "config/host_config.h"
#include "fh1_menu_filas.h"
#include "platform/host_platform.h"

#include <filesystem>

#include <cctype>
#include <set>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>


namespace {

using pinyon_shift::config::GetValue;
using pinyon_shift::config::SetValue;

int fallos = 0;
void Comprobar(bool condicion, const char* que) {
  if (!condicion) {
    std::fprintf(stderr, "FAIL: %s\n", que);
    ++fallos;
  }
}

std::vector<std::string> Lineas(const std::string& texto) {
  std::vector<std::string> lineas;
  std::istringstream entrada(texto);
  for (std::string linea; std::getline(entrada, linea);) lineas.push_back(linea);
  return lineas;
}

bool EmpiezaPorClave(const std::string& linea, const std::vector<std::string>& claves) {
  const size_t inicio = linea.find_first_not_of(" \t");
  if (inicio == std::string::npos || linea[inicio] == '#') return false;
  for (const std::string& c : claves) {
    if (linea.compare(inicio, c.size(), c) == 0) {
      const size_t tras = linea.find_first_not_of(" \t", inicio + c.size());
      if (tras != std::string::npos && linea[tras] == '=') return true;
    }
  }
  return false;
}

void PrefijoIntacto() {
  // The longer name first: a match by prefix would take its line.
  const std::string t =
      "# its checks\nfh1_mosaico_efecto_primero_verificar = 300\n# step 1\nfh1_mosaico_efecto_primero = true\n";
  const std::string r = SetValue(t, "fh1_mosaico_efecto_primero", "false");
  const auto a = Lineas(t), b = Lineas(r);
  Comprobar(a.size() == b.size(), "prefix: same line count");
  Comprobar(b.size() == 4 && b[3] == "fh1_mosaico_efecto_primero = false", "prefix: the setting edited");
  Comprobar(b.size() == 4 && b[1] == a[1], "prefix: the _verificar line untouched");
  Comprobar(b.size() == 4 && b[0] == a[0] && b[2] == a[2], "prefix: comments untouched");
  Comprobar(GetValue(r, "fh1_mosaico_efecto_primero_verificar") == "300", "prefix: _verificar still reads 300");
}

void ComentadaNoCuenta() {
  const std::string t = "# GPU profile\n# fh1_dk_perfil_gpu_s = 20\n";
  Comprobar(!GetValue(t, "fh1_dk_perfil_gpu_s").has_value(), "commented: not read as the setting");
  const auto b = Lineas(SetValue(t, "fh1_dk_perfil_gpu_s", "0"));
  Comprobar(b.size() == 3 && b[1] == "# fh1_dk_perfil_gpu_s = 20", "commented: comment kept");
  Comprobar(b.size() == 3 && b[2] == "fh1_dk_perfil_gpu_s = 0", "commented: setting appended last");
}

void Comillas() {
  const std::string r = SetValue("fh1_limite_fps = \"30\"\n", "fh1_limite_fps", "\"60\"");
  Comprobar(GetValue(r, "fh1_limite_fps") == "60", "quotes: read back without quotes");
}

void Negativo() {
  const std::string r = SetValue("fh1_publico_cantidad = 0.5\n", "fh1_publico_cantidad", "-1");
  Comprobar(GetValue(r, "fh1_publico_cantidad") == "-1", "negative: -1 read back");
}

// Every menu key set once on a whole file: only the lines of those keys change (appended ones aside).
void ArchivoEntero(const char* ruta, const std::vector<std::string>& claves) {
  std::ifstream entrada(ruta, std::ios::binary);
  if (!entrada) {
    Comprobar(false, "whole file: cannot read it");
    return;
  }
  const std::string t{std::istreambuf_iterator<char>(entrada), std::istreambuf_iterator<char>()};
  std::string r = t;
  for (const std::string& c : claves) r = SetValue(r, c, "1");
  const auto a = Lineas(t), b = Lineas(r);
  Comprobar(b.size() >= a.size(), "whole file: no line lost");
  for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
    if (!EmpiezaPorClave(a[i], claves) && a[i] != b[i]) {
      std::fprintf(stderr, "  %s:%zu changed: %s\n", ruta, i + 1, a[i].c_str());
      Comprobar(false, "whole file: a line of another setting or a comment changed");
      break;
    }
  }
  for (const std::string& c : claves) Comprobar(GetValue(r, c) == "1", c.c_str());
}

// The chord fired three times in 100 ms when the menu opened (console, 2026-11-06): toggles within 500 ms of the last
// one are ignored, a second deliberate press later is not.
void Rebote() {
  using fh1nx::menu::AlternarFueraDeRebote;
  Comprobar(AlternarFueraDeRebote(1000, -1), "debounce: the first toggle");
  Comprobar(!AlternarFueraDeRebote(1056, 1000), "debounce: 56 ms later (the console's repeat)");
  Comprobar(!AlternarFueraDeRebote(1499, 1000), "debounce: 499 ms later");
  Comprobar(AlternarFueraDeRebote(1500, 1000), "debounce: 500 ms later");
}

// A real save (platform::ReplaceFileAtomically): Horizon's rename refuses to replace an existing file, so the old one
// must be removed and the rename retried. On the host an empty folder at the destination makes rename fail the same way.
void GuardadoReal(const char* carpeta) {
  namespace fs = std::filesystem;
  const fs::path dir = fs::path(carpeta) / "guardado";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir / "destino.toml", ec);  // a destination rename cannot replace
  {
    std::ofstream(dir / "temporal.toml") << "fh1_limite_fps = \"60\"\n";
  }
  const bool ok = pinyon_shift::platform::ReplaceFileAtomically(dir / "temporal.toml", dir / "destino.toml");
  Comprobar(ok, "save: replaced although rename refused at first");
  Comprobar(fs::is_regular_file(dir / "destino.toml"), "save: the new file is in place");
  Comprobar(!fs::exists(dir / "temporal.toml"), "save: no temporary file left");
  fs::remove_all(dir, ec);
}

}  // namespace

int main(int argc, char** argv) {
  if (const char* salida = std::getenv("FH1NX_TEST_DIR")) GuardadoReal(salida);
  Rebote();
  PrefijoIntacto();
  ComentadaNoCuenta();
  Comillas();
  Negativo();
  // The keys of the menu's rows (app/src/fh1_menu_filas.h).
  std::vector<std::string> claves;
  std::set<std::string> rendimiento;
  auto mayusculas = [](const char* t) {
    for (; *t; ++t) if (std::islower(static_cast<unsigned char>(*t))) return false;
    return true;
  };
  std::set<std::string> desarrollo;
  auto filas = [&](const auto& tabla, std::set<std::string>& propias, const std::set<std::string>* otras) {
    for (const auto& fila : tabla) {
      Comprobar(mayusculas(fila.etiqueta), fila.etiqueta);
      int opciones = 0;
      for (const auto& o : fila.opciones) {
        if (!o.etiqueta) continue;
        ++opciones;
        Comprobar(mayusculas(o.etiqueta), o.etiqueta);
        for (const auto& [cvar, literal] : o.valores) {
          if (!cvar) continue;
          Comprobar(!otras || !otras->count(cvar), "a cvar on both PERFORMANCE and DEVELOPER");
          if (propias.insert(cvar).second) claves.push_back(cvar);
        }
      }
      Comprobar(opciones >= 2, "a row with fewer than 2 choices");
    }
  };
  filas(fh1nx::menu::kRendimiento, rendimiento, nullptr);
  std::set<std::string> controles;
  filas(fh1nx::menu::kControles, controles, &rendimiento);
  std::set<std::string> iluminacion;
  filas(fh1nx::menu::kIluminacion, iluminacion, &rendimiento);
  rendimiento.insert(fh1nx::menu::kSombrasArboles.cvar);
  claves.push_back(fh1nx::menu::kSombrasArboles.cvar);
  rendimiento.insert(fh1nx::menu::kMotionBlur.cvar);
  claves.push_back(fh1nx::menu::kMotionBlur.cvar);
  std::set<std::string> juego;
  filas(fh1nx::menu::kClima, juego, &rendimiento);
  filas(std::array{fh1nx::menu::kLuzMundo, fh1nx::menu::kRadio}, juego, &rendimiento);
  for (const auto& i : {fh1nx::menu::kLimpiaparabrisas, fh1nx::menu::kCargasCortas, fh1nx::menu::kCamaraInmersiva,
                        fh1nx::menu::kCarreraPropia}) {
    Comprobar(mayusculas(i.etiqueta), i.etiqueta);
    claves.push_back(i.cvar);
  }
  for (const auto& i : fh1nx::menu::kDesarrollo) {
    Comprobar(mayusculas(i.etiqueta), i.etiqueta);
    Comprobar(!rendimiento.count(i.cvar), "a cvar on both PERFORMANCE and DEVELOPER");
    desarrollo.insert(i.cvar);
    claves.push_back(i.cvar);
  }
  filas(fh1nx::menu::kDesarrolloFilas, desarrollo, &rendimiento);
  Comprobar(claves.size() >= 10, "the tables hold the rows of the v0.2.0 tree");
  for (int i = 1; i < argc; ++i) ArchivoEntero(argv[i], claves);
  if (fallos) {
    std::fprintf(stderr, "host_config fh1nx: %d failed\n", fallos);
    return 1;
  }
  std::printf("host_config fh1nx: all passed\n");
  return 0;
}
