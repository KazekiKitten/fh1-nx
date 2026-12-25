// FH1-nx: weather (fh1_weather): when a thunderstorm's lightning strikes, how bright it is and when its thunder is heard. No SDK,
// no deko3d. Host test: tools/tests/run_storm_test.sh.
//
// A lightning is one number (`strike`), and everything about it is a hash of that number, so the light (game thread), the bolt
// (renderer) and the thunder agree without sharing more than the number and its age.
#pragma once

#include "fh1_rain_core.h"

namespace fh1::rain {

struct Bolt {
  float bearing = 0.0f;    // radians to the right of where the camera looks when it strikes
  float distance = 1000.0f;  // metres
};
inline Bolt BoltOf(uint32_t strike) {
  (void)strike;
  return {};
}

struct Storm {
  uint32_t strike = 0;  // the last lightning's number, 0: none yet
  float age = 1e9f;     // seconds since
  float flash = 0.0f;   // its light now, 0 to 1
  // Thunder to be heard now: on the one frame it starts, its volume, else 0. `near_` 0 to 1: a crack or a far rumble.
  float thunder = 0.0f, near_ = 0.0f;

  // Once a frame on the game thread. storm: Look::storm.
  void Step(float storm, float dt) {
    (void)storm;
    (void)dt;
  }
};

}  // namespace fh1::rain
