// FH1-nx: host test of the dynamic resolution's arithmetic (src/renderer/fh1_dk_dr.h): the rounding of rectangle edges and
// the governor's rule. No SDK needed: tools/tests/run_dr_test.sh.
#include <cmath>
#include <initializer_list>
#include <cstdio>
#include <cstdlib>

#include "renderer/fh1_dk_dr.h"

using namespace fh1::dr;

static int fallos = 0;
#define COMPROBAR(c)                                                  \
  do {                                                                \
    if (!(c)) {                                                       \
      std::printf("FALLO %s:%d: %s\n", __FILE__, __LINE__, #c);       \
      ++fallos;                                                       \
    }                                                                 \
  } while (0)

int main() {
  float t[kMaxPasos];
  // The steps: 1/16 apart down to the lowest, which is itself (the menu's 50, 70, 75, 85 and 90 %).
  COMPROBAR(PasosDe(1.0, t) == 1 && t[0] == 1.0f);
  uint32_t n = PasosDe(0.75, t);
  COMPROBAR(n == 5 && t[0] == 1.0f && t[1] == 0.9375f && t[4] == 0.75f);
  n = PasosDe(0.5, t);
  COMPROBAR(n == 9 && t[8] == 0.5f);
  n = PasosDe(0.7, t);
  COMPROBAR(n == 6 && t[4] == 0.75f && std::fabs(t[5] - 0.7f) < 1e-6f);
  n = PasosDe(0.85, t);
  COMPROBAR(n == 4 && t[2] == 0.875f && std::fabs(t[3] - 0.85f) < 1e-6f);
  n = PasosDe(0.9, t);
  COMPROBAR(n == 3 && t[1] == 0.9375f && std::fabs(t[2] - 0.9f) < 1e-6f);
  COMPROBAR(PasosDe(0.2, t) == 9);  // clamped to 0.5
  for (double m : {0.5, 0.7, 0.75, 0.85, 0.9}) {
    n = PasosDe(m, t);
    for (uint32_t i = 1; i < n; ++i) COMPROBAR(t[i] < t[i - 1]);
  }

  // Rounding: the 1/16 steps keep 1280, 720 and the 256-row bands whole; bands meet with no gap and no overlap at any scale.
  n = PasosDe(0.5, t);
  for (uint32_t i = 0; i < n; ++i) {
    const float e = t[i];
    COMPROBAR(float(Redondear(e, 1280)) == 1280.0f * e);
    COMPROBAR(float(Redondear(e, 720)) == 720.0f * e);
    COMPROBAR(float(Redondear(e, 256)) == 256.0f * e);
  }
  for (double m : {0.7, 0.85, 0.9}) {
    n = PasosDe(m, t);
    for (uint32_t i = 0; i < n; ++i) {
      const float e = t[i];
      COMPROBAR(Redondear(e, 256) + (Redondear(e, 512) - Redondear(e, 256)) + (Redondear(e, 720) - Redondear(e, 512)) ==
                Redondear(e, 720));
      COMPROBAR(Redondear(e, 512) >= Redondear(e, 256) && Redondear(e, 720) >= Redondear(e, 512));
    }
  }
  COMPROBAR(Redondear(1.0f, 123) == 123);

  // The menu changes the lowest scale while the picture is at 0.5: the table is rebuilt and the scale in use must go to the new
  // floor, not be taken for its last step.
  n = PasosDe(0.9, t);
  COMPROBAR(PasoMasCercano(t, n, 0.5f) == n - 1);   // the nearest step is the floor ...
  COMPROBAR(BajoElPiso(0.5f, 0.9));                  // ... but the scale in use is below it: go there at once
  COMPROBAR(!BajoElPiso(0.9f, 0.9) && !BajoElPiso(1.0f, 0.9));
  n = PasosDe(0.5, t);  // the floor lowered: the scale in use keeps its own step
  COMPROBAR(PasoMasCercano(t, n, 0.875f) == 2 && !BajoElPiso(0.875f, 0.5));
  n = PasosDe(1.0, t);
  COMPROBAR(PasoMasCercano(t, n, 0.5f) == 0);

  // Which resolves of a scaled target stay at the game's size: the small ones of the bloom and luminance chain, with the stretching
  // copy available; the rest follow the target.
  COMPROBAR(EscalaDelDestino(0.75f, 320, true) == 1.0f);    // bloom 320x192
  COMPROBAR(EscalaDelDestino(0.75f, 64, true) == 1.0f);     // luminance 64x32
  COMPROBAR(EscalaDelDestino(0.75f, 640, true) == 0.75f);   // the half-size velocity
  COMPROBAR(EscalaDelDestino(0.75f, 1280, true) == 0.75f);  // the scene
  COMPROBAR(EscalaDelDestino(0.75f, 320, false) == 0.75f);  // no stretching shader: nothing can stay small
  COMPROBAR(EscalaDelDestino(1.0f, 320, true) == 1.0f);     // not scaled at all

  // A change of scale needs room for two sets of targets in the image heap.
  COMPROBAR(CabeElCambio(uint64_t(140) << 20));
  COMPROBAR(CabeElCambio(uint64_t(96) << 20));
  COMPROBAR(!CabeElCambio((uint64_t(96) << 20) - 1));
  COMPROBAR(!CabeElCambio(0));

  // The wait before a step up after a step down: doubles when the step down came soon after a step up, up to 240 s.
  COMPROBAR(NuevaEspera(30.0, 100.0) == 30.0);
  COMPROBAR(NuevaEspera(30.0, 5.0) == 60.0);
  COMPROBAR(NuevaEspera(200.0, 5.0) == 240.0);
  COMPROBAR(NuevaEspera(240.0, 5.0) == 240.0);

  // The budget follows the GPU's idle gap smoothly across [34.5, 37.0] ms when frames miss 30 fps.
  COMPROBAR(PresupuestoEfectivo(32.0, 33.3, 5.8) == 32.0);
  COMPROBAR(PresupuestoEfectivo(32.0, 34.5, 11.0) == 32.0);
  // Small excursion past 34.5 ms does not cliff-drop by 10 ms (veinte44 2-second oscillation root cause).
  COMPROBAR(std::abs(PresupuestoEfectivo(32.0, 34.75, 11.0) - 31.0) < 1e-9);
  COMPROBAR(std::abs(PresupuestoEfectivo(32.0, 35.75, 11.0) - 27.0) < 1e-9);
  COMPROBAR(std::abs(PresupuestoEfectivo(32.0, 37.0, 11.0) - 22.0) < 1e-9);
  COMPROBAR(std::abs(PresupuestoEfectivo(32.0, 37.7, 5.8) - 27.2) < 1e-9);
  COMPROBAR(PresupuestoEfectivo(32.0, 50.0, 40.0) == 18.0);
  COMPROBAR(PresupuestoEfectivo(24.0, 40.0, 1.0) == 24.0);

  PasosDe(0.75, t);  // 1, 15/16, 14/16, 13/16, 12/16
  Entrada e;
  e.escalas = t;
  e.presupuesto_ms = 34.5;
  e.pasos = 5;
  e.desde_cambio_s = 10.0;
  e.cuadro_ms = 34.0;  // not missing 30 fps: the configured budget

  // Over the budget: down to the highest step predicted to fit (37 ms: 0.875 predicts 37 * (0.65 + 0.35 * 0.766) = 33.9).
  e.gpu_ms = 37.0;
  Resultado r = Decidir(e);
  COMPROBAR(r.paso == 2);
  // Far over and no step predicted to fit: only two rungs down per decision, not a plunge to the lowest
  // (2026-12-18 log: the 1.0000 -> 0.5000 plunge recreated targets for a 255 ms frame and churned back up).
  e.gpu_ms = 70.0;
  r = Decidir(e);
  COMPROBAR(r.paso == 2);
  // A far step that IS predicted to fit is still taken in one change: 40 ms predicts 33.9 ms at 0.75 (step 4)
  // while 0.8125 (step 3) still predicts 35.2 ms, over the 34.5 ms budget.
  e.gpu_ms = 40.0;
  r = Decidir(e);
  COMPROBAR(r.paso == 4);
  // CPU-bound (the GPU idle 8 ms or more and doing half the frame or less): stays.
  e.gpu_ms = 20.0;
  e.cuadro_ms = 40.0;
  r = Decidir(e);
  COMPROBAR(r.paso == -1);
  // The same 9 ms gap with the GPU owning most of the frame (a 4,000-draw race: 46.1 of 54.6 ms): down, it saves most
  // of what is over the budget.
  e.gpu_ms = 40.0;
  e.cuadro_ms = 49.0;
  r = Decidir(e);
  COMPROBAR(r.paso > 0);
  // The veinte31 race window: busy 31.7 ms + 5.8 ms idle = 37.7 ms frames. Under the old 34.5 ms budget it stayed; the
  // gap-aware budget (27.2 ms) steps down.
  e.gpu_ms = 31.7;
  e.cuadro_ms = 37.7;
  e.hueco_ms = 5.8;
  COMPROBAR(Decidir(e).paso > 0);
  e.hueco_ms = 0.0;
  e.gpu_ms = 40.0;
  e.cuadro_ms = 34.0;
  // Too soon after a change: stays.
  e.cuadro_ms = 34.0;  // not missing 30 fps: the configured budget
  e.desde_cambio_s = 1.5;  // down needs 2 s since the last change
  COMPROBAR(Decidir(e).paso == -1);
  // At the lowest step it cannot go further.
  e.desde_cambio_s = 10.0;
  e.paso = 4;
  COMPROBAR(Decidir(e).paso == -1);

  // Up: the step above must fit with 1.5 ms to spare, for subir_s, and 4 s since the last change.
  e.paso = 2;
  e.gpu_ms = 25.0;  // 0.9375 predicts 25 * (0.65 + 0.35 * 1.148) = 26.3
  e.encaja_s = -1.0;
  r = Decidir(e);
  COMPROBAR(r.paso == -1 && r.encaja == Resultado::Encaja::Empieza);
  e.encaja_s = 0.5;
  COMPROBAR(Decidir(e).paso == -1);
  e.encaja_s = 1.2;
  COMPROBAR(Decidir(e).paso == 1);
  e.desde_cambio_s = 3.0;  // fitted long enough, but a change was 3 s ago
  COMPROBAR(Decidir(e).paso == -1);
  e.espera_subir_s = 30.0;  // after a step down: 10 s is not enough, 31 s is
  COMPROBAR(Decidir(e).paso == -1);
  e.desde_cambio_s = 31.0;
  COMPROBAR(Decidir(e).paso == 1);
  e.espera_subir_s = 4.0;
  e.desde_cambio_s = 10.0;
  e.gpu_ms = 33.0;  // the step above would not leave 1.5 ms
  e.encaja_s = 5.0;
  r = Decidir(e);
  COMPROBAR(r.paso == -1 && r.encaja == Resultado::Encaja::Reinicia);
  // At full size there is nothing above.
  e.paso = 0;
  e.gpu_ms = 10.0;
  COMPROBAR(Decidir(e).paso == -1);

  // Gap-aware step-up guard (veinte46): do not step up 0.85 -> 0.875 when GPU + hueco_ms > 33.0 ms
  // (reproduces Latest 45 12:07:57 / 12:11:10 oscillation: GPU 26.5-28.1, frame 33.4-34.1, hueco 9-12).
  n = PasosDe(0.85, t);  // 1.0, 0.9375, 0.875, 0.85
  e = Entrada{};
  e.escalas = t;
  e.pasos = n;
  e.paso = 3;  // 0.85
  e.presupuesto_ms = 32.0;
  e.desde_cambio_s = 60.0;
  e.encaja_s = 5.0;
  e.subir_s = 1.0;
  e.espera_subir_s = 30.0;
  e.gpu_ms = 26.5;
  e.cuadro_ms = 33.5;
  e.hueco_ms = 9.0;  // prev ~27.1 + 9.0 = 36.1 > 33.0 -> must NOT step up
  r = Decidir(e);
  COMPROBAR(r.paso == -1 && r.encaja == Resultado::Encaja::Reinicia);
  // When GPU + hueco fits inside 33.0 ms (locked 30 FPS with headroom), step up succeeds.
  e.gpu_ms = 22.0;
  e.cuadro_ms = 33.3;
  e.hueco_ms = 5.0;  // prev ~22.5 + 5.0 = 27.5 <= 33.0 -> step up to 0.875
  COMPROBAR(Decidir(e).paso == 2);
  // Light menu/garage scene with large capped idle gap (hueco capped at 15 ms): 12.3 + 15.0 = 27.3 <= 33.0 -> step up.
  e.gpu_ms = 12.0;
  e.cuadro_ms = 33.3;
  e.hueco_ms = 21.0;
  COMPROBAR(Decidir(e).paso == 2);

  // Heavy CPU-bound 3,700-draw race (GPU 28 ms within 32 ms budget, CPU frame 44 ms, gap 16 ms):
  // lowering resolution saves 0 FPS, so governor must keep full resolution.
  e = Entrada{};
  e.escalas = t;
  e.pasos = n;
  e.paso = 0;
  e.presupuesto_ms = 32.0;
  e.desde_cambio_s = 10.0;
  e.gpu_ms = 28.0;
  e.cuadro_ms = 44.0;
  e.hueco_ms = 14.0;
  COMPROBAR(Decidir(e).paso == -1);
  // Genuine GPU-bound heavy race (GPU 38 ms > 32 ms budget, frame 50 ms): must still step down.
  e.gpu_ms = 38.0;
  e.cuadro_ms = 50.0;
  e.hueco_ms = 12.0;
  COMPROBAR(Decidir(e).paso > 0);

  if (fallos) {
    std::printf("%d failures\n", fallos);
    return 1;
  }
  std::printf("dr_test: all passed\n");
  return 0;
}
