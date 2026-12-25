// FH1-nx: what the rain draws (fh1_rain; the logic is in fh1_rain_core.h, the plan in docs/experimental.md): the wet road, the
// water on the cars, splashes, the wheels' spray, the falling streaks, and drops on the lens or, in the cockpit, on the
// windscreen. All of it at the end of the scene pass, before the game resolves it: the scene's own depth hides what is behind
// something, its stencil says what is road and what is a car, and the game's bloom, blur and grading treat it like the rest of
// the picture. The vertex shaders make everything from gl_VertexID, so there are no buffers to fill; the CPU only writes the
// uniform block. The scene's target holds the square root of the light (FH1's pixel shaders end in sqrt), so these write that.

#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>

#include <rex/graphics/registers.h>
#include <rex/logging.h>

#include "fh1_dk_render.h"
#include "fh1_rain_core.h"

namespace {

// What every shader below starts with: the constants (rain::Wet), the cover map and a hash.
constexpr const char* kCommon = R"(#version 460
layout(std140, binding = 0) uniform Rain {
  vec4 right, up, forward;
  vec4 low, box;
  vec4 offset[4];
  vec4 streak[4];
  vec4 colour, lamps, half_screen;
  vec4 ray_right, ray_up, world, cover, view;
  vec4 car[32];
  uvec4 cells[144];
} u;
#define TIME u.ray_right.w
#define WET u.ray_up.w
#define DROPS u.world.w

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
#line 1
)";

constexpr const char* kStreakVs = R"(
layout(location = 0) out vec2 across;
layout(location = 1) flat out vec4 tint;

void main() {
  int id = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  // Where the drop is in the box: a hash of its number (PCG 3D).
  uvec3 h = uvec3(id, id + 7919, id + 104729) * 1664525u + 1013904223u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  h ^= h >> 16u;
  h.x += h.y * h.z; h.y += h.z * h.x; h.z += h.x * h.y;
  int speed = id & 3;
  vec3 seed = vec3(h >> 8u) * (1.0 / 16777216.0);
  vec3 head = mod(seed * u.box.xyz + u.offset[speed].xyz - u.low.xyz, u.box.xyz) + u.low.xyz;
  vec3 tail = head - u.streak[speed].xyz;
  vec4 a = Clip(tail), b = Clip(head);

  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);  // clipped away
  across = vec2(0.0);
  tint = vec4(0.0);
  // Not on the lens, nor between the camera and the windscreen: the car has a roof.
  float near = min(a.w, b.w);
  float metres = b.w;
  float opacity = u.colour.w * smoothstep(1.3, 2.6, near) * smoothstep(25.0, 14.0, metres);
  if (near < 1.3 || opacity < 0.004) return;
  opacity *= 1.0 - Roof(head.xz);
  if (opacity < 0.004) return;

  vec2 pa = a.xy / a.w * u.half_screen.xy, pb = b.xy / b.w * u.half_screen.xy;
  vec2 along = pb - pa;
  float len = max(length(along), 0.001);
  along /= len;
  // Real drops are thinner than a pixel from a few metres on: those keep the least width and lose opacity instead.
  float real_width = u.low.w * (0.8 + 0.15 * float(speed)) * length(u.up.xyz) * u.half_screen.y / metres;
  float width = max(real_width, u.box.w);
  opacity *= min(real_width / width * 1.5, 1.0);
  float side = (corner == 1 || corner == 2) ? 1.0 : -1.0;
  float end = corner >= 2 ? 1.0 : -1.0;
  vec4 at = end > 0.0 ? b : a;
  vec2 move = vec2(-along.y, along.x) * side * width + along * end * width;
  gl_Position = at;
  gl_Position.xy += move / u.half_screen.xy * at.w;
  across = vec2(side, end);

  // At night the drops ahead of the car light up in its headlights.
  vec3 light = u.colour.rgb;
  float sideways = abs(dot(u.right.xyz, head)) / length(u.right.xyz);
  light += u.lamps.rgb * (smoothstep(3.5, 7.0, metres) * smoothstep(22.0, 9.0, metres) *
                          smoothstep(1.0, 0.3, sideways / (1.5 + 0.35 * metres)) * smoothstep(2.2, 0.2, head.y));
  tint = vec4(sqrt(max(light, vec3(0.0))), opacity);
}
)";

constexpr const char* kStreakFs = R"(#version 460
layout(location = 0) in vec2 across;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 colour;
void main() {
  colour = vec4(tint.rgb, tint.a * (1.0 - across.x * across.x) * smoothstep(1.0, 0.35, abs(across.y)));
}
)";


// One triangle over the whole picture, with each pixel's direction from the camera. Its depth is the windscreen's: what is
// nearer than that is the cabin.
constexpr const char* kFullVs = R"(
layout(location = 0) out vec3 ray;
void main() {
  vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
  gl_Position = vec4(p, u.forward.w / 1.3, 1.0);
  ray = u.forward.xyz + p.x * u.ray_right.xyz + p.y * u.ray_up.xyz;
}
)";

// The wet road, on the pixels the road's stencil marks: darker, and a mirror of last frame's picture where the ray over its own
// depth finds something, of the sky's light where it does not. Puddles stand in the hollows of a pattern fixed to the ground.
// It is most of the rain's cost, so it is made for one pixel in four into two images (what to add and whether it is road; how
// much to keep of what is there, times the same), and kWaterFs lays that on the road.
constexpr const char* kRoadFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 water;
layout(location = 1) out float kept;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 2) uniform usampler2D numbers;

// Two waves bent by two others. The frequencies are whole turns of the 64 m period.
float Hollows(vec2 p) {
  p *= 6.2831853 / 64.0;
  float a = sin(p.x * 5.0 + 2.1 * sin(p.y * 3.0 + 1.0)) * sin(p.y * 6.0 + 1.9 * sin(p.x * 4.0));
  float b = sin(p.x * 17.0 + p.y * 9.0 + a) * sin(p.y * 15.0 - p.x * 8.0 + 2.0 * a);
  return a * 0.62 + b * 0.38;
}

void main() {
  // The one of the four pixels that is road.
  ivec2 pixel = ivec2(gl_FragCoord.xy) * 2;
  uvec4 four = textureGather(numbers, vec2(pixel + 1) / vec2(textureSize(numbers, 0)));
  bvec4 road = equal(four & 127u, uvec4(64u));
  ivec2 which = road.w ? ivec2(0) : road.y ? ivec2(1) : road.z ? ivec2(1, 0) : ivec2(0, 1);
  float metres = u.forward.w / max(texelFetch(depths, pixel + which, 0).r, 1e-6);
  vec2 aside = vec2(which) * 0.5 - 0.25;
  vec3 p = (ray + dFdx(ray) * aside.x + dFdy(ray) * aside.y) * metres;
  vec3 dx = dFdx(p), dy = dFdy(p);
  water = vec4(0.0);
  kept = 0.0;
  if (!any(road)) return;
  float wet = WET * (1.0 - RoofSmooth(p.xz)) * smoothstep(320.0, 160.0, metres);
  water.a = kept = 1.0;
  if (wet < 0.02) return;
  vec3 n = normalize(cross(dx, dy));
  n = n.y < 0.0 ? -n : n;
  if (!(n.y > 0.85)) n = vec3(0.0, 1.0, 0.0);  // an edge

  vec2 at = p.xz + u.world.xz;
  float puddle = smoothstep(0.62 - 0.42 * wet, 0.95 - 0.42 * wet, Hollows(at)) * wet;
  float far = length(p);
  vec3 v = p / far;
  float facing = max(-dot(v, n), 0.0);
  float grazing = 1.0 - facing, twice = grazing * grazing;
  float mirror = 0.045 + 0.955 * twice * twice * grazing;
  // A film on asphalt mirrors less than a puddle and spreads it more.
  float strength = mirror * mix(0.42, 0.95, puddle) * wet;
  vec3 r = reflect(v, n);
  r.y = max(r.y, 0.01);

  vec3 sky = u.colour.rgb * mix(0.55, 0.75, clamp(r.y * 2.0, 0.0, 1.0));
  vec3 seen = sky;
  if (strength > 0.03) {
    // Steps that grow with the distance along the ray; what is far or not found is looked up in the ray's direction. The ray is
    // a line in clip space too: its start and its way, x, y and metres from the camera.
    vec3 from = vec3(dot(u.right.xyz, p), dot(u.up.xyz, p), metres);
    vec3 way = vec3(dot(u.right.xyz, r), dot(u.up.xyz, r), dot(u.forward.xyz, r));
    // Above the height of cars and barriers it ends: what is higher stands far enough back to be looked up.
    float step = 0.14 + 0.055 * metres, t = step, before = 0.0, last = 5.0 / r.y;
    vec2 found = vec2(-1.0);
    for (int i = 0; i < 7 && before < last; ++i) {
      vec3 q = from + way * t;
      vec2 c = q.xy / q.z;
      if (q.z < 0.3 || max(abs(c.x), abs(c.y)) > 1.0) break;
      float there = textureLod(depths, 0.5 + vec2(0.5, -0.5) * c, 0.0).r;
      if (q.z * there > u.forward.w && (q.z - 0.6 - (t - before) * 1.3) * there < u.forward.w) {
        float low = before, high = t;
        for (int k = 0; k < 3; ++k) {
          float middle = 0.5 * (low + high);
          vec3 m = from + way * middle;
          if (m.z * textureLod(depths, 0.5 + vec2(0.5, -0.5) * m.xy / m.z, 0.0).r > u.forward.w) high = middle; else low = middle;
        }
        q = from + way * high;
        found = 0.5 + vec2(0.5, -0.5) * q.xy / q.z;
        break;
      }
      before = t;
      t += step;
      step *= 2.0;
    }
    // Past the side of the picture it is read turned over: trees go on as trees. Behind the cabin's roof or a pillar: lower down.
    for (int i = 0; i < 2 && found.x < 0.0; ++i) {
      vec3 q = from + way * 400.0;
      vec2 uv = 0.5 + vec2(0.5, -0.5) * q.xy / q.z;
      uv.x = 1.0 - abs(1.0 - abs(uv.x));
      if (q.z < 1.0 || uv.x < 0.0 || uv.y < 0.0) break;
      if (u.forward.w > (metres + 12.0) * textureLod(depths, uv, 0.0).r) found = uv;
      way -= vec3(u.right.y, u.up.y, u.forward.y) * (r.y * 0.7);
    }
    if (found.x >= 0.0) {
      // Up and down the rough film smears lights into the long streaks of a wet night road.
      float smear = mix(0.014, 0.002, puddle) * smoothstep(1.0, 12.0, metres);
      vec3 a = textureLod(picture, found + vec2(0.0, smear), 0.0).rgb;
      vec3 b = textureLod(picture, found - vec2(0.0, smear), 0.0).rgb;
      seen = mix(sky, (a * a + b * b) * 0.5, smoothstep(0.0, 0.06, found.y) * smoothstep(0.03, 0.06, strength));
    }
  }
  // The target holds the square root of the light: what to add over a road of usual brightness for the light to add up.
  float dark = mix(0.74, 0.62, puddle);
  float keep = mix(1.0, dark, wet);
  vec3 dry = u.colour.rgb * 0.055;
  water.rgb = sqrt(dry * keep * keep + seen * strength) - sqrt(dry) * keep;
  kept = keep;
}
)";

// The wet road on the road: what is not road around a pixel has no say. The drops' rings bend it, at the scene's own size.
constexpr const char* kWaterFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 colour;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 3) uniform sampler2D water;
layout(binding = 4) uniform sampler2D kept;
// One ring a cell, at its own moment. The slope of the water.
vec2 Rings(vec2 p) {
  p *= 3.5;
  vec2 c = floor(p);
  float life = TIME * 1.6 + fract(c.x * 0.618 + c.y * 0.381);
  vec3 h = fract((c.xyx + floor(life) * 1.618) * vec3(0.1031, 0.1030, 0.0973));
  h += dot(h, h.yzx + 33.33);
  life = fract(life);
  vec2 d = p - c - 0.3 - 0.4 * fract((h.xx + h.yz) * h.zy);
  float l = length(d) + 1e-4;
  float x = (l - life * 0.42) * 26.0;
  if (abs(x) > 3.5 || l > 0.5) return vec2(0.0);
  return d / l * sin(x) * smoothstep(3.5, 0.0, abs(x)) * (1.0 - life) * smoothstep(0.5, 0.36, l);
}
void main() {
  vec2 at = min(gl_FragCoord.xy, u.half_screen.xy * 2.0 - 1.0) * 0.5 / vec2(textureSize(water, 0));
  vec4 w = textureLod(water, at, 0.0);
  if (w.a < 0.01) discard;
  float keep = textureLod(kept, at, 0.0).r / w.a;
  float metres = u.forward.w / max(texelFetch(depths, ivec2(gl_FragCoord.xy), 0).r, 1e-6);
  float close = smoothstep(20.0, 6.0, metres) * DROPS;
  if (close > 0.0) {
    vec3 p = ray * metres;
    vec2 ring = Rings(p.xz + u.world.xz) * close;
    if (ring != vec2(0.0)) {
      float along = dot(ring, normalize(p.xz));
      vec4 bent = textureLod(water, at + vec2(0.0, along * 0.05), 0.0);
      w = bent.a > 0.5 ? bent : w;
      w.rgb *= 1.0 + 1.9 * along;
    }
  }
  colour = vec4(w.rgb / w.a, keep);
}
)";

// Drops on a surface, in its own metres. Resting: one a cell, which grows, stays and dries. Running: one a column, which goes
// towards +y and leaves a trail of small ones. Both: the slope of the water in xy, how much of it covers the pixel in z.
constexpr const char* kDrops = R"(
vec3 Resting(vec2 p, float salt, float amount) {
  vec2 c = floor(p);
  vec3 h = Grain(c, salt);
  if (h.z > amount) return vec3(0.0);
  float life = TIME * (0.12 + 0.16 * h.y) + h.x * 9.0;
  vec3 k = Grain(c, salt + 1.0 + floor(life));
  life = fract(life);
  float r = (0.1 + 0.3 * k.z * k.z) * smoothstep(0.0, 0.04, life) * smoothstep(1.0, 0.55, life);
  if (r < 0.02) return vec3(0.0);
  vec2 d = (p - c - 0.5 - (k.xy - 0.5) * (1.0 - 2.0 * r)) / r;
  d.x += 0.18 * d.y * d.y * (k.x - 0.5);
  float l = dot(d, d);
  return vec3(d, smoothstep(1.0, 0.6, l));
}
vec3 Running(vec2 p, float salt, float amount, float travel) {
  float c = floor(p.x);
  vec3 h = Grain(vec2(c, 7.0), salt);
  // Drops stop and go.
  float t = travel * (0.5 + h.x) + h.y * 31.0;
  t += 0.35 * sin(t * 2.6 + h.z * 6.0);
  float y = p.y / 6.0 - t;
  float turn = floor(y);
  vec3 k = Grain(vec2(c, turn), salt);
  if (k.z > amount) return vec3(0.0);
  y = (fract(y) - 0.86) * 6.0;  // from the head, in columns: behind it is negative
  float way = (k.x - 0.5) * 0.5 + 0.10 * sin(p.y * 1.7 + k.y * 6.0);
  float x = p.x - c - 0.5 - way;
  float r = 0.13 + 0.1 * k.y;
  vec2 d = vec2(x, y < 0.0 ? y * 0.62 : y) / r;
  vec3 head = vec3(d, smoothstep(1.0, 0.6, dot(d, d)));
  // The trail: a thin film with beads left in it.
  float gone = clamp(-y / 4.6, 0.0, 1.0);
  float thin = r * 0.42 * (1.0 - gone);
  float cell = p.y * 2.4;
  vec2 b = vec2(x / 0.42, fract(cell) - 0.5) * (2.6 + 3.0 * gone);
  vec3 bead = vec3(b, smoothstep(1.0, 0.5, dot(b, b)) * step(y, -r));
  vec3 film = vec3(x / max(thin, 0.01), 0.0, 0.35 * smoothstep(1.0, 0.4, abs(x) / max(thin, 0.01)) * step(y, 0.0) * step(0.02, thin));
  vec3 best = film.z > bead.z ? film : bead;
  return head.z > best.z ? head : best;
}
)";

// Water on the cars' bodies, in each car's own space so that it goes with it: the stencil says which car a pixel is.
constexpr const char* kCarFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 colour;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 2) uniform usampler2D numbers;
void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  float metres = u.forward.w / max(texelFetch(depths, pixel, 0).r, 1e-6);
  vec3 p = ray * metres;
  vec3 dx = dFdx(p), dy = dFdy(p);
  float near = smoothstep(17.0, 6.0, metres);
  if (near <= 0.0) discard;
  float number = float(texelFetch(numbers, pixel, 0).r & 63u);
  int car = -1;
  for (int i = 0; i < 32; i += 4) {
    if (u.car[i].w == number) { car = i; break; }
  }
  if (car < 0) discard;
  if (u.view.w != 0.0 && metres < 1.3) discard;  // the cabin around the camera
  mat3 axes = mat3(u.car[car].xyz, u.car[car + 1].xyz, u.car[car + 2].xyz);
  vec3 q = (p - u.car[car + 3].xyz) * axes;
  vec3 n = normalize(cross(dx, dy));
  n = (dot(n, ray) > 0.0 ? -n : n) * axes;
  float wet = WET * (1.0 - Roof(p.xz)) * near;
  // Beads rest on what faces up, and water runs down the rest. At speed the wind takes it to the back.
  float speed = u.car[car + 1].w;
  float flat_ = smoothstep(0.55, 0.85, n.y);
  float side = abs(n.x) > abs(n.z) ? q.z : q.x;
  vec3 drop;
  if (flat_ > 0.5) {
    drop = Resting(q.xz * 26.0 + 400.0, 3.0, 0.85 * wet);
    if (drop.z < 0.05) drop = Resting(q.xz * 41.0 + 417.0, 9.0, 0.7 * wet);
  } else if (n.y > -0.2) {
    float slant = abs(n.x) > abs(n.z) ? clamp(abs(speed) * 0.02, 0.0, 0.9) : 0.0;
    drop = Running(vec2(side + q.y * slant, -q.y) * vec2(19.0, 19.0) + 300.0, 5.0, 0.75 * wet, TIME * 0.22);
    if (drop.z < 0.05) drop = Resting(vec2(side, q.y) * 38.0 + 433.0, 13.0, 0.75 * wet);
  } else {
    discard;
  }
  if (drop.z < 0.04) discard;
  // Water on paint: the sky in its upper rim, the ground in the lower one, a small light at the top.
  vec2 s = drop.xy;
  float upper = clamp(0.5 - 0.5 * s.y, 0.0, 1.0);
  float glint = smoothstep(0.45, 0.0, length(s - vec2(-0.3, -0.42)));
  float rim = smoothstep(0.35, 1.0, dot(s, s));
  vec3 light = u.colour.rgb * (0.10 + 0.55 * rim * upper + 1.1 * glint);
  colour = vec4(sqrt(light), drop.z * near * (0.22 + 0.5 * rim + 0.5 * glint));
}
)";

// A drop that hits the ground, or a car: a small crown for a moment, where the scene's depth says the ground is.
constexpr const char* kSplashVs = R"(
layout(location = 0) out vec4 across;
layout(location = 1) flat out vec4 tint;
layout(binding = 0) uniform sampler2D depths_vs;
float Metres(vec2 at) { return u.forward.w / max(textureLod(depths_vs, at, 0.0).r, 1e-6); }
vec3 Point(vec2 at, float metres) {
  vec2 c = vec2(2.0, -2.0) * (at - 0.5);
  return (u.forward.xyz + c.x * u.ray_right.xyz + c.y * u.ray_up.xyz) * metres;
}
void main() {
  int id = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  across = vec4(0.0);
  tint = vec4(0.0);
  vec3 h = Hash(ivec3(id, 11, 5));
  float life = TIME * 3.2 + h.x;
  vec3 k = Hash(ivec3(id, int(life), 17));
  life = fract(life) * 1.6;
  if (life > 1.0) return;
  vec2 low = u.forward.xz * 9.0 - 10.0;
  vec3 p = vec3(mod(k.x * 64.0 - u.world.x - low.x, 20.0) + low.x, u.view.x, mod(k.y * 64.0 - u.world.z - low.y, 20.0) + low.y);
  vec4 c = Clip(p);
  if (c.w < 1.8) return;
  vec2 at = Place(c);
  if (at.x < 0.0 || at.x > 1.0 || at.y < 0.0 || at.y > 1.0) return;
  float metres = Metres(at);
  if (metres < 1.8 || metres > 22.0) return;
  vec2 pixel = 0.5 / u.half_screen.xy;
  p = Point(at, metres);
  vec2 ax = at + vec2(3.0 * pixel.x, 0.0), ay = at + vec2(0.0, 3.0 * pixel.y);
  vec3 n = normalize(cross(Point(ax, Metres(ax)) - p, Point(ay, Metres(ay)) - p));
  if (!(abs(n.y) > 0.75) || Roof(p.xz) > 0.5) return;
  float size = mix(0.045, 0.085, k.z);
  float side = (corner == 1 || corner == 2) ? 1.0 : -1.0;
  float top = corner >= 2 ? 1.0 : 0.0;
  c = Clip(p);
  c.x += side * size * length(u.right.xyz);
  c.y -= (top * 1.5 - 0.25) * size * length(u.up.xyz);  // upside down
  c.z = c.w - u.forward.w * c.w / (c.w - 0.08);  // a hand nearer than the ground it stands on
  gl_Position = c;
  across = vec4(side, top, life, k.x * 40.0);
  tint = vec4(sqrt(u.colour.rgb * 0.9), 0.62 * (1.0 - life) * smoothstep(22.0, 12.0, metres));
}
)";

constexpr const char* kSplashFs = R"(#version 460
layout(location = 0) in vec4 across;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 colour;
void main() {
  float t = across.z, x = across.x, y = across.y * 1.25 - 0.21;
  // A flat burst on the ground and what it throws up: no two alike.
  float a = smoothstep(1.0, 0.2, length(vec2(x / (0.3 + 0.6 * t), y * 5.0))) * 0.55 * (1.0 - t);
  float height = 3.4 * t * (1.0 - t);
  for (int i = 0; i < 4; ++i) {
    float f = float(i), r = fract(sin(f * 12.9898 + across.w) * 43758.5453);
    vec2 d = vec2(x - (f - 1.5) * (0.12 + 0.42 * t) - (r - 0.5) * 0.25, y - height * (0.35 + 0.75 * r));
    a = max(a, smoothstep(0.13, 0.02, length(d * vec2(1.0, 0.45))) * (0.55 + 0.45 * r));
  }
  colour = vec4(tint.rgb, tint.a * a);
}
)";

// What the wheels throw up: soft puffs behind each car that moves, which stay in the air as it drives on.
constexpr const char* kSprayVs = R"(
layout(location = 0) out vec4 across;
layout(location = 1) flat out vec4 tint;
void main() {
  int id = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  across = vec4(0.0);
  tint = vec4(0.0);
  int car = (id >> 5) << 2, puff = id & 31;
  float speed = u.car[car + 1].w;
  vec3 place = u.car[car + 3].xyz;
  if (u.car[car].w == 0.0 || abs(speed) < 5.0) return;
  float opacity = 0.42 * WET * smoothstep(5.0, 32.0, abs(speed)) * smoothstep(45.0, 28.0, length(place)) * (1.0 - Roof(place.xz));
  vec3 h = Hash(ivec3(puff, car, 3));
  float age = TIME * 1.7 + h.x;
  vec3 k = Hash(ivec3(puff, car + 1, int(age)));
  age = fract(age);
  float side = (puff & 1) == 0 ? -1.0 : 1.0;
  float back = 1.3 + min(abs(speed), 45.0) * 0.12 * age * (0.6 + 0.8 * k.x);
  vec3 p = place + u.car[car].xyz * (side * 0.72 + (k.y - 0.5) * (0.3 + 0.9 * age)) - u.car[car + 2].xyz * (back * sign(speed)) +
           u.car[car + 1].xyz * (-0.12 + age * (0.35 + 0.75 * k.z));
  float size = 0.22 + (0.5 + 0.35 * k.z) * age;
  vec4 c = Clip(p);
  opacity *= (1.0 - age) * smoothstep(0.0, 0.1, age) * smoothstep(0.9, 2.6, c.w);
  if (c.w < 0.9 || opacity < 0.004) return;
  float x = (corner == 1 || corner == 2) ? 1.0 : -1.0;
  float y = corner >= 2 ? 1.0 : -1.0;
  c.xy += vec2(x * length(u.right.xyz), y * length(u.up.xyz)) * size;
  gl_Position = c;
  across = vec4(x, y, c.w, k.x * 17.0);
  tint = vec4(sqrt(u.colour.rgb * 0.7), opacity);
}
)";

constexpr const char* kSprayFs = R"(
layout(location = 0) in vec4 across;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 colour;
layout(binding = 1) uniform sampler2D depths;
void main() {
  float r = dot(across.xy, across.xy);
  if (r > 1.0) discard;
  float behind = u.forward.w / max(texelFetch(depths, ivec2(gl_FragCoord.xy), 0).r, 1e-6) - across.z;
  float grain = 0.75 + 0.25 * sin(across.x * 7.0 + across.w) * sin(across.y * 6.0 - across.w * 1.3);
  colour = vec4(tint.rgb, tint.a * (1.0 - r) * (1.0 - r) * grain * clamp(behind * 2.5, 0.0, 1.0));
}
)";

// Drops on the lens of the outside cameras: each shows the picture behind it upside down, as a drop does.
constexpr const char* kLensVs = R"(
layout(location = 0) out vec2 across;
layout(location = 1) flat out vec4 middle;
void main() {
  int id = gl_VertexID >> 2;
  int corner = gl_VertexID & 3;
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  across = vec2(0.0);
  middle = vec4(0.0);
  vec3 h = Hash(ivec3(id, 23, 9));
  float life = TIME * (0.16 + 0.22 * h.y) + h.x * 13.0;
  vec3 k = Hash(ivec3(id, 29, int(life)));
  life = fract(life);
  float opacity = smoothstep(0.0, 0.03, life) * smoothstep(1.0, 0.6, life) * (1.0 - u.view.y);
  if (h.z > DROPS + 0.1 || opacity < 0.01) return;
  float big = k.z * k.z;
  big *= big;
  float size = (0.005 + 0.019 * big) * smoothstep(1.3, 0.7, life);
  vec2 at = k.xy;
  at.y += 0.16 * big * life * life;  // the big ones slide
  vec2 d = vec2((corner == 1 || corner == 2) ? 1.0 : -1.0, corner >= 2 ? 1.0 : -1.0);
  vec2 c = vec2(1.0 - 2.0 * at.x, 2.0 * at.y - 1.0);  // the scene's target is turned half a turn
  gl_Position = vec4(c + d * size * vec2(2.0 * u.half_screen.y / u.half_screen.x, 2.0 + 0.9 * k.x), 0.0, 1.0);
  across = d;
  middle = vec4(c, size, opacity);
}
)";

constexpr const char* kLensFs = R"(
layout(location = 0) in vec2 across;
layout(location = 1) flat in vec4 middle;
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D picture;
void main() {
  // Not round: each its own shape.
  vec2 d = across * (1.12 + 0.13 * sin(across.yx * vec2(3.1, 2.3) + middle.xy * 57.0));
  float r = dot(d, d);
  if (r > 1.0) discard;
  vec2 at = vec2(0.5) + vec2(0.5, -0.5) * middle.xy;
  vec2 bend = d * (0.4 + 0.6 * r) * vec2(0.05, -0.085);
  vec3 seen = textureLod(picture, clamp(at - bend, 0.0, 1.0), 0.0).rgb;
  // Out of focus: soft edges, a little light from the sky in the lower part, where the picture in it is turned over.
  seen = seen * (1.0 - 0.22 * smoothstep(0.4, 1.0, r)) + sqrt(u.colour.rgb) * (0.03 + 0.10 * smoothstep(0.0, 0.9, d.y));
  colour = vec4(seen, middle.w * smoothstep(1.0, 0.35, r) * 0.85);
}
)";

// The windscreen in the cockpit: the glass is a plane in the car's space in front of the driver's eyes, and everything nearer
// than it (the cabin) hides it. The drops go down it when slow and up it with the wind (rain::Glass).
constexpr const char* kGlassFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D picture;
void main() {
  int car = 0;
  for (int i = 0; i < 32; i += 4) {
    if (u.car[i + 3].w > 0.0) { car = i; break; }
  }
  vec3 v = ray * mat3(u.car[car].xyz, u.car[car + 1].xyz, u.car[car + 2].xyz);
  if (dot(u.forward.xyz, u.car[car + 2].xyz) < 0.0) v.xz = -v.xz;  // traffic and the player's cars face opposite ways
  // The plane leans back 58 degrees and is 0.75 m in front of the eyes.
  float facing = v.z * 0.53 + v.y * 0.848;
  vec2 at;
  if (v.z > 0.15 && facing > 0.05) {
    vec3 q = v * (0.40 / facing);
    at = vec2(q.x, q.y * 0.53 - q.z * 0.848);
  } else {  // the side windows
    vec3 q = v * (0.7 / max(abs(v.x), 0.05));
    at = vec2(q.z, q.y);
  }
  float amount = DROPS * (1.0 - u.view.y);
  vec3 drop = Running(vec2(at.x, at.y * -u.view.w) * 24.0 + 200.0, 31.0, 0.55 * amount, u.view.z);
  if (drop.z < 0.05) drop = Resting(at * 46.0 + 300.0, 37.0, 0.62 * amount);
  if (drop.z < 0.05) drop = Resting(at * 80.0 + 350.0, 43.0, 0.38 * amount);
  if (drop.z < 0.03) discard;
  vec2 s = vec2(drop.x, drop.y);
  vec2 here = Place(Clip(ray));
  vec3 seen = textureLod(picture, clamp(here - s * vec2(0.035, -0.06), 0.0, 1.0), 0.0).rgb;
  float rim = smoothstep(0.5, 1.0, dot(s, s));
  float glint = smoothstep(0.35, 0.0, length(s - vec2(0.3, 0.42)));
  seen = seen * (1.0 - 0.4 * rim) + sqrt(u.colour.rgb) * (0.04 + 0.3 * glint);
  colour = vec4(seen, drop.z * 0.9);
}
)";

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersLluvia() {
  if (lluvia_shaders_ != 0) {
    return lluvia_shaders_ > 0;
  }
  LluviaDk& l = lluvia_;
  struct Parte {
    DkShader* shader;
    bool vertices;
    std::initializer_list<const char*> glsl;
  };
  const Parte partes[] = {
      {&l.vs_gota, true, {kCommon, kStreakVs}},        {&l.fs_gota, false, {kStreakFs}},
      {&l.vs_entero, true, {kCommon, kFullVs}},        {&l.fs_calzada, false, {kCommon, kRoadFs}},
      {&l.fs_agua, false, {kCommon, kWaterFs}},
      {&l.fs_coche, false, {kCommon, kDrops, kCarFs}}, {&l.vs_salpicadura, true, {kCommon, kSplashVs}},
      {&l.fs_salpicadura, false, {kSplashFs}},         {&l.vs_estela, true, {kCommon, kSprayVs}},
      {&l.fs_estela, false, {kCommon, kSprayFs}},      {&l.vs_lente, true, {kCommon, kLensVs}},
      {&l.fs_lente, false, {kCommon, kLensFs}},        {&l.fs_parabrisas, false, {kCommon, kDrops, kGlassFs}},
  };
  if (!l.taller) {
    l.taller = std::make_shared<LluviaDk::Taller>();
    l.taller->hechos.resize(std::size(partes));
    for (size_t i = 0; i < std::size(partes); ++i) {
      std::string glsl;
      for (const char* parte : partes[i].glsl) glsl += parte;
      compilador_.Encolar(partes[i].vertices, std::move(glsl), [taller = l.taller, i](deko::Compilador::Resultado r) {
        const std::lock_guard guardia(taller->candado);
        taller->hechos[i] = std::move(r);
        ++taller->cuantos;
      });
    }
    return false;
  }
  const std::lock_guard guardia(l.taller->candado);
  if (l.taller->cuantos < std::size(partes)) {
    return false;
  }
  lluvia_shaders_ = 1;
  for (size_t i = 0; i < std::size(partes); ++i) {
    const deko::Compilador::Resultado& r = l.taller->hechos[i];
    if (!r.ok || !nucleo_.CargarShader(*partes[i].shader, r.dksh, "rain")) {
      REXLOG_ERROR("[rain] could not make shader {}, so no rain is drawn: {}", i, r.log);
      lluvia_shaders_ = -1;
    }
  }
  l.taller->hechos.clear();
  if (lluvia_shaders_ > 0) {
    REXLOG_INFO("[rain] shaders ready at frame {}", fotograma_);
  }
  return lluvia_shaders_ > 0;
}

// The sky's draw in a screen-sized pass (Dibujar): this pass shows the outdoors, so it gets rain when it ends.
void RenderDk::AnotarCieloLluvia(const uint32_t* registros, const uint64_t claves[5], uint32_t pitch) {
  if (pitch != 1280 || !claves[0] || !claves[4] || !rain::g_shared.wanted.load(std::memory_order_relaxed) ||
      !CrearShadersLluvia()) {  // made with the setting on, not when the first shower starts
    return;
  }
  lluvia_registros_ = registros;
  lluvia_fotograma_ = fotograma_;
  std::copy(claves, claves + 5, lluvia_claves_);
}

// Each draw of a screen-sized pass while the rain is on: notes the cars and says what to change in its stencil (Dibujar).
uint32_t RenderDk::AnotarDibujoLluvia(const uint32_t* registros, uint32_t control_profundidad, uint64_t huella_ps) {
  if (!(control_profundidad & 0x1)) {
    return 0;
  }
  const uint32_t refmascara = registros[rex::graphics::XE_GPU_REG_RB_STENCILREFMASK];
  const uint32_t referencia = refmascara & 0xFF;
  if (((control_profundidad >> 8) & 0x7) != 7) {
    return 16;  // it tests the stencil: the road's bit is not the game's
  }
  const bool escribe = ((control_profundidad >> 14) & 0x7) == 2 && ((refmascara >> 16) & 0xFF) == 0xFF;  // replaces all of it
  if (!escribe) {
    return 0;
  }
  if (referencia == 0) {
    // Not the see-through layers over the road: they do not write depth and reach past its edge.
    return ((control_profundidad >> 2) & 0x1) && rain::IsRoad(huella_ps) ? 8 : 0;
  }
  if (referencia <= rain::kCarStencil && referencia != lluvia_.trafico.last_id) {
    lluvia_.trafico.Note(registros + 0x4000, referencia);
  }
  return 0;
}

// The scene's picture as it was resolved in the last frame, for reflections and for what is seen through a drop.
const ImagenDk* RenderDk::EscenaAnteriorLluvia() {
  const auto it = resueltas_.find(lluvia_.escena_base);
  if (!lluvia_.escena_base || it == resueltas_.end()) {
    return nullptr;
  }
  const Resuelta& r = it->second;
  const bool sirve = r.escrita && !r.pisada && r.imagen.viva && !r.imagen.EsZ() && r.imagen.tipo == DkImageType_2D &&
                     r.imagen.ancho == 1280 && r.imagen.alto >= 720 && r.ultima_resolucion + 1 == fotograma_;
  return sirve ? &r.imagen : nullptr;
}

// Copiar, before the first resolve after the sky: everything of the scene is drawn.
void RenderDk::DibujarLluvia() {
  const uint32_t* const registros = lluvia_registros_;
  lluvia_registros_ = nullptr;
  LluviaDk& l = lluvia_;
  if (lluvia_fotograma_ != fotograma_) {
    return;
  }
  l.espera_escena = true;  // the next colour resolve of this target is the scene's
  const uint64_t ahora = deko::AhoraNs();
  rain::Camera camara;
  if (!rain::ReadCamera(registros + 0x4000, camara)) {
    if (!lluvia_camara_avisada_) {
      lluvia_camara_avisada_ = true;
      REXLOG_WARN("[rain] no camera in the scene's constants at frame {}: no rain in frames like it", fotograma_);
    }
    l.trafico.Clear();
    return;
  }
  const double paso = double(ahora - lluvia_ns_) / 1e9;
  lluvia_ns_ = ahora;
  lluvia_caida_.Step(camara.position, paso);
  l.trafico.Step(paso);
  l.cristal.Step(lluvia_caida_.Speed(), paso);
  l.segundos += std::clamp(paso, 0.0, 0.1);
  const float mojado = rain::g_shared.wet.load(std::memory_order_relaxed);
  const float gotas = rain::Drops(rain::g_shared.amount.load(std::memory_order_relaxed));
  if ((gotas <= 0.0f && mojado < 0.02f) || oclusion_.Abierta() ||
      ((!g_.pase_valido || !std::equal(lluvia_claves_, lluvia_claves_ + 5, g_.pase)) &&
       !EmpezarPase(lluvia_claves_, 1280, nullptr, 0, nullptr, 0))) {
    l.trafico.Clear();
    return;
  }
  ImagenDk* const color = imagenes_pase_[0];
  ImagenDk* const z = imagenes_pase_[4];
  const deko::Subida ubo = color && z ? Reservar(sizeof(rain::Wet), DK_UNIFORM_BUF_ALIGNMENT) : deko::Subida{};
  if (!ubo) {
    l.trafico.Clear();
    return;
  }
  const float ancho = float(color->H(1280)), alto = float(color->H(720));
  float aire[3];
  for (uint32_t c = 0; c < 3; ++c) {
    aire[c] = rain::g_shared.air[c].load(std::memory_order_relaxed);
  }
  const int camara_del_juego = rain::g_shared.view.load(std::memory_order_relaxed);
  {
    const std::lock_guard guardia(rain::g_shared.cover_lock);
    rain::FillWet(*reinterpret_cast<rain::Wet*>(l.bloque), rain::MakeBlock(camara, lluvia_caida_, aire, ancho, alto), camara,
                  l.trafico, rain::g_shared.cover, mojado, gotas,
                  rain::g_shared.shelter.load(std::memory_order_relaxed), l.cristal, camara_del_juego == 2, l.segundos);
  }
  const uint32_t coches = l.trafico.count;
  l.trafico.Clear();
  std::memcpy(ubo.cpu, l.bloque, sizeof(rain::Wet));

  // The scene's own depth is sampled where it lies and tested at the same time: nothing writes it from here on.
  // shortcut: with fh1_msaa it has several samples and only the streaks are drawn, when somebody plays with it.
  const bool con_z = z->muestras <= 1;
  const ImagenDk* const escena = con_z ? EscenaAnteriorLluvia() : nullptr;
  DkResHandle texturas[3] = {};
  if (con_z) {
    texturas[1] = dkMakeTextureHandle(VistaDe(*z, 0x688, 0x688), 0);
    texturas[2] = dkMakeTextureHandle(VistaEstencilDe(*z), 0);
    texturas[0] = escena ? dkMakeTextureHandle(VistaDe(*escena, 0x688, 0x688), 0) : texturas[1];
    AntesDe3D(nullptr, 0, texturas, 3, nullptr, 0);
  } else {
    AntesDe3D(nullptr, 0, nullptr, 0, nullptr, 0);
  }
  MarcarGpu(kGpuLluvia);
  DkCmdBuf cmd = nucleo_.comandos();
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  DkColorState cs;
  dkColorStateDefaults(&cs);
  dkColorStateSetBlendEnable(&cs, 0, true);
  DkColorWriteState cws;
  dkColorWriteStateDefaults(&cws);
  dkColorWriteStateSetMask(&cws, 0, DkColorMask_R | DkColorMask_G | DkColorMask_B);  // the alpha is the game's
  // The scene's viewport: Direct3D 9's half pixel, and its depth range turned round.
  const DkViewport vp = {0.5f * color->escala, 0.5f * color->escala, ancho, alto, 1.0f, 0.0f};
  const DkViewport vp_entera = {0.0f, 0.0f, ancho, alto, 0.0f, 1.0f};
  const DkScissor tijera = {0, 0, std::min(uint32_t(ancho), g_.pase_ancho), std::min(uint32_t(alto), g_.pase_alto)};
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);
  dkCmdBufBindRasterizerState(cmd, &rs);
  dkCmdBufBindColorState(cmd, &cs);
  dkCmdBufBindColorWriteState(cmd, &cws);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
  dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, ubo.gpu, sizeof(rain::Wet));
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, sizeof(rain::Wet));
  if (con_z) {
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, texturas, 3);
    dkCmdBufBindTexture(cmd, DkStage_Vertex, 0, texturas[1]);
  }
  // One layer. estencil: 0 none; otherwise the bits to look at, equal to `ref` or, with ref 0, not zero.
  enum class Z : uint8_t { kNada, kEscena };
  const auto pintar = [&](const DkShader& vs, const DkShader& fs, uint32_t vertices, Z prueba, uint32_t estencil, uint32_t ref,
                          bool suma) {
    DkBlendState bs;
    dkBlendStateDefaults(&bs);
    dkBlendStateSetFactors(&bs, suma ? DkBlendFactor_One : DkBlendFactor_SrcAlpha,
                           suma ? DkBlendFactor_SrcAlpha : DkBlendFactor_InvSrcAlpha, DkBlendFactor_Zero, DkBlendFactor_One);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = prueba == Z::kEscena;
    ds.depthWriteEnable = false;
    ds.depthCompareOp = DkCompareOp_Gequal;  // the scene's depth is 1 at the near plane
    ds.stencilTestEnable = estencil != 0;
    if (estencil) {
      ds.stencilFrontFailOp = ds.stencilFrontPassOp = ds.stencilFrontDepthFailOp = DkStencilOp_Keep;
      ds.stencilBackFailOp = ds.stencilBackPassOp = ds.stencilBackDepthFailOp = DkStencilOp_Keep;
      ds.stencilFrontCompareOp = ds.stencilBackCompareOp = ref ? DkCompareOp_Equal : DkCompareOp_NotEqual;
      dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, 0, uint8_t(ref), uint8_t(estencil));
    }
    dkCmdBufSetViewports(cmd, 0, vertices == 3 ? &vp_entera : &vp, 1);
    dkCmdBufBindBlendState(cmd, 0, &bs);
    dkCmdBufBindDepthStencilState(cmd, &ds);
    const DkShader* shaders[2] = {&vs, &fs};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufDraw(cmd, vertices == 3 ? DkPrimitive_Triangles : DkPrimitive_Quads, vertices, 1, 0, 0);
  };
  // The wet road's two images, a quarter of the scene's pixels, and the scene's targets again.
  const auto calcular_agua = [&] {
    const uint32_t w = (uint32_t(ancho) + 1) / 2, h = (uint32_t(alto) + 1) / 2;
    if (l.agua[0].viva && (l.agua[0].ancho < w || l.agua[0].alto < h)) {
      DestruirImagen(l.agua[0]);
      DestruirImagen(l.agua[1]);
    }
    if (!l.agua[0].viva && !(CrearImagen(l.agua[0], DkImageType_2D, DkImageFormat_RGBA8_Unorm, w, h, 1, 1,
                                         DkImageFlags_UsageRender, "rain: water on the road") &&
                             CrearImagen(l.agua[1], DkImageType_2D, DkImageFormat_R8_Unorm, w, h, 1, 1,
                                         DkImageFlags_UsageRender, "rain: what the water keeps"))) {
      return false;
    }
    const DkResHandle agua[2] = {dkMakeTextureHandle(VistaDe(l.agua[0], 0x688, 0x688), 0),
                                 dkMakeTextureHandle(VistaDe(l.agua[1], 0x688, 0x688), 0)};
    DkImageView vistas[5];
    const DkImageView* colores[4] = {};
    for (uint32_t i = 0; i < 2; ++i) {
      dkImageViewDefaults(&vistas[i], &l.agua[i].imagen);
      colores[i] = &vistas[i];
    }
    DesactivarTiledCache(true);
    dkCmdBufBindRenderTargets(cmd, colores, 2, nullptr);
    const DkViewport vp_media = {0.0f, 0.0f, ancho * 0.5f, alto * 0.5f, 0.0f, 1.0f};
    const DkScissor media = {0, 0, w, h};
    DkColorState sin_mezcla;
    dkColorStateDefaults(&sin_mezcla);
    DkColorWriteState todo;
    dkColorWriteStateDefaults(&todo);
    DkDepthStencilState sin_z;
    dkDepthStencilStateDefaults(&sin_z);
    sin_z.depthTestEnable = sin_z.depthWriteEnable = false;
    dkCmdBufSetViewports(cmd, 0, &vp_media, 1);
    dkCmdBufSetScissors(cmd, 0, &media, 1);
    dkCmdBufBindColorState(cmd, &sin_mezcla);
    dkCmdBufBindColorWriteState(cmd, &todo);
    dkCmdBufBindDepthStencilState(cmd, &sin_z);
    const DkShader* shaders[2] = {&l.vs_entero, &l.fs_calzada};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);

    dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    uint32_t n = 0;
    for (uint32_t i = 0; i < 4; ++i) {
      if (imagenes_pase_[i]) {
        dkImageViewDefaults(&vistas[n], &imagenes_pase_[i]->imagen);
        colores[n] = &vistas[n];
        ++n;
      }
    }
    dkImageViewDefaults(&vistas[4], &z->imagen);
    dkCmdBufBindRenderTargets(cmd, colores, n, &vistas[4]);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    dkCmdBufBindColorState(cmd, &cs);
    dkCmdBufBindColorWriteState(cmd, &cws);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 3, agua, 2);
    return true;
  };
  const bool dentro = camara_del_juego == 2;
  const bool hay_agua = con_z && mojado >= 0.02f;
  if (hay_agua && escena && calcular_agua()) {
    pintar(l.vs_entero, l.fs_agua, 3, Z::kNada, rain::kRoadStencil | rain::kCarStencil, rain::kRoadStencil, true);
  }
  if (hay_agua && coches) {
    pintar(l.vs_entero, l.fs_coche, 3, Z::kNada, rain::kCarStencil, 0, false);
  }
  const uint32_t salpicaduras = con_z ? uint32_t(float(rain::kMaxSplashes) * gotas) : 0;
  if (salpicaduras) {
    pintar(l.vs_salpicadura, l.fs_salpicadura, salpicaduras * 4, Z::kEscena, 0, 0, false);
  }
  if (hay_agua && coches) {
    pintar(l.vs_estela, l.fs_estela, coches * rain::kSprayPuffs * 4, Z::kEscena, 0, 0, false);
  }
  const uint32_t rayas = uint32_t(float(rain::kMaxStreaks) * gotas);
  if (rayas) {
    pintar(l.vs_gota, l.fs_gota, rayas * 4, Z::kEscena, 0, 0, false);
  }
  if (gotas > 0.0f && escena) {
    if (dentro) {
      pintar(l.vs_entero, l.fs_parabrisas, 3, Z::kEscena, 0, 0, false);
    } else {
      pintar(l.vs_lente, l.fs_lente, rain::kLensDrops * 4, Z::kNada, 0, 0, false);
    }
  }
  MarcarGpu(categoria_pase_);
  Escribio(*color, false);
  peligros_.RegistrarEscrituraNoCopia(color->serie);
  if (con_z) {
    RegistrarLecturasPeligros(texturas, 3);
  }
  OlvidarEstado();
  if (!lluvia_anotada_) {
    lluvia_anotada_ = true;
    REXLOG_INFO("[rain] first rain at frame {}: {} streaks, {} splashes, {} cars, wet {:.2f}, game camera {}, last picture {}, "
                "camera {:.1f} {:.1f} {:.1f}, projection {:.3f} {:.3f}, near {:.3f}, air {:.3f} {:.3f} {:.3f}, {}x{}, {} samples",
                fotograma_, rayas, salpicaduras, coches, mojado, camara_del_juego, escena ? "yes" : "no", camara.position[0],
                camara.position[1], camara.position[2], camara.px, camara.py, camara.near_plane, aire[0], aire[1], aire[2],
                ancho, alto, color->muestras);
  }
}

}  // namespace fh1::nativo
