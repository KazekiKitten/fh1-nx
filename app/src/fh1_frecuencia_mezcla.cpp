// FH1-nx: the rate FMOD mixes at (fh1_audio_mezcla_hz).
//
// FMOD Ex's system constructor (sub_82F90A00) stores its software mix rate, 48000, at SystemI+1188 (`ori r3,r4,48000`,
// `stw r3,1188(r31)`, r31 the object it was given in r3); nothing in the image sets it later (no setSoftwareFormat
// call). About 38 FMOD functions read it: the output's voice format, the DSP block timing and every effect's
// coefficients, so a lower rate is one FMOD supports, not a patch of its arithmetic.
//
// Its mixing (the DSP graph, reverb, filters, mixes, channel resampling) is about half of FMOD's thread and scales
// with the rate; the stream decoders do not. At 24000 the output ring is 24 kHz and Pinyon Shift's native output
// plays each frame twice (app/pinyon/src/guest_native/fmod_output.cpp); the game's own XAudio2, when it plays FMOD's
// voice, converts the rate itself. The sound loses what is above 12 kHz.
//
// fh1_audio_mezcla_hz: 24000 (the default since 2026-10-28: FMOD's thread 26.0 -> 14.5 ms a frame on the console, the
// player heard no difference) or 48000 (FMOD's own rate). Read once, when FMOD is created at boot.

#include <bit>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

REXCVAR_DEFINE_INT32(fh1_audio_mezcla_hz, 24000, "FH1",
                     "The rate FMOD mixes the game's sound at: 24000 (about half of FMOD's mixing work, sound above "
                     "12 kHz lost) or 48000 (the game's own)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82F90A00);

namespace {

uint8_t* Host(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

}  // namespace

extern "C" REX_FUNC(sub_82F90A00) {
  const uint32_t sistema = ctx.r3.u32;
  __imp__sub_82F90A00(ctx, base);
  static const int32_t hz = REXCVAR_GET(fh1_audio_mezcla_hz);
  if (hz != 24000 || !sistema) {
    return;
  }
  uint32_t antes;
  std::memcpy(&antes, Host(base, sistema + 1188), sizeof(antes));
  antes = std::byteswap(antes);
  if (antes != 48000) {
    REXLOG_WARN("[audio] FMOD's mix rate at {:08X}+1188 is {}, not 48000: left as it is", sistema, antes);
    return;
  }
  const uint32_t nueva = std::byteswap(uint32_t(24000));
  std::memcpy(Host(base, sistema + 1188), &nueva, sizeof(nueva));
  REXLOG_INFO("[audio] FMOD mixes at 24000 Hz (fh1_audio_mezcla_hz)");
}
