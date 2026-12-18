// FH1-nx: Horizon World endless drop-in shared free roam hooks (Base disc addresses).
// Enables Join-in-Progress (JUMP IN), race type 18 online free roam flow, solo world start,
// and unrestricted ("any class") garage filter for Horizon World (playlist 3 / Co-op playlist 20).

#include "../fh1_tu4_addresses.h"
#include "guest_memory_nx.h"
#include "live.h"
#include "world_session.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>

REXCVAR_DEFINE_BOOL(world_drop_in, true, "Network/Forza Live",
                    "Horizon World (Find Game's shared free roam) runs as an online free roam "
                    "that players drop into (JUMP IN) and that starts with one player");

namespace {

constexpr uint32_t kModeFindGame = 7;
constexpr uint32_t kOnlineGame = fh1nx::Fh1GuestAddr(0x83305CC4u);
constexpr uint32_t kGameModeInfo = fh1nx::Fh1GuestAddr(0x832DF00Cu);
constexpr uint32_t kRaceTypeOnlineRace = 6, kRaceTypeOnlineFreeRoam = 18;
constexpr uint32_t kHudModeFreeRoam = 17;

// Online game offsets (Base disc vs TU4)
constexpr uint32_t kHost = 344, kInGame = 48;
constexpr uint32_t kPreset = FH1_IS_TITLE_UPDATE_V4 ? 440 : 436;
constexpr uint32_t kBucketCheck = FH1_IS_TITLE_UPDATE_V4 ? 2172 : 2148,
                   kBucketCheckDue = kBucketCheck + 4;

uint32_t Load32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
void Store32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

bool Trace() {
  static const bool on = [] {
    const char* v = std::getenv("FORZA_WORLD_TRACE");
    return v && *v && *v != '0';
  }();
  return on;
}

uint32_t WorldGame(uint8_t* base) {
  if (!REXCVAR_GET(world_drop_in)) return 0;
  const uint32_t game = Load32(forza::GuestPtr(base, kOnlineGame));
  if (!game) return 0;
  const uint8_t* g = forza::GuestPtr(base, game);
  if (!forza::world_session::IsWorld(forza::LiveMatchPlaylist(), Load32(g + 40), g[kPreset])) {
    return 0;
  }
  return game;
}

bool JoinInProgressSite(uint32_t lr, const PPCContext& ctx) {
  switch (lr) {
    case fh1nx::Fh1GuestAddr(0x8270101Cu):  // lobby screen update: JUMP IN available
    case fh1nx::Fh1GuestAddr(0x828196F4u):  // lobby countdown in state 10: time until JUMP IN
    case fh1nx::Fh1GuestAddr(0x8281B364u):  // lobby state 10 label: FREE ROAM IN PROGRESS
    case fh1nx::Fh1GuestAddr(0x82893B20u):  // host: player's ready flag while game runs
    case fh1nx::Fh1GuestAddr(0x8288DCD8u):  // every peer: player whose status became "in game" gets car
    case fh1nx::Fh1GuestAddr(0x82624B04u):  // in free roam, as in custom one
      return true;
    case fh1nx::Fh1GuestAddr(0x826E5354u):  // lobby button filter: JUMP IN button (index 6)
      return ctx.r29.u32 == 6;
    default:
      return false;
  }
}

}  // namespace

extern "C" REX_FUNC(__imp__sub_82865340);
extern "C" REX_FUNC(__imp__sub_825548A0);
extern "C" REX_FUNC(__imp__sub_82875FB8);
extern "C" REX_FUNC(__imp__sub_825F5AA8);

extern "C" REX_FUNC(sub_82865340) {
  const uint32_t mode = ctx.r3.u32, lr = uint32_t(ctx.lr);
  __imp__sub_82865340(ctx, base);
  if (mode != kModeFindGame || !REXCVAR_GET(world_drop_in)) return;
  const bool world = WorldGame(base) != 0;
  const bool custom = world && JoinInProgressSite(lr, ctx);
  if (Trace()) {
    static std::atomic<uint32_t> seen[32];
    bool known = false;
    for (auto& s : seen) {
      uint32_t v = s.load();
      if (v == lr) {
        known = true;
        break;
      }
      if (!v && s.compare_exchange_strong(v, lr)) break;
    }
    if (!known) {
      REXLOG_INFO("WORLD: custom-game check at {:08X} (r29 {}), world {}: {}", lr, ctx.r29.u32,
                  world, custom ? "yes" : "no");
    }
  }
  if (custom) ctx.r3.u64 = 1;
}

extern "C" REX_FUNC(sub_825548A0) {
  if (uint32_t(ctx.lr) == fh1nx::Fh1GuestAddr(0x8286A418u) && ctx.r4.u32 == kRaceTypeOnlineRace &&
      WorldGame(base)) {
    ctx.r4.u64 = kRaceTypeOnlineFreeRoam;
    if (const uint32_t info = Load32(forza::GuestPtr(base, kGameModeInfo))) {
      Store32(forza::GuestPtr(base, info + 52), kHudModeFreeRoam);
    }
    if (Trace()) REXLOG_INFO("WORLD: launching the world as an online free roam");
  }
  __imp__sub_825548A0(ctx, base);
}

extern "C" REX_FUNC(sub_82875FB8) {
  if (const uint32_t game = WorldGame(base)) {
    uint8_t* g = forza::GuestPtr(base, game);
    const bool host = g[kHost] != 0, in_game = Load32(g + kInGame) == 1;
    if (host && !in_game && !Load32(g + kBucketCheck) && !g[kBucketCheckDue]) {
      g[kBucketCheckDue] = 1;
      static std::atomic<int> logged{0};
      if (Trace() && logged.fetch_add(1) < 3) {
        REXLOG_INFO("WORLD: the world's host is alone in its lobby: checking the launch");
      }
    }
  }
  __imp__sub_82875FB8(ctx, base);
}

extern "C" REX_FUNC(sub_825F5AA8) {
  if (REXCVAR_GET(world_drop_in) &&
      (forza::LiveIsWorldPlaylist(forza::LiveMatchPlaylist()) || WorldGame(base))) {
    if (Trace()) REXLOG_INFO("WORLD: the buckets keep any car class");
    return;
  }
  __imp__sub_825F5AA8(ctx, base);
}

namespace forza {

int OnlineGameIsHost() {
  auto* kernel = rex::system::kernel_state();
  if (!kernel || !kernel->memory()) return -1;
  uint8_t* base = kernel->memory()->virtual_membase();
  const uint32_t game = Load32(forza::GuestPtr(base, kOnlineGame));
  if (!game) return -1;
  return forza::GuestPtr(base, game)[kHost] != 0;
}

}  // namespace forza
