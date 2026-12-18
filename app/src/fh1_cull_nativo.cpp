// FH1-nx: Batch 4 hot guest-native hooks (Base Disc + Title Update 4 parity).
// Compiled with -ffp-contract=off in app/CMakeLists.txt.

#include "fh1_cull_nativo.h"

#include <algorithm>
#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_cull, 1, "FH1",
                     "Native culling, nav unpack, and time-of-day scheduler hooks (Base + TU4): "
                     "0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_cull_presion, true, "FH1",
                    "Dynamic draw-pressure micro-prop culling (only >50 m away, radius <3 m, above draw budget)");
REXCVAR_DEFINE_INT32(fh1_cull_presion_umbral, 2000, "FH1",
                     "Draw-count threshold above which distant micro-prop culling ramps up");
REXCVAR_DEFINE_DOUBLE(fh1_cull_presion_max, 2.5, "FH1",
                      "Maximum screen-area threshold multiplier for distant micro-props at peak draw pressure (veinte65: 2.5)");

void Fh1NotificarDibujosFotograma(uint32_t dibujos) {
  if (!REXCVAR_GET(fh1_cull_presion)) {
    fh1::cull_nativo::g_presion_escala.store(1.0f, std::memory_order_relaxed);
    return;
  }
  const int32_t umbral = std::max<int32_t>(1000, REXCVAR_GET(fh1_cull_presion_umbral));
  const float max_escala = float(std::clamp(REXCVAR_GET(fh1_cull_presion_max), 1.0, 3.0));
  float objetivo = 1.0f;
  if (int32_t(dibujos) > umbral && max_escala > 1.0f) {
    // Smooth linear ramp over +1200 draws above threshold (e.g. 2200..3400 -> 1.0..2.0).
    const float t = std::clamp(float(int32_t(dibujos) - umbral) / 1200.0f, 0.0f, 1.0f);
    objetivo = 1.0f + t * (max_escala - 1.0f);
  }
  const float previo = fh1::cull_nativo::g_presion_escala.load(std::memory_order_relaxed);
  float siguiente = previo + (objetivo - previo) * 0.15f;
  if (siguiente < 1.01f && objetivo <= 1.0f) {
    siguiente = 1.0f;
  }
  fh1::cull_nativo::g_presion_escala.store(siguiente, std::memory_order_relaxed);
}

#if FH1_CULL_TU4

extern "C" REX_FUNC(sub_82EB99E0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82EB99E0(ctx, base);
    return;
  }
  fh1::cull_nativo::DesempaquetarNodoNav(ctx, base);
}

extern "C" REX_FUNC(sub_8246FE78) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8246FE78(ctx, base);
    return;
  }
  fh1::cull_nativo::PruebaEsferaTamano(ctx, base);
}

extern "C" REX_FUNC(sub_8246FAA8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8246FAA8(ctx, base);
    return;
  }
  fh1::cull_nativo::PruebaAabbTamano(ctx, base);
}

extern "C" REX_FUNC(sub_824701B8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_824701B8(ctx, base);
    return;
  }
  fh1::cull_nativo::EvaluarObjetoEscenaRapido(ctx, base);
}

extern "C" REX_FUNC(sub_824710D0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_824710D0(ctx, base);
    return;
  }
  fh1::cull_nativo::AvanzarIndiceFiltro(ctx, base);
}

extern "C" REX_FUNC(sub_82470E00) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82470E00(ctx, base);
    return;
  }
  fh1::cull_nativo::RecorrerObjetosEscena(ctx, base);
}

extern "C" REX_FUNC(sub_82DCD8D0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82DCD8D0(ctx, base);
    return;
  }
  fh1::cull_nativo::ActualizarSistemaHorario(ctx, base);
}

extern "C" REX_FUNC(sub_82EEF5B8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82EEF5B8(ctx, base);
    return;
  }
  fh1::cull_nativo::SincosF(ctx, base);
}

extern "C" REX_FUNC(sub_8308FBA8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8308FBA8(ctx, base);
    return;
  }
  fh1::cull_nativo::DspLowPassSimple(ctx, base);
}

extern "C" REX_FUNC(sub_83005CD0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_83005CD0(ctx, base);
    return;
  }
  fh1::cull_nativo::AudioSoftClipper(ctx, base);
}

extern "C" REX_FUNC(sub_82F21568) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82F21568(ctx, base);
    return;
  }
  fh1::cull_nativo::DepthSortPrep(ctx, base);
}

extern "C" REX_FUNC(sub_82416F58) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82416F58(ctx, base);
    return;
  }
  fh1::cull_nativo::ActualizarParticulas(ctx, base);
}

extern "C" REX_FUNC(sub_8246EF60) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8246EF60(ctx, base);
    return;
  }
  fh1::cull_nativo::EvaluarObjetoDinamico(ctx, base);
}

extern "C" REX_FUNC(sub_82A98600) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82A98600(ctx, base);
    return;
  }
  fh1::cull_nativo::DescuantizarAnim(ctx, base);
}

#else

extern "C" REX_FUNC(sub_82DF77A0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82DF77A0(ctx, base);
    return;
  }
  fh1::cull_nativo::DesempaquetarNodoNav(ctx, base);
}

extern "C" REX_FUNC(sub_8243FD70) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8243FD70(ctx, base);
    return;
  }
  fh1::cull_nativo::PruebaEsferaTamano(ctx, base);
}

extern "C" REX_FUNC(sub_8243F9A0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8243F9A0(ctx, base);
    return;
  }
  fh1::cull_nativo::PruebaAabbTamano(ctx, base);
}

extern "C" REX_FUNC(sub_824400B0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_824400B0(ctx, base);
    return;
  }
  fh1::cull_nativo::EvaluarObjetoEscenaRapido(ctx, base);
}

extern "C" REX_FUNC(sub_82440FC8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82440FC8(ctx, base);
    return;
  }
  fh1::cull_nativo::AvanzarIndiceFiltro(ctx, base);
}

extern "C" REX_FUNC(sub_82440CF8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82440CF8(ctx, base);
    return;
  }
  fh1::cull_nativo::RecorrerObjetosEscena(ctx, base);
}

extern "C" REX_FUNC(sub_82D0BAE0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82D0BAE0(ctx, base);
    return;
  }
  fh1::cull_nativo::ActualizarSistemaHorario(ctx, base);
}

extern "C" REX_FUNC(sub_82E2D5A8) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82E2D5A8(ctx, base);
    return;
  }
  fh1::cull_nativo::SincosF(ctx, base);
}

extern "C" REX_FUNC(sub_82FCEAB0) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82FCEAB0(ctx, base);
    return;
  }
  fh1::cull_nativo::DspLowPassSimple(ctx, base);
}

extern "C" REX_FUNC(sub_82F44C40) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82F44C40(ctx, base);
    return;
  }
  fh1::cull_nativo::AudioSoftClipper(ctx, base);
}

extern "C" REX_FUNC(sub_82E5F908) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_82E5F908(ctx, base);
    return;
  }
  fh1::cull_nativo::DepthSortPrep(ctx, base);
}

extern "C" REX_FUNC(sub_823E6F88) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_823E6F88(ctx, base);
    return;
  }
  fh1::cull_nativo::ActualizarParticulas(ctx, base);
}

extern "C" REX_FUNC(sub_8243EE58) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_8243EE58(ctx, base);
    return;
  }
  fh1::cull_nativo::EvaluarObjetoDinamico(ctx, base);
}

extern "C" REX_FUNC(sub_829DB690) {
  if (REXCVAR_GET(fh1_nativo_cull) == 0) [[unlikely]] {
    __imp__sub_829DB690(ctx, base);
    return;
  }
  fh1::cull_nativo::DescuantizarAnim(ctx, base);
}

#endif
