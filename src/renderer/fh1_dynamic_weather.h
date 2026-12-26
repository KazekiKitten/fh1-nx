// FH1-nx: dynamic weather engine (pure C++20, no SDK or deko3d).
// Front-based 6-state Markov chain with real-time dwell durations, elevation snowline gating,
// global Cold Front support, smooth 60-90 s ramping, and race/custom-race overrides.
// Host test: tools/tests/run_dynamic_weather_test.sh.
#pragma once

#include "fh1_rain_core.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace fh1::rain {

enum class State : uint8_t {
  kNormal = 0,
  kOvercast = 1,
  kRain = 2,
  kStorm = 3,
  kSnow = 4,
  kBlizzard = 5,
};

inline constexpr const char* StateName(State s) {
  switch (s) {
    case State::kNormal:   return "normal";
    case State::kOvercast: return "overcast";
    case State::kRain:     return "rain";
    case State::kStorm:    return "storm";
    case State::kSnow:     return "snow";
    case State::kBlizzard: return "blizzard";
  }
  return "normal";
}

enum class ColdFrontMode : uint8_t { kAuto = 0, kOff = 1, kOn = 2 };

inline ColdFrontMode ParseColdFrontMode(std::string_view v) {
  if (v == "off") return ColdFrontMode::kOff;
  if (v == "on") return ColdFrontMode::kOn;
  return ColdFrontMode::kAuto;
}

enum class RaceWeatherMode : uint8_t {
  kClear = 0,
  kOvercast = 1,
  kRain = 2,
  kStorm = 3,
  kSnow = 4,
  kBlizzard = 5,
  kMatch = 6,
  kDynamic = 7,
};

inline RaceWeatherMode ParseRaceWeatherMode(std::string_view v) {
  if (v == "overcast") return RaceWeatherMode::kOvercast;
  if (v == "rain")     return RaceWeatherMode::kRain;
  if (v == "storm")    return RaceWeatherMode::kStorm;
  if (v == "snow")     return RaceWeatherMode::kSnow;
  if (v == "blizzard") return RaceWeatherMode::kBlizzard;
  if (v == "match")    return RaceWeatherMode::kMatch;
  if (v == "dynamic")  return RaceWeatherMode::kDynamic;
  return RaceWeatherMode::kClear;
}

enum class GameContext : uint8_t { kMenu = 0, kFreeRoam = 1, kRace = 2 };

// session_mode comes from [[world + 124] + 56]: 17 = Free Roam, 18 = Online Free Roam,
// 3 = Festival/Street Race/Event, 20 = TU4 Rally stage, 0 = loading/menus.
inline GameContext ClassifyGameMode(uint32_t session_mode, double clock_seconds) {
  if (clock_seconds < 0.0 || session_mode == 0u) return GameContext::kMenu;
  if (session_mode == 17u || session_mode == 18u) return GameContext::kFreeRoam;
  return GameContext::kRace;
}

// Colorado map Y elevations (measured from Colorado world data):
// Horizon Festival: -12..-3 m, Carson: -15..-7 m, Highway/Plains: -10..+50 m,
// Lower Red Rock / Foothills / Dam: +12..+185 m,
// Eagle Ridge / North Ridge: +228..+331 m, East Mountains: +250..+430 m, Red Rock Pass: +270..+357 m.
inline constexpr float kSnowlineY = 210.0f;
inline constexpr float kSnowlineHysteresis = 15.0f;    // enters cold zone >= 225 m, exits <= 195 m
inline constexpr float kColdFrontSnowlineY = -100.0f;  // below map floor (-25 m) so festival & highway snow

// Smooth 60-90 s dynamic transition times (seconds).
inline constexpr float kDynamicCloudFadeS = 75.0f;
inline constexpr float kDynamicPrecipFadeS = 75.0f;
inline constexpr float kDynamicStormFadeS = 70.0f;
inline constexpr float kDynamicWindFadeS = 70.0f;
inline constexpr float kDynamicFogFadeS = 75.0f;
inline constexpr float kDynamicSnowAccumS = 75.0f;
inline constexpr float kDynamicSnowMeltS = 90.0f;
inline constexpr float kDynamicWetUpS = 60.0f;
inline constexpr float kDynamicWetDryS = 90.0f;

inline Look LookOfState(State s) {
  switch (s) {
    case State::kNormal:   return {};
    case State::kOvercast: return GreyLook(1.0f);
    case State::kRain:     return RainLook(kSteady);
    case State::kStorm:    return RainLook(1.0f);
    case State::kSnow:     return SnowLook(kSnowfall);
    case State::kBlizzard: return SnowLook(1.0f);
  }
  return {};
}

struct DynamicInput {
  Mode weather_mode = Mode::kOff;
  ColdFrontMode cold_front = ColdFrontMode::kAuto;
  RaceWeatherMode race_weather = RaceWeatherMode::kClear;
  int custom_race_override = 0;  // 0 = settings default, 1=clear, 2=overcast, 3=rain, 4=storm, 5=snow, 6=blizzard, 7=dynamic
  GameContext context = GameContext::kMenu;
  double clock_seconds = -1.0;
  float altitude_y = 0.0f;
  bool altitude_valid = false;
  float dt = 0.0f;
};

namespace detail {

// Full-period 2^32 Weyl counter fed through the bijective Hash() from fh1_rain_core.h.
inline float NextUnit(uint32_t& rng) {
  rng += 0x9E3779B9u;
  return float(Hash(rng) >> 8) * (1.0f / 16777216.0f);
}

inline float SampleRange(uint32_t& rng, float lo, float hi) {
  return lo + (hi - lo) * NextUnit(rng);
}

inline float SampleDwell(State s, uint32_t& rng) {
  switch (s) {
    case State::kNormal:   return SampleRange(rng, 780.0f, 1080.0f);
    case State::kOvercast: return SampleRange(rng, 240.0f, 320.0f);
    case State::kRain:
    case State::kSnow:     return SampleRange(rng, 240.0f, 360.0f);
    case State::kStorm:
    case State::kBlizzard: return SampleRange(rng, 120.0f, 180.0f);
  }
  return 660.0f;
}

inline State ApplyColdZone(State s, bool cold) {
  if (cold) {
    if (s == State::kRain) return State::kSnow;
    if (s == State::kStorm) return State::kBlizzard;
  } else {
    if (s == State::kSnow) return State::kRain;
    if (s == State::kBlizzard) return State::kStorm;
  }
  return s;
}

inline State StateOfMode(Mode m) {
  switch (m) {
    case Mode::kOvercast: return State::kOvercast;
    case Mode::kRain:     return State::kRain;
    case Mode::kStorm:    return State::kStorm;
    case Mode::kSnow:     return State::kSnow;
    case Mode::kBlizzard: return State::kBlizzard;
    default:              return State::kNormal;
  }
}

inline RaceWeatherMode CustomRaceOverrideToMode(int ov) {
  switch (ov) {
    case 1:  return RaceWeatherMode::kClear;
    case 2:  return RaceWeatherMode::kOvercast;
    case 3:  return RaceWeatherMode::kRain;
    case 4:  return RaceWeatherMode::kStorm;
    case 5:  return RaceWeatherMode::kSnow;
    case 6:  return RaceWeatherMode::kBlizzard;
    case 7:  return RaceWeatherMode::kDynamic;
    default: return RaceWeatherMode::kClear;
  }
}

inline State StateOfRaceWeather(RaceWeatherMode rw) {
  switch (rw) {
    case RaceWeatherMode::kClear:    return State::kNormal;
    case RaceWeatherMode::kOvercast: return State::kOvercast;
    case RaceWeatherMode::kRain:     return State::kRain;
    case RaceWeatherMode::kStorm:    return State::kStorm;
    case RaceWeatherMode::kSnow:     return State::kSnow;
    case RaceWeatherMode::kBlizzard: return State::kBlizzard;
    default:                         return State::kNormal;
  }
}

}  // namespace detail

struct DynamicWeather {
  Look now{};
  float wet = 0.0f;
  double seconds = 0.0;
  State state = State::kNormal;
  State effective_state = State::kNormal;
  bool escalating = true;
  bool in_cold_zone = false;
  bool auto_cold_front = false;
  bool in_world = false;
  bool was_in_race = false;
  bool initialized = false;
  State race_locked_state = State::kNormal;
  float time_in_state = 0.0f;
  float state_duration = 0.0f;
  uint32_t rng = 0xC010AD01u;
  double last_clock = -1.0;

  void Step(const DynamicInput& in) {
    // Menus / loading screens: clear visual weather immediately while preserving Free Roam state.
    if (in.context == GameContext::kMenu || in.clock_seconds < 0.0) {
      now = {};
      wet = 0.0f;
      in_world = false;
      last_clock = -1.0;
      return;
    }

    const bool has_custom_race = (in.context == GameContext::kRace && in.custom_race_override >= 2);
    if (in.weather_mode == Mode::kOff && !has_custom_race) {
      now = {};
      wet = 0.0f;
      in_world = false;
      last_clock = -1.0;
      return;
    }

    const bool first = !in_world;
    const float dt = first ? 0.0f : std::clamp(in.dt, 0.0f, 0.25f);

    const auto update_cold_zone = [&]() {
      const bool forced_cold =
          in.weather_mode == Mode::kWinter ||
          in.cold_front == ColdFrontMode::kOn ||
          (in.cold_front == ColdFrontMode::kAuto && auto_cold_front);
      if (forced_cold) {
        in_cold_zone = true;
      } else if (in.altitude_valid) {
        if (!initialized) {
          in_cold_zone = (in.altitude_y >= kSnowlineY);
        } else if (!in_cold_zone && in.altitude_y >= kSnowlineY + kSnowlineHysteresis) {
          in_cold_zone = true;
        } else if (in_cold_zone && in.altitude_y <= kSnowlineY - kSnowlineHysteresis) {
          in_cold_zone = false;
        }
      } else {
        in_cold_zone = false;
      }
    };

    const auto ensure_initialized = [&]() {
      update_cold_zone();
      if (!initialized) {
        rng = 0xC010AD01u;
        if (in.clock_seconds >= 0.0) {
          rng ^= Hash(uint32_t(in.clock_seconds));
        }
        const float r = detail::NextUnit(rng);
        if (r < 0.60f) {
          state = State::kNormal;
        } else if (r < 0.85f) {
          state = State::kOvercast;
        } else {
          state = in_cold_zone ? State::kSnow : State::kRain;
        }
        escalating = true;
        time_in_state = 0.0f;
        state_duration = detail::SampleDwell(state, rng);
        initialized = true;
      }
    };

    const auto step_controller = [&]() {
      const bool was_initialized = initialized;
      ensure_initialized();
      if (was_initialized && !first) {
        time_in_state += dt;
        if (time_in_state >= state_duration) {
          State next = state;
          switch (state) {
            case State::kNormal:
              next = State::kOvercast;
              escalating = true;
              if (in.cold_front == ColdFrontMode::kAuto) {
                auto_cold_front = (detail::NextUnit(rng) < 0.12f);
              } else if (in.cold_front == ColdFrontMode::kOff) {
                auto_cold_front = false;
              }
              break;
            case State::kOvercast:
              if (escalating) {
                if (detail::NextUnit(rng) < 0.70f) {
                  next = in_cold_zone ? State::kSnow : State::kRain;
                } else {
                  next = State::kNormal;
                  auto_cold_front = false;
                }
              } else {
                if (detail::NextUnit(rng) < 0.90f) {
                  next = State::kNormal;
                  auto_cold_front = false;
                } else {
                  escalating = true;
                  next = in_cold_zone ? State::kSnow : State::kRain;
                }
              }
              break;
            case State::kRain:
            case State::kSnow:
              if (escalating) {
                if (detail::NextUnit(rng) < 0.60f) {
                  next = (state == State::kSnow) ? State::kBlizzard : State::kStorm;
                } else {
                  next = State::kOvercast;
                }
                escalating = false;
              } else {
                next = State::kOvercast;
                escalating = false;
              }
              break;
            case State::kStorm:
              next = State::kRain;
              escalating = false;
              break;
            case State::kBlizzard:
              next = State::kSnow;
              escalating = false;
              break;
          }
          state = next;
          time_in_state = 0.0f;
          state_duration = detail::SampleDwell(state, rng);
          update_cold_zone();
        }
      }
      // Elevation crossing or Cold Front toggle during precipitation converts rain<->snow, storm<->blizzard
      // while preserving time_in_state and state_duration.
      state = detail::ApplyColdZone(state, in_cold_zone);
    };

    const bool is_static_mode =
        in.weather_mode != Mode::kChanging &&
        in.weather_mode != Mode::kWinter &&
        in.weather_mode != Mode::kOff;
    const bool race_custom_override = (in.context == GameContext::kRace && in.custom_race_override != 0);

    Look to{};
    bool use_dynamic_fade = false;

    if (is_static_mode && !race_custom_override) {
      if (in.context == GameContext::kFreeRoam) was_in_race = false;
      effective_state = detail::StateOfMode(in.weather_mode);
      to = LookOfState(effective_state);
      use_dynamic_fade = false;
    } else if (in.context == GameContext::kFreeRoam) {
      was_in_race = false;
      step_controller();
      effective_state = state;
      to = LookOfState(state);
      if (in.weather_mode == Mode::kWinter) to.white = 1.0f;
      use_dynamic_fade = true;
    } else {
      // GameContext::kRace
      const RaceWeatherMode rw =
          (in.custom_race_override >= 1 && in.custom_race_override <= 7)
              ? detail::CustomRaceOverrideToMode(in.custom_race_override)
              : in.race_weather;
      if (!was_in_race) {
        ensure_initialized();
        was_in_race = true;
        race_locked_state = state;
      }
      if (rw == RaceWeatherMode::kDynamic) {
        step_controller();
        effective_state = state;
        to = LookOfState(state);
        if (in.weather_mode == Mode::kWinter) to.white = 1.0f;
        use_dynamic_fade = true;
      } else if (rw == RaceWeatherMode::kMatch) {
        effective_state = race_locked_state;
        to = LookOfState(race_locked_state);
        if (in.weather_mode == Mode::kWinter) to.white = 1.0f;
        use_dynamic_fade = true;
      } else {
        effective_state = detail::StateOfRaceWeather(rw);
        to = LookOfState(effective_state);
        use_dynamic_fade = false;
      }
    }

    if (first) {
      in_world = true;
      last_clock = in.clock_seconds;
      now = to;
      wet = Smooth(0.05f, 0.55f, now.rain);
      return;
    }

    seconds = std::fmod(seconds + double(dt), 3600.0);
    last_clock = in.clock_seconds;

    const auto go = [&](float& v, float wanted, float range, float over) {
      const float step = range * dt / over;
      v += std::clamp(wanted - v, -step, step);
    };

    const float cloud_target = std::max({to.cloud, Overcast(now.rain), Overcast(now.snow)});
    if (use_dynamic_fade) {
      go(now.rain, to.rain, 1.0f, kDynamicPrecipFadeS);
      go(now.snow, to.snow, 1.0f, kDynamicPrecipFadeS);
      go(now.storm, to.storm, 1.0f, kDynamicStormFadeS);
      go(now.cloud, cloud_target, 1.0f, kDynamicCloudFadeS);
      go(now.thick, to.thick, 1.0f / 130.0f, kDynamicFogFadeS);
      go(now.wind, to.wind, 12.0f, kDynamicWindFadeS);
      go(now.white, to.white, 1.0f, to.white > now.white ? kDynamicSnowAccumS : kDynamicSnowMeltS);
      const float wanted_wet = Smooth(0.05f, 0.55f, now.rain);
      const float wet_step = dt / (wanted_wet > wet ? kDynamicWetUpS : kDynamicWetDryS);
      wet += std::clamp(wanted_wet - wet, -wet_step, wet_step);
    } else {
      go(now.rain, to.rain, 1.0f, kFadeSeconds);
      go(now.snow, to.snow, 1.0f, kFadeSeconds);
      go(now.storm, to.storm, 1.0f, kFadeSeconds);
      go(now.cloud, cloud_target, 1.0f, kFadeSeconds * 0.5f);
      go(now.thick, to.thick, 1.0f / 130.0f, kFadeSeconds);
      go(now.wind, to.wind, 12.0f, kFadeSeconds);
      go(now.white, to.white, 1.0f, to.white > now.white ? 40.0f : 60.0f);
      wet = StepWet(wet, now.rain, dt);
    }
  }

  // Gusts: identical formula to Weather::Gust().
  float Gust() const {
    const float t = float(seconds);
    return now.wind * (1.0f + 0.22f * std::sin(t * 0.61f) * std::sin(t * 0.23f + 1.0f) + 0.13f * std::sin(t * 1.7f + 2.0f));
  }
};

}  // namespace fh1::rain
