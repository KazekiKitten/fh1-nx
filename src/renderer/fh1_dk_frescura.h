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

// ---- Textures that come back

// A cached binding asks again at least this often, and the use is noted then (the next check can be 512 frames away).
inline constexpr uint64_t kFotogramasEnlaceMax = 60;

// Whether a texture was not drawn for a while. The game may have loaded another one into its memory since, or be about to:
// a car's cockpit gets the memory of the last car's. Its checks then start over, every frame at first.
inline bool VuelveAUsarse(uint64_t ultimo_uso, uint64_t fotograma) {
  return fotograma > ultimo_uso + kFotogramasEnlaceMax + 1;
}

// ---- Resolved textures and the game's memory

inline constexpr uint32_t kFotogramasDestinoPropio = 30;

// Whether a fetch of an old resolve is the game reading its own render target, not a texture it loaded there: the same
// shape and format, and depth (never loaded) or resolved frame after frame. The shadow map
// (1D6C5000) was given up wrongly in the paint shop (2026-12-25). A car picture is resolved once.
inline bool EsDestinoPropio(bool misma_forma, uint32_t formato_resuelta, uint32_t formato_fetch, uint32_t fotogramas_resuelta) {
  const bool profundidad = formato_resuelta == 22 || formato_resuelta == 23;  // k_24_8, k_24_8_FLOAT
  return misma_forma && formato_resuelta == formato_fetch &&
         (profundidad || fotogramas_resuelta >= kFotogramasDestinoPropio);
}

// Whether a texture last resolved `edad` frames ago can be the whole that a resolve inside its memory is a piece of. One
// that fills only part of the width (`estrecha`) is: the paint shop puts a car's side into its layout at every change,
// minutes after the layout was drawn whole, and refused, the side got a texture nobody reads and the sticker stayed where
// it was. At full width it may be a new texture: the shop makes a side again inside the dead one's memory, and of the
// same size and a whole tile row further, it went into the dead one for good and the car showed raw memory.
inline bool AdmitePiezas(uint32_t alto, uint32_t alto_pieza, uint64_t edad, bool estrecha) {
  return estrecha || edad <= (alto == alto_pieza ? 2u : 60u);
}

// Whether a resolved texture made as wide as its rows is wider than the fetch says only by their padding to 32 texels.
// Sampled whole it is stretched: the paint shop's half-size picture of a car's side (333 in rows of 352) moved each sticker
// to the right at the first blink of its highlight.
// shortcut: not for one tile (32) or less, the reflection cube's small mips: every frame, it cost the GPU 0.8 ms while driving.
inline bool EsRellenoDeFila(uint32_t ancho_fetch, uint32_t ancho) {
  return ancho > 32 && ancho_fetch < ancho && ((ancho_fetch + 31) & ~31u) == ancho;
}

// Whether an 8888 resolve is a picture of a paint job, which the game's CPU reads (it compresses the car's textures, and
// saves the layout for the workshop and the storefront): the square ones with their mips (`en_pintura`: one was just read)
// and the 256x128 picture of a vinyl group. The driving frame has none but a few 64x64 and smaller, and those are not.
inline bool EsFormaDePintura(uint32_t ancho, uint32_t alto, bool en_pintura) {
  return (ancho == alto && (ancho >= 128 || (en_pintura && ancho >= 32))) || (ancho == 256 && alto == 128);
}

// Whether an 8888 resolve during a livery bake window (Owner::kLiveryBake, 2000 ms on world/race load) is an actual
// power-of-two livery texture (1024x1024, 2048x2048, 512x512, 256x128, 512x256, 1024x512, or its mips when
// `en_pintura`). Rejects the 1280x720 front buffers, 640x360 post-process targets, bloom targets (320x192, 160x96,
// 96x64), and intermediate GPU-only car side panels (704x306, 680x414, 1888x690 / 1888x160).
inline bool EsFormaDeLivery(uint32_t ancho, uint32_t alto, bool en_pintura) {
  const auto pot2 = [](uint32_t v) { return v != 0 && (v & (v - 1u)) == 0; };
  if (!pot2(ancho) || !pot2(alto)) {
    return false;
  }
  if (ancho >= 32 && alto >= 32 && (ancho >= 128 || alto >= 128)) {
    return true;
  }
  return en_pintura && ancho >= 32 && ancho <= 64 && alto >= 1 && alto <= 64;
}

// One address's run of such resolves, frame after frame. Its first frames are read back, not all of it: the paint shop's
// editor draws its 2048x2048 layout every frame. A pause starts another run: a layout is drawn in passes, and each counts.
struct RachaPintura {
  static constexpr uint32_t kFotogramas = 8;
  static constexpr uint64_t kPausa = 4;
  uint64_t ultimo = 0;  // the last frame, plus 1; 0: none yet
  uint32_t fotogramas = 0;

  bool SeLee(uint64_t fotograma) {
    const uint64_t f = fotograma + 1;
    if (!ultimo || f > ultimo + kPausa) {
      fotogramas = 0;
    }
    fotogramas += f != ultimo || !fotogramas;
    ultimo = f;
    return fotogramas <= kFotogramas;
  }
};

}  // namespace fh1::nativo
