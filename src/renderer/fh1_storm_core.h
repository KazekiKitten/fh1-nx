// FH1-nx: weather (fh1_weather): when a thunderstorm's lightning strikes, how bright it is and when its thunder is heard. No SDK,
// no deko3d. Host test: tools/tests/run_storm_test.sh.
//
// A lightning is one number (`strike`), and everything about it is a hash of that number, so the light (game thread), the bolt
// (renderer) and the thunder agree without sharing more than the number and its age.
#pragma once

#include "fh1_rain_core.h"

namespace fh1::rain {

inline float StormUnit(uint32_t h) { return float(h & 0xFFFFFFu) / float(0x1000000u); }

struct Bolt {
  float bearing = 0.0f;      // radians to the right of where the camera looks when it strikes
  float distance = 1000.0f;  // metres
};

inline Bolt BoltOf(uint32_t strike) {
  Bolt b;
  // Triangular average biased slightly near so most land in 800..2500 m while covering 350..4000 m.
  const float u1 = StormUnit(Hash(strike * 2654435761u + 17u));
  const float u2 = StormUnit(Hash(strike * 2246822519u + 91u));
  const float t = std::pow(0.5f * (u1 + u2), 1.3f);
  b.distance = 350.0f + 3650.0f * t;

  // Three in four strike in front of the camera so players see them; one in four anywhere around.
  const uint32_t pick = Hash(strike * 3266489917u + 37u);
  const float angle = StormUnit(Hash(strike * 668265263u + 131u)) * 2.0f - 1.0f;
  b.bearing = (pick & 3u) == 0u ? angle * 3.14159265f : angle * 0.75f;
  return b;
}

inline float FlashOf(uint32_t strike, float age) {
  if (strike == 0 || age < 0.0f || age >= 1.0f) return 0.0f;
  const Bolt bolt = BoltOf(strike);
  const float far_t = std::clamp((bolt.distance - 350.0f) / (4000.0f - 350.0f), 0.0f, 1.0f);
  const float peak = 1.0f - 0.55f * far_t;  // 1.0 near, 0.45 far

  const bool second = (Hash(strike * 1442695041u + 53u) & 1u) != 0u;
  constexpr float kRise = 0.025f;
  constexpr float kHold = 0.055f;
  const float tau1 = second ? 0.05f : 0.14f;
  float p = age < kRise ? 0.35f + 0.65f * (age / kRise)
            : age < kHold ? 1.0f
                          : std::exp(-(age - kHold) / tau1);

  if (second) {
    // At most one weaker second pulse, 0.12 to 0.30 s after the strike (WCAG 2.3.1: <= 2 rises per strike).
    const float delay = 0.12f + 0.18f * StormUnit(Hash(strike * 2246822519u + 73u));
    const float amp2 = 0.45f + 0.25f * StormUnit(Hash(strike * 3266489917u + 19u));
    if (age >= delay) {
      const float a2 = age - delay;
      const float p2 = amp2 * (a2 < 0.02f ? a2 / 0.02f : std::exp(-(a2 - 0.02f) / 0.14f));
      if (p2 > p) p = p2;
    }
  }
  const float tail = 1.0f - Smooth(0.8f, 1.0f, age);
  return std::clamp(p * tail * peak, 0.0f, 1.0f);
}

struct Storm {
  uint32_t strike = 0;  // the last lightning's number, 0: none yet
  float age = 1e9f;     // seconds since
  float flash = 0.0f;   // its light now, 0 to 1
  // Thunder to be heard now: on the one frame it starts, its volume, else 0. `near_` 0 to 1: a crack or a far rumble.
  float thunder = 0.0f, near_ = 0.0f;

  struct Pending {
    float delay = 0.0f;
    float volume = 0.0f;
    float near_ = 0.0f;
    bool active = false;
  };
  static constexpr int kMaxPending = 4;
  Pending pending_[kMaxPending]{};
  uint32_t rng_ = 0x51A7F00Du;
  float next_wait_ = -1.0f;
  float since_thunder_ = 1e9f;
  float dry_time_ = 0.0f;

  float NextUnit() {
    rng_ = Hash(rng_ + 0x9E3779B9u);
    return StormUnit(rng_);
  }

  float NextWait(float storm) {
    const float s = std::clamp((storm - 0.3f) / 0.7f, 0.0f, 1.0f);
    const float base = 6.0f + 16.0f * NextUnit();  // 6 to 22 s at full strength
    return std::max(5.0f, base * (2.0f - s));
  }

  void ScheduleThunder(float distance) {
    const float delay = distance / 340.0f;
    const float far_t = std::clamp((distance - 350.0f) / (4000.0f - 350.0f), 0.0f, 1.0f);
    const float volume = 1.0f - 0.75f * far_t;  // 1.0 near, 0.25 far
    const float near_val = 1.0f - Smooth(900.0f, 1800.0f, distance);

    // Drop the quieter if another thunder is already scheduled within 5 s.
    for (Pending& p : pending_) {
      if (p.active && std::fabs(p.delay - delay) < 5.0f) {
        if (volume > p.volume) {
          p = {delay, volume, near_val, true};
        }
        return;
      }
    }
    for (Pending& p : pending_) {
      if (!p.active) {
        p = {delay, volume, near_val, true};
        return;
      }
    }
  }

  // Once a frame on the game thread. storm: Look::storm.
  void Step(float storm, float dt) {
    dt = std::max(dt, 0.0f);
    thunder = 0.0f;
    near_ = 0.0f;

    if (storm <= 0.0f) {
      dry_time_ = std::min(dry_time_ + dt, 1e9f);
      if (dry_time_ >= 15.0f) {
        for (Pending& p : pending_) p = {};
        next_wait_ = -1.0f;
      }
    } else {
      dry_time_ = 0.0f;
    }

    age = std::min(age + dt, 1e9f);
    since_thunder_ = std::min(since_thunder_ + dt, 1e9f);

    if (storm > 0.3f) {
      if (next_wait_ < 0.0f) next_wait_ = NextWait(storm);
      next_wait_ -= dt;
      if (next_wait_ <= 0.0f && age >= 5.0f) {
        ++strike;
        age = 0.0f;
        const Bolt bolt = BoltOf(strike);
        ScheduleThunder(bolt.distance);
        next_wait_ = NextWait(storm);
      }
    }

    flash = FlashOf(strike, age);

    // Deliver at most one due thunder per frame; never within 5 s of the previous one.
    int best = -1;
    for (int i = 0; i < kMaxPending; ++i) {
      Pending& p = pending_[i];
      if (!p.active) continue;
      p.delay -= dt;
      if (p.delay <= 0.0f) {
        if (best < 0 || p.volume > pending_[best].volume) best = i;
      }
    }
    if (best >= 0) {
      for (int i = 0; i < kMaxPending; ++i) {
        Pending& p = pending_[i];
        if (!p.active || p.delay > 0.0f) continue;
        if (i == best && since_thunder_ >= 5.0f) {
          thunder = p.volume;
          near_ = p.near_;
          since_thunder_ = 0.0f;
        }
        p = {};
      }
    }
  }
};

}  // namespace fh1::rain
