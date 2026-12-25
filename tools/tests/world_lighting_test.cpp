// FH1-nx: host unit test for app/src/fh1_world_lighting.h.
// Ported from ForzaHorizon1-ReImagined PR #1023 (GPL-3.0-or-later).
#include "fh1_world_lighting.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace w = fh1nx::world_lighting;

#define CHECK(x)                                              \
  do {                                                        \
    if (!(x)) {                                               \
      std::fprintf(stderr, "world lighting: FAIL: %s\n", #x); \
      std::exit(1);                                           \
    }                                                         \
  } while (false)

bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main() {
  CHECK(w::ParseMode("console") == w::Mode::kConsole);
  CHECK(w::ParseMode("") == w::Mode::kConsole);
  CHECK(w::ParseMode("Realistic") == w::Mode::kConsole);
  CHECK(w::ParseMode("realistic") == w::Mode::kRealistic);

  // Keeping all tint changes nothing; keeping none gives grey of the same brightness.
  const w::Rgb noon{0.68f * 1.095f, 0.58f * 1.095f, 0.385f * 1.095f};
  const w::Rgb same = w::Saturation(noon, 1.0f);
  CHECK(Near(same.r, noon.r) && Near(same.g, noon.g) && Near(same.b, noon.b));
  const w::Rgb grey = w::Saturation(noon, 0.0f);
  CHECK(Near(grey.r, w::Luma(noon)) && Near(grey.g, grey.r) && Near(grey.b, grey.r));

  // Midday sun keeps brightness and becomes whiter (more blue per red).
  const w::Rgb sun = w::Sun(noon);
  CHECK(Near(w::Luma(sun), w::Luma(noon)));
  CHECK(sun.b / sun.r > noon.b / noon.r);
  CHECK(sun.r >= sun.g && sun.g >= sun.b);

  // Sunset sun stays clearly warm and non-negative.
  const w::Rgb sunset = w::Sun({0.526f, 0.225f, 0.017f});
  CHECK(sunset.r > sunset.g && sunset.g > sunset.b && sunset.b >= 0.0f);

  // Flat ambient follows the game's 0.7 * sky + 0.3 * ground mix.
  const w::Rgb amb = w::Ambient({1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f});
  CHECK(Near(amb.r, 0.7f) && Near(amb.b, 0.7f));

  // Fog loses tint and leans toward the sky's hue at the same brightness.
  const w::Rgb sky{0.143f, 0.185f, 0.234f};
  const w::Rgb haze{0.80f, 0.55f, 0.40f};
  const w::Rgb fog = w::Fog(haze, sky);
  CHECK(Near(w::Luma(fog), w::Luma(haze)));
  CHECK(fog.b / fog.r > haze.b / haze.r);
  CHECK(Near(w::TowardHue(haze, sky, 0.0f).r, haze.r));
  const w::Rgb full = w::TowardHue(haze, sky, 1.0f);
  const w::Rgb over = w::TowardHue(haze, sky, 4.0f);
  CHECK(Near(over.r, full.r) && Near(over.g, full.g) && Near(over.b, full.b) && over.r >= 0.0f);

  // Colour grading strength.
  CHECK(Near(w::ColorGrade(0.99f), 0.99f * w::kGrade));

  // Combined Realistic(Colours) matches the per-field transforms, with fog using the new sky.
  const w::Rgb ground{0.40f, 0.25f, 0.10f};
  const w::Rgb scatter{0.90f, 0.60f, 0.30f};
  const w::Colours out = w::Realistic({noon, sky, ground, haze, scatter});
  const w::Rgb exp_sky = w::Sky(sky);
  const w::Rgb exp_fog = w::Fog(haze, exp_sky);
  const w::Rgb exp_scatter = w::Fog(scatter, exp_sky);
  CHECK(Near(out.sun.r, sun.r) && Near(out.sun.g, sun.g) && Near(out.sun.b, sun.b));
  CHECK(Near(out.sky.r, exp_sky.r) && Near(out.sky.g, exp_sky.g) && Near(out.sky.b, exp_sky.b));
  CHECK(Near(out.fog.r, exp_fog.r) && Near(out.fog.g, exp_fog.g) && Near(out.fog.b, exp_fog.b));
  CHECK(Near(out.scatter.r, exp_scatter.r) && Near(out.scatter.g, exp_scatter.g) &&
        Near(out.scatter.b, exp_scatter.b));

  // Shipped constants and reference afternoon sun.
  CHECK(w::Luma({1.0f, 0.0f, 0.0f}) == 0.2126f);
  CHECK(w::Luma({0.0f, 0.0f, 1.0f}) == 0.0722f);
  CHECK(w::kSunSaturation == 0.75f && w::kGroundSaturation == 0.55f && w::kSkySaturation == 0.85f);
  CHECK(w::kFogSaturation == 0.55f && w::kFogSkyHue == 0.15f);
  CHECK(w::kSunScale == 1.0f && w::kSkyScale == 1.0f && w::kGrade == 0.7f);
  const w::Rgb logged = w::Sun({0.637f, 0.430f, 0.095f});
  CHECK(std::fabs(logged.r - 0.590f) < 1e-3f && std::fabs(logged.g - 0.435f) < 1e-3f &&
        std::fabs(logged.b - 0.184f) < 1e-3f);

  std::puts("world lighting: ok");
  return 0;
}
