// FH1-nx: rain (fh1_weather): where there is a roof, which camera the game is showing and whether the car has a windscreen.
//
// The game's own reverb knows both: COpenWorldReverb::Update (base sub_82B9B668, TU4 sub_82C59DC8, the same fields) gets the
// camera each frame and holds the zones of the loaded part of the map: height bands with triangles seen from above, each corner
// between two kinds of echo. The covered kinds go into the renderer's map (rain::Cover). It only reads, and only with the rain on.
// The game calls it through a table, so it is not in CMakeLists.txt's route list.

#include "fh1_rain_core.h"
#include "fh1_tu4_addresses.h"
#include "live/guest_memory_nx.h"

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#if FH1_IS_TITLE_UPDATE_V4
#define FH1_RAIN_REVERB_UPDATE sub_82C59DC8
#define FH1_RAIN_ORIG_REVERB_UPDATE __imp__sub_82C59DC8
#else
#define FH1_RAIN_REVERB_UPDATE sub_82B9B668
#define FH1_RAIN_ORIG_REVERB_UPDATE __imp__sub_82B9B668
#endif

extern "C" REX_FUNC(FH1_RAIN_ORIG_REVERB_UPDATE);

namespace {
namespace rain = fh1::rain;

uint32_t Load32(uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, forza::GuestPtr(base, address), 4);
  return __builtin_bswap32(v);
}

float LoadF(uint8_t* base, uint32_t address) {
  const uint32_t v = Load32(base, address);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

// PGTunnel, PGUnderPass, MultiCarPark, Warehouse in the game's list of echoes.
float Roofed(uint32_t kind) { return kind == 12 || kind == 17 || kind == 18 || kind == 19 ? 1.0f : 0.0f; }

void AddZone(uint8_t* base, uint32_t zone, const float camera[3], rain::Cover& cover) {
  const float first = Roofed(Load32(base, zone + 8)), second = Roofed(Load32(base, zone + 12));
  if (first == 0.0f && second == 0.0f) return;
  // A zone's own box: height, x, z. A road over a tunnel is out of the tunnel's band.
  const float reach = float(rain::Cover::kCells) * rain::Cover::kCell * 0.5f;
  if (camera[1] < LoadF(base, zone + 16) || camera[1] > LoadF(base, zone + 20) || camera[0] + reach < LoadF(base, zone + 28) ||
      camera[0] - reach > LoadF(base, zone + 36) || camera[2] + reach < LoadF(base, zone + 32) ||
      camera[2] - reach > LoadF(base, zone + 40)) {
    return;
  }
  const uint32_t begin = Load32(base, zone + 48), end = Load32(base, zone + 52);
  if (!begin || end < begin || end - begin > 4 * 4096) return;
  for (uint32_t at = begin; at < end; at += 4) {
    const uint32_t triangle = Load32(base, at);
    if (!triangle) continue;
    float p[3][3];
    for (uint32_t k = 0; k < 3; ++k) {
      for (uint32_t c = 0; c < 3; ++c) p[k][c] = LoadF(base, triangle + 20 + k * 12 + c * 4);
      p[k][2] = first + (second - first) * p[k][2];
    }
    cover.Add(p);
  }
}

// The name of the player's car (Data_Car.MediaName), or "": the first car of the world whose driver is the player. The game
// keeps it in the car as a std::string, up to 15 letters in place. The fields are the same in TU4.
std::string PlayersCar(uint8_t* base) {
  const auto plausible = [](uint32_t address) { return address >= 0x00100000 && address < 0xF0000000; };
  uint32_t world = Load32(base, fh1nx::Fh1GuestAddr(0x832DF024u));
  for (int i = 0; i < 2 && plausible(world); ++i) world = Load32(base, world + 4);
  if (!plausible(world)) return {};
  const uint32_t begin = Load32(base, world + 128), end = Load32(base, world + 132);
  if (!plausible(begin) || end < begin || end - begin > 4 * 64) return {};
  for (uint32_t at = begin; at < end; at += 4) {
    const uint32_t car = Load32(base, at);
    if (!plausible(car) || Load32(base, car + 11728) != 0) continue;
    const uint32_t name = car + 12388, length = Load32(base, name + 16), room = Load32(base, name + 20);
    const uint32_t text = room < 16 ? name : Load32(base, name);
    if (length > 64 || room < length || !plausible(text)) return {};
    std::string out(length, '\0');
    std::memcpy(out.data(), forza::GuestPtr(base, text), length);
    return out;
  }
  return {};
}

void ReadGame(uint8_t* base, uint32_t reverb, uint32_t listener) {
  static float last[3] = {1e9f, 0.0f, 0.0f};
  static uint32_t calls = 0;
  static bool logged = false;
  const float camera[3] = {LoadF(base, listener + 64), LoadF(base, listener + 68), LoadF(base, listener + 72)};
  if (!std::isfinite(camera[0] + camera[1] + camera[2])) return;
  rain::Shared& shared = rain::g_shared;
  shared.altitude.store(camera[1], std::memory_order_relaxed);
  shared.altitude_valid.store(true, std::memory_order_relaxed);
  shared.view.store(int(Load32(base, listener + 80)), std::memory_order_relaxed);
  // Every time, not with the roofs below: the player can take another car or turn the wipers on in between.
  if (!shared.wipers.load(std::memory_order_relaxed)) {
    shared.windscreen.store(false, std::memory_order_relaxed);
  } else {
    const std::string car = PlayersCar(base);
    shared.windscreen.store(!car.empty() && rain::HasWindscreen(car), std::memory_order_relaxed);
  }

  const std::lock_guard guard(shared.cover_lock);
  // Again after a few metres, and once a second for the parts of the map that load meanwhile.
  if (std::fabs(camera[0] - last[0]) > 4.0f || std::fabs(camera[1] - last[1]) > 2.0f || std::fabs(camera[2] - last[2]) > 4.0f ||
      ++calls >= 30) {
    calls = 0;
    std::memcpy(last, camera, sizeof(last));
    shared.cover.Begin(camera[0], camera[2]);
    const uint32_t head = Load32(base, reverb + 160);
    uint32_t node = head ? Load32(base, head) : 0;
    for (int left = 1024; left > 0 && node && node != head; --left, node = Load32(base, node)) {
      if (const uint32_t zone = Load32(base, node + 8)) AddZone(base, zone, camera, shared.cover);
    }
  }
  const float roof = rain::Smooth(0.35f, 0.65f, shared.cover.At(camera[0], camera[2]));
  const float shelter = shared.shelter.load(std::memory_order_relaxed);
  shared.shelter.store(shelter + (roof - shelter) * 0.2f, std::memory_order_relaxed);
  if (roof > 0.5f && !logged) {
    logged = true;
    REXLOG_INFO("[rain] first roof over the camera at {:.0f} {:.0f} {:.0f}", camera[0], camera[1], camera[2]);
  }
}

}  // namespace

extern "C" REX_FUNC(FH1_RAIN_REVERB_UPDATE) {
  const uint32_t reverb = ctx.r3.u32, holder = ctx.r4.u32;
  FH1_RAIN_ORIG_REVERB_UPDATE(ctx, base);
  if (!rain::g_shared.wanted.load(std::memory_order_relaxed) || !reverb || !holder) return;
  if (const uint32_t listener = Load32(base, holder)) ReadGame(base, reverb, listener);
}
