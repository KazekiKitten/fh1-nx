// FH1-nx: host test of the version-2 shader library (tools/fh1_shader_library.py) against the GLSL package: every
// container loads, and its hash finds its GLSL with the same stage.
//
//   fh1_library_test <fh1_shaders.nfsspv> <deko3d_glsl.bin>

#include <cstdio>

#include "fh1_dk_shaders.h"
#include "nfsmw_shader_library.h"

int main(int argc, char** argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: %s <fh1_shaders.nfsspv> <deko3d_glsl.bin>\n", argv[0]);
    return 2;
  }
  nfsmw::native::BibliotecaShaders biblioteca;
  try {
    biblioteca.Cargar(std::filesystem::path(argv[1]));
  } catch (const std::exception& e) {
    std::fprintf(stderr, "library: %s\n", e.what());
    return 1;
  }
  fh1::deko::PaqueteGlsl paquete;
  std::string motivo;
  if (!paquete.Cargar(std::filesystem::path(argv[2]), motivo)) {
    std::fprintf(stderr, "package: %s\n", motivo.c_str());
    return 1;
  }
  uint32_t fallos = 0;
  for (const auto& s : biblioteca.shaders()) {
    const auto* e = paquete.Buscar(s.huella);
    if (!e || e->vertices() != s.vertices) {
      std::fprintf(stderr, "%016llX: %s\n", (unsigned long long)s.huella, e ? "different stage" : "no GLSL");
      ++fallos;
    }
    if (biblioteca.Buscar(s.original) != &s) {
      std::fprintf(stderr, "%016llX: Buscar does not find it\n", (unsigned long long)s.huella);
      ++fallos;
    }
  }
  std::printf("%zu containers, %zu in the package, %u failures\n", biblioteca.shaders().size(),
              paquete.entradas().size(), fallos);
  return fallos || biblioteca.shaders().size() != paquete.entradas().size();
}
