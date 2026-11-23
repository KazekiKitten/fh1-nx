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
#include "fh1_nativo_shaders.h"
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
// Default: 6E099F7CC5089164, the spinning-tire blur's vertex shader (shaders_v16: tireRotation, tireDeformation): its
// draws made the black wedges under the AI cars (2026-11-17), so the wheels are not drawn while blurred. "" skips nothing.
REXCVAR_DEFINE_STRING(fh1_dk_saltar_vs, "6E099F7CC5089164", "FH1",
                      "deko3d: hashes de VS (hex, separados por comas) cuyos dibujos no se emiten; el primero de cada "
                      "uno vuelca al registro su primitiva, cuenta y constantes compartidas. Por defecto el de los "
                      "neumaticos girando borrosos (lineas negras bajo los coches de la IA); \"\" = ninguno")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

// The same settings as the Vulkan build's (fh1_nativo_dibujos.cpp): names, types and defaults.
REXCVAR_DEFINE_BOOL(fh1_nativo_inv_tamano_tex, true, "FH1",
                    "Renderizador nativo (18/09, build 164): los shaders toman 1/tamano de textura de las "
                    "constantes en vez de preguntarselo a la textura en cada muestreo con desplazamiento")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_alias_mascara, true, "FH1",
                    "FH1's depth clear at its light mask's EDRAM address also clears the mask to white, as on the Xenos. "
                    "false: the mask keeps its old contents (the night's blown-out lighting)");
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
                    "vsepi, fetchendian: the bound fetches' format words, the screen-space test, the byte order of the memory "
                    "fetches): the same values the shader would read at run time, with fewer instructions and registers (the "
                    "tessellation vertex shader E793A9827BEEFBA3 64,256 -> 38,400 bytes). The variant is compiled in the "
                    "background and the generic one draws meanwhile. Inert with a package made without those passes")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_booleanos_constantes, true, "FH1",
                    "The Xenos boolean constants a shader declares (specialization constants 1000-1255, default 2 = read at run "
                    "time) are given the draw's own bit, as sa2-nx's render/pipeline.cpp does: every `if (boolean)` and the code "
                    "it keeps alive fold away in uam (uam on 50 random pixel shaders: code -26 to -30 %, GPRs -5 to -9 %). A "
                    "race frame draws each pixel shader with one set of booleans. The variant is compiled in the background and "
                    "the generic one draws meanwhile; the same pixels")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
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
REXCVAR_DEFINE_BOOL(fh1_nativo_cielo_aplazado, true, "FH1",
                    "Renderizador nativo (22/09): aplazar el dibujo del cielo hasta despues de los opacos "
                    "del mismo pase, en vez de dibujarlo el primero sobre un Z-buffer vacio. Es un solo "
                    "dibujo opaco que prueba la profundidad y no la escribe, asi que la imagen es identica");
REXCVAR_DEFINE_BOOL(fh1_dk_constantes_sucias, true, "FH1",
                    "deko3d: with fh1_dk_constantes_por_diferencias, look only at the shader constants written since "
                    "the last draw (PeticionDibujo::constantes_sucias) instead of all of them after any write")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_constantes_por_diferencias, true, "FH1",
                    "deko3d: las constantes de los shaders se mandan por diferencias (solo los registros que cambiaron, "
                    "dentro de la lista de comandos) en vez de copiar el bloque entero en cada dibujo. false = copiar")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_nativo_sin_ps_sin_color, true, "FH1",
                    "Renderizador nativo (17/09, build 157): en los dibujos que no escriben ningun color, sin etapa de "
                    "fragmentos si el pixel shader no puede descartar pixeles");
// Defined in fh1_dk_destinos.cpp (the game hooks read them too).
REXCVAR_DECLARE(bool, fh1_sombras_sin_vegetacion);
REXCVAR_DECLARE(bool, fh1_dk_perfil_barrera);
REXCVAR_DECLARE(bool, fh1_dk_perfil_variantes);
REXCVAR_DECLARE(int32_t, fh1_dk_volcar_copia);  // fh1_dk_destinos.cpp
REXCVAR_DECLARE(std::string, fh1_dk_volcar_pases);  // fh1_dk_destinos.cpp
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
// change) outside the light's frustum. The scissor is cut to that frustum's screen rectangle.
constexpr uint64_t kHuellaFaroProyectado = 0x032DEA5937773AFFull;

// The light's frustum on screen, in guest window pixels (x0, y0, x1, y1), from the pixel shader's constants as the
// shader uses them: view = (z (ndc.x - c1.x) c0.x, z (ndc.y - c1.y) c0.y, z), z = c0.w / (c0.z - 1 + depth); light
// L = M view + t with rows c3 (x), c2 (y), c4 (z); lit only where L.z > c5.w, |L.x c5.y| <= L.z, |L.y c5.x| <= L.z
// (the cookie clamps to a black border) and |L| < 1 / c6.y (the ramp's last texel is 0). False: no safe rectangle
// (the frustum reaches behind the camera, or a constant is not as expected), the draw keeps its scissor.
bool RectanguloFaro(const uint32_t* r, float rect[4]) {
  auto c = [r](uint32_t n, uint32_t k) { return Flotante(r[kRegConstantesPs + n * 4 + k]); };
  const float c0x = c(0, 0), c0y = c(0, 1), c0z = c(0, 2), c0w = c(0, 3);
  const float rango = c(6, 1) > 0.0f ? 1.0f / c(6, 1) : 0.0f;
  const float cerca = std::max(c(5, 3), 0.0f);
  const float kx = c(5, 1), ky = c(5, 0);
  // z > 0 for every depth only with c0.w > 0 and c0.z >= 1; the other cases are not FH1's.
  if (!(c0w > 0.0f && c0z >= 1.0f && std::fabs(c0x) > 1e-6f && std::fabs(c0y) > 1e-6f && rango > cerca &&
        rango < 1e5f && std::fabs(kx) > 1e-6f && std::fabs(ky) > 1e-6f)) {
    return false;
  }
  // The light's matrix and its inverse.
  const float m[3][3] = {{c(3, 0), c(3, 1), c(3, 2)}, {c(2, 0), c(2, 1), c(2, 2)}, {c(4, 0), c(4, 1), c(4, 2)}};
  const float t[3] = {c(3, 3), c(2, 3), c(4, 3)};
  const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                    m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                    m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  if (!(std::fabs(det) > 1e-6f)) {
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
    return false;
  }
  const float sx = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XSCALE]), ox = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_XOFFSET]);
  const float sy = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]), oy = Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET]);
  float x0 = std::numeric_limits<float>::max(), y0 = x0, x1 = -x0, y1 = -x0;
  for (const float s : {cerca, rango}) {
    for (int i = 0; i < 4; ++i) {
      const float l[3] = {(i & 1 ? s : -s) * ax - t[0], (i & 2 ? s : -s) * ay - t[1], s - t[2]};
      const float v[3] = {inv[0][0] * l[0] + inv[0][1] * l[1] + inv[0][2] * l[2],
                          inv[1][0] * l[0] + inv[1][1] * l[1] + inv[1][2] * l[2],
                          inv[2][0] * l[0] + inv[2][1] * l[1] + inv[2][2] * l[2]};
      if (!(v[2] > 1e-3f)) {
        return false;  // a corner at or behind the camera: its projection is unbounded
      }
      const float nx = v[0] / (v[2] * c0x) + c(1, 0), ny = v[1] / (v[2] * c0y) + c(1, 1);
      const float wx = nx * sx + ox, wy = ny * sy + oy;
      x0 = std::min(x0, wx), x1 = std::max(x1, wx), y0 = std::min(y0, wy), y1 = std::max(y1, wy);
    }
  }
  if (!(x1 > x0) || !(y1 > y0) || !std::isfinite(x0 + x1 + y0 + y1)) {
    return false;
  }
  // Two pixels around it: the half-pixel centre and rounding.
  rect[0] = x0 - 2.0f, rect[1] = y0 - 2.0f, rect[2] = x1 + 2.0f, rect[3] = y1 + 2.0f;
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

// The 16-byte registers of [desde, hasta) (bytes) that differ from `sombra` are pushed into the block at `bloque` and
// copied to `sombra`; runs of changed registers go in one push. Returns the registers pushed.
uint32_t EmpujarDiferencias(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual,
                            uint32_t* sombra, uint32_t desde, uint32_t hasta, uint64_t& empujes) {
  auto iguales = [&](uint32_t r) {
    uint64_t a[2], b[2];
    std::memcpy(a, actual + r * 4, 16);
    std::memcpy(b, sombra + r * 4, 16);
    return a[0] == b[0] && a[1] == b[1];
  };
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
      if (vmaxvq_u8(d) != 0) {
        break;
      }
      r += 4;
    }
    if (r >= fin) {
      break;
    }
#endif
    if (iguales(r)) {
      ++r;
      continue;
    }
    uint32_t f = r + 1;
    while (f < fin && !iguales(f)) {
      ++f;
    }
    const uint32_t bytes = (f - r) * 16;
    dkCmdBufPushConstants(cmd, bloque, tam_bloque, r * 16, bytes, actual + r * 4);
    std::memcpy(sombra + r * 4, actual + r * 4, bytes);
    empujados += f - r;
    ++empujes;
    r = f;
  }
  return empujados;
}

// FH1-nx: the shared block's differences, compared only where Dibujar writes it: the rest of the block is never
// written (zero in the draw's copy and in the shadow alike), and scanning all 1,520 bytes every draw was the largest
// loop of Dibujar on the console (2026-10-29). The fetch window's words (the slots' offsets and the bound
// descriptions) are compared when this draw writes them or the previous one did (its words go back to zero).
// Every word Dibujar writes is checked against these ranges below (static_assert).
constexpr uint32_t kRangosCompartidas[][2] = {{512, 576}, {960, 976}, {1040, 1056}, {1312, 1344}, {1360, 1520}};
constexpr uint32_t kRangosVentana[][2] = {{576, 960}, {1056, 1312}};
constexpr bool EnRangos(uint32_t palabra, uint32_t palabras) {
  for (const auto& r : kRangosCompartidas) {
    if (palabra * 4 >= r[0] && (palabra + palabras) * 4 <= r[1]) return true;
  }
  for (const auto& r : kRangosVentana) {
    if (palabra * 4 >= r[0] && (palabra + palabras) * 4 <= r[1]) return true;
  }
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

uint32_t EmpujarCompartidas(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual, uint32_t* sombra,
                            bool ventana, uint64_t& empujes) {
  uint32_t empujados = 0;
  for (const auto& r : kRangosCompartidas) {
    empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, r[0], r[1], empujes);
  }
  for (const auto& r : kRangosVentana) {
    if (ventana) {
      empujados += EmpujarDiferencias(cmd, bloque, tam_bloque, actual, sombra, r[0], r[1], empujes);
    }
  }
  return empujados;
}

// FH1-nx: EmpujarDiferencias for the registers marked in `sucias` (one bit per 16-byte register of the block) below
// `registros`: each marked one that differs from `sombra` is pushed, runs together, and its mark cleared; the marks
// at `registros` and above stay for a later draw that reads them. The producer marks every write
// (PeticionDibujo::constantes_sucias), so the unmarked ones are as last pushed: after any write
// EmpujarDiferencias compared all the registers the shaders read (12 % of the ring thread, console profile).
uint32_t EmpujarSucias(DkCmdBuf cmd, DkGpuAddr bloque, uint32_t tam_bloque, const uint32_t* actual, uint32_t* sombra,
                       uint64_t* sucias, uint32_t registros, uint64_t& empujes) {
  uint32_t empujados = 0;
  uint32_t inicio = UINT32_MAX, fin = 0;  // the run being gathered: [inicio, fin)
  auto empujar = [&] {
    if (inicio != UINT32_MAX) {
      const uint32_t bytes = (fin - inicio) * 16;
      dkCmdBufPushConstants(cmd, bloque, tam_bloque, inicio * 16, bytes, actual + inicio * 4);
      std::memcpy(sombra + inicio * 4, actual + inicio * 4, bytes);
      empujados += fin - inicio;
      ++empujes;
      inicio = UINT32_MAX;
    }
  };
  for (uint32_t palabra = 0; palabra * 64 < registros; ++palabra) {
    uint64_t bits = sucias[palabra];
    if (palabra * 64 + 64 > registros) {
      bits &= (uint64_t(1) << (registros - palabra * 64)) - 1;
    }
    sucias[palabra] &= ~bits;
    while (bits) {
      const uint32_t r = palabra * 64 + uint32_t(__builtin_ctzll(bits));
      bits &= bits - 1;
      if (std::memcmp(actual + r * 4, sombra + r * 4, 16) == 0) {
        continue;
      }
      if (r != fin) {
        empujar();
      }
      if (inicio == UINT32_MAX) {
        inicio = r;
      }
      fin = r + 1;
    }
  }
  empujar();
  return empujados;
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
bool Iguales(const T& a, const T& b) {
  return std::memcmp(&a, &b, sizeof(T)) == 0;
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
  const uint64_t clave = ClaveEntrada(p);
  if (clave) {
    if (const std::unique_ptr<EntradaVerticesDk>* e = cache_entradas_.Buscar(clave, clave)) {
      entrada_actual_ = e->get();
      return entrada_actual_;
    }
    if (const auto it = entradas_.find(clave); it != entradas_.end()) {
      cache_entradas_.Poner(clave, clave, &it->second);
      entrada_actual_ = it->second.get();
      return entrada_actual_;
    }
  }
  auto entrada = std::make_unique<EntradaVerticesDk>();
  if (!CalcularEntrada(p, *entrada)) {
    entrada_actual_ = nullptr;
    return nullptr;
  }
  entrada_actual_ = entrada.get();
  if (clave && entradas_.size() < 4096) {
    entradas_.emplace(clave, std::move(entrada));
  } else {
    // Without a key it is kept anyway (the pointer must stay valid while it is the current one).
    entradas_.emplace(uint64_t(uintptr_t(entrada_actual_)) | (uint64_t(1) << 63), std::move(entrada));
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
      static const bool por_tabla = REXCVAR_GET(fh1_dk_tabla_entradas);
      tamano = DkVtxAttribSize_1x32;
      tipo = por_tabla ? DkVtxAttribType_Float : DkVtxAttribType_Uint;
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
  if (!((r[gr::XE_GPU_REG_PA_CL_CLIP_CNTL] >> 19) & 0x1)) {
    Avisar(14, "OpenGL clip space (dx_clip_space_def = 0): Z not adjusted");
  }
  viewport[4] = std::clamp(centro_z, 0.0f, 1.0f);
  viewport[5] = std::clamp(centro_z + escala_z, 0.0f, 1.0f);
  // Guest pixels; the pass is pase_escala_ times that.
  const float ancho_guest = float(g_.pase_ancho) / pase_escala_, alto_guest = float(g_.pase_alto) / pase_escala_;
  renut = EncuadreRenut{};
  renut.pantalla = (vte & 0x0F) != 0x0F || !(escala_x > 0.0f) || !(escala_y < 0.0f);
  if (!renut.pantalla) {
    // SetViewport's rectangle back from its scale and offset.
    viewport[0] = centro_x + centro_pixel - escala_x;
    // FH1-nx: Direct3D's clip space (+y up) as it is (the shaders are built without a y flip): the rectangle's top is
    // at the offset minus the scale and its height is twice the scale, negative for the usual negative YSCALE, which
    // the emission makes a positive height with clip-space y negated. With the height positive, deko3d (origin upper
    // left) drew FH1's scene upside down; screen-space draws (the HUD) map pixels themselves and were right.
    static const int32_t voltear_y = REXCVAR_GET(fh1_dk_voltear_y);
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

bool RenderDk::EmpezarPase(const uint64_t claves[5], uint32_t pitch) {
  EmitirCieloPendiente();  // the deferred sky belongs to the pass that ends here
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
  for (ImagenDk* imagen : imagenes) {
    if (imagen) {
      AntesDeCambiarDestino(imagen);  // the front buffer still painted from it gets its copy first
      RestaurarContenido(*imagen, false);
    }
  }
  MarcarPasoBarrera(14);
  AntesDe3D();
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
    g_.valido = false;  // the scissor is the clear's: this draw emits all of its state again
    g_.vtx_mascara = 0;
  }
  imagenes_pase_ = imagenes;
  // A new pass for the deferred sky's "first draw of the pass" only when the targets change, not when the same ones
  // are bound again after a copy.
  if (borrar_z || std::memcmp(claves_pase_previo_, claves, sizeof(claves_pase_previo_)) != 0) {
    std::copy(claves, claves + 5, claves_pase_previo_);
    dibujos_en_pase_ = 0;
  }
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
  cielo_pendiente_ = false;
  ++cielo_emitidos_;
  const CieloDk& c = cielo_;
  const Grabado& e = c.estado;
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
  for (uint32_t b = 0; b < c.n_bufers; ++b) {
    dkCmdBufBindVtxBuffers(cmd, b, &c.bufers[b], 1);  // one per call (deko3d 0.5.0, see Dibujar)
  }
  if (c.con_indices) {
    dkCmdBufBindIdxBuffer(cmd, c.indices_de_16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32, c.indices);
    dkCmdBufDrawIndexed(cmd, c.primitiva, c.n_indices, 1, 0, -int32_t(c.vmin), 0);
  } else {
    dkCmdBufDraw(cmd, c.primitiva, c.cuenta, 1, 0, 0);
  }
  ++dibujos_en_pase_;
  // The next draw emits all of its own state again; the pass stays bound. What it compares without g_.valido (the
  // shaders and the uniform buffers) is what the sky left bound.
  g_.valido = false;
  g_.vtx_mascara = 0;
  g_.vs = e.vs;
  g_.ps = e.ps;
  std::copy(std::begin(e.ubo), std::end(e.ubo), std::begin(g_.ubo));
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
  const uint64_t hash_info = CacheDirecta<const EntradaShader*, InfoShader>::HashDe(uint64_t(uintptr_t(&entrada)));
  InfoShader* encontrada = cache_info_.Buscar(&entrada, hash_info);
  if (!encontrada) {
    encontrada = &info_shaders_[&entrada];
    cache_info_.Poner(&entrada, hash_info, encontrada);
  }
  InfoShader& info = *encontrada;
  if (!info.listo) {
    info.listo = true;
    // FH1-nx: the container's hash is the package's key (tools/fh1_shader_library.py).
    if (const fh1::deko::PaqueteGlsl::Entrada* e = paquete_.Buscar(entrada.shader->huella)) {
      info.glsl = paquete_.Glsl(*e);
    }
    if (info.glsl.empty() || !fh1::deko::LeerUso(info.glsl, info.uso)) {
      REXLOG_ERROR("[deko3d] {} {:016X}: no GLSL in the package", entrada.vertices ? "VS" : "PS",
                   entrada.shader->huella);
      info.glsl.clear();
    } else {
      info.declaradas = fh1::deko::ConstantesDeclaradas(info.glsl);
    }
  }
  return info;
}

// Points (1), lines (2, 3), rectangles (8) and quads (12) are not polygons: always front-facing, so the back-face stencil is
// not theirs (xenia's IsPrimitivePolygonal). Used by the stencil state and by the no-op stencil test.
static constexpr bool EsPoligono(uint32_t tipo) { return tipo != 1 && tipo != 2 && tipo != 3 && tipo != 8 && tipo != 12; }

// FH1-nx (2026-11-23): the Xenos booleans (ids 1000 + n, n the boolean's index, VS 0-127 and PS 128-255) a shader declares, each
// with the draw's own bit from the shared block's boolean words (BOOL_BIT(n): word n / 32, bit n % 32); appended to `valores`
// from `n` (at most `maximo` of them: the others stay 2, read at run time). Returns the new count.
static size_t AnadirBooleanos(std::span<const fh1::deko::ConstanteEspecializacion> declaradas, const uint32_t* compartidas,
                              fh1::deko::ConstanteEspecializacion* valores, size_t n, size_t maximo) {
  size_t puestos = 0;
  for (const fh1::deko::ConstanteEspecializacion& d : declaradas) {
    if (d.id >= 1000 && d.id <= 1255 && puestos < maximo) {
      const uint32_t b = d.id - 1000;
      valores[n++] = {d.id, (compartidas[kPalabraBooleanos + (b >> 5)] >> (b & 31)) & 1u};
      ++puestos;
    }
  }
  return n;
}

// The same shader, constants and inputs' key as the previous call of its kind (a vertex or a pixel shader, specialised or
// generic): the answer is the last one (it was 4.8 % of the recorder's samples with InfoDe's 2.2 %: draws of one material
// repeat them). Only a shader that was found is kept; the DkShaders never move or go (cargados_ is never erased).
const DkShader* RenderDk::ShaderDe(const EntradaShader& entrada,
                                   std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                   const EntradaVerticesDk* entrada_vs, bool especulativa) {
  UltimaBusquedaShader& u = ultima_busqueda_[(entrada.vertices ? 0 : 2) + (especulativa ? 1 : 0)];
  const uint64_t clave_entradas = entrada_vs ? entrada_vs->clave_entradas : 0;
  if (u.resultado && u.entrada == &entrada && u.n == valores.size() && u.clave_entradas == clave_entradas &&
      std::memcmp(u.valores.data(), valores.data(), valores.size_bytes()) == 0) {
    return u.resultado;
  }
  const DkShader* encontrado = ShaderDeLento(entrada, valores, entrada_vs, especulativa);
  if (encontrado && valores.size() <= u.valores.size()) {
    u.entrada = &entrada;
    u.n = uint32_t(valores.size());
    u.clave_entradas = clave_entradas;
    std::memcpy(u.valores.data(), valores.data(), valores.size_bytes());
    u.resultado = encontrado;
  }
  return encontrado;
}

const DkShader* RenderDk::ShaderDeLento(const EntradaShader& entrada,
                                        std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                        const EntradaVerticesDk* entrada_vs, bool especulativa) {
  InfoShader& info = InfoDe(entrada);
  if (info.glsl.empty()) {
    return nullptr;
  }
  // The variant is decided by the declared constants whose value differs from the default (what Variante writes);
  // a vertex shader's inputs are rebuilt from a table, the same text for any declaration, or with
  // fh1_dk_tabla_entradas = false by the inputs it rebuilds in its text.
  static const bool por_tabla = REXCVAR_GET(fh1_dk_tabla_entradas);
  const bool fijas = !por_tabla && entrada.vertices && entrada_vs && entrada_vs->clave_entradas;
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
  if (entrada.vertices && (por_tabla || fijas)) {
    std::string error;
    texto = por_tabla ? fh1::deko::RemapearEntradas(texto, &error)
                      : fh1::deko::RemapearEntradasFijas(texto, entrada_vs->entradas_vs, &error);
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
  static const bool en_fondo = REXCVAR_GET(fh1_dk_compilar_en_fondo);
  if (en_fondo) {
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
                          !especulativa);  // a generic shader is what a draw cannot do without: no rest for the thread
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

// ---- The draw

bool RenderDk::Dibujar(const PeticionDibujo& p) {
  const uint32_t* r = p.registros;
  if (!r || !p.vs || !p.vs->shader) {
    return false;
  }
  // The stage times and the recording time are read for one draw in eight (the counter reads and the waits' reads were
  // 16 a draw, ~0.3 us of 8 on the ring thread; the report divides by the draws it timed).
  const bool medir = (++cuenta_medida_ & 7u) == 0;
  const uint64_t inicio_ns = medir ? deko::AhoraNs() : 0;
  const uint64_t espera_inicio_ns = medir ? nucleo_.NsEsperandoValla() : 0;  // waits for the GPU are not recording time
  // Stage times (ns_etapas_), without the waits for the GPU that may happen inside a stage.
  uint64_t marca_etapa = inicio_ns, espera_etapa = espera_inicio_ns;
  auto cortar_etapa = [&](uint32_t etapa) {
    if (!medir) {
      return;
    }
    const uint64_t ahora = deko::AhoraNs(), espera = nucleo_.NsEsperandoValla();
    ns_etapas_[etapa] += (ahora - marca_etapa) - (espera - espera_etapa);
    marca_etapa = ahora;
    espera_etapa = espera;
  };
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
    return false;
  }
  if (ps && !ps->shader) {
    return false;
  }
  const uint32_t iniciador = r[gr::XE_GPU_REG_VGT_DRAW_INITIATOR];
  const uint32_t tipo = iniciador & 0x3F;
  const uint32_t fuente = (iniciador >> 6) & 0x3;
  const bool indices32 = (iniciador >> 11) & 0x1;
  const uint32_t cuenta = iniciador >> 16;
  if (!cuenta) {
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
  const EntradaVerticesDk* entrada = EntradaDe(p);
  if (!entrada) {
    return false;
  }

  // --- Render targets and what can be skipped
  uint32_t pitch = r[gr::XE_GPU_REG_RB_SURFACE_INFO] & 0x3FFF;
  const uint32_t mascara_registro =
      modo_edram == uint32_t(xenos::EdramMode::kColorDepth) ? r[gr::XE_GPU_REG_RB_COLOR_MASK] : 0;
  static constexpr uint32_t kInfoColor[4] = {gr::XE_GPU_REG_RB_COLOR_INFO, gr::XE_GPU_REG_RB_COLOR1_INFO,
                                             gr::XE_GPU_REG_RB_COLOR2_INFO, gr::XE_GPU_REG_RB_COLOR3_INFO};
  static constexpr uint32_t kMezcla[4] = {gr::XE_GPU_REG_RB_BLENDCONTROL0, gr::XE_GPU_REG_RB_BLENDCONTROL1,
                                          gr::XE_GPU_REG_RB_BLENDCONTROL2, gr::XE_GPU_REG_RB_BLENDCONTROL3};
  uint64_t claves[5] = {};
  uint32_t mascaras = 0;
  bool hay_destino = false;
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t mascara = (mascara_registro >> (i * 4)) & 0xF;
    if (!mascara || !ps || !((ps->salidas >> i) & 0x1)) {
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
  const uint32_t control_profundidad = r[gr::XE_GPU_REG_RB_DEPTHCONTROL];
  // Draws that cannot change a pixel (fh1_nativo_saltar_invisibles; the Vulkan backend explains both cases).
  static const bool saltar_invisibles = REXCVAR_GET(fh1_nativo_saltar_invisibles);
  if (saltar_invisibles && mascaras) {
    const uint32_t control_color = ControlColorEfectivo(r[gr::XE_GPU_REG_RB_COLORCONTROL], nullptr);
    const bool alfa_nunca = ((control_color >> 3) & 0x1) && (control_color & 0x7) == 0;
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
    if (!mascaras_utiles || alfa_nunca) {
      const bool deja_rastro =
          !alfa_nunca && ((((control_profundidad >> 1) & 0x1) && ((control_profundidad >> 2) & 0x1)) ||
                          (control_profundidad & 0x1));
      if (!deja_rastro) {
        return true;
      }
    }
  }
  // No color to write: the pixel shader only matters if it can discard or writes depth.
  if (!mascaras && ps) {
    const uint32_t control_color = ControlColorEfectivo(r[gr::XE_GPU_REG_RB_COLORCONTROL], nullptr);
    const bool prueba_alfa = ((control_color >> 3) & 0x1) && (control_color & 0x7) != 7;
    static const bool sin_ps_sin_color = REXCVAR_GET(fh1_nativo_sin_ps_sin_color);
    if (!prueba_alfa && !ps->descarta && !(ps->salidas & 0x10)) {
      if (sin_ps_sin_color) {
        ps = nullptr;
      }
    } else if (REXCVAR_GET(fh1_sombras_sin_vegetacion) && REXCVAR_GET(fh1_nativo_ps_solo_alfa)) {
      // Only the alpha test is left (vegetation in the shadow map): not drawn (fh1_sombras_sin_vegetacion).
      return true;
    }
  }
  // FH1-nx: FH1 resets its light mask (colour 2D0) by clearing a depth target at the same EDRAM base: a depth-only 4x
  // rectangle that writes depth and stencil, which on the Xenos overwrites the colour bytes with FF. Colour and depth are
  // separate images here, so the mask kept last frame's and the headlights' multiply (blend DstColor) took its green,
  // blue and alpha to 0 wherever a light had ever been: the night's blown-out, cyan picture (docs/progress.md).
  // shortcut: base 0 aliases too (the scene's clears) and is left alone, its colour is cleared by its resolves; widen
  // only if a stage shows it.
  static const bool alias_mascara = REXCVAR_GET(fh1_dk_alias_mascara);
  if (alias_mascara && modo_edram == 5 && tipo == 8 && (control_profundidad & 0x4) &&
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
    }
  }
  if (control_profundidad & 0x3) {  // stencil or z
    const uint32_t info = r[gr::XE_GPU_REG_RB_DEPTH_INFO];
    claves[4] = (uint64_t(1) << 62) | (uint64_t(info & 0xFFF) << 24) | (uint64_t((info >> 16) & 0x1) << 16) | pitch;
    hay_destino = true;
  }
  if (!hay_destino || !pitch) {
    return true;  // writes nothing visible
  }
  // fh1_msaa: the pass's samples go into the keys (bits 14-15), so a pass at another count is another pass. The 4x
  // rectangle redirect below takes them out again: those clears go to the 1x twins.
  const uint32_t muestras_pase = MuestrasDeSuperficie(r[gr::XE_GPU_REG_RB_SURFACE_INFO]);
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
  float escala_muestras = 1.0f;
  if (((r[gr::XE_GPU_REG_RB_SURFACE_INFO] >> 16) & 0x3) == 2 && tipo == 8) {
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
  const bool destino_sombras = pitch >= 1600 && claves[4] && !claves[0] && !claves[1] && !claves[2] && !claves[3];

  // --- Depth bias (GetPreferredFacePolygonOffset and command_processor.cpp's scale, as the Vulkan backend)
  const uint32_t desplazamiento = r[gr::XE_GPU_REG_VGT_INDX_OFFSET] & 0xFFFFFF;
  const bool reinicio = admite_reinicio && ((modo_sc >> 21) & 0x1);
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
  float sesgo[2] = {desplazamiento_sesgo * (((r[gr::XE_GPU_REG_RB_DEPTH_INFO] >> 16) & 0x1)
                                                ? float(uint32_t(1) << 24)
                                                : float((uint32_t(1) << 24) - 1)),
                    escala_sesgo * (1.0f / 16.0f)};
  if (destino_sombras && tipo >= 4 && sesgo[0] == 0.0f && sesgo[1] == 0.0f) {
    sesgo[0] = float(REXCVAR_GET(fh1_nativo_sombras_sesgo_constante)) * 1000.0f;
    sesgo[1] = float(REXCVAR_GET(fh1_nativo_sombras_sesgo_pendiente)) * 0.1f;
  }
  const bool con_sesgo = sesgo[0] != 0.0f || sesgo[1] != 0.0f;

  // --- Vertex range and indices
  uint32_t vmin = UINT32_MAX;
  uint32_t vmax = 0;
  bool con_indices = false;
  bool indices_de_16 = false;
  uint32_t n_indices = 0;
  // The indices are either in the geometry store already (indices_almacen, with their range), or converted straight
  // into the ring at the upload below, in one pass: here only their range is read (the vertex ranges and the upload
  // space depend on it, and the ring slot may still change before the upload).
  const uint8_t* indices_datos = nullptr;
  xenos::Endian indices_orden = xenos::Endian::kNone;
  uint32_t indice_reinicio = 0;
  deko::AlmacenGeometria::Resultado indices_almacen{};
  if (fuente == uint32_t(xenos::SourceSelect::kDMA)) {
    const uint32_t tamano = r[gr::XE_GPU_REG_VGT_DMA_SIZE];
    const auto orden = static_cast<xenos::Endian>(tamano >> 30);
    const uint32_t bytes = indices32 ? 4 : 2;
    const uint32_t base = r[gr::XE_GPU_REG_VGT_DMA_BASE] & ~(bytes - 1);
    if (cuenta > (tamano & 0xFFFFFF) || uint64_t(base & 0x1FFFFFFF) + uint64_t(cuenta) * bytes > kMemoriaFisica) {
      return Rechazar(7, "indices outside their buffer");
    }
    const uint8_t* datos = memoria_->TranslatePhysical(base & 0x1FFFFFFF);
    indices_datos = datos;
    indices_orden = orden;
    indice_reinicio = r[gr::XE_GPU_REG_VGT_MULTI_PRIM_IB_RESET_INDX] & 0xFFFFFF;
    // The usual case: 16 bits without restart or offset, uploaded as 16 bits. The rest as 32 bits.
    indices_de_16 = !indices32 && !reinicio && !desplazamiento &&
                    (orden == xenos::Endian::k8in16 || orden == xenos::Endian::kNone);
    const bool girar = orden == xenos::Endian::k8in16;
    if (geometria_.activo()) {
      // Everything the conversion depends on (bit 63: indices; the vertex modes are the byte order alone).
      const uint64_t modo = (uint64_t(1) << 63) | uint64_t(indices32) | (uint64_t(orden) << 1) |
                            (uint64_t(reinicio) << 3) | (uint64_t(desplazamiento) << 4) |
                            (uint64_t(reinicio ? indice_reinicio : 0) << 28);
      indices_almacen = geometria_.Buscar(
          datos, cuenta * bytes, modo, cuenta * (indices_de_16 ? 2u : 4u),
          [&](uint8_t* destino, uint32_t& minimo, uint32_t& maximo) {
            if (indices_de_16) {
              IndicesDe16<true>(datos, cuenta, reinterpret_cast<uint16_t*>(destino), girar, minimo, maximo);
            } else {
              IndicesDe32<true>(datos, cuenta, indices32, orden, reinicio, indice_reinicio, desplazamiento,
                                reinterpret_cast<uint32_t*>(destino), minimo, maximo);
            }
          });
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
  };
  std::array<Origen, 16> origenes{};
  uint32_t bytes_vertices = 0;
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
    origenes[b] = {memoria_->TranslatePhysical(uint32_t(direccion + inicio)), static_cast<xenos::Endian>(d1 & 0x3),
                   uint32_t(necesarios)};
    bytes_vertices += (uint32_t(necesarios) + 15) & ~15u;
  }
  static const bool anticipar = REXCVAR_GET(fh1_dk_geometria_anticipar);
  if (anticipar && geometria_.activo()) {
    for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
      geometria_.AnticiparSlot(origenes[b].datos, origenes[b].bytes, uint64_t(origenes[b].orden));
    }
  }

  cortar_etapa(0);
  // --- Textures and samplers (they may move on to the next work slot: before anything this draw records)
  AsegurarTrabajo();
  // FH1-nx: the textures each stage's GLSL binds (its banjo-dk texb=, docs/shaders.md): binding k takes the texture
  // of the fetch constant and dimension its texture word names, with the sampler of the fetch constant its sampler
  // word names (none: a size query; the texture's own then).
  uint32_t compartidas[kPalabrasCompartidas] = {};
  std::array<DkResHandle, 32> texturas{}, texturas_vs{};
  uint32_t n_texturas = 0, n_texturas_vs = 0;
  uint32_t tex0_ancho = 0, tex0_alto = 0, tex0_formato = 0, tex0_sampler = 0;  // for the GPU profile
  auto enlazar = [&](const InfoShader& info, std::array<DkResHandle, 32>& handles, uint32_t& n) {
    n = std::min<uint32_t>(uint32_t(info.uso.texturas.size()), 32);
    for (uint32_t k = 0; k < n; ++k) {
      const fh1::deko::UsoShader::Textura& t = info.uso.texturas[k];
      if (t.textura == fh1::deko::kSinPalabra) {
        handles[k] = dkMakeTextureHandle(VaciaDe(12), 0);
        continue;
      }
      static constexpr uint16_t kTipos[3] = {12, 13, 14};  // D3DXPARAMETER_TYPE: sampler2D, sampler3D, samplerCUBE
      const uint16_t tipo = kTipos[std::min<uint32_t>(t.textura / 128, 2)];
      const uint32_t registro = (t.textura % 128) / 4;
      const uint32_t registro_sampler = t.sampler == fh1::deko::kSinPalabra ? registro : (t.sampler - 384) / 4 % 32;
      const uint32_t* fetch = r + kRegFetch + registro * 6;
      CacheFetch& cache = cache_fetch_[(ClaveFetch(fetch) ^ tipo) & (cache_fetch_.size() - 1)];
      if (!(fotograma_ <= cache.valido_hasta && cache.generacion == generacion_texturas_ && cache.tipo == tipo &&
            std::memcmp(cache.fetch.data(), fetch, sizeof(cache.fetch)) == 0)) {
        bool puntual = false;
        uint32_t ancho = 0, alto = 0;
        uint64_t valido_hasta = fotograma_;
        const uint32_t ranura = PrepararTextura(fetch, tipo, ancho, alto, puntual, valido_hasta);
        cache.valido_hasta = valido_hasta;
        cache.sampler = SamplerDe(fetch, puntual);
        cache.ranura = ranura;
        cache.ancho = ancho;
        cache.alto = alto;
        cache.tipo = tipo;
        cache.fotograma = fotograma_;
        cache.generacion = generacion_texturas_;
        std::memcpy(cache.fetch.data(), fetch, sizeof(cache.fetch));
      }
      // The sampler of another fetch constant: its filtering and addressing, with this texture's point filtering.
      const uint32_t sampler = registro_sampler == registro
                                   ? cache.sampler
                                   : SamplerDe(r + kRegFetch + registro_sampler * 6, false);
      handles[k] = dkMakeTextureHandle(cache.ranura, sampler);
      if (!tex0_ancho) {
        tex0_ancho = cache.ancho;
        tex0_alto = cache.alto;
        tex0_formato = fetch[1] & 0x3F;
        tex0_sampler = sampler;
      }
    }
  };
  if (ps) {
    enlazar(InfoDe(*ps), texturas, n_texturas);
  }
  enlazar(InfoDe(*p.vs), texturas_vs, n_texturas_vs);

  // --- FH1-nx: the guest memory a vertex shader reads itself (SSBO 15, vfetchMemory; shader_common.h,
  // loadVertexFetchData). Renut copies each fetch constant the shader names into one region per draw; here each is
  // copied raw (the shader swaps it by the slot's endian bits) into the upload ring, the window is bound over the
  // block of every slot's ring, and a slot's word is its copy's offset in that block.
  const InfoShader& info_vs = InfoDe(*p.vs);
  const bool ventana = (info_vs.uso.ssbos >> 15) & 0x1;
  struct CopiaVentana {
    uint32_t ranura;
    const uint8_t* datos;
    uint32_t bytes, orden;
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
      copias_ventana[n_copias_ventana++] = {k, memoria_->TranslatePhysical(direccion), bytes, d1 & 0x3};
      bytes_ventana += (bytes + 15) & ~15u;
    }
  }

  if (anticipar && geometria_.activo()) {
    for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
      geometria_.AnticiparEntrada(origenes[b].datos, origenes[b].bytes, uint64_t(origenes[b].orden));
    }
  }
  cortar_etapa(1);
  // --- Upload space for everything this draw needs from here on, all in one slot
  const uint32_t bytes_indices =
      con_indices && !indices_almacen.gpu ? (indices_de_16 ? n_indices * 2 : n_indices * 4) : 0;
  const uint32_t bytes_vs = std::min<uint32_t>(p.vs->constantes_bytes, kRegistrosConstantes * 4);
  const uint32_t bytes_ps = ps ? std::min<uint32_t>(ps->constantes_bytes, kRegistrosConstantes * 4) : 0;
  const uint32_t necesarios = bytes_vertices + bytes_ventana + bytes_indices + 16 + 3 * DK_UNIFORM_BUF_ALIGNMENT +
                              std::max(bytes_vs, kUboBytesVs) + std::max(bytes_ps, kUboBytesPs) + kUboBytesCompartidas;
  const uint32_t rebanada = nucleo_.config().mb_subida << 20;
  if (necesarios > rebanada) {
    return Rechazar(13, "draw larger than the upload ring");
  }
  if (nucleo_.SubidaLibre() < necesarios) {
    CambiarDeRanura();
  } else {
    CortarTrabajoSiToca();
    EnviarParcialSiToca();
  }

  // --- Render targets
  // A change of scale is a new pass too: the framing cache keys on the pass.
  if (!g_.pase_valido || std::memcmp(g_.pase, claves, sizeof(claves)) != 0 || pase_escala_ != escala_muestras) {
    if (!EmpezarPase(claves, pitch)) {
      return false;
    }
    pase_escala_ = escala_muestras;
  }
  ++dibujos_cat_[std::min<uint32_t>(categoria_pase_, kGpuCategorias - 1)];
  dibujos_solo_z_ += categoria_pase_ == kGpuEscena && !claves[0] && !claves[1] && !claves[2] && !claves[3];
  DkCmdBuf cmd = nucleo_.comandos();

  // --- Framing (cached while generacion_encuadre and the pass do not change)
  const uint32_t vte = r[gr::XE_GPU_REG_PA_CL_VTE_CNTL];
  float viewport[6];
  EncuadreRenut renut;
  DkScissor tijera;
  uint32_t vacio;
  if (encuadre_generacion_ == p.generacion_encuadre && encuadre_pase_serie_ == g_.pase_serie &&
      encuadre_primer_mosaico_ == p.primer_mosaico) {
    std::memcpy(viewport, encuadre_viewport_, sizeof(viewport));
    renut = encuadre_renut_;
    tijera = encuadre_tijera_;
    vacio = encuadre_vacio_;
  } else {
    vacio = CalcularEncuadre(p, vte, modo_sc, viewport, renut, tijera);
    // fh1_dk_volcar_copia: the first frame's framing, once per pass, with the registers it comes from.
    static const int32_t volcar = REXCVAR_GET(fh1_dk_volcar_copia);
    if (volcar >= 0 && fotograma_ <= 1 && encuadre_pase_serie_ != g_.pase_serie) {
      REXLOG_INFO("[deko3d] pass {} ({}x{}, target {:016X}, depth {:016X}): first tile {}, window offset {:08X}, "
                  "scissor tl {:08X} br {:08X}, vte {:02X}, vport y scale {} offset {}, sc mode {:08X} -> viewport "
                  "{},{} {}x{}, scissor {},{} {}x{}{}",
                  g_.pase_serie, g_.pase_ancho, g_.pase_alto, g_.pase[0], g_.pase[4], p.primer_mosaico ? 1 : 0,
                  r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET], r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL],
                  r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR], vte, Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YSCALE]),
                  Flotante(r[gr::XE_GPU_REG_PA_CL_VPORT_YOFFSET]), modo_sc, viewport[0], viewport[1], viewport[2],
                  viewport[3], tijera.x, tijera.y, tijera.width, tijera.height, renut.pantalla ? " (screen space)" : "");
    }
    encuadre_primer_mosaico_ = p.primer_mosaico;
    std::memcpy(encuadre_viewport_, viewport, sizeof(viewport));
    encuadre_renut_ = renut;
    encuadre_tijera_ = tijera;
    encuadre_vacio_ = vacio;
    encuadre_generacion_ = p.generacion_encuadre;
    encuadre_pase_serie_ = g_.pase_serie;
  }
  if (vacio) {
    return true;  // empty viewport or scissor
  }
  // fh1_dk_recorte_faros: a headlight pool's pass only over its light's frustum (the cached framing keeps the game's
  // scissor; only this draw's is cut). Guarded by what makes it exact: the cookie clamps to a black border, the ramp's
  // last texel is 0, blend src * dst, no window offset. The rectangle is in guest pixels; the pass may be scaled (dynamic
  // resolution), so it is scaled too and widened by a host pixel.
  static const bool recorte_faros = REXCVAR_GET(fh1_dk_recorte_faros);
  if (recorte_faros && ps && ps->shader->huella == kHuellaFaroProyectado  &&
      !(((modo_sc >> 16) & 0x1) && !p.alto_destilado) &&
      (p.alto_destilado || r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET] == 0) && (r[gr::XE_GPU_REG_RB_BLENDCONTROL0] & 0x1FFF1FFF) == 0x00080008) {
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
    if (galleta_borde_negro && rampa_a_cero && RectanguloFaro(r, rect)) {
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
    } else {
      ++faros_sin_recorte_;
    }
  }
  // The useful area of the bound targets: nothing is drawn below the scissor. If this draw reaches rows the last
  // clear of a target left as they were, they are cleared first (fh1_dk_borrar_area_util).
  {
    const uint32_t hasta = tijera.y + tijera.height;
    for (uint32_t i = 0, indice = 0; i < 4; ++i) {
      if (ImagenDk* imagen = imagenes_pase_[i]) {
        CompletarBanda(*imagen, hasta, true, indice++);
      }
    }
    if (imagenes_pase_[4]) {
      CompletarBanda(*imagenes_pase_[4], hasta, true, 0);
    }
  }

  // --- Specialization and shared constants
  // FH1-nx: every constant at its default, with which each shader is correct as it is (docs/shaders.md). The package
  // is the GLSL before banjo-nx's passes, which declares 900-902 and the booleans only; with the passes (on one at a
  // time once the replay compares images) 908 = 0 keeps texture queries until the renderer fills the size buffer
  // (UBO 3). The rest are speed (sa2-nx render/pipeline.cpp sets them): booleans, alpha function, blend skip, early Z.
  static constexpr fh1::deko::ConstanteEspecializacion kValores[] = {{908, 0}};
  const uint64_t huella_ps = ps ? ps->shader->huella : 0;
  // Renut's SharedConstants as FH1-nx's shader_common.h lays it out (1488 bytes): the draw's state the shaders read.
  // The texture and sampler indices (0-511) are bindings on deko3d (texb); the vertex fetch window (560, 576-959), the
  // bound fetches (1056) and the point state (1312) are not filled yet: their shaders are rejected below.
  for (uint32_t i = 0; i < 8; ++i) {
    compartidas[kPalabraBooleanos + i] = r[gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031 + i];  // BOOL_BIT(n)
  }
  float umbral_alfa = Flotante(r[gr::XE_GPU_REG_RB_ALPHA_REF]);
  const uint32_t control_color = ControlColorEfectivo(r[gr::XE_GPU_REG_RB_COLORCONTROL], &umbral_alfa);
  std::memcpy(&compartidas[kPalabraUmbralAlfa], &umbral_alfa, sizeof(umbral_alfa));
  compartidas[kPalabraFuncionAlfa] = ((control_color >> 3) & 0x1) ? (control_color & 0x7) : 7;
  std::memcpy(&compartidas[kPalabraDesplazamientoPantalla], renut.desplazamiento, sizeof(renut.desplazamiento));
  std::memcpy(&compartidas[kPalabraEscalaPantalla], renut.escala, sizeof(renut.escala));
  compartidas[kPalabraPantalla] = renut.pantalla ? 1 : 0;
  // What the host vertex index lacks of the guest's (renutVertexRegisters): the vertices are drawn from vmin on.
  compartidas[kPalabraTeselado + 3] = vmin;
  std::memcpy(&compartidas[kPalabraTamanoViewport], renut.tamano, sizeof(renut.tamano));
  std::memcpy(&compartidas[kPalabraEscalaResolucion], &pase_escala_, sizeof(float));
  const float flt_max = std::numeric_limits<float>::max();
  std::memcpy(&compartidas[kPalabraFltMax], &flt_max, sizeof(flt_max));
  for (uint32_t i = 0; i < 32; ++i) {
    compartidas[kPalabraBucles + i] = r[gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00 + i];  // renutLoopConstant
  }
  if (tipo == 1) {
    // Renut's point state (1312): PA_SU_POINT_SIZE holds half the width (16-31) and height (0-15) in 12.4 fixed
    // point, PA_SU_POINT_MINMAX the minimum (0-15) and maximum (16-31) size in 12.4.
    const uint32_t tamano = r[gr::XE_GPU_REG_PA_SU_POINT_SIZE], limites = r[gr::XE_GPU_REG_PA_SU_POINT_MINMAX];
    const float estado[4] = {float(tamano >> 16) / 8.0f, float(tamano & 0xFFFF) / 8.0f,
                             float(limites & 0xFFFF) / 16.0f, float(limites >> 16) / 16.0f};
    std::memcpy(&compartidas[kPalabraPuntos], estado, sizeof(estado));
  }

  // --- The deferred sky (fh1_nativo_cielo_aplazado; the Vulkan path's criteria, explained there). The dome is the
  // sky's pixel shader, opaque, testing depth without writing it, no stencil, 480 indices, the first draw of the
  // scene's pass. It may be moved past a draw that is opaque and writes depth (the depth test then discards the sky
  // exactly where that draw painted); the first draw that is not, a pass change or a copy emits it first.
  bool opaco_en_todos = true;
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
  const bool prueba_z_dibujo = (control_profundidad >> 1) & 0x1;
  const bool escribe_z_dibujo = prueba_z_dibujo && ((control_profundidad >> 2) & 0x1) && claves[4];
  bool es_cielo = false;
  if (huella_ps == kHuellaCielo && mascaras) {
    const bool es_el_domo = CategoriaDeDestino(pitch, claves) == kGpuEscena && opaco_en_todos && prueba_z_dibujo &&
                            !escribe_z_dibujo && !(control_profundidad & 0x1) && !(ps->salidas & 0x10) &&
                            con_indices && n_indices == kIndicesDomoCielo && dibujos_en_pase_ == 0;
    if (es_el_domo && ++cielo_guardia_en_fotograma_ > 1 && cielo_guardia_ != kCieloDescartado) {
      cielo_guardia_ = kCieloDescartado;
      REXLOG_WARN("[deko3d] sky: the guard sees {} domes in the SAME frame; nothing is deferred this session",
                  cielo_guardia_en_fotograma_);
    }
    static const bool aplazar_cielo = REXCVAR_GET(fh1_nativo_cielo_aplazado);
    es_cielo = aplazar_cielo && es_el_domo && cielo_guardia_ == kCieloAplazando;
  }
  if (cielo_pendiente_ && (es_cielo || !(opaco_en_todos && escribe_z_dibujo))) {
    EmitirCieloPendiente();  // before this draw binds anything
  }
  AntesDe3D();  // a transfer recorded since the pass began (a cubemap's faces) is finished first
  MarcarPasoBarrera(19);

  // A stencil test that cannot change a pixel or the stencil plane: ALWAYS with every outcome KEEP, or with the write mask 0
  // (the back face's own state only for polygons, as the depth/stencil block below takes it).
  bool stencil_inerte = false;
  if ((control_profundidad & 0x1) && claves[4]) {
    static const bool activo = REXCVAR_GET(fh1_dk_stencil_inerte);
    const uint32_t d = control_profundidad;
    const auto inerte = [](uint32_t comparacion, uint32_t fallo, uint32_t paso, uint32_t fallo_z, uint32_t refmascara) {
      return comparacion == 7 && ((fallo | paso | fallo_z) == 0 || ((refmascara >> 16) & 0xFF) == 0);
    };
    const bool frente_inerte = inerte((d >> 8) & 7, (d >> 11) & 7, (d >> 14) & 7, (d >> 17) & 7,
                                      r[gr::XE_GPU_REG_RB_STENCILREFMASK]);
    const bool dorso_inerte = ((d >> 7) & 0x1) && EsPoligono(tipo)
                                  ? inerte((d >> 20) & 7, (d >> 23) & 7, (d >> 26) & 7, (d >> 29) & 7,
                                           r[gr::XE_GPU_REG_RB_STENCILREFMASK_BF])
                                  : frente_inerte;
    stencil_inerte = activo && frente_inerte && dorso_inerte;
    stencil_inertes_ += stencil_inerte;
  }

  // --- Shaders
  const uint64_t esperando_antes = dibujos_esperando_shader_;
  // renut-nx 2.7 (constant 905, vsout): a draw with no pixel shader (shadow maps, the depth pre-pass) gets the variant
  // that computes only gl_Position. Not with a geometry shader, which reads every output.
  static const bool solo_posicion = REXCVAR_GET(fh1_dk_vs_solo_posicion);
  static constexpr fh1::deko::ConstanteEspecializacion kValoresSoloPosicion[] = {{908, 0}, {905, 0}};
  const bool solo_posicion_ahora = solo_posicion && !ps && !geometria;
  // FH1-nx (2026-11-23): the vertex shader's constants of this draw (tools/deko3d_glsl_opt.py: vsepi 932, fetchspec 920-923,
  // fetchendian 937-939), each the value the shader would read from the shared block at run time. A shader that does not
  // declare one ignores it (ShaderDe).
  static const bool especializar_vs = REXCVAR_GET(fh1_dk_vs_especializar);
  fh1::deko::ConstanteEspecializacion valores_vs[48];
  size_t n_vs = 0;
  valores_vs[n_vs++] = {908, 0};
  if (solo_posicion_ahora) {
    valores_vs[n_vs++] = {905, 0};
  }
  const size_t n_vs_generico = n_vs;
  static const bool booleanos_constantes = REXCVAR_GET(fh1_dk_booleanos_constantes);
  if (booleanos_constantes) {
    n_vs = AnadirBooleanos(info_vs.declaradas, compartidas, valores_vs, n_vs, 16);
  }
  static const bool salidas_vs = REXCVAR_GET(fh1_dk_vs_salidas);
  const bool con_salidas = salidas_vs && ps && !geometria;  // a geometry shader reads every output
  const InfoShader* info_ps = con_salidas ? &InfoDe(*ps) : nullptr;
  if (con_salidas && info_vs.uso.escribe) {
    const uint32_t leidas = info_ps->uso.lee & info_vs.uso.escribe;
    if (leidas != info_vs.uso.escribe) {
      valores_vs[n_vs++] = {905, leidas};
    }
  }
  if (especializar_vs) {
    valores_vs[n_vs++] = {932, 1u | (renut.pantalla ? 2u : 0u) | 4u};  // the screen-space test's answer; no depth remap on deko3d
    if (info_vs.uso.lee_atados) {
      for (uint32_t k = 0; k < 4; ++k) {
        valores_vs[n_vs++] = {920 + k, entrada->atados[k][3] + 1u};  // the type word of bound fetch k
      }
    }
    if (n_copias_ventana) {
      uint32_t fijadas = 0, bajas = 0, altas = 0;  // slots 64 + i: set, and their byte orders two bits each
      for (uint32_t i = 0; i < n_copias_ventana; ++i) {
        const uint32_t ranura = copias_ventana[i].ranura;
        if (ranura >= 64 && ranura < 96) {
          const uint32_t i64 = ranura - 64;
          fijadas |= 1u << i64;
          (i64 < 16 ? bajas : altas) |= (copias_ventana[i].orden & 3u) << (2 * (i64 % 16));
        }
      }
      if (fijadas) {
        valores_vs[n_vs++] = {937, fijadas};
        valores_vs[n_vs++] = {938, bajas};
        valores_vs[n_vs++] = {939, altas};
      }
    }
  }
  // A specialised variant that is not there (compiling in the background, or failed to load: code memory full) falls back
  // to the generic shader, which draws the same pixels. A fallback that is not ready either counts as waiting.
  const auto especializada = [&](const EntradaShader& sh, const fh1::deko::ConstanteEspecializacion* valores, size_t n,
                                 size_t n_generico, const EntradaVerticesDk* atados, uint64_t& listas,
                                 uint64_t& cayeron) -> const DkShader* {
    using Valores = std::span<const fh1::deko::ConstanteEspecializacion>;
    if (n > n_generico) {
      const uint64_t antes = dibujos_esperando_shader_;
      if (const DkShader* s = ShaderDe(sh, Valores(valores, n), atados, true)) {
        ++listas;
        return s;
      }
      dibujos_esperando_shader_ = antes;
      ++cayeron;
    }
    return ShaderDe(sh, Valores(valores, n_generico), atados);
  };
  const DkShader* vs = especializada(*p.vs, valores_vs, n_vs, n_vs_generico, entrada, vs_espec_, vs_espec_esperando_);
  // The pixel shader's speed constants, as sa2-nx's render/pipeline.cpp sets them. 903 = the alpha function + 1
  // (7 = off): with the function known, uam folds the alpha test's discard away, and a shader that cannot discard
  // lets the GPU test depth and stencil before shading (FH1's stencil-masked light passes shaded the whole screen,
  // 11 draws of ~2 ms). 909 (early Z) for draws that test depth but write neither depth nor stencil and do not
  // export depth: moving the test ahead of a discard then changes nothing (sa2_native_z_early).
  static const bool z_temprana = REXCVAR_GET(fh1_nativo_z_temprana);
  static const bool alfa_constante = REXCVAR_GET(fh1_dk_alfa_constante);
  const bool temprana = z_temprana && ps && prueba_z_dibujo && claves[4] && !escribe_z_dibujo &&
                        (!(control_profundidad & 0x1) || stencil_inerte) && !(ps->salidas & 0x10);
  dibujos_z_temprana_ += temprana;  // the report's "draws with early Z" (it read 0 for ever: nothing counted them)
  fh1::deko::ConstanteEspecializacion valores_ps[48] = {
      {908, 0}, {903, alfa_constante ? compartidas[kPalabraFuncionAlfa] + 1 : 0u}, {909, temprana ? 1u : 0u}};
  constexpr size_t kN_ps_generico = 3;
  size_t n_ps = kN_ps_generico;
  if (ps && booleanos_constantes) {
    n_ps = AnadirBooleanos(InfoDe(*ps).declaradas, compartidas, valores_ps, n_ps, 16);
  }
  static const bool recorte_salidas = REXCVAR_GET(fh1_dk_recorte_salidas);
  if (ps && recorte_salidas) {
    const uint32_t mezclas[4] = {r[kMezcla[0]], r[kMezcla[1]], r[kMezcla[2]], r[kMezcla[3]]};
    const uint32_t recorte = RecorteDeSalidas(claves, mascaras, ps->salidas, mezclas);
    if (recorte) {
      valores_ps[n_ps++] = {901, recorte};
      ++ps_recortados_;
    }
  }
  static const bool mezcla_salto = REXCVAR_GET(fh1_dk_mezcla_salto);
  if (ps && mezcla_salto) {
    const bool unico = claves[0] && !claves[1] && !claves[2] && !claves[3];
    const bool escribe_prof = claves[4] && ((control_profundidad & 0x1) || ((control_profundidad >> 2) & 0x1));
    if (const uint32_t modo = SaltoDeMezcla(unico, (r[kInfoColor[0]] >> 16) & 0xF, escribe_prof, mascaras & 0xF,
                                            r[kMezcla[0]])) {
      valores_ps[n_ps++] = {900, modo};
    }
  }
  if (con_salidas) {
    // The inputs its vertex shader writes as a constant zero are zeros, not interpolated.
    if (const uint32_t ceros = info_vs.uso.escribe_cero & info_ps->uso.lee) {
      valores_ps[n_ps++] = {906, ceros};
    }
  }
  const DkShader* fs = ps ? especializada(*ps, valores_ps, n_ps, kN_ps_generico, nullptr, ps_espec_, ps_espec_esperando_)
                          : (fs_vacio_valido_ ? &fs_vacio_ : nullptr);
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
    static const bool parcial = REXCVAR_GET(fh1_dk_enlace_parcial);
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
    g_.vs = vs;
    g_.ps = fs;
    g_.gs = geometria;
  }
  MarcarPasoBarrera(21);

  // --- Fixed state, each block only when it changes
  {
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
  }
  // For the GPU profile's repeat test: a draw that blends nothing and writes no depth or stencil gives the same
  // image if it is drawn twice.
  bool repetible = true;
  {
    DkColorState cs = Ceros<DkColorState>();
    dkColorStateDefaults(&cs);
    DkColorWriteState cw = Ceros<DkColorWriteState>();
    cw.masks = 0;
    std::array<DkBlendState, 4> mezclas{};
    uint32_t n_colores = 0;
    for (uint32_t i = 0; i < 4; ++i) {
      if (!claves[i]) {
        continue;
      }
      const uint32_t m = r[kMezcla[i]] & 0x1FFF1FFF;
      const uint32_t mascara = (mascaras >> (i * 4)) & 0xF;
      const uint32_t fuente_c = m & 0x1F, op = (m >> 5) & 0x7, destino_c = (m >> 8) & 0x1F;
      const uint32_t fuente_a = (m >> 16) & 0x1F, op_a = (m >> 21) & 0x7, destino_a = (m >> 24) & 0x1F;
      // Blending only where it changes a written channel (the Vulkan backend's criterion).
      const bool color_directo = fuente_c == 1 && destino_c == 0 && op == 0;
      const bool alfa_directo = fuente_a == 1 && destino_a == 0 && op_a == 0;
      const bool mezcla = ((mascara & 0x7) && !color_directo) || ((mascara & 0x8) && !alfa_directo);
      dkColorStateSetBlendEnable(&cs, n_colores, mezcla);
      dkColorWriteStateSetMask(&cw, n_colores, mascara);
      DkBlendState& b = mezclas[n_colores];
      b = Ceros<DkBlendState>();
      if (mezcla) {
        b.colorBlendOp = OperacionDe(op);
        b.srcColorBlendFactor = FactorDe(fuente_c);
        b.dstColorBlendFactor = FactorDe(destino_c);
        b.alphaBlendOp = OperacionDe(op_a);
        b.srcAlphaBlendFactor = FactorDe(fuente_a);
        b.dstAlphaBlendFactor = FactorDe(destino_a);
      }
      ++n_colores;
    }
    repetible = cs.blendEnableMask == 0;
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
  }
  {
    DkDepthStencilState ds = Ceros<DkDepthStencilState>();
    ds.depthCompareOp = DkCompareOp_Always;
    ds.stencilFrontFailOp = ds.stencilFrontPassOp = ds.stencilFrontDepthFailOp = DkStencilOp_Keep;
    ds.stencilBackFailOp = ds.stencilBackPassOp = ds.stencilBackDepthFailOp = DkStencilOp_Keep;
    ds.stencilFrontCompareOp = ds.stencilBackCompareOp = DkCompareOp_Always;
    if (claves[4]) {
      const uint32_t d = control_profundidad;
      ds.depthTestEnable = (d >> 1) & 0x1;
      ds.depthWriteEnable = ((d >> 1) & 0x1) && ((d >> 2) & 0x1);
      ds.depthCompareOp = DkCompareOp(((d >> 4) & 0x7) + 1);  // the Xenos functions in deko3d's order, from 1
      ds.stencilTestEnable = (d & 0x1) && !stencil_inerte;
      repetible = repetible && !ds.depthWriteEnable && !ds.stencilTestEnable;
      ds.stencilFrontFailOp = DkStencilOp(((d >> 11) & 0x7) + 1);
      ds.stencilFrontPassOp = DkStencilOp(((d >> 14) & 0x7) + 1);
      ds.stencilFrontDepthFailOp = DkStencilOp(((d >> 17) & 0x7) + 1);
      ds.stencilFrontCompareOp = DkCompareOp(((d >> 8) & 0x7) + 1);
      // FH1-nx: points, lines and rectangles are not polygons: always front-facing, so the back-face stencil
      // (backface_enable, RB_STENCILREFMASK_BF) is not theirs (xenia's IsPrimitivePolygonal). A rectangle's two host
      // triangles can come out either way round (it is not culled for that reason), and back-facing they took the
      // back state: FH1's cockpit camera resets the depth outside its windows with a rectangle list whose front
      // stencil passes where the stencil is not 3 and whose back stencil always passes, so the reset covered the
      // windows too, nearer than the world, and the world was not drawn through them (grey windows).
      const bool poligonal = EsPoligono(tipo);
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
      const uint32_t frente = r[gr::XE_GPU_REG_RB_STENCILREFMASK];
      const uint32_t dorso = ((d >> 7) & 0x1) && poligonal ? r[gr::XE_GPU_REG_RB_STENCILREFMASK_BF] : frente;
      if (ds.stencilTestEnable && (!g_.valido || frente != g_.stencil[0] || dorso != g_.stencil[1])) {
        // ref in bits 0-7, compare mask in 8-15, write mask in 16-23
        dkCmdBufSetStencil(cmd, DkFace_Front, uint8_t(frente >> 16), uint8_t(frente), uint8_t(frente >> 8));
        dkCmdBufSetStencil(cmd, DkFace_Back, uint8_t(dorso >> 16), uint8_t(dorso), uint8_t(dorso >> 8));
        g_.stencil[0] = frente;
        g_.stencil[1] = dorso;
      }
    }
    if (!g_.valido || !Iguales(ds, g_.profundidad)) {
      dkCmdBufBindDepthStencilState(cmd, &ds);
      g_.profundidad = ds;
    }
  }
  {
    const float mezcla_constante[4] = {Flotante(r[gr::XE_GPU_REG_RB_BLEND_RED]),
                                       Flotante(r[gr::XE_GPU_REG_RB_BLEND_GREEN]),
                                       Flotante(r[gr::XE_GPU_REG_RB_BLEND_BLUE]),
                                       Flotante(r[gr::XE_GPU_REG_RB_BLEND_ALPHA])};
    if (!g_.valido || std::memcmp(mezcla_constante, g_.mezcla_constante, sizeof(mezcla_constante)) != 0) {
      dkCmdBufSetBlendConst(cmd, mezcla_constante[0], mezcla_constante[1], mezcla_constante[2], mezcla_constante[3]);
      std::memcpy(g_.mezcla_constante, mezcla_constante, sizeof(mezcla_constante));
    }
    // No clamp, as Mesa programs it (HowToDeko3d.md, section 6, item 8); deko3d doubles the units like nvc0.
    if (con_sesgo && (!g_.valido || std::memcmp(sesgo, g_.sesgo, sizeof(sesgo)) != 0)) {
      dkCmdBufSetDepthBias(cmd, sesgo[0], 0.0f, sesgo[1]);
      std::memcpy(g_.sesgo, sesgo, sizeof(sesgo));
    }
    if (!g_.valido || reinicio != g_.reinicio) {
      dkCmdBufSetPrimitiveRestart(cmd, reinicio, 0xFFFFFFFFu);
      g_.reinicio = reinicio;
    }
  }
  {
    // A negative height (a flipped target) is a positive one with the clip-space y negated: deko3d computes the
    // viewport rectangle unsigned (HowToDeko3d.md, section 6, item 2).
    const bool volteado = viewport[3] < 0.0f;
    float vp[6];
    std::memcpy(vp, viewport, sizeof(vp));
    if (volteado) {
      vp[1] = viewport[1] + viewport[3];
      vp[3] = -viewport[3];
    }
    if (!g_.valido || std::memcmp(vp, g_.viewport, sizeof(vp)) != 0) {
      const DkViewport v = {vp[0], vp[1], vp[2], vp[3], vp[4], vp[5]};
      dkCmdBufSetViewports(cmd, 0, &v, 1);
      std::memcpy(g_.viewport, vp, sizeof(vp));
    }
    if (!g_.valido || volteado != g_.volteado) {
      const DkViewportSwizzle sw = {DkSwizzle_PositiveX, volteado ? DkSwizzle_NegativeY : DkSwizzle_PositiveY,
                                    DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
      dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
      g_.volteado = volteado;
    }
    if (!g_.valido || !Iguales(tijera, g_.tijera)) {
      dkCmdBufSetScissors(cmd, 0, &tijera, 1);
      g_.tijera = tijera;
    }
  }
  MarcarPasoBarrera(22);
  if (!g_.valido || entrada != g_.entrada) {
    dkCmdBufBindVtxAttribState(cmd, entrada->atributos.data(), entrada->n_atributos);
    dkCmdBufBindVtxBufferState(cmd, entrada->estado_bufers.data(), uint32_t(entrada->enlaces.size()));
    g_.entrada = entrada;
  }
  MarcarPasoBarrera(23);
  if (n_texturas && (!g_.valido || n_texturas > g_.n_texturas ||
                     std::memcmp(texturas.data(), g_.texturas.data(), n_texturas * sizeof(DkResHandle)) != 0)) {
    // FH1-nx: the range of handles that changed. g_.texturas holds what is bound up to g_.n_texturas.
    static const bool parcial = REXCVAR_GET(fh1_dk_enlace_parcial);
    uint32_t primera = 0, fin = n_texturas;
    if (parcial && g_.valido) {
      const uint32_t conocidas = std::min(n_texturas, g_.n_texturas);
      while (primera < conocidas && texturas[primera] == g_.texturas[primera]) ++primera;
      while (fin > primera && fin <= conocidas && texturas[fin - 1] == g_.texturas[fin - 1]) --fin;
    }
    dkCmdBufBindTextures(cmd, DkStage_Fragment, primera, texturas.data() + primera, fin - primera);
    std::copy(texturas.begin(), texturas.begin() + n_texturas, g_.texturas.begin());
    g_.n_texturas = std::max(g_.n_texturas, n_texturas);
  }
  // FH1-nx: vertex shaders that sample (few): bound every time.
  if (n_texturas_vs) {
    dkCmdBufBindTextures(cmd, DkStage_Vertex, 0, texturas_vs.data(), n_texturas_vs);
  }
  g_.valido = true;
  MarcarPasoBarrera(24);

  // --- Uploads: vertices, indices and constants (the space was checked above: this slot)
  cortar_etapa(2);
  std::array<DkBufExtents, 16> bufers{};
  for (size_t b = 0; b < entrada->enlaces.size(); ++b) {
    const Origen& origen = origenes[b];
    // Kept from an earlier frame with the same content (or kept now, the second time it is seen unchanged).
    if (geometria_.activo()) {
      const deko::AlmacenGeometria::Resultado en_almacen = geometria_.Buscar(
          origen.datos, origen.bytes, uint64_t(origen.orden), origen.bytes, [&](uint8_t* destino, uint32_t&, uint32_t&) {
            CopiarVertices(TrabajoCopia{origen.datos, destino, origen.bytes / 4, origen.orden});
          });
      if (en_almacen.gpu) {
        geometria_.Usar(en_almacen.entrada, trabajo_);
        bufers[b] = {en_almacen.gpu, origen.bytes};
        continue;
      }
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
      continue;  // the range already bound there (fh1_dk_vtx_dedupe in renut-nx)
    }
    dkCmdBufBindVtxBuffers(cmd, uint32_t(b), &bufers[b], 1);
    g_.vtx[b] = bufers[b];
    g_.vtx_mascara |= uint16_t(1u << b);
  }
  std::memcpy(&compartidas[fh1::deko::kPalabraTablaEntradas], entrada->tabla_entradas.data(),
              sizeof(entrada->tabla_entradas));
  MarcarPasoBarrera(25);
  if (ventana) {
    const DkGpuAddr base = nucleo_.subida_gpu();
    for (uint32_t i = 0; i < n_copias_ventana; ++i) {
      const CopiaVentana& c = copias_ventana[i];
      // Raw copies are deduplicated apart from the swapped vertex streams (another "order" for DedupeVertices).
      constexpr uint32_t kOrdenCruda = 0x10;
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
    }
    if (info_vs.uso.lee_atados) {
      std::memcpy(&compartidas[kPalabraAtados], entrada->atados.data(), sizeof(entrada->atados));
    }
    compartidas[kPalabraDatosFetch] = 0;
    compartidas[kPalabraDatosFetch + 1] = 0;
    compartidas[kPalabraBytesFetch] = nucleo_.subida_bytes();
    if (!g_.ventana) {
      dkCmdBufBindStorageBuffer(cmd, DkStage_Vertex, 15, base, nucleo_.subida_bytes());
      g_.ventana = true;
    }
  }
  MarcarPasoBarrera(26);
  cortar_etapa(3);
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
    dkCmdBufBindIdxBuffer(cmd, indices_de_16 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32, dir_indices);
  }
  MarcarPasoBarrera(27);
  cortar_etapa(4);
  static const bool por_diferencias = REXCVAR_GET(fh1_dk_constantes_por_diferencias);
  static const bool por_sucias = REXCVAR_GET(fh1_dk_constantes_sucias);
  const bool sucias = por_sucias && p.constantes_sucias;
  if (sucias) {
    // The producer's marks become the renderer's (cleared there, kept here until a draw reads them).
    for (uint32_t i = 0; i < 8; ++i) {
      constantes_pendientes_[i] |= p.constantes_sucias[i];
      p.constantes_sucias[i] = 0;
    }
  }
  if (por_diferencias && !es_cielo) {
    // FH1-nx: Renut's SharedConstants (1488 bytes) and the inputs' table, rounded up to the 256-byte steps
    // dkCmdBufPushConstants wants.
    // nfsmw-nx's layout fit in 512; with 512 here the block was overrun by the copy, bound short (the shaders read zeros
    // past byte 512) and the first push past it (a draw with bound fetches, words 239-371) hung the GPU.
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
      std::memcpy(f.cpu, r + kRegConstantesPs, kUboBytesPs);
      std::memcpy(sombra_ps_.data(), r + kRegConstantesPs, kUboBytesPs);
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
    } else if (sucias) {
      // Only the registers written since, within what this draw's shaders read.
      registros_empujados_ += EmpujarSucias(cmd, bloque_vs_, kUboBytesVs, r + kRegConstantesVs, sombra_vs_.data(),
                                            constantes_pendientes_.data(), bytes_vs / 16, empujes_);
      if (ps) {
        registros_empujados_ += EmpujarSucias(cmd, bloque_ps_, kUboBytesPs, r + kRegConstantesPs,
                                              sombra_ps_.data(), constantes_pendientes_.data() + 4, bytes_ps / 16,
                                              empujes_);
      }
      registros_empujados_ += EmpujarCompartidas(cmd, bloque_compartidas_, kBloqueCompartidas, compartidas,
                                                 sombra_compartidas_.data(), ventana || ventana_previa_, empujes_);
    } else {
      // What changed since what was pushed, within what this draw's shaders read.
      if (bloque_vs_generacion_ != p.generacion_constantes_vs) {
        bloque_vs_generacion_ = p.generacion_constantes_vs;
        bloque_vs_cubierto_ = 0;
      }
      if (bytes_vs > bloque_vs_cubierto_) {
        registros_empujados_ += EmpujarDiferencias(cmd, bloque_vs_, kUboBytesVs, r + kRegConstantesVs,
                                                   sombra_vs_.data(), bloque_vs_cubierto_, bytes_vs, empujes_);
        bloque_vs_cubierto_ = bytes_vs;
      }
      if (ps) {
        if (bloque_ps_generacion_ != p.generacion_constantes_ps) {
          bloque_ps_generacion_ = p.generacion_constantes_ps;
          bloque_ps_cubierto_ = 0;
        }
        if (bytes_ps > bloque_ps_cubierto_) {
          registros_empujados_ += EmpujarDiferencias(cmd, bloque_ps_, kUboBytesPs, r + kRegConstantesPs,
                                                     sombra_ps_.data(), bloque_ps_cubierto_, bytes_ps, empujes_);
          bloque_ps_cubierto_ = bytes_ps;
        }
      }
      registros_empujados_ += EmpujarCompartidas(cmd, bloque_compartidas_, kBloqueCompartidas, compartidas,
                                                 sombra_compartidas_.data(), ventana || ventana_previa_, empujes_);
    }
    ventana_previa_ = ventana;  // the shadow now holds this draw's window words (or zeros)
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
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, bloque_compartidas_, kBloqueCompartidas);
      dkCmdBufBindUniformBuffer(cmd, DkStage_Geometry, 2, bloque_compartidas_, kBloqueCompartidas);
      g_.ubo[2] = bloque_compartidas_;
    }
  } else {
  // Only the registers each shader reads (EntradaShader::constantes_bytes); the copy is reused while their
  // generation and the slot are the same and it covers what this shader needs. The deferred sky always gets its own
  // copies (they stay as they are until it is replayed).
  if (constantes_trabajo_ != trabajo_ || es_cielo) {
    constantes_trabajo_ = trabajo_;
    constantes_vs_generacion_ = constantes_ps_generacion_ = UINT64_MAX;
  }
  if (constantes_vs_generacion_ != p.generacion_constantes_vs || bytes_vs > constantes_vs_bytes_) {
    const deko::Subida s = nucleo_.Reservar(std::max(bytes_vs, kUboBytesVs), DK_UNIFORM_BUF_ALIGNMENT);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memcpy(s.cpu, r + kRegConstantesVs, bytes_vs);
    constantes_vs_gpu_ = s.gpu;
    constantes_vs_generacion_ = p.generacion_constantes_vs;
    constantes_vs_bytes_ = bytes_vs;
  }
  if (ps && (constantes_ps_generacion_ != p.generacion_constantes_ps || bytes_ps > constantes_ps_bytes_)) {
    const deko::Subida s = nucleo_.Reservar(std::max(bytes_ps, kUboBytesPs), DK_UNIFORM_BUF_ALIGNMENT);
    if (!s) {
      return Rechazar(13, "no room in the upload ring");
    }
    std::memcpy(s.cpu, r + kRegConstantesPs, bytes_ps);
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
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 2, compartidas_gpu_, kUboBytesCompartidas);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Geometry, 2, compartidas_gpu_, kUboBytesCompartidas);
    g_.ubo[2] = compartidas_gpu_;
  }
  }

  // --- The draw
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
    ++cielo_aplazados_;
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
    const bool variantes = repetir && n_texturas && elementos <= 6 && REXCVAR_GET(fh1_dk_perfil_variantes);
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
    const bool barrera = marcar && (dibujos_en_pase_ == 0) && REXCVAR_GET(fh1_dk_perfil_barrera);
    MarcarPasoBarrera(18);
    for (uint32_t k = 0; k < n_veces; ++k) {
      const uint32_t vez = veces[k];
      const DkGpuAddr marca_vez = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
      if (vez == 2 || vez == 3) {
        std::array<DkResHandle, 32> otras = texturas;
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
          dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        }
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_vez);
      }
      // fh1_dk_saltar_vs: the draw is not emitted; the first of each listed VS logs what it would have drawn.
      static const std::vector<uint64_t> saltar = [] {
        std::vector<uint64_t> v;
        const std::string lista = REXCVAR_GET(fh1_dk_saltar_vs);
        for (size_t i = 0; i < lista.size();) {
          const size_t fin = std::min(lista.find(',', i), lista.size());
          if (fin > i) {
            v.push_back(std::strtoull(lista.substr(i, fin - i).c_str(), nullptr, 16));
          }
          i = fin + 1;
        }
        return v;
      }();
      const uint64_t huella_vs = p.vs->shader->huella;
      if (!saltar.empty() && std::find(saltar.begin(), saltar.end(), huella_vs) != saltar.end()) {
        if (saltados_vs_.insert(huella_vs).second) {
          REXLOG_WARN("[deko3d] skipped (fh1_dk_saltar_vs): VS {:016X} PS {:016X}, primitive {}, {} {}, vmin {}, "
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
          REXLOG_WARN("[deko3d]   its nonzero shared constant words:{}", linea);
        }
        ++saltados_vs_cuenta_;
      } else if (con_indices) {
        dkCmdBufDrawIndexed(cmd, primitiva, n_indices, 1, 0, -int32_t(vmin), 0);
      } else {
        dkCmdBufDraw(cmd, primitiva, cuenta, 1, 0, 0);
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
        dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, texturas.data(), n_texturas);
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
  ++dibujados_;
  // fh1_nativo_omitir_resueltas_repetidas: the pass's targets hold other texels now, so a resolve of one of them is
  // not the copy it last made (the stamp is what invalidates ImagenDk::ultima_copia; a draw that wrote nothing is
  // stamped too, which only costs the copy that would have been skipped).
  for (ImagenDk* destino : imagenes_pase_) {
    if (destino) {
      Escribio(*destino);
    }
  }
  cortar_etapa(5);
  if (medir) {
    ns_grabando_ += deko::AhoraNs() - inicio_ns - (nucleo_.NsEsperandoValla() - espera_inicio_ns);
    ++dibujos_medidos_;
  }
  return true;
}

}  // namespace fh1::nativo
