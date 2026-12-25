// FH1-nx: the rain's streaks (fh1_rain; the logic is in fh1_rain_core.h, the plan in docs/experimental.md). One draw of quads
// at the end of the scene pass, before the game resolves it: cars, walls and roofs hide the drops behind them through the
// scene's own depth, and the game's bloom, blur and grading treat them like the rest of the picture. The vertex shader makes
// them from gl_VertexID, so there are no buffers to fill; the CPU only writes the uniform block.
// The scene target holds the square root of the light (FH1's pixel shaders end in sqrt), so the streaks write that too.

#include <cstring>

#include <rex/logging.h>

#include "fh1_dk_compilador.h"
#include "fh1_dk_render.h"
#include "fh1_rain_core.h"

namespace {

constexpr const char* kRainVs = R"(#version 460
layout(std140, binding = 0) uniform Rain {
  vec4 right, up, forward;
  vec4 low, box;
  vec4 offset[4];
  vec4 streak[4];
  vec4 colour, lamps, half_screen;
} u;
layout(location = 0) out vec2 across;
layout(location = 1) flat out vec4 tint;

vec4 Clip(vec3 p) {
  float w = dot(u.forward.xyz, p);
  return vec4(dot(u.right.xyz, p), dot(u.up.xyz, p), w - u.forward.w, w);
}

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

constexpr const char* kRainFs = R"(#version 460
layout(location = 0) in vec2 across;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 colour;
void main() {
  colour = vec4(tint.rgb, tint.a * (1.0 - across.x * across.x) * smoothstep(1.0, 0.35, abs(across.y)));
}
)";

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersLluvia() {
  if (lluvia_shaders_ != 0) {
    return lluvia_shaders_ > 0;
  }
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado vs = compilador_.Compilar(true, kRainVs);
  const deko::Compilador::Resultado fs = compilador_.Compilar(false, kRainFs);
  if (!vs.ok || !fs.ok || !nucleo_.CargarShader(vs_lluvia_, vs.dksh, "rain (vertex)") ||
      !nucleo_.CargarShader(fs_lluvia_, fs.dksh, "rain (pixel)")) {
    REXLOG_ERROR("[rain] could not compile the shaders, no streaks: {} {}", vs.log, fs.log);
    lluvia_shaders_ = -1;
    return false;
  }
  REXLOG_INFO("[rain] shaders compiled in {:.1f} ms", double(deko::AhoraNs() - inicio) / 1e6);
  lluvia_shaders_ = 1;
  return true;
}

// The sky's draw in a screen-sized pass (Dibujar): this pass shows the outdoors, so it gets rain when it ends.
void RenderDk::AnotarCieloLluvia(const uint32_t* registros, const uint64_t claves[5], uint32_t pitch) {
  if (pitch != 1280 || !claves[0] || !claves[4] || !rain::g_shared.wanted.load(std::memory_order_relaxed) ||
      !CrearShadersLluvia()) {  // compiled with the setting on, not when the first shower starts
    return;
  }
  lluvia_registros_ = registros;
  lluvia_fotograma_ = fotograma_;
  std::copy(claves, claves + 5, lluvia_claves_);
}

// Copiar, before the first resolve after the sky: everything of the scene is drawn.
void RenderDk::DibujarLluvia() {
  const uint32_t* const registros = lluvia_registros_;
  lluvia_registros_ = nullptr;
  if (lluvia_fotograma_ != fotograma_) {
    return;
  }
  const float drops = rain::Drops(rain::g_shared.amount.load(std::memory_order_relaxed));
  const uint64_t ahora = deko::AhoraNs();
  rain::Camera camara;
  if (!rain::ReadCamera(registros + 0x4000, camara)) {
    if (!lluvia_camara_avisada_) {
      lluvia_camara_avisada_ = true;
      REXLOG_WARN("[rain] no camera in the scene's constants at frame {}: no streaks in frames like it", fotograma_);
    }
    return;
  }
  lluvia_caida_.Step(camara.position, double(ahora - lluvia_ns_) / 1e9);
  lluvia_ns_ = ahora;
  const uint32_t gotas = uint32_t(float(rain::kMaxStreaks) * drops);
  if (!gotas || oclusion_.Abierta()) {
    return;
  }
  if ((!g_.pase_valido || !std::equal(lluvia_claves_, lluvia_claves_ + 5, g_.pase)) &&
      !EmpezarPase(lluvia_claves_, 1280, nullptr, 0, nullptr, 0)) {
    return;
  }
  ImagenDk* const color = imagenes_pase_[0];
  if (!color || !imagenes_pase_[4]) {
    return;
  }
  const deko::Subida ubo = Reservar(sizeof(rain::Block), DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return;
  }
  const float ancho = float(color->H(1280)), alto = float(color->H(720));
  float aire[3];
  for (uint32_t c = 0; c < 3; ++c) {
    aire[c] = rain::g_shared.air[c].load(std::memory_order_relaxed);
  }
  const rain::Block bloque = rain::MakeBlock(camara, lluvia_caida_, aire, ancho, alto);
  std::memcpy(ubo.cpu, &bloque, sizeof(bloque));

  AntesDe3D(nullptr, 0, nullptr, 0, nullptr, 0);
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
  DkBlendState bs;
  dkBlendStateDefaults(&bs);
  dkBlendStateSetFactors(&bs, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_Zero, DkBlendFactor_One);
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = true;
  ds.depthWriteEnable = false;
  ds.depthCompareOp = DkCompareOp_Gequal;  // the scene's depth is 1 at the near plane
  ds.stencilTestEnable = false;
  // The scene's viewport: Direct3D 9's half pixel, and its depth range turned round.
  const DkViewport vp = {0.5f * color->escala, 0.5f * color->escala, ancho, alto, 1.0f, 0.0f};
  const DkScissor tijera = {0, 0, std::min(uint32_t(ancho), g_.pase_ancho), std::min(uint32_t(alto), g_.pase_alto)};
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewports(cmd, 0, &vp, 1);
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);
  dkCmdBufBindRasterizerState(cmd, &rs);
  dkCmdBufBindColorState(cmd, &cs);
  dkCmdBufBindColorWriteState(cmd, &cws);
  dkCmdBufBindBlendState(cmd, 0, &bs);
  dkCmdBufBindDepthStencilState(cmd, &ds);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
  dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  const DkShader* shaders[2] = {&vs_lluvia_, &fs_lluvia_};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, ubo.gpu, sizeof(rain::Block));
  dkCmdBufDraw(cmd, DkPrimitive_Quads, gotas * 4, 1, 0, 0);
  Escribio(*color, false);
  peligros_.RegistrarEscrituraNoCopia(color->serie);
  OlvidarEstado();
  if (!lluvia_anotada_) {
    lluvia_anotada_ = true;
    REXLOG_INFO("[rain] first streaks at frame {}: {} of {}, camera {:.1f} {:.1f} {:.1f}, projection {:.3f} {:.3f}, near "
                "{:.3f}, air {:.3f} {:.3f} {:.3f}, {}x{}, {} samples",
                fotograma_, gotas, rain::kMaxStreaks, camara.position[0], camara.position[1], camara.position[2], camara.px,
                camara.py, camara.near_plane, aire[0], aire[1], aire[2], ancho, alto, color->muestras);
  }
}

}  // namespace fh1::nativo
