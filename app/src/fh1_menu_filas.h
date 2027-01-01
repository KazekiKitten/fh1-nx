// FH1-nx: the rows the settings menu adds on the Switch (docs/superpowers/specs/2026-11-05-switch-settings-menu-design.md):
// PERFORMANCE, LIGHTING and some of GAMEPLAY and AUDIO for players, DEVELOPER for the test switches of each build. Data only: settings_menu.cpp
// makes the rows, tools/tests/host_config_fh1nx_test.cpp checks the tables. A new test switch is one line in kDesarrollo.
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
  std::array<OpcionFila, 10> opciones{};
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
    // The motion search height (generated frames always draw at the screen's full size).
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
inline constexpr std::array<Fila, 3> kControles = {{
    // By letter, the Switch's A is the Xbox's A; by position, the Switch's B is (the bottom button on both pads).
    {"FACE BUTTONS",
     {{{"BY LETTER", {{{"input_xbox_layout", "false"}}}}, {"BY POSITION", {{{"input_xbox_layout", "true"}}}}}}},
    // Also L + R + right stick click (fh1_menu.cpp).
    {"RIGHT STICK TRIGGERS",
     {{{"OFF", {{{"input_right_stick_triggers", "false"}}}}, {"ON", {{{"input_right_stick_triggers", "true"}}}}}}},
    // DualSense / DualShock 4 through Controller ToolBox (fh1_ctb_triggers.cpp).
    {"ANALOG TRIGGERS (CTB)",
     {{{"OFF", {{{"input_ctb_triggers", "false"}}}}, {"ON", {{{"input_ctb_triggers", "true"}}}}}}},
}};

// LIGHTING, both consoles, live: the colour grade of the finished picture, HUD included (fh1_ajustes_graficos.h,
// Posproceso). Each value is one of its cvar's allowed ones. With every row at its default nothing is graded.
inline constexpr const char* kPersonalizado = "\"personalizado\"";
inline constexpr std::array<Fila, 5> kIluminacion = {{
    // The only row with GPU work: a few instructions a pixel in the last pass (the others are in the output table).
    {"SATURATION",
     {{{"0%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"0.00\""}}}},
       {"25%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"0.25\""}}}},
       {"50%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"0.50\""}}}},
       {"75%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"0.75\""}}}},
       {"100%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"1.00\""}}}},
       {"110%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"1.10\""}}}},
       {"120%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"1.20\""}}}},
       {"135%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"1.35\""}}}},
       {"150%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"1.50\""}}}},
       {"200%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_saturacion", "\"2.00\""}}}}}}},
    {"CONTRAST",
     {{{"70%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"0.70\""}}}},
       {"80%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"0.80\""}}}},
       {"90%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"0.90\""}}}},
       {"100%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"1.00\""}}}},
       {"110%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"1.10\""}}}},
       {"120%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"1.20\""}}}},
       {"130%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"1.30\""}}}},
       {"140%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_contraste", "\"1.40\""}}}}}}},
    // Added to the picture: 100% adds nothing.
    {"BRIGHTNESS",
     {{{"80%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"-0.20\""}}}},
       {"85%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"-0.15\""}}}},
       {"90%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"-0.10\""}}}},
       {"95%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"-0.05\""}}}},
       {"100%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"0.00\""}}}},
       {"105%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"+0.05\""}}}},
       {"110%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"+0.10\""}}}},
       {"115%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"+0.15\""}}}},
       {"120%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_brillo", "\"+0.20\""}}}}}}},
    // Over 1.0 the mid tones are lighter.
    {"GAMMA",
     {{{"0.7", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"0.70\""}}}},
       {"0.8", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"0.80\""}}}},
       {"0.9", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"0.90\""}}}},
       {"1.0", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"1.00\""}}}},
       {"1.1", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"1.10\""}}}},
       {"1.2", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"1.20\""}}}},
       {"1.3", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_gamma", "\"1.30\""}}}}}}},
    {"COLOUR TEMPERATURE",
     {{{"COOL 100%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"-1.00\""}}}},
       {"COOL 75%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"-0.75\""}}}},
       {"COOL 50%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"-0.50\""}}}},
       {"COOL 25%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"-0.25\""}}}},
       {"NEUTRAL", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"0.00\""}}}},
       {"WARM 25%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"+0.25\""}}}},
       {"WARM 50%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"+0.50\""}}}},
       {"WARM 75%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"+0.75\""}}}},
       {"WARM 100%", {{{"fh1_posproceso", kPersonalizado}, {"fh1_posproceso_temperatura", "\"+1.00\""}}}}}}},
}};

// After the PERFORMANCE table: ON draws trees, bushes and wire fences into the shadow maps (the cvar's false).
inline constexpr Interruptor kSombrasArboles = {"TREE SHADOWS", "fh1_sombras_sin_vegetacion"};
// Live toggle for the post-process motion blur pass (saves ~1.65 ms GPU at native 720p when off).
inline constexpr Interruptor kMotionBlur = {"MOTION BLUR", "fh1_motion_blur"};

// Weather and the features ported from the PC versions (docs/experimental.md). Live, except the camera. On GAMEPLAY:
inline constexpr std::array<Fila, 3> kClima = {{
    {"WEATHER",
     {{{"OFF", {{{"fh1_weather", "\"off\""}}}},
       {"DYNAMIC", {{{"fh1_weather", "\"changing\""}}}},
       {"OVERCAST", {{{"fh1_weather", "\"overcast\""}}}},
       {"RAIN", {{{"fh1_weather", "\"rain\""}}}},
       {"THUNDERSTORM", {{{"fh1_weather", "\"storm\""}}}},
       {"SNOW", {{{"fh1_weather", "\"snow\""}}}},
       {"BLIZZARD", {{{"fh1_weather", "\"blizzard\""}}}},
       {"WINTER", {{{"fh1_weather", "\"winter\""}}}}}}},
    {"COLD FRONT",
     {{{"AUTO", {{{"fh1_weather_cold_front", "\"auto\""}}}},
       {"OFF", {{{"fh1_weather_cold_front", "\"off\""}}}},
       {"ON", {{{"fh1_weather_cold_front", "\"on\""}}}}}}},
    {"RACE WEATHER",
     {{{"CLEAR", {{{"fh1_weather_race", "\"clear\""}}}},
       {"OVERCAST", {{{"fh1_weather_race", "\"overcast\""}}}},
       {"RAIN", {{{"fh1_weather_race", "\"rain\""}}}},
       {"THUNDERSTORM", {{{"fh1_weather_race", "\"storm\""}}}},
       {"SNOW", {{{"fh1_weather_race", "\"snow\""}}}},
       {"BLIZZARD", {{{"fh1_weather_race", "\"blizzard\""}}}},
       {"MATCH FREE ROAM", {{{"fh1_weather_race", "\"match\""}}}},
       {"DYNAMIC", {{{"fh1_weather_race", "\"dynamic\""}}}}}}},
}};
inline constexpr Interruptor kLimpiaparabrisas = {"WIPERS", "fh1_wipers"};
inline constexpr Interruptor kCargasCortas = {"SHORTER LOADING", "fh1_short_loading"};
inline constexpr Interruptor kCamaraInmersiva = {"IMMERSIVE CAMERA", "fh1_immersive_camera"};
inline constexpr Interruptor kCarreraPropia = {"CUSTOM RACE", "fh1_custom_race"};  // Title Update 4 only
// On LIGHTING: the world's own light, not the finished picture's.
inline constexpr Fila kLuzMundo = {
    "WORLD LIGHTING",
    {{{"CONSOLE", {{{"fh1_world_lighting", "\"console\""}}}},
      {"REALISTIC", {{{"fh1_world_lighting", "\"realistic\""}}}}}}};
// On AUDIO.
inline constexpr Fila kRadio = {
    "RADIO SWITCHING",
    {{{"ORIGINAL", {{{"fh1_radio_switch", "\"game\""}}}},
      {"FAST", {{{"fh1_radio_switch", "\"fast\""}}}},
      {"INSTANT", {{{"fh1_radio_switch", "\"instant\""}}}}}}};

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
