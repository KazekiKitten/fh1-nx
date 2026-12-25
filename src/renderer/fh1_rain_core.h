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
#include <iterator>
#include <mutex>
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

// How wet the ground is: it takes a while to get wet and longer to dry.
inline float StepWet(float wet, float amount, float dt) {
  const float wanted = Smooth(0.05f, 0.55f, amount);
  const float step = dt / (wanted > wet ? 18.0f : 45.0f);
  return wet + std::clamp(wanted - wet, -step, step);
}

// The amount, stepped once a frame. Without a world (`clock` < 0: menus, loading) it is dry.
struct Weather {
  float amount = 0.0f;
  float wet = 0.0f;
  uint32_t day = 0;
  double last_clock = -1.0;

  float Step(Mode mode, double clock, float dt) {
    if (mode == Mode::kOff || clock < 0.0) {
      amount = wet = 0.0f;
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
    wet = StepWet(wet, amount, first ? 1e9f : std::clamp(dt, 0.0f, 0.25f));
    return amount;
  }
};

// Clouds come before the first drops and leave after the last.
inline float Overcast(float amount) { return Smooth(0.0f, 0.45f, amount); }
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
  std::atomic<bool> wanted{false};  // fh1_rain is not "off"
  std::atomic<float> amount{0.0f};
  std::atomic<float> wet{0.0f};             // the ground
  std::array<std::atomic<float>, 3> air{};  // the overcast sky's light, linear
  std::atomic<int> view{-1};                // the game's camera: 0 front, 1 behind the car, 2 cockpit; -1 not known
  std::atomic<float> shelter{0.0f};         // the roof over the camera, 0 to 1
  std::mutex cover_lock;
  Cover cover;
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
// rains the road gets 0x40 on top, and the draws that test the stencil do not look at that bit.
inline constexpr uint32_t kRoadStencil = 0x40;
inline constexpr uint32_t kCarStencil = 0x3F;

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

// ---- The cars near the camera, from their draws: the drops on their bodies and the spray behind their wheels.

inline constexpr uint32_t kMaxCars = 8;
inline constexpr float kCarRange = 45.0f;  // metres

struct Car {
  uint32_t id = 0;     // its stencil
  float axis[3][3]{};  // right, up, forward
  double position[3]{};
};

// The vertex constants of a car's draw: c8-c10 its axes and c11 its place. The body is its first draw; the wheels come later.
inline bool ReadCar(const uint32_t* constants, uint32_t id, Car& car) {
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
    const double d = car.position[c] - double(at(243 + c, 3));
    from_camera += d * d;
  }
  return from_camera < double(kCarRange * kCarRange);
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

  void Clear() { count = last_id = 0; }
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

// ---- The constants of every rain shader (std140, fh1_dk_rain.cpp): the streaks' block and the rest.

inline constexpr uint32_t kMaxSplashes = 640;
inline constexpr uint32_t kSprayPuffs = 32;  // a car
inline constexpr uint32_t kLensDrops = 64;
inline constexpr float kNoisePeriod = 64.0f;  // the ground's patterns repeat every so many metres

struct Wet {
  Block streaks;
  float ray_right[4];  // a pixel's direction is forward + x * ray_right + y * ray_up (x, y in clip space); w: seconds
  float ray_up[4];     // w: how wet the ground is
  float world[4];      // the camera's place within the patterns' period; w: Drops(amount)
  float cover[4];      // the cover map's low corner from the camera (x, z), cells a metre; w: 1 with a roof in it
  float view[4];       // x: the ground's height from the camera; y: the roof over the camera; z: Glass::travel; w: cockpit, water down 1 or up -1
  float car[kMaxCars][4][4];  // right, up, forward (w: id, speed along it, sideways speed), place from the camera (w: 1 own car)
  uint32_t cells[Cover::kCells * Cover::kCells / 16][4];
};
static_assert(sizeof(Wet) == 16 * (16 + 5 + 32 + 144));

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
  if (own >= 0 && nearest < 6.0f) w.car[own][3][3] = 1.0f;  // the camera is in or on it
  static_assert(sizeof(w.cells) == Cover::kCells * Cover::kCells);
  std::memcpy(w.cells, cover.cells.data(), sizeof(w.cells));
}

}  // namespace fh1::rain
