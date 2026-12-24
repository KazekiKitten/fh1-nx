// FH1-nx - graphics settings in the menu (F4) that work with the native renderer.
//
// The FPS and resolution settings that do nothing are removed from the menu and the ones that work are kept.
// Measured on PC:
//   - NFSMW draws at the size of the video mode that VdQueryVideoMode returns, but it only has two:
//     1280x720 and, below that, 1024x576 (tried 854x480, 960x540, 1024x576 and 1152x648). Above
//     1280x720 it stays at 1280x720.
//   - Its pace is set by the vblank, which follows video_mode_refresh_rate: at 30 Hz it gives exactly
//     30 FPS and the game runs at normal speed (the race timer advances in real time).
//   - resolution_scale, draw_resolution_scale_x/y, vsync, anisotropic_override and swap_post_effect are
//     only read by the emulated path: with the native renderer they do nothing.
// With the gamepad, the menu makes it awkward to change free text (resolution), an integer one step at a
// time (video_mode_width/height) or a decimal (video_mode_refresh_rate). That is why the ones that work
// are offered as lists (fh1_resolucion_interna and fh1_limite_fps) and passed to the video mode at
// startup.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fh1::ajustes {

// Optional post-processing in the Graficos/Posproceso category, like the one in GoldenEye-Recomp (which only
// exists in D3D12): color grading (temperature, brightness, contrast, tint, saturation, vibrance and gamma),
// vignette and scanlines. Neutral by default (activo = false): the output stays bit-identical. Applied by the output
// pass of the native renderer; the settings menu's LIGHTING page sets the five it offers (fh1_menu_filas.h).
struct Posproceso {
  bool activo = false;
  float brillo = 0.0f;
  float contraste = 1.0f;
  float saturacion = 1.0f;
  float vibracion = 0.0f;
  float temperatura = 0.0f;
  float gamma = 1.0f;
  float tinte_r = 1.0f;
  float tinte_g = 1.0f;
  float tinte_b = 1.0f;
  float tinte = 0.0f;
  float vineta = 0.0f;
  float lineas = 0.0f;
  bool operator==(const Posproceso&) const = default;

  // One channel (0 red, 1 green, 2 blue) of a value: everything but what mixes channels. The output table holds it.
  float Canal(int canal, float x) const {
    if (!activo) {
      return x;
    }
    x += canal == 0 ? temperatura * 0.10f : canal == 2 ? -temperatura * 0.10f : 0.0f;
    x += brillo;
    x = (x - 0.5f) * contraste + 0.5f;
    x = x + (x * (canal == 0 ? tinte_r : canal == 1 ? tinte_g : tinte_b) - x) * tinte;
    return std::clamp(std::pow(std::max(x, 0.0001f), gamma > 0.0f ? 1.0f / gamma : 1.0f), 0.0f, 1.0f);
  }
  // Vibrance, vignette or scanlines (not on the LIGHTING page): SMAA's fused output does not have them.
  bool Extras() const { return activo && (vibracion != 0.0f || vineta > 0.0f || lineas > 0.0f); }
  // Work in the pixel shader after the table.
  bool PorPixel() const { return activo && (saturacion != 1.0f || Extras()); }
};

// Values in effect (the chosen preset or the custom ones). Reads the cvars with the registry lock: call
// only when VersionPosproceso changes.
Posproceso LeerPosproceso();

// Increments every time the menu changes a post-processing cvar (lock-free: it can be checked every frame).
uint64_t VersionPosproceso();

// fh1_antialiasing = fxaa (lock-free: it can be checked every frame).
bool AntialiasingFxaa();
// fh1_antialiasing = smaa (SMAA 1x on the output, fh1_dk_smaa.cpp; lock-free).
bool AntialiasingSmaa();

// Port 728 (renut-ultimate): output upscaling mode when dynamic resolution is below 1.0x.
enum class ModoEscalado : int {
  kBilinear = 0,
  kSharpen = 1,
  kFsrLite = 2,
  kFsrFull = 3,
  kNearest = 4,
};
ModoEscalado Escalado();
float FsrNitidez();  // linear factor exp2(-stops) from fh1_fsr_sharpness
float FsrPlano();    // flat early-exit threshold from fh1_fsr_flat

// Ports 731-733 / 750 (renut-ultimate): LSFG frame generation settings (lock-free).
enum class ModoLsfg : int {
  kOff = 0,
  k30x2 = 1,
  k25x2 = 2,
  k20x2 = 3,
};
ModoLsfg LsfgModo();
bool LsfgCalidad();  // false = performance (default), true = quality

// fh1_resplandor_cielo: 0 original, 1 natural, 2 suave (lock-free: it can be checked on every draw).
int ResplandorCielo();

// fh1_tratamiento_visual: 0 original, 1 suave, 2 apagado (lock-free: it can be checked on every draw).
int TratamientoVisual();

// Registers the change notifications for the live Graphics settings (post-processing, antialiasing, sky glow
// and the color filter), once at startup.
void VigilarAjustesEnVivo();

// Passes fh1_resolucion_interna and fh1_limite_fps to the video mode (video_mode_width/height,
// resolution and video_mode_refresh_rate), except the ones that come from the command line. Must run
// before the game requests the video mode.
void AplicarAjustesGraficos();

// Asks Horizon for the GPU profile fh1_switch_gpu_mhz in handheld mode (apm: the official 460.8 MHz profile, memory
// left at 1331.2 MHz). FH1-nx calls only this at startup: AplicarAjustesGraficos (nfsmw-nx's) is not wired in, and
// until 2026-10-27 the GPU was never raised (the console ran at 307.2 MHz unless something else raised it).
void PedirPerfilGpu();

// With the native renderer, removes from the menu the FPS, resolution and graphics settings that do
// nothing, and the video mode settings that the ones above replace.
void OcultarAjustesSinEfecto();

}  // namespace fh1::ajustes
