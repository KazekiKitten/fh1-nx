// FH1-nx: host unit test for weather lighting, fog and sky (app/src/fh1_world_lighting.h, src/renderer/fh1_weather_sky.h).
#include "fh1_weather_sky.h"
#include "fh1_world_lighting.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>

namespace r = fh1::rain;
namespace w = fh1nx::world_lighting;

#define CHECK(x)                                                             \
  do {                                                                       \
    if (!(x)) {                                                              \
      std::fprintf(stderr, "weather_sky: FAIL line %d: %s\n", __LINE__, #x); \
      std::exit(1);                                                          \
    }                                                                        \
  } while (false)

static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) < e; }

static float LandLuma(const w::Colours& c) { return 0.88f * w::Luma(c.sun) + w::Luma(c.sky); }

static void CheckNoJump(const w::Colours& base, float w::Weather::*field) {
  w::Weather prev{};
  prev.cloud = 1.0f;
  prev.*field = 0.0f;
  const w::Colours c0 = w::Weathered(base, prev);
  float last_air = w::Luma(c0.sky);
  float last_fog = w::Luma(c0.fog);
  float last_gnd = w::Luma(c0.ground);
  float last_sun = w::Luma(c0.sun);
  for (int i = 1; i <= 100; ++i) {
    w::Weather cur = prev;
    cur.*field = float(i) / 100.0f;
    const w::Colours c = w::Weathered(base, cur);
    const float air = w::Luma(c.sky), fog = w::Luma(c.fog), gnd = w::Luma(c.ground), sun = w::Luma(c.sun);
    CHECK(std::fabs(air - last_air) < 0.03f);
    CHECK(std::fabs(fog - last_fog) < 0.03f);
    CHECK(std::fabs(gnd - last_gnd) < 0.03f);
    CHECK(std::fabs(sun - last_sun) < 0.03f);
    last_air = air;
    last_fog = fog;
    last_gnd = gnd;
    last_sun = sun;
  }
}

static void CheckHorizonMatchesFog(const w::Colours& base, const w::Weather& wx, float gain = 2.0f) {
  const w::Rgb air = w::OvercastAir(base, wx);
  const w::Colours out = w::Weathered(base, wx);
  std::map<std::pair<uint32_t, uint32_t>, float> game, now;
  game[{100, 0}] = gain;
  const auto read = [&](uint32_t reg, uint32_t c) { return game[{reg, c}]; };
  const auto write = [&](uint32_t reg, uint32_t c, float v) { now[{reg, c}] = v; };
  r::Sky sky{{air.r, air.g, air.b}, wx.cloud, wx.storm, wx.snow, wx.flash};
  r::OvercastSky(r::kSkyPs, sky, read, write);
  for (uint32_t c = 0; c < 3; ++c) {
    const float fog_c = c == 0 ? out.fog.r : c == 1 ? out.fog.g : out.fog.b;
    CHECK(Near(now[{7, c}] * gain, fog_c, 1e-3f));
    CHECK(Near(now[{2, c}] * gain, fog_c, 1e-3f));
  }
  // Horizon fog band (main scene and cockpit mirrors) matches the same horizon / gain with scatter removed.
  now.clear();
  r::OvercastSky(r::kSkyFogPs, sky, read, write);
  for (uint32_t c = 0; c < 3; ++c) {
    const float fog_c = c == 0 ? out.fog.r : c == 1 ? out.fog.g : out.fog.b;
    CHECK(Near(now[{40, c}] * gain, fog_c, 1e-3f));
    CHECK(Near(now[{41, c}] * gain, fog_c, 1e-3f));
  }
  // Reflection cubemap sky vertex shaders match the main sky's zenith and horizon.
  for (const uint64_t vs : {r::kCumulusCubeVs, r::kSkyCubeVs}) {
    const uint32_t haze = vs == r::kCumulusCubeVs ? 9u : 8u;
    const uint32_t top = haze + 1u, bot = haze + 2u;
    std::map<std::pair<uint32_t, uint32_t>, float> vs_now;
    const auto vs_write = [&](uint32_t reg, uint32_t c, float v) { vs_now[{reg, c}] = v; };
    r::OvercastSkyVs(vs, sky, read, vs_write);
    for (uint32_t c = 0; c < 3; ++c) {
      const float fog_c = c == 0 ? out.fog.r : c == 1 ? out.fog.g : out.fog.b;
      CHECK(Near(vs_now[{haze, c}] * gain, fog_c, 1e-3f));
      CHECK(Near(vs_now[{bot, c}] * gain, fog_c, 1e-3f));
      CHECK((vs_now[{top, c}] > 0.0f));
    }
  }
}

int main() {
  const w::Colours noon{{0.973f, 0.838f, 0.586f}, {0.170f, 0.225f, 0.277f}, {0.178f, 0.172f, 0.102f},
                        {0.090f, 0.136f, 0.144f}, {0.223f, 0.223f, 0.223f}};
  const w::Colours night{{0.020f, 0.025f, 0.040f}, {0.010f, 0.013f, 0.020f}, {0.004f, 0.004f, 0.005f},
                         {0.004f, 0.005f, 0.008f}, {0.000f, 0.000f, 0.000f}};

  // cloud 0 leaves the game's values untouched even with other inputs set.
  const w::Colours untouched = w::Weathered(noon, {.cloud = 0.0f, .storm = 1.0f, .snow = 1.0f, .white = 1.0f, .flash = 1.0f});
  CHECK(untouched.sun.r == noon.sun.r && untouched.sky.g == noon.sky.g && untouched.ground.b == noon.ground.b);
  CHECK(untouched.fog.r == noon.fog.r && untouched.scatter.g == noon.scatter.g);

  // Order of brightness at noon and at night: storm < rain < blizzard < snow.
  const w::Weather w_rain{.cloud = 1.0f};
  const w::Weather w_storm{.cloud = 1.0f, .storm = 1.0f};
  const w::Weather w_snow{.cloud = 1.0f, .snow = 0.45f, .white = 1.0f};
  const w::Weather w_blizz{.cloud = 1.0f, .snow = 1.0f, .white = 1.0f};
  for (const w::Colours& tod : {noon, night}) {
    const w::Colours c_rain = w::Weathered(tod, w_rain);
    const w::Colours c_storm = w::Weathered(tod, w_storm);
    const w::Colours c_snow = w::Weathered(tod, w_snow);
    const w::Colours c_blizz = w::Weathered(tod, w_blizz);
    CHECK(LandLuma(c_storm) < LandLuma(c_rain));
    CHECK(LandLuma(c_rain) < LandLuma(c_blizz));
    CHECK(LandLuma(c_blizz) < LandLuma(c_snow));
    // Storm sits around 55-65% of rain at noon (and close at night).
    const float ratio = LandLuma(c_storm) / LandLuma(c_rain);
    CHECK(ratio > 0.54f && ratio < 0.66f);
    // Snow lifts ground bounce strongly vs rain.
    CHECK(w::Luma(c_snow.ground) > 2.0f * w::Luma(c_rain.ground));
    // Blizzard is cooler (higher blue/red ratio) than calm snow.
    CHECK(c_blizz.sky.b / c_blizz.sky.r > c_snow.sky.b / c_snow.sky.r);
    // Horizon sky and fog agree across every weather.
    for (const w::Weather& wx : {w_rain, w_storm, w_snow, w_blizz, w::Weather{.cloud = 1.0f, .storm = 1.0f, .flash = 1.0f}}) {
      CheckHorizonMatchesFog(tod, wx);
    }
  }

  // Lightning flash stays safe (never blows out to white) and lights clouds more than land.
  for (const w::Colours& tod : {noon, night}) {
    const w::Colours dark = w::Weathered(tod, w_storm);
    const w::Colours lit = w::Weathered(tod, {.cloud = 1.0f, .storm = 1.0f, .flash = 1.0f});
    CHECK(LandLuma(lit) > LandLuma(dark));
    CHECK(lit.sky.r <= 1.2f && lit.sky.g <= 1.2f && lit.sky.b <= 1.2f);
    CHECK(lit.fog.r <= 1.2f && lit.fog.g <= 1.2f && lit.fog.b <= 1.2f);
    CHECK(lit.ground.r <= 1.2f && lit.ground.g <= 1.2f && lit.ground.b <= 1.2f);
    // At noon in a storm, flash 1 roughly doubles land brightness.
    if (&tod == &noon) {
      const float flash_ratio = LandLuma(lit) / LandLuma(dark);
      CHECK(flash_ratio > 1.7f && flash_ratio < 2.6f);
    }
  }
  {
    const w::Rgb air = w::OvercastAir(noon, {.cloud = 1.0f, .storm = 1.0f, .flash = 1.0f});
    std::map<std::pair<uint32_t, uint32_t>, float> game, now;
    const auto read = [&](uint32_t reg, uint32_t c) { return game[{reg, c}]; };
    const auto write = [&](uint32_t reg, uint32_t c, float v) { now[{reg, c}] = v; };
    r::OvercastSky(r::kCloudsPs, {{air.r, air.g, air.b}, 1.0f, 1.0f, 0.0f, 1.0f}, read, write);
    CHECK((now[{7, 1}] > air.g * 1.2f));  // cloud tops brighten more than air/land
  }

  // Storm overhead is clearly darker than horizon; blizzard sky has no cloud structure.
  {
    const w::Rgb air = w::OvercastAir(noon, w_storm);
    std::map<std::pair<uint32_t, uint32_t>, float> game, now;
    game[{100, 0}] = 1.5f;
    const auto read = [&](uint32_t reg, uint32_t c) { return game[{reg, c}]; };
    const auto write = [&](uint32_t reg, uint32_t c, float v) { now[{reg, c}] = v; };
    r::OvercastSky(r::kSkyPs, {{air.r, air.g, air.b}, 1.0f, 1.0f, 0.0f, 0.0f}, read, write);
    CHECK((now[{6, 1}] < 0.5f * now[{7, 1}]));
  }
  {
    const w::Rgb air = w::OvercastAir(noon, w_blizz);
    std::map<std::pair<uint32_t, uint32_t>, float> game, now;
    game[{100, 0}] = 1.5f;
    const auto read = [&](uint32_t reg, uint32_t c) { return game[{reg, c}]; };
    const auto write = [&](uint32_t reg, uint32_t c, float v) { now[{reg, c}] = v; };
    r::OvercastSky(r::kSkyPs, {{air.r, air.g, air.b}, 1.0f, 0.0f, 1.0f, 0.0f}, read, write);
    CHECK(Near(now[{6, 1}], now[{7, 1}]) && Near(now[{7, 1}], now[{2, 1}]));
    now.clear();
    r::OvercastSky(r::kCloudsPs, {{air.r, air.g, air.b}, 1.0f, 0.0f, 1.0f, 0.0f}, read, write);
    CHECK(Near(now[{6, 1}], now[{7, 1}]) && Near(now[{2, 1}], now[{3, 1}]));
  }

  // Smooth continuity in every input from 0 to 1, no jump at 0.
  CheckNoJump(noon, &w::Weather::cloud);
  CheckNoJump(noon, &w::Weather::storm);
  CheckNoJump(noon, &w::Weather::snow);
  CheckNoJump(noon, &w::Weather::white);
  CheckNoJump(noon, &w::Weather::flash);
  CheckNoJump(night, &w::Weather::flash);

  std::puts("weather sky: all passed");
  return 0;
}
