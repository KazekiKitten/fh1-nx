// FH1-nx: rain (fh1_rain), the parts without SDK or deko3d: when it rains, the camera the streaks are drawn with, and the
// game's sky turned overcast. Host test: tools/tests/run_rain_test.sh. Design: docs/experimental.md, "Rain".
//
// One amount from 0 (dry) to 1 (heavy) drives everything: the light (app/src/fh1_world_lighting.cpp), the sky's constants
// (app/src/fh1_dk_graphics.cpp) and the streaks (fh1_dk_rain.cpp).
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace fh1::rain {

enum class Mode : uint8_t { kOff, kOn, kChanging };

inline Mode ParseMode(std::string_view v) {
  return v == "on" ? Mode::kOn : v == "changing" ? Mode::kChanging : Mode::kOff;
}

inline float Smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// ---- When it rains

inline constexpr float kSteady = 0.8f;        // ON: steady rain
inline constexpr float kFadeSeconds = 15.0f;  // the fastest change from dry to heavy, whatever the game's clock does

inline uint32_t Hash(uint32_t v) {
  v = (v ^ 61u) ^ (v >> 16);
  v *= 9u;
  v ^= v >> 4;
  v *= 0x27D4EB2Du;
  return v ^ (v >> 15);
}

// CHANGING: the strength wanted at a time of the game's day. Each game hour is dry or has a strength, and the hours run into
// each other, so showers come and go with the clock. `day` picks another pattern.
inline float ShowerAt(uint32_t day, double seconds) {
  const auto hour_strength = [](uint32_t hour) {
    const uint32_t h = Hash(hour * 2654435761u + 17u);
    return (h & 0xFFu) < 97u ? 0.4f + 0.6f * float((h >> 8) & 0xFFu) / 255.0f : 0.0f;  // 38 % of the hours
  };
  const double hours = std::clamp(seconds, 0.0, 86400.0) / 3600.0;
  const uint32_t whole = std::min(uint32_t(hours), 23u);
  const uint32_t first = day * 24u + whole;
  const float t = Smooth(0.0f, 1.0f, float(hours - double(whole)));
  const float a = hour_strength(first), b = hour_strength(first + 1u);
  return a + (b - a) * t;
}

// The amount, stepped once a frame. Without a world (`clock` < 0: menus, loading) it is dry.
struct Weather {
  float amount = 0.0f;
  uint32_t day = 0;
  double last_clock = -1.0;

  float Step(Mode mode, double clock, float dt) {
    if (mode == Mode::kOff || clock < 0.0) {
      amount = 0.0f;
      last_clock = -1.0;
      return amount;
    }
    const bool first = last_clock < 0.0;
    if (!first && clock < last_clock - 43200.0) ++day;  // past midnight
    last_clock = clock;
    const float wanted = mode == Mode::kOn ? kSteady : ShowerAt(day, clock);
    // The world appears already in its weather.
    const float step = first ? 1.0f : std::clamp(dt, 0.0f, 0.25f) / kFadeSeconds;
    amount += std::clamp(wanted - amount, -step, step);
    return amount;
  }
};

// Clouds come before the first drops and leave after the last.
inline float Overcast(float amount) { return Smooth(0.0f, 0.45f, amount); }
inline float Drops(float amount) {
  const float a = std::clamp((amount - 0.1f) / 0.9f, 0.0f, 1.0f);
  return a * std::sqrt(a);
}

// What the lighting hook (game thread) hands to the renderer. Each value is whole on its own and changes slowly, so no lock.
struct Shared {
  std::atomic<bool> wanted{false};  // fh1_rain is not "off"
  std::atomic<float> amount{0.0f};
  std::array<std::atomic<float>, 3> air{};  // the overcast sky's light, linear
};
inline Shared g_shared;

// ---- The sky. Its pixel shaders by their container's hash (fh1::native::Shader::huella, the one the renderer's other
// constants use; not EntradaShader::huella, nor the microcode's). The base game and Title Update 4 have the same ones.

inline constexpr uint64_t kSkyPs = 0x21128113A1A53549ull;
inline constexpr uint64_t kSunDiscPs = 0xA5D84AD2F1729E7Bull;
inline constexpr uint64_t kCloudsPs = 0x4A2CCE8B7C3E72F1ull;       // both cloud layers
inline constexpr uint64_t kCloudsFrontPs = 0xB8529DA71454FC70ull;  // the front one only
inline constexpr uint64_t kCumulusPs = 0x83517A9CEEA926E5ull;
inline constexpr uint64_t kCumulusBackPs = 0xEA36CD99AA220217ull;
inline constexpr uint64_t kCumulusCubePs = 0xCDF5FC61212AAFE9ull;

inline bool IsSky(uint64_t ps) {
  return ps == kSkyPs || ps == kSunDiscPs || ps == kCloudsPs || ps == kCloudsFrontPs || ps == kCumulusPs ||
         ps == kCumulusBackPs || ps == kCumulusCubePs;
}

// The constants of one sky draw for an overcast sky. read(register, component) gives the game's pixel constant,
// write(register, component, value) replaces it. air: Shared::air; k: Overcast(amount).
template <typename Read, typename Write>
void OvercastSky(uint64_t ps, const float air[3], float k, Read&& read, Write&& write) {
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

// ---- The camera, from the vertex constants that are in place when the scene pass ends.

struct Camera {
  float right[3] = {}, up[3] = {}, forward[3] = {};
  double position[3] = {};
  float px = 0.0f, py = 0.0f;  // the projection's scales
  float near_plane = 0.0f;
};

// constants: the 256 vertex float4 (host order). c243-c245 are the rows of the inverse view matrix (c24x.w the position) and
// c128-c131 the last car or track draw's world-view-projection, whose rows give the projection: |row 0| / |row 3| and
// |row 1| / |row 3| (its scale, if any, cancels), and the depth row's constant, the near plane. false: not a 16:9 camera.
inline bool ReadCamera(const uint32_t* constants, Camera& camera) {
  const auto at = [&](uint32_t reg, uint32_t c) {
    float f;
    std::memcpy(&f, constants + reg * 4 + c, 4);
    return double(f);
  };
  const auto dot = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  double axis[3][3], row[4][4];
  for (uint32_t i = 0; i < 3; ++i) {
    for (uint32_t j = 0; j < 3; ++j) axis[j][i] = at(243 + i, j);
    camera.position[i] = at(243 + i, 3);
    if (!std::isfinite(camera.position[i]) || std::fabs(camera.position[i]) > 1e5) return false;
  }
  for (uint32_t i = 0; i < 4; ++i) {
    for (uint32_t c = 0; c < 4; ++c) row[i][c] = at(128 + i, c);
  }
  for (uint32_t i = 0; i < 3; ++i) {
    if (!(std::fabs(dot(axis[i], axis[i]) - 1.0) < 0.01) || !(std::fabs(dot(axis[i], axis[(i + 1) % 3])) < 0.01)) {
      return false;
    }
  }
  const double scale2 = dot(row[3], row[3]);
  if (!(scale2 > 1e-8) || !std::isfinite(scale2)) return false;
  const double px = std::sqrt(dot(row[0], row[0]) / scale2), py = std::sqrt(dot(row[1], row[1]) / scale2);
  if (!(px > 0.2 && px < 20.0) || !(std::fabs(py / px - 16.0 / 9.0) < 0.02)) return false;
  // clip.z = a * w - near, with a a hair over 1.
  const double near_plane = dot(row[2], row[3]) / scale2 * row[3][3] - row[2][3];
  if (!(near_plane > 0.01 && near_plane < 2.0)) return false;
  for (uint32_t c = 0; c < 3; ++c) {
    camera.right[c] = float(axis[0][c]);
    camera.up[c] = float(axis[1][c]);
    camera.forward[c] = float(axis[2][c]);
  }
  camera.px = float(px);
  camera.py = float(py);
  camera.near_plane = float(near_plane);
  return true;
}

// ---- The streaks

inline constexpr uint32_t kMaxStreaks = 7600;  // at amount 1, in the box: 0.65 a cubic metre
inline constexpr uint32_t kSpeeds = 4;         // drops of four sizes fall at four speeds
inline constexpr float kBox[3] = {30.0f, 13.0f, 30.0f};
inline constexpr float kBoxAhead = 11.0f;    // the box's centre, metres in front of the camera
inline constexpr float kExposure = 0.021f;   // seconds of movement a streak shows
inline constexpr float kWind[2] = {0.9f, 0.4f};
inline constexpr float kFall[kSpeeds] = {7.0f, 8.4f, 9.6f, 11.0f};  // metres a second

// The drops live in one box of rain that repeats over the world, and the shader folds them into the box around the camera. What
// it needs is each speed's shift, in doubles here: the world is kilometres wide and the time grows.
struct Fall {
  double shift[kSpeeds][3] = {};  // metres fallen and drifted, within the box
  double camera[3] = {};
  double last_position[3] = {};  // at the last step that took time
  float velocity[3] = {};        // the camera's, smoothed
  bool started = false;

  void Step(const double position[3], double dt) {
    dt = std::clamp(dt, 0.0, 0.1);
    std::copy(position, position + 3, camera);
    for (uint32_t s = 0; s < kSpeeds; ++s) {
      const double v[3] = {kWind[0], -kFall[s], kWind[1]};
      for (uint32_t c = 0; c < 3; ++c) shift[s][c] = std::fmod(shift[s][c] + v[c] * dt, double(kBox[c]));
    }
    if (dt > 0.001) {
      double moved[3], speed2 = 0.0;
      for (uint32_t c = 0; c < 3; ++c) {
        moved[c] = (position[c] - last_position[c]) / dt;
        speed2 += moved[c] * moved[c];
      }
      const bool cut = !started || !(speed2 < 150.0 * 150.0);  // another camera, or the car put elsewhere
      const float keep = float(std::exp(-dt / 0.08));
      for (uint32_t c = 0; c < 3; ++c) velocity[c] = cut ? 0.0f : float(moved[c]) + (velocity[c] - float(moved[c])) * keep;
      started = true;
      for (uint32_t c = 0; c < 3; ++c) last_position[c] = position[c];
    }
  }

  // Where speed s's drops are from the camera, before the fold: in [0, box).
  float Offset(uint32_t s, uint32_t c) const {
    const double b = kBox[c];
    const double o = std::fmod(shift[s][c] - camera[c], b);
    return float(o < 0.0 ? o + b : o);
  }
  // The streak from its tail to its head, in metres: the drop's movement as the camera sees it. Capped, so that rain at 400 km/h
  // stays rain instead of a tunnel of lines.
  void Streak(uint32_t s, float out[3]) const {
    out[0] = (kWind[0] - velocity[0]) * kExposure;
    out[1] = (-kFall[s] - velocity[1]) * kExposure;
    out[2] = (kWind[1] - velocity[2]) * kExposure;
    const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
    const float cap = 0.85f;
    if (length > cap) {
      for (uint32_t c = 0; c < 3; ++c) out[c] *= cap / length;
    }
  }
};

// The streaks' uniform block (std140, fh1_dk_rain.cpp).
struct Block {
  float right[4], up[4], forward[4];  // world axes times the projection's scale; forward.w the near plane
  float low[4];                       // the box's low corner from the camera; w: metres of a streak's half width
  float box[4];                       // its size; w: the smallest half width in pixels
  float offset[kSpeeds][4];           // Fall::Offset
  float streak[kSpeeds][4];           // Fall::Streak
  float colour[4];                    // linear, w the opacity
  float lamps[4];                     // headlights on the rain at night, linear
  float screen[4];                    // half the picture's width and height in pixels
};
static_assert(sizeof(Block) == 16 * 16);

inline Block MakeBlock(const Camera& camera, const Fall& fall, const float air[3], float width, float height) {
  Block b{};
  // The scene is drawn mirrored and upside down on the Xenos (both projection scales are negative); its last pass turns it.
  for (uint32_t c = 0; c < 3; ++c) {
    b.right[c] = -camera.px * camera.right[c];
    b.up[c] = -camera.py * camera.up[c];
    b.forward[c] = camera.forward[c];
    b.low[c] = camera.forward[c] * kBoxAhead - kBox[c] * 0.5f;
    b.box[c] = kBox[c];
  }
  b.forward[3] = camera.near_plane;
  b.low[1] += 1.0f;
  b.low[3] = 0.0016f;
  b.box[3] = 0.62f * height / 720.0f;
  for (uint32_t s = 0; s < kSpeeds; ++s) {
    for (uint32_t c = 0; c < 3; ++c) b.offset[s][c] = fall.Offset(s, c);
    fall.Streak(s, b.streak[s]);
  }
  // A drop shows the bright sky above it, not only the air behind.
  float luma = 0.2126f * air[0] + 0.7152f * air[1] + 0.0722f * air[2];
  for (uint32_t c = 0; c < 3; ++c) b.colour[c] = 1.65f * air[c];
  b.colour[3] = 0.52f;
  const float night = 1.0f - Smooth(0.03f, 0.12f, luma);
  b.lamps[0] = 0.34f * night;
  b.lamps[1] = 0.32f * night;
  b.lamps[2] = 0.27f * night;
  b.screen[0] = width * 0.5f;
  b.screen[1] = height * 0.5f;
  return b;
}

}  // namespace fh1::rain
