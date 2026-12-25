// FH1-nx: host test for app/src/fh1_weather_sound.h.
// Run: tools/tests/run_weather_sound_test.sh
#include "fh1_weather_sound.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_fail = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_fail;
  }
}

struct Stats {
  float peak = 0.0f;
  float rms = 0.0f;
  float mean_l = 0.0f;
  float mean_r = 0.0f;
  float corr = 0.0f;
  bool finite = true;
};

Stats Analyze(const float* s, uint32_t frames) {
  Stats st;
  double sum_l = 0.0, sum_r = 0.0;
  double sq_l = 0.0, sq_r = 0.0, cross = 0.0;
  for (uint32_t i = 0; i < frames; ++i) {
    const float l = s[size_t(i) * 2];
    const float r = s[size_t(i) * 2 + 1];
    if (!std::isfinite(l) || !std::isfinite(r)) {
      st.finite = false;
      continue;
    }
    st.peak = std::max(st.peak, std::max(std::fabs(l), std::fabs(r)));
    sum_l += l;
    sum_r += r;
    sq_l += double(l) * double(l);
    sq_r += double(r) * double(r);
    cross += double(l) * double(r);
  }
  st.mean_l = float(sum_l / frames);
  st.mean_r = float(sum_r / frames);
  st.rms = float(std::sqrt((sq_l + sq_r) / (2.0 * frames)));
  const double denom = std::sqrt(sq_l * sq_r);
  st.corr = denom > 0.0 ? float(cross / denom) : 0.0f;
  return st;
}

float WindowRms(const float* s, uint32_t start, uint32_t count) {
  double sq = 0.0;
  for (uint32_t i = start; i < start + count; ++i) {
    const float l = s[size_t(i) * 2];
    const float r = s[size_t(i) * 2 + 1];
    sq += double(l) * double(l) + double(r) * double(r);
  }
  return float(std::sqrt(sq / (2.0 * count)));
}

float WindowPeak(const float* s, uint32_t start, uint32_t count) {
  float p = 0.0f;
  for (uint32_t i = start; i < start + count; ++i) {
    p = std::max(p, std::max(std::fabs(s[size_t(i) * 2]), std::fabs(s[size_t(i) * 2 + 1])));
  }
  return p;
}

// First-difference RMS approximates high-frequency energy ("brightness").
float WindowDiffRms(const float* s, uint32_t start, uint32_t count) {
  double sq = 0.0;
  uint32_t n = 0;
  for (uint32_t i = start + 1; i < start + count; ++i) {
    const float dl = s[size_t(i) * 2] - s[size_t(i - 1) * 2];
    const float dr = s[size_t(i) * 2 + 1] - s[size_t(i - 1) * 2 + 1];
    sq += double(dl) * double(dl) + double(dr) * double(dr);
    ++n;
  }
  return n ? float(std::sqrt(sq / (2.0 * n))) : 0.0f;
}

void WriteWav(const std::string& path, const float* samples, uint32_t frames, uint32_t rate) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) {
    std::printf("FAIL: could not open %s for writing\n", path.c_str());
    ++g_fail;
    return;
  }
  const uint16_t channels = 2;
  const uint16_t bits = 16;
  const uint32_t byte_rate = rate * channels * (bits / 8);
  const uint16_t block_align = channels * (bits / 8);
  const uint32_t data_bytes = frames * block_align;
  const uint32_t riff_size = 36 + data_bytes;

  auto w32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto w16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };

  std::fwrite("RIFF", 1, 4, f);
  w32(riff_size);
  std::fwrite("WAVEfmt ", 1, 8, f);
  w32(16);
  w16(1);  // PCM
  w16(channels);
  w32(rate);
  w32(byte_rate);
  w16(block_align);
  w16(bits);
  std::fwrite("data", 1, 4, f);
  w32(data_bytes);

  std::vector<int16_t> pcm(size_t(frames) * 2);
  for (size_t i = 0; i < pcm.size(); ++i) {
    const float v = std::clamp(samples[i], -1.0f, 1.0f);
    pcm[i] = int16_t(std::lrintf(v * 32767.0f));
  }
  std::fwrite(pcm.data(), 2, pcm.size(), f);
  std::fclose(f);
}

template <typename Gen>
int RunGenerator(const char* name, Gen& gen, double& avg_us, double& max_us) {
  std::vector<double> times;
  while (true) {
    const auto t0 = std::chrono::steady_clock::now();
    const bool done = gen.Step();
    const auto t1 = std::chrono::steady_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    times.push_back(us);
    if (done) break;
    if (times.size() > 5000) {
      std::printf("FAIL: %s exceeded 5000 steps\n", name);
      ++g_fail;
      break;
    }
  }
  const int steps = int(times.size());
  const double step0 = steps ? times[0] : 0.0;
  double steady_sum = 0.0;
  max_us = 0.0;
  std::vector<double> steady;
  for (int i = 1; i < steps; ++i) {
    steady.push_back(times[i]);
    steady_sum += times[i];
    max_us = std::max(max_us, times[i]);
  }
  avg_us = steady.empty() ? 0.0 : steady_sum / double(steady.size());
  std::sort(steady.begin(), steady.end());
  const double median_us = steady.empty() ? 0.0 : steady[steady.size() / 2];
  std::printf("%s: %d steps, step0 %.1f us (alloc), steady avg %.2f us/step, median %.2f us/step, max %.2f us/step\n",
              name, steps, step0, avg_us, median_us, max_us);
  return steps;
}

}  // namespace

int main(int argc, char** argv) {
  std::string wav_dir;
  if (argc >= 3 && std::strcmp(argv[1], "--write-wav") == 0) {
    wav_dir = argv[2];
  }

  using fh1::rain::Thunder;
  using fh1::rain::WindLoop;

  // --- WindLoop ---
  WindLoop wind;
  double wind_avg = 0.0, wind_max = 0.0;
  const int wind_steps = RunGenerator("WindLoop", wind, wind_avg, wind_max);
  Check(WindLoop::kFrames == 480000, "WindLoop::kFrames == 10 s @ 48 kHz");
  Check(WindLoop::kStep <= 2400, "WindLoop::kStep <= 2400");
  Check(wind_steps >= 200 && wind_steps <= 450, "WindLoop step count reasonable");

  const float* ws = wind.samples();
  const Stats wst = Analyze(ws, WindLoop::kFrames);
  std::printf("  WindLoop: peak=%.4f rms=%.4f dc=(%.5f, %.5f) corr=%.3f first=(%.5f, %.5f) last=(%.5f, %.5f)\n",
              wst.peak, wst.rms, wst.mean_l, wst.mean_r, wst.corr,
              ws[0], ws[1], ws[size_t(WindLoop::kFrames - 1) * 2], ws[size_t(WindLoop::kFrames - 1) * 2 + 1]);
  Check(wst.finite, "WindLoop finite");
  Check(wst.peak > 0.08f && wst.peak <= 0.30f, "WindLoop peak in (0.08, 0.30]");
  Check(wst.rms > 0.02f && wst.rms < 0.14f, "WindLoop RMS in (0.02, 0.14)");
  Check(std::fabs(wst.mean_l) < 0.002f && std::fabs(wst.mean_r) < 0.002f, "WindLoop DC small");
  Check(wst.corr > 0.05f && wst.corr < 0.90f, "WindLoop stereo related but distinct");

  // Seam check: continuity and level.
  const float seam_jump_l = std::fabs(ws[0] - ws[size_t(WindLoop::kFrames - 1) * 2]);
  const float seam_jump_r = std::fabs(ws[1] - ws[size_t(WindLoop::kFrames - 1) * 2 + 1]);
  const float seam_start_rms = WindowRms(ws, 0, WindLoop::kSeam);
  const float seam_end_rms = WindowRms(ws, WindLoop::kFrames - WindLoop::kSeam, WindLoop::kSeam);
  const float seam_mid_rms = WindowRms(ws, WindLoop::kFrames / 2, WindLoop::kSeam);
  std::printf("  WindLoop seam: jump=(%.5f, %.5f) rms_start=%.4f rms_end=%.4f rms_mid=%.4f\n",
              seam_jump_l, seam_jump_r, seam_start_rms, seam_end_rms, seam_mid_rms);
  // The end must run on into the start: no jump, and no dip in level either (a fade there would tick at every turn).
  const float usual_jump = WindowDiffRms(ws, WindLoop::kFrames - WindLoop::kSeam, WindLoop::kSeam);
  std::printf("  WindLoop usual step between samples: %.5f rms\n", usual_jump);
  Check(std::max(seam_jump_l, seam_jump_r) < 4.0f * usual_jump, "WindLoop seam continuous");
  const float edge_rms = std::max(WindowRms(ws, 0, 48), WindowRms(ws, WindLoop::kFrames - 48, 48));
  Check(edge_rms > 0.25f * wst.rms, "WindLoop seam has no dip");
  Check(seam_start_rms > 0.01f && seam_end_rms > 0.01f, "WindLoop seam not dead");

  // Repeated Step after end is harmless.
  const float saved_w0 = ws[1234], saved_w1 = ws[56789];
  Check(wind.Step() && wind.Step(), "WindLoop extra Step() returns true");
  Check(ws[1234] == saved_w0 && ws[56789] == saved_w1, "WindLoop extra Step() does not mutate buffer");

  // --- Thunder(kNear) ---
  Thunder near(Thunder::kNear);
  double near_avg = 0.0, near_max = 0.0;
  const int near_steps = RunGenerator("Thunder(kNear)", near, near_avg, near_max);
  Check(Thunder::kFrames == 336000, "Thunder::kFrames == 7 s @ 48 kHz");
  Check(Thunder::kStep <= 2400, "Thunder::kStep <= 2400");
  Check(near_steps >= 140 && near_steps <= 320, "Thunder(kNear) step count reasonable");

  const float* ns = near.samples();
  const Stats nst = Analyze(ns, Thunder::kFrames);
  const float near_10ms_peak = WindowPeak(ns, 0, 480);
  const float near_300ms_rms = WindowRms(ns, 0, 14400);
  const float near_300ms_diff = WindowDiffRms(ns, 0, 14400);
  const float near_end_rms = WindowRms(ns, Thunder::kFrames - 4800, 4800);
  std::printf("  Near: peak=%.4f rms=%.4f dc=(%.5f, %.5f) first=(%.5f, %.5f) last=(%.5f, %.5f)\n",
              nst.peak, nst.rms, nst.mean_l, nst.mean_r,
              ns[0], ns[1], ns[size_t(Thunder::kFrames - 1) * 2], ns[size_t(Thunder::kFrames - 1) * 2 + 1]);
  std::printf("  Near envelopes: 10ms_peak=%.4f 300ms_rms=%.4f 300ms_diff=%.4f end_rms=%.6f\n",
              near_10ms_peak, near_300ms_rms, near_300ms_diff, near_end_rms);
  Check(nst.finite, "Near finite");
  Check(nst.peak > 0.18f && nst.peak <= 0.45f, "Near peak in (0.18, 0.45]");
  Check(nst.rms > 0.02f && nst.rms < 0.15f, "Near RMS in (0.02, 0.15)");
  Check(std::fabs(nst.mean_l) < 0.002f && std::fabs(nst.mean_r) < 0.002f, "Near DC small");
  Check(std::fabs(ns[0]) < 0.005f && std::fabs(ns[1]) < 0.005f, "Near first sample near zero");
  Check(std::fabs(ns[size_t(Thunder::kFrames - 1) * 2]) < 0.005f &&
            std::fabs(ns[size_t(Thunder::kFrames - 1) * 2 + 1]) < 0.005f,
        "Near last sample near zero");
  Check(near_10ms_peak > 0.05f, "Near crack starts within 10 ms");
  Check(near_end_rms < 0.002f, "Near ends in silence");
  Check(near.Step() && near.Step(), "Near extra Step() returns true");

  // --- Thunder(kFar) ---
  Thunder far(Thunder::kFar);
  double far_avg = 0.0, far_max = 0.0;
  const int far_steps = RunGenerator("Thunder(kFar)", far, far_avg, far_max);
  Check(far_steps == near_steps, "Thunder(kFar) same step count as kNear");

  const float* fs = far.samples();
  const Stats fst = Analyze(fs, Thunder::kFrames);
  const float far_50ms_rms = WindowRms(fs, 0, 2400);
  const float far_rise_rms = WindowRms(fs, 24000, 24000);  // 0.5 s to 1.0 s
  const float far_300ms_rms = WindowRms(fs, 0, 14400);
  const float far_300ms_diff = WindowDiffRms(fs, 0, 14400);
  const float far_end_rms = WindowRms(fs, Thunder::kFrames - 4800, 4800);
  std::printf("  Far:  peak=%.4f rms=%.4f dc=(%.5f, %.5f) first=(%.5f, %.5f) last=(%.5f, %.5f)\n",
              fst.peak, fst.rms, fst.mean_l, fst.mean_r,
              fs[0], fs[1], fs[size_t(Thunder::kFrames - 1) * 2], fs[size_t(Thunder::kFrames - 1) * 2 + 1]);
  std::printf("  Far envelopes:  50ms_rms=%.5f rise_rms=%.4f 300ms_rms=%.4f 300ms_diff=%.4f end_rms=%.6f\n",
              far_50ms_rms, far_rise_rms, far_300ms_rms, far_300ms_diff, far_end_rms);
  Check(fst.finite, "Far finite");
  Check(fst.peak > 0.08f && fst.peak <= 0.45f, "Far peak in (0.08, 0.45]");
  Check(fst.peak < nst.peak, "Far softer than Near");
  Check(std::fabs(fst.mean_l) < 0.002f && std::fabs(fst.mean_r) < 0.002f, "Far DC small");
  Check(std::fabs(fs[0]) < 0.005f && std::fabs(fs[1]) < 0.005f, "Far first sample near zero");
  Check(std::fabs(fs[size_t(Thunder::kFrames - 1) * 2]) < 0.005f &&
            std::fabs(fs[size_t(Thunder::kFrames - 1) * 2 + 1]) < 0.005f,
        "Far last sample near zero");
  Check(far_50ms_rms * 3.0f < far_rise_rms, "Far rises softly over 0.5 s");
  Check(far_end_rms < 0.002f, "Far ends in silence");
  Check(far.Step() && far.Step(), "Far extra Step() returns true");

  // Brightness comparison in first 0.3 s.
  const float near_bright = near_300ms_diff / std::max(1e-6f, near_300ms_rms);
  const float far_bright = far_300ms_diff / std::max(1e-6f, far_300ms_rms);
  std::printf("  First 0.3s brightness (diff_rms/rms): near=%.3f far=%.3f\n", near_bright, far_bright);
  Check(near_bright > far_bright * 2.0f, "Near is brighter than Far in first 0.3 s");

  if (!wav_dir.empty()) {
    WriteWav(wav_dir + "/wind.wav", ws, WindLoop::kFrames, WindLoop::kRate);
    WriteWav(wav_dir + "/thunder_near.wav", ns, Thunder::kFrames, Thunder::kRate);
    WriteWav(wav_dir + "/thunder_far.wav", fs, Thunder::kFrames, Thunder::kRate);
    std::printf("Wrote WAV files to %s\n", wav_dir.c_str());
  }

  if (g_fail) {
    std::printf("FAILED: %d check(s)\n", g_fail);
    return 1;
  }
  std::printf("PASS: all checks passed\n");
  return 0;
}
