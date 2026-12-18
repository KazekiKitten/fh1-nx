// FH1-nx: host hook for the streamer request list purge walk (sub_82E47EA0).
//
// fh1_nativo_streamer_purga: 0 the recompiled copy; 1 the hand-written native (default).
// Strong sub_82E47EA0 overrides the generated weak alias; direct callers are routed via
// route_host_overrides.py.

#include "fh1_streamer_nativo.h"

#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_streamer_purga, 1, "FH1",
                     "Streamer list purge walk (sub_82E47EA0): 0 the recompiled copy, "
                     "1 the hand-written native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(sub_82E47EA0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_streamer_purga);
  if (modo == 0) [[unlikely]] {
    __imp__sub_82E47EA0(ctx, base);
    return;
  }
  fh1::streamer_purga::Procesar(ctx, base);
}

extern "C" REX_FUNC(sub_82E4CF90) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_streamer_purga);
  if (modo == 0) [[unlikely]] {
    __imp__sub_82E4CF90(ctx, base);
    return;
  }
  fh1::streamer_purga::ProcesarEscaneo(ctx, base);
}

extern "C" REX_FUNC(sub_82E4CEE0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_streamer_purga);
  if (modo == 0) [[unlikely]] {
    __imp__sub_82E4CEE0(ctx, base);
    return;
  }
  fh1::streamer_purga::VerificarDependenciasStreamer(ctx, base);
}

extern "C" REX_FUNC(sub_82E49C08) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_streamer_purga);
  if (modo == 0) [[unlikely]] {
    __imp__sub_82E49C08(ctx, base);
    return;
  }
  fh1::streamer_purga::ProcesarEstadoStreamerRapido(ctx, base);
}
