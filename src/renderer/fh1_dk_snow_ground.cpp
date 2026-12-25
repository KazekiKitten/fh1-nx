// FH1-nx: weather (fh1_weather): snow on the ground, the road and whatever faces up, drawn over the finished scene.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

constexpr const char* kGroundVs = R"(
layout(location = 0) out vec3 ray;
void main() {
  vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
  // Placed near the far end of the snow's reach: sky (depth 0) and farther land fail the test before the pixel shader runs.
  gl_Position = vec4(p, u.forward.w / 900.0, 1.0);
  ray = u.forward.xyz + p.x * u.ray_right.xyz + p.y * u.ray_up.xyz;
}
)";

constexpr const char* kGroundFs = R"(
layout(location = 0) in vec3 ray;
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
  if (u.cover.w != 0.0) cover *= 1.0 - Roof(p.xz);

  // Periodic over 64 m (matching u.world.xz and u.wind.zw) so scrolling never seams.
  vec2 at = p.xz + u.world.xz;
  vec2 q = at * (6.2831853 / 64.0);
  float drift = sin(q.x * 2.0 + sin(q.y * 2.0));
  // Long wavy worn asphalt patches so lanes stay readable at speed while the road clearly reads as wintry.
  float worn = clamp(sin(q.x * 5.0 + q.y * 7.0 + drift * 1.5) * 0.75 + drift * 0.4 + 0.45, 0.0, 1.0);
  float c = cover * mix(0.92 + 0.08 * drift, mix(0.14, 0.80, worn), is_road);

  // Gale: loose snow veils snaking along the wind (integer wavevectors keep the 64 m period exact).
  float veil = 0.0;
  if (GALE > 0.01) {
    vec2 blow = (at - u.wind.zw) * (6.2831853 / 64.0);
    float s = sin(-blow.x * 3.0 + blow.y * 7.0 + 1.4 * sin(blow.x * 2.0 + blow.y));
    veil = GALE * clamp((s - 0.35) * 1.8, 0.0, 1.0) * mix(0.22, 0.65, is_road) * cover *
           clamp((140.0 - metres) * (1.0 / 120.0), 0.0, 1.0);
  }
  c = min(c + veil * 0.5, 0.97);

  // u.colour.rgb is 1.65x the overcast sky; fresh snow returns ~80% of it, cooler in hollows, greyer on road.
  float hollow = clamp(0.35 - 0.5 * drift, 0.0, 1.0);
  vec3 tint = mix(vec3(1.0, 1.02, 1.08), vec3(0.76, 0.86, 1.06), hollow * (1.0 - is_road));
  float lum = mix(0.49, mix(0.24, 0.42, worn), is_road);
  lum = mix(lum, 0.53, veil);

  // Target stores sqrt(linear light). Keep less red/green than blue on land so grass and autumn trees turn wintry.
  vec3 k0 = mix(vec3(0.18, 0.14, 0.30), mix(vec3(0.84, 0.83, 0.86), vec3(0.36, 0.35, 0.42), worn), is_road);
  vec3 keep = mix(vec3(1.0), k0, c);
  vec3 add = sqrt(max(u.colour.rgb * tint * lum, vec3(0.0))) * (vec3(1.0) - keep);

  snow_add = vec4(add, 0.0);
  snow_keep = vec4(keep, 1.0);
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
