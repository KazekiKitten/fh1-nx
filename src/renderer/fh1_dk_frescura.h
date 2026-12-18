// FH1-nx: the HUD/UI freshness rule for cached texture bindings (fh1_dk_dibujos.cpp, fh1_dk_texturas.cpp).
//
// A format-10 HUD/UI pass (forzar=true) must not trust a binding whose guest-backed textures were only validated in an
// earlier frame, by sampled bytes, or not at all: the first HUD use in a frame requires a whole current-frame
// validation. Non-guest-backed results (resolved images whose generations are checked, and empty placeholders) have
// no guest bytes that could be stale and are marked as proven when they are produced.
#pragma once

#include <cstdint>

namespace fh1::nativo {

// Whether a cache entry whose stored proof is `validado_entero` can serve a draw in `fotograma`.
inline bool FrescuraSuficiente(uint64_t validado_entero, uint64_t fotograma, bool forzar) {
  return !forzar || validado_entero == fotograma;
}

// The proof stamp to store after a validation: only a whole validation made in this frame (or a non-guest-backed
// result) is proof; sample-only, deferred and failed checks must store 0 so a HUD hit forces a whole recheck.
inline uint64_t PruebaDeFrescura(bool fresco, uint64_t fotograma) {
  return fresco ? fotograma : 0;
}

}  // namespace fh1::nativo
