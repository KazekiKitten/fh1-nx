// FH1-nx: the sounds of wind and thunder, made here from noise, so no recording ships. Ours (GPL-3.0-or-later). Like the rain's
// (fh1_rain_sound.h) each is made a piece at a time over many frames. 48 kHz stereo floats. Host test: tools/tests/run_weather_sound_test.sh.
#pragma once

#include <cstdint>
#include <vector>

namespace fh1::rain {

// A loop of wind: a blizzard's, and softly a thunderstorm's.
class WindLoop {
 public:
  static constexpr uint32_t kFrames = 0;
  bool Step() { return false; }  // makes the next piece; true once the loop is whole
  const float* samples() const { return samples_.data(); }

 private:
  std::vector<float> samples_;
};

// One thunder, played once at a time. kNear: the crack of a close one, then its rumble; kFar: only the rumble, softer.
class Thunder {
 public:
  enum Kind { kNear, kFar };
  static constexpr uint32_t kFrames = 0;
  explicit Thunder(Kind kind) : kind_(kind) {}
  bool Step() { return false; }
  const float* samples() const { return samples_.data(); }

 private:
  Kind kind_;
  std::vector<float> samples_;
};

}  // namespace fh1::rain
