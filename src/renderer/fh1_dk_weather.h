// FH1-nx: weather (fh1_weather): what the files that draw it share. fh1_dk_rain.cpp runs the pass and calls the others.
#pragma once

#include "fh1_dk_render.h"
#include "fh1_rain_core.h"

namespace fh1::nativo::clima {

// What every weather shader starts with: the constants (rain::Wet), the cover map and a hash.
inline constexpr const char* kCommon = R"(#version 460
layout(std140, binding = 0) uniform Rain {
  vec4 right, up, forward;
  vec4 low, box;
  vec4 offset[4];
  vec4 streak[4];
  vec4 colour, lamps, half_screen;
  vec4 ray_right, ray_up, world, cover, view;
  vec4 root;
  vec4 snow, wind, haze, bolt, flash;
  vec4 car[36];  // eight cars and the cabin
  uvec4 cells[144];
} u;
#define TIME u.ray_right.w
#define WET u.ray_up.w
#define DROPS u.world.w
#define FLAKES u.snow.x
#define WHITE u.snow.y
#define GALE u.snow.z
#define STORM u.snow.w

float Cell(ivec2 c) {
  if (any(lessThan(c, ivec2(0))) || any(greaterThan(c, ivec2(47)))) return 0.0;
  int i = c.y * 48 + c.x;
  return float((u.cells[i >> 4][(i >> 2) & 3] >> uint((i & 3) << 3)) & 255u) * (1.0 / 255.0);
}
// How much of a roof is over a place (x and z from the camera).
float Roof(vec2 p) {
  return u.cover.w == 0.0 ? 0.0 : Cell(ivec2(floor((p - u.cover.xy) * u.cover.z)));
}
float RoofSmooth(vec2 p) {
  if (u.cover.w == 0.0) return 0.0;
  vec2 g = (p - u.cover.xy) * u.cover.z - 0.5;
  ivec2 c = ivec2(floor(g));
  vec2 f = g - vec2(c);
  return mix(mix(Cell(c), Cell(c + ivec2(1, 0)), f.x), mix(Cell(c + ivec2(0, 1)), Cell(c + ivec2(1, 1)), f.x), f.y);
}
vec3 Hash(ivec3 v) {  // PCG 3D
  uvec3 h = uvec3(v) * 1664525u + 1013904223u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  h ^= h >> 16u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  return vec3(h >> 8u) * (1.0 / 16777216.0);
}
// The pixel shaders' own: a third of the instructions, good enough for small whole numbers.
vec3 Grain(vec2 c, float salt) {
  vec3 k = vec3(dot(c, vec2(127.1, 311.7)), dot(c, vec2(269.5, 183.3)), dot(c, vec2(419.2, 371.9))) + salt;
  return fract(sin(k) * 43758.547);
}
vec4 Clip(vec3 p) {
  float w = dot(u.forward.xyz, p);
  return vec4(dot(u.right.xyz, p), dot(u.up.xyz, p), w - u.forward.w, w);
}
vec2 Place(vec4 clip) { return vec2(0.5, 0.5) + vec2(0.5, -0.5) * clip.xy / clip.w; }  // on the picture, 0 to 1
// How much of a thing `metres` away is still seen through the scene's fog: what is drawn over the scene has to fade like it.
float Clear(float metres) { return exp2(-max(metres - u.haze.y, 0.0) * u.haze.x); }
#line 1
)";

}  // namespace fh1::nativo::clima
