// Host unit tests for src/renderer/fh1_dk_oclusion.h (asynchronous deko3d occlusion queries).
#include "fh1_dk_oclusion.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace fh1::nativo;

namespace {

void EscribirReporte(std::vector<uint8_t>& buf, uint32_t idx, uint64_t samples, uint64_t ts = 0x12345678ull) {
  std::memcpy(buf.data() + size_t(idx) * 16, &samples, sizeof(samples));
  std::memcpy(buf.data() + size_t(idx) * 16 + 8, &ts, sizeof(ts));
}

struct GuestSampleCounts {
  uint32_t Total_A = 0;
  uint32_t Total_B = 0;
  uint32_t ZFail_A = 0;
  uint32_t ZFail_B = 0;
  uint32_t ZPass_A = 0;
  uint32_t ZPass_B = 0;
  uint32_t StencilFail_A = 0;
  uint32_t StencilFail_B = 0;
};
static_assert(sizeof(GuestSampleCounts) == 32);

struct GuestTileSlot {
  GuestSampleCounts end_counts;    // +0x00
  GuestSampleCounts begin_counts;  // +0x20
};
static_assert(sizeof(GuestTileSlot) == 64);

void TestClasificacionZpd() {
  const uint32_t slot0 = 0x1A200000u;
  const uint32_t slot1 = 0x1A200040u;
  const uint32_t slot2 = 0x1A200080u;

  assert(ClasificarZpd(slot0 + 0x20u, false) == AccionZpd::kInicio);
  assert(ClasificarZpd(slot0 + 0x00u, false) == AccionZpd::kFin);
  assert(BaseSlotZpd(slot0 + 0x20u) == slot0);
  assert(BaseSlotZpd(slot0 + 0x00u) == slot0);

  assert(ClasificarZpd(slot1 + 0x20u, true) == AccionZpd::kMosaicoPosterior);
  assert(ClasificarZpd(slot1 + 0x00u, true) == AccionZpd::kMosaicoPosterior);
  assert(ClasificarZpd(slot2 + 0x20u, true) == AccionZpd::kMosaicoPosterior);
  assert(ClasificarZpd(slot2 + 0x00u, true) == AccionZpd::kMosaicoPosterior);
}

void TestEscaladoMuestras() {
  // 4x guest MSAA (bits 16..17 = 2) on 1x host, 1.0x DR -> factor 4.0
  const uint32_t surf_4x = 2u << 16;
  const uint32_t surf_2x = 1u << 16;
  const uint32_t surf_1x = 0u;

  const float f_4x_1x = FactorEscalaOclusion(surf_4x, 1, 1.0f);
  assert(EscalarMuestrasOclusion(0, f_4x_1x) == 0);
  assert(EscalarMuestrasOclusion(25, f_4x_1x) == 100);

  // 4x guest MSAA on 1x host at 0.75 DR (area = 0.5625) -> 4 / 0.5625 = 7.111...
  const float f_4x_dr75 = FactorEscalaOclusion(surf_4x, 1, 0.75f);
  assert(EscalarMuestrasOclusion(0, f_4x_dr75) == 0);
  assert(EscalarMuestrasOclusion(9, f_4x_dr75) == 64);

  // 4x guest MSAA on 4x host at 1.0x DR -> factor 1.0
  const float f_4x_4x = FactorEscalaOclusion(surf_4x, 4, 1.0f);
  assert(EscalarMuestrasOclusion(42, f_4x_4x) == 42);

  // 2x guest MSAA on 2x host at 1.0x DR -> factor 1.0
  assert(EscalarMuestrasOclusion(17, FactorEscalaOclusion(surf_2x, 2, 1.0f)) == 17);

  // Tiny non-zero count never rounds down to 0 (e.g. 1x guest on 4x host -> 0.25 -> clamps to 1)
  const float f_1x_4x = FactorEscalaOclusion(surf_1x, 4, 1.0f);
  assert(EscalarMuestrasOclusion(1, f_1x_4x) == 1);
  assert(EscalarMuestrasOclusion(0, f_1x_4x) == 0);

  // Saturation to UINT32_MAX
  assert(EscalarMuestrasOclusion(0xFFFFFFFFull, 4.0f) == UINT32_MAX);
}

void TestCicloBasicoYMultiTile() {
  constexpr uint32_t kRanuras = 3;
  constexpr uint32_t kReportes = 16;
  EstadoOclusionDk<kRanuras, kReportes> oc;
  std::array<std::vector<uint8_t>, kRanuras> bufs;
  for (auto& b : bufs) b.assign(kReportes * 16, 0);

  const uint32_t q_vis = 0x10000000u;
  const uint32_t q_occ = 0x10000100u;

  // Frame 0 (slot 0): cold start returns false/0; GPU records spans
  uint32_t i0 = 0, i1 = 0;
  oc.IniciarConsulta(q_vis);
  assert(oc.AbrirTramo(0, i0));
  oc.RegistrarEscala(FactorEscalaOclusion(2u << 16, 1, 1.0f));  // 4x guest on 1x host
  assert(oc.CerrarTramo(true, i1));
  assert(i0 == 0 && i1 == 1);
  uint64_t m = 999;
  assert(!oc.ConsultarResultado(q_vis, m) && m == 0);

  oc.IniciarConsulta(q_occ);
  assert(oc.AbrirTramo(0, i0));
  oc.RegistrarEscala(FactorEscalaOclusion(2u << 16, 1, 1.0f));
  assert(oc.CerrarTramo(true, i1));
  assert(i0 == 2 && i1 == 3);
  assert(!oc.ConsultarResultado(q_occ, m) && m == 0);

  // GPU finishes slot 0: q_vis passed 30 host samples (120 guest), q_occ passed 0
  EscribirReporte(bufs[0], 0, 1000);
  EscribirReporte(bufs[0], 1, 1030);
  EscribirReporte(bufs[0], 2, 1030);
  EscribirReporte(bufs[0], 3, 1030);
  assert(oc.TienePendientesEnRanura(0));
  oc.LeerRanura(0, bufs[0].data());
  assert(!oc.TienePendientesEnRanura(0));

  // Simulate 3-tile D3D9 GetData for q_vis and q_occ on Frame 1
  auto simular_3tiles = [&](uint32_t base_tile0) -> uint32_t {
    GuestTileSlot tiles[3]{};
    // D3D9 END writes sentinel 0xFFFFFEED (bswapped in guest memory) on last tile END
    constexpr uint32_t kSentinel = 0xEDFEFFFFu;
    tiles[2].end_counts.ZPass_A = kSentinel;
    tiles[2].end_counts.ZPass_B = kSentinel;

    for (uint32_t t = 0; t < 3; ++t) {
      const bool later = (t != 0);
      const uint32_t addr_begin = base_tile0 + t * 64u + 0x20u;
      const uint32_t addr_end = base_tile0 + t * 64u + 0x00u;

      // BEGIN
      if (ClasificarZpd(addr_begin, later) == AccionZpd::kInicio) {
        tiles[t].begin_counts = GuestSampleCounts{};
        oc.IniciarConsulta(BaseSlotZpd(addr_begin));
        assert(oc.AbrirTramo(1, i0));
      } else {
        tiles[t].begin_counts = GuestSampleCounts{};
      }

      // END
      if (ClasificarZpd(addr_end, later) == AccionZpd::kFin) {
        assert(oc.CerrarTramo(true, i1));
        uint64_t muestras = 0;
        const bool ok = oc.ConsultarResultado(BaseSlotZpd(addr_end), muestras);
        assert(ok);
        tiles[t].end_counts = GuestSampleCounts{};
        tiles[t].end_counts.ZPass_A = uint32_t(muestras);
        tiles[t].end_counts.Total_A = uint32_t(muestras);
      } else {
        tiles[t].end_counts = GuestSampleCounts{};
      }
    }

    // D3D9 GetData checks sentinel on last tile is cleared and sums all 3 tiles
    assert(tiles[2].end_counts.ZPass_A != kSentinel);
    assert(tiles[2].end_counts.ZPass_B != kSentinel);
    uint32_t sum = 0;
    for (uint32_t t = 0; t < 3; ++t) {
      sum += (tiles[t].end_counts.ZPass_A + tiles[t].end_counts.ZPass_B) -
             (tiles[t].begin_counts.ZPass_A + tiles[t].begin_counts.ZPass_B);
    }
    return sum;
  };

  assert(simular_3tiles(q_vis) == 120u);
  assert(simular_3tiles(q_occ) == 0u);
}

void TestTramoEntreRanuras() {
  constexpr uint32_t kRanuras = 3;
  constexpr uint32_t kReportes = 16;
  EstadoOclusionDk<kRanuras, kReportes> oc;
  std::array<std::vector<uint8_t>, kRanuras> bufs;
  for (auto& b : bufs) b.assign(kReportes * 16, 0);

  const uint32_t q = 0x20000000u;
  uint32_t idx = 0;

  // Open in slot 0, split across slot 0 -> slot 1, finish in slot 1
  oc.IniciarConsulta(q);
  assert(oc.AbrirTramo(0, idx) && idx == 0);
  oc.RegistrarEscala(2.0f);
  assert(oc.CerrarTramo(false, idx) && idx == 1);
  assert(oc.Abierta() && !oc.TramoAbierto());

  assert(oc.AbrirTramo(1, idx) && idx == 0);
  assert(oc.CerrarTramo(true, idx) && idx == 1);
  assert(!oc.Abierta() && !oc.TramoAbierto());

  // Retire slot 0 first: partial result (15 * 2 = 30) must NOT publish yet
  EscribirReporte(bufs[0], 0, 500);
  EscribirReporte(bufs[0], 1, 515);
  oc.LeerRanura(0, bufs[0].data());
  uint64_t m = 77;
  assert(!oc.ConsultarResultado(q, m) && m == 0);

  // Retire slot 1: second part (20 * 2 = 40) combines -> 70 published!
  EscribirReporte(bufs[1], 0, 600);
  EscribirReporte(bufs[1], 1, 620);
  oc.LeerRanura(1, bufs[1].data());
  assert(oc.ConsultarResultado(q, m) && m == 70);
}

void TestCapacidadYDesborde() {
  constexpr uint32_t kRanuras = 3;
  constexpr uint32_t kReportes = 4;  // room for 2 spans only
  EstadoOclusionDk<kRanuras, kReportes> oc;
  std::vector<uint8_t> buf(kReportes * 16, 0);

  uint32_t idx = 0;
  // Span 1 & Span 2 fit
  oc.IniciarConsulta(0x30000000u);
  assert(oc.AbrirTramo(0, idx) && idx == 0);
  assert(oc.CerrarTramo(true, idx) && idx == 1);

  oc.IniciarConsulta(0x30000040u);
  assert(oc.AbrirTramo(0, idx) && idx == 2);
  assert(oc.CerrarTramo(true, idx) && idx == 3);

  // Span 3 exceeds capacity -> returns false, increments sin_espacio, no OOB
  oc.IniciarConsulta(0x30000080u);
  assert(!oc.AbrirTramo(0, idx));
  assert(!oc.CerrarTramo(true, idx));

  // Counter wrap / underflow safety (end < begin -> 0)
  EscribirReporte(buf, 0, 500);
  EscribirReporte(buf, 1, 400);  // fin < inicio
  EscribirReporte(buf, 2, 100);
  EscribirReporte(buf, 3, 150);
  oc.LeerRanura(0, buf.data());

  uint64_t m = 99;
  assert(oc.ConsultarResultado(0x30000000u, m) && m == 0);
  assert(oc.ConsultarResultado(0x30000040u, m) && m == 50);

  uint64_t stats[5]{};
  oc.EstadisticasArray(stats);
  assert(stats[0] == 2);   // tramos_contados
  assert(stats[1] == 1);   // tramos_sin_espacio
  assert(stats[2] == 2);   // consultas_publicadas
  assert(stats[3] == 50);  // muestras_publicadas
  assert(stats[4] == 50);  // max_muestras
}

void TestPausaEnMismaRanura() {
  constexpr uint32_t kRanuras = 3;
  constexpr uint32_t kReportes = 16;
  EstadoOclusionDk<kRanuras, kReportes> oc;
  std::vector<uint8_t> buf(kReportes * 16, 0);

  const uint32_t q = 0x40000000u;
  uint32_t idx = 0;

  // Query starts, internal Copiar3D pauses/resumes in the same slot, then query draws 12 samples and closes.
  oc.IniciarConsulta(q);
  assert(oc.AbrirTramo(0, idx) && idx == 0);
  // Internal Copiar3D pauses span before its fullscreen draw (0 guest draws before it)
  assert(oc.CerrarTramo(false, idx) && idx == 1);
  // Internal Copiar3D adds 921600 samples to the HW counter while paused
  // Internal Copiar3D resumes span after its fullscreen draw
  assert(oc.AbrirTramo(0, idx) && idx == 2);
  oc.RegistrarEscala(4.0f);
  assert(oc.CerrarTramo(true, idx) && idx == 3);

  EscribirReporte(buf, 0, 10000);
  EscribirReporte(buf, 1, 10000);
  EscribirReporte(buf, 2, 10000 + 921600);
  EscribirReporte(buf, 3, 10000 + 921600 + 12);
  oc.LeerRanura(0, buf.data());

  uint64_t m = 0;
  assert(oc.ConsultarResultado(q, m) && m == 48);  // 12 * 4 = 48 (921600 completely excluded!)
}

}  // namespace

int main() {
  TestClasificacionZpd();
  TestEscaladoMuestras();
  TestCicloBasicoYMultiTile();
  TestTramoEntreRanuras();
  TestCapacidadYDesborde();
  TestPausaEnMismaRanura();
  std::printf("oclusion_dk_test: all assertions passed\n");
  return 0;
}
