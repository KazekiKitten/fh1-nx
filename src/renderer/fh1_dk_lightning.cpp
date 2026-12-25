// FH1-nx: weather (fh1_weather): a lightning bolt and the light it throws into the clouds.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

constexpr uint32_t kMainSegs = 84;
constexpr uint32_t kForks = 5;
constexpr uint32_t kForkSegs = 14;
constexpr uint32_t kBoltQuads = kMainSegs + kForks * kForkSegs;

// Main channel (84 quads) + 3 to 5 downward forks (14 quads each), built from gl_VertexID alone. Both quads at a joint use its same
// two corners, so the light neither doubles nor gaps there.
constexpr const char* kBoltVs = R"(
layout(location = 0) out vec2 uv;
layout(location = 1) out vec3 core_col;
layout(location = 2) out vec3 glow_col;
layout(location = 3) flat out float core_k;

float H01(float n, float seed) { return fract(sin(n * 127.1 + seed * 311.7) * 43758.5453); }
float H1(float n, float seed) { return H01(n, seed) * 2.0 - 1.0; }

float Octave(float t, float freq, float seed, float salt) {
  float x = t * freq;
  float i = floor(x);
  float f = x - i;
  return mix(H1(i + salt, seed), H1(i + 1.0 + salt, seed), f);
}

vec3 MainPoint(float t, float seed, vec2 perp, vec2 along_xz) {
  float env = 1.0 - t * 0.25;
  float lat = (Octave(t, 3.0, seed, 1.0) * 85.0 +
               Octave(t, 7.0, seed, 23.0) * 44.0 +
               Octave(t, 17.0, seed, 59.0) * 21.0 +
               Octave(t, 42.0, seed, 97.0) * 9.0 +
               Octave(t, 84.0, seed, 151.0) * 4.0) * env;
  float dep = (Octave(t, 3.0, seed, 131.0) * 32.0 +
               Octave(t, 9.0, seed, 173.0) * 16.0) * env;
  float y = mix(700.0, -150.0, t);
  return u.bolt.xyz + vec3(perp.x * lat + along_xz.x * dep, y, perp.y * lat + along_xz.y * dep);
}

vec3 ForkPoint(int f, float ft, float seed, vec2 perp, vec2 along_xz) {
  float fs = seed + float(f) * 37.3 + 11.7;
  float join_i = float(3 + int(H01(float(f) + 19.0, seed) * 13.0));
  float t0 = join_i * (1.0 / 28.0);
  vec3 root = MainPoint(t0, seed, perp, along_xz);
  float side = H1(float(f) + 41.0, seed) < 0.0 ? -1.0 : 1.0;
  float span_y = mix(220.0, 420.0, H01(float(f) + 53.0, seed));
  float drift = side * mix(75.0, 135.0, H01(float(f) + 67.0, seed)) * ft;
  float kink = (Octave(ft, 4.0, fs, 7.0) * 32.0 +
                Octave(ft, 9.0, fs, 29.0) * 18.0 +
                Octave(ft, 14.0, fs, 47.0) * 9.0) * smoothstep(0.0, 0.2, ft);
  float lat = drift + kink;
  float dep = Octave(ft, 4.0, fs, 61.0) * 20.0 * ft;
  return root + vec3(perp.x * lat + along_xz.x * dep, -span_y * ft, perp.y * lat + along_xz.y * dep);
}

void main() {
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  uv = vec2(0.0);
  core_col = vec3(0.0);
  glow_col = vec3(0.0);
  core_k = 1.0;

  float age = u.bolt.w;
  float flash = u.flash.x;
  if (age < 0.0 || age >= 1.0 || flash <= 0.002) return;

  int quad = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  float seed = u.flash.y;

  vec2 xz = u.bolt.xz;
  float dist = max(length(xz), 1.0);
  vec2 along_xz = xz / dist;
  vec2 perp = vec2(-along_xz.y, along_xz.x);

  // This corner's joint, and the ones before and after it for the way the bolt runs through it.
  bool fork = quad >= 84;
  int f = fork ? (quad - 84) / 14 : 0;
  if (f >= 3 && H1(float(f) + 77.0, seed) <= 0.0) return;
  float n = fork ? 14.0 : 84.0;
  float i = float(fork ? (quad - 84) - f * 14 : quad) + (corner >= 2 ? 1.0 : 0.0);
  float t = i / n, before = max(i - 1.0, 0.0) / n, after = min(i + 1.0, n) / n;
  vec4 at, ca, cb;
  float w_mul = 1.0;
  float b_mul = 1.0;
  if (fork) {
    at = Clip(ForkPoint(f, t, seed, perp, along_xz));
    ca = Clip(ForkPoint(f, before, seed, perp, along_xz));
    cb = Clip(ForkPoint(f, after, seed, perp, along_xz));
    w_mul = mix(0.6, 0.2, t);
    b_mul = 0.58 * (1.0 - t * t);
  } else {
    at = Clip(MainPoint(t, seed, perp, along_xz));
    ca = Clip(MainPoint(before, seed, perp, along_xz));
    cb = Clip(MainPoint(after, seed, perp, along_xz));
  }
  if (at.w < 1.0 || ca.w < 1.0 || cb.w < 1.0) return;

  // Brightest for 0.1 s, flickers once with the flash, fades and thins over 0.5 s.
  float alive = 1.0 - smoothstep(0.10, 0.65, age);
  float flicker = 0.55 + 0.45 * flash;
  float vis = max(Clear(dist), 0.35);
  float bright = alive * flicker * vis * b_mul;

  float dist_scale = clamp(1200.0 / dist, 0.65, 1.55);
  float px_scale = u.half_screen.y * (1.0 / 360.0);
  float core_half_px = (1.15 + 0.45 * alive) * dist_scale * px_scale * mix(0.45, 1.0, alive) * w_mul;
  float hw = max(core_half_px * 7.0, 2.5 * px_scale);

  vec2 sa = ca.xy / ca.w * u.half_screen.xy;
  vec2 sb = cb.xy / cb.w * u.half_screen.xy;
  vec2 dir = sb - sa;
  float len = max(length(dir), 0.001);
  dir /= len;
  vec2 nrm = vec2(-dir.y, dir.x);

  float side = (corner == 1 || corner == 2) ? 1.0 : -1.0;
  gl_Position = at;
  gl_Position.xy += nrm * (side * hw) / u.half_screen.xy * at.w;

  uv = vec2(side, 0.0);
  core_k = hw / max(core_half_px * 1.35, 0.5);
  // Target stores sqrt(light), so additive sums stay modest.
  core_col = vec3(0.95, 0.96, 1.0) * (bright * 0.95);
  glow_col = vec3(0.20, 0.30, 0.72) * (bright * 0.65);
}
)";

constexpr const char* kBoltFs = R"(#version 460
layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 core_col;
layout(location = 2) in vec3 glow_col;
layout(location = 3) flat in float core_k;
layout(location = 0) out vec4 colour;

void main() {
  float d = abs(uv.x);
  float c = max(1.0 - d * core_k, 0.0);
  float g = max(1.0 - d, 0.0);
  float g2 = g * g;
  colour = vec4(core_col * (c * c) + glow_col * (g2 * g), 1.0);
}
)";

// One soft cloud glow around the top of the bolt, wider than high (~920 x 460 m).
constexpr const char* kGlowVs = R"(
layout(location = 0) out vec2 uv;
layout(location = 1) flat out vec3 tint;
layout(location = 2) flat out vec2 lobe;

void main() {
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  uv = vec2(0.0);
  tint = vec3(0.0);
  lobe = vec2(0.0);

  float age = u.bolt.w;
  float flash = u.flash.x;
  if (age < 0.0 || age >= 1.0 || flash <= 0.002) return;

  float dist = max(length(u.bolt.xz), 1.0);
  float vis = max(Clear(dist), 0.35);

  float sx = (gl_VertexID == 1 || gl_VertexID == 2) ? 1.0 : -1.0;
  float sy = gl_VertexID >= 2 ? 1.0 : -1.0;

  // u.right and u.up are negated camera axes (see rain::MakeBlock).
  vec3 cam_right = -normalize(u.right.xyz);
  vec3 cam_up = -normalize(u.up.xyz);
  vec3 center = u.bolt.xyz + vec3(0.0, 660.0, 0.0);
  vec3 p = center + cam_right * (sx * 460.0) + cam_up * (sy * 230.0);
  vec4 c = Clip(p);
  if (c.w < 1.0) return;

  float seed = u.flash.y * 1.37;
  gl_Position = c;
  uv = vec2(sx, sy);
  tint = vec3(0.28, 0.36, 0.62) * (flash * vis);
  lobe = vec2(sin(seed) * 0.30, cos(seed * 1.7) * 0.22 - 0.15);
}
)";

constexpr const char* kGlowFs = R"(#version 460
layout(location = 0) in vec2 uv;
layout(location = 1) flat in vec3 tint;
layout(location = 2) flat in vec2 lobe;
layout(location = 0) out vec4 colour;

void main() {
  float fall = max(1.0 - dot(uv, uv), 0.0);
  vec2 d = uv - lobe;
  float p = max(1.0 - dot(d, d) * 2.5, 0.0);
  colour = vec4(tint * (fall * fall * 0.60 + p * p * 0.45), 1.0);
}
)";

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersRayo() {
  LluviaDk& l = lluvia_;
  const ParteClima partes[] = {
      {&l.vs_rayo, true, {kCommon, kBoltVs}},
      {&l.fs_rayo, false, {kBoltFs}},
      {&l.vs_resplandor, true, {kCommon, kGlowVs}},
      {&l.fs_resplandor, false, {kGlowFs}},
  };
  return CompilarClima(l.relampago, partes, "lightning");
}

void RenderDk::PintarRayo(const PaseClima& pase) {
  if (pase.aire.bolt_age < 0.0f || pase.aire.bolt_age >= 1.0f || pase.aire.flash <= 0.002f) {
    return;
  }
  const LluviaDk& l = lluvia_;
  pase.Pintar(l.vs_resplandor, l.fs_resplandor, 4, PaseClima::Z::kEscena, {}, PaseClima::Mezcla::kLuz);
  pase.Pintar(l.vs_rayo, l.fs_rayo, kBoltQuads * 4, PaseClima::Z::kEscena, {}, PaseClima::Mezcla::kLuz);
}

}  // namespace fh1::nativo
