// FH1-nx: host hook for D3DDevice::FlushFloatConstants (sub_824168B0).
//
// fh1_nativo_d3d_constantes: 0 the recompiled copy; 1 the hand-written native (default).
// Strong sub_824168B0 overrides the generated weak alias; direct callers are routed via
// route_host_overrides.py.

#include "fh1_d3d_constantes_nativo.h"

#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_d3d_constantes, 1, "FH1",
                     "D3DDevice::FlushFloatConstants (sub_824168B0): 0 the recompiled copy, "
                     "1 the hand-written native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(sub_824168B0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_d3d_constantes);
  if (modo == 0) [[unlikely]] {
    __imp__sub_824168B0(ctx, base);
    return;
  }
  fh1::d3d_constantes::Procesar(ctx, base);
}
