// FH1-nx: host test of the replay's walker (tools/switch/replay/source/anillo.cpp) on a frame dump, with a renderer
// that only counts what it is handed: draws (by EDRAM mode and first tile), copies, swaps.
//
//   fh1_anillo_test <frame.fh1frame> <fh1_shaders.nfsspv> [0: tiles as the GPU draws them]

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "anillo.h"
#include "nfsmw_nativo_destinos.h"
#include "nfsmw_nativo_shaders.h"
#include "volcado.h"

namespace fh1::replay {
void LogLine(char, const std::string&) {}
}  // namespace fh1::replay

namespace {

class Contador final : public nfsmw::nativo::DestinosNativos {
 public:
  uint64_t dibujos = 0, solo_profundidad = 0, primer_mosaico = 0, copias = 0, swaps = 0;
  bool Copiar(const nfsmw::nativo::RegistrosCopia&) override { return ++copias, true; }
  bool Presentar(rex::ui::Presenter*, const nfsmw::nativo::TexturaSwap&, uint32_t, uint32_t) override {
    return ++swaps, true;
  }
  bool Dibujar(const nfsmw::nativo::PeticionDibujo& p) override {
    ++dibujos;
    solo_profundidad += (p.registros[0x2208] & 7) == 5;
    primer_mosaico += p.primer_mosaico;
    return true;
  }
  void RampaGamma(const std::array<std::array<uint16_t, 3>, 256>&) override {}
  void EmpezarOclusion(uint32_t) override {}
  bool TerminarOclusion(uint32_t, uint64_t&) override { return false; }
  void EstadisticasOclusion(uint64_t[5]) const override {}
  nfsmw::nativo::EstadisticasDibujos EstadisticasDeDibujos() const override { return {}; }
  void EsperarSubidas() override {}
  uint64_t CopiasProfundidad() const override { return 0; }
  uint64_t BorradosProfundidad() const override { return 0; }
  void Estadisticas(uint64_t&, uint64_t&, uint64_t&, uint64_t&) const override {}
  void TiempoGpu(uint64_t&, uint64_t&) const override {}
  uint64_t MarcaGpuFinalNs() const override { return 0; }
  uint64_t TrabajosMarcasPrecisas() const override { return 0; }
  void EsperasGpu(uint64_t&, uint64_t&) const override {}
  void DuracionTrabajosGpu(uint64_t&, uint64_t&) const override {}
  void CosteGrabar(uint64_t[6]) const override {}
  void TiempoGpuPorCategoria(std::array<uint64_t, nfsmw::nativo::kGpuCategorias>&) const override {}
  void EstadisticasPipeline(std::array<uint64_t, nfsmw::nativo::kGpuCategorias>&,
                            std::array<uint64_t, nfsmw::nativo::kGpuCategorias>&,
                            std::array<uint64_t, nfsmw::nativo::kGpuCategorias>&) const override {}
  void CopiasPorTamano(std::array<uint64_t, 4>&, std::array<uint64_t, 4>&) const override {}
  void EstadisticasPorShader(std::vector<uint64_t>&, std::vector<uint64_t>&, uint64_t&) const override {}
  void IntervalosEntreSwaps(std::array<uint64_t, nfsmw::nativo::kCubetasSwap>&, uint64_t&, double&) const override {}
  void CostePresentar(uint64_t[12]) const override {}
};

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <frame.fh1frame> <fh1_shaders.nfsspv> [0]\n", argv[0]);
    return 2;
  }
  fh1::replay::Volcado volcado;
  std::string motivo;
  if (!volcado.Cargar(argv[1], motivo)) {
    std::fprintf(stderr, "%s\n", motivo.c_str());
    return 1;
  }
  nfsmw::nativo::ShadersNativos shaders;
  if (!shaders.Cargar(argv[2])) return 1;
  std::unique_ptr<uint8_t[]> memoria(new uint8_t[512u << 20]());
  for (const auto& b : volcado.bloques) {
    std::memcpy(memoria.get() + (b.direccion & 0x1FFFFFFF), volcado.datos.data() + b.desplazamiento, b.bytes);
  }
  Contador destinos;
  const uint32_t alto = argc > 3 ? uint32_t(std::atoi(argv[3])) : 720;
  fh1::replay::Anillo anillo(volcado, shaders, destinos, memoria.get(), alto);
  for (int vuelta = 0; vuelta < 2; ++vuelta) {
    destinos = Contador{};
    const fh1::replay::CuentasAnillo c = anillo.Reproducir();
    std::printf("run %d (%s): %llu packets; to the renderer %llu draws (%llu depth only, %llu in the first "
                "tile's pass), %llu copies, %llu swaps; predicated out %llu, later tiles skipped %llu, no VS %llu, no "
                "PS %llu, loads not identified %llu, BIN opcodes %llu\n",
                vuelta, alto ? "untiled" : "tiled", (unsigned long long)c.paquetes,
                (unsigned long long)destinos.dibujos, (unsigned long long)destinos.solo_profundidad,
                (unsigned long long)destinos.primer_mosaico, (unsigned long long)destinos.copias,
                (unsigned long long)destinos.swaps, (unsigned long long)c.predicados_fuera,
                (unsigned long long)c.mosaicos_saltados, (unsigned long long)c.sin_vs, (unsigned long long)c.sin_ps,
                (unsigned long long)c.cargas_sin_identificar, (unsigned long long)c.opcodes_desconocidos);
  }
  return 0;
}
