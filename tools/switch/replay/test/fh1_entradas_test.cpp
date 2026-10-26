// FH1-nx: host test of the vertex input rebuild (src/renderer/fh1_dk_entrada.cpp, fh1_dk_shaders.cpp RemapearEntradas):
// for every vertex program a frame dump loads that the library identifies, the variant with its inputs rebuilt
// compiles with uam.
//
//   fh1_entradas_test <fh1_shaders.nfsspv> <deko3d_glsl.bin> <loads.bin> <uam> <work directory>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

#include "fh1_dk_entrada.h"
#include "fh1_dk_shaders.h"
#include "nfsmw_nativo_shaders.h"
#include "nfsmw_shader_library.h"

namespace fh1::replay {
void LogLine(char, const std::string&) {}
}  // namespace fh1::replay

int main(int argc, char** argv) {
  if (argc != 6) {
    std::fprintf(stderr, "usage: %s <fh1_shaders.nfsspv> <deko3d_glsl.bin> <loads.bin> <uam> <directory>\n", argv[0]);
    return 2;
  }
  nfsmw::nativo::ShadersNativos shaders;
  fh1::deko::PaqueteGlsl paquete;
  std::string motivo;
  if (!shaders.Cargar(argv[1]) || !paquete.Cargar(std::filesystem::path(argv[2]), motivo)) {
    std::fprintf(stderr, "library or package: %s\n", motivo.c_str());
    return 1;
  }
  std::ifstream in(argv[3], std::ios::binary);
  const std::vector<char> b((std::istreambuf_iterator<char>(in)), {});
  size_t p = 0;
  auto u32 = [&] {
    uint32_t v;
    std::memcpy(&v, b.data() + p, 4);
    p += 4;
    return v;
  };
  const uint32_t n = u32();
  uint32_t compilan_empaquetadas = 0, con_atados = 0, atados = 0;
  uint32_t programas = 0, con_cambios = 0, compilan = 0, sin_entrada = 0, entradas = 0, empaquetadas = 0;
  std::map<std::string, uint32_t> fallos;
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t etapa = u32(), palabras = u32();
    std::vector<uint32_t> codigo(palabras);
    for (uint32_t& w : codigo) w = u32();
    if (etapa != 0) continue;
    const nfsmw::nativo::EntradaShader* e = shaders.Identificar(true, codigo);
    if (!e) continue;
    ++programas;
    const std::string glsl = paquete.Glsl(*paquete.Buscar(e->shader->huella));
    const std::vector<uint32_t> ubicaciones = fh1::deko::UbicacionesRenut(glsl);
    std::vector<fh1::deko::ElementoFh1> elementos;
    if (const char* m = fh1::deko::ElementosFh1(*e, codigo, ubicaciones, elementos)) {
      ++fallos[m];
      continue;
    }
    if (std::getenv("FH1_FORMATO")) {
      const uint32_t f = uint32_t(std::atoi(std::getenv("FH1_FORMATO")));
      for (const auto& el : e->elementos) {
        for (size_t k = 0; k + 2 < codigo.size(); k += 3) {
          if ((codigo[k] & 0x1F) == 0 && ((codigo[k] >> 19) & 1) && ((codigo[k + 1] >> 16) & 0x3F) == f &&
              ((codigo[k] >> 12) & 0x3F) == ((e->microcodigo[size_t(el.instruccion) * 3] >> 12) & 0x3F)) {
            std::printf("%016llX: uso %u.%u (renut %d) fmt %u; vin:", (unsigned long long)e->shader->huella, el.uso,
                        el.indice_uso, fh1::deko::UbicacionRenut(el.uso, el.indice_uso), f);
            for (uint32_t u : ubicaciones) std::printf(" %u", u);
            std::printf("\n");
          }
        }
      }
    }
    if (std::getenv("FH1_VER")) {
      for (const auto& el : elementos)
        std::printf("%016llX: location %u slot %u fmt %u stride %u offset %d remap %03o\n",
                    (unsigned long long)e->shader->huella, el.ubicacion, el.ranura, el.formato, el.zancada, el.offset,
                    el.entrada.remapeo);
    }
    // Bound inputs (vfetchBound): each one's element found in the patched program.
    fh1::deko::UsoShader uso;
    fh1::deko::LeerUso(glsl, uso);
    if (uso.lee_atados) {
      std::array<std::array<uint32_t, 4>, 16> descripciones{};
      uint32_t ranuras[3] = {};
      if (const char* m = fh1::deko::AtadosFh1(*e, codigo, uso.atados, descripciones, ranuras)) {
        ++fallos[std::string("atados: ") + m];
      } else {
        ++con_atados;
        atados += uint32_t(uso.atados.size());
      }
    }
    // Every GLSL input has an element.
    uint32_t dadas = 0;
    std::array<fh1::deko::EntradaVs, 16> remapeos{};
    for (const auto& el : elementos) {
      dadas |= 1u << el.ubicacion;
      remapeos[el.ubicacion] = el.entrada;
      ++entradas;
      empaquetadas += el.entrada.empaquetado != fh1::deko::Empaquetado::kNinguno;
    }
    if (dadas != (1u << ubicaciones.size()) - 1) {
      ++sin_entrada;
      std::printf("%016llX: inputs without an element (%X given of %zu)\n", (unsigned long long)e->shader->huella, dadas,
                  ubicaciones.size());
    }
    std::string error;
    const std::string variante = fh1::deko::RemapearEntradas(glsl, remapeos, &error);
    if (!error.empty()) {
      ++fallos[error];
      continue;
    }
    // The packed decoders, which no input of this frame needs: forced on input 0 of the first program, both
    // formats, signed and not, fraction and integer, with a remap on top.
    static bool sintetico = false;
    if (!sintetico && !ubicaciones.empty()) {
      sintetico = true;
      for (int k = 0; k < 8; ++k) {
        std::array<fh1::deko::EntradaVs, 16> forzadas = remapeos;
        forzadas[0].empaquetado = k & 1 ? fh1::deko::Empaquetado::k11_11_10 : fh1::deko::Empaquetado::k10_11_11;
        forzadas[0].con_signo = k & 2;
        forzadas[0].normalizado = k & 4;
        forzadas[0].remapeo = 05210;  // x from x... as octal digits w z y x: x 0, y 1, z 2, w 1.0
        const std::string v = fh1::deko::RemapearEntradas(glsl, forzadas, &error);
        const std::string ruta = std::string(argv[5]) + "/empaquetada_" + std::to_string(k) + ".glsl";
        std::ofstream(ruta, std::ios::binary) << v;
        const std::string orden = std::string(argv[4]) + " -s vert -o " + ruta + ".dksh " + ruta + " > " + ruta + ".log 2>&1";
        if (!error.empty() || std::system(orden.c_str()) != 0) ++fallos["empaquetada: " + ruta];
        else ++compilan_empaquetadas;
      }
    }
    if (variante == glsl) continue;
    ++con_cambios;
    const std::string ruta = std::string(argv[5]) + "/vs_" + std::to_string(i) + ".glsl";
    std::ofstream(ruta, std::ios::binary) << variante;
    const std::string orden = std::string(argv[4]) + " -s vert -o " + ruta + ".dksh " + ruta + " > " + ruta + ".log 2>&1";
    if (std::system(orden.c_str()) == 0) {
      ++compilan;
    } else {
      ++fallos["uam: " + ruta + ".log"];
    }
  }
  std::printf("%u VS identified: %u inputs (%u packed), %u with inputs that change, %u of them compile; "
              "%u with inputs without an element\n",
              programas, entradas, empaquetadas, con_cambios, compilan, sin_entrada);
  std::printf("forced packed decoders: %u of 8 compile\n", compilan_empaquetadas);
  std::printf("%u VS with bound inputs, %u inputs described from the patched program\n", con_atados, atados);
  for (const auto& [m, c] : fallos) std::printf("  %u x %s\n", c, m.c_str());
  return fallos.empty() && !sin_entrada ? 0 : 1;
}
