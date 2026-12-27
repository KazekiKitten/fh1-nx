// FH1-nx - deko3d renderer: each draw of the ring. See fh1_dk_render.h.
//
// The decisions are the Vulkan backend's (fh1_nativo_dibujos.cpp, Dibujar), ported as they are and in the same
// order: what can be skipped, the depth bias, the indices and the vertex ranges, the textures of each sampler, the
// constants, the framing and the specialization bits. The recording is deko3d's own: no pipeline is looked up or
// created. The shaders are bound when they change, each block of state (rasterizer, blending, color mask, depth and
// stencil, vertex input, viewport, scissor) is emitted only when it differs from what this command list last got,
// textures are bound as handles, and the three constant blocks are uniform buffers in the upload ring.
//
// Shaders: one DKSH per (library shader, specialization value masked to the bits it reads, and for a vertex shader
// the interpolators its pixel shader reads), from the DKSH cache (fh1_dk_cache_dksh.h). A vertex shader variant
// that is not there yet draws with the one that keeps every interpolator, while the exact one compiles on the
// worker; anything else missing is compiled on the spot and added to the cache, which is saved on the SD card.

#include <rex/cvar.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/xenos.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>

#include <xxhash.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_compilador.h"
#include "fh1_dk_glsl.h"
#include "fh1_dk_render.h"
#include "fh1_dk_ritmo.h"
#include "fh1_dk_salidas.h"
#include "fh1_dk_tijera.h"
#include "fh1_nativo_shaders.h"
#ifndef FH1_REPLAY
#include "live/readback_wait.h"
#endif
#include "fh1_nativo_xenos.h"
#include "fh1_shader_library.h"
// The glow's bright pass variants (fh1_resplandor_cielo), made from the game's shader by tools/switch/dk_resplandor.py
// and not distributed. Without them the setting keeps the game's shader, as in the Vulkan build.
#if __has_include("fh1_dk_resplandor_spirv.h")
#include "fh1_dk_resplandor_spirv.h"
#define FH1_DK_RESPLANDOR 1
#endif

REXCVAR_DEFINE_INT32(fh1_dk_voltear_y, 0, "FH1",
                     "deko3d: el viewport de los dibujos con transformacion (no los de pantalla) volteado en y: 0 nunca, "
                     "1 siempre, 2 solo en pases con destino de profundidad, 3 solo con centros de pixel de D3D9")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_recorte_faros, true, "FH1",
                    "deko3d: the cars' headlight pools (a full-screen pass each) drawn only over their light's frustum "
                    "on screen (exact: the pass changes nothing outside it); false = full screen as the game draws them")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_alfa_constante, true, "FH1",
                    "deko3d: la funcion de la prueba de alfa como constante 903 de los pixel shaders (sin ella la leen "
                    "en marcha y conservan su discard)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Default: Cars/DropShadow, the soft contact shadow the game blends over the real sun shadow (Xenia's "Square Shadow").
// (6E099F7CC5089164, a tire vertex shader, was the default until CorregirVfetchMiniSobrescrito fixed those shaders.)
REXCVAR_DEFINE_STRING(fh1_dk_saltar_vs, "05334518A789E132,B0CD06EAA9E53F77", "FH1",
                      "deko3d: hashes de VS (hex, separados por comas) cuyos dibujos no se emiten; el primero de cada "
                      "uno vuelca al registro su primitiva, cuenta y constantes compartidas. \"\" = ninguno")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// The same settings as the Vulkan build's (fh1_nativo_dibujos.cpp): names, types and defaults.
REXCVAR_DEFINE_BOOL(fh1_nativo_inv_tamano_tex, true, "FH1",
                    "Renderizador nativo (18/09, build 164): los shaders toman 1/tamano de textura de las "
                    "constantes en vez de preguntarselo a la textura en cada muestreo con desplazamiento")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_alias_mascara, true, "FH1",
                    "FH1's depth clears at a color target's EDRAM address also clear that target, as on the Xenos: its light "
                    "mask, the paint shop's vinyls. false: they keep their old contents (blown-out nights, piled-up designs)");
REXCVAR_DEFINE_BOOL(fh1_dk_enlace_parcial, true, "FH1",
                    "Bind only the shader stages and texture handles that changed (false: all of them, as before)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(fh1_dk_vs_solo_posicion, true, "FH1",
                    "Draws without a pixel shader (shadows, depth pre-pass) use the vertex shader variant that computes "
                    "only the position (constant 905 = 0; needs a shader package with the vsout pass, inert otherwise)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_mezcla_salto, true, "FH1",
                    "A blended draw to one UNORM colour target whose pixel shader may discard the pixels the blend would not "
                    "change (constant 900, 1: source alpha 0 or less, 2: the whole source): no read-modify-write of the target "
                    "there. Not when the draw writes depth or stencil. renut-nx banjo_gpu_blend_skip; the same pixels")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_recorte_salidas, true, "FH1",
                    "The colour channels of a pixel shader's outputs that nothing receives (not in the colour write mask, an "
                    "output without a target, with the target not blended) are written as zero (constant 901): what computed "
                    "only them goes (the colour of alpha-tested depth draws, the alpha of RGB-only passes). The alpha test "
                    "still sees the shader's alpha. renut-nx banjo_gpu_output_trim; the same pixels")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_vs_salidas, true, "FH1",
                    "A draw's vertex shader writes only the outputs its pixel shader reads (constant 905 = the pixel shader's input "
                    "locations that the vertex shader writes), and the pixel shader takes the inputs its vertex shader writes as "
                    "zero as zeros (constant 906): the dead outputs and what computes them go, and fewer attributes cross "
                    "between the stages. renut-nx banjo_deko3d_vs_outputs; the same pixels. Variants are made on first use "
                    "(the generic shader draws meanwhile) and kept in the DKSH cache")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_vs_especializar, true, "FH1",
                    "Vertex shaders get the draw's own values as specialization constants (tools/deko3d_glsl_opt.py fetchspec, "
                    "vsepi, fetchendian, boundslot: the bound fetches' format/slot words, the screen-space test, the byte order of "
                    "the memory fetches): the same values the shader would read at run time, with fewer instructions and registers. "
                    "The variant is compiled in the background and the generic one draws meanwhile. Inert without those passes")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_vs_especializar_entradas, true, "FH1",
                    "Vertex shaders get each declared vertex input's unpack/remap word (PalabraEntrada) as specialization "
                    "constants 940..955 (default 65536 = runtime table), folding RemapearEntradas down to 0 instructions "
                    "for identity inputs while keeping identical float attribute bindings for instant generic fallback")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_booleanos_constantes, true, "FH1",
                    "The Xenos boolean constants a shader declares (specialization constants 1000-1255, default 2 = read at run "
                    "time) are given the draw's own bit, as sa2-nx's render/pipeline.cpp does: every `if (boolean)` and the code "
                    "it keeps alive fold away in uam (uam on 50 random pixel shaders: code -26 to -30 %, GPRs -5 to -9 %). A "
                    "race frame draws each pixel shader with one set of booleans. The variant is compiled in the background and "
                    "the generic one draws meanwhile; the same pixels")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
#if defined(__SWITCH__)
constexpr bool kChunkReplayCmdsDefault = true;
#else
constexpr bool kChunkReplayCmdsDefault = false;
#endif
REXCVAR_DEFINE_BOOL(fh1_dk_chunk_replay_cmds, kChunkReplayCmdsDefault, "Deko3D",
                    "Replay static Maxwell pushbuffer command slices inside CompiledChunk via "
                    "dkCmdBufBeginCaptureCmds / dkCmdBufReplayCmds (Switch hardware fast path)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_dk_stencil_inerte, true, "FH1",
                    "A stencil test that passes everything and cannot change the stencil (compare ALWAYS with every operation KEEP "
                    "or a write mask of 0) is drawn with the stencil off: the same pixels, and the draw can use the early depth "
                    "test (909)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_geometria_anticipar, true, "FH1",
                    "Ask for a draw's geometry-store lookups (cache slot, then entry) ahead of the lookup itself, so the "
                    "memory waits overlap the draw's other work (false: as before)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_nativo_pcf_barato, true, "FH1",
                    "Renderizador nativo (20/09): un solo muestreo del mapa de sombras en vez del patron 3x3 a medio "
                    "texel")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_nativo_sombras_sesgo_pendiente, 20, "FH1",
                     "Renderizador nativo (25/09, build 181): desplazamiento de profundidad por pendiente en el mapa de "
                     "sombras, en decimas (20 = 2,0). Quita el acne. Se cambia en marcha")
    .range(0, 200);
REXCVAR_DEFINE_INT32(fh1_nativo_sombras_sesgo_constante, 0, "FH1",
                     "Renderizador nativo (25/09, build 181): desplazamiento de profundidad constante en el mapa de "
                     "sombras, en miles de unidades de 24 bits (1 = 1000). 0 = sin constante. Se cambia en marcha")
    .range(0, 1000);
REXCVAR_DEFINE_BOOL(fh1_nativo_saltar_invisibles, true, "FH1",
                    "Renderizador nativo (20/09): saltarse los dibujos que no pueden cambiar ni un pixel (mezcla que "
                    "copia el destino, o prueba de alfa con la funcion NUNCA)");
REXCVAR_DEFINE_BOOL(fh1_nativo_sin_desenfoque, true, "FH1",
                    "Quitar el desenfoque radial de la composicion final. Son 7 de los 12 muestreos del "
                    "unico cuadrilatero a pantalla completa del posproceso (1,5-2,0 ms reales). Se pierde "
                    "el difuminado de los bordes al acelerar y con el NOS: la imagen queda mas nitida");
REXCVAR_DEFINE_BOOL(fh1_nativo_z_temprana, true, "FH1",
                    "Renderizador nativo (20/09): en los dibujos que prueban la profundidad pero NO la "
                    "escriben (humo, particulas, cristales, calcomanias), declarar EarlyFragmentTests en el "
                    "pixel shader para que la GPU pruebe la profundidad ANTES de sombrear en vez de despues");
REXCVAR_DEFINE_BOOL(fh1_dk_z_temprana_opacos, true, "FH1",
                    "Port 751 (renut-ultimate): declare early_fragment_tests on depth-writing opaque shaders when "
                    "zero discard sources (shader kill, alpha test, alpha-to-coverage) and no gl_FragDepth are active");
REXCVAR_DEFINE_BOOL(fh1_nativo_cielo_aplazado, true, "FH1",
                    "Renderizador nativo (22/09): aplazar el dibujo del cielo hasta despues de los opacos "
                    "del mismo pase, en vez de dibujarlo el primero sobre un Z-buffer vacio. Es un solo "
                    "dibujo opaco que prueba la profundidad y no la escribe, asi que la imagen es identica");
REXCVAR_DEFINE_BOOL(fh1_dk_constantes_sucias, true, "FH1",
                    "deko3d: with fh1_dk_constantes_por_diferencias, look only at the shader constants written since "
                    "the last draw (PeticionDibujo::constantes_sucias) instead of all of them after any write")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DECLARE(bool, fh1_dk_cubo_mip_directo);  // fh1_dk_destinos.cpp
REXCVAR_DEFINE_BOOL(fh1_dk_constantes_por_diferencias, true, "FH1",
                    "deko3d: las constantes de los shaders se mandan por diferencias (solo los registros que cambiaron, "
                    "dentro de la lista de comandos) en vez de copiar el bloque entero en cada dibujo. false = copiar")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_omitir_cull_ambos, true, "FH1",
                    "deko3d: descarta antes del setup los dibujos poligonales con ambas caras recortadas "
                    "(DkFace_FrontAndBack) fuera de consultas de oclusion (Port 82). Los rectangulos (tipo 8) y "
                    "primitivas no poligonales no se omiten")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_nativo_sin_ps_sin_color, true, "FH1",
                    "Renderizador nativo (17/09, build 157): en los dibujos que no escriben ningun color, sin etapa de "
                    "fragmentos si el pixel shader no puede descartar pixeles");
// Defined in fh1_dk_destinos.cpp (the game hooks read them too).
REXCVAR_DECLARE(bool, fh1_sombras_sin_vegetacion);
REXCVAR_DECLARE(bool, fh1_sombras_lejanas_sin_vegetacion);
REXCVAR_DECLARE(bool, fh1_dk_perfil_barrera);
REXCVAR_DECLARE(bool, fh1_dk_perfil_variantes);
REXCVAR_DECLARE(int32_t, fh1_dk_volcar_copia);  // fh1_dk_destinos.cpp
REXCVAR_DECLARE(std::string, fh1_dk_volcar_pases);  // fh1_dk_destinos.cpp
REXCVAR_DECLARE(int32_t, fh1_dk_tiled_cache_min_dibujos);  // fh1_dk_destinos.cpp
REXCVAR_DECLARE(int32_t, fh1_dk_envio_parcial);            // fh1_dk_destinos.cpp
REXCVAR_DECLARE(int32_t, fh1_dk_dibujos_por_trabajo);      // fh1_dk_destinos.cpp
REXCVAR_DECLARE(int32_t, fh1_msaa);  // fh1_dk_destinos.cpp
REXCVAR_DECLARE(bool, fh1_nativo_ps_solo_alfa);
// deko3d only.
REXCVAR_DEFINE_BOOL(fh1_dk_compilar_en_fondo, true, "FH1",
                    "deko3d: un shader que no esta en la cache se compila en segundo plano y sus dibujos no se "
                    "emiten hasta que esta (FH1-nx: el juego no se para). false = se compila en el acto")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_tabla_entradas, true, "FH1",
                    "deko3d: vertex shaders rebuild their inputs from a per-draw table (one shader for any vertex "
                    "layout, all precompiled on the PC). false = the earlier per-layout variants, which the console "
                    "compiles when it first meets them")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace fh1::nativo {
namespace {

namespace gr = rex::graphics;
namespace xenos = rex::graphics::xenos;

constexpr uint32_t kSpecInvTamanoTex = uint32_t(1) << 9;
constexpr uint32_t kSpecPcfBarato = uint32_t(1) << 15;
constexpr uint32_t kSpecFuncionAlfaDesplazamiento = 16;
// SPEC_CONSTANT_SIN_DESENFOQUE (shader_common.h): the final composite without its radial blur.
constexpr uint32_t kSpecSinDesenfoque = uint32_t(1) << 19;
// The containers the Vulkan backend singles out by fingerprint: the race's final composite (p_000139) and the
// glow's bright pass (p_000094).
constexpr uint64_t kHuellaComposicion = 0x19C0C358044A29BFull;
constexpr uint64_t kHuellaBrightPass = 0xE849A9F6D3323B87ull;
// Pixel shader variants (ShaderDe's variante_ps, in the DKSH cache key): the GLSL with
// layout(early_fragment_tests) (the Vulkan path's kSpecZTemprana, which patches the SPIR-V), and the bright pass
// replaced by its natural or soft variant.
// fh1_nativo_cielo_aplazado: the sky's pixel shader (the only one whose constant table names CloudIntensity and
// SkyAlphaTag), the dome's index count (160 triangles) and the frames the guard watches.
constexpr uint64_t kHuellaCielo = 0x28AA3CDAC6C19705ull;
constexpr uint32_t kIndicesDomoCielo = 480;
// fh1_dk_recorte_faros: the cars' headlight pools on the road (PS n54). The game draws each light as a full-screen
// triangle; the shader writes exp2(-cookie * colour * ramp(|L| / range) * att) with blend src * dst, which is 1 (no
// change) outside the light's frustum. The scissor is cut to that frustum's screen rectangle, and the depth bounds test
// to its depth range where the pass can have the scene's depth.
constexpr uint64_t kHuellaFaroProyectado = 0x032DEA5937773AFFull;
// W4-2: cubemap mip downsample shader (n1479): samples tex0 (VistaDeSliceCubo s) and writes slice s+1.
constexpr uint64_t kHuellaCuboMip = 0x600CF8C0A970DD2Dull;

// The light's frustum on screen, in guest window pixels (x0, y0, x1, y1), from the pixel shader's constants as the
// shader uses them: view = (z (ndc.x - c1.x) c0.x, z (ndc.y - c1.y) c0.y, z), z = c0.w / (c0.z - 1 + depth); light
// L = M view + t with rows c3 (x), c2 (y), c4 (z); lit only where L.z > c5.w, |L.x c5.y| <= L.z, |L.y c5.x| <= L.z
// (the cookie clamps to a black border) and |L| < 1 / c6.y (the ramp's last texel is 0). False: no safe rectangle
// (the frustum reaches behind the camera, or a constant is not as expected), the draw keeps its scissor.
// limites_z: the stored depths (reversed: near is 1) the frustum spans, from the same z.
// Why RectanguloFaro refused: the report breaks down the full-screen headlight passes by cause.
enum class MotivoRecorteFaro : uint8_t { kOk, kConstantes, kDet, kVte, kDetrasCamara, kVacia };
bool RectanguloFaro(const uint32_t* r, float rect[4], float limites_z[2], MotivoRecorteFaro& motivo) {
  auto c = [r](uint32_t n, uint32_t k) { return Flotante(r[kRegConstantesPs + n * 4 + k]); };
  const float c0x = c(0, 0), c0y = c(0, 1), c0z = c(0, 2), c0w = c(0, 3);
  const float rango = c(6, 1) > 0.0f ? 1.0f / c(6, 1) : 0.0f;
  const float cerca = std::max(c(5, 3), 0.0f);
  const float kx = c(5, 1), ky = c(5, 0);
  // z > 0 for every depth only with c0.w > 0 and c0.z >= 1; the other cases are not FH1's.
  if (!(c0w > 0.0f && c0z >= 1.0f && std::fabs(c0x) > 1e-6f && std::fabs(c0y) > 1e-6f && rango > cerca &&
        rango < 1e5f && std::fabs(kx) > 1e-6f && std::fabs(ky) > 1e-6f)) {
    motivo = MotivoRecorteFaro::kConstantes;
    return false;
  }
  // The light's matrix and its inverse.
  const float m[3][3] = {{c(3, 0), c(3, 1), c(3, 2)}, {c(2, 0), c(2, 1), c(2, 2)}, {c(4, 0), c(4, 1), c(4, 2)}};
  const float t[3] = {c(3, 3), c(2, 3), c(4, 3)};
  const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                    m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                    m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  if (!(std::fabs(det) > 1e-6f)) {
    motivo = MotivoRecorteFaro::kDet;
    return false;
  }
  const float inv[3][3] = {
      {(m[1][1] * m[2][2] - m[1][2] * m[2][1]) / det, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det,
       (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det},
      {(m[1][2] * m[2][0] - m[1][0] * m[2][2]) / det, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det,
       (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det},
      {(m[1][0] * m[2][1] - m[1][1] * m[2][0]) / det, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det,
       (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det}};
  // Half-widths per unit of L.z, widened by 2 % for the cookie's bilinear edge against its border.
  const float ax = 1.02f / std::fabs(kx), ay = 1.02f / std::fabs(ky);
  // The guest viewport transform (window = ndc * scale + offset): every scale and offset enabled, or nothing.
  const uint32_t vte = r[gr::XE_GPU_REG_PA_CL_VTE_CNTL];
  if ((vte & 0xF) != 0xF) {
    motivo = MotivoRecorteFaro::kVte;
    return false;
  }
  const float sx = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XSCALE]), ox = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XOFFSET]);
  const float sy = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]), oy = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET]);
  // Clip the light's frustum (the convex truncated pyramid with those 8 corners) to the half-space in
  // front of the camera and project its vertices. The old code refused when any corner was behind the
  // camera; clipping keeps an exact bounding rectangle there (and skips the draw when the whole
  // frustum is behind the camera).
  float v[8][3];
  int idx = 0;
  for (const float s : {cerca, rango}) {
    for (int i = 0; i < 4; ++i, ++idx) {
      const float l[3] = {(i & 1 ? s : -s) * ax - t[0], (i & 2 ? s : -s) * ay - t[1], s - t[2]};
      v[idx][0] = inv[0][0] * l[0] + inv[0][1] * l[1] + inv[0][2] * l[2];
      v[idx][1] = inv[1][0] * l[0] + inv[1][1] * l[1] + inv[1][2] * l[2];
      v[idx][2] = inv[2][0] * l[0] + inv[2][1] * l[1] + inv[2][2] * l[2];
    }
  }
  constexpr float kZMin = 1e-3f;
  float x0 = std::numeric_limits<float>::max(), y0 = x0, x1 = -x0, y1 = -x0, z0 = x0, z1 = 0.0f;
  auto proyecto = [&](const float p[3]) {
    z0 = std::min(z0, p[2]), z1 = std::max(z1, p[2]);
    const float nx = p[0] / (p[2] * c0x) + c(1, 0), ny = p[1] / (p[2] * c0y) + c(1, 1);
    const float wx = nx * sx + ox, wy = ny * sy + oy;
    x0 = std::min(x0, wx), x1 = std::max(x1, wx), y0 = std::min(y0, wy), y1 = std::max(y1, wy);
  };
  int delante = 0;
  for (int i = 0; i < 8; ++i) {
    if (v[i][2] > kZMin) {
      proyecto(v[i]);
      ++delante;
    }
  }
  static constexpr int kAristas[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
                                          {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  for (const auto& a : kAristas) {
    const float* pa = v[a[0]];
    const float* pb = v[a[1]];
    const bool da = pa[2] > kZMin, db = pb[2] > kZMin;
    if (da == db) {
      continue;
    }
    const float tt = (kZMin - pa[2]) / (pb[2] - pa[2]);
    const float p[3] = {pa[0] + (pb[0] - pa[0]) * tt, pa[1] + (pb[1] - pa[1]) * tt, kZMin};
    proyecto(p);
  }
  if (delante == 0) {
    // The whole light frustum is behind the camera: it lights no visible pixel.
    rect[0] = 1.0f, rect[1] = 1.0f, rect[2] = -1.0f, rect[3] = -1.0f;
    motivo = MotivoRecorteFaro::kOk;
    return true;
  }
  if (!(x1 > x0) || !(y1 > y0) || !std::isfinite(x0 + x1 + y0 + y1)) {
    motivo = MotivoRecorteFaro::kVacia;
    return false;
  }
  // Two pixels around it: the half-pixel centre and rounding.
  rect[0] = x0 - 2.0f, rect[1] = y0 - 2.0f, rect[2] = x1 + 2.0f, rect[3] = y1 + 2.0f;
  // 1 % and 5 cm around it: float error of both sides (the light fades to 0 at its ends, so nothing visible is near).
  limites_z[0] = std::clamp(c0w / (z1 * 1.01f + 0.05f) + 1.0f - c0z, 0.0f, 1.0f);
  limites_z[1] = z0 > 0.1f ? std::clamp(c0w / (z0 * 0.99f - 0.05f) + 1.0f - c0z, 0.0f, 1.0f) : 1.0f;
  motivo = MotivoRecorteFaro::kOk;
  return true;
}
constexpr uint64_t kCieloFotogramasPrueba = 90;
// SPEC_CONSTANT_SOMBRA_MINIMO (shader_common.h): tfetch2DSombraMin takes the minimum with its pair (binding 16 + R).
constexpr uint32_t kSpecSombraMinimo = uint32_t(1) << 23;
constexpr uint32_t kLadoSombrasDibujos = 1600;  // a depth-only target this wide is the shadow map
constexpr uint16_t kSwizzleParejaSombra = 0;    // kSwizzleRRRR (fh1_dk_texturas.cpp): depth in every channel
constexpr uint32_t kVarianteZTemprana = 1;
constexpr uint32_t kVarianteResplandorNatural = 2;
constexpr uint32_t kVarianteResplandorSuave = 4;
constexpr uint32_t kPalabraInvTamano = 90;
constexpr uint32_t kMaxVerticesPorDibujo = uint32_t(1) << 20;
constexpr uint32_t kUboBytesVs = 256 * 16;
constexpr uint32_t kUboBytesPs = 256 * 16;  // FH1-nx: Renut's g_UboPixel, 256 registers
// FH1-nx: Renut's SharedConstants (FH1-nx's shader_common.h), in words.
constexpr uint32_t kUboBytesCompartidas = 1488 + fh1::deko::kPalabrasTablaEntradas * 4;  // and the inputs' table
constexpr uint32_t kPalabraBooleanos = 512 / 4;
constexpr uint32_t kPalabraDesplazamientoPantalla = 544 / 4;
constexpr uint32_t kPalabraUmbralAlfa = 552 / 4;
constexpr uint32_t kPalabraFuncionAlfa = 556 / 4;
constexpr uint32_t kPalabraEscalaPantalla = 568 / 4;
constexpr uint32_t kPalabraDatosFetch = 560 / 4;    // the fetch data's address (64 bits): its offset in the window
constexpr uint32_t kPalabraRanurasFetch = 576 / 4;  // per vertex fetch constant: its copy's offset | endian
constexpr uint32_t kPalabraBytesFetch = 972 / 4;    // the bound of vfetchMemoryClamped
constexpr uint32_t kPalabraAtados = 1056 / 4;       // bound fetch descriptions (vfetchBound), 4 words each

// FH1-nx: RB_COLORCONTROL with alpha to mask (bit 4) as an alpha test. FH1's foliage and cut-out signs use alpha to
// coverage, and this renderer draws one sample a pixel: the PC build's fh1_stable_alpha_to_coverage gives every pixel
// the middle offset, a steady threshold of 0.5 at 1x. Here the same is an alpha test "alpha >= 0.5" (function 6, the
// test enabled, bit 3), unless the draw already has an alpha test of its own. The reference goes in *umbral.
uint32_t ControlColorEfectivo(uint32_t control, float* umbral) {
  const bool prueba = ((control >> 3) & 0x1) && (control & 0x7) != 7;
  if (((control >> 4) & 0x1) && !prueba) {
    control = (control & ~uint32_t(0xF)) | 0x8 | 6;
    if (umbral) {
      *umbral = 0.5f;
    }
  }
  return control;
}
constexpr uint32_t kPalabraPantalla = 968 / 4;
constexpr uint32_t kPalabraTeselado = 1040 / 4;
constexpr uint32_t kPalabraPuntos = 1312 / 4;  // point sprites: width, height, minimum, maximum
constexpr uint32_t kPalabraTamanoViewport = 1328 / 4;
constexpr uint32_t kPalabraEscalaResolucion = 1336 / 4;
constexpr uint32_t kPalabraFltMax = 1340 / 4;
constexpr uint32_t kPalabraBucles = 1360 / 4;
constexpr uint32_t kTodasLasSalidas = ~0u;

// Inline 16-byte register compare: compiles to ldp+ldp+eor+eor+orr on AArch64 without libc memcmp or SIMD->GPR stall.
inline bool RegistroIgual16(const uint32_t* a, const uint32_t* b) {
  uint64_t x0, x1, y0, y1;
  std::memcpy(&x0, a, 8);
  std::memcpy(&x1, a + 2, 8);
  std::memcpy(&y0, b, 8);
  std::memcpy(&y1, b + 2, 8);
  return ((x0 ^ y0) | (x1 ^ y1)) == 0;
}

// Inline 16-byte compare-and-update: returns true if `a` differed from `b` (and updates `b` in place while `x0,x1`
// are already in GPRs and `b` is hot in L1, eliminating the separate CopiarRegistros pass after dkCmdBufPushConstants).
inline bool ActualizarRegistro16(const uint32_t* __restrict a, uint32_t* __restrict b) {
  uint64_t x0, x1, y0, y1;
  std::memcpy(&x0, a, 8);
  std::memcpy(&x1, a + 2, 8);
  std::memcpy(&y0, b, 8);
  std::memcpy(&y1, b + 2, 8);
  if (((x0 ^ y0) | (x1 ^ y1)) == 0) {
    return false;
  }
  std::memcpy(b, &x0, 8);
  std::memcpy(b + 2, &x1, 8);
  return true;
}

// The 16-byte registers of [desde, hasta) (bytes) that differ from `sombra` are pushed into the block at `bloque` and
// copied to `sombra`; runs of changed registers go in one push. Returns the registers pushed.
uint32_t EmpujarDiferencias(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual,
                            uint32_t* sombra, uint32_t desde, uint32_t hasta, uint64_t& empujes) {
  uint32_t empujados = 0;
  const uint32_t fin = hasta / 16;
  for (uint32_t r = desde / 16; r < fin;) {
#if defined(__aarch64__)
    // Four registers (64 bytes) at a time while they are all equal: most of the block does not change between draws.
    while (r + 4 <= fin) {
      const uint8_t* a = reinterpret_cast<const uint8_t*>(actual + r * 4);
      const uint8_t* b = reinterpret_cast<const uint8_t*>(sombra + r * 4);
      const uint8x16_t d = vorrq_u8(vorrq_u8(veorq_u8(vld1q_u8(a), vld1q_u8(b)), veorq_u8(vld1q_u8(a + 16), vld1q_u8(b + 16))),
                                    vorrq_u8(veorq_u8(vld1q_u8(a + 32), vld1q_u8(b + 32)), veorq_u8(vld1q_u8(a + 48), vld1q_u8(b + 48))));
      const uint64x2_t d64 = vreinterpretq_u64_u8(d);
      if ((vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1)) != 0) {
        break;
      }
      r += 4;
    }
    if (r >= fin) {
      break;
    }
#endif
    if (!ActualizarRegistro16(actual + r * 4, sombra + r * 4)) {
      ++r;
      continue;
    }
    uint32_t f = r + 1;
    while (f < fin && ActualizarRegistro16(actual + f * 4, sombra + f * 4)) {
      ++f;
    }
    const uint32_t bytes = (f - r) * 16;
    dkCmdBufPushConstants(cmd, bloque, tam_bloque, r * 16, bytes, actual + r * 4);
    empujados += f - r;
    ++empujes;
    r = f;
  }
  return empujados;
}

// FH1-nx: the shared block's differences, compared only where Dibujar writes it: the rest of the block is never
// written (zero in the draw's copy and in the shadow alike), and scanning all 1,520 bytes every draw was the largest
// loop of Dibujar on the console (2026-10-29). The fetch window's slots and bound descriptions are gated separately
// so a draw that leaves bound fetches unchanged skips the 256-byte bound-fetch scan.
// Every word Dibujar writes is checked against these ranges below (static_assert).
constexpr uint32_t kRangosCompartidas[][2] = {{512, 576}, {960, 976}, {1040, 1056}, {1312, 1344}};
constexpr uint32_t kRangosVentana[][2] = {{576, 960}, {1056, 1312}};
constexpr uint32_t kRangoBucles[2] = {1360, 1488};
constexpr uint32_t kRangoTablaEntradas[2] = {1488, 1520};
constexpr bool EnRangos(uint32_t palabra, uint32_t palabras) {
  const uint32_t a = palabra * 4, b = (palabra + palabras) * 4;
  for (const auto& r : kRangosCompartidas) {
    if (a >= r[0] && b <= r[1]) return true;
  }
  for (const auto& r : kRangosVentana) {
    if (a >= r[0] && b <= r[1]) return true;
  }
  if (a >= kRangoBucles[0] && b <= kRangoBucles[1]) return true;
  if (a >= kRangoTablaEntradas[0] && b <= kRangoTablaEntradas[1]) return true;
  return false;
}
static_assert(EnRangos(kPalabraBooleanos, 8) && EnRangos(kPalabraUmbralAlfa, 1) && EnRangos(kPalabraFuncionAlfa, 1) &&
              EnRangos(kPalabraDesplazamientoPantalla, 2) && EnRangos(kPalabraEscalaPantalla, 2) &&
              EnRangos(kPalabraPantalla, 1) && EnRangos(kPalabraTeselado + 3, 1) && EnRangos(kPalabraPuntos, 4) &&
              EnRangos(kPalabraTamanoViewport, 2) && EnRangos(kPalabraEscalaResolucion, 1) &&
              EnRangos(kPalabraFltMax, 1) && EnRangos(kPalabraBucles, 32) &&
              EnRangos(fh1::deko::kPalabraTablaEntradas, fh1::deko::kPalabrasTablaEntradas) &&
              EnRangos(kPalabraDatosFetch, 2) && EnRangos(kPalabraBytesFetch, 1) &&
              EnRangos(kPalabraRanurasFetch, 96) && EnRangos(kPalabraAtados, 64),
              "a word Dibujar writes into the shared block is outside the ranges EmpujarCompartidas compares");

[[gnu::hot]] uint32_t EmpujarCompartidas(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual,
                                          uint32_t* sombra, bool base_sucia, bool ventana_ranuras, bool ventana_atados,
                                          bool bucles_sucios, bool entrada_sucia, uint64_t& empujes) {
  uint32_t empujados = 0;
  if (base_sucia) {
#if defined(__aarch64__)
    static_assert(std::size(kRangosCompartidas) == 4 && kRangosCompartidas[0][0] == 512 &&
                      kRangosCompartidas[0][1] == 576 && kRangosCompartidas[1][0] == 960 &&
                      kRangosCompartidas[1][1] == 976 && kRangosCompartidas[2][0] == 1040 &&
                      kRangosCompartidas[2][1] == 1056 && kRangosCompartidas[3][0] == 1312 &&
                      kRangosCompartidas[3][1] == 1344,
                  "kRangosCompartidas layout changed: update NEON fast-skip offsets");
    {
      const uint8_t* a = reinterpret_cast<const uint8_t*>(actual);
      uint8_t* b = reinterpret_cast<uint8_t*>(sombra);
      auto difiere16 = [](uint8x16_t v) -> bool {
        const uint64x2_t v64 = vreinterpretq_u64_u8(v);
        return (vgetq_lane_u64(v64, 0) | vgetq_lane_u64(v64, 1)) != 0;
      };
      const uint8x16_t d0 = vorrq_u8(
          vorrq_u8(veorq_u8(vld1q_u8(a + 512), vld1q_u8(b + 512)), veorq_u8(vld1q_u8(a + 528), vld1q_u8(b + 528))),
          vorrq_u8(veorq_u8(vld1q_u8(a + 544), vld1q_u8(b + 544)), veorq_u8(vld1q_u8(a + 560), vld1q_u8(b + 560))));
      const uint8x16_t a960 = vld1q_u8(a + 960);
      const uint8x16_t d1 = veorq_u8(a960, vld1q_u8(b + 960));
      const uint8x16_t a1040 = vld1q_u8(a + 1040);
      const uint8x16_t d2 = veorq_u8(a1040, vld1q_u8(b + 1040));
      const uint8x16_t a1312 = vld1q_u8(a + 1312);
      const uint8x16_t a1328 = vld1q_u8(a + 1328);
      const uint8x16_t d3a = veorq_u8(a1312, vld1q_u8(b + 1312));
      const uint8x16_t d3b = veorq_u8(a1328, vld1q_u8(b + 1328));
      const uint8x16_t d3 = vorrq_u8(d3a, d3b);
      if (difiere16(vorrq_u8(vorrq_u8(d0, d1), vorrq_u8(d2, d3)))) {
        if (difiere16(d0)) {
          empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, 512, 576, empujes);
        }
        if (difiere16(d1)) {
          dkCmdBufPushConstants(cmd, bloque, tam_bloque, 960, 16, actual + 240);
          vst1q_u8(b + 960, a960);
          ++empujados;
          ++empujes;
        }
        if (difiere16(d2)) {
          dkCmdBufPushConstants(cmd, bloque, tam_bloque, 1040, 16, actual + 260);
          vst1q_u8(b + 1040, a1040);
          ++empujados;
          ++empujes;
        }
        if (difiere16(d3)) {
          const bool m0 = difiere16(d3a);
          const bool m1 = difiere16(d3b);
          if (m0 && m1) {
            dkCmdBufPushConstants(cmd, bloque, tam_bloque, 1312, 32, actual + 328);
            vst1q_u8(b + 1312, a1312);
            vst1q_u8(b + 1328, a1328);
            empujados += 2;
            ++empujes;
          } else if (m0) {
            dkCmdBufPushConstants(cmd, bloque, tam_bloque, 1312, 16, actual + 328);
            vst1q_u8(b + 1312, a1312);
            ++empujados;
            ++empujes;
          } else {
            dkCmdBufPushConstants(cmd, bloque, tam_bloque, 1328, 16, actual + 332);
            vst1q_u8(b + 1328, a1328);
            ++empujados;
            ++empujes;
          }
        }
      }
    }
#else
    for (const auto& r : kRangosCompartidas) {
      if (std::memcmp(actual + (r[0] >> 2), sombra + (r[0] >> 2), r[1] - r[0]) != 0) {
        empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, r[0], r[1], empujes);
      }
    }
#endif
  }
  if (ventana_ranuras) {
    empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, kRangosVentana[0][0], kRangosVentana[0][1],
                                    empujes);
  }
  if (ventana_atados) {
    empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, kRangosVentana[1][0], kRangosVentana[1][1],
                                    empujes);
  }
  if (bucles_sucios) {
    empujados +=
        EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, kRangoBucles[0], kRangoBucles[1], empujes);
  }
  if (entrada_sucia) {
    empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, kRangoTablaEntradas[0],
                                    kRangoTablaEntradas[1], empujes);
  }
  return empujados;
}

// FH1-nx: EmpujarDiferencias for the registers marked in `sucias` (one bit per 16-byte register of the block)
// that the bound shader actually reads (`lee_const[4]`, clamped to `registros` when `const_dinamico`), skipping
// active literal slots (`lit_mask`). Strictly contiguous changed runs are coalesced into one dkCmdBufPushConstants
// directly into CPU-cached command memory (zero PLT memcpy, zero literal-gap overwrites). Unread dirty bits stay
// set in `sucias` for later shaders that read them.
[[gnu::hot]] uint32_t EmpujarSucias(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual,
                                    uint32_t* sombra, uint64_t* sucias, uint32_t registros,
                                    const uint64_t lee_const[4], bool const_dinamico, const uint64_t* lit_mask,
                                    uint64_t& empujes) {
  uint32_t empujados = 0;
  uint32_t inicio = UINT32_MAX, fin = 0;  // changed run [inicio, fin), gaps <= kHuecoMax merged
  // A gap of 1-2 registers between changed runs is pushed too (the block gets the actual values, so it is
  // harmless and the block shadow is updated). A literal slot in the gap stops the merge: its value in the
  // block is the literal, not the register. 3 pushes of 4.8 registers a draw (log 2026-12-18) become one run
  // for each shader's nearby writes without changing a texel.
  constexpr uint32_t kHuecoMax = 2;
  auto hueco_seguro = [&](uint32_t desde, uint32_t hasta) {
    if (hasta - desde > kHuecoMax) {
      return false;
    }
    if (lit_mask) {
      for (uint32_t g = desde; g < hasta; ++g) {
        if ((lit_mask[g >> 6] >> (g & 63)) & 1u) {
          return false;
        }
      }
    }
    return true;
  };
  auto empujar = [&] {
    if (inicio != UINT32_MAX) {
      const uint32_t bytes = (fin - inicio) * 16;
      dkCmdBufPushConstants(cmd, bloque, tam_bloque, inicio * 16, bytes, actual + inicio * 4);
      empujados += fin - inicio;
      ++empujes;
      inicio = UINT32_MAX;
    }
  };
  const uint32_t n_palabras = const_dinamico ? ((registros + 63u) >> 6) : 4u;
  for (uint32_t palabra = 0; palabra < n_palabras; ++palabra) {
    uint64_t bits = sucias[palabra] & lee_const[palabra];
    if (lit_mask) {
      bits &= ~lit_mask[palabra];
    }
    if (!bits) [[likely]] {
      continue;
    }
    if (const_dinamico && (palabra + 1u) * 64u > registros) {
      bits &= (uint64_t(1) << (registros - palabra * 64u)) - 1u;
      if (!bits) {
        continue;
      }
    }
    sucias[palabra] &= ~bits;
    const uint32_t base_r = palabra * 64u;
    do {
      const uint32_t r = base_r + uint32_t(__builtin_ctzll(bits));
      bits &= bits - 1;
      if (!ActualizarRegistro16(actual + r * 4, sombra + r * 4)) {
        continue;
      }
      if (inicio != UINT32_MAX && r != fin) {
        if (hueco_seguro(fin, r)) {
          // Push the gap's actual values as part of this run and retire their dirty bits (the block holds them).
          for (uint32_t g = fin; g < r; ++g) {
            ActualizarRegistro16(actual + g * 4, sombra + g * 4);
            sucias[g >> 6] &= ~(uint64_t(1) << (g & 63));
          }
        } else {
          empujar();
        }
      }
      if (inicio == UINT32_MAX) {
        inicio = r;
      }
      fin = r + 1;
    } while (bits);
  }
  empujar();
  return empujados;
}

// Inline 24-byte compare for 6-word Xbox 360 texture fetch constants (avoids libc memcmp PLT calls in hot sampler loops).
inline bool FetchIgual24(const uint32_t* a, const uint32_t* b) {
  uint64_t a0, a1, a2, b0, b1, b2;
  std::memcpy(&a0, a, 8);
  std::memcpy(&a1, a + 2, 8);
  std::memcpy(&a2, a + 4, 8);
  std::memcpy(&b0, b, 8);
  std::memcpy(&b1, b + 2, 8);
  std::memcpy(&b2, b + 4, 8);
  return ((a0 ^ b0) | (a1 ^ b1) | (a2 ^ b2)) == 0;
}

// The per-fetch cache's slot: a multiply-xor mix of the six words of a texture fetch constant (it was an XXH3 call per
// sampler per draw; the slot is checked against the whole words anyway).
inline uint64_t ClaveFetch(const uint32_t* f) {
  uint64_t a, b, c;
  std::memcpy(&a, f, 8);
  std::memcpy(&b, f + 2, 8);
  std::memcpy(&c, f + 4, 8);
  uint64_t h = (a ^ 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull;
  h = (h ^ (h >> 31) ^ b) * 0x94D049BB133111EBull;
  h = (h ^ (h >> 29) ^ c) * 0xBF58476D1CE4E5B9ull;
  return h ^ (h >> 32);
}

// PS texture-cache key over the shader's active fetch slots (bit order matches GuardarFetchPs/FetchPsIgual).
inline uint64_t ClaveFetchPs(const uint32_t* r, uint32_t mascara) {
  uint64_t h = 0x9E3779B97F4A7C15ull ^ uint64_t(mascara);
  for (uint32_t bits = mascara; bits; bits &= bits - 1) {
    const uint32_t reg = uint32_t(__builtin_ctz(bits));
    h = (h ^ ClaveFetch(r + kRegFetch + reg * 6)) * 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
  }
  return h;
}

inline bool FetchPsIgual(uint32_t mascara_guardada, const std::array<std::array<uint32_t, 6>, 16>& fetch,
                         const uint32_t* r, uint32_t mascara) {
  if (mascara_guardada != mascara) {
    return false;
  }
  uint32_t k = 0;
  for (uint32_t bits = mascara; bits; bits &= bits - 1, ++k) {
    const uint32_t reg = uint32_t(__builtin_ctz(bits));
    if (!FetchIgual24(fetch[k].data(), r + kRegFetch + reg * 6)) {
      return false;
    }
  }
  return true;
}

inline void GuardarFetchPs(std::array<std::array<uint32_t, 6>, 16>& fetch, const uint32_t* r, uint32_t mascara) {
  uint32_t k = 0;
  for (uint32_t bits = mascara; bits; bits &= bits - 1, ++k) {
    const uint32_t reg = uint32_t(__builtin_ctz(bits));
    std::memcpy(fetch[k].data(), r + kRegFetch + reg * 6, 6 * sizeof(uint32_t));
  }
}

// layout(early_fragment_tests) in the GLSL of a pixel shader: before its first declaration, after every preprocessor
// line (SPIRV-Cross puts an #extension under #version, and no declaration may come before an #extension).
void DeclararZTemprana(std::string& glsl) {
  size_t pos = glsl.find("\nlayout(");
  if (pos == std::string::npos) {
    pos = glsl.find("\nvoid main(");
  }
  glsl.insert(pos == std::string::npos ? glsl.size() : pos + 1, "layout(early_fragment_tests) in;\n");
}

// The 16-bit indices of a draw with NEON, 16 per iteration (the Vulkan backend's IndicesDe16Neon, checked there
// against the plain loop). With kEscribir false only their minimum and maximum (the draw's vertex range, before the
// upload space is known); with true they are also written to `salida`, the store or the ring (CPU-uncached: written
// once, in order).
template <bool kEscribir>
void IndicesDe16(const uint8_t* datos, uint32_t cuenta, uint16_t* salida, bool girar, uint32_t& minimo,
                 uint32_t& maximo) {
  uint32_t i = 0;
  uint32_t mn = 0xFFFF;
  uint32_t mx = 0;
#if defined(__aarch64__)
  if (cuenta >= 16) {
    uint16x8_t min_a = vdupq_n_u16(0xFFFF);
    uint16x8_t min_b = min_a;
    uint16x8_t max_a = vdupq_n_u16(0);
    uint16x8_t max_b = max_a;
    if (girar) {
      for (; i + 16 <= cuenta; i += 16) {
        const uint16x8_t a = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(datos + size_t(i) * 2)));
        const uint16x8_t b = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(datos + size_t(i) * 2 + 16)));
        if constexpr (kEscribir) {
          vst1q_u16(salida + i, a);
          vst1q_u16(salida + i + 8, b);
        }
        min_a = vminq_u16(min_a, a);
        min_b = vminq_u16(min_b, b);
        max_a = vmaxq_u16(max_a, a);
        max_b = vmaxq_u16(max_b, b);
      }
    } else {
      for (; i + 16 <= cuenta; i += 16) {
        const uint16x8_t a = vreinterpretq_u16_u8(vld1q_u8(datos + size_t(i) * 2));
        const uint16x8_t b = vreinterpretq_u16_u8(vld1q_u8(datos + size_t(i) * 2 + 16));
        if constexpr (kEscribir) {
          vst1q_u16(salida + i, a);
          vst1q_u16(salida + i + 8, b);
        }
        min_a = vminq_u16(min_a, a);
        min_b = vminq_u16(min_b, b);
        max_a = vmaxq_u16(max_a, a);
        max_b = vmaxq_u16(max_b, b);
      }
    }
    mn = vminvq_u16(vminq_u16(min_a, min_b));
    mx = vmaxvq_u16(vmaxq_u16(max_a, max_b));
  }
#endif
  for (; i < cuenta; ++i) {
    uint16_t v;
    std::memcpy(&v, datos + size_t(i) * 2, 2);
    if (girar) {
      v = std::byteswap(v);
    }
    if constexpr (kEscribir) {
      salida[i] = v;
    }
    mn = std::min<uint32_t>(mn, v);
    mx = std::max<uint32_t>(mx, v);
  }
  minimo = mn;
  maximo = mx;
}

// The other index cases as 32 bits: 32-bit indices (24 significant bits), any byte order, the restart index (written
// as 0xFFFFFFFF, deko3d's restart value) and the index offset (VGT_INDX_OFFSET). minimo > maximo: restarts only.
template <bool kEscribir>
void IndicesDe32(const uint8_t* datos, uint32_t cuenta, bool indices32, xenos::Endian orden, bool reinicio,
                 uint32_t indice_reinicio, uint32_t desplazamiento, uint32_t* salida, uint32_t& minimo,
                 uint32_t& maximo) {
  uint32_t mn = UINT32_MAX, mx = 0;
  for (uint32_t i = 0; i < cuenta; ++i) {
    uint32_t v;
    if (indices32) {
      uint32_t crudo;
      std::memcpy(&crudo, datos + size_t(i) * 4, 4);
      v = xenos::GpuSwap(crudo, orden) & 0xFFFFFF;
    } else {
      uint16_t crudo;
      std::memcpy(&crudo, datos + size_t(i) * 2, 2);
      v = xenos::GpuSwap(crudo, orden);
    }
    if (reinicio && v == indice_reinicio) {
      if constexpr (kEscribir) {
        salida[i] = UINT32_MAX;
      }
      continue;
    }
    v = (v + desplazamiento) & 0xFFFFFF;
    mn = std::min(mn, v);
    mx = std::max(mx, v);
    if constexpr (kEscribir) {
      salida[i] = v;
    }
  }
  minimo = mn;
  maximo = mx;
}

// The Xbox 360 vertex format as deko3d's attribute size and type (FormatoAtributo in the Vulkan backend). false if
// it is not supported.
bool AtributoDe(uint32_t formato, bool entrada_entera, bool con_signo, bool entero, DkVtxAttribSize& tamano,
                DkVtxAttribType& tipo, bool& r11g11b10) {
  r11g11b10 = false;
  const DkVtxAttribType normal = entrada_entera ? (con_signo ? DkVtxAttribType_Sint : DkVtxAttribType_Uint)
                                 : entero       ? (con_signo ? DkVtxAttribType_Sscaled : DkVtxAttribType_Uscaled)
                                                : (con_signo ? DkVtxAttribType_Snorm : DkVtxAttribType_Unorm);
  const DkVtxAttribType coma = entrada_entera ? DkVtxAttribType_Uint : DkVtxAttribType_Float;
  switch (formato) {
    case 6:  // k_8_8_8_8
      tamano = DkVtxAttribSize_4x8;
      tipo = normal;
      return true;
    case 7:  // k_2_10_10_10
      tamano = DkVtxAttribSize_10_10_10_2;
      tipo = normal;
      return true;
    case 16:  // k_10_11_11: a packed normal the shader decodes itself
      if (!entrada_entera) {
        return false;
      }
      r11g11b10 = true;
      tamano = DkVtxAttribSize_1x32;
      tipo = DkVtxAttribType_Uint;
      return true;
    case 25:  // k_16_16
      tamano = DkVtxAttribSize_2x16;
      tipo = normal;
      return true;
    case 26:  // k_16_16_16_16
      tamano = DkVtxAttribSize_4x16;
      tipo = normal;
      return true;
    case 31:  // k_16_16_FLOAT
    case 32:  // k_16_16_16_16_FLOAT
      if (entrada_entera) {
        return false;
      }
      tamano = formato == 31 ? DkVtxAttribSize_2x16 : DkVtxAttribSize_4x16;
      tipo = DkVtxAttribType_Float;
      return true;
    case 33:  // k_32
    case 34:  // k_32_32
    case 35:  // k_32_32_32_32
      if (!entrada_entera) {
        return false;
      }
      tamano = formato == 33 ? DkVtxAttribSize_1x32 : formato == 34 ? DkVtxAttribSize_2x32 : DkVtxAttribSize_4x32;
      tipo = con_signo ? DkVtxAttribType_Sint : DkVtxAttribType_Uint;
      return true;
    // Floats: a uint4 input reinterprets the bits (asfloat in the shader).
    case 36:  // k_32_FLOAT
      tamano = DkVtxAttribSize_1x32;
      tipo = coma;
      return true;
    case 37:  // k_32_32_FLOAT
      tamano = DkVtxAttribSize_2x32;
      tipo = coma;
      return true;
    case 57:  // k_32_32_32_FLOAT
      tamano = DkVtxAttribSize_3x32;
      tipo = coma;
      return true;
    case 38:  // k_32_32_32_32_FLOAT
      tamano = DkVtxAttribSize_4x32;
      tipo = coma;
      return true;
    default:
      return false;
  }
}

// Xenos blend factor -> deko3d (the Vulkan backend's kFactores).
DkBlendFactor FactorDe(uint32_t f) {
  switch (f) {
    case 1: return DkBlendFactor_One;
    case 4: return DkBlendFactor_SrcColor;
    case 5: return DkBlendFactor_InvSrcColor;
    case 6: return DkBlendFactor_SrcAlpha;
    case 7: return DkBlendFactor_InvSrcAlpha;
    case 8: return DkBlendFactor_DstColor;
    case 9: return DkBlendFactor_InvDstColor;
    case 10: return DkBlendFactor_DstAlpha;
    case 11: return DkBlendFactor_InvDstAlpha;
    case 12: return DkBlendFactor_ConstColor;
    case 13: return DkBlendFactor_InvConstColor;
    case 14: return DkBlendFactor_ConstAlpha;
    case 15: return DkBlendFactor_InvConstAlpha;
    case 16: return DkBlendFactor_SrcAlphaSaturate;
    default: return DkBlendFactor_Zero;
  }
}

// Xenos blend op: 0 add, 1 subtract, 2 min, 3 max, 4 reverse subtract (which deko3d has).
DkBlendOp OperacionDe(uint32_t op) {
  switch (op) {
    case 1: return DkBlendOp_Sub;
    case 2: return DkBlendOp_Min;
    case 3: return DkBlendOp_Max;
    case 4: return DkBlendOp_RevSub;
    default: return DkBlendOp_Add;
  }
}

template <class T>
[[gnu::always_inline]] inline bool Iguales(const T& a, const T& b) {
  if constexpr (sizeof(T) == 4) {
    uint32_t x, y;
    std::memcpy(&x, &a, 4);
    std::memcpy(&y, &b, 4);
    return (x ^ y) == 0;
  } else if constexpr (sizeof(T) == 8) {
    uint64_t x, y;
    std::memcpy(&x, &a, 8);
    std::memcpy(&y, &b, 8);
    return (x ^ y) == 0;
  } else if constexpr (sizeof(T) == 12) {
    uint64_t x0, y0;
    uint32_t x1, y1;
    std::memcpy(&x0, &a, 8);
    std::memcpy(&y0, &b, 8);
    std::memcpy(&x1, reinterpret_cast<const uint8_t*>(&a) + 8, 4);
    std::memcpy(&y1, reinterpret_cast<const uint8_t*>(&b) + 8, 4);
    return ((x0 ^ y0) | uint64_t(x1 ^ y1)) == 0;
  } else if constexpr (sizeof(T) == 16) {
    uint64_t x0, x1, y0, y1;
    std::memcpy(&x0, &a, 8);
    std::memcpy(&x1, reinterpret_cast<const uint8_t*>(&a) + 8, 8);
    std::memcpy(&y0, &b, 8);
    std::memcpy(&y1, reinterpret_cast<const uint8_t*>(&b) + 8, 8);
    return ((x0 ^ y0) | (x1 ^ y1)) == 0;
  } else if constexpr (sizeof(T) == 20) {
    uint64_t x0, x1, y0, y1;
    uint32_t x2, y2;
    std::memcpy(&x0, &a, 8);
    std::memcpy(&x1, reinterpret_cast<const uint8_t*>(&a) + 8, 8);
    std::memcpy(&y0, &b, 8);
    std::memcpy(&y1, reinterpret_cast<const uint8_t*>(&b) + 8, 8);
    std::memcpy(&x2, reinterpret_cast<const uint8_t*>(&a) + 16, 4);
    std::memcpy(&y2, reinterpret_cast<const uint8_t*>(&b) + 16, 4);
    return ((x0 ^ y0) | (x1 ^ y1) | uint64_t(x2 ^ y2)) == 0;
  } else if constexpr (sizeof(T) == 24) {
    uint64_t x0, x1, x2, y0, y1, y2;
    std::memcpy(&x0, &a, 8);
    std::memcpy(&x1, reinterpret_cast<const uint8_t*>(&a) + 8, 8);
    std::memcpy(&x2, reinterpret_cast<const uint8_t*>(&a) + 16, 8);
    std::memcpy(&y0, &b, 8);
    std::memcpy(&y1, reinterpret_cast<const uint8_t*>(&b) + 8, 8);
    std::memcpy(&y2, reinterpret_cast<const uint8_t*>(&b) + 16, 8);
    return ((x0 ^ y0) | (x1 ^ y1) | (x2 ^ y2)) == 0;
  } else if constexpr (sizeof(T) == 32) {
    uint64_t x0, x1, x2, x3, y0, y1, y2, y3;
    std::memcpy(&x0, &a, 8);
    std::memcpy(&x1, reinterpret_cast<const uint8_t*>(&a) + 8, 8);
    std::memcpy(&x2, reinterpret_cast<const uint8_t*>(&a) + 16, 8);
    std::memcpy(&x3, reinterpret_cast<const uint8_t*>(&a) + 24, 8);
    std::memcpy(&y0, &b, 8);
    std::memcpy(&y1, reinterpret_cast<const uint8_t*>(&b) + 8, 8);
    std::memcpy(&y2, reinterpret_cast<const uint8_t*>(&b) + 16, 8);
    std::memcpy(&y3, reinterpret_cast<const uint8_t*>(&b) + 24, 8);
    return ((x0 ^ y0) | (x1 ^ y1) | (x2 ^ y2) | (x3 ^ y3)) == 0;
  } else {
    return __builtin_memcmp(&a, &b, sizeof(T)) == 0;
  }
}

template <class T>
T Ceros() {
  T t;
  std::memset(&t, 0, sizeof(t));
  return t;
}

}  // namespace

// ---- Vertex input (the Vulkan backend's EntradaDe, ClaveEntrada and CalcularEntrada)

uint64_t RenderDk::ClaveEntrada(const PeticionDibujo& p) const {
  const EntradaShader& vs = *p.vs;
  const auto& parcheado = p.vs_microcodigo;
  if (parcheado.size() != vs.microcodigo.size() || vs.elementos.size() > 32) {
    return 0;
  }
  std::array<uint32_t, 32 * 6> palabras;
  size_t n = 0;
  for (const ElementoVertice& elemento : vs.elementos) {
    const size_t i = size_t(elemento.instruccion) * 3;
    if (i + 2 >= parcheado.size()) {
      return 0;
    }
    palabras[n++] = (uint32_t(elemento.instruccion) << 16) | (uint32_t(elemento.uso) << 8) | elemento.indice_uso;
    palabras[n++] = vs.microcodigo[i];
    palabras[n++] = vs.microcodigo[i + 1];
    palabras[n++] = parcheado[i];
    palabras[n++] = parcheado[i + 1];
    palabras[n++] = parcheado[i + 2];
  }
  const uint64_t clave = HuellaCorta(palabras.data(), n * sizeof(uint32_t), uint64_t(uintptr_t(p.vs)));
  return clave ? clave : 1;
}

const EntradaVerticesDk* RenderDk::EntradaDe(const PeticionDibujo& p) {
  if (entrada_generacion_ == p.generacion_vs && entrada_vs_ == p.vs) {
    return entrada_actual_;
  }
  entrada_generacion_ = p.generacion_vs;
  entrada_vs_ = p.vs;
  if (p.vs_entrada_owner && *p.vs_entrada_owner == this) [[likely]] {
    entrada_actual_ = static_cast<const EntradaVerticesDk*>(*p.vs_entrada_cache);
    return entrada_actual_;
  }
  const uint64_t clave = ClaveEntrada(p);
  if (clave) {
    if (const std::unique_ptr<EntradaVerticesDk>* e = cache_entradas_.Buscar(clave, clave)) {
      entrada_actual_ = e->get();
      if (p.vs_entrada_owner && entrada_actual_) {
        *p.vs_entrada_cache = entrada_actual_;
        *p.vs_entrada_owner = this;
      }
      return entrada_actual_;
    }
    if (const auto it = entradas_.find(clave); it != entradas_.end()) {
      cache_entradas_.Poner(clave, clave, &it->second);
      entrada_actual_ = it->second.get();
      if (p.vs_entrada_owner && entrada_actual_) {
        *p.vs_entrada_cache = entrada_actual_;
        *p.vs_entrada_owner = this;
      }
      return entrada_actual_;
    }
  }
  auto entrada = std::make_unique<EntradaVerticesDk>();
  if (!CalcularEntrada(p, *entrada)) {
    entrada_actual_ = nullptr;
    return nullptr;
  }
  if (entrada->n_atributos) {
    auto& bucket = dedupe_atributos_[entrada->hash_atributos];
    uint32_t id = 0;
    const size_t bytes = size_t(entrada->n_atributos) * sizeof(DkVtxAttribState);
    for (const EntradaVerticesDk* prev : bucket) {
      if (prev->n_atributos == entrada->n_atributos &&
          std::memcmp(prev->atributos.data(), entrada->atributos.data(), bytes) == 0) {
        id = prev->id_atributos;
        break;
      }
    }
    if (!id) {
      id = sig_id_atributos_++;
      bucket.push_back(entrada.get());
    }
    entrada->id_atributos = id;
  }
  if (!entrada->enlaces.empty()) {
    auto& bucket = dedupe_bufers_[entrada->hash_bufers];
    uint32_t id = 0;
    const size_t bytes = entrada->enlaces.size() * sizeof(DkVtxBufferState);
    for (const EntradaVerticesDk* prev : bucket) {
      if (prev->enlaces.size() == entrada->enlaces.size() &&
          std::memcmp(prev->estado_bufers.data(), entrada->estado_bufers.data(), bytes) == 0) {
        id = prev->id_bufers;
        break;
      }
    }
    if (!id) {
      id = sig_id_bufers_++;
      bucket.push_back(entrada.get());
    }
    entrada->id_bufers = id;
  }
  entrada_actual_ = entrada.get();
  if (clave && entradas_.size() < 4096) {
    entradas_.emplace(clave, std::move(entrada));
  } else {
    // Without a key it is kept anyway (the pointer must stay valid while it is the current one).
    entradas_.emplace(uint64_t(uintptr_t(entrada_actual_)) | (uint64_t(1) << 63), std::move(entrada));
  }
  if (p.vs_entrada_owner && entrada_actual_) {
    *p.vs_entrada_cache = entrada_actual_;
    *p.vs_entrada_owner = this;
  }
  return entrada_actual_;
}

bool RenderDk::CalcularEntrada(const PeticionDibujo& p, EntradaVerticesDk& entrada) {
  const EntradaShader& vs = *p.vs;
  const InfoShader& info = InfoDe(vs);
  if (info.glsl.empty()) {
    return Rechazar(26, "VS without GLSL in the package");
  }
  for (DkVtxAttribState& a : entrada.atributos) {
    a = Ceros<DkVtxAttribState>();
    a.isFixed = 1;  // a location the declaration does not give reads a constant
    a.size = DkVtxAttribSize_4x32;
    a.type = DkVtxAttribType_Float;
  }
  // FH1-nx: the elements the GLSL takes as inputs, at its locations (fh1_dk_entrada.h).
  std::vector<fh1::deko::ElementoFh1> elementos;
  if (const char* motivo = fh1::deko::ElementosFh1(vs, p.vs_microcodigo, info.uso.entradas, elementos)) {
    return Rechazar(21, motivo);
  }
  entrada.n_atributos = uint32_t(info.uso.entradas.size());
  for (const fh1::deko::ElementoFh1& el : elementos) {
    DkVtxAttribSize tamano;
    DkVtxAttribType tipo;
    if (el.entrada.empaquetado != fh1::deko::Empaquetado::kNinguno) {
      // Its bits, which the shader decodes: as a float through the table, as a uint in a per-layout variant.
      tamano = DkVtxAttribSize_1x32;
      tipo = hot_.tabla_entradas ? DkVtxAttribType_Float : DkVtxAttribType_Uint;
    } else {
      bool r11g11b10 = false;
      if (!AtributoDe(el.formato, false, el.con_signo, el.entero, tamano, tipo, r11g11b10)) {
        return Rechazar(300 + el.formato, "vertex format not supported yet");
      }
    }
    if (el.offset < 0 || el.offset >= (1 << 14)) {
      return Rechazar(24, "vertex offset negative or too large");
    }
    uint32_t enlace = 0;
    while (enlace < entrada.enlaces.size() && entrada.enlaces[enlace].ranura != el.ranura) {
      ++enlace;
    }
    if (enlace == entrada.enlaces.size()) {
      if (enlace >= 16) {
        return Rechazar(9, "too many vertex streams");
      }
      entrada.enlaces.push_back({el.ranura, el.zancada});
    } else if (!entrada.enlaces[enlace].zancada) {
      entrada.enlaces[enlace].zancada = el.zancada;
    }
    DkVtxAttribState& a = entrada.atributos[el.ubicacion];
    a = Ceros<DkVtxAttribState>();
    a.bufferId = enlace;
    a.isFixed = 0;
    a.offset = uint32_t(el.offset);
    a.size = tamano;
    a.type = tipo;
    entrada.entradas_vs[el.ubicacion] = el.entrada;
    entrada.lista.push_back({el.ubicacion, enlace, uint32_t(el.offset)});
  }
  // The bound inputs vfetchBound reads (through the memory window), described from the patched fetches too.
  if (info.uso.lee_atados) {
    if (info.uso.atados.empty()) {
      return Rechazar(62, "shader with vfetchBound but no bound input list (package without fh1-bound)");
    }
    if (const char* motivo = fh1::deko::AtadosFh1(vs, p.vs_microcodigo, info.uso.atados, entrada.atados,
                                                  entrada.ranuras_atadas)) {
      return Rechazar(63, motivo);
    }
  }
  // The inputs' table, which the shader reads after SharedConstants (fh1_dk_shaders.h, RemapearEntradas), and for
  // the per-layout variants (fh1_dk_tabla_entradas = false) a hash of the inputs that are not the identity.
  entrada.tabla_entradas = {};
  std::array<uint32_t, 16> claves{};
  bool alguna = false;
  for (uint32_t u = 0; u < 16; ++u) {
    const fh1::deko::EntradaVs& e = entrada.entradas_vs[u];
    entrada.tabla_entradas[u / 2] |= fh1::deko::PalabraEntrada(e) << (u % 2 * 16);
    if (!e.Identidad()) {
      claves[u] = 0x80000000u | e.remapeo | (uint32_t(e.empaquetado) << 12) | (uint32_t(e.con_signo) << 16) |
                  (uint32_t(e.normalizado) << 17);
      alguna = true;
    }
  }
  entrada.clave_entradas = alguna ? (HuellaCorta(claves.data(), sizeof(claves)) | 1) : 0;
  for (size_t b = 0; b < entrada.enlaces.size(); ++b) {
    if (!entrada.enlaces[b].zancada) {
      return Rechazar(25, "vertex stream without a stride");
    }
    entrada.estado_bufers[b] = {entrada.enlaces[b].zancada, 0};
  }
  entrada.hash_atributos =
      entrada.n_atributos ? HuellaCorta(entrada.atributos.data(), entrada.n_atributos * sizeof(DkVtxAttribState)) : 0;
  entrada.mascara_fetch = 0;
  for (uint32_t a = 0; a < entrada.n_atributos && a < 32; ++a) {
    if (!entrada.atributos[a].isFixed) {
      entrada.mascara_fetch |= 1u << a;
    }
  }
  entrada.hash_bufers = !entrada.enlaces.empty()
                            ? HuellaCorta(entrada.estado_bufers.data(), entrada.enlaces.size() * sizeof(DkVtxBufferState))
                            : 0;
  return true;
}

// ---- Framing (the Vulkan backend's CalcularEncuadre; deko3d receives the same numbers: its clip-space y points
// up like Direct3D's, and the library is compiled without -fvk-invert-y). viewport = {x, y, width, height, near,
// far}; the height may come out negative (a flipped target): the recording turns that into a viewport swizzle.

uint32_t RenderDk::CalcularEncuadre(const PeticionDibujo& p, uint32_t vte, uint32_t modo_sc, float viewport[6],
                                    EncuadreRenut& renut, DkScissor& tijera) {
  const uint32_t* r = p.registros;
  // FH1-nx: Renut's rules (sa2-nx render/draw.cpp, ComputeViewportSlow), which its shaders are translated for; the
  // predicated tiles (pixel_origin, a draw cut to its tile) are not here yet.
  const float escala_x = (vte & 0x1) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XSCALE]) : 1.0f;
  float centro_x = (vte & 0x2) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XOFFSET]) : 0.0f;
  const float escala_y = (vte & 0x4) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]) : 1.0f;
  float centro_y = (vte & 0x8) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET]) : 0.0f;
  const float escala_z = (vte & 0x10) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_ZSCALE]) : 1.0f;
  const float centro_z = (vte & 0x20) ? Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_ZOFFSET]) : 0.0f;
  const uint32_t ventana = r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET];
  const int32_t ventana_x = int32_t((ventana & 0x7FFF) << 17) >> 17;
  const int32_t ventana_y = int32_t(((ventana >> 16) & 0x7FFF) << 17) >> 17;
  // Untiled (PeticionDibujo::alto_destilado), the window offset is not applied: the target holds the whole screen.
  if (((modo_sc >> 16) & 0x1) && !p.alto_destilado) {  // vtx_window_offset_enable
    centro_x += float(ventana_x);
    centro_y += float(ventana_y);
  }
  // PA_SU_VTX_CNTL.pix_center 0 (D3D9's centres at integer coordinates): the GPU's positions are the host's plus half
  // a pixel (banjo_renut_half_pixel_offset).
  const float centro_pixel = (r[gr::XE_GPU_REG_PA_SU_VTX_CNTL] & 0x1) ? 0.0f : 0.5f;
  viewport[4] = std::clamp(centro_z, 0.0f, 1.0f);
  viewport[5] = std::clamp(centro_z + escala_z, 0.0f, 1.0f);
  // Guest pixels; the pass is pase_escala_ times that.
  const float ancho_guest = float(g_.pase_ancho) / pase_escala_, alto_guest = float(g_.pase_alto) / pase_escala_;
  renut = EncuadreRenut{};
  renut.pantalla = (vte & 0x0F) != 0x0F || !(escala_x > 0.0f) || !(escala_y < 0.0f);
  if (!renut.pantalla && !((r[gr::XE_GPU_REG_PA_CL_CLIP_CNTL] >> 19) & 0x1)) {
    Avisar(14, "OpenGL clip space (dx_clip_space_def = 0): Z not adjusted");
  }
  if (!renut.pantalla) {
    // SetViewport's rectangle back from its scale and offset.
    viewport[0] = centro_x + centro_pixel - escala_x;
    // FH1-nx: Direct3D's clip space (+y up) as it is (the shaders are built without a y flip): the rectangle's top is
    // at the offset minus the scale and its height is twice the scale, negative for the usual negative YSCALE, which
    // the emission makes a positive height with clip-space y negated. With the height positive, deko3d (origin upper
    // left) drew FH1's scene upside down; screen-space draws (the HUD) map pixels themselves and were right.
    const int32_t voltear_y = hot_.voltear_y;
    // 0 (the default): never. Measured against the PC replay (2026-10-25, Pinyon Shift's --fh1_frame_replay_dump): FH1
    // itself leaves its intermediate textures upside down (1C4E1000, the scene composite, and 1CE2D000, the mask, are on
    // the PC as they are here unflipped) and its last pass turns the picture over; the flipped modes made the stages
    // look upright and the frame wrong. 1 (always), 2 (passes with depth) and 3 (D3D9 pixel centres) were those tries.
    const bool voltear = voltear_y == 1 || (voltear_y == 2 && g_.pase[4] != 0) || (voltear_y == 3 && centro_pixel != 0.0f);
    viewport[1] = centro_y + centro_pixel + (voltear ? -escala_y : escala_y);
    viewport[2] = 2.0f * escala_x;
    viewport[3] = voltear ? 2.0f * escala_y : -2.0f * escala_y;
    renut.tamano[0] = viewport[2];
    renut.tamano[1] = std::fabs(viewport[3]);
  } else {
    viewport[0] = 0.0f;
    viewport[1] = 0.0f;
    viewport[2] = ancho_guest;
    viewport[3] = alto_guest;
    renut.escala[0] = escala_x;
    renut.escala[1] = escala_y;
    renut.desplazamiento[0] = centro_x + centro_pixel;
    renut.desplazamiento[1] = centro_y + centro_pixel;
    renut.tamano[0] = ancho_guest;
    renut.tamano[1] = alto_guest;
  }
  for (uint32_t i = 0; i < 4; ++i) {
    viewport[i] *= pase_escala_;
  }
  tijera = DkScissor{};
  if (viewport[2] < 1.0f || std::abs(viewport[3]) < 1.0f) {
    return 1;
  }
  const uint32_t tl = r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL];
  const uint32_t br = r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR];
  int32_t x0 = int32_t(tl & 0x7FFF), y0 = int32_t((tl >> 16) & 0x7FFF);
  int32_t x1 = int32_t(br & 0x7FFF), y1 = int32_t((br >> 16) & 0x7FFF);
  if (!((tl >> 31) & 0x1) && !p.alto_destilado) {  // window_offset_disable
    x0 += ventana_x;
    y0 += ventana_y;
    x1 += ventana_x;
    y1 += ventana_y;
  }
  if (p.primer_mosaico) {
    y1 = std::max(y1, int32_t(p.alto_destilado));
    // A target wider than the screen is a car's paint (its sides, up to 1882x724, and the 2048x2048 layout): its tiles go
    // on below the screen's 720 rows.
    if (ancho_guest > 1280.0f) {
      y1 = std::max(y1, int32_t(alto_guest));
    }
    if ((vte & 0x0F) == 0x0F &&
        fh1::nativo::TijeraBajoElPrimerMosaico(tl, br, centro_x, escala_x, centro_y, escala_y, x0, y0, x1, y1)) {
      Avisar(69, "a viewport below the first tile: drawn with the viewport's rectangle, not that tile's empty scissor");
    }
  }
  // A screen-space draw's clip space spans the whole target: what a partly enabled transform would clip is cut by the
  // scissor instead.
  if (renut.pantalla && (vte & 0x0F) == 0x0F) {
    x0 = std::max(x0, int32_t(std::floor(centro_x - std::fabs(escala_x))));
    x1 = std::min(x1, int32_t(std::ceil(centro_x + std::fabs(escala_x))));
    y0 = std::max(y0, int32_t(std::floor(centro_y - std::fabs(escala_y))));
    y1 = std::min(y1, int32_t(std::ceil(centro_y + std::fabs(escala_y))));
  }
  if (pase_escala_ != 1.0f) {
    x0 = int32_t(std::floor(float(x0) * pase_escala_));
    y0 = int32_t(std::floor(float(y0) * pase_escala_));
    x1 = int32_t(std::ceil(float(x1) * pase_escala_));
    y1 = int32_t(std::ceil(float(y1) * pase_escala_));
  }
  const uint32_t pase_ancho = g_.pase_ancho, pase_alto = g_.pase_alto;
  x0 = std::clamp(x0, 0, int32_t(pase_ancho));
  x1 = std::clamp(x1, 0, int32_t(pase_ancho));
  y0 = std::clamp(y0, 0, int32_t(pase_alto));
  y1 = std::clamp(y1, 0, int32_t(pase_alto));
  if (x1 <= x0 || y1 <= y0) {
    return 2;
  }
  tijera = DkScissor{uint32_t(x0), uint32_t(y0), uint32_t(x1 - x0), uint32_t(y1 - y0)};
  return 0;
}

// ---- Render targets of a draw. Nothing to close or open: binding others is all a pass change costs.

// fh1_msaa: the pass key's bits 14-15 hold the samples (0: 1x, 1: 2x, 2: 4x).
static uint32_t MuestrasDeClave(uint64_t clave) {
  const uint32_t m = uint32_t(clave >> 14) & 0x3;
  return m == 1 ? 2u : m == 2 ? 4u : 1u;
}

bool RenderDk::EmpezarPase(const uint64_t claves[5], uint32_t pitch, const DkResHandle* lecturas_ps,
                           uint32_t n_lecturas_ps, const DkResHandle* lecturas_vs, uint32_t n_lecturas_vs) {
  EmitirCieloPendiente();  // the deferred sky belongs to the pass that ends here
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  {
    // fh1_dk_volcar_pases: the pass that ends here, its color targets as they are now (the first frame).
    static const std::string pases = "," + std::string(REXCVAR_GET(fh1_dk_volcar_pases)) + ",";
    if (fotograma_ <= 1 && pases.size() > 2 && g_.pase_valido &&
        pases.find("," + std::to_string(g_.pase_serie) + ",") != std::string::npos) {
      const std::array<ImagenDk*, 5> anteriores = imagenes_pase_;
      const uint64_t serie = g_.pase_serie;
      for (uint32_t i = 0; i < 4; ++i) {
        if (anteriores[i]) {
          VolcarImagen(*anteriores[i], uint32_t(serie), ("pass_target" + std::to_string(i)).c_str());
        }
      }
      if (anteriores[4]) {
        VolcarImagen(*anteriores[4], uint32_t(serie), "pass_depth");
      }
    }
  }
  std::array<ImagenDk*, 5> imagenes{};
  for (uint32_t i = 0; i < 4; ++i) {
    if (claves[i]) {
      imagenes[i] = DestinoColor(uint32_t(claves[i] >> 24) & 0xFFF, uint32_t(claves[i] >> 16) & 0xF, pitch,
                                 MuestrasDeClave(claves[i]));
      if (!imagenes[i]) {
        return Rechazar(40, "no color target");
      }
    }
  }
  if (claves[4]) {
    imagenes[4] = DestinoProfundidad(uint32_t(claves[4] >> 24) & 0xFFF, uint32_t(claves[4] >> 16) & 0x1, pitch,
                                     MuestrasDeClave(claves[4]));
    if (!imagenes[4]) {
      return Rechazar(41, "no depth target");
    }
  }
  // A target whose content a resolve without copy gave away gets it back before it is drawn on (the shadow map's car
  // pass, while the shadow minimum applies, gets a pending clear instead).
  uint64_t series_pase[5] = {};
  uint32_t n_series_pase = 0;
  for (ImagenDk* imagen : imagenes) {
    if (imagen) {
      AntesDeCambiarDestino(imagen);  // the front buffer still painted from it gets its copy first
      if ((borrado_entero_ancho_ >= imagen->ancho_h && borrado_entero_alto_ >= imagen->alto_h &&
           (imagen->profundidad ? borrado_entero_z_ : borrado_entero_color_)) ||
          (imagen->borrado_pendiente && AltoDeBorrado(*imagen) >= imagen->alto)) {
        imagen->contenido_invalido = false;  // overwritten whole by this draw or by its pending clear
      }
      RestaurarContenido(*imagen, false);
      series_pase[n_series_pase++] = imagen->serie;
    }
  }
  MarcarPasoBarrera(14);
  // Fuse pass-target WAR/WAW and first-draw texture RAW into one barrier before binding render targets and
  // enabling tiled caching for the pass.
  AntesDe3D(series_pase, n_series_pase, lecturas_ps, n_lecturas_ps, lecturas_vs, n_lecturas_vs);
  MarcarPasoBarrera(15);
  // Creating a target records its first clear and forgets the emitted state: the binding comes after.
  uint32_t ancho = UINT32_MAX, alto = UINT32_MAX;
  DkImageView vistas[4];
  const DkImageView* colores[4] = {};
  uint32_t n = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    if (imagenes[i]) {
      dkImageViewDefaults(&vistas[n], &imagenes[i]->imagen);
      colores[n] = &vistas[n];
      ++n;
      ancho = std::min(ancho, imagenes[i]->ancho_h);  // the image's own pixels (dynamic resolution)
      alto = std::min(alto, imagenes[i]->alto_h);
    }
  }
  DkImageView vista_z;
  if (imagenes[4]) {
    dkImageViewDefaults(&vista_z, &imagenes[4]->imagen);
    ancho = std::min(ancho, imagenes[4]->ancho_h);
    alto = std::min(alto, imagenes[4]->alto_h);
  }
  const uint32_t categoria = CategoriaDeDestino(pitch, claves);  // GPU time by pass type (the C2 report)
  categoria_pase_ = categoria;
  const bool borrar_z = imagenes[4] && imagenes[4]->borrado_pendiente;
  MarcarGpu(borrar_z ? kGpuBorrados : categoria);
  DkCmdBuf cmd = nucleo_.comandos();
  dkCmdBufBindRenderTargets(cmd, colores, n, imagenes[4] ? &vista_z : nullptr);
  {
    // fh1_msaa: the pass's samples (its color and depth targets have the same count).
    const ImagenDk* modelo = imagenes[4] ? imagenes[4] : imagenes[0] ? imagenes[0] : imagenes[1] ? imagenes[1]
                                                       : imagenes[2] ? imagenes[2] : imagenes[3];
    const uint32_t muestras = modelo ? modelo->muestras : 1;
    FijarMuestras(muestras);
    pases_ms_ += muestras > 1;
  }
  MarcarPasoBarrera(16);
  // The clears the game asked for when it resolved, done now that the targets are bound (fh1_dk_borrado_z_aplazado,
  // fh1_dk_borrado_color_aplazado): the depth's ZCULL data starts the pass valid. Only the useful area.
  bool borrado = false;
  for (uint32_t i = 0, indice = 0; i < 4; ++i) {
    if (imagenes[i]) {
      if (imagenes[i]->borrado_pendiente) {
        if (!borrado && !borrar_z) {
          MarcarGpu(kGpuBorrados);
        }
        imagenes[i]->borrado_pendiente = false;
        BorrarFilas(*imagenes[i], indice, 0, AltoDeBorrado(*imagenes[i]));
        borrado = true;
      }
      ++indice;
    }
  }
  if (borrar_z) {
    ImagenDk& z = *imagenes[4];
    z.borrado_pendiente = false;
    BorrarFilas(z, 0, 0, AltoDeBorrado(z));
    borrado = true;
  }
  MarcarPasoBarrera(17);
  if (borrado) {
    MarcarGpu(categoria);
  }
  imagenes_pase_ = imagenes;
  pase_alto_cubierto_ = 0;
  // A new pass for the deferred sky's "first draw of the pass" only when the targets change, not when the same ones
  // are bound again after a copy. Reset the draw count before tiled cache activation so the threshold starts at 1.
  if (borrar_z || std::memcmp(claves_pase_previo_, claves, sizeof(claves_pase_previo_)) != 0) {
    std::copy(claves, claves + 5, claves_pase_previo_);
    dibujos_en_pase_ = 0;
  }
  ActivarTiledCacheSiToca(imagenes, n, ancho, alto);
  // fh1_nativo_sombra_minimo: if this is the car pass of the shadow map, its draws are checked.
  const bool solo_profundidad = pitch >= kLadoSombrasDibujos && claves[4] && !claves[0] && !claves[1] && !claves[2] &&
                                !claves[3];
  pase_coches_sombra_ = imagenes[4] && PaseDeCochesSombra(imagenes[4], solo_profundidad);
  std::copy(claves, claves + 5, g_.pase);
  g_.pase_valido = true;
  g_.pase_ancho = ancho;
  g_.pase_alto = alto;
  ++serie_imagenes_;  // a new pass: the framing cache keys on it
  g_.pase_serie = serie_imagenes_;
  pase_escala_ = 1.0f;
  return true;
}

// ---- The deferred sky

void RenderDk::EmitirCieloPendiente() {
  if (!cielo_pendiente_) {
    return;
  }
  // vinte68: the deferred sky binds its own shaders/state between copy calls at many entry points; the
  // copy-state skip must not survive it (its path does not go through Dibujar entry or OlvidarEstado).
  ++copia_epoca_;
  cielo_pendiente_ = false;
  ++cielo_emitidos_;
  const CieloDk& c = cielo_;
  const Grabado& e = c.estado;
  AntesDe3D(nullptr, 0, e.texturas.data(), e.n_texturas, nullptr, 0);
  DkCmdBuf cmd = nucleo_.comandos();
  // Everything it would have emitted in its own place, from what it left in g_; then nothing tracked holds.
  const DkShader* shaders[2] = {e.vs, e.ps};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufBindRasterizerState(cmd, &e.raster);
  dkCmdBufBindColorState(cmd, &e.color);
  dkCmdBufBindColorWriteState(cmd, &e.mascaras);
  for (uint32_t i = 0; i < 4; ++i) {
    if ((e.color.blendEnableMask >> i) & 0x1) {
      dkCmdBufBindBlendState(cmd, i, &e.mezclas[i]);
    }
  }
  dkCmdBufBindDepthStencilState(cmd, &e.profundidad);
  if (e.profundidad.stencilTestEnable) {
    dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(e.stencil[0] >> 16), uint8_t(e.stencil[0]), uint8_t(e.stencil[0] >> 8));
    dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(e.stencil[1] >> 16), uint8_t(e.stencil[1]), uint8_t(e.stencil[1] >> 8));
  }
  dkCmdBufSetBlendConst(cmd, e.mezcla_constante[0], e.mezcla_constante[1], e.mezcla_constante[2],
                        e.mezcla_constante[3]);
  if (e.raster.depthBiasEnableMask) {
    dkCmdBufSetDepthBias(cmd, e.sesgo[0], 0.0f, e.sesgo[1]);
  }
  dkCmdBufSetPrimitiveRestart(cmd, e.reinicio, 0xFFFFFFFFu);
  const DkViewport v = {e.viewport[0], e.viewport[1], e.viewport[2], e.viewport[3], e.viewport[4], e.viewport[5]};
  dkCmdBufSetViewports(cmd, 0, &v, 1);
  const DkViewportSwizzle sw = {DkSwizzle_PositiveX, e.volteado ? DkSwizzle_NegativeY : DkSwizzle_PositiveY,
                                DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
  dkCmdBufSetScissors(cmd, 0, &e.tijera, 1);
  dkCmdBufBindVtxAttribState(cmd, e.entrada->atributos.data(), e.entrada->n_atributos);
  dkCmdBufBindVtxBufferState(cmd, e.entrada->estado_bufers.data(), uint32_t(e.entrada->enlaces.size()));
  if (e.n_texturas) {
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, e.texturas.data(), e.n_texturas);
  }
  dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, e.ubo[0], kUboBytesVs);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, e.ubo[1], kUboBytesPs);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 2, e.ubo[2], kUboBytesCompartidas);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, e.ubo[2], kUboBytesCompartidas);
  if (e.ventana_base && e.ventana_base != g_.ventana_base) {
    const uint32_t bytes_ventana =
        e.ventana_base == geometria_.gpu() ? uint32_t(geometria_.bytes_total()) : nucleo_.subida_bytes();
    dkCmdBufBindStorageBuffer(cmd, DkStage_Vertex, 15, e.ventana_base, bytes_ventana);
    g_.ventana_base = e.ventana_base;
  }
  for (uint32_t b = 0; b < c.n_bufers; ++b) {
    dkCmdBufBindVtxBuffers(cmd, b, &c.bufers[b], 1);  // one per call (deko3d 0.5.0, see Dibujar)
  }
  if (c.con_indices) {
    dkCmdBufBindIdxBuffer(cmd, c.indices_de_16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32, c.indices);
    dkCmdBufDrawIndexed(cmd, c.primitiva, c.n_indices, 1, 0, -int32_t(c.vmin), 0);
  } else {
    dkCmdBufDraw(cmd, c.primitiva, c.cuenta, 1, 0, 0);
  }
  if (c.hud) [[unlikely]] {
    ++hud_emitidos_;
    ++hud_emitidos_fotograma_;
  }
  RegistrarLecturasPeligros(e.texturas.data(), e.n_texturas);
  for (ImagenDk* destino : imagenes_pase_) {
    if (destino) {
      peligros_.RegistrarEscrituraNoCopia(destino->serie);
    }
  }
  ++dibujos_en_pase_;
  // The next draw emits all of its own state again; the pass stays bound. What it compares without g_.valido (the
  // shaders and the uniform buffers) is what the sky left bound.
  g_.valido = false;
  g_.vtx_mascara = 0;
  g_.idx_dir = 0;
  g_.idx_fmt = UINT32_MAX;
  g_.vs = e.vs;
  g_.ps = e.ps;
  g_.gs = nullptr;
  std::copy(std::begin(e.ubo), std::end(e.ubo), std::begin(g_.ubo));
  g_.ubo_compartidas_fs = e.ubo[2];
  g_.ubo_compartidas_gs = 0;
}

// Once per frame (Presentar): the guard counts the frames in which the dome appears.
void RenderDk::CerrarFotogramaDeLaGuardiaDelCielo() {
  const uint32_t en_este = cielo_guardia_en_fotograma_;
  cielo_guardia_en_fotograma_ = 0;
  if (cielo_guardia_ != kCieloMirando || en_este == 0) {
    return;  // a frame without the dome (menus, loading) says nothing
  }
  cielo_guardia_max_ = std::max(cielo_guardia_max_, en_este);
  if (en_este == 1) {
    ++cielo_guardia_con_uno_;
  }
  if (++cielo_guardia_fotogramas_ < kCieloFotogramasPrueba) {
    return;
  }
  if (cielo_guardia_max_ == 1 && cielo_guardia_con_uno_ >= kCieloFotogramasPrueba) {
    cielo_guardia_ = kCieloAplazando;
    REXLOG_INFO("[deko3d] sky: guard PASSED ({} frames with exactly one dome, never two); the scene's sky "
                "is deferred from now on",
                cielo_guardia_con_uno_);
  } else {
    cielo_guardia_ = kCieloDescartado;
    REXLOG_WARN("[deko3d] sky: guard NOT passed (at most {} domes in a frame, {} of {} with one); nothing "
                "is deferred",
                cielo_guardia_max_, cielo_guardia_con_uno_, cielo_guardia_fotogramas_);
  }
}

// ---- Shaders

RenderDk::InfoShader& RenderDk::InfoDe(const EntradaShader& entrada) {
  if (entrada.dk_info_dueno == this) [[likely]] {
    return *static_cast<InfoShader*>(entrada.dk_info);
  }
  const uint64_t hash_info = CacheDirecta<const EntradaShader*, InfoShader>::HashDe(uint64_t(uintptr_t(&entrada)));
  InfoShader* encontrada = cache_info_.Buscar(&entrada, hash_info);
  if (!encontrada) {
    encontrada = &info_shaders_[&entrada];
    cache_info_.Poner(&entrada, hash_info, encontrada);
  }
  InfoShader& info = *encontrada;
  if (!info.listo) {
    info.listo = true;
    if (entrada.vertices && entrada.shader) {
      struct ListaSaltarVs {
        uint64_t unico = 0;
        uint32_t cuenta = 0;
        std::vector<uint64_t> todos;
      };
      static const ListaSaltarVs saltar = [] {
        ListaSaltarVs res;
        const std::string lista = REXCVAR_GET(fh1_dk_saltar_vs);
        for (size_t i = 0; i < lista.size();) {
          const size_t fin = std::min(lista.find(',', i), lista.size());
          if (fin > i) {
            res.todos.push_back(std::strtoull(lista.substr(i, fin - i).c_str(), nullptr, 16));
          }
          i = fin + 1;
        }
        res.cuenta = uint32_t(res.todos.size());
        if (res.cuenta == 1) res.unico = res.todos[0];
        return res;
      }();
      const uint64_t huella_vs = entrada.shader->huella;
      info.saltar_vs =
          (saltar.cuenta == 1)
              ? (huella_vs == saltar.unico)
              : (saltar.cuenta > 1 &&
                 std::find(saltar.todos.begin(), saltar.todos.end(), huella_vs) != saltar.todos.end());
    }
    // FH1-nx: the container's hash is the package's key (tools/fh1_shader_library.py).
    if (const fh1::deko::PaqueteGlsl::Entrada* e = paquete_.Buscar(entrada.shader->huella)) {
      info.glsl = paquete_.Glsl(*e);
    }
    if (info.glsl.empty() || !fh1::deko::LeerUso(info.glsl, info.uso)) {
      REXLOG_ERROR("[deko3d] {} {:016X}: no GLSL in the package", entrada.vertices ? "VS" : "PS",
                   entrada.shader->huella);
      info.glsl.clear();
    } else {
      if (entrada.vertices && hot_.tabla_entradas) {
        std::string error;
        std::string remapeado = fh1::deko::RemapearEntradas(info.glsl, &error);
        if (!error.empty()) {
          REXLOG_ERROR("[deko3d] VS {:016X}: inputs not rebuilt: {}", entrada.shader->huella, error);
          info.glsl.clear();
          entrada.dk_info = &info;
          entrada.dk_info_dueno = this;
          return info;
        }
        info.glsl = std::move(remapeado);
      }
      info.declaradas = fh1::deko::ConstantesDeclaradas(info.glsl);
      info.booleanos.clear();
      info.mascara_entradas = 0;
      info.tiene_ranuras_atadas = false;
      bool tiene_903 = false;
      bool tiene_900 = false;
      for (const fh1::deko::ConstanteEspecializacion& d : info.declaradas) {
        if (d.id >= fh1::deko::kConstanteEntradas && d.id < fh1::deko::kConstanteEntradas + 16) {
          info.mascara_entradas |= uint16_t(1u << (d.id - fh1::deko::kConstanteEntradas));
        } else if (d.id >= fh1::deko::kConstanteRanurasAtadas && d.id < fh1::deko::kConstanteRanurasAtadas + 4) {
          info.tiene_ranuras_atadas = true;
        } else if (d.id == 903u) {
          tiene_903 = true;
        } else if (d.id == 900u) {
          tiene_900 = true;
        } else if (d.id >= 1000 && d.id <= 1255 && info.booleanos.size() < 16) {
          info.booleanos.push_back(uint16_t(d.id - 1000));
        }
      }
      if (!entrada.vertices) {
        // On Switch the shader library has no SPIR-V (only deko3d_glsl.bin), so ShadersNativos::ContarKills
        // conservatively marks all PS as descarta=true. Count GLSL `discard;` statements beyond the generated
        // 903 (alpha-test) and 900 (blend-skip) guards once per shader so fh1_nativo_sin_ps_sin_color works.
        const uint32_t esperados = uint32_t(tiene_903) + uint32_t(tiene_900);
        uint32_t descartes = 0;
        const std::string_view sv = info.glsl;
        for (size_t pos = 0; (pos = sv.find("discard", pos)) != std::string_view::npos; pos += 7) {
          const auto es_id = [](char ch) {
            const unsigned char u = static_cast<unsigned char>(ch);
            return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '_';
          };
          const bool ini_ok = pos == 0 || !es_id(sv[pos - 1]);
          size_t fin = pos + 7;
          while (fin < sv.size() && (sv[fin] == ' ' || sv[fin] == '\t')) ++fin;
          if (ini_ok && fin < sv.size() && sv[fin] == ';') {
            ++descartes;
            if (descartes > esperados) break;
          }
        }
        info.descarta_glsl = descartes > esperados;
        info.escribe_z_glsl = sv.find("gl_FragDepth") != std::string_view::npos;
        info.constante_alfa = fh1::deko::ConstanteDeAlfa(sv);
        // Detect unnormalized pixel-coordinate texture fetches dividing by textureSize/g_UboTexSize
        // (e.g. pause-menu 1280x720 Gaussian blurs). Under dynamic resolution, physical textureSize()
        // is smaller than guest size, squeezing the image into [0..escala] and edge-clamping the rest;
        // feeding guest dimensions via UBO 3 (908 = 1) keeps UVs exact at every DR scale.
        info.txq_sin_normalizar = false;
        if (info.uso.txq != 0 && sv.find("g_UboTexSize") != std::string_view::npos) {
          for (size_t pos = 0; (pos = sv.find("g_UboTexSize", pos)) != std::string_view::npos; pos += 12) {
            const size_t win_ini = pos > 72 ? pos - 72 : 0;
            const std::string_view pre = sv.substr(win_ini, pos - win_ini);
            const size_t slash = pre.rfind(" / ");
            if (slash == std::string_view::npos) continue;
            const std::string_view after_slash = pre.substr(slash + 3);
            if (after_slash.find("uvec2(") == std::string_view::npos) continue;
            // Ignore constant small texel offsets like `vec2(0.5) /` or `vec2(1.5, -0.5) /`.
            const std::string_view before_slash = pre.substr(0, slash);
            bool es_const_vec2 = false;
            const size_t v2 = before_slash.rfind("vec2(");
            if (v2 != std::string_view::npos && !before_slash.empty() && before_slash.back() == ')') {
              es_const_vec2 = true;
              for (size_t j = v2 + 5; j + 1 < before_slash.size(); ++j) {
                const char ch = before_slash[j];
                if (!((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '+' || ch == ',' || ch == ' ')) {
                  es_const_vec2 = false;
                  break;
                }
              }
            }
            if (!es_const_vec2) {
              info.txq_sin_normalizar = true;
              break;
            }
          }
        }
      }
      static constexpr uint16_t kTipos[3] = {12, 13, 14};
      const uint32_t n_tex = std::min<uint32_t>(uint32_t(info.uso.texturas.size()), 32u);
      info.n_texturas_pre = uint8_t(n_tex);
      uint32_t mascara_tex = 0;
      for (uint32_t k = 0; k < n_tex; ++k) {
        const fh1::deko::UsoShader::Textura& t = info.uso.texturas[k];
        if (t.textura == fh1::deko::kSinPalabra) {
          info.texturas_pre[k] = {0u, 0u, 0u};
        } else {
          const uint16_t tipo = kTipos[std::min<uint32_t>(t.textura / 128u, 2u)];
          const uint8_t registro = uint8_t((t.textura % 128u) / 4u);
          const uint8_t registro_sampler =
              t.sampler == fh1::deko::kSinPalabra ? registro : uint8_t(((t.sampler - 384u) / 4u) % 32u);
          info.texturas_pre[k] = {tipo, registro, registro_sampler};
          mascara_tex |= (1u << registro) | (1u << registro_sampler);
        }
      }
      info.mascara_ranuras_tex = mascara_tex;
    }
  }
  entrada.dk_info = &info;
  entrada.dk_info_dueno = this;
  return info;
}

// Points (1), lines (2, 3), rectangles (8) and quads (12) are not polygons: always front-facing, so the back-face stencil is
// not theirs (xenia's IsPrimitivePolygonal). Used by the stencil state and by the no-op stencil test.
static constexpr bool EsPoligono(uint32_t tipo) { return tipo != 1 && tipo != 2 && tipo != 3 && tipo != 8 && tipo != 12; }

// FH1-nx (2026-11-23): the Xenos booleans (ids 1000 + n, n the boolean's index, VS 0-127 and PS 128-255) a shader declares, each
// with the draw's own bit from the shared block's boolean words (BOOL_BIT(n): word n / 32, bit n % 32); appended to `valores`
// from `n` (info.booleanos is already capped at 16). Returns the new count.
static inline size_t AnadirBooleanos(std::span<const uint16_t> booleanos, const uint32_t* compartidas,
                                     fh1::deko::ConstanteEspecializacion* valores, size_t n) {
  for (const uint16_t b : booleanos) {
    valores[n++] = {uint32_t(1000 + b), (compartidas[kPalabraBooleanos + (b >> 5)] >> (b & 31)) & 1u};
  }
  return n;
}

// The same shader, constants and inputs' key as the previous call of its kind (a vertex or a pixel shader, specialised or
// generic): the answer is the last one (it was 4.8 % of the recorder's samples with InfoDe's 2.2 %: draws of one material
// repeat them). Only a shader that was found is kept; the DkShaders never move or go (cargados_ is never erased).
const DkShader* RenderDk::ShaderDe(const EntradaShader& entrada, const InfoShader& info,
                                   std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                   const EntradaVerticesDk* entrada_vs, bool especulativa) {
  const uint32_t via = uint32_t((uint64_t(uintptr_t(&entrada)) * 0x9E3779B97F4A7C15ull) >> 58);
  UltimaBusquedaShader& u = ultima_busqueda_[(entrada.vertices ? 0 : 2) + (especulativa ? 1 : 0)][via];
  const uint64_t clave_entradas = entrada_vs ? entrada_vs->clave_entradas : 0;
  if (u.resultado && u.entrada == &entrada && u.n == valores.size() && u.clave_entradas == clave_entradas &&
      std::memcmp(u.valores.data(), valores.data(), valores.size_bytes()) == 0) {
    return u.resultado;
  }
  const DkShader* encontrado = ShaderDeLento(entrada, info, valores, entrada_vs, especulativa);
  if (encontrado && valores.size() <= u.valores.size()) {
    u.entrada = &entrada;
    u.n = uint32_t(valores.size());
    u.clave_entradas = clave_entradas;
    std::memcpy(u.valores.data(), valores.data(), valores.size_bytes());
    u.resultado = encontrado;
  }
  return encontrado;
}

const DkShader* RenderDk::ShaderDeLento(const EntradaShader& entrada, const InfoShader& info,
                                        std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                        const EntradaVerticesDk* entrada_vs, bool especulativa) {
  if (info.glsl.empty()) {
    return nullptr;
  }
  // The variant is decided by the declared constants whose value differs from the default (what Variante writes);
  // a vertex shader's inputs are rebuilt from a table, the same text for any declaration, or with
  // fh1_dk_tabla_entradas = false by the inputs it rebuilds in its text.
  const bool fijas = !hot_.tabla_entradas && entrada.vertices && entrada_vs && entrada_vs->clave_entradas;
  // The variant of these values (fh1_dk_variante.h): memoised by the draw's whole list of values.
  const uint64_t variante =
      memo_variantes_.Variante(&entrada, info.declaradas, valores, fijas ? entrada_vs->clave_entradas : 0);
  const ClaveCargado clave{&entrada, variante};
  const uint64_t hash_cargado = Mezclar64(uint64_t(uintptr_t(&entrada)) ^ variante);
  if (const std::unique_ptr<DkShader>* c = cache_cargados_.Buscar(clave, hash_cargado)) {
    return c->get();
  }
  // A variant the compile limit turned away is not built again for a few frames (its GLSL would use the frame's budget every
  // frame and keep the variants the cache already has from loading); one array probe, before the maps: a draw met it.
  Diferida& diferida = diferidas_[hash_cargado >> (64 - kBitsDiferidas)];
  if (especulativa && diferida.clave == clave && fotograma_ < diferida.hasta) {
    ++dibujos_esperando_shader_;
    return nullptr;
  }
  if (const auto it = cargados_.find(clave); it != cargados_.end()) {
    cache_cargados_.Poner(clave, hash_cargado, &it->second);
    return it->second.get();
  }
  // Compiling in the background: nothing to do until the swap brings it into the cache (the text is not made again
  // for every draw that waits: tens of KB of GLSL each).
  if (const auto it = esperando_compilacion_.find(clave); it != esperando_compilacion_.end()) {
    if (!cache_.Buscar({it->second, 0, 0})) {
      ++dibujos_esperando_shader_;
      return nullptr;
    }
    esperando_compilacion_.erase(it);
  }
  if (especulativa && textos_especulativos_cuadro_ >= kTextosPorCuadro) {
    ++dibujos_esperando_shader_;
    return nullptr;
  }
  if (especulativa && nucleo_.CodigoUsadoPorMil() >= kCodigoLlenoPorMil) {
    // The code block is bump allocated and never freed: past 80 % only the generic shaders still go in.
    static bool avisado = false;
    if (!avisado) {
      avisado = true;
      REXLOG_WARN("[deko3d] shader code memory is {}.{} % full: specialised variants (output masks, booleans, colour trims) "
                  "are no longer loaded, the generic shaders draw instead (the report's last line has the figures)",
                  nucleo_.CodigoUsadoPorMil() / 10, nucleo_.CodigoUsadoPorMil() % 10);
    }
    ++dibujos_esperando_shader_;
    return nullptr;
  }
  textos_especulativos_cuadro_ += especulativa;
  char nombre[64];
  std::snprintf(nombre, sizeof(nombre), "%s %016llX %016llX", entrada.vertices ? "VS" : "PS",
                (unsigned long long)entrada.shader->huella, (unsigned long long)variante);
  std::string texto = fh1::deko::Variante(info.glsl, info.declaradas, valores);
  if (fijas) {
    std::string error;
    texto = fh1::deko::RemapearEntradasFijas(texto, entrada_vs->entradas_vs, &error);
    if (!error.empty()) {
      REXLOG_ERROR("[deko3d] {}: inputs not rebuilt: {}", nombre, error);
      cargados_.emplace(clave, nullptr);
      return nullptr;
    }
  }
  // The DKSH cache by the text itself: the same text is the same DKSH.
  const deko::CacheDksh::Clave clave_cache{fh1::deko::Fnv1a64(texto), 0, 0};
  auto cargar = [&](const std::vector<uint8_t>& dksh) -> const DkShader* {
    auto shader = std::make_unique<DkShader>();
    if (!nucleo_.CargarShader(*shader, dksh, nombre)) {
      shader.reset();
    }
    const DkShader* puntero = shader.get();
    if (puntero) {
      // For the GPU profile: uam's DkshHeader (code_sz at 12, programs_off at 16) and the program header's num_gprs
      // (at 8) and per_warp_scratch_sz (at 20).
      DatosShaderDk datos{entrada.shader->huella, entrada.numero, uint32_t(variante), uint32_t(variante >> 32),
                          entrada.vertices};
      uint32_t cabecera[6] = {};
      if (dksh.size() >= sizeof(cabecera)) {
        std::memcpy(cabecera, dksh.data(), sizeof(cabecera));
        datos.bytes_codigo = cabecera[3];
        uint32_t programa[6] = {};
        if (uint64_t(cabecera[4]) + sizeof(programa) <= dksh.size()) {
          std::memcpy(programa, dksh.data() + cabecera[4], sizeof(programa));
          datos.registros = programa[2];
          datos.scratch = programa[5];
          // Port 519/sasrt-nx (vsInputMask): extract SPH imap_generic_vector (words 6-9, 4 bits/attr) for vertex
          // shaders so unread vertex attributes can be bound as fixed zero (zero vertex fetch DRAM reads).
          // Not on the Switch 2: its programs' header is another one, and every attribute counts as read (the default).
#if !defined(__SWITCH2__)
          if (entrada.vertices && programa[0] == 0) {
            const uint64_t sph = uint64_t(cabecera[2]) + programa[1];
            uint32_t w[10] = {};
            if (sph + sizeof(w) <= dksh.size()) {
              std::memcpy(w, dksh.data() + sph, sizeof(w));
              if ((w[0] & 0x1Fu) == 1u && ((w[0] >> 10) & 0xFu) == 1u) {
                uint32_t used = 0;
                for (uint32_t a = 0; a < 32; ++a) {
                  used |= uint32_t(((w[6 + a / 8] >> ((a % 8) * 4)) & 0xFu) != 0) << a;
                }
                datos.vs_inputs = used;
              }
            }
          }
#endif
        }
      }
      datos_shaders_[puntero] = datos;
    }
    cargados_.emplace(clave, std::move(shader));
    return puntero;
  };
  if (const std::vector<uint8_t>* dksh = cache_.Buscar(clave_cache)) {
    ++aciertos_cache_;
    return cargar(*dksh);
  }
  // The recipe of this variant, for the PC tool's list (variantes_nuevas_), once: also for one that waits its turn.
  const auto anotar_receta = [&]() {
    if (!recetas_anotadas_.insert(clave).second) {
      return;
    }
    char linea[96];
    std::snprintf(linea, sizeof(linea), "%c %016llX", entrada.vertices ? 'V' : 'P',
                  (unsigned long long)entrada.shader->huella);
    variantes_nuevas_ += linea;
    char separador = ' ';
    for (const fh1::deko::ConstanteEspecializacion& v : valores) {
      std::snprintf(linea, sizeof(linea), "%c%u=%u", separador, v.id, v.valor);
      variantes_nuevas_ += linea;
      separador = ',';
    }
    if (fijas) {
      separador = ' ';
      for (const fh1::deko::EntradaVs& e : entrada_vs->entradas_vs) {
        std::snprintf(linea, sizeof(linea), "%c%03X%u%u%u", separador, unsigned(e.remapeo),
                      unsigned(e.empaquetado), e.con_signo ? 1u : 0u, e.normalizado ? 1u : 0u);
        variantes_nuevas_ += linea;
        separador = ',';
      }
    }
    variantes_nuevas_ += '\n';
  };
  // A new speculative compile starts at most every 500 ms: the compile thread (core 0, the game's main thread's priority)
  // took 90-100 % of a core for 18 minutes in veinte39, and the output masks (905) make a variant for each pair of vertex
  // and pixel shaders a race meets. The generic shader draws the same pixels meanwhile; the variants stay in the DKSH cache,
  // and fh1_variants.txt lists them for the PC (tools/dksh_precompile --list).
  if (especulativa && !PuedeCompilar(compilaciones_encoladas_, compilaciones_terminadas_, deko::AhoraNs(),
                                     ultima_compilacion_especulativa_ns_)) {
    diferida = {clave, fotograma_ + kCuadrosDeEspera};
    anotar_receta();
    ++dibujos_esperando_shader_;
    return nullptr;
  }
  anotar_receta();
  // FH1-nx: in the background (fh1_dk_compilar_en_fondo): the draws that need it are skipped until the swap that
  // collects it (RecogerCompilaciones), instead of stopping the ring thread for 0.1-1 s a shader (the first race
  // compiled ~80 in its first minute). Nothing goes into cargados_ meanwhile, so the next draw looks again. A shader
  // that does not compile stays queued in en_fondo_ and is never drawn, as one that fails on the spot.
  // Not so for the shaders that draw a car's lighting cubes (CorregirIndiceCuboEnBucle's, or localarr2's split text): the
  // game draws those faces once, on a loading screen, and a skipped one leaves the car wrongly lit until the next visit.
  // Nor while the game makes a picture it keeps (a paint job, a car's or a design's thumbnail, a photo): drawn once too.
#ifdef FH1_REPLAY
  constexpr bool imagen_unica = false;
#else
  // (A specialised variant can wait: its generic shader draws.)
  const bool imagen_unica = !especulativa && (forza::readback_wait::HasColorRequest() ||
                                              forza::readback_wait::HasLiveryRequest() || fotograma_ < pintura_hasta_);
#endif
  if (hot_.compilar_en_fondo && !imagen_unica && (entrada.vertices || (texto.find(") & 1u]") == std::string::npos &&
                                                    texto.find(") & 1u) == 0u)") == std::string::npos))) {
    esperando_compilacion_.emplace(clave, clave_cache.huella);
    if (en_fondo_.emplace(clave_cache.huella, true).second) {
      ++compilaciones_encoladas_;
      if (especulativa) {
        ultima_compilacion_especulativa_ns_ = deko::AhoraNs();
      }
      compilador_.Encolar(entrada.vertices, std::move(texto),
                          [bandeja = bandeja_, clave_cache](deko::Compilador::Resultado r) {
                            std::lock_guard<std::mutex> cerrojo(bandeja->candado);
                            if (r.ok) {
                              bandeja->hechas.emplace_back(clave_cache, std::move(r.dksh));
                            } else {
                              ++bandeja->fallidas;
                            }
                          },
                          false);  // async background compile: never preempt gameplay or skip duty-cycle rest
    }
    ++dibujos_esperando_shader_;
    return nullptr;
  }
  // On the spot (it blocks the ring thread for one compile: ~40-100 ms on the console).
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado r = compilador_.Compilar(entrada.vertices, texto);
  if (!r.ok) {
    REXLOG_ERROR("[deko3d] {}: uam does not compile it: {}", nombre, r.log);
    cargados_.emplace(clave, nullptr);
    return nullptr;
  }
  ++compilados_en_el_acto_;
  if (compilados_en_el_acto_ <= 64) {
    // uam's DkshHeader (programs_off at 16) and the program header's num_gprs (8) and per_warp_scratch_sz (20).
    uint32_t cabecera[6] = {}, programa[6] = {};
    if (r.dksh.size() >= sizeof(cabecera)) {
      std::memcpy(cabecera, r.dksh.data(), sizeof(cabecera));
      if (uint64_t(cabecera[4]) + sizeof(programa) <= r.dksh.size()) {
        std::memcpy(programa, r.dksh.data() + cabecera[4], sizeof(programa));
      }
    }
    REXLOG_INFO("[deko3d] {} compiled on the spot in {:.1f} ms ({} bytes of DKSH, {} registers, {} bytes of scratch "
                "per warp)",
                nombre, double(deko::AhoraNs() - inicio) / 1e6, r.dksh.size(), programa[2], programa[5]);
  }
  cache_propia_.Anadir(clave_cache, r.dksh);
  cache_.Anadir(clave_cache, r.dksh);
  cache_sucia_ = true;
  return cargar(r.dksh);
}

void RenderDk::RecogerCompilaciones() {
  std::vector<std::pair<deko::CacheDksh::Clave, std::vector<uint8_t>>> hechas;
  uint32_t fallidas = 0;
  {
    std::lock_guard<std::mutex> cerrojo(bandeja_->candado);
    hechas.swap(bandeja_->hechas);
    fallidas = bandeja_->fallidas;
    bandeja_->fallidas = 0;
  }
  compilaciones_terminadas_ += hechas.size() + fallidas;
  textos_especulativos_cuadro_ = 0;  // RecogerCompilaciones runs once a frame (Swap)
  if (!hechas.empty() || (provisionales_pendientes_ && (fotograma_ & 7u) == 0)) {
    ++generacion_shaders_;
    provisionales_pendientes_ = false;
    dvs_mru_ = {};
    dps_mru_ = {};
    dvs_mru_orden_ = {0, 1, 2, 3};
    dps_mru_orden_ = {0, 1, 2, 3};
    cache_bool_vs_ = {};
    cache_bool_ps_ = {};
    ultimo_dvs_ = {};
    previo_dvs_ = {};
    ultimo_dps_ = {};
    previo_dps_ = {};
    ultimo_dps_rapido_valido_ = false;
  }
  for (auto& [clave, dksh] : hechas) {
    cache_propia_.Anadir(clave, dksh);
    cache_.Anadir(clave, std::move(dksh));
    ++compilados_en_fondo_;
    cache_sucia_ = true;
  }
  if (fallidas) {
    REXLOG_WARN("[deko3d] {} background shader compiles failed (their draws are not drawn)", fallidas);
  }
}

void RenderDk::RefrescarCalientes() {
  hot_.voltear_y = REXCVAR_GET(fh1_dk_voltear_y);
  hot_.volcar_copia = REXCVAR_GET(fh1_dk_volcar_copia);
  hot_.sombras_sesgo_const = REXCVAR_GET(fh1_nativo_sombras_sesgo_constante);
  hot_.sombras_sesgo_pend = REXCVAR_GET(fh1_nativo_sombras_sesgo_pendiente);
  hot_.tiled_cache_min_dibujos = REXCVAR_GET(fh1_dk_tiled_cache_min_dibujos);
  hot_.tabla_entradas = REXCVAR_GET(fh1_dk_tabla_entradas) ? 1 : 0;
  hot_.compilar_en_fondo = REXCVAR_GET(fh1_dk_compilar_en_fondo) ? 1 : 0;
  hot_.anticipar_geometria = REXCVAR_GET(fh1_dk_geometria_anticipar) ? 1 : 0;
  hot_.saltar_invisibles = REXCVAR_GET(fh1_nativo_saltar_invisibles) ? 1 : 0;
  hot_.omitir_cull_ambos = REXCVAR_GET(fh1_dk_omitir_cull_ambos) ? 1 : 0;
  hot_.sin_ps_sin_color = REXCVAR_GET(fh1_nativo_sin_ps_sin_color) ? 1 : 0;
  hot_.ps_solo_alfa = REXCVAR_GET(fh1_nativo_ps_solo_alfa) ? 1 : 0;
  hot_.sombras_sin_veg = REXCVAR_GET(fh1_sombras_sin_vegetacion) ? 1 : 0;
  hot_.lejanas_sin_veg = REXCVAR_GET(fh1_sombras_lejanas_sin_vegetacion) ? 1 : 0;
  hot_.alias_mascara = REXCVAR_GET(fh1_dk_alias_mascara) ? 1 : 0;
  hot_.recorte_faros = REXCVAR_GET(fh1_dk_recorte_faros) ? 1 : 0;
  hot_.aplazar_cielo = REXCVAR_GET(fh1_nativo_cielo_aplazado) ? 1 : 0;
  hot_.stencil_inerte = REXCVAR_GET(fh1_dk_stencil_inerte) ? 1 : 0;
  hot_.solo_posicion = REXCVAR_GET(fh1_dk_vs_solo_posicion) ? 1 : 0;
  hot_.especializar_vs = REXCVAR_GET(fh1_dk_vs_especializar) ? 1 : 0;
  hot_.especializar_entradas = REXCVAR_GET(fh1_dk_vs_especializar_entradas) ? 1 : 0;
  hot_.booleanos_constantes = REXCVAR_GET(fh1_dk_booleanos_constantes) ? 1 : 0;
  hot_.salidas_vs = REXCVAR_GET(fh1_dk_vs_salidas) ? 1 : 0;
  hot_.z_temprana = REXCVAR_GET(fh1_nativo_z_temprana) ? 1 : 0;
  hot_.z_temprana_opacos = REXCVAR_GET(fh1_dk_z_temprana_opacos) ? 1 : 0;
  hot_.alfa_constante = REXCVAR_GET(fh1_dk_alfa_constante) ? 1 : 0;
  hot_.recorte_salidas = REXCVAR_GET(fh1_dk_recorte_salidas) ? 1 : 0;
  hot_.mezcla_salto = REXCVAR_GET(fh1_dk_mezcla_salto) ? 1 : 0;
  hot_.enlace_parcial = REXCVAR_GET(fh1_dk_enlace_parcial) ? 1 : 0;
  hot_.por_diferencias = REXCVAR_GET(fh1_dk_constantes_por_diferencias) ? 1 : 0;
  hot_.por_sucias = REXCVAR_GET(fh1_dk_constantes_sucias) ? 1 : 0;
  hot_.perfil_variantes = REXCVAR_GET(fh1_dk_perfil_variantes) ? 1 : 0;
  hot_.perfil_barrera = REXCVAR_GET(fh1_dk_perfil_barrera) ? 1 : 0;
  hot_.cubo_mip_directo = REXCVAR_GET(fh1_dk_cubo_mip_directo) ? 1 : 0;
}

// ---- Out-of-line draw helpers (keep RenderDk::Dibujar's hot I-cache body compact even without PGO)

[[gnu::noinline, gnu::cold]] void RenderDk::CortarEtapaLento(uint32_t etapa, uint64_t& marca_etapa,
                                                             uint64_t& espera_etapa) {
  const uint64_t ahora = deko::AhoraNs(), espera = nucleo_.NsEsperandoValla();
  const uint64_t delta = (ahora - marca_etapa) - (espera - espera_etapa);
  ns_etapas_[etapa] += delta;
  // vinte66: the same sampled time by pass category (the recorder cost the per-pass GPU line cannot see).
  ns_cat_[std::min<uint32_t>(categoria_pase_, kGpuCategorias - 1)] += delta;
  marca_etapa = ahora;
  espera_etapa = espera;
}

[[gnu::noinline, gnu::hot]] void RenderDk::ResolverRanuraFetchLento(const uint32_t* fetch, uint16_t tipo, uint64_t sgen,
                                                                     CacheRanuraFetch& rf, bool forzar) {
  // 4-way set-associative 2K fetch memo (164 KiB, fits in Switch L2) with match-first probing.
  CacheFetchSet& conjunto = cache_fetch_sets_[(ClaveFetch(fetch) ^ tipo) & (kCacheFetchSets - 1)];
  CacheFetch* encontrado = nullptr;
  CacheFetch* mismo = nullptr;
  for (uint32_t via = 0; via < 4; ++via) {
    CacheFetch& cand = conjunto.vias[via];
    if (cand.tipo == tipo && FetchIgual24(cand.fetch.data(), fetch) && cand.generacion == generacion_texturas_ &&
        (!cand.es_resuelta || cand.generacion_resueltas == generacion_resueltas_)) {
      mismo = &cand;
      if (fotograma_ <= cand.valido_hasta && FrescuraSuficiente(cand.validado_entero, fotograma_, forzar)) {
        encontrado = &cand;
        break;
      }
    }
  }
  if (!encontrado) {
    CacheFetch& cache = mismo ? *mismo : conjunto.vias[conjunto.victima & 3u];
    if (!mismo) {
      conjunto.victima = uint8_t((conjunto.victima + 1u) & 3u);
    }
    bool puntual = false;
    bool es_resuelta = false;
    bool fresco = false;
    uint32_t ancho = 0, alto = 0;
    uint32_t tex_slot_id = UINT32_MAX;
    uint64_t valido_hasta = fotograma_;
    const uint32_t ranura =
        PrepararTextura(fetch, tipo, ancho, alto, puntual, valido_hasta, es_resuelta, forzar, &fresco, &tex_slot_id);
    cache.valido_hasta = valido_hasta;
    cache.sampler = SamplerDe(fetch, puntual);
    cache.ranura = ranura;
    cache.ancho = ancho;
    cache.alto = alto;
    cache.tex_slot_id = tex_slot_id;
    cache.tipo = tipo;
    cache.fotograma = fotograma_;
    cache.generacion = generacion_texturas_;
    cache.generacion_resueltas = generacion_resueltas_;
    cache.es_resuelta = es_resuelta;
    cache.validado_entero = PruebaDeFrescura(fresco, fotograma_);
    std::memcpy(cache.fetch.data(), fetch, sizeof(cache.fetch));
    encontrado = &cache;
  }
  const CacheFetch& cache = *encontrado;
  rf.slot_gen = sgen;
  rf.generacion = generacion_texturas_;
  rf.generacion_resueltas = generacion_resueltas_;
  rf.valido_hasta = cache.valido_hasta;
  rf.ranura = cache.ranura;
  rf.sampler = cache.sampler;
  rf.ancho = cache.ancho;
  rf.alto = cache.alto;
  rf.formato = fetch[1] & 0x3F;
  rf.tex_slot_id = cache.tex_slot_id;
  rf.tipo = tipo;
  rf.es_resuelta = cache.es_resuelta;
  rf.validado_entero = cache.validado_entero;
}

// The entry's resolved textures looked up again (their images swap several times a frame and hold for one frame at
// most); its memory textures and samplers stay as they are. False: one of them is no resolved texture any more.
[[gnu::noinline, gnu::hot]] bool RenderDk::RefrescarResueltasPs(EntradaTexturasPs& e, const uint32_t* r,
                                                               const InfoShader& info) {
  const uint64_t generacion = generacion_resueltas_;  // a lookup may move it: then this draw's answer is not kept
  for (uint32_t m = e.resuelta_mask; m; m &= m - 1) {
    const uint32_t k = uint32_t(__builtin_ctz(m));
    const InfoShader::TexturaPre t = info.texturas_pre[k];
    CacheRanuraFetch& rf = cache_ranura_fetch_[t.registro];
    const uint64_t sgen = fetch_slot_gen_[t.registro];
    if (!(rf.slot_gen == sgen && rf.generacion == generacion_texturas_ &&
          (!rf.es_resuelta || rf.generacion_resueltas == generacion_resueltas_) && fotograma_ <= rf.valido_hasta &&
          rf.tipo == t.tipo && FrescuraSuficiente(rf.validado_entero, fotograma_, exigir_frescas_))) {
      ResolverRanuraFetchLento(r + kRegFetch + t.registro * 6, t.tipo, sgen, rf, exigir_frescas_);
    }
    if (!rf.es_resuelta || !rf.ancho) [[unlikely]] {
      return false;
    }
    const uint32_t sampler = t.registro_sampler == t.registro ? rf.sampler : e.texturas[k] >> 20;
    const DkResHandle handle = dkMakeTextureHandle(rf.ranura, sampler);
    if (handle != e.texturas[k]) {
      e.texturas[k] = handle;
      e.version = ++texturas_ps_version_;
      e.peligro_ok_escritura = e.peligro_ok_ranuras = e.peligro_reg_barrera = e.peligro_reg_ranuras = 0;
    }
    e.tex_slot_ids[k] = rf.tex_slot_id;
    if (k == 0) {
      e.tex0 = {rf.ancho, rf.alto, rf.formato, sampler};
    }
  }
  e.generacion_resueltas = generacion;
  e.fotograma_resueltas = fotograma_;
  return true;
}

[[gnu::noinline, gnu::hot]] void RenderDk::EnlazarTexturas(const uint32_t* r, const InfoShader& info,
                                                 std::array<DkResHandle, 32>& handles, uint32_t& n,
                                                 uint64_t* valido_hasta_out, uint32_t* mascara_out,
                                                 bool* tiene_resuelta_out, uint32_t (*txq_dims_out)[4],
                                                 uint32_t& tex0_ancho, uint32_t& tex0_alto,
                                                 uint32_t& tex0_formato, uint32_t& tex0_sampler,
                                                 bool forzar, bool* frescas_out,
                                                 uint32_t* resuelta_mask_out,
                                                 uint32_t* tex_slot_ids_out) {
  n = info.n_texturas_pre;
  uint64_t valido_min = UINT64_MAX;
  bool alguna_resuelta = false;
  uint32_t resuelta_mask = 0;
  bool todas_frescas = true;
  const auto* texs = info.texturas_pre.data();
  for (uint32_t k = 0; k < n; ++k) {
    const InfoShader::TexturaPre t = texs[k];
    if (!t.tipo) [[unlikely]] {
      handles[k] = dkMakeTextureHandle(VaciaDe(12), 0);
      if (tex_slot_ids_out) {
        tex_slot_ids_out[k] = UINT32_MAX;
      }
      if (txq_dims_out) {
        txq_dims_out[k][0] = 1u;
        txq_dims_out[k][1] = 1u;
        txq_dims_out[k][2] = 1u;
        txq_dims_out[k][3] = 0u;
      }
      continue;
    }
    const uint16_t tipo = t.tipo;
    const uint32_t registro = t.registro;
    const uint32_t registro_sampler = t.registro_sampler;
    CacheRanuraFetch& rf = cache_ranura_fetch_[registro];
    const uint64_t sgen = fetch_slot_gen_[registro];
    uint32_t ranura_tex = 0;
    uint32_t ancho_tex = 0;
    uint32_t alto_tex = 0;
    uint32_t formato_tex = 0;
    uint32_t tex_slot_id = UINT32_MAX;
    uint64_t valido_tex = fotograma_;
    uint32_t sampler = 0;
    if (rastrear_slice_cubo_) [[unlikely]] {
      const uint32_t* f_directo = r + kRegFetch + registro * 6;
      bool puntual = false;
      bool es_resuelta = false;
      bool fresco = false;
      ranura_tex = PrepararTextura(f_directo, tipo, ancho_tex, alto_tex, puntual, valido_tex, es_resuelta, forzar,
                                   &fresco, &tex_slot_id);
      sampler = SamplerDe(f_directo, puntual);
      formato_tex = f_directo[1] & 0x3F;
      alguna_resuelta |= es_resuelta;
      if (es_resuelta) {
        resuelta_mask |= (1u << k);
      }
      if (!fresco) {
        todas_frescas = false;
      }
    } else {
      if (!(rf.slot_gen == sgen && rf.generacion == generacion_texturas_ &&
            (!rf.es_resuelta || rf.generacion_resueltas == generacion_resueltas_) &&
            fotograma_ <= rf.valido_hasta && rf.tipo == tipo &&
            FrescuraSuficiente(rf.validado_entero, fotograma_, forzar))) [[unlikely]] {
        ResolverRanuraFetchLento(r + kRegFetch + registro * 6, tipo, sgen, rf, forzar);
      }
      if (rf.validado_entero != fotograma_) {
        todas_frescas = false;
      }
      ranura_tex = rf.ranura;
      ancho_tex = rf.ancho;
      alto_tex = rf.alto;
      formato_tex = rf.formato;
      tex_slot_id = rf.tex_slot_id;
      valido_tex = rf.valido_hasta;
      alguna_resuelta |= rf.es_resuelta;
      if (rf.es_resuelta) {
        resuelta_mask |= (1u << k);
      }
      sampler = rf.sampler;
    }
    if (tex_slot_ids_out) {
      tex_slot_ids_out[k] = tex_slot_id;
    }
    if (valido_tex < valido_min && !((resuelta_mask >> k) & 1u)) {
      valido_min = valido_tex;
    }
    if (registro_sampler != registro) {
      CacheRanuraFetch& rfs = cache_ranura_fetch_[registro_sampler];
      const uint64_t ssgen = fetch_slot_gen_[registro_sampler];
      if (rfs.sampler_solo_gen == ssgen) {
        sampler = rfs.sampler_solo;
      } else {
        sampler = SamplerDe(r + kRegFetch + registro_sampler * 6, false);
        rfs.sampler_solo = sampler;
        rfs.sampler_solo_gen = ssgen;
      }
    }
    handles[k] = dkMakeTextureHandle(ranura_tex, sampler);
    if (txq_dims_out) {
      const uint32_t* f_txq = r + kRegFetch + registro * 6;
      const uint32_t dim_txq = (f_txq[5] >> 9) & 0x3u;
      uint32_t fondo_txq = 1u;
      if (dim_txq == 3u) {
        fondo_txq = ((f_txq[2] >> 22) & 0x3FFu) + 1u;
      } else if (dim_txq == 2u) {
        fondo_txq = ((f_txq[2] >> 26) & 0x3Fu) + 1u;
      }
      txq_dims_out[k][0] = ancho_tex ? ancho_tex : 1u;
      txq_dims_out[k][1] = alto_tex ? alto_tex : 1u;
      txq_dims_out[k][2] = fondo_txq;
      txq_dims_out[k][3] = 0u;
    }
    if (!tex0_ancho) {
      tex0_ancho = ancho_tex;
      tex0_alto = alto_tex;
      tex0_formato = formato_tex;
      tex0_sampler = sampler;
    }
  }
  if (valido_hasta_out) *valido_hasta_out = valido_min;
  if (mascara_out) *mascara_out = info.mascara_ranuras_tex;
  if (tiene_resuelta_out) *tiene_resuelta_out = alguna_resuelta;
  if (resuelta_mask_out) *resuelta_mask_out = resuelta_mask;
  if (frescas_out) *frescas_out = todas_frescas;
}

// ---- The draw

[[gnu::hot]] bool RenderDk::Dibujar(const PeticionDibujo& p) {
  // vinte68: a draw binds its own shaders/state, so any copy-state skip must not survive it.
  ++copia_epoca_;
  // Always drain per-slot fetch dirty bits before any early return so skipped draws never drop slot updates.
  if (p.fetch_sucias_mask) {
    uint32_t mask = *p.fetch_sucias_mask;
    if (mask) {
      *p.fetch_sucias_mask = 0;
      const uint64_t ep = ++fetch_epoca_;
      do {
        const uint32_t s = uint32_t(__builtin_ctz(mask));
        fetch_slot_gen_[s] = ep;
        mask &= mask - 1;
      } while (mask);
    }
  } else if (p.generacion_fetch != fetch_gen_vista_) {
    fetch_gen_vista_ = p.generacion_fetch;
    fetch_slot_gen_.fill(++fetch_epoca_);
  }
  if (p.estado_sucio_mask) {
    const uint32_t em = *p.estado_sucio_mask;
    if (em) {
      estado_sucio_pendiente_ |= em;
      *p.estado_sucio_mask = 0;
      ++estado_epoca_;
    }
  } else {
    estado_sucio_pendiente_ = kEstadoSucioTodo;
    ++estado_epoca_;
  }
  if (estado_sucio_pendiente_ & (kEstadoSucioMezcla | kEstadoSucioAlfa)) {
    inv_cache_valido_ = false;
  }
  if (estado_sucio_pendiente_ & kEstadoSucioDestinos) {
    rt_cache_valido_ = false;
  }
  const uint32_t* r = p.registros;
  if (!r || !p.vs || !p.vs->shader) {
    return false;
  }
  if (ultimo_dps_rapido_valido_) {
    if ((estado_sucio_pendiente_ & kEstadoSucioMezcla) &&
        (((r[gr::XE_GPU_REG_RB_BLENDCONTROL0] ^ ultimo_dps_mezclas_[0]) |
          (r[gr::XE_GPU_REG_RB_BLENDCONTROL1] ^ ultimo_dps_mezclas_[1]) |
          (r[gr::XE_GPU_REG_RB_BLENDCONTROL2] ^ ultimo_dps_mezclas_[2]) |
          (r[gr::XE_GPU_REG_RB_BLENDCONTROL3] ^ ultimo_dps_mezclas_[3])) &
         0x1FFF1FFFu)) {
      ultimo_dps_rapido_valido_ = false;
    }
    if ((estado_sucio_pendiente_ & kEstadoSucioProfundidad) &&
        ((r[gr::XE_GPU_REG_RB_DEPTHCONTROL] & 0x5u) != 0 ? 1u : 0u) != ultimo_dps_depth_write_raw_) {
      ultimo_dps_rapido_valido_ = false;
    }
  }
  // HUD/UI pass (the front target's 2_10_10_10_AS_10_10_10_10 view): its geometry and textures are updated in place
  // by Scaleform; verify them whole every frame instead of trusting the cross-frame hashes.
  exigir_frescas_ = ((r[gr::XE_GPU_REG_RB_COLOR_INFO] >> 16) & 0xF) == 10;
  const bool es_hud = exigir_frescas_;
  if (es_hud) AnotarDibujoHud();
  if (__builtin_expect(captura_chunk_activa_, 0) && es_hud) {
    captura_chunk_.abortado = true;
    captura_chunk_.motivo = 1;  // hud
  }
  // Xenos PA_SC_VIZ_QUERY.kill_pix_post_hi_z (bit 7): pixels never reach PS or render targets (FH1RE 0013).
  if (r[gr::XE_GPU_REG_PA_SC_VIZ_QUERY] & 0x80u) [[unlikely]] {
    if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
      RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SC_VIZ_QUERY, r);
      CompiledDraw sk{};
      sk.flags = kCDSkipped;
      sk.fw_begin = captura_chunk_.fw_begin;
      sk.fw_end = captura_chunk_.fw_end;
      captura_chunk_.temp.draws.push_back(sk);
    }
    if (es_hud) ++hud_saltados_[0];
    return true;
  }
  // The stage times and the recording time are read for one draw in eight (the counter reads and the waits' reads were
  // 16 a draw, ~0.3 us of 8 on the ring thread; the report divides by the draws it timed).
  const bool medir = (++cuenta_medida_ & 7u) == 0;
  const uint64_t inicio_ns = medir ? deko::AhoraNs() : 0;
  const uint64_t espera_inicio_ns = medir ? nucleo_.NsEsperandoValla() : 0;  // waits for the GPU are not recording time
  // Stage times (ns_etapas_), without the waits for the GPU that may happen inside a stage.
  // Out-of-line cold helper behind inline `if (medir)` prevents GCC from emitting an out-of-line lambda called 6x/draw.
  uint64_t marca_etapa = inicio_ns, espera_etapa = espera_inicio_ns;
  // A guest wait for the GPU: the game may rewrite vertex memory it already drew from (DedupeVertices).
  if (const uint32_t sinc = g_sincronizaciones_anillo.load(std::memory_order_relaxed); sinc != dedupe_sinc_vista_) {
    dedupe_sinc_vista_ = sinc;
    dedupe_.Olvidar();
    geometria_.Olvidar();
  }
  // --- Primitive
  const uint32_t modo_edram = r[gr::XE_GPU_REG_RB_MODECONTROL] & 0x7;
  if (modo_edram != uint32_t(xenos::EdramMode::kColorDepth) && modo_edram != 5) {
    return Rechazar(1, "EDRAM mode with neither color nor depth");
  }
  // Mode 5 (depth only): the Xenos does not run the pixel shader.
  const EntradaShader* ps = modo_edram == uint32_t(xenos::EdramMode::kColorDepth) ? p.ps : nullptr;
  if (!ps && modo_edram == uint32_t(xenos::EdramMode::kColorDepth)) {
    if (es_hud) ++hud_saltados_[6];
    return false;
  }
  if (ps && !ps->shader) {
    if (es_hud) ++hud_saltados_[6];
    return false;
  }
  const uint32_t iniciador = r[gr::XE_GPU_REG_VGT_DRAW_INITIATOR];
  const uint32_t tipo = iniciador & 0x3F;
  const uint32_t fuente = (iniciador >> 6) & 0x3;
  const bool indices32 = (iniciador >> 11) & 0x1;
  const uint32_t cuenta = iniciador >> 16;
  const bool en_oclusion = oclusion_.Abierta();
  if (en_oclusion && __builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
    captura_chunk_.abortado = true;
    captura_chunk_.motivo = 2;  // occlusion
  }
  if (!cuenta) {
    if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
      CompiledDraw sk{};
      sk.flags = kCDSkipped;
      sk.fw_begin = captura_chunk_.fw_begin;
      sk.fw_end = captura_chunk_.fw_end;
      captura_chunk_.temp.draws.push_back(sk);
    }
    if (es_hud) ++hud_saltados_[1];
    return true;
  }
  DkPrimitive primitiva;
  bool admite_reinicio = false;
  const DkShader* geometria = nullptr;  // point lists and rectangle lists (CrearShadersGeometria)
  switch (tipo) {
    case 1:
      if (!gs_puntos_valido_) {
        return Rechazar(101, "point list without its geometry shader");
      }
      primitiva = DkPrimitive_Points;
      geometria = &gs_puntos_;
      break;
    case 8:
      if (!gs_rectangulos_valido_) {
        return Rechazar(108, "rectangle list without its geometry shader");
      }
      primitiva = DkPrimitive_Triangles;
      geometria = &gs_rectangulos_;
      break;
    case 2:
      primitiva = DkPrimitive_Lines;
      break;
    case 3:
      primitiva = DkPrimitive_LineStrip;
      admite_reinicio = true;
      break;
    case 4:
      primitiva = DkPrimitive_Triangles;
      break;
    case 5:
      primitiva = DkPrimitive_TriangleFan;
      admite_reinicio = true;
      break;
    case 6:
      primitiva = DkPrimitive_TriangleStrip;
      admite_reinicio = true;
      break;
    case 13:
      primitiva = DkPrimitive_Quads;  // native (the Vulkan backend makes triangle lists of them)
      break;
    default:
      return Rechazar(100 + tipo, "primitive type not supported yet");
  }
  if (fuente == uint32_t(xenos::SourceSelect::kImmediate)) {
    return Rechazar(2, "immediate indices");
  }
  const uint32_t modo_sc = r[gr::XE_GPU_REG_PA_SU_SC_MODE_CNTL];
  if (((modo_sc >> 3) & 0x3) == 2 && ((modo_sc >> 5) & 0x7) != 2) {
    return Rechazar(4, "polygons drawn as points or lines");
  }
  // Port 82 (sasrt_gpu_skip_cull_both): polygonal draws with both front and back faces culled
  // (PA_SU_SC_MODE_CNTL cull_front | cull_back == 3 -> DkFace_FrontAndBack) rasterize zero fragments.
  // Rectangles (tipo == 8) force DkFace_None in the rasterizer state, and points/lines are never face-culled;
  // occlusion queries keep their draws so query results match.
  if (hot_.omitir_cull_ambos && (modo_sc & 0x3u) == 0x3u && EsPoligono(tipo) && !oclusion_.Abierta()) [[unlikely]] {
    if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
      RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SU_SC_MODE_CNTL, r);
      CompiledDraw sk{};
      sk.flags = kCDSkipped;
      sk.fw_begin = captura_chunk_.fw_begin;
      sk.fw_end = captura_chunk_.fw_end;
      captura_chunk_.temp.draws.push_back(sk);
    }
    if (es_hud) ++hud_saltados_[2];
    return true;
  }
  const EntradaVerticesDk* entrada = EntradaDe(p);
  if (!entrada) {
    if (es_hud) ++hud_saltados_[6];
    return false;
  }
  const bool anticipar = hot_.anticipar_geometria != 0;
  const uint32_t desplazamiento = r[gr::XE_GPU_REG_VGT_INDX_OFFSET] & 0xFFFFFF;
  const bool reinicio = admite_reinicio && ((modo_sc >> 21) & 0x1);
  // Pre-decode DMA index range and issue stage-1 slot prefetch early so it overlaps target/depth-bias setup.
  const uint8_t* indices_datos = nullptr;
  xenos::Endian indices_orden = xenos::Endian::kNone;
  uint32_t indice_reinicio = 0;
  uint32_t indices_bytes_elem = indices32 ? 4u : 2u;
  uint64_t indices_modo = 0;
  uint64_t indices_clave = 0;
  bool indices_predecodificados = false;
  if (fuente == uint32_t(xenos::SourceSelect::kDMA)) {
    const uint32_t tamano = r[gr::XE_GPU_REG_VGT_DMA_SIZE];
    const auto orden = static_cast<xenos::Endian>(tamano >> 30);
    const uint32_t base = r[gr::XE_GPU_REG_VGT_DMA_BASE] & ~(indices_bytes_elem - 1);
    if (cuenta <= (tamano & 0xFFFFFF) &&
        uint64_t(base & 0x1FFFFFFF) + uint64_t(cuenta) * indices_bytes_elem <= kMemoriaFisica) {
      indices_datos = memoria_->TranslatePhysical(base & 0x1FFFFFFF);
      indices_orden = orden;
      indice_reinicio = r[gr::XE_GPU_REG_VGT_MULTI_PRIM_IB_RESET_INDX] & 0xFFFFFF;
      indices_predecodificados = true;
      if (geometria_.activo()) {
        indices_modo = (uint64_t(1) << 63) | uint64_t(indices32) | (uint64_t(orden) << 1) |
                       (uint64_t(reinicio) << 3) | (uint64_t(desplazamiento) << 4) |
                       (uint64_t(reinicio ? indice_reinicio : 0) << 28);
        indices_clave = deko::AlmacenGeometria::ClaveDe(indices_datos, cuenta * indices_bytes_elem, indices_modo);
        if (anticipar) {
          geometria_.AnticiparSlotClave(indices_clave);
        }
      }
    }
  }

  // --- Render targets and what can be skipped
  // Fast path (FH1RE 0340 -> deko3d): reuse pre-resolved RT keys, color masks, MSAA & DR scale when no RT
  // register changed since the last non-rectangle draw and PS color output mask + EDRAM mode + DR scale match.
  static constexpr uint32_t kInfoColor[4] = {gr::XE_GPU_REG_RB_COLOR_INFO, gr::XE_GPU_REG_RB_COLOR1_INFO,
                                             gr::XE_GPU_REG_RB_COLOR2_INFO, gr::XE_GPU_REG_RB_COLOR3_INFO};
  static constexpr uint32_t kMezcla[4] = {gr::XE_GPU_REG_RB_BLENDCONTROL0, gr::XE_GPU_REG_RB_BLENDCONTROL1,
                                          gr::XE_GPU_REG_RB_BLENDCONTROL2, gr::XE_GPU_REG_RB_BLENDCONTROL3};
  const uint8_t ps_salidas_color = ps ? uint8_t(ps->salidas & 0xFu) : 0u;
  const uint32_t control_profundidad = r[gr::XE_GPU_REG_RB_DEPTHCONTROL];
  const bool en_oclusion_ok = en_oclusion; (void)en_oclusion_ok;
  uint32_t pitch = 0;
  uint64_t claves[5] = {};
  uint32_t mascaras = 0;
  bool hay_destino = false;
  uint32_t muestras_pase = 1;
  float escala_muestras = 1.0f;
  bool destino_sombras = false;
  const bool rt_rapido = rt_cache_valido_ && !(estado_sucio_pendiente_ & kEstadoSucioDestinos) && tipo != 8 &&
                         ps_salidas_color == rt_cache_ps_salidas_ && modo_edram == rt_cache_modo_edram_ &&
                         escala_dr_ == rt_cache_escala_dr_;
  if (rt_rapido) [[likely]] {
    pitch = rt_cache_pitch_;
    mascaras = rt_cache_mascaras_;
    hay_destino = rt_cache_hay_destino_;
    muestras_pase = rt_cache_muestras_;
    escala_muestras = rt_cache_escala_muestras_;
    destino_sombras = rt_cache_destino_sombras_;
    std::memcpy(claves, rt_cache_claves_, sizeof(claves));
  } else {
    pitch = r[gr::XE_GPU_REG_RB_SURFACE_INFO] & 0x3FFF;
    const uint32_t mascara_registro =
        modo_edram == uint32_t(xenos::EdramMode::kColorDepth) ? r[gr::XE_GPU_REG_RB_COLOR_MASK] : 0;
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t mascara = (mascara_registro >> (i * 4)) & 0xF;
      if (!mascara || !((ps_salidas_color >> i) & 0x1u)) {
        continue;
      }
      const uint32_t info = r[kInfoColor[i]];
      const uint32_t formato = (info >> 16) & 0xF;
      if (FormatoDestinoColor(formato) == DkImageFormat_None) {
        return Rechazar(200 + formato, "color target format not supported yet");
      }
      claves[i] = (uint64_t(1) << 63) | (uint64_t(info & 0xFFF) << 24) | (uint64_t(formato) << 16) | pitch;
      mascaras |= mascara << (i * 4);
      hay_destino = true;
    }
  }
  // Draws that cannot change a pixel (fh1_nativo_saltar_invisibles; the Vulkan backend explains both cases).
  if (hot_.saltar_invisibles && mascaras) {
    bool alfa_nunca;
    bool inutil;
    if (inv_cache_valido_ && mascaras == inv_cache_mascaras_) [[likely]] {
      alfa_nunca = inv_cache_alfa_nunca_;
      inutil = inv_cache_inutil_;
    } else {
      const uint32_t control_color = ControlColorEfectivo(r[gr::XE_GPU_REG_RB_COLORCONTROL], nullptr);
      alfa_nunca = ((control_color >> 3) & 0x1) && (control_color & 0x7) == 0;
      uint32_t mascaras_utiles = 0;
      for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t mascara_i = (mascaras >> (i * 4)) & 0xF;
        if (!mascara_i) {
          continue;
        }
        const uint32_t m = r[kMezcla[i]] & 0x1FFF1FFF;
        const bool copia_color = (m & 0x1F) == 0 && ((m >> 8) & 0x1F) == 1 && ((m >> 5) & 0x7) == 0;
        const bool copia_alfa = ((m >> 16) & 0x1F) == 0 && ((m >> 24) & 0x1F) == 1 && ((m >> 21) & 0x7) == 0;
        if (((mascara_i & 0x7) != 0 && !copia_color) || ((mascara_i & 0x8) != 0 && !copia_alfa)) {
          mascaras_utiles |= mascara_i << (i * 4);
        }
      }
      inutil = (mascaras_utiles == 0);
      inv_cache_mascaras_ = mascaras;
      inv_cache_alfa_nunca_ = alfa_nunca;
      inv_cache_inutil_ = inutil;
      inv_cache_valido_ = true;
    }
    if (inutil || alfa_nunca) {
      const bool deja_rastro =
          !alfa_nunca && ((((control_profundidad >> 1) & 0x1) && ((control_profundidad >> 2) & 0x1)) ||
                          (control_profundidad & 0x1));
      if (!deja_rastro && (!en_oclusion || alfa_nunca)) {
        if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
          RegistrarExtRegChunk(gr::XE_GPU_REG_RB_COLORCONTROL, r);
          RegistrarExtRegChunk(gr::XE_GPU_REG_RB_DEPTHCONTROL, r);
          RegistrarExtRegChunk(gr::XE_GPU_REG_RB_COLOR_MASK, r);
          for (uint32_t i = 0; i < 4; ++i) RegistrarExtRegChunk(kMezcla[i], r);
          CompiledDraw sk{};
          sk.flags = kCDSkipped;
          sk.fw_begin = captura_chunk_.fw_begin;
          sk.fw_end = captura_chunk_.fw_end;
          captura_chunk_.temp.draws.push_back(sk);
        }
        if (es_hud) ++hud_saltados_[2];
        return true;
      }
    }
  }
  // No color to write: the pixel shader only matters if it can discard or writes depth.
  if (!mascaras && ps) {
    const uint32_t control_color = ControlColorEfectivo(r[gr::XE_GPU_REG_RB_COLORCONTROL], nullptr);
    const bool prueba_alfa = ((control_color >> 3) & 0x1) && (control_color & 0x7) != 7;
    const bool sin_ps_sin_color = hot_.sin_ps_sin_color != 0;
    const InfoShader* ps_info_descarta = (!prueba_alfa && ps->descarta) ? &InfoDe(*ps) : nullptr;
    const bool ps_descarta = ps->descarta && (!ps_info_descarta || ps_info_descarta->descarta_glsl);
    const bool ps_escribe_z = (ps->salidas & 0x10) != 0 || (ps_info_descarta && ps_info_descarta->escribe_z_glsl);
    if (!prueba_alfa && !ps_descarta && !ps_escribe_z) {
      if (sin_ps_sin_color) {
        ps = nullptr;
      }
    } else if (!en_oclusion && hot_.ps_solo_alfa &&
               !(pitch == 1280 && (r[gr::XE_GPU_REG_RB_DEPTH_INFO] & 0xFFF) == 0)) {
      // A draw with the stencil on is no shadow caster: the menus' text masks look the same otherwise, and without them
      // the text they clip (the workshop's descriptions, the dialogs) never passes its stencil test.
      if (hot_.sombras_sin_veg && !(control_profundidad & 0x1)) {
        // Only the alpha test is left (vegetation in shadow maps; never skip the scene depth pre-pass at Z=000,
        // which feeds the screen-space shadow mask).
        return true;
      }
      if (hot_.lejanas_sin_veg && pitch == 1040 && (r[gr::XE_GPU_REG_PA_CL_VTE_CNTL] & 0x1u) != 0u) {
        // Far 512x512 sun shadow cascades have |VPORT_SCALE| <= 260 (near 1024x1024 cascade has |VPORT_SCALE| == 512).
        const float sx = std::fabs(Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XSCALE]));
        const float sy = std::fabs(Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]));
        if (sx > 1.0f && sx <= 260.0f && sy > 1.0f && sy <= 260.0f) {
          return true;
        }
      }
    }
  }
  if (!rt_rapido) {
    // FH1-nx: FH1 resets its light mask (colour 2D0) by clearing a depth target at the same EDRAM base: a depth-only 4x
    // rectangle that writes depth and stencil, which on the Xenos overwrites the colour bytes with FF. Colour and depth are
    // separate images here, so the mask kept last frame's and the headlights' multiply (blend DstColor) took its green,
    // blue and alpha to 0 wherever a light had ever been: the night's blown-out, cyan picture (docs/progress.md).
    // Base 0 is where the paint shop draws a car's vinyls, strip after strip, each cleared that way (D24S8, the colour in
    // depth and stencil): never done, the strips and the designs piled up on the car.
    // shortcut: the scene's base 0 (1280 wide, not 8888) is left alone, its colour is cleared by its resolves; widen only
    // if a stage shows it.
    if (hot_.alias_mascara && modo_edram == 5 && tipo == 8 && (control_profundidad & 0x4) &&
        ((r[gr::XE_GPU_REG_RB_SURFACE_INFO] >> 16) & 0x3) == 2) {
      const uint32_t info_color = r[gr::XE_GPU_REG_RB_COLOR_INFO];
      const uint32_t base_color = info_color & 0xFFF;
      if (base_color && base_color == (r[gr::XE_GPU_REG_RB_DEPTH_INFO] & 0xFFF)) {
        const auto gemelo = destinos_.find((uint64_t(base_color) << 32) |
                                           (uint64_t(FormatoDestinoColor((info_color >> 16) & 0xF)) << 16) | (2 * pitch));
        if (gemelo != destinos_.end()) {
          for (float& c : gemelo->second.borrado_color) {
            c = 1.0f;
          }
          gemelo->second.borrado_pendiente = true;  // done when it is next bound
          ++borrados_;
        }
      } else if (!base_color && !(r[gr::XE_GPU_REG_RB_DEPTH_INFO] & 0x10FFF) &&
                 AliasDeColorEnBaseCero((info_color >> 16) & 0xF, pitch)) {
        BorrarColorPorAlias(p, ps ? ps->shader->huella : 0, cuenta, pitch);
      }
    }
    if (control_profundidad & 0x3) {  // stencil or z
      const uint32_t info = r[gr::XE_GPU_REG_RB_DEPTH_INFO];
      claves[4] = (uint64_t(1) << 62) | (uint64_t(info & 0xFFF) << 24) | (uint64_t((info >> 16) & 0x1) << 16) | pitch;
      hay_destino = true;
    }
    if (!hay_destino || !pitch) {
      if (es_hud) ++hud_saltados_[3];
      return true;  // writes nothing visible
    }
    // fh1_msaa: the pass's samples go into the keys (bits 14-15), so a pass at another count is another pass. The 4x
    // rectangle redirect below takes them out again: those clears go to the 1x twins.
    muestras_pase = MuestrasDeSuperficie(r[gr::XE_GPU_REG_RB_SURFACE_INFO]);
    if (muestras_pase > 1) {
      for (uint64_t& clave : claves) {
        if (clave) {
          clave |= uint64_t(muestras_pase == 2 ? 1 : 2) << 14;
        }
      }
    }
    // FH1-nx: a 4x MSAA rectangle list whose targets all have a 1x twin of twice the pitch (the same EDRAM) is drawn
    // into the twins, twice as wide and high (a pixel's 2x2 samples are their texels; the pass scale scales the
    // viewport and scissor). FH1 clears that way, one rectangle at half the pitch: each shadow cascade (depth, pitch
    // 1040) and its scene depth (1280), whose clears drawn into targets of their own left the cascades at depth 0 (the
    // world in shadow); its sun mask (colour 2D0 and stencil at 1280, the clear writing both), whose blue and alpha
    // were never cleared (darker shadows, black smears); and the post chain's target (colour and depth at 1280).
    // Rectangles only: the twin is not looked for any 4x draw (the cockpit's grey windows were first blamed on that).
    // Nor one that writes colour alone: a car's paint has real 4x targets, and those of a side 640 wide were drawn into
    // the scene's 1280 (ColorSoloPuedeSerGemelo).
    if (((r[gr::XE_GPU_REG_RB_SURFACE_INFO] >> 16) & 0x3) == 2 && tipo == 8 &&
        (claves[4] || ColorSoloPuedeSerGemelo(uint32_t(claves[0] >> 16) & 0xF))) {
      // fh1_msaa: with it on, the twin of a scene clear is the multisampled image of twice the pitch if there is one (the
      // scene's depth is 4x now, and its clear must clear all its samples: a full-target rectangle does), else the 1x one.
      const auto buscar = [&](uint32_t bits_ms) {
        bool hay = false;
        bool todos_ = true;
        for (uint32_t i = 0; i < 4 && todos_; ++i) {
          if (claves[i]) {
            const uint32_t formato = uint32_t(claves[i] >> 16) & 0xF;
            const uint64_t base = (claves[i] >> 24) & 0xFFF;
            todos_ = destinos_.count((base << 32) | (uint64_t(FormatoDestinoColor(formato)) << 16) | bits_ms |
                                     (2 * pitch)) != 0;
            hay = true;
          }
        }
        if (todos_ && claves[4]) {
          const uint32_t info = r[gr::XE_GPU_REG_RB_DEPTH_INFO];
          todos_ = profundidades_.count((uint64_t(info & 0xFFF) << 20) | (uint64_t((info >> 16) & 0x1) << 16) | bits_ms |
                                        (2 * pitch)) != 0;
          hay = true;
        }
        return todos_ && hay;
      };
      uint32_t bits_gemelo = 0;
      bool todos = false;
      bool gemelos = false;
      if (muestras_pase > 1) {
        bits_gemelo = muestras_pase == 2 ? 0x4000u : 0x8000u;
        todos = gemelos = buscar(bits_gemelo);
      }
      if (!todos) {
        bits_gemelo = 0;
        todos = gemelos = buscar(0);
      }
      if (todos && gemelos) {
        const uint64_t aviso = (uint64_t(r[gr::XE_GPU_REG_RB_DEPTH_INFO] & 0xFFF) << 32) |
                               (uint64_t(r[gr::XE_GPU_REG_RB_COLOR_INFO] & 0xFFF) << 16) | pitch;
        if (msaa_avisados_.size() < 16 && msaa_avisados_.insert(aviso).second) {
          REXLOG_INFO("[deko3d] 4x MSAA rectangles at pitch {} (colour {:03X}{}, depth {:03X}{}) drawn into the 1x "
                      "targets of pitch {}",
                      pitch, r[gr::XE_GPU_REG_RB_COLOR_INFO] & 0xFFF, claves[0] ? "" : " unused",
                      r[gr::XE_GPU_REG_RB_DEPTH_INFO] & 0xFFF, claves[4] ? "" : " unused", 2 * pitch);
        }
        pitch *= 2;
        for (uint64_t& clave : claves) {
          if (clave) {
            clave = (clave & ~uint64_t(0xFFFF)) | bits_gemelo | pitch;
          }
        }
        escala_muestras = 2.0f;
      }
    }
    // Dynamic resolution: the screen-sized targets are escala_dr_ of the guest's size (EscalaDeClase, the one made them),
    // so the pass draws at that scale: viewport, scissor and the shaders' resolution-scale constant.
    escala_muestras *= EscalaDeClase(pitch, muestras_pase);
    destino_sombras = pitch >= 1600 && claves[4] && !claves[0] && !claves[1] && !claves[2] && !claves[3];
    if (tipo != 8) {
      rt_cache_ps_salidas_ = ps_salidas_color;
      rt_cache_modo_edram_ = modo_edram;
      rt_cache_pitch_ = pitch;
      rt_cache_mascaras_ = mascaras;
      rt_cache_muestras_ = muestras_pase;
      rt_cache_hay_destino_ = hay_destino;
      rt_cache_destino_sombras_ = destino_sombras;
      rt_cache_escala_muestras_ = escala_muestras;
      rt_cache_escala_dr_ = escala_dr_;
      std::memcpy(rt_cache_claves_, claves, sizeof(claves));
      rt_cache_valido_ = true;
      estado_sucio_pendiente_ &= ~kEstadoSucioDestinos;
    }
  }

  // --- Depth bias (GetPreferredFacePolygonOffset and command_processor.cpp's scale, as the Vulkan backend)
  if (anticipar && indices_predecodificados && geometria_.activo()) {
    geometria_.AnticiparEntradaClave(indices_clave);
  }
  float sesgo[2];
  bool con_sesgo;
  const int32_t sombras_cvar_const = destino_sombras ? hot_.sombras_sesgo_const : 0;
  const int32_t sombras_cvar_pend = destino_sombras ? hot_.sombras_sesgo_pend : 0;
  if (sesgo_valido_ && !(estado_sucio_pendiente_ & kEstadoSucioRaster) && tipo == sesgo_tipo_previo_ &&
      destino_sombras == sesgo_sombras_previo_ &&
      (!destino_sombras || (sombras_cvar_const == sesgo_cvar_const_ && sombras_cvar_pend == sesgo_cvar_pend_))) {
    sesgo[0] = sesgo_previo_[0];
    sesgo[1] = sesgo_previo_[1];
    con_sesgo = sesgo_con_previo_;
  } else {
    float escala_sesgo = 0.0f, desplazamiento_sesgo = 0.0f;
    if (tipo >= 4) {
      if (((modo_sc >> 11) & 0x1) && !(modo_sc & 0x1)) {
        escala_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_SCALE]);
        desplazamiento_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_OFFSET]);
      }
      if (((modo_sc >> 12) & 0x1) && !((modo_sc >> 1) & 0x1) && escala_sesgo == 0.0f && desplazamiento_sesgo == 0.0f) {
        escala_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_BACK_SCALE]);
        desplazamiento_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_BACK_OFFSET]);
      }
    } else if ((modo_sc >> 13) & 0x1) {
      escala_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_SCALE]);
      desplazamiento_sesgo = Flotante(r[gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_OFFSET]);
    }
    sesgo[0] = desplazamiento_sesgo * (((r[gr::XE_GPU_REG_RB_DEPTH_INFO] >> 16) & 0x1)
                                           ? float(uint32_t(1) << 24)
                                           : float((uint32_t(1) << 24) - 1));
    sesgo[1] = escala_sesgo * (1.0f / 16.0f);
    if (destino_sombras && tipo >= 4 && sesgo[0] == 0.0f && sesgo[1] == 0.0f) {
      sesgo[0] = float(sombras_cvar_const) * 1000.0f;
      sesgo[1] = float(sombras_cvar_pend) * 0.1f;
    }
    con_sesgo = sesgo[0] != 0.0f || sesgo[1] != 0.0f;
    sesgo_previo_[0] = sesgo[0];
    sesgo_previo_[1] = sesgo[1];
    sesgo_con_previo_ = con_sesgo;
    sesgo_tipo_previo_ = tipo;
    sesgo_sombras_previo_ = destino_sombras;
    sesgo_cvar_const_ = sombras_cvar_const;
    sesgo_cvar_pend_ = sombras_cvar_pend;
    sesgo_valido_ = true;
  }

  // --- Vertex range and indices
  uint32_t vmin = UINT32_MAX;
  uint32_t vmax = 0;
  bool con_indices = false;
  bool indices_de_16 = false;
  uint32_t n_indices = 0;
  // The indices are either in the geometry store already (indices_almacen, with their range), or converted straight
  // into the ring at the upload below, in one pass: here only their range is read (the vertex ranges and the upload
  // space depend on it, and the ring slot may still change before the upload).
  deko::AlmacenGeometria::Resultado indices_almacen{};
  if (fuente == uint32_t(xenos::SourceSelect::kDMA)) {
    if (!indices_predecodificados) {
      return Rechazar(7, "indices outside their buffer");
    }
    const uint8_t* datos = indices_datos;
    const auto orden = indices_orden;
    // The usual case: 16 bits without restart or offset, uploaded as 16 bits. The rest as 32 bits.
    indices_de_16 = !indices32 && !reinicio && !desplazamiento &&
                    (orden == xenos::Endian::k8in16 || orden == xenos::Endian::kNone);
    const bool girar = orden == xenos::Endian::k8in16;
    if (geometria_.activo()) {
      indices_almacen = geometria_.BuscarConClave(
          indices_clave, datos, cuenta * indices_bytes_elem, indices_modo, cuenta * (indices_de_16 ? 2u : 4u),
          [&](uint8_t* destino, uint32_t& minimo, uint32_t& maximo) {
            if (indices_de_16) {
              IndicesDe16<true>(datos, cuenta, reinterpret_cast<uint16_t*>(destino), girar, minimo, maximo);
            } else {
              IndicesDe32<true>(datos, cuenta, indices32, orden, reinicio, indice_reinicio, desplazamiento,
                                reinterpret_cast<uint32_t*>(destino), minimo, maximo);
            }
          }, exigir_frescas_);
    }
    if (indices_almacen.gpu) {
      vmin = indices_almacen.vmin;
      vmax = indices_almacen.vmax;
    } else if (indices_de_16) {
      IndicesDe16<false>(datos, cuenta, nullptr, girar, vmin, vmax);
    } else {
      IndicesDe32<false>(datos, cuenta, indices32, orden, reinicio, indice_reinicio, desplazamiento, nullptr, vmin,
                         vmax);
    }
    if (vmin > vmax) {
      if (es_hud) ++hud_saltados_[4];
      return true;  // resets only
    }
    con_indices = true;
    n_indices = cuenta;
  } else {
    vmin = desplazamiento;
    vmax = desplazamiento + cuenta - 1;
  }
  if (vmax - vmin >= kMaxVerticesPorDibujo) {
    return Rechazar(8, "vertex range too large");
  }
  const uint32_t vertices = vmax - vmin + 1;

  // Bytes of each vertex binding in guest memory.
  struct Origen {
    const uint8_t* datos;
    xenos::Endian orden;
    uint32_t bytes;
    uint64_t clave;
  };
  std::array<Origen, 16> origenes;  // uninitialized POD; only [0..entrada->enlaces.size()-1] read
  uint32_t bytes_vertices = 0;
  const bool geometria_activa = geometria_.activo();
  for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
    const EntradaVerticesDk::Enlace& enlace = entrada->enlaces[b];
    const uint32_t d0 = r[kRegFetch + enlace.ranura * 2];
    const uint32_t d1 = r[kRegFetch + enlace.ranura * 2 + 1];
    if ((d0 & 0x3) != uint32_t(xenos::FetchConstantType::kVertex)) {
      return Rechazar(10, "invalid vertex fetch constant");
    }
    const uint64_t direccion = uint64_t(d0 & 0x1FFFFFFC);
    const uint64_t disponibles = uint64_t((d1 >> 2) & 0xFFFFFF) * 4;
    const uint64_t inicio = uint64_t(vmin) * enlace.zancada;
    uint64_t necesarios = uint64_t(vertices) * enlace.zancada;
    if (inicio + necesarios > disponibles) {
      Avisar(11, "vertices past the end of their buffer: clipped");
      necesarios = disponibles > inicio ? (disponibles - inicio) / enlace.zancada * enlace.zancada : 0;
    }
    if (!necesarios || direccion + inicio + necesarios > kMemoriaFisica) {
      return Rechazar(12, "vertices outside memory");
    }
    const uint8_t* ptr = memoria_->TranslatePhysical(uint32_t(direccion + inicio));
    const auto orden = static_cast<xenos::Endian>(d1 & 0x3);
    const uint32_t bytes = uint32_t(necesarios);
    const uint64_t clave = geometria_activa ? deko::AlmacenGeometria::ClaveDe(ptr, bytes, uint64_t(orden)) : 0;
    origenes[b] = {ptr, orden, bytes, clave};
    bytes_vertices += (bytes + 15) & ~15u;
  }
  if (anticipar && geometria_activa) {
    for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
      geometria_.AnticiparSlotClave(origenes[b].clave);
    }
  }

  if (medir) [[unlikely]] {
    CortarEtapaLento(0, marca_etapa, espera_etapa);
  }
  // --- Textures and samplers (they may move on to the next work slot: before anything this draw records)
  AsegurarTrabajo();
  // FH1-nx: the textures each stage's GLSL binds (its banjo-dk texb=, docs/shaders.md): binding k takes the texture
  // of the fetch constant and dimension its texture word names, with the sampler of the fetch constant its sampler
  // word names (none: a size query; the texture's own then).
  uint32_t (&compartidas)[kPalabrasCompartidas] = compartidas_;
  const InfoShader& info_vs = InfoDe(*p.vs);
  const InfoShader* const info_ps = ps ? &InfoDe(*ps) : nullptr;
  const bool usar_txq_guest = (escala_dr_ != 1.0f && info_ps && info_ps->txq_sin_normalizar);
  std::array<DkResHandle, 32> texturas_local, texturas_vs;
  std::array<uint32_t, 32> tex_slot_ids_local{};
  const uint32_t* tex_slot_ids_ptr = tex_slot_ids_local.data();
  uint32_t draw_resuelta_mask = 0;
  uint32_t txq_dims_local[32][4];
  const DkResHandle* texturas_ptr = texturas_local.data();
  uint32_t n_texturas = 0, n_texturas_vs = 0;
  uint32_t tex0_ancho = 0, tex0_alto = 0, tex0_formato = 0, tex0_sampler = 0;  // for the GPU profile
  uint64_t draw_tex_valido_hasta = UINT64_MAX;
  bool draw_tiene_resuelta = false;
  EntradaTexturasPs* tp_ps = nullptr;
  const bool es_cubo_mip_ps = ps && ps->shader->huella == kHuellaCuboMip && hot_.cubo_mip_directo;
  slice_leido_en_dibujo_ = {};
  rastrear_slice_cubo_ = es_cubo_mip_ps;
  if (info_ps) {
    const uint32_t mascara_ps_info = info_ps->mascara_ranuras_tex;
    const bool cacheable_ps =
        !es_cubo_mip_ps && !usar_txq_guest && uint32_t(__builtin_popcount(mascara_ps_info)) <= kMaxFetchPsCache;
    uint64_t clave_fetch = 0;
    ConjuntoTexturasPs* conjunto = nullptr;
    EntradaTexturasPs* tp = nullptr;
    if (cacheable_ps) {
      // The entry's fetch words are this draw's: are its textures too? Its memory textures hold across frames, its
      // resolved ones are looked up again alone when one of them may have moved.
      const auto usar = [&](EntradaTexturasPs& e) -> bool {
        if (e.generacion != generacion_texturas_ || fotograma_ > e.valido_hasta ||
            !FrescuraSuficiente(e.validado_entero, fotograma_, exigir_frescas_)) {
          return false;
        }
        if (e.trabajo != trabajo_) {
          e.trabajo = trabajo_;
          e.peligro_ok_escritura = e.peligro_ok_ranuras = e.peligro_reg_barrera = e.peligro_reg_ranuras = 0;
        }
        if (e.tiene_resuelta && (e.generacion_resueltas != generacion_resueltas_ || e.fotograma_resueltas != fotograma_) &&
            !RefrescarResueltasPs(e, r, *info_ps)) {
          return false;
        }
        e.epoca_guardada = fetch_epoca_;
        texturas_ptr = e.texturas.data();
        tex_slot_ids_ptr = e.tex_slot_ids.data();
        draw_resuelta_mask = e.resuelta_mask;
        n_texturas = e.n_texturas;
        tex0_ancho = e.tex0[0];
        tex0_alto = e.tex0[1];
        tex0_formato = e.tex0[2];
        tex0_sampler = e.tex0[3];
        tp_ps = &e;
        draw_tiene_resuelta = e.tiene_resuelta;
        draw_tex_valido_hasta = e.tiene_resuelta ? fotograma_ : e.valido_hasta;
        ++texturas_reusadas_;
        return true;
      };
      // 2-entry MRU fast path (ultimo_tp_ps_ + previo_tp_ps_): consecutive draws or A/B material
      // alternation with unchanged active fetch slots skip ClaveFetchPs, the 4-way probe and FetchPsIgual.
      const auto probar_mru = [&](EntradaTexturasPs* const mru) -> bool {
        if (!mru || mru->ps != ps || mru->mascara_ranuras != mascara_ps_info) {
          return false;
        }
        if (fetch_epoca_ != mru->epoca_guardada) {
          for (uint32_t m = mascara_ps_info; m; m &= m - 1) {
            if (fetch_slot_gen_[uint32_t(__builtin_ctz(m))] > mru->epoca_guardada) {
              return false;
            }
          }
        }
        return usar(*mru);
      };
      if (!probar_mru(ultimo_tp_ps_) && previo_tp_ps_ != ultimo_tp_ps_) {
        probar_mru(previo_tp_ps_);
      }
      if (!tp_ps) {
        clave_fetch = ClaveFetchPs(r, mascara_ps_info);
        const uint64_t mezcla = uint64_t(uintptr_t(ps)) * 0x9E3779B97F4A7C15ull ^
                                clave_fetch * 0xBF58476D1CE4E5B9ull;
        conjunto = &cache_texturas_ps_[uint32_t(mezcla >> 56)];
        for (uint32_t via = 0; via < kViasTexturasPs; ++via) {
          EntradaTexturasPs& cand = conjunto->vias[via];
          if (conjunto->claves[via] != clave_fetch || cand.ps != ps ||
              !FetchPsIgual(cand.mascara_ranuras, cand.fetch, r, mascara_ps_info)) {
            continue;
          }
          // FetchPsIgual already verified all active 24-byte fetch words match bit-for-bit, so A/B material
          // alternation across ways reuses without being rejected by fetch_slot_gen_.
          tp = &cand;
          usar(cand);
          break;
        }
      }
    }
    if (!tp_ps) {
      const uint64_t gen_antes = generacion_texturas_;
      const uint64_t gen_res_antes = generacion_resueltas_;
      uint64_t valido_hasta_ps = UINT64_MAX;
      uint32_t mascara_ps = 0;
      bool tiene_resuelta_ps = false;
      bool frescas_ps = false;
      EnlazarTexturas(r, *info_ps, texturas_local, n_texturas, &valido_hasta_ps, &mascara_ps, &tiene_resuelta_ps,
                      usar_txq_guest ? txq_dims_local : nullptr, tex0_ancho, tex0_alto, tex0_formato, tex0_sampler,
                      exigir_frescas_, &frescas_ps, &draw_resuelta_mask, tex_slot_ids_local.data());
      draw_tex_valido_hasta = tiene_resuelta_ps ? fotograma_ : valido_hasta_ps;
      draw_tiene_resuelta = tiene_resuelta_ps;
      if (cacheable_ps && uint32_t(__builtin_popcount(mascara_ps)) <= kMaxFetchPsCache &&
          generacion_texturas_ == gen_antes &&
          (!tiene_resuelta_ps || generacion_resueltas_ == gen_res_antes)) {
        if (!tp) {
          // The way longest without use (a free one's trabajo + 1 is 0); all used in this work: in turns.
          tp = std::min_element(conjunto->vias.data(), conjunto->vias.data() + kViasTexturasPs,
                                [](const EntradaTexturasPs& a, const EntradaTexturasPs& b) {
                                  return a.trabajo + 1 < b.trabajo + 1;
                                });
          if (tp->trabajo == trabajo_) {
            tp = &conjunto->vias[conjunto->victima];
            conjunto->victima = uint8_t((conjunto->victima + 1) % kViasTexturasPs);
          }
        }
        tp->ps = ps;
        conjunto->claves[size_t(tp - conjunto->vias.data())] = clave_fetch;
        tp->trabajo = trabajo_;
        tp->generacion = generacion_texturas_;
        tp->generacion_resueltas = generacion_resueltas_;
        tp->fotograma_resueltas = fotograma_;
        tp->tiene_resuelta = tiene_resuelta_ps;
        tp->valido_hasta = valido_hasta_ps;
        tp->validado_entero = PruebaDeFrescura(frescas_ps, fotograma_);
        tp->epoca_guardada = fetch_epoca_;
        tp->version = ++texturas_ps_version_;
        tp->peligro_ok_escritura = 0;
        tp->peligro_ok_ranuras = 0;
        tp->peligro_reg_barrera = 0;
        tp->peligro_reg_ranuras = 0;
        tp->mascara_ranuras = mascara_ps;
        tp->resuelta_mask = draw_resuelta_mask;
        tp->n_texturas = n_texturas;
        if (n_texturas) {
          std::memcpy(tp->texturas.data(), texturas_local.data(), n_texturas * sizeof(DkResHandle));
          std::memcpy(tp->tex_slot_ids.data(), tex_slot_ids_local.data(), n_texturas * sizeof(uint32_t));
        }
        tp->tex0 = {tex0_ancho, tex0_alto, tex0_formato, tex0_sampler};
        GuardarFetchPs(tp->fetch, r, mascara_ps);
        tp_ps = tp;
      } else if (tp) {
        tp->ps = nullptr;
        tp->trabajo = UINT64_MAX;
      }
    }
    if (tp_ps != ultimo_tp_ps_) {
      previo_tp_ps_ = ultimo_tp_ps_;
      ultimo_tp_ps_ = tp_ps;
    }
  }
  rastrear_slice_cubo_ = false;
  if (!info_vs.uso.texturas.empty()) {
    EnlazarTexturas(r, info_vs, texturas_vs, n_texturas_vs, nullptr, nullptr, nullptr, nullptr, tex0_ancho, tex0_alto,
                    tex0_formato, tex0_sampler, exigir_frescas_, nullptr);
  }

  // --- FH1-nx: the guest memory a vertex shader reads itself (SSBO 15, vfetchMemory; shader_common.h,
  // loadVertexFetchData). Renut copies each fetch constant the shader names into one region per draw; here each is
  // copied raw (the shader swaps it by the slot's endian bits) into the upload ring, the window is bound over the
  // block of every slot's ring, and a slot's word is its copy's offset in that block.
  const bool ventana = (info_vs.uso.ssbos >> 15) & 0x1;
  constexpr uint64_t kModoVentana = uint64_t(1) << 62;
  struct CopiaVentana {
    uint32_t ranura;
    const uint8_t* datos;
    uint32_t bytes, orden;
    uint64_t clave;
  };
  std::array<CopiaVentana, 96> copias_ventana;
  uint32_t n_copias_ventana = 0, bytes_ventana = 0;
  if (ventana) {
    // The slots it names, and the ones its bound inputs name (CalcularEntrada): only the set bits are visited (the
    // 96-slot loop was ~8 % of Dibujar on the console, 2026-11-03).
    for (uint32_t palabra = 0; palabra < 3; ++palabra)
    for (uint32_t bits = info_vs.uso.ranuras_fetch[palabra] | entrada->ranuras_atadas[palabra]; bits; bits &= bits - 1) {
      const uint32_t k = palabra * 32 + uint32_t(__builtin_ctz(bits));
      const uint32_t d0 = r[kRegFetch + k * 2], d1 = r[kRegFetch + k * 2 + 1];
      const uint32_t direccion = d0 & 0x1FFFFFFC;
      const uint32_t bytes = ((d1 >> 2) & 0xFFFFFF) * 4;
      if ((d0 & 0x3) != uint32_t(xenos::FetchConstantType::kVertex) || !bytes ||
          uint64_t(direccion) + bytes > kMemoriaFisica) {
        continue;  // its word stays 0: the shader reads the window's first bytes, as it would read garbage
      }
      const uint8_t* datos_v = memoria_->TranslatePhysical(direccion);
      const uint64_t clave_v = geometria_activa ? deko::AlmacenGeometria::ClaveDe(datos_v, bytes, kModoVentana) : 0;
      copias_ventana[n_copias_ventana++] = {k, datos_v, bytes, d1 & 0x3, clave_v};
      bytes_ventana += (bytes + 15) & ~15u;
    }
  }

  if (anticipar && n_copias_ventana && geometria_activa) {
    for (uint32_t i = 0; i < n_copias_ventana; ++i) {
      geometria_.AnticiparSlotClave(copias_ventana[i].clave);
    }
  }
  if (medir) [[unlikely]] {
    CortarEtapaLento(1, marca_etapa, espera_etapa);
  }
  // --- Upload space for everything this draw needs from here on, all in one slot
  const uint32_t bytes_indices =
      con_indices && !indices_almacen.gpu ? (indices_de_16 ? n_indices * 2 : n_indices * 4) : 0;
  const uint32_t bytes_vs = std::min<uint32_t>(p.vs->constantes_bytes, kRegistrosConstantes * 4);
  const uint32_t bytes_ps = ps ? std::min<uint32_t>(ps->constantes_bytes, kRegistrosConstantes * 4) : 0;
  constexpr uint32_t kUboBytesTxq = 64u * 16u;
  const uint32_t necesarios = bytes_vertices + bytes_ventana + bytes_indices + 16 + 4 * DK_UNIFORM_BUF_ALIGNMENT +
                              std::max(bytes_vs, kUboBytesVs) + std::max(bytes_ps, kUboBytesPs) + kUboBytesCompartidas +
                              (usar_txq_guest ? kUboBytesTxq : 0u);
  const uint32_t rebanada = nucleo_.config().mb_subida << 20;
  if (necesarios > rebanada) {
    return Rechazar(13, "draw larger than the upload ring");
  }
  // fh1_dk_recorte_faros: the pool samples a copy of the depth target the game leaves bound (its own tests are off). While
  // that target still holds the copied depth, the pass takes it, for the depth bounds test below.
  if (hot_.recorte_faros && ps && ps->shader->huella == kHuellaFaroProyectado && claves[0] && !claves[4] && n_texturas &&
      muestras_pase == 1 && !en_oclusion) {
    const uint32_t info = r[gr::XE_GPU_REG_RB_DEPTH_INFO];
    const uint64_t base = info & 0xFFF, formato = (info >> 16) & 0x1;
    const auto z = profundidades_.find((base << 20) | (formato << 16) | pitch);
    const auto copia = resueltas_.find(r[kRegFetch + 1] & 0x1FFFF000);
    if (z != profundidades_.end() && copia != resueltas_.end() && !z->second.contenido_invalido &&
        !z->second.borrado_pendiente && z->second.escala == escala_muestras) {
      const ImagenDk& t = copia->second.imagen;
      if (t.EsZ() && t.serie == SerieDeRanura(texturas_ptr[0] & 0xFFFFFu) && t.escala == z->second.escala &&
          t.ultima_copia.SigueComo(t.serie, t.escritura, z->second.serie, z->second.escritura_z, z->second.ancho,
                                   z->second.alto)) {
        claves[4] = (uint64_t(1) << 62) | (base << 24) | (formato << 16) | pitch;
      }
    }
  }
  const bool cambio_pase = !g_.pase_valido ||
                           ((g_.pase[0] ^ claves[0]) | (g_.pase[1] ^ claves[1]) | (g_.pase[2] ^ claves[2]) |
                            (g_.pase[3] ^ claves[3]) | (g_.pase[4] ^ claves[4])) != 0 ||
                           pase_escala_ != escala_muestras;
  if (nucleo_.SubidaLibre() < necesarios) {
    CambiarDeRanura();
  } else {
    CortarTrabajoSiToca();
    EnviarParcialSiToca(cambio_pase);
  }

  // --- Render targets (W4-2: optional direct-to-cubemap-slice render for n1479 mip downsamples)
  bool es_cubo_mip_directo = false;
  ImagenDk* cubo_mip_img = nullptr;
  ImagenDk* cubo_mip_scratch = nullptr;
  uint32_t cubo_mip_dst_nivel = 0;
  uint32_t cubo_mip_w = 0, cubo_mip_h = 0;
  if (es_cubo_mip_ps && n_texturas == 1 && n_texturas_vs == 0 && slice_leido_en_dibujo_.valido &&
      !en_oclusion && !perfilando_ && !cielo_pendiente_ && !info_vs.saltar_vs && !progreso_bloque_ &&
      claves[0] != 0 && !claves[1] && !claves[2] && !claves[3] &&
      !((control_profundidad >> 1) & 0x1) && !(control_profundidad & 0x1) &&
      (mascaras & 0xFu) == 0xFu &&
      r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET] == 0 && (cambio_pase || dibujos_en_pase_ == 0)) [[unlikely]] {
    const uint32_t m0 = r[kMezcla[0]];
    const bool color_directo0 = (m0 & 0x1F) == 1 && ((m0 >> 8) & 0x1F) == 0 && ((m0 >> 5) & 0x7) == 0;
    const bool alfa_directo0 = ((m0 >> 16) & 0x1F) == 1 && ((m0 >> 24) & 0x1F) == 0 && ((m0 >> 21) & 0x7) == 0;
    if (color_directo0 && alfa_directo0) {
      auto it_tex = texturas_.find(slice_leido_en_dibujo_.clave_cubo);
      const uint32_t dst_nivel = uint32_t(slice_leido_en_dibujo_.nivel) + 1u;
      if (it_tex != texturas_.end() && it_tex->second.imagen.viva &&
          it_tex->second.imagen.serie == slice_leido_en_dibujo_.serie_cubo &&
          !it_tex->second.imagen.comprimido && dst_nivel < it_tex->second.imagen.niveles) {
        ImagenDk* dst_scratch = DestinoColor(uint32_t(claves[0] >> 24) & 0xFFF,
                                             uint32_t(claves[0] >> 16) & 0xF, pitch, MuestrasDeClave(claves[0]));
        if (dst_scratch && dst_scratch->muestras == 1 && dst_scratch->escala == 1.0f &&
            dst_scratch->ancho <= 320 && !dst_scratch->banda_sucia &&
            dst_scratch->formato == it_tex->second.imagen.formato) {
          const uint32_t mw = std::max(it_tex->second.imagen.ancho >> dst_nivel, 1u);
          const uint32_t mh = std::max(it_tex->second.imagen.alto >> dst_nivel, 1u);
          // Validate viewport and scissor against the destination mip dimensions (mw x mh).
          const uint32_t vte_mip = r[gr::XE_GPU_REG_PA_CL_VTE_CNTL];
          const uint32_t saved_pw = g_.pase_ancho, saved_ph = g_.pase_alto;
          const float saved_esc = pase_escala_;
          g_.pase_ancho = mw;
          g_.pase_alto = mh;
          pase_escala_ = 1.0f;
          float vp_mip[6]{};
          EncuadreRenut renut_mip{};
          DkScissor tij_mip{};
          const uint32_t vacio_mip = CalcularEncuadre(p, vte_mip, modo_sc, vp_mip, renut_mip, tij_mip);
          const float vy_mip = vp_mip[3] < 0.0f ? vp_mip[1] + vp_mip[3] : vp_mip[1];
          const float vh_mip = vp_mip[3] < 0.0f ? -vp_mip[3] : vp_mip[3];
          const bool encuadre_ok =
              !vacio_mip && tij_mip.x == 0 && tij_mip.y == 0 && tij_mip.width >= mw && tij_mip.height >= mh &&
              vp_mip[0] == 0.0f && vy_mip == 0.0f && vp_mip[2] == float(mw) && vh_mip == float(mh);
          if (encuadre_ok) {
            if (cubo_render_directo_.activo) {
              MaterializarCuboRenderDirecto(nullptr);
            }
            es_cubo_mip_directo = true;
            cubo_mip_img = &it_tex->second.imagen;
            cubo_mip_scratch = dst_scratch;
            cubo_mip_dst_nivel = dst_nivel;
            cubo_mip_w = mw;
            cubo_mip_h = mh;
            encuadre_vacio_ = 0;
            std::memcpy(encuadre_viewport_, vp_mip, sizeof(vp_mip));
            encuadre_renut_ = renut_mip;
            encuadre_tijera_ = tij_mip;
            encuadre_pase_serie_ = UINT64_MAX;
            DesactivarTiledCache(true);
            pase_admite_tiled_cache_ = false;
            AntesDe3D(&cubo_mip_img->serie, 1, texturas_ptr, n_texturas, nullptr, 0);
            DkImageView vista_mip;
            dkImageViewDefaults(&vista_mip, &cubo_mip_img->imagen);
            vista_mip.type = DkImageType_2D;
            vista_mip.mipLevelOffset = uint8_t(dst_nivel);
            vista_mip.mipLevelCount = 1;
            vista_mip.layerOffset = uint16_t(slice_leido_en_dibujo_.cara);
            vista_mip.layerCount = 1;
            FijarMuestras(1);
            categoria_pase_ = kGpuMenores;
            MarcarGpu(kGpuMenores);
            dkCmdBufBindRenderTarget(nucleo_.comandos(), &vista_mip, nullptr);
            g_.pase_valido = false;
            g_.pase_serie = 0;
            pase_alto_cubierto_ = mh;
            rt_cache_valido_ = false;
            estado_sucio_pendiente_ |= kEstadoSucioDestinos | kEstadoSucioEncuadre;
          } else {
            g_.pase_ancho = saved_pw;
            g_.pase_alto = saved_ph;
            pase_escala_ = saved_esc;
          }
        }
      }
    }
  }
  // A change of scale is a new pass too: the framing cache keys on the pass.
  // Check !g_.pase_valido too in case CambiarDeRanura/CortarTrabajoSiToca/EnviarParcialSiToca reset g_.
  if (!es_cubo_mip_directo && (!g_.pase_valido || cambio_pase)) {
    if (tipo == 8 && !con_indices && desplazamiento == 0 && muestras_pase == 1 && !info_vs.saltar_vs) {
      PreverBorradoEntero(p, ps ? ps->shader->huella : 0, claves, mascaras, cuenta, escala_muestras);
    }
    const bool empezado = EmpezarPase(claves, pitch, texturas_ptr, n_texturas, texturas_vs.data(), n_texturas_vs);
    borrado_entero_ancho_ = borrado_entero_alto_ = 0;
    if (!empezado) {
      if (es_hud) ++hud_saltados_[7];
      return false;
    }
    pase_escala_ = escala_muestras;
  }
  if (en_oclusion) {
    const uint64_t clave_ref = claves[4] ? claves[4] : claves[0];
    const uint32_t bits_ms = uint32_t(clave_ref & 0xC000u);
    const uint32_t muestras_host = bits_ms == 0x8000u ? 4u : (bits_ms == 0x4000u ? 2u : 1u);
    oclusion_.RegistrarEscala(
        FactorEscalaOclusion(r[gr::XE_GPU_REG_RB_SURFACE_INFO], muestras_host, pase_escala_));
  }
  ++dibujos_cat_[std::min<uint32_t>(categoria_pase_, kGpuCategorias - 1)];
  dibujos_solo_z_ += categoria_pase_ == kGpuEscena && !claves[0] && !claves[1] && !claves[2] && !claves[3];
  DkCmdBuf cmd = nucleo_.comandos();

  // --- Framing (cached while generacion_encuadre and the pass do not change)
  const uint32_t vte = r[gr::XE_GPU_REG_PA_CL_VTE_CNTL];
  if (!es_cubo_mip_directo &&
      (encuadre_generacion_ != p.generacion_encuadre || encuadre_pase_serie_ != g_.pase_serie ||
       encuadre_primer_mosaico_ != p.primer_mosaico || encuadre_alto_destilado_ != p.alto_destilado)) {
    encuadre_vacio_ = CalcularEncuadre(p, vte, modo_sc, encuadre_viewport_, encuadre_renut_, encuadre_tijera_);
    // fh1_dk_volcar_copia: the first frame's framing, once per pass, with the registers it comes from.
    if (hot_.volcar_copia >= 0 && fotograma_ <= 1 && encuadre_pase_serie_ != g_.pase_serie) {
      REXLOG_INFO("[deko3d] pass {} ({}x{}, target {:016X}, depth {:016X}): first tile {}, window offset {:08X}, "
                  "scissor tl {:08X} br {:08X}, vte {:02X}, vport y scale {} offset {}, sc mode {:08X} -> viewport "
                  "{},{} {}x{}, scissor {},{} {}x{}{}",
                  g_.pase_serie, g_.pase_ancho, g_.pase_alto, g_.pase[0], g_.pase[4], p.primer_mosaico ? 1 : 0,
                  r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET], r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL],
                  r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR], vte, Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]),
                  Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET]), modo_sc, encuadre_viewport_[0], encuadre_viewport_[1],
                  encuadre_viewport_[2], encuadre_viewport_[3], encuadre_tijera_.x, encuadre_tijera_.y,
                  encuadre_tijera_.width, encuadre_tijera_.height, encuadre_renut_.pantalla ? " (screen space)" : "");
    }
    encuadre_primer_mosaico_ = p.primer_mosaico;
    encuadre_alto_destilado_ = p.alto_destilado;
    encuadre_generacion_ = p.generacion_encuadre;
    encuadre_pase_serie_ = g_.pase_serie;
  }
  if (encuadre_vacio_) {
    if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 3;  // empty viewport/scissor
    }
    if (es_hud) ++hud_saltados_[5];
    return true;  // empty viewport or scissor
  }
  const float* viewport = encuadre_viewport_;
  const EncuadreRenut& renut = encuadre_renut_;
  DkScissor tijera = encuadre_tijera_;
  float limites_z[2] = {};
  bool con_limites_z = false;
  // fh1_dk_recorte_faros: a headlight pool's pass only over its light's frustum (the cached framing keeps the game's
  // scissor; only this draw's is cut). Guarded by what makes it exact: the cookie clamps to a black border, the ramp's
  // last texel is 0, blend src * dst, no window offset. The rectangle is in guest pixels; the pass may be scaled (dynamic
  // resolution), so it is scaled too and widened by a host pixel.
  if (hot_.recorte_faros && ps && ps->shader->huella == kHuellaFaroProyectado) {
    ++faros_shader_;
    const bool ventana_ok = !(((modo_sc >> 16) & 0x1) && !p.alto_destilado) &&
                            (p.alto_destilado || r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET] == 0) &&
                            (r[gr::XE_GPU_REG_RB_BLENDCONTROL0] & 0x1FFF1FFF) == 0x00080008;
    const uint32_t* galleta = r + kRegFetch + 1 * 6;  // b2, the cookie (texb 2:4)
    const uint32_t* rampa = r + kRegFetch + 2 * 6;    // b1, the distance ramp (texb 1:8)
    const bool galleta_borde_negro = ((galleta[0] >> 10) & 0x7) == 6 && ((galleta[0] >> 13) & 0x7) == 6 &&
                                     (galleta[5] & 0x3) != 1;
    bool rampa_a_cero = false;
    if ((rampa[1] & 0x3F) == 24 && !(rampa[0] >> 31) && ((rampa[0] >> 10) & 0x7) == 2) {  // k_16, linear, clamped
      const uint32_t ancho = (rampa[2] & 0x1FFF) + 1;
      if (const uint8_t* texel = memoria_->TranslatePhysical(((rampa[1] & 0x1FFFF000u) + (ancho - 1) * 2))) {
        rampa_a_cero = texel[0] == 0 && texel[1] == 0;
      }
    }
    float rect[4];
    MotivoRecorteFaro motivo = MotivoRecorteFaro::kOk;
    if (!ventana_ok) {
      ++faros_gate_;
    } else if (!galleta_borde_negro) {
      ++faros_galleta_;
    } else if (!rampa_a_cero) {
      ++faros_rampa_;
    } else if (RectanguloFaro(r, rect, limites_z, motivo)) {
      const float e = pase_escala_;
      const int32_t margen = e == 1.0f ? 0 : 1;
      const int32_t x0 = std::max(int32_t(tijera.x), int32_t(std::floor(rect[0] * e)) - margen);
      const int32_t y0 = std::max(int32_t(tijera.y), int32_t(std::floor(rect[1] * e)) - margen);
      const int32_t x1 = std::min(int32_t(tijera.x + tijera.width), int32_t(std::ceil(rect[2] * e)) + margen);
      const int32_t y1 = std::min(int32_t(tijera.y + tijera.height), int32_t(std::ceil(rect[3] * e)) + margen);
      ++faros_vistos_;
      if (x1 <= x0 || y1 <= y0) {
        ++faros_fuera_;
        return true;  // the light's frustum is off screen: the pass would change nothing
      }
      faros_pixeles_ahorrados_ += uint64_t(tijera.width) * tijera.height - uint64_t(x1 - x0) * (y1 - y0);
      tijera = DkScissor{uint32_t(x0), uint32_t(y0), uint32_t(x1 - x0), uint32_t(y1 - y0)};
      con_limites_z = claves[4] != 0;
      faros_con_z_ += con_limites_z;
    } else {
      ++faros_sin_recorte_;
      switch (motivo) {
        case MotivoRecorteFaro::kConstantes: ++faros_rect_const_; break;
        case MotivoRecorteFaro::kDet: ++faros_rect_det_; break;
        case MotivoRecorteFaro::kVte: ++faros_rect_vte_; break;
        case MotivoRecorteFaro::kDetrasCamara: ++faros_rect_camara_; break;
        case MotivoRecorteFaro::kVacia: ++faros_rect_vacia_; break;
        default: break;
      }
    }
  }
  // The useful area of the bound targets: nothing is drawn below the scissor. If this draw reaches rows the last
  // clear of a target left as they were, they are cleared first (fh1_dk_borrar_area_util).
  // tijera is in host (DR-scaled) pixels; CompletarBanda and alto_usado/alto_borrado are in guest rows.
  {
    const uint32_t hasta_h = tijera.y + tijera.height;
    const uint32_t hasta =
        pase_escala_ != 1.0f ? uint32_t(std::ceil(float(hasta_h) / pase_escala_)) : hasta_h;
    if (__builtin_expect(hasta > pase_alto_cubierto_, 0)) {
      for (uint32_t i = 0, indice = 0; i < 4; ++i) {
        if (ImagenDk* imagen = imagenes_pase_[i]) {
          const uint32_t h_c = std::min(hasta, imagen->alto);
          if (__builtin_expect(h_c > imagen->alto_usado ||
                                   (imagen->banda_sucia && h_c > imagen->alto_borrado && !imagen->borrado_pendiente),
                               0)) {
            CompletarBanda(*imagen, h_c, true, indice);
          }
          ++indice;
        }
      }
      if (ImagenDk* prof = imagenes_pase_[4]) {
        const uint32_t h_c = std::min(hasta, prof->alto);
        if (__builtin_expect(h_c > prof->alto_usado ||
                                 (prof->banda_sucia && h_c > prof->alto_borrado && !prof->borrado_pendiente),
                             0)) {
          CompletarBanda(*prof, h_c, true, 0);
        }
      }
      pase_alto_cubierto_ = hasta;
    }
  }

  // --- Specialization and shared constants
  // FH1-nx: every constant at its default, with which each shader is correct as it is (docs/shaders.md). The package
  // is the GLSL before banjo-nx's passes, which declares 900-902 and the booleans only; with the passes (on one at a
  // time once the replay compares images) 908 = 0 keeps texture queries until the renderer fills the size buffer
  // (UBO 3). The rest are speed (sa2-nx render/pipeline.cpp sets them): booleans, alpha function, blend skip, early Z.
  const uint64_t huella_ps = ps ? ps->shader->huella : 0;
  // Renut's SharedConstants as FH1-nx's shader_common.h lays it out (1488 bytes): the draw's state the shaders read.
  // The texture and sampler indices (0-511) are bindings on deko3d (texb); the vertex fetch window (560, 576-959), the
  // bound fetches (1056) and the point state (1312) are not filled yet: their shaders are rejected below.
  if (p.generacion_booleanos == 0 || p.generacion_booleanos != compartidas_bool_gen_) {
#if defined(__aarch64__)
    const uint32_t* const rb = &r[gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031];
    vst1q_u32(&compartidas[kPalabraBooleanos], vld1q_u32(rb));
    vst1q_u32(&compartidas[kPalabraBooleanos + 4], vld1q_u32(rb + 4));
#else
    std::memcpy(&compartidas[kPalabraBooleanos], &r[gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031], 8 * sizeof(uint32_t));
#endif
    compartidas_bool_gen_ = p.generacion_booleanos;
    compartidas_sucias_ |= kCompSucioRango512;
  }
  if (!compartidas_alfa_valido_ || (estado_sucio_pendiente_ & kEstadoSucioAlfa)) {
    const uint32_t raw_alfa_ref = r[gr::XE_GPU_REG_RB_ALPHA_REF];
    const uint32_t raw_color_ctrl = r[gr::XE_GPU_REG_RB_COLORCONTROL];
    if (!compartidas_alfa_valido_ || raw_alfa_ref != compartidas_alfa_ref_raw_ ||
        raw_color_ctrl != compartidas_color_ctrl_raw_) {
      float umbral_alfa = Flotante(raw_alfa_ref);
      const uint32_t control_color = ControlColorEfectivo(raw_color_ctrl, &umbral_alfa);
      std::memcpy(&compartidas[kPalabraUmbralAlfa], &umbral_alfa, sizeof(umbral_alfa));
      compartidas[kPalabraFuncionAlfa] = ((control_color >> 3) & 0x1) ? (control_color & 0x7) : 7;
      compartidas_alfa_ref_raw_ = raw_alfa_ref;
      compartidas_color_ctrl_raw_ = raw_color_ctrl;
      compartidas_alfa_valido_ = true;
      compartidas_sucias_ |= kCompSucioRango512;
    }
    estado_sucio_pendiente_ &= ~kEstadoSucioAlfa;
  }
  if (compartidas_encuadre_gen_ != encuadre_generacion_ || compartidas_pase_serie_ != encuadre_pase_serie_ ||
      compartidas_primer_mosaico_ != encuadre_primer_mosaico_ ||
      compartidas_alto_destilado_ != encuadre_alto_destilado_ || compartidas_pase_escala_ != pase_escala_) {
    std::memcpy(&compartidas[kPalabraDesplazamientoPantalla], renut.desplazamiento, sizeof(renut.desplazamiento));
    std::memcpy(&compartidas[kPalabraEscalaPantalla], renut.escala, sizeof(renut.escala));
    compartidas[kPalabraPantalla] = renut.pantalla ? 1 : 0;
    std::memcpy(&compartidas[kPalabraTamanoViewport], renut.tamano, sizeof(renut.tamano));
    std::memcpy(&compartidas[kPalabraEscalaResolucion], &pase_escala_, sizeof(float));
    compartidas_encuadre_gen_ = encuadre_generacion_;
    compartidas_pase_serie_ = encuadre_pase_serie_;
    compartidas_primer_mosaico_ = encuadre_primer_mosaico_;
    compartidas_alto_destilado_ = encuadre_alto_destilado_;
    compartidas_pase_escala_ = pase_escala_;
    compartidas_sucias_ |= kCompSucioRango512 | kCompSucioRango960 | kCompSucioRango1328;
  }
  // What the host vertex index lacks of the guest's (renutVertexRegisters): the vertices are drawn from vmin on.
  if (compartidas[kPalabraTeselado + 3] != vmin) {
    compartidas[kPalabraTeselado + 3] = vmin;
    compartidas_sucias_ |= kCompSucioVmin;
  }
  if (__builtin_expect(compartidas[kPalabraFltMax] == 0, 0)) {
    const float flt_max = std::numeric_limits<float>::max();
    std::memcpy(&compartidas[kPalabraFltMax], &flt_max, sizeof(flt_max));
    compartidas_sucias_ |= kCompSucioRango1328;
  }
  if (p.generacion_bucles == 0 || p.generacion_bucles != compartidas_bucles_generacion_) {
    std::memcpy(&compartidas[kPalabraBucles], &r[gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00], 32 * sizeof(uint32_t));
    compartidas_bucles_generacion_ = p.generacion_bucles;
  }
  if (tipo == 1) {
    // Renut's point state (1312): PA_SU_POINT_SIZE holds half the width (16-31) and height (0-15) in 12.4 fixed
    // point, PA_SU_POINT_MINMAX the minimum (0-15) and maximum (16-31) size in 12.4.
    const uint32_t tamano = r[gr::XE_GPU_REG_PA_SU_POINT_SIZE], limites = r[gr::XE_GPU_REG_PA_SU_POINT_MINMAX];
    const float estado[4] = {float(tamano >> 16) / 8.0f, float(tamano & 0xFFFF) / 8.0f,
                             float(limites & 0xFFFF) / 16.0f, float(limites >> 16) / 16.0f};
    std::memcpy(&compartidas[kPalabraPuntos], estado, sizeof(estado));
    compartidas_puntos_escritos_ = true;
    compartidas_sucias_ |= kCompSucioPuntos;
  } else if (compartidas_puntos_escritos_) {
    std::memset(&compartidas[kPalabraPuntos], 0, 4 * sizeof(uint32_t));
    compartidas_puntos_escritos_ = false;
    compartidas_sucias_ |= kCompSucioPuntos;
  }

  // --- The deferred sky (fh1_nativo_cielo_aplazado; the Vulkan path's criteria, explained there). The dome is the
  // sky's pixel shader, opaque, testing depth without writing it, no stencil, 480 indices, the first draw of the
  // scene's pass. It may be moved past a draw that is opaque and writes depth (the depth test then discards the sky
  // exactly where that draw painted); the first draw that is not, a pass change or a copy emits it first.
  bool opaco_en_todos = true;
  if (cielo_pendiente_ || (huella_ps == kHuellaCielo && mascaras)) {
    for (uint32_t i = 0; i < 4 && opaco_en_todos; ++i) {
      const uint32_t mascara_i = (mascaras >> (i * 4)) & 0xF;
      if (!mascara_i) {
        continue;
      }
      const uint32_t m = r[kMezcla[i]];
      const bool color_directo = (m & 0x1F) == 1 && ((m >> 8) & 0x1F) == 0 && ((m >> 5) & 0x7) == 0;
      const bool alfa_directo = ((m >> 16) & 0x1F) == 1 && ((m >> 24) & 0x1F) == 0 && ((m >> 21) & 0x7) == 0;
      if (((mascara_i & 0x7) && !color_directo) || ((mascara_i & 0x8) && !alfa_directo)) {
        opaco_en_todos = false;
      }
    }
  }
  if (huella_ps == rain::kSkyPs) [[unlikely]] {
    AnotarCieloLluvia(r, claves, pitch);
  }
  // fh1_weather: this draw is of the scene, and the stencil it writes gets the road's bit (8) or is not to see it (16).
  uint32_t estencil_lluvia = 0;
  if (lluvia_.shaders.estado > 0 && pitch == 1280 && claves[0] && claves[4] &&
      rain::g_shared.wanted.load(std::memory_order_relaxed)) [[unlikely]] {
    estencil_lluvia = AnotarDibujoLluvia(r, control_profundidad, huella_ps);
  }
  const bool prueba_z_dibujo = (control_profundidad >> 1) & 0x1;
  const bool escribe_z_dibujo = prueba_z_dibujo && ((control_profundidad >> 2) & 0x1) && claves[4];
  bool es_cielo = false;
  if (huella_ps == kHuellaCielo && mascaras) {
    ++cielo_ps_visto_;
    const bool cat_ok = CategoriaDeDestino(pitch, claves) == kGpuEscena;
    const bool z_ok = prueba_z_dibujo && !escribe_z_dibujo;
    const bool stencil_ok = !(control_profundidad & 0x1);
    const bool salidas_ok = !(ps->salidas & 0x10);
    const bool idx_ok = con_indices && n_indices == kIndicesDomoCielo;
    const bool dib0_ok = dibujos_en_pase_ == 0;
    const bool es_el_domo = cat_ok && opaco_en_todos && z_ok && stencil_ok && salidas_ok && idx_ok && dib0_ok;
    if (!es_el_domo) {
      cielo_rej_cat_ += !cat_ok;
      cielo_rej_opaco_ += !opaco_en_todos;
      cielo_rej_z_ += !z_ok;
      cielo_rej_stencil_ += !stencil_ok;
      cielo_rej_salidas_ += !salidas_ok;
      cielo_rej_idx_ += !idx_ok;
      cielo_rej_dib0_ += !dib0_ok;
    } else if (en_oclusion) {
      ++cielo_rej_ocl_;
    }
    if (es_el_domo && ++cielo_guardia_en_fotograma_ > 1 && cielo_guardia_ != kCieloDescartado) {
      cielo_guardia_ = kCieloDescartado;
      REXLOG_WARN("[deko3d] sky: the guard sees {} domes in the SAME frame; nothing is deferred this session",
                  cielo_guardia_en_fotograma_);
    }
    es_cielo = hot_.aplazar_cielo && es_el_domo && cielo_guardia_ == kCieloAplazando && !en_oclusion;
  }
  if (cielo_pendiente_ && (es_cielo || !(opaco_en_todos && escribe_z_dibujo))) {
    EmitirCieloPendiente();  // before this draw binds anything
  }
  if (es_cubo_mip_directo) {
    // Already synchronized against cubo_mip_img->serie before binding the slice RT.
  } else if (!es_cielo) {
    const bool ps_peligros_ok =
        !n_texturas ||
        (tp_ps && (!tp_ps->tiene_resuelta ||
                   (tp_ps->peligro_ok_escritura == peligros_.EpocaEscritura() &&
                    tp_ps->peligro_ok_ranuras == ranuras_serie_epoca_ && !peligros_.Desbordado())));
    if (ps_peligros_ok && !n_texturas_vs && !transferencia_sin_barrera_ && !copia3d_pendiente_ &&
        !invalidar_zcull_ && trabajo_3d_sin_barrera_ && rop_sin_barrera_ && barreras_por_imagen_ &&
        !peligros_.Desbordado()) [[likely]] {
      // No transfer/copy/ZCULL/overflow pending and all PS textures already verified RAW-safe.
    } else {
      AntesDe3D(nullptr, 0, ps_peligros_ok ? nullptr : texturas_ptr, ps_peligros_ok ? 0 : n_texturas,
                texturas_vs.data(), n_texturas_vs);
      if (tp_ps && !peligros_.Desbordado()) {
        tp_ps->peligro_ok_escritura = peligros_.EpocaEscritura();
        tp_ps->peligro_ok_ranuras = ranuras_serie_epoca_;
      }
    }
    if (pase_admite_tiled_cache_ && !tiled_cache_activo_) {
      const int32_t min_dibujos = hot_.tiled_cache_min_dibujos;
      if (min_dibujos <= 1 || dibujos_en_pase_ + 1 >= uint32_t(min_dibujos)) {
        ActivarTiledCache();
      }
    }
  } else {
    AntesDe3D();  // a transfer recorded since the pass began (a cubemap's faces) is finished first
  }
  MarcarPasoBarrera(19);

  // A stencil test that cannot change a pixel or the stencil plane: ALWAYS with every outcome KEEP, or with the write mask 0
  // (the back face's own state only for polygons, as the depth/stencil block below takes it).
  const bool con_z = claves[4] != 0;
  const bool poligonal = EsPoligono(tipo);
  bool stencil_inerte = false;
  if (stencil_inerte_valido_ && !(estado_sucio_pendiente_ & kEstadoSucioProfundidad) &&
      con_z == stencil_inerte_con_z_ && poligonal == stencil_inerte_poligonal_) {
    stencil_inerte = stencil_inerte_previo_;
    stencil_inertes_ += stencil_inerte;
  } else {
    if ((control_profundidad & 0x1) && con_z) {
      const bool activo = hot_.stencil_inerte != 0;
      const uint32_t d = control_profundidad;
      const auto inerte = [](uint32_t comparacion, uint32_t fallo, uint32_t paso, uint32_t fallo_z, uint32_t refmascara) {
        return comparacion == 7 && ((fallo | paso | fallo_z) == 0 || ((refmascara >> 16) & 0xFF) == 0);
      };
      const bool frente_inerte = inerte((d >> 8) & 7, (d >> 11) & 7, (d >> 14) & 7, (d >> 17) & 7,
                                        r[gr::XE_GPU_REG_RB_STENCILREFMASK]);
      const bool dorso_inerte = ((d >> 7) & 0x1) && poligonal
                                    ? inerte((d >> 20) & 7, (d >> 23) & 7, (d >> 26) & 7, (d >> 29) & 7,
                                             r[gr::XE_GPU_REG_RB_STENCILREFMASK_BF])
                                    : frente_inerte;
      stencil_inerte = activo && frente_inerte && dorso_inerte;
      stencil_inertes_ += stencil_inerte;
    }
    stencil_inerte_previo_ = stencil_inerte;
    stencil_inerte_con_z_ = con_z;
    stencil_inerte_poligonal_ = poligonal;
    stencil_inerte_valido_ = true;
  }

  if (anticipar && n_copias_ventana && geometria_activa) {
    for (uint32_t i = 0; i < n_copias_ventana; ++i) {
      geometria_.AnticiparEntradaClave(copias_ventana[i].clave);
    }
  }

  // --- Shaders (512-entry direct-mapped draw caches bypass valores_vs/valores_ps construction and ShaderDe memcmp)
  const uint64_t esperando_antes = dibujos_esperando_shader_;
  const bool solo_posicion = hot_.solo_posicion != 0;
  const bool especializar_vs = hot_.especializar_vs != 0;
  const bool booleanos_constantes = hot_.booleanos_constantes != 0;
  const bool salidas_vs = hot_.salidas_vs != 0;
  // Wave 7-1: cache packed boolean bits per span while generacion_booleanos is unchanged (the same
  // generation-equality the fast MRU paths already trust); compartidas writes bump that generation.
  const auto empaquetar_booleanos = [&](std::span<const uint16_t> booleanos, CacheBooleanosPlano& cache) -> uint16_t {
    if (cache.valido && cache.datos == booleanos.data() && cache.n == booleanos.size() &&
        p.generacion_booleanos != 0 && cache.gen == p.generacion_booleanos) {
      return cache.bits;
    }
    uint16_t bits = 0;
    for (uint32_t j = 0; j < booleanos.size(); ++j) {
      const uint16_t b = booleanos[j];
      bits |= uint16_t(((compartidas[kPalabraBooleanos + (b >> 5)] >> (b & 31)) & 1u) << j);
    }
    cache = {booleanos.data(), booleanos.size(), p.generacion_booleanos, bits, true};
    return bits;
  };
  const auto especializada = [&](const EntradaShader& sh, const InfoShader& info,
                                 const fh1::deko::ConstanteEspecializacion* valores, size_t n,
                                 size_t n_generico, const EntradaVerticesDk* atados, uint64_t& listas,
                                 uint64_t& cayeron) -> const DkShader* {
    using Valores = std::span<const fh1::deko::ConstanteEspecializacion>;
    if (n > n_generico) {
      const uint64_t antes = dibujos_esperando_shader_;
      if (const DkShader* s = ShaderDe(sh, info, Valores(valores, n), atados, true)) {
        ++listas;
        return s;
      }
      dibujos_esperando_shader_ = antes;
      ++cayeron;
    }
    return ShaderDe(sh, info, Valores(valores, n_generico), atados);
  };

  const bool solo_posicion_ahora = solo_posicion && !ps && !geometria;
  // Points of one size (the vertex shader writes the size as zero) whose pixel shader reads TEXCOORD0 alone.
  const bool estrellas = geometria == &gs_puntos_ && gs_estrellas_valido_ && salidas_vs && info_ps &&
                         info_ps->uso.lee == 1u && (info_vs.uso.escribe & 1u) != 0 &&
                         (info_vs.uso.escribe_cero & (1u << 25)) != 0;
  if (estrellas) {
    geometria = &gs_estrellas_;
  }
  // The other geometry shaders read every output.
  const bool con_salidas = salidas_vs && info_ps && (!geometria || estrellas);
  uint32_t leidas_vs = 0;
  bool hay_leidas_vs = false;
  if (con_salidas && info_vs.uso.escribe) {
    const uint32_t leidas = info_ps->uso.lee & info_vs.uso.escribe;
    if (leidas != info_vs.uso.escribe) {
      leidas_vs = leidas;
      hay_leidas_vs = true;
    }
  }
  const uint8_t flags_vs = uint8_t((solo_posicion_ahora ? 1u : 0u) | (hay_leidas_vs ? 2u : 0u) |
                                   ((especializar_vs && renut.pantalla) ? 4u : 0u));
  const DkShader* vs = nullptr;
  uint32_t vs_inputs_dibujo = ~0u;
  const bool vs_bool_igual = !booleanos_constantes || info_vs.booleanos.empty() ||
                             (p.generacion_booleanos != 0 && p.generacion_booleanos == ultimo_dvs_bool_gen_);
  if (__builtin_expect(!n_copias_ventana && vs_bool_igual && ultimo_dvs_.resultado &&
                           ultimo_dvs_.generacion == generacion_shaders_ && ultimo_dvs_.vs == p.vs &&
                           ultimo_dvs_.entrada == entrada && ultimo_dvs_.flags == flags_vs &&
                           ultimo_dvs_.leidas == leidas_vs && ultimo_dvs_.fijadas == 0,
                       1)) {
    vs = ultimo_dvs_.resultado;
    vs_inputs_dibujo = ultimo_dvs_.vs_inputs;
    vs_espec_ += ultimo_dvs_.fue_espec;
  } else if (!n_copias_ventana) {
    for (uint32_t k = 1; k < dvs_mru_.size(); ++k) {
      EntradaDrawVsMru& m = dvs_mru_[dvs_mru_orden_[k]];
      const bool b_ok = !booleanos_constantes || info_vs.booleanos.empty() ||
                        (p.generacion_booleanos != 0 && p.generacion_booleanos == m.bool_gen);
      if (b_ok && m.dvs.resultado && m.dvs.generacion == generacion_shaders_ && m.dvs.vs == p.vs &&
          m.dvs.entrada == entrada && m.dvs.flags == flags_vs && m.dvs.leidas == leidas_vs &&
          m.dvs.fijadas == 0) {
        // Index-tracked promotion: rotate orden bytes only, no EntradaDrawVsMru struct moves.
        const uint8_t phys = dvs_mru_orden_[k];
        for (uint32_t j = k; j > 0; --j) {
          dvs_mru_orden_[j] = dvs_mru_orden_[j - 1];
        }
        dvs_mru_orden_[0] = phys;
        previo_dvs_ = ultimo_dvs_;
        ultimo_dvs_ = m.dvs;
        ultimo_dvs_bool_gen_ = m.bool_gen;
        vs = m.dvs.resultado;
        vs_inputs_dibujo = m.dvs.vs_inputs;
        vs_espec_ += m.dvs.fue_espec;
        break;
      }
    }
  }
  if (!vs) {
    const uint16_t bool_bits_vs =
        (booleanos_constantes && !info_vs.booleanos.empty()) ? empaquetar_booleanos(info_vs.booleanos, cache_bool_vs_) : 0;
    uint32_t fijadas_vs = 0, bajas_vs = 0, altas_vs = 0;
    if (especializar_vs && n_copias_ventana) {
      for (uint32_t i = 0; i < n_copias_ventana; ++i) {
        const uint32_t ranura = copias_ventana[i].ranura;
        if (ranura >= 64 && ranura < 96) {
          const uint32_t i64 = ranura - 64;
          fijadas_vs |= 1u << i64;
          (i64 < 16 ? bajas_vs : altas_vs) |= (copias_ventana[i].orden & 3u) << (2 * (i64 % 16));
        }
      }
    }
    const auto registrar_dvs_mru = [&](const EntradaDrawVs& dvs_e, uint64_t bg) {
      const uint8_t phys = dvs_mru_orden_[3];
      dvs_mru_orden_[3] = dvs_mru_orden_[2];
      dvs_mru_orden_[2] = dvs_mru_orden_[1];
      dvs_mru_orden_[1] = dvs_mru_orden_[0];
      dvs_mru_orden_[0] = phys;
      dvs_mru_[phys] = {dvs_e, bg};
    };
    if (ultimo_dvs_.resultado && ultimo_dvs_.generacion == generacion_shaders_ && ultimo_dvs_.vs == p.vs &&
        ultimo_dvs_.entrada == entrada && ultimo_dvs_.flags == flags_vs && ultimo_dvs_.leidas == leidas_vs &&
        ultimo_dvs_.bool_bits == bool_bits_vs && ultimo_dvs_.fijadas == fijadas_vs && ultimo_dvs_.bajas == bajas_vs &&
        ultimo_dvs_.altas == altas_vs) {
      vs = ultimo_dvs_.resultado;
      vs_inputs_dibujo = ultimo_dvs_.vs_inputs;
      vs_espec_ += ultimo_dvs_.fue_espec;
      ultimo_dvs_bool_gen_ = p.generacion_booleanos;
      dvs_mru_[dvs_mru_orden_[0]] = {ultimo_dvs_, p.generacion_booleanos};
    } else if (previo_dvs_.resultado && previo_dvs_.generacion == generacion_shaders_ && previo_dvs_.vs == p.vs &&
               previo_dvs_.entrada == entrada && previo_dvs_.flags == flags_vs && previo_dvs_.leidas == leidas_vs &&
               previo_dvs_.bool_bits == bool_bits_vs && previo_dvs_.fijadas == fijadas_vs &&
               previo_dvs_.bajas == bajas_vs && previo_dvs_.altas == altas_vs) {
      vs = previo_dvs_.resultado;
      vs_inputs_dibujo = previo_dvs_.vs_inputs;
      vs_espec_ += previo_dvs_.fue_espec;
      std::swap(ultimo_dvs_, previo_dvs_);
      ultimo_dvs_bool_gen_ = p.generacion_booleanos;
      registrar_dvs_mru(ultimo_dvs_, p.generacion_booleanos);
    } else {
      const uint64_t h_dvs =
          (uint64_t(uintptr_t(p.vs)) * 0x9E3779B97F4A7C15ull) ^
          (uint64_t(uintptr_t(entrada)) * 0xBF58476D1CE4E5B9ull) ^
          (uint64_t(leidas_vs) * 0x94D049BB133111EBull) ^
          ((uint64_t(bool_bits_vs) | (uint64_t(flags_vs) << 16) | (uint64_t(fijadas_vs) << 24)) *
           0xBF58476D1CE4E5B9ull) ^
          ((uint64_t(bajas_vs) ^ (uint64_t(altas_vs) << 32)) * 0x94D049BB133111EBull);
      const uint32_t idx_dvs = uint32_t((h_dvs * 0x9E3779B97F4A7C15ull) >> 53);
      EntradaDrawVs& dvs = cache_draw_vs_[idx_dvs];
      if (dvs.resultado && dvs.generacion == generacion_shaders_ && dvs.vs == p.vs && dvs.entrada == entrada &&
          dvs.flags == flags_vs && dvs.leidas == leidas_vs && dvs.bool_bits == bool_bits_vs &&
          dvs.fijadas == fijadas_vs && dvs.bajas == bajas_vs && dvs.altas == altas_vs) {
        vs = dvs.resultado;
        vs_inputs_dibujo = dvs.vs_inputs;
        vs_espec_ += dvs.fue_espec;
        previo_dvs_ = ultimo_dvs_;
        ultimo_dvs_ = dvs;
        ultimo_dvs_bool_gen_ = p.generacion_booleanos;
        registrar_dvs_mru(dvs, p.generacion_booleanos);
      } else {
        fh1::deko::ConstanteEspecializacion valores_vs[72];
        size_t n_vs = 0;
        valores_vs[n_vs++] = {908, 0};
        if (solo_posicion_ahora) {
          valores_vs[n_vs++] = {905, 0};
        }
        const size_t n_vs_generico = n_vs;
        if (booleanos_constantes && !info_vs.booleanos.empty()) {
          n_vs = AnadirBooleanos(info_vs.booleanos, compartidas, valores_vs, n_vs);
        }
        if (hay_leidas_vs) {
          valores_vs[n_vs++] = {905, leidas_vs};
        }
        if (especializar_vs) {
          const bool especializar_entradas = hot_.especializar_entradas != 0;
          valores_vs[n_vs++] = {932, 1u | (renut.pantalla ? 2u : 0u) | 4u};
          if (info_vs.uso.lee_atados) {
            for (uint32_t k = 0; k < 16; ++k) {
              const uint32_t id = k < 12 ? (920u + k) : (933u + (k - 12u));
              valores_vs[n_vs++] = {id, entrada->atados[k][3] + 1u};
            }
            if (info_vs.tiene_ranuras_atadas) {
              for (uint32_t w = 0; w < 4; ++w) {
                uint32_t ranuras = 0;
                for (uint32_t j = 0; j < 4; ++j) {
                  const uint32_t k = w * 4u + j;
                  const uint32_t s =
                      (entrada->atados[k][3] != 0 && entrada->atados[k][0] < 96u) ? entrada->atados[k][0] : 255u;
                  ranuras |= s << (j * 8u);
                }
                valores_vs[n_vs++] = {fh1::deko::kConstanteRanurasAtadas + w, ranuras};
              }
            }
          }
          if (fijadas_vs) {
            valores_vs[n_vs++] = {937, fijadas_vs};
            valores_vs[n_vs++] = {938, bajas_vs};
            valores_vs[n_vs++] = {939, altas_vs};
          }
          if (especializar_entradas && info_vs.mascara_entradas) {
            uint32_t m = info_vs.mascara_entradas;
            while (m) {
              const uint32_t k = uint32_t(__builtin_ctz(m));
              m &= m - 1u;
              valores_vs[n_vs++] = {fh1::deko::kConstanteEntradas + k,
                                    fh1::deko::PalabraEntrada(entrada->entradas_vs[k])};
            }
          }
        }
        const uint64_t listas_antes = vs_espec_;
        const uint64_t cayeron_antes = vs_espec_esperando_;
        vs = especializada(*p.vs, info_vs, valores_vs, n_vs, n_vs_generico, entrada, vs_espec_, vs_espec_esperando_);
        if (vs) {
          if (vs_espec_esperando_ != cayeron_antes) {
            provisionales_pendientes_ = true;
          }
          if (const auto it_vs = datos_shaders_.find(vs); it_vs != datos_shaders_.end()) {
            vs_inputs_dibujo = it_vs->second.vs_inputs;
          }
          dvs.vs = p.vs;
          dvs.entrada = entrada;
          dvs.resultado = vs;
          dvs.generacion = generacion_shaders_;
          dvs.leidas = leidas_vs;
          dvs.fijadas = fijadas_vs;
          dvs.bajas = bajas_vs;
          dvs.altas = altas_vs;
          dvs.vs_inputs = vs_inputs_dibujo;
          dvs.bool_bits = bool_bits_vs;
          dvs.flags = flags_vs;
          dvs.fue_espec = vs_espec_ != listas_antes ? 1 : 0;
          previo_dvs_ = ultimo_dvs_;
          ultimo_dvs_ = dvs;
          ultimo_dvs_bool_gen_ = p.generacion_booleanos;
          registrar_dvs_mru(dvs, p.generacion_booleanos);
        }
      }
    }
  }

  // Depth-only fast path (!ps, ~39% of heavy-race draws): skip all PS specialization logic.
  const DkShader* fs = nullptr;
  bool alfa_por_constante = false;
  if (!ps) {
    fs = fs_vacio_valido_ ? &fs_vacio_ : nullptr;
  } else {
    const bool z_temprana = hot_.z_temprana != 0;
    const bool alfa_constante = hot_.alfa_constante != 0;
    const bool recorte_salidas = hot_.recorte_salidas != 0;
    const bool mezcla_salto = hot_.mezcla_salto != 0;
    bool temprana = false;
    // The cars test GEQUAL on an alpha that is one constant (their fade): when it passes, no pixel is discarded, and the
    // draw is an opaque one for early Z and the 903 variant.
    if (compartidas[kPalabraFuncionAlfa] != 7u && info_ps->constante_alfa >= 0) {
      alfa_por_constante = fh1::deko::PasaPruebaAlfa(compartidas[kPalabraFuncionAlfa],
                                                     Flotante(r[kRegConstantesPs + uint32_t(info_ps->constante_alfa)]),
                                                     Flotante(compartidas[kPalabraUmbralAlfa]));
    }
    const uint32_t funcion_alfa = alfa_por_constante ? 7u : compartidas[kPalabraFuncionAlfa];
    if (z_temprana && claves[4] && !(ps->salidas & 0x10)) {
      const bool sin_stencil = !(control_profundidad & 0x1) || stencil_inerte;
      if ((prueba_z_dibujo && !escribe_z_dibujo && sin_stencil && !en_oclusion) || con_limites_z) {
        temprana = true;
      } else if (hot_.z_temprana_opacos && (prueba_z_dibujo || !sin_stencil) && !info_ps->descarta_glsl &&
                 !info_ps->escribe_z_glsl && funcion_alfa == 7u &&
                 (escribe_z_dibujo || (control_profundidad & 0x1))) {
        // Real opaque/stencil Early-Z (veinte64): when the PS has zero intrinsic discards, zero gl_FragDepth writes,
        // zero alpha-test/alpha-to-coverage (funcion_alfa == 7u), and SaltoDeMezcla (900) is
        // guaranteed 0 (escribe_prof is true because escribe_z_dibujo or control_profundidad & 0x1 is set), every
        // rasterized fragment survives PS with identical depth and coverage. Running depth + stencil tests/updates
        // early (layout(early_fragment_tests) in;) is 100% bit-exact even with active stencil!
        temprana = true;
      }
    }
    dibujos_z_temprana_ += temprana;
    const uint32_t alfa_fn = alfa_constante ? funcion_alfa + 1 : 0u;
    const uint32_t ceros_ps = con_salidas ? (info_vs.uso.escribe_cero & info_ps->uso.lee) : 0u;
    const uint8_t temprana_u8 = temprana ? 1u : 0u;
    const uint8_t txq_guest_u8 = usar_txq_guest ? 1u : 0u;
    const uint8_t estado_ps_base =
        uint8_t((alfa_fn & 0xFu) | (temprana_u8 << 6) | (txq_guest_u8 << 7));
    const bool ps_bool_igual = !booleanos_constantes || info_ps->booleanos.empty() ||
                               (p.generacion_booleanos != 0 && p.generacion_booleanos == ultimo_dps_bool_gen_);
    if (__builtin_expect(ultimo_dps_rapido_valido_ && ps_bool_igual && ultimo_dps_.resultado &&
                             ultimo_dps_.generacion == generacion_shaders_ && ultimo_dps_.ps == ps &&
                             (ultimo_dps_.estado & 0xCFu) == estado_ps_base && ultimo_dps_.ceros == ceros_ps &&
                             g_.pase_serie == ultimo_dps_pase_serie_ && mascaras == ultimo_dps_mascaras_,
                         1)) {
      fs = ultimo_dps_.resultado;
      ps_espec_ += ultimo_dps_.fue_espec;
      if (recorte_salidas && ultimo_dps_.recorte) {
        ++ps_recortados_;
      }
    } else {
      const uint8_t dw_raw = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
      for (uint32_t k = 1; k < dps_mru_.size(); ++k) {
        EntradaDrawPsMru& m = dps_mru_[dps_mru_orden_[k]];
        if (!m.valido || !m.dps.resultado || m.dps.generacion != generacion_shaders_ || m.dps.ps != ps ||
            (m.dps.estado & 0xCFu) != estado_ps_base || m.dps.ceros != ceros_ps ||
            g_.pase_serie != m.pase_serie || mascaras != m.mascaras || m.depth_write_raw != dw_raw) {
          continue;
        }
        const bool b_ok = !booleanos_constantes || info_ps->booleanos.empty() ||
                          (p.generacion_booleanos != 0 && p.generacion_booleanos == m.bool_gen);
        if (!b_ok || m.mezclas[0] != r[kMezcla[0]] || m.mezclas[1] != r[kMezcla[1]] ||
            m.mezclas[2] != r[kMezcla[2]] || m.mezclas[3] != r[kMezcla[3]]) {
          continue;
        }
        // Index-tracked promotion: rotate orden bytes only, no EntradaDrawPsMru struct moves.
        const uint8_t phys = dps_mru_orden_[k];
        for (uint32_t j = k; j > 0; --j) {
          dps_mru_orden_[j] = dps_mru_orden_[j - 1];
        }
        dps_mru_orden_[0] = phys;
        previo_dps_ = ultimo_dps_;
        ultimo_dps_ = m.dps;
        ultimo_dps_pase_serie_ = m.pase_serie;
        ultimo_dps_bool_gen_ = m.bool_gen;
        ultimo_dps_mascaras_ = m.mascaras;
        ultimo_dps_mezclas_[0] = m.mezclas[0];
        ultimo_dps_mezclas_[1] = m.mezclas[1];
        ultimo_dps_mezclas_[2] = m.mezclas[2];
        ultimo_dps_mezclas_[3] = m.mezclas[3];
        ultimo_dps_depth_write_raw_ = m.depth_write_raw;
        ultimo_dps_rapido_valido_ = true;
        fs = m.dps.resultado;
        ps_espec_ += m.dps.fue_espec;
        if (recorte_salidas && m.dps.recorte) {
          ++ps_recortados_;
        }
        break;
      }
    }
    if (!fs) {
      const auto registrar_dps_mru = [&](const EntradaDrawPs& dps_e) {
        const uint8_t phys = dps_mru_orden_[3];
        dps_mru_orden_[3] = dps_mru_orden_[2];
        dps_mru_orden_[2] = dps_mru_orden_[1];
        dps_mru_orden_[1] = dps_mru_orden_[0];
        dps_mru_orden_[0] = phys;
        EntradaDrawPsMru& dst = dps_mru_[phys];
        dst.dps = dps_e;
        dst.pase_serie = g_.pase_serie;
        dst.bool_gen = p.generacion_booleanos;
        dst.mascaras = mascaras;
        dst.mezclas[0] = r[kMezcla[0]];
        dst.mezclas[1] = r[kMezcla[1]];
        dst.mezclas[2] = r[kMezcla[2]];
        dst.mezclas[3] = r[kMezcla[3]];
        dst.depth_write_raw = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
        dst.valido = 1;
      };
      const uint16_t bool_bits_ps =
          (booleanos_constantes && !info_ps->booleanos.empty()) ? empaquetar_booleanos(info_ps->booleanos, cache_bool_ps_) : 0;
      uint32_t recorte_ps = 0;
      if (recorte_salidas) {
        const uint32_t mezclas[4] = {r[kMezcla[0]], r[kMezcla[1]], r[kMezcla[2]], r[kMezcla[3]]};
        recorte_ps = RecorteDeSalidas(claves, mascaras, ps->salidas, mezclas);
        if (recorte_ps) {
          ++ps_recortados_;
        }
      }
      uint32_t modo_mezcla_ps = 0;
      if (mezcla_salto) {
        const bool unico = claves[0] && !claves[1] && !claves[2] && !claves[3];
        const bool escribe_prof = claves[4] && ((control_profundidad & 0x1) || ((control_profundidad >> 2) & 0x1));
        modo_mezcla_ps =
            SaltoDeMezcla(unico, (r[kInfoColor[0]] >> 16) & 0xF, escribe_prof, mascaras & 0xF, r[kMezcla[0]]);
      }
      const uint8_t estado_ps = uint8_t(estado_ps_base | ((modo_mezcla_ps & 0x3u) << 4));
      const uint16_t recorte_u16 = uint16_t(recorte_ps);
      if (ultimo_dps_.resultado && ultimo_dps_.generacion == generacion_shaders_ && ultimo_dps_.ps == ps &&
          ultimo_dps_.estado == estado_ps && ultimo_dps_.bool_bits == bool_bits_ps &&
          ultimo_dps_.recorte == recorte_u16 && ultimo_dps_.ceros == ceros_ps) {
        fs = ultimo_dps_.resultado;
        ps_espec_ += ultimo_dps_.fue_espec;
        ultimo_dps_pase_serie_ = g_.pase_serie;
        ultimo_dps_bool_gen_ = p.generacion_booleanos;
        ultimo_dps_mascaras_ = mascaras;
        ultimo_dps_mezclas_[0] = r[kMezcla[0]];
        ultimo_dps_mezclas_[1] = r[kMezcla[1]];
        ultimo_dps_mezclas_[2] = r[kMezcla[2]];
        ultimo_dps_mezclas_[3] = r[kMezcla[3]];
        ultimo_dps_depth_write_raw_ = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
        ultimo_dps_rapido_valido_ = true;
        registrar_dps_mru(ultimo_dps_);
      } else if (previo_dps_.resultado && previo_dps_.generacion == generacion_shaders_ && previo_dps_.ps == ps &&
                 previo_dps_.estado == estado_ps && previo_dps_.bool_bits == bool_bits_ps &&
                 previo_dps_.recorte == recorte_u16 && previo_dps_.ceros == ceros_ps) {
        fs = previo_dps_.resultado;
        ps_espec_ += previo_dps_.fue_espec;
        std::swap(ultimo_dps_, previo_dps_);
        ultimo_dps_pase_serie_ = g_.pase_serie;
        ultimo_dps_bool_gen_ = p.generacion_booleanos;
        ultimo_dps_mascaras_ = mascaras;
        ultimo_dps_mezclas_[0] = r[kMezcla[0]];
        ultimo_dps_mezclas_[1] = r[kMezcla[1]];
        ultimo_dps_mezclas_[2] = r[kMezcla[2]];
        ultimo_dps_mezclas_[3] = r[kMezcla[3]];
        ultimo_dps_depth_write_raw_ = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
        ultimo_dps_rapido_valido_ = true;
        registrar_dps_mru(ultimo_dps_);
      } else {
        const uint64_t h_dps =
            (uint64_t(uintptr_t(ps)) * 0x9E3779B97F4A7C15ull) ^
            (uint64_t(ceros_ps) * 0xBF58476D1CE4E5B9ull) ^
            ((uint64_t(bool_bits_ps) | (uint64_t(recorte_u16) << 16) | (uint64_t(estado_ps) << 32)) *
             0x94D049BB133111EBull);
        const uint32_t idx_dps = uint32_t((h_dps * 0x9E3779B97F4A7C15ull) >> 53);
        EntradaDrawPs& dps = cache_draw_ps_[idx_dps];
        if (dps.resultado && dps.generacion == generacion_shaders_ && dps.ps == ps &&
            dps.estado == estado_ps && dps.bool_bits == bool_bits_ps &&
            dps.recorte == recorte_u16 && dps.ceros == ceros_ps) {
          fs = dps.resultado;
          ps_espec_ += dps.fue_espec;
          previo_dps_ = ultimo_dps_;
          ultimo_dps_ = dps;
          ultimo_dps_pase_serie_ = g_.pase_serie;
          ultimo_dps_bool_gen_ = p.generacion_booleanos;
          ultimo_dps_mascaras_ = mascaras;
          ultimo_dps_mezclas_[0] = r[kMezcla[0]];
          ultimo_dps_mezclas_[1] = r[kMezcla[1]];
          ultimo_dps_mezclas_[2] = r[kMezcla[2]];
          ultimo_dps_mezclas_[3] = r[kMezcla[3]];
          ultimo_dps_depth_write_raw_ = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
          ultimo_dps_rapido_valido_ = true;
          registrar_dps_mru(dps);
        } else {
          fh1::deko::ConstanteEspecializacion valores_ps[48] = {{908, txq_guest_u8}, {903, alfa_fn}, {909, temprana_u8}};
          constexpr size_t kN_ps_generico = 3;
          size_t n_ps = kN_ps_generico;
          if (booleanos_constantes && !info_ps->booleanos.empty()) {
            n_ps = AnadirBooleanos(info_ps->booleanos, compartidas, valores_ps, n_ps);
          }
          if (recorte_ps) {
            valores_ps[n_ps++] = {901, recorte_ps};
          }
          if (modo_mezcla_ps) {
            valores_ps[n_ps++] = {900, modo_mezcla_ps};
          }
          if (ceros_ps) {
            valores_ps[n_ps++] = {906, ceros_ps};
          }
          const uint64_t listas_antes = ps_espec_;
          const uint64_t cayeron_antes = ps_espec_esperando_;
          fs = especializada(*ps, *info_ps, valores_ps, n_ps, kN_ps_generico, nullptr, ps_espec_, ps_espec_esperando_);
          if (fs) {
            if (ps_espec_esperando_ != cayeron_antes) {
              provisionales_pendientes_ = true;
            }
            dps.ps = ps;
            dps.resultado = fs;
            dps.generacion = generacion_shaders_;
            dps.ceros = ceros_ps;
            dps.bool_bits = bool_bits_ps;
            dps.recorte = recorte_u16;
            dps.estado = estado_ps;
            dps.fue_espec = ps_espec_ != listas_antes ? 1 : 0;
            previo_dps_ = ultimo_dps_;
            ultimo_dps_ = dps;
            ultimo_dps_pase_serie_ = g_.pase_serie;
            ultimo_dps_bool_gen_ = p.generacion_booleanos;
            ultimo_dps_mascaras_ = mascaras;
            ultimo_dps_mezclas_[0] = r[kMezcla[0]];
            ultimo_dps_mezclas_[1] = r[kMezcla[1]];
            ultimo_dps_mezclas_[2] = r[kMezcla[2]];
            ultimo_dps_mezclas_[3] = r[kMezcla[3]];
            ultimo_dps_depth_write_raw_ = (control_profundidad & 0x5u) != 0 ? 1u : 0u;
            ultimo_dps_rapido_valido_ = true;
            registrar_dps_mru(dps);
          }
        }
      }
    }
  }
  if (!vs || !fs) {
    if (dibujos_esperando_shader_ != esperando_antes) {
      return Rechazar(61, "shader compiling in the background: not drawn until it is ready");
    }
    return Rechazar(60, "shader without DKSH");
  }
  nucleo_.InvalidarCodigoSiHaceFalta();  // code copied in the middle of a frame (fh1_dk_nucleo.h)
  MarcarPasoBarrera(20);
  enlaces_vs_ += vs != g_.vs;  // the report's shader binds a frame (the output masks make a vertex variant per pixel mask)
  enlaces_ps_ += fs != g_.ps;
  if (vs != g_.vs || fs != g_.ps || geometria != g_.gs) {
    // The stages of the mask not given are turned off: a draw without a geometry shader unbinds the last one.
    // FH1-nx: only the stages that changed (renut-nx); after the sky or a clear nothing tracked holds, so all.
    const bool parcial = hot_.enlace_parcial != 0;
    uint32_t etapas = DkStageFlag_GraphicsMask;
    const DkShader* shaders[3] = {vs, fs, geometria};
    uint32_t n_shaders = geometria ? 3 : 2;
    if (parcial && g_.valido && g_.vs && g_.ps) {
      etapas = 0;
      n_shaders = 0;
      if (vs != g_.vs) {
        etapas |= DkStageFlag_Vertex;
        shaders[n_shaders++] = vs;
      }
      if (fs != g_.ps) {
        etapas |= DkStageFlag_Fragment;
        shaders[n_shaders++] = fs;
      }
      if (geometria != g_.gs) {
        etapas |= DkStageFlag_Geometry;
        if (geometria) shaders[n_shaders++] = geometria;
      }
    }
    dkCmdBufBindShaders(cmd, etapas, shaders, n_shaders);
    ++copia_epoca_;  // preparing this draw's textures may have made a copy: the next one must bind its state again
    g_.vs_inputs_actual = vs_inputs_dibujo;
    g_.vs = vs;
    g_.ps = fs;
    g_.gs = geometria;
  }
  if (anticipar && geometria_activa) {
    for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
      geometria_.AnticiparEntradaClave(origenes[b].clave);
    }
  }
  MarcarPasoBarrera(21);

  // --- Fixed state: single top-level fast-path guard skips all 6 blocks in 1 branch when unchanged
  constexpr uint32_t kMascaraEstadoFijo = kEstadoSucioRaster | kEstadoSucioMezcla | kEstadoSucioMezclaConst |
                                          kEstadoSucioProfundidad | kEstadoSucioEncuadre;
  const uint32_t raw_raster = (modo_sc & 0x7u) | ((tipo == 8) ? 8u : 0u) | (con_sesgo ? 16u : 0u);
  const uint32_t c_mask = (claves[0] ? 1u : 0u) | (claves[1] ? 2u : 0u) | (claves[2] ? 4u : 0u) | (claves[3] ? 8u : 0u);
  const uint32_t raw_color_mask = (c_mask << 16) | (mascaras & 0xFFFFu);
  const uint32_t raw_ds_flags =
      (con_z ? 1u : 0u) | (stencil_inerte ? 2u : 0u) | (poligonal ? 4u : 0u) | estencil_lluvia;
  static_assert(sizeof(DkScissor) == 16);
  constexpr float kSesgoClamp = 0.0f;
  uint64_t sesgo_bits = 0, g_sesgo_bits = 0;
  if (con_sesgo) {
    std::memcpy(&sesgo_bits, sesgo, 8);
    std::memcpy(&g_sesgo_bits, g_.sesgo, 8);
  }
  const bool sesgo_igual =
      !con_sesgo || (g_.sesgo_valido && sesgo_bits == g_sesgo_bits && g_.sesgo_clamp == kSesgoClamp);
  const uint64_t raw_estado_fijo =
      Grabado::EmpaquetarEstadoFijo(raw_raster, raw_color_mask, raw_ds_flags, reinicio, p.primer_mosaico);
  const bool estado_fijo_igual =
      g_.valido && (estado_sucio_pendiente_ & kMascaraEstadoFijo) == 0 && sesgo_igual &&
      raw_estado_fijo == g_.raw_estado_fijo &&
      g_.viewport_pase_serie == g_.pase_serie && g_.viewport_alto_destilado == p.alto_destilado &&
      RegistroIgual16(reinterpret_cast<const uint32_t*>(&tijera), reinterpret_cast<const uint32_t*>(&g_.tijera));
  if (!estado_fijo_igual) {
    if (!g_.valido || raw_raster != g_.raw_raster) {
      DkRasterizerState rs = Ceros<DkRasterizerState>();
      dkRasterizerStateDefaults(&rs);
      const bool frente = modo_sc & 0x1, dorso = (modo_sc >> 1) & 0x1;
      rs.cullMode = frente && dorso ? DkFace_FrontAndBack : frente ? DkFace_Front : dorso ? DkFace_Back : DkFace_None;
      if (tipo == 8) {
        rs.cullMode = DkFace_None;  // rectangles are not culled (Renut: a clear's rectangle runs either way round)
      }
      // PA_SU_SC_MODE_CNTL.face: 1 = clockwise is the front. deko3d decides the facing in framebuffer coordinates
      // (row 0 at the top) like Vulkan, and the window positions are the same with a flipped viewport.
      rs.frontFace = (modo_sc & 0x4) ? DkFrontFace_CW : DkFrontFace_CCW;
      rs.provokingVertex = DkProvokingVertex_First;  // the Vulkan path's
      rs.depthBiasEnableMask = con_sesgo ? DkPolygonFlag_All : 0;
      if (!g_.valido || !Iguales(rs, g_.raster)) {
        dkCmdBufBindRasterizerState(cmd, &rs);
        g_.raster = rs;
      }
      g_.raw_raster = raw_raster;
    }
    if (!g_.valido || (estado_sucio_pendiente_ & kEstadoSucioMezcla) || raw_color_mask != g_.raw_color_mask) {
      const uint32_t rm0 = claves[0] ? (r[kMezcla[0]] & 0x1FFF1FFFu) : 0u;
      const uint32_t rm1 = claves[1] ? (r[kMezcla[1]] & 0x1FFF1FFFu) : 0u;
      const uint32_t rm2 = claves[2] ? (r[kMezcla[2]] & 0x1FFF1FFFu) : 0u;
      const uint32_t rm3 = claves[3] ? (r[kMezcla[3]] & 0x1FFF1FFFu) : 0u;
      if (!g_.valido || raw_color_mask != g_.raw_color_mask ||
          rm0 != g_.raw_mezclas[0] || rm1 != g_.raw_mezclas[1] ||
          rm2 != g_.raw_mezclas[2] || rm3 != g_.raw_mezclas[3]) {
        const uint64_t kc_base = (uint64_t(raw_color_mask) << 32) ^ uint64_t(rm0);
        uint64_t kc = (kc_base * 0x9E3779B97F4A7C15ull) ^ uint64_t(rm1);
        kc = (kc * 0xBF58476D1CE4E5B9ull) ^ uint64_t(rm2);
        kc = (kc * 0x94D049BB133111EBull) ^ uint64_t(rm3);
        CacheEstadoColor& cc = cache_estado_color_[uint32_t(kc ^ (kc >> 32)) & (kCacheEstadoColor - 1)];
        if (!cc.valido || cc.raw_color_mask != raw_color_mask || cc.rm[0] != rm0 || cc.rm[1] != rm1 ||
            cc.rm[2] != rm2 || cc.rm[3] != rm3) {
          cc.color = Ceros<DkColorState>();
          dkColorStateDefaults(&cc.color);
          cc.mascaras = Ceros<DkColorWriteState>();
          cc.mascaras.masks = 0;
          cc.mezclas = {};
          const uint32_t rms[4] = {rm0, rm1, rm2, rm3};
          uint32_t n = 0;
          for (uint32_t i = 0; i < 4; ++i) {
            if (!claves[i]) {
              continue;
            }
            const uint32_t m = rms[i];
            const uint32_t mascara = (mascaras >> (i * 4)) & 0xF;
            const uint32_t fuente_c = m & 0x1F, op = (m >> 5) & 0x7, destino_c = (m >> 8) & 0x1F;
            const uint32_t fuente_a = (m >> 16) & 0x1F, op_a = (m >> 21) & 0x7, destino_a = (m >> 24) & 0x1F;
            // Blending only where it changes a written channel (the Vulkan backend's criterion).
            const bool color_directo = fuente_c == 1 && destino_c == 0 && op == 0;
            const bool alfa_directo = fuente_a == 1 && destino_a == 0 && op_a == 0;
            const bool mezcla = ((mascara & 0x7) && !color_directo) || ((mascara & 0x8) && !alfa_directo);
            dkColorStateSetBlendEnable(&cc.color, n, mezcla);
            dkColorWriteStateSetMask(&cc.mascaras, n, mascara);
            DkBlendState& b = cc.mezclas[n];
            b = Ceros<DkBlendState>();
            if (mezcla) {
              b.colorBlendOp = OperacionDe(op);
              b.srcColorBlendFactor = FactorDe(fuente_c);
              b.dstColorBlendFactor = FactorDe(destino_c);
              b.alphaBlendOp = OperacionDe(op_a);
              b.srcAlphaBlendFactor = FactorDe(fuente_a);
              b.dstAlphaBlendFactor = FactorDe(destino_a);
            }
            ++n;
          }
          cc.n_colores = n;
          cc.raw_color_mask = raw_color_mask;
          cc.rm[0] = rm0;
          cc.rm[1] = rm1;
          cc.rm[2] = rm2;
          cc.rm[3] = rm3;
          cc.valido = true;
        }
        const DkColorState& cs = cc.color;
        const DkColorWriteState& cw = cc.mascaras;
        const std::array<DkBlendState, 4>& mezclas = cc.mezclas;
        const uint32_t n_colores = cc.n_colores;
        if (!g_.valido || !Iguales(cs, g_.color)) {
          dkCmdBufBindColorState(cmd, &cs);
          g_.color = cs;
        }
        if (!g_.valido || !Iguales(cw, g_.mascaras)) {
          dkCmdBufBindColorWriteState(cmd, &cw);
          g_.mascaras = cw;
        }
        for (uint32_t i = 0; i < n_colores; ++i) {
          if ((cs.blendEnableMask >> i) & 0x1) {
            if (!g_.valido || !Iguales(mezclas[i], g_.mezclas[i])) {
              dkCmdBufBindBlendState(cmd, i, &mezclas[i]);
              g_.mezclas[i] = mezclas[i];
            }
          }
        }
        g_.raw_color_mask = raw_color_mask;
        g_.raw_mezclas[0] = rm0;
        g_.raw_mezclas[1] = rm1;
        g_.raw_mezclas[2] = rm2;
        g_.raw_mezclas[3] = rm3;
      }
    }
    if (!g_.valido || (estado_sucio_pendiente_ & kEstadoSucioProfundidad) || raw_ds_flags != g_.raw_ds_flags) {
      const uint32_t raw_ds_ctrl = con_z ? control_profundidad : 0u;
      if (!g_.valido || raw_ds_flags != g_.raw_ds_flags || raw_ds_ctrl != g_.raw_ds_ctrl) {
        const uint32_t hds = (raw_ds_flags * 0x9E3779B1u) ^ (raw_ds_ctrl * 0x85EBCA77u);
        CacheEstadoProfundidad& cdp =
            cache_estado_profundidad_[(hds ^ (hds >> 15)) & (kCacheEstadoProfundidad - 1)];
        if (!cdp.valido || cdp.raw_ds_flags != raw_ds_flags || cdp.raw_ds_ctrl != raw_ds_ctrl) {
          DkDepthStencilState& ds = cdp.estado;
          ds = Ceros<DkDepthStencilState>();
          ds.depthCompareOp = DkCompareOp_Always;
          ds.stencilFrontFailOp = ds.stencilFrontPassOp = ds.stencilFrontDepthFailOp = DkStencilOp_Keep;
          ds.stencilBackFailOp = ds.stencilBackPassOp = ds.stencilBackDepthFailOp = DkStencilOp_Keep;
          ds.stencilFrontCompareOp = ds.stencilBackCompareOp = DkCompareOp_Always;
          if (con_z) {
            const uint32_t d = control_profundidad;
            ds.depthTestEnable = (d >> 1) & 0x1;
            ds.depthWriteEnable = ((d >> 1) & 0x1) && ((d >> 2) & 0x1);
            ds.depthCompareOp = DkCompareOp(((d >> 4) & 0x7) + 1);  // the Xenos functions in deko3d's order, from 1
            ds.stencilTestEnable = (d & 0x1) && !stencil_inerte;
            ds.stencilFrontFailOp = DkStencilOp(((d >> 11) & 0x7) + 1);
            ds.stencilFrontPassOp = DkStencilOp(((d >> 14) & 0x7) + 1);
            ds.stencilFrontDepthFailOp = DkStencilOp(((d >> 17) & 0x7) + 1);
            ds.stencilFrontCompareOp = DkCompareOp(((d >> 8) & 0x7) + 1);
            if (((d >> 7) & 0x1) && poligonal) {
              ds.stencilBackCompareOp = DkCompareOp(((d >> 20) & 0x7) + 1);
              ds.stencilBackFailOp = DkStencilOp(((d >> 23) & 0x7) + 1);
              ds.stencilBackPassOp = DkStencilOp(((d >> 26) & 0x7) + 1);
              ds.stencilBackDepthFailOp = DkStencilOp(((d >> 29) & 0x7) + 1);
            } else {
              ds.stencilBackCompareOp = ds.stencilFrontCompareOp;
              ds.stencilBackFailOp = ds.stencilFrontFailOp;
              ds.stencilBackPassOp = ds.stencilFrontPassOp;
              ds.stencilBackDepthFailOp = ds.stencilFrontDepthFailOp;
            }
          }
          cdp.raw_ds_flags = raw_ds_flags;
          cdp.raw_ds_ctrl = raw_ds_ctrl;
          cdp.valido = true;
        }
        const DkDepthStencilState& ds = cdp.estado;
        if (con_z) {
          const uint32_t frente = EstencilLluvia(r[gr::XE_GPU_REG_RB_STENCILREFMASK], estencil_lluvia);
          const uint32_t dorso = ((control_profundidad >> 7) & 0x1) && poligonal
                                     ? EstencilLluvia(r[gr::XE_GPU_REG_RB_STENCILREFMASK_BF], estencil_lluvia)
                                     : frente;
          if (ds.stencilTestEnable && (!g_.valido || frente != g_.stencil[0] || dorso != g_.stencil[1])) {
            if (frente == dorso) {
              dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, uint8_t(frente >> 16), uint8_t(frente),
                                 uint8_t(frente >> 8));
            } else {
              dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(frente >> 16), uint8_t(frente), uint8_t(frente >> 8));
              dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(dorso >> 16), uint8_t(dorso), uint8_t(dorso >> 8));
            }
            g_.stencil[0] = frente;
            g_.stencil[1] = dorso;
          }
        }
        if (!g_.valido || !Iguales(ds, g_.profundidad)) {
          dkCmdBufBindDepthStencilState(cmd, &ds);
          g_.profundidad = ds;
        }
        g_.raw_ds_flags = raw_ds_flags;
        g_.raw_ds_ctrl = raw_ds_ctrl;
      } else if (con_z && g_.profundidad.stencilTestEnable) {
        const uint32_t frente = EstencilLluvia(r[gr::XE_GPU_REG_RB_STENCILREFMASK], estencil_lluvia);
        const uint32_t dorso = ((control_profundidad >> 7) & 0x1) && poligonal
                                   ? EstencilLluvia(r[gr::XE_GPU_REG_RB_STENCILREFMASK_BF], estencil_lluvia)
                                   : frente;
        if (frente != g_.stencil[0] || dorso != g_.stencil[1]) {
          if (frente == dorso) {
            dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, uint8_t(frente >> 16), uint8_t(frente),
                               uint8_t(frente >> 8));
          } else {
            dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(frente >> 16), uint8_t(frente), uint8_t(frente >> 8));
            dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(dorso >> 16), uint8_t(dorso), uint8_t(dorso >> 8));
          }
          g_.stencil[0] = frente;
          g_.stencil[1] = dorso;
        }
      }
    }
    if (!g_.valido || (estado_sucio_pendiente_ & kEstadoSucioMezclaConst)) {
      const uint32_t rbc0 = r[gr::XE_GPU_REG_RB_BLEND_RED];
      const uint32_t rbc1 = r[gr::XE_GPU_REG_RB_BLEND_GREEN];
      const uint32_t rbc2 = r[gr::XE_GPU_REG_RB_BLEND_BLUE];
      const uint32_t rbc3 = r[gr::XE_GPU_REG_RB_BLEND_ALPHA];
      if (!g_.valido || rbc0 != g_.raw_mezcla_constante[0] || rbc1 != g_.raw_mezcla_constante[1] ||
          rbc2 != g_.raw_mezcla_constante[2] || rbc3 != g_.raw_mezcla_constante[3]) {
        const float mezcla_constante[4] = {Flotante(rbc0), Flotante(rbc1), Flotante(rbc2), Flotante(rbc3)};
        if (!g_.valido ||
            !RegistroIgual16(reinterpret_cast<const uint32_t*>(mezcla_constante),
                             reinterpret_cast<const uint32_t*>(g_.mezcla_constante))) {
          dkCmdBufSetBlendConst(cmd, mezcla_constante[0], mezcla_constante[1], mezcla_constante[2], mezcla_constante[3]);
          for (uint32_t k = 0; k < 4; ++k) g_.mezcla_constante[k] = mezcla_constante[k];
        }
        g_.raw_mezcla_constante[0] = rbc0;
        g_.raw_mezcla_constante[1] = rbc1;
        g_.raw_mezcla_constante[2] = rbc2;
        g_.raw_mezcla_constante[3] = rbc3;
      }
    }
    // No clamp, as Mesa programs it (HowToDeko3d.md, section 6, item 8); deko3d doubles the units like nvc0.
    if (con_sesgo) {
      if (!g_.valido || !g_.sesgo_valido || sesgo_bits != g_sesgo_bits || g_.sesgo_clamp != kSesgoClamp) {
        dkCmdBufSetDepthBias(cmd, sesgo[0], kSesgoClamp, sesgo[1]);
        g_.sesgo[0] = sesgo[0];
        g_.sesgo[1] = sesgo[1];
        g_.sesgo_clamp = kSesgoClamp;
        g_.sesgo_valido = true;
      }
    }
    if (!g_.valido || reinicio != g_.reinicio) {
      dkCmdBufSetPrimitiveRestart(cmd, reinicio, 0xFFFFFFFFu);
      g_.reinicio = reinicio;
    }
    if (!g_.valido || (estado_sucio_pendiente_ & kEstadoSucioEncuadre) ||
        g_.viewport_pase_serie != g_.pase_serie || g_.viewport_primer_mosaico != p.primer_mosaico ||
        g_.viewport_alto_destilado != p.alto_destilado) {
      auto igual6f = [](const float* a, const float* b) -> bool {
        uint64_t a0, a1, a2, b0, b1, b2;
        std::memcpy(&a0, a, 8);
        std::memcpy(&a1, a + 2, 8);
        std::memcpy(&a2, a + 4, 8);
        std::memcpy(&b0, b, 8);
        std::memcpy(&b1, b + 2, 8);
        std::memcpy(&b2, b + 4, 8);
        return ((a0 ^ b0) | (a1 ^ b1) | (a2 ^ b2)) == 0;
      };
      if (!g_.valido || !igual6f(viewport, g_.raw_viewport)) {
        const bool volteado = viewport[3] < 0.0f;
        float vp[6] = {viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], viewport[5]};
        if (volteado) {
          vp[1] = viewport[1] + viewport[3];
          vp[3] = -viewport[3];
        }
        if (!g_.valido || !igual6f(vp, g_.viewport)) {
          const DkViewport v = {vp[0], vp[1], vp[2], vp[3], vp[4], vp[5]};
          dkCmdBufSetViewports(cmd, 0, &v, 1);
          for (uint32_t k = 0; k < 6; ++k) g_.viewport[k] = vp[k];
        }
        if (!g_.valido || volteado != g_.volteado) {
          const DkViewportSwizzle sw = {DkSwizzle_PositiveX, volteado ? DkSwizzle_NegativeY : DkSwizzle_PositiveY,
                                        DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
          dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
          g_.volteado = volteado;
        }
        for (uint32_t k = 0; k < 6; ++k) g_.raw_viewport[k] = viewport[k];
      }
      g_.viewport_pase_serie = g_.pase_serie;
      g_.viewport_primer_mosaico = p.primer_mosaico;
      g_.viewport_alto_destilado = p.alto_destilado;
    }
    if (!g_.valido || !RegistroIgual16(reinterpret_cast<const uint32_t*>(&tijera),
                                       reinterpret_cast<const uint32_t*>(&g_.tijera))) {
      dkCmdBufSetScissors(cmd, 0, &tijera, 1);
      g_.tijera = tijera;
    }
    g_.RefrescarEstadoFijo();
  }
  const bool repetible =
      g_.color.blendEnableMask == 0 && (!con_z || (!g_.profundidad.depthWriteEnable && !g_.profundidad.stencilTestEnable));
  MarcarPasoBarrera(22);
  // Port vsInputMask: mask vertex attributes not read by the bound vertex shader's SPH imap_generic_vector
  // (e.g. normal/tangent/UVs during depth-only or reflection passes) to fixed-zero so Maxwell skips fetching them.
  const uint32_t vs_inputs = g_.vs_inputs_actual;
  const uint32_t fetched_mask = entrada->mascara_fetch;
  const uint32_t drop_mask = fetched_mask & ~vs_inputs;
  const uint32_t eff_inputs = fetched_mask & ~drop_mask;
  if (!g_.valido || entrada != g_.entrada || eff_inputs != g_.vs_inputs_atributos) {
    const bool mismo_attrib =
        g_.valido && g_.entrada && eff_inputs == g_.vs_inputs_atributos &&
        entrada->id_atributos == g_.entrada->id_atributos;
    if (!mismo_attrib) {
      if (drop_mask == 0) {
        dkCmdBufBindVtxAttribState(cmd, entrada->atributos.data(), entrada->n_atributos);
      } else {
        const uint64_t h_attr = (uint64_t(uintptr_t(entrada)) * 0x9E3779B97F4A7C15ull) ^
                                (uint64_t(drop_mask) * 0xBF58476D1CE4E5B9ull);
        CacheAtribEnmascarados& ca = cache_atrib_enmascarados_[uint32_t(h_attr >> 59)];
        if (ca.entrada != entrada || ca.drop_mask != drop_mask) {
          ca.entrada = entrada;
          ca.drop_mask = drop_mask;
          std::memcpy(ca.atributos, entrada->atributos.data(), entrada->n_atributos * sizeof(DkVtxAttribState));
          for (uint32_t m = drop_mask; m; m &= m - 1) {
            DkVtxAttribState& st = ca.atributos[__builtin_ctz(m)];
            std::memset(&st, 0, sizeof(st));
            st.isFixed = 1;
            st.size = DkVtxAttribSize_1x32;
            st.type = DkVtxAttribType_Float;
          }
        }
        dkCmdBufBindVtxAttribState(cmd, ca.atributos, entrada->n_atributos);
      }
    }
    const bool mismo_bufer =
        g_.valido && g_.entrada && entrada->id_bufers == g_.entrada->id_bufers;
    if (!mismo_bufer) {
      dkCmdBufBindVtxBufferState(cmd, entrada->estado_bufers.data(), uint32_t(entrada->enlaces.size()));
    }
    g_.entrada = entrada;
    g_.vs_inputs_atributos = eff_inputs;
  }
  MarcarPasoBarrera(23);
  if (n_texturas) {
    if (g_.valido && tp_ps && g_.texturas_ps_version == tp_ps->version) [[likely]] {
      // Identical cached PS texture handle set already bound on DkStage_Fragment.
    } else {
      // FH1-nx: single-pass diff + partial range bind (eliminates per-draw memcmp + full memcpy).
      const bool parcial = hot_.enlace_parcial != 0;
      uint32_t primera = 0;
      if (g_.valido) {
        const uint32_t conocidas = std::min(n_texturas, g_.n_texturas);
        while (primera < conocidas && texturas_ptr[primera] == g_.texturas[primera]) ++primera;
      }
      if (primera < n_texturas) {
        uint32_t fin = n_texturas;
        if (parcial && g_.valido) {
          const uint32_t conocidas = std::min(n_texturas, g_.n_texturas);
          while (fin > primera && fin <= conocidas && texturas_ptr[fin - 1] == g_.texturas[fin - 1]) --fin;
        } else {
          primera = 0;
        }
        dkCmdBufBindTextures(cmd, DkStage_Fragment, primera, texturas_ptr + primera, fin - primera);
        for (uint32_t t = primera; t < fin; ++t) {
          g_.texturas[t] = texturas_ptr[t];
        }
        g_.n_texturas = g_.valido ? std::max(g_.n_texturas, n_texturas) : n_texturas;
      }
      g_.texturas_ps_version = tp_ps ? tp_ps->version : 0;
    }
  } else if (!g_.valido) {
    g_.n_texturas = 0;
    g_.texturas_ps_version = 0;
  }
  if (n_texturas_vs) {
    bool igual_vs = g_.valido && n_texturas_vs <= g_.n_texturas_vs && n_texturas_vs <= g_.texturas_vs.size();
    if (igual_vs) {
      for (uint32_t t = 0; t < n_texturas_vs; ++t) {
        if (texturas_vs[t] != g_.texturas_vs[t]) {
          igual_vs = false;
          break;
        }
      }
    }
    if (!igual_vs) {
      dkCmdBufBindTextures(cmd, DkStage_Vertex, 0, texturas_vs.data(), n_texturas_vs);
      const uint32_t guardar = std::min<uint32_t>(n_texturas_vs, uint32_t(g_.texturas_vs.size()));
      for (uint32_t t = 0; t < guardar; ++t) {
        g_.texturas_vs[t] = texturas_vs[t];
      }
      g_.n_texturas_vs = guardar;
    }
  } else if (!g_.valido) {
    g_.n_texturas_vs = 0;
  }
  estado_sucio_pendiente_ &= ~kMascaraEstadoFijo;
  g_.valido = true;
  MarcarPasoBarrera(24);

  // --- Uploads: vertices, indices and constants (the space was checked above: this slot)
  if (medir) [[unlikely]] {
    CortarEtapaLento(2, marca_etapa, espera_etapa);
  }
  std::array<DkBufExtents, 16> bufers;  // uninitialized POD; only [0..entrada->enlaces.size()-1] read
  std::array<deko::AlmacenGeometria::Entrada*, 16> vtx_geo_cap;  // uninitialized POD; filled during capture
  bool all_vtx_in_geo = true;
  const uint64_t geo_epoca = geometria_activa ? geometria_.epoca() : UINT64_MAX;
  for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
    const Origen& origen = origenes[b];
    // Consecutive-draw same-geometry fast path (within the same work & geometry epoch):
    // skips AlmacenGeometria::BuscarConClave, Usar, dedupe, and dkCmdBufBindVtxBuffers.
    if (!captura_chunk_activa_ && geometria_activa && ((g_.vtx_mascara >> b) & 0x1u) &&
        g_.vtx_epoca[b] == geo_epoca && g_.vtx_datos[b] == origen.datos &&
        g_.vtx_bytes[b] == origen.bytes && g_.vtx_orden[b] == uint32_t(origen.orden)) [[likely]] {
      bufers[b] = g_.vtx[b];
      continue;
    }
    // Kept from an earlier frame with the same content (or kept now, the second time it is seen unchanged).
    if (geometria_activa) {
      const deko::AlmacenGeometria::Resultado en_almacen = geometria_.BuscarConClave(
          origen.clave, origen.datos, origen.bytes, uint64_t(origen.orden), origen.bytes,
          [&](uint8_t* destino, uint32_t&, uint32_t&) {
            CopiarVertices(TrabajoCopia{origen.datos, destino, origen.bytes / 4, origen.orden});
          }, exigir_frescas_);
      if (en_almacen.gpu) {
        geometria_.Usar(en_almacen.entrada, trabajo_);
        bufers[b] = {en_almacen.gpu, origen.bytes};
        vtx_geo_cap[b] = en_almacen.entrada;
        continue;
      }
    }
    all_vtx_in_geo = false;
    if (captura_chunk_activa_) {
      vtx_geo_cap[b] = nullptr;
    }
    // The same guest range in the same order already copied in this work slot: bound again, not copied.
    const uint64_t direccion = uint64_t(reinterpret_cast<uintptr_t>(origen.datos));
    uint64_t ya = 0;
    if (dedupe_.Buscar(direccion, origen.bytes, uint32_t(origen.orden), ya)) {
      bufers[b] = {DkGpuAddr(ya), origen.bytes};
      continue;
    }
    const deko::Subida s = nucleo_.Reservar(origen.bytes, 16);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    CopiarVertices(TrabajoCopia{origen.datos, s.cpu, origen.bytes / 4, origen.orden});
    dedupe_.Anotar(direccion, origen.bytes, uint32_t(origen.orden), uint64_t(s.gpu));
    bufers[b] = {s.gpu, origen.bytes};
  }
  // One call per buffer. deko3d 0.5.0's dkCmdBufBindVtxBuffers reserves 5 words per buffer and writes 6: with n
  // buffers near the end of a command memory piece, up to n - 1 words land in the next piece, the next command
  // overwrites them and the GPU reads that command's header as data (the console's GPU method error of 2026-10-09,
  // HowToDeko3d.md, section 6, item 17). With one buffer, the 5 reserved words leave room for the sixth.
  for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
    if (((g_.vtx_mascara >> b) & 0x1) && g_.vtx[b].addr == bufers[b].addr && g_.vtx[b].size == bufers[b].size) {
      g_.vtx_datos[b] = origenes[b].datos;
      g_.vtx_bytes[b] = origenes[b].bytes;
      g_.vtx_orden[b] = uint32_t(origenes[b].orden);
      g_.vtx_epoca[b] = geo_epoca;
      continue;  // the range already bound there (fh1_dk_vtx_dedupe in renut-nx)
    }
    dkCmdBufBindVtxBuffers(cmd, uint32_t(b), &bufers[b], 1);
    g_.vtx[b] = bufers[b];
    g_.vtx_datos[b] = origenes[b].datos;
    g_.vtx_bytes[b] = origenes[b].bytes;
    g_.vtx_orden[b] = uint32_t(origenes[b].orden);
    g_.vtx_epoca[b] = geo_epoca;
    g_.vtx_mascara |= uint16_t(1u << b);
  }
  if (entrada != compartidas_entrada_previa_) {
    std::memcpy(&compartidas[fh1::deko::kPalabraTablaEntradas], entrada->tabla_entradas.data(),
                sizeof(entrada->tabla_entradas));
    compartidas_entrada_previa_ = entrada;
  }
  MarcarPasoBarrera(25);
  if (ventana_n_escritas_) {
    for (uint32_t i = 0; i < ventana_n_escritas_; ++i) {
      compartidas[kPalabraRanurasFetch + ventana_ranuras_escritas_[i]] = 0;
    }
    ventana_n_escritas_ = 0;
  }
  const bool con_atados = ventana && info_vs.uso.lee_atados;
  if (con_atados) {
    if (compartidas_atados_previos_ != entrada) {
      std::memcpy(&compartidas[kPalabraAtados], entrada->atados.data(), sizeof(entrada->atados));
      compartidas_atados_previos_ = entrada;
    }
  } else if (compartidas_atados_previos_) {
    std::memset(&compartidas[kPalabraAtados], 0, sizeof(entrada->atados));
    compartidas_atados_previos_ = nullptr;
  }
  if (ventana) {
    DkGpuAddr base = nucleo_.subida_gpu();
    uint32_t bytes_base = nucleo_.subida_bytes();
    struct SlotVentana {
      deko::AlmacenGeometria::Entrada* entrada;
      DkGpuAddr gpu;
    };
    SlotVentana res_ventana[96];  // uninitialized POD; only [0..n_copias_ventana-1] written
    bool en_almacen = false;
    if (n_copias_ventana > 0 && geometria_activa && geometria_.bytes_total() <= UINT32_MAX) {
      en_almacen = true;
      for (uint32_t i = 0; i < n_copias_ventana; ++i) {
        const CopiaVentana& c = copias_ventana[i];
        const deko::AlmacenGeometria::Resultado r_almacen = geometria_.BuscarConClave(
            c.clave, c.datos, c.bytes, kModoVentana, c.bytes,
            [&](uint8_t* destino, uint32_t&, uint32_t&) { std::memcpy(destino, c.datos, c.bytes); },
            exigir_frescas_);
        if (!r_almacen.gpu) {
          en_almacen = false;
          break;
        }
        res_ventana[i] = {r_almacen.entrada, r_almacen.gpu};
      }
    }
    if (en_almacen) {
      base = geometria_.gpu();
      bytes_base = uint32_t(geometria_.bytes_total());
      for (uint32_t i = 0; i < n_copias_ventana; ++i) {
        const CopiaVentana& c = copias_ventana[i];
        geometria_.Usar(res_ventana[i].entrada, trabajo_);
        compartidas[kPalabraRanurasFetch + c.ranura] = uint32_t(res_ventana[i].gpu - base) | c.orden;
        ventana_ranuras_escritas_[ventana_n_escritas_++] = uint8_t(c.ranura);
      }
    } else {
      for (uint32_t i = 0; i < n_copias_ventana; ++i) {
        const CopiaVentana& c = copias_ventana[i];
        // Raw copies are deduplicated apart from the swapped vertex streams (mode 4 in DedupeVertices's 3-bit order).
        constexpr uint32_t kOrdenCruda = 4;
        const uint64_t direccion = uint64_t(reinterpret_cast<uintptr_t>(c.datos));
        uint64_t ya = 0;
        DkGpuAddr gpu;
        if (dedupe_.Buscar(direccion, c.bytes, kOrdenCruda, ya)) {
          gpu = DkGpuAddr(ya);
        } else {
          const deko::Subida s = nucleo_.Reservar(c.bytes, 16);
          if (!s) {
            return Rechazar(13, "no room in the upload ring");
          }
          std::memcpy(s.cpu, c.datos, c.bytes);
          dedupe_.Anotar(direccion, c.bytes, kOrdenCruda, uint64_t(s.gpu));
          gpu = s.gpu;
        }
        compartidas[kPalabraRanurasFetch + c.ranura] = uint32_t(gpu - base) | c.orden;
        ventana_ranuras_escritas_[ventana_n_escritas_++] = uint8_t(c.ranura);
      }
    }
    if (compartidas[kPalabraBytesFetch] != bytes_base) {
      compartidas[kPalabraBytesFetch] = bytes_base;
      compartidas_sucias_ |= kCompSucioRango960;
    }
    compartidas[kPalabraDatosFetch] = 0;
    compartidas[kPalabraDatosFetch + 1] = 0;
    if (g_.ventana_base != base) {
      dkCmdBufBindStorageBuffer(cmd, DkStage_Vertex, 15, base, bytes_base);
      g_.ventana_base = base;
    }
  } else if (compartidas[kPalabraBytesFetch] != 0) {
    compartidas[kPalabraBytesFetch] = 0;
    compartidas_sucias_ |= kCompSucioRango960;
  }
  MarcarPasoBarrera(26);
  if (medir) [[unlikely]] {
    CortarEtapaLento(3, marca_etapa, espera_etapa);
  }
  DkGpuAddr dir_indices = 0;
  if (con_indices) {
    if (indices_almacen.gpu) {
      geometria_.Usar(indices_almacen.entrada, trabajo_);
      dir_indices = indices_almacen.gpu;
    } else {
      const deko::Subida s = nucleo_.Reservar(bytes_indices, 16);
      if (!s) {
        return Rechazar(13, "no room in the upload ring");
      }
      uint32_t minimo, maximo;
      if (indices_de_16) {
        IndicesDe16<true>(indices_datos, n_indices, reinterpret_cast<uint16_t*>(s.cpu),
                          indices_orden == xenos::Endian::k8in16, minimo, maximo);
      } else {
        IndicesDe32<true>(indices_datos, n_indices, indices32, indices_orden, reinicio, indice_reinicio, desplazamiento,
                          reinterpret_cast<uint32_t*>(s.cpu), minimo, maximo);
      }
      dir_indices = s.gpu;
    }
    const DkIdxFormat idx_fmt = indices_de_16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32;
    if (g_.idx_dir != dir_indices || g_.idx_fmt != uint32_t(idx_fmt)) {
      dkCmdBufBindIdxBuffer(cmd, idx_fmt, dir_indices);
      g_.idx_dir = dir_indices;
      g_.idx_fmt = uint32_t(idx_fmt);
    }
  }
  MarcarPasoBarrera(27);
  if (medir) [[unlikely]] {
    CortarEtapaLento(4, marca_etapa, espera_etapa);
  }
  const bool por_diferencias = hot_.por_diferencias != 0;
  const bool por_sucias = hot_.por_sucias != 0;
  const bool sucias = por_sucias && p.constantes_sucias;
  if (sucias) {
    // The producer's marks become the renderer's (cleared there, kept here until a draw reads them).
    for (uint32_t i = 0; i < 8; ++i) {
      constantes_pendientes_[i] |= p.constantes_sucias[i];
      p.constantes_sucias[i] = 0;
    }
  }
  auto sobreponer_literales_cpu = [](uint8_t* cpu, uint32_t* sombra, uint32_t base_reg,
                                     const EntradaShader* shader, std::array<uint64_t, 4>* lit_mask,
                                     uint32_t max_bytes) {
    if (!shader || shader->literales.empty()) {
      return;
    }
    for (const EntradaShader::Literal& l : shader->literales) {
      if (l.registro >= base_reg && l.registro < base_reg + 1024u) {
        const uint32_t local = (l.registro - base_reg) >> 2;
        if (local * 16u + 16u <= max_bytes) {
          std::memcpy(cpu + local * 16u, l.valores, 16u);
          if (sombra) {
            std::memcpy(sombra + local * 4u, l.valores, 16u);
          }
          if (lit_mask) {
            (*lit_mask)[local >> 6] |= uint64_t(1) << (local & 63u);
          }
        }
      }
    }
  };
  if (por_diferencias && !es_cielo) {
    constexpr uint32_t kBloqueCompartidas = (kUboBytesCompartidas + 255) & ~255u;
    static_assert(sizeof(compartidas) <= kBloqueCompartidas);
    if (bloques_trabajo_ != trabajo_) {
      // A new work: the blocks start as the registers are now (the GPU has not started this work: CPU writes).
      const deko::Subida v = nucleo_.Reservar(kUboBytesVs, DK_UNIFORM_BUF_ALIGNMENT);
      const deko::Subida f = nucleo_.Reservar(kUboBytesPs, DK_UNIFORM_BUF_ALIGNMENT);
      const deko::Subida c = nucleo_.Reservar(kBloqueCompartidas, DK_UNIFORM_BUF_ALIGNMENT);
      if (!v || !f || !c) {
        return Rechazar(13, "no room in the upload ring");
      }
      std::memcpy(v.cpu, r + kRegConstantesVs, kUboBytesVs);
      std::memcpy(sombra_vs_.data(), r + kRegConstantesVs, kUboBytesVs);
      lit_vs_mask_.fill(0);
      lit_vs_actual_ = p.vs->literales.empty() ? nullptr : p.vs;
      sobreponer_literales_cpu(v.cpu, sombra_vs_.data(), kRegConstantesVs, lit_vs_actual_, &lit_vs_mask_, kUboBytesVs);

      std::memcpy(f.cpu, r + kRegConstantesPs, kUboBytesPs);
      std::memcpy(sombra_ps_.data(), r + kRegConstantesPs, kUboBytesPs);
      lit_ps_mask_.fill(0);
      lit_ps_actual_ = (ps && !ps->literales.empty()) ? ps : nullptr;
      sobreponer_literales_cpu(f.cpu, sombra_ps_.data(), kRegConstantesPs, lit_ps_actual_, &lit_ps_mask_, kUboBytesPs);

      std::memcpy(c.cpu, compartidas, sizeof(compartidas));
      std::memcpy(sombra_compartidas_.data(), compartidas, sizeof(compartidas));
      bloque_vs_ = v.gpu;
      bloque_ps_ = f.gpu;
      bloque_compartidas_ = c.gpu;
      bloques_trabajo_ = trabajo_;
      bloque_vs_generacion_ = p.generacion_constantes_vs;
      bloque_ps_generacion_ = p.generacion_constantes_ps;
      bloque_vs_cubierto_ = kUboBytesVs;
      bloque_ps_cubierto_ = kUboBytesPs;
      constantes_pendientes_.fill(0);  // the blocks hold every register as it is now
      compartidas_sucias_ = 0;
    } else if (sucias) {
      auto aplicar_literales_ubo = [&](DkGpuAddr bloque, uint32_t tam_bloque, uint32_t base_reg,
                                       const EntradaShader* shader, const EntradaShader*& lit_actual,
                                       std::array<uint64_t, 4>& lit_mask, uint64_t* pend, uint32_t* sombra) {
        const EntradaShader* nuevo = (shader && !shader->literales.empty()) ? shader : nullptr;
        if (nuevo != lit_actual) [[unlikely]] {
          if (lit_actual) {
            for (uint32_t w = 0; w < 4; ++w) {
              pend[w] |= lit_mask[w];
              lit_mask[w] = 0;
            }
          }
          lit_actual = nuevo;
          if (nuevo) {
            for (const EntradaShader::Literal& l : nuevo->literales) {
              if (l.registro >= base_reg && l.registro < base_reg + 1024u) {
                const uint32_t local = (l.registro - base_reg) >> 2;
                lit_mask[local >> 6] |= uint64_t(1) << (local & 63u);
                if (ActualizarRegistro16(l.valores, sombra + local * 4)) {
                  dkCmdBufPushConstants(cmd, bloque, tam_bloque, local * 16, 16, l.valores);
                  ++registros_empujados_;
                  ++empujes_;
                }
              }
            }
          }
        }
      };
      // Only the registers written since, masked to what this draw's shaders actually read (lee_const[4]).
      uint64_t* const cp = constantes_pendientes_.data();
      aplicar_literales_ubo(bloque_vs_, kUboBytesVs, kRegConstantesVs, p.vs, lit_vs_actual_, lit_vs_mask_, cp,
                            sombra_vs_.data());
      if ((cp[0] | cp[1] | cp[2] | cp[3]) != 0) {
        registros_empujados_ +=
            EmpujarSucias(cmd, bloque_vs_, kUboBytesVs, r + kRegConstantesVs, sombra_vs_.data(), cp, bytes_vs / 16,
                          info_vs.uso.lee_const, info_vs.uso.const_dinamico,
                          lit_vs_actual_ ? lit_vs_mask_.data() : nullptr, empujes_);
      }
      if (ps) {
        aplicar_literales_ubo(bloque_ps_, kUboBytesPs, kRegConstantesPs, ps, lit_ps_actual_, lit_ps_mask_, cp + 4,
                              sombra_ps_.data());
        if ((cp[4] | cp[5] | cp[6] | cp[7]) != 0) {
          registros_empujados_ +=
              EmpujarSucias(cmd, bloque_ps_, kUboBytesPs, r + kRegConstantesPs, sombra_ps_.data(), cp + 4,
                            bytes_ps / 16, info_ps->uso.lee_const, info_ps->uso.const_dinamico,
                            lit_ps_actual_ ? lit_ps_mask_.data() : nullptr, empujes_);
        }
      }
      const bool ranuras_sucias = (ventana_n_escritas_ != 0) || ventana_previa_;
      const bool atados_sucios = compartidas_atados_previos_ != sombra_atados_previos_;
      const bool bucles_sucios = (p.generacion_bucles == 0) || (compartidas_bucles_generacion_ != sombra_bucles_generacion_);
      const bool entrada_sucia = compartidas_entrada_previa_ != sombra_entrada_previa_;
      if (compartidas_sucias_ || ranuras_sucias || atados_sucios || bucles_sucios || entrada_sucia) {
        if (compartidas_sucias_ == kCompSucioVmin && !ranuras_sucias && !atados_sucios && !bucles_sucios &&
            !entrada_sucia) {
          if (ActualizarRegistro16(compartidas + kPalabraTeselado, sombra_compartidas_.data() + kPalabraTeselado)) {
            dkCmdBufPushConstants(cmd, bloque_compartidas_, kBloqueCompartidas, 1040, 16,
                                  compartidas + kPalabraTeselado);
            ++registros_empujados_;
            ++empujes_;
          }
        } else if (compartidas_sucias_ == kCompSucioPuntos && !ranuras_sucias && !atados_sucios && !bucles_sucios &&
                   !entrada_sucia) {
          if (ActualizarRegistro16(compartidas + kPalabraPuntos, sombra_compartidas_.data() + kPalabraPuntos)) {
            dkCmdBufPushConstants(cmd, bloque_compartidas_, kBloqueCompartidas, 1312, 16,
                                  compartidas + kPalabraPuntos);
            ++registros_empujados_;
            ++empujes_;
          }
        } else {
          registros_empujados_ += EmpujarCompartidas(cmd, bloque_compartidas_, kBloqueCompartidas, compartidas,
                                                     sombra_compartidas_.data(), compartidas_sucias_ != 0,
                                                     ranuras_sucias, atados_sucios, bucles_sucios, entrada_sucia,
                                                     empujes_);
        }
        compartidas_sucias_ = 0;
      }
    } else {
      // What changed since what was pushed, within what this draw's shaders read (fallback when sucias is off).
      const EntradaShader* nuevo_lit_vs = p.vs->literales.empty() ? nullptr : p.vs;
      if (bloque_vs_generacion_ != p.generacion_constantes_vs || nuevo_lit_vs != lit_vs_actual_) {
        bloque_vs_generacion_ = p.generacion_constantes_vs;
        bloque_vs_cubierto_ = 0;
      }
      if (bytes_vs > bloque_vs_cubierto_) {
        registros_empujados_ += EmpujarDiferencias(cmd, bloque_vs_, kUboBytesVs, r + kRegConstantesVs,
                                                   sombra_vs_.data(), bloque_vs_cubierto_, bytes_vs, empujes_);
        bloque_vs_cubierto_ = bytes_vs;
      }
      lit_vs_actual_ = nuevo_lit_vs;
      if (lit_vs_actual_) {
        for (const EntradaShader::Literal& l : lit_vs_actual_->literales) {
          if (l.registro >= kRegConstantesVs && l.registro < kRegConstantesVs + 1024u) {
            const uint32_t local = (l.registro - kRegConstantesVs) >> 2;
            if (ActualizarRegistro16(l.valores, sombra_vs_.data() + local * 4)) {
              dkCmdBufPushConstants(cmd, bloque_vs_, kUboBytesVs, local * 16, 16, l.valores);
              ++registros_empujados_;
              ++empujes_;
            }
          }
        }
      }
      if (ps) {
        const EntradaShader* nuevo_lit_ps = ps->literales.empty() ? nullptr : ps;
        if (bloque_ps_generacion_ != p.generacion_constantes_ps || nuevo_lit_ps != lit_ps_actual_) {
          bloque_ps_generacion_ = p.generacion_constantes_ps;
          bloque_ps_cubierto_ = 0;
        }
        if (bytes_ps > bloque_ps_cubierto_) {
          registros_empujados_ += EmpujarDiferencias(cmd, bloque_ps_, kUboBytesPs, r + kRegConstantesPs,
                                                     sombra_ps_.data(), bloque_ps_cubierto_, bytes_ps, empujes_);
          bloque_ps_cubierto_ = bytes_ps;
        }
        lit_ps_actual_ = nuevo_lit_ps;
        if (lit_ps_actual_) {
          for (const EntradaShader::Literal& l : lit_ps_actual_->literales) {
            if (l.registro >= kRegConstantesPs && l.registro < kRegConstantesPs + 1024u) {
              const uint32_t local = (l.registro - kRegConstantesPs) >> 2;
              if (ActualizarRegistro16(l.valores, sombra_ps_.data() + local * 4)) {
                dkCmdBufPushConstants(cmd, bloque_ps_, kUboBytesPs, local * 16, 16, l.valores);
                ++registros_empujados_;
                ++empujes_;
              }
            }
          }
        }
      }
      const bool ranuras_sucias = (ventana_n_escritas_ != 0) || ventana_previa_;
      const bool atados_sucios = compartidas_atados_previos_ != sombra_atados_previos_;
      const bool bucles_sucios = (p.generacion_bucles == 0) || (compartidas_bucles_generacion_ != sombra_bucles_generacion_);
      const bool entrada_sucia = compartidas_entrada_previa_ != sombra_entrada_previa_;
      if (compartidas_sucias_ || ranuras_sucias || atados_sucios || bucles_sucios || entrada_sucia) {
        if (compartidas_sucias_ == kCompSucioVmin && !ranuras_sucias && !atados_sucios && !bucles_sucios &&
            !entrada_sucia) {
          if (ActualizarRegistro16(compartidas + kPalabraTeselado, sombra_compartidas_.data() + kPalabraTeselado)) {
            dkCmdBufPushConstants(cmd, bloque_compartidas_, kBloqueCompartidas, 1040, 16,
                                  compartidas + kPalabraTeselado);
            ++registros_empujados_;
            ++empujes_;
          }
        } else if (compartidas_sucias_ == kCompSucioPuntos && !ranuras_sucias && !atados_sucios && !bucles_sucios &&
                   !entrada_sucia) {
          if (ActualizarRegistro16(compartidas + kPalabraPuntos, sombra_compartidas_.data() + kPalabraPuntos)) {
            dkCmdBufPushConstants(cmd, bloque_compartidas_, kBloqueCompartidas, 1312, 16,
                                  compartidas + kPalabraPuntos);
            ++registros_empujados_;
            ++empujes_;
          }
        } else {
          registros_empujados_ += EmpujarCompartidas(cmd, bloque_compartidas_, kBloqueCompartidas, compartidas,
                                                     sombra_compartidas_.data(), compartidas_sucias_ != 0,
                                                     ranuras_sucias, atados_sucios, bucles_sucios, entrada_sucia,
                                                     empujes_);
        }
        compartidas_sucias_ = 0;
      }
    }
    ventana_previa_ = ventana_n_escritas_ != 0;  // the shadow now holds this draw's window words (or zeros)
    sombra_atados_previos_ = compartidas_atados_previos_;
    sombra_entrada_previa_ = compartidas_entrada_previa_;
    sombra_bucles_generacion_ = p.generacion_bucles ? compartidas_bucles_generacion_ : UINT64_MAX;
    if (bloque_vs_ != g_.ubo[0]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, bloque_vs_, kUboBytesVs);
      g_.ubo[0] = bloque_vs_;
    }
    if (ps && bloque_ps_ != g_.ubo[1]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, bloque_ps_, kUboBytesPs);
      g_.ubo[1] = bloque_ps_;
    }
    if (bloque_compartidas_ != g_.ubo[2]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo[2] = bloque_compartidas_;
    }
    if (ps && bloque_compartidas_ != g_.ubo_compartidas_fs) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo_compartidas_fs = bloque_compartidas_;
    }
    if (geometria && bloque_compartidas_ != g_.ubo_compartidas_gs) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Geometry, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo_compartidas_gs = bloque_compartidas_;
    }
  } else {
  // Only the registers each shader reads (EntradaShader::constantes_bytes); the copy is reused while their
  // generation and the slot are the same and it covers what this shader needs. The deferred sky always gets its own
  // copies (they stay as they are until it is replayed).
  if (constantes_trabajo_ != trabajo_ || es_cielo) {
    constantes_trabajo_ = trabajo_;
    constantes_vs_generacion_ = constantes_ps_generacion_ = UINT64_MAX;
  }
  if (constantes_vs_generacion_ != p.generacion_constantes_vs || bytes_vs > constantes_vs_bytes_ ||
      !p.vs->literales.empty()) {
    const uint32_t alloc_vs = std::max(bytes_vs, kUboBytesVs);
    const deko::Subida s = nucleo_.Reservar(alloc_vs, DK_UNIFORM_BUF_ALIGNMENT);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memcpy(s.cpu, r + kRegConstantesVs, bytes_vs);
    sobreponer_literales_cpu(s.cpu, nullptr, kRegConstantesVs, p.vs, nullptr, alloc_vs);
    constantes_vs_gpu_ = s.gpu;
    constantes_vs_generacion_ = p.generacion_constantes_vs;
    constantes_vs_bytes_ = bytes_vs;
  }
  if (ps && (constantes_ps_generacion_ != p.generacion_constantes_ps || bytes_ps > constantes_ps_bytes_ ||
             !ps->literales.empty())) {
    const uint32_t alloc_ps = std::max(bytes_ps, kUboBytesPs);
    const deko::Subida s = nucleo_.Reservar(alloc_ps, DK_UNIFORM_BUF_ALIGNMENT);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memcpy(s.cpu, r + kRegConstantesPs, bytes_ps);
    sobreponer_literales_cpu(s.cpu, nullptr, kRegConstantesPs, ps, nullptr, alloc_ps);
    constantes_ps_gpu_ = s.gpu;
    constantes_ps_generacion_ = p.generacion_constantes_ps;
    constantes_ps_bytes_ = bytes_ps;
  }
  if (compartidas_trabajo_ != trabajo_ || es_cielo ||
      std::memcmp(compartidas, compartidas_previas_, sizeof(compartidas)) != 0) {
    const deko::Subida s = nucleo_.Reservar(kUboBytesCompartidas, DK_UNIFORM_BUF_ALIGNMENT);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memcpy(s.cpu, compartidas, sizeof(compartidas));
    std::memcpy(compartidas_previas_, compartidas, sizeof(compartidas));
    compartidas_gpu_ = s.gpu;
    compartidas_trabajo_ = trabajo_;
  }
  if (constantes_vs_gpu_ != g_.ubo[0]) {
    dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, constantes_vs_gpu_, kUboBytesVs);
    g_.ubo[0] = constantes_vs_gpu_;
  }
  if (ps && constantes_ps_gpu_ != g_.ubo[1]) {
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, constantes_ps_gpu_, kUboBytesPs);
    g_.ubo[1] = constantes_ps_gpu_;
  }
  if (compartidas_gpu_ != g_.ubo[2]) {
    dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 2, compartidas_gpu_, kUboBytesCompartidas);
    g_.ubo[2] = compartidas_gpu_;
  }
  if (ps && compartidas_gpu_ != g_.ubo_compartidas_fs) {
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, compartidas_gpu_, kUboBytesCompartidas);
    g_.ubo_compartidas_fs = compartidas_gpu_;
  }
  if (geometria && compartidas_gpu_ != g_.ubo_compartidas_gs) {
    dkCmdBufBindUniformBuffer(cmd, DkStage_Geometry, 2, compartidas_gpu_, kUboBytesCompartidas);
    g_.ubo_compartidas_gs = compartidas_gpu_;
  }
  }
  if (usar_txq_guest) [[unlikely]] {
    // Bind full 1024-byte UBO 3 (g_UboTexSize, uvec4 v[64]) with guest dimensions so unnormalized
    // pixel-coord blur/post shaders (908 = 1) normalize against guest width/height under DR.
    const deko::Subida s_txq = nucleo_.Reservar(kUboBytesTxq, DK_UNIFORM_BUF_ALIGNMENT);
    if (!s_txq) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memset(s_txq.cpu, 0, kUboBytesTxq);
    for (uint32_t k = 0; k < n_texturas && k < 32u; ++k) {
      std::memcpy(static_cast<uint8_t*>(s_txq.cpu) + k * 16u, txq_dims_local[k], 16u);
    }
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 3, s_txq.gpu, kUboBytesTxq);
  }

  // --- The draw
  if (con_limites_z) [[unlikely]] {
    dkCmdBufSetDepthBounds(cmd, true, limites_z[0], limites_z[1]);
  }
  if (es_cielo) {
    // Deferred: its state is what g_ holds now; its buffers stay in this slot's ring until the work is submitted, and
    // the work is not closed with it pending (CerrarTrabajo emits it).
    cielo_.estado = g_;
    cielo_.bufers = bufers;
    cielo_.n_bufers = uint32_t(entrada->enlaces.size());
    cielo_.con_indices = con_indices;
    cielo_.indices_de_16 = indices_de_16;
    cielo_.indices = dir_indices;
    cielo_.primitiva = primitiva;
    cielo_.n_indices = n_indices;
    cielo_.vmin = vmin;
    cielo_.cuenta = cuenta;
    cielo_pendiente_ = true;
    cielo_.hud = es_hud;
    ++cielo_aplazados_;
  } else if (tipo == 8 && !con_indices && !con_sesgo && !en_oclusion && muestras_pase == 1 && desplazamiento == 0 &&
             !info_vs.saltar_vs && !es_cubo_mip_directo &&
             BorradoPorRectangulos(p, huella_ps, claves, mascaras, cuenta, viewport, renut, tijera)) [[unlikely]] {
    ++dibujos_en_pase_;
  } else if (!perfilando_ && !info_vs.saltar_vs && !progreso_bloque_) [[likely]] {
    MarcarPasoBarrera(18);
    if (con_indices) {
      dkCmdBufDrawIndexed(cmd, primitiva, n_indices, 1, 0, -int32_t(vmin), 0);
    } else {
      dkCmdBufDraw(cmd, primitiva, cuenta, 1, 0, 0);
    }
    if (es_hud) [[unlikely]] {
      ++hud_emitidos_;
      ++hud_emitidos_fotograma_;
    }
    ++dibujos_en_pase_;
  } else {
    // A profiled frame (fh1_dk_perfil_gpu_s): a timestamp before and after the draw, 32 bytes per draw.
    const bool marcar = perfilando_ && perfil_marcas_.size() < kMarcasPerfil;
    // The repeat test: the first draw of a pass, when drawing it again changes nothing, is drawn and timed twice. A
    // second time much faster than the first means the first paid for something else (a flush, a wait), not for
    // its pixels.
    const bool repetir = marcar && repetible && dibujos_en_pase_ == 0 && perfil_marcas_.size() + 5 < kMarcasPerfil;
    // fh1_dk_perfil_variantes: a full-screen textured draw of that kind is also drawn, before its real second copy
    // (the last one decides the image), with sampler 0 (bilinear, clamped, base level) on every texture (2), with the
    // empty 1x1 textures (3), and writing only target 0 (4): which part of its cost is the sampling, the texture
    // reads or the outputs.
    const uint32_t elementos = con_indices ? n_indices : cuenta;
    const bool variantes = repetir && n_texturas && elementos <= 6 && hot_.perfil_variantes;
    uint32_t veces[5] = {0, 1};
    uint32_t n_veces = repetir ? 2 : 1;
    if (variantes) {
      n_veces = 0;
      veces[n_veces++] = 0;
      veces[n_veces++] = 2;
      veces[n_veces++] = 3;
      if (mascaras & 0xFFF0) {
        veces[n_veces++] = 4;
      }
      veces[n_veces++] = 1;
    }
    // fh1_dk_perfil_barrera: the first draw of each pass (and every copy of the tests) is timed after the GPU has
    // finished everything before it, so no earlier work (a copy, a clear, a wait) is counted as the draw's.
    const bool barrera = marcar && (dibujos_en_pase_ == 0) && hot_.perfil_barrera;
    MarcarPasoBarrera(18);
    for (uint32_t k = 0; k < n_veces; ++k) {
      const uint32_t vez = veces[k];
      const DkGpuAddr marca_vez = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
      if (vez == 2 || vez == 3) {
        std::array<DkResHandle, 32> otras{};
        if (n_texturas) {
          std::memcpy(otras.data(), texturas_ptr, n_texturas * sizeof(DkResHandle));
        }
        for (uint32_t t = 0; t < n_texturas; ++t) {
          otras[t] = vez == 2 ? (otras[t] & 0xFFFFF) : dkMakeTextureHandle(0, 0);
        }
        if (vez == 3 && ps) {
          for (const SamplerShader& sampler : ps->samplers) {
            if (sampler.registro < 16) {
              otras[sampler.registro] = dkMakeTextureHandle(VaciaDe(sampler.tipo), 0);
            }
          }
        }
        dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, otras.data(), n_texturas);
      } else if (vez == 4) {
        DkColorWriteState solo0 = g_.mascaras;
        dkColorWriteStateSetMask(&solo0, 1, 0);
        dkColorWriteStateSetMask(&solo0, 2, 0);
        dkColorWriteStateSetMask(&solo0, 3, 0);
        dkCmdBufBindColorWriteState(cmd, &solo0);
      }
      if (marcar) {
        if (barrera) {
          DesactivarTiledCache(true);
          dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        }
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_vez);
      }
      // fh1_dk_saltar_vs: precomputed per VS in InfoDe(); the draw is not emitted and the first of each logs details.
      if (info_vs.saltar_vs) [[unlikely]] {
        const uint64_t huella_vs = p.vs->shader->huella;
        if (saltados_vs_.insert(huella_vs).second) {
          REXLOG_INFO("[deko3d] skipped (fh1_dk_saltar_vs): VS {:016X} PS {:016X}, primitive {}, {} {}, vmin {}, "
                      "pass {}x{}",
                      huella_vs, huella_ps, uint32_t(primitiva), con_indices ? "indices" : "vertices",
                      con_indices ? n_indices : cuenta, vmin, g_.pase_ancho, g_.pase_alto);
          std::string linea;
          for (uint32_t w = 0; w < kPalabrasCompartidas; ++w) {
            if (compartidas[w]) {
              char t[32];
              std::snprintf(t, sizeof(t), " %u:%08X", w, compartidas[w]);
              linea += t;
            }
          }
          REXLOG_INFO("[deko3d]   its nonzero shared constant words:{}", linea);
        }
        ++saltados_vs_cuenta_;
      } else {
        if (con_indices) {
          dkCmdBufDrawIndexed(cmd, primitiva, n_indices, 1, 0, -int32_t(vmin), 0);
        } else {
          dkCmdBufDraw(cmd, primitiva, cuenta, 1, 0, 0);
        }
        if (es_hud) [[unlikely]] {
          ++hud_emitidos_;
          ++hud_emitidos_fotograma_;
        }
      }
      if (progreso_bloque_) {
        Progreso& e = MarcarProgreso(cmd, 'D');
        e.a = p.vs->shader->huella;
        e.b = ps && ps->shader ? ps->shader->huella : 0;
        e.c = uint32_t(primitiva);
        e.d = elementos;
        e.e = vez;
      }
      if (marcar) {
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_vez + 16);
        perfil_marcas_.push_back({vs, fs, g_.pase_serie, categoria_pase_, g_.pase_ancho, g_.pase_alto, claves[0],
                                  claves[4], elementos, std::abs(viewport[2]), std::abs(viewport[3]), tijera.width,
                                  tijera.height, mascaras, control_profundidad, tex0_ancho, tex0_alto, tex0_formato,
                                  tex0_sampler, n_texturas, vez});
        perfil_trabajo_ = trabajo_;
      }
      if (vez == 2 || vez == 3) {
        dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, texturas_ptr, n_texturas);
      } else if (vez == 4) {
        dkCmdBufBindColorWriteState(cmd, &g_.mascaras);
      }
    }
    // The first variant draw of a shader: its pixel constants 0-16 once (the downsample's tap offsets).
    if (variantes && ps && constantes_registradas_.insert(fs).second) {
      std::string c;
      for (uint32_t i = 0; i < 17; ++i) {
        float v[4];
        std::memcpy(v, r + kRegConstantesPs + i * 4, sizeof(v));
        c += fmt::format(" c{}=({:.5g},{:.5g},{:.5g},{:.5g})", i, v[0], v[1], v[2], v[3]);
      }
      REXLOG_INFO("[deko3d] GPU profile: PS n{} constants at its first variant test:{}", ps->numero, c);
    }
    ++dibujos_en_pase_;
  }
  if (con_limites_z) [[unlikely]] {
    dkCmdBufSetDepthBounds(cmd, false, 0.0f, 1.0f);
  }
  ++dibujados_;
  if (es_cubo_mip_directo) {
    // Already synchronized against cubo_mip_img->serie before binding the slice RT.
  } else if (!es_cielo) {
    if (n_texturas) {
      if (tp_ps && (!tp_ps->tiene_resuelta ||
                    (tp_ps->peligro_reg_barrera == peligros_.EpocaBarrera() &&
                     tp_ps->peligro_reg_ranuras == ranuras_serie_epoca_))) [[likely]] {
        // Static memory textures (no resolved target) or already recorded in peligros_ for this barrier/slot epoch.
      } else {
        RegistrarLecturasPeligros(texturas_ptr, n_texturas);
        if (tp_ps && !peligros_.Desbordado()) {
          tp_ps->peligro_reg_barrera = peligros_.EpocaBarrera();
          tp_ps->peligro_reg_ranuras = ranuras_serie_epoca_;
        }
      }
    }
    if (n_texturas_vs) {
      RegistrarLecturasPeligros(texturas_vs.data(), n_texturas_vs);
    }
  }
  // fh1_nativo_omitir_resueltas_repetidas: the pass's targets hold other texels now, so a resolve of one of them is
  // not the copy it last made (the stamp is what invalidates ImagenDk::ultima_copia; a draw that wrote nothing is
  // stamped too, which only costs the copy that would have been skipped).
  if (es_cubo_mip_directo) [[unlikely]] {
    peligros_.RegistrarLectura(cubo_mip_img->serie);
    peligros_.RegistrarEscrituraNoCopia(cubo_mip_img->serie);
    Escribio(*cubo_mip_img);
    cubo_render_directo_ = {true,
                            cubo_mip_scratch,
                            slice_leido_en_dibujo_.clave_cubo,
                            slice_leido_en_dibujo_.serie_cubo,
                            uint8_t(cubo_mip_dst_nivel),
                            slice_leido_en_dibujo_.cara,
                            uint16_t(cubo_mip_w),
                            uint16_t(cubo_mip_h)};
    // Since cubo_mip_scratch was NOT written by this draw, carry forward its clear record across ++dibujados_
    // so the resolve's matching borrar_color skip still works identically.
    if (EstadoBorrado* prev = BuscarBorradoPrevio(cubo_mip_scratch->serie); prev && prev->dibujos + 1 == dibujados_) {
      prev->dibujos = dibujados_;
    }
    g_.pase_valido = false;
    g_.pase_ancho = 0;
    g_.pase_alto = 0;
    g_.pase_serie = 0;
    for (uint64_t& k : g_.pase) k = 0;
    pase_alto_cubierto_ = 0;
    encuadre_pase_serie_ = UINT64_MAX;
    rt_cache_valido_ = false;
    estado_sucio_pendiente_ |= kEstadoSucioDestinos | kEstadoSucioEncuadre;
  } else {
    const bool registrar_escrituras =
        !es_cielo && (peligros_pase_escrito_barrera_ != peligros_.EpocaBarrera() ||
                      peligros_pase_escrito_serie_ != g_.pase_serie);
    for (ImagenDk* destino : imagenes_pase_) {
      if (destino) {
        Escribio(*destino, destino != imagenes_pase_[4] || escribe_z_dibujo);
        if (registrar_escrituras) {
          peligros_.RegistrarEscrituraNoCopia(destino->serie);
        }
      }
    }
    if (registrar_escrituras && !peligros_.Desbordado()) {
      peligros_pase_escrito_barrera_ = peligros_.EpocaBarrera();
      peligros_pase_escrito_serie_ = g_.pase_serie;
    }
  }
  if (medir) [[unlikely]] {
    CortarEtapaLento(5, marca_etapa, espera_etapa);
    ns_grabando_ += deko::AhoraNs() - inicio_ns - (nucleo_.NsEsperandoValla() - espera_inicio_ns);
    ++dibujos_medidos_;
    ++dibujos_medidos_cat_[std::min<uint32_t>(categoria_pase_, kGpuCategorias - 1)];  // vinte66: per-category counts
  }
  if (__builtin_expect(captura_chunk_activa_ && !captura_chunk_.abortado, 0)) {
    const bool faro = hot_.recorte_faros && ps && ps->shader->huella == kHuellaFaroProyectado;
    if (g_.pase_serie != captura_chunk_.pase_serie_inicial || trabajo_ != captura_chunk_.trabajo_inicial ||
        envios_parciales_ != captura_chunk_.envios_inicial) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 4;  // pass/work/partial-submit changed mid-chunk
    } else if (es_cielo || faro || tipo == 1 || geometria != nullptr || usar_txq_guest || ventana ||
               alfa_por_constante) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 5;  // special draw (sky/headlight/point/gs/txq/window/variant by a constant's value)
    } else if (n_texturas > kMaxChunkTexturas || n_texturas_vs > 0) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 7;  // texture count
    } else if (!all_vtx_in_geo) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 8;  // transient vertex upload
    } else if (con_indices && !indices_almacen.gpu) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 9;  // transient index upload
    } else if (perfilando_ || progreso_bloque_ || info_vs.saltar_vs) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 10;  // profiling/progress/skip-vs
    } else if (!hot_.por_diferencias || !hot_.por_sucias || !p.constantes_sucias) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 11;  // non-diff constants
    } else {
      std::array<const uint8_t*, 16> vtx_datos_cap{};
      std::array<uint32_t, 16> vtx_bytes_cap{};
      std::array<uint32_t, 16> vtx_orden_cap{};
      for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
        vtx_datos_cap[b] = origenes[b].datos;
        vtx_bytes_cap[b] = origenes[b].bytes;
        vtx_orden_cap[b] = uint32_t(origenes[b].orden);
      }
      const uint32_t n_colores_cap = uint32_t(__builtin_popcount((g_.raw_color_mask >> 16) & 0xFu));
      CapturarDibujoChunk(false, r, p, ps, info_ps, vs, fs, vs_inputs_dibujo, entrada, drop_mask, eff_inputs,
                          bufers, vtx_datos_cap, vtx_bytes_cap, vtx_orden_cap, vtx_geo_cap, con_indices,
                          uint32_t(indices_de_16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32), dir_indices,
                          indices_almacen.entrada, primitiva, n_indices, cuenta, vmin, texturas_ptr, n_texturas,
                          tex_slot_ids_ptr, draw_resuelta_mask, tp_ps, draw_tiene_resuelta, draw_tex_valido_hasta,
                          g_.raw_raster, g_.raw_color_mask,
                          g_.raw_mezclas, g_.raw_ds_flags, g_.raw_ds_ctrl, n_colores_cap, con_sesgo, sesgo, con_z,
                          g_.stencil, g_.reinicio, g_.raw_viewport, g_.viewport, g_.volteado, tijera,
                          g_.raw_mezcla_constante, g_.mezcla_constante, renut, r[gr::XE_GPU_REG_RB_ALPHA_REF],
                          r[gr::XE_GPU_REG_RB_COLORCONTROL], repetible, necesarios);
    }
  }
  return true;
}

// ============================================================================
// R6: CompiledChunk fast-path replay for immutable kRecordRef slices
// ============================================================================

namespace {
inline bool ChunkRegWritten(uint32_t reg, const uint64_t state_mask[16], const uint64_t high_mask[5]) {
  if (reg >= 0x2000u && reg < 0x2400u) {
    const uint32_t off = reg - 0x2000u;
    return (state_mask[off >> 6] & (uint64_t(1) << (off & 63u))) != 0;
  }
  if (reg >= 0x4800u && reg < 0x4940u) {
    const uint32_t off = reg - 0x4800u;
    return (high_mask[off >> 6] & (uint64_t(1) << (off & 63u))) != 0;
  }
  return false;
}

inline void ApplyChunkFloatWrite(uint32_t* regs, uint64_t* pend, const uint32_t* slice,
                                 const DestinosNativos::ChunkFloatWrite& fw) {
  uint32_t* const dst = regs + 0x4000u + fw.start_reg;
  const uint32_t* const src = slice + fw.slice_offset;
  const uint32_t n = fw.count_regs;
  if (!n) return;
#if defined(__aarch64__)
  if (n == 4) {
    vst1q_u32(dst, vld1q_u32(src));
  } else if (n == 8) {
    const uint32x4_t v0 = vld1q_u32(src);
    const uint32x4_t v1 = vld1q_u32(src + 4);
    vst1q_u32(dst, v0);
    vst1q_u32(dst + 4, v1);
  } else if (n == 12) {
    const uint32x4_t v0 = vld1q_u32(src);
    const uint32x4_t v1 = vld1q_u32(src + 4);
    const uint32x4_t v2 = vld1q_u32(src + 8);
    vst1q_u32(dst, v0);
    vst1q_u32(dst + 4, v1);
    vst1q_u32(dst + 8, v2);
  } else if (n == 16) {
    const uint32x4_t v0 = vld1q_u32(src);
    const uint32x4_t v1 = vld1q_u32(src + 4);
    const uint32x4_t v2 = vld1q_u32(src + 8);
    const uint32x4_t v3 = vld1q_u32(src + 12);
    vst1q_u32(dst, v0);
    vst1q_u32(dst + 4, v1);
    vst1q_u32(dst + 8, v2);
    vst1q_u32(dst + 12, v3);
  } else {
    std::memcpy(dst, src, size_t(n) * sizeof(uint32_t));
  }
#else
  if (n == 4) {
    std::memcpy(dst, src, 16);
  } else if (n == 8) {
    std::memcpy(dst, src, 32);
  } else if (n == 12) {
    std::memcpy(dst, src, 48);
  } else if (n == 16) {
    std::memcpy(dst, src, 64);
  } else {
    std::memcpy(dst, src, size_t(n) * sizeof(uint32_t));
  }
#endif
  const uint32_t desde = fw.start_reg >> 2;
  const uint32_t p0 = desde >> 6;
  if (n == 4 && (fw.start_reg & 3u) == 0u) [[likely]] {
    pend[p0] |= uint64_t(1) << (desde & 63u);
  } else if (n == 16 && (fw.start_reg & 3u) == 0u && (desde & 63u) <= 60u) {
    pend[p0] |= uint64_t(0xFu) << (desde & 63u);
  } else {
    const uint32_t hasta = (fw.start_reg + n - 1u) >> 2;
    const uint32_t p1 = hasta >> 6;
    if (p0 == p1) [[likely]] {
      pend[p0] |= (~uint64_t(0) >> (63 - (hasta & 63))) & (~uint64_t(0) << (desde & 63));
    } else {
      for (uint32_t w = p0; w <= p1; ++w) {
        const uint32_t lo = w == p0 ? (desde & 63) : 0;
        const uint32_t hi = w == p1 ? (hasta & 63) : 63;
        pend[w] |= (~uint64_t(0) >> (63 - hi)) & (~uint64_t(0) << lo);
      }
    }
  }
}

inline void ApplyChunkSharedSlice(uint32_t* actual, uint32_t* sombra, uint32_t byte_off, uint32_t bytes,
                                  DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, uint64_t& empujes,
                                  uint64_t& registros_empujados) {
  if (bytes == 16) {
    if (ActualizarRegistro16(actual + (byte_off >> 2), sombra + (byte_off >> 2))) {
      dkCmdBufPushConstants(cmd, bloque, tam_bloque, byte_off, 16, actual + (byte_off >> 2));
      ++registros_empujados;
      ++empujes;
    }
    return;
  }
  registros_empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, byte_off, byte_off + bytes, empujes);
}

constexpr uint32_t kChunkFixedStateRegs[] = {
    gr::XE_GPU_REG_RB_SURFACE_INFO,
    gr::XE_GPU_REG_RB_COLOR_INFO,
    gr::XE_GPU_REG_RB_DEPTH_INFO,
    gr::XE_GPU_REG_RB_MODECONTROL,
    gr::XE_GPU_REG_RB_COLOR_MASK,
    gr::XE_GPU_REG_RB_COLORCONTROL,
    gr::XE_GPU_REG_RB_BLENDCONTROL0,
    gr::XE_GPU_REG_RB_DEPTHCONTROL,
    gr::XE_GPU_REG_PA_SC_VIZ_QUERY,
    gr::XE_GPU_REG_PA_SU_SC_MODE_CNTL,
    gr::XE_GPU_REG_PA_SU_VTX_CNTL,
    gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET,
    gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL,
    gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR,
    gr::XE_GPU_REG_PA_SC_SCREEN_SCISSOR_TL,
    gr::XE_GPU_REG_PA_SC_SCREEN_SCISSOR_BR,
    gr::XE_GPU_REG_PA_CL_VTE_CNTL,
    gr::XE_GPU_REG_PA_CL_VPORT_XSCALE,
    gr::XE_GPU_REG_PA_CL_VPORT_XOFFSET,
    gr::XE_GPU_REG_PA_CL_VPORT_YSCALE,
    gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET,
    gr::XE_GPU_REG_PA_CL_VPORT_ZSCALE,
    gr::XE_GPU_REG_PA_CL_VPORT_ZOFFSET,
    gr::XE_GPU_REG_PA_CL_CLIP_CNTL,
};
}  // namespace

void RenderDk::RegistrarExtRegChunk(uint32_t reg, const uint32_t* regs) {
  if (ChunkRegWritten(reg, captura_chunk_.written_state_mask, captura_chunk_.written_high_mask)) {
    return;
  }
  for (uint32_t seen : captura_chunk_.ext_reg_seen) {
    if (seen == reg) return;
  }
  captura_chunk_.ext_reg_seen.push_back(reg);
  CompiledChunk& t = captura_chunk_.temp;
  if (t.ext_inline_count < CompiledChunk::kExtInlineCap) {
    t.ext_inline[t.ext_inline_count++] = {reg, regs[reg]};
  } else {
    t.ext_overflow.push_back({reg, regs[reg]});
  }
}

bool RenderDk::EmpezarCapturaChunk(const uint32_t* slice, uint32_t word_count, int32_t tiling_override,
                                   const ChunkReplayContext& ctx) {
  if (!g_.pase_valido || oclusion_.Abierta() || exigir_frescas_ || cielo_pendiente_ ||
      perfilando_ || progreso_bloque_ || !nucleo_.TrabajoAbierto() || bloques_trabajo_ != trabajo_ ||
      !hot_.por_diferencias || !hot_.por_sucias) {
    return false;
  }
  captura_chunk_activa_ = true;
  captura_chunk_.abortado = false;
  captura_chunk_.motivo = 0;
  captura_chunk_.fw_begin = 0;
  captura_chunk_.fw_end = 0;
  std::memset(captura_chunk_.written_state_mask, 0, sizeof(captura_chunk_.written_state_mask));
  std::memset(captura_chunk_.written_high_mask, 0, sizeof(captura_chunk_.written_high_mask));
  std::memcpy(captura_chunk_.pase_inicial, g_.pase, sizeof(g_.pase));
  captura_chunk_.pase_serie_inicial = g_.pase_serie;
  captura_chunk_.trabajo_inicial = trabajo_;
  captura_chunk_.envios_inicial = uint32_t(envios_parciales_);
  captura_chunk_.dibujos_en_pase_inicial = dibujos_en_pase_;
  captura_chunk_.vs_esperando_inicial = vs_espec_esperando_;
  captura_chunk_.ps_esperando_inicial = ps_espec_esperando_;
  captura_chunk_.entry_msaa = ms_actual_;
  captura_chunk_.entry_pase_escala = pase_escala_;
  captura_chunk_.ext_reg_seen.clear();

  CompiledChunk& t = captura_chunk_.temp;
  t = CompiledChunk{};
  t.slice = slice;
  t.word_count = word_count;
  t.tiling_override = tiling_override;
  t.alto_destilado = ctx.alto_destilado;
  std::memcpy(t.entry_pase_claves, g_.pase, sizeof(g_.pase));
  t.entry_pase_escala = pase_escala_;
  t.entry_msaa = ms_actual_;
  t.generacion_shaders = generacion_shaders_;
  t.generacion_texturas = generacion_texturas_;
  t.generacion_resueltas = generacion_resueltas_;
  t.min_tex_valido_hasta = UINT64_MAX;
  t.min_geo_valido_hasta = UINT32_MAX;
  t.entry_vs = ctx.active_vs;
  t.entry_ps = ctx.active_ps;
  return true;
}

void RenderDk::NotificarFloatWritesAntesDeDibujoChunk(uint32_t fw_begin, uint32_t fw_end,
                                                     const uint64_t written_state_mask[16],
                                                     const uint64_t written_high_mask[5]) {
  captura_chunk_.fw_begin = fw_begin;
  captura_chunk_.fw_end = fw_end;
  std::memcpy(captura_chunk_.written_state_mask, written_state_mask, sizeof(captura_chunk_.written_state_mask));
  std::memcpy(captura_chunk_.written_high_mask, written_high_mask, sizeof(captura_chunk_.written_high_mask));
}

void RenderDk::CapturarDibujoChunk(
    bool skipped, const uint32_t* r, const PeticionDibujo& p, const EntradaShader* ps, const InfoShader* info_ps,
    const DkShader* vs, const DkShader* fs, uint32_t vs_inputs_dibujo, const EntradaVerticesDk* entrada,
    uint32_t drop_mask, uint32_t eff_inputs, const std::array<DkBufExtents, 16>& bufers,
    const std::array<const uint8_t*, 16>& vtx_datos, const std::array<uint32_t, 16>& vtx_bytes,
    const std::array<uint32_t, 16>& vtx_orden, const std::array<deko::AlmacenGeometria::Entrada*, 16>& vtx_geo,
    bool con_indices, uint32_t idx_fmt, DkGpuAddr idx_gpu, deko::AlmacenGeometria::Entrada* idx_geo,
    DkPrimitive primitiva, uint32_t n_indices, uint32_t cuenta, uint32_t vmin,
    const DkResHandle* texturas_ptr, uint32_t n_texturas, const uint32_t* tex_slot_ids_ptr,
    uint32_t resuelta_mask, const EntradaTexturasPs* tp_ps,
    bool tiene_resuelta, uint64_t min_tex_valido_hasta, uint32_t raw_raster, uint32_t raw_color_mask,
    const uint32_t raw_mezclas[4], uint32_t raw_ds_flags, uint32_t raw_ds_ctrl, uint32_t n_colores,
    bool con_sesgo, const float sesgo[2], bool con_z, const uint32_t stencil[2], bool reinicio,
    const float raw_viewport[6], const float viewport[6], bool volteado, const DkScissor& tijera,
    const uint32_t raw_mezcla_constante[4], const float mezcla_constante[4], const EncuadreRenut& renut,
    uint32_t raw_alfa_ref, uint32_t raw_color_ctrl, bool repetible, uint32_t max_necesarios) {
  CompiledChunk& t = captura_chunk_.temp;
  // Record external fixed-state registers read by Dibujar that were not written inside this slice before this draw.
  for (uint32_t reg : kChunkFixedStateRegs) {
    RegistrarExtRegChunk(reg, r);
  }
  // MRT RT info regs (RB_COLOR1..3_INFO) only need checking when enabled by RB_COLOR_MASK (RB_SURFACE_INFO,
  // RB_COLOR_INFO, and RB_DEPTH_INFO are in kChunkFixedStateRegs so RT changes right before a chunk are caught
  // before g_.pase is refreshed by AplicarDestinos).
  const uint32_t c_mask_ext = (raw_color_mask >> 16) & 0xFu;
  if (c_mask_ext & 0x2u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_COLOR1_INFO, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLENDCONTROL1, r);
  }
  if (c_mask_ext & 0x4u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_COLOR2_INFO, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLENDCONTROL2, r);
  }
  if (c_mask_ext & 0x8u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_COLOR3_INFO, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLENDCONTROL3, r);
  }
  if ((r[gr::XE_GPU_REG_RB_DEPTHCONTROL] & 0x1u) != 0u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_STENCILREFMASK, r);
  }
  if ((r[gr::XE_GPU_REG_RB_DEPTHCONTROL] & 0x81u) == 0x81u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_STENCILREFMASK_BF, r);
  }
  if ((r[gr::XE_GPU_REG_RB_COLORCONTROL] & 0x8u) != 0u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_ALPHA_REF, r);
  }
  if (con_indices || r[gr::XE_GPU_REG_VGT_INDX_OFFSET] != 0u) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_VGT_INDX_OFFSET, r);
  }
  if (r[gr::XE_GPU_REG_PA_SU_SC_MODE_CNTL] & (0x7u << 11)) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_SCALE, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SU_POLY_OFFSET_FRONT_OFFSET, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SU_POLY_OFFSET_BACK_SCALE, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_PA_SU_POLY_OFFSET_BACK_OFFSET, r);
  }
  if (reinicio) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_VGT_MULTI_PRIM_IB_RESET_INDX, r);
  }
  // Only record blend constant regs if a blend factor uses constant color/alpha (10..13)
  auto uses_const_blend = [](uint32_t bc) {
    const uint32_t fc = bc & 0x1Fu, dc = (bc >> 8) & 0x1Fu;
    const uint32_t fa = (bc >> 16) & 0x1Fu, da = (bc >> 24) & 0x1Fu;
    return (fc >= 10u && fc <= 13u) || (dc >= 10u && dc <= 13u) ||
           (fa >= 10u && fa <= 13u) || (da >= 10u && da <= 13u);
  };
  if (uses_const_blend(raw_mezclas[0]) || uses_const_blend(raw_mezclas[1]) ||
      uses_const_blend(raw_mezclas[2]) || uses_const_blend(raw_mezclas[3])) {
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLEND_RED, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLEND_GREEN, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLEND_BLUE, r);
    RegistrarExtRegChunk(gr::XE_GPU_REG_RB_BLEND_ALPHA, r);
  }
  // Only record bool regs if VS or PS actually reads boolean constants
  const InfoShader& info_vs_ext = InfoDe(*p.vs);
  if (!info_vs_ext.booleanos.empty() || (info_ps && !info_ps->booleanos.empty())) {
    for (uint32_t b = 0; b < 8; ++b) {
      RegistrarExtRegChunk(gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031 + b, r);
    }
  }
  // Record external vertex fetch slots
  for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
    const uint32_t slot_reg = kRegFetch + entrada->enlaces[b].ranura * 2u;
    RegistrarExtRegChunk(slot_reg, r);
    RegistrarExtRegChunk(slot_reg + 1u, r);
    if (!vtx_geo[b] || !vtx_geo[b]->tam) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 8;
      return;
    }
    t.min_geo_valido_hasta = std::min(t.min_geo_valido_hasta, vtx_geo[b]->confiar_hasta);
  }
  if (con_indices) {
    if (!idx_geo || !idx_geo->tam) {
      captura_chunk_.abortado = true;
      captura_chunk_.motivo = 9;
      return;
    }
    t.min_geo_valido_hasta = std::min(t.min_geo_valido_hasta, idx_geo->confiar_hasta);
  }
  // Record external texture fetch slots
  if (info_ps) {
    for (uint32_t m = info_ps->mascara_ranuras_tex; m; m &= m - 1u) {
      const uint32_t s = uint32_t(__builtin_ctz(m));
      const uint32_t base = kRegFetch + s * 6u;
      for (uint32_t k = 0; k < 6; ++k) {
        RegistrarExtRegChunk(base + k, r);
      }
    }
  }
  // Update chunk-level validity bounds
  t.min_tex_valido_hasta = std::min(t.min_tex_valido_hasta, min_tex_valido_hasta);
  t.tiene_resuelta = t.tiene_resuelta || tiene_resuelta;
  t.max_necesarios = std::max(t.max_necesarios, max_necesarios);
  if (t.generacion_shaders != generacion_shaders_ || t.generacion_texturas != generacion_texturas_ ||
      (t.tiene_resuelta && t.generacion_resueltas != generacion_resueltas_)) {
    captura_chunk_.abortado = true;
    captura_chunk_.motivo = 12;  // generation changed mid-chunk
    return;
  }

  CompiledDraw d{};
  d.vs = vs;
  d.fs = fs;
  d.vs_lit = (p.vs && !p.vs->literales.empty()) ? p.vs : nullptr;
  d.ps_lit = (ps && !ps->literales.empty()) ? ps : nullptr;
  d.vs_inputs_dibujo = vs_inputs_dibujo;
  const InfoShader& info_vs = InfoDe(*p.vs);
  d.vs_const_bytes = std::min<uint32_t>(p.vs->constantes_bytes, kRegistrosConstantes * 4);
  d.ps_const_bytes = ps ? std::min<uint32_t>(ps->constantes_bytes, kRegistrosConstantes * 4) : 0;
  std::memcpy(d.lee_vs_const, info_vs.uso.lee_const, sizeof(d.lee_vs_const));
  uint16_t flags = 0;
  if (ps) flags |= kCDHasPs;
  if (skipped) flags |= kCDSkipped;
  if (con_indices) flags |= kCDConIndices;
  if (con_sesgo) flags |= kCDConSesgo;
  if (con_z) flags |= kCDConZ;
  if (reinicio) flags |= kCDReinicio;
  if (volteado) flags |= kCDVolteado;
  if (tiene_resuelta) flags |= kCDTieneResuelta;
  if (info_vs.uso.const_dinamico) flags |= kCDVsConstDin;
  if (info_ps) {
    std::memcpy(d.lee_ps_const, info_ps->uso.lee_const, sizeof(d.lee_ps_const));
    if (info_ps->uso.const_dinamico) flags |= kCDPsConstDin;
  }
  if (renut.pantalla) flags |= kCDRenutPantalla;
  d.flags = flags;
  d.fw_begin = captura_chunk_.fw_begin;
  d.fw_end = captura_chunk_.fw_end;
  d.raster = g_.raster;
  d.color = g_.color;
  d.mascaras = g_.mascaras;
  d.profundidad = g_.profundidad;
  d.mezclas = g_.mezclas;
  d.n_colores = uint8_t(n_colores);
  std::memcpy(d.viewport, viewport, sizeof(d.viewport));
  std::memcpy(d.raw_viewport, raw_viewport, sizeof(d.raw_viewport));
  d.tijera = tijera;
  std::memcpy(d.mezcla_constante, mezcla_constante, sizeof(d.mezcla_constante));
  std::memcpy(d.raw_mezcla_constante, raw_mezcla_constante, sizeof(d.raw_mezcla_constante));
  d.sesgo[0] = sesgo[0];
  d.sesgo[1] = sesgo[1];
  d.stencil[0] = stencil[0];
  d.stencil[1] = stencil[1];
  d.raw_raster = raw_raster;
  d.raw_color_mask = raw_color_mask;
  std::memcpy(d.raw_mezclas, raw_mezclas, sizeof(d.raw_mezclas));
  d.raw_ds_flags = raw_ds_flags;
  d.raw_ds_ctrl = raw_ds_ctrl;
  d.entrada = entrada;
  d.drop_mask = drop_mask;
  d.eff_inputs = eff_inputs;
  if (drop_mask != 0 && entrada->n_atributos <= 16) {
    d.masked_attrib_begin = uint16_t(t.masked_attribs_pool.size());
    const size_t base_ma = t.masked_attribs_pool.size();
    t.masked_attribs_pool.resize(base_ma + entrada->n_atributos);
    std::memcpy(t.masked_attribs_pool.data() + base_ma, entrada->atributos.data(),
                entrada->n_atributos * sizeof(DkVtxAttribState));
    for (uint32_t m = drop_mask; m; m &= m - 1u) {
      DkVtxAttribState& st = t.masked_attribs_pool[base_ma + __builtin_ctz(m)];
      std::memset(&st, 0, sizeof(st));
      st.isFixed = 1;
      st.size = DkVtxAttribSize_1x32;
      st.type = DkVtxAttribType_Float;
    }
  } else if (drop_mask != 0) {
    captura_chunk_.abortado = true;
    captura_chunk_.motivo = 13;
    return;
  }
  auto make_geo_ref = [&](deko::AlmacenGeometria::Entrada* e) -> GeoSlotRef {
    if (!e || e->slot_id == UINT32_MAX) return {};
    return GeoSlotRef{e->slot_id, geometria_.GeneracionSlot(e->slot_id)};
  };
  auto add_geo_unique = [&](GeoSlotRef ref) {
    if (ref.slot_id == UINT32_MAX || ref.gen == 0u) return;
    for (uint32_t i = 0; i < t.geo_inline_count; ++i) {
      if (t.geo_inline[i].slot_id == ref.slot_id) return;
    }
    for (const GeoSlotRef& prev : t.geo_unique) {
      if (prev.slot_id == ref.slot_id) return;
    }
    if (t.geo_inline_count < CompiledChunk::kGeoInlineCap) {
      t.geo_inline[t.geo_inline_count++] = ref;
    } else {
      t.geo_unique.push_back(ref);
    }
  };
  const uint32_t n_bufers = uint32_t(entrada->enlaces.size());
  d.vtx_begin = uint16_t(t.vtx_bindings.size());
  d.vtx_count = uint16_t(n_bufers);
  for (uint32_t b = 0; b < n_bufers; ++b) {
    const GeoSlotRef ref = make_geo_ref(vtx_geo[b]);
    t.vtx_bindings.push_back({bufers[b], vtx_datos[b], vtx_bytes[b], vtx_orden[b], ref});
    add_geo_unique(ref);
  }
  d.idx_fmt = idx_fmt;
  d.idx_gpu = idx_gpu;
  if (con_indices) {
    const GeoSlotRef idx_ref = make_geo_ref(idx_geo);
    d.idx_geo = idx_ref;
    add_geo_unique(idx_ref);
  } else {
    d.idx_geo = {};
  }
  d.primitiva = primitiva;
  d.n_indices = n_indices;
  d.cuenta = cuenta;
  d.vmin = vmin;
  d.tex_begin = uint16_t(t.tex_handles.size());
  d.tex_count = uint16_t(n_texturas);
  const uint16_t draw_idx = uint16_t(t.draws.size());
  auto add_tex_unique = [&](uint32_t sid) {
    if (sid == UINT32_MAX || sid >= tex_slots_.size()) return;
    const uint32_t gen = tex_slots_[sid].gen;
    if (gen == 0u) return;
    for (uint32_t i = 0; i < t.tex_inline_count; ++i) {
      if (t.tex_inline[i].slot_id == sid) return;
    }
    for (const TexSlotRef& prev : t.tex_unique) {
      if (prev.slot_id == sid) return;
    }
    if (t.tex_inline_count < CompiledChunk::kTexInlineCap) {
      t.tex_inline[t.tex_inline_count++] = TexSlotRef{sid, gen};
    } else {
      t.tex_unique.push_back(TexSlotRef{sid, gen});
    }
  };
  for (uint32_t k = 0; k < n_texturas; ++k) {
    t.tex_handles.push_back(texturas_ptr[k]);
    if (tex_slot_ids_ptr && tex_slot_ids_ptr[k] != UINT32_MAX) {
      add_tex_unique(tex_slot_ids_ptr[k]);
    }
    if (tiene_resuelta && info_ps && k < info_ps->n_texturas_pre && (resuelta_mask & (1u << k))) {
      const InfoShader::TexturaPre tp = info_ps->texturas_pre[k];
      if (tp.tipo) {
        ChunkResolvedTexRef rref{};
        rref.draw_idx = draw_idx;
        rref.tex_offset = uint16_t(d.tex_begin + k);
        rref.tipo = tp.tipo;
        rref.reg_slot = uint8_t(tp.registro);
        rref.reg_sampler_slot = uint8_t(tp.registro_sampler);
        std::memcpy(rref.fetch, r + kRegFetch + tp.registro * 6, sizeof(rref.fetch));
        if (tp.registro_sampler != tp.registro) {
          std::memcpy(rref.sampler_fetch, r + kRegFetch + tp.registro_sampler * 6, sizeof(rref.sampler_fetch));
        }
        t.resolved_tex_refs.push_back(rref);
      }
    }
  }
  d.tp_ps_version = tp_ps ? tp_ps->version : 0;
  std::memcpy(d.bool_words, &r[gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031], sizeof(d.bool_words));
  float umbral_alfa = Flotante(raw_alfa_ref);
  const uint32_t ctrl_ef = ControlColorEfectivo(raw_color_ctrl, &umbral_alfa);
  std::memcpy(&d.alfa_ref_bits, &umbral_alfa, sizeof(d.alfa_ref_bits));
  d.alfa_fn = uint8_t(((ctrl_ef >> 3) & 0x1u) ? (ctrl_ef & 0x7u) : 7u);
  d.raw_alfa_ref = raw_alfa_ref;
  d.raw_color_ctrl = raw_color_ctrl;
  d.renut_despl[0] = renut.desplazamiento[0];
  d.renut_despl[1] = renut.desplazamiento[1];
  d.renut_escala[0] = renut.escala[0];
  d.renut_escala[1] = renut.escala[1];
  d.renut_tamano[0] = renut.tamano[0];
  d.renut_tamano[1] = renut.tamano[1];
  d.max_necesarios = max_necesarios;
  t.draws.push_back(d);
}

RenderDk::ChunkSlot* RenderDk::FindChunkSlot(const uint32_t* slice, uint32_t word_count,
                                             int32_t tiling_override) {
  uint32_t idx = HashChunkSlot(slice, word_count, tiling_override);
  for (uint32_t probe = 0; probe < kChunkTableSize; ++probe, idx = (idx + 1u) & kChunkTableMask) {
    ChunkSlot& s = chunks_compilados_[idx];
    if (s.state == ChunkState::kEmpty) {
      return nullptr;
    }
    if (s.state != ChunkState::kTombstone && s.slice == slice && s.word_count == word_count &&
        s.tiling_override == tiling_override) {
      return &s;
    }
  }
  return nullptr;
}

void RenderDk::LinkChunkPage(uint32_t slot_idx, const uint32_t* slice) {
  if (!slice) return;
  const uint32_t bucket = uint32_t(uintptr_t(slice) >> 12) & kChunkPageMask;
  const uint32_t head = chunk_page_head_[bucket];
  chunk_page_links_[slot_idx] = {UINT32_MAX, head};
  if (head != UINT32_MAX) {
    chunk_page_links_[head].prev = slot_idx;
  }
  chunk_page_head_[bucket] = slot_idx;
}

void RenderDk::UnlinkChunkPage(uint32_t slot_idx, const uint32_t* slice) {
  if (!slice) return;
  const uint32_t bucket = uint32_t(uintptr_t(slice) >> 12) & kChunkPageMask;
  ChunkPageLink& lnk = chunk_page_links_[slot_idx];
  if (lnk.prev != UINT32_MAX) {
    chunk_page_links_[lnk.prev].next = lnk.next;
  } else if (chunk_page_head_[bucket] == slot_idx) {
    chunk_page_head_[bucket] = lnk.next;
  }
  if (lnk.next != UINT32_MAX) {
    chunk_page_links_[lnk.next].prev = lnk.prev;
  }
  lnk = {};
}

void RenderDk::RebuildChunkPageLinks() {
  chunk_page_head_.fill(UINT32_MAX);
  for (uint32_t i = 0; i < kChunkTableSize; ++i) {
    chunk_page_links_[i] = {};
  }
  for (uint32_t i = 0; i < kChunkTableSize; ++i) {
    const ChunkSlot& s = chunks_compilados_[i];
    if (s.state == ChunkState::kCompiled || s.state == ChunkState::kUnsupported) {
      LinkChunkPage(i, s.slice);
    }
  }
}

RenderDk::ChunkSlot* RenderDk::AllocChunkSlot(const uint32_t* slice, uint32_t word_count,
                                              int32_t tiling_override) {
  constexpr uint32_t kCompactLimit = (kChunkTableSize * 85u) / 100u;
  if (chunks_live_ + chunks_tombstones_ >= kCompactLimit) {
    if (chunks_tombstones_ > 0 && chunks_live_ < kCompactLimit) {
      // Compact/rehash live entries in place so tombstones never wipe live CompiledChunks.
      std::vector<ChunkSlot> live;
      live.reserve(chunks_live_);
      for (ChunkSlot& s : chunks_compilados_) {
        if (s.state == ChunkState::kCompiled || s.state == ChunkState::kUnsupported) {
          live.push_back(std::move(s));
        }
        s = ChunkSlot{};
      }
      chunks_live_ = 0;
      chunks_tombstones_ = 0;
      for (ChunkSlot& entry : live) {
        uint32_t ridx = HashChunkSlot(entry.slice, entry.word_count, entry.tiling_override);
        for (uint32_t probe = 0; probe < kChunkTableSize;
             ++probe, ridx = (ridx + 1u) & kChunkTableMask) {
          if (chunks_compilados_[ridx].state == ChunkState::kEmpty) {
            chunks_compilados_[ridx] = std::move(entry);
            ++chunks_live_;
            break;
          }
        }
      }
      RebuildChunkPageLinks();
    } else {
      for (ChunkSlot& s : chunks_compilados_) {
        s = ChunkSlot{};
      }
      chunks_live_ = 0;
      chunks_tombstones_ = 0;
      chunk_page_head_.fill(UINT32_MAX);
      for (uint32_t i = 0; i < kChunkTableSize; ++i) {
        chunk_page_links_[i] = {};
      }
    }
  }
  uint32_t idx = HashChunkSlot(slice, word_count, tiling_override);
  ChunkSlot* first_tomb = nullptr;
  for (uint32_t probe = 0; probe < kChunkTableSize; ++probe, idx = (idx + 1u) & kChunkTableMask) {
    ChunkSlot& s = chunks_compilados_[idx];
    if (s.state == ChunkState::kEmpty) {
      ChunkSlot* dst = first_tomb ? first_tomb : &s;
      const uint32_t dst_idx = uint32_t(dst - chunks_compilados_.data());
      if (first_tomb) {
        --chunks_tombstones_;
      }
      ++chunks_live_;
      dst->slice = slice;
      dst->word_count = word_count;
      dst->tiling_override = tiling_override;
      dst->retry_after_frame = 0;
      dst->fail_count = 0;
      LinkChunkPage(dst_idx, slice);
      return dst;
    }
    if (s.state == ChunkState::kTombstone) {
      if (!first_tomb) first_tomb = &s;
      continue;
    }
    if (s.slice == slice && s.word_count == word_count && s.tiling_override == tiling_override) {
      return &s;
    }
  }
  return first_tomb;
}

bool RenderDk::FinalizarCapturaChunk(ChunkEndDesc&& desc) {
  if (!captura_chunk_activa_) {
    return false;
  }
  captura_chunk_activa_ = false;
  CompiledChunk& t = captura_chunk_.temp;
  if (captura_chunk_.abortado || t.draws.empty() || t.draws.size() != desc.draw_count) {
    const uint32_t m = captura_chunk_.abortado ? captura_chunk_.motivo : 14u;
    if (chunks_retirados_pendientes_.load(std::memory_order_acquire) != 0) [[unlikely]] {
      DrainRetiredChunks();
    }
    if (ChunkSlot* sp = AllocChunkSlot(t.slice, t.word_count, t.tiling_override)) {
      sp->state = ChunkState::kUnsupported;
      if (m == 8u || m == 9u || m == 4u) {
        if (sp->fail_count < 6u) ++sp->fail_count;
        sp->retry_after_frame =
            sp->fail_count <= 5u
                ? uint32_t(fotograma_ + (16u << std::min<uint8_t>(sp->fail_count - 1u, 4u)))
                : 0u;
      } else {
        sp->fail_count = 0u;
        sp->retry_after_frame = 0u;
      }
      sp->data.reset();
    }
    ++chunk_stats_.unsupported;
    chunk_stats_.unsupported_reasons[m & 15u]++;
    return false;
  }
  t.loads_vs_before_first_draw = desc.loads_vs_before_first_draw;
  t.loads_ps_before_first_draw = desc.loads_ps_before_first_draw;
  t.loads_vs = desc.loads_vs;
  t.loads_ps = desc.loads_ps;
  t.end_vs = desc.end_vs;
  t.end_ps = desc.end_ps;
  t.end_estado_sucio_mask = desc.end_estado_sucio_mask;
  t.end_fetch_sucias_mask = desc.end_fetch_sucias_mask;
  t.writes_vs_const = desc.writes_vs_const;
  t.writes_ps_const = desc.writes_ps_const;
  t.writes_bool = desc.writes_bool;
  t.writes_loop = desc.writes_loop;
  t.writes_encuadre = desc.writes_encuadre;
  t.tail_fw_begin = desc.tail_fw_begin;
  t.tail_fw_end = desc.tail_fw_end;
  t.end_state_regs = std::move(desc.end_state_regs);
  t.float_writes = std::move(desc.float_writes);
  t.retry_after_frame = 0;
  t.es_provisional = (vs_espec_esperando_ != captura_chunk_.vs_esperando_inicial) ||
                     (ps_espec_esperando_ != captura_chunk_.ps_esperando_inicial);
  t.verified_estado_epoca = 0;
  t.verified_fetch_epoca = 0;
  t.verified_bool_gen = UINT64_MAX;
  t.state = ChunkState::kCompiled;
  auto heap_data = std::make_unique<CompiledChunk>(std::move(t));
  {
    if (chunks_retirados_pendientes_.load(std::memory_order_acquire) != 0) [[unlikely]] {
      DrainRetiredChunks();
    }
    if (ChunkSlot* sp = AllocChunkSlot(heap_data->slice, heap_data->word_count, heap_data->tiling_override)) {
      sp->state = ChunkState::kCompiled;
      sp->retry_after_frame = 0;
      sp->fail_count = 0;
      sp->data = std::move(heap_data);
    }
    ++chunk_stats_.built;
  }
  return true;
}

void RenderDk::AbortarCapturaChunk(const uint32_t* slice, uint32_t word_count, int32_t tiling_override,
                                   uint32_t motivo) {
  captura_chunk_activa_ = false;
  captura_chunk_.abortado = false;
  if (chunks_retirados_pendientes_.load(std::memory_order_acquire) != 0) [[unlikely]] {
    DrainRetiredChunks();
  }
  if (ChunkSlot* sp = AllocChunkSlot(slice, word_count, tiling_override)) {
    sp->state = ChunkState::kUnsupported;
    sp->retry_after_frame = 0u;
    sp->data.reset();
  }
  ++chunk_stats_.unsupported;
  chunk_stats_.unsupported_reasons[motivo & 15u]++;
}

void RenderDk::InvalidarChunksEnRango(const uint32_t* base, size_t word_count) {
  if (!base || !word_count) return;
  const uintptr_t lo = uintptr_t(base);
  const uintptr_t hi = uintptr_t(base + word_count);
  {
    std::lock_guard<std::mutex> lock(chunks_mutex_);
    chunks_retirados_.emplace_back(lo, hi);
  }
  chunks_retirados_pendientes_.fetch_add(1u, std::memory_order_release);
}

void RenderDk::DrainRetiredChunks() {
  std::vector<std::pair<uintptr_t, uintptr_t>> local;
  {
    std::lock_guard<std::mutex> lock(chunks_mutex_);
    local.swap(chunks_retirados_);
    chunks_retirados_pendientes_.store(0u, std::memory_order_release);
  }
  if (local.empty()) return;
  auto drain_bucket = [&](uint32_t bucket, uintptr_t lo, uintptr_t hi) {
    uint32_t idx = chunk_page_head_[bucket];
    while (idx != UINT32_MAX) {
      const uint32_t next = chunk_page_links_[idx].next;
      ChunkSlot& s = chunks_compilados_[idx];
      const uintptr_t addr = uintptr_t(s.slice);
      if (addr >= lo && addr < hi) {
        UnlinkChunkPage(idx, s.slice);
        s.state = ChunkState::kTombstone;
        s.retry_after_frame = 0;
        s.fail_count = 0;
        s.slice = nullptr;
        s.word_count = 0;
        s.data.reset();
        --chunks_live_;
        ++chunks_tombstones_;
        ++chunk_stats_.invalidated;
      }
      idx = next;
    }
  };
  for (const auto& [lo, hi] : local) {
    if (hi <= lo) continue;
    const uintptr_t first_page = lo >> 12;
    const uintptr_t last_page = (hi - 1u) >> 12;
    if (last_page - first_page >= kChunkPageBuckets) {
      for (uint32_t b = 0; b < kChunkPageBuckets; ++b) {
        drain_bucket(b, lo, hi);
      }
    } else {
      for (uintptr_t p = first_page; p <= last_page; ++p) {
        drain_bucket(uint32_t(p) & kChunkPageMask, lo, hi);
      }
    }
  }
}

[[gnu::hot]] DestinosNativos::ChunkReplayOut RenderDk::IntentarReproducirChunk(
    const uint32_t* slice, uint32_t word_count, int32_t tiling_override, const ChunkReplayContext& ctx) {
  ChunkReplayOut out{};
  if (chunks_retirados_pendientes_.load(std::memory_order_acquire) != 0) [[unlikely]] {
    DrainRetiredChunks();
  }
  ChunkSlot* found = FindChunkSlot(slice, word_count, tiling_override);
  if (!found) {
    ++chunk_stats_.misses;
    out.need_compile = true;
    return out;
  }
  if (found->state == ChunkState::kUnsupported) {
    if (found->retry_after_frame != 0u && uint32_t(fotograma_) >= found->retry_after_frame) {
      found->retry_after_frame = 0u;
      ++chunk_stats_.expired;
      out.need_compile = true;
    }
    return out;
  }
  CompiledChunk& slot = *found->data;
  // Global runtime gates that prevent replay
  if (oclusion_.Abierta() || exigir_frescas_ || cielo_pendiente_ || perfilando_ || progreso_bloque_ ||
      !nucleo_.TrabajoAbierto() || bloques_trabajo_ != trabajo_ || !hot_.por_diferencias || !hot_.por_sucias ||
      !ctx.constantes_sucias || ctx.alto_destilado != slot.alto_destilado) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }
  // Pass & renderer validity
  if (!g_.pase_valido || std::memcmp(g_.pase, slot.entry_pase_claves, sizeof(slot.entry_pase_claves)) != 0 ||
      pase_escala_ != slot.entry_pase_escala || ms_actual_ != slot.entry_msaa) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }
  // W6-A2: zero-expiry freshness & generation checks with per-slot validation and in-place revalidation.
  if (slot.es_provisional && (generacion_shaders_ != slot.generacion_shaders)) {
    ++chunk_stats_.exp_sh;
    ++chunk_stats_.expired;
    out.need_compile = true;
    return out;
  }
  // Per-texture slot generation check: unrelated texture creations/evictions no longer expire this chunk.
  if (generacion_texturas_ != slot.generacion_texturas) {
    bool ok = true;
    for (uint32_t i = 0; i < slot.tex_inline_count; ++i) {
      const TexSlotRef& ref = slot.tex_inline[i];
      const TexSlot* ts = TexSlotDe(ref.slot_id);
      if (!ts || ts->gen != ref.gen || !ts->tex || TexturaResuelta(ts->base) != nullptr) {
        ok = false;
        break;
      }
    }
    if (ok && !slot.tex_unique.empty()) [[unlikely]] {
      for (const TexSlotRef& ref : slot.tex_unique) {
        const TexSlot* ts = TexSlotDe(ref.slot_id);
        if (!ts || ts->gen != ref.gen || !ts->tex || TexturaResuelta(ts->base) != nullptr) {
          ok = false;
          break;
        }
      }
    }
    if (!ok) {
      ++chunk_stats_.exp_tx;
      ++chunk_stats_.expired;
      out.need_compile = true;
      return out;
    }
    slot.generacion_texturas = generacion_texturas_;
  }
  // In-place static texture trust-window revalidation when min_tex_valido_hasta expires.
  if (fotograma_ > slot.min_tex_valido_hasta) {
    uint64_t new_min_tex = UINT64_MAX;
    bool ok = true;
    auto check_tex_trust = [&](const TexSlotRef& ref) {
      const TexSlot* ts = TexSlotDe(ref.slot_id);
      if (!ts || ts->gen != ref.gen || !ts->tex) {
        return false;
      }
      if (!RevalidarTexturaEnSitio(*ts->tex)) {
        return false;
      }
      const uint64_t vh = ts->tex->siguiente > fotograma_ ? ts->tex->siguiente - 1 : fotograma_;
      new_min_tex = std::min({new_min_tex, vh, fotograma_ + kFotogramasEnlaceMax});
      return true;
    };
    for (uint32_t i = 0; i < slot.tex_inline_count; ++i) {
      if (!check_tex_trust(slot.tex_inline[i])) {
        ok = false;
        break;
      }
    }
    if (ok && !slot.tex_unique.empty()) [[unlikely]] {
      for (const TexSlotRef& ref : slot.tex_unique) {
        if (!check_tex_trust(ref)) {
          ok = false;
          break;
        }
      }
    }
    if (!ok) {
      ++chunk_stats_.exp_mt;
      ++chunk_stats_.expired;
      out.need_compile = true;
      return out;
    }
    slot.min_tex_valido_hasta = new_min_tex;
    ++chunk_stats_.mt_revalidated;
  }
  // In-place resolved-texture handle refresh when shadow maps / cubemaps / shadow mask swap.
  if (slot.tiene_resuelta && generacion_resueltas_ != slot.generacion_resueltas) {
    if (slot.resolved_tex_refs.empty()) {
      ++chunk_stats_.exp_rs;
      ++chunk_stats_.expired;
      out.need_compile = true;
      return out;
    }
    for (const ChunkResolvedTexRef& rref : slot.resolved_tex_refs) {
      uint32_t w = 0, h = 0;
      bool puntual = false;
      bool es_res = false;
      uint64_t vh = fotograma_;
      const uint32_t ranura = PrepararTextura(rref.fetch, rref.tipo, w, h, puntual, vh, es_res, false, nullptr);
      if (!es_res) {
        ++chunk_stats_.exp_rs;
        ++chunk_stats_.expired;
        out.need_compile = true;
        return out;
      }
      const uint32_t sampler = (rref.reg_sampler_slot != rref.reg_slot)
                                   ? SamplerDe(rref.sampler_fetch, false)
                                   : SamplerDe(rref.fetch, puntual);
      slot.tex_handles[rref.tex_offset] = dkMakeTextureHandle(ranura, sampler);
      if (rref.draw_idx < slot.draws.size()) {
        slot.draws[rref.draw_idx].tp_ps_version = 0;
      }
    }
    slot.generacion_resueltas = generacion_resueltas_;
    ++chunk_stats_.rs_refreshed;
  }
  // Single pass validates this chunk's own geometry slot generations + block liveness (+ in-place trust revalidation).
  const uint32_t fotograma_u32 = uint32_t(fotograma_);
  const bool check_geo_trust = fotograma_u32 > slot.min_geo_valido_hasta;
  uint32_t new_min_geo = UINT32_MAX;
  for (uint32_t i = 0; i < slot.geo_inline_count; ++i) {
    const GeoSlotRef& ref = slot.geo_inline[i];
    const auto* gs = geometria_.SlotDe(ref.slot_id);
    if (!gs || gs->gen != ref.gen || !gs->entrada || !gs->entrada->tam ||
        (check_geo_trust && fotograma_u32 > gs->entrada->confiar_hasta &&
         !geometria_.RevalidarEntrada(gs->entrada, fotograma_u32))) {
      ++chunk_stats_.exp_geo;
      ++chunk_stats_.expired;
      out.need_compile = true;
      return out;
    }
    if (check_geo_trust) {
      new_min_geo = std::min(new_min_geo, gs->entrada->confiar_hasta);
    }
  }
  if (!slot.geo_unique.empty()) [[unlikely]] {
    for (const GeoSlotRef& ref : slot.geo_unique) {
      const auto* gs = geometria_.SlotDe(ref.slot_id);
      if (!gs || gs->gen != ref.gen || !gs->entrada || !gs->entrada->tam ||
          (check_geo_trust && fotograma_u32 > gs->entrada->confiar_hasta &&
           !geometria_.RevalidarEntrada(gs->entrada, fotograma_u32))) {
        ++chunk_stats_.exp_geo;
        ++chunk_stats_.expired;
        out.need_compile = true;
        return out;
      }
      if (check_geo_trust) {
        new_min_geo = std::min(new_min_geo, gs->entrada->confiar_hasta);
      }
    }
  }
  if (check_geo_trust) {
    slot.min_geo_valido_hasta = new_min_geo;
    ++chunk_stats_.geo_revalidated;
  }
  // Entry shaders
  if ((!slot.loads_vs_before_first_draw && ctx.active_vs != slot.entry_vs) ||
      (!slot.loads_ps_before_first_draw && ctx.active_ps != slot.entry_ps)) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }
  // Fast-path entry external register check (inline first 32 regs: zero heap indirection!)
  const uint32_t* const regs = ctx.regs;
  for (uint32_t i = 0; i < slot.ext_inline_count; ++i) {
    if (regs[slot.ext_inline[i].reg] != slot.ext_inline[i].value) {
      ++chunk_stats_.ctx_mismatch;
      return out;
    }
  }
  if (!slot.ext_overflow.empty()) [[unlikely]] {
    for (const ChunkStateReg& er : slot.ext_overflow) {
      if (regs[er.reg] != er.value) {
        ++chunk_stats_.ctx_mismatch;
        return out;
      }
    }
  }
  // Upload space & partial-submit / work-cut boundary guard
  const uint32_t n_draws = uint32_t(slot.draws.size());
  if (nucleo_.SubidaLibre() < slot.max_necesarios) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }
  static const int32_t cada_trabajo = REXCVAR_GET(fh1_dk_dibujos_por_trabajo);
  static const int32_t cada_parcial = REXCVAR_GET(fh1_dk_envio_parcial);
  if (cada_trabajo > 0 && dibujos_trabajo_ + n_draws > uint32_t(cada_trabajo)) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }
  if (cada_parcial > 0 && dibujos_desde_envio_ + n_draws >= uint32_t(cada_parcial) * 2u) {
    ++chunk_stats_.ctx_mismatch;
    return out;
  }

  // Drain incoming dirty masks (exact Dibujar parity).
  if (ctx.fetch_sucias_mask) {
    uint32_t mask = *ctx.fetch_sucias_mask;
    if (mask) {
      *ctx.fetch_sucias_mask = 0;
      const uint64_t ep = ++fetch_epoca_;
      do {
        fetch_slot_gen_[uint32_t(__builtin_ctz(mask))] = ep;
        mask &= mask - 1u;
      } while (mask);
    }
  }
  if (ctx.estado_sucio_mask) {
    const uint32_t em = *ctx.estado_sucio_mask;
    if (em) {
      estado_sucio_pendiente_ |= em;
      *ctx.estado_sucio_mask = 0;
    }
  }

  // ---- Replay fast path!
  const bool medir = ((cuenta_medida_ += n_draws) & 7u) < n_draws;
  const uint64_t inicio_ns = medir ? deko::AhoraNs() : 0;
  const uint64_t espera_inicio_ns = medir ? nucleo_.NsEsperandoValla() : 0;

  uint64_t* const cp = constantes_pendientes_.data();
  for (uint32_t i = 0; i < 8; ++i) {
    cp[i] |= ctx.constantes_sucias[i];
    ctx.constantes_sucias[i] = 0;
  }
  // Chunk-level hazard check once
  if (!slot.tiene_resuelta && !transferencia_sin_barrera_ && !copia3d_pendiente_ && !invalidar_zcull_ &&
      trabajo_3d_sin_barrera_ && rop_sin_barrera_ && barreras_por_imagen_ && !peligros_.Desbordado()) [[likely]] {
  } else if (!slot.tiene_resuelta) {
    AntesDe3D();
  }
  nucleo_.InvalidarCodigoSiHaceFalta();

  // Stamp all unique AlmacenGeometria entries once per chunk via validated slot handles.
  for (uint32_t i = 0; i < slot.geo_inline_count; ++i) {
    auto* e = geometria_.SlotDe(slot.geo_inline[i].slot_id)->entrada;
    e->trabajo = trabajo_;
    e->fotograma = fotograma_u32;
  }
  if (!slot.geo_unique.empty()) [[unlikely]] {
    for (const GeoSlotRef& ref : slot.geo_unique) {
      auto* e = geometria_.SlotDe(ref.slot_id)->entrada;
      e->trabajo = trabajo_;
      e->fotograma = fotograma_u32;
    }
  }
  // Stamp static textures' ultimo_uso so SoltarTexturasSiHaceFalta never evicts actively replayed textures.
  for (uint32_t i = 0; i < slot.tex_inline_count; ++i) {
    const TexSlot* ts = TexSlotDe(slot.tex_inline[i].slot_id);
    if (ts && ts->tex && ts->tex->ultimo_uso < fotograma_) {
      ts->tex->ultimo_uso = fotograma_;
    }
  }
  if (!slot.tex_unique.empty()) [[unlikely]] {
    for (const TexSlotRef& ref : slot.tex_unique) {
      const TexSlot* ts = TexSlotDe(ref.slot_id);
      if (ts && ts->tex && ts->tex->ultimo_uso < fotograma_) {
        ts->tex->ultimo_uso = fotograma_;
      }
    }
  }

  constexpr uint32_t kBloqueCompartidas = (kUboBytesCompartidas + 255) & ~255u;
  const uint64_t geo_epoca = geometria_.epoca();
  const int32_t min_dibujos_tc = hot_.tiled_cache_min_dibujos;
  const bool parcial = hot_.enlace_parcial != 0;
  const DkCmdBuf cmd = nucleo_.comandos();
  const ChunkFloatWrite* const fw_all = slot.float_writes.data();
  const ChunkVtxBinding* const vtx_all = slot.vtx_bindings.data();
  const DkResHandle* const tex_all = slot.tex_handles.data();
  const DkVtxAttribState* const ma_all = slot.masked_attribs_pool.data();
  if (REXCVAR_GET(fh1_dk_chunk_replay_cmds) && !captura_cmdbuf_) [[unlikely]] {
    DkCmdBufMaker maker;
    dkCmdBufMakerDefaults(&maker, nucleo_.dispositivo());
    captura_cmdbuf_ = dkCmdBufCreate(&maker);
  }
  const bool usar_replay_cmds = REXCVAR_GET(fh1_dk_chunk_replay_cmds) && captura_cmdbuf_ != nullptr;

  // Lazy command capture on first replay hit (strictly using dedicated scratch captura_cmdbuf_,
  // NEVER nucleo_.comandos(), because dkCmdBufBeginCaptureCmds calls CmdBuf::clear()).
  if (usar_replay_cmds && !slot.cmd_capture_done) [[unlikely]] {
    uint32_t scratch[512];
    slot.captured_cmd_words.clear();
    const CompiledDraw* prev_cap = nullptr;
    for (CompiledDraw& cd : slot.draws) {
      if (cd.flags & kCDSkipped) continue;
      const uint16_t cdf = cd.flags;
      const ChunkVtxBinding* const cv = vtx_all + cd.vtx_begin;
      if (!prev_cap) {
        // Draw 0: capture vtx + idx + draw only (state/textures depend on caller entry state).
        dkCmdBufBeginCaptureCmds(captura_cmdbuf_, scratch, 512);
        for (uint32_t b = 0; b < cd.vtx_count; ++b) {
          dkCmdBufBindVtxBuffers(captura_cmdbuf_, b, &cv[b].buf, 1);
        }
        if (cdf & kCDConIndices) {
          dkCmdBufBindIdxBuffer(captura_cmdbuf_, DkIdxFormat(cd.idx_fmt), cd.idx_gpu);
        }
        if (cdf & kCDConIndices) {
          dkCmdBufDrawIndexed(captura_cmdbuf_, cd.primitiva, cd.n_indices, 1, 0, -int32_t(cd.vmin), 0);
        } else {
          dkCmdBufDraw(captura_cmdbuf_, cd.primitiva, cd.cuenta, 1, 0, 0);
        }
        const uint32_t n = dkCmdBufEndCaptureCmds(captura_cmdbuf_);
        if (n > 0 && n < 512) {
          cd.cap_begin = uint32_t(slot.captured_cmd_words.size());
          cd.cap_words = uint16_t(n);
          cd.cap_mode = 1;
          slot.captured_cmd_words.insert(slot.captured_cmd_words.end(), scratch, scratch + n);
        }
      } else {
        // Draw i > 0: capture full delta from prev_cap (excluding BindTextures if either has resolved textures).
        const CompiledDraw& pc = *prev_cap;
        const bool skip_tex = (cdf & kCDTieneResuelta) || (pc.flags & kCDTieneResuelta);
        dkCmdBufBeginCaptureCmds(captura_cmdbuf_, scratch, 512);
        if (cd.vs != pc.vs || cd.fs != pc.fs) {
          if (parcial && pc.vs && pc.fs) {
            if (cd.vs != pc.vs && cd.fs != pc.fs) {
              const DkShader* sh[2] = {cd.vs, cd.fs};
              dkCmdBufBindShaders(captura_cmdbuf_, DkStageFlag_Vertex | DkStageFlag_Fragment, sh, 2);
            } else if (cd.vs != pc.vs) {
              dkCmdBufBindShaders(captura_cmdbuf_, DkStageFlag_Vertex, &cd.vs, 1);
            } else {
              dkCmdBufBindShaders(captura_cmdbuf_, DkStageFlag_Fragment, &cd.fs, 1);
            }
          } else {
            const DkShader* sh[2] = {cd.vs, cd.fs};
            dkCmdBufBindShaders(captura_cmdbuf_, DkStageFlag_GraphicsMask, sh, 2);
          }
        }
        if (cd.raw_raster != pc.raw_raster && !Iguales(cd.raster, pc.raster)) {
          dkCmdBufBindRasterizerState(captura_cmdbuf_, &cd.raster);
        }
        if (cd.raw_color_mask != pc.raw_color_mask ||
            cd.raw_mezclas[0] != pc.raw_mezclas[0] || cd.raw_mezclas[1] != pc.raw_mezclas[1] ||
            cd.raw_mezclas[2] != pc.raw_mezclas[2] || cd.raw_mezclas[3] != pc.raw_mezclas[3]) {
          if (!Iguales(cd.color, pc.color)) dkCmdBufBindColorState(captura_cmdbuf_, &cd.color);
          if (!Iguales(cd.mascaras, pc.mascaras)) dkCmdBufBindColorWriteState(captura_cmdbuf_, &cd.mascaras);
          for (uint32_t i = 0; i < cd.n_colores; ++i) {
            if (((cd.color.blendEnableMask >> i) & 0x1u) &&
                (!((pc.color.blendEnableMask >> i) & 0x1u) || !Iguales(cd.mezclas[i], pc.mezclas[i]))) {
              dkCmdBufBindBlendState(captura_cmdbuf_, i, &cd.mezclas[i]);
            }
          }
        }
        const bool pc_stencil_on = (pc.flags & kCDConZ) && pc.profundidad.stencilTestEnable;
        if (cd.raw_ds_flags != pc.raw_ds_flags || cd.raw_ds_ctrl != pc.raw_ds_ctrl) {
          if ((cdf & kCDConZ) && cd.profundidad.stencilTestEnable &&
              (!pc_stencil_on || cd.stencil[0] != pc.stencil[0] || cd.stencil[1] != pc.stencil[1])) {
            if (cd.stencil[0] == cd.stencil[1]) {
              dkCmdBufSetStencil(captura_cmdbuf_, DkFace_FrontAndBack, uint8_t(cd.stencil[0] >> 16),
                                 uint8_t(cd.stencil[0]), uint8_t(cd.stencil[0] >> 8));
            } else {
              dkCmdBufSetStencil(captura_cmdbuf_, DkFace_Front, uint8_t(cd.stencil[0] >> 16),
                                 uint8_t(cd.stencil[0]), uint8_t(cd.stencil[0] >> 8));
              dkCmdBufSetStencil(captura_cmdbuf_, DkFace_Back, uint8_t(cd.stencil[1] >> 16),
                                 uint8_t(cd.stencil[1]), uint8_t(cd.stencil[1] >> 8));
            }
          }
          if (!Iguales(cd.profundidad, pc.profundidad)) {
            dkCmdBufBindDepthStencilState(captura_cmdbuf_, &cd.profundidad);
          }
        } else if ((cdf & kCDConZ) && cd.profundidad.stencilTestEnable &&
                   (!pc_stencil_on || cd.stencil[0] != pc.stencil[0] || cd.stencil[1] != pc.stencil[1])) {
          if (cd.stencil[0] == cd.stencil[1]) {
            dkCmdBufSetStencil(captura_cmdbuf_, DkFace_FrontAndBack, uint8_t(cd.stencil[0] >> 16),
                               uint8_t(cd.stencil[0]), uint8_t(cd.stencil[0] >> 8));
          } else {
            dkCmdBufSetStencil(captura_cmdbuf_, DkFace_Front, uint8_t(cd.stencil[0] >> 16),
                               uint8_t(cd.stencil[0]), uint8_t(cd.stencil[0] >> 8));
            dkCmdBufSetStencil(captura_cmdbuf_, DkFace_Back, uint8_t(cd.stencil[1] >> 16),
                               uint8_t(cd.stencil[1]), uint8_t(cd.stencil[1] >> 8));
          }
        }
        if ((cd.raw_mezcla_constante[0] != pc.raw_mezcla_constante[0] ||
             cd.raw_mezcla_constante[1] != pc.raw_mezcla_constante[1] ||
             cd.raw_mezcla_constante[2] != pc.raw_mezcla_constante[2] ||
             cd.raw_mezcla_constante[3] != pc.raw_mezcla_constante[3]) &&
            !RegistroIgual16(reinterpret_cast<const uint32_t*>(cd.mezcla_constante),
                             reinterpret_cast<const uint32_t*>(pc.mezcla_constante))) {
          dkCmdBufSetBlendConst(captura_cmdbuf_, cd.mezcla_constante[0], cd.mezcla_constante[1],
                                cd.mezcla_constante[2], cd.mezcla_constante[3]);
        }
        if (cdf & kCDConSesgo) {
          uint64_t sb = 0, pb = 0;
          std::memcpy(&sb, cd.sesgo, 8);
          std::memcpy(&pb, pc.sesgo, 8);
          if (!(pc.flags & kCDConSesgo) || sb != pb) {
            dkCmdBufSetDepthBias(captura_cmdbuf_, cd.sesgo[0], 0.0f, cd.sesgo[1]);
          }
        }
        if (((cdf & kCDReinicio) != 0) != ((pc.flags & kCDReinicio) != 0)) {
          dkCmdBufSetPrimitiveRestart(captura_cmdbuf_, (cdf & kCDReinicio) != 0, 0xFFFFFFFFu);
        }
        if (slot.writes_encuadre && std::memcmp(cd.raw_viewport, pc.raw_viewport, sizeof(cd.raw_viewport)) != 0) {
          if (std::memcmp(cd.viewport, pc.viewport, sizeof(cd.viewport)) != 0) {
            const DkViewport v = {cd.viewport[0], cd.viewport[1], cd.viewport[2],
                                  cd.viewport[3], cd.viewport[4], cd.viewport[5]};
            dkCmdBufSetViewports(captura_cmdbuf_, 0, &v, 1);
          }
          if (((cdf & kCDVolteado) != 0) != ((pc.flags & kCDVolteado) != 0)) {
            const DkViewportSwizzle sw = {DkSwizzle_PositiveX,
                                          (cdf & kCDVolteado) ? DkSwizzle_NegativeY : DkSwizzle_PositiveY,
                                          DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
            dkCmdBufSetViewportSwizzles(captura_cmdbuf_, 0, &sw, 1);
          }
        }
        if (!RegistroIgual16(reinterpret_cast<const uint32_t*>(&cd.tijera),
                             reinterpret_cast<const uint32_t*>(&pc.tijera))) {
          dkCmdBufSetScissors(captura_cmdbuf_, 0, &cd.tijera, 1);
        }
        if (cd.entrada != pc.entrada || cd.eff_inputs != pc.eff_inputs) {
          if (cd.eff_inputs != pc.eff_inputs || cd.entrada->id_atributos != pc.entrada->id_atributos) {
            const DkVtxAttribState* ap = cd.drop_mask ? (ma_all + cd.masked_attrib_begin) : cd.entrada->atributos.data();
            dkCmdBufBindVtxAttribState(captura_cmdbuf_, ap, cd.entrada->n_atributos);
          }
          if (cd.entrada->id_bufers != pc.entrada->id_bufers) {
            dkCmdBufBindVtxBufferState(captura_cmdbuf_, cd.entrada->estado_bufers.data(),
                                       uint32_t(cd.entrada->enlaces.size()));
          }
        }
        if (!skip_tex && cd.tex_count) {
          if (!(cd.tp_ps_version && cd.tp_ps_version == pc.tp_ps_version)) {
            const DkResHandle* const ct = tex_all + cd.tex_begin;
            const DkResHandle* const pt = tex_all + pc.tex_begin;
            uint32_t primera = 0;
            const uint32_t conocidas = std::min<uint32_t>(cd.tex_count, pc.tex_count);
            while (primera < conocidas && ct[primera] == pt[primera]) ++primera;
            if (primera < cd.tex_count) {
              uint32_t fin = cd.tex_count;
              if (parcial) {
                while (fin > primera && fin <= conocidas && ct[fin - 1] == pt[fin - 1]) --fin;
              } else {
                primera = 0;
              }
              dkCmdBufBindTextures(captura_cmdbuf_, DkStage_Fragment, primera, ct + primera, fin - primera);
            }
          }
        }
        const ChunkVtxBinding* const pv = vtx_all + pc.vtx_begin;
        for (uint32_t b = 0; b < cd.vtx_count; ++b) {
          if (b < pc.vtx_count && pv[b].buf.addr == cv[b].buf.addr && pv[b].buf.size == cv[b].buf.size) {
            continue;
          }
          dkCmdBufBindVtxBuffers(captura_cmdbuf_, b, &cv[b].buf, 1);
        }
        if ((cdf & kCDConIndices) && (!(pc.flags & kCDConIndices) || pc.idx_gpu != cd.idx_gpu || pc.idx_fmt != cd.idx_fmt)) {
          dkCmdBufBindIdxBuffer(captura_cmdbuf_, DkIdxFormat(cd.idx_fmt), cd.idx_gpu);
        }
        if (cdf & kCDConIndices) {
          dkCmdBufDrawIndexed(captura_cmdbuf_, cd.primitiva, cd.n_indices, 1, 0, -int32_t(cd.vmin), 0);
        } else {
          dkCmdBufDraw(captura_cmdbuf_, cd.primitiva, cd.cuenta, 1, 0, 0);
        }
        const uint32_t n = dkCmdBufEndCaptureCmds(captura_cmdbuf_);
        if (n > 0 && n < 512) {
          cd.cap_begin = uint32_t(slot.captured_cmd_words.size());
          cd.cap_words = uint16_t(n);
          cd.cap_mode = skip_tex ? 0 : 2;
          if (!skip_tex) {
            slot.captured_cmd_words.insert(slot.captured_cmd_words.end(), scratch, scratch + n);
          }
        }
      }
      prev_cap = &cd;
    }
    slot.cmd_capture_done = true;
  }

  const uint32_t* const cap_words = slot.captured_cmd_words.data();
  uint32_t n_emitted = 0;
  uint32_t d_idx = 0;

  for (const CompiledDraw& d : slot.draws) {
    const bool is_first_draw = (d_idx++ == 0);
    for (uint32_t fi = d.fw_begin; fi < d.fw_end; ++fi) {
      ApplyChunkFloatWrite(ctx.regs, cp, slice, fw_all[fi]);
    }
    const uint16_t df = d.flags;
    if (df & kCDSkipped) {
      continue;
    }
    if (slot.tiene_resuelta) {
      AntesDe3D(nullptr, 0, d.tex_count ? (tex_all + d.tex_begin) : nullptr, d.tex_count, nullptr, 0);
    }
    if (pase_admite_tiled_cache_ && !tiled_cache_activo_ &&
        (min_dibujos_tc <= 1 || dibujos_en_pase_ + 1 >= uint32_t(min_dibujos_tc))) {
      ActivarTiledCache();
    }
    const uint8_t d_cap_mode = (usar_replay_cmds && d.cap_words) ? d.cap_mode : 0;
    const DkResHandle* const d_tex = tex_all + d.tex_begin;
    const ChunkVtxBinding* const d_vtx = vtx_all + d.vtx_begin;
    if (d_cap_mode != 2) {
    // 1. Shaders
    if (d.vs != g_.vs || d.fs != g_.ps || g_.gs != nullptr) {
      enlaces_vs_ += d.vs != g_.vs;
      enlaces_ps_ += d.fs != g_.ps;
      if (parcial && g_.valido && g_.vs && g_.ps && g_.gs == nullptr) {
        if (d.vs != g_.vs && d.fs != g_.ps) {
          const DkShader* sh[2] = {d.vs, d.fs};
          dkCmdBufBindShaders(cmd, DkStageFlag_Vertex | DkStageFlag_Fragment, sh, 2);
        } else if (d.vs != g_.vs) {
          dkCmdBufBindShaders(cmd, DkStageFlag_Vertex, &d.vs, 1);
        } else {
          dkCmdBufBindShaders(cmd, DkStageFlag_Fragment, &d.fs, 1);
        }
      } else {
        const DkShader* sh[2] = {d.vs, d.fs};
        dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh, 2);
      }
      g_.vs_inputs_actual = d.vs_inputs_dibujo;
      g_.vs = d.vs;
      g_.ps = d.fs;
      g_.gs = nullptr;
    }
    // 2. Fixed state
    if (!g_.valido || d.raw_raster != g_.raw_raster) {
      if (!g_.valido || !Iguales(d.raster, g_.raster)) {
        dkCmdBufBindRasterizerState(cmd, &d.raster);
        g_.raster = d.raster;
      }
      g_.raw_raster = d.raw_raster;
    }
    if (!g_.valido || d.raw_color_mask != g_.raw_color_mask ||
        d.raw_mezclas[0] != g_.raw_mezclas[0] || d.raw_mezclas[1] != g_.raw_mezclas[1] ||
        d.raw_mezclas[2] != g_.raw_mezclas[2] || d.raw_mezclas[3] != g_.raw_mezclas[3]) {
      if (!g_.valido || !Iguales(d.color, g_.color)) {
        dkCmdBufBindColorState(cmd, &d.color);
        g_.color = d.color;
      }
      if (!g_.valido || !Iguales(d.mascaras, g_.mascaras)) {
        dkCmdBufBindColorWriteState(cmd, &d.mascaras);
        g_.mascaras = d.mascaras;
      }
      for (uint32_t i = 0; i < d.n_colores; ++i) {
        if ((d.color.blendEnableMask >> i) & 0x1u) {
          if (!g_.valido || !Iguales(d.mezclas[i], g_.mezclas[i])) {
            dkCmdBufBindBlendState(cmd, i, &d.mezclas[i]);
            g_.mezclas[i] = d.mezclas[i];
          }
        }
      }
      g_.raw_color_mask = d.raw_color_mask;
      std::memcpy(g_.raw_mezclas, d.raw_mezclas, sizeof(g_.raw_mezclas));
    }
    if (!g_.valido || d.raw_ds_flags != g_.raw_ds_flags || d.raw_ds_ctrl != g_.raw_ds_ctrl) {
      if ((df & kCDConZ) && d.profundidad.stencilTestEnable &&
          (!g_.valido || d.stencil[0] != g_.stencil[0] || d.stencil[1] != g_.stencil[1])) {
        if (d.stencil[0] == d.stencil[1]) {
          dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, uint8_t(d.stencil[0] >> 16), uint8_t(d.stencil[0]),
                             uint8_t(d.stencil[0] >> 8));
        } else {
          dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(d.stencil[0] >> 16), uint8_t(d.stencil[0]),
                             uint8_t(d.stencil[0] >> 8));
          dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(d.stencil[1] >> 16), uint8_t(d.stencil[1]),
                             uint8_t(d.stencil[1] >> 8));
        }
        g_.stencil[0] = d.stencil[0];
        g_.stencil[1] = d.stencil[1];
      }
      if (!g_.valido || !Iguales(d.profundidad, g_.profundidad)) {
        dkCmdBufBindDepthStencilState(cmd, &d.profundidad);
        g_.profundidad = d.profundidad;
      }
      g_.raw_ds_flags = d.raw_ds_flags;
      g_.raw_ds_ctrl = d.raw_ds_ctrl;
    } else if ((df & kCDConZ) && g_.profundidad.stencilTestEnable &&
               (d.stencil[0] != g_.stencil[0] || d.stencil[1] != g_.stencil[1])) {
      if (d.stencil[0] == d.stencil[1]) {
        dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, uint8_t(d.stencil[0] >> 16), uint8_t(d.stencil[0]),
                           uint8_t(d.stencil[0] >> 8));
      } else {
        dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(d.stencil[0] >> 16), uint8_t(d.stencil[0]),
                           uint8_t(d.stencil[0] >> 8));
        dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(d.stencil[1] >> 16), uint8_t(d.stencil[1]),
                           uint8_t(d.stencil[1] >> 8));
      }
      g_.stencil[0] = d.stencil[0];
      g_.stencil[1] = d.stencil[1];
    }
    if (!g_.valido || d.raw_mezcla_constante[0] != g_.raw_mezcla_constante[0] ||
        d.raw_mezcla_constante[1] != g_.raw_mezcla_constante[1] ||
        d.raw_mezcla_constante[2] != g_.raw_mezcla_constante[2] ||
        d.raw_mezcla_constante[3] != g_.raw_mezcla_constante[3]) {
      if (!g_.valido || !RegistroIgual16(reinterpret_cast<const uint32_t*>(d.mezcla_constante),
                                         reinterpret_cast<const uint32_t*>(g_.mezcla_constante))) {
        dkCmdBufSetBlendConst(cmd, d.mezcla_constante[0], d.mezcla_constante[1],
                              d.mezcla_constante[2], d.mezcla_constante[3]);
        std::memcpy(g_.mezcla_constante, d.mezcla_constante, sizeof(g_.mezcla_constante));
      }
      std::memcpy(g_.raw_mezcla_constante, d.raw_mezcla_constante, sizeof(g_.raw_mezcla_constante));
    }
    if (df & kCDConSesgo) {
      uint64_t sb = 0, gb = 0;
      std::memcpy(&sb, d.sesgo, 8);
      std::memcpy(&gb, g_.sesgo, 8);
      if (!g_.valido || !g_.sesgo_valido || sb != gb || g_.sesgo_clamp != 0.0f) {
        dkCmdBufSetDepthBias(cmd, d.sesgo[0], 0.0f, d.sesgo[1]);
        g_.sesgo[0] = d.sesgo[0];
        g_.sesgo[1] = d.sesgo[1];
        g_.sesgo_clamp = 0.0f;
        g_.sesgo_valido = true;
      }
    }
    const bool d_reinicio = (df & kCDReinicio) != 0;
    if (!g_.valido || d_reinicio != g_.reinicio) {
      dkCmdBufSetPrimitiveRestart(cmd, d_reinicio, 0xFFFFFFFFu);
      g_.reinicio = d_reinicio;
    }
    if (!g_.valido || ((is_first_draw || slot.writes_encuadre) &&
                       std::memcmp(d.raw_viewport, g_.raw_viewport, sizeof(d.raw_viewport)) != 0)) {
      if (!g_.valido || std::memcmp(d.viewport, g_.viewport, sizeof(d.viewport)) != 0) {
        const DkViewport v = {d.viewport[0], d.viewport[1], d.viewport[2],
                              d.viewport[3], d.viewport[4], d.viewport[5]};
        dkCmdBufSetViewports(cmd, 0, &v, 1);
        std::memcpy(g_.viewport, d.viewport, sizeof(g_.viewport));
      }
      const bool d_volteado = (df & kCDVolteado) != 0;
      if (!g_.valido || d_volteado != g_.volteado) {
        const DkViewportSwizzle sw = {DkSwizzle_PositiveX, d_volteado ? DkSwizzle_NegativeY : DkSwizzle_PositiveY,
                                      DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
        dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
        g_.volteado = d_volteado;
      }
      std::memcpy(g_.raw_viewport, d.raw_viewport, sizeof(g_.raw_viewport));
    }
    g_.viewport_pase_serie = g_.pase_serie;
    g_.viewport_primer_mosaico = (ctx.alto_destilado != 0 && tiling_override == 0);
    g_.viewport_alto_destilado = ctx.alto_destilado;
    g_.RefrescarEstadoFijo();
    if (!g_.valido || !RegistroIgual16(reinterpret_cast<const uint32_t*>(&d.tijera),
                                       reinterpret_cast<const uint32_t*>(&g_.tijera))) {
      dkCmdBufSetScissors(cmd, 0, &d.tijera, 1);
      g_.tijera = d.tijera;
    }
    // 3. Vertex input state
    if (!g_.valido || d.entrada != g_.entrada || d.eff_inputs != g_.vs_inputs_atributos) {
      const bool mismo_attrib =
          g_.valido && g_.entrada && d.eff_inputs == g_.vs_inputs_atributos &&
          d.entrada->id_atributos == g_.entrada->id_atributos;
      if (!mismo_attrib) {
        const DkVtxAttribState* ap = d.drop_mask ? (ma_all + d.masked_attrib_begin) : d.entrada->atributos.data();
        dkCmdBufBindVtxAttribState(cmd, ap, d.entrada->n_atributos);
      }
      const bool mismo_bufer =
          g_.valido && g_.entrada && d.entrada->id_bufers == g_.entrada->id_bufers;
      if (!mismo_bufer) {
        dkCmdBufBindVtxBufferState(cmd, d.entrada->estado_bufers.data(), uint32_t(d.entrada->enlaces.size()));
      }
      g_.entrada = d.entrada;
      g_.vs_inputs_atributos = d.eff_inputs;
    }
    // 4. Textures
    if (d.tex_count) {
      if (g_.valido && d.tp_ps_version && g_.texturas_ps_version == d.tp_ps_version) [[likely]] {
      } else {
        uint32_t primera = 0;
        if (g_.valido) {
          const uint32_t conocidas = std::min<uint32_t>(d.tex_count, g_.n_texturas);
          while (primera < conocidas && d_tex[primera] == g_.texturas[primera]) ++primera;
        }
        if (primera < d.tex_count) {
          uint32_t fin = d.tex_count;
          if (parcial && g_.valido) {
            const uint32_t conocidas = std::min<uint32_t>(d.tex_count, g_.n_texturas);
            while (fin > primera && fin <= conocidas && d_tex[fin - 1] == g_.texturas[fin - 1]) --fin;
          } else {
            primera = 0;
          }
          dkCmdBufBindTextures(cmd, DkStage_Fragment, primera, d_tex + primera, fin - primera);
          for (uint32_t k = primera; k < fin; ++k) g_.texturas[k] = d_tex[k];
          g_.n_texturas = g_.valido ? std::max<uint32_t>(g_.n_texturas, d.tex_count) : d.tex_count;
        }
        g_.texturas_ps_version = d.tp_ps_version;
      }
      ++texturas_reusadas_;
    } else if (!g_.valido) {
      g_.n_texturas = 0;
      g_.texturas_ps_version = 0;
    }
    g_.valido = true;
    if (d_cap_mode == 1) {
      for (uint32_t b = 0; b < d.vtx_count; ++b) {
        g_.vtx[b] = d_vtx[b].buf;
        g_.vtx_datos[b] = d_vtx[b].datos;
        g_.vtx_bytes[b] = d_vtx[b].bytes;
        g_.vtx_orden[b] = d_vtx[b].orden;
        g_.vtx_epoca[b] = geo_epoca;
        g_.vtx_mascara |= uint16_t(1u << b);
      }
      if (df & kCDConIndices) {
        g_.idx_dir = d.idx_gpu;
        g_.idx_fmt = d.idx_fmt;
      }
    } else {
      // 5. Vertex buffers (strictly numBuffers = 1 per deko3d 0.5.0 rule!)
      for (uint32_t b = 0; b < d.vtx_count; ++b) {
        if (((g_.vtx_mascara >> b) & 0x1u) && g_.vtx[b].addr == d_vtx[b].buf.addr &&
            g_.vtx[b].size == d_vtx[b].buf.size) {
          g_.vtx_datos[b] = d_vtx[b].datos;
          g_.vtx_bytes[b] = d_vtx[b].bytes;
          g_.vtx_orden[b] = d_vtx[b].orden;
          g_.vtx_epoca[b] = geo_epoca;
          continue;
        }
        dkCmdBufBindVtxBuffers(cmd, b, &d_vtx[b].buf, 1);
        g_.vtx[b] = d_vtx[b].buf;
        g_.vtx_datos[b] = d_vtx[b].datos;
        g_.vtx_bytes[b] = d_vtx[b].bytes;
        g_.vtx_orden[b] = d_vtx[b].orden;
        g_.vtx_epoca[b] = geo_epoca;
        g_.vtx_mascara |= uint16_t(1u << b);
      }
      // 6. Index buffer
      if (df & kCDConIndices) {
        if (g_.idx_dir != d.idx_gpu || g_.idx_fmt != d.idx_fmt) {
          dkCmdBufBindIdxBuffer(cmd, DkIdxFormat(d.idx_fmt), d.idx_gpu);
          g_.idx_dir = d.idx_gpu;
          g_.idx_fmt = d.idx_fmt;
        }
      }
    }
    } else {
      // d_cap_mode == 2: sync g_ metadata to match the captured delta emitted at step 10.
      g_.vs = d.vs;
      g_.ps = d.fs;
      g_.gs = nullptr;
      g_.vs_inputs_actual = d.vs_inputs_dibujo;
      g_.raster = d.raster;
      g_.raw_raster = d.raw_raster;
      g_.color = d.color;
      g_.mascaras = d.mascaras;
      for (uint32_t i = 0; i < d.n_colores; ++i) {
        if ((d.color.blendEnableMask >> i) & 0x1u) {
          g_.mezclas[i] = d.mezclas[i];
        }
      }
      g_.raw_color_mask = d.raw_color_mask;
      std::memcpy(g_.raw_mezclas, d.raw_mezclas, sizeof(g_.raw_mezclas));
      g_.profundidad = d.profundidad;
      g_.raw_ds_flags = d.raw_ds_flags;
      g_.raw_ds_ctrl = d.raw_ds_ctrl;
      if ((df & kCDConZ) && d.profundidad.stencilTestEnable) {
        g_.stencil[0] = d.stencil[0];
        g_.stencil[1] = d.stencil[1];
      }
      std::memcpy(g_.mezcla_constante, d.mezcla_constante, sizeof(g_.mezcla_constante));
      std::memcpy(g_.raw_mezcla_constante, d.raw_mezcla_constante, sizeof(g_.raw_mezcla_constante));
      if (df & kCDConSesgo) {
        g_.sesgo[0] = d.sesgo[0];
        g_.sesgo[1] = d.sesgo[1];
        g_.sesgo_clamp = 0.0f;
        g_.sesgo_valido = true;
      }
      g_.reinicio = (df & kCDReinicio) != 0;
      if (slot.writes_encuadre) {
        std::memcpy(g_.viewport, d.viewport, sizeof(g_.viewport));
        std::memcpy(g_.raw_viewport, d.raw_viewport, sizeof(g_.raw_viewport));
        g_.volteado = (df & kCDVolteado) != 0;
      }
      g_.viewport_pase_serie = g_.pase_serie;
      g_.viewport_primer_mosaico = (ctx.alto_destilado != 0 && tiling_override == 0);
      g_.viewport_alto_destilado = ctx.alto_destilado;
      g_.RefrescarEstadoFijo();
      g_.tijera = d.tijera;
      g_.entrada = d.entrada;
      g_.vs_inputs_atributos = d.eff_inputs;
      if (d.tex_count) {
        for (uint32_t k = 0; k < d.tex_count; ++k) g_.texturas[k] = d_tex[k];
        g_.n_texturas = std::max<uint32_t>(g_.n_texturas, d.tex_count);
        g_.texturas_ps_version = d.tp_ps_version;
        ++texturas_reusadas_;
      }
      for (uint32_t b = 0; b < d.vtx_count; ++b) {
        g_.vtx[b] = d_vtx[b].buf;
        g_.vtx_datos[b] = d_vtx[b].datos;
        g_.vtx_bytes[b] = d_vtx[b].bytes;
        g_.vtx_orden[b] = d_vtx[b].orden;
        g_.vtx_epoca[b] = geo_epoca;
        g_.vtx_mascara |= uint16_t(1u << b);
      }
      if (df & kCDConIndices) {
        g_.idx_dir = d.idx_gpu;
        g_.idx_fmt = d.idx_fmt;
      }
      g_.valido = true;
    }
    // 7. Constants (exact Dibujar literal overlay + EmpujarSucias parity)
    auto aplicar_literales_ubo = [&](DkGpuAddr bloque, uint32_t tam_bloque, uint32_t base_reg,
                                     const EntradaShader* nuevo, const EntradaShader*& lit_actual,
                                     std::array<uint64_t, 4>& lit_mask, uint64_t* pend, uint32_t* sombra) {
      if (lit_actual) {
        for (uint32_t w = 0; w < 4; ++w) {
          pend[w] |= lit_mask[w];
          lit_mask[w] = 0;
        }
      }
      lit_actual = nuevo;
      if (nuevo) {
        for (const EntradaShader::Literal& l : nuevo->literales) {
          if (l.registro >= base_reg && l.registro < base_reg + 1024u) {
            const uint32_t local = (l.registro - base_reg) >> 2;
            lit_mask[local >> 6] |= uint64_t(1) << (local & 63u);
            if (ActualizarRegistro16(l.valores, sombra + local * 4)) {
              dkCmdBufPushConstants(cmd, bloque, tam_bloque, local * 16, 16, l.valores);
              ++registros_empujados_;
              ++empujes_;
            }
          }
        }
      }
    };
    if (d.vs_lit != lit_vs_actual_) [[unlikely]] {
      aplicar_literales_ubo(bloque_vs_, kUboBytesVs, kRegConstantesVs, d.vs_lit, lit_vs_actual_, lit_vs_mask_, cp,
                            sombra_vs_.data());
    }
    if ((cp[0] | cp[1] | cp[2] | cp[3]) != 0) {
      registros_empujados_ +=
          EmpujarSucias(cmd, bloque_vs_, kUboBytesVs, ctx.regs + kRegConstantesVs, sombra_vs_.data(), cp,
                        d.vs_const_bytes / 16, d.lee_vs_const, (df & kCDVsConstDin) != 0,
                        lit_vs_actual_ ? lit_vs_mask_.data() : nullptr, empujes_);
    }
    if (df & kCDHasPs) {
      if (d.ps_lit != lit_ps_actual_) [[unlikely]] {
        aplicar_literales_ubo(bloque_ps_, kUboBytesPs, kRegConstantesPs, d.ps_lit, lit_ps_actual_, lit_ps_mask_,
                              cp + 4, sombra_ps_.data());
      }
      if ((cp[4] | cp[5] | cp[6] | cp[7]) != 0) {
        registros_empujados_ +=
            EmpujarSucias(cmd, bloque_ps_, kUboBytesPs, ctx.regs + kRegConstantesPs, sombra_ps_.data(), cp + 4,
                          d.ps_const_bytes / 16, d.lee_ps_const, (df & kCDPsConstDin) != 0,
                          lit_ps_actual_ ? lit_ps_mask_.data() : nullptr, empujes_);
      }
    }
    // 8. SharedConstants delta
    if (d.entrada != compartidas_entrada_previa_) {
      std::memcpy(&compartidas_[fh1::deko::kPalabraTablaEntradas], d.entrada->tabla_entradas.data(),
                  sizeof(d.entrada->tabla_entradas));
      compartidas_entrada_previa_ = d.entrada;
    }
    if (ventana_n_escritas_) {
      for (uint32_t i = 0; i < ventana_n_escritas_; ++i) {
        compartidas_[kPalabraRanurasFetch + ventana_ranuras_escritas_[i]] = 0;
      }
      ventana_n_escritas_ = 0;
    }
    if (compartidas_atados_previos_) {
      std::memset(&compartidas_[kPalabraAtados], 0, 64 * sizeof(uint32_t));
      compartidas_atados_previos_ = nullptr;
    }
    if (compartidas_puntos_escritos_) {
      std::memset(&compartidas_[kPalabraPuntos], 0, 4 * sizeof(uint32_t));
      compartidas_puntos_escritos_ = false;
      compartidas_sucias_ |= kCompSucioPuntos;
    }
    if ((is_first_draw || slot.writes_bool) &&
        std::memcmp(&compartidas_[kPalabraBooleanos], d.bool_words, sizeof(d.bool_words)) != 0) {
      std::memcpy(&compartidas_[kPalabraBooleanos], d.bool_words, sizeof(d.bool_words));
      compartidas_sucias_ |= kCompSucioRango512;
    }
    if (compartidas_[kPalabraUmbralAlfa] != d.alfa_ref_bits || compartidas_[kPalabraFuncionAlfa] != d.alfa_fn) {
      compartidas_[kPalabraUmbralAlfa] = d.alfa_ref_bits;
      compartidas_[kPalabraFuncionAlfa] = d.alfa_fn;
      compartidas_alfa_ref_raw_ = d.raw_alfa_ref;
      compartidas_color_ctrl_raw_ = d.raw_color_ctrl;
      compartidas_alfa_valido_ = true;
      compartidas_sucias_ |= kCompSucioRango512;
    }
    const uint32_t d_pantalla = (df & kCDRenutPantalla) ? 1u : 0u;
    if ((is_first_draw || slot.writes_encuadre) &&
        (compartidas_[kPalabraPantalla] != d_pantalla ||
         std::memcmp(&compartidas_[kPalabraDesplazamientoPantalla], d.renut_despl, 8) != 0 ||
         std::memcmp(&compartidas_[kPalabraEscalaPantalla], d.renut_escala, 8) != 0 ||
         std::memcmp(&compartidas_[kPalabraTamanoViewport], d.renut_tamano, 8) != 0 ||
         std::memcmp(&compartidas_[kPalabraEscalaResolucion], &pase_escala_, 4) != 0)) {
      std::memcpy(&compartidas_[kPalabraDesplazamientoPantalla], d.renut_despl, 8);
      std::memcpy(&compartidas_[kPalabraEscalaPantalla], d.renut_escala, 8);
      compartidas_[kPalabraPantalla] = d_pantalla;
      std::memcpy(&compartidas_[kPalabraTamanoViewport], d.renut_tamano, 8);
      std::memcpy(&compartidas_[kPalabraEscalaResolucion], &pase_escala_, 4);
      compartidas_sucias_ |= kCompSucioRango512 | kCompSucioRango960 | kCompSucioRango1328;
    }
    if (compartidas_[kPalabraTeselado + 3] != d.vmin) {
      compartidas_[kPalabraTeselado + 3] = d.vmin;
      compartidas_sucias_ |= kCompSucioVmin;
    }
    if (compartidas_[kPalabraBytesFetch] != 0) {
      compartidas_[kPalabraBytesFetch] = 0;
      compartidas_sucias_ |= kCompSucioRango960;
    }
    const bool ranuras_sucias = ventana_previa_;
    const bool atados_sucios = sombra_atados_previos_ != nullptr;
    const bool entrada_sucia = compartidas_entrada_previa_ != sombra_entrada_previa_;
    if (compartidas_sucias_ || ranuras_sucias || atados_sucios || entrada_sucia) {
      if (compartidas_sucias_ == kCompSucioVmin && !ranuras_sucias && !atados_sucios && !entrada_sucia) {
        ApplyChunkSharedSlice(compartidas_, sombra_compartidas_.data(), 1040, 16, cmd, bloque_compartidas_,
                              kBloqueCompartidas, empujes_, registros_empujados_);
      } else {
        registros_empujados_ += EmpujarCompartidas(cmd, bloque_compartidas_, kBloqueCompartidas, compartidas_,
                                                   sombra_compartidas_.data(), compartidas_sucias_ != 0,
                                                   ranuras_sucias, atados_sucios, false, entrada_sucia, empujes_);
      }
      compartidas_sucias_ = 0;
    }
    ventana_previa_ = false;
    sombra_atados_previos_ = nullptr;
    sombra_entrada_previa_ = compartidas_entrada_previa_;
    // 9. UBOs
    if (bloque_vs_ != g_.ubo[0]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 0, bloque_vs_, kUboBytesVs);
      g_.ubo[0] = bloque_vs_;
    }
    if ((df & kCDHasPs) && bloque_ps_ != g_.ubo[1]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, bloque_ps_, kUboBytesPs);
      g_.ubo[1] = bloque_ps_;
    }
    if (bloque_compartidas_ != g_.ubo[2]) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Vertex, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo[2] = bloque_compartidas_;
    }
    if ((df & kCDHasPs) && bloque_compartidas_ != g_.ubo_compartidas_fs) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo_compartidas_fs = bloque_compartidas_;
    }
    // 10. Draw (or single pushbuffer memcpy via dkCmdBufReplayCmds when captured)
    if (d_cap_mode != 0) {
      dkCmdBufReplayCmds(cmd, cap_words + d.cap_begin, d.cap_words);
      ++chunk_stats_.replay_cmds_draws;
    } else if (df & kCDConIndices) {
      dkCmdBufDrawIndexed(cmd, d.primitiva, d.n_indices, 1, 0, -int32_t(d.vmin), 0);
    } else {
      dkCmdBufDraw(cmd, d.primitiva, d.cuenta, 1, 0, 0);
    }
    if ((df & kCDTieneResuelta) && d.tex_count) {
      RegistrarLecturasPeligros(d_tex, d.tex_count);
    }
    ++dibujos_en_pase_;
    ++dibujados_;
    ++n_emitted;
  }

  // Trailing float writes after the last draw in the slice
  for (uint32_t fi = slot.tail_fw_begin; fi < slot.tail_fw_end; ++fi) {
    ApplyChunkFloatWrite(ctx.regs, cp, slice, fw_all[fi]);
  }
  // Exit state regs into register_file_
  for (const ChunkStateReg& sr : slot.end_state_regs) {
    ctx.regs[sr.reg] = sr.value;
  }
  if (n_emitted) {
    ++copia_epoca_;
    const bool registrar_escrituras =
        peligros_pase_escrito_barrera_ != peligros_.EpocaBarrera() ||
        peligros_pase_escrito_serie_ != g_.pase_serie;
    for (ImagenDk* destino : imagenes_pase_) {
      if (destino) {
        Escribio(*destino);
        if (registrar_escrituras) {
          peligros_.RegistrarEscrituraNoCopia(destino->serie);
        }
      }
    }
    if (registrar_escrituras && !peligros_.Desbordado()) {
      peligros_pase_escrito_barrera_ = peligros_.EpocaBarrera();
      peligros_pase_escrito_serie_ = g_.pase_serie;
    }
    dibujos_desde_envio_ += n_emitted;
    if (cada_trabajo > 0) {
      dibujos_trabajo_ += n_emitted;
    }
  }
  // Conservative exit cache invalidation for the next non-chunk Dibujar
  estado_sucio_pendiente_ |= slot.end_estado_sucio_mask;
  if (slot.end_estado_sucio_mask & (kEstadoSucioMezcla | kEstadoSucioAlfa)) {
    inv_cache_valido_ = false;
  }
  if (slot.end_estado_sucio_mask & kEstadoSucioDestinos) {
    rt_cache_valido_ = false;
  }
  if (slot.writes_bool) {
    compartidas_bool_gen_ = UINT64_MAX;
    ultimo_dvs_bool_gen_ = UINT64_MAX;
    ultimo_dps_bool_gen_ = UINT64_MAX;
    for (auto& m : dvs_mru_) {
      m.bool_gen = UINT64_MAX;
    }
    for (auto& m : dps_mru_) {
      m.bool_gen = UINT64_MAX;
    }
    cache_bool_vs_.valido = false;
    cache_bool_ps_.valido = false;
  }
  if (slot.writes_loop) {
    compartidas_bucles_generacion_ = UINT64_MAX;
    sombra_bucles_generacion_ = UINT64_MAX;
  }
  if (slot.writes_encuadre) {
    encuadre_generacion_ = UINT64_MAX;
    compartidas_encuadre_gen_ = UINT64_MAX;
  }
  ultimo_tp_ps_ = nullptr;
  previo_tp_ps_ = nullptr;
  g_.texturas_ps_version = 0;

  if (medir) [[unlikely]] {
    const uint64_t dt = deko::AhoraNs() - inicio_ns - (nucleo_.NsEsperandoValla() - espera_inicio_ns);
    ns_grabando_ += dt;
    dibujos_medidos_ += n_emitted;
    dibujos_medidos_cat_[std::min<uint32_t>(categoria_pase_, kGpuCategorias - 1)] += n_emitted;
  }

  ++chunk_stats_.hits;
  chunk_stats_.draws_replayed += n_emitted;
  out.hit = true;
  out.draws_executed = n_draws;
  out.loads_vs = slot.loads_vs;
  out.loads_ps = slot.loads_ps;
  out.end_vs = slot.end_vs;
  out.end_ps = slot.end_ps;
  out.writes_vs_const = slot.writes_vs_const;
  out.writes_ps_const = slot.writes_ps_const;
  out.writes_bool = slot.writes_bool;
  out.writes_loop = slot.writes_loop;
  out.writes_encuadre = slot.writes_encuadre;
  out.end_estado_sucio_mask = slot.end_estado_sucio_mask;
  out.end_fetch_sucias_mask = slot.end_fetch_sucias_mask;
  return out;
}

}  // namespace fh1::nativo
