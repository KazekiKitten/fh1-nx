// FH1-nx: host test of nfsmw-nx's shader identification (src/renderer/nfsmw_nativo_shaders.cpp) on FH1's container
// library: the programs a frame dump loads (tools/fh1_frame_stats.py --export-loads) are found by their microcode,
// and each one found has GLSL in the package.
//
//   fh1_identify_test <fh1_shaders.nfsspv> <deko3d_glsl.bin> <loads.bin>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

#include "fh1_dk_shaders.h"
#include "nfsmw_nativo_shaders.h"
#include "nfsmw_nativo_xenos.h"
#include "nfsmw_shader_library.h"

namespace fh1::replay {
void LogLine(char level, const std::string& line) { std::fprintf(stderr, "%c %s\n", level, line.c_str()); }
}  // namespace fh1::replay

int main(int argc, char** argv) {
  if (argc != 4) {
    std::fprintf(stderr, "usage: %s <fh1_shaders.nfsspv> <deko3d_glsl.bin> <loads.bin>\n", argv[0]);
    return 2;
  }
  nfsmw::nativo::ShadersNativos shaders;
  if (!shaders.Cargar(argv[1])) {
    return 1;
  }
  fh1::deko::PaqueteGlsl paquete;
  std::string motivo;
  if (!paquete.Cargar(std::filesystem::path(argv[2]), motivo)) {
    std::fprintf(stderr, "package: %s\n", motivo.c_str());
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
  uint32_t total[2] = {}, hallados[2] = {}, sin_glsl = 0;
  std::map<std::tuple<uint32_t, uint32_t, uint32_t>, uint32_t> remapeos;  // (code, format, usage) -> elements
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t etapa = u32(), palabras = u32();
    std::vector<uint32_t> codigo(palabras);
    for (uint32_t& w : codigo) w = u32();
    ++total[etapa];
    const nfsmw::nativo::EntradaShader* e = shaders.Identificar(etapa == 0, codigo);
    if (!e) {
      std::printf("%s not identified: %u words\n", etapa ? "PS" : "VS", palabras);
      continue;
    }
    ++hallados[etapa];
    if (std::getenv("FH1_HUELLAS")) std::printf("hash %s %016llX\n", etapa ? "ps" : "vs", (unsigned long long)e->shader->huella);
    sin_glsl += !paquete.Buscar(e->shader->huella);
    // What CalcularEntrada would make of it: per element, the patched fetch writing the same register (and the same
    // components), its format and the remap from the original swizzle to the patched one.
    for (const auto& el : e->elementos) {
      const uint32_t registro = (e->microcodigo[size_t(el.instruccion) * 3] >> 12) & 0x3F;
      // The container's own swizzle (the entry's microcode has it masked: kFetchConservaFh1).
      const auto& o = e->shader->original;
      auto be = [&](size_t p) { return uint32_t(o[p]) << 24 | uint32_t(o[p + 1]) << 16 | uint32_t(o[p + 2]) << 8 | o[p + 3]; };
      const size_t cab = be(24);
      const uint32_t original = be(be(4) + be(cab) + size_t(el.instruccion) * 12 + 4) & 0xFFF;
      size_t q = SIZE_MAX;
      for (const auto& otro : e->elementos) {
        const size_t k = size_t(otro.instruccion) * 3;
        if (((codigo[k] >> 12) & 0x3F) != registro || (codigo[k] & 0x1F) != 0) continue;
        if (q == SIZE_MAX) q = k;
        if (nfsmw::nativo::MascaraEscrita(codigo[k + 1] & 0xFFF) == nfsmw::nativo::MascaraEscrita(original)) {
          q = k;
          break;
        }
      }
      if (q == SIZE_MAX) {
        ++remapeos[{~0u, 0, 0}];
        continue;
      }
      ++remapeos[{nfsmw::nativo::CodigoRemapeo(original, codigo[q + 1] & 0xFFF), (codigo[q + 1] >> 16) & 0x3F, el.uso}];
      if (std::getenv("FH1_SWIZZLES")) {
        auto sw = [](uint32_t s) {
          std::string t;
          for (int c = 0; c < 4; ++c) t += "xyzw01?_"[(s >> (c * 3)) & 7];
          return t;
        };
        const uint32_t d1 = codigo[q + 1];
        std::printf("    %-10s fmt %2u original %s patched %s signed %u integer %u rf %u exp %d\n",
                    nfsmw::nativo::NombreUso(el.uso), (d1 >> 16) & 0x3F, sw(original).c_str(), sw(d1 & 0xFFF).c_str(),
                    (d1 >> 12) & 1, (d1 >> 13) & 1, (d1 >> 14) & 1, int32_t(d1 << 2) >> 26);
      }
    }
  }
  const nfsmw::nativo::EstadisticasShaders est = shaders.Estadisticas();
  std::printf("vertex %u/%u, pixel %u/%u identified; %u of them without GLSL; %llu ambiguous, %llu with pruned exports\n",
              hallados[0], total[0], hallados[1], total[1], sin_glsl, (unsigned long long)est.ambiguos,
              (unsigned long long)est.podados);
  std::printf("vertex elements (remap, format, usage: count):\n");
  for (const auto& [k, n] : remapeos) {
    const auto [codigo, formato, uso] = k;
    if (codigo == ~0u) std::printf("  without a patched fetch: %u\n", n);
    else std::printf("  %03o fmt %2u %-10s %u\n", codigo, formato, nfsmw::nativo::NombreUso(uint8_t(uso)), n);
  }
  return 0;
}
