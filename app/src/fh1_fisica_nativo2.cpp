// FH1-nx: host hooks for physics/math & time-of-day hot functions (Item 4):
//   - sub_823F3DF0 (Cody-Waite atan2, 69 call sites)
//   - sub_82D2F348 (Tire lookup & slip/camber force evaluator, 5.3% of Guest 82C0C8C8)
//   - sub_82CFD280 / sub_82CFDB38 / sub_82D04C00 (Time-of-day active window check)
//   - sub_82D2D730 (Wheel-ground contact & suspension raycast update, 4.2% workers + 1.4% Main)
//   - sub_82D36DF8 (Full wheel force & torque evaluator, 3.8% workers, calls native sub_82D2F348)
//
// fh1_nativo_fisica2: 0 the recompiled copies; 1 the hand-written natives (default).
// Compiled with -ffp-contract=off (+ REX_VMX_FAST_ESTIMATES / REX_FMADDS_DOUBLE_ROUNDING parity) in app/CMakeLists.txt.

#include "fh1_fisica_nativo2.h"

#include <atomic>
#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_fisica2, 1, "FH1",
                     "Native atan2, tire force evaluator, time-of-day checks, and wheel contact/force evaluators "
                     "(sub_823F3DF0, sub_82D2F348, sub_82D04C00, sub_82CFD280, sub_82CFDB38, sub_82D2D730, sub_82D36DF8): "
                     "0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
alignas(64) std::atomic<int8_t> g_fisica2_activo{-1};

[[gnu::always_inline]] inline bool Fisica2Activo() {
  int8_t v = g_fisica2_activo.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(fh1_nativo_fisica2) != 0 ? 1 : 0;
    g_fisica2_activo.store(v, std::memory_order_relaxed);
  }
  return v != 0;
}
}  // namespace

extern "C" REX_FUNC(sub_823F3DF0) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_823F3DF0(ctx, base);
    return;
  }
  fh1::fisica2::Atan2(ctx, base);
}

#if !FH1_IS_TITLE_UPDATE_V4  // TU4 changed the wheel and car structs: base game only
extern "C" REX_FUNC(sub_82D2F348) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_82D2F348(ctx, base);
    return;
  }
  fh1::fisica2::EvaluarFuerzasNeumatico(ctx, base);
}
#endif

extern "C" REX_FUNC(sub_82CFD280) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_82CFD280(ctx, base);
    return;
  }
  fh1::fisica2::ComprobarHorario280(ctx, base);
}

extern "C" REX_FUNC(sub_82CFDB38) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_82CFDB38(ctx, base);
    return;
  }
  fh1::fisica2::ComprobarHorario48(ctx, base);
}

extern "C" REX_FUNC(sub_82D04C00) {
  if (!Fisica2Activo()) [[unlikely]] {
    __imp__sub_82D04C00(ctx, base);
    return;
  }
  fh1::fisica2::ActualizarEstadoHorario(ctx, base);
}

#if !FH1_IS_TITLE_UPDATE_V4
extern "C" REX_FUNC(sub_82D2D730) {
  if (!Fisica2Activo()) [[unlikely]] {
    __imp__sub_82D2D730(ctx, base);
    return;
  }
  fh1::fisica2::ActualizarContactoSuspension(ctx, base);
}

extern "C" REX_FUNC(sub_82D36DF8) {
  if (!Fisica2Activo()) [[unlikely]] {
    __imp__sub_82D36DF8(ctx, base);
    return;
  }
  fh1::fisica2::EvaluarFuerzasRuedaCompleta(ctx, base);
}
#endif  // !FH1_IS_TITLE_UPDATE_V4
