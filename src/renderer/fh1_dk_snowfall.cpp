// FH1-nx: weather (fh1_weather): the snowflakes in the air.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

constexpr const char* kFlakeVs = R"(
layout(location = 0) out vec2 across;
layout(location = 1) flat out vec4 tint;

void main() {
  int id = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  // PCG 3D hash for each flake's starting place in the box.
  uvec3 h = uvec3(id, id + 7919, id + 104729) * 1664525u + 1013904223u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  h ^= h >> 16u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  int speed = id & 3;
  vec3 seed = vec3(h >> 8u) * (1.0 / 16777216.0);
  vec3 head = mod(seed * u.box.xyz + u.offset[speed].xyz - u.low.xyz, u.box.xyz) + u.low.xyz;

  // Calm snow swings and tumbles; whole cycles in the 1024 s TIME wrap avoid jumps.
  float phase = TIME * (float(220 + (id & 127)) * (6.2831853 / 1024.0)) + seed.x * 6.2831853;
  float phase2 = TIME * (float(180 + ((id * 7) & 127)) * (6.2831853 / 1024.0)) + seed.y * 6.2831853;
  float amp = mix(0.05 + 0.07 * seed.z, 0.02, GALE);
  head.x += sin(phase) * amp;
  head.z += cos(phase2) * amp * 0.8;
  head.y += sin(phase * 2.0 + seed.z * 6.2831853) * amp * 0.15;

  vec3 tail = head - u.streak[speed].xyz;
  vec4 a = Clip(tail), b = Clip(head);

  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);  // clipped away
  across = vec2(0.0);
  tint = vec4(0.0);
  float near = min(a.w, b.w);
  float metres = b.w;
  // In a blizzard flakes travel in drifting gusts of higher and lower density.
  // Whole turns of the 64 m that `world` and `wind` wrap at.
  vec2 wp = (head.xz + u.world.xz - u.wind.zw) * (6.2831853 / 64.0);
  float gust = 0.45 + 0.55 * smoothstep(-0.25, 0.65, sin(wp.x * 2.0 + 1.1 * sin(wp.y * 2.0)) * cos(wp.y * 2.0 - wp.x));
  float opacity = mix(0.88, 0.78, GALE) * mix(1.0, gust, GALE) *
                  smoothstep(1.3, 2.2, near) * smoothstep(mix(24.0, 26.0, GALE), 11.0, metres);
  if (near < 1.3 || opacity < 0.004) return;
  opacity *= 1.0 - Roof(head.xz);
  if (opacity < 0.004) return;

  vec2 pa = a.xy / a.w * u.half_screen.xy, pb = b.xy / b.w * u.half_screen.xy;
  vec2 delta = pb - pa;
  float len = length(delta);
  vec2 along = len > 0.001 ? delta / len : vec2(0.0, 1.0);
  float radius = mix(0.004 + 0.005 * seed.z, 0.0036 + 0.0036 * seed.z, GALE);
  float real_r = radius * length(u.up.xyz) * u.half_screen.y / metres;
  float min_r = mix(1.15, 0.85, GALE) * (u.half_screen.y / 360.0);
  float r_px = min(max(real_r, min_r), 14.0);
  opacity *= min((real_r / r_px) * 1.4, 1.0);

  float side = (corner == 1 || corner == 2) ? 1.0 : -1.0;
  float end = corner >= 2 ? 1.0 : -1.0;
  float tumble = mix(0.75 + 0.35 * abs(cos(phase + seed.y * 6.2831853)), 1.0, GALE);
  vec4 at = end > 0.0 ? b : a;
  vec2 move = vec2(-along.y, along.x) * (side * r_px * tumble) + along * (end * r_px);
  gl_Position = at;
  gl_Position.xy += move / u.half_screen.xy * at.w;
  across = vec2(side, end);

  // Slightly brighter than the fog behind, with the same headlight term as rain at night.
  vec3 light = u.colour.rgb * 1.10;
  float sideways = abs(dot(u.right.xyz, head)) / length(u.right.xyz);
  light += u.lamps.rgb * (smoothstep(3.5, 7.0, metres) * smoothstep(22.0, 9.0, metres) *
                          smoothstep(1.0, 0.3, sideways / (1.5 + 0.35 * metres)) * smoothstep(2.2, 0.2, head.y));
  tint = vec4(sqrt(max(light, vec3(0.0))), opacity);
}
)";

constexpr const char* kFlakeFs = R"(#version 460
layout(location = 0) in vec2 across;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 colour;
void main() {
  float r2 = dot(across, across);
  if (r2 > 1.0) discard;
  float a = 1.0 - r2;
  colour = vec4(tint.rgb, tint.a * a * a);
}
)";

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersCopos() {
  LluviaDk& l = lluvia_;
  const ParteClima partes[] = {
      {&l.vs_copo, true, {kCommon, kFlakeVs}},
      {&l.fs_copo, false, {kFlakeFs}},
  };
  return CompilarClima(l.copos, partes, "flakes");
}

void RenderDk::PintarCopos(const PaseClima& pase) {
  const float s = std::clamp(pase.aire.snow, 0.0f, 1.0f);
  const uint32_t copos = uint32_t(4000.0f * s + 2500.0f * std::max(s - 0.45f, 0.0f) / 0.55f);
  if (copos) {
    pase.Pintar(lluvia_.vs_copo, lluvia_.fs_copo, copos * 4, PaseClima::Z::kEscena, {}, PaseClima::Mezcla::kAlfa);
  }
}

}  // namespace fh1::nativo
