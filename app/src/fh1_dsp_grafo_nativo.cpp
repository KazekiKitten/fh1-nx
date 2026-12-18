// FH1-nx: host hook for FMOD's DSP graph traversal & read (DSPI::read, sub_82FB76C0).
//
// fh1_nativo_dsp_grafo: 0 the recompiled copy; 1 the hand-written native (default).
// Strong sub_82FB76C0 overrides the generated weak alias; both direct callers (route_host_overrides.py)
// and indirect vtable callers (PPCFuncMappings) land here.

#include "fh1_dsp_grafo_nativo.h"

#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_dsp_grafo, 1, "FH1",
                     "FMOD's DSP graph read (DSPI::read, sub_82FB76C0): 0 the recompiled copy, "
                     "1 the hand-written native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(sub_82FB76C0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_dsp_grafo);
  if (modo == 0 || !PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82FB76C0(ctx, base);
    return;
  }
  fh1::dsp_grafo::Procesar(ctx, base);
}
