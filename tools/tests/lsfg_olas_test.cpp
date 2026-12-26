// FH1-nx: LSFG's dispatches in waves (fh1_dk_lsfg_olas.h) give every dispatch the texels the graph's own order gives it,
// in every phase of both networks. With a cache folder as argument (lsfg_prepare_host's output): that it still loads, and
// that one of another version is refused.
#include "renderer/fh1_dk_lsfg_olas.h"

#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/common/cache_store.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace graph = lsfg::graph;
using fh1::deko::lsfg::AccesosDe;
using fh1::deko::lsfg::Olas;
using fh1::deko::lsfg::Omitidos;
using fh1::deko::lsfg::Paso;

namespace {
int fallos = 0;
void Comprobar(bool ok, const std::string& que) {
  if (!ok) {
    std::fprintf(stderr, "FAIL: %s\n", que.c_str());
    ++fallos;
  }
}

// Every dispatch not left out once, reading what the graph's order (without those) gives it; no two dispatches between two waits touch an image one of
// them stores into; nothing is sampled through a stale texture cache.
bool MismoResultado(const graph::Graph& g, uint32_t fase, const std::vector<Paso>& pasos,
                    const std::vector<uint8_t>& omitidos) {
  const uint32_t n = uint32_t(g.dispatches.size());
  constexpr uint32_t kAntes = ~0u;
  std::vector<uint32_t> autor(g.images.size(), kAntes);
  std::vector<std::vector<uint32_t>> quiere(n);
  for (uint32_t d = 0; d < n; ++d) {
    if (omitidos[d]) continue;
    for (uint32_t i : AccesosDe(g, d, fase).lee) quiere[d].push_back(autor[i]);
    for (uint32_t i : AccesosDe(g, d, fase).escribe) autor[i] = d;
  }
  const auto final_ = autor;
  autor.assign(g.images.size(), kAntes);
  std::vector<uint8_t> vista(n), leida(g.images.size()), escrita(g.images.size()), sucia(g.images.size());
  for (const Paso& p : pasos) {
    if (omitidos[p.dispatch] || vista[p.dispatch]++) return false;
    if (p.espera) {
      std::fill(leida.begin(), leida.end(), 0);
      std::fill(escrita.begin(), escrita.end(), 0);
      if (p.invalida) std::fill(sucia.begin(), sucia.end(), 0);
    }
    const auto a = AccesosDe(g, p.dispatch, fase);
    for (size_t i = 0; i < a.lee.size(); ++i) {
      const uint32_t im = a.lee[i];
      if (escrita[im] || sucia[im] || autor[im] != quiere[p.dispatch][i]) return false;
    }
    for (uint32_t im : a.escribe) if (escrita[im] || leida[im]) return false;
    for (uint32_t im : a.lee) leida[im] = 1;
    for (uint32_t im : a.escribe) escrita[im] = sucia[im] = 1, autor[im] = p.dispatch;
  }
  return pasos.size() == size_t(std::count(omitidos.begin(), omitidos.end(), 0)) && autor == final_;
}

void Cache(const std::string& dir) {
  namespace fs = std::filesystem;
  const fs::path copia = fs::temp_directory_path() / "fh1nx_lsfg_olas_test" / "otra_version";
  fs::remove_all(copia);
  fs::create_directories(copia);
  fs::copy(dir, copia, fs::copy_options::recursive);
  // The runtime reads, then accepts (FrameGen): another version must stop at one of the two.
  const auto vale = [](const std::string& carpeta) {
    lsfg::cache::Loaded c;
    lsfg::backend::Plan plan;
    lsfg::backend::Rejection por;
    return lsfg::succeeded(lsfg::cache::read(carpeta.c_str(), c)) &&
           lsfg::backend::accept(c, {.config = c.graph.config, .output = {1280, 720}, .memory_budget_bytes = 128u << 20},
                                 plan, por);
  };
  Comprobar(vale(dir), dir + ": accepted at 1280x720");
  using H = lsfg::cache::ManifestHeader;
  for (size_t campo : {offsetof(H, abi_version), offsetof(H, extractor_version), offsetof(H, graph_version),
                       offsetof(H, backend_abi_version)}) {
    fs::copy_file(fs::path(dir) / "manifest.bin", copia / "manifest.bin", fs::copy_options::overwrite_existing);
    std::fstream f(copia / "manifest.bin", std::ios::in | std::ios::out | std::ios::binary);
    f.seekg(std::streamoff(campo));
    const char b = char(f.get() + 1);
    f.seekp(std::streamoff(campo));
    f.put(b);
    f.close();
    Comprobar(!vale(copia.string()), dir + ": another version is refused");
  }
}
}  // namespace

int main(int argc, char** argv) {
  for (const bool rendimiento : {true, false}) {
    for (const uint32_t flujo : {1u, 2u, 4u}) {
      graph::Config config;
      config.performance = rendimiento;
      config.generated_frames = 1;
      config.flow_denominator = flujo;
      graph::Graph g;
      lsfg::backend::Schedule s;
      const std::string nombre = std::string(rendimiento ? "performance" : "quality") + " 1/" + std::to_string(flujo);
      if (!lsfg::succeeded(graph::build(config, g)) || !lsfg::succeeded(lsfg::backend::schedule(g, s))) {
        Comprobar(false, nombre + ": no graph");
        continue;
      }
      Comprobar(s.cycle && s.cycle % graph::history_image_count == 0, nombre + ": the sources' turns match the history's");
      // With everything, then as the game runs it.
      for (const bool todo : {true, false}) {
        const auto fuera = todo ? std::vector<uint8_t>(g.dispatches.size()) : Omitidos(g, flujo);
        size_t esperas = 0, pasos_n = 0;
        for (uint32_t fase = 0; fase < s.cycle; ++fase) {
          auto pasos = Olas(g, fase, fuera);
          pasos_n = pasos.size();
          Comprobar(MismoResultado(g, fase, pasos, fuera), nombre + ": the graph's result");
          Comprobar(!pasos[0].espera, nombre + ": no wait before the first");
          esperas = std::max<size_t>(esperas, std::count_if(pasos.begin(), pasos.end(), [](auto& p) { return p.espera; }));
          // The check itself notices a missing wait, wherever it is.
          for (Paso& p : pasos) {
            if (!p.espera) continue;
            const Paso antes = p;
            p.espera = p.invalida = false;
            Comprobar(!MismoResultado(g, fase, pasos, fuera), nombre + ": a missing wait went unnoticed");
            p = antes;
          }
        }
        std::printf("%-16s %zu of %zu dispatches, cycle %u, warm-up %u: %zu waits\n", nombre.c_str(), pasos_n,
                    g.dispatches.size(), s.cycle, s.warmup_frames, esperas);
        const uint32_t niveles = flujo == 4 ? 3 : flujo == 2 ? 4 : 5;
        Comprobar(pasos_n == (todo ? 100 : 6 + 9 * niveles), nombre + ": the dispatches kept");
        Comprobar(!todo || esperas == 41, nombre + ": 41 waits");
      }
      // Nothing kept reads what only a dispatch left out writes, but the coarsest kept level's start (zero).
      const auto fuera = Omitidos(g, flujo);
      std::vector<uint8_t> escrita(g.images.size(), 1);
      for (uint32_t d = 0; d < fuera.size(); ++d)
        for (uint32_t fase = 0; fuera[d] && fase < s.cycle; ++fase)
          for (uint32_t i : AccesosDe(g, d, fase).escribe) escrita[i] = 0;
      std::vector<uint32_t> huecos;
      for (uint32_t d = 0; d < fuera.size(); ++d)
        for (uint32_t i : AccesosDe(g, d, 0).lee)
          if (!fuera[d] && !escrita[i] && std::find(huecos.begin(), huecos.end(), i) == huecos.end()) huecos.push_back(i);
      Comprobar(huecos.size() == 1, nombre + ": one image left at zero");
    }
  }
  for (int i = 1; i < argc; ++i) Cache(argv[i]);
  if (fallos) return 1;
  std::puts("lsfg_olas_test: all passed");
}
