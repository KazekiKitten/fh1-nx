// FH1-nx: Horizon World & Co-op Festival event transitions, AI fill/difficulty/cleanup,
// and re-entrant kick guard (Base disc addresses).

#include "../fh1_tu4_addresses.h"
#include "coop_grant_nx.h"
#include "guest_memory_nx.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

REXCVAR_DEFINE_BOOL(world_events, true, "Network/Forza Live",
                    "Horizon World: the world's host takes the events the Forza Live server "
                    "starts (ends the free roam into the event's lobby)");
REXCVAR_DEFINE_INT32(world_event_wait_seconds, 30, "Network/Forza Live",
                     "Horizon World: the wait lobby before an event, in seconds");
REXCVAR_DEFINE_BOOL(world_event_cpu_with_peers, true, "Network/Forza Live",
                    "Horizon World: CPU drivers also in events with more than one human");
REXCVAR_DEFINE_BOOL(world_event_cpu_ready, true, "Network/Forza Live",
                    "Horizon World: after an event the results screen doesn't wait for the "
                    "CPU drivers to be ready to return to the lobby");
REXCVAR_DEFINE_INT32(world_event_ai_grid, 0, "Network/Forza Live",
                     "Horizon World test knob: grid size used by CPU difficulty rule (0 = event grid)");

namespace {

constexpr uint32_t kModeFindGame = 7;
constexpr uint8_t kPresetFreeRoam = 7;
constexpr uint32_t kOnlineGame = fh1nx::Fh1GuestAddr(0x83305CC4u);
constexpr uint32_t kIsAiPlayer = fh1nx::Fh1GuestAddr(0x82865528u);
constexpr uint8_t kStatusHostEndsFreeRoam = 5;

// Online game offsets (Base disc vs TU4)
constexpr uint32_t kMode = 0x28, kState = 0x2C, kInGame = 0x30, kLaunchTime = 0x4C;
constexpr uint32_t kPlayers = 0x10C, kHost = 0x158;
constexpr uint32_t kOptions = 0x1B4;
constexpr uint32_t kOptPreset = FH1_IS_TITLE_UPDATE_V4 ? 4 : 0, kOptTrack = kOptPreset + 4;
constexpr uint32_t kOptMaxPlayers = 0x18, kOptMaxAi = 0x19;
constexpr uint32_t kOptAiDifficulty = 0x296;
constexpr uint32_t kPreset = kOptions + kOptPreset, kTrack = kOptions + kOptTrack;
constexpr uint32_t kMaxPlayers = kOptions + kOptMaxPlayers, kMaxAi = kOptions + kOptMaxAi;
constexpr uint32_t kAiDifficulty = kOptions + kOptAiDifficulty;
constexpr uint32_t kNextReady = FH1_IS_TITLE_UPDATE_V4 ? 0x490 : 0x484;
constexpr uint32_t kNextOptions = FH1_IS_TITLE_UPDATE_V4 ? 0x494 : 0x488,
                   kNextPreset = kNextOptions + kOptPreset;
constexpr uint32_t kRound = FH1_IS_TITLE_UPDATE_V4 ? 0x7F4 : 0x7DC;
constexpr uint32_t kIntermission = FH1_IS_TITLE_UPDATE_V4 ? 0x7FC : 0x7E4;
constexpr uint32_t kShortIntermission = kIntermission + 4;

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
    const char* v = std::getenv("FORZA_EVENT_TRACE");
    return v && *v && *v != '0';
  }();
  return on;
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::atomic<uint32_t> requested_event{0};
std::atomic<int64_t> requested_at{0};

enum class Taking { kIdle, kAsked, kEnded };
Taking taking = Taking::kIdle;
uint32_t taking_event = 0;
int64_t taking_since = 0;

uint32_t world_intermission[2] = {0, 0};
bool intermission_changed = false;
uint8_t last_difficulty = 0xFF;
uint8_t event_max_ai = 0xFF;

std::atomic<uint32_t> campaign_event{0}, campaign_track{0}, campaign_skill{0},
    campaign_temperament{0};
uint32_t campaign_logged = 0;
constexpr uint32_t kDriverLevel = 0x25B, kDriverSkill = 0x260, kDriverTemperament = 0x264;
constexpr uint8_t kAiMedium = 1;

uint32_t WorldPlaylistGame(uint8_t* base) {
  if (!forza::LiveIsWorldPlaylist(forza::LiveMatchPlaylist())) return 0;
  const uint32_t game = Load32(forza::GuestPtr(base, kOnlineGame));
  if (!game || Load32(forza::GuestPtr(base, game + kMode)) != kModeFindGame) return 0;
  return game;
}

uint32_t CallGuest(PPCContext& ctx, uint8_t* base, PPCFunc* fn, uint32_t r3, uint32_t r4 = 0,
                   uint32_t r5 = 0) {
  PPCContext saved = ctx;
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  fn(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

uint8_t AiDifficulty(uint32_t humans, uint32_t grid) {
  if (3 * humans <= grid) return 0;
  if (3 * humans >= 2 * grid) return 2;
  return 1;
}

uint32_t CampaignGame(uint8_t* base) {
  constexpr uint32_t kCoopPlaylist = 20;
  if (forza::LiveMatchPlaylist() != kCoopPlaylist) return 0;
  const uint32_t game = REXCVAR_GET(world_events) ? WorldPlaylistGame(base) : 0;
  if (!game || !campaign_event.load() || !campaign_skill.load()) return 0;
  const uint8_t* g = forza::GuestPtr(base, game);
  if (g[kPreset] == kPresetFreeRoam || Load32(g + kTrack) != campaign_track.load()) return 0;
  return game;
}

void SetCampaignSkill(uint8_t* base, uint32_t driver) {
  if (!driver) return;
  uint8_t* d = forza::GuestPtr(base, driver);
  d[kDriverLevel] = kAiMedium;
  Store32(d + kDriverSkill, campaign_skill.load());
  Store32(d + kDriverTemperament, campaign_temperament.load());
}

void LogGame(const char* what, uint8_t* base, uint32_t game, uint32_t lr) {
  const uint8_t* g = forza::GuestPtr(base, game);
  REXLOG_INFO("EVENT: {} (lr {:08X}): mode {} state {} in game {} host {} players {} preset {} "
              "track {} max {} max AI {} AI diff {} next {} preset {} round {} intermission "
              "{}/{} launch {}",
              what, lr, Load32(g + kMode), Load32(g + kState), Load32(g + kInGame), g[kHost],
              Load32(g + kPlayers), g[kPreset], Load32(g + kTrack), g[kMaxPlayers], g[kMaxAi],
              g[kAiDifficulty], g[kNextReady], g[kNextPreset], (g[kRound] << 8) | g[kRound + 1],
              Load32(g + kIntermission), Load32(g + kShortIntermission), Load32(g + kLaunchTime));
}

}  // namespace

extern "C" REX_FUNC(__imp__sub_8286A800);
extern "C" REX_FUNC(__imp__sub_8287BBE0);
extern "C" REX_FUNC(__imp__sub_825ADB30);
extern "C" REX_FUNC(__imp__sub_8287F670);
extern "C" REX_FUNC(__imp__sub_82877470);
extern "C" REX_FUNC(__imp__sub_8286FC98);
extern "C" REX_FUNC(__imp__sub_82876378);
extern "C" REX_FUNC(__imp__sub_828653D8);
extern "C" REX_FUNC(__imp__sub_8286A468);
extern "C" REX_FUNC(__imp__sub_828754A0);
extern "C" REX_FUNC(__imp__sub_82875840);
extern "C" REX_FUNC(__imp__sub_8247F018);
extern "C" REX_FUNC(__imp__sub_82577AD8);
extern "C" REX_FUNC(__imp__sub_828736E0);
extern "C" REX_FUNC(__imp__sub_823FD208);
extern "C" REX_FUNC(__imp__sub_82880A88);
extern "C" REX_FUNC(__imp__sub_828655E0);
extern "C" REX_FUNC(__imp__sub_82568BD8);
extern "C" REX_FUNC(__imp__sub_82573660);
extern "C" REX_FUNC(sub_8286A468);

namespace forza {
void WorldChallengeFrame(PPCContext& ctx, uint8_t* base);  // world_challenge.cpp
}

namespace {

uint32_t CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t offset,
                     uint32_t r4 = 0) {
  const uint32_t vtable = Load32(forza::GuestPtr(base, object));
  PPCFunc* fn =
      rex::runtime::ResolveIndirectFunction(Load32(forza::GuestPtr(base, vtable + offset)));
  return fn ? CallGuest(ctx, base, fn, object, r4) : 0;
}

std::vector<uint32_t> ManagerPlayers(PPCContext& ctx, uint8_t* base, uint32_t method) {
  std::vector<uint32_t> players;
  PPCContext saved = ctx;
  const uint32_t sp = ctx.r1.u32, list = sp - 0x40, alloc = sp - 0x38;
  ctx.r1.u64 = sp - 0x100;
  ctx.r3.u64 = list;
  ctx.r4.u64 = alloc;
  __imp__sub_8247F018(ctx, base);
  __imp__sub_82577AD8(ctx, base);
  const uint32_t manager = ctx.r3.u32;
  const uint32_t vtable = Load32(forza::GuestPtr(base, manager));
  if (PPCFunc* fill = rex::runtime::ResolveIndirectFunction(
          Load32(forza::GuestPtr(base, vtable + method)))) {
    ctx.r3.u64 = manager;
    ctx.r4.u64 = list;
    fill(ctx, base);
    const uint32_t head = Load32(forza::GuestPtr(base, list));
    uint32_t node = Load32(forza::GuestPtr(base, head));
    for (int n = 0; node != head && n < 64; ++n) {
      players.push_back(Load32(forza::GuestPtr(base, node + 8)));
      node = Load32(forza::GuestPtr(base, node));
    }
  }
  ctx.r3.u64 = list;
  __imp__sub_828736E0(ctx, base);
  ctx.r3.u64 = Load32(forza::GuestPtr(base, list));
  __imp__sub_823FD208(ctx, base);
  ctx = saved;
  return players;
}

uint32_t StatusRecord(PPCContext& ctx, uint8_t* base, uint32_t player) {
  return CallVirtual(ctx, base, player, 0x70);
}

uint32_t Humans(PPCContext& ctx, uint8_t* base, uint32_t game) {
  const uint32_t players = Load32(forza::GuestPtr(base, game + kPlayers));
  const uint32_t ai = CallGuest(ctx, base, __imp__sub_828754A0, game, kIsAiPlayer);
  return players > ai ? players - ai : 0;
}

void ApplyCampaignSkill(PPCContext& ctx, uint8_t* base, const char* what) {
  if (!CampaignGame(base)) return;
  int count = 0;
  for (const uint32_t p : ManagerPlayers(ctx, base, 0x1C)) {
    const uint32_t record = StatusRecord(ctx, base, p);
    if (!record || forza::GuestPtr(base, record)[7] != 1) continue;
    SetCampaignSkill(base, CallVirtual(ctx, base, p, 0x78));
    ++count;
  }
  if (count && (campaign_logged != campaign_event.load() || Trace())) {
    campaign_logged = campaign_event.load();
    REXLOG_INFO("WORLD: campaign event {} ({}): {} CPU driver(s) at skill {} temperament {}",
                campaign_event.load(), what, count, campaign_skill.load(),
                campaign_temperament.load());
  }
}

}  // namespace

extern "C" REX_FUNC(sub_8287BBE0) {
  const uint32_t game = ctx.r3.u32;
  if (Trace()) LogGame("AI fill", base, game, uint32_t(ctx.lr));
  if (REXCVAR_GET(world_events) && game && game == WorldPlaylistGame(base)) {
    uint8_t* g = forza::GuestPtr(base, game);
    if (g[kHost] && g[kPreset] != kPresetFreeRoam) {
      if (event_max_ai == 0xFF) event_max_ai = g[kMaxAi];
      const bool peers = Humans(ctx, base, game) > 1;
      const uint8_t max_ai =
          peers && !REXCVAR_GET(world_event_cpu_with_peers) ? 0 : event_max_ai;
      if (g[kMaxAi] != max_ai) {
        REXLOG_INFO("WORLD: {} CPU drivers at most ({} human(s))", max_ai, Humans(ctx, base, game));
        g[kMaxAi] = max_ai;
      }
    } else {
      event_max_ai = 0xFF;
    }
  }
  __imp__sub_8287BBE0(ctx, base);
}

extern "C" REX_FUNC(sub_82875840) {
  const uint32_t game = ctx.r3.u32, lr = uint32_t(ctx.lr);
  if (Trace()) LogGame("round start", base, game, lr);
  ApplyCampaignSkill(ctx, base, "round start");
  __imp__sub_82875840(ctx, base);
  ApplyCampaignSkill(ctx, base, "round started");
}

extern "C" REX_FUNC(sub_8286A468) {
  const uint32_t game = ctx.r3.u32, player = ctx.r4.u32, status = ctx.r5.u32;
  if (REXCVAR_GET(world_events) && game && game == WorldPlaylistGame(base) &&
      !forza::GuestPtr(base, game)[kHost]) {
    const uint32_t record = StatusRecord(ctx, base, player);
    if (record && forza::GuestPtr(base, record)[7] == 1) return;
  }
  __imp__sub_8286A468(ctx, base);
  if (status != 4 || !REXCVAR_GET(world_events) || game != WorldPlaylistGame(base)) return;
  if (player == CallGuest(ctx, base, __imp__sub_828653D8, game)) {
    ApplyCampaignSkill(ctx, base, "in game");
  }
  uint8_t* g = forza::GuestPtr(base, game);
  if (!g[kHost] || g[kPreset] == kPresetFreeRoam) return;
  if (player != CallGuest(ctx, base, __imp__sub_828653D8, game)) return;
  int count = 0;
  for (const uint32_t p : ManagerPlayers(ctx, base, 0x20)) {
    const uint32_t record = StatusRecord(ctx, base, p);
    const uint8_t* r = forza::GuestPtr(base, record);
    if (record && r[7] == 1 && r[6] != status) {
      CallGuest(ctx, base, sub_8286A468, game, p, status);
      ++count;
    }
  }
  if (count) REXLOG_INFO("WORLD: host is in game: {} CPU driver(s) too", count);
}

extern "C" REX_FUNC(sub_82880A88) {
  if (uint32_t(ctx.lr) == fh1nx::Fh1GuestAddr(0x82875A10u)) {
    const uint8_t* r = forza::GuestPtr(base, ctx.r3.u32);
    if (r[7] == 1) {
      ctx.r3.u64 = 0;
      return;
    }
  }
  __imp__sub_82880A88(ctx, base);
}

extern "C" REX_FUNC(sub_828655E0) {
  if (REXCVAR_GET(world_event_cpu_ready) && REXCVAR_GET(world_events)) {
    const uint8_t* r = forza::GuestPtr(base, ctx.r3.u32);
    if (r[7] == 1) {
      if (const uint32_t game = WorldPlaylistGame(base)) {
        if (forza::GuestPtr(base, game)[kPreset] != kPresetFreeRoam) {
          ctx.r3.u64 = 1;
          return;
        }
      }
    }
  }
  __imp__sub_828655E0(ctx, base);
}

extern "C" REX_FUNC(sub_825ADB30) {
  if (const uint32_t world = WorldPlaylistGame(base)) {
    if (forza::GuestPtr(base, world)[kPreset] == kPresetFreeRoam) {
      forza::WorldChallengeFrame(ctx, base);
    }
  }
  const uint32_t game = REXCVAR_GET(world_events) ? WorldPlaylistGame(base) : 0;
  if (game) {
    uint8_t* g = forza::GuestPtr(base, game);
    const bool world = g[kPreset] == kPresetFreeRoam && g[kHost] != 0;
    const uint32_t event = requested_event.load();
    const int64_t now = NowMs();
    if (!world) {
      taking = Taking::kIdle;
    } else if (taking == Taking::kIdle && event && now - requested_at.load() < 10000) {
      taking = Taking::kAsked;
      taking_event = event;
      taking_since = now;
      requested_event.store(0);
      REXLOG_INFO("WORLD: server starts event {}: asking for next round", event);
      CallGuest(ctx, base, __imp__sub_8286A800, game, 1);
    } else if (taking == Taking::kAsked) {
      const bool next_is_event = g[kNextReady] && g[kNextPreset] != kPresetFreeRoam;
      if (next_is_event || now - taking_since > 15000) {
        const uint32_t player = CallGuest(ctx, base, __imp__sub_828653D8, game);
        REXLOG_INFO("WORLD: {} free roam for event {} (next round preset {})",
                    next_is_event ? "ending" : "no event round came; ending anyway", taking_event,
                    g[kNextPreset]);
        if (player) CallGuest(ctx, base, sub_8286A468, game, player, kStatusHostEndsFreeRoam);
        taking = Taking::kEnded;
      }
    }
  }
  __imp__sub_825ADB30(ctx, base);
}

extern "C" REX_FUNC(sub_8287F670) {
  static bool g_saw_coop_event = false;
  if (const uint32_t game = REXCVAR_GET(world_events) ? WorldPlaylistGame(base) : 0) {
    uint8_t* g = forza::GuestPtr(base, game);
    const bool event = g[kPreset] != kPresetFreeRoam;
    const bool is_coop = forza::LiveMatchPlaylist() == 20;
    if (event) {
      taking = Taking::kIdle;
      if (is_coop) g_saw_coop_event = true;
    }
    if (event) {
      const uint32_t wait = uint32_t(std::max(0, REXCVAR_GET(world_event_wait_seconds))) * 1000;
      if (!intermission_changed) {
        world_intermission[0] = Load32(g + kIntermission);
        world_intermission[1] = Load32(g + kShortIntermission);
        intermission_changed = true;
      }
      if (Load32(g + kIntermission) != wait) {
        Store32(g + kIntermission, wait);
        Store32(g + kShortIntermission, wait);
        REXLOG_INFO("WORLD: event round (preset {}, track {}): {} s wait lobby", g[kPreset],
                    Load32(g + kTrack), wait / 1000);
      }
      const uint32_t launch = Load32(g + kLaunchTime);
      if (g[kHost] && launch > 1 && Load32(g + kState) == 4) {
        const uint32_t humans = Humans(ctx, base, game);
        if (humans >= g[kMaxPlayers]) {
          Store32(g + kLaunchTime, 1);
          REXLOG_INFO("WORLD: event grid full of humans ({}): starting now", humans);
        }
      }
    } else if (!event) {
      if (intermission_changed) {
        Store32(g + kIntermission, world_intermission[0]);
        Store32(g + kShortIntermission, world_intermission[1]);
        intermission_changed = false;
        REXLOG_INFO("WORLD: world round: {} ms intermission again", world_intermission[0]);
      }
      if (is_coop && g_saw_coop_event) {
        g_saw_coop_event = false;
        forza::coop_grant::OnLeftCoopWorld();
      }
    }
  }
  __imp__sub_8287F670(ctx, base);
}

extern "C" REX_FUNC(sub_82877470) {
  if (const uint32_t game = REXCVAR_GET(world_events) ? WorldPlaylistGame(base) : 0) {
    uint8_t* g = forza::GuestPtr(base, game);
    if (g[kPreset] != kPresetFreeRoam && g[kHost]) {
      const uint32_t humans = Humans(ctx, base, game);
      const int32_t knob = REXCVAR_GET(world_event_ai_grid);
      const uint32_t grid = knob > 0 ? uint32_t(knob) : g[kMaxPlayers] ? g[kMaxPlayers] : 8;
      const uint8_t level = CampaignGame(base) ? kAiMedium : AiDifficulty(humans, grid);
      g[kAiDifficulty] = level;
      if (level != last_difficulty) {
        static const char* const kNames[] = {"Easy", "Medium", "Hard"};
        REXLOG_INFO("WORLD: {} human(s) of {}: CPU drivers {}{}", humans, grid, kNames[level],
                    CampaignGame(base) ? " (campaign event)" : "");
        last_difficulty = level;
      }
    }
  }
  __imp__sub_82877470(ctx, base);
}

extern "C" REX_FUNC(sub_82568BD8) {
  const uint32_t driver = ctx.r3.u32;
  __imp__sub_82568BD8(ctx, base);
  if (CampaignGame(base)) SetCampaignSkill(base, driver);
}

extern "C" REX_FUNC(sub_82876378) {
  const uint32_t record = REXCVAR_GET(world_events) && WorldPlaylistGame(base)
                              ? StatusRecord(ctx, base, ctx.r4.u32)
                              : 0;
  if (record && forza::GuestPtr(base, record)[7] == 1) {
    REXLOG_INFO("WORLD: not kicking CPU driver {:08X} (status {})", ctx.r4.u32,
                forza::GuestPtr(base, record)[6]);
    return;
  }
  __imp__sub_82876378(ctx, base);
}

extern "C" REX_FUNC(sub_8286FC98) {
  static thread_local int depth = 0;
  if (depth > 0) {
    REXLOG_INFO("WORLD: removed from online game again (reason {}) while ending it: ignored",
                ctx.r4.u32);
    return;
  }
  const bool was_coop = forza::LiveMatchPlaylist() == 20;
  ++depth;
  __imp__sub_8286FC98(ctx, base);
  --depth;
  if (was_coop) forza::coop_grant::OnLeftCoopWorld();
}

extern "C" REX_FUNC(sub_82573660) {
  const uint32_t player = ctx.r4.u32, lr = uint32_t(ctx.lr);
  if (lr == fh1nx::Fh1GuestAddr(0x82633824u) && REXCVAR_GET(world_events) &&
      WorldPlaylistGame(base)) {
    const uint32_t record = StatusRecord(ctx, base, player);
    if (record && forza::GuestPtr(base, record)[7] == 1 &&
        !(CallVirtual(ctx, base, player, 0x9C) & 0xFF)) {
      REXLOG_INFO("WORLD: race unloads: CPU driver {:08X} is another console's, not removed here",
                  player);
      return;
    }
  }
  __imp__sub_82573660(ctx, base);
}

namespace forza {

void LiveWorldEvent(const uint8_t* p, size_t n) {
  if (!p) return;
  if (n >= 25 && p[0] == 2) {
    const uint32_t event = Load32(p + 1), track = Load32(p + 13), skill = Load32(p + 17),
                   temperament = Load32(p + 21);
    if (campaign_event.exchange(event) != event || campaign_skill.load() != skill) {
      REXLOG_INFO("FORZA_LIVE: campaign event {} on track {}: CPU drivers skill {} temperament {}",
                  event, track, skill, temperament);
    }
    campaign_track.store(track);
    campaign_temperament.store(temperament);
    campaign_skill.store(skill);
    return;
  }
  if (n < 5 || p[0] != 1) return;
  const uint32_t event = Load32(p + 1);
  if (requested_event.exchange(event) != event || Trace()) {
    REXLOG_INFO("FORZA_LIVE: server starts event {} in our world", event);
  }
  requested_at.store(NowMs());
}

}  // namespace forza
