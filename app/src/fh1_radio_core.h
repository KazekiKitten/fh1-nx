// FH1-nx: pure decision helpers for fast radio station switching.
// Ported from ForzaHorizon1-ReImagined forza-recomp/src/hooks/radio_station.cpp (GPL-3.0-or-later).
#pragma once

#include <cstdint>
#include <string_view>

namespace fh1::radio {

enum class Mode : uint8_t {
  kGame = 0,
  kFast = 1,
  kInstant = 2,
};

// CRadioSystem fade state (+0x22C).
constexpr uint32_t kFadeIdle = 0;
constexpr uint32_t kFadeFadingOut = 1;
constexpr uint32_t kFadeHandoff = 2;  // new stream requested; waiting to enter fade-in
constexpr uint32_t kFadeFadingIn = 3;

constexpr float kFastCooldown = 0.15f;
constexpr float kInstantCooldown = 0.075f;
constexpr float kInstantFadeRate = 1.0f / 0.04f;  // 40 ms ramps, reciprocal seconds

constexpr Mode ParseMode(std::string_view value) {
  if (value == "instant") return Mode::kInstant;
  if (value == "fast") return Mode::kFast;
  return Mode::kGame;
}

struct AllowedDecision {
  bool allowed;
  bool write_cooldown;
  float cooldown;
};

constexpr AllowedDecision DecideAllowed(Mode mode, bool original_allowed, float cooldown_before) {
  if (mode == Mode::kGame) {
    return {original_allowed, false, 0.0f};
  }
  const bool hud_blocked = !original_allowed && cooldown_before <= 0.0f;
  if (!original_allowed && !hud_blocked) {
    return {false, false, 0.0f};
  }
  return {true, true, mode == Mode::kInstant ? kInstantCooldown : kFastCooldown};
}

// Retarget only during fade-out (1) or fade-in (3). Never disturb handoff (2), where the new stream
// start is already in flight.
constexpr bool ShouldRetarget(Mode mode, bool user, bool locked, uint32_t state) {
  return mode != Mode::kGame && user && !locked && (state == kFadeFadingOut || state == kFadeFadingIn);
}

// If a retargeted change found nothing new to load (same station or refused), the game left the
// state at idle; return to fade-in so the current station comes back instead of staying silent.
constexpr uint32_t PostChangeState(bool retargeted, uint32_t state_after) {
  return (retargeted && state_after == kFadeIdle) ? kFadeFadingIn : state_after;
}

struct FadeOverride {
  bool use_user_rate;
  bool override_rate;
  float rate;
};

constexpr FadeOverride DecideFadeOverride(Mode mode, bool is_user_change) {
  if (mode == Mode::kGame || !is_user_change) {
    return {false, false, 0.0f};
  }
  return {true, mode == Mode::kInstant, kInstantFadeRate};
}

}  // namespace fh1::radio
