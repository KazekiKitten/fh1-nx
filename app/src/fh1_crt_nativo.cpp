// FH1-nx: host overrides for verified CRT & D3D9 constant upload natives (Base + TU4 parity).
// Compiled with -ffp-contract=off in app/CMakeLists.txt to match recompiled PPC rounding bit-for-bit.

#include "fh1_crt_nativo.h"
#include "fh1_tu4_addresses.h"

#include <rex/cvar.h>

#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_INT32(fh1_nativo_crt, 1, "FH1",
                     "Native CRT sin/exp/small-memcpy & D3D9 SetPixelShaderConstantF "
                     "(renut-ultimate natives): 0 recompiled, 1 native")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {
alignas(64) std::atomic<int8_t> g_crt_nativo_activo{-1};

[[gnu::always_inline]] inline bool CrtNativoActivo() {
  int8_t v = g_crt_nativo_activo.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(fh1_nativo_crt) != 0 ? 1 : 0;
    g_crt_nativo_activo.store(v, std::memory_order_relaxed);
  }
  return v != 0;
}
}  // namespace

#if !FH1_IS_TITLE_UPDATE_V4

REX_EXTERN(__imp__sub_823F0E78);
REX_EXTERN(__imp__sub_823E9348);
REX_EXTERN(__imp__sub_82A7DBB8);
REX_EXTERN(__imp__sub_82435D18);

extern "C" REX_FUNC(sub_823F0E78) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::SinNative<0x83297070u, 0x82000DB8u, 0x832973D0u>(ctx, base)) [[unlikely]] {
    __imp__sub_823F0E78(ctx, base);
  }
}

extern "C" REX_FUNC(sub_823E9348) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::ExpNative<0x832DB7D8u>(ctx, base)) [[unlikely]] {
    __imp__sub_823E9348(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82A7DBB8) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::SmallMemcpyNative(ctx, base)) [[unlikely]] {
    __imp__sub_82A7DBB8(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82435D18) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::ShaderConstantsUploadNative<376u, 8u>(ctx, base)) [[unlikely]] {
    __imp__sub_82435D18(ctx, base);
  }
}

#else

REX_EXTERN(__imp__sub_82420E30);
REX_EXTERN(__imp__sub_824193F8);
REX_EXTERN(__imp__sub_82B3AC68);
REX_EXTERN(__imp__sub_82465CC8);
REX_EXTERN(__imp__sub_82465E28);

extern "C" REX_FUNC(sub_82420E30) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::SinNative<0x833829F0u, 0x82000DB8u, 0x83382E60u>(ctx, base)) [[unlikely]] {
    __imp__sub_82420E30(ctx, base);
  }
}

extern "C" REX_FUNC(sub_824193F8) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::ExpNative<0x833C72C8u>(ctx, base)) [[unlikely]] {
    __imp__sub_824193F8(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82B3AC68) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::SmallMemcpyNative(ctx, base)) [[unlikely]] {
    __imp__sub_82B3AC68(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82465CC8) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::ShaderConstantsUploadNative<376u, 8u>(ctx, base)) [[unlikely]] {
    __imp__sub_82465CC8(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82465E28) {
  if (!CrtNativoActivo() || !fh1::crt_nativo::ShaderConstantsUploadNative<120u, 0u>(ctx, base)) [[unlikely]] {
    __imp__sub_82465E28(ctx, base);
  }
}

#endif
