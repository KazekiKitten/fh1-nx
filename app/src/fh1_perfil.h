// FH1-nx: the on-screen profiler, ported from renut-nx (app/src/profiler/profiler_overlay.h, itself UnleashedRecomp's
// DrawProfiler). Toggled by fh1_show_profiler (settings menu, DEVELOPER page).
#pragma once

#include <cstdint>

namespace rex::ui {
class ImGuiDrawer;
}  // namespace rex::ui

namespace fh1::perfil {

// Each game frame, on the command thread (Deko3dCommandProcessor::IssueSwap): the GPU time of the works finished
// since the last swap, the frame limiter's sleep, and the running total of draws.
// hueco_ms: the GPU's time between two frames' works; escala: the 3D scene's dynamic resolution (1 = 720p).
// cpu_ms: the command threads' CPU in the frame (the busier one).
// More for the window, each game frame: the decoder's and the recorder's CPU (ms; negative: one thread) and the
// share of the last report interval's frames over 50 ms.
void Detalle(double decodificador_ms, double grabador_ms, double sobre_50_pct);
void AlSwap(double gpu_ms, double hueco_ms, double escala, double espera_ms, double cpu_ms, uint64_t dibujos);

// The window, on the UI thread: it exists only while fh1_show_profiler is on (see fh1_perfil.cpp for why). Instalar
// once the drawer exists (Fh1NxApp::OnCreateDialogs); Desinstalar before the drawer goes.
void Instalar(rex::ui::ImGuiDrawer* drawer);
void Desinstalar();

}  // namespace fh1::perfil
