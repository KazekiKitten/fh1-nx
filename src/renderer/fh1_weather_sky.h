// FH1-nx: weather (fh1_weather): the game's own sky, clouds and sun turned into another weather's, by the constants of their
// draws alone, so it costs nothing on the GPU. No SDK, no deko3d. Host test: tools/tests/run_weather_sky_test.sh.
#pragma once

#include "fh1_rain_core.h"

namespace fh1::rain {

// What the clouds are like now (Shared).
struct Sky {
  float air[3] = {};   // the light under them, a lightning's flash in it
  float cloud = 0.0f;  // 0 the game's own sky, 1 overcast
  float storm = 0.0f, snow = 0.0f, flash = 0.0f;
};

// Shared zenith and horizon scales (matches fog_scale in Weathered so distant hills and sky-fog meet the sky).
inline void SkyLevels(const Sky& sky, float& zenith, float& horizon) {
  const float storm = std::clamp(sky.storm, 0.0f, 1.0f);
  const float snow = std::clamp(sky.snow, 0.0f, 1.0f);
  const float flash = std::clamp(sky.flash, 0.0f, 1.0f);
  const float calm_snow = Smooth(0.0f, 0.45f, snow);
  const float blizzard = Smooth(0.45f, 1.0f, snow);
  const auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
  zenith = 0.62f;
  zenith = lerp(zenith, 0.26f, storm);
  zenith = lerp(zenith, 0.85f, calm_snow);
  zenith = lerp(zenith, 1.0f, blizzard);
  zenith = lerp(zenith, std::max(zenith, 0.90f), flash);
  horizon = lerp(1.0f, 0.62f, storm * (1.0f - flash));
}

// The constants of one sky draw. read(register, component) gives the game's pixel constant, write(register, component, value)
// replaces it.
template <typename Read, typename Write>
void OvercastSky(uint64_t ps, const Sky& sky, Read&& read, Write&& write) {
  const float k = std::clamp(sky.cloud, 0.0f, 1.0f);
  const float storm = std::clamp(sky.storm, 0.0f, 1.0f);
  const float snow = std::clamp(sky.snow, 0.0f, 1.0f);
  const float flash = std::clamp(sky.flash, 0.0f, 1.0f);
  const float calm_snow = Smooth(0.0f, 0.45f, snow);
  const float blizzard = Smooth(0.45f, 1.0f, snow);
  const float* const air = sky.air;
  const auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
  const auto colour = [&](uint32_t reg, float scale) {
    for (uint32_t c = 0; c < 3; ++c) {
      const float v = read(reg, c);
      write(reg, c, v + (air[c] * scale - v) * k);
    }
  };
  const auto fade = [&](uint32_t reg, uint32_t c, float to) {
    const float v = read(reg, c);
    write(reg, c, v + (to - v) * k);
  };
  // Clouds brighten more than the land during a lightning flash, without blowing out the horizon.
  const float cloud_flash = 1.0f + 0.55f * flash;
  switch (ps) {
    case kSkyPs: {
      // The shader writes sqrt(saturate(colour) * Gain.x): c6 zenith, c7 towards the horizon, c2 haze, c100 gain.
      const float gain = std::max(read(100, 0), 0.05f);
      float zenith, horizon;
      SkyLevels(sky, zenith, horizon);
      colour(6, zenith / gain);
      colour(7, horizon / gain);
      colour(2, horizon / gain);
      break;
    }
    case kSkyFogPs: {
      // Horizon fog + sun-scatter band drawn over the sky in both the main scene and the cockpit mirrors:
      // sqrt(abs(lerp(FogColor c40, FogScatterColor c41, sun_pow) * Gain c100.x)). Matching both to horizon / gain
      // removes sunset orange scatter and avoids the 2x gain seam / dark hole when kFogScatter is zeroed.
      const float gain = std::max(read(100, 0), 0.05f);
      float zenith, horizon;
      SkyLevels(sky, zenith, horizon);
      colour(40, horizon / gain);
      colour(41, horizon / gain);
      break;
    }
    case kStarsPs:
      // StarPowers (c1): .w scales alpha; leave .x/.y alone so rcp(y - x) stays finite.
      fade(1, 3, 0.0f);
      break;
    case kCloudsPs: {
      const float back_thresh = lerp(lerp(0.06f, 0.03f, storm), 0.0f, blizzard);
      float back_dark = lerp(lerp(0.78f, 0.36f, storm), 0.86f, calm_snow);
      back_dark = lerp(back_dark, 1.0f, blizzard);
      back_dark = lerp(back_dark, 1.05f, flash);
      float back_bright = lerp(lerp(1.15f, 1.12f, storm), 1.08f, calm_snow);
      back_bright = lerp(back_bright, 1.0f, blizzard);
      back_bright *= cloud_flash;
      fade(5, 0, back_thresh);  // the back layer's threshold: lower covers more of the sky
      colour(6, back_dark);
      colour(7, back_bright);
      [[fallthrough]];
    }
    case kCloudsFrontPs: {
      const float front_thresh = lerp(lerp(0.12f, 0.06f, storm), 0.0f, blizzard);
      float front_dark = lerp(lerp(0.74f, 0.32f, storm), 0.84f, calm_snow);
      front_dark = lerp(front_dark, 1.0f, blizzard);
      front_dark = lerp(front_dark, 0.95f, flash);
      float front_bright = lerp(lerp(1.08f, 1.02f, storm), 1.04f, calm_snow);
      front_bright = lerp(front_bright, 1.0f, blizzard);
      front_bright *= cloud_flash;
      fade(1, 0, front_thresh);
      colour(2, front_dark);
      colour(3, front_bright);
      break;
    }
    case kSunDiscPs:
      for (uint32_t c = 0; c < 4; ++c) fade(1, c, 0.0f);
      break;
    case kCumulusBackPs:
      fade(2, 1, 0.0f);
      [[fallthrough]];
    case kCumulusPs:  // the painted fair-weather clouds: their layers' fade, x front and y back
      fade(2, 0, 0.0f);
      break;
    case kCumulusCubePs: {
      // Reflection cubemap sky+clouds: fade out fair-weather clouds (c2.x) and neutralise CubeClear (c12, below-horizon
      // colour already in sqrt-linear space matching the VS sky output).
      fade(2, 0, 0.0f);
      const float clear_scale = lerp(lerp(0.22f, 0.14f, storm), 0.55f, calm_snow);
      for (uint32_t c = 0; c < 3; ++c) fade(12, c, std::sqrt(std::max(air[c] * clear_scale, 0.0f)));
      break;
    }
    case kSkyCubePs:
    default:
      break;
  }
}

// Vertex constants of the reflection cubemap sky shaders: they compute sqrt(saturate(sky) * GainAndMinSkyHeight.x) in VS.
template <typename Read, typename Write>
void OvercastSkyVs(uint64_t vs, const Sky& sky, Read&& read, Write&& write) {
  uint32_t haze_reg, top_reg, bot_reg;
  switch (vs) {
    case kCumulusCubeVs:
      haze_reg = 9;
      top_reg = 10;
      bot_reg = 11;
      break;
    case kSkyCubeVs:
      haze_reg = 8;
      top_reg = 9;
      bot_reg = 10;
      break;
    default:
      return;
  }
  const float k = std::clamp(sky.cloud, 0.0f, 1.0f);
  const float gain = std::max(read(100, 0), 0.05f);
  float zenith, horizon;
  SkyLevels(sky, zenith, horizon);
  const auto colour = [&](uint32_t reg, float scale) {
    for (uint32_t c = 0; c < 3; ++c) {
      const float v = read(reg, c);
      write(reg, c, v + (sky.air[c] * scale - v) * k);
    }
  };
  colour(top_reg, zenith / gain);
  colour(bot_reg, horizon / gain);
  colour(haze_reg, horizon / gain);
}

}  // namespace fh1::rain
