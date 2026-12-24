// FH1-nx: LSFG 2x frame generation at presentation over lsfg-deko3d (Ports 731-733, 742, 750, 902, 903 of renut-ultimate).
// Runs on dedicated deko3d compute + present queues with a libnx Thread PresentWorker (never std::thread::detach).
// Soft-fails cleanly to normal real-frame presentation if shader cache is missing or Switch RAM headroom is low.
#pragma once

#include <deko3d.h>

#include <cstdint>

namespace fh1::deko {

class Dispositivo;
class Presentacion;

namespace lsfg {

// True when LSFG is requested (fh1_lsfg != "off"), UI/keyboard are closed, and the current mode/quality has not
// soft-failed (e.g. missing shader cache). Resets HoldFps() to 0 when returning false.
bool Planned(bool ui_open);

// Lock-free: true while LSFG is actively generating frames (for DR GPU budget adjustment and FPS/FG overlay).
bool Active();

// Lock-free: live presented FPS (real + generated frames) measured by PresentWorker while Active() is true (0.0 when inactive).
float ShownFps();

// Lock-free: real-frame FPS cap LSFG wants the command processor limiter to hold (30, 25, 20, or 0 when inactive).
int HoldFps();

// Lock-free: estimated GPU compute overhead in ms per real frame while Active() is true (0.0 when inactive).
double EstimatedGpuOverheadMs();

// Wait for all in-flight generated/real presents and compute work to finish, restore swapchain interval, and reset
// frame history. Safe to call when inactive.
void Drain();

// One real frame, on the painting thread: BeginFrame gives the image to draw it into (the swapchain's size, RGBA8), or
// null when LSFG cannot run (Planned is false from then on: present as usual). BeginDraw goes before the draws into it
// (the GPU waits for what still reads that image), EndDraw after them; SubmitFrame once `cmd` has been submitted.
DkImage* BeginFrame(Dispositivo& disp, const Presentacion& cadena);
void BeginDraw(DkCmdBuf cmd);
void EndDraw(DkCmdBuf cmd);
void SubmitFrame(Dispositivo& disp, Presentacion& cadena);

// Stop PresentWorker and release all LSFG queues, buffers, and images (called on presenter teardown).
void Shutdown();

}  // namespace lsfg
}  // namespace fh1::deko
