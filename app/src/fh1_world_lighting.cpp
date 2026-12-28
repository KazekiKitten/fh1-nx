// FH1-nx: realistic world lighting hooks for base game and Title Update 4.
// Ported from ForzaHorizon1-ReImagined PR #1023 (GPL-3.0-or-later).
//
// Hooks CTrackPresentation::SetAnimatedSettings (base sub_82D4F258, TU4 sub_82E114D8) and
// CDynamicPost::Update (base sub_824F1AE0, TU4 sub_8255D848). Off by default ("console");
// when off, no guest memory is read or written beyond the original calls.
// Weather (fh1_weather) changes the same colours after it, and hands what it is like and the light to the renderer.

#include "fh1_world_lighting.h"

#include "fh1_dynamic_weather.h"
#include "fh1_rain_core.h"
#include "fh1_rain_sound.h"
#include "fh1_storm_core.h"
#include "fh1_weather_sound.h"
#include "fh1_tu4_addresses.h"
#include "live/guest_memory_nx.h"
#include "pinyon_shift_runtime_hooks.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

REXCVAR_DEFINE_STRING(fh1_world_lighting, "console", "FH1",
                      "World lighting: console (default, original colours) or realistic "
                      "(neutral daylight, less orange haze, lighter colour grading). Live");
REXCVAR_DEFINE_STRING(fh1_weather, "changing", "FH1",
                      "Weather: off, overcast, rain, storm, snow, blizzard, changing/dynamic (default) "
                      "(Colorado dynamic weather with elevation gating, cold fronts, and race overrides) or winter "
                      "(snow with changing intensity). The look only: grip does not change. Live");
REXCVAR_DEFINE_STRING(fh1_weather_cold_front, "auto", "FH1",
                      "Dynamic weather Global Cold Front: auto (default, elevation gating with rare map-wide cold fronts), "
                      "off (elevation gating only) or on (lower snowline across the whole map). Live");
REXCVAR_DEFINE_STRING(fh1_weather_race, "clear", "FH1",
                      "Weather during races/events when dynamic weather is active: clear (default), overcast, rain, storm, "
                      "snow, blizzard, match (hold free-roam weather) or dynamic (keep changing in races). Live");
REXCVAR_DEFINE_BOOL(fh1_wipers, false, "FH1",
                    "Experimental: two simple wipers on the windscreen in the cockpit while rain or snow falls. Live");

#if FH1_IS_TITLE_UPDATE_V4
#define FH1_WL_SET_ANIMATED sub_82E114D8
#define FH1_WL_ORIG_SET_ANIMATED __imp__sub_82E114D8
#define FH1_WL_POST_UPDATE sub_8255D848
#define FH1_WL_ORIG_POST_UPDATE __imp__sub_8255D848
#else
#define FH1_WL_SET_ANIMATED sub_82D4F258
#define FH1_WL_ORIG_SET_ANIMATED __imp__sub_82D4F258
#define FH1_WL_POST_UPDATE sub_824F1AE0
#define FH1_WL_ORIG_POST_UPDATE __imp__sub_824F1AE0
#endif

extern "C" REX_FUNC(FH1_WL_ORIG_SET_ANIMATED);
extern "C" REX_FUNC(FH1_WL_ORIG_POST_UPDATE);

// The SDK's Switch audio output mixes these over the game's sound. Weak: with an SDK that has no such calls the weather is silent.
extern "C" __attribute__((weak)) void RexSwitchSetAmbientLoop(uint32_t slot, const float* stereo_48k, uint32_t frames, float volume);
extern "C" __attribute__((weak)) void RexSwitchPlayAmbientOnce(const float* stereo_48k, uint32_t frames, float volume);

namespace {
namespace wl = fh1nx::world_lighting;
namespace rain = fh1::rain;

uint32_t Load32(uint8_t* base, uint32_t address) {
  const uint8_t* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  uint8_t* p = forza::GuestPtr(base, address);
  p[0] = uint8_t(value >> 24);
  p[1] = uint8_t(value >> 16);
  p[2] = uint8_t(value >> 8);
  p[3] = uint8_t(value);
}

float LoadF(uint8_t* base, uint32_t address) {
  const uint32_t v = Load32(base, address);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void StoreF(uint8_t* base, uint32_t address, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  Store32(base, address, v);
}

wl::Rgb LoadRgb(uint8_t* base, uint32_t address) {
  return {LoadF(base, address), LoadF(base, address + 4), LoadF(base, address + 8)};
}

void StoreRgb(uint8_t* base, uint32_t address, wl::Rgb c) {
  StoreF(base, address, c.r);
  StoreF(base, address + 4, c.g);
  StoreF(base, address + 8, c.b);
}

wl::Colours LoadColours(uint8_t* base, uint32_t p) {
  return {
      LoadRgb(base, p + wl::kSunColour),
      LoadRgb(base, p + wl::kHemiTop),
      LoadRgb(base, p + wl::kHemiBottom),
      LoadRgb(base, p + wl::kFogColour),
      LoadRgb(base, p + wl::kFogScatter),
  };
}

void StoreColours(uint8_t* base, uint32_t p, const wl::Colours& c) {
  StoreRgb(base, p + wl::kSunColour, c.sun);
  StoreRgb(base, p + wl::kSunColourHalf, wl::Scale(c.sun, 0.5f));
  StoreRgb(base, p + wl::kHemiTop, c.sky);
  StoreRgb(base, p + wl::kHemiBottom, c.ground);
  StoreRgb(base, p + wl::kAmbient, wl::Ambient(c.sky, c.ground));
  StoreRgb(base, p + wl::kFogColour, c.fog);
  StoreRgb(base, p + wl::kFogScatter, c.scatter);
}

std::atomic<int> g_mode{int(wl::Mode::kConsole)};
std::atomic<bool> g_logged{false};

std::atomic<int> g_weather_mode{int(rain::Mode::kOff)};
std::atomic<int> g_cold_front{int(rain::ColdFrontMode::kAuto)};
std::atomic<int> g_race_weather{int(rain::RaceWeatherMode::kClear)};
std::atomic<bool> g_weather_logged{false};

uint32_t CustomRaceLayers(int custom_override) {
  switch (custom_override) {
    case 3: return rain::kRainLayers;                                           // Rain
    case 4: return rain::kRainLayers | rain::kStormLayers;                      // Storm
    case 5: case 6: return rain::kRainLayers | rain::kSnowLayers;               // Snow / Blizzard
    case 7: return rain::kRainLayers | rain::kSnowLayers | rain::kStormLayers;  // Dynamic
    default: return 0;                                                          // Clear / Overcast
  }
}

uint32_t RaceLayers(rain::RaceWeatherMode rw) {
  switch (rw) {
    case rain::RaceWeatherMode::kRain: return rain::kRainLayers;
    case rain::RaceWeatherMode::kStorm: return rain::kRainLayers | rain::kStormLayers;
    case rain::RaceWeatherMode::kSnow:
    case rain::RaceWeatherMode::kBlizzard: return rain::kRainLayers | rain::kSnowLayers;
    case rain::RaceWeatherMode::kDynamic: return rain::kRainLayers | rain::kSnowLayers | rain::kStormLayers;
    default: return 0;
  }
}

uint32_t ActiveLayers(rain::Mode mode, rain::RaceWeatherMode rw, int custom_override) {
  uint32_t layers = rain::LayersOf(mode);
  if (mode == rain::Mode::kChanging || mode == rain::Mode::kWinter) layers |= RaceLayers(rw);
  if (custom_override >= 2) layers |= CustomRaceLayers(custom_override);
  return layers;
}

void SyncWeatherLayers(rain::Mode mode) {
  const auto rw = rain::RaceWeatherMode(g_race_weather.load(std::memory_order_relaxed));
  const int custom_override = rain::g_shared.custom_race_weather.load(std::memory_order_relaxed);
  rain::g_shared.layers.store(ActiveLayers(mode, rw, custom_override), std::memory_order_relaxed);
  rain::g_shared.wanted.store(mode != rain::Mode::kOff || custom_override >= 2, std::memory_order_relaxed);
}

void SetWeather(std::string_view value) {
  const rain::Mode mode = rain::ParseMode(value);
  g_weather_mode.store(int(mode), std::memory_order_relaxed);
  SyncWeatherLayers(mode);
}

// Called every frame while there is weather; without the calls the loops fade out by themselves. Each sound is made when it is
// first needed, a piece a frame, and kept for good: the audio thread reads it.
void PlayWeather(const rain::Look& now, const rain::Storm& storm) {
  if (!RexSwitchSetAmbientLoop || !RexSwitchPlayAmbientOnce) return;
  // Each sound is made once, a piece a frame, and never two in the same frame.
  bool busy = false;
  const auto ready = [&busy](auto& sound, bool& whole) {
    if (!whole && !busy) busy = true, whole = sound.Step();
    return whole;
  };
  static bool rain_made = false, wind_made = false, close_made = false, far_made = false;  // under StepWeather's lock
  // Under a roof only a little of what is outside is heard.
  const float outside = 1.0f - 0.85f * rain::g_shared.shelter.load(std::memory_order_relaxed);
  if (now.rain > 0.0f) {
    static auto& loop = *new rain::SoundLoop;
    if (ready(loop, rain_made)) RexSwitchSetAmbientLoop(0, loop.samples(), rain::SoundLoop::kFrames, now.rain * outside);
  }
  const float gale = rain::Smooth(1.5f, 13.0f, rain::g_shared.wind.load(std::memory_order_relaxed));
  if (now.snow > 0.0f || now.storm > 0.0f) {
    static auto& loop = *new rain::WindLoop;
    if (ready(loop, wind_made)) RexSwitchSetAmbientLoop(1, loop.samples(), rain::WindLoop::kFrames, (0.12f + 0.88f * gale) * outside);
  }
  if (now.storm > 0.0f || storm.thunder > 0.0f) {  // the last thunder can come after the storm
    static auto& close = *new rain::Thunder(rain::Thunder::kNear);
    static auto& far_off = *new rain::Thunder(rain::Thunder::kFar);
    const bool both = ready(close, close_made) && ready(far_off, far_made);
    if (both && storm.thunder > 0.0f) {
      RexSwitchPlayAmbientOnce((storm.near_ > 0.5f ? close : far_off).samples(), rain::Thunder::kFrames, storm.thunder * outside);
    }
  }
}

// The weather now. The game sets its light once a frame, which is this clock's step. false: none.
bool StepWeather(rain::Look& look) {
  static std::mutex lock;
  static rain::DynamicWeather weather;
  static rain::Storm storm;
  static auto last = std::chrono::steady_clock::now();
  const auto mode = rain::Mode(g_weather_mode.load(std::memory_order_relaxed));
  rain::Shared& shared = rain::g_shared;
  const int custom_override = shared.custom_race_weather.load(std::memory_order_relaxed);
  if (mode == rain::Mode::kOff && custom_override < 2 &&
      shared.cloud.load(std::memory_order_relaxed) == 0.0f &&
      shared.white.load(std::memory_order_relaxed) == 0.0f &&
      shared.wet.load(std::memory_order_relaxed) == 0.0f &&
      shared.amount.load(std::memory_order_relaxed) == 0.0f &&
      shared.snow.load(std::memory_order_relaxed) == 0.0f) {
    if (shared.wanted.load(std::memory_order_relaxed)) {
      shared.layers.store(0, std::memory_order_relaxed);
      shared.wanted.store(false, std::memory_order_relaxed);
    }
    return false;
  }
  const std::lock_guard guard(lock);
  if (custom_override >= 2) {
    const uint32_t needed =
        ActiveLayers(mode, rain::RaceWeatherMode(g_race_weather.load(std::memory_order_relaxed)), custom_override);
    if (shared.layers.load(std::memory_order_relaxed) != needed) {
      shared.layers.store(needed, std::memory_order_relaxed);
    }
    if (!shared.wanted.load(std::memory_order_relaxed)) {
      shared.wanted.store(true, std::memory_order_relaxed);
    }
  }
  const auto now = std::chrono::steady_clock::now();
  const float dt = std::chrono::duration<float>(now - last).count();
  last = now;
  const double clock = PinyonShiftGameSecondsOfDay();
  const uint32_t session_mode = PinyonShiftGameMode();
  const rain::GameContext context = rain::ClassifyGameMode(session_mode, clock);
  rain::DynamicInput in{};
  in.weather_mode = mode;
  in.cold_front = rain::ColdFrontMode(g_cold_front.load(std::memory_order_relaxed));
  in.race_weather = rain::RaceWeatherMode(g_race_weather.load(std::memory_order_relaxed));
  in.custom_race_override = custom_override;
  in.context = context;
  in.clock_seconds = clock;
  in.altitude_y = shared.altitude.load(std::memory_order_relaxed);
  in.altitude_valid = shared.altitude_valid.load(std::memory_order_relaxed);
  in.dt = dt;
  const rain::State prev_effective = weather.effective_state;
  const bool prev_cold_front = weather.auto_cold_front;
  const bool prev_in_world = weather.in_world;
  weather.Step(in);
  if (weather.in_world &&
      (!prev_in_world || weather.effective_state != prev_effective ||
       weather.auto_cold_front != prev_cold_front)) {
    REXLOG_INFO("[weather] state -> {} (altitude {:.0f} m, cold_zone {}, cold_front {}, race {})",
                rain::StateName(weather.effective_state), in.altitude_y, weather.in_cold_zone,
                weather.auto_cold_front, context == rain::GameContext::kRace);
  }
  look = weather.now;
  storm.Step(look.storm, std::clamp(dt, 0.0f, 0.25f));
  const auto set = [](auto& to, auto v) { to.store(v, std::memory_order_relaxed); };
  set(shared.cloud, look.cloud);
  set(shared.amount, look.rain);
  set(shared.snow, look.snow);
  set(shared.storm, look.storm);
  set(shared.white, look.white);
  set(shared.wind, weather.Gust());
  set(shared.wet, weather.wet);
  set(shared.flash, storm.flash);
  set(shared.strike_age, storm.age);
  set(shared.strike, storm.strike);
  if (mode == rain::Mode::kOff && custom_override < 2 && look.cloud == 0.0f && look.white == 0.0f) {
    shared.layers.store(0, std::memory_order_relaxed);
    shared.wanted.store(false, std::memory_order_relaxed);
  }
  if (look.cloud > 0.0f || look.white > 0.0f) {
    PlayWeather(look, storm);
    return true;
  }
  return false;
}

wl::Mode CurrentMode() { return wl::Mode(g_mode.load(std::memory_order_relaxed)); }

void InitOnce() {
  g_mode.store(int(wl::ParseMode(REXCVAR_GET(fh1_world_lighting))), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_world_lighting", [](std::string_view, std::string_view value) {
    g_mode.store(int(wl::ParseMode(value)), std::memory_order_relaxed);
    REXLOG_INFO("[world-lighting] mode: {}", value);
  });
  g_cold_front.store(int(rain::ParseColdFrontMode(REXCVAR_GET(fh1_weather_cold_front))), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_weather_cold_front", [](std::string_view, std::string_view value) {
    g_cold_front.store(int(rain::ParseColdFrontMode(value)), std::memory_order_relaxed);
    REXLOG_INFO("[weather] cold_front: {}", value);
  });
  g_race_weather.store(int(rain::ParseRaceWeatherMode(REXCVAR_GET(fh1_weather_race))), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_weather_race", [](std::string_view, std::string_view value) {
    g_race_weather.store(int(rain::ParseRaceWeatherMode(value)), std::memory_order_relaxed);
    SyncWeatherLayers(rain::Mode(g_weather_mode.load(std::memory_order_relaxed)));
    REXLOG_INFO("[weather] race: {}", value);
  });
  rain::g_shared.wipers.store(REXCVAR_GET(fh1_wipers), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_wipers", [](std::string_view, std::string_view) {
    rain::g_shared.wipers.store(REXCVAR_GET(fh1_wipers), std::memory_order_relaxed);
  });
  SetWeather(REXCVAR_GET(fh1_weather));
  rex::cvar::RegisterChangeCallback("fh1_weather", [](std::string_view, std::string_view value) {
    SetWeather(value);
    REXLOG_INFO("[weather] mode: {}", value);
  });
}

void Init() {
  static std::once_flag once;
  std::call_once(once, InitOnce);
}

void ApplyWeather(uint8_t* base, uint32_t presentation, wl::Colours& c, const rain::Look& look) {
  rain::Shared& shared = rain::g_shared;
  const float flash = shared.flash.load(std::memory_order_relaxed) * (1.0f - shared.shelter.load(std::memory_order_relaxed));
  const wl::Weather weather{look.cloud, look.storm, look.snow, look.white, flash};
  const wl::Rgb air = wl::OvercastAir(c, weather);
  shared.air[0].store(air.r, std::memory_order_relaxed);
  shared.air[1].store(air.g, std::memory_order_relaxed);
  shared.air[2].store(air.b, std::memory_order_relaxed);
  c = wl::Weathered(c, weather);
  const float density = LoadF(base, presentation + wl::kFogDensity);
  const float start = LoadF(base, presentation + wl::kFogStart);
  // What the game's own time-of-day file gives (0.0003 from 993 m, 0.03 from 1000 m); anything else is not that block.
  const bool known = density >= 0.0f && density < 0.1f && start >= 0.0f && start < 50000.0f;
  if (known) {
    const wl::FogRange fog = wl::WeatherFog({density, start}, look.cloud, look.thick);
    StoreF(base, presentation + wl::kFogDensity, fog.density);
    StoreF(base, presentation + wl::kFogStart, fog.start);
    shared.fog_density.store(fog.density, std::memory_order_relaxed);
    shared.fog_start.store(fog.start, std::memory_order_relaxed);
  }
  if (!g_weather_logged.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[weather] cloud {:.2f} rain {:.2f} snow {:.2f} storm {:.2f}, light ({:.3f}, {:.3f}, {:.3f}), fog density {:.5f} "
                "start {:.0f} m{}", look.cloud, look.rain, look.snow, look.storm, air.r, air.g, air.b, density, start,
                known ? "" : " (not as expected: fog left as it is)");
  }
}

void Apply(uint8_t* base, uint32_t presentation, wl::Mode mode, const rain::Look* look) {
  const wl::Colours before = LoadColours(base, presentation);
  wl::Colours after = before;
  if (mode == wl::Mode::kRealistic) after = wl::Realistic(after);
  if (look) ApplyWeather(base, presentation, after, *look);
  StoreColours(base, presentation, after);
  if (!g_logged.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[world-lighting] sun ({:.3f}, {:.3f}, {:.3f}) -> ({:.3f}, {:.3f}, {:.3f}); "
                "sky ({:.3f}, {:.3f}, {:.3f}); ground ({:.3f}, {:.3f}, {:.3f}) -> ({:.3f}, {:.3f}, {:.3f}); "
                "fog ({:.3f}, {:.3f}, {:.3f})",
                before.sun.r, before.sun.g, before.sun.b, after.sun.r, after.sun.g, after.sun.b,
                before.sky.r, before.sky.g, before.sky.b,
                before.ground.r, before.ground.g, before.ground.b,
                after.ground.r, after.ground.g, after.ground.b,
                before.fog.r, before.fog.g, before.fog.b);
  }
}

}  // namespace

extern "C" REX_FUNC(FH1_WL_SET_ANIMATED) {
  const uint32_t presentation = ctx.r3.u32;
  FH1_WL_ORIG_SET_ANIMATED(ctx, base);
  Init();
  if (!presentation) return;
  const wl::Mode mode = CurrentMode();
  rain::Look look;
  const bool weather = StepWeather(look);
  if (mode != wl::Mode::kConsole || weather) Apply(base, presentation, mode, weather ? &look : nullptr);
}

extern "C" REX_FUNC(FH1_WL_POST_UPDATE) {
  const uint32_t post = ctx.r3.u32;
  Init();
  const wl::Mode mode = CurrentMode();
  if (!post || mode == wl::Mode::kConsole) {
    FH1_WL_ORIG_POST_UPDATE(ctx, base);
    return;
  }
  const float day = LoadF(base, post + wl::kDayColorGrade);
  const float night = LoadF(base, post + wl::kNightColorGrade);
  StoreF(base, post + wl::kDayColorGrade, wl::ColorGrade(day));
  StoreF(base, post + wl::kNightColorGrade, wl::ColorGrade(night));
  FH1_WL_ORIG_POST_UPDATE(ctx, base);
  // Restore so the scaling does not compound when time of day does not rewrite them (menus, pauses).
  StoreF(base, post + wl::kDayColorGrade, day);
  StoreF(base, post + wl::kNightColorGrade, night);
}
