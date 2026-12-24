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
// voice, converts the rate itself. The sound loses what is above 12 kHz (16 kHz at 32000).
//
// fh1_audio_mezcla_hz: 48000 (FMOD's own native rate, zero downgrade), 32000 (the default; about two thirds of FMOD's
// mixing work, sound above 16 kHz lost), or 24000 (about half, above 12 kHz lost). Read once, when
// FMOD is created at boot. At 32000 the native output (fmod_output.cpp, ReadBlockThird) takes 512 FMOD frames per three
// host blocks (170, 171, 171) and interpolates each output frame (cubic). The first 32000 build had no such path: the
// native output declined ("rate not 48000 or 24000"), the game's XAudio2 pass played the voice and 1.8 % of the audio
// blocks had no data (all 0.00 % at 24000 and 48000 on the native output).

#include <bit>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_tu4_natives.h"

REXCVAR_DEFINE_INT32(fh1_audio_mezcla_hz, 32000, "FH1",
                     "The rate FMOD mixes the game's sound at: 48000 (the game's own native rate), 32000 (default) "
                     "(about two thirds of FMOD's mixing work, sound above 16 kHz lost), or 24000 (about half, above "
                     "12 kHz lost)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82F90A00);

namespace {

uint8_t* Host(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

}  // namespace

extern "C" REX_FUNC(sub_82F90A00) {
  const uint32_t sistema = ctx.r3.u32;
  __imp__sub_82F90A00(ctx, base);
  static const int32_t hz = REXCVAR_GET(fh1_audio_mezcla_hz);
  if ((hz != 32000 && hz != 24000) || !sistema) {
    return;
  }
  uint32_t antes;
  std::memcpy(&antes, Host(base, sistema + 1188), sizeof(antes));
  antes = std::byteswap(antes);
  if (antes != 48000) {
    REXLOG_WARN("[audio] FMOD's mix rate at {:08X}+1188 is {}, not 48000: left as it is", sistema, antes);
    return;
  }
  const uint32_t nueva = std::byteswap(uint32_t(hz));
  std::memcpy(Host(base, sistema + 1188), &nueva, sizeof(nueva));
  REXLOG_INFO("[audio] FMOD mixes at {} Hz (fh1_audio_mezcla_hz)", hz);
}
