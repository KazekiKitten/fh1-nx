// FH1-nx: host hooks for physics/math & time-of-day hot functions (Item 4):
//   - sub_823F3DF0 (Cody-Waite atan2, 69 call sites)
//   - sub_82D2F348 (Tire lookup & slip/camber force evaluator, 5.3% of Guest 82C0C8C8)
//   - sub_82CFD280 / sub_82CFDB38 / sub_82D04C00 (Time-of-day active window check)
//
// fh1_nativo_fisica2: 0 the recompiled copies; 1 the hand-written natives (default).
// Compiled with -ffp-contract=off in app/CMakeLists.txt.

#include "fh1_fisica_nativo2.h"

#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_fisica2, 1, "FH1",
                     "Native atan2, tire force evaluator, and time-of-day checks "
                     "(sub_823F3DF0, sub_82D2F348, sub_82D04C00, sub_82CFD280, sub_82CFDB38): "
                     "0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(sub_823F3DF0) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_823F3DF0(ctx, base);
    return;
  }
  fh1::fisica2::Atan2(ctx, base);
}

extern "C" REX_FUNC(sub_82D2F348) {
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_82D2F348(ctx, base);
    return;
  }
  fh1::fisica2::EvaluarFuerzasNeumatico(ctx, base);
}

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
  if (REXCVAR_GET(fh1_nativo_fisica2) == 0) [[unlikely]] {
    __imp__sub_82D04C00(ctx, base);
    return;
  }
  fh1::fisica2::ActualizarEstadoHorario(ctx, base);
}
