// FH1-nx: the rows the settings menu adds on the Switch (docs/superpowers/specs/2026-11-05-switch-settings-menu-design.md):
// PERFORMANCE for players, DEVELOPER for the test switches of each build. Data only: settings_menu.cpp makes the rows,
// tools/tests/host_config_fh1nx_test.cpp checks the tables. A new test switch is one line in kDesarrollo.
#pragma once

#include <array>
#include <cstdint>
#include <utility>

namespace fh1nx::menu {

// One choice: its label and up to four settings it writes, as TOML literals (strings quoted). Unused: {nullptr, nullptr}.
struct OpcionFila {
  const char* etiqueta = nullptr;
  std::array<std::pair<const char*, const char*>, 4> valores{};
};
// A row of choices. Unused options have no label.
struct Fila {
  const char* etiqueta = nullptr;
  std::array<OpcionFila, 9> opciones{};
};
// An on/off row.
struct Interruptor {
  const char* etiqueta = nullptr;
  const char* cvar = nullptr;
};

// Only settings the v0.2.0 tree has (2026-11-13; dynamic resolution is back since 2026-11-19): the rows of later work (frame pacing, FSR 1,
// the "smooth" and "20" limits, the register cap A/B) come back with that work.
#if defined(__SWITCH2__)
inline constexpr size_t kFilasRendimiento = 9;  // without VSYNC and the four of frame generation
#else
inline constexpr size_t kFilasRendimiento = 14;
#endif
inline constexpr std::array<Fila, kFilasRendimiento> kRendimiento = {{
    {"FRAME RATE LIMIT",
     {{{"30", {{{"fh1_limite_fps", "\"30\""}}}},
       {"60", {{{"fh1_limite_fps", "\"60\""}}}},
#if defined(__SWITCH2__)
       {"120", {{{"fh1_limite_fps", "\"120\""}}}},
#endif
       {"UNLIMITED", {{{"fh1_limite_fps", "\"unlimited\""}}}}}}},
#if !defined(__SWITCH2__)  // a swap interval would turn its variable refresh rate off
    // Live, at the next image; frame generation keeps its own pace while it runs.
    {"VSYNC", {{{"OFF", {{{"fh1_vsync", "false"}}}}, {"ON", {{{"fh1_vsync", "true"}}}}}}},
#endif
    // RESOLUTION is not offered: nothing in the Switch build applies fh1_resolucion_interna (AplicarAjustesGraficos is
    // not called; fh1_ajustes_graficos.h).
    {"ANTI-ALIASING",
     {{{"OFF", {{{"fh1_antialiasing", "\"off\""}, {"fh1_msaa", "0"}}}},
       {"FXAA", {{{"fh1_antialiasing", "\"fxaa\""}, {"fh1_msaa", "0"}}}},
       // SMAA 1x (reNut's, fh1_dk_smaa.cpp): the default since 2026-11-18.
       {"SMAA", {{{"fh1_antialiasing", "\"smaa\""}, {"fh1_msaa", "0"}}}},
       // The game's own MSAA (docs/msaa-plan.md): live, applied at the end of the next Swap (a one-frame hitch).
       {"2X MSAA", {{{"fh1_antialiasing", "\"off\""}, {"fh1_msaa", "2"}}}},
       {"4X MSAA", {{{"fh1_antialiasing", "\"off\""}, {"fh1_msaa", "4"}}}}}}},
    // Dynamic resolution (fh1_dk_destinos.cpp): the 3D image goes down to this share of 1280x720 when the GPU's time a frame
    // is over the budget and back up when it fits again; live. The share is the lowest it goes (70 % = 896x504, the default; the
    // veinte31 log wanted about 65 % for 30 FPS at 2,000 draws).
    {"DYNAMIC RESOLUTION",
     {{{"OFF", {{{"fh1_dk_dr", "false"}}}},
       {"50%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.5"}}}},
       {"60%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.6"}}}},
       {"65%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.65"}}}},
       {"70%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.7"}}}},
       {"75%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.75"}}}},
       {"85%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.85"}}}},
       {"90%", {{{"fh1_dk_dr", "true"}, {"fh1_dk_dr_min", "0.9"}}}}}}},
    // Port 728 (renut-ultimate): output upscaler when dynamic resolution is below 1.0x (live).
    {"UPSCALING",
     {{{"SHARPEN", {{{"fh1_upscale", "\"sharpen\""}}}},
       {"BILINEAR", {{{"fh1_upscale", "\"bilinear\""}}}},
       {"FSR 1 LITE", {{{"fh1_upscale", "\"fsr_lite\""}}}},
       {"FSR 1 FULL", {{{"fh1_upscale", "\"fsr_full\""}}}},
       {"NEAREST", {{{"fh1_upscale", "\"nearest\""}}}}}}},
#if !defined(__SWITCH2__)  // its shaders are the first Switch's (lsfg::Planned is false there)
    // Ports 731-733 / 750 (renut-ultimate): LSFG 2x frame generation (live; requires sdmc:/config/lsfg/Cache/Deko3D).
    {"FRAME GENERATION",
     {{{"OFF", {{{"fh1_lsfg", "\"off\""}}}},
       {"30 X2", {{{"fh1_lsfg", "\"30x2\""}}}},
       {"25 X2", {{{"fh1_lsfg", "\"25x2\""}}}},
       {"20 X2", {{{"fh1_lsfg", "\"20x2\""}}}}}}},
    {"LSFG QUALITY",
     {{{"PERFORMANCE", {{{"fh1_lsfg_quality", "\"performance\""}}}},
       {"QUALITY", {{{"fh1_lsfg_quality", "\"quality\""}}}}}}},
    {"LSFG MOTION DETAIL",
     {{{"QUARTER", {{{"fh1_lsfg_flow", "4"}}}},
       {"HALF", {{{"fh1_lsfg_flow", "2"}}}},
       {"FULL", {{{"fh1_lsfg_flow", "1"}}}}}}},
    // The generated frame's lines, scaled to the screen; never more than the screen's own.
    {"LSFG FRAME SIZE",
     {{{"540P", {{{"fh1_lsfg_max_height", "540"}}}},
       {"720P", {{{"fh1_lsfg_max_height", "720"}}}},
       {"1080P", {{{"fh1_lsfg_max_height", "1080"}}}}}}},
#endif
    // How often the cube map the cars reflect is redrawn (pinyon_shift_fh1_env_map_rate: 1 is the game's own rate; the
    // Switch default is 1/4, which looks the same for ~2 ms a frame). Live.
    {"REFLECTION RATE",
     {{{"FULL", {{{"pinyon_shift_fh1_env_map_rate", "1.0"}}}},
       {"1/2", {{{"pinyon_shift_fh1_env_map_rate", "0.5"}}}},
       {"1/4", {{{"pinyon_shift_fh1_env_map_rate", "0.25"}}}},
       {"1/8", {{{"pinyon_shift_fh1_env_map_rate", "0.125"}}}}}}},
    // RELEASE: app/fh1_release.toml's values; FULL: -1, the game's own.
    {"AI CAR DETAIL",
     {{{"RELEASE",
        {{{"fh1_coches_ia_lod_min", "2"}, {"fh1_coches_lod_cerca", "8.0"}, {"fh1_coches_lod_lejos", "13.0"},
          {"fh1_coches_lod_muy_lejos", "25.0"}}}},
       {"FULL",
        {{{"fh1_coches_ia_lod_min", "-1"}, {"fh1_coches_lod_cerca", "-1"}, {"fh1_coches_lod_lejos", "-1"},
          {"fh1_coches_lod_muy_lejos", "-1"}}}}}}},
    {"AI PHYSICS",
     {{{"FAST", {{{"fh1_fisica_ia_factor", "2.0"}}}},
       {"FULL", {{{"fh1_fisica_ia_factor", "1.0"}}}}}}},
    // REDUCED: the 2026-11-05 race cuts; FULL: -1, the game's own (a save never deletes lines).
    {"RACE DETAIL",
     {{{"REDUCED",
        {{{"fh1_publico_cantidad", "0.5"}, {"fh1_publico_sprites_distancia", "0.6"},
          {"fh1_trafico_lod_distancia", "0.6"}, {"fh1_hierba_distancia", "0.6"}}}},
       {"FULL",
        {{{"fh1_publico_cantidad", "-1"}, {"fh1_publico_sprites_distancia", "-1"}, {"fh1_trafico_lod_distancia", "-1"},
          {"fh1_hierba_distancia", "-1"}}}}}}},
    // Native Forza Horizon-styled FPS overlay (fh1_fps_overlay.cpp): single draw in the presenter, zero overhead when off,
    // touch-draggable in handheld mode. Live.
    {"SHOW FPS",
     {{{"OFF", {{{"fh1_fps_overlay", "\"off\""}}}},
       {"ON", {{{"fh1_fps_overlay", "\"on\""}}}},
       {"DETAILED", {{{"fh1_fps_overlay", "\"detailed\""}}}}}}},
}};

// CONTROLS, both consoles, live (the SDK's switch_input_driver.cpp).
inline constexpr std::array<Fila, 2> kControles = {{
    // By letter, the Switch's A is the Xbox's A; by position, the Switch's B is (the bottom button on both pads).
    {"FACE BUTTONS",
     {{{"BY LETTER", {{{"input_xbox_layout", "false"}}}}, {"BY POSITION", {{{"input_xbox_layout", "true"}}}}}}},
    // Also L + R + right stick click (fh1_menu.cpp).
    {"RIGHT STICK TRIGGERS",
     {{{"OFF", {{{"input_right_stick_triggers", "false"}}}}, {"ON", {{{"input_right_stick_triggers", "true"}}}}}}},
}};

// After the PERFORMANCE table: ON draws trees, bushes and wire fences into the shadow maps (the cvar's false).
inline constexpr Interruptor kSombrasArboles = {"TREE SHADOWS", "fh1_sombras_sin_vegetacion"};
// Live toggle for the post-process motion blur pass (saves ~1.65 ms GPU at native 720p when off).
inline constexpr Interruptor kMotionBlur = {"MOTION BLUR", "fh1_motion_blur"};

// DEVELOPER: one on/off row per test switch (the page's text points to fh1nx.toml's comments for what each does).
inline constexpr std::array<Interruptor, 2> kDesarrollo = {{
    {"PROFILER", "fh1_show_profiler"},
    {"SHADOW MINIMUM", "fh1_nativo_sombra_minimo"},
}};

// DEVELOPER rows with a few values.
inline constexpr std::array<Fila, 1> kDesarrolloFilas = {{
    {"GPU PROFILE EVERY",
     {{{"OFF", {{{"fh1_dk_perfil_gpu_s", "0"}}}},
       {"20 S", {{{"fh1_dk_perfil_gpu_s", "20"}}}},
       {"60 S", {{{"fh1_dk_perfil_gpu_s", "60"}}}}}}},
}};

// The SDK chord re-fires while the menu opens (the title's reads go to zero under the menu's input capture, so the
// chord sees a release): a toggle within 500 ms of the last one (ultimo_ms < 0: none yet) is ignored.
constexpr bool AlternarFueraDeRebote(int64_t ahora_ms, int64_t ultimo_ms) {
  return ultimo_ms < 0 || ahora_ms - ultimo_ms >= 500;
}

}  // namespace fh1nx::menu
