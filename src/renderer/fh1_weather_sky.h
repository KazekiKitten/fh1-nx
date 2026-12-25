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

// The constants of one sky draw. read(register, component) gives the game's pixel constant, write(register, component, value)
// replaces it.
template <typename Read, typename Write>
void OvercastSky(uint64_t ps, const Sky& sky, Read&& read, Write&& write) {
  const float k = sky.cloud;
  const float* const air = sky.air;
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
  switch (ps) {
    case kSkyPs: {
      // The shader writes sqrt(saturate(colour) * Gain.x): c6 zenith, c7 towards the horizon, c2 haze, c100 gain.
      const float gain = std::max(read(100, 0), 0.05f);
      colour(6, 0.62f / gain);
      colour(7, 1.0f / gain);
      colour(2, 1.05f / gain);
      break;
    }
    case kCloudsPs:
      fade(5, 0, 0.06f);  // the back layer's threshold: lower covers more of the sky
      colour(6, 0.55f);
      colour(7, 1.1f);
      [[fallthrough]];
    case kCloudsFrontPs:
      fade(1, 0, 0.12f);
      colour(2, 0.48f);
      colour(3, 1.0f);
      break;
    case kSunDiscPs:
      for (uint32_t c = 0; c < 4; ++c) fade(1, c, 0.0f);
      break;
    case kCumulusBackPs:
      fade(2, 1, 0.0f);
      [[fallthrough]];
    default:  // the painted fair-weather clouds: their layers' fade, x front and y back
      fade(2, 0, 0.0f);
      break;
  }
}

}  // namespace fh1::rain
