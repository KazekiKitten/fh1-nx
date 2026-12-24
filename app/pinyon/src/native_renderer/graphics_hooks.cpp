#include "native_renderer/graphics_hooks.h"
#include "fh1_mem_invitado.h"

#include "native_renderer/d3d_census.h"
#include "native_renderer/d3d_draw.h"

#include "fh1_guest_address.h"
#include "pinyon_shift_runtime_hooks.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/logging/macros.h>
#include <rex/perf/counter.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>
#include <rex/system/gpu_write_signal.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/thread/mutex.h>
#include <rex/types.h>

REXCVAR_DEFINE_BOOL(pinyon_shift_fh1_gpu_corpus, false, "Pinyon Shift",
                    "Sample native GPU pass and texture-request timings every 60 frames "
                    "(read by the D3D12 command processor)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(pinyon_shift_fh1_env_map_rate, 1.0,
                      "Pinyon Shift",
                      "Scales how often the dynamic cubemap that cars reflect is redrawn "
                      "(the render scenarios' EnvMapFrequencyScale; 1: the game's rate, 0: "
                      "never, reflections go dark). 1.0 (the default) is the game's own rate; lower values redraw the "
                      "cubemap less often for frame time and are a manual tradeoff (settings menu, PERFORMANCE page), not the default")
    .range(0.0, 1.0)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(pinyon_shift_fh1_shadows, !REX_PLATFORM_ANDROID, "Pinyon Shift",
                    "Draw the sun's shadows. Off sets the render scenarios' "
                    "SkipShadowMapUnlessCockpit (no shadow maps, depth pre-pass or shadow "
                    "mask: about 6.4 ms a frame on the Odin 2 Portal) and keeps the "
                    "screen's shadow mask lit. Off applies only "
                    "while the cars' lights are off (08:02 to 18:50), since it also "
                    "removes the headlights' light on the road")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(pinyon_shift_reuse_gamma_ramp, true, "Pinyon Shift",
                    "Reuse the title's gamma ramp when it is rebuilt from the same settings. "
                    "A finished gamma transition never ends, so the title rebuilds the same "
                    "ramp (up to 256 software pow calls) every frame after a fade, which "
                    "showed as hitching after races and at boot")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(pinyon_shift_skip_unchanged_device_gamma, true, "Pinyon Shift",
                    "Skip D3D's SetPWLGamma when the ramp and the device's copy are what its "
                    "last call left: it converts and compares 1,536 bytes every frame, about "
                    "30 % of the render thread, to find nothing changed")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(pinyon_shift_block_on_gpu_fence, true, "Pinyon Shift",
                    "Block the title's GPU fence polling until the command processor next "
                    "writes guest memory (bounded to 1 ms) instead of spinning")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_UINT32(pinyon_shift_gpu_fence_spin_us, 20, "Pinyon Shift",
                      "Microseconds a blocked GPU fence wait polls the fence word before "
                      "it sleeps until the command processor writes guest memory")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

// FH1-nx: the render scenarios' car and blur controls. Turning one back to the game's value needs
// a restart, since the XMLs' values are overwritten.
REXCVAR_DEFINE_BOOL(fh1_motion_blur, true, "FH1", "Motion blur (the scenarios' MotionBlur)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(fh1_motion_blur_con_dr, true, "FH1",
                    "The game's motion blur is off while dynamic resolution is on (fh1_dk_dr), and back when it is off: with it on "
                    "the velocity pass at a scaled size put blocks of a neighbouring colour along the edges of cars and signs "
                    "(2026-11-20; fh1_motion_blur = false, or DR off, took them away). Live. False: the blur stays on with DR")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_coches_conductor, true, "FH1",
                    "Draw the drivers in the cars (the scenarios' CarDrawDriver; also the player's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(fh1_coches_ia_lod_min, -1, "FH1",
                     "Best detail level for cars other than the camera's, 0 best to 5 "
                     "(CarNonFocusLODMinMax min; -1: the game's, 0)")
    .range(-1, 5)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(fh1_coches_lod1, -1, "FH1", "CarLODThresholds lod1 (-1: the game's, 2)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(fh1_coches_lod2, -1, "FH1", "CarLODThresholds lod2 (-1: the game's, 4)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(fh1_coches_lod_cuenta, -1, "FH1", "CarLODThresholds count (-1: the game's, 6)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_coches_lod_cerca, -1.0, "FH1", "CarLODTransDist near (negative: the game's, 15)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_coches_lod_lejos, -1.0, "FH1", "CarLODTransDist far (negative: the game's, 25)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_coches_lod_muy_lejos, -1.0, "FH1",
                      "CarLODTransDist veryfar (negative: the game's, 50)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// FH1-nx (docs/race-30fps-plan.md step 3): fewer draws in races without touching shadows or resolution. Each
// value scales the game's (negative: the game's own). Gameplay render scenarios (the crowd and traffic controls)
// and the track's grass distances.
REXCVAR_DEFINE_DOUBLE(fh1_publico_cantidad, -1.0, "FH1",
                      "Scale of the crowd's member counts at each detail level (CrowdLODCountScales, all four; "
                      "negative: the game's, 1)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_publico_sprites_distancia, -1.0, "FH1",
                      "CrowdSpriteDistScale: how far the crowd's sprites are drawn (negative: the game's, 1)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_trafico_lod_distancia, -1.0, "FH1",
                      "Scale of the traffic cars' detail distances (CarLODTransDistTraffic, all six; negative: the "
                      "game's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_hierba_distancia, -1.0, "FH1",
                      "Scale of the track's grass fade distances (TrackSettings GrassFadeStart/EndDistance, 250 and "
                      "280 m in Colorado; negative: the game's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
// FH1-nx (2026-11-12): TrackSettings screenAreaDistances (+1260 mainScene 350, +1264 cubeMap 70, +1268 mirror 8 in
// Colorado; the mirror's 8 against the main scene's 350 says a smaller value culls small objects sooner). The depth
// pass's value (+1272, 60) has its own setting: that pass (800-1,100 draws a heavy race frame, 2026-11-12) feeds the
// shadow mask, so a small object it drops can take the shadow of what is behind it.
REXCVAR_DEFINE_DOUBLE(fh1_area_pantalla_escena, -1.0, "FH1",
                      "Scale of the main scene's small-object distance (TrackSettings screenAreaDistances mainScene, 350 "
                      "in Colorado; smaller culls small objects sooner; negative: the game's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_area_pantalla_reflejos, -1.0, "FH1",
                      "Scale of the reflection cube's and the mirror's small-object distances (screenAreaDistances "
                      "cubeMap 70 and mirror 8; negative: the game's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_DOUBLE(fh1_area_pantalla_profundidad, -1.0, "FH1",
                      "Scale of the depth pass's small-object distance (screenAreaDistances depth, 60 in Colorado; "
                      "smaller culls small objects from the shadow mask's depth sooner; negative: the game's)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
// FH1-nx (veinte59): TrackSettings depthPassRadius (+1252, 100000 m in Colorado; identical offset on Base and TU4)
// submits far-horizon chunks into the z000 depth pre-pass even though z000 only feeds the screen-space shadow mask
// (whose cascades end at ShadowEnds[3], +384) and motion blur. Clamping to max(cvar, ShadowEnds[3] * 1.15) keeps
// 100% of real-time shadow range and cutscene/car depth intact while cutting hundreds of far-horizon depth draws.
REXCVAR_DEFINE_DOUBLE(fh1_profundidad_radio_max, 220.0, "FH1",
                      "Maximum TrackSettings depthPassRadius in metres (never clamped below 1.15x ShadowEnds[3]; "
                      "negative: the game's 100000 m)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

bool Fh1MascaraSombrasVista();  // FH1-nx: fh1_dk_destinos.cpp
bool Fh1EscalaDinamicaActiva();  // FH1-nx: fh1_dk_destinos.cpp (fh1_dk_dr)

namespace pinyon_shift::native_renderer {
namespace {

using Clock = std::chrono::steady_clock;

struct TitleEmitterSample {
  uint64_t frame;
  Clock::time_point begin;
};
thread_local std::vector<TitleEmitterSample> title_emitters;
thread_local uint64_t title_emitter_frame = 0;
thread_local uint64_t title_emitter_calls = 0;
thread_local uint64_t title_emitter_time_ns = 0;
thread_local uint64_t title_packet_count = 0;
thread_local int64_t title_first_packet_ns = 0;
thread_local int64_t title_last_packet_ns = 0;
// The gameplay render scenarios (every one sets EnvMapFrequencyScale), for
// the render settings that apply while the game runs: the reflection rate
// scales each scenario's EnvMapFrequencyScale from the value its XML set,
// and shadows off sets SkipShadowMapUnlessCockpit in each. Shadows go off
// only once the GPU backend has resolved the screen's shadow mask, so its
// texture is known and can be kept lit.
struct RenderScenario {
  uint32_t address;
  uint32_t env_control;
  float env_value;
  uint8_t skip_value;
  bool skip_set;
};
std::mutex render_scenarios_mutex;
std::vector<RenderScenario> render_scenarios;
std::vector<uint32_t> all_scenarios;  // FH1-nx: with the menus, which set no EnvMapFrequencyScale
float applied_env_rate = 1.0f;
bool shadows_skipped = false;

// SkipShadowMapUnlessCockpit (id 35) is embedded in each scenario at +0x194;
// bit 35 of the bitset at +36 marks it set by the scenario.
constexpr uint32_t kSkipShadowOffset = 0x194, kSkipShadowVtable = FH1_ADDR(0x8223C6C4u);
constexpr uint32_t kSetBitsOffset = 40, kSkipShadowBit = 1u << 3;

uint8_t* SkipShadowControl(rex::memory::Memory* memory, uint32_t scenario) {
  auto* skip = memory->TranslateVirtual<uint8_t*>(scenario + kSkipShadowOffset);
  return rex::byte_swap(*reinterpret_cast<uint32_t*>(skip)) == kSkipShadowVtable ? skip
                                                                                  : nullptr;
}

void SetShadowsSkipped(rex::memory::Memory* memory, const RenderScenario& scenario,
                       bool skipped) {
  uint8_t* skip = SkipShadowControl(memory, scenario.address);
  if (!skip) return;
  skip[4] = skipped ? 1 : scenario.skip_value;
  auto* set_bits = memory->TranslateVirtual<uint32_t*>(scenario.address + kSetBitsOffset);
  uint32_t bits = rex::byte_swap(*set_bits) & ~kSkipShadowBit;
  if (skipped || scenario.skip_set) bits |= kSkipShadowBit;
  *set_bits = rex::byte_swap(bits);
}

void SetEnvMapRate(rex::memory::Memory* memory, const RenderScenario& scenario, float rate) {
  const float value = scenario.env_value * rate;
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  memory->TranslateVirtual<uint32_t*>(scenario.env_control)[1] = rex::byte_swap(bits);
}

// SkipShadowMapUnlessCockpit also drops the headlights' projected pool on
// the road (#532), so shadows off only applies while the cars' lights are
// off: the track's SwitchOnLights curve is zero from 08:02 to 18:50.
bool CarLightsOn() {
  const double seconds = PinyonShiftGameSecondsOfDay();
  return seconds >= 0.0 && (seconds < 482.0 * 60.0 || seconds > 1130.0 * 60.0);
}

// Called with render_scenarios_mutex held.
// FH1-nx: the deko3d renderer keeps the mask as a resolved image, so it serves the lit mask itself
// (PrepararTextura) instead of filling guest memory; shadows go off once it has seen one real resolve.
void KeepShadowsOff(rex::memory::Memory* memory) {
  if (shadows_skipped || !Fh1MascaraSombrasVista()) return;
  for (const RenderScenario& scenario : render_scenarios) {
    SetShadowsSkipped(memory, scenario, true);
  }
  shadows_skipped = true;
  REXLOG_INFO("Shadows off: {} render scenarios", render_scenarios.size());
}

// FH1-nx: a scenario's control by offset, checked by vtable, marked as set by the scenario
// (bitset at +36, as sub_82D81118 does it; the id is what the control's vtable slot 0 returns).
uint8_t* MarkedControl(rex::memory::Memory* memory, uint32_t scenario, uint32_t offset,
                       uint32_t vtable, uint32_t id) {
  auto* control = memory->TranslateVirtual<uint8_t*>(scenario + offset);
  if (rex::byte_swap(*reinterpret_cast<uint32_t*>(control)) != vtable) return nullptr;
  auto* bits = memory->TranslateVirtual<uint32_t*>(scenario + 36 + (id / 32) * 4);
  const uint32_t old_bits = rex::byte_swap(*bits);
  // Written once: the XML loader rewrites this word too, unlocked.
  if (!(old_bits & (1u << (id % 32)))) *bits = rex::byte_swap(old_bits | (1u << (id % 32)));
  return control;
}

void StoreBig32(uint8_t* field, uint32_t value) {
  value = rex::byte_swap(value);
  std::memcpy(field, &value, sizeof(value));
}

// FH1-nx: the toml's options over what the XMLs set. Repeated every frame because an XML still
// loading can overwrite a control after its scenario is first seen; it is a handful of stores.
// What a scenario's MotionBlur control held before dynamic resolution switched it off, so it can come back live.
struct BlurGuardado {
  bool marcado;
  uint8_t valor;
};
std::unordered_map<uint32_t, BlurGuardado> blur_guardado;

// The motion blur: off for good with fh1_motion_blur = false, and off while dynamic resolution is on (fh1_motion_blur_con_dr).
void ApplyMotionBlur(rex::memory::Memory* memory) {
  const bool fuera = !REXCVAR_GET(fh1_motion_blur) || (REXCVAR_GET(fh1_motion_blur_con_dr) && Fh1EscalaDinamicaActiva());
  for (uint32_t scenario : all_scenarios) {
    if (fuera) {
      auto* control = memory->TranslateVirtual<uint8_t*>(scenario + 76);
      if (rex::byte_swap(*reinterpret_cast<uint32_t*>(control)) != FH1_ADDR(0x8223C1CCu)) continue;
      const uint32_t mascara = 1u << (4 % 32);
      const bool marcado = (rex::byte_swap(*memory->TranslateVirtual<uint32_t*>(scenario + 36)) & mascara) != 0;
      if (blur_guardado.find(scenario) == blur_guardado.end()) blur_guardado[scenario] = {marcado, control[4]};
      // All the scenarios, marked as set: only 7 XMLs set MotionBlur.
      if (uint8_t* c = MarkedControl(memory, scenario, 76, FH1_ADDR(0x8223C1CCu), 4)) c[4] = 0;
    } else if (const auto it = blur_guardado.find(scenario); it != blur_guardado.end()) {
      auto* control = memory->TranslateVirtual<uint8_t*>(scenario + 76);
      if (rex::byte_swap(*reinterpret_cast<uint32_t*>(control)) == FH1_ADDR(0x8223C1CCu)) {
        control[4] = it->second.valor;
        if (!it->second.marcado) {
          auto* bits = memory->TranslateVirtual<uint32_t*>(scenario + 36);
          *bits = rex::byte_swap(rex::byte_swap(*bits) & ~(1u << (4 % 32)));
        }
      }
      blur_guardado.erase(it);
    }
  }
}

void ApplyScenarioOptions(rex::memory::Memory* memory) {
  ApplyMotionBlur(memory);
  const bool driver = REXCVAR_GET(fh1_coches_conductor);
  const int32_t lod_min = REXCVAR_GET(fh1_coches_ia_lod_min);
  const int32_t thresholds[3] = {REXCVAR_GET(fh1_coches_lod1), REXCVAR_GET(fh1_coches_lod2),
                                 REXCVAR_GET(fh1_coches_lod_cuenta)};
  const float distances[3] = {float(REXCVAR_GET(fh1_coches_lod_cerca)),
                              float(REXCVAR_GET(fh1_coches_lod_lejos)),
                              float(REXCVAR_GET(fh1_coches_lod_muy_lejos))};
  const bool any_threshold = thresholds[0] >= 0 || thresholds[1] >= 0 || thresholds[2] >= 0;
  const bool any_distance = distances[0] >= 0 || distances[1] >= 0 || distances[2] >= 0;
  if (driver && lod_min < 0 && !any_threshold && !any_distance) return;
  // Gameplay scenarios only: the showroom and menus keep the full car.
  for (const RenderScenario& s : render_scenarios) {
    if (!driver) {
      if (uint8_t* c = MarkedControl(memory, s.address, 84, FH1_ADDR(0x8223C228u), 5)) c[4] = 0;
    }
    if (any_threshold) {
      if (uint8_t* c = MarkedControl(memory, s.address, 124, FH1_ADDR(0x8223BE00u), 7)) {
        for (int i = 0; i < 3; i++) {
          if (thresholds[i] >= 0) StoreBig32(c + 4 + i * 4, uint32_t(thresholds[i]));
        }
      }
    }
    if (lod_min >= 0) {
      if (uint8_t* c = MarkedControl(memory, s.address, 152, FH1_ADDR(0x8223BE68u), 9)) {
        StoreBig32(c + 4, uint32_t(lod_min));
      }
    }
    if (any_distance) {
      if (uint8_t* c = MarkedControl(memory, s.address, 164, FH1_ADDR(0x8223BEA0u), 10)) {
        for (int i = 0; i < 3; i++) {
          if (distances[i] < 0) continue;
          uint32_t bits;
          std::memcpy(&bits, &distances[i], sizeof(bits));
          StoreBig32(c + 4 + i * 4, bits);
        }
      }
    }
  }
}

// FH1-nx: the race cuts (fh1_publico_*, fh1_trafico_lod_distancia, fh1_hierba_distancia). A control is found by its
// class's vtable (slot 0 returns the id, slot 2 the XML name: CarLODTransDistTraffic 11 at 0x8223BEE4,
// CrowdSpriteDistScale 27 at 0x8223C550, CrowdLODCountScales 28 at 0x8223BF5C), its floats from +4. Scaled once, as
// the game loads the control (PinyonShiftRenderSettingLoaded): never written again, so a scenario the game frees and
// reuses is never touched (they were written every frame until 2026-11-06).
struct CorteControl {
  uint32_t id, vtable, floats;
  double (*escala)();
};
const CorteControl kCortes[] = {
    {11, FH1_ADDR(0x8223BEE4u), 6, [] { return REXCVAR_GET(fh1_trafico_lod_distancia); }},
    {27, FH1_ADDR(0x8223C550u), 1, [] { return REXCVAR_GET(fh1_publico_sprites_distancia); }},
    {28, FH1_ADDR(0x8223BF5Cu), 4, [] { return REXCVAR_GET(fh1_publico_cantidad); }},
};

float LoadFloat(const uint8_t* p) {
  uint32_t bits;
  std::memcpy(&bits, p, sizeof(bits));
  bits = rex::byte_swap(bits);
  float value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}
void StoreFloat(uint8_t* p, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  bits = rex::byte_swap(bits);
  std::memcpy(p, &bits, sizeof(bits));
}

// A control the game has just loaded: scaled when it is one of the race cuts.
void ApplyRaceCutOnLoad(uint8_t* control) {
  const uint32_t vtable = rex::byte_swap(*reinterpret_cast<const uint32_t*>(control));
  for (const CorteControl& corte : kCortes) {
    const double escala = corte.escala();
    if (vtable != corte.vtable || escala < 0) continue;
    for (uint32_t i = 0; i < corte.floats; ++i) {
      StoreFloat(control + 4 + i * 4, float(LoadFloat(control + 4 + i * 4) * escala));
    }
  }
}

// FH1-nx: what each gameplay scenario holds, once, before the options touch it, to check the
// offsets against the XMLs (lod1=2 lod2=4 count=6, min 0 max 5, 15/25/50). A scenario whose XML
// is still loading can show defaults.
void LogScenarioValues(rex::memory::Memory* memory) {
  static size_t logged = 0;
  for (; logged < render_scenarios.size(); logged++) {
    const uint32_t a = render_scenarios[logged].address;
    const auto word = [&](uint32_t offset) {
      return rex::byte_swap(*memory->TranslateVirtual<uint32_t*>(a + offset));
    };
    const auto real = [&](uint32_t offset) {
      const uint32_t bits = word(offset);
      float value;
      std::memcpy(&value, &bits, sizeof(value));
      return value;
    };
    REXLOG_INFO("Scenario {:08X}: blur {} driver {} lod {} {} {} nonfocus {} {} dist {} {} {}", a,
                *memory->TranslateVirtual<uint8_t*>(a + 80),
                *memory->TranslateVirtual<uint8_t*>(a + 88), word(128), word(132), word(136),
                word(156), word(160), real(168), real(172), real(176));
  }
}

// Once a frame: brings the scenarios to the settings' current values.
void ApplyRenderSettings() {
  auto* memory = rex::system::kernel_state()->memory();
  std::lock_guard<std::mutex> lock(render_scenarios_mutex);
  LogScenarioValues(memory);
  ApplyScenarioOptions(memory);
  const float rate = float(REXCVAR_GET(pinyon_shift_fh1_env_map_rate));
  if (rate != applied_env_rate) {
    for (const RenderScenario& scenario : render_scenarios) SetEnvMapRate(memory, scenario, rate);
    applied_env_rate = rate;
  }
  if (!REXCVAR_GET(pinyon_shift_fh1_shadows) && !CarLightsOn()) {
    KeepShadowsOff(memory);
  } else if (shadows_skipped) {
    for (const RenderScenario& scenario : render_scenarios) {
      SetShadowsSkipped(memory, scenario, false);
    }
    shadows_skipped = false;
    REXLOG_INFO("Shadows on");
  }
}

}  // namespace

}  // namespace pinyon_shift::native_renderer

using pinyon_shift::native_renderer::Clock;
using namespace pinyon_shift::native_renderer;

// FH1's sole VdSwap call is the source-frame boundary used by the real-frame
// presentation and performance gates. It intentionally changes no guest state.
void PinyonShiftObserveGraphicsFrame() {
  if (rex::perf::CriticalPathTraceEnabled() &&
      (title_emitter_calls || title_packet_count)) {
    rex::perf::TraceCriticalPath("title_emitter", int64_t(title_emitter_frame),
                                 int64_t(title_emitter_time_ns),
                                 int64_t(title_emitter_calls));
    rex::perf::TraceCriticalPath("pm4_publish", int64_t(title_emitter_frame),
                                 int64_t(title_packet_count), title_first_packet_ns,
                                 title_last_packet_ns);
  }
  ApplyRenderSettings();
  PinyonShiftNoteTitleSwap();
  PROFILE_SOURCE_FRAME();
  title_emitter_frame = uint64_t(rex::perf::GetTotalCounter(
      rex::perf::CounterId::kSourceFrameCount));
  title_emitter_calls = title_emitter_time_ns = title_packet_count = 0;
  title_first_packet_ns = title_last_packet_ns = 0;
  rex::perf::TraceCriticalPath("source_frame", int64_t(title_emitter_frame));
  D3dCensusFrame();
  D3dDrawFrame();
}

void PinyonShiftObserveTitleDrawEmitterBegin() {
  if (rex::perf::CriticalPathTraceEnabled()) {
    title_emitters.push_back({uint64_t(rex::perf::GetTotalCounter(
                                  rex::perf::CounterId::kSourceFrameCount)),
                              Clock::now()});
  }
}

// The same hook with the registers the D3D census (DL-0.1) reads: this is its
// draw entry 5. The registerless form above stays for builds whose generated
// code predates the census.
void PinyonShiftObserveTitleDrawEmitterBegin(PPCRegister& r1, PPCRegister& r3, uint64_t& lr) {
  PinyonShiftObserveTitleDrawEmitterBegin();
  D3dCensusDrawEntry(5, r1.u32, r3.u32, uint32_t(lr));
}

void PinyonShiftObserveTitleDrawEmitterEnd() {
  if (!rex::perf::CriticalPathTraceEnabled() || title_emitters.empty()) {
    return;
  }
  const auto sample = title_emitters.back();
  title_emitters.pop_back();
  title_emitter_frame = sample.frame;
  ++title_emitter_calls;
  title_emitter_time_ns += uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - sample.begin)
          .count());
}

void PinyonShiftObserveTitleDrawPacketPublish(PPCRegister&, PPCRegister&, PPCRegister&) {
  if (!rex::perf::CriticalPathTraceEnabled()) {
    return;
  }
  const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             Clock::now().time_since_epoch())
                             .count();
  if (!title_packet_count) {
    title_first_packet_ns = now_ns;
  }
  title_last_packet_ns = now_ns;
  ++title_packet_count;
}

// 0x829F04A8 is the predicate FH1's D3D fence waits (sub_823E91F0 and six
// other loops) call while the GPU fence word has not reached their target.
// r3 is the wait record: +0 the device, +8 the fence value last seen. The
// device keeps a pointer to the fence word at +11024 (written by the
// command processor's EVENT_WRITE_SHD) and a lost-device flag at bit 1 of
// +11069. The predicate spins briefly and checks its own no-progress
// timeout; this blocks first, until the command processor writes guest
// memory, so the loop re-checks the fence without burning the core. The
// 1 ms bound keeps the predicate's timeout and kick logic running.
// FH1-nx (2026-11-14): the title's fence waits, for the command threads' report (fh1_dk_graphics.cpp): calls of the
// predicate with the fence not reached, the ones that blocked, and the time blocked.
std::atomic<uint64_t> g_fh1_fence_wait_calls{0}, g_fh1_fence_wait_blocks{0}, g_fh1_fence_wait_ns{0};

void PinyonShiftGpuFenceWait(PPCRegister& r3) {
  if (!REXCVAR_GET(pinyon_shift_block_on_gpu_fence)) {
    return;
  }
  auto* memory = rex::system::kernel_state()->memory();
  // Through TranslateVirtual: the fence word is in the 0xE0000000 physical
  // view, whose host mapping is offset.
  auto load = [memory](uint32_t address) {
    return rex::byte_swap(
        std::atomic_ref<uint32_t>(*memory->TranslateVirtual<uint32_t*>(address))
            .load(std::memory_order_acquire));
  };
  const uint32_t device = load(r3.u32);
  if (!device || (*memory->TranslateVirtual(device + 11069) & 0x2)) {
    return;
  }
  const uint32_t fence_address = load(device + 11024);
  const uint32_t last_seen = load(r3.u32 + 8);
  if (!fence_address || load(fence_address) != last_seen) {
    return;
  }
  g_fh1_fence_wait_calls.fetch_add(1, std::memory_order_relaxed);
  // Fences a few microseconds away are cheaper to catch spinning. Use the hardware tick counter
  // (cntpct_el0 on Switch) instead of steady_clock::now() (clock_gettime syscall) per iteration.
  static const uint64_t kTickFreq = rex::chrono::Clock::QueryHostTickFrequency();
  const uint32_t spin_us = REXCVAR_GET(pinyon_shift_gpu_fence_spin_us);
  const uint64_t spin_ticks = (uint64_t(spin_us) * kTickFreq) / 1'000'000ull;
  const uint64_t spin_start = rex::chrono::Clock::QueryHostTickCount();
  for (;;) {
    if (load(fence_address) != last_seen) {
      return;
    }
    if (rex::chrono::Clock::QueryHostTickCount() - spin_start >= spin_ticks) {
      break;
    }
#if defined(__aarch64__) || defined(_M_ARM64)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__) || defined(_M_X64)
    __builtin_ia32_pause();
#endif
  }
  const uint32_t sequence = rex::system::GpuWriteSequence();
  if (load(fence_address) != last_seen) {
    return;
  }
  const uint64_t wait_start = rex::chrono::Clock::QueryHostTickCount();
  rex::system::WaitForGpuWrite(sequence, std::chrono::milliseconds(1));
  const uint64_t wait_ticks = rex::chrono::Clock::QueryHostTickCount() - wait_start;
  const uint64_t wait_ns =
      uint64_t((__uint128_t(wait_ticks) * 1'000'000'000ull) / (kTickFreq ? kTickFreq : 1ull));
  g_fh1_fence_wait_blocks.fetch_add(1, std::memory_order_relaxed);
  g_fh1_fence_wait_ns.fetch_add(wait_ns, std::memory_order_relaxed);
  PERF_counter_inc(kTitleGpuFenceWaitCount);
  PERF_counter_add(kTitleGpuFenceWaitNs, int64_t(wait_ns));
}

// After the title loads a DynamicRenderSettings control from a render
// scenario's XML (r30 the control, r26 the scenario): records each gameplay
// scenario by its EnvMapFrequencyScale (how often the dynamic cubemap that
// cars reflect is redrawn, the control's float at +4) and applies the
// reflection rate and shadow settings to it.
void PinyonShiftRenderSettingLoaded(PPCRegister& r26, PPCRegister& r30) {
  auto* memory = rex::system::kernel_state()->memory();
  auto* control = memory->TranslateVirtual<uint32_t*>(r30.u32);
  ApplyRaceCutOnLoad(reinterpret_cast<uint8_t*>(control));
  {
    std::lock_guard<std::mutex> lock(render_scenarios_mutex);
    if (std::find(all_scenarios.begin(), all_scenarios.end(), r26.u32) == all_scenarios.end()) {
      all_scenarios.push_back(r26.u32);
    }
  }
  if (rex::byte_swap(control[0]) != FH1_ADDR(0x8223C5F4u)) return;
  RenderScenario scenario = {r26.u32, r30.u32, 0.0f, 0, false};
  const uint32_t bits = rex::byte_swap(control[1]);
  std::memcpy(&scenario.env_value, &bits, sizeof(bits));
  if (const uint8_t* skip = SkipShadowControl(memory, r26.u32)) {
    scenario.skip_value = skip[4];
    scenario.skip_set = (rex::byte_swap(*memory->TranslateVirtual<uint32_t*>(
                             r26.u32 + kSetBitsOffset)) &
                         kSkipShadowBit) != 0;
  }
  std::lock_guard<std::mutex> lock(render_scenarios_mutex);
  if (render_scenarios.empty()) {
    applied_env_rate = float(REXCVAR_GET(pinyon_shift_fh1_env_map_rate));
  }
  render_scenarios.push_back(scenario);
  SetEnvMapRate(memory, scenario, applied_env_rate);
  if (shadows_skipped) SetShadowsSkipped(memory, scenario, true);
}

// FH1-nx (fh1_hierba_distancia): the track settings' loader (Base sub_82D505C0 / TU4 sub_82E128B8, r3 the settings,
// through their vtable) stores GrassFadeStartDistance at +728 and GrassFadeEndDistance at +732. Wrapped here instead
// of hooked, so the generated code (and its PGO profile) stays as it is. Scaled once, after the loader.
#if defined(PINYON_SHIFT_TITLE_UPDATE_V4) && PINYON_SHIFT_TITLE_UPDATE_V4
#define FH1_TRACK_SETTINGS_LOAD sub_82E128B8
#define FH1_IMP_TRACK_SETTINGS_LOAD __imp__sub_82E128B8
#else
#define FH1_TRACK_SETTINGS_LOAD sub_82D505C0
#define FH1_IMP_TRACK_SETTINGS_LOAD __imp__sub_82D505C0
#endif
extern "C" REX_FUNC(FH1_IMP_TRACK_SETTINGS_LOAD);
extern "C" REX_FUNC(FH1_TRACK_SETTINGS_LOAD) {
  const uint32_t ajustes = ctx.r3.u32;
  FH1_IMP_TRACK_SETTINGS_LOAD(ctx, base);
  uint8_t* a = rex::system::kernel_state()->memory()->TranslateVirtual<uint8_t*>(ajustes);
  const auto escalar_area = [&](uint32_t desplazamiento, double escala, const char* nombre) {
    const float valor = LoadFloat(a + desplazamiento);
    if (escala < 0 || !(valor > 0 && valor < 100000)) return;  // not set, or not a distance
    StoreFloat(a + desplazamiento, float(valor * escala));
    REXLOG_INFO("[recortes] track settings {:08X}: screenAreaDistances {} {} -> {}", ajustes, nombre, valor,
                valor * escala);
  };
  escalar_area(1260, REXCVAR_GET(fh1_area_pantalla_escena), "mainScene");
  escalar_area(1264, REXCVAR_GET(fh1_area_pantalla_reflejos), "cubeMap");
  escalar_area(1268, REXCVAR_GET(fh1_area_pantalla_reflejos), "mirror");
  escalar_area(1272, REXCVAR_GET(fh1_area_pantalla_profundidad), "depth");
  const double radio_prof_max = REXCVAR_GET(fh1_profundidad_radio_max);
  if (radio_prof_max > 0.0) {
    const float radio_actual = LoadFloat(a + 1252);
    float fin_sombra = 0.0f;
    for (uint32_t off = 372; off <= 384; off += 4) {
      const float se = LoadFloat(a + off);
      if (se > fin_sombra && se < 500.0f) fin_sombra = se;
    }
    const float limite = std::max(float(radio_prof_max), fin_sombra > 10.0f ? fin_sombra * 1.15f : 0.0f);
    if (radio_actual > limite && radio_actual <= 1000000.0f) {
      StoreFloat(a + 1252, limite);
      REXLOG_INFO("[recortes] track settings {:08X}: depthPassRadius {} -> {} m (shadowEnd {} m)", ajustes,
                  radio_actual, limite, fin_sombra);
    }
  }
  if (REXCVAR_GET(fh1_hierba_distancia) < 0) return;
  const float inicio = LoadFloat(a + 728), fin = LoadFloat(a + 732);
  if (!(inicio > 0 && fin >= inicio && fin < 100000)) return;  // not grass distances
  const double escala = REXCVAR_GET(fh1_hierba_distancia);
  StoreFloat(a + 728, float(inicio * escala));
  StoreFloat(a + 732, float(fin * escala));
  REXLOG_INFO("[recortes] track settings {:08X}: grass fades from {} to {} m (the game's x {})", ajustes, inicio, fin,
              escala);
}

// The title's gamma ramp builder (sub_82C28070, r3 the display object, f1 the
// exponent, f2 and f3 the offset and range, r4 and r5 the curve and encoding)
// fills a ramp on its stack from those arguments, the display's ramp format
// and constants, then hands it to the device: as 128 piecewise-linear entries
// a channel (r1 + 128) or 256 entries a channel (r1 + 1664), 1,536 bytes
// either way. Its caller (sub_82586CD8) clamps a gamma transition's progress
// to 1 but clears the transition only past 1, so once the title has faded
// the screen it rebuilds the same ramp every frame. The hooks at the start of
// each format's path find a ramp built from the same arguments, put it back
// on the stack and jump to the device call; the hooks at the device call
// keep each newly built ramp.
namespace {

struct GammaRamp {
  bool valid = false;
  uint64_t key[4] = {};
  uint8_t data[1536];
};
constexpr uint32_t kGammaRampOffset[2] = {128, 1664};
thread_local GammaRamp gamma_ramps[2];
thread_local int gamma_ramp_pending = -1;
thread_local uint64_t gamma_ramp_pending_key[4];

// At the start of a path: f28 holds f1, f27 f3 + 1, f2 is still the argument,
// r26 and r25 hold r4 and r5, r24 holds r3.
bool GammaRampBegin(PPCContext& ctx, uint8_t* base, int path) {
  gamma_ramp_pending = -1;
  if (!REXCVAR_GET(pinyon_shift_reuse_gamma_ramp)) return false;
  const uint64_t key[4] = {ctx.f28.u64, ctx.f27.u64, ctx.f2.u64,
                           (uint64_t(ctx.r26.u32) << 32) | ctx.r25.u32};
  GammaRamp& ramp = gamma_ramps[path];
  if (!ramp.valid || std::memcmp(ramp.key, key, sizeof(key))) {
    std::memcpy(gamma_ramp_pending_key, key, sizeof(key));
    gamma_ramp_pending = path;
    return false;
  }
  const uint32_t stack = ctx.r1.u32 + kGammaRampOffset[path];
  std::memcpy(fh1::Host(base, stack), ramp.data, sizeof(ramp.data));
  // The arguments of the device call the hook jumps to.
  ctx.r3.u64 = rex::byte_swap(*reinterpret_cast<uint32_t*>(fh1::Host(base, ctx.r24.u32 + 20)));
  ctx.r4.u64 = 2;
  ctx.r5.u64 = stack;
  return true;
}

void GammaRampBuilt(PPCContext& ctx, uint8_t* base, int path) {
  if (gamma_ramp_pending != path) return;
  gamma_ramp_pending = -1;
  GammaRamp& ramp = gamma_ramps[path];
  std::memcpy(ramp.data, fh1::Host(base, ctx.r1.u32 + kGammaRampOffset[path]), sizeof(ramp.data));
  std::memcpy(ramp.key, gamma_ramp_pending_key, sizeof(ramp.key));
  ramp.valid = true;
}

// The device call (sub_829F1EF8, D3D's SetPWLGamma; r3 the device, r5 the
// ramp) converts the ramp through the display gamma table into 1,536 bytes,
// compares them with the device's copy at +15408 and, only if they differ,
// stores them and marks the gamma dirty. The display gamma is fixed
// (VdGetCurrentDisplayGamma), so the conversion depends on the ramp alone:
// with the ramp and the device's copy as the last call left them, the call
// finds them equal and does nothing.
constexpr uint32_t kDeviceGammaCopy = 15408;
struct DeviceGamma {
  bool valid = false;
  uint32_t device = 0;
  uint8_t ramp[1536];
  uint8_t copy[1536];
};
thread_local DeviceGamma device_gamma;
thread_local uint8_t device_gamma_pending_ramp[1536];

}  // namespace

bool PinyonShiftGammaRampPwlBegin(PPCContext& ctx, uint8_t* base) {
  return GammaRampBegin(ctx, base, 0);
}

// At the device call: keeps a newly built ramp, then skips the call when it
// would change nothing.
bool PinyonShiftGammaRampPwlBuilt(PPCContext& ctx, uint8_t* base) {
  GammaRampBuilt(ctx, base, 0);
  const uint8_t* ramp = fh1::Host(base, ctx.r5.u32);
  std::memcpy(device_gamma_pending_ramp, ramp, sizeof(device_gamma_pending_ramp));
  return REXCVAR_GET(pinyon_shift_skip_unchanged_device_gamma) && device_gamma.valid &&
         device_gamma.device == ctx.r3.u32 &&
         !std::memcmp(device_gamma.ramp, ramp, sizeof(device_gamma.ramp)) &&
         !std::memcmp(device_gamma.copy, fh1::Host(base, ctx.r3.u32 + kDeviceGammaCopy),
                      sizeof(device_gamma.copy));
}

// After the device call (or its skip): the device's copy now matches the
// ramp just passed. r24 still holds the builder's r3, whose +20 is the device.
void PinyonShiftGammaRampPwlDeviceSet(PPCContext& ctx, uint8_t* base) {
  const uint32_t device = rex::byte_swap(*reinterpret_cast<uint32_t*>(fh1::Host(base, ctx.r24.u32 + 20)));
  device_gamma.device = device;
  std::memcpy(device_gamma.ramp, device_gamma_pending_ramp, sizeof(device_gamma.ramp));
  std::memcpy(device_gamma.copy, fh1::Host(base, device + kDeviceGammaCopy), sizeof(device_gamma.copy));
  device_gamma.valid = true;
}

bool PinyonShiftGammaRampLinearBegin(PPCContext& ctx, uint8_t* base) {
  return GammaRampBegin(ctx, base, 1);
}

void PinyonShiftGammaRampLinearBuilt(PPCContext& ctx, uint8_t* base) {
  GammaRampBuilt(ctx, base, 1);
}
