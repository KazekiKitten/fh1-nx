// FH1-nx - deko3d renderer: fixed-function state register dirty-group bitmask,
// early pass-boundary partial-submit policy, and texture backoff policy.
// Pure C++ (no deko3d/SDK headers) so host unit tests can exercise every path directly.

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace fh1::nativo {

// Bitmask of fixed-function render state groups for Xenos registers in [0x2000, 0x23FF].
inline constexpr uint32_t kEstadoSucioRaster = 1u << 0;       // PA_SU_SC_MODE_CNTL, PA_CL_CLIP_CNTL, PA_SU_POLY_OFFSET_*, RB_DEPTH_INFO
inline constexpr uint32_t kEstadoSucioMezcla = 1u << 1;       // RB_COLOR_MASK, RB_BLENDCONTROL0..3, RB_MODECONTROL
inline constexpr uint32_t kEstadoSucioMezclaConst = 1u << 2;  // RB_BLEND_RED..RB_BLEND_ALPHA
inline constexpr uint32_t kEstadoSucioProfundidad = 1u << 3;  // RB_DEPTHCONTROL, RB_STENCILREFMASK, RB_STENCILREFMASK_BF
inline constexpr uint32_t kEstadoSucioAlfa = 1u << 4;         // RB_ALPHA_REF, RB_COLORCONTROL
inline constexpr uint32_t kEstadoSucioEncuadre = 1u << 5;     // PA_SC_WINDOW_*, PA_SC_SCREEN_SCISSOR_*, PA_CL_VPORT_*, PA_CL_CLIP_CNTL, PA_SU_SC_MODE_CNTL, PA_CL_VTE_CNTL, PA_SU_VTX_CNTL
inline constexpr uint32_t kEstadoSucioDestinos = 1u << 6;     // RB_SURFACE_INFO, RB_COLOR*_INFO, RB_DEPTH_INFO, RB_COLOR_MASK, RB_DEPTHCONTROL, RB_MODECONTROL
inline constexpr uint32_t kEstadoSucioTodo = 0x7Fu;

inline constexpr uint32_t kEstadoRegInicio = 0x2000u;
inline constexpr uint32_t kEstadoRegFin = 0x2400u;  // exclusive

inline constexpr std::array<uint8_t, kEstadoRegFin - kEstadoRegInicio> ConstruirTablaEstadoSucio() {
  std::array<uint8_t, kEstadoRegFin - kEstadoRegInicio> t{};
  auto marcar = [&](uint32_t reg, uint32_t bits) {
    t[reg - kEstadoRegInicio] = uint8_t(t[reg - kEstadoRegInicio] | bits);
  };
  // Render targets (RB_SURFACE_INFO, RB_COLOR*_INFO, RB_DEPTH_INFO) and depth format bias scaling.
  marcar(0x2000u, kEstadoSucioDestinos);
  marcar(0x2001u, kEstadoSucioDestinos);
  marcar(0x2002u, kEstadoSucioRaster | kEstadoSucioDestinos);
  marcar(0x2003u, kEstadoSucioDestinos);
  marcar(0x2004u, kEstadoSucioDestinos);
  marcar(0x2005u, kEstadoSucioDestinos);
  // Screen & window scissor / offset.
  marcar(0x200Eu, kEstadoSucioEncuadre);
  marcar(0x200Fu, kEstadoSucioEncuadre);
  marcar(0x2080u, kEstadoSucioEncuadre);
  marcar(0x2081u, kEstadoSucioEncuadre);
  marcar(0x2082u, kEstadoSucioEncuadre);
  // Color mask, blend constant, stencil ref/mask, alpha ref, viewport.
  marcar(0x2104u, kEstadoSucioMezcla | kEstadoSucioDestinos);
  marcar(0x2105u, kEstadoSucioMezclaConst);
  marcar(0x2106u, kEstadoSucioMezclaConst);
  marcar(0x2107u, kEstadoSucioMezclaConst);
  marcar(0x2108u, kEstadoSucioMezclaConst);
  marcar(0x210Cu, kEstadoSucioProfundidad);
  marcar(0x210Du, kEstadoSucioProfundidad);
  marcar(0x210Eu, kEstadoSucioAlfa);
  for (uint32_t reg = 0x210Fu; reg <= 0x2114u; ++reg) {
    marcar(reg, kEstadoSucioEncuadre);
  }
  // Depth control, blend control 0..3, color control, clip/sc/vte/mode control.
  marcar(0x2200u, kEstadoSucioProfundidad | kEstadoSucioDestinos);
  marcar(0x2201u, kEstadoSucioMezcla);
  marcar(0x2202u, kEstadoSucioAlfa);
  marcar(0x2204u, kEstadoSucioRaster | kEstadoSucioEncuadre);
  marcar(0x2205u, kEstadoSucioRaster | kEstadoSucioEncuadre);
  marcar(0x2206u, kEstadoSucioEncuadre);
  marcar(0x2208u, kEstadoSucioMezcla | kEstadoSucioDestinos);
  marcar(0x2209u, kEstadoSucioMezcla);
  marcar(0x220Au, kEstadoSucioMezcla);
  marcar(0x220Bu, kEstadoSucioMezcla);
  // Vertex control (pix_center half-pixel offset) and polygon offset scales/biases.
  marcar(0x2302u, kEstadoSucioEncuadre);
  for (uint32_t reg = 0x2380u; reg <= 0x2383u; ++reg) {
    marcar(reg, kEstadoSucioRaster);
  }
  return t;
}

inline constexpr auto kTablaEstadoSucio = ConstruirTablaEstadoSucio();

// O(1) single-register classification (single byte load on ARM64).
inline uint32_t MascaraEstadoRegistro(uint32_t reg) {
  if (reg < kEstadoRegInicio || reg >= kEstadoRegFin) {
    return 0u;
  }
  return kTablaEstadoSucio[reg - kEstadoRegInicio];
}

// Inclusive register range [primero, ultimo] classification.
inline uint32_t MascaraEstadoRango(uint32_t primero, uint32_t ultimo) {
  if (ultimo < kEstadoRegInicio || primero >= kEstadoRegFin || primero > ultimo) {
    return 0u;
  }
  const uint32_t lo = (primero > kEstadoRegInicio ? primero : kEstadoRegInicio) - kEstadoRegInicio;
  const uint32_t hi = (ultimo < kEstadoRegFin - 1u ? ultimo : kEstadoRegFin - 1u) - kEstadoRegInicio;
  uint32_t m = 0u;
  for (uint32_t i = lo; i <= hi; ++i) {
    m |= kTablaEstadoSucio[i];
    if (m == kEstadoSucioTodo) {
      break;
    }
  }
  return m;
}

// Partial-submit cadence policy (EnviarParcialSiToca):
// - If `cada == 0`, partial submits are disabled.
// - On the first partial submit of a work (`es_primero`), if `primero > 0 && primero < cada`,
//   kick early ONLY at a pass boundary (`cambio_pase && cont >= primero`) so shadows/depth reach
//   the GPU without mid-pass barrier fragmentation (hard cap remains `cada * 2`).
// - On subsequent kicks (or when `primero == 0 || primero >= cada`), kick at `cambio_pase && cont >= cada`
//   or at the `cada * 2` hard cap.
inline bool DebeEnviarParcial(uint32_t cont, bool cambio_pase, uint32_t cada, uint32_t primero, bool es_primero) {
  if (cada == 0u) {
    return false;
  }
  if (cont >= cada * 2u) {
    return true;
  }
  if (!cambio_pase) {
    return false;
  }
  const uint32_t umbral = (es_primero && primero > 0u && primero < cada) ? primero : cada;
  return cont >= umbral;
}

// Per-texture backoff calculation after an unchanged fingerprint check.
// Proven-immutable large (> 64 KB) BC-compressed textures (`bloque > 1`, `!dinamica`, `estables_seguidas >= 6`)
// back off up to `intervalo_max_inmutable` (default 64) with wider jitter (0..15).
// All other textures stay capped at `min(32, intervalo_max_inmutable)` with 0..7 jitter.
inline uint32_t SiguienteIntervaloTextura(uint32_t intervalo_actual, bool dinamica, bool es_bc_grande,
                                          uint8_t estables_seguidas, uint32_t intervalo_max_inmutable,
                                          uint64_t clave, uint32_t& jitter_out) {
  const uint32_t techo_inmutable = std::max<uint32_t>(intervalo_max_inmutable, 1u);
  const bool elegible_largo = !dinamica && es_bc_grande && estables_seguidas >= 6u && techo_inmutable > 32u;
  const uint32_t techo = elegible_largo ? techo_inmutable : std::min<uint32_t>(32u, techo_inmutable);
  const uint32_t nuevo = std::min<uint32_t>(std::max<uint32_t>(intervalo_actual, 1u) * 2u, techo);
  if (nuevo == techo && techo >= 64u) {
    jitter_out = uint32_t((clave >> 7) & 15u);
  } else if (nuevo == techo && techo >= 32u) {
    jitter_out = uint32_t((clave >> 7) & 7u);
  } else {
    jitter_out = 0u;
  }
  return nuevo;
}

// Per-geometry-range backoff calculation after an unchanged check (AlmacenGeometria::Estable):
// - If `intervalo_max <= 1`: returns 1 with jitter 0 (trust nothing; check every epoch).
// - Ranges that have ever mutated (`cambios_totales > 0`) are capped at `min(intervalo_max, 4)` so dynamic
//   buffers are re-verified promptly.
// - Immutable ranges (`cambios_totales == 0`) double up to `intervalo_max` (default 16).
// - Once an entry reaches its ceiling `techo` (> 1), add deterministic per-key jitter to stagger re-checks
//   across frames and eliminate synchronized re-hash spikes.
inline uint32_t SiguienteIntervaloGeometria(uint32_t intervalo_actual, uint16_t cambios_totales,
                                            uint32_t intervalo_max, uint64_t clave, uint32_t& jitter_out) {
  if (intervalo_max <= 1u) {
    jitter_out = 0u;
    return 1u;
  }
  const uint32_t techo = cambios_totales > 0u ? std::min<uint32_t>(intervalo_max, 4u) : intervalo_max;
  const uint32_t nuevo = std::min<uint32_t>(std::max<uint32_t>(intervalo_actual, 1u) * 2u, techo);
  if (nuevo >= techo && techo > 1u) {
    const uint32_t mask = techo >= 8u ? 7u : (techo >= 4u ? 3u : 1u);
    jitter_out = uint32_t((clave >> 7) & mask);
  } else {
    jitter_out = 0u;
  }
  return nuevo;
}

}  // namespace fh1::nativo
