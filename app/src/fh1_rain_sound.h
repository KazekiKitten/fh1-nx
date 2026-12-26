// FH1-nx: the sound of rain, made here from noise and drops, so no recording ships. Ours (GPL-3.0-or-later).
//
// An 8 second loop of 48 kHz stereo: a hiss of far rain, a softer wash below it, thousands of small ticks on the road and a few
// round taps on the car. It is made a piece at a time over about 80 frames, during the first shower's fade-in.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fh1::rain {

class SoundLoop {
 public:
  static constexpr uint32_t kRate = 48000;
  static constexpr uint32_t kFrames = kRate * 8;
  static constexpr uint32_t kSeam = kRate / 4;   // the end fades into the start over this
  static constexpr uint32_t kStep = 4800;

  // Makes the next piece; true once the loop is whole.
  bool Step() {
    if (at_ >= kFrames + kSeam) return true;
    if (samples_.empty()) samples_.resize(size_t(kFrames) * 2);
    const uint32_t end = std::min(at_ + kStep, kFrames + kSeam);
    const uint32_t start = at_;
    for (; at_ < end; ++at_) Bed();
    if (start < kFrames) {
      for (uint32_t i = 0; i < kStep * kTicks / kRate; ++i) Tick(start);
      for (uint32_t i = 0; i < kStep * kTaps / kRate; ++i) Tap(start);
    }
    return at_ >= kFrames + kSeam;
  }
  const float* samples() const { return samples_.data(); }

 private:
  static constexpr uint32_t kTicks = 700, kTaps = 40;  // a second
  static constexpr float kPi = 3.14159265f;

  float Unit() {  // 0 to 1
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return float(seed_ >> 8) * (1.0f / 16777216.0f);
  }

  void Bed() {
    // Slow swells, whole turns in the loop so that they meet at its end.
    if (at_ % 64 == 0) {
      const float t = 2.0f * kPi * float(at_ % kFrames) / float(kFrames);
      swell_ = 1.0f + 0.10f * std::sin(t * 2.0f) + 0.07f * std::sin(t * 5.0f + 1.0f);
      seam_ = at_ < kSeam ? std::sin(0.5f * kPi * float(at_) / float(kSeam))
              : at_ >= kFrames ? std::cos(0.5f * kPi * float(at_ - kFrames) / float(kSeam)) : 1.0f;
    }
    const float middle = Unit() - 0.5f;
    float* out = &samples_[size_t(at_ % kFrames) * 2];
    for (int c = 0; c < 2; ++c) {
      Channel& f = channel_[c];
      const float noise = 0.45f * middle + 0.89f * (Unit() - 0.5f);
      f.top += 0.47f * (noise - f.top);     // hiss: 1 kHz to 5 kHz
      f.top2 += 0.47f * (f.top - f.top2);
      f.floor += 0.135f * (f.top2 - f.floor);
      f.wash += 0.075f * (noise - f.wash);  // wash: 250 Hz to 600 Hz
      f.wash_floor += 0.032f * (f.wash - f.wash_floor);
      out[c] += swell_ * seam_ * (0.20f * (f.top2 - f.floor) + 0.42f * (f.wash - f.wash_floor));
    }
  }

  // A tone that dies away, somewhere in this piece and somewhere between the ears. What runs past the end lands at the start.
  void Ring(uint32_t start, float hertz, float seconds, float level) {
    const uint32_t from = start + uint32_t(Unit() * float(kStep));
    const float pan = Unit() * 0.5f * kPi, left = level * std::cos(pan), right = level * std::sin(pan);
    const float w = 2.0f * kPi * hertz / float(kRate), decay = std::exp(-1.0f / (seconds * float(kRate)));
    const float a = 2.0f * decay * std::cos(w), b = decay * decay;
    float previous = 0.0f, now = std::sin(w) * decay;  // starts at zero: no click
    const uint32_t length = uint32_t(seconds * 6.0f * float(kRate));
    for (uint32_t i = 0; i < length; ++i) {
      float* out = &samples_[size_t((from + i) % kFrames) * 2];
      out[0] += left * previous;
      out[1] += right * previous;
      const float next = a * now - b * previous;
      previous = now;
      now = next;
    }
  }
  void Tick(uint32_t start) {
    const float size = Unit();  // many small ones, few large ones
    Ring(start, 2200.0f + 5200.0f * Unit(), 0.0006f + 0.0012f * Unit(), 0.012f + 0.060f * size * size * size * size);
  }
  void Tap(uint32_t start) {
    const float size = Unit();
    Ring(start, 480.0f + 900.0f * Unit(), 0.003f + 0.004f * Unit(), 0.006f + 0.028f * size * size * size);
  }

  struct Channel {
    float top = 0.0f, top2 = 0.0f, floor = 0.0f, wash = 0.0f, wash_floor = 0.0f;
  };
  std::vector<float> samples_;
  Channel channel_[2];
  uint32_t at_ = 0;
  uint32_t seed_ = 0x52A1F00Du;
  float swell_ = 1.0f, seam_ = 0.0f;
};

}  // namespace fh1::rain
