// FH1-nx: Ported stability, visual, and performance hooks from ForzaHorizon1-ReImagined (FH1RE).
// Supports both Base Retail Disc (0.0.0.10) and Title Update 4 (PINYON_SHIFT_TITLE_UPDATE_V4=1).
#pragma once

namespace fh1nx {

// Tier 1: Patches the velocity-pass pixel shader stencil threshold literal (0x3F008100 -> 0x3F000000)
// in the loaded guest image so ground stencil 128 around the player car blurs smoothly instead of
// leaving a sharp zero-velocity rectangle around the car. Safe on both Base Disc and TU4.
void PatchMotionBlurStencilThreshold();

}  // namespace fh1nx
