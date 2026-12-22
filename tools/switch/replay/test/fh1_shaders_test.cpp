// FH1-nx: host test of src/renderer/fh1_dk_shaders.cpp against the GLSL the package was made from.
//
//   fh1_shaders_test <deko3d_glsl.bin> <glsl_opt directory>
//
// Every file is in the package with the same text and boolean mask, and a variant puts its defines after #version.

#include "fh1_dk_shaders.h"

#include <cstdio>
#include <bit>
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>

namespace fs = std::filesystem;
using namespace fh1::deko;

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: %s <deko3d_glsl.bin> <glsl_opt>\n", argv[0]);
    return 2;
  }
  PaqueteGlsl paquete;
  std::string motivo;
  if (!paquete.Cargar(fs::path(argv[1]), motivo)) {
    std::fprintf(stderr, "package: %s\n", motivo.c_str());
    return 1;
  }
  const std::regex nombre(R"((vs|ps)_([0-9A-F]{16})\.glsl)");
  uint32_t archivos = 0, fallos = 0, repetidas = 0, variantes = 0, con_texturas = 0, con_ventana = 0, con_atados = 0, con_ranuras = 0;
  std::map<uint32_t, uint32_t> ids;
  for (const auto& f : fs::directory_iterator(argv[2])) {
    std::smatch m;
    const std::string n = f.path().filename().string();
    if (!std::regex_match(n, m, nombre)) {
      continue;
    }
    ++archivos;
    std::ifstream in(f.path(), std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string texto = ss.str();
    // PaqueteGlsl::Glsl corrects the packaged text as it reads it.
    m[1] == "vs" ? CorregirVfetchMiniSobrescrito(texto) : CorregirIndiceCuboEnBucle(texto);
    const PaqueteGlsl::Entrada* e = paquete.Buscar(std::stoull(m[2].str(), nullptr, 16));
    // The package adds a "// fh1-bound=" line to vertex shaders with bound inputs (tools/deko3d_shader_package.py).
    std::string empaquetado = e ? paquete.Glsl(*e) : std::string();
    if (const size_t a = empaquetado.find("\n// fh1-bound="); a != std::string::npos) {
      empaquetado.erase(a + 1, empaquetado.find('\n', a + 1) - a);
    }
    if (!e || e->vertices() != (m[1] == "vs") || empaquetado != texto) {
      std::fprintf(stderr, "%s: %s\n", n.c_str(), e ? "different text or stage" : "not in the package");
      ++fallos;
      continue;
    }
    const auto declaradas = ConstantesDeclaradas(texto);
    size_t defines = 0;
    for (size_t p = 0; (p = texto.find("#define SPIRV_CROSS_CONSTANT_ID_", p)) != std::string::npos; ++p) {
      ++defines;
    }
    repetidas += defines != declaradas.size();
    uint32_t mascara[8] = {};
    for (const auto& d : declaradas) {
      ++ids[d.id];
      if (d.id >= kConstanteBooleanos && d.id < kConstanteBooleanos + 256) {
        mascara[(d.id - kConstanteBooleanos) / 32] |= 1u << ((d.id - kConstanteBooleanos) % 32);
      }
    }
    if (std::memcmp(mascara, e->booleanos, sizeof(mascara)) != 0) {
      std::fprintf(stderr, "%s: different boolean mask\n", n.c_str());
      ++fallos;
    }
    // Every declared constant at default + 1 (and one undeclared id): one define per declared constant, after line 1.
    std::vector<ConstanteEspecializacion> valores{{77777, 1}};
    for (const auto& d : declaradas) {
      valores.push_back({d.id, d.valor + 1});
    }
    uint64_t clave = 0;
    const std::string v = Variante(texto, declaradas, valores, &clave);
    const size_t nl = texto.find('\n');
    std::string esperado;
    for (const auto& d : declaradas) {
      esperado += "#define SPIRV_CROSS_CONSTANT_ID_" + std::to_string(d.id) + " " + std::to_string(d.valor + 1) + "u\n";
    }
    if (v != texto.substr(0, nl + 1) + esperado + texto.substr(nl + 1) || clave != Fnv1a64(v) ||
        Variante(texto, declaradas, {}) != texto) {
      std::fprintf(stderr, "%s: malformed variant\n", n.c_str());
      ++fallos;
    }
    variantes += !esperado.empty();
    // LeerUso: vin= lists every vertex input; texb covers every texture binding declared (dk_tex_b<k>).
    UsoShader uso;
    if (!LeerUso(paquete.Glsl(*e), uso)) {
      std::fprintf(stderr, "%s: no banjo-dk line\n", n.c_str());
      ++fallos;
    } else {
      const bool vs = m[1] == "vs";
      if (vs && uso.entradas.size() != size_t(std::popcount(uso.lee))) {
        std::fprintf(stderr, "%s: vin with %zu inputs, %d declared\n", n.c_str(), uso.entradas.size(),
                     std::popcount(uso.lee));
        ++fallos;
      }
      uint32_t declaradas_tex = 0;
      for (size_t q = 0; (q = texto.find(" dk_tex_b", q)) != std::string::npos; ++q) {
        declaradas_tex = std::max(declaradas_tex, uint32_t(std::stoul(texto.substr(q + 9, 3))) + 1);
      }
      if (declaradas_tex > uso.texturas.size()) {
        std::fprintf(stderr, "%s: texb with %zu, declared up to %u\n", n.c_str(), uso.texturas.size(), declaradas_tex);
        ++fallos;
      }
      con_texturas += !uso.texturas.empty();
      con_ventana += (uso.ssbos >> 15) & 1;
      con_atados += uso.lee_atados;
      if (uso.lee_atados && uso.atados.empty()) {
        std::fprintf(stderr, "%s: vfetchBound without an fh1-bound line\n", n.c_str());
        ++fallos;
      }
      con_ranuras += (uso.ranuras_fetch[0] | uso.ranuras_fetch[1] | uso.ranuras_fetch[2]) != 0;
      // Every window shader names a slot, by literal index or through a bound description.
      if (((uso.ssbos >> 15) & 1) && !uso.lee_atados && !(uso.ranuras_fetch[0] | uso.ranuras_fetch[1] | uso.ranuras_fetch[2])) {
        std::fprintf(stderr, "%s: memory window without slots\n", n.c_str());
        ++fallos;
      }
    }
  }
  std::printf("%u files, %zu in the package, %u failures, %u with a constant defined more than once, %u variants\n",
              archivos, paquete.entradas().size(), fallos, repetidas, variantes);
  std::printf("%u with textures, %u with the memory window (SSBO 15): %u name slots, %u read bound descriptions\n",
              con_texturas, con_ventana, con_ranuras, con_atados);
  std::printf("declared constants (id: shaders):");
  for (const auto& [id, n] : ids) {
    if (id < kConstanteBooleanos) std::printf(" %u:%u", id, n);
  }
  std::printf("\n");
  return fallos || archivos != paquete.entradas().size();
}
