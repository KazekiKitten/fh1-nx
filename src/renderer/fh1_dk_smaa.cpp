// FH1-nx - SMAA 1x on the output (fh1_antialiasing = "smaa"), ported from renut_nx_ultimate_base's render/smaa.cpp
// (2026-11-18). SMAA is Jimenez, Echevarria, Masia, Navarro and Gutierrez's (thirdparty/smaa, MIT licence): three
// full-screen passes over the finished frame, read from the output pass's source and written to a separate image, which
// the output pass (gamma ramp) then reads instead:
//   1. luma edge detection        source colour           -> edges (RG8)
//   2. blending weights           edges, area, search     -> weights (RGBA8)
//   3. neighbourhood blending     source colour, weights  -> the smoothed frame (RGBA8)
// The medium preset like the base's (threshold 0.1, 8 search steps, no diagonal or corner handling). Unlike the base,
// which smooths the scene before the HUD, this runs on the whole frame as the output pass sees it (HUD included): the
// HUD's edges are smoothed too, text a little.
// The reference source is the GLSL the file fh1_dk_smaa_fuente.inc holds (tools/smaa_a_glsl.py: SMAA.hlsl without its
// comments), compiled with uam at the first use under the macro prelude below. The point samples of the reference are
// texel loads clamped to the image (as the base's), its linear ones the bilinear clamp sampler 0.
// The base's depth mask (2026-11-18, after the first console run put the three passes at several ms a frame): pass 1 also
// writes a copy of the colour (the smoothed frame's starting point) and a depth, 1 where the pixel has an edge, 0.5
// where it has none but the blend can still change it (the right or bottom neighbour's left or top edge), 0 elsewhere;
// passes 2 and 3 test it (LESS, at 0.75 and 0.25: pass 2 only where there is an edge, pass 3 where there is an edge or
// one next to it), so they shade few pixels. The weights target is cleared first (pass 3 reads the weights of the
// pixels around it). fh1_smaa_mascara = false runs passes 2 and 3 over every pixel.

#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "../../thirdparty/smaa/AreaTex.h"
#include "../../thirdparty/smaa/SearchTex.h"
#include "fh1_dk_compilador.h"
#include "fh1_dk_render.h"

REXCVAR_DEFINE_BOOL(fh1_smaa_mascara, true, "FH1",
                    "SMAA: las pasadas de pesos y de mezcla solo dibujan los pixeles con borde o junto a uno (mascara de "
                    "profundidad de reNut). false: todos los pixeles")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

constexpr const char* kSmaaPrelude = R"(#version 460
layout(binding = 0) uniform sampler2D tex0;  // pass 1: colour; 2: edges; 3: colour
layout(binding = 1) uniform sampler2D tex1;  // pass 2: the area texture; 3: the weights
layout(binding = 2) uniform sampler2D tex2;  // pass 2: the search texture
layout(std140, binding = 0) uniform Smaa {
  vec4 metrics;  // 1 / width, 1 / height, width, height
} smaa;
layout(location = 0) out vec4 salida;

#define SMAA_RT_METRICS smaa.metrics
#define SMAA_CUSTOM_SL 1
#define SMAA_PRESET_MEDIUM 1

vec4 SmaaCargar(sampler2D tex, vec2 coord) {
  ivec2 tam = ivec2(SMAA_RT_METRICS.zw);
  return texelFetch(tex, clamp(ivec2(floor(coord * SMAA_RT_METRICS.zw)), ivec2(0), tam - 1), 0);
}
#define SMAATexture2D(tex) sampler2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroPoint(tex, coord) SmaaCargar(tex, coord)
#define SMAASampleLevelZeroOffset(tex, coord, offset) textureLodOffset(tex, coord, 0.0, offset)
#define SMAASample(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASamplePoint(tex, coord) SmaaCargar(tex, coord)
#define SMAASampleOffset(tex, coord, offset) textureLodOffset(tex, coord, 0.0, offset)
#define SMAA_FLATTEN
#define SMAA_BRANCH
#define lerp(a, b, t) mix(a, b, t)
#define saturate(a) clamp(a, 0.0, 1.0)
#define mad(a, b, c) ((a) * (b) + (c))
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define int3 ivec3
#define int4 ivec4
#define bool2 bvec2
#define bool3 bvec3
#define bool4 bvec4
)";

// The reference text (thirdparty/smaa/SMAA.hlsl without its comments), after the prelude's macros.
constexpr const char* kSmaaFuente =
#include "fh1_dk_smaa_fuente.inc"
    ;

// Pass 1: SMAALumaEdgeDetectionPS's arithmetic without its discard (0 where it would discard), the colour copied to the
// second target and the mask in the depth.
constexpr const char* kSmaaBordes = R"(
#if SMAA_MASCARA
layout(location = 1) out vec4 copia;
#endif
void main() {
  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;
  vec4 offset[3];
  SMAAEdgeDetectionVS(uv, offset);
  vec2 umbral = vec2(SMAA_THRESHOLD);
  vec3 pesos = vec3(0.2126, 0.7152, 0.0722);
  vec4 color = SMAASamplePoint(tex0, uv);
#if SMAA_MASCARA
  copia = color;
#endif
  float L = dot(color.rgb, pesos);
  float Lizq = dot(SMAASamplePoint(tex0, offset[0].xy).rgb, pesos);
  float Larr = dot(SMAASamplePoint(tex0, offset[0].zw).rgb, pesos);
  vec4 delta;
  delta.xy = abs(L - vec2(Lizq, Larr));
  vec2 bordes = step(umbral, delta.xy);
#if SMAA_MASCARA
  float Lder = dot(SMAASamplePoint(tex0, offset[1].xy).rgb, pesos);
  float Labj = dot(SMAASamplePoint(tex0, offset[1].zw).rgb, pesos);
  delta.zw = abs(L - vec2(Lder, Labj));
  bool vecino = dot(step(umbral, delta.zw), vec2(1.0)) != 0.0;
#endif
  if (dot(bordes, vec2(1.0)) != 0.0) {
#if !SMAA_MASCARA
    float Lder = dot(SMAASamplePoint(tex0, offset[1].xy).rgb, pesos);
    float Labj = dot(SMAASamplePoint(tex0, offset[1].zw).rgb, pesos);
    delta.zw = abs(L - vec2(Lder, Labj));
#endif
    vec2 delta_max = max(delta.xy, delta.zw);
    float Lizqizq = dot(SMAASamplePoint(tex0, offset[2].xy).rgb, pesos);
    float Larrarr = dot(SMAASamplePoint(tex0, offset[2].zw).rgb, pesos);
    delta.zw = abs(vec2(Lizq, Larr) - vec2(Lizqizq, Larrarr));
    delta_max = max(delta_max, delta.zw);
    float delta_final = max(delta_max.x, delta_max.y);
    bordes *= step(delta_final, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);
  }
  salida = vec4(bordes, 0.0, 0.0);
#if SMAA_MASCARA
  bool borde = dot(bordes, vec2(1.0)) != 0.0;
  gl_FragDepth = borde ? 1.0 : (vecino ? 0.5 : 0.0);
#endif
}
)";

// Pass 2: the blending weights.
constexpr const char* kSmaaPesos = R"(
layout(early_fragment_tests) in;
void main() {
  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;
  vec2 pixcoord;
  vec4 offset[3];
  SMAABlendingWeightCalculationVS(uv, pixcoord, offset);
  salida = SMAABlendingWeightCalculationPS(uv, pixcoord, offset, tex0, tex1, tex2, vec4(0.0));
}
)";

// Pass 3: neighbourhood blending.
constexpr const char* kSmaaMezcla = R"(
layout(early_fragment_tests) in;
void main() {
  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;
  vec4 offset;
  SMAANeighborhoodBlendingVS(uv, offset);
  salida = SMAANeighborhoodBlendingPS(uv, offset, tex0, tex1);
}
)";

constexpr const char* kSmaaPases[3] = {kSmaaBordes, kSmaaPesos, kSmaaMezcla};
constexpr const char* kSmaaNombres[3] = {"SMAA edges", "SMAA weights", "SMAA blend"};

}  // namespace

namespace fh1::nativo {

// The shaders of the three passes, compiled once (the DKSH cache keeps them between runs).
bool RenderDk::CrearShadersSmaa() {
  if (smaa_shaders_valido_) {
    return true;
  }
  if (smaa_fallo_) {
    return false;
  }
  const uint64_t inicio = deko::AhoraNs();
  for (int i = 0; i < 3; ++i) {
    std::string glsl = std::string(kSmaaPrelude) + kSmaaFuente + kSmaaPases[i];
    // fh1_smaa_mascara: pass 1 with the colour copy and the mask's depth, or only the edges.
    glsl.insert(glsl.find('\n') + 1, REXCVAR_GET(fh1_smaa_mascara) ? "#define SMAA_MASCARA 1\n" : "#define SMAA_MASCARA 0\n");
    const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
    if (!r.ok || !nucleo_.CargarShader(fs_smaa_[i], r.dksh, kSmaaNombres[i])) {
      REXLOG_ERROR("[deko3d] could not compile {} ({}): SMAA off: {}", kSmaaNombres[i], i, r.log);
      smaa_fallo_ = true;
      return false;
    }
  }
  REXLOG_INFO("[deko3d] SMAA: the three shaders compiled in {:.1f} ms", double(deko::AhoraNs() - inicio) / 1e6);
  smaa_shaders_valido_ = true;
  return true;
}

// The images, made at the size of the first frame it runs on (a frame of another size is left unsmoothed).
bool RenderDk::CrearImagenesSmaa(uint32_t ancho, uint32_t alto) {
  const uint32_t destino = DkImageFlags_UsageRender;
  if (!CrearImagen(smaa_area_, DkImageType_2D, DkImageFormat_RG8_Unorm, AREATEX_WIDTH, AREATEX_HEIGHT, 1, 1, 0,
                   "SMAA area texture") ||
      !CrearImagen(smaa_busqueda_, DkImageType_2D, DkImageFormat_R8_Unorm, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, 1, 0,
                   "SMAA search texture") ||
      !CrearImagen(smaa_bordes_, DkImageType_2D, DkImageFormat_RG8_Unorm, ancho, alto, 1, 1, destino, "SMAA edges") ||
      !CrearImagen(smaa_pesos_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ancho, alto, 1, 1, destino, "SMAA weights") ||
      !CrearImagen(smaa_salida_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ancho, alto, 1, 1, destino, "SMAA output") ||
      !CrearImagen(smaa_profundidad_, DkImageType_2D, DkImageFormat_Z24S8, ancho, alto, 1, 1, destino, "SMAA mask")) {
    return false;
  }
  smaa_ancho_ = ancho;
  smaa_alto_ = alto;
  smaa_subir_ = true;
  REXLOG_INFO("[deko3d] SMAA: targets of {}x{} made", ancho, alto);
  return true;
}

// Smooths `origen` (ancho x alto) into smaa_salida_ and returns it in `resultado`; false leaves it untouched.
bool RenderDk::AplicarSmaa(const ImagenDk& origen, uint32_t ancho, uint32_t alto, const ImagenDk*& resultado) {
  if (!CrearShadersSmaa()) {
    return false;
  }
  if (smaa_salida_.viva && (ancho != smaa_ancho_ || alto != smaa_alto_)) {
    // Dynamic resolution: the frame's size changed. The images go (freed when the GPU is done with them) and are made
    // again at the new size.
    for (ImagenDk* imagen : {&smaa_area_, &smaa_busqueda_, &smaa_bordes_, &smaa_pesos_, &smaa_salida_, &smaa_profundidad_}) {
      DestruirImagen(*imagen);
    }
    smaa_ancho_ = 0;
    smaa_alto_ = 0;
  }
  if (!smaa_salida_.viva) {
    if (smaa_ancho_ || !CrearImagenesSmaa(ancho, alto)) {
      smaa_fallo_ = true;  // shortcut: a failed creation is not retried
      return false;
    }
  }
  if (ancho != smaa_ancho_ || alto != smaa_alto_) {
    if (!smaa_tamano_avisado_) {
      smaa_tamano_avisado_ = true;
      REXLOG_WARN("[deko3d] SMAA: a frame of {}x{} (targets {}x{}): left unsmoothed", ancho, alto, smaa_ancho_,
                  smaa_alto_);
    }
    return false;
  }
  if (smaa_subir_) {
    const deko::Subida area = Reservar(AREATEX_SIZE, 256);
    const deko::Subida busqueda = Reservar(SEARCHTEX_SIZE, 256);
    if (!area || !busqueda) {
      return false;
    }
    std::memcpy(area.cpu, areaTexBytes, AREATEX_SIZE);
    std::memcpy(busqueda.cpu, searchTexBytes, SEARCHTEX_SIZE);
    DkImageView vista_area, vista_busqueda;
    dkImageViewDefaults(&vista_area, &smaa_area_.imagen);
    dkImageViewDefaults(&vista_busqueda, &smaa_busqueda_.imagen);
    const DkCopyBuf desde_area = {area.gpu, AREATEX_PITCH, AREATEX_SIZE};
    const DkCopyBuf desde_busqueda = {busqueda.gpu, SEARCHTEX_PITCH, SEARCHTEX_SIZE};
    const DkImageRect rect_area = {0, 0, 0, AREATEX_WIDTH, AREATEX_HEIGHT, 1};
    const DkImageRect rect_busqueda = {0, 0, 0, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1};
    dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &desde_area, &vista_area, &rect_area, 0);
    dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &desde_busqueda, &vista_busqueda, &rect_busqueda, 0);
    smaa_subir_ = false;
  }
  const deko::Subida ubo = Reservar(256, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const float metricas[4] = {1.0f / float(ancho), 1.0f / float(alto), float(ancho), float(alto)};
  std::memcpy(ubo.cpu, metricas, sizeof(metricas));

  const uint32_t v_origen = VistaDe(origen, 0x688, 0x688);
  const uint32_t v_area = VistaDe(smaa_area_, 0x688, 0x688);
  const uint32_t v_busqueda = VistaDe(smaa_busqueda_, 0x688, 0x688);
  const uint32_t v_bordes = VistaDe(smaa_bordes_, 0x688, 0x688);
  const uint32_t v_pesos = VistaDe(smaa_pesos_, 0x688, 0x688);

  static const bool mascara = REXCVAR_GET(fh1_smaa_mascara);
  MarcarGpu(kGpuSmaa);
  DkCmdBuf cmd = nucleo_.comandos();
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  const DkScissor tijera = {0, 0, ancho, alto};
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  DkColorState cs;
  dkColorStateDefaults(&cs);
  DkColorWriteState cws;
  dkColorWriteStateDefaults(&cws);
  DkImageView vista_z;
  dkImageViewDefaults(&vista_z, &smaa_profundidad_.imagen);

  // One pass: up to two targets written by fs_smaa_[n] from up to three textures, over the whole frame, with the mask's
  // depth state: 0 none, 1 writes the depth (pass 1: the shader sets it), 2 tests it LESS against `z` (the viewport's
  // near and far, so every fragment has that depth). Each waits for the one before it (and its ZCULL data).
  auto pasar = [&](ImagenDk& destino, ImagenDk* destino2, int n, uint32_t t0, uint32_t t1, uint32_t t2, int modo_z,
                   float z) {
    dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Zcull);
    // A profiled frame (fh1_dk_perfil_gpu_s): the pass timed whole, after the GPU has finished everything before it.
    const bool marcar = perfilando_ && perfil_marcas_.size() < kMarcasPerfil;
    const DkGpuAddr marca = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
    if (marcar) {
      dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
      dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca);
    }
    DkImageView vista, vista2;
    dkImageViewDefaults(&vista, &destino.imagen);
    const DkImageView* colores[2] = {&vista, nullptr};
    uint32_t cuantos = 1;
    if (destino2) {
      dkImageViewDefaults(&vista2, &destino2->imagen);
      colores[cuantos++] = &vista2;
    }
    dkCmdBufBindRenderTargets(cmd, colores, cuantos, modo_z ? &vista_z : nullptr);
    FijarMuestras(1);
    const DkViewport vp = {0.0f, 0.0f, float(ancho), float(alto), z, z};
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = modo_z != 0;
    ds.depthWriteEnable = modo_z == 1;
    ds.depthCompareOp = modo_z == 1 ? DkCompareOp_Always : DkCompareOp_Less;
    ds.stencilTestEnable = false;
    dkCmdBufBindRasterizerState(cmd, &rs);
    dkCmdBufBindColorState(cmd, &cs);
    dkCmdBufBindColorWriteState(cmd, &cws);
    dkCmdBufBindDepthStencilState(cmd, &ds);
    dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
    const DkShader* shaders[2] = {&vs_salida_, &fs_smaa_[n]};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 256);
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(t0, 0));
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(t1, 0));
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 2, dkMakeTextureHandle(t2, 0));
    if (n == 1 && mascara) {
      // Pass 3 reads the weights of the pixels around the ones it shades: those pass 2 skips must be 0.
      dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);  // the scissor is the whole target
    }
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    if (marcar) {
      dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca + 16);
      MarcaPerfil m{};
      m.categoria = kGpuSmaa;
      m.ancho = ancho;
      m.alto = alto;
      m.smaa = uint32_t(n) + 1;
      perfil_marcas_.push_back(m);
      perfil_trabajo_ = trabajo_;
    }
  };
  pasar(smaa_bordes_, mascara ? &smaa_salida_ : nullptr, 0, v_origen, v_origen, v_origen, mascara ? 1 : 0, 0.0f);
  pasar(smaa_pesos_, nullptr, 1, v_bordes, v_area, v_busqueda, mascara ? 2 : 0, 0.75f);
  pasar(smaa_salida_, nullptr, 2, v_origen, v_pesos, v_pesos, mascara ? 2 : 0, 0.25f);
  dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Zcull);
  OlvidarEstado();
  MarcarGpu(kGpuOtros);  // the output pass
  resultado = &smaa_salida_;
  return true;
}

}  // namespace fh1::nativo
