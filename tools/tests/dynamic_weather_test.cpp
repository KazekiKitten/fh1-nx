// FH1-nx: exhaustive host test for src/renderer/fh1_dynamic_weather.h.
#include "fh1_dynamic_weather.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace r = fh1::rain;

#define CHECK(x)                                                                    \
  do {                                                                              \
    if (!(x)) {                                                                     \
      std::fprintf(stderr, "dynamic_weather: FAIL line %d: %s\n", __LINE__, #x);    \
      std::exit(1);                                                                 \
    }                                                                               \
  } while (false)

static bool Near(double a, double b, double e = 1e-3) { return std::fabs(a - b) < e; }

static bool IsAllowedMarkovEdge(r::State prev, r::State next) {
  using S = r::State;
  switch (prev) {
    case S::kNormal:   return next == S::kOvercast;
    case S::kOvercast: return next == S::kNormal || next == S::kRain || next == S::kSnow;
    case S::kRain:     return next == S::kOvercast || next == S::kStorm;
    case S::kStorm:    return next == S::kRain;
    case S::kSnow:     return next == S::kOvercast || next == S::kBlizzard;
    case S::kBlizzard: return next == S::kSnow;
  }
  return false;
}

static bool IsAllowedWithColdFrontEdge(r::State prev, r::State next) {
  // Cold front resets to false when leaving Overcast->Normal, and flips on when leaving Normal->Overcast,
  // so rain<->snow or storm<->blizzard can only occur when crossing cold zone (never in Normal/Overcast).
  if (IsAllowedMarkovEdge(prev, next)) return true;
  using S = r::State;
  return (prev == S::kRain && next == S::kSnow) ||
         (prev == S::kSnow && next == S::kRain) ||
         (prev == S::kStorm && next == S::kBlizzard) ||
         (prev == S::kBlizzard && next == S::kStorm);
}

static double MinDwellFor(r::State s) {
  switch (s) {
    case r::State::kNormal:   return 600.0;
    case r::State::kOvercast: return 240.0;
    case r::State::kRain:
    case r::State::kSnow:     return 240.0;
    case r::State::kStorm:
    case r::State::kBlizzard: return 120.0;
  }
  return 0.0;
}

static double MaxDwellFor(r::State s) {
  switch (s) {
    case r::State::kNormal:   return 1080.5;
    case r::State::kOvercast: return 320.5;
    case r::State::kRain:
    case r::State::kSnow:     return 360.5;
    case r::State::kStorm:
    case r::State::kBlizzard: return 180.5;
  }
  return 0.0;
}

static void PrintDistribution(const char* label, const std::array<double, 6>& time_s, double total_s, uint64_t transitions) {
  std::printf("[%s] 500h simulated (%llu transitions):\n", label, static_cast<unsigned long long>(transitions));
  for (int i = 0; i < 6; ++i) {
    const double pct = 100.0 * time_s[size_t(i)] / total_s;
    std::printf("  %-8s: %10.1f s (%6.2f%%)\n", r::StateName(r::State(i)), time_s[size_t(i)], pct);
  }
}

static void TestParsersAndClassify() {
  // StateName
  CHECK(std::strcmp(r::StateName(r::State::kNormal), "normal") == 0);
  CHECK(std::strcmp(r::StateName(r::State::kOvercast), "overcast") == 0);
  CHECK(std::strcmp(r::StateName(r::State::kRain), "rain") == 0);
  CHECK(std::strcmp(r::StateName(r::State::kStorm), "storm") == 0);
  CHECK(std::strcmp(r::StateName(r::State::kSnow), "snow") == 0);
  CHECK(std::strcmp(r::StateName(r::State::kBlizzard), "blizzard") == 0);

  // ParseColdFrontMode
  CHECK(r::ParseColdFrontMode("auto") == r::ColdFrontMode::kAuto);
  CHECK(r::ParseColdFrontMode("off") == r::ColdFrontMode::kOff);
  CHECK(r::ParseColdFrontMode("on") == r::ColdFrontMode::kOn);
  CHECK(r::ParseColdFrontMode("") == r::ColdFrontMode::kAuto);
  CHECK(r::ParseColdFrontMode("bogus") == r::ColdFrontMode::kAuto);

  // ParseRaceWeatherMode
  CHECK(r::ParseRaceWeatherMode("clear") == r::RaceWeatherMode::kClear);
  CHECK(r::ParseRaceWeatherMode("overcast") == r::RaceWeatherMode::kOvercast);
  CHECK(r::ParseRaceWeatherMode("rain") == r::RaceWeatherMode::kRain);
  CHECK(r::ParseRaceWeatherMode("storm") == r::RaceWeatherMode::kStorm);
  CHECK(r::ParseRaceWeatherMode("snow") == r::RaceWeatherMode::kSnow);
  CHECK(r::ParseRaceWeatherMode("blizzard") == r::RaceWeatherMode::kBlizzard);
  CHECK(r::ParseRaceWeatherMode("match") == r::RaceWeatherMode::kMatch);
  CHECK(r::ParseRaceWeatherMode("dynamic") == r::RaceWeatherMode::kDynamic);
  CHECK(r::ParseRaceWeatherMode("") == r::RaceWeatherMode::kClear);
  CHECK(r::ParseRaceWeatherMode("unknown") == r::RaceWeatherMode::kClear);

  // ClassifyGameMode
  CHECK(r::ClassifyGameMode(0u, 43200.0) == r::GameContext::kMenu);
  CHECK(r::ClassifyGameMode(17u, -1.0) == r::GameContext::kMenu);
  CHECK(r::ClassifyGameMode(18u, -0.01) == r::GameContext::kMenu);
  CHECK(r::ClassifyGameMode(17u, 0.0) == r::GameContext::kFreeRoam);
  CHECK(r::ClassifyGameMode(18u, 50000.0) == r::GameContext::kFreeRoam);
  CHECK(r::ClassifyGameMode(3u, 43200.0) == r::GameContext::kRace);
  CHECK(r::ClassifyGameMode(20u, 43200.0) == r::GameContext::kRace);
  CHECK(r::ClassifyGameMode(99u, 100.0) == r::GameContext::kRace);
}

struct SimStats {
  std::array<double, 6> time_s{};
  double total_s = 0.0;
  uint64_t transitions = 0;
};

static SimStats Run500hSimulation(const char* label, float altitude_y, r::ColdFrontMode cf_mode, bool allow_cf_edge) {
  constexpr double kHours = 500.0;
  constexpr double kTotalS = kHours * 3600.0;
  constexpr float kDt = 0.25f;
  constexpr uint64_t kSteps = uint64_t(kTotalS / kDt);

  r::DynamicWeather dw{};
  r::DynamicInput in{};
  in.weather_mode = r::Mode::kChanging;
  in.cold_front = cf_mode;
  in.context = r::GameContext::kFreeRoam;
  in.clock_seconds = 36000.0;
  in.altitude_y = altitude_y;
  in.altitude_valid = true;
  in.dt = kDt;

  // Initial snap frame (does not advance dwell time).
  dw.Step(in);
  r::State prev = dw.state;
  double dwell = 0.0;
  bool first_segment = true;  // Initial state counts from t=0; its dwell still shouldn't exceed max.

  SimStats stats{};
  for (uint64_t i = 0; i < kSteps; ++i) {
    in.clock_seconds = std::fmod(in.clock_seconds + kDt, 86400.0);
    dw.Step(in);
    const r::State cur = dw.state;
    stats.time_s[size_t(cur)] += kDt;
    stats.total_s += kDt;
    dwell += kDt;

    if (cur != prev) {
      ++stats.transitions;
      const bool ok = allow_cf_edge ? IsAllowedWithColdFrontEdge(prev, cur) : IsAllowedMarkovEdge(prev, cur);
      if (!ok) {
        std::fprintf(stderr, "[%s] forbidden transition %s -> %s at step %llu\n",
                     label, r::StateName(prev), r::StateName(cur), static_cast<unsigned long long>(i));
        std::exit(1);
      }
      if (!first_segment) {
        CHECK(dwell >= MinDwellFor(prev));
      }
      CHECK(dwell <= MaxDwellFor(prev));
      prev = cur;
      dwell = 0.0;
      first_segment = false;
    }

    // Never rain/snow out of a clear sky.
    if (dw.now.rain >= 0.2f || dw.now.snow >= 0.2f) {
      CHECK(dw.now.cloud > 0.3f);
    }
    CHECK(dw.Gust() >= 0.0f && dw.Gust() <= 1.4f * dw.now.wind + 1e-4f);
  }
  CHECK(dwell <= MaxDwellFor(prev));

  PrintDistribution(label, stats.time_s, stats.total_s, stats.transitions);
  return stats;
}

static void TestLowElevation500h() {
  const SimStats s = Run500hSimulation("low-elev Y=0m kOff", 0.0f, r::ColdFrontMode::kOff, false);
  const double normal_pct = 100.0 * s.time_s[size_t(r::State::kNormal)] / s.total_s;
  const double storm_pct = 100.0 * s.time_s[size_t(r::State::kStorm)] / s.total_s;
  CHECK(normal_pct >= 44.0 && normal_pct <= 58.0);
  CHECK(storm_pct > 2.0 && storm_pct < 12.0);
  CHECK(s.time_s[size_t(r::State::kSnow)] == 0.0);
  CHECK(s.time_s[size_t(r::State::kBlizzard)] == 0.0);
}

static void TestHighElevation500h() {
  const SimStats s = Run500hSimulation("high-elev Y=300m kOff", 300.0f, r::ColdFrontMode::kOff, false);
  const double normal_pct = 100.0 * s.time_s[size_t(r::State::kNormal)] / s.total_s;
  const double blizzard_pct = 100.0 * s.time_s[size_t(r::State::kBlizzard)] / s.total_s;
  CHECK(normal_pct >= 44.0 && normal_pct <= 58.0);
  CHECK(s.time_s[size_t(r::State::kRain)] == 0.0);
  CHECK(s.time_s[size_t(r::State::kStorm)] == 0.0);
  CHECK(s.time_s[size_t(r::State::kSnow)] > 0.0);
  CHECK(blizzard_pct > 2.0 && blizzard_pct < 12.0);
}

static void TestElevationHysteresisAndCrossing() {
  r::DynamicWeather dw{};
  r::DynamicInput in{};
  in.weather_mode = r::Mode::kChanging;
  in.cold_front = r::ColdFrontMode::kOff;
  in.context = r::GameContext::kFreeRoam;
  in.clock_seconds = 40000.0;
  in.altitude_valid = true;
  in.altitude_y = 0.0f;
  in.dt = 1.0f / 30.0f;

  dw.Step(in);
  CHECK(!dw.in_cold_zone);

  // Oscillate inside [200, 220] m (inside hysteresis band [195, 225]): must stay false.
  for (int i = 0; i < 60; ++i) {
    in.altitude_y = (i % 2 == 0) ? 220.0f : 200.0f;
    dw.Step(in);
    CHECK(!dw.in_cold_zone);
  }

  // Cross upper threshold (225 m): enters cold zone.
  in.altitude_y = 225.0f;
  dw.Step(in);
  CHECK(dw.in_cold_zone);

  // Oscillate inside [200, 220] m again: must stay true.
  for (int i = 0; i < 60; ++i) {
    in.altitude_y = (i % 2 == 0) ? 200.0f : 220.0f;
    dw.Step(in);
    CHECK(dw.in_cold_zone);
  }

  // Cross lower threshold (195 m): exits cold zone.
  in.altitude_y = 195.0f;
  dw.Step(in);
  CHECK(!dw.in_cold_zone);

  // Start in kRain at Y = 0 m and drive up to Y = 300 m.
  dw = r::DynamicWeather{};
  dw.initialized = true;
  dw.state = r::State::kRain;
  dw.escalating = true;
  dw.time_in_state = 50.0f;
  dw.state_duration = 300.0f;
  dw.in_cold_zone = false;
  in.altitude_y = 0.0f;
  dw.Step(in);  // First world frame snaps to steady rain.
  CHECK(dw.state == r::State::kRain);
  CHECK(Near(dw.now.rain, r::kSteady));
  CHECK(dw.now.snow == 0.0f);
  CHECK(dw.now.cloud == 1.0f);

  const float saved_time = dw.time_in_state;
  const float saved_dur = dw.state_duration;
  in.altitude_y = 300.0f;
  dw.Step(in);
  CHECK(dw.in_cold_zone);
  CHECK(dw.state == r::State::kSnow);
  CHECK(dw.effective_state == r::State::kSnow);
  // Preserves dwell timers without resetting/flickering.
  CHECK(Near(dw.time_in_state, saved_time + in.dt, 1e-4));
  CHECK(dw.state_duration == saved_dur);

  // Verify smooth 60-90 s blend from rain -> snow+white with no cloud drop.
  float rain_gone_t = -1.0f;
  float snow_done_t = -1.0f;
  float white_done_t = -1.0f;
  for (int i = 1; i <= 3000; ++i) {
    const r::Look prev = dw.now;
    dw.Step(in);
    const float t = float(i) * in.dt;
    CHECK(dw.now.cloud == 1.0f);
    CHECK(std::fabs(dw.now.rain - prev.rain) <= in.dt / 60.0f + 1e-5f);
    CHECK(std::fabs(dw.now.snow - prev.snow) <= in.dt / 60.0f + 1e-5f);
    CHECK(std::fabs(dw.now.white - prev.white) <= in.dt / 60.0f + 1e-5f);
    if (rain_gone_t < 0.0f && dw.now.rain == 0.0f) rain_gone_t = t;
    if (snow_done_t < 0.0f && Near(dw.now.snow, r::kSnowfall, 1e-4)) snow_done_t = t;
    if (white_done_t < 0.0f && Near(dw.now.white, 1.0, 1e-4)) white_done_t = t;
  }
  CHECK(Near(rain_gone_t, r::kSteady * r::kDynamicPrecipFadeS, 0.2));
  CHECK(Near(snow_done_t, r::kSnowfall * r::kDynamicPrecipFadeS, 0.2));
  CHECK(Near(white_done_t, r::kDynamicSnowAccumS, 0.2));

  // Verify Storm <-> Blizzard crossing preserves dwell and converts cleanly.
  dw.state = r::State::kStorm;
  dw.time_in_state = 20.0f;
  dw.state_duration = 150.0f;
  in.altitude_y = 300.0f;
  dw.Step(in);
  CHECK(dw.state == r::State::kBlizzard);
  CHECK(Near(dw.time_in_state, 20.0f + in.dt, 1e-4));
  CHECK(dw.state_duration == 150.0f);

  in.altitude_y = 0.0f;
  dw.Step(in);
  CHECK(dw.state == r::State::kStorm);
  CHECK(Near(dw.time_in_state, 20.0f + 2.0f * in.dt, 1e-4));
  CHECK(dw.state_duration == 150.0f);
}

static void TestColdFronts() {
  // ColdFrontMode::kOn at Horizon Festival (-12 m): Snow & Blizzard only, 0 Rain/Storm.
  const SimStats on_stats = Run500hSimulation("festival Y=-12m kOn", -12.0f, r::ColdFrontMode::kOn, false);
  CHECK(on_stats.time_s[size_t(r::State::kRain)] == 0.0);
  CHECK(on_stats.time_s[size_t(r::State::kStorm)] == 0.0);
  CHECK(on_stats.time_s[size_t(r::State::kSnow)] > 0.0);
  CHECK(on_stats.time_s[size_t(r::State::kBlizzard)] > 0.0);

  // ColdFrontMode::kAuto at Horizon Festival (-12 m): rare snow/blizzard events (> 0% and < 25% of precip time).
  const SimStats auto_stats = Run500hSimulation("festival Y=-12m kAuto", -12.0f, r::ColdFrontMode::kAuto, false);
  const double rain_storm = auto_stats.time_s[size_t(r::State::kRain)] + auto_stats.time_s[size_t(r::State::kStorm)];
  const double snow_blizz = auto_stats.time_s[size_t(r::State::kSnow)] + auto_stats.time_s[size_t(r::State::kBlizzard)];
  const double precip_total = rain_storm + snow_blizz;
  CHECK(precip_total > 0.0);
  const double snow_share_pct = 100.0 * snow_blizz / precip_total;
  std::printf("[festival Y=-12m kAuto] cold-front snow share of precipitation: %.2f%%\n", snow_share_pct);
  CHECK(snow_share_pct > 0.0 && snow_share_pct < 25.0);
  CHECK(rain_storm > 0.0);
}

static void TestSmoothTransitions30Hz() {
  constexpr float kDt = 1.0f / 30.0f;
  const r::State seq[] = {
      r::State::kNormal,
      r::State::kOvercast,
      r::State::kRain,
      r::State::kStorm,
      r::State::kRain,
      r::State::kOvercast,
      r::State::kNormal,
  };

  r::DynamicWeather dw{};
  dw.initialized = true;
  dw.state = seq[0];
  dw.time_in_state = 0.0f;
  dw.state_duration = 10000.0f;

  r::DynamicInput in{};
  in.weather_mode = r::Mode::kChanging;
  in.cold_front = r::ColdFrontMode::kOff;
  in.context = r::GameContext::kFreeRoam;
  in.clock_seconds = 43200.0;
  in.altitude_y = 0.0f;
  in.altitude_valid = true;
  in.dt = kDt;

  // Initial snap in kNormal.
  dw.Step(in);
  CHECK(dw.now.cloud == 0.0f && dw.now.rain == 0.0f && dw.now.storm == 0.0f && dw.wet == 0.0f);

  const float max_delta = kDt / 60.0f + 1e-6f;
  for (size_t idx = 1; idx < std::size(seq); ++idx) {
    const r::State target_state = seq[idx];
    const r::Look target = r::LookOfState(target_state);
    dw.state = target_state;
    dw.time_in_state = 0.0f;
    dw.state_duration = 10000.0f;

    float cloud_arrival = -1.0f;
    float rain_arrival = -1.0f;
    float storm_arrival = -1.0f;
    float wet_arrival = -1.0f;
    const float wanted_wet = r::Smooth(0.05f, 0.55f, target.rain);

    for (int f = 1; f <= 30 * 180; ++f) {
      const r::Look prev = dw.now;
      const float prev_wet = dw.wet;
      in.clock_seconds = std::fmod(in.clock_seconds + kDt, 86400.0);
      dw.Step(in);
      const float t = float(f) * kDt;

      // Per-frame deltas strictly bounded by dt / 60.0f (scaled by channel range).
      CHECK(std::fabs(dw.now.cloud - prev.cloud) <= max_delta);
      CHECK(std::fabs(dw.now.rain - prev.rain) <= max_delta);
      CHECK(std::fabs(dw.now.snow - prev.snow) <= max_delta);
      CHECK(std::fabs(dw.now.storm - prev.storm) <= max_delta);
      CHECK(std::fabs(dw.now.white - prev.white) <= max_delta);
      CHECK(std::fabs(dw.now.thick - prev.thick) <= (1.0f / 130.0f) * max_delta + 1e-8f);
      CHECK(std::fabs(dw.now.wind - prev.wind) <= 12.0f * max_delta + 1e-5f);
      CHECK(std::fabs(dw.wet - prev_wet) <= max_delta);

      // Cloud always covers active precipitation.
      CHECK(dw.now.cloud + 1e-5f >= r::Overcast(dw.now.rain));
      CHECK(dw.now.cloud + 1e-5f >= r::Overcast(dw.now.snow));

      if (cloud_arrival < 0.0f && Near(dw.now.cloud, target.cloud, 1e-4)) cloud_arrival = t;
      if (rain_arrival < 0.0f && Near(dw.now.rain, target.rain, 1e-4)) rain_arrival = t;
      if (storm_arrival < 0.0f && Near(dw.now.storm, target.storm, 1e-4)) storm_arrival = t;
      if (wet_arrival < 0.0f && Near(dw.wet, wanted_wet, 1e-4)) wet_arrival = t;
    }

    if (idx == 1) {  // Normal -> Overcast
      CHECK(cloud_arrival >= 74.0f && cloud_arrival <= 76.0f);
    } else if (idx == 2) {  // Overcast -> Rain
      CHECK(rain_arrival >= 59.0f && rain_arrival <= 61.0f);  // 0.8 * 75 s = 60 s
      CHECK(wet_arrival >= 59.0f && wet_arrival <= 95.0f);
    } else if (idx == 3) {  // Rain -> Storm
      CHECK(storm_arrival >= 69.0f && storm_arrival <= 71.0f);
    } else if (idx == 4) {  // Storm -> Rain
      CHECK(storm_arrival >= 69.0f && storm_arrival <= 71.0f);
    } else if (idx == 5) {  // Rain -> Overcast
      CHECK(rain_arrival >= 59.0f && rain_arrival <= 61.0f);
      CHECK(wet_arrival >= 89.0f);  // dries slowly at kDynamicWetDryS (90 s)
    } else if (idx == 6) {  // Overcast -> Normal
      CHECK(cloud_arrival >= 74.0f && cloud_arrival <= 76.0f);
    }

    CHECK(Near(dw.now.cloud, target.cloud));
    CHECK(Near(dw.now.rain, target.rain));
    CHECK(Near(dw.now.storm, target.storm));
    CHECK(Near(dw.now.wind, target.wind));
    CHECK(Near(dw.now.thick, target.thick, 1e-5));
    CHECK(Near(dw.wet, wanted_wet));
  }
}

static void TestRaceAndCustomOverrides() {
  // 1) kClear and kRain curated presets during a race.
  r::DynamicWeather dw{};
  r::DynamicInput in{};
  in.weather_mode = r::Mode::kChanging;
  in.cold_front = r::ColdFrontMode::kOff;
  in.context = r::GameContext::kFreeRoam;
  in.clock_seconds = 50000.0;
  in.altitude_y = 0.0f;
  in.altitude_valid = true;
  in.dt = 0.25f;

  dw.initialized = true;
  dw.state = r::State::kOvercast;
  dw.escalating = true;
  dw.time_in_state = 100.0f;
  dw.state_duration = 300.0f;
  dw.Step(in);
  CHECK(dw.effective_state == r::State::kOvercast);
  CHECK(dw.now.cloud == 1.0f);

  // Loading screen -> kRace with kClear.
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  CHECK(dw.now.cloud == 0.0f && dw.wet == 0.0f && !dw.in_world);
  CHECK(dw.state == r::State::kOvercast);
  CHECK(Near(dw.time_in_state, 100.0, 1e-3));

  in.context = r::GameContext::kRace;
  in.race_weather = r::RaceWeatherMode::kClear;
  dw.Step(in);
  CHECK(dw.effective_state == r::State::kNormal);
  CHECK(dw.now.cloud == 0.0f && dw.now.rain == 0.0f && dw.wet == 0.0f);

  // kRain preset via loading screen.
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  in.context = r::GameContext::kRace;
  in.race_weather = r::RaceWeatherMode::kRain;
  dw.Step(in);
  CHECK(dw.effective_state == r::State::kRain);
  CHECK(Near(dw.now.rain, r::kSteady) && dw.now.cloud == 1.0f);

  // 2) kMatch freezes the Free Roam state for 30 simulated minutes.
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  in.context = r::GameContext::kRace;
  in.race_weather = r::RaceWeatherMode::kMatch;
  dw.was_in_race = false;
  const r::State frozen_state = dw.state;
  const float frozen_time = dw.time_in_state;
  dw.Step(in);
  CHECK(dw.race_locked_state == frozen_state);
  CHECK(dw.effective_state == frozen_state);
  for (int i = 0; i < 30 * 60 * 4; ++i) {
    dw.Step(in);
    CHECK(dw.effective_state == frozen_state);
    CHECK(dw.state == frozen_state);
    CHECK(Near(dw.time_in_state, frozen_time, 1e-4));
  }

  // 3) kDynamic advances states during the race.
  in.race_weather = r::RaceWeatherMode::kDynamic;
  bool changed = false;
  for (int i = 0; i < 4000; ++i) {
    dw.Step(in);
    if (dw.state != frozen_state) {
      changed = true;
      break;
    }
  }
  CHECK(changed);

  // 4) Returning to kFreeRoam via kMenu preserves the Free Roam state.
  const r::State resume_state = dw.state;
  const float resume_time = dw.time_in_state;
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  CHECK(dw.now.cloud == 0.0f && !dw.in_world);
  CHECK(dw.state == resume_state);
  CHECK(Near(dw.time_in_state, resume_time, 1e-4));
  in.context = r::GameContext::kFreeRoam;
  dw.Step(in);
  CHECK(dw.in_world && !dw.was_in_race);
  CHECK(dw.effective_state == resume_state);

  // 5) custom_race_override overrides race_weather even when weather_mode == kOff (for >= 2).
  r::DynamicWeather off_dw{};
  r::DynamicInput off_in{};
  off_in.weather_mode = r::Mode::kOff;
  off_in.context = r::GameContext::kRace;
  off_in.race_weather = r::RaceWeatherMode::kClear;
  off_in.clock_seconds = 40000.0;
  off_in.altitude_valid = true;
  off_in.altitude_y = 0.0f;
  off_in.dt = 0.25f;

  // override == 0 or 1 stays off when weather_mode == kOff.
  off_in.custom_race_override = 0;
  off_dw.Step(off_in);
  CHECK(!off_dw.in_world && off_dw.now.cloud == 0.0f && off_dw.now.rain == 0.0f);
  off_in.custom_race_override = 1;
  off_dw.Step(off_in);
  CHECK(!off_dw.in_world && off_dw.now.cloud == 0.0f && off_dw.now.rain == 0.0f);

  // override == 2..6 snaps to preset immediately after menu.
  const struct {
    int ov;
    r::State expected;
  } cases[] = {
      {2, r::State::kOvercast},
      {3, r::State::kRain},
      {4, r::State::kStorm},
      {5, r::State::kSnow},
      {6, r::State::kBlizzard},
  };
  for (const auto& c : cases) {
    off_in.context = r::GameContext::kMenu;
    off_dw.Step(off_in);
    off_in.context = r::GameContext::kRace;
    off_in.custom_race_override = c.ov;
    off_dw.Step(off_in);
    CHECK(off_dw.in_world);
    CHECK(off_dw.effective_state == c.expected);
    const r::Look want = r::LookOfState(c.expected);
    CHECK(Near(off_dw.now.cloud, want.cloud));
    CHECK(Near(off_dw.now.rain, want.rain));
    CHECK(Near(off_dw.now.snow, want.snow));
    CHECK(Near(off_dw.now.storm, want.storm));
  }

  // override == 7 (dynamic) runs the dynamic controller even when weather_mode == kOff.
  off_in.context = r::GameContext::kMenu;
  off_dw.Step(off_in);
  off_in.context = r::GameContext::kRace;
  off_in.custom_race_override = 7;
  off_dw.Step(off_in);
  CHECK(off_dw.in_world && off_dw.initialized);
  const r::State dyn_start = off_dw.state;
  bool dyn_changed = false;
  for (int i = 0; i < 6000; ++i) {
    off_dw.Step(off_in);
    if (off_dw.state != dyn_start) {
      dyn_changed = true;
      break;
    }
  }
  CHECK(dyn_changed);

  // Clearing custom_race_override (0) restores kOff behavior.
  off_in.custom_race_override = 0;
  off_dw.Step(off_in);
  CHECK(!off_dw.in_world && off_dw.now.cloud == 0.0f && off_dw.now.rain == 0.0f);

  // custom_race_override == 1 overrides kRain race_weather to kClear when weather_mode == kChanging.
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  in.weather_mode = r::Mode::kChanging;
  in.race_weather = r::RaceWeatherMode::kStorm;
  in.custom_race_override = 1;
  in.context = r::GameContext::kRace;
  dw.Step(in);
  CHECK(dw.effective_state == r::State::kNormal && dw.now.rain == 0.0f && dw.now.cloud == 0.0f);
  in.custom_race_override = 0;
  in.context = r::GameContext::kMenu;
  dw.Step(in);
  in.context = r::GameContext::kRace;
  dw.Step(in);
  CHECK(dw.effective_state == r::State::kStorm && dw.now.storm == 1.0f);

  // Static mode (kRain) uses fast 15 s fade, and winter mode keeps white == 1.0f.
  r::DynamicWeather st_dw{};
  r::DynamicInput st_in{};
  st_in.weather_mode = r::Mode::kOvercast;
  st_in.context = r::GameContext::kFreeRoam;
  st_in.clock_seconds = 30000.0;
  st_in.dt = 1.0f / 30.0f;
  st_dw.Step(st_in);
  CHECK(st_dw.now.cloud == 1.0f && st_dw.now.rain == 0.0f);
  st_in.weather_mode = r::Mode::kRain;
  for (int i = 0; i < 30 * 13; ++i) st_dw.Step(st_in);
  CHECK(Near(st_dw.now.rain, r::kSteady, 0.05));  // 0.8 * 15 s = 12 s

  r::DynamicWeather win_dw{};
  r::DynamicInput win_in{};
  win_in.weather_mode = r::Mode::kWinter;
  win_in.cold_front = r::ColdFrontMode::kOff;
  win_in.context = r::GameContext::kFreeRoam;
  win_in.clock_seconds = 30000.0;
  win_in.altitude_y = -12.0f;
  win_in.altitude_valid = true;
  win_in.dt = 0.25f;
  for (int i = 0; i < 4000; ++i) {
    win_dw.Step(win_in);
    CHECK(win_dw.in_cold_zone);
    CHECK(win_dw.now.white == 1.0f);
    CHECK(win_dw.state != r::State::kRain && win_dw.state != r::State::kStorm);
  }
}

int main() {
  TestParsersAndClassify();
  TestLowElevation500h();
  TestHighElevation500h();
  TestElevationHysteresisAndCrossing();
  TestColdFronts();
  TestSmoothTransitions30Hz();
  TestRaceAndCustomOverrides();
  std::printf("dynamic_weather: all passed\n");
  return 0;
}
