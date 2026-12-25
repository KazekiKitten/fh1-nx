// FH1-nx: the sounds of wind and thunder, made here from noise, so no recording ships. Ours (GPL-3.0-or-later). Like the rain's
// (fh1_rain_sound.h) each is made a piece at a time over many frames. 48 kHz stereo floats. Host test: tools/tests/run_weather_sound_test.sh.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fh1::rain {

namespace weather_sound_detail {

constexpr uint32_t kRate = 48000;
constexpr uint32_t kCtrlBlock = 64;
constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318531f;

struct Rng {
  uint32_t state;
  explicit Rng(uint32_t seed) : state(seed) {}
  float Unit() {  // [0, 1)
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return float(state >> 8) * (1.0f / 16777216.0f);
  }
  float Noise() { return Unit() * 2.0f - 1.0f; }  // [-1, 1)
};

// Direct Form I biquad band-pass with constant 0 dB peak gain, coefficients refreshed once per control block.
struct BandPass {
  float b0 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
  float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;

  void Set(float freq_hz, float q) {
    const float w0 = kTwoPi * freq_hz / float(kRate);
    const float alpha = std::sin(w0) / (2.0f * q);
    const float inv_a0 = 1.0f / (1.0f + alpha);
    b0 = alpha * inv_a0;
    b2 = -b0;
    a1 = -2.0f * std::cos(w0) * inv_a0;
    a2 = (1.0f - alpha) * inv_a0;
  }

  float Process(float x) {
    const float y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }
};

struct DcBlocker {
  float x1 = 0.0f, y1 = 0.0f;
  float Process(float x) {
    const float y = x - x1 + 0.995f * y1;
    x1 = x;
    y1 = y;
    return y;
  }
};

inline float SoftClip(float x) {
  return x / (1.0f + 0.5f * std::fabs(x));
}

inline float SmoothBump(float t, float start, float peak, float end) {
  if (t <= start || t >= end) return 0.0f;
  if (t < peak) {
    const float u = (t - start) / (peak - start);
    return u * u * (3.0f - 2.0f * u);
  }
  const float u = (end - t) / (end - peak);
  return u * u * (3.0f - 2.0f * u);
}

inline float OnePoleAlpha(float hz) {
  return 1.0f - std::exp(-kTwoPi * hz / float(kRate));
}

}  // namespace weather_sound_detail

// A 10 s seamless loop of wind: a blizzard's, and softly a thunderstorm's.
class WindLoop {
 public:
  static constexpr uint32_t kRate = weather_sound_detail::kRate;
  static constexpr uint32_t kFrames = kRate * 10;
  static constexpr uint32_t kSeam = kRate / 4;   // end fades into start over 0.25 s
  static constexpr uint32_t kStep = 1200;        // <= 2400 frames to keep each Step short on Cortex-A57

  // Makes the next piece; true once the loop is whole.
  bool Step() {
    if (at_ >= kFrames + kSeam) return true;
    if (samples_.empty()) samples_.resize(size_t(kFrames) * 2);
    const uint32_t end = std::min(at_ + kStep, kFrames + kSeam);
    uint32_t idx = at_ >= kFrames ? at_ - kFrames : at_;
    for (; at_ < end; ++at_) {
      if ((at_ & (weather_sound_detail::kCtrlBlock - 1)) == 0) UpdateControl();
      const float shared = rng_.Noise();
      float* out = &samples_[size_t(idx) * 2];
      if (++idx == kFrames) idx = 0;
      for (int c = 0; c < 2; ++c) {
        Channel& ch = channel_[c];
        const float n = 0.45f * shared + 0.89f * rng_.Noise();

        // Low body: ~80 to 300 Hz.
        ch.body_lp1 += kBodyLp * (n - ch.body_lp1);
        ch.body_lp2 += kBodyLp * (ch.body_lp1 - ch.body_lp2);
        ch.body_hp += kBodyHp * (ch.body_lp2 - ch.body_hp);
        const float body = ch.body_lp2 - ch.body_hp;

        // Moving howl: two broad band-pass filters wandering 300-900 Hz.
        const float howl1 = ch.howl1.Process(n);
        const float howl2 = ch.howl2.Process(n);

        // Thin airy hiss: ~1.2 to 4.2 kHz blowing snow texture.
        ch.hiss_lp1 += kHissLp * (n - ch.hiss_lp1);
        ch.hiss_lp2 += kHissLp * (ch.hiss_lp1 - ch.hiss_lp2);
        ch.hiss_hp += kHissHp * (ch.hiss_lp2 - ch.hiss_hp);
        const float hiss = ch.hiss_lp2 - ch.hiss_hp;

        const float raw = body_gain_[c] * body + howl1_gain_[c] * howl1 + howl2_gain_[c] * howl2 + hiss_gain_[c] * hiss;
        out[c] += seam_ * ch.dc.Process(raw);
      }
    }
    if (at_ >= kFrames + kSeam) {
      // Gentle 1 ms cosine taper on the outer edges so first and last samples sit near zero without clicking.
      constexpr uint32_t kEdge = 48;
      for (uint32_t i = 0; i < kEdge; ++i) {
        const float w = 0.5f - 0.5f * std::cos(weather_sound_detail::kPi * float(i) / float(kEdge));
        samples_[size_t(i) * 2] *= w;
        samples_[size_t(i) * 2 + 1] *= w;
        const uint32_t j = kFrames - 1 - i;
        samples_[size_t(j) * 2] *= w;
        samples_[size_t(j) * 2 + 1] *= w;
      }
      return true;
    }
    return false;
  }

  const float* samples() const { return samples_.data(); }

 private:
  static constexpr float kBodyLp = 0.036f;   // ~280 Hz
  static constexpr float kBodyHp = 0.010f;   // ~78 Hz
  static constexpr float kHissLp = 0.36f;    // ~3.4 kHz
  static constexpr float kHissHp = 0.145f;   // ~1.2 kHz

  void UpdateControl() {
    const float t = weather_sound_detail::kTwoPi * float(at_ % kFrames) / float(kFrames);
    seam_ = at_ < kSeam ? std::sin(0.5f * weather_sound_detail::kPi * float(at_) / float(kSeam))
            : at_ >= kFrames ? std::cos(0.5f * weather_sound_detail::kPi * float(at_ - kFrames) / float(kSeam))
                             : 1.0f;

    // Whole-turn gusts so the loop meets itself cleanly.
    const float g_l = 0.62f + 0.20f * std::sin(t * 1.0f + 0.4f) + 0.12f * std::sin(t * 2.0f + 1.9f) +
                      0.09f * std::sin(t * 3.0f + 4.1f) + 0.05f * std::sin(t * 5.0f + 0.8f);
    const float g_r = 0.62f + 0.20f * std::sin(t * 1.0f + 0.9f) + 0.12f * std::sin(t * 2.0f + 2.5f) +
                      0.09f * std::sin(t * 3.0f + 3.4f) + 0.05f * std::sin(t * 5.0f + 1.7f);
    const float gust[2] = {std::clamp(g_l, 0.30f, 1.0f), std::clamp(g_r, 0.30f, 1.0f)};

    for (int c = 0; c < 2; ++c) {
      const float ph = c == 0 ? 0.0f : 0.75f;
      // Keep Q moderate so the howl sounds like rushing air, never a pure tone.
      const float f1 = 350.0f + 190.0f * (0.5f + 0.5f * std::sin(t * 2.0f + ph + 0.3f)) +
                       95.0f * (0.5f + 0.5f * std::sin(t * 3.0f + ph + 2.1f));
      const float f2 = 540.0f + 230.0f * (0.5f + 0.5f * std::sin(t * 1.0f + ph + 1.8f)) +
                       110.0f * (0.5f + 0.5f * std::sin(t * 4.0f + ph + 0.6f));
      channel_[c].howl1.Set(f1, 3.0f);
      channel_[c].howl2.Set(f2, 3.4f);

      const float g = gust[c];
      body_gain_[c] = 0.72f * (0.55f + 0.60f * g);
      howl1_gain_[c] = 0.27f * (0.25f + 0.95f * g * g);
      howl2_gain_[c] = 0.21f * (0.20f + 1.00f * g * g);
      hiss_gain_[c] = 0.16f * (0.35f + 0.80f * g);
    }
  }

  struct Channel {
    float body_lp1 = 0.0f, body_lp2 = 0.0f, body_hp = 0.0f;
    float hiss_lp1 = 0.0f, hiss_lp2 = 0.0f, hiss_hp = 0.0f;
    weather_sound_detail::BandPass howl1, howl2;
    weather_sound_detail::DcBlocker dc;
  };

  std::vector<float> samples_;
  Channel channel_[2];
  weather_sound_detail::Rng rng_{0x57494E44u};
  uint32_t at_ = 0;
  float seam_ = 0.0f;
  float body_gain_[2] = {0.0f, 0.0f};
  float howl1_gain_[2] = {0.0f, 0.0f};
  float howl2_gain_[2] = {0.0f, 0.0f};
  float hiss_gain_[2] = {0.0f, 0.0f};
};

// One thunder, played once at a time. kNear: the crack of a close one, then its rumble; kFar: only the rumble, softer.
class Thunder {
 public:
  enum Kind { kNear, kFar };
  static constexpr uint32_t kRate = weather_sound_detail::kRate;
  static constexpr uint32_t kFrames = kRate * 7;
  static constexpr uint32_t kStep = 1200;

  explicit Thunder(Kind kind)
      : kind_(kind), rng_(kind == kNear ? 0x7448554Eu : 0x46415254u) {}

  bool Step() {
    if (at_ >= kFrames) return true;
    if (samples_.empty()) samples_.resize(size_t(kFrames) * 2);
    const uint32_t end = std::min(at_ + kStep, kFrames);
    for (; at_ < end; ++at_) {
      if ((at_ & (weather_sound_detail::kCtrlBlock - 1)) == 0) UpdateControl();

      // Advance irregular tear/snap spikes inside the first 0.25 s of kNear.
      float snap = 0.0f;
      if (crack_env_ > 0.0005f) {
        if (next_click_ == 0) {
          click_amp_ = 0.45f + 0.55f * rng_.Unit();
          next_click_ = 90 + uint32_t(rng_.Unit() * 480.0f);
        } else {
          --next_click_;
        }
        click_amp_ *= 0.962f;  // ~0.5 ms snap tail
        snap = click_amp_ * crack_env_;
      }

      const float shared = rng_.Noise();
      float* out = &samples_[size_t(at_) * 2];
      for (int c = 0; c < 2; ++c) {
        Channel& ch = channel_[c];
        const float n = (kind_ == kNear ? 0.50f : 0.60f) * shared + (kind_ == kNear ? 0.87f : 0.80f) * rng_.Noise();

        // Low heavy rumble: ~30 to 160 Hz.
        ch.rumble_lp1 += kRumbleLp * (n - ch.rumble_lp1);
        ch.rumble_lp2 += kRumbleLp * (ch.rumble_lp1 - ch.rumble_lp2);
        ch.rumble_hp += kRumbleHp * (ch.rumble_lp2 - ch.rumble_hp);
        const float rumble = ch.rumble_lp2 - ch.rumble_hp;

        // Mid grit (150-500 Hz) so the Switch's small speakers still carry the weight of the thunder.
        ch.grit_lp1 += kGritLp * (n - ch.grit_lp1);
        ch.grit_lp2 += kGritLp * (ch.grit_lp1 - ch.grit_lp2);
        ch.grit_hp += kGritHp * (ch.grit_lp2 - ch.grit_hp);
        const float grit = weather_sound_detail::SoftClip((ch.grit_lp2 - ch.grit_hp) * 1.9f);

        float sig = rumble_gain_[c] * rumble + grit_gain_[c] * grit;

        if (kind_ == kNear) {
          // Bright tearing crack: ~700 Hz to 5.5 kHz noise + short irregular snaps.
          ch.crack_lp += kCrackLp * (n - ch.crack_lp);
          ch.crack_hp += kCrackHp * (ch.crack_lp - ch.crack_hp);
          const float bright = ch.crack_lp - ch.crack_hp;
          const float tear = bright * (crack_env_ * 0.65f + snap * 1.35f);
          sig += crack_gain_[c] * tear;
        }

        out[c] = master_env_ * ch.dc.Process(sig);
      }
    }
    return at_ >= kFrames;
  }

  const float* samples() const { return samples_.data(); }

 private:
  static constexpr float kRumbleLp = 0.0205f;  // ~160 Hz
  static constexpr float kRumbleHp = 0.0040f;  // ~30 Hz
  static constexpr float kGritLp = 0.063f;     // ~500 Hz
  static constexpr float kGritHp = 0.0195f;    // ~150 Hz
  static constexpr float kCrackLp = 0.51f;     // ~5.5 kHz
  static constexpr float kCrackHp = 0.088f;    // ~700 Hz

  void UpdateControl() {
    using weather_sound_detail::SmoothBump;
    const float t = float(at_) / float(kRate);
    const float dur = float(kFrames) / float(kRate);

    // Smooth start and guaranteed silent tail.
    const float fade_in = kind_ == kNear ? std::min(1.0f, t / 0.0015f) : SmoothBump(t, 0.0f, 0.55f, dur * 2.0f);
    const float fade_out = t < dur - 0.6f ? 1.0f : std::max(0.0f, (dur - t) / 0.6f);
    master_env_ = fade_in * (fade_out * fade_out);
    if (at_ == 0) master_env_ = 0.0f;

    if (kind_ == kNear) {
      // Sharp crack in the first 0.25 s, starting within the first few ms and tailing smoothly.
      const float crack_attack = t < 0.003f ? (t / 0.003f) : 1.0f;
      const float crack_decay = t < 0.55f ? std::exp(-t * 14.0f) : 0.0f;
      crack_env_ = crack_attack * crack_decay;

      // 4 uneven rolling swells across the 7 s tail.
      const float s_l = 0.85f * SmoothBump(t, 0.02f, 0.26f, 1.35f) +
                        0.68f * SmoothBump(t, 1.05f, 1.75f, 2.85f) +
                        0.50f * SmoothBump(t, 2.45f, 3.25f, 4.55f) +
                        0.32f * SmoothBump(t, 4.10f, 4.85f, 6.70f);
      const float s_r = 0.80f * SmoothBump(t, 0.03f, 0.30f, 1.45f) +
                        0.72f * SmoothBump(t, 1.20f, 1.95f, 3.05f) +
                        0.46f * SmoothBump(t, 2.70f, 3.50f, 4.75f) +
                        0.30f * SmoothBump(t, 4.25f, 5.00f, 6.75f);
      const float swell[2] = {s_l, s_r};
      for (int c = 0; c < 2; ++c) {
        rumble_gain_[c] = 3.20f * swell[c];
        grit_gain_[c] = 0.62f * swell[c];
        crack_gain_[c] = (c == 0 ? 0.34f : 0.30f);
      }
    } else {
      crack_env_ = 0.0f;
      // Soft distant swells rising over 0.5 s and rolling away.
      const float s_l = 0.62f * SmoothBump(t, 0.00f, 0.75f, 2.35f) +
                        0.54f * SmoothBump(t, 1.70f, 2.55f, 4.15f) +
                        0.36f * SmoothBump(t, 3.50f, 4.35f, 6.70f);
      const float s_r = 0.58f * SmoothBump(t, 0.00f, 0.90f, 2.55f) +
                        0.52f * SmoothBump(t, 1.95f, 2.80f, 4.40f) +
                        0.34f * SmoothBump(t, 3.70f, 4.55f, 6.75f);
      const float swell[2] = {s_l, s_r};
      for (int c = 0; c < 2; ++c) {
        rumble_gain_[c] = 2.90f * swell[c];
        grit_gain_[c] = 0.36f * swell[c];
        crack_gain_[c] = 0.0f;
      }
    }
  }

  struct Channel {
    float rumble_lp1 = 0.0f, rumble_lp2 = 0.0f, rumble_hp = 0.0f;
    float grit_lp1 = 0.0f, grit_lp2 = 0.0f, grit_hp = 0.0f;
    float crack_lp = 0.0f, crack_hp = 0.0f;
    weather_sound_detail::DcBlocker dc;
  };

  Kind kind_;
  std::vector<float> samples_;
  Channel channel_[2];
  weather_sound_detail::Rng rng_;
  uint32_t at_ = 0;
  float master_env_ = 0.0f;
  float crack_env_ = 0.0f;
  uint32_t next_click_ = 40;
  float click_amp_ = 0.0f;
  float rumble_gain_[2] = {0.0f, 0.0f};
  float grit_gain_[2] = {0.0f, 0.0f};
  float crack_gain_[2] = {0.0f, 0.0f};
};

}  // namespace fh1::rain
