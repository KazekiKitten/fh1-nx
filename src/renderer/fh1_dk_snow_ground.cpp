// FH1-nx: weather (fh1_weather): snow on the ground, the road and whatever faces up, drawn over the finished scene.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

constexpr const char* kGroundVs = R"(
layout(location = 0) out vec3 ray;
layout(location = 1) flat out vec3 air;
void main() {
  vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
  // Placed near the far end of the snow's reach: sky (depth 0) and farther land fail the test before the pixel shader runs.
  gl_Position = vec4(p, u.forward.w / 900.0, 1.0);
  ray = u.forward.xyz + p.x * u.ray_right.xyz + p.y * u.ray_up.xyz;
  air = sqrt(u.colour.rgb / 1.65);  // the sky's light, as the target holds it
}
)";

constexpr const char* kGroundFs = R"(
layout(location = 0) in vec3 ray;
layout(location = 1) flat in vec3 air;
layout(location = 0, index = 0) out vec4 snow_add;
layout(location = 0, index = 1) out vec4 snow_keep;
layout(binding = 1) uniform sampler2D depths;
layout(binding = 2) uniform usampler2D numbers;

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  float metres = u.forward.w / max(texelFetch(depths, pixel, 0).r, 1e-6);
  // Never coat the cabin around the camera in cockpit view.
  if (u.view.w != 0.0 && metres < 1.3) discard;

  float is_road = float((texelFetch(numbers, pixel, 0).r >> 6u) & 1u);
  vec3 p = ray * metres;
  vec3 cr = cross(dFdx(p), dFdy(p));
  float ny = abs(cr.y) * inversesqrt(max(dot(cr, cr), 1e-12));
  // Face the camera so undersides of overhangs and ceilings stay dry.
  if (dot(cr, ray) > 0.0 ? cr.y > 0.0 : cr.y < 0.0) ny = 0.0;

  // At distance, pixel-quad derivatives cross edges and flicker; lean on a steady average slope instead.
  float up = mix(ny, mix(0.62, 0.92, is_road), clamp((metres - 45.0) * (1.0 / 85.0), 0.0, 1.0));
  float cover = WHITE * clamp((up - 0.28) * 2.0, 0.0, 1.0) * Clear(metres);
  if (u.cover.w != 0.0) cover *= 1.0 - RoofSmooth(p.xz);

  // Periodic over 64 m (matching u.world.xz and u.wind.zw) so scrolling never seams.
  vec2 at = p.xz + u.world.xz;
  vec2 q = at * (6.2831853 / 64.0);
  float drift = sin(q.x * 2.0 + 1.7 * sin(q.y * 3.0)) * sin(q.y * 2.0 + 1.3 * sin(q.x * 3.0 + 1.0));
  // The road is grey slush with thin and thick places, blotches rather than bands from any side.
  float slush = 0.5 + 0.5 * sin(q.x * 11.0 + q.y * 6.0 + 3.0 * drift) * sin(q.y * 13.0 - q.x * 7.0 + 2.0 * drift);
  float c = cover * mix(0.86 + 0.09 * drift, 0.34 + 0.14 * drift + 0.24 * slush, is_road);

  // Gale: loose snow veils snaking along the wind (integer wavevectors keep the 64 m period exact).
  float veil = 0.0;
  if (GALE > 0.01) {
    vec2 blow = (at - u.wind.zw) * (6.2831853 / 64.0);
    float s = sin(-blow.x * 3.0 + blow.y * 7.0 + 1.4 * sin(blow.x * 2.0 + blow.y));
    veil = GALE * clamp((s - 0.35) * 1.8, 0.0, 1.0) * mix(0.22, 0.65, is_road) * cover *
           clamp((140.0 - metres) * (1.0 / 120.0), 0.0, 1.0);
  }
  c = min(c + veil * 0.5, 0.94);

  // Snow is a little darker than the sky it lies under, bluer in its hollows, dirty on the road.
  float shade = mix(0.77 + 0.05 * drift, 0.62 + 0.10 * slush + 0.12 * veil, is_road);
  vec3 snow = air * (shade + vec3(-0.035, -0.012, 0.02) * (0.6 - 0.6 * drift));
  snow_add = vec4(snow * c, 0.0);
  snow_keep = vec4(vec3(1.0 - c), 1.0);
}
)";

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersSuelo() {
  LluviaDk& l = lluvia_;
  const ParteClima partes[] = {
      {&l.vs_suelo, true, {kCommon, kGroundVs}},
      {&l.fs_suelo, false, {kCommon, kGroundFs}},
  };
  return CompilarClima(l.suelo, partes, "snow");
}

void RenderDk::PintarSuelo(const PaseClima& pase) {
  LluviaDk& l = lluvia_;
  pase.Pintar(l.vs_suelo, l.fs_suelo, 3, PaseClima::Z::kDetras, {rain::kCarStencil, 0, true}, PaseClima::Mezcla::kDoble);
}

}  // namespace fh1::nativo
