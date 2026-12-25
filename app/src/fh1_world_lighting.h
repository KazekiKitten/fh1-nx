// FH1-nx: realistic world lighting math and presentation offsets (no SDK includes).
// Ported from ForzaHorizon1-ReImagined PR #1023 (GPL-3.0-or-later).
//
// Each frame the game passes the track's time-of-day colours to CTrackPresentation::SetAnimatedSettings
// (base sub_82D4F258, TU4 sub_82E114D8). Those keys are tinted warm; "realistic" keeps each colour's
// Rec. 709 luma and moves its tint part of the way toward neutral.
#pragma once

#include <cstdint>
#include <string_view>

namespace fh1nx::world_lighting {

// Field offsets inside CTrackPresentation (`this` of SetAnimatedSettings).
// Vectors are four big-endian floats: r, g, b, w.
constexpr uint32_t kAmbient = 0x140u;        // 0.7 * sky + 0.3 * ground (verified in both builds)
constexpr uint32_t kHemiTop = 0x150u;        // light from the sky
constexpr uint32_t kHemiBottom = 0x160u;     // bounce from the ground
constexpr uint32_t kSunColour = 0x3E0u;      // sun colour * intensity
constexpr uint32_t kSunColourHalf = 0x490u;  // kSunColour * 0.5
constexpr uint32_t kFogColour = 0x510u;      // first vector of the 80-byte fog block
constexpr uint32_t kFogDensity = 0x520u;     // float: the view through it halves every 1 / density metres
constexpr uint32_t kFogStart = 0x524u;       // float: metres before it starts
constexpr uint32_t kFogScatter = 0x530u;     // fog sun-scatter vector

// Field offsets inside CDynamicPost (`this` of CDynamicPost::Update).
// Passed as f1/f2 to the CPU LUT blend helper; restored after the call so scaling cannot compound.
constexpr uint32_t kDayColorGrade = 0x30u;
constexpr uint32_t kNightColorGrade = 0x34u;

enum class Mode { kConsole, kRealistic };

inline Mode ParseMode(std::string_view value) {
  return value == "realistic" ? Mode::kRealistic : Mode::kConsole;
}

struct Rgb {
  float r, g, b;
};

struct Colours {
  Rgb sun;
  Rgb sky;
  Rgb ground;
  Rgb fog;
  Rgb scatter;
};

// Tuned constants from ForzaHorizon1-ReImagined side-by-side captures.
inline constexpr float kSunSaturation = 0.75f;
inline constexpr float kGroundSaturation = 0.55f;
inline constexpr float kSkySaturation = 0.85f;
inline constexpr float kFogSaturation = 0.55f;
inline constexpr float kFogSkyHue = 0.15f;
inline constexpr float kSunScale = 1.0f;
inline constexpr float kSkyScale = 1.0f;
inline constexpr float kGrade = 0.7f;

inline float Luma(Rgb c) { return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b; }

// Scale tint toward Rec. 709 luma while preserving brightness; clamp negatives to zero.
inline Rgb Saturation(Rgb c, float keep) {
  const float l = Luma(c);
  auto f = [&](float v) {
    const float o = l + (v - l) * keep;
    return o > 0.0f ? o : 0.0f;
  };
  return {f(c.r), f(c.g), f(c.b)};
}

inline Rgb Scale(Rgb c, float s) { return {c.r * s, c.g * s, c.b * s}; }

inline Rgb Sun(Rgb c) { return Scale(Saturation(c, kSunSaturation), kSunScale); }
inline Rgb Sky(Rgb c) { return Scale(Saturation(c, kSkySaturation), kSkyScale); }
inline Rgb Ground(Rgb c) { return Saturation(c, kGroundSaturation); }

// Move `c` by `amount` (clamped at 1) toward the hue of `hue` at `c`'s own brightness.
inline Rgb TowardHue(Rgb c, Rgb hue, float amount) {
  const float lh = Luma(hue);
  if (lh <= 0.0f || amount <= 0.0f) return c;
  if (amount > 1.0f) amount = 1.0f;
  const float k = Luma(c) / lh;
  return {c.r + (hue.r * k - c.r) * amount, c.g + (hue.g * k - c.g) * amount,
          c.b + (hue.b * k - c.b) * amount};
}

inline Rgb Fog(Rgb c, Rgb sky) { return TowardHue(Saturation(c, kFogSaturation), sky, kFogSkyHue); }
inline float ColorGrade(float amount) { return amount * kGrade; }

// Game's own flat ambient mix (0.7 * sky + 0.3 * ground).
inline Rgb Ambient(Rgb sky, Rgb ground) {
  return {0.7f * sky.r + 0.3f * ground.r, 0.7f * sky.g + 0.3f * ground.g,
          0.7f * sky.b + 0.3f * ground.b};
}

// Transform the presentation colours to the realistic palette.
// Fog and scatter lean toward the transformed sky hue.
inline Colours Realistic(Colours c) {
  const Rgb sun = Sun(c.sun);
  const Rgb sky = Sky(c.sky);
  const Rgb ground = Ground(c.ground);
  return {sun, sky, ground, Fog(c.fog, sky), Fog(c.scatter, sky)};
}

// ---- Weather (fh1_weather, docs/experimental.md). It works on the colours the game would show, realistic or not, so each weather
// has the right light at noon, at dusk and at night.

// How much of what there is, each 0 to 1 (fh1::rain::Look).
struct Weather {
  float cloud = 0.0f, storm = 0.0f, snow = 0.0f, white = 0.0f, flash = 0.0f;
};

inline Rgb Mix(Rgb a, Rgb b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

// The light of an overcast sky: what is left of the sun comes from all of it, a little blue.
inline Rgb OvercastAir(const Colours& c, const Weather& weather) {
  (void)weather;
  const float l = 0.72f * Luma(c.sky) + 0.30f * Luma(c.sun);
  return {0.93f * l, 1.0f * l, 1.08f * l};
}

inline Colours Weathered(const Colours& c, const Weather& weather) {
  const float overcast = weather.cloud;
  const Rgb air = OvercastAir(c, weather);
  const float sun = 0.09f * Luma(c.sun);  // no shadows to speak of
  const float ground = 0.55f * Luma(c.ground) + 0.05f * Luma(c.sun);
  return {Mix(c.sun, {sun, sun, sun}, overcast), Mix(c.sky, air, overcast),
          Mix(c.ground, {0.97f * ground, ground, 1.02f * ground}, overcast), Mix(c.fog, air, overcast),
          Mix(c.scatter, air, overcast)};  // no glow around the sun
}

// Rain or snow in the air: it starts at the car, and the view halves every 1 / `thick` metres (heavy rain: 380 m). The game's own fog can be denser but start
// a kilometre away, so both values move together (`overcast` from 0 to 1): one alone would put a wall in front of the car.
struct FogRange {
  float density, start;
};
inline FogRange WeatherFog(FogRange game, float overcast, float thick) {
  constexpr float kStart = 15.0f;
  const float wet = thick;
  // Where the view halves: a place that is foggier than the weather keeps its own fog.
  if (wet <= 0.0f || (game.density > 0.0f && game.start + 1.0f / game.density <= kStart + 1.0f / wet)) return game;
  return {game.density + (wet - game.density) * overcast, game.start + (kStart - game.start) * overcast};
}

}  // namespace fh1nx::world_lighting
