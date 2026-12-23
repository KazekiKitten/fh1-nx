// FH1-nx: host hooks for fh1_marco_nativo.h. The strong sub_* definitions override the generated weak aliases; direct
// callers are routed by tools/direct_calls.py --redo.
//
// fh1_nativo_marco: 0 the recompiled copies; 1 the natives (default).

#include "fh1_marco_nativo.h"

#include <atomic>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fh1_nativo_marco, 1, "FH1",
                     "Native colour table blend, UI property search and state copies, command queue push, SetTexture, "
                     "collision triangle query, record sort: 0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
alignas(64) std::atomic<int8_t> g_marco_activo{-1};

[[gnu::always_inline]] inline bool MarcoActivo() {
  int8_t v = g_marco_activo.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(fh1_nativo_marco) != 0 ? 1 : 0;
    g_marco_activo.store(v, std::memory_order_relaxed);
  }
  return v != 0;
}
}  // namespace

// The declarations are spelled out: tools/direct_calls.py looks for them.
#define FH1_MARCO(dir, nativo)         \
  {                                    \
    if (!MarcoActivo()) [[unlikely]] { \
      __imp__sub_##dir(ctx, base);     \
      return;                          \
    }                                  \
    fh1::marco::nativo(ctx, base);     \
  }

extern "C" REX_FUNC(sub_824E3B38) FH1_MARCO(824E3B38, MezclarTablasColor)
extern "C" REX_FUNC(sub_82F2DDC8) FH1_MARCO(82F2DDC8, BuscarPropiedad)
extern "C" REX_FUNC(sub_82F2FE00) FH1_MARCO(82F2FE00, DentroDeLimites)
extern "C" REX_FUNC(sub_82F23088) FH1_MARCO(82F23088, CopiarEstadoA)
extern "C" REX_FUNC(sub_82F231E0) FH1_MARCO(82F231E0, CopiarEstadoB)
extern "C" REX_FUNC(sub_82F24848) FH1_MARCO(82F24848, ApilarEstado)
extern "C" REX_FUNC(sub_823F4FE8) FH1_MARCO(823F4FE8, EncolarOrden)
extern "C" REX_FUNC(sub_82442528) FH1_MARCO(82442528, PonerTextura)
extern "C" REX_FUNC(sub_82D14DD8) FH1_MARCO(82D14DD8, TriangulosDeCaja)
extern "C" REX_FUNC(sub_8246A598) FH1_MARCO(8246A598, OrdenarPorClave)
