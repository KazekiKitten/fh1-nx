// FH1-nx: host test for fh1_storm_core.h (tools/tests/run_storm_test.sh).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "fh1_storm_core.h"

namespace rain = fh1::rain;

static int g_fails = 0;

static void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    ++g_fails;
  }
}

static void TestBoltDistribution() {
  int in_front = 0, in_mid = 0, near = 0, far = 0;
  constexpr int kN = 4000;
  for (uint32_t i = 1; i <= kN; ++i) {
    const rain::Bolt b = rain::BoltOf(i);
    Check(b.distance >= 350.0f && b.distance <= 4000.0f, "bolt distance in [350, 4000]");
    Check(std::fabs(b.bearing) <= 3.15f, "bolt bearing in [-pi, pi]");
    if (std::fabs(b.bearing) <= 0.7501f) ++in_front;
    if (b.distance >= 800.0f && b.distance <= 2500.0f) ++in_mid;
    if (b.distance < 900.0f) ++near;
    if (b.distance > 2500.0f) ++far;
  }
  const float front_frac = float(in_front) / float(kN);
  const float mid_frac = float(in_mid) / float(kN);
  std::printf("BoltOf: in_front=%.1f%%, 800-2500m=%.1f%%, <900m=%d, >2500m=%d\n",
              front_frac * 100.0f, mid_frac * 100.0f, near, far);
  Check(front_frac > 0.70f && front_frac < 0.85f, "most bolts in front (~75%)");
  Check(mid_frac > 0.55f, "most bolts between 800 and 2500 m");
  Check(near > 100, "enough near bolts");
  Check(far > 100, "enough far bolts");

  // Deterministic hash.
  const rain::Bolt a = rain::BoltOf(42), b = rain::BoltOf(42);
  Check(a.distance == b.distance && a.bearing == b.bearing, "BoltOf deterministic");
}

static void TestFlashSafety(int fps) {
  const float dt = 1.0f / float(fps);
  rain::Storm s;
  std::vector<float> rises;
  float prev = 0.0f;
  bool rising = false;
  float peak_min = 2.0f, peak_max = -1.0f;
  float last_strike_t = -100.0f;
  uint32_t last_strike = 0;

  // Simulate 600 s of full storm.
  const int steps = int(600.0f * float(fps));
  for (int i = 0; i < steps; ++i) {
    const float t = float(i) * dt;
    s.Step(1.0f, dt);
    if (s.strike != last_strike) {
      if (last_strike > 0) {
        Check(t - last_strike_t >= 5.0f - dt, "minimum 5 s between strikes");
      }
      last_strike = s.strike;
      last_strike_t = t;
    }
    const float f = s.flash;
    Check(f >= 0.0f && f <= 1.0f, "flash in [0, 1]");
    if (f > prev + 1e-4f) {
      if (!rising) {
        rises.push_back(t);
        rising = true;
      }
    } else if (f < prev - 1e-4f) {
      rising = false;
    }
    if (f > 0.01f && f > peak_max) peak_max = f;
    if (s.strike > 0 && s.age < dt && f < peak_min) peak_min = f;
    prev = f;
  }

  // Sliding 1 s window: never more than 2 rises.
  int max_rises_1s = 0;
  for (size_t i = 0; i < rises.size(); ++i) {
    int count = 0;
    for (size_t j = i; j < rises.size() && rises[j] - rises[i] <= 1.0f; ++j) ++count;
    if (count > max_rises_1s) max_rises_1s = count;
  }
  const float avg_interval = last_strike > 0 ? 600.0f / float(last_strike) : 0.0f;
  std::printf("FPS %d: strikes=%u (avg %.2f s), rises=%zu, max_rises_1s=%d, peak_max=%.2f\n",
              fps, last_strike, avg_interval, rises.size(), max_rises_1s, peak_max);
  Check(max_rises_1s <= 2, "at most 2 rises in any 1 s window (WCAG 2.3.1)");
  Check(avg_interval >= 6.0f && avg_interval <= 22.0f, "full storm rate 6..22 s");
  Check(peak_max > 0.85f, "near strikes reach bright peak");
}

static void TestFlashPeakBounds() {
  for (uint32_t i = 1; i <= 500; ++i) {
    float peak = 0.0f;
    for (int f = 0; f < 120; ++f) {
      const float v = rain::FlashOf(i, float(f) / 60.0f);
      if (v > peak) peak = v;
    }
    Check(peak >= 0.40f && peak <= 1.0f, "flash peak roughly 0.45..1.0");
  }
}

static void TestStormZeroAndThresholds() {
  rain::Storm s;
  for (int i = 0; i < 60 * 60; ++i) {
    s.Step(0.0f, 1.0f / 60.0f);
    Check(s.strike == 0 && s.flash == 0.0f && s.thunder == 0.0f && s.near_ == 0.0f, "storm 0 gives nothing");
  }
  // Below threshold 0.3: still no strikes.
  for (int i = 0; i < 60 * 60; ++i) {
    s.Step(0.29f, 1.0f / 60.0f);
    Check(s.strike == 0 && s.flash == 0.0f && s.thunder == 0.0f, "storm <= 0.3 gives no strikes");
  }
}

static void TestThunderDelayOnceAndCooldown() {
  rain::Storm s;
  const float dt = 1.0f / 60.0f;
  // Trigger a strike by stepping at storm 1.0 until strike == 1.
  float t = 0.0f, t_strike = 0.0f;
  while (s.strike == 0 && t < 30.0f) {
    s.Step(1.0f, dt);
    t += dt;
  }
  Check(s.strike == 1, "first strike occurred");
  t_strike = t;
  const rain::Bolt b = rain::BoltOf(1);
  const float expected_delay = b.distance / 340.0f;

  // Fade storm immediately to 0: thunder from strike 1 must still arrive!
  int thunder_frames = 0;
  float thunder_t = -1.0f, thunder_vol = 0.0f;
  while (t - t_strike < 14.5f) {
    s.Step(0.0f, dt);
    t += dt;
    if (s.thunder > 0.0f) {
      ++thunder_frames;
      thunder_t = t;
      thunder_vol = s.thunder;
    }
  }
  std::printf("Thunder delay: actual=%.3f s, expected=%.3f s (dist=%.0f m), vol=%.2f, frames=%d\n",
              thunder_t - t_strike, expected_delay, b.distance, thunder_vol, thunder_frames);
  Check(thunder_frames == 1, "thunder fires on exactly one frame");
  Check(std::fabs((thunder_t - t_strike) - expected_delay) < 0.05f, "thunder delay matches distance/340");
  Check(thunder_vol >= 0.25f && thunder_vol <= 1.0f, "thunder volume in [0.25, 1.0]");

  // Nothing after storm is 0 for 15 s (even if a far thunder was still pending).
  rain::Storm s2;
  s2.ScheduleThunder(3900.0f);  // delay ~11.47 s
  s2.Step(0.0f, 15.0f);
  Check(s2.thunder == 0.0f, "no thunder after storm is 0 for 15 s");

  // Large dt: nothing skipped or doubled.
  rain::Storm s3;
  s3.ScheduleThunder(1700.0f);  // delay 5.0 s
  int fired = 0;
  for (int i = 0; i < 40; ++i) {
    s3.Step(0.5f, 0.25f);
    if (s3.thunder > 0.0f) ++fired;
  }
  Check(fired == 1, "large dt delivers thunder exactly once");

  // Minimum 5 s gap between consecutive thunders.
  rain::Storm s4;
  float last_th = -100.0f;
  int th_count = 0;
  for (int i = 0; i < 60 * 600; ++i) {
    const float now = float(i) * dt;
    s4.Step(1.0f, dt);
    if (s4.thunder > 0.0f) {
      if (th_count > 0) Check(now - last_th >= 5.0f - dt, "minimum 5 s between thunders");
      last_th = now;
      ++th_count;
    }
  }
  std::printf("Thunder count in 600 s: %d\n", th_count);
  Check(th_count > 20, "reasonable thunder count");
}

int main() {
  TestBoltDistribution();
  TestFlashSafety(20);
  TestFlashSafety(30);
  TestFlashSafety(60);
  TestFlashPeakBounds();
  TestStormZeroAndThresholds();
  TestThunderDelayOnceAndCooldown();
  if (g_fails) {
    std::fprintf(stderr, "FAILED: %d check(s)\n", g_fails);
    return 1;
  }
  std::printf("storm_test: OK\n");
  return 0;
}
