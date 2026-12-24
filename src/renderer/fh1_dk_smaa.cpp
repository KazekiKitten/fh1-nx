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
REXCVAR_DEFINE_BOOL(fh1_smaa_copia_en_bordes, true, "FH1",
                    "SMAA: la pasada de bordes copia el color (SMAA_COPIA 1) y la de mezcla lee la copia. false = sin "
                    "copia: la pasada de mezcla lee el color original y aplica la rampa directamente (1:1 directo)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DECLARE(bool, fh1_dk_compresion_color);
REXCVAR_DECLARE(bool, fh1_dk_compresion_profundidad);

namespace {

constexpr const char* kSmaaPrelude = R"(#version 460
layout(binding = 0) uniform sampler2D tex0;  // pass 1: colour; 2: edges; 3: colour
layout(binding = 1) uniform sampler2D tex1;  // pass 2: the area texture; 3: the weights
layout(binding = 2) uniform sampler2D tex2;  // pass 2: the search texture
layout(binding = 3) uniform sampler2D tex3;  // optional 256x1 RGBA8 gamma ramp LUT (avoids Maxwell UBO LDC serialization)
layout(std140, binding = 0) uniform Smaa {
  vec4 metrics;        // 1 / width_in, 1 / height_in, width_in, height_in
  vec4 salida_params;  // 1 / width_out, 1 / height_out, nitidez, saturacion
} smaa;
layout(location = 0) out vec4 salida;

#if SMAA_RAMPA
vec4 SmaaAplicarRampa(vec4 col) {
  ivec3 i = ivec3(clamp(col.rgb, 0.0, 1.0) * 255.0 + 0.5);
  vec4 c = vec4(texelFetch(tex3, ivec2(i.r, 0), 0).r,
                texelFetch(tex3, ivec2(i.g, 0), 0).g,
                texelFetch(tex3, ivec2(i.b, 0), 0).b, 1.0);
#ifdef SMAA_SATURACION  // the LIGHTING page's saturation, after the table as in kFsRampa
  c.rgb = mix(vec3(dot(c.rgb, vec3(0.2126, 0.7152, 0.0722))), c.rgb, smaa.salida_params.w);
#endif
  return c;
}
#endif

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

// Pass 1: SMAALumaEdgeDetectionPS's arithmetic without its discard (0 where it would discard), optional colour copy to
// the second target (SMAA_COPIA) and the mask in the depth. Uses integer texel coordinates directly.
constexpr const char* kSmaaBordes = R"(
#if SMAA_MASCARA && SMAA_COPIA
layout(location = 1) out vec4 copia;
#endif
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy);
  ivec2 lim = ivec2(SMAA_RT_METRICS.zw) - ivec2(1);
  vec2 umbral = vec2(SMAA_THRESHOLD);
  vec3 pesos = vec3(0.2126, 0.7152, 0.0722);
  vec4 color = texelFetch(tex0, p, 0);
#if SMAA_MASCARA && SMAA_COPIA
#if SMAA_RAMPA
  copia = SmaaAplicarRampa(color);
#else
  copia = vec4(color.rgb, 1.0);
#endif
#endif
  float L = dot(color.rgb, pesos);
  vec4 delta;
#if SMAA_MASCARA && SMAA_COPIA
  // Port 519 (sasrt_gpu_smaa_quad_edges): in-quad neighbour steps via dFdxFine/dFdyFine(L) before any branch
  // (bit-identical to fetching both neighbours on each axis; dFdyFine is usable since the uam fork stopped
  // multiplying it by the all-zero FB_WPOS_Y_TRANSFORM constant: it yields L(y+1)-L(y) per quad column).
  float paso_x = dFdxFine(L);
  bool impar_x = (p.x & 1) != 0;
  float paso_y = dFdyFine(L);
  bool impar_y = (p.y & 1) != 0;
  float Lx = dot(texelFetch(tex0, ivec2(impar_x ? min(p.x + 1, lim.x) : max(p.x - 1, 0), p.y), 0).rgb, pesos);
  float Ly = dot(texelFetch(tex0, ivec2(p.x, impar_y ? min(p.y + 1, lim.y) : max(p.y - 1, 0)), 0).rgb, pesos);
  float fuera_x = abs(L - Lx);
  float fuera_y = abs(L - Ly);
  delta.x = impar_x ? abs(paso_x) : fuera_x;
  delta.z = impar_x ? fuera_x : abs(paso_x);
  delta.y = impar_y ? abs(paso_y) : fuera_y;
  delta.w = impar_y ? fuera_y : abs(paso_y);
  vec2 bordes = step(umbral, delta.xy);
  bool vecino = dot(step(umbral, delta.zw), vec2(1.0)) != 0.0;
#else
  float Lizq = dot(texelFetch(tex0, ivec2(max(p.x - 1, 0), p.y), 0).rgb, pesos);
  float Larr = dot(texelFetch(tex0, ivec2(p.x, max(p.y - 1, 0)), 0).rgb, pesos);
  delta.xy = abs(L - vec2(Lizq, Larr));
  vec2 bordes = step(umbral, delta.xy);
#endif
  if (dot(bordes, vec2(1.0)) != 0.0) {
#if SMAA_MASCARA && SMAA_COPIA
    float Lizq = impar_x ? (L - paso_x) : Lx;
    float Larr = impar_y ? (L - paso_y) : Ly;
#else
    float Lder = dot(texelFetch(tex0, ivec2(min(p.x + 1, lim.x), p.y), 0).rgb, pesos);
    float Labj = dot(texelFetch(tex0, ivec2(p.x, min(p.y + 1, lim.y)), 0).rgb, pesos);
    delta.zw = abs(L - vec2(Lder, Labj));
#endif
    vec2 delta_max = max(delta.xy, delta.zw);
    float Lizqizq = dot(texelFetch(tex0, ivec2(max(p.x - 2, 0), p.y), 0).rgb, pesos);
    float Larrarr = dot(texelFetch(tex0, ivec2(p.x, max(p.y - 2, 0)), 0).rgb, pesos);
    delta.zw = abs(vec2(Lizq, Larr) - vec2(Lizqizq, Larrarr));
    delta_max = max(delta_max, delta.zw);
    float delta_final = max(delta_max.x, delta_max.y);
    bordes *= step(delta_final, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);
  }
  salida = vec4(bordes, 0.0, 0.0);
#if SMAA_MASCARA
  bool borde = dot(bordes, vec2(1.0)) != 0.0;
#if SMAA_COPIA
  gl_FragDepth = borde ? 1.0 : (vecino ? 0.5 : 0.0);
#else
  gl_FragDepth = borde ? 1.0 : 0.0;
#endif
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

// Pass 3 (exact 1:1): neighbourhood blending (with optional inline gamma ramp for direct-to-output fusion).
constexpr const char* kSmaaMezcla = R"(
layout(early_fragment_tests) in;
void main() {
  vec2 uv = gl_FragCoord.xy * SMAA_RT_METRICS.xy;
  vec4 offset;
  SMAANeighborhoodBlendingVS(uv, offset);
#if SMAA_RAMPA
  salida = SmaaAplicarRampa(SMAANeighborhoodBlendingPS(uv, offset, tex0, tex1));
#else
  salida = vec4(SMAANeighborhoodBlendingPS(uv, offset, tex0, tex1).rgb, 1.0);
#endif
}
)";

// Pass 3 (dynamic resolution fused upscale -> salida, and 1:1 no-copy mode when fh1_smaa_copia_en_bordes = false):
// blends SMAA edges directly from the source into output resolution in one bilinear generation, applies the same
// 5-tap clamped sharpen on non-edge pixels when SMAA_NITIDEZ is enabled, and fuses the gamma ramp inline (SMAA_RAMPA)
// once per output pixel instead of once in pass 1 and again in pass 3.
// Byte-exactness at 1:1 (salida_params.xy == SMAA_RT_METRICS.xy, SMAA_NITIDEZ == 0):
//   - Pass 1 (SMAA_COPIA 0) emits identical RG8 edges and sets Z16=1.0 on edge pixels (0.0 elsewhere); pass 2's
//     depth test (0.75 < Z16) therefore shades the exact same edge pixels and leaves non-edge weights cleared to 0.
//   - Pass 3 computes the identical `a` vector as SMAANeighborhoodBlendingPS (offsets (1,0) and (0,1) for a.x/a.y,
//     center (0,0) for a.wz), takes the exact same dot(a, 1) < 1e-5 early-out to sample the exact pixel center of
//     tex0, and applies the identical RGBA8_Unorm LUT ramp once (round((k/255)*255) == k for every 8-bit output k).
constexpr const char* kSmaaMezclaDr = R"(
void main() {
  vec2 uv = gl_FragCoord.xy * smaa.salida_params.xy;
  vec4 a;
  a.x = textureLodOffset(tex1, uv, 0.0, ivec2(1, 0)).a;
  a.y = textureLodOffset(tex1, uv, 0.0, ivec2(0, 1)).g;
  a.wz = textureLod(tex1, uv, 0.0).xz;
  vec4 col;
  if (dot(a, vec4(1.0)) < 1e-5) {
#if SMAA_NITIDEZ
    vec3 c0 = textureLod(tex0, uv, 0.0).rgb;
    vec3 n = textureLodOffset(tex0, uv, 0.0, ivec2(0, -1)).rgb;
    vec3 s = textureLodOffset(tex0, uv, 0.0, ivec2(0, 1)).rgb;
    vec3 e = textureLodOffset(tex0, uv, 0.0, ivec2(1, 0)).rgb;
    vec3 w = textureLodOffset(tex0, uv, 0.0, ivec2(-1, 0)).rgb;
    vec3 mn = min(c0, min(min(n, s), min(e, w)));
    vec3 mx = max(c0, max(max(n, s), max(e, w)));
    col = vec4(clamp(c0 + smaa.salida_params.z * (c0 - 0.25 * (n + s + e + w)), mn, mx), 1.0);
#else
    col = vec4(textureLod(tex0, uv, 0.0).rgb, 1.0);
#endif
  } else {
    bool h = max(a.x, a.z) > max(a.y, a.w);
    vec4 blendingOffset = vec4(0.0, a.y, 0.0, a.w);
    vec2 blendingWeight = a.yw;
    SMAAMovc(bvec4(h, h, h, h), blendingOffset, vec4(a.x, 0.0, a.z, 0.0));
    SMAAMovc(bvec2(h, h), blendingWeight, a.xz);
    blendingWeight /= dot(blendingWeight, vec2(1.0));
    vec4 blendingCoord = mad(blendingOffset, vec4(SMAA_RT_METRICS.xy, -SMAA_RT_METRICS.xy), uv.xyxy);
    vec3 c0 = blendingWeight.x * textureLod(tex0, blendingCoord.xy, 0.0).rgb +
              blendingWeight.y * textureLod(tex0, blendingCoord.zw, 0.0).rgb;
    col = vec4(c0, 1.0);
  }
#if SMAA_RAMPA
  salida = SmaaAplicarRampa(col);
#else
  salida = col;
#endif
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
    glsl.insert(glsl.find('\n') + 1,
                std::string(REXCVAR_GET(fh1_smaa_mascara) ? "#define SMAA_MASCARA 1\n" : "#define SMAA_MASCARA 0\n") +
                    "#define SMAA_COPIA 1\n#define SMAA_RAMPA 0\n");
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

bool RenderDk::CrearShadersSmaaRampa(bool con_saturacion) {
  if (smaa_rampa_valido_[con_saturacion]) {
    return true;
  }
  if (smaa_rampa_fallo_[con_saturacion]) {
    return false;
  }
  const uint64_t inicio = deko::AhoraNs();
  const bool mascara = REXCVAR_GET(fh1_smaa_mascara);
  for (int i : {0, 2}) {
    std::string glsl = std::string(kSmaaPrelude) + kSmaaFuente + kSmaaPases[i];
    glsl.insert(glsl.find('\n') + 1,
                std::string(mascara ? "#define SMAA_MASCARA 1\n" : "#define SMAA_MASCARA 0\n") +
                    "#define SMAA_COPIA 1\n#define SMAA_RAMPA 1\n" +
                    (con_saturacion ? "#define SMAA_SATURACION 1\n" : ""));
    const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
    if (!r.ok || !nucleo_.CargarShader(fs_smaa_rampa_[con_saturacion][i], r.dksh, kSmaaNombres[i])) {
      REXLOG_WARN("[deko3d] could not compile fused SMAA+ramp pass {}: falling back to separate ramp pass: {}", i,
                  r.log);
      smaa_rampa_fallo_[con_saturacion] = true;
      return false;
    }
  }
  REXLOG_INFO("[deko3d] SMAA: fused ramp shaders (saturation {}) compiled in {:.1f} ms", con_saturacion,
              double(deko::AhoraNs() - inicio) / 1e6);
  smaa_rampa_valido_[con_saturacion] = true;
  return true;
}

bool RenderDk::CrearShadersSmaaDr(bool con_rampa, bool con_nitidez, bool con_saturacion) {
  const uint32_t idx = (con_rampa ? 1u : 0u) | (con_nitidez ? 2u : 0u) | (con_saturacion ? 4u : 0u);
  if (smaa_dr_bordes_fallo_ || smaa_dr_mezcla_fallo_[idx]) {
    return false;
  }
  const uint64_t inicio = deko::AhoraNs();
  bool compilo = false;
  if (!smaa_dr_bordes_valido_) {
    const bool mascara = REXCVAR_GET(fh1_smaa_mascara);
    std::string glsl = std::string(kSmaaPrelude) + kSmaaFuente + kSmaaBordes;
    glsl.insert(glsl.find('\n') + 1,
                std::string(mascara ? "#define SMAA_MASCARA 1\n" : "#define SMAA_MASCARA 0\n") +
                    "#define SMAA_COPIA 0\n#define SMAA_RAMPA 0\n");
    const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
    if (!r.ok || !nucleo_.CargarShader(fs_smaa_dr_bordes_, r.dksh, "SMAA DR edges")) {
      REXLOG_WARN("[deko3d] could not compile DR SMAA edges pass: falling back to separate output pass: {}", r.log);
      smaa_dr_bordes_fallo_ = true;
      return false;
    }
    smaa_dr_bordes_valido_ = true;
    compilo = true;
  }
  if (!smaa_dr_mezcla_valido_[idx]) {
    std::string glsl = std::string(kSmaaPrelude) + kSmaaFuente + kSmaaMezclaDr;
    glsl.insert(glsl.find('\n') + 1,
                std::string(con_rampa ? "#define SMAA_RAMPA 1\n" : "#define SMAA_RAMPA 0\n") +
                    (con_nitidez ? "#define SMAA_NITIDEZ 1\n" : "#define SMAA_NITIDEZ 0\n") +
                    (con_saturacion ? "#define SMAA_SATURACION 1\n" : ""));
    const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
    if (!r.ok || !nucleo_.CargarShader(fs_smaa_dr_mezcla_[idx], r.dksh, "SMAA DR blend")) {
      REXLOG_WARN("[deko3d] could not compile DR SMAA blend pass (idx {}): falling back to separate output pass: {}",
                  idx, r.log);
      smaa_dr_mezcla_fallo_[idx] = true;
      return false;
    }
    smaa_dr_mezcla_valido_[idx] = true;
    compilo = true;
  }
  if (compilo) {
    REXLOG_INFO("[deko3d] SMAA: DR fused shaders (ramp {}, sharpen {}, saturation {}) compiled in {:.1f} ms", con_rampa,
                con_nitidez, con_saturacion, double(deko::AhoraNs() - inicio) / 1e6);
  }
  return true;
}

// The images, made at the size of the first frame it runs on (a frame of another size is left unsmoothed).
bool RenderDk::CrearImagenesSmaa(uint32_t ancho, uint32_t alto) {
  const uint32_t destino_color =
      DkImageFlags_UsageRender | (REXCVAR_GET(fh1_dk_compresion_color) ? DkImageFlags_HwCompression : 0u);
  const uint32_t destino_z =
      DkImageFlags_UsageRender | (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u);
  if (!CrearImagen(smaa_area_, DkImageType_2D, DkImageFormat_RG8_Unorm, AREATEX_WIDTH, AREATEX_HEIGHT, 1, 1, 0,
                   "SMAA area texture") ||
      !CrearImagen(smaa_busqueda_, DkImageType_2D, DkImageFormat_R8_Unorm, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, 1, 0,
                   "SMAA search texture") ||
      !CrearImagen(smaa_bordes_, DkImageType_2D, DkImageFormat_RG8_Unorm, ancho, alto, 1, 1, destino_color, "SMAA edges") ||
      !CrearImagen(smaa_pesos_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ancho, alto, 1, 1, destino_color, "SMAA weights") ||
      !CrearImagen(smaa_salida_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ancho, alto, 1, 1, destino_color, "SMAA output") ||
      !CrearImagen(smaa_profundidad_, DkImageType_2D, DkImageFormat_Z16, ancho, alto, 1, 1, destino_z, "SMAA mask")) {
    return false;
  }
  smaa_ancho_ = ancho;
  smaa_alto_ = alto;
  smaa_subir_ = true;
  REXLOG_INFO("[deko3d] SMAA: targets of {}x{} made", ancho, alto);
  return true;
}

// Smooths `origen` (ancho x alto) into smaa_salida_ (returning it in `resultado`), or directly into `destino_directo`
// (ancho_salida x alto_salida, setting `resultado = nullptr`, applying DR upscale + optional sharpen + gamma ramp
// and `saturacion` inline) to fuse away the extra output pass at both 1.0x and dynamic resolution.
bool RenderDk::AplicarSmaa(const ImagenDk& origen, uint32_t ancho, uint32_t alto, const ImagenDk*& resultado,
                           DkImage* destino_directo, uint32_t ancho_salida, uint32_t alto_salida, bool con_rampa,
                           float nitidez, float saturacion) {
  if (!CrearShadersSmaa()) {
    return false;
  }
  if (!ancho_salida || !alto_salida) {
    ancho_salida = ancho;
    alto_salida = alto;
  }
  // Inline gamma ramp only when the 256x1 LUT actually exists: the shader variant and the bound ramp texture must agree.
  con_rampa = con_rampa && rampa_tabla_.viva;
  const bool fusion_dr = destino_directo != nullptr && (ancho != ancho_salida || alto != alto_salida);
  const bool con_nitidez = fusion_dr && nitidez > 0.0f;
  const bool con_saturacion = con_rampa && saturacion != 1.0f;
  const uint32_t dr_idx = (con_rampa ? 1u : 0u) | (con_nitidez ? 2u : 0u) | (con_saturacion ? 4u : 0u);
  bool sin_copia_recta = false;
  if (fusion_dr) {
    if (!CrearShadersSmaaDr(con_rampa, con_nitidez, con_saturacion)) {
      destino_directo = nullptr;
    }
  } else if (destino_directo && !REXCVAR_GET(fh1_smaa_copia_en_bordes)) {
    // 1:1 direct-to-output without the colour copy: the DR-fused edge and blend shaders avoid the extra RGBA8
    // target write and read; if they fail to compile, the legacy copy path below takes over.
    sin_copia_recta = CrearShadersSmaaDr(con_rampa, false, con_saturacion);
    if (!sin_copia_recta && con_rampa && !CrearShadersSmaaRampa(con_saturacion)) {
      destino_directo = nullptr;
    }
  } else if (destino_directo && con_rampa && !CrearShadersSmaaRampa(con_saturacion)) {
    destino_directo = nullptr;
  }
  const bool usar_fusion_dr = destino_directo != nullptr && fusion_dr;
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
  const float metricas[8] = {
      1.0f / float(ancho),        1.0f / float(alto),        float(ancho), float(alto),
      1.0f / float(ancho_salida), 1.0f / float(alto_salida), nitidez,      saturacion,
  };
  std::memcpy(ubo.cpu, metricas, sizeof(metricas));

  const uint32_t v_origen = VistaDe(origen, 0x688, 0x688);
  const uint32_t v_area = VistaDe(smaa_area_, 0x688, 0x688);
  const uint32_t v_busqueda = VistaDe(smaa_busqueda_, 0x688, 0x688);
  const uint32_t v_bordes = VistaDe(smaa_bordes_, 0x688, 0x688);
  const uint32_t v_pesos = VistaDe(smaa_pesos_, 0x688, 0x688);
  const bool fusion_rampa = destino_directo != nullptr && con_rampa && rampa_tabla_.viva;
  // Gamma ramp via the already-uploaded 256x1 RGBA8 texture (avoids 32-way divergent Maxwell constant-bank
  // LDC serialization across warp lanes, which regressed SMAA when placed in a UBO).
  const uint32_t v_rampa = fusion_rampa ? VistaDe(rampa_tabla_, 0x688, 0x688) : 0u;

  static const bool mascara = REXCVAR_GET(fh1_smaa_mascara);
  MarcarGpu(kGpuSmaa);
  DkCmdBuf cmd = nucleo_.comandos();
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  DkColorState cs;
  dkColorStateDefaults(&cs);
  DkColorWriteState cws;
  dkColorWriteStateDefaults(&cws);
  DkImageView vista_z;
  dkImageViewDefaults(&vista_z, &smaa_profundidad_.imagen);

  // One pass: up to two targets written by `fs_pase` over (pase_ancho x pase_alto), with the mask's depth state:
  // 0 none, 1 writes the depth (pass 0), 2 tests LESS against `z`.
  // Pass 0 relies on PintarSalida's single barrier before SMAA; pass 1 waits for pass 0 (Image | Zcull); pass 2 waits
  // for pass 1 (Image only — pass 1 does not write depth, so ZCULL stays valid!).
  auto pasar = [&](DkImage& destino, DkImage* destino2, int n, const DkShader* fs_pase, bool usa_rampa_pase,
                   uint32_t pase_ancho, uint32_t pase_alto, uint32_t t0, uint32_t t1, uint32_t t2, int modo_z,
                   float z) {
    if (n == 1) {
      dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Zcull);
    } else if (n == 2) {
      dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    }
    // A profiled frame (fh1_dk_perfil_gpu_s): the pass timed whole, after the GPU has finished everything before it.
    const bool marcar = perfilando_ && perfil_marcas_.size() < kMarcasPerfil;
    const DkGpuAddr marca = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
    if (marcar) {
      dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
      dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca);
    }
    DkImageView vista, vista2;
    dkImageViewDefaults(&vista, &destino);
    const DkImageView* colores[2] = {&vista, nullptr};
    uint32_t cuantos = 1;
    if (destino2) {
      dkImageViewDefaults(&vista2, destino2);
      colores[cuantos++] = &vista2;
    }
    dkCmdBufBindRenderTargets(cmd, colores, cuantos, modo_z ? &vista_z : nullptr);
    FijarMuestras(1);
    const DkViewport vp = {0.0f, 0.0f, float(pase_ancho), float(pase_alto), z, z};
    const DkScissor tijera = {0, 0, pase_ancho, pase_alto};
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
    const DkShader* shaders[2] = {&vs_salida_, fs_pase};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 256);
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(t0, 0));
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(t1, 0));
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 2, dkMakeTextureHandle(t2, 0));
    if (usa_rampa_pase) {
      dkCmdBufBindTexture(cmd, DkStage_Fragment, 3, dkMakeTextureHandle(v_rampa, 0));
    }
    if (n == 1 && mascara) {
      // Pass 3 reads the weights of the pixels around the ones it shades: those pass 2 skips must be 0.
      dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);  // the scissor is the whole target
    }
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    if (marcar) {
      dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca + 16);
      MarcaPerfil m{};
      m.categoria = kGpuSmaa;
      m.ancho = pase_ancho;
      m.alto = pase_alto;
      m.smaa = uint32_t(n) + 1;
      perfil_marcas_.push_back(m);
      perfil_trabajo_ = trabajo_;
    }
  };
  DkImage& salida_final = destino_directo ? *destino_directo : smaa_salida_.imagen;
  if (usar_fusion_dr) {
    // DR-fused path: pass 0 writes only RG8 edges + Z16 mask (no RGBA8 colour copy), pass 1 computes masked weights
    // at DR resolution, and pass 2 blends + upscales (+ optional clamped sharpen + gamma ramp) directly into `salida`.
    pasar(smaa_bordes_.imagen, nullptr, 0, &fs_smaa_dr_bordes_, false, ancho, alto, v_origen, v_origen, v_origen,
          mascara ? 1 : 0, 0.0f);
    pasar(smaa_pesos_.imagen, nullptr, 1, &fs_smaa_[1], false, ancho, alto, v_bordes, v_area, v_busqueda,
          mascara ? 2 : 0, 0.75f);
    pasar(salida_final, nullptr, 2, &fs_smaa_dr_mezcla_[dr_idx], fusion_rampa, ancho_salida, alto_salida, v_origen,
          v_pesos, v_pesos, 0, 0.0f);
  } else if (sin_copia_recta) {
    // 1:1 direct-to-output without the colour copy: pass 0 writes only RG8 edges + Z16 mask, pass 1 computes masked
    // weights, and pass 2 reads the original colour, blends (or sharpens/copies) and applies the ramp in one write.
    pasar(smaa_bordes_.imagen, nullptr, 0, &fs_smaa_dr_bordes_, false, ancho, alto, v_origen, v_origen, v_origen,
          mascara ? 1 : 0, 0.0f);
    pasar(smaa_pesos_.imagen, nullptr, 1, &fs_smaa_[1], false, ancho, alto, v_bordes, v_area, v_busqueda,
          mascara ? 2 : 0, 0.75f);
    pasar(salida_final, nullptr, 2, &fs_smaa_dr_mezcla_[dr_idx], fusion_rampa, ancho_salida,
          alto_salida, v_origen, v_pesos, v_pesos, 0, 0.0f);
  } else {
    const DkShader* fs0 = fusion_rampa ? &fs_smaa_rampa_[con_saturacion][0] : &fs_smaa_[0];
    const DkShader* fs2 = fusion_rampa ? &fs_smaa_rampa_[con_saturacion][2] : &fs_smaa_[2];
    pasar(smaa_bordes_.imagen, mascara ? &salida_final : nullptr, 0, fs0, fusion_rampa, ancho, alto, v_origen, v_origen,
          v_origen, mascara ? 1 : 0, 0.0f);
    pasar(smaa_pesos_.imagen, nullptr, 1, &fs_smaa_[1], false, ancho, alto, v_bordes, v_area, v_busqueda,
          mascara ? 2 : 0, 0.75f);
    pasar(salida_final, nullptr, 2, fs2, fusion_rampa, ancho, alto, v_origen, v_pesos, v_pesos, mascara ? 2 : 0, 0.25f);
  }
  OlvidarEstado();
  MarcarGpu(kGpuOtros);  // the output pass
  resultado = destino_directo ? nullptr : &smaa_salida_;
  return true;
}

}  // namespace fh1::nativo
