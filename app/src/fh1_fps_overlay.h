// FH1-nx: native zero-overhead Forza Horizon-styled FPS overlay.
//
// Drawn in a single indexed draw call inside PresentadorDeko3d::PaintAndPresentImpl using the game's
// own vector fonts from Fonts.zip (eru_vector_aa.dt + bru_vector_aa.dt) packed into one RGBA8 atlas.
// Registers no UIDrawer so the presenter stays in PaintMode::kGuestOutputThreadImmediately during gameplay.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>

#include "fh1_fps_overlay_core.h"

namespace rex::ui {
class Window;
}  // namespace rex::ui

namespace fh1::fps_overlay {

// Called once at startup on the UI thread (Fh1NxApp::OnPostSetup).
void Configurar(std::filesystem::path game_data_root, std::filesystem::path config_path,
                std::function<rex::ui::Window*()> obtener_ventana);

// Called at shutdown on the UI thread (Fh1NxApp::OnShutdown), before the presenter and window are destroyed.
void Apagar();

// Fast single relaxed atomic load: true when fh1_fps_overlay != "off".
bool Activo();

// Called once per game swap on the command/recorder thread (Deko3dCommandProcessor::VolcadoAlSwap).
// When off, returns immediately after one relaxed atomic load.
void AlSwap(uint64_t ahora_ns, float gpu_ms, float cpu_ms, float dec_ms, float rec_ms, float dr_scale,
            uint32_t frame_draws);

struct CuadroOverlay {
  bool dibujar = false;
  // Current baked RGBA8 font+white atlas; presenter uploads only when atlas_version changes.
  const uint8_t* atlas_rgba = nullptr;
  uint32_t atlas_w = 0;
  uint32_t atlas_h = 0;
  uint64_t atlas_version = 0;
  // Pre-built single-draw-call geometry in render-target pixel coordinates (y down, matching kVsUi).
  const Vertex* vertices = nullptr;
  uint32_t vertex_count = 0;
  const uint16_t* indices = nullptr;
  uint32_t index_count = 0;
};

// Called from PresentadorDeko3d::PaintAndPresentImpl (Presenter Paint thread or UI thread).
// Polls touch drag when `permitir_arrastre` is true, rebuilds cached geometry at 4 Hz (or live while dragging),
// and returns pointers valid until the next call.
CuadroOverlay PrepararCuadro(uint32_t rt_w, uint32_t rt_h, int32_t guest_x, int32_t guest_y,
                             uint32_t guest_w, uint32_t guest_h, bool permitir_arrastre);

}  // namespace fh1::fps_overlay
