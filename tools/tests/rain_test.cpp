// FH1-nx: host test for the weather (src/renderer/fh1_rain_core.h and the weather part of app/src/fh1_world_lighting.h).
#include "fh1_rain_sound.h"
#include "fh1_rain_core.h"
#include "fh1_weather_sky.h"
#include "fh1_world_lighting.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <vector>

namespace r = fh1::rain;
namespace w = fh1nx::world_lighting;

#define CHECK(x)                                                         \
  do {                                                                   \
    if (!(x)) {                                                          \
      std::fprintf(stderr, "rain: FAIL line %d: %s\n", __LINE__, #x);    \
      std::exit(1);                                                      \
    }                                                                    \
  } while (false)

static bool Near(double a, double b, double e = 1e-3) { return std::fabs(a - b) < e; }

static void Showers() {
  CHECK(r::ParseMode("off") == r::Mode::kOff && r::ParseMode("") == r::Mode::kOff);
  CHECK(r::ParseMode("rain") == r::Mode::kRain && r::ParseMode("winter") == r::Mode::kWinter && r::ParseMode("changing") == r::Mode::kChanging);
  // Over many days it is mostly dry, sometimes heavy, and never jumps, midnight included.
  int wet = 0, heavy = 0, all = 0;
  float before = r::ShowerAt(0, 0.0);
  for (uint32_t day = 0; day < 60; ++day) {
    for (int s = 0; s < 86400; s += 60, ++all) {
      const float a = r::ShowerAt(day, s);
      CHECK(a >= 0.0f && a <= 1.0f && std::fabs(a - before) < 0.03f);
      wet += a > 0.1f;
      heavy += a > 0.7f;
      before = a;
    }
  }
  CHECK(wet > all / 4 && wet < all * 3 / 4 && heavy > all / 20);

  r::Weather weather;
  weather.Step(r::Mode::kOff, 40000.0, 0.03f);
  CHECK(weather.now.cloud == 0.0f);
  weather.Step(r::Mode::kStorm, -1.0, 0.03f);  // a menu
  CHECK(weather.now.rain == 0.0f && weather.now.cloud == 0.0f);
  weather.Step(r::Mode::kRain, 40000.0, 0.03f);  // the world appears in its weather
  CHECK(Near(weather.now.rain, r::kSteady) && weather.now.cloud == 1.0f && weather.now.storm == 0.0f && weather.now.white == 0.0f);
  CHECK(Near(weather.now.thick, r::kSteady / 380.0f, 1e-6));

  // Any weather into any other: nothing jumps, and it arrives.
  using M = r::Mode;
  for (const M mode : {M::kBlizzard, M::kStorm, M::kSnow, M::kOvercast, M::kWinter, M::kChanging, M::kRain}) {
    for (int i = 0; i < 3000; ++i) {
      const r::Look b = weather.now;
      weather.Step(mode, 40000.0, 0.033f);
      const r::Look& n = weather.now;
      const float step = 0.034f / r::kFadeSeconds;
      CHECK(std::fabs(n.rain - b.rain) <= step && std::fabs(n.snow - b.snow) <= step && std::fabs(n.storm - b.storm) <= step);
      CHECK(std::fabs(n.cloud - b.cloud) <= 2.0f * step && std::fabs(n.white - b.white) <= step && std::fabs(n.wind - b.wind) <= 12.0f * step);
      CHECK((n.rain < 0.2f && n.snow < 0.2f) || n.cloud > 0.3f);  // no rain from a blue sky
      CHECK(weather.Gust() > 0.0f && weather.Gust() < 1.4f * n.wind);
    }
    const r::Look to = r::LookOf(mode, weather.day, 40000.0);
    CHECK(Near(weather.now.rain, to.rain) && Near(weather.now.snow, to.snow) && Near(weather.now.storm, to.storm));
    CHECK(Near(weather.now.white, to.white) && Near(weather.now.wind, to.wind) && Near(weather.now.thick, to.thick, 1e-5));
  }
  CHECK(r::LookOf(M::kStorm, 0, 0).storm == 1.0f && r::LookOf(M::kBlizzard, 0, 0).wind > 12.0f && r::LookOf(M::kSnow, 0, 0).wind < 2.0f);
  CHECK(r::LayersOf(M::kOvercast) == 0 && r::LayersOf(M::kWinter) == (r::kRainLayers | r::kSnowLayers));
  r::Weather changing;
  changing.Step(M::kChanging, 0.0, 0.03f);
  for (int i = 1; i < 4000; ++i) {
    // The clock jumps about: the rain may not.
    const float last = changing.now.rain;
    changing.Step(M::kChanging, std::fmod(i * 7919.0, 86400.0), 0.033f);
    CHECK(std::fabs(changing.now.rain - last) <= 0.033f / r::kFadeSeconds + 1e-6f);
  }
  CHECK(r::Drops(0.0f) == 0.0f && Near(r::Drops(1.0f), 1.0) && r::Overcast(0.05f) > 0.0f && r::Drops(0.05f) == 0.0f);
}

static void Light() {
  // The colours of a frame at noon (docs/experimental.md).
  const w::Colours noon{{0.973f, 0.838f, 0.586f}, {0.170f, 0.225f, 0.277f}, {0.178f, 0.172f, 0.102f},
                        {0.090f, 0.136f, 0.144f}, {0.223f, 0.223f, 0.223f}};
  const w::Colours dry = w::Weathered(noon, {});
  CHECK(dry.sun.r == noon.sun.r && dry.sky.g == noon.sky.g && dry.fog.b == noon.fog.b && dry.scatter.r == noon.scatter.r);
  const w::Colours wet = w::Weathered(noon, {.cloud = 1.0f});
  const float floor_dry = 0.88f * w::Luma(noon.sun) + w::Luma(noon.sky);
  const float floor_wet = 0.88f * w::Luma(wet.sun) + w::Luma(wet.sky);
  CHECK(floor_wet < 0.65f * floor_dry && floor_wet > 0.35f * floor_dry);  // darker, not night
  CHECK(w::Luma(wet.sun) < 0.25f * w::Luma(wet.sky));                     // no hard shadows
  CHECK(wet.sky.b > wet.sky.r && Near(wet.fog.g, wet.sky.g));
  // Midnight stays darker than noon, and rain never makes it brighter.
  const w::Colours night{{0.02f, 0.025f, 0.04f}, {0.01f, 0.013f, 0.02f}, {0.004f, 0.004f, 0.005f}, {0.004f, 0.005f, 0.008f}, {0, 0, 0}};
  const w::Colours night_wet = w::Weathered(night, {.cloud = 1.0f});
  CHECK(w::Luma(night_wet.sky) + w::Luma(night_wet.sun) < w::Luma(night.sky) + w::Luma(night.sun));

  // The view in the rain: where the fog halves it. The same from thin fog and from dense fog a kilometre away.
  const auto half = [](w::FogRange f) { return f.start + 1.0f / f.density; };
  for (const w::FogRange game : {w::FogRange{0.0003f, 993.0f}, w::FogRange{0.03f, 1000.0f}}) {
    CHECK(half(w::WeatherFog(game, 0.0f, 0.0f / 380.0f)) == half(game));
    CHECK(Near(half(w::WeatherFog(game, 1.0f, 1.0f / 380.0f)), 395.0, 0.5) && Near(half(w::WeatherFog(game, 1.0f, 0.5f / 380.0f)), 775.0, 0.5));
  }
  CHECK(half(w::WeatherFog({0.03f, 1000.0f}, 0.5f, 0.2f / 380.0f)) > 500.0f);  // no wall while it comes in
  CHECK(w::WeatherFog({0.02f, 100.0f}, 1.0f, 1.0f / 380.0f).density == 0.02f);  // already foggier
}

static void Sky() {
  std::map<std::pair<uint32_t, uint32_t>, float> game, now;
  const auto read = [&](uint32_t reg, uint32_t c) {
    CHECK(!now.count({reg, c}));  // each constant once: what is read is the game's
    return game[{reg, c}];
  };
  const auto write = [&](uint32_t reg, uint32_t c, float v) { now[{reg, c}] = v; };
  r::Sky air{{0.37f, 0.40f, 0.43f}, 1.0f};
  game[{100, 0}] = 2.0f;
  game[{7, 0}] = 0.48f;
  r::OvercastSky(r::kSkyPs, air, read, write);
  CHECK(Near(now[{7, 0}] * 2.0f, 0.37f) && (now[{6, 0}] < now[{7, 0}]) && !now.count({100, 0}));
  now.clear();
  r::OvercastSky(r::kSkyPs, r::Sky{}, read, write);
  CHECK((now[{7, 0}] == 0.48f));
  for (const uint64_t ps : {r::kCloudsPs, r::kCloudsFrontPs, r::kSunDiscPs, r::kCumulusPs, r::kCumulusBackPs,
                            r::kCumulusCubePs, r::kSkyFogPs, r::kStarsPs}) {
    CHECK(r::IsSky(ps));
    now.clear();
    game.clear();
    game[{1, 0}] = game[{5, 0}] = 0.43f;
    game[{1, 3}] = 0.8f;
    game[{100, 0}] = 2.0f;
    r::OvercastSky(ps, air, read, write);
    CHECK(!now.empty());
    if (ps == r::kCloudsPs) CHECK((now[{1, 0}] < 0.2f) && (now[{5, 0}] < 0.2f));
    if (ps == r::kStarsPs) CHECK((now[{1, 3}] == 0.0f) && !now.count({1, 0}));
    if (ps == r::kCumulusCubePs) CHECK((now[{2, 0}] == 0.0f) && (now[{12, 1}] > 0.2f));
  }
  CHECK(r::IsSky(r::kSkyCubePs));
  now.clear();
  game.clear();
  r::OvercastSky(r::kSkyCubePs, air, read, write);
  CHECK(now.empty());  // sky-only cubemap PS has no colour constants; gradient is in kSkyCubeVs
  game[{100, 0}] = 2.0f;
  r::OvercastSkyVs(r::kCumulusCubeVs, air, read, write);
  CHECK(Near(now[{11, 0}] * 2.0f, 0.37f) && (now[{10, 0}] < now[{11, 0}]));
  now.clear();
  r::OvercastSkyVs(0x123456789ABCDEF0ull, air, read, write);
  CHECK(now.empty());
  CHECK(!r::IsSky(0x0B099C32607F6926ull));
}

static void CameraAndDrops() {
  // The constants at the end of the scene pass of a real frame.
  std::vector<uint32_t> k(256 * 4);
  const auto set = [&](uint32_t reg, std::initializer_list<float> v) {
    uint32_t c = 0;
    for (const float f : v) k[reg * 4 + c++] = std::bit_cast<uint32_t>(f);
  };
  CHECK([&] { r::Camera c; return !r::ReadCamera(k.data(), c); }());  // zeros: no camera
  set(243, {-0.46623f, 0.07327f, 0.88162f, -19.19407f});
  set(244, {0.00031f, 0.99658f, -0.08266f, 102.45975f});
  set(245, {-0.88466f, -0.03827f, -0.46466f, -3497.0332f});
  set(128, {0.47312f, -0.00031f, -0.89774f, 3148.52588f});
  set(129, {-0.13218f, -1.79787f, -0.06904f, 423.09503f});
  set(130, {0.88164f, -0.08266f, 0.46466f, -1599.84985f});
  set(131, {0.88162f, -0.08266f, 0.46466f, -1599.52576f});
  r::Camera camera;
  CHECK(r::ReadCamera(k.data(), camera));
  CHECK(Near(camera.px, 1.01478) && Near(camera.py, 1.80405) && Near(camera.near_plane, 0.3, 0.05));
  CHECK(Near(camera.position[1], 102.45975) && Near(camera.forward[0], 0.88162));

  // Ten seconds at 60 m/s: what the shader makes of the shifts must be the drops' own path, box after box.
  r::Fall fall;
  double position[3] = {3980.0, 102.0, -3497.0};
  const double dt = 1.0 / 30.0;
  fall.Step(position, dt);
  CHECK(fall.velocity[0] == 0.0f);  // the first frame has no speed
  const double seed[3] = {0.3 * r::kBox[0], 0.7 * r::kBox[1], 0.1 * r::kBox[2]};
  double drop[3];
  for (int c = 0; c < 3; ++c) drop[c] = seed[c] + fall.shift[2][c];
  for (int i = 0; i < 300; ++i) {
    position[0] += 60.0 * dt;
    fall.Step(position, dt);
    drop[0] += r::kWindWay[0] * dt;
    drop[1] -= r::kFall[2] * dt;
    drop[2] += r::kWindWay[1] * dt;
    for (uint32_t c = 0; c < 3; ++c) {
      const double b = r::kBox[c];
      double away = std::fmod(seed[c] + fall.Offset(2, c) - (drop[c] - position[c]), b);
      away = std::min(std::fabs(away), b - std::fabs(away));
      CHECK(away < 0.002);
      CHECK(fall.Offset(2, c) >= 0.0f && fall.Offset(2, c) <= r::kBox[c]);
    }
  }
  CHECK(Near(fall.velocity[0], 60.0, 0.1) && Near(fall.velocity[1], 0.0));
  float streak[3];
  fall.Streak(0, streak);
  CHECK(streak[0] < -0.8f && streak[1] < 0.0f && std::sqrt(streak[0] * streak[0] + streak[1] * streak[1]) <= 0.851f);
  position[2] += 900.0;  // a fast travel
  fall.Step(position, dt);
  CHECK(fall.velocity[0] == 0.0f && fall.velocity[2] == 0.0f);

  // A point in front of the camera lands in the middle; one to its right goes left and one above goes down, as the scene is drawn.
  const float air[3] = {0.4f, 0.4f, 0.4f};
  const r::Block b = r::MakeBlock(camera, fall, air, 1280.0f, 720.0f);
  const auto x = [&](const float* p) { return b.right[0] * p[0] + b.right[1] * p[1] + b.right[2] * p[2]; };
  const auto y = [&](const float* p) { return b.up[0] * p[0] + b.up[1] * p[1] + b.up[2] * p[2]; };
  CHECK(Near(x(camera.forward), 0.0) && Near(y(camera.forward), 0.0));
  CHECK(x(camera.right) < -1.0f && y(camera.up) < -1.8f);
  CHECK(b.lamps[0] == 0.0f);
  const float dark[3] = {0.01f, 0.01f, 0.01f};
  CHECK(r::MakeBlock(camera, fall, dark, 1280.0f, 720.0f).lamps[0] > 0.3f);
}

static void Wetness() {
  r::Weather weather;
  weather.Step(r::Mode::kRain, 40000.0, 0.03f);
  CHECK(weather.wet == 1.0f);  // the world appears already wet
  weather.Step(r::Mode::kOff, 40000.0, 0.03f);
  CHECK(weather.wet == 0.0f);
  float wet = 0.0f;
  int frames = 0;
  for (; wet < 1.0f; ++frames) wet = r::StepWet(wet, r::kSteady, 1.0f / 30.0f);
  CHECK(Near(frames / 30.0, 18.0, 0.2));
  for (frames = 0; wet > 0.0f; ++frames) wet = r::StepWet(wet, 0.0f, 1.0f / 30.0f);
  CHECK(Near(frames / 30.0, 45.0, 0.3));
}

static void Roofs() {
  r::Cover cover;
  cover.Begin(-1000.7f, 502.3f);
  CHECK(!cover.any && cover.At(-1000.7f, 502.3f) == 0.0f);
  // A tunnel 10 m wide along z, open (0) at z 480 and closed (1) from z 500 on, in both windings.
  const float a[3][3] = {{-1005, 480, 0}, {-995, 480, 0}, {-995, 500, 1}}, b[3][3] = {{-1005, 480, 0}, {-1005, 500, 1}, {-995, 500, 1}};
  const float c[3][3] = {{-1005, 500, 1}, {-995, 500, 1}, {-995, 5000, 1}}, d[3][3] = {{-1005, 500, 1}, {-995, 5000, 1}, {-1005, 5000, 1}};
  for (const auto* p : {a, b, c, d}) cover.Add(p);
  CHECK(cover.any && cover.At(-1000.0f, 520.0f) > 0.99f && cover.At(-1000.0f, 470.0f) == 0.0f);
  CHECK(Near(cover.At(-1000.0f, 490.0f), 0.5, 0.06) && cover.At(-990.0f, 520.0f) == 0.0f && cover.At(-1010.0f, 520.0f) == 0.0f);
  CHECK(cover.At(-1000.0f, 3000.0f) == 0.0f);  // outside the map
  const float line[3][3] = {{-1000, 500, 1}, {-1000, 510, 1}, {-1000, 520, 1}};
  cover.Begin(-1000.0f, 500.0f);
  cover.Add(line);
  CHECK(!cover.any);
}

static void Cars() {
  CHECK(std::is_sorted(std::begin(r::kRoadPs), std::end(r::kRoadPs)) && r::IsRoad(r::kRoadPs[7]) && !r::IsRoad(r::kSkyPs));
  std::vector<uint32_t> k(256 * 4);
  const auto set = [&](uint32_t reg, uint32_t c, float v) { k[reg * 4 + c] = std::bit_cast<uint32_t>(v); };
  for (uint32_t c = 0; c < 3; ++c) set(8 + c, c, 1.0f);
  r::Traffic traffic;
  const double dt = 1.0 / 30.0;
  for (int i = 0; i < 60; ++i) {
    traffic.Clear();
    set(11, 0, 5.0f);
    set(11, 1, 1.0f);
    set(11, 2, float(i * dt * 20.0));
    traffic.Note(k.data(), 3);
    set(11, 1, 9.0f);
    traffic.Note(k.data(), 3);  // the same car's wheel: the body's draw counts
    set(11, 0, 500.0f);
    traffic.Note(k.data(), 4);  // too far
    traffic.Step(dt);
  }
  CHECK(traffic.count == 1 && traffic.cars[0].position[1] == 1.0 && Near(traffic.movers[3].velocity[2], 20.0, 0.05));
  set(8, 0, 2.0f);
  set(11, 0, 5.0f);
  traffic.Clear();
  traffic.Note(k.data(), 5);  // not a car's axes
  CHECK(traffic.count == 0);
  traffic.Step(dt);
  CHECK(!traffic.movers[3].known);
  set(8, 0, 1.0f);
  for (uint32_t id = 1; id < 20; ++id) traffic.Note(k.data(), id);
  CHECK(traffic.count == r::kMaxCars);
  traffic.Step(dt);

  r::Glass glass;
  glass.Step(0.0f, dt);
  CHECK(!glass.up && glass.travel > 0.0f);
  glass.Step(40.0f, dt);
  CHECK(glass.up);

  // The wipers: seconds from one sweep to the next, 0 if there is none in a minute.
  const auto every = [](float falling) {
    r::Wipers w;
    int sweeps = 0;
    for (int i = 0; i < 3600; ++i) {
      w.Step(falling, 1.0 / 60.0);
      if (w.clock == 0.0f && ++sweeps == 3) return w.before;
    }
    CHECK(sweeps == 0);
    return 0.0f;
  };
  CHECK(every(0.0f) == 0.0f);
  CHECK(every(0.1f) > 4.0f && every(0.1f) < 6.0f);
  CHECK(every(r::Drops(r::kSteady)) >= r::Wipers::kSweep && every(r::Drops(r::kSteady)) < 1.4f);
  r::Wipers w;
  w.Step(1.0f, dt);
  CHECK(w.clock == 0.0f);  // at the first drops
  w.Step(0.0f, 0.1);
  CHECK(w.clock > 0.0f && w.clock < 0.11f);  // the rain has stopped: the sweep goes on
  for (int i = 0; i < 2000; ++i) w.Step(0.0f, 0.1);
  CHECK(w.clock == r::Wipers::kLong);
  CHECK(r::HasWindscreen("EAE_Speedster_12") && !r::HasWindscreen("RAD_SR8LM_10"));

  r::Camera camera;
  camera.px = camera.py = 1.0f;
  camera.position[0] = -3.0;
  camera.position[1] = 2.5;
  r::Cover cover;
  auto wet = std::make_unique<r::Wet>();
  r::FillWet(*wet, r::Block{}, camera, traffic, cover, 0.7f, 0.6f, 0.0f, glass, true, 5000.0);
  CHECK(wet->world[0] == r::kNoisePeriod - 3.0f && wet->ray_up[3] == 0.7f && wet->world[3] == 0.6f && wet->view[3] == -1.0f);
  r::FillAir(*wet, {.snow = 0.5f, .white = 1.0f, .fog_density = 0.01f, .bolt = {1.0f, 2.0f, 3.0f}, .bolt_age = 0.1f, .strike = 4097}, r::Fall{});
  CHECK(wet->snow[0] == 0.5f && wet->snow[1] == 1.0f && wet->haze[0] == 0.01f && wet->bolt[3] == 0.1f && wet->flash[1] == 1.0f);
  CHECK(wet->haze[2] == -1.0f);  // no wipers
  r::FillAir(*wet, {.wiper_clock = 0.5f, .wiper_before = 2.0f}, r::Fall{});
  CHECK(wet->haze[2] == 0.5f && wet->haze[3] == 2.0f);
  CHECK(wet->cover[3] == 0.0f && wet->ray_right[3] < 1024.0f && wet->car[0][3][0] == 8.0f);

  // The cockpit, as a recorded frame has it: the driver, leaning, and the cabin, in any order.
  const auto pose = [&](float lean, float x, float y, float z) {
    k.assign(k.size(), 0);
    const float c = std::cos(lean), s = std::sin(lean);
    const float rows[4][3] = {{1, 0, 0}, {0, c, s}, {0, -s, c}, {x, y, z}};
    for (uint32_t r = 0; r < 4; ++r) {
      for (uint32_t i = 0; i < 3; ++i) set(8 + r, i, rows[r][i]);
    }
  };
  r::Traffic inside;
  pose(0.0f, 30.0f, -0.94f, 0.3f);
  inside.NoteCabin(k.data());
  CHECK(!inside.in_cabin);  // too far for a cabin
  pose(0.0f, 0.0f, 0.1f, 0.0f);
  inside.NoteCabin(k.data());
  CHECK(!inside.in_cabin);  // round the eyes: a sky
  pose(0.23f, 0.02f, -0.57f, 0.01f);
  inside.NoteCabin(k.data());
  CHECK(!inside.in_cabin);  // the driver
  pose(0.23f, 0.08f, -0.70f, -0.13f);
  inside.NoteCabin(k.data());
  CHECK(!inside.in_cabin);  // the Impreza 22B's, the furthest seen
  pose(0.0f, 0.3f, -0.94f, 0.3f);
  set(243, 3, 271.0f);
  inside.NoteCabin(k.data());
  CHECK(inside.in_cabin);
  pose(0.23f, 0.02f, -0.57f, 0.01f);
  inside.Note(k.data(), 6);
  pose(0.0f, 0.5f, -1.2f, 0.3f);
  inside.NoteCabin(k.data());  // the first is kept, before or after the driver
  r::FillWet(*wet, r::Block{}, camera, inside, cover, 0.7f, 0.6f, 0.0f, glass, true, 5000.0);
  const auto& own = wet->car[r::kMaxCars];
  CHECK(own[3][3] == 1.0f && own[3][0] == 0.3f && own[1][1] == 1.0f && own[0][3] == 64.0f && Near(wet->view[0], -1.19, 0.001));
  CHECK(wet->car[0][3][3] == 0.0f);  // not the driver
  r::Traffic full = traffic;  // eight cars and the cabin: the eighth keeps its place
  full.in_cabin = true;
  full.cabin = inside.cabin;
  r::FillWet(*wet, r::Block{}, camera, full, cover, 0.7f, 0.6f, 0.0f, glass, true, 5000.0);
  CHECK(full.count == r::kMaxCars && wet->car[r::kMaxCars - 1][0][3] == float(full.cars[r::kMaxCars - 1].id) && own[0][3] == 64.0f);
  r::FillWet(*wet, r::Block{}, camera, inside, cover, 0.7f, 0.6f, 0.0f, glass, false, 5000.0);
  CHECK(own[3][3] == 0.0f);  // another view
  inside.Clear();
  CHECK(!inside.in_cabin);
  // The parts of the Audi quattro's cockpit model, with the eyes at 0.32 0.9 0.32 in the car's space.
  pose(-0.32f, -0.9f, -0.32f, 0.0f);
  const auto outside = [&](float y, float z, float radius) {
    set(116, 1, y);
    set(116, 2, z);
    set(116, 3, radius);
    set(159, 1, 0.586f);  // left from a part before: not looked at
    set(159, 2, 0.412f);
    set(159, 3, 1.555f);
    const bool is = r::OutsideTheGlass(k.data());
    set(116, 1, 0.0f);  // the same part in the paint's shader
    set(116, 2, 0.0f);
    set(116, 3, 1.0f);
    set(159, 1, y);
    set(159, 2, z);
    set(159, 3, radius);
    CHECK(r::OutsideTheGlass(k.data()) == is);
    return is;
  };
  CHECK(outside(0.634f, -1.302f, 0.962f) && outside(0.819f, -0.681f, 1.607f));  // the hood and the body
  CHECK(!outside(0.586f, 0.412f, 1.555f) && !outside(0.606f, 0.093f, 0.673f));  // the cabin, a seat
  CHECK(!outside(0.7f, -0.38f, 0.02f));                                         // a needle
  pose(0.02f, -0.57f, 0.01f, 0.0f);
  CHECK(!outside(0.634f, -1.302f, 0.962f));  // the driver, whatever its bones are
  pose(-0.32f, -0.9f, -5.0f, 0.0f);
  CHECK(!outside(0.634f, -1.302f, 0.962f));  // another car's
}

void Sound() {
  r::SoundLoop loop;
  int steps = 1;
  while (!loop.Step()) ++steps;
  CHECK(steps == int((r::SoundLoop::kFrames + r::SoundLoop::kSeam + r::SoundLoop::kStep - 1) / r::SoundLoop::kStep));
  const float* s = loop.samples();
  double seam = 0.0, middle = 0.0;
  float peak = 0.0f;
  const size_t n = size_t(r::SoundLoop::kFrames) * 2, part = 9600;
  for (size_t i = 0; i < n; ++i) peak = std::max(peak, std::fabs(s[i]));
  for (size_t i = 0; i < part; ++i) {
    seam += s[i] * s[i];  // where the end fades into the start
    middle += s[n / 2 + i] * s[n / 2 + i];
  }
  CHECK(peak > 0.05f && peak < 0.3f);  // well under the game's sound, never near clipping
  CHECK(seam / middle > 0.5 && seam / middle < 2.0);
}

int main() {
  Sound();
  Showers();
  Light();
  Sky();
  CameraAndDrops();
  Wetness();
  Roofs();
  Cars();
  std::printf("rain: all passed\n");
}
