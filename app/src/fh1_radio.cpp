// FH1-nx: faster radio station changes.
// Ported from ForzaHorizon1-ReImagined forza-recomp/src/hooks/radio_station.cpp (GPL-3.0-or-later).
// Works for both base retail disc (FH1_IS_TITLE_UPDATE_V4 == 0) and TU4 (FH1_IS_TITLE_UPDATE_V4 == 1).

#include "fh1_radio_core.h"
#include "fh1_tu4_addresses.h"
#include "live/guest_memory_nx.h"

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

#if FH1_IS_TITLE_UPDATE_V4
#define FH1_RADIO_ALLOWED sub_8260D7D0
#define FH1_IMP_RADIO_ALLOWED __imp__sub_8260D7D0
#define FH1_RADIO_CHANGE sub_82C99A98
#define FH1_IMP_RADIO_CHANGE __imp__sub_82C99A98
#define FH1_RADIO_FADE_UPDATE sub_82C99B98
#define FH1_IMP_RADIO_FADE_UPDATE __imp__sub_82C99B98
#else
#define FH1_RADIO_ALLOWED sub_82596958
#define FH1_IMP_RADIO_ALLOWED __imp__sub_82596958
#define FH1_RADIO_CHANGE sub_82BDA720
#define FH1_IMP_RADIO_CHANGE __imp__sub_82BDA720
#define FH1_RADIO_FADE_UPDATE sub_82BDA820
#define FH1_IMP_RADIO_FADE_UPDATE __imp__sub_82BDA820
#endif

REXCVAR_DEFINE_STRING(fh1_radio_switch, "game", "FH1",
                      "Radio station changes: game (default), fast (150 ms repeat guard, 250 ms ramps), "
                      "or instant (75 ms repeat guard, 40 ms ramps). Live");

extern "C" REX_FUNC(FH1_IMP_RADIO_ALLOWED);
extern "C" REX_FUNC(FH1_IMP_RADIO_CHANGE);
extern "C" REX_FUNC(FH1_IMP_RADIO_FADE_UPDATE);

namespace {

using fh1::radio::Mode;

// Player (argument to RadioChangeAllowed)
constexpr uint32_t kCooldown = 0xA4;       // float, seconds
// CRadioSystem
constexpr uint32_t kStationLock = 0x7C;    // uint32, nonzero rejects unforced changes
constexpr uint32_t kUserFadeFlag = 0x164;  // byte: fade at user rate (+0x224), else normal rate (+0x220)
constexpr uint32_t kChangeUser = 0x21C;    // byte: pending change was requested by the player
constexpr uint32_t kUserFadeRate = 0x224;  // float, reciprocal seconds
constexpr uint32_t kFadeState = 0x22C;     // uint32: 0 idle, 1 fade out, 2 handoff, 3 fade in

std::atomic<Mode> g_mode{Mode::kGame};
std::atomic<bool> g_ready{false};

Mode CurrentMode() {
  if (!g_ready.load(std::memory_order_acquire)) {
    static std::once_flag once;
    std::call_once(once, [] {
      rex::cvar::RegisterChangeCallback("fh1_radio_switch", [](std::string_view, std::string_view value) {
        g_mode.store(fh1::radio::ParseMode(value), std::memory_order_relaxed);
      });
      g_mode.store(fh1::radio::ParseMode(REXCVAR_GET(fh1_radio_switch)), std::memory_order_relaxed);
      g_ready.store(true, std::memory_order_release);
    });
  }
  return g_mode.load(std::memory_order_relaxed);
}

uint32_t LoadBe32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, forza::GuestPtr(base, address), 4);
  return __builtin_bswap32(v);
}

void StoreBe32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(forza::GuestPtr(base, address), &value, 4);
}

float LoadBeFloat(const uint8_t* base, uint32_t address) {
  const uint32_t v = LoadBe32(base, address);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void StoreBeFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t v;
  std::memcpy(&v, &value, 4);
  StoreBe32(base, address, v);
}

}  // namespace

// RadioChangeAllowed(player): bool in r3.
extern "C" REX_FUNC(FH1_RADIO_ALLOWED) {
  const Mode mode = CurrentMode();
  if (mode == Mode::kGame) {
    FH1_IMP_RADIO_ALLOWED(ctx, base);
    return;
  }
  const uint32_t player = ctx.r3.u32;
  const float cooldown = LoadBeFloat(base, player + kCooldown);
  FH1_IMP_RADIO_ALLOWED(ctx, base);
  const auto decision = fh1::radio::DecideAllowed(mode, (ctx.r3.u32 & 0xFF) != 0, cooldown);
  if (decision.write_cooldown) {
    StoreBeFloat(base, player + kCooldown, decision.cooldown);
    ctx.r3.u64 = 1;
  }
}

// ChangeStation(radio, name, user=r5, force=r6, unknown=r7): void.
extern "C" REX_FUNC(FH1_RADIO_CHANGE) {
  const Mode mode = CurrentMode();
  if (mode == Mode::kGame) {
    FH1_IMP_RADIO_CHANGE(ctx, base);
    return;
  }
  const uint32_t radio = ctx.r3.u32;
  const bool user = (ctx.r5.u32 & 0xFF) != 0;
  const bool locked = LoadBe32(base, radio + kStationLock) != 0 && (ctx.r6.u32 & 0xFF) == 0;
  const uint32_t state = LoadBe32(base, radio + kFadeState);
  const bool retarget = fh1::radio::ShouldRetarget(mode, user, locked, state);
  if (retarget) {
    StoreBe32(base, radio + kFadeState, fh1::radio::kFadeIdle);
  }
  FH1_IMP_RADIO_CHANGE(ctx, base);
  if (retarget) {
    const uint32_t now = LoadBe32(base, radio + kFadeState);
    const uint32_t next = fh1::radio::PostChangeState(true, now);
    if (next != now) {
      StoreBe32(base, radio + kFadeState, next);
    }
  }
}

// UpdateStationFade(radio, f1 = frame time): void.
extern "C" REX_FUNC(FH1_RADIO_FADE_UPDATE) {
  const Mode mode = CurrentMode();
  if (mode == Mode::kGame) {
    FH1_IMP_RADIO_FADE_UPDATE(ctx, base);
    return;
  }
  const uint32_t radio = ctx.r3.u32;
  const bool is_user_change = *forza::GuestPtr(base, radio + kChangeUser) != 0;
  const auto fade = fh1::radio::DecideFadeOverride(mode, is_user_change);
  if (!fade.use_user_rate) {
    FH1_IMP_RADIO_FADE_UPDATE(ctx, base);
    return;
  }
  uint8_t* user_rate = forza::GuestPtr(base, radio + kUserFadeFlag);
  const uint8_t saved_flag = *user_rate;
  uint32_t saved_rate = 0;
  *user_rate = 1;
  if (fade.override_rate) {
    saved_rate = LoadBe32(base, radio + kUserFadeRate);
    StoreBeFloat(base, radio + kUserFadeRate, fade.rate);
  }
  FH1_IMP_RADIO_FADE_UPDATE(ctx, base);
  // Restore using the snapshotted decision so a live mode change mid-call cannot skip restore.
  *user_rate = saved_flag;
  if (fade.override_rate) {
    StoreBe32(base, radio + kUserFadeRate, saved_rate);
  }
}
