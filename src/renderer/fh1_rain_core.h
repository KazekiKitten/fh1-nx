// FH1-nx: weather (fh1_weather), the parts without SDK or deko3d: which weather it is, the camera its layers are drawn with and
// their constants. Host test: tools/tests/run_rain_test.sh. Design: docs/experimental.md, "Weather".
//
// A weather is a few amounts (Look). They fade on their own and drive everything: the light and fog
// (app/src/fh1_world_lighting.cpp), the sky's constants (fh1_weather_sky.h) and what is drawn (fh1_dk_rain.cpp and its
// neighbours fh1_dk_snow_ground.cpp, fh1_dk_snowfall.cpp, fh1_dk_lightning.cpp).
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string_view>

namespace fh1::rain {

enum class Mode : uint8_t { kOff, kOvercast, kRain, kStorm, kSnow, kBlizzard, kChanging, kWinter };

inline Mode ParseMode(std::string_view v) {
  if (v == "dynamic") return Mode::kChanging;
  constexpr std::string_view kNames[] = {"off", "overcast", "rain", "storm", "snow", "blizzard", "changing", "winter"};
  const auto it = std::find(std::begin(kNames), std::end(kNames), v);
  return it == std::end(kNames) ? Mode::kOff : Mode(it - std::begin(kNames));
}

inline float Smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// ---- Which weather it is

inline constexpr float kSteady = 0.8f;        // RAIN: steady rain
inline constexpr float kSnowfall = 0.45f;     // SNOW: large calm flakes
inline constexpr float kFadeSeconds = 15.0f;  // the fastest change from dry to heavy, whatever the game's clock does

// Clouds come before the first drops and leave after the last.
inline float Overcast(float amount) { return Smooth(0.0f, 0.45f, amount); }

// What a weather is made of. Each value fades on its own, so any weather runs into any other.
struct Look {
  float cloud = 0.0f;  // the grey sky and its light, 0 to 1
  float rain = 0.0f;   // drops in the air, 0 to 1
  float snow = 0.0f;   // flakes in the air, 0 to 1
  float storm = 0.0f;  // dark clouds, wind and lightning, 0 to 1
  float white = 0.0f;  // snow on the ground, 0 to 1
  float thick = 0.0f;  // the air: the view halves every 1 / thick metres
  float wind = 1.0f;   // metres a second
};

inline Look GreyLook(float s) { return {.cloud = Overcast(s), .thick = Overcast(s) / 2600.0f}; }
// Rain up to a thunderstorm: one scale.
inline Look RainLook(float s) {
  const float storm = Smooth(0.85f, 1.0f, s);
  return {.cloud = Overcast(s), .rain = s, .storm = storm, .thick = s / 380.0f, .wind = 1.0f + 6.0f * storm};
}
// Snowfall up to a blizzard: one scale.
inline Look SnowLook(float s) {
  const float gale = Smooth(0.6f, 1.0f, s);
  return {.cloud = Overcast(s),
          .snow = s,
          .white = s > 0.0f ? 1.0f : 0.0f,
          .thick = s / 260.0f + (1.0f / 130.0f - s / 260.0f) * gale,
          .wind = 1.0f + 12.0f * gale};
}

inline uint32_t Hash(uint32_t v) {
  v = (v ^ 61u) ^ (v >> 16);
  v *= 9u;
  v ^= v >> 4;
  v *= 0x27D4EB2Du;
  return v ^ (v >> 15);
}

// CHANGING: the strength wanted at a time of the game's day. Each game hour is dry or has a strength, and the hours run into
// each other, so showers come and go with the clock. `day` picks another pattern; `chance` in 256 hours are not dry.
inline float Hourly(uint32_t day, double seconds, uint32_t salt, uint32_t chance) {
  const auto hour_strength = [&](uint32_t hour) {
    const uint32_t h = Hash(hour * 2654435761u + salt);
    return (h & 0xFFu) < chance ? 0.4f + 0.6f * float((h >> 8) & 0xFFu) / 255.0f : 0.0f;
  };
  const double hours = std::clamp(seconds, 0.0, 86400.0) / 3600.0;
  const uint32_t whole = std::min(uint32_t(hours), 23u);
  const uint32_t first = day * 24u + whole;
  const float t = Smooth(0.0f, 1.0f, float(hours - double(whole)));
  const float a = hour_strength(first), b = hour_strength(first + 1u);
  return a + (b - a) * t;
}
inline float ShowerAt(uint32_t day, double seconds) { return Hourly(day, seconds, 17u, 97u); }  // 38 % of the hours

inline Look LookOf(Mode mode, uint32_t day, double seconds) {
  switch (mode) {
    case Mode::kOff: return {};
    case Mode::kOvercast: return GreyLook(1.0f);
    case Mode::kRain: return RainLook(kSteady);
    case Mode::kStorm: return RainLook(1.0f);
    case Mode::kSnow: return SnowLook(kSnowfall);
    case Mode::kBlizzard: return SnowLook(1.0f);
    default: break;
  }
  const bool winter = mode == Mode::kWinter;
  const float shower = ShowerAt(day, seconds);
  Look look = winter ? SnowLook(shower) : RainLook(shower);
  const Look grey = GreyLook(Hourly(day, seconds, 91u, 90u));  // some of the dry hours are grey
  look.cloud = std::max(look.cloud, grey.cloud);
  look.thick = std::max(look.thick, grey.thick);
  if (winter) look.white = 1.0f;  // it stays between the showers
  return look;
}

// How wet the ground is: it takes a while to get wet and longer to dry.
inline float StepWet(float wet, float amount, float dt) {
  const float wanted = Smooth(0.05f, 0.55f, amount);
  const float step = dt / (wanted > wet ? 18.0f : 45.0f);
  return wet + std::clamp(wanted - wet, -step, step);
}

// The weather now, stepped once a frame. Without a world (`clock` < 0: menus, loading) there is none.
struct Weather {
  Look now;
  float wet = 0.0f;
  uint32_t day = 0;
  double last_clock = -1.0;
  double seconds = 0.0;

  void Step(Mode mode, double clock, float dt) {
    if (mode == Mode::kOff || clock < 0.0) {
      now = {};
      wet = 0.0f;
      last_clock = -1.0;
      return;
    }
    const bool first = last_clock < 0.0;  // the world appears already in its weather
    if (!first && clock < last_clock - 43200.0) ++day;  // past midnight
    last_clock = clock;
    dt = first ? 1e9f : std::clamp(dt, 0.0f, 0.25f);
    if (!first) seconds = std::fmod(seconds + dt, 3600.0);
    const Look to = LookOf(mode, day, clock);
    const auto go = [&](float& v, float wanted, float range, float over) {
      v += std::clamp(wanted - v, -range * dt / over, range * dt / over);
    };
    go(now.rain, to.rain, 1.0f, kFadeSeconds);
    go(now.snow, to.snow, 1.0f, kFadeSeconds);
    go(now.storm, to.storm, 1.0f, kFadeSeconds);
    go(now.cloud, std::max({to.cloud, Overcast(now.rain), Overcast(now.snow)}), 1.0f, kFadeSeconds * 0.5f);
    go(now.thick, to.thick, 1.0f / 130.0f, kFadeSeconds);
    go(now.wind, to.wind, 12.0f, kFadeSeconds);
    go(now.white, to.white, 1.0f, to.white > now.white ? 40.0f : 60.0f);
    wet = StepWet(wet, now.rain, dt);
  }
  // Gusts: the wind never blows evenly, a gale least.
  float Gust() const {
    const float t = float(seconds);
    return now.wind * (1.0f + 0.22f * std::sin(t * 0.61f) * std::sin(t * 0.23f + 1.0f) + 0.13f * std::sin(t * 1.7f + 2.0f));
  }
};

inline float Drops(float amount) {
  const float a = std::clamp((amount - 0.1f) / 0.9f, 0.0f, 1.0f);
  return a * std::sqrt(a);
}

// ---- Where it does not rain: tunnels, underpasses, car parks. The game has no list of them, but its sound does: each place
// with an echo of its own is a set of triangles on the map with a height band (app/src/fh1_rain_tunnels.cpp). Those under a
// roof go into this map around the camera, seen from above.

struct Cover {
  static constexpr int kCells = 48;
  static constexpr float kCell = 2.0f;  // metres
  float low[2] = {};                    // the world x and z of the first cell's corner
  bool any = false;
  std::array<uint8_t, kCells * kCells> cells{};  // 255: under a roof; rows go along z

  void Begin(float x, float z) {
    low[0] = (std::floor(x / kCell) - float(kCells / 2)) * kCell;
    low[1] = (std::floor(z / kCell) - float(kCells / 2)) * kCell;
    any = false;
    cells.fill(0);
  }
  // Corners x, z and how much of a roof is over them (0 to 1).
  void Add(const float p[3][3]) {
    const float area = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]);
    if (!(std::fabs(area) > 1e-3f)) return;
    const auto cell = [](float v) { return int(std::clamp(v, -1.0f, float(kCells) + 1.0f)); };
    int from[2], to[2];
    for (int c = 0; c < 2; ++c) {
      const auto [a, b] = std::minmax({p[0][c], p[1][c], p[2][c]});
      from[c] = std::max(cell(std::floor((a - low[c]) / kCell - 0.5f)), 0);
      to[c] = std::min(cell(std::ceil((b - low[c]) / kCell - 0.5f)), kCells - 1);
    }
    for (int j = from[1]; j <= to[1]; ++j) {
      for (int i = from[0]; i <= to[0]; ++i) {
        const float x = low[0] + (float(i) + 0.5f) * kCell, z = low[1] + (float(j) + 0.5f) * kCell;
        float weight[3], roof = 0.0f;
        bool inside = true;
        for (int k = 0; k < 3; ++k) {
          const float* a = p[(k + 1) % 3];
          const float* b = p[(k + 2) % 3];
          weight[k] = ((a[0] - x) * (b[1] - z) - (b[0] - x) * (a[1] - z)) / area;
          inside = inside && weight[k] >= -0.001f;
          roof += weight[k] * p[k][2];
        }
        if (!inside) continue;
        uint8_t& out = cells[size_t(j * kCells + i)];
        out = std::max(out, uint8_t(std::clamp(roof, 0.0f, 1.0f) * 255.0f));
        any = any || out;
      }
    }
  }
  float At(float x, float z) const {
    const int i = int(std::floor((x - low[0]) / kCell)), j = int(std::floor((z - low[1]) / kCell));
    return i < 0 || j < 0 || i >= kCells || j >= kCells ? 0.0f : float(cells[size_t(j * kCells + i)]) / 255.0f;
  }
};

// What the game's hooks (game thread) hand to the renderer. Each value is whole on its own and changes slowly, so no lock; the
// cover map has one.
struct Shared {
  std::atomic<bool> wanted{false};      // fh1_weather is not "off"
  std::atomic<bool> wipers{false};      // fh1_wipers
  std::atomic<bool> windscreen{true};   // HasWindscreen of the player's car
  std::atomic<uint32_t> layers{0};      // the Layers it can need: their shaders are made before the first drop
  std::atomic<float> cloud{0.0f}, amount{0.0f}, snow{0.0f}, storm{0.0f}, white{0.0f};  // Look, amount: its rain
  std::atomic<float> wind{1.0f};        // metres a second, with its gusts
  std::atomic<float> wet{0.0f};         // the ground
  std::array<std::atomic<float>, 3> air{};  // the overcast sky's light, linear, a lightning's flash in it
  std::atomic<float> fog_density{0.0f}, fog_start{0.0f};  // the scene's: the view halves every 1 / density metres after start
  std::atomic<float> flash{0.0f};       // the lightning's light now, 0 to 1 (fh1_storm_core.h)
  std::atomic<uint32_t> strike{0};      // the last lightning's number, 0: none yet
  std::atomic<float> strike_age{1e9f};  // seconds
  std::atomic<int> view{-1};                // the game's camera: 0 front, 1 behind the car, 2 cockpit; -1 not known
  std::atomic<float> shelter{0.0f};         // the roof over the camera, 0 to 1
  std::atomic<float> altitude{0.0f};        // camera/world Y elevation in metres (fh1_rain_tunnels.cpp)
  std::atomic<bool> altitude_valid{false};  // true once altitude has been read in the world
  std::atomic<int> custom_race_weather{0};  // 0 = settings default, 1..7 = Clear/Overcast/Rain/Storm/Snow/Blizzard/Dynamic
  std::mutex cover_lock;
  Cover cover;
};
inline Shared g_shared;

enum Layers : uint32_t { kRainLayers = 1, kSnowLayers = 2, kStormLayers = 4 };
inline uint32_t LayersOf(Mode mode) {
  switch (mode) {
    case Mode::kRain: return kRainLayers;
    case Mode::kStorm: return kRainLayers | kStormLayers;
    case Mode::kSnow: case Mode::kBlizzard: case Mode::kWinter: return kRainLayers | kSnowLayers;  // the rain's spray and drops
    case Mode::kChanging: return kRainLayers | kSnowLayers | kStormLayers;
    default: return 0;  // an overcast sky is only constants
  }
}

// ---- The sky. Its pixel shaders by their container's hash (fh1::native::Shader::huella, the one the renderer's other
// constants use; not EntradaShader::huella, nor the microcode's). The base game and Title Update 4 have the same ones.

inline constexpr uint64_t kSkyPs = 0x21128113A1A53549ull;
inline constexpr uint64_t kSunDiscPs = 0xA5D84AD2F1729E7Bull;
inline constexpr uint64_t kCloudsPs = 0x4A2CCE8B7C3E72F1ull;       // both cloud layers
inline constexpr uint64_t kCloudsFrontPs = 0xB8529DA71454FC70ull;  // the front one only
inline constexpr uint64_t kCumulusPs = 0x83517A9CEEA926E5ull;
inline constexpr uint64_t kCumulusBackPs = 0xEA36CD99AA220217ull;
inline constexpr uint64_t kCumulusCubePs = 0xCDF5FC61212AAFE9ull;
inline constexpr uint64_t kSkyCubePs = 0xBBC3A9CE20EF9031ull;      // reflection cubemap sky without clouds
inline constexpr uint64_t kSkyFogPs = 0xE119328808ACE145ull;       // horizon fog + sun scatter over the sky dome
inline constexpr uint64_t kStarsPs = 0x4E1DE3C16B190559ull;        // night stars
// Reflection cubemap sky vertex shaders (they compute the sky gradient in VS and pass sqrt(sky) to PS).
inline constexpr uint64_t kCumulusCubeVs = 0x658DC2C5851A7B07ull;  // paired with kCumulusCubePs
inline constexpr uint64_t kSkyCubeVs = 0x2F4FC1C582E0CFEDull;      // paired with kSkyCubePs

inline bool IsSky(uint64_t ps) {
  return ps == kSkyPs || ps == kSunDiscPs || ps == kCloudsPs || ps == kCloudsFrontPs || ps == kCumulusPs ||
         ps == kCumulusBackPs || ps == kCumulusCubePs || ps == kSkyCubePs || ps == kSkyFogPs || ps == kStarsPs;
}

// The game's road pixel shaders (H_ROAD_*), by the same hash, sorted: only what they draw gets wet and shiny. The six they
// share with the terrain's shaders are left out.
inline constexpr uint64_t kRoadPs[] = {
    0x051BA68597F7167Cull, 0x05829E704C02CE5Aull, 0x101CB7DFFEAF2E55ull, 0x162F00D8E50980C0ull, 0x1773354422DED07Eull,
    0x2452B4EA94D82E29ull, 0x2CB081CD12A6C245ull, 0x3284C1EB529F3FEDull, 0x33BD2CB216DC3AD7ull, 0x347B32141EFF3D90ull,
    0x365DE697F02CBDD8ull, 0x38BD0F37CB3CA3B8ull, 0x3B724F3E66BEE07Bull, 0x3BCC0CBF1F52C622ull, 0x3FEEC7C3DC4488D1ull,
    0x415DD87D3DD362CFull, 0x43483325523FEECAull, 0x47E3FCE28654A53Bull, 0x4DCF5B76C1EA66E4ull, 0x4EDFFF6933A4BDC5ull,
    0x5059D07F9B8D163Aull, 0x511623C8CB9F2E22ull, 0x597DBD8595A5131Cull, 0x59907EAAB441B9E1ull, 0x5F370A72BB621709ull,
    0x617E94038738CA1Cull, 0x6913244AAC6DF23Cull, 0x6AD367019447F2B2ull, 0x6AF8B233D288F35Cull, 0x6D4106DF0EEAA19Aull,
    0x6FFC006E9AC225D2ull, 0x80D7489FCE9D4260ull, 0x8802B4783316FF24ull, 0x949FD882A1875197ull, 0xA513638A3E8D938Cull,
    0xA5EA5FEC6424E8D4ull, 0xA9BC666291030988ull, 0xABB3543110AD1AA5ull, 0xAEFE444E76036BF8ull, 0xB2128DB3C2A9EC54ull,
    0xB2325F6C84B2ECF3ull, 0xB89186AE735C90ECull, 0xBB243F55DD05E5D9ull, 0xBB7F9FD99C81E23Cull, 0xBCC9A821240AE284ull,
    0xC300C42498DBAD7Eull, 0xC89A4B2CC91C3616ull, 0xE3C181E5A07C1970ull, 0xE77510ADA1D69AB1ull, 0xE79FE120B3FF68A3ull,
    0xE965A6F1E314DB9Full, 0xEDBCD1A77FDA7233ull, 0xEF3241F143436EB0ull, 0xF277B3B7B1DD445Eull, 0xF32A6AF203B1F09Dull,
    0xF4FCEA0F8D27B707ull, 0xF624A869CD1B423Aull, 0xF9460BC5AF11C2EAull, 0xFD867E2B8B23EEADull, 0xFE7CADABB36B8432ull,
};
inline bool IsRoad(uint64_t ps) { return std::binary_search(std::begin(kRoadPs), std::end(kRoadPs), ps); }

// The scene's stencil: 0 the world, 0x01-0x3F each car's own number, 0x80 where a car's shadow is being worked out. While it
// rains the road gets 0x40 on top, and so does the player's car outside its windscreen in the cockpit's view; the draws that test
// the stencil do not look at that bit.
inline constexpr uint32_t kRoadStencil = 0x40;
inline constexpr uint32_t kCarStencil = 0x3F;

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
inline constexpr float kWindWay[2] = {0.914f, 0.406f};               // where it blows, x and z
inline constexpr float kFall[kSpeeds] = {7.0f, 8.4f, 9.6f, 11.0f};  // metres a second
inline constexpr float kSnowFall[kSpeeds] = {0.9f, 1.2f, 1.5f, 1.9f};
inline constexpr float kNoisePeriod = 64.0f;  // the ground's patterns repeat every so many metres

// The drops live in one box of rain that repeats over the world, and the shader folds them into the box around the camera. What
// it needs is each speed's shift, in doubles here: the world is kilometres wide and the time grows.
struct Fall {
  double shift[kSpeeds][3] = {};  // metres fallen and drifted, within the box
  double camera[3] = {};
  double last_position[3] = {};  // at the last step that took time
  float velocity[3] = {};        // the camera's, smoothed
  float wind = 1.0f, snowy = 0.0f;  // now; snowy 0: rain falls, 1: snow
  double blown[2] = {};             // metres the wind has gone, within kNoisePeriod
  bool started = false;

  float FallSpeed(uint32_t s) const { return kFall[s] + (kSnowFall[s] - kFall[s]) * snowy; }

  void Step(const double position[3], double dt) {
    dt = std::clamp(dt, 0.0, 0.1);
    std::copy(position, position + 3, camera);
    for (uint32_t c = 0; c < 2; ++c) blown[c] = std::fmod(blown[c] + double(kWindWay[c] * wind) * dt, double(kNoisePeriod));
    for (uint32_t s = 0; s < kSpeeds; ++s) {
      const double v[3] = {kWindWay[0] * wind, -FallSpeed(s), kWindWay[1] * wind};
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

  float Speed() const {
    return std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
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
    out[0] = (kWindWay[0] * wind - velocity[0]) * kExposure;
    out[1] = (-FallSpeed(s) - velocity[1]) * kExposure;
    out[2] = (kWindWay[1] * wind - velocity[2]) * kExposure;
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
  // 0.5 / half_tex_size: maps full-res gl_FragCoord.xy directly to UVs in the half-size water target.
  b.screen[2] = 0.5f / float((uint32_t(width) + 1u) / 2u);
  b.screen[3] = 0.5f / float((uint32_t(height) + 1u) / 2u);
  return b;
}

// ---- The cars near the camera, from their draws: the drops on their bodies and the spray behind their wheels.

inline constexpr uint32_t kMaxCars = 8;
inline constexpr float kCarRange = 45.0f;  // metres

struct Car {
  uint32_t id = 0;     // its stencil
  float axis[3][3]{};  // right, up, forward
  double position[3]{};
};

// The vertex constants of a car's draw: c8-c10 its axes and c11 its place. The body is its first draw; the wheels come later.
// `cabin`: the car the camera is in, whose place is from the camera; its c243-c245 are something else's.
inline bool ReadCar(const uint32_t* constants, uint32_t id, Car& car, bool cabin = false) {
  const auto at = [&](uint32_t reg, uint32_t c) {
    float f;
    std::memcpy(&f, constants + reg * 4 + c, 4);
    return f;
  };
  car.id = id;
  double from_camera = 0.0;
  for (uint32_t c = 0; c < 3; ++c) {
    float length = 0.0f;
    for (uint32_t k = 0; k < 3; ++k) {
      car.axis[c][k] = at(8 + c, k);
      length += car.axis[c][k] * car.axis[c][k];
    }
    if (!(std::fabs(length - 1.0f) < 0.02f)) return false;
    car.position[c] = at(11, c);
    const double d = car.position[c] - (cabin ? 0.0 : double(at(243 + c, 3)));
    from_camera += d * d;
  }
  const double range = cabin ? 3.0 : double(kCarRange);
  return from_camera < range * range;
}

// Of what the cockpit's view has around the camera: the driver, 0.53 to 0.72 m from the eyes in seven cars. The lowest car's own
// place is 0.8 m away.
inline bool IsDriver(const Car& car) {
  const double* p = car.position;
  return p[0] * p[0] + p[1] * p[1] + p[2] * p[2] <= 0.76 * 0.76;
}

// In the cockpit's view: whether this draw is a part of the car that is seen through the glass, the hood or the body, and not of
// the cabin or the driver, whose c116 is a bone's. c116 is the part's middle in the car's space and its radius; the shaders of the
// paint and of some trim have them in c159, and 0 0 0 1 in c116. The body and the cabin are both around the driver, but the
// body's middle is higher and further ahead: this line has every cabin right, and the bodies of all but 4 of 150 cars.
inline bool OutsideTheGlass(const uint32_t* constants) {
  Car car;
  if (!ReadCar(constants, 0, car, true) || IsDriver(car)) return false;
  float part[4];
  std::memcpy(part, constants + 116 * 4, sizeof(part));
  if (std::fabs(part[1]) < 0.05f) std::memcpy(part, constants + 159 * 4, sizeof(part));  // no part's middle is on the ground
  float up = part[1], back = part[2];  // from the eyes
  for (uint32_t c = 0; c < 3; ++c) {
    up += float(car.position[c]) * car.axis[1][c];
    back += float(car.position[c]) * car.axis[2][c];
  }
  return -back > 1.0f || 0.45f * up - 0.79f * back + 0.43f * part[3] > 0.93f;
}

// The cars of one frame, and how fast each goes: its place against the last frame's.
struct Traffic {
  std::array<Car, kMaxCars> cars{};
  uint32_t count = 0;
  uint32_t last_id = 0;  // the last draw's, to look at each car once
  struct Mover {
    double position[3]{};
    float velocity[3]{};
    bool known = false, seen = false;
  };
  std::array<Mover, kCarStencil + 1> movers{};
  // In the cockpit the driver and the cabin have their place from the camera, whatever number they are drawn with. The driver
  // leans forward, 0.57 m from the eyes. The cabin's place is the car's, on the ground.
  Car cabin;
  bool in_cabin = false;

  void Clear() {
    count = last_id = 0;
    in_cabin = false;
  }
  // Any draw in the cockpit's view.
  void NoteCabin(const uint32_t* constants) {
    if (in_cabin || !ReadCar(constants, kCarStencil + 1, cabin, true)) return;  // a number no pixel has
    in_cabin = !IsDriver(cabin);
  }
  void Note(const uint32_t* constants, uint32_t id) {
    last_id = id;
    for (uint32_t i = 0; i < count; ++i) {
      if (cars[i].id == id) return;
    }
    if (count < kMaxCars && ReadCar(constants, id, cars[count])) ++count;
  }
  void Step(double dt) {
    for (Mover& m : movers) m.seen = false;
    for (uint32_t i = 0; i < count; ++i) {
      Mover& m = movers[cars[i].id & kCarStencil];
      double moved[3], speed2 = 0.0;
      for (uint32_t c = 0; c < 3; ++c) {
        moved[c] = dt > 0.001 ? (cars[i].position[c] - m.position[c]) / dt : 0.0;
        speed2 += moved[c] * moved[c];
      }
      const bool same = m.known && speed2 < 150.0 * 150.0;  // else another car took the number
      const float keep = float(std::exp(-dt / 0.15));
      for (uint32_t c = 0; c < 3; ++c) {
        m.velocity[c] = same ? float(moved[c]) + (m.velocity[c] - float(moved[c])) * keep : 0.0f;
        m.position[c] = cars[i].position[c];
      }
      m.known = m.seen = true;
    }
    for (Mover& m : movers) m.known = m.seen;
  }
};

// The water on the windscreen: it runs down when the car is slow and the wind pushes it up when it is fast. The way it has gone
// is added up here, so that a change of speed changes its pace and not its place.
struct Glass {
  float travel = 0.0f;
  bool up = false;
  void Step(float speed, double dt) {
    const float pace = -0.12f + 0.6f * Smooth(6.0f, 30.0f, speed);
    up = pace > 0.0f;
    travel = std::fmod(travel + std::fabs(pace) * float(std::clamp(dt, 0.0, 0.1)), 1024.0f);
  }
};

// `car`: the game's name of it (Data_Car.MediaName), "" while not known. The open cars with nothing for a wiper to wipe.
inline bool HasWindscreen(std::string_view car) {
  constexpr std::string_view kOpen[] = {"AST_DBR1_58",    "FER_250TestaRossa_57", "JAG_DType_56",
                                        "LOT_2Eleven_09", "MAZ_MX5SL_10",         "RAD_SR8LM_10"};
  return std::find(std::begin(kOpen), std::end(kOpen), car) == std::end(kOpen);
}

// The wipers in the cockpit. The shader works out from two times where the blades are and when each place was last wiped.
struct Wipers {
  static constexpr float kSweep = 1.3f;  // seconds up and down again (SWEEP in kGlassFs)
  static constexpr float kLong = 100.0f;
  float clock = kLong;   // since the last sweep began; it goes faster in the heaviest rain
  float before = kLong;  // from the sweep before to that one
  // `falling`: what falls on the glass, 0 to 1. The less it is, the longer they rest. A sweep that has begun always ends.
  void Step(float falling, double dt) {
    clock = std::min(clock + float(std::clamp(dt, 0.0, 0.1)) * (1.0f + 0.4f * Smooth(0.7f, 1.0f, falling)), kLong);
    if (falling > 0.02f && clock >= kSweep + 4.0f * (1.0f - Smooth(0.0f, 0.6f, falling))) {
      before = clock;
      clock = 0.0f;
    }
  }
};

// ---- The constants of every rain shader (std140, fh1_dk_rain.cpp): the streaks' block and the rest.

inline constexpr uint32_t kMaxSplashes = 640;
inline constexpr uint32_t kSprayPuffs = 28;  // a car
inline constexpr uint32_t kSprayVerts = 18;
inline constexpr uint32_t kLensDrops = 64;

struct Wet {
  Block streaks;
  float ray_right[4];  // a pixel's direction is forward + x * ray_right + y * ray_up (x, y in clip space); w: seconds
  float ray_up[4];     // w: how wet the ground is
  float world[4];      // the camera's place within the patterns' period; w: Drops(amount)
  float cover[4];      // the cover map's low corner from the camera (x, z), cells a metre; w: 1 with a roof in it
  float view[4];       // x: the ground's height from the camera; y: the roof over the camera; z: Glass::travel; w: cockpit, water down 1 or up -1
  float root[4];       // the square root of the streaks' colour, which is what the scene's target holds
  float snow[4];       // x: flakes in the air 0-1; y: snow on the ground 0-1; z: gale 0-1; w: thunderstorm 0-1
  float wind[4];       // xy: the wind over the ground (x and z), metres a second; zw: metres it has blown, within the patterns' period
  float haze[4];       // the scene's fog, x: density, y: start (the view halves every 1 / x metres after y); zw: Wipers::clock (-1: off) and before
  float bolt[4];       // the last lightning: its foot from the camera; w: seconds since, or -1
  float flash[4];      // x: the lightning's light now, 0-1; y: its number, for a hash; z, w: 0
  float car[kMaxCars][4][4];  // right, up, forward (w: id, speed along it, sideways speed), place from the camera (w: 1 own car)
  uint32_t cells[Cover::kCells * Cover::kCells / 16][4];
};
static_assert(sizeof(Wet) == 16 * (16 + 6 + 5 + 32 + 144));

// The weather beside the rain, for Wet.
struct Air {
  float snow = 0.0f, white = 0.0f, storm = 0.0f;
  float fog_density = 0.0f, fog_start = 0.0f;
  float wiper_clock = -1.0f, wiper_before = 0.0f;
  float flash = 0.0f;
  float bolt[3] = {};  // from the camera
  float bolt_age = -1.0f;
  uint32_t strike = 0;
};
inline void FillAir(Wet& w, const Air& air, const Fall& fall) {
  const float gale = Smooth(3.0f, 12.0f, fall.wind);
  const float values[5][4] = {{air.snow, air.white, gale, air.storm},
                              {kWindWay[0] * fall.wind, kWindWay[1] * fall.wind, float(fall.blown[0]), float(fall.blown[1])},
                              {air.fog_density, air.fog_start, air.wiper_clock, air.wiper_before},
                              {air.bolt[0], air.bolt[1], air.bolt[2], air.bolt_age},
                              {air.flash, float(air.strike % 4096u), 0.0f, 0.0f}};
  static_assert(offsetof(Wet, car) - offsetof(Wet, snow) == sizeof(values));
  std::memcpy(w.snow, values, sizeof(values));
}

inline void FillWet(Wet& w, const Block& streaks, const Camera& camera, const Traffic& traffic,
                    const Cover& cover, float wet, float drops, float shelter, const Glass& glass, bool cockpit,
                    double seconds) {
  w.streaks = streaks;
  const float rx = -1.0f / camera.px, ry = -1.0f / camera.py;
  for (uint32_t c = 0; c < 3; ++c) {
    w.ray_right[c] = rx * camera.right[c];
    w.ray_up[c] = ry * camera.up[c];
    const double m = std::fmod(camera.position[c], double(kNoisePeriod));
    w.world[c] = float(m < 0.0 ? m + double(kNoisePeriod) : m);
  }
  for (uint32_t c = 0; c < 3; ++c) w.root[c] = std::sqrt(std::max(streaks.colour[c], 0.0f));
  w.root[3] = 0.0f;
  w.ray_right[3] = float(std::fmod(seconds, 1024.0));
  w.ray_up[3] = wet;
  w.world[3] = drops;
  w.cover[0] = float(double(cover.low[0]) - camera.position[0]);
  w.cover[1] = float(double(cover.low[1]) - camera.position[2]);
  w.cover[2] = 1.0f / Cover::kCell;
  w.cover[3] = cover.any ? 1.0f : 0.0f;
  float nearest = 1e9f;
  int own = -1;
  std::memset(w.car, 0, sizeof(w.car));
  for (uint32_t i = 0; i < traffic.count; ++i) {
    const Car& car = traffic.cars[i];
    const float* v = traffic.movers[car.id & kCarStencil].velocity;
    float distance = 0.0f;
    for (uint32_t c = 0; c < 3; ++c) {
      for (uint32_t a = 0; a < 3; ++a) w.car[i][a][c] = car.axis[a][c];
      w.car[i][3][c] = float(car.position[c] - camera.position[c]);
      distance += w.car[i][3][c] * w.car[i][3][c];
      w.car[i][1][3] += v[c] * car.axis[2][c];
      w.car[i][2][3] += v[c] * car.axis[0][c];
    }
    w.car[i][0][3] = float(car.id);
    if (distance < nearest) {
      nearest = distance;
      own = int(i);
    }
  }
  // The ground under the nearest car (its origin is a hand over the hubs' middle), or a guess.
  w.view[0] = own >= 0 && nearest < 64.0f ? w.car[own][3][1] - 0.25f : -1.3f;
  w.view[1] = shelter;
  w.view[2] = glass.travel;
  w.view[3] = !cockpit ? 0.0f : glass.up ? -1.0f : 1.0f;
  if (cockpit && traffic.in_cabin) {  // in the last place, which the eighth car seldom needs
    float (&car)[4][4] = w.car[kMaxCars - 1];
    std::memset(car, 0, sizeof(car));
    for (uint32_t c = 0; c < 3; ++c) {
      for (uint32_t a = 0; a < 3; ++a) car[a][c] = traffic.cabin.axis[a][c];
      car[3][c] = float(traffic.cabin.position[c]);
    }
    car[0][3] = float(traffic.cabin.id);
    car[3][3] = 1.0f;
    w.view[0] = car[3][1] - 0.25f;
  } else if (own >= 0 && nearest < 6.0f) {
    w.car[own][3][3] = 1.0f;  // the camera is in or on it
  }
  static_assert(sizeof(w.cells) == Cover::kCells * Cover::kCells);
  std::memcpy(w.cells, cover.cells.data(), sizeof(w.cells));
}

}  // namespace fh1::rain
