// FH1-nx: Strong hooks for hot FMOD leaf kernels & connection mixer (Item 3):
//   - sub_8301CC08 (FMOD_Resampler_Linear, 7.7% of Guest 82FB4AF8 Mixer)
//   - sub_82FAE0B8 (FMOD::DSPConnectionI::mix, 6.2% of Guest 82FB4AF8 Mixer)
//   - sub_82FAB740 (FMOD::DSPConnectionI::mixRamp, 4-phase volume-ramp kernel)
//   - sub_8302A1B8 (FMOD MPEG Layer-3 polyphase synthesis windowing, 5.4% of Guest 82FB4AF8 Mixer)
//
// Strong sub_X over the generated weak aliases; routed through tools/direct_calls.py --redo.
// Rollback via fh1_nativo_fmod = 0 in fh1nx.toml.

#include "fh1_fmod_nativo.h"

#include <atomic>
#include <cstdint>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(
    fh1_nativo_fmod, 1, "FH1",
    "Native FMOD resampler (sub_8301CC08), DSPConnectionI::mix (sub_82FAE0B8), and MPEG polyphase window "
    "(sub_8302A1B8): 0 recompiled copies, 1 native replacements")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

alignas(64) std::atomic<int8_t> g_fmod_nativo_activo{-1};

[[gnu::always_inline]] inline bool Activo() {
  int8_t v = g_fmod_nativo_activo.load(std::memory_order_relaxed);
  if (v < 0) [[unlikely]] {
    v = REXCVAR_GET(fh1_nativo_fmod) != 0 ? 1 : 0;
    g_fmod_nativo_activo.store(v, std::memory_order_relaxed);
  }
  return v != 0 && PPCFPSCRRegister::FixedMode();
}

}  // namespace

extern "C" REX_FUNC(sub_8301CC08) {
  if (!Activo()) [[unlikely]] {
    __imp__sub_8301CC08(ctx, base);
    return;
  }
  fh1::fmod::ResamplerLinear(ctx, base);
}

extern "C" REX_FUNC(sub_82FAE0B8) {
  if (!Activo()) [[unlikely]] {
    __imp__sub_82FAE0B8(ctx, base);
    return;
  }
  fh1::fmod::MixConnection(ctx, base);
}

extern "C" REX_FUNC(sub_82FAB740) {
  if (!Activo()) [[unlikely]] {
    __imp__sub_82FAB740(ctx, base);
    return;
  }
  fh1::fmod::RampMix(ctx, base);
}

extern "C" REX_FUNC(sub_8302A1B8) {
  if (!Activo()) [[unlikely]] {
    __imp__sub_8302A1B8(ctx, base);
    return;
  }
  fh1::fmod::MpegSynthWindow(ctx, base);
}
