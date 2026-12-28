// FH1-nx: the weather's pass and what the rain draws (fh1_weather; the logic is in fh1_rain_core.h, the plan in docs/experimental.md): the wet road, the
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
#include "fh1_dk_weather.h"
#include "fh1_rain_core.h"

namespace {
using fh1::nativo::clima::kCommon;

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
  if (near < 1.3 || metres > 25.0) return;
  // Half of them are beside the picture.
  if (any(greaterThan(min(vec4(a.xy, -a.xy), vec4(b.xy, -b.xy)), vec4(1.05 * max(a.w, b.w))))) return;
  float opacity = u.colour.w * smoothstep(1.3, 2.6, near) * smoothstep(25.0, 14.0, metres);
  if (opacity < 0.004) return;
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

  tint = vec4(u.root.rgb, opacity);
  if (u.lamps.r > 0.0) {  // at night the drops ahead of the car light up in its headlights
    float sideways = abs(dot(u.right.xyz, head)) / length(u.right.xyz);
    tint.rgb = sqrt(u.colour.rgb + u.lamps.rgb * (smoothstep(3.5, 7.0, metres) * smoothstep(22.0, 9.0, metres) *
                    smoothstep(1.0, 0.3, sideways / (1.5 + 0.35 * metres)) * smoothstep(2.2, 0.2, head.y)));
  }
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
// It is most of the rain's cost, so it is made for one pixel in four (rgb: what to add, a: how much to keep of what is there),
// and kWaterFs lays that on the road.
constexpr const char* kRoadFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 water;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 2) uniform usampler2D numbers;
layout(binding = 4) uniform sampler2D hollows;
void main() {
  // The one of the four pixels that is road.
  ivec2 pixel = ivec2(gl_FragCoord.xy) * 2;
  uvec4 four = textureGather(numbers, vec2(pixel + 1) / (u.half_screen.xy * 2.0));
  bvec4 road = equal(four & 127u, uvec4(64u));
  ivec2 which = road.w ? ivec2(0) : road.y ? ivec2(1) : road.z ? ivec2(1, 0) : ivec2(0, 1);
  // Off the road too: the neighbours' slopes need this place.
  float metres = u.forward.w / max(texelFetch(depths, pixel + which, 0).r, 1e-6);
  vec2 aside = vec2(which) * 0.5 - 0.25;
  vec3 p = (ray + dFdx(ray) * aside.x + dFdy(ray) * aside.y) * metres;
  vec3 dx = dFdx(p), dy = dFdy(p);
  water = vec4(0.0, 0.0, 0.0, 1.0);
  if (!any(road)) return;
  float wet = WET * (1.0 - RoofSmooth(p.xz)) * smoothstep(320.0, 160.0, metres);
  if (wet < 0.02) return;
  vec3 n = normalize(cross(dx, dy));
  n = n.y < 0.0 ? -n : n;
  if (!(n.y > 0.85)) n = vec3(0.0, 1.0, 0.0);  // an edge

  vec2 at = p.xz + u.world.xz;
  float hollow = textureLod(hollows, (fract(at / 64.0) * 256.0 + 0.5) / 257.0, 0.0).r * 2.0 - 1.0;
  float puddle = smoothstep(0.62 - 0.42 * wet, 0.95 - 0.42 * wet, hollow) * wet;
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
    // a line on the picture too: its start and its way there, times metres from the camera, and those metres.
    vec3 from = vec3(0.5 * (metres + dot(u.right.xyz, p)), 0.5 * (metres - dot(u.up.xyz, p)), metres);
    float ahead = dot(u.forward.xyz, r);
    vec3 way = vec3(0.5 * (ahead + dot(u.right.xyz, r)), 0.5 * (ahead - dot(u.up.xyz, r)), ahead);
    // Above the height of cars and barriers it ends: what is higher stands far enough back to be looked up.
    float step = 0.14 + 0.055 * metres, t = step, before = 0.0, last = 5.0 / r.y;
    vec2 found = vec2(-1.0);
    for (int i = 0; i < 7 && before < last; ++i) {
      vec3 q = from + way * t;
      vec2 uv = q.xy / q.z;
      if (q.z < 0.3 || uv != clamp(uv, 0.0, 1.0)) break;
      float there = textureLod(depths, uv, 0.0).r;
      if (q.z * there > u.forward.w && (q.z - 0.6 - (t - before) * 1.3) * there < u.forward.w) {
        float low = before, high = t;
        for (int k = 0; k < 3; ++k) {
          float middle = 0.5 * (low + high);
          vec3 m = from + way * middle;
          if (m.z * textureLod(depths, m.xy / m.z, 0.0).r > u.forward.w) high = middle; else low = middle;
        }
        q = from + way * high;
        found = q.xy / q.z;
        break;
      }
      before = t;
      t += step;
      step *= 2.0;
    }
    // Past the side of the picture it is read turned over: trees go on as trees. Behind the cabin's roof or a pillar: lower down.
    for (int i = 0; i < 2 && found.x < 0.0; ++i) {
      vec3 q = from + way * 400.0;
      vec2 uv = q.xy / q.z;
      uv.x = 1.0 - abs(1.0 - abs(uv.x));
      if (q.z < 1.0 || uv.x < 0.0 || uv.y < 0.0) break;
      if (u.forward.w > (metres + 12.0) * textureLod(depths, uv, 0.0).r) found = uv;
      way -= vec3(0.5 * (u.forward.y + u.right.y), 0.5 * (u.forward.y - u.up.y), u.forward.y) * (r.y * 0.7);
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
  water = vec4(sqrt(dry * keep * keep + seen * strength) - u.root.rgb * (sqrt(0.055) * keep), keep);
}
)";

// The wet road on the road. The drops' rings bend it, at the scene's own size.
constexpr const char* kWaterFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 0) out vec4 colour;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 3) uniform sampler2D water;
layout(binding = 5) uniform sampler2D drops;
// One ring a cell, at its own moment. The slope of the water.
float RingWave(float a) {
  a = fract(a * 0.15915494) * 2.0 - 1.0;
  return -4.0 * a * (1.0 - abs(a));
}
vec2 Rings(vec2 p) {
  p *= 3.5;
  vec2 c = floor(p);
  vec3 cell = texelFetch(drops, ivec2(64, 96) + (ivec2(c) & 31), 0).rgb;  // its middle and its moment
  vec2 d = p - c - cell.xy;
  float radius = cell.z * 0.42, square = dot(d, d);
  float inner = max(radius - 0.135, 0.0), outer = min(radius + 0.135, 0.5);
  if (square < inner * inner || square > outer * outer) return vec2(0.0);
  float inv_l = inversesqrt(square + 1e-8);
  float l = square * inv_l;
  float x = (l - radius) * 26.0;
  return (d * inv_l) * RingWave(x) * smoothstep(3.5, 0.0, abs(x)) * (1.0 - cell.z) * smoothstep(0.5, 0.36, l);
}
void main() {
  vec2 at = min(gl_FragCoord.xy, u.half_screen.xy * 2.0 - 1.0) * u.half_screen.zw;
  colour = textureLod(water, at, 0.0);
  if (DROPS <= 0.0) return;
  float depth = texelFetch(depths, ivec2(gl_FragCoord.xy), 0).r;
  if (depth * 20.0 < u.forward.w) return;
  float metres = u.forward.w / depth;
  vec2 ring = Rings(ray.xz * metres + u.world.xz) * (smoothstep(20.0, 6.0, metres) * DROPS);
  if (ring == vec2(0.0)) return;
  float along = dot(ring, normalize(ray.xz));
  vec4 bent = textureLod(water, at + vec2(0.0, along * 0.05), 0.0);
  if (bent.a < 0.995) colour.rgb = bent.rgb;  // it is road there too
  colour.rgb *= 1.0 + 1.9 * along;
}
)";

// The puddles' hollows and the ground snow's drift, slush and gale veil over one 64 m period, drawn once: a texel a quarter
// metre, the first again at the end so bilinear lookups wrap cleanly.
constexpr const char* kHollowsFs = R"(#version 460
layout(location = 0) out vec4 colour;
void main() {
  // Periodic waves over 64 m: all frequencies are whole turns.
  vec2 p = floor(gl_FragCoord.xy) * (6.2831853 / 256.0);
  float a = sin(p.x * 5.0 + 2.1 * sin(p.y * 3.0 + 1.0)) * sin(p.y * 6.0 + 1.9 * sin(p.x * 4.0));
  float b = sin(p.x * 17.0 + p.y * 9.0 + a) * sin(p.y * 15.0 - p.x * 8.0 + 2.0 * a);
  float drift = sin(p.x * 2.0 + 1.7 * sin(p.y * 3.0)) * sin(p.y * 2.0 + 1.3 * sin(p.x * 3.0 + 1.0));
  float slush = 0.5 + 0.5 * sin(p.x * 11.0 + p.y * 6.0 + 3.0 * drift) * sin(p.y * 13.0 - p.x * 7.0 + 2.0 * drift);
  float veil = 0.5 + 0.5 * sin(-p.x * 3.0 + p.y * 7.0 + 1.4 * sin(p.x * 2.0 + p.y));
  colour = vec4(0.5 + 0.5 * (a * 0.62 + b * 0.38), 0.5 + 0.5 * drift, slush, veil);
}
)";

// What the drops' cells need this frame, once a cell instead of once a pixel: a sheet of 128 x 128, which the shaders below read
// round and round.
//   three squares of 64 x 64: resting drops. rg: the middle, b: the radius, a: from which amount of rain on there is one
//   the fourth, rows 0-15: random numbers; 16 and 17: how far the running drops of a column are, on the glass and on cars;
//   its last 32 x 32: the rings on the road. rg: the middle, b: how old
constexpr const char* kCellsFs = R"(
layout(location = 0) out vec4 cell;
vec3 Travelled(float turns) {  // of 16, in 24 bits
  turns = mod(turns, 16.0);
  float part = floor(fract(turns) * 65535.0);
  return vec3(floor(turns), floor(part / 256.0), mod(part, 256.0)) / 255.0;
}
void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy), square = pixel >> 6;
  vec2 c = vec2(pixel & 63);
  cell = vec4(0.5, 0.5, 0.0, 1.0);
  if (square == ivec2(1)) {
    if (c.y < 16.0) {
      cell.rgb = Grain(c, 19.0);
    } else if (c.y < 18.0) {
      bool glass = c.y < 17.0;
      vec3 h = Grain(vec2(c.x, 7.0), glass ? 31.0 : 5.0);
      // Drops stop and go.
      float t = (glass ? u.view.z : TIME * 0.22) * (0.5 + h.x) + h.y * 31.0;
      cell.rgb = Travelled(t + 0.35 * sin(t * 2.6 + h.z * 6.0));
    } else {
      c = mod(c, 32.0);
      float life = TIME * 1.6 + fract(c.x * 0.618 + c.y * 0.381);
      vec3 h = fract((c.xyx + floor(life) * 1.618) * vec3(0.1031, 0.1030, 0.0973));
      h += dot(h, h.yzx + 33.33);
      cell.rgb = vec3(0.3 + 0.4 * fract((h.xx + h.yz) * h.zy), fract(life));
    }
    return;
  }
  float salt = 13.0 + 10.0 * float(square.x + 2 * square.y);
  vec3 h = Grain(c, salt);
  float life = TIME * (0.12 + 0.16 * h.y) + h.x * 9.0;
  vec3 k = Grain(c, salt + 1.0 + floor(life));
  life = fract(life);
  float r = (0.1 + 0.3 * k.z * k.z) * smoothstep(0.0, 0.04, life) * smoothstep(1.0, 0.55, life);
  if (r > 0.02) cell = vec4(0.5 + (k.xy - 0.5) * (1.0 - 2.0 * r), r * 2.5, h.z);
}
)";

// Drops on a surface, in its own metres. Resting: one a cell, which grows, stays and dries. Running: one a column, which goes
// towards +y and leaves a trail of small ones. Both: the slope of the water in xy, how much of it covers the pixel in z.
constexpr const char* kDrops = R"(
layout(binding = 5) uniform sampler2D drops;
vec3 Resting(vec2 p, ivec2 square, float amount) {
  vec2 c = floor(p);
  vec4 cell = texelFetch(drops, (ivec2(c) & 63) + square * 64, 0);
  if (cell.a > amount) return vec3(0.0);
  vec2 d = (p - c - cell.xy) / (cell.b * 0.4);
  d.x += 0.18 * d.y * d.y * (cell.x - 0.5);
  return vec3(d, smoothstep(1.0, 0.6, dot(d, d)));
}
float Wave(float a) {  // about a sine
  a = fract(a * 0.15915494) * 2.0 - 1.0;
  return -4.0 * a * (1.0 - abs(a));
}
vec3 Running(vec2 p, int row, float amount) {
  float c = floor(p.x);
  int column = int(c) & 63;
  vec3 t = texelFetch(drops, ivec2(64 + column, 80 + row), 0).rgb;
  float y = p.y / 6.0 - dot(t, vec3(255.0, 65280.0 / 65535.0, 255.0 / 65535.0));
  float turn = floor(y);
  vec3 k = texelFetch(drops, ivec2(64 + ((column + 17 * row) & 63), 64 + (int(turn) & 15)), 0).rgb;
  if (k.z > amount) return vec3(0.0);
  y = (y - turn - 0.86) * 6.0;  // from the head, in columns: behind it is negative
  if (y > 0.25) return vec3(0.0);
  float way = (k.x - 0.5) * 0.5 + 0.10 * Wave(p.y * 1.7 + k.y * 6.0);
  float x = p.x - c - 0.5 - way;
  float r = 0.13 + 0.1 * k.y;
  if (abs(x) > max(r, 0.165)) return vec3(0.0);
  vec2 d = vec2(x, y < 0.0 ? y * 0.62 : y) / r;
  vec3 head = vec3(d, smoothstep(1.0, 0.6, dot(d, d)));
  // The trail: a thin film with beads left in it.
  float gone = clamp(-y / 4.6, 0.0, 1.0);
  float thin = r * 0.42 * (1.0 - gone);
  vec2 b = vec2(x / 0.42, fract(p.y * 2.4) - 0.5) * (2.6 + 3.0 * gone);
  vec3 bead = vec3(b, smoothstep(1.0, 0.5, dot(b, b)) * step(y, -r));
  float over = x / max(thin, 0.01);
  vec3 film = vec3(over, 0.0, 0.35 * smoothstep(1.0, 0.4, abs(over)) * step(y, 0.0) * step(0.02, thin));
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
  vec3 n_world = normalize(cross(dFdx(p), dFdy(p)));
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
  vec3 n = (dot(n_world, ray) > 0.0 ? -n_world : n_world) * axes;
  if (n.y < -0.2) discard;
  float wet = WET * (1.0 - Roof(p.xz)) * near;
  // Beads rest on what faces up, and water runs down the rest. At speed the wind takes it to the back.
  bool along = abs(n.x) > abs(n.z);
  float side = along ? q.z : q.x;
  bool up = n.y > 0.7;
  vec3 drop;
  if (up) {
    drop = Resting(q.xz * 26.0 + 400.0, ivec2(0), 0.85 * wet);
  } else {
    float slant = along ? clamp(abs(u.car[car + 1].w) * 0.02, 0.0, 0.9) : 0.0;
    drop = Running(vec2(side + q.y * slant, -q.y) * 19.0 + 300.0, 1, 0.75 * wet);
  }
  if (drop.z < 0.05) {
    drop = up ? Resting(q.xz * 41.0 + 417.0, ivec2(1, 0), 0.7 * wet) : Resting(vec2(side, q.y) * 38.0 + 433.0, ivec2(0, 1), 0.75 * wet);
  }
  if (drop.z < 0.04) discard;
  // Water on paint: the sky in its upper rim, the ground in the lower one, a small light at the top.
  vec2 s = drop.xy;
  float upper = clamp(0.5 - 0.5 * s.y, 0.0, 1.0);
  float glint = smoothstep(0.45, 0.0, length(s - vec2(-0.3, -0.42)));
  float rim = smoothstep(0.35, 1.0, dot(s, s));
  float light = 0.10 + 0.55 * rim * upper + 1.1 * glint;
  colour = vec4(u.root.rgb * sqrt(light), drop.z * near * (0.22 + 0.5 * rim + 0.5 * glint));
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
// Drawn as octagons (6 triangles = 18 vertices each), so corner pixels outside the disc are never rasterized
// and the fragment shader needs no discard (preserving early-Z) and no SFU instructions.
static_assert(fh1::rain::kSprayPuffs == 28);  // PUFFS in the shader
constexpr const char* kSprayVs = R"(
const int PUFFS = 28;
layout(location = 0) out vec4 across;   // xy: octagon coord, zw: pre-scaled grain coords (turns)
layout(location = 1) flat out vec4 tint;
layout(location = 2) flat out vec2 soft; // x: 2.5 * c.w, y: 2.5 * c.w^2 / near
void main() {
  int id = gl_VertexID / 18;
  int rem = gl_VertexID - id * 18;
  int tri = rem / 3;
  int corner = rem - tri * 3;
  gl_Position = vec4(0.0, 0.0, -1.0, 1.0);
  across = vec4(0.0);
  tint = vec4(0.0);
  soft = vec2(0.0);
  int ci = id / PUFFS;
  int car = ci << 2, puff = id - ci * PUFFS;
  float speed = u.car[car + 1].w;
  vec3 place = u.car[car + 3].xyz;
  if (u.car[car].w == 0.0 || abs(speed) < 5.0) return;
  float base_op = 0.42 * max(WET, 0.9 * WHITE) * smoothstep(5.0, 32.0, abs(speed)) * smoothstep(45.0, 28.0, length(place)) * (1.0 - Roof(place.xz));
  vec3 h = Hash(ivec3(puff, car, 3));
  float age = TIME * (1.7 - 0.65 * WHITE) + h.x;
  vec3 k = Hash(ivec3(puff, car + 1, int(age)));
  age = fract(age);
  float side = (puff & 1) == 0 ? -1.0 : 1.0;
  float back = 1.3 + min(abs(speed), 45.0) * (0.12 + 0.08 * WHITE) * age * (0.6 + 0.8 * k.x);
  vec3 p = place + u.car[car].xyz * (side * 0.72 + (k.y - 0.5) * (0.3 + 0.9 * age)) - u.car[car + 2].xyz * (back * sign(speed)) +
           u.car[car + 1].xyz * (-0.12 + age * (0.35 + 0.75 * k.z));
  float size = (0.22 + (0.5 + 0.35 * k.z) * age) * (1.0 + WHITE * (0.45 + 0.35 * smoothstep(8.0, 38.0, abs(speed))));
  vec4 c = Clip(p);
  base_op *= (1.0 - age) * smoothstep(0.0, 0.1, age) * smoothstep(1.1, 2.6, c.w);
  // As dense as the 32 puffs the look was made with (average disc opacity is ~0.25 * peak).
  float opacity = min(4.0 * (1.0 - pow(max(1.0 - 0.25 * base_op, 0.0), 32.0 / float(PUFFS))), 0.95);
  if (c.w < 1.1 || opacity < 0.012) return;
  // Cap only camera-covering veils close to the lens without shrinking plumes behind nearby cars.
  size = min(size, c.w * 0.36);
  // Regular octagon circumscribing the unit circle (inscribed radius = 1.0 exactly, 17.2% less area than a quad).
  const vec2 kOct[8] = vec2[8](
      vec2( 1.0,  0.41421), vec2( 0.41421,  1.0),
      vec2(-0.41421,  1.0), vec2(-1.0,  0.41421),
      vec2(-1.0, -0.41421), vec2(-0.41421, -1.0),
      vec2( 0.41421, -1.0), vec2( 1.0, -0.41421));
  int vi = corner == 0 ? 0 : (tri + corner);
  vec2 v = kOct[vi];
  c.xy += vec2(v.x * length(u.right.xyz), v.y * length(u.up.xyz)) * size;
  gl_Position = c;
  float ph = k.x * 17.0;
  across = vec4(v.x, v.y, (v.x * 7.0 + ph) * 0.15915494, (v.y * 6.0 - ph * 1.3) * 0.15915494);
  tint = vec4(sqrt(u.colour.rgb * (0.7 + 0.45 * WHITE)), opacity);
  soft = vec2(2.5 * c.w, 2.5 * c.w * c.w / u.forward.w);
}
)";

constexpr const char* kSprayFs = R"(
layout(location = 0) in vec4 across;
layout(location = 1) flat in vec4 tint;
layout(location = 2) flat in vec2 soft;
layout(location = 0) out vec4 colour;
layout(binding = 1) uniform sampler2D depths;
float SprayWave(float a) {
  a = fract(a) * 2.0 - 1.0;
  return -4.0 * a * (1.0 - abs(a));
}
void main() {
  // Smoothly hits 0 on the inscribed unit circle (matching the original puff size with no discard).
  float fall = max(1.0 - dot(across.xy, across.xy), 0.0);
  float d = texelFetch(depths, ivec2(gl_FragCoord.xy), 0).r;
  float fade = clamp(soft.x - d * soft.y, 0.0, 1.0);
  float grain = 0.75 + 0.25 * SprayWave(across.z) * SprayWave(across.w);
  colour = vec4(tint.rgb, tint.a * fall * fall * grain * fade);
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
  float snow_amt = 0.45 * FLAKES;
  if (h.z > max(DROPS, snow_amt) + 0.1 || opacity < 0.01) return;
  float melt = FLAKES > 0.0 ? clamp((snow_amt - DROPS) / max(snow_amt, 0.01), 0.0, 1.0) * smoothstep(0.55, 0.0, life) : 0.0;
  float big = k.z * k.z;
  big *= big;
  float size = (0.005 + 0.019 * big) * smoothstep(1.3, 0.7, life);
  vec2 at = k.xy;
  at.y += 0.16 * big * life * life;  // the big ones slide
  vec2 d = vec2((corner == 1 || corner == 2) ? 1.0 : -1.0, corner >= 2 ? 1.0 : -1.0);
  vec2 c = vec2(1.0 - 2.0 * at.x, 2.0 * at.y - 1.0);  // the scene's target is turned half a turn
  gl_Position = vec4(c + d * size * vec2(2.0 * u.half_screen.y / u.half_screen.x, 2.0 + 0.9 * k.x), 0.0, 1.0);
  across = d;
  middle = vec4(c, melt, opacity);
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
  float frost = middle.z;
  vec2 bend = d * (0.4 + 0.6 * r) * vec2(0.05, -0.085) * (1.0 - 0.65 * frost);
  vec3 seen = textureLod(picture, clamp(at - bend, 0.0, 1.0), 0.0).rgb;
  // Out of focus: soft edges, a little light from the sky in the lower part, where the picture in it is turned over.
  vec3 air = u.root.rgb;
  seen = seen * (1.0 - 0.22 * smoothstep(0.4, 1.0, r)) + air * (0.03 + 0.10 * smoothstep(0.0, 0.9, d.y));
  seen = mix(seen, air * 0.9, 0.3 * frost);
  colour = vec4(seen, middle.w * smoothstep(1.0, mix(0.35, 0.0, frost), r) * 0.85);
}
)";

// The windscreen in the cockpit: the glass is a plane in the car's space in front of the driver's eyes, and the cabin
// hides it: all that is nearer than 1.3 m. The blades are drawn over what is outside too (rain::OutsideTheGlass). The drops go down
// it when slow and up it with the wind (rain::Glass).
constexpr const char* kGlassVs = R"(
layout(location = 0) out vec3 v;  // the pixel's direction in the car's space
layout(location = 1) out vec2 here;
layout(location = 2) flat out float middle;  // the car's middle, metres to the right of the eyes
layout(location = 3) flat out vec2 blades;   // the way they point
layout(location = 4) flat out float across;  // on the picture, for 1 of v.x / v.z
// Where the blades are now: kGlassFs has the time of a place, so this solves its cubic for the place.
void Blades() {
  float when = 0.5 - abs(1.0 - 2.0 * min(u.haze.z / 1.3, 1.0)), y = when;
  for (int i = 0; i < 5; ++i) y -= (y * (0.6 + 1.6 * y * y) - when) / (0.6 + 4.8 * y * y);
  float x = 1.0 - (0.057 + 0.943 * (y + 0.5));
  blades = normalize(vec2(x, 1.0 - abs(x)));
}
void main() {
  Blades();
  vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
  gl_Position = vec4(p, u.forward.w / 1.3, 1.0);
  here = 0.5 + vec2(0.5, -0.5) * p;
  int car = 0;
  for (int i = 0; i < 36; i += 4) {
    if (u.car[i + 3].w > 0.0) { car = i; break; }
  }
  v = (u.forward.xyz + p.x * u.ray_right.xyz + p.y * u.ray_up.xyz) * mat3(u.car[car].xyz, u.car[car + 1].xyz, u.car[car + 2].xyz);
  middle = clamp(dot(u.car[car + 3].xyz, u.car[car].xyz), -0.6, 0.6);
  across = 0.5 / dot(u.ray_right.xyz, u.car[car].xyz);  // the car's first axis can point to either side of the picture
  if (dot(u.forward.xyz, u.car[car + 2].xyz) < 0.0) {  // traffic and the player's cars face opposite ways
    v.xz = -v.xz;
    middle = -middle;
    across = -across;
  }
}
)";

constexpr const char* kGlassFs = R"(
layout(location = 0) in vec3 v;
layout(location = 1) in vec2 here;
layout(location = 2) flat in float middle;
layout(location = 3) flat in vec2 blades;
layout(location = 4) flat in float across;
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D picture;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 2) uniform usampler2D numbers;
const float SWEEP = 1.3;  // seconds up and down (rain::Wipers); kGlassVs has it and the numbers of `up` and `y` too
// The driver's wiper reaches past a narrow car's pillar into the side window: from there towards the middle of the windscreen the
// cabin comes first and then the outdoors again. This looks from places at least 0.33 m aside for each metre ahead, as far as
// 0.2, which is well inside the windscreen.
bool PastThePillar() {
  const int STEPS = 16;
  float side = middle < 0.0 ? 1.0 : -1.0, out_there = side * v.x / v.z;
  if (out_there < 0.33) return false;
  float way = side * (0.2 - out_there) * across;
  float cabin = 0.0;  // how wide, 1 is the picture: a pillar is wider than 0.045, a race car's cage is not
  for (int i = 1; i <= STEPS; ++i) {
    vec2 at = here + vec2(way * float(i) / float(STEPS), 0.0);
    // The hood and the body, as near as the cabin, have the road's bit (rain::OutsideTheGlass).
    ivec2 pixel = ivec2(at * u.half_screen.xy * 2.0);
    bool near = texelFetch(depths, pixel, 0).r * 1.3 > u.forward.w && (texelFetch(numbers, pixel, 0).r & 64u) == 0u;
    if (!near && cabin > 0.045) return true;
    cabin = near ? cabin + abs(way) / float(STEPS) : 0.0;
  }
  return false;
}
// One wiper, p metres from its axle: how much of the blade is here, and how long ago it passed.
vec2 Wiper(vec2 p, float reach) {
  float r = length(p);
  if (r > reach || p.y < 0.0) return vec2(0.0, 100.0);
  float off = dot(p, blades) > 0.0 ? abs(p.x * blades.y - p.y * blades.x) : 1.0;
  float blade = smoothstep(0.0095, 0.0065, off);
  // How far round it is, -0.5 where the blade rests and 0.5 where it turns back: x / (x + y) stands in for the angle.
  float y = (1.0 - p.x / (abs(p.x) + p.y) - 0.057) / 0.943 - 0.5;
  if (r < 0.1 || abs(y) > 0.5) return vec2(blade, 100.0);
  float up = SWEEP * 0.5 * (0.5 + y * (0.6 + 1.6 * y * y)), down = SWEEP - up;
  float t = u.haze.z;
  return vec2(blade, t >= down ? t - down : t >= up ? t - up : t + u.haze.w - down);
}
void main() {
  // The plane leans back 58 degrees and is 0.75 m in front of the eyes.
  float facing = v.z * 0.53 + v.y * 0.848;
  vec2 at;
  float blade = 0.0, wet = 1.0;
  if (v.z > 0.15 && facing > 0.05) {
    vec3 q = v * (0.40 / facing);
    at = vec2(q.x, q.y * 0.53 - q.z * 0.848);
    if (u.haze.z >= 0.0) {
      // Like the wipers of most cars: a plane that leans back 62 degrees, its axles 0.24 m below the eyes and 1.08 m ahead, one
      // before the driver and one in the car's middle. The blades rest away from the driver.
      vec3 g = v * (0.295 / max(v.z * 0.469 + v.y * 0.883, 0.05));
      vec2 p = vec2(middle < 0.0 ? middle - g.x : g.x - middle, g.y * 0.469 - g.z * 0.883 + 1.066);
      vec2 a = Wiper(p + vec2(0.57, 0.0), 0.70), b = Wiper(p, 0.68);
      if ((a.x > 0.0 || a.y < 100.0) && PastThePillar()) a = vec2(0.0, 100.0);
      blade = max(a.x, b.x);
      wet = smoothstep(0.0, 2.2, min(a.y, b.y));
    }
  } else {  // the side windows
    vec3 q = v * (0.7 / max(abs(v.x), 0.05));
    at = vec2(q.z, q.y);
  }
  if (ONLY_BLADES) {
    if (blade < 0.03) discard;
    colour = vec4(u.root.rgb * 0.04, blade);
    return;
  }
  float snow_amt = 0.45 * FLAKES;
  float frost = FLAKES > 0.0 ? clamp((snow_amt - DROPS) / max(snow_amt, 0.01), 0.0, 1.0) : 0.0;
  float amount = max(DROPS, snow_amt) * (1.0 - u.view.y) * wet;
  vec3 drop = Running(vec2(at.x, at.y * -u.view.w) * 24.0 + 200.0, 0, 0.55 * amount);
  float speck = 0.0;
  if (drop.z < 0.05) { drop = Resting(at * 46.0 + 300.0, ivec2(0), 0.62 * amount); speck = frost; }
  if (drop.z < 0.05) { drop = Resting(at * 80.0 + 350.0, ivec2(1, 0), 0.38 * amount); speck = frost; }
  if (max(drop.z, blade) < 0.03) discard;
  vec2 s = vec2(drop.x, drop.y);
  vec3 seen = textureLod(picture, clamp(here - s * vec2(0.035, -0.06) * (1.0 - 0.6 * frost), 0.0, 1.0), 0.0).rgb;
  vec3 air = u.root.rgb;
  float rim = smoothstep(0.5, 1.0, dot(s, s));
  float glint = smoothstep(0.35, 0.0, length(s - vec2(0.3, 0.42)));
  seen = seen * (1.0 - 0.4 * rim) + air * (0.04 + 0.3 * glint);
  seen = mix(seen, air * 0.92, 0.25 * frost + 0.45 * speck * (1.0 - rim));
  float drops_left = drop.z * mix(0.9, 0.72, speck) * (1.0 - blade);
  colour = vec4(mix(seen, air * 0.04, blade / (blade + drops_left)), blade + drops_left);
}
)";

// The scene before the blades go on it, for the next frame's wet road: nothing outdoors mirrors them.
constexpr uint32_t kMirrorWidth = 640, kMirrorHeight = 360;
constexpr const char* kMirrorFs = R"(#version 460
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D scene;
void main() { colour = textureLod(scene, gl_FragCoord.xy / vec2(640.0, 360.0), 0.0); }
)";

}  // namespace

namespace fh1::nativo {

// Has a group of shaders made by the compile thread. false until they are all ready, or for good if one fails.
bool RenderDk::CompilarClima(ShadersClima& g, std::span<const ParteClima> partes, const char* nombre) {
  if (g.estado != 0) {
    return g.estado > 0;
  }
  if (!g.taller) {
    g.taller = std::make_shared<ShadersClima::Taller>();
    g.taller->hechos.resize(partes.size());
    for (size_t i = 0; i < partes.size(); ++i) {
      std::string glsl;
      for (const char* parte : partes[i].glsl) glsl += parte;
      compilador_.Encolar(partes[i].vertices, std::move(glsl), [taller = g.taller, i](deko::Compilador::Resultado r) {
        const std::lock_guard guardia(taller->candado);
        taller->hechos[i] = std::move(r);
        ++taller->cuantos;
      });
    }
    return false;
  }
  const std::lock_guard guardia(g.taller->candado);
  if (g.taller->cuantos < partes.size()) {
    return false;
  }
  g.estado = 1;
  for (size_t i = 0; i < partes.size(); ++i) {
    const deko::Compilador::Resultado& r = g.taller->hechos[i];
    if (!r.ok || !nucleo_.CargarShader(*partes[i].shader, r.dksh, nombre)) {
      REXLOG_ERROR("[weather] {}: could not make shader {}, so none of it is drawn: {}", nombre, i, r.log);
      g.estado = -1;
    }
  }
  g.taller->hechos.clear();
  if (g.estado > 0) {
    REXLOG_INFO("[weather] {}: shaders ready at frame {}", nombre, fotograma_);
  }
  return g.estado > 0;
}

bool RenderDk::CrearShadersLluvia() {
  LluviaDk& l = lluvia_;
  const ParteClima partes[] = {
      {&l.vs_gota, true, {kCommon, kStreakVs}},        {&l.fs_gota, false, {kStreakFs}},
      {&l.vs_entero, true, {kCommon, kFullVs}},        {&l.fs_calzada, false, {kCommon, kRoadFs}},
      {&l.fs_agua, false, {kCommon, kWaterFs}},
      {&l.fs_coche, false, {kCommon, kDrops, kCarFs}}, {&l.vs_salpicadura, true, {kCommon, kSplashVs}},
      {&l.fs_salpicadura, false, {kSplashFs}},         {&l.vs_estela, true, {kCommon, kSprayVs}},
      {&l.fs_estela, false, {kCommon, kSprayFs}},      {&l.vs_lente, true, {kCommon, kLensVs}},
      {&l.fs_lente, false, {kCommon, kLensFs}},
      {&l.fs_parabrisas, false, {kCommon, kDrops, "const bool ONLY_BLADES = false;\n", kGlassFs}},
      {&l.vs_parabrisas, true, {kCommon, kGlassVs}},   {&l.fs_celdas, false, {kCommon, kCellsFs}},
      {&l.fs_hoyos, false, {kHollowsFs}},
  };
  return CompilarClima(l.shaders, partes, "rain");
}

bool RenderDk::CrearShadersEscobillas() {
  LluviaDk& l = lluvia_;
  const ParteClima partes[] = {
      {&l.fs_escobillas, false, {kCommon, kDrops, "const bool ONLY_BLADES = true;\n", kGlassFs}},
      {&l.fs_espejo, false, {kMirrorFs}},
  };
  return CompilarClima(l.limpiaparabrisas, partes, "wipers");
}

// The sky's draw in a screen-sized pass (Dibujar): this pass shows the outdoors, so it gets rain when it ends.
void RenderDk::AnotarCieloLluvia(const uint32_t* registros, const uint64_t claves[5], uint32_t pitch) {
  if (pitch != 1280 || !claves[0] || !claves[4] || !rain::g_shared.wanted.load(std::memory_order_relaxed)) {
    return;
  }
  // Made with the setting on, not when the first shower starts. The rain's are the base of the others.
  const uint32_t capas = rain::g_shared.layers.load(std::memory_order_relaxed);
  const bool lista = capas ? CrearShadersLluvia() : lluvia_.shaders.estado > 0;
  if (capas & rain::kSnowLayers) {
    CrearShadersSuelo();
    CrearShadersCopos();
  }
  if (capas & rain::kStormLayers) {
    CrearShadersRayo();
  }
  if (capas && rain::g_shared.wipers.load(std::memory_order_relaxed)) {
    CrearShadersEscobillas();
  }
  if (!lista) {
    return;
  }
  lluvia_registros_ = registros;
  lluvia_fotograma_ = fotograma_;
  std::copy(claves, claves + 5, lluvia_claves_);
}

// Each draw of a screen-sized pass while the rain is on: notes the cars and says what to change in its stencil (Dibujar).
uint32_t RenderDk::AnotarDibujoLluvia(const uint32_t* registros, uint32_t control_profundidad, uint64_t huella_ps) {
  if (rain::g_shared.view.load(std::memory_order_relaxed) == 2) {
    lluvia_.trafico.NoteCabin(registros + 0x4000);
  }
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
    if ((control_profundidad >> 2) & 0x1) {
      return rain::IsRoad(huella_ps) ? 8 : 0;
    }
    // What lies flat on the ground (painted lines, dirt) is drawn with an offset and without depth, and reaches past the road's
    // edge: it leaves the road's bit as it is. Smoke and dust have no offset, and clear it.
    return ((registros[rex::graphics::XE_GPU_REG_PA_SU_SC_MODE_CNTL] >> 11) & 0x3) ? 32 : 0;
  }
  if (referencia <= rain::kCarStencil && referencia != lluvia_.trafico.last_id) {
    lluvia_.trafico.Note(registros + 0x4000, referencia);
  }
  if (referencia <= rain::kCarStencil && rain::g_shared.view.load(std::memory_order_relaxed) == 2 &&
      rain::g_shared.wipers.load(std::memory_order_relaxed) && rain::OutsideTheGlass(registros + 0x4000)) {
    return 8;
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

// One layer. Three vertices are a triangle over the whole picture, more are quads (or triangles when triangulos is set).
void RenderDk::PaseClima::Pintar(const DkShader& vs, const DkShader& fs, uint32_t vertices, Z prueba, Estencil estencil,
                                 Mezcla mezcla, bool triangulos) const {
  DkBlendState bs;
  dkBlendStateDefaults(&bs);
  dkBlendStateSetFactors(&bs, mezcla == Mezcla::kAlfa ? DkBlendFactor_SrcAlpha : DkBlendFactor_One,
                         mezcla == Mezcla::kAlfa    ? DkBlendFactor_InvSrcAlpha
                         : mezcla == Mezcla::kSuma  ? DkBlendFactor_SrcAlpha
                         : mezcla == Mezcla::kDoble ? DkBlendFactor_Src1Color
                                                    : DkBlendFactor_One,
                         DkBlendFactor_Zero, DkBlendFactor_One);
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = prueba != Z::kNada;
  ds.depthWriteEnable = false;
  // The scene's depth is 1 at the near plane and 0 in the sky.
  ds.depthCompareOp = prueba == Z::kDetras ? DkCompareOp_Lequal : DkCompareOp_Gequal;
  ds.stencilTestEnable = estencil.bits != 0;
  if (estencil.bits) {
    ds.stencilFrontFailOp = ds.stencilFrontPassOp = ds.stencilFrontDepthFailOp = DkStencilOp_Keep;
    ds.stencilBackFailOp = ds.stencilBackPassOp = ds.stencilBackDepthFailOp = DkStencilOp_Keep;
    ds.stencilFrontCompareOp = ds.stencilBackCompareOp = estencil.igual ? DkCompareOp_Equal : DkCompareOp_NotEqual;
    dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, 0, uint8_t(estencil.valor), uint8_t(estencil.bits));
  }
  dkCmdBufSetViewports(cmd, 0, vertices == 3 ? &vp_entera : &vp, 1);
  dkCmdBufBindBlendState(cmd, 0, &bs);
  dkCmdBufBindDepthStencilState(cmd, &ds);
  const DkShader* shaders[2] = {&vs, &fs};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufDraw(cmd, (vertices == 3 || triangulos) ? DkPrimitive_Triangles : DkPrimitive_Quads, vertices, 1, 0, 0);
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
  const rain::Shared& tiempo = rain::g_shared;
  const float mojado = tiempo.wet.load(std::memory_order_relaxed);
  const float lluvia = tiempo.amount.load(std::memory_order_relaxed);
  const float gotas = rain::Drops(lluvia);
  rain::Air aire_del_tiempo;
  aire_del_tiempo.snow = tiempo.snow.load(std::memory_order_relaxed);
  aire_del_tiempo.white = tiempo.white.load(std::memory_order_relaxed);
  aire_del_tiempo.storm = tiempo.storm.load(std::memory_order_relaxed);
  const double paso = double(ahora - lluvia_ns_) / 1e9;
  lluvia_ns_ = ahora;
  lluvia_caida_.wind = tiempo.wind.load(std::memory_order_relaxed);
  lluvia_caida_.snowy = aire_del_tiempo.snow > 0.0f ? aire_del_tiempo.snow / (aire_del_tiempo.snow + lluvia) : 0.0f;
  lluvia_caida_.Step(camara.position, paso);
  l.trafico.Step(paso);
  l.cristal.Step(lluvia_caida_.Speed(), paso);
  if (tiempo.view.load(std::memory_order_relaxed) == 2 && l.trafico.in_cabin && tiempo.wipers.load(std::memory_order_relaxed) &&
      tiempo.windscreen.load(std::memory_order_relaxed)) {
    l.escobillas.Step(std::max(gotas, 0.45f * aire_del_tiempo.snow) * (1.0f - tiempo.shelter.load(std::memory_order_relaxed)), paso);
    // Not on the rear window when the player looks back: the car's third axis points to its back.
    const float* atras = l.trafico.cabin.axis[2];
    if (camara.forward[0] * atras[0] + camara.forward[1] * atras[1] + camara.forward[2] * atras[2] < 0.0f) {
      aire_del_tiempo.wiper_clock = l.escobillas.clock;
      aire_del_tiempo.wiper_before = l.escobillas.before;
    }
  }
  l.segundos += std::clamp(paso, 0.0, 0.1);
  // Where the last lightning stands: chosen from where the camera looked when it struck.
  aire_del_tiempo.strike = tiempo.strike.load(std::memory_order_relaxed);
  if (aire_del_tiempo.strike != l.rayo) {
    l.rayo = aire_del_tiempo.strike;
    const rain::Bolt rayo = rain::BoltOf(l.rayo);
    const float giro = std::atan2(camara.forward[0], camara.forward[2]) + rayo.bearing;
    l.rayo_pie[0] = camara.position[0] + double(rayo.distance * std::sin(giro));
    l.rayo_pie[1] = camara.position[1];
    l.rayo_pie[2] = camara.position[2] + double(rayo.distance * std::cos(giro));
  }
  const float edad = tiempo.strike_age.load(std::memory_order_relaxed);
  if (l.rayo && edad < 2.0f) {
    aire_del_tiempo.bolt_age = edad;
    aire_del_tiempo.flash = tiempo.flash.load(std::memory_order_relaxed);
    for (uint32_t c = 0; c < 3; ++c) aire_del_tiempo.bolt[c] = float(l.rayo_pie[c] - camara.position[c]);
  }
  aire_del_tiempo.fog_density = tiempo.fog_density.load(std::memory_order_relaxed);
  aire_del_tiempo.fog_start = tiempo.fog_start.load(std::memory_order_relaxed);
  const bool hay_nieve = aire_del_tiempo.snow > 0.0f || aire_del_tiempo.white > 0.01f;
  if ((gotas <= 0.0f && mojado < 0.02f && !hay_nieve && aire_del_tiempo.bolt_age < 0.0f) || oclusion_.Abierta() ||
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
    rain::FillAir(*reinterpret_cast<rain::Wet*>(l.bloque), aire_del_tiempo, lluvia_caida_);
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
  PaseClima pase;
  pase.cmd = cmd;
  pase.vp = vp;
  pase.vp_entera = vp_entera;
  pase.con_z = con_z;
  pase.escena = escena;
  pase.coches = coches;
  pase.aire = aire_del_tiempo;
  using Z = PaseClima::Z;
  using Mezcla = PaseClima::Mezcla;
  const bool dentro = camara_del_juego == 2;
  const bool hay_agua = con_z && mojado >= 0.02f;
  const bool hay_cristal = (gotas > 0.0f || aire_del_tiempo.snow > 0.0f) && escena &&
                           reinterpret_cast<const rain::Wet*>(l.bloque)->view[1] < 0.99f;  // nothing falls on it in a tunnel
  const uint32_t agua_ancho = (uint32_t(ancho) + 1) / 2, agua_alto = (uint32_t(alto) + 1) / 2;
  if (l.agua.viva && (l.agua.ancho != agua_ancho || l.agua.alto != agua_alto)) {
    DestruirImagen(l.agua);
  }
  const auto existe = [&](ImagenDk& imagen, DkImageFormat formato, uint32_t w, uint32_t h, const char* nombre) {
    return imagen.viva || CrearImagen(imagen, DkImageType_2D, formato, w, h, 1, 1, DkImageFlags_UsageRender, nombre);
  };
  const bool hay_hoyos = l.hoyos.viva;
  const bool hay_suelo = con_z && aire_del_tiempo.white > 0.01f && l.suelo.estado > 0;
  const bool con_celdas = (hay_agua || (dentro && hay_cristal)) &&
                          existe(l.celdas, DkImageFormat_RGBA8_Unorm, 128, 128, "rain: the drops' cells");
  const bool quiere_hoyos = (hay_agua && escena && con_celdas) || hay_suelo;
  const bool con_hoyos = quiere_hoyos &&
                         existe(l.hoyos, DkImageFormat_RGBA8_Unorm, 257, 257, "rain: where puddles and snow lie");
  const bool con_agua = hay_agua && escena && con_celdas && con_hoyos &&
                        existe(l.agua, DkImageFormat_RGBA8_Unorm, agua_ancho, agua_alto, "rain: water on the road");
  const auto leer = [&](uint32_t ranura, const ImagenDk& imagen) {
    dkCmdBufBindTexture(cmd, DkStage_Fragment, ranura, dkMakeTextureHandle(VistaDe(imagen, 0x688, 0x688), 0));
  };
  // What the layers read, each into its own image (aparte, llenar), and then the scene's targets again (a_la_escena).
  DkImageView vistas[5];
  const DkImageView* colores[4] = {};
  const auto aparte = [&] {
    DesactivarTiledCache(true);
    DkColorState sin_mezcla;
    dkColorStateDefaults(&sin_mezcla);
    DkColorWriteState todo;
    dkColorWriteStateDefaults(&todo);
    DkDepthStencilState sin_z;
    dkDepthStencilStateDefaults(&sin_z);
    sin_z.depthTestEnable = sin_z.depthWriteEnable = false;
    dkCmdBufBindColorState(cmd, &sin_mezcla);
    dkCmdBufBindColorWriteState(cmd, &todo);
    dkCmdBufBindDepthStencilState(cmd, &sin_z);
  };
  const auto llenar = [&](const ImagenDk& imagen, const DkShader& fs, float w, float h) {
    dkImageViewDefaults(&vistas[0], &imagen.imagen);
    colores[0] = &vistas[0];
    dkCmdBufBindRenderTargets(cmd, colores, 1, nullptr);
    const DkViewport todo_el = {0.0f, 0.0f, w, h, 0.0f, 1.0f};
    const DkScissor recorte = {0, 0, uint32_t(std::ceil(w)), uint32_t(std::ceil(h))};
    dkCmdBufSetViewports(cmd, 0, &todo_el, 1);
    dkCmdBufSetScissors(cmd, 0, &recorte, 1);
    const DkShader* shaders[2] = {&l.vs_entero, &fs};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  };
  const auto a_la_escena = [&] {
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
  };
  if (con_celdas || (con_hoyos && !hay_hoyos)) {
    aparte();
    if (con_hoyos && !hay_hoyos) {
      llenar(l.hoyos, l.fs_hoyos, 257.0f, 257.0f);
      if (con_agua) {
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
      }
    }
    if (con_celdas) {
      llenar(l.celdas, l.fs_celdas, 128.0f, 128.0f);
    }
    if (con_agua) {
      leer(4, l.hoyos);
      // The last frame's own picture has the blades in it.
      const bool con_espejo = l.espejo.viva && l.espejo_fotograma + 1 == fotograma_;
      if (con_espejo) {
        leer(0, l.espejo);
      }
      llenar(l.agua, l.fs_calzada, ancho * 0.5f, alto * 0.5f);
      if (con_espejo) {
        leer(0, *escena);
      }
    }
    dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    if (con_agua) {
      leer(3, l.agua);
    }
    if (con_celdas) {
      leer(5, l.celdas);
    }
    a_la_escena();
  }
  if (con_hoyos && hay_suelo) {
    leer(4, l.hoyos);
  }
  if (con_agua) {
    pase.Pintar(l.vs_entero, l.fs_agua, 3, Z::kNada, {rain::kRoadStencil | rain::kCarStencil, rain::kRoadStencil}, Mezcla::kSuma);
  }
  if (hay_suelo && con_hoyos) {
    PintarSuelo(pase);
  }
  if (aire_del_tiempo.bolt_age >= 0.0f && l.relampago.estado > 0) {
    PintarRayo(pase);
  }
  if (hay_agua && con_celdas && coches) {
    // The depth test leaves out the cabin around the camera (nearer than 1.3 m), or from outside the cars beyond 17 m.
    PaseClima cerca = pase;
    cerca.vp_entera.far = dentro ? 1.0f : 1.3f / 17.0f;
    cerca.Pintar(l.vs_entero, l.fs_coche, 3, dentro ? Z::kEscena : Z::kDetras, {rain::kCarStencil, 0, false}, Mezcla::kAlfa);
  }
  const uint32_t salpicaduras = con_z ? uint32_t(float(rain::kMaxSplashes) * gotas) : 0;
  if (salpicaduras) {
    pase.Pintar(l.vs_salpicadura, l.fs_salpicadura, salpicaduras * 4, Z::kEscena, {}, Mezcla::kAlfa);
  }
  if ((hay_agua || (con_z && aire_del_tiempo.white > 0.05f)) && coches) {
    pase.Pintar(l.vs_estela, l.fs_estela, coches * rain::kSprayPuffs * rain::kSprayVerts, Z::kEscena, {}, Mezcla::kAlfa, true);
  }
  const uint32_t rayas = uint32_t(float(rain::kMaxStreaks) * gotas);
  if (rayas) {
    pase.Pintar(l.vs_gota, l.fs_gota, rayas * 4, Z::kEscena, {}, Mezcla::kAlfa);
  }
  if (aire_del_tiempo.snow > 0.0f && l.copos.estado > 0) {
    PintarCopos(pase);
  }
  if (hay_cristal) {
    if (dentro && con_celdas) {
      if (con_agua && aire_del_tiempo.wiper_clock >= 0.0f && l.limpiaparabrisas.estado > 0 &&
          existe(l.espejo, DkImageFormat_RGBA8_Unorm, kMirrorWidth, kMirrorHeight, "rain: the scene without wipers")) {
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        leer(0, *color);
        aparte();
        llenar(l.espejo, l.fs_espejo, float(kMirrorWidth), float(kMirrorHeight));
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        leer(0, *escena);
        a_la_escena();
        l.espejo_fotograma = fotograma_;
      }
      pase.Pintar(l.vs_parabrisas, l.fs_parabrisas, 3, Z::kEscena, {}, Mezcla::kAlfa);
      // The blades go on over the hood and the body, which can be as near as the cabin. At rest too: they lie there.
      if (aire_del_tiempo.wiper_clock >= 0.0f && l.limpiaparabrisas.estado > 0) {
        pase.Pintar(l.vs_parabrisas, l.fs_escobillas, 3, Z::kDetras, {rain::kRoadStencil, rain::kRoadStencil}, Mezcla::kAlfa);
      }
    } else if (!dentro) {
      pase.Pintar(l.vs_lente, l.fs_lente, rain::kLensDrops * 4, Z::kNada, {}, Mezcla::kAlfa);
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
    REXLOG_INFO("[weather] first drawn at frame {}: {} streaks, {} splashes, {} cars, wet {:.2f}, game camera {}, last picture {}, "
                "camera {:.1f} {:.1f} {:.1f}, projection {:.3f} {:.3f}, near {:.3f}, air {:.3f} {:.3f} {:.3f}, {}x{}, {} samples",
                fotograma_, rayas, salpicaduras, coches, mojado, camara_del_juego, escena ? "yes" : "no", camara.position[0],
                camara.position[1], camara.position[2], camara.px, camara.py, camara.near_plane, aire[0], aire[1], aire[2],
                ancho, alto, color->muestras);
  }
}

}  // namespace fh1::nativo
