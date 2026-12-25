// FH1-nx: realistic world lighting hooks for base game and Title Update 4.
// Ported from ForzaHorizon1-ReImagined PR #1023 (GPL-3.0-or-later).
//
// Hooks CTrackPresentation::SetAnimatedSettings (base sub_82D4F258, TU4 sub_82E114D8) and
// CDynamicPost::Update (base sub_824F1AE0, TU4 sub_8255D848). Off by default ("console");
// when off, no guest memory is read or written beyond the original calls.
// Rain (fh1_rain) changes the same colours after it, and hands the amount and the light to the renderer.

#include "fh1_world_lighting.h"

#include "fh1_rain_core.h"
#include "fh1_rain_sound.h"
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
REXCVAR_DEFINE_STRING(fh1_rain, "off", "FH1",
                      "Rain (experimental): off, on (steady rain) or changing (showers that come and go with the game's "
                      "clock). The look only: grip does not change. Live");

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

// The SDK's Switch audio output mixes the loop over the game's sound. Weak: with an SDK that has no such call the rain is silent.
extern "C" __attribute__((weak)) void RexSwitchSetAmbientLoop(const float* stereo_48k, uint32_t frames, float volume);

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

std::atomic<int> g_rain_mode{int(rain::Mode::kOff)};
std::atomic<bool> g_rain_logged{false};

void SetRain(std::string_view value) {
  const rain::Mode mode = rain::ParseMode(value);
  g_rain_mode.store(int(mode), std::memory_order_relaxed);
  rain::g_shared.wanted.store(mode != rain::Mode::kOff, std::memory_order_relaxed);
}

// Called every frame while it rains; without the calls the sound fades out by itself.
void PlayRain(float amount) {
  if (!RexSwitchSetAmbientLoop) return;
  static auto& loop = *new rain::SoundLoop;  // for good: the audio thread reads it
  if (loop.Step()) RexSwitchSetAmbientLoop(loop.samples(), rain::SoundLoop::kFrames, amount);
}

// The rain's amount now. The game sets its light once a frame, which is this clock's step.
float StepRain() {
  static std::mutex lock;
  static rain::Weather weather;
  static auto last = std::chrono::steady_clock::now();
  const auto mode = rain::Mode(g_rain_mode.load(std::memory_order_relaxed));
  if (mode == rain::Mode::kOff && rain::g_shared.amount.load(std::memory_order_relaxed) == 0.0f &&
      rain::g_shared.wet.load(std::memory_order_relaxed) == 0.0f) {
    return 0.0f;
  }
  const std::lock_guard guard(lock);
  const auto now = std::chrono::steady_clock::now();
  const float amount = weather.Step(mode, PinyonShiftGameSecondsOfDay(), std::chrono::duration<float>(now - last).count());
  last = now;
  rain::g_shared.amount.store(amount, std::memory_order_relaxed);
  rain::g_shared.wet.store(weather.wet, std::memory_order_relaxed);
  // Under a roof only a little of the rain outside is heard.
  if (amount > 0.0f) PlayRain(amount * (1.0f - 0.85f * rain::g_shared.shelter.load(std::memory_order_relaxed)));
  return amount;
}

wl::Mode CurrentMode() { return wl::Mode(g_mode.load(std::memory_order_relaxed)); }

void InitOnce() {
  g_mode.store(int(wl::ParseMode(REXCVAR_GET(fh1_world_lighting))), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_world_lighting", [](std::string_view, std::string_view value) {
    g_mode.store(int(wl::ParseMode(value)), std::memory_order_relaxed);
    REXLOG_INFO("[world-lighting] mode: {}", value);
  });
  SetRain(REXCVAR_GET(fh1_rain));
  rex::cvar::RegisterChangeCallback("fh1_rain", [](std::string_view, std::string_view value) {
    SetRain(value);
    REXLOG_INFO("[rain] mode: {}", value);
  });
}

void Init() {
  static std::once_flag once;
  std::call_once(once, InitOnce);
}

void ApplyRain(uint8_t* base, uint32_t presentation, wl::Colours& c, float amount) {
  const wl::Rgb air = wl::OvercastAir(c);
  rain::g_shared.air[0].store(air.r, std::memory_order_relaxed);
  rain::g_shared.air[1].store(air.g, std::memory_order_relaxed);
  rain::g_shared.air[2].store(air.b, std::memory_order_relaxed);
  c = wl::Rain(c, rain::Overcast(amount));
  const float density = LoadF(base, presentation + wl::kFogDensity);
  const float start = LoadF(base, presentation + wl::kFogStart);
  // What the game's own time-of-day file gives (0.0003 from 993 m, 0.03 from 1000 m); anything else is not that block.
  const bool known = density >= 0.0f && density < 0.1f && start >= 0.0f && start < 50000.0f;
  if (known) {
    const wl::FogRange fog = wl::RainFog({density, start}, rain::Overcast(amount), amount);
    StoreF(base, presentation + wl::kFogDensity, fog.density);
    StoreF(base, presentation + wl::kFogStart, fog.start);
  }
  if (!g_rain_logged.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("[rain] amount {:.2f}, light ({:.3f}, {:.3f}, {:.3f}), fog density {:.5f} start {:.0f} m{}", amount, air.r,
                air.g, air.b, density, start, known ? "" : " (not as expected: fog left as it is)");
  }
}

void Apply(uint8_t* base, uint32_t presentation, wl::Mode mode, float amount) {
  const wl::Colours before = LoadColours(base, presentation);
  wl::Colours after = before;
  if (mode == wl::Mode::kRealistic) after = wl::Realistic(after);
  if (amount > 0.0f) ApplyRain(base, presentation, after, amount);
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
  const float amount = StepRain();
  if (mode != wl::Mode::kConsole || amount > 0.0f) Apply(base, presentation, mode, amount);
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
