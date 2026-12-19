// Dynamic resolution (fh1_dk_dr): the arithmetic apart from the renderer, so a host test can check it
// (tools/tests/run_dr_test.sh). The rules are blur-nx's governor (surfaces.cpp, banjo_renut_dynamic_*).
#pragma once

#include <algorithm>
#include <cstdint>

namespace fh1::dr {

// A guest column or row in an image of `escala` times the guest's size. Both edges of a rectangle go through it, so the
// bands of a tiled resolve meet. Steps are n/16, which keeps 256-row bands, 1280 and 720 whole.
inline uint32_t Redondear(float escala, uint32_t v) {
  return escala == 1.0f ? v : uint32_t(float(v) * escala + 0.5f);
}

// The steps from full size down to `minimo`: each takes 1/16 of a side (so 1280, 720 and the 256-row tile bands stay whole
// numbers), and the lowest is `minimo` itself (the menu's 50 %, 70 %, 75 %, 85 %, 90 %). Returns how many (at most 18).
inline constexpr uint32_t kMaxPasos = 18;
inline uint32_t PasosDe(double minimo, float* escalas) {
  if (minimo > 1.0) minimo = 1.0;
  if (minimo < 0.5) minimo = 0.5;
  uint32_t n = 0;
  escalas[n++] = 1.0f;
  for (uint32_t k = 1; k <= 16; ++k) {
    const float f = 1.0f - float(k) / 16.0f;
    if (double(f) <= minimo + 1e-4) break;
    escalas[n++] = f;
  }
  if (minimo < double(escalas[n - 1]) - 1e-4) escalas[n++] = float(minimo);
  return n;
}

// The step of the table whose scale is nearest to `escala` (the step the scale in use stands for after the table is rebuilt).
inline uint32_t PasoMasCercano(const float* escalas, uint32_t pasos, float escala) {
  uint32_t cerca = 0;
  for (uint32_t p = 1; p < pasos; ++p) {
    const float a = escalas[p] > escala ? escalas[p] - escala : escala - escalas[p];
    const float b = escalas[cerca] > escala ? escalas[cerca] - escala : escala - escalas[cerca];
    if (a < b) cerca = p;
  }
  return cerca;
}

// The scale in use is below the lowest the player chose (the menu raised it): go to the new floor at once.
inline bool BajoElPiso(float escala, double minimo) { return double(escala) < minimo - 1e-4; }

// The scale of the texture a resolve of a scaled target goes to. FH1's bloom and luminance chain resolves small rectangles
// (under 640 columns) and its exposure and bloom taps assume those sizes: they stay at the game's size, filled by the
// stretching copy, so the chain reads the same at every scale. Everything else (the scene, its depth, the half-size
// velocity) is a texel for texel copy at the target's scale. Without the stretching shader nothing can stay small.
inline float EscalaDelDestino(float escala_fuente, int32_t ancho_rect, bool puede_estirar) {
  return (escala_fuente != 1.0f && ancho_rect < 640 && puede_estirar) ? 1.0f : escala_fuente;
}

// A change of scale makes the new set of screen-sized targets (about 80 MB, 140 at full size) while the old set stays until the
// GPU is done with it: with less room than this in the image heap (fh1_dk_imagenes_max_mb less the images in use) the images
// would be refused and the frame would draw black, so the change waits.
inline constexpr uint64_t kHolguraParaCambio = uint64_t(96) << 20;
inline bool CabeElCambio(uint64_t holgura_bytes) { return holgura_bytes >= kHolguraParaCambio; }

// About 35 % of a frame's GPU time follows the pixels. It was 70 %, which over-predicted the saving about threefold in the
// races (veinte35: 49 % of the pixels gave 4.2 ms of 43.6, the scene pass being geometry-bound), so the governor stepped to a
// scale that did not fit and had to step again.
inline double Prevision(double gpu_ms, float escala_actual, float escala_nueva) {
  const double r = double(escala_nueva) / double(escala_actual);
  return gpu_ms * (0.65 + 0.35 * r * r);
}

// The wait before a step up that follows a step down: 30 s, doubled (up to 240 s) when this step down came within 20 s of a
// step up (that step up was wrong).
inline double NuevaEspera(double espera_s, double desde_subida_s) {
  return desde_subida_s < 20.0 ? std::min(espera_s * 2.0, 240.0) : 30.0;
}

// The GPU time a frame may take. The GPU is also idle between works (the recorder, the game's fences): a frame lasts its busy
// time plus that gap. When frames miss the 30 fps mark (frame time over 34.5 ms) the budget ramps smoothly from the configured
// budget down to 33 ms less the gap across [34.5, 37.0] ms (veinte31 log: busy 31.7 ms + 5.8 ms idle = 37.7 ms against a budget
// of 32; ramping avoids the hard 10 ms cliff at 34.5 ms that caused 2-second DR oscillation in veinte44). Never under 18 ms.
inline double PresupuestoEfectivo(double presupuesto_ms, double cuadro_ms, double hueco_ms) {
  if (cuadro_ms <= 34.5) {
    return presupuesto_ms;
  }
  const double objetivo = std::max(18.0, std::min(presupuesto_ms, 33.0 - std::min(hueco_ms, 15.0)));
  if (cuadro_ms >= 37.0) {
    return objetivo;
  }
  const double t = (cuadro_ms - 34.5) / 2.5;
  return presupuesto_ms + (objetivo - presupuesto_ms) * t;
}

struct Entrada {
  double gpu_ms = 0.0;         // smoothed GPU time a frame at the current step
  double cuadro_ms = 0.0;      // smoothed frame time
  double presupuesto_ms = 0.0;
  double hueco_ms = 0.0;        // smoothed GPU idle time between works a frame (PresupuestoEfectivo)
  double desde_cambio_s = 0.0;  // since the last change of step
  double encaja_s = -1.0;       // how long the step above has fitted; negative: it has not
  double subir_s = 1.0;         // how long it must fit before a step up
  double espera_subir_s = 4.0;  // the least time since the last change before a step up (after a step down it is long: no oscillation)
  const float* escalas = nullptr;  // PasosDe's table
  uint32_t paso = 0;
  uint32_t pasos = 1;           // steps in all
};

struct Resultado {
  int32_t paso = -1;  // the step to change to; negative: stay
  enum class Encaja { Igual, Empieza, Reinicia } encaja = Encaja::Igual;
};

// Down (2 s after a change: the picture is held 0.5 s at each one, steps back to back looked like a shake) at once to the highest step predicted to fit (the lowest if none) when over the budget; up one step after the next
// has fitted with 1.5 ms to spare for subir_s and espera_subir_s since the last change. Where the GPU is idle 8 ms or more a frame
// and still does half the frame or less, the CPU is the limit and fewer pixels save little: no step down. When the GPU owns most
// of the frame the step down is worth it even with the same gap: a 4,000-draw race at 1,088x612 read GPU 46.1 of 54.6 ms (gap
// 8.5) and this rule kept the scale where it was while the gap-aware budget asked for 25 ms (veinte34 log, 18:30:41).
inline Resultado Decidir(const Entrada& entrada) {
  Entrada e = entrada;
  e.presupuesto_ms = PresupuestoEfectivo(entrada.presupuesto_ms, entrada.cuadro_ms, entrada.hueco_ms);
  Resultado r;
  // CPU-bound frames (either GPU <= 50% of frame with > 8 ms gap, or GPU already within the configured
  // budget while CPU leaves >= 12 ms idle gap) gain nothing from lowering resolution: stay crisp.
  const bool cpu_limita = (e.cuadro_ms - e.gpu_ms > 8.0 && e.gpu_ms * 2.0 <= e.cuadro_ms) ||
                          (e.cuadro_ms - e.gpu_ms >= 12.0 && e.gpu_ms <= entrada.presupuesto_ms);
  if (e.gpu_ms > e.presupuesto_ms && !cpu_limita && e.paso + 1 < e.pasos && e.desde_cambio_s >= 2.0) {
    uint32_t objetivo = e.pasos - 1;
    bool encaja = false;
    for (uint32_t p = e.paso + 1; p < e.pasos; ++p) {
      if (Prevision(e.gpu_ms, e.escalas[e.paso], e.escalas[p]) <= e.presupuesto_ms) {
        objetivo = p;
        encaja = true;
        break;
      }
    }
    // No step is predicted to fit (the gap-aware budget fell below the fixed-cost floor): do not plunge to the
    // lowest in one change (2026-12-18 log: 1.0000 -> 0.5000 recreated the target set for a 255 ms frame and then
    // churned back up step by step). Step down two rungs and re-decide 2 s later; a predicted-fitting far step is
    // still taken at once, since that is one recreation to a scale that fits.
    if (!encaja) {
      objetivo = std::min(objetivo, e.paso + 2);
    }
    r.paso = int32_t(objetivo);
    return r;
  }
  if (e.paso > 0) {
    const double prev_subida = Prevision(e.gpu_ms, e.escalas[e.paso], e.escalas[e.paso - 1]);
    // Do not step up if adding the smoothed GPU idle gap would immediately exceed the 33 ms frame
    // budget and trigger a step back down 2 seconds later (veinte45 0.85 <-> 0.875 oscillation).
    const bool cabe_con_hueco =
        e.hueco_ms <= 0.0 || (e.cuadro_ms <= 34.0 && prev_subida + std::min(e.hueco_ms, 15.0) <= 33.0);
    if (prev_subida <= e.presupuesto_ms - 1.5 && cabe_con_hueco) {
      if (e.encaja_s < 0.0) {
        r.encaja = Resultado::Encaja::Empieza;
      } else if (e.encaja_s >= e.subir_s && e.desde_cambio_s >= e.espera_subir_s) {
        r.paso = int32_t(e.paso) - 1;
      }
    } else {
      r.encaja = Resultado::Encaja::Reinicia;
    }
  }
  return r;
}

}  // namespace fh1::dr
