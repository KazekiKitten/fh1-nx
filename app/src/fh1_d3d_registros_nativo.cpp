// FH1-nx: host hooks for D3D9 state/fetch flushers (sub_82415EA8, sub_82415D50) and
// render-pass command-list walker (sub_82450160).
//
// fh1_nativo_d3d_registros: 0 the recompiled copies; 1 the hand-written natives (default).
// Strong sub_* definitions override generated weak aliases; direct callers are routed via
// tools/direct_calls.py --redo.

#include "fh1_d3d_registros_nativo.h"
#include "fh1_publico_nativo.h"

#include <atomic>
#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_d3d_registros, 1, "FH1",
                     "Native D3D9 state/fetch flushers & render list walker "
                     "(sub_82415EA8, sub_82415D50, sub_82450160): 0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
// Ports 654/712: latch kInitOnly toggle once on a dedicated cache line instead of calling REXCVAR_GET per call.
alignas(64) std::atomic<int8_t> g_d3d_registros_activo{-1};

[[gnu::always_inline]] inline bool D3dRegistrosActivo() {
  int8_t v = g_d3d_registros_activo.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(fh1_nativo_d3d_registros) != 0 ? 1 : 0;
    g_d3d_registros_activo.store(v, std::memory_order_relaxed);
  }
  return v != 0;
}
}  // namespace

extern "C" REX_FUNC(sub_82413240) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82413240(ctx, base);
    return;
  }
  fh1::d3d_registros::ComprobarObjetoSuperficie(ctx, base);
}

extern "C" REX_FUNC(sub_82415EA8) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82415EA8(ctx, base);
    return;
  }
  fh1::d3d_registros::ProcesarEstados(ctx, base);
}

extern "C" REX_FUNC(sub_82415D50) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82415D50(ctx, base);
    return;
  }
  fh1::d3d_registros::ProcesarFetch(ctx, base);
}

extern "C" REX_FUNC(sub_82450160) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82450160(ctx, base);
    return;
  }
  fh1::d3d_registros::ProcesarListaComandos(ctx, base);
}

#if !FH1_IS_TITLE_UPDATE_V4  // TU4: fh1_crt_nativo.cpp replaces it
extern "C" REX_FUNC(sub_82435E78) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82435E78(ctx, base);
    return;
  }
  fh1::d3d_registros::CopiarConstantesShader(ctx, base);
}
#endif

extern "C" REX_FUNC(sub_8243EB10) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_8243EB10(ctx, base);
    return;
  }
  fh1::d3d_registros::PruebaDistanciaAabb(ctx, base);
}

extern "C" REX_FUNC(sub_82D65608) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82D65608(ctx, base);
    return;
  }
  fh1::d3d_registros::ConstruirMapaVisibilidad(ctx, base);
}

extern "C" REX_FUNC(sub_8243FF70) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_8243FF70(ctx, base);
    return;
  }
  fh1::d3d_registros::AcotarPuntoObb(ctx, base);
}

extern "C" REX_FUNC(sub_82526248) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82526248(ctx, base);
    return;
  }
  fh1::d3d_registros::ActualizarObjetoRapido(ctx, base);
}

extern "C" REX_FUNC(sub_825265B0) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_825265B0(ctx, base);
    return;
  }
  fh1::d3d_registros::ActualizarArbolObjetos(ctx, base);
}

extern "C" REX_FUNC(sub_824415F0) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_824415F0(ctx, base);
    return;
  }
  fh1::d3d_registros::PruebaDistanciaAabbLista(ctx, base);
}

extern "C" REX_FUNC(sub_8243FA20) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_8243FA20(ctx, base);
    return;
  }
  fh1::d3d_registros::ClasificarFrustumAabb8(ctx, base);
}

extern "C" REX_FUNC(sub_82441048) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_82441048(ctx, base);
    return;
  }
  if (uint32_t(ctx.lr) == FH1_ADDR(0x82E08BB0u)) [[unlikely]] {  // sub_82E08A00's test of a crowd block, before its loop
    fh1::publico::ClasificarBloque(ctx, base);
    return;
  }
  fh1::d3d_registros::ClasificarFrustumAabb6(ctx, base);
}

extern "C" REX_FUNC(sub_824416C8) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_824416C8(ctx, base);
    return;
  }
  fh1::d3d_registros::CopiarVec16Nodo(ctx, base);
}

extern "C" REX_FUNC(sub_8245BFE0) {
  if (!D3dRegistrosActivo()) [[unlikely]] {
    __imp__sub_8245BFE0(ctx, base);
    return;
  }
  fh1::d3d_registros::EmpaquetarNodoRender(ctx, base);
}
