#pragma once
// FH1-nx - asynchronous occlusion query state for deko3d (DkCounter_SamplesPassed).
// Pure C++ (no deko3d headers) so the state machine, ZPD classification, cross-slot accumulation,
// capacity guards, and MSAA/DR sample scaling can be unit-tested on the host.

#include <array>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace fh1::nativo {

enum class AccionZpd : uint8_t {
  kInicio = 0,           // Tile 0 / untiled BEGIN ((addr & 0x20u) != 0)
  kFin = 1,              // Tile 0 / untiled END   ((addr & 0x20u) == 0)
  kMosaicoPosterior = 2  // Later tile (Tile 1 / Tile 2) skipped under untiling: zero guest struct only
};

// Xbox 360 D3D9 allocates 64-byte slots per tile per IDirect3DQuery9:
// BEGIN writes RB_SAMPLE_COUNT_ADDR = slot + 0x20, END writes slot + 0x00.
// Under untiling, Tile 0 draws the entire frame while later tiles skip draws and only need their
// guest sample_counts zeroed (clearing the 0xFFFFFEED sentinel on the final tile's END).
inline AccionZpd ClasificarZpd(uint32_t sample_count_addr, bool later_tile) noexcept {
  if (later_tile) {
    return AccionZpd::kMosaicoPosterior;
  }
  return (sample_count_addr & 0x20u) != 0 ? AccionZpd::kInicio : AccionZpd::kFin;
}

inline uint32_t BaseSlotZpd(uint32_t sample_count_addr) noexcept {
  return sample_count_addr & ~0x3Fu;
}

// Convert host Maxwell ZPASS_PIXEL_CNT64 samples back to Xbox 360 Xenos ZPass sample units:
// 0 stays 0 (occluded), any non-zero count stays >= 1 (visible), saturated to UINT32_MAX.
inline uint64_t EscalarMuestrasOclusion(uint64_t crudas, float factor) noexcept {
  if (crudas == 0) {
    return 0;
  }
  if (factor <= 0.0f) {
    return crudas > UINT32_MAX ? UINT32_MAX : crudas;
  }
  const double escaladas = double(crudas) * double(factor);
  if (escaladas >= double(UINT32_MAX)) {
    return UINT32_MAX;
  }
  const uint64_t redondeadas = uint64_t(escaladas + 0.5);
  return redondeadas > 0 ? redondeadas : 1;
}

// Computes the sample scaling factor from host (muestras_host, pase_escala) back to guest MSAA.
inline float FactorEscalaOclusion(uint32_t rb_surface_info, uint32_t muestras_host, float pase_escala) noexcept {
  const uint32_t bits_msaa = (rb_surface_info >> 16) & 0x3u;
  const uint32_t muestras_guest = bits_msaa == 2 ? 4u : (bits_msaa == 1 ? 2u : 1u);
  const float host = float(muestras_host > 0 ? muestras_host : 1u);
  const float area = pase_escala * pase_escala;
  const float denom = area > 0.0625f ? area : 0.0625f;
  return (float(muestras_guest) / host) / denom;
}

template <uint32_t kRanuras, uint32_t kReportesPorRanura>
class EstadoOclusionDk {
 public:
  static_assert(kRanuras > 0, "kRanuras must be > 0");
  static_assert(kReportesPorRanura >= 2 && (kReportesPorRanura % 2) == 0,
                "kReportesPorRanura must be even and >= 2");

  static constexpr size_t kMaxResultados = 4096;
  static constexpr size_t kMaxEnCurso = 64;

  struct Tramo {
    uint32_t base = 0;
    uint64_t secuencia = 0;
    uint16_t idx_inicio = 0;
    uint16_t idx_fin = 0;
    float factor_escala = 1.0f;
    bool es_final = false;
  };

  struct Acumulado {
    uint64_t secuencia = 0;
    uint64_t muestras = 0;
  };

  struct Estadisticas {
    uint64_t tramos_contados = 0;      // [0] spans counted on the host
    uint64_t tramos_sin_espacio = 0;   // [1] spans dropped for lack of report room in the slot
    uint64_t consultas_publicadas = 0; // [2] published queries returned to the guest
    uint64_t muestras_publicadas = 0;  // [3] sum of published samples
    uint64_t max_muestras = 0;         // [4] maximum single query published
  };

  bool Abierta() const noexcept { return consulta_abierta_; }
  bool TramoAbierto() const noexcept { return tramo_abierto_; }
  uint32_t BaseAbierta() const noexcept { return base_abierta_; }
  uint32_t UsadosEnRanura(uint32_t ranura) const noexcept { return usados_[ranura % kRanuras]; }
  bool TienePendientesEnRanura(uint32_t ranura) const noexcept { return !tramos_[ranura % kRanuras].empty(); }

  // Starts a new query for `base` (caller must close any previously open segment first if Abierta()).
  void IniciarConsulta(uint32_t base) noexcept {
    consulta_abierta_ = true;
    base_abierta_ = base;
    secuencia_abierta_ = ++secuencia_siguiente_;
    factor_abierto_ = 1.0f;
    tramo_abierto_ = false;
  }

  // Opens a GPU counter span in `ranura`. Returns true and writes the report index [0..kReportesPorRanura-2]
  // to `idx_inicio_out` if there is room for both begin and end reports; false if the slot is full.
  bool AbrirTramo(uint32_t ranura, uint32_t& idx_inicio_out) noexcept {
    if (!consulta_abierta_ || tramo_abierto_) {
      return false;
    }
    const uint32_t r = ranura % kRanuras;
    if (usados_[r] + 2 > kReportesPorRanura) {
      ++stats_.tramos_sin_espacio;
      return false;
    }
    idx_inicio_out = usados_[r];
    usados_[r] += 2;
    ranura_tramo_ = r;
    idx_inicio_tramo_ = uint16_t(idx_inicio_out);
    idx_fin_tramo_ = uint16_t(idx_inicio_out + 1);
    tramo_abierto_ = true;
    return true;
  }

  // Records the effective sample scaling factor for draws inside the currently open query.
  void RegistrarEscala(float factor) noexcept {
    if (consulta_abierta_ && factor > 0.0f) {
      factor_abierto_ = factor;
    }
  }

  // Closes the active GPU counter span in the current slot. If a span was open, writes its end
  // report index to `idx_fin_out`, appends the Tramo to the slot, and returns true.
  // If `es_final` is true, also closes the logical query itself.
  bool CerrarTramo(bool es_final, uint32_t& idx_fin_out) {
    bool habia_tramo = false;
    if (tramo_abierto_) {
      idx_fin_out = idx_fin_tramo_;
      tramos_[ranura_tramo_].push_back(
          Tramo{base_abierta_, secuencia_abierta_, idx_inicio_tramo_, idx_fin_tramo_, factor_abierto_, es_final});
      ++stats_.tramos_contados;
      tramo_abierto_ = false;
      habia_tramo = true;
    }
    if (es_final) {
      consulta_abierta_ = false;
    }
    return habia_tramo;
  }

  // Reads all completed spans recorded for `ranura` from its 16-byte-per-report GPU buffer
  // (counter uint64_t at offset +0 of each 16-byte report). Called once the slot's fence has retired.
  void LeerRanura(uint32_t ranura, const uint8_t* reportes_ranura_cpu) {
    const uint32_t r = ranura % kRanuras;
    std::vector<Tramo>& lista = tramos_[r];
    if (!lista.empty() && reportes_ranura_cpu) {
      auto leer_valor = [&](uint32_t idx) noexcept -> uint64_t {
        uint64_t v = 0;
        std::memcpy(&v, reportes_ranura_cpu + size_t(idx) * 16, sizeof(v));
        return v;
      };
      for (const Tramo& t : lista) {
        const uint64_t inicio = leer_valor(t.idx_inicio);
        const uint64_t fin = leer_valor(t.idx_fin);
        const uint64_t delta_crudo = fin >= inicio ? (fin - inicio) : 0;
        const uint64_t delta = EscalarMuestrasOclusion(delta_crudo, t.factor_escala);

        uint64_t total = delta;
        if (!en_curso_.empty()) {
          const auto it = en_curso_.find(t.base);
          if (it != en_curso_.end()) {
            if (it->second.secuencia == t.secuencia) {
              total = SaturarSuma(it->second.muestras, delta);
            }
            if (t.es_final) {
              en_curso_.erase(it);
            }
          }
        }
        if (t.es_final) {
          if (resultados_.size() >= kMaxResultados && resultados_.find(t.base) == resultados_.end()) {
            resultados_.clear();
          }
          resultados_[t.base] = total;
        } else {
          if (en_curso_.size() >= kMaxEnCurso && en_curso_.find(t.base) == en_curso_.end()) {
            en_curso_.clear();
          }
          en_curso_[t.base] = Acumulado{t.secuencia, total};
        }
      }
    }
    lista.clear();
    usados_[r] = 0;
  }

  // Looks up the last completed host sample count for `base`. Returns false on cold start (no retired GPU data yet).
  bool ConsultarResultado(uint32_t base, uint64_t& muestras_out) noexcept {
    const auto it = resultados_.find(base);
    if (it == resultados_.end()) {
      muestras_out = 0;
      return false;
    }
    muestras_out = it->second;
    ++stats_.consultas_publicadas;
    stats_.muestras_publicadas += muestras_out;
    if (muestras_out > stats_.max_muestras) {
      stats_.max_muestras = muestras_out;
    }
    return true;
  }

  void EstadisticasArray(uint64_t valores[5]) const noexcept {
    valores[0] = stats_.tramos_contados;
    valores[1] = stats_.tramos_sin_espacio;
    valores[2] = stats_.consultas_publicadas;
    valores[3] = stats_.muestras_publicadas;
    valores[4] = stats_.max_muestras;
  }

  const Estadisticas& estadisticas() const noexcept { return stats_; }

 private:
  static uint64_t SaturarSuma(uint64_t a, uint64_t b) noexcept {
    const uint64_t s = a + b;
    return (s < a || s > UINT32_MAX) ? UINT32_MAX : s;
  }

  std::array<std::vector<Tramo>, kRanuras> tramos_{};
  std::array<uint32_t, kRanuras> usados_{};
  std::unordered_map<uint32_t, Acumulado> en_curso_;
  std::unordered_map<uint32_t, uint64_t> resultados_;

  bool consulta_abierta_ = false;
  bool tramo_abierto_ = false;
  uint32_t base_abierta_ = 0;
  uint64_t secuencia_siguiente_ = 0;
  uint64_t secuencia_abierta_ = 0;
  float factor_abierto_ = 1.0f;
  uint32_t ranura_tramo_ = 0;
  uint16_t idx_inicio_tramo_ = 0;
  uint16_t idx_fin_tramo_ = 0;

  Estadisticas stats_{};
};

}  // namespace fh1::nativo
