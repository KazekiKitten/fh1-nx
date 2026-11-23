#include <atomic>
// FH1-nx - deko3d renderer: frames and work slots, render targets, copies (resolve and clear), the output pass with
// the game's gamma ramp, the DKSH cache file and the statistics. See fh1_dk_render.h.

#include "fh1_dk_destinos.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/graphics/registers.h>
#include <rex/graphics/xenos.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#ifndef FH1_REPLAY
#include <rex/ui/presenter.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <utility>

#include <unistd.h>  // fsync

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_compilador.h"
#include "fh1_dk_base.h"
#ifndef FH1_REPLAY
#include "fh1_dk_presentador.h"
#endif
#include "fh1_dk_render.h"
#include "fh1_nativo_shaders.h"
#include "fh1_nativo_xenos.h"
#include "fh1_shader_library.h"

// Settings of the renderer that the game hooks also read (fh1_nativo_ganchos.cpp). The Vulkan build defines them
// in fh1_nativo_dibujos.cpp, which this build leaves out: same names, types and defaults.
REXCVAR_DEFINE_BOOL(fh1_nativo_ps_solo_alfa, true, "FH1",
                    "Renderizador nativo: en las pasadas sin destino de color, el pixel shader sin las escrituras "
                    "de color (queda la prueba de alfa)");
REXCVAR_DEFINE_INT32(fh1_nativo_ps_solo_alfa_alternar_s, 0, "FH1",
                     "Renderizador nativo (prueba): con N > 0 alterna cada N segundos el pixel shader con y sin las "
                     "escrituras de color en las pasadas sin color");
REXCVAR_DEFINE_BOOL(fh1_sombras_sin_vegetacion, true, "FH1",
                    "No dibujar en el mapa de sombras lo que lleva prueba de alfa: arboles, arbustos y vallas de "
                    "alambre. Los arboles dejan de proyectar sombra");
// The same as the Vulkan build's (fh1_nativo_destinos.cpp), read once.
REXCVAR_DEFINE_BOOL(fh1_nativo_rampa_gamma, true, "FH1",
                    "Renderizador nativo: aplica en la salida la rampa de gamma que carga el juego, como la pantalla "
                    "de la Xbox 360 (sin ella, los medios tonos y las sombras salen mas oscuros). false: la imagen tal "
                    "cual, como antes de la build 137")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// The same as the Vulkan build's (fh1_nativo_destinos.cpp).
REXCVAR_DEFINE_INT32(fh1_nativo_leer_resueltas_texels, 4096, "FH1",
                     "Renderizador nativo: las texturas resueltas de hasta estos texels se copian "
                     "tambien a la memoria del invitado, que el juego lee para su exposicion (0 = "
                     "ninguna; 4096 = 64x64, las que usa la exposicion; 57600 = 320x180)");
REXCVAR_DEFINE_BOOL(fh1_nativo_omitir_resueltas_repetidas, true, "FH1",
                    "Renderizador nativo: no repetir una resolucion que la textura ya tiene. Si el juego pide copiar la "
                    "misma region del mismo origen al mismo sitio otra vez y nada ha escrito ni el origen ni la textura "
                    "desde la anterior, la copia no se hace (es identica, texel a texel; el recuento de 'resolves "
                    "skipped as repeats' del informe dice cuantas se ahorran). false = copiar siempre");
REXCVAR_DEFINE_BOOL(fh1_nativo_saltar_borrados_repetidos, true, "FH1",
                    "Renderizador nativo (20/09 noche): saltarse un borrado cuando el destino ya esta borrado "
                    "con ese mismo valor y no se ha dibujado nada desde entonces. No cambia ni un pixel; "
                    "'borrados saltados' en el informe C2 dice cuantos se ahorran");
REXCVAR_DEFINE_BOOL(fh1_nativo_resolver_sin_copia, true, "FH1",
                    "Renderizador nativo (17/09, build 154; por defecto desde la 161, medido en consola: -2,36 ms "
                    "de los 7,41 de copias): al resolver un destino entero a una textura del mismo "
                    "tamano y formato, intercambia las imagenes en vez de copiar los pixeles");
REXCVAR_DEFINE_BOOL(fh1_nativo_intercambiar_sin_borrado, true, "FH1",
                    "Renderizador nativo (20/09): intercambiar la imagen tambien cuando la orden de resolve no "
                    "borra el destino. Se lleva por delante la copia de 1600x1600 del segundo mapa de sombras "
                    "(2,4 ms reales). Si el juego dibuja encima sin borrar, se restaura");
REXCVAR_DEFINE_BOOL(fh1_nativo_sombra_minimo, true, "FH1",
                    "Renderizador nativo (25/09, build 184): el mapa de sombras del mundo ya no se restaura copiando "
                    "1600x1600; los coches se dibujan sobre el destino borrado y el mundo muestrea el minimo de las dos "
                    "texturas. Misma imagen. Necesita la biblioteca con tfetch2DSombraMin. Se comprueba sola. false = "
                    "copiar como antes");
REXCVAR_DECLARE(bool, fh1_nativo_pcf_barato);  // fh1_dk_dibujos.cpp
REXCVAR_DEFINE_BOOL(fh1_nativo_frontal_perezoso, true, "FH1",
                    "Renderizador nativo (25/09, build 184): el Swap pinta el frontal desde su destino de render en vez "
                    "de copiarlo antes a la textura. Misma imagen; con FXAA se copia como siempre. false = copiar "
                    "siempre");
// deko3d only.
REXCVAR_DEFINE_BOOL(fh1_dk_borrar_area_util, true, "FH1",
                    "deko3d: los borrados solo cubren las filas que el juego usa del destino (la escena de 1280x720 "
                    "vive en un destino de 1280x1280); si algo llega mas abajo, esa banda se borra antes. Misma imagen. "
                    "false = borrar el destino entero");
REXCVAR_DEFINE_BOOL(fh1_dk_borrado_color_aplazado, true, "FH1",
                    "deko3d: el borrado de un destino de color se hace al volver a usarlo, como el de profundidad (y "
                    "deja pintar el frontal desde el destino). false = se borra en el acto");
REXCVAR_DEFINE_BOOL(fh1_dk_borrado_z_aplazado, true, "FH1",
                    "deko3d: el borrado de una profundidad se hace al volver a usarla para dibujar, justo despues de "
                    "enlazarla, para que el ZCULL (que deko3d tira al cambiar de profundidad) empiece el pase valido. "
                    "false = se borra en el acto");
REXCVAR_DEFINE_BOOL(fh1_dk_compresion_profundidad, true, "FH1",
                    "deko3d: los destinos de profundidad (y sus texturas resueltas) con compresion por hardware: menos "
                    "ancho de banda en la escena y borrados casi gratis. Sus copias van por el motor 3D. false = sin "
                    "comprimir, como antes")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_compresion_color, true, "FH1",
                    "deko3d: los destinos de color con compresion por hardware (DkImageFlags_HwCompression), como "
                    "SwitchWakerHD. false = sin comprimir")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_msaa, 0, "FH1",
                     "deko3d: el MSAA del juego, como opcion (docs/msaa-plan.md). 0: apagado, un muestreo por pixel. 2: los pases que el juego dibuja con MSAA (la escena a 4x, los reflejos a 2x) se dibujan "
                     "a 2x. 4 (por defecto del 2026-11-16 al 2026-11-18; desde entonces el defecto es 0 y el suavizado es SMAA, fh1_antialiasing): a los muestreos del juego. Cuesta GPU (ancho de banda de los destinos) y 45-75 MB de "
                     "imagenes; las copias que leen esos destinos promedian las muestras en el motor 3D. En vivo: el cambio (el menu) se "
                     "aplica al final del siguiente Swap")
    .range(0, 4)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
// What the menu asked for (fh1_msaa's change callback): RenderDk takes it at the end of a Swap.
static std::atomic<int32_t> g_msaa_pedido{0};
static int32_t NormalizarMsaa(int64_t n) { return n <= 0 ? 0 : n <= 2 ? 2 : 4; }
REXCVAR_DEFINE_INT32(fh1_dk_subida_mb, 32, "FH1",
                     "deko3d: MB del anillo de subida por ranura de trabajo (vertices, indices, constantes y "
                     "texturas). Si un fotograma no cabe se envia y sigue en la siguiente ranura")
    .range(8, 128)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_cuelgue_s, 0, "FH1",
                     "deko3d: segundos que la valla de una ranura puede tardar antes de dar la GPU por colgada "
                     "(informe de fh1_dk_progreso_gpu y fin del proceso). 0 = esperar siempre")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_esperar_cada_trabajo, false, "FH1",
                    "deko3d: esperar la valla de cada trabajo nada mas enviarlo (con fh1_dk_cuelgue_s), para que la CPU "
                    "no grabe nada mientras la GPU lo ejecuta")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_desatar_al_cerrar, false, "FH1",
                    "deko3d: al cerrar cada trabajo, antes de su valla, desatar los destinos de render: ni el "
                    "TiledCacheFlush de la valla ni el inicio del trabajo siguiente tocan los destinos del anterior")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_conservar_resueltas, false, "FH1",
                    "deko3d: una textura resuelta que otro tamano o formato desplaza de su direccion se guarda y se "
                    "reutiliza cuando vuelve, en vez de destruirla y crear otra imagen (FH1 las alterna cada fotograma)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_copias_3d, false, "FH1",
                    "deko3d: las resoluciones de color que el juego lee de vuelta tambien por el motor 3D (Copiar3D), "
                    "no por el motor de copias: este no convierte formatos (un destino RGBA16F a una textura RGBA8) ni "
                    "lee superficies comprimidas")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_barrera_cada_evento, false, "FH1",
                    "deko3d: con fh1_dk_progreso_gpu, una barrera completa antes de la marca de cada dibujo y cada "
                    "copia: la primera marca que no llega va justo detras de lo que no termina")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Dynamic resolution (blur-nx's governor: surfaces.cpp there). The screen-sized targets and the textures resolved from
// them are made at a fraction of the game's size (a multiple of 1/16, so the 256-row tile bands stay whole), the output
// pass upscales; the scale follows the GPU's time a frame.
REXCVAR_DEFINE_BOOL(fh1_dk_dr, true, "FH1",
                    "Dynamic resolution: the 3D image between fh1_dk_dr_min of 720 lines and 720, by the GPU's time a "
                    "frame (blur-nx's rule: down when above fh1_dk_dr_ms, up after fitting fh1_dk_dr_up_s). Live")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_ms, 34.5, "FH1", "Dynamic resolution: the GPU time a frame it keeps under (blur-nx: 34.5)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_min, 0.7, "FH1",
                      "Dynamic resolution: the lowest scale, 0.5 to 1 (the menu: 0.5, 0.6, 0.65, 0.7, 0.75, 0.85, 0.9); steps of 1/16 "
                      "above it")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_up_s, 1.0, "FH1", "Dynamic resolution: seconds of fitting before a step up (blur-nx: 1)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
// The game hooks (app/pinyon graphics_hooks.cpp) ask whether dynamic resolution is on: the motion blur goes off with it.
bool Fh1EscalaDinamicaActiva() { return REXCVAR_GET(fh1_dk_dr); }
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_nitidez, 0.6, "FH1",
                      "Dynamic resolution: sharpening of the upscaled picture (0 off, 0.6 default, 2 hard); only while the 3D image is "
                      "below full size and FXAA is off. Live")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fh1_dk_dr_mantener, 15, "FH1",
                     "Dynamic resolution: Swaps after a change of scale in which the last picture stays on the screen while the "
                     "frames settle (the world flashed black and white at each change, 2026-11-19; a flash can harm people "
                     "with photosensitive epilepsy). 0: show every frame. Live")
    .range(0, 60)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(fh1_dk_copias_union, true, "FH1",
                    "deko3d: las tres bandas (1280x256, 256, 208) en que FH1 resuelve la escena a una textura, una tras "
                    "otra sin dibujos entre medias, se copian de una vez con la primera una vez vista la cadena; las otras "
                    "dos se saltan mientras nada haya escrito esas filas. false: una copia por banda, como hasta la "
                    "build veinte22")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_copias_sin_barrera, true, "FH1",
                    "deko3d: dos copias del motor 3D seguidas que no se tocan (ni el origen ni el destino de una es el "
                    "origen o el destino de la otra) van sin la barrera de fragmentos entre ellas. false: una barrera "
                    "antes de cada copia, como hasta la build veinte20")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_envio_parcial, 0, "FH1",
                     "deko3d: envia a la GPU lo grabado cada tantos dibujos, sin cerrar el trabajo (EnviarParcial), para "
                     "que la GPU empiece el fotograma mientras el hilo de grabacion graba el resto. 0: se envia al final "
                     "del trabajo, como hasta la build veinte20")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_dibujos_por_trabajo, 0, "FH1",
                     "deko3d: cierra y envia el trabajo cada tantos dibujos (0: no); con fh1_dk_esperar_cada_trabajo "
                     "la espera de su valla dice que trabajo no termina")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_volcar_copia, -1, "FH1",
                     "deko3d: tras la copia (resolve) numero N de cada fotograma, guarda su destino de render y su "
                     "textura (fh1_dk_volcar_carpeta/copyN_*.bin); -1 = nunca. Y registra las copias del primer fotograma")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(fh1_dk_volcar_antes, "", "FH1",
                      "deko3d: numeros de copia (separados por comas) antes de las que se guarda su destino de render "
                      "(fh1_dk_volcar_carpeta/copyN_before.bin), en el primer fotograma")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(fh1_dk_volcar_pases, "", "FH1",
                      "deko3d: numeros de pase (pase_serie, el registro de fh1_dk_volcar_copia) al final de los que se "
                      "guardan sus destinos de color (passN_<i>.bin), en el primer fotograma")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_STRING(fh1_dk_volcar_carpeta, "sdmc:/switch/fh1-nx/replay/resolved", "FH1",
                      "deko3d: la carpeta de fh1_dk_volcar_copia")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_progreso_gpu, false, "FH1",
                    "deko3d: una marca de tiempo de la GPU tras cada dibujo, para saber en cual se cuelga")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_perfil_gpu_s, 20, "FH1",
                     "deko3d: cada cuantos segundos se mide un fotograma dibujo a dibujo en la GPU (una marca de tiempo "
                     "antes y despues de cada dibujo; ese fotograma va algo mas lento) para el informe de pases y "
                     "shaders mas caros. 0 = nunca");
// FH1-nx: the replay NRO runs a dozen frames in a second or two, under the 10 s interval: 0 reports every frame.
REXCVAR_DEFINE_INT32(fh1_dk_informe_s, 10, "FH1",
                     "deko3d: seconds between the renderer's statistics reports in the log (per frame and per draw "
                     "costs). 0 = every frame (the replay)");
REXCVAR_DEFINE_BOOL(fh1_dk_perfil_barrera, true, "FH1",
                    "deko3d: en el fotograma medido, el primer dibujo de cada pase se mide despues de que la GPU acabe "
                    "todo lo anterior (una barrera completa), para no contarle trabajo ajeno (copias, borrados, esperas)");
REXCVAR_DEFINE_BOOL(fh1_dk_perfil_variantes, true, "FH1",
                    "deko3d: en el fotograma medido, los dibujos a pantalla completa con texturas que se pueden repetir "
                    "se dibujan ademas con el sampler 0, con texturas vacias de 1x1 y escribiendo solo el destino 0, "
                    "antes de su copia real: que parte de su coste es el muestreo, la lectura o la salida");
REXCVAR_DEFINE_INT32(fh1_dk_geometria_mb, 64, "FH1",
                     "deko3d: MB para los vertices e indices que se repiten entre fotogramas (fh1_dk_geometria.h): "
                     "un rango visto dos veces con el mismo contenido (XXH3) se queda y los dibujos siguientes lo usan "
                     "sin copiarlo ni convertirlo. 0 = apagado, todo al anillo como antes")
    .range(0, 256)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_geometria_muestreo, true, "FH1",
                    "deko3d: los rangos guardados se recomprueban leyendo 1 de cada fh1_dk_geometria_fases lineas de "
                    "64 bytes (rotando, asi cada linea se lee al menos cada fh1_dk_geometria_fases fotogramas) mas la "
                    "primera y la ultima, en vez de todo. Las 20000 primeras comprobaciones hacen tambien la huella "
                    "completa: con un solo desacuerdo se apaga solo. false = huella completa cada fotograma")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_geometria_fases, 8, "FH1",
                     "deko3d, con fh1_dk_geometria_muestreo: en cuantas fases se reparten las lineas de un rango "
                     "guardado (2-16). Cada fotograma se lee una: 8 lee 1/8 de los bytes, 16 la mitad de eso. Un "
                     "rango reescrito entero se ve al fotograma siguiente con cualquier valor; un cambio de pocas "
                     "lineas, en hasta este numero de fotogramas")
    .range(2, 16)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_geometria_intervalo_max, 4, "FH1",
                     "deko3d: un rango guardado que una comprobacion encuentra igual se da por bueno sin comprobarlo "
                     "en sus fotogramas siguientes, el intervalo doblandose con cada comprobacion igual hasta este "
                     "numero de fotogramas (4 desde el 2026-10-29: 2 MB -> 0,6-1,1 MB de huellas por fotograma en la "
                     "consola, sin defectos vistos; 1: cada fotograma). Un cambio lo devuelve a cada fotograma; un "
                     "rango que el juego reescribe de vez en cuando puede verse con sus vertices anteriores hasta este "
                     "numero de fotogramas")
    .range(1, 16)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" void RexSwitchPerfCount(unsigned id);

// The 30 FPS guard (fh1_guardia_30) lives in fh1_recorte_sombras.cpp.
// FH1-nx: the game has resolved its shadow mask at least once (shadows off waits for it: graphics_hooks.cpp).
static std::atomic<bool> g_mascara_sombras_vista{false};
bool Fh1MascaraSombrasVista() { return g_mascara_sombras_vista.load(std::memory_order_relaxed); }

namespace fh1::guardia30 {
void Latir(double ms);
}  // namespace fh1::guardia30

namespace fh1::nativo {

// Guest waits handled by the ring thread (fh1_nativo_peticion.h). The Vulkan build defines it in
// fh1_nativo_dibujos.cpp; this build has no upload deduplication yet.
std::atomic<uint32_t> g_sincronizaciones_anillo{0};

namespace {

namespace gr = rex::graphics;
namespace xenos = rex::graphics::xenos;
#ifndef FH1_REPLAY
using deko::ContextoSalidaDeko3d;
#endif

constexpr uint32_t kAltoMaximoDestino = 2048;
constexpr uint32_t kRanuras = 3;
// Read-backs per work slot: a frame has two of 64x64 (32 KB); room for 16 of them.
constexpr uint32_t kBytesLecturaRanura = 256u << 10;
// The shadow map (fh1_nativo_sombra_minimo): its side, and the clean cycles watched before applying (~10 s of race).
constexpr uint32_t kLadoSombras = 1600;
constexpr uint64_t kSombraMinimoCiclos = 300;
// GPU timestamps per work slot (16 bytes each in the core's report block) and the end-of-work category.
constexpr uint32_t kMarcasPorRanura = 384;  // a heavy frame has 40 copies, 45 clears and 100+ pass changes: at 128 the last marks were absorbed by "copies"
constexpr uint8_t kGpuFin = 0xFF;

// With 4-byte texels, DesplazamientoMosaico2D(x, y, pitch, 2) is
// (((x >> 5) + (y >> 5) * (pitch aligned to 32 >> 5)) << 12) + table[(y & 31) * 32 + (x & 31)]:
// the part inside the 32x32 tile does not depend on the pitch (the Vulkan path's TablaMosaico2DTexel4).
const std::array<uint16_t, 1024>& TablaMosaico2DTexel4() {
  static const std::array<uint16_t, 1024> tabla = [] {
    std::array<uint16_t, 1024> t{};
    for (int32_t y = 0; y < 32; ++y) {
      for (int32_t x = 0; x < 32; ++x) {
        t[size_t(y) * 32 + size_t(x)] = uint16_t(DesplazamientoMosaico2D(x, y, 32, 2));
      }
    }
    return t;
  }();
  return tabla;
}

// Direct3D 11 16.8 fixed point with rounding, like ui::FloatToD3D11Fixed16p8.
int32_t Fijo16p8(float valor) {
  if (!(std::abs(valor) >= 1.0f / 512.0f)) {
    return 0;
  }
  const double escalado = std::clamp(double(valor) * 256.0, -2147483392.0, 2147483392.0);
  return int32_t(std::lround(escalado));
}

int32_t ExtenderSigno15(uint32_t valor) { return int32_t(valor << 17) >> 17; }

DkImageView VistaCompleta(const DkImage& imagen) {
  DkImageView v;
  dkImageViewDefaults(&v, &imagen);
  return v;
}

std::filesystem::path RutaCache() { return rex::filesystem::GetExecutableFolder() / "cache" / "fh1_dksh.bin"; }

// ---- The output pass's shaders (GLSL for uam). The same work as the Vulkan path's fh1_salida_rampa_gamma.frag
// (see it for the reasons): a full-screen triangle, the source's texel, and the game's ramp.
constexpr const char* kVsSalida = R"(#version 460
void main() {
  vec2 p = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";

// The ramp is a 256x1 texture, not a uniform array: each pixel indexes it with its own color, and a uniform array
// indexed by a different value in every lane of a warp is read one lane at a time (the constant cache serializes
// divergent addresses). It cost 2.3-2.5 ms per frame at 307.2 MHz.
constexpr const char* kFsRampa = R"(
layout(binding = 0) uniform sampler2D origen;
layout(binding = 1) uniform sampler2D tabla;
layout(std140, binding = 0) uniform Rampa {
  vec4 mezcla;   // saturacion, vibracion, 1 / gamma (GRADUACION)
  vec4 efectos;  // vineta, lineas (GRADUACION)
  ivec4 desplazamiento;
  vec4 inverso;
} rampa;
layout(location = 0) out vec4 color;

const vec3 kPesosLuma = vec3(0.299, 0.587, 0.114);

float Luma(vec2 uv) { return dot(textureLod(origen, uv, 0.0).rgb, kPesosLuma); }

vec3 Fxaa(vec2 uv) {
  vec2 paso = rampa.inverso.xy;
  vec3 rgb_centro = textureLod(origen, uv, 0.0).rgb;
  float luma_centro = dot(rgb_centro, kPesosLuma);
  float luma_no = Luma(uv + vec2(-paso.x, -paso.y));
  float luma_ne = Luma(uv + vec2(paso.x, -paso.y));
  float luma_so = Luma(uv + vec2(-paso.x, paso.y));
  float luma_se = Luma(uv + vec2(paso.x, paso.y));
  float luma_min = min(luma_centro, min(min(luma_no, luma_ne), min(luma_so, luma_se)));
  float luma_max = max(luma_centro, max(max(luma_no, luma_ne), max(luma_so, luma_se)));
  if (luma_max - luma_min < max(0.0833, luma_max * 0.166)) {
    return rgb_centro;
  }
  vec2 direccion = vec2(-((luma_no + luma_ne) - (luma_so + luma_se)), (luma_no + luma_so) - (luma_ne + luma_se));
  float reduccion = max((luma_no + luma_ne + luma_so + luma_se) * (0.25 * 0.125), 1.0 / 128.0);
  float inversa_min = 1.0 / (min(abs(direccion.x), abs(direccion.y)) + reduccion);
  direccion = clamp(direccion * inversa_min, vec2(-8.0), vec2(8.0)) * paso;
  vec3 rgb_a = 0.5 * (textureLod(origen, uv + direccion * (1.0 / 3.0 - 0.5), 0.0).rgb +
                      textureLod(origen, uv + direccion * (2.0 / 3.0 - 0.5), 0.0).rgb);
  vec3 rgb_b = rgb_a * 0.5 + 0.25 * (textureLod(origen, uv + direccion * -0.5, 0.0).rgb +
                                     textureLod(origen, uv + direccion * 0.5, 0.0).rgb);
  float luma_b = dot(rgb_b, kPesosLuma);
  return (luma_b < luma_min || luma_b > luma_max) ? rgb_a : rgb_b;
}

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy) - rampa.desplazamiento.xy;
  vec3 texel;
#if FXAA
  texel = Fxaa((vec2(uvec2(pixel)) + 0.5) * rampa.inverso.xy);
#elif EXACTA
  texel = texelFetch(origen, pixel, 0).rgb;
#elif NITIDEZ
  {
    // The upscale of a dynamic resolution image (bilinear is soft): the sample plus its difference from the four neighbours of
    // the source's own texels (strength rampa.inverso.z), kept inside their range so no halo rings.
    const vec2 uv = (vec2(uvec2(pixel)) + 0.5) * rampa.inverso.xy;
    const vec2 t = 1.0 / vec2(textureSize(origen, 0));
    const vec3 c0 = textureLod(origen, uv, 0.0).rgb;
    const vec3 n = textureLod(origen, uv + vec2(0.0, -t.y), 0.0).rgb;
    const vec3 s = textureLod(origen, uv + vec2(0.0, t.y), 0.0).rgb;
    const vec3 e = textureLod(origen, uv + vec2(t.x, 0.0), 0.0).rgb;
    const vec3 w = textureLod(origen, uv + vec2(-t.x, 0.0), 0.0).rgb;
    const vec3 mn = min(c0, min(min(n, s), min(e, w)));
    const vec3 mx = max(c0, max(max(n, s), max(e, w)));
    texel = clamp(c0 + rampa.inverso.z * (c0 - 0.25 * (n + s + e + w)), mn, mx);
  }
#else
  texel = textureLod(origen, (vec2(uvec2(pixel)) + 0.5) * rampa.inverso.xy, 0.0).rgb;
#endif
#if RAMPA
  ivec3 i = ivec3(texel * 255.0 + 0.5);
  vec3 c = vec3(texelFetch(tabla, ivec2(i.r, 0), 0).r, texelFetch(tabla, ivec2(i.g, 0), 0).g,
                texelFetch(tabla, ivec2(i.b, 0), 0).b);
#else
  vec3 c = texel;
#endif
#if GRADUACION
  float luma = dot(max(c, 0.0), vec3(0.2126, 0.7152, 0.0722));
  c = mix(vec3(luma), c, rampa.mezcla.x);
  float saturado = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
  c = mix(vec3(luma), c, 1.0 + rampa.mezcla.y * (1.0 - clamp(saturado, 0.0, 1.0)));
  c = pow(max(c, vec3(0.0001)), vec3(rampa.mezcla.z));
  vec2 uv = (vec2(uvec2(pixel)) + 0.5) * rampa.inverso.xy;
  float v = rampa.efectos.x;
  c *= (1.0 - v * max(0.0, 1.0 - uv.y / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.y) / 0.42)) *
       (1.0 - v * max(0.0, 1.0 - uv.x / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.x) / 0.42));
  if ((uint(pixel.y) % 3u) == 0u) {
    c *= 1.0 - rampa.efectos.y * 0.7;
  }
  c = clamp(c, 0.0, 1.0);
#endif
  color = vec4(c, 1.0);
}
)";

// The 3D engine's copies (Copiar3D): the source's texel at this pixel plus the offset, as color or as depth.
// FH1-nx: escala is the resolve's exponent bias, 2^copy_dest_exp_bias on all four channels (the SDK's
// fh1_native_resolve_memory.cs.hlsl): FH1 resolves its 7e3 scene with -2 and its float bloom and luminance levels
// with -4 (Pinyon Shift's rendering findings, "Resolves").
constexpr const char* kFsCopiaColor = R"(#version 460
layout(binding = 0) uniform sampler2D origen;
layout(std140, binding = 0) uniform Copia {
  ivec4 desplazamiento;
  vec4 escala;
} copia;
layout(location = 0) out vec4 color;
void main() {
  color = texelFetch(origen, ivec2(gl_FragCoord.xy) + copia.desplazamiento.xy, 0) * copia.escala;
}
)";
// Dynamic resolution: a colour copy between two scales: the source's rectangle (in its own pixels) stretched, bilinear, over the
// destination's. Four texel fetches, so it does not depend on the sampler; the exponent bias is the same multiplier.
constexpr const char* kFsCopiaEstirada = R"(#version 460
layout(binding = 0) uniform sampler2D origen;
layout(std140, binding = 0) uniform Copia {
  vec4 rect_origen;   // x, y, width, height in the source's pixels
  vec4 rect_destino;  // x, y, width, height in the destination's pixels
  vec4 escala;
} copia;
layout(location = 0) out vec4 color;
void main() {
  const vec2 p = (gl_FragCoord.xy - copia.rect_destino.xy) / copia.rect_destino.zw;
  const vec2 s = copia.rect_origen.xy + p * copia.rect_origen.zw - 0.5;
  const ivec2 i0 = ivec2(floor(s));
  const vec2 f = s - vec2(i0);
  const ivec2 lo = ivec2(copia.rect_origen.xy);
  const ivec2 hi = lo + ivec2(copia.rect_origen.zw) - 1;
  const vec4 c00 = texelFetch(origen, clamp(i0, lo, hi), 0);
  const vec4 c10 = texelFetch(origen, clamp(i0 + ivec2(1, 0), lo, hi), 0);
  const vec4 c01 = texelFetch(origen, clamp(i0 + ivec2(0, 1), lo, hi), 0);
  const vec4 c11 = texelFetch(origen, clamp(i0 + ivec2(1, 1), lo, hi), 0);
  color = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y) * copia.escala;
}
)";
constexpr const char* kFsCopiaProfundidad = R"(#version 460
layout(binding = 0) uniform sampler2D origen;
layout(std140, binding = 0) uniform Copia {
  ivec4 desplazamiento;
} copia;
void main() {
  gl_FragDepth = texelFetch(origen, ivec2(gl_FragCoord.xy) + copia.desplazamiento.xy, 0).r;
}
)";

// fh1_msaa: the same copies of a multisampled source. color: sample .y of .x (>= 0), or all of them averaged (-1: the
// resolve's sample select 4, 5 or 6); depth: sample 0, as the Xenos resolves it.
constexpr const char* kFsCopiaColorMs = R"(#version 460
layout(binding = 0) uniform sampler2DMS origen;
layout(std140, binding = 0) uniform Copia {
  ivec4 desplazamiento;
  vec4 escala;
  ivec4 muestras;
} copia;
layout(location = 0) out vec4 color;
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy) + copia.desplazamiento.xy;
  vec4 c;
  if (copia.muestras.y >= 0) {
    c = texelFetch(origen, p, copia.muestras.y);
  } else {
    c = vec4(0.0);
    for (int i = 0; i < copia.muestras.x; ++i) {
      c += texelFetch(origen, p, i);
    }
    c /= float(copia.muestras.x);
  }
  color = c * copia.escala;
}
)";
constexpr const char* kFsCopiaProfundidadMs = R"(#version 460
layout(binding = 0) uniform sampler2DMS origen;
layout(std140, binding = 0) uniform Copia {
  ivec4 desplazamiento;
} copia;
void main() {
  gl_FragDepth = texelFetch(origen, ivec2(gl_FragCoord.xy) + copia.desplazamiento.xy, 0).r;
}
)";

constexpr uint32_t kRampaExacta = 1, kRampaGraduacion = 2, kRampaFxaa = 4, kRampaNitidez = 8;
constexpr uint32_t kBytesUboRampa = 4 * 16;  // mezcla, efectos, desplazamiento, inverso (the ramp is a texture)

}  // namespace

// ---- Construction

RenderDk::RenderDk(deko::BaseDeko3d& proveedor, rex::memory::Memory* memoria, const fh1::deko::PaqueteGlsl& paquete)
    : proveedor_(proveedor), paquete_(paquete), compilador_(proveedor.compilador()), memoria_(memoria) {
  // fh1_msaa is live: the menu's change reaches AplicarMsaaPedido through g_msaa_pedido.
  msaa_ = NormalizarMsaa(REXCVAR_GET(fh1_msaa));
  ms_usado_ = msaa_ > 0;
  g_msaa_pedido.store(msaa_, std::memory_order_relaxed);
  {
    static const bool registrado = [] {
      rex::cvar::RegisterChangeCallback("fh1_msaa", [](std::string_view, std::string_view valor) {
        g_msaa_pedido.store(NormalizarMsaa(std::strtol(std::string(valor).c_str(), nullptr, 10)),
                            std::memory_order_relaxed);
      });
      return true;
    }();
    (void)registrado;
  }
  deko::ConfigNucleo config;
  config.ranuras = kRanuras;
  config.mb_subida = uint32_t(REXCVAR_GET(fh1_dk_subida_mb));
  config.kb_comandos = 2048;
  config.kb_previos = 512;
  // 24 MB (was 16, 11.2 MB used in veinte39 with the p4 variants): the output-mask variants (fh1_dk_vs_salidas) are more code,
  // and the block is bump allocated. 8 MB of the process heap's ~67 MB of room at its top.
  config.mb_codigo = 24;
  config.mb_trozo_imagenes = 32;
  config.descriptores_imagen = 16384;
  config.descriptores_sampler = 1024;
  config.s_cuelgue = uint32_t(std::max(0, int(REXCVAR_GET(fh1_dk_cuelgue_s))));
  config.al_colgarse = [this] { InformeDeCuelgue(); };
  config.esperar_cada_trabajo = REXCVAR_GET(fh1_dk_esperar_cada_trabajo);
  if (REXCVAR_GET(fh1_dk_progreso_gpu)) {
    config.al_cerrar_previos = [this](DkCmdBuf previos) { MarcarPaso(previos, 2); };
  }
  nucleo_.Crear(proveedor_.dispositivo(), config);
  geometria_.Crear(nucleo_, uint32_t(REXCVAR_GET(fh1_dk_geometria_mb)), REXCVAR_GET(fh1_dk_geometria_muestreo),
                   uint32_t(REXCVAR_GET(fh1_dk_geometria_fases)),
                   uint32_t(REXCVAR_GET(fh1_dk_geometria_intervalo_max)));
  descriptores_por_liberar_.resize(kRanuras);
  lecturas_.resize(kRanuras);
  marcas_.resize(kRanuras);
  lectura_bloque_ = nucleo_.CrearBloqueLectura(kRanuras * kBytesLecturaRanura, "read-backs (per slot)");
  lectura_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(lectura_bloque_));
  lectura_gpu_ = dkMemBlockGetGpuAddr(lectura_bloque_);
  if (REXCVAR_GET(fh1_dk_perfil_gpu_s) > 0) {
    perfil_bloque_ = nucleo_.CrearBloqueLectura(kMarcasPerfil * 32, "per-draw GPU profile");
    perfil_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(perfil_bloque_));
    perfil_gpu_ = dkMemBlockGetGpuAddr(perfil_bloque_);
    perfil_marcas_.reserve(kMarcasPerfil);
    perfil_ns_ = deko::AhoraNs();
  }
  if (REXCVAR_GET(fh1_dk_progreso_gpu)) {
    progreso_bloque_ = nucleo_.CrearBloqueLectura(kProgreso * 16, "per-event GPU progress");
    progreso_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(progreso_bloque_));
    progreso_gpu_ = dkMemBlockGetGpuAddr(progreso_bloque_);
    progreso_.resize(kProgreso);
    barrera_cada_evento_ = REXCVAR_GET(fh1_dk_barrera_cada_evento);
  }
  rampa_gamma_ = REXCVAR_GET(fh1_nativo_rampa_gamma);
  for (uint32_t i = 0; i < 256; ++i) {
    const uint16_t v = uint16_t((i * 1023 + 127) / 255);
    rampa_juego_[i] = {v, v, v};
  }
  RecalcularRampa();

  // The DKSH cache: the console's own (cache/fh1_dksh.bin) and the one the PC tool made (tools/dksh_precompile)
  // next to the NRO, both; the console's entries win, and only they are saved again (cache_propia_).
  std::string motivo;
  bool propia = true;
  // The console's cache was cache/nfsmw_dksh.bin until the rename of 2026-10-26: taken over once, or everything the
  // console had compiled was compiled again (cars invisible while it was). If a new one was made meanwhile, the old
  // one is read too, after it, like the PC's.
  const std::filesystem::path antigua = RutaCache().parent_path() / "nfsmw_dksh.bin";
  {
    std::error_code error;
    if (!std::filesystem::exists(RutaCache(), error) && std::filesystem::exists(antigua, error)) {
      std::filesystem::rename(antigua, RutaCache(), error);
      REXLOG_INFO("[deko3d] DKSH cache {} renamed to {}{}", antigua.filename().string(), RutaCache().filename().string(),
                  error ? " (failed: " + error.message() + ")" : "");
    }
  }
  for (const std::filesystem::path& ruta :
       {RutaCache(), antigua, rex::filesystem::GetExecutableFolder() / "shadercache_dksh.bin"}) {
    std::ifstream f(ruta, std::ios::binary | std::ios::ate);
    const bool es_propia = std::exchange(propia, false);
    if (!f) {
      continue;
    }
    std::vector<uint8_t> datos(size_t(f.tellg()));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(datos.data()), std::streamsize(datos.size()));
    deko::CacheDksh leida;
    if (!f || !leida.Cargar(datos, motivo)) {
      REXLOG_WARN("[deko3d] DKSH cache {} not used: {}", ruta.string(), f ? motivo : "read error");
      continue;
    }
    size_t nuevas = 0;
    for (const auto& [clave, dksh] : leida.entradas()) {
      if (!cache_.Buscar(clave)) {
        cache_.Anadir(clave, dksh);
        ++nuevas;
      }
    }
    REXLOG_INFO("[deko3d] DKSH cache: {} entries from {} ({} new)", leida.size(), ruta.string(), nuevas);
    if (es_propia) {
      cache_propia_ = std::move(leida);
    }
  }
  if (!cache_.size()) {
    REXLOG_WARN("[deko3d] no DKSH cache: each shader is compiled on the console the first time it is used");
  }
  cache_guardada_ns_ = deko::AhoraNs();

  const deko::Compilador::Resultado vacio = compilador_.Compilar(false, "#version 460\nvoid main() {}\n");
  if (vacio.ok) {
    fs_vacio_valido_ = nucleo_.CargarShader(fs_vacio_, vacio.dksh, "empty fragment shader");
  }
  if (!fs_vacio_valido_) {
    REXLOG_ERROR("[deko3d] could not compile the empty pixel shader: {}", vacio.log);
  }
  CrearShadersSalida();
  CrearShadersGeometria();
  AsegurarTrabajo();
  CrearVacias();
  REXLOG_INFO("[deko3d] targets: stage P2 (videos, menus and title): {} MB of upload per slot, color compression "
              "{}, gamma ramp {}",
              config.mb_subida, REXCVAR_GET(fh1_dk_compresion_color) ? "ON" : "off", rampa_gamma_ ? "ON" : "off");
}

RenderDk::~RenderDk() {
  if (nucleo_.TrabajoAbierto()) {
    CerrarTrabajo();
  }
  nucleo_.EsperarGpu();
  GuardarCacheSiHaceFalta(true);
  if (guardando_.joinable()) {
    guardando_.join();
  }
  geometria_.Destruir();
  nucleo_.Destruir();
}

// ---- Point lists and rectangle lists (Renut's host geometry shaders)

namespace {

// The interface XenosRecomp's shaders share (FH1-nx's layout): 24 vec4 at locations 0-23 (TEXCOORD0-15, COLOR0-1,
// NORMAL0-2, TANGENT0, BINORMAL0, POSITION1), the point coordinate (vec2, 24) and size (float, 25).
std::string InterfazGeometria() {
  std::string t;
  for (int i = 0; i < 24; ++i) {
    t += "layout(location = " + std::to_string(i) + ") in vec4 e" + std::to_string(i) + "[];\n";
    t += "layout(location = " + std::to_string(i) + ") out vec4 s" + std::to_string(i) + ";\n";
  }
  t += "layout(location = 24) in vec2 e24[];\nlayout(location = 24) out vec2 s24;\n";
  t += "layout(location = 25) in float e25[];\nlayout(location = 25) out float s25;\n";
  // copiar(k): vertex k as it is; opuesto(a, b, c): a + b - c for every output.
  t += "void copiar(int k) {\n  gl_Position = gl_in[k].gl_Position;\n";
  for (int i = 0; i < 26; ++i) {
    t += "  s" + std::to_string(i) + " = e" + std::to_string(i) + "[k];\n";
  }
  t += "}\nvoid opuesto(int a, int b, int c) {\n"
       "  gl_Position = gl_in[a].gl_Position + gl_in[b].gl_Position - gl_in[c].gl_Position;\n";
  for (int i = 0; i < 26; ++i) {
    const std::string n = std::to_string(i);
    t += "  s" + n + " = e" + n + "[a] + e" + n + "[b] - e" + n + "[c];\n";
  }
  t += "}\n";
  return t;
}

}  // namespace

void RenderDk::CrearShadersGeometria() {
  // rectangle_list_gs.hlsl: the corner with the right angle starts the strip (in the given cyclic order, which keeps
  // the winding), and the fourth corner is the one across the diagonal from it.
  const std::string rectangulos = "#version 460\nlayout(triangles) in;\n"
                                  "layout(triangle_strip, max_vertices = 4) out;\n" +
                                  InterfazGeometria() + R"(
vec2 Pantalla(int k) { return gl_in[k].gl_Position.xy / gl_in[k].gl_Position.w; }
float Sesgo(vec2 p, vec2 a, vec2 b) { return abs(dot(a - p, b - p)); }
void main() {
  vec2 p0 = Pantalla(0), p1 = Pantalla(1), p2 = Pantalla(2);
  float s0 = Sesgo(p0, p1, p2), s1 = Sesgo(p1, p2, p0), s2 = Sesgo(p2, p0, p1);
  int c = 0;
  if (s1 < s0 && s1 <= s2) c = 1; else if (s2 < s0 && s2 < s1) c = 2;
  int a = (c + 1) % 3, b = (c + 2) % 3;
  copiar(c); EmitVertex();
  copiar(a); EmitVertex();
  copiar(b); EmitVertex();
  opuesto(a, b, c); EmitVertex();
  EndPrimitive();
}
)";
  // point_sprite_gs.hlsl: a square per point, the size the vertex shader exports or else the render state's (shared
  // constants: point state at 1312 = v[82], the host viewport's guest size at 1328 = v[83]); deko3d takes Direct3D's
  // clip space unflipped (kUp = 1). A negative size is a killed vertex.
  const std::string puntos = "#version 460\nlayout(points) in;\n"
                             "layout(triangle_strip, max_vertices = 4) out;\n"
                             "layout(binding = 2, std140) uniform Compartidas { uvec4 v[93]; } g;\n" +
                             InterfazGeometria() + R"(
void main() {
  float tam = e25[0];
  if (tam < 0.0) return;
  vec4 estado = uintBitsToFloat(g.v[82]);
  vec2 lado = tam > 0.0 ? vec2(tam) : estado.xy;
  if (estado.w > 0.0) lado = min(lado, vec2(estado.w));
  lado = max(lado, vec2(estado.z));
  vec2 medio = lado / uintBitsToFloat(g.v[83].xy) * gl_in[0].gl_Position.w;
  const vec2 esquinas[4] = vec2[4](vec2(-1.0, 1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, -1.0));
  const vec2 coords[4] = vec2[4](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));
  for (int i = 0; i < 4; ++i) {
    copiar(0);
    gl_Position.xy += esquinas[i] * medio;
    s24 = coords[i];
    EmitVertex();
  }
  EndPrimitive();
}
)";
  const deko::Compilador::Resultado r = compilador_.CompilarGeometria(rectangulos);
  gs_rectangulos_valido_ = r.ok && nucleo_.CargarShader(gs_rectangulos_, r.dksh, "rectangle list geometry shader");
  if (!gs_rectangulos_valido_) {
    REXLOG_ERROR("[deko3d] the rectangle list geometry shader does not compile: {}", r.log);
  }
  const deko::Compilador::Resultado p = compilador_.CompilarGeometria(puntos);
  gs_puntos_valido_ = p.ok && nucleo_.CargarShader(gs_puntos_, p.dksh, "point sprite geometry shader");
  if (!gs_puntos_valido_) {
    REXLOG_ERROR("[deko3d] the point sprite geometry shader does not compile: {}", p.log);
  }
}

// ---- Frames and work slots

void RenderDk::AsegurarTrabajo() {
  if (nucleo_.TrabajoAbierto()) {
    return;
  }
  nucleo_.EmpezarTrabajo(++trabajo_);
  // The descriptors freed the last time this slot was recorded: its fence has just been waited for. The same for
  // the read-backs recorded then, if Presentar has not written them yet.
  auto& libres = descriptores_por_liberar_[trabajo_ % kRanuras];
  descriptores_libres_.insert(descriptores_libres_.end(), libres.begin(), libres.end());
  libres.clear();
  EscribirLecturas(uint32_t(trabajo_ % kRanuras));
  lecturas_[trabajo_ % kRanuras].trabajo = trabajo_;
  LeerMarcasGpu(uint32_t(trabajo_ % kRanuras));
  dedupe_.NuevoFotograma(trabajo_);  // a new upload ring: the copies of the previous works are not here
  geometria_.NuevoTrabajo(trabajo_);
  InicioDeTrabajo();
}

void RenderDk::InicioDeTrabajo() {
  DkCmdBuf cmd = nucleo_.comandos();
  if (progreso_bloque_) {
    DkCmdBuf previos = nucleo_.ComandosPrevios();
    MarcarPaso(previos, 1);  // the pre-list's first command: the GPU reached this work
    MarcarPaso(previos, 6);  // past the TiledCacheFlush deko3d puts after every report
    dkCmdBufBarrier(previos, DkBarrier_Primitives, 0);  // the 3D engine alone idle
    MarcarPaso(previos, 7);
  }
  marcas_[trabajo_ % kRanuras].clear();
  dibujos_trabajo_ = 0;
  if (ms_usado_) {
    ms_actual_ = 0xFF;  // fh1_msaa: bound again by the first pass or copy of this work
  }
  MarcarGpu(kGpuOtros);  // the work's start
  MarcarPaso(cmd, 3);
  // Another command list: what the previous one drew may still be in flight when a transfer of this one starts.
  trabajo_3d_sin_barrera_ = true;
  transferencia_sin_barrera_ = false;
  rop_sin_barrera_ = false;  // the Fragments barrier above made it visible
  copia3d_pendiente_ = false;
  // What an earlier submission sampled or wrote (the previous output pass, the presenter's paint of the same image)
  // is done before this one's draws; the caches forget what the CPU rewrote in this slot's memory.
  dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
  MarcarPaso(cmd, 4);
  dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Disable);
  MarcarPaso(cmd, 5);
  nucleo_.BindDescriptores();
  OlvidarEstado();
  if (progreso_bloque_) {
    MarcarProgreso(cmd, 'W');  // the pre-list and the barrier above are done
  }
}

void RenderDk::CerrarTrabajo() {
  if (!nucleo_.TrabajoAbierto()) {
    return;
  }
  EmitirCieloPendiente();  // the deferred sky belongs to this work's pass
  // The fence is released by the 3D engine: a transfer still running on the copy engine is waited for first (the
  // read-backs are read when the fence has passed).
  if (transferencia_sin_barrera_) {
    BarreraTransferencia();
    transferencia_sin_barrera_ = false;
  }
  if (REXCVAR_GET(fh1_dk_desatar_al_cerrar)) {
    // The fence's TiledCacheFlush (deko3d Queue::signalFence) and the next work's fragment barrier and tiled cache
    // disable run against whatever targets are bound: none, from here (the next work binds its own, OlvidarEstado).
    dkCmdBufBindRenderTargets(nucleo_.comandos(), nullptr, 0, nullptr);
  }
  MarcarPaso(nucleo_.comandos(), 9);
  if (progreso_bloque_) {
    dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full, 0);  // every engine idle before the fence
    MarcarPaso(nucleo_.comandos(), 8);
  }
  MarcarGpu(kGpuFin);
  nucleo_.TerminarTrabajo();
}

void RenderDk::MarcarGpu(uint32_t categoria) {
  if (!nucleo_.TrabajoAbierto()) {
    return;
  }
  std::vector<uint8_t>& m = marcas_[trabajo_ % kRanuras];
  // The same category goes on; past the limit the last segment absorbs the rest (the end always fits).
  // The last marks are kept for the end of the frame (SMAA, the output pass, the work's end).
  const size_t reserva = (categoria == kGpuFin || categoria == kGpuSmaa || categoria == kGpuOtros) ? 0 : 6;
  if (categoria != kGpuFin && ((!m.empty() && m.back() == categoria) || m.size() + 2 + reserva > kMarcasPorRanura)) {
    return;
  }
  dkCmdBufReportCounter(nucleo_.comandos(), DkCounter_Timestamp,
                        nucleo_.ConsultasGpu() + ((trabajo_ % kRanuras) * kMarcasPorRanura + m.size()) * 16);
  m.push_back(uint8_t(categoria));
}

void RenderDk::LeerMarcasGpu(uint32_t ranura) {
  std::vector<uint8_t>& m = marcas_[ranura];
  if (m.size() < 2 || m.back() != kGpuFin) {
    m.clear();
    return;
  }
  const uint8_t* const base = nucleo_.ConsultasCpu() + size_t(ranura) * kMarcasPorRanura * 16;
  auto marca = [&](size_t i) {
    uint64_t t = 0;
    std::memcpy(&t, base + i * 16 + 8, sizeof(t));
    return t;
  };
  uint64_t previa = marca(0);
  const uint64_t inicio = previa;
  for (size_t i = 1; i < m.size(); ++i) {
    const uint64_t t = marca(i);
    if (t >= previa && m[i - 1] < kGpuCategorias) {
      gpu_categorias_ns_[m[i - 1]] += uint64_t(double(t - previa) * deko::kNsPorUnidadGpu);
    }
    previa = t;
  }
  if (previa > inicio) {
    gpu_ns_ += uint64_t(double(previa - inicio) * deko::kNsPorUnidadGpu);
    ++gpu_trabajos_;
  }
  // The GPU idle between the previous work's end and this one's start; longer than 100 ms is a pause, not a gap.
  if (marca_fin_previa_ && inicio > marca_fin_previa_) {
    const double hueco = double(inicio - marca_fin_previa_) * deko::kNsPorUnidadGpu;
    if (hueco < 100e6) {
      gpu_categorias_ns_[kGpuHuecoEntreTrabajos] += uint64_t(hueco);
      hueco_gpu_ms_.store(hueco / 1e6, std::memory_order_relaxed);
    }
  }
  marca_fin_previa_ = previa;
  m.clear();
}

bool RenderDk::CambiarDeRanura() {
  ++cambios_ranura_;
  CerrarTrabajo();
  AsegurarTrabajo();
  return true;
}

void RenderDk::CortarTrabajoSiToca() {
  static const int32_t cada = REXCVAR_GET(fh1_dk_dibujos_por_trabajo);
  if (cada > 0 && nucleo_.TrabajoAbierto() && ++dibujos_trabajo_ > uint32_t(cada)) {
    CambiarDeRanura();
    dibujos_trabajo_ = 1;
  }
}

// fh1_dk_envio_parcial: the GPU gets what is recorded so far (its pre-list first) while the rest of the work is still being
// recorded. The upload ring, the fence and the marks stay the work's; the next list starts as a work does, minus the
// slot's rewinding (InicioDeTrabajo's barrier, the descriptors, the forgotten state).
void RenderDk::EnviarParcialSiToca() {
  static const int32_t cada = REXCVAR_GET(fh1_dk_envio_parcial);
  if (cada <= 0 || !nucleo_.TrabajoAbierto() || ++dibujos_desde_envio_ < uint32_t(cada)) {
    return;
  }
  dibujos_desde_envio_ = 0;
  EmitirCieloPendiente();  // the deferred sky belongs to the pass in progress: in this list
  if (transferencia_sin_barrera_) {
    BarreraTransferencia();
    transferencia_sin_barrera_ = false;
    copia3d_pendiente_ = false;
  }
  nucleo_.EnviarParcial();
  ++envios_parciales_;
  DkCmdBuf cmd = nucleo_.comandos();
  dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
  nucleo_.BindDescriptores();
  trabajo_3d_sin_barrera_ = true;
  rop_sin_barrera_ = false;
  copia3d_pendiente_ = false;
  if (ms_usado_) {
    ms_actual_ = 0xFF;
  }
  OlvidarEstado();
}

void RenderDk::OlvidarEstado() {
  g_ = Grabado{};
  constantes_trabajo_ = UINT64_MAX;
  compartidas_trabajo_ = UINT64_MAX;
}

void RenderDk::BarreraTransferencia() {
  dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full, DkInvalidateFlags_Image);
  ++barreras_;
}

void RenderDk::AntesDeTransferir() {
  if (trabajo_3d_sin_barrera_) {
    BarreraTransferencia();  // the draws that wrote the source, and the ones that sampled the destination
    trabajo_3d_sin_barrera_ = false;
  }
  transferencia_sin_barrera_ = true;
}

void RenderDk::AntesDe3D() {
  if (transferencia_sin_barrera_) {
    // The transfer is done and the texture caches forget the old texels (and ZCULL, if a depth changed).
    dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_;
    transferencia_sin_barrera_ = false;
    invalidar_zcull_ = false;
    copia3d_pendiente_ = false;
  } else if (copia3d_pendiente_) {
    // A 3D copy: what it wrote is sampled from now on, and its source may be written (cleared, drawn on) next.
    dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Fragments,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_fragmentos_;
    copia3d_pendiente_ = false;
    invalidar_zcull_ = false;
  } else if (invalidar_zcull_) {
    dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_None, DkInvalidateFlags_Zcull);
    invalidar_zcull_ = false;
  }
  trabajo_3d_sin_barrera_ = true;
  rop_sin_barrera_ = true;
}

// fh1_msaa: the multisample state of the targets the next draws or clears go to (n: 1, 2 or 4). The state is kept
// across commands, so it is only bound when it changes; a work's start forgets it (InicioDeTrabajo).
void RenderDk::FijarMuestras(uint32_t n) {
  if (n == ms_actual_ || !ms_usado_) {
    return;
  }
  DkMultisampleState ms;
  dkMultisampleStateDefaults(&ms);
  if (n > 1) {
    ms.mode = n == 2 ? DkMsMode_2x : DkMsMode_4x;
    ms.rasterizerMode = ms.mode;
    // deko3d puts every sample at the pixel's centre by default (renut-nx's banjo_deko3d_msaa_positions): without this
    // the samples of an edge pixel are all alike and there is nothing to average.
    dkMultisampleStateSetLocations(&ms, nullptr, 0);
  }
  dkCmdBufBindMultisampleState(nucleo_.comandos(), &ms);
  ms_actual_ = n;
}

// fh1_nativo_omitir_resueltas_repetidas: the same copy twice is one copy. The guest resolves a target into a texture
// and, a draw or a few later, resolves the same region of the same target into the same texture again (the scene's
// back buffer is resolved twice a frame, once for each consumer); if nothing has written either image in between, the
// second copy would write exactly the texels the first one left there and is not made. The record lives on the
// destination image (ImagenDk::ultima_copia), so it goes away with it; both images' serial numbers and write stamps
// invalidate it: a draw, a clear or a copy into either one moves its stamp (ImagenDk::escritura), and an image swapped
// into the destination changes its serie.
bool RenderDk::CopiaRepetida(const ImagenDk& origen, ImagenDk& destino, uint32_t x0, uint32_t y0, uint32_t ancho,
                             uint32_t alto, uint32_t dx, uint32_t dy, float escala, bool guardar) {
  static const bool omitir = REXCVAR_GET(fh1_nativo_omitir_resueltas_repetidas);
  if (!omitir) {
    return false;
  }
  const UltimaCopia::Copia copia{origen.serie, origen.escritura, x0, y0, ancho, alto, dx, dy, escala};
  if (!guardar) {
    const bool misma = destino.ultima_copia.Repite(destino.serie, destino.escritura, copia);
    if (misma) {
      ++copias_repetidas_;
    }
    return misma;
  }
  destino.ultima_copia.Guardar(destino.serie, destino.escritura, copia);
  return false;
}

bool RenderDk::Copiar3D(const ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto,
                        ImagenDk& destino, uint32_t dx, uint32_t dy, float escala, const DkShader* fs,
                        uint32_t ranura_estencil) {
  const bool z = destino.profundidad;
  const bool ms = origen.muestras > 1;  // fh1_msaa: a multisampled source is read by the sampler2DMS shaders
  if (!vs_salida_valido_ || !(fs || (z ? fs_copia_profundidad_valido_ : fs_copia_color_valido_)) ||
      (ms && (fs || !fs_copia_ms_valido_))) {
    return false;
  }
  // Dynamic resolution: a copy at one scale is texel for texel in the images' own pixels; between two scales a colour copy is
  // stretched (kFsCopiaEstirada); depth, multisampled and stencil-decoding copies are not (refused, and logged once: a silent
  // refusal hid the motion blur smear). The rectangle's edges are rounded one way for both ends.
  const bool estirada = destino.escala != origen.escala;
  if (estirada && (z || ms || fs || !fs_copia_estirada_valido_)) {
    Avisar(64, "a copy between two scales that cannot be stretched (depth, multisampled, decoded or no shader): refused");
    return false;
  }
  const uint32_t dx_h = destino.H(dx), dy_h = destino.H(dy);
  const uint32_t ancho_h = destino.H(dx + ancho) - dx_h, alto_h = destino.H(dy + alto) - dy_h;
  const uint32_t sx_h = origen.H(x0), sy_h = origen.H(y0);
  const uint32_t sw_h = origen.H(x0 + ancho) - sx_h, sh_h = origen.H(y0 + alto) - sy_h;
  if (!ancho_h || !alto_h || (estirada && (!sw_h || !sh_h))) {
    return false;
  }
  // fh1_nativo_omitir_resueltas_repetidas: the guest asked for this same copy again and neither image has been written
  // since the last one made it: the destination already holds those texels, so nothing is emitted. Only the plain
  // copies (a stencil decode reads another texture and a multisampled source another sample, neither of which the
  // record holds).
  if (!fs && !ms && CopiaRepetida(origen, destino, uint32_t(x0), uint32_t(y0), uint32_t(ancho), uint32_t(alto), dx, dy,
                                 escala, false)) {
    return true;  // the record stays: the next identical one is a repeat too
  }
  AsegurarTrabajo();
  EmitirCieloPendiente();  // the copy binds other targets
  const deko::Subida ubo = Reservar(256, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const int32_t desplazamiento[4] = {int32_t(sx_h) - int32_t(dx_h), int32_t(sy_h) - int32_t(dy_h), 0, 0};
  const float escalas[4] = {escala, escala, escala, escala};
  if (estirada) {
    const float rects[8] = {float(sx_h), float(sy_h), float(sw_h), float(sh_h),
                            float(dx_h), float(dy_h), float(ancho_h), float(alto_h)};
    std::memcpy(ubo.cpu, rects, sizeof(rects));
    std::memcpy(static_cast<uint8_t*>(ubo.cpu) + sizeof(rects), escalas, sizeof(escalas));
  } else {
    std::memcpy(ubo.cpu, desplazamiento, sizeof(desplazamiento));
    std::memcpy(static_cast<uint8_t*>(ubo.cpu) + sizeof(desplazamiento), escalas, sizeof(escalas));
  }
  if (ms) {
    const int32_t muestras[4] = {int32_t(origen.muestras),
                                 z || seleccion_muestras_ >= 4 ? -1 : std::min<int32_t>(int32_t(seleccion_muestras_),
                                                                                        int32_t(origen.muestras) - 1),
                                 0, 0};
    std::memcpy(static_cast<uint8_t*>(ubo.cpu) + sizeof(desplazamiento) + sizeof(escalas), muestras, sizeof(muestras));
    ++copias_ms_;
  }
  const uint32_t ranura = VistaDe(origen, 0x688, z || fs ? 0 /* RRRR */ : 0x688);
  DkCmdBuf cmd = nucleo_.comandos();
  // A profiled frame (fh1_dk_perfil_gpu_s): the copy is timed whole, after the GPU has finished everything before it.
  const bool marcar_copia = perfilando_ && perfil_marcas_.size() < kMarcasPerfil;
  const DkGpuAddr marca_copia = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
  if (marcar_copia) {
    dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_copia);
  }
  MarcarGpu(kGpuCopias);
  if (transferencia_sin_barrera_) {
    BarreraTransferencia();  // a copy engine transfer wrote what this reads (or reads what this writes)
    transferencia_sin_barrera_ = false;
    copia3d_pendiente_ = false;
    rop_sin_barrera_ = false;
  }
  // Copies in a row (the scene's three tile bands, colour and depth alternating: 6 of the ~30 a frame) that touch none
  // of each other's images need no barrier between them: what the previous copies wrote is neither this one's source
  // nor its destination (fh1_dk_copias_sin_barrera). The barrier before a draw or a clear is still there
  // (copia3d_pendiente_ stays set).
  if (!copia3d_pendiente_) {
    n_copias_cadena_ = 0;
  }
  static const bool copias_sin_barrera = REXCVAR_GET(fh1_dk_copias_sin_barrera);
  bool peligro = rop_sin_barrera_ || (copia3d_pendiente_ && !copias_sin_barrera);
  if (copia3d_pendiente_ && !peligro) {
    // Per earlier copy of the chain (its source, its destination, the rectangle it wrote): this copy may not read what
    // that one wrote, nor write what it read, nor write where it wrote. Two copies of one source (the scene's tile
    // bands) and bands into disjoint rows of one destination are independent (veinte25: both were a barrier before).
    peligro = n_copias_cadena_ + 2 > copias_cadena_.size();
    for (uint32_t i = 0; i < n_copias_cadena_ && !peligro; i += 2) {
      const auto& r = rects_cadena_[i / 2];
      const bool mismo_destino = copias_cadena_[i + 1] == &destino;
      const bool se_cruzan = dx < r[0] + r[2] && r[0] < dx + ancho && dy < r[1] + r[3] && r[1] < dy + alto;
      peligro = copias_cadena_[i + 1] == &origen || copias_cadena_[i] == &destino || (mismo_destino && se_cruzan);
    }
  }
  if (peligro) {
    // The source was drawn (or copied into) since the last barrier: its writes must reach the texture units.
    dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_fragmentos_;
    rop_sin_barrera_ = false;
    copia3d_pendiente_ = false;
    invalidar_zcull_ = false;
    n_copias_cadena_ = 0;
  } else if (copia3d_pendiente_) {
    ++barreras_evitadas_;
  }
  rects_cadena_[n_copias_cadena_ / 2] = {dx, dy, ancho, alto};
  copias_cadena_[n_copias_cadena_++] = &origen;
  copias_cadena_[n_copias_cadena_++] = &destino;
  DkImageView vista;
  dkImageViewDefaults(&vista, &destino.imagen);
  if (z) {
    dkCmdBufBindRenderTargets(cmd, nullptr, 0, &vista);
  } else {
    dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
  }
  FijarMuestras(1);  // the destination is a 1x texture
  const DkViewport vp = {float(dx_h), float(dy_h), float(ancho_h), float(alto_h), 0.0f, 1.0f};
  const DkScissor tijera = {dx_h, dy_h, ancho_h, alto_h};
  dkCmdBufSetViewports(cmd, 0, &vp, 1);
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  DkColorState cs;
  dkColorStateDefaults(&cs);
  DkColorWriteState cws;
  dkColorWriteStateDefaults(&cws);
  if (z) {
    cws.masks = 0;
  }
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = z;
  ds.depthWriteEnable = z;
  ds.depthCompareOp = DkCompareOp_Always;
  ds.stencilTestEnable = false;
  dkCmdBufBindRasterizerState(cmd, &rs);
  dkCmdBufBindColorState(cmd, &cs);
  dkCmdBufBindColorWriteState(cmd, &cws);
  dkCmdBufBindDepthStencilState(cmd, &ds);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
  dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  const DkShader* shaders[2] = {&vs_salida_, fs ? fs
                                              : estirada ? &fs_copia_estirada_
                                              : ms ? (z ? &fs_copia_profundidad_ms_ : &fs_copia_color_ms_)
                                                   : (z ? &fs_copia_profundidad_ : &fs_copia_color_)};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 256);
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
  if (fs) {
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_estencil, 0));
  }
  dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  if (marcar_copia) {
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_copia + 16);
    uint32_t escala_bits = 0;
    std::memcpy(&escala_bits, &escala, sizeof(escala_bits));
    MarcaPerfil m{};
    m.categoria = kGpuCopias;
    m.ancho = ancho;
    m.alto = alto;
    m.tex_ancho = origen.ancho;
    m.tex_alto = origen.alto;
    m.tex_formato = origen.muestras;
    m.tex_sampler = escala_bits;
    m.texturas = z ? 1 : 0;
    m.copia = 1;
    m.cop_origen = uint32_t(origen.serie);
    m.cop_destino = uint32_t(destino.serie);
    {
      uint64_t& ultima = dibujos_ultima_copia_[origen.serie];
      m.cop_dibujos = uint32_t(dibujados_ - ultima);
      ultima = dibujados_;
    }
    perfil_marcas_.push_back(m);
    perfil_trabajo_ = trabajo_;
  }
  ++copias_3d_;
  {
    // Census (logged every 10 s): z | samples | w | h | source w | source h, 12 bits each.
    const uint64_t forma = (uint64_t(z) << 62) | (uint64_t(std::min(origen.muestras, 3u)) << 60) |
                           (uint64_t(ancho & 0xFFF) << 36) | (uint64_t(alto & 0xFFF) << 24) |
                           (uint64_t(origen.ancho & 0xFFF) << 12) | uint64_t(origen.alto & 0xFFF);
    ++censo_copias_[forma].veces;
  }
  copia3d_pendiente_ = true;
  trabajo_3d_sin_barrera_ = true;  // for a copy engine transfer that comes next
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the image holds other texels now
  CopiaRepetida(origen, destino, uint32_t(x0), uint32_t(y0), uint32_t(ancho), uint32_t(alto), dx, dy, escala, true);
  OlvidarEstado();
  return true;
}

// A clear of rows [desde, hasta) of the image `serie`: a chain in use that still has valid rows there is over.
void RenderDk::UnionBorrado(uint64_t serie, uint32_t desde, uint32_t hasta) {
  CadenaBandas& u = union_copia_;
  if (u.viva && u.serie_origen == serie && desde < u.hasta && hasta > u.desde) {
    u.viva = false;
  }
}

bool RenderDk::Copiar3DBandas(const ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto,
                              ImagenDk& destino, uint32_t dx, uint32_t dy, float escala) {
  static const bool activo = REXCVAR_GET(fh1_dk_copias_union);
  if (!activo || destino.profundidad || origen.muestras > 1 || !ancho || !alto) {
    return Copiar3D(origen, x0, y0, ancho, alto, destino, dx, dy, escala);
  }
  const int32_t desfase_x = int32_t(x0) - int32_t(dx), desfase_y = int32_t(y0) - int32_t(dy);
  CadenaBandas& u = union_copia_;
  // 1. A band inside rows an earlier copy of the chain wrote: nothing to copy.
  if (u.viva && u.serie_origen == origen.serie && u.serie_destino == destino.serie && u.dibujos == dibujados_ &&
      u.version_destino == destino.version && u.escala == escala && u.desfase_x == desfase_x &&
      u.desfase_y == desfase_y && x0 >= u.x0 && x0 + ancho <= u.x0 + u.ancho && y0 >= u.desde &&
      y0 + alto <= u.hasta) {
    u.desde = y0 + alto;  // the rows above it are served (the caller clears them next)
    u.version_destino = destino.version + 1;  // the caller counts this resolve as a write of the texture
    ++copias_unidas_;
    return true;
  }
  if (u.viva && u.desde < u.hasta && u.dibujos != dibujados_) {
    patron_.viva = false;  // the chain did not run to its end: what was learned no longer holds
  }
  u.viva = false;
  // 2. Learn the chain: this copy continues the previous one (same images and mapping, the next rows, no draw between).
  CadenaBandas& p = ultima_banda_;
  const bool continua = p.viva && p.serie_origen == origen.serie && p.serie_destino == destino.serie &&
                        p.dibujos == dibujados_ && y0 == p.y_fin && x0 == p.x0 && ancho == p.ancho &&
                        desfase_x == p.desfase_x && desfase_y == p.desfase_y && escala == p.escala;
  if (continua) {
    p.y_fin = y0 + alto;
    ++p.n;
    if (p.n >= 3) {  // three bands in a row: FH1's scene
      patron_ = p;
      patron_.viva = true;
    }
  } else {
    p = CadenaBandas{};
    p.viva = true;
    p.serie_origen = origen.serie;
    p.serie_destino = destino.serie;
    p.dibujos = dibujados_;
    p.desfase_x = desfase_x;
    p.desfase_y = desfase_y;
    p.x0 = x0;
    p.ancho = ancho;
    p.y_ini = y0;
    p.y_fin = y0 + alto;
    p.alto0 = alto;
    p.escala = escala;
    p.n = 1;
  }
  // 3. The first band of a chain seen before copies all of its rows.
  uint32_t alto_copia = alto;
  if (patron_.viva && patron_.serie_origen == origen.serie && patron_.serie_destino == destino.serie &&
      patron_.x0 == x0 && patron_.ancho == ancho && patron_.desfase_x == desfase_x && patron_.desfase_y == desfase_y &&
      patron_.escala == escala && patron_.y_ini == y0 && patron_.alto0 == alto && patron_.y_fin > y0 + alto &&
      patron_.y_fin <= origen.alto && uint64_t(patron_.y_fin) - uint64_t(y0) + dy <= destino.alto) {
    alto_copia = patron_.y_fin - y0;
  }
  const bool ok = Copiar3D(origen, x0, y0, ancho, alto_copia, destino, dx, dy, escala);
  if (ok && alto_copia > alto) {
    u = patron_;
    u.dibujos = dibujados_;
    u.version_destino = destino.version + 1;
    u.desde = y0 + alto;
    u.hasta = y0 + alto_copia;
    u.viva = true;
  }
  return ok;
}

deko::Subida RenderDk::Reservar(uint32_t bytes, uint32_t alineacion) {
  AsegurarTrabajo();
  deko::Subida s = nucleo_.Reservar(bytes, alineacion);
  if (!s && bytes + alineacion <= (nucleo_.config().mb_subida << 20)) {
    CambiarDeRanura();
    s = nucleo_.Reservar(bytes, alineacion);
  }
  return s;
}

// ---- Images

bool RenderDk::CrearImagen(ImagenDk& imagen, DkImageType tipo, DkImageFormat formato, uint32_t ancho, uint32_t alto,
                           uint32_t capas, uint32_t niveles, uint32_t flags, const char* que, uint32_t muestras,
                           float escala) {
  if (!ancho || !alto || ancho > 16384 || alto > 16384) {
    REXLOG_WARN("[deko3d] {} of {}x{}: impossible size", que, ancho, alto);
    return false;
  }
  // Dynamic resolution: the image is escala times the guest's size; ancho / alto stay the guest's (ImagenDk).
  const uint32_t ancho_guest = ancho, alto_guest = alto;
  if (escala != 1.0f) {
    ancho = std::max<uint32_t>(1, uint32_t(float(ancho) * escala + 0.5f));
    alto = std::max<uint32_t>(1, uint32_t(float(alto) * escala + 0.5f));
  }
  DkImageLayoutMaker m;
  dkImageLayoutMakerDefaults(&m, nucleo_.dispositivo());
  m.type = tipo;
  m.flags = flags;
  m.format = formato;
  m.dimensions[0] = ancho;
  m.dimensions[1] = alto;
  m.dimensions[2] = tipo == DkImageType_Cubemap ? 6 : (tipo == DkImageType_3D ? capas : 1);
  m.mipLevels = std::max(niveles, 1u);
  if (muestras > 1) {
    // fh1_msaa: a multisampled target (ArreglarTamanoDeTesela doubles the rows for 4x).
    m.type = DkImageType_2DMS;
    m.msMode = muestras == 2 ? DkMsMode_2x : DkMsMode_4x;
    m.mipLevels = 1;
  }
  const bool comprimido = formato >= DkImageFormat_RGB_BC1 && formato <= DkImageFormat_RG_BC5_Snorm;
  deko::ArreglarTamanoDeTesela(m, comprimido ? (alto + 3) / 4 : alto);
  DkImageLayout disposicion;
  dkImageLayoutInitialize(&disposicion, &m);
  const uint64_t bytes = dkImageLayoutGetSize(&disposicion);
  if (bytes >= (1ull << 31)) {
    return false;
  }
  imagen.memoria = nucleo_.ReservarImagen(uint32_t(bytes), dkImageLayoutGetAlignment(&disposicion));
  if (!imagen.memoria) {
    Avisar(65, "an image was not made: the image heap has no room (fh1_dk_imagenes_max_mb); logged once, counted in rejections");
    return false;
  }
  dkImageInitialize(&imagen.imagen, &disposicion, imagen.memoria.bloque, imagen.memoria.offset);
  imagen.tipo = tipo;
  imagen.formato = formato;
  imagen.ancho = ancho_guest;
  imagen.alto = alto_guest;
  imagen.escala = escala;
  imagen.ancho_h = ancho;
  imagen.alto_h = alto;
  imagen.capas = tipo == DkImageType_Cubemap ? 6 : capas;
  imagen.niveles = m.mipLevels;
  imagen.profundidad = formato == DkImageFormat_Z24S8 || formato == DkImageFormat_ZF32_X24S8;
  imagen.muestras = muestras > 1 ? muestras : 1;
  imagen.viva = true;
  imagen.serie = ++serie_imagenes_;
  return true;
}

void RenderDk::DestruirImagen(ImagenDk& imagen) {
  if (!imagen.viva) {
    return;
  }
  LiberarDescriptoresDe(imagen.serie);
  nucleo_.LiberarImagenLuego(imagen.memoria);
  imagen = ImagenDk{};
}

void RenderDk::PrepararDestino(ImagenDk& imagen) {
  AsegurarTrabajo();
  MarcarGpu(kGpuBorrados);
  // The values a new target starts with (below): color 0, depth 0 and stencil 0.
  // FH1-nx: zero, depth included. A new target stands for EDRAM the frame did not clear itself: FH1 clears its scene
  // depth (reversed Z: 0, tested GEQUAL) with the previous frame's last tile resolve, which a replayed frame never
  // ran, and a depth of 1.0 there rejected every scene draw. The PC replay's surfaces also start zeroed.
  borrado_previo_[imagen.serie] = {0, dibujados_};
  EmitirCieloPendiente();
  MarcarPasoBarrera(10);
  AntesDe3D();
  MarcarPasoBarrera(11);
  DkCmdBuf cmd = nucleo_.comandos();
  const DkImageView vista = VistaCompleta(imagen.imagen);
  const DkScissor tijera = {0, 0, imagen.ancho_h, imagen.alto_h};
  imagen.alto_borrado = imagen.alto;
  imagen.banda_sucia = false;
  imagen.borrado_z = 0.0f;
  imagen.borrado_estencil = 0;
  std::fill(std::begin(imagen.borrado_color), std::end(imagen.borrado_color), 0.0f);
  FijarMuestras(imagen.muestras);
  if (imagen.profundidad) {
    dkCmdBufBindRenderTargets(cmd, nullptr, 0, &vista);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    MarcarPasoBarrera(12);
    dkCmdBufClearDepthStencil(cmd, true, 0.0f, 0xFF, 0);
    MarcarPasoBarrera(13);
  } else {
    dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
  }
  OlvidarEstado();
}

// FH1-nx: the host format of a guest color render target format (xenos::ColorRenderTargetFormat), as xenia's host
// render targets take them: 7e3 floats as 16-bit floats (no host 7e3 format). None: not supported yet.
// A resolve's texture (RB_COPY_DEST_INFO's xenos::ColorFormat), as the textures that sample it read it: every format
// here is 4 bytes a texel (the destination's tiling and its read-back assume it).
DkImageFormat FormatoResuelta(uint32_t formato) {
  switch (formato) {
    case uint32_t(xenos::ColorFormat::k_8_8_8_8):
    case uint32_t(xenos::ColorFormat::k_8_8_8_8_A):
    case uint32_t(xenos::ColorFormat::k_8_8_8_8_AS_16_16_16_16):
      return DkImageFormat_RGBA8_Unorm;
    case uint32_t(xenos::ColorFormat::k_2_10_10_10):  // FH1: its 7e3 float scene, resolved
    case uint32_t(xenos::ColorFormat::k_2_10_10_10_AS_16_16_16_16):
      return DkImageFormat_RGB10A2_Unorm;
    case uint32_t(xenos::ColorFormat::k_32_FLOAT):
      return DkImageFormat_R32_Float;
    // FH1-nx: the 16-bit formats. A resolve into k_16_16 / k_16_16_16_16 is not a raw copy: the Xenos unpacks the
    // target's value (-32..32 for the fixed-point targets), applies the exponent bias and packs it as an unsigned
    // fraction, saturated (copy_dest_number 0; masseffect-nx's me_fixed16_spirv.h from xenia's resolve.xesli). A
    // UNORM16 texture written by the 3D copy with the bias as its scale does exactly that.
    case uint32_t(xenos::ColorFormat::k_16_16):
      return DkImageFormat_RG16_Unorm;
    case uint32_t(xenos::ColorFormat::k_16_16_16_16):
      return DkImageFormat_RGBA16_Unorm;
    case uint32_t(xenos::ColorFormat::k_16_16_FLOAT):
      return DkImageFormat_RG16_Float;
    case uint32_t(xenos::ColorFormat::k_16_16_16_16_FLOAT):
      return DkImageFormat_RGBA16_Float;
    default:
      return DkImageFormat_None;
  }
}

// FH1-nx: RB_COLOR_CLEAR (and _LO for 64 bpp) holds the clear value in the render target's own format, as the SDK's
// VulkanRenderTargetCache decodes it for a resolve clear. Every format was read as 8_8_8_8 bytes: FH1's title screen
// clears its 7e3 scene to C8521485, a dark grey (0.066 after the resolve's -2 bias) that drives auto exposure; read as
// bytes it was a purple, the exposure chain measured almost nothing and the picture came out white.
// RB_COPY_DEST_INFO's copy_dest_exp_bias (bits 16-21, signed).
static int32_t SesgoDeCopia(uint32_t info) {
  return int32_t(((info >> 16) & 0x3F) << 26) >> 26;
}

static float Float7e3(uint32_t f10) {  // the SDK's xenos::Float7e3To32 (the replay does not link the SDK)
  f10 &= 0x3FF;
  if (!f10) {
    return 0.0f;
  }
  uint32_t mantissa = f10 & 0x7F;
  uint32_t exponent = f10 >> 7;
  if (!exponent) {
    const uint32_t lz = uint32_t(__builtin_clz(mantissa)) - (32 - 8);
    exponent = uint32_t(1 - int32_t(lz));
    mantissa = (mantissa << lz) & 0x7F;
  }
  const uint32_t bits = ((exponent + 124) << 23) | (mantissa << 16);
  float f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

static float Media(uint16_t h) {  // IEEE half (the Xenos 16-bit float render targets clear with it)
  const uint32_t signo = uint32_t(h >> 15) << 31;
  uint32_t exponente = (h >> 10) & 0x1F;
  uint32_t mantisa = h & 0x3FF;
  uint32_t bits;
  if (!exponente) {
    if (!mantisa) {
      bits = signo;
    } else {
      exponente = 127 - 15 + 1;
      while (!(mantisa & 0x400)) {
        mantisa <<= 1;
        --exponente;
      }
      bits = signo | (exponente << 23) | ((mantisa & 0x3FF) << 13);
    }
  } else if (exponente == 31) {
    bits = signo | 0x7F800000 | (mantisa << 13);
  } else {
    bits = signo | ((exponente + 127 - 15) << 23) | (mantisa << 13);
  }
  float f;
  std::memcpy(&f, &bits, sizeof(f));
  return f;
}

static void ColorDeBorrado(uint32_t formato, uint64_t valor, float color[4]) {
  switch (formato) {
    case 2:   // k_2_10_10_10
    case 10:  // k_2_10_10_10_AS_10_10_10_10
      for (uint32_t j = 0; j < 3; ++j) {
        color[j] = float((valor >> (j * 10)) & 0x3FF) * (1.0f / 1023.0f);
      }
      color[3] = float((valor >> 30) & 0x3) * (1.0f / 3.0f);
      break;
    case 3:   // k_2_10_10_10_FLOAT (7e3)
    case 12:  // k_2_10_10_10_FLOAT_AS_16_16_16_16
      for (uint32_t j = 0; j < 3; ++j) {
        color[j] = Float7e3(uint32_t(valor >> (j * 10)));
      }
      color[3] = float((valor >> 30) & 0x3) * (1.0f / 3.0f);
      break;
    case 4:  // k_16_16: signed fixed point, -32..32 (FormatoDestinoColor keeps the value)
    case 5:  // k_16_16_16_16
      for (uint32_t j = 0; j < 4; ++j) {
        color[j] = (formato == 4 && j >= 2) ? float(j == 3)
                                            : std::max(float(int16_t(valor >> (j * 16))) / 32767.0f, -1.0f) * 32.0f;
      }
      break;
    case 6:  // k_16_16_FLOAT
      color[0] = Media(uint16_t(valor));
      color[1] = Media(uint16_t(valor >> 16));
      color[2] = 0.0f;
      color[3] = 1.0f;
      break;
    case 7:  // k_16_16_16_16_FLOAT
      for (uint32_t j = 0; j < 4; ++j) {
        color[j] = Media(uint16_t(valor >> (j * 16)));
      }
      break;
    case 14:  // k_32_FLOAT
    case 15: {  // k_32_32_FLOAT
      const uint32_t c0 = uint32_t(valor), c1 = uint32_t(valor >> 32);
      std::memcpy(&color[0], &c0, sizeof(float));
      if (formato == 15) {
        std::memcpy(&color[1], &c1, sizeof(float));
      } else {
        color[1] = 0.0f;
      }
      color[2] = 0.0f;
      color[3] = 1.0f;
      break;
    }
    default:  // k_8_8_8_8 and k_8_8_8_8_GAMMA (stored as written)
      for (uint32_t j = 0; j < 4; ++j) {
        color[j] = float((valor >> (j * 8)) & 0xFF) * (1.0f / 255.0f);
      }
      break;
  }
}

uint32_t RenderDk::MuestrasDeSuperficie(uint32_t rb_surface_info) const {
  const uint32_t maximo = uint32_t(msaa_);
  if (!maximo) {
    return 1;
  }
  const uint32_t juego = (rb_surface_info >> 16) & 0x3;  // MsaaSamples: 0 1x, 1 2x, 2 4x
  return juego == 1 || juego == 2 ? std::min(juego == 1 ? 2u : 4u, maximo) : 1u;
}

DkImageFormat FormatoDestinoColor(uint32_t formato) {
  switch (formato) {
    case 0:   // k_8_8_8_8
    case 1:   // k_8_8_8_8_GAMMA (the gamma ramp is the game's: stored as written)
      return DkImageFormat_RGBA8_Unorm;
    case 2:   // k_2_10_10_10
    case 10:  // k_2_10_10_10_AS_10_10_10_10
      return DkImageFormat_RGB10A2_Unorm;
    case 3:   // k_2_10_10_10_FLOAT (7e3)
    case 7:   // k_16_16_16_16_FLOAT
    case 12:  // k_2_10_10_10_FLOAT_AS_16_16_16_16
      return DkImageFormat_RGBA16_Float;
    case 6:   // k_16_16_FLOAT
      return DkImageFormat_RG16_Float;
    case 14:  // k_32_FLOAT
      return DkImageFormat_R32_Float;
    case 15:  // k_32_32_FLOAT
      return DkImageFormat_RG32_Float;
    // FH1-nx: k_16_16 and k_16_16_16_16, signed fixed point -32..32 on the Xenos, in float: the shader's value as it
    // writes it (the Xenos clamps it to the range). Their resolves unpack that value (FormatoResuelta). They were
    // not drawn at all.
    case 4:
      return DkImageFormat_RG16_Float;
    case 5:
      return DkImageFormat_RGBA16_Float;
    default:
      return DkImageFormat_None;
  }
}

ImagenDk* RenderDk::DestinoColor(uint32_t base, uint32_t formato, uint32_t pitch, uint32_t muestras) {
  if (!pitch) {
    Rechazar(7, "render target with pitch 0");
    return nullptr;
  }
  // FH1-nx: keyed by the host format, not the guest's: EDRAM holds the same bits under several names, and FH1 draws
  // its last pass as k_2_10_10_10_AS_10_10_10_10 (10) and resolves it to the front buffer as k_2_10_10_10 (2); keyed
  // by the guest format, the resolve found a new, cleared target and the front buffer came out black. Likewise
  // 8_8_8_8 and its gamma variant, and the 7e3 float target as 3 and 12.
  // fh1_msaa: the sample count in bits 14-15 of the key (the pitch has 14 bits): a 2x or 4x image of the same EDRAM
  // range is another image from the 1x one.
  const uint64_t clave = (uint64_t(base) << 32) | (uint64_t(FormatoDestinoColor(formato)) << 16) |
                         (muestras > 1 ? (muestras == 2 ? 0x4000u : 0x8000u) : 0u) | pitch;
  if (auto it = destinos_.find(clave); it != destinos_.end()) {
    return &it->second;
  }
  // The height from the pitch, as the Vulkan path (fh1_nativo_destinos.cpp, ObtenerDestino explains why). A
  // multisampled target is the scene's 720 rows, not the 1280 of its pitch (4x of 1280x1280 would be 105 MB).
  // shortcut: 720 rows, a taller multisampled pass is cut off (Copiar logs the first resolve that asks for more); raise
  // it per pass if the game has one (photo mode?).
  const uint32_t alto = muestras > 1 ? 720u
                                     : std::min(kAltoMaximoDestino, std::max<uint32_t>(720, (pitch + 15) & ~15u));
  ImagenDk imagen;
  uint32_t flags = DkImageFlags_UsageRender | (muestras > 1 ? 0u : DkImageFlags_Usage2DEngine);
  if (REXCVAR_GET(fh1_dk_compresion_color)) {
    flags |= DkImageFlags_HwCompression;
  }
  const DkImageFormat formato_host = FormatoDestinoColor(formato);
  if (formato_host == DkImageFormat_None) {
    Rechazar(200 + formato, "color target format not supported yet");
    return nullptr;
  }
  const float escala_dr = EscalaDeClase(pitch, muestras);
  if (!CrearImagen(imagen, DkImageType_2D, formato_host, pitch, alto, 1, 1, flags, "color target", muestras,
                   escala_dr)) {
    Rechazar(8, "could not create a render target");
    return nullptr;
  }
  REXLOG_INFO("[deko3d] render target base {:03X}, format {}, {}x{}{}{}", base, formato, pitch, alto,
              muestras > 1 ? fmt::format(", {}x MSAA (fh1_msaa)", muestras) : std::string(),
              escala_dr != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala_dr) : std::string());
  ImagenDk& nueva = destinos_.emplace(clave, imagen).first->second;
  ms_gemelos_pendientes_ = ms_gemelos_pendientes_ || muestras > 1;
  PrepararDestino(nueva);
  return &nueva;
}

ImagenDk* RenderDk::DestinoProfundidad(uint32_t base, uint32_t formato, uint32_t pitch, uint32_t muestras) {
  if (!pitch) {
    Rechazar(11, "no depth target (pitch 0)");
    return nullptr;
  }
  const uint64_t clave = (uint64_t(base) << 20) | (uint64_t(formato) << 16) |
                         (muestras > 1 ? (muestras == 2 ? 0x4000u : 0x8000u) : 0u) | pitch;  // fh1_msaa: as the color's
  if (auto it = profundidades_.find(clave); it != profundidades_.end()) {
    return &it->second;
  }
  const uint32_t alto = muestras > 1 ? 720u
                                     : std::min(kAltoMaximoDestino, std::max<uint32_t>(720, (pitch + 15) & ~15u));
  ImagenDk imagen;
  // Both guest depth formats (24-bit fixed and float) as D24S8, as the Vulkan path does on the console. No
  // compression: untested on deko3d, and copies broke it on nouveau (HowToDeko3d.md, section 5.10).
  static const uint32_t flags_z =
      DkImageFlags_UsageRender | (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u);
  const float escala_dr = EscalaDeClase(pitch, muestras);
  if (!CrearImagen(imagen, DkImageType_2D, DkImageFormat_Z24S8, pitch, alto, 1, 1, flags_z, "depth target", muestras,
                   escala_dr)) {
    Rechazar(12, "could not create a depth target");
    return nullptr;
  }
  REXLOG_INFO("[deko3d] depth target base {:03X}, format {}, {}x{}{}{}", base, formato, pitch, alto,
              muestras > 1 ? fmt::format(", {}x MSAA (fh1_msaa)", muestras) : std::string(),
              escala_dr != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala_dr) : std::string());
  ImagenDk& nueva = profundidades_.emplace(clave, imagen).first->second;
  ms_gemelos_pendientes_ = ms_gemelos_pendientes_ || muestras > 1;
  PrepararDestino(nueva);
  return &nueva;
}

RenderDk::Resuelta* RenderDk::ObtenerResuelta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t formato,
                                              bool intercambio_rb, bool profundidad, int32_t sesgo, float escala) {
  if (base == kMascaraSombras) {
    mascara_resuelta_en_ = fotograma_;
    g_mascara_sombras_vista.store(true, std::memory_order_relaxed);
  }
  if (!ancho || !alto) {
    Rechazar(9, "copy to a texture of size 0");
    return nullptr;
  }
  DkImageFormat formato_host = profundidad ? DkImageFormat_Z24S8 : FormatoResuelta(formato);
  if (formato_host == DkImageFormat_None) {
    Rechazar(200 + formato, "copy format not supported yet");
    return nullptr;
  }
  // FH1-nx: a biased resolve keeps its values before the bias (ImagenDk::sesgo), so a unorm format becomes a float one.
  if (sesgo && (formato_host == DkImageFormat_RGBA8_Unorm || formato_host == DkImageFormat_RGB10A2_Unorm)) {
    formato_host = DkImageFormat_RGBA16_Float;
  }
  if (auto it = resueltas_.find(base); it != resueltas_.end()) {
    Resuelta& r = it->second;
    if (r.imagen.ancho == ancho && r.imagen.alto == alto && r.imagen.formato == formato_host &&
        r.imagen.escala == escala) {
      if (r.formato_guest != formato || r.imagen.intercambio_rb != intercambio_rb) {
        ++generacion_texturas_;  // changes the swizzle it is sampled with
      }
      r.formato_guest = formato;
      r.imagen.intercambio_rb = intercambio_rb;
      return &r;
    }
    // Another size or format at the same address. Its memory and descriptors are only reused after the fence of
    // this slot, so nothing waits here.
    if (frontal_.pendiente && frontal_.resuelta == &r) {
      frontal_.pendiente = false;  // its texture goes: nothing to copy into
    }
    // Parked whatever its scale: two textures of different sizes (and scales) take turns at one address every frame (1CA95000,
    // 1DAC5000), and without it each frame made and freed images (veinte29: 7000 in 2 min, the picture shook).
    // SoltarDestinosEscalados frees the parked ones of the scales left behind.
    if (REXCVAR_GET(fh1_dk_conservar_resueltas)) {
      r.escrita = false;
      resueltas_aparcadas_.emplace(base, std::move(r));
    } else {
      DestruirImagen(r.imagen);
    }
    resueltas_.erase(it);
    SombraMinimoResueltaEscrita(base);
  }
  // One this address had before, of this size and format: taken back (its image and descriptors as they were).
  for (auto [a, b] = resueltas_aparcadas_.equal_range(base); a != b; ++a) {
    const ImagenDk& im = a->second.imagen;
    if (im.ancho == ancho && im.alto == alto && im.formato == formato_host && im.escala == escala) {
      Resuelta r = std::move(a->second);
      resueltas_aparcadas_.erase(a);
      r.formato_guest = formato;
      r.imagen.intercambio_rb = intercambio_rb;
      ++generacion_texturas_;  // that address is now sampled from this texture again
      return &resueltas_.emplace(base, std::move(r)).first->second;
    }
  }
  Resuelta r;
  // A depth texture has the depth targets' flags (resolves without copy swap their images).
  const uint32_t flags =
      profundidad ? DkImageFlags_UsageRender |
                        (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u)
                  : DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
  if (!CrearImagen(r.imagen, DkImageType_2D, formato_host, ancho, alto, 1, 1, flags, "resolved texture", 1, escala)) {
    Rechazar(10, "could not create a resolved texture");
    return nullptr;
  }
  r.formato_guest = formato;
  r.imagen.intercambio_rb = intercambio_rb;
  REXLOG_INFO("[deko3d] resolved texture at {:08X}, {}x{}, format {}{}{}", base, ancho, alto, formato,
              profundidad ? " (depth)" : "",
              escala != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala) : std::string());
  ++generacion_texturas_;  // that address is now sampled from the resolved texture
  return &resueltas_.emplace(base, std::move(r)).first->second;
}

// FH1-nx: one texture made of resolved pieces stacked down its rows. FH1 resolves its shadow cascades (1024x1024
// each) one under the other into a 1024-wide texture, each to the base plus the tiled offset of its first row (+4 MB),
// and samples the whole: each piece was a texture of its own and the fetch found only the first, the cascade nearest
// the camera (a patch of sunlight following the car; everything farther in shadow). The pieces are copied in on the
// 3D engine (depth through gl_FragDepth) once per frame when a resolve has written them since.
const ImagenDk* RenderDk::ResueltaCompuesta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t pitch, bool mosaico) {
  const auto it = resueltas_.find(base);
  const ImagenDk* primera = TexturaResuelta(base);
  if (!primera || it == resueltas_.end()) {
    return nullptr;
  }
  const uint32_t h = primera->alto;
  if (primera->ancho != ancho || alto <= h || alto % h || alto / h > kPiezasCompuesta || !pitch) {
    return nullptr;
  }
  const uint32_t formato_guest = it->second.formato_guest;
  const uint32_t log2_bytes = (formato_guest == 26 || formato_guest == 32 || formato_guest == 37) ? 3 : 2;
  const uint32_t piezas = alto / h;
  std::array<const ImagenDk*, kPiezasCompuesta> p{};
  for (uint32_t k = 0; k < piezas; ++k) {
    const uint32_t desplazamiento = mosaico ? uint32_t(DesplazamientoMosaico2D(0, int32_t(k * h), pitch, log2_bytes))
                                            : k * h * (pitch << log2_bytes);
    p[k] = k ? TexturaResuelta((base + desplazamiento) & 0x1FFFFFFF) : primera;
    if (!p[k] || p[k]->formato != primera->formato || p[k]->ancho != ancho || p[k]->alto != h ||
        p[k]->escala != primera->escala) {
      return nullptr;
    }
  }
  Compuesta& c = compuestas_[base];
  if (c.imagen.viva && (c.imagen.formato != primera->formato || c.imagen.ancho != ancho || c.imagen.alto != alto ||
                        c.imagen.escala != primera->escala)) {
    DestruirImagen(c.imagen);
    c = Compuesta{};
  }
  if (!c.imagen.viva) {
    const uint32_t flags = primera->profundidad ? DkImageFlags_UsageRender
                                                : DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
    if (!CrearImagen(c.imagen, DkImageType_2D, primera->formato, ancho, alto, 1, 1, flags,
                     "texture of resolved pieces", 1, primera->escala)) {
      compuestas_.erase(base);
      return nullptr;
    }
    REXLOG_INFO("[deko3d] texture {:08X} {}x{} from {} resolved pieces of {} rows{}", base, ancho, alto, piezas, h,
                primera->profundidad ? " (depth)" : "");
  }
  c.imagen.sesgo = primera->sesgo;
  c.imagen.intercambio_rb = primera->intercambio_rb;
  if (c.fotograma != fotograma_) {
    c.fotograma = fotograma_;
    for (uint32_t k = 0; k < piezas; ++k) {
      if (c.versiones[k] == p[k]->version + 1) {
        continue;  // stored as version + 1, so a new texture copies every piece
      }
      if (!Copiar3D(*p[k], 0, 0, ancho, h, c.imagen, 0, k * h, 1.0f)) {
        return nullptr;
      }
      c.versiones[k] = p[k]->version + 1;
    }
  }
  return &c.imagen;
}

// FH1-nx: a resolved float texture scaled by 2^(its bias + exp_adjust), for a fetch whose exp_adjust does not undo
// the resolve's bias (PrepararTextura): the values the Xenos would return, sampled as they are. Its sesgo is
// -exp_adjust, so that fetch's check passes. Copied on the 3D engine once per resolve of the source (its version).
bool RenderDk::PrepararImagenDerivada(Escalada& e, DkImageFormat formato, const ImagenDk& fuente, const char* que, bool& nueva) {
  nueva = false;
  if (e.imagen.viva && (e.imagen.formato != formato || e.imagen.ancho != fuente.ancho || e.imagen.alto != fuente.alto ||
                        e.imagen.escala != fuente.escala)) {
    DestruirImagen(e.imagen);
    e = Escalada{};
  }
  if (e.imagen.viva) {
    return true;
  }
  // At the source's scale: a copy between scales is a stretch, which is not what a derived texture needs (and a refused copy
  // left the motion blur smeared, 2026-11-19).
  if (!CrearImagen(e.imagen, DkImageType_2D, formato, fuente.ancho, fuente.alto, 1, 1,
                   DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine, que, 1, fuente.escala)) {
    return false;
  }
  nueva = true;
  return true;
}

const ImagenDk* RenderDk::ResueltaEscalada(uint32_t base, const ImagenDk& fuente, int32_t ajuste) {
  const int32_t exponente = fuente.sesgo + ajuste;
  const uint64_t clave = (uint64_t(base) << 8) | uint8_t(int8_t(ajuste));
  Escalada& e = escaladas_[clave];
  bool nueva = false;
  if (!PrepararImagenDerivada(e, fuente.formato, fuente, "scaled resolved texture", nueva)) {
    escaladas_.erase(clave);
    return nullptr;
  }
  if (nueva) {
    REXLOG_INFO("[deko3d] resolved texture {:08X} {}x{} also scaled by 2^{} (bias {}, exp_adjust {})", base,
                fuente.ancho, fuente.alto, exponente, fuente.sesgo, ajuste);
  }
  if (e.serie != fuente.serie || e.version != fuente.version) {
    if (!Copiar3D(fuente, 0, 0, fuente.ancho, fuente.alto, e.imagen, 0, 0, std::ldexp(1.0f, exponente))) {
      return nullptr;
    }
    e.serie = fuente.serie;
    e.version = fuente.version;
  }
  e.imagen.sesgo = -ajuste;
  e.imagen.intercambio_rb = fuente.intercambio_rb;
  return &e.imagen;
}

// FH1-nx: FH1's motion blur (and any other 8_8_8_8 fetch of a depth resolve) reads the raw D24FS8 word as bytes and decodes the
// 20e4 float and the stencil itself. Depth is a Z24S8 image here, whose samples are not those bytes, so the shader read the
// depth as an object id and took another object's matrix: the bands and squares of blur (docs/progress.md, 2026-11-02). This
// is the word the Xenos would hold, once per resolve: R stencil, G low, B middle, A the exponent's byte.
static const char kFsBytesProfundidad[] = R"(#version 460
layout(binding = 0) uniform sampler2D profundidad;
layout(binding = 1) uniform usampler2D estencil;
layout(location = 0) out vec4 salida;
void main() {
  const ivec2 p = ivec2(gl_FragCoord.xy);
  const float d = texelFetch(profundidad, p, 0).r;
  uint palabra = 0u;
  if (d > 0.0) {
    const int e = clamp(int(floor(log2(d))) + 15, 0, 15);
    const float m = clamp(d * exp2(float(15 - e)) - 1.0, 0.0, 1.0);
    palabra = (uint(e) << 20u) | min(uint(m * 1048576.0), 1048575u);
  }
  const uint s = texelFetch(estencil, p, 0).r;
  salida = vec4(float(s), float(palabra & 255u), float((palabra >> 8u) & 255u), float(palabra >> 16u)) / 255.0;
}
)";

const ImagenDk* RenderDk::ResueltaBytesProfundidad(uint32_t base, const ImagenDk& fuente) {
  if (!fs_bytes_intentado_) {
    fs_bytes_intentado_ = true;
    const deko::Compilador::Resultado r = compilador_.Compilar(false, kFsBytesProfundidad);
    fs_bytes_valido_ = r.ok && nucleo_.CargarShader(fs_bytes_, r.dksh, "depth as bytes");
    if (!fs_bytes_valido_) {
      REXLOG_ERROR("[deko3d] could not compile the depth-as-bytes shader: {}", r.log);
    }
  }
  if (!fs_bytes_valido_) {
    return nullptr;
  }
  Escalada& e = bytes_profundidad_[base];
  bool nueva = false;
  if (!PrepararImagenDerivada(e, DkImageFormat_RGBA8_Unorm, fuente, "depth resolve as bytes", nueva)) {
    bytes_profundidad_.erase(base);
    return nullptr;
  }
  if (nueva) {
    REXLOG_INFO("[deko3d] depth resolve {:08X} {}x{} also sampled as bytes", base, fuente.ancho, fuente.alto);
  }
  if (e.serie != fuente.serie || e.version != fuente.version) {
    const uint32_t ranura_estencil = VistaEstencilDe(fuente);
    if (!ranura_estencil || !Copiar3D(fuente, 0, 0, fuente.ancho, fuente.alto, e.imagen, 0, 0, 1.0f, &fs_bytes_, ranura_estencil)) {
      return nullptr;
    }
    e.serie = fuente.serie;
    e.version = fuente.version;
  }
  return &e.imagen;
}

const ImagenDk* RenderDk::TexturaResuelta(uint32_t direccion) {
  if (frontal_.pendiente && direccion == frontal_.base) {
    MaterializarFrontal();  // a draw samples the front buffer: it gets the copy now
  } else if (frontal_obsoleta_ && direccion == frontal_obsoleta_) {
    // Painted from its target and sampled afterwards: the texture holds an older frame. Copies from now on.
    frontal_obsoleta_ = 0;
    if (!frontal_apagado_) {
      frontal_apagado_ = true;
      REXLOG_WARN("[deko3d] lazy front buffer: a draw samples the front buffer {:08X} after the Swap; it is always copied "
                  "from now on",
                  direccion);
    }
  }
  const auto it = resueltas_.find(direccion);
  if (it == resueltas_.end() || !it->second.escrita) {
    return nullptr;
  }
  return &it->second.imagen;
}

// ---- Copies (resolve and clear)

bool RenderDk::Rechazar(uint32_t causa, const char* texto) {
  ++rechazados_;
  ++causas_[causa];
  Avisar(causa, texto);
  return false;
}

void RenderDk::Avisar(uint32_t causa, const char* texto) {
  if (avisados_.emplace(causa, true).second) {
    REXLOG_WARN("[deko3d] {} (cause {})", texto, causa);
  }
}

// The copy rectangle, as the Vulkan path computes it (fh1_nativo_destinos.cpp, Rectangulo).
bool RenderDk::Rectangulo(const RegistrosCopia& reg, uint32_t pitch, int32_t& x0, int32_t& y0, int32_t& x1,
                          int32_t& y1) {
  const uint32_t tipo = reg.fetch_vertices[0] & 0x3;
  const uint32_t direccion = reg.fetch_vertices[0] >> 2;
  const auto orden = static_cast<xenos::Endian>(reg.fetch_vertices[1] & 0x3);
  const uint32_t tamano = (reg.fetch_vertices[1] >> 2) & 0xFFFFFF;
  if (tipo != uint32_t(xenos::FetchConstantType::kVertex) || tamano != 3 * 2) {
    return Rechazar(5, "copy vertices in an unsupported format");
  }
  const uint8_t* vertices = memoria_->TranslatePhysical(direccion * 4);
  const float medio_pixel = (reg.pa_su_vtx_cntl & 0x1) == uint32_t(xenos::PixelCenter::kD3DZero) ? 0.5f : 0.0f;
  int32_t fijo[6];
  for (int i = 0; i < 6; ++i) {
    float valor;
    std::memcpy(&valor, vertices + i * 4, sizeof(valor));
    fijo[i] = Fijo16p8(xenos::GpuSwap(valor, orden) + medio_pixel);
  }
  x0 = (std::min({fijo[0], fijo[2], fijo[4]}) + 127) >> 8;
  y0 = (std::min({fijo[1], fijo[3], fijo[5]}) + 127) >> 8;
  x1 = (std::max({fijo[0], fijo[2], fijo[4]}) + 127) >> 8;
  y1 = (std::max({fijo[1], fijo[3], fijo[5]}) + 127) >> 8;
  const int32_t desplazamiento_x = ExtenderSigno15(reg.pa_sc_window_offset & 0x7FFF);
  const int32_t desplazamiento_y = ExtenderSigno15((reg.pa_sc_window_offset >> 16) & 0x7FFF);
  if (reg.alto_destilado) {
    // Untiled: the rectangle is in screen rows already, and the target holds the whole screen.
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::max(x1, x0);
    y1 = std::clamp(y1, y0, int32_t(reg.alto_destilado));
  } else if ((reg.pa_su_sc_mode_cntl >> 16) & 0x1) {  // vtx_window_offset_enable
    x0 += desplazamiento_x;
    y0 += desplazamiento_y;
    x1 += desplazamiento_x;
    y1 += desplazamiento_y;
  }
  int32_t izquierda = int32_t(reg.pa_sc_window_scissor_tl & 0x3FFF);
  int32_t arriba = int32_t((reg.pa_sc_window_scissor_tl >> 16) & 0x3FFF);
  int32_t derecha = int32_t(reg.pa_sc_window_scissor_br & 0x3FFF);
  int32_t abajo = int32_t((reg.pa_sc_window_scissor_br >> 16) & 0x3FFF);
  if (reg.alto_destilado) {
    izquierda = arriba = 0;
    derecha = abajo = 0x3FFF;
  } else if (!((reg.pa_sc_window_scissor_tl >> 31) & 0x1)) {  // window_offset_disable
    izquierda += desplazamiento_x;
    arriba += desplazamiento_y;
    derecha += desplazamiento_x;
    abajo += desplazamiento_y;
  }
  izquierda = std::max(izquierda, 0);
  arriba = std::max(arriba, 0);
  derecha = std::max(derecha, izquierda);
  abajo = std::max(abajo, arriba);
  x0 = std::clamp(x0, izquierda, derecha);
  y0 = std::clamp(y0, arriba, abajo);
  x1 = std::clamp(x1, izquierda, derecha);
  y1 = std::clamp(y1, arriba, abajo);
  x0 &= ~int32_t(7);  // D3D9 aligns to 8 (kResolveAlignmentPixels)
  y0 &= ~int32_t(7);
  x1 = (x1 + 7) & ~int32_t(7);
  y1 = (y1 + 7) & ~int32_t(7);
  const int32_t pitch_alineado = int32_t(pitch & ~uint32_t(7));
  x0 = std::min(x0, pitch_alineado);
  x1 = std::min(x1, pitch_alineado);
  if (x0 >= x1 || y0 >= y1) {
    return Rechazar(6, "empty copy rectangle");
  }
  return true;
}

// A rectangle of guest pixels of an image, in the image's own pixels (dynamic resolution): both edges rounded alike.
static DkImageRect RectoH(const ImagenDk& im, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
  const uint32_t x_h = im.H(x), y_h = im.H(y);
  return {x_h, y_h, 0, im.H(x + w) - x_h, im.H(y + h) - y_h, 1};
}

bool RenderDk::Copiar(const RegistrosCopia& reg) {
  AsegurarTrabajo();
  if (copias_fotograma_ != fotograma_) {
    copias_fotograma_ = fotograma_;
    copia_en_fotograma_ = 0;
  }
  const uint32_t numero_copia = copia_en_fotograma_++;
  {
    // fh1_dk_volcar_antes: the copy's source target as it is before the copy (the first frame).
    static const std::string antes = "," + std::string(REXCVAR_GET(fh1_dk_volcar_antes)) + ",";
    if (fotograma_ <= 1 && antes.size() > 2 &&
        antes.find("," + std::to_string(numero_copia) + ",") != std::string::npos) {
      const uint32_t c = reg.rb_copy_control & 0x7;
      if (c < xenos::kMaxColorRenderTargets) {
        const uint32_t info = reg.rb_color_info[c];
        if (ImagenDk* fuente = DestinoColor(info & 0xFFF, (info >> 16) & 0xF, reg.rb_surface_info & 0x3FFF)) {
          HacerBorradoPendiente(*fuente);
          VolcarImagen(*fuente, numero_copia, "before");
        }
      }
    }
  }
  if (progreso_bloque_) {
    Progreso& e = MarcarProgreso(nucleo_.comandos(), 'C');  // everything recorded before the copy is done
    e.a = reg.rb_copy_control;
    e.b = reg.rb_copy_dest_base;
  }
  EmitirCieloPendiente();  // a resolve reads the pass's target: the deferred sky goes in first
  const uint32_t control = reg.rb_copy_control;
  seleccion_muestras_ = (control >> 4) & 0x7;  // fh1_msaa: the sample select (Copiar3D's multisampled copies)
  const uint32_t origen = control & 0x7;
  bool borrar_color = (control >> 8) & 0x1;
  const uint32_t comando = (control >> 20) & 0x3;
  const bool copiar =
      comando == uint32_t(xenos::CopyCommand::kRaw) || comando == uint32_t(xenos::CopyCommand::kConvert);
  const uint32_t pitch = reg.rb_surface_info & 0x3FFF;
  if (origen >= xenos::kMaxColorRenderTargets) {
    // From depth (IsClearingColor: a depth source clears no color).
    if (copiar) {
      CopiarProfundidad(reg, pitch, (control >> 9) & 0x1);
    }
    if ((control >> 9) & 0x1) {
      BorrarProfundidad(reg, pitch);
    }
    return true;
  }
  const uint32_t info_color = reg.rb_color_info[origen];
  const uint32_t formato_color = (info_color >> 16) & 0xF;
  // FH1-nx: every format a target is made in (FH1 resolves its 7e3 float scene, its 2_10_10_10 and 32_FLOAT targets);
  // a source format other than the texture's is converted by the 3D copy or the 2D engine, never the copy engine.
  if (FormatoDestinoColor(formato_color) == DkImageFormat_None) {
    return Rechazar(100 + formato_color, "render target format not supported yet");
  }
  int32_t x0, y0, x1, y1;
  if (!Rectangulo(reg, pitch, x0, y0, x1, y1)) {
    return false;
  }
  const int32_t banda = BandaDeMosaico(reg);
  ImagenDk* destino_render = DestinoColor(info_color & 0xFFF, formato_color, pitch, MuestrasDeSuperficie(reg.rb_surface_info));
  if (!destino_render) {
    return false;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  if (copiar) {
    const uint32_t info_destino = reg.rb_copy_dest_info;
    const uint32_t formato_destino = (info_destino >> 7) & 0x3F;
    Resuelta* resuelta = nullptr;
    uint32_t dx = 0, dy = 0;
    uint32_t base_resuelta = 0;
    if ((info_destino >> 3) & 0x1) {
      Rechazar(3, "copy to a 3D or array texture: not yet");
    } else if (FormatoResuelta(formato_destino) == DkImageFormat_None) {
      Rechazar(200 + formato_destino, "copy format not supported yet");
    } else {
      const uint32_t pitch_destino = reg.rb_copy_dest_pitch & 0x3FFF;
      const uint32_t alto_destino = (reg.rb_copy_dest_pitch >> 16) & 0x3FFF;
      // 4 bytes per texel: the base in multiples of 32 texels (GetResolveInfo).
      const uint32_t base_x = uint32_t(x0) & ~uint32_t(31);
      const uint32_t base_y = uint32_t(y0) & ~uint32_t(31);
      const uint32_t base = reg.rb_copy_dest_base + uint32_t(DesplazamientoMosaico2D(int32_t(base_x), int32_t(base_y),
                                                                                     pitch_destino, 2));
      dx = uint32_t(x0) - base_x;
      dy = uint32_t(y0) - base_y;
      base_resuelta = base & 0x1FFFFFFF;
      // The copy destination gives the texture's pitch (a multiple of 32 texels) and its real height, not its width.
      // A resolve from the left edge that is narrower than the pitch by less than 32 texels is the whole texture and
      // the rest is padding: the texture is created at that width, or it is sampled across the padding too (with
      // fh1_resolucion_interna = escena_960x540 the 240-wide bloom lived in a 256-wide texture and the bloom,
      // shadows and reflections came out shifted to the left). At 1280x720 every resolved width is a multiple of 32.
      // FH1-nx: always the pitch. FH1's bloom chain resolves 40 and 80 columns into 64- and 96-wide textures and
      // samples them at those widths: made 40 and 80 wide, its bloom was stretched across (the fetches said 64x32,
      // 96x64). nfsmw-nx's narrower texture was for its internal resolution, which FH1-nx does not have.
      uint32_t ancho_textura = pitch_destino;
      uint32_t base_textura = base & 0x1FFFFFFF;
      // FH1-nx: a piece of a texture already resolved whole. FH1 resolves its scene in three 256-row tiles into one
      // texture (1C4E1000, 1280x720): each later tile's RB_COPY_DEST_BASE is the texture's base plus the tiled offset
      // of its first row (1C621000 = + row 256, 1C761000 = + row 512), so each became a texture of its own and the
      // scene texture kept only its top tile. A destination with no texture of its own that falls at a whole
      // 32-row step inside a texture of the same width and height goes into that texture at those rows.
      if (resueltas_.find(base_textura) == resueltas_.end()) {
        for (const auto& [direccion, otra] : resueltas_) {
          const ImagenDk& im = otra.imagen;
          if (direccion >= base_textura || im.profundidad || im.ancho != ancho_textura || im.alto != alto_destino) {
            continue;
          }
          const uint32_t distancia = base_textura - direccion;
          for (uint32_t fila = 32; fila < im.alto; fila += 32) {
            if (uint32_t(DesplazamientoMosaico2D(0, int32_t(fila), pitch_destino, 2)) == distancia) {
              base_textura = direccion;
              // Untiled, the rectangle is in screen rows already: they are the whole texture's rows (the tile's
              // RB_COPY_DEST_BASE may be another tile's, as its registers come from the last tile's packets).
              dy = reg.alto_destilado ? uint32_t(y0) : dy + fila;
              base_resuelta = direccion;
              ++piezas_resueltas_;
              break;
            }
          }
          if (base_textura == direccion) {
            break;
          }
        }
      }
      if (((info_destino >> 13) & 0x7) != 0) {
        Avisar(41, "a resolve to a signed or integer copy_dest_number: written as an unsigned fraction");
      }
      // Dynamic resolution (fh1_dk_dr.h, EscalaDelDestino): the bloom and luminance chain's small resolves stay at the game's size,
      // filled by the stretching copy: scaled with the scene, the exposure and bloom taps that assume those sizes read
      // differently at each scale and the exposure swung at every change (the black flash and brighter edges, 2026-11-19).
      float escala_destino = fh1::dr::EscalaDelDestino(destino_render->escala, x1 - x0, fs_copia_estirada_valido_);
      resuelta = ObtenerResuelta(base_textura, ancho_textura, alto_destino, formato_destino,
                                 (info_destino >> 24) & 0x1, false, SesgoDeCopia(info_destino), escala_destino);
      if (resuelta) {
        // A float texture keeps the values before the bias (ImagenDk::sesgo); any other has it applied by the copy.
        const DkImageFormat f = resuelta->imagen.formato;
        const bool flotante = f == DkImageFormat_RGBA16_Float || f == DkImageFormat_RG16_Float ||
                              f == DkImageFormat_R32_Float;
        resuelta->imagen.sesgo = flotante ? SesgoDeCopia(info_destino) : 0;
      }
    }
    if (resuelta) {
      // Untiled tiling: this tile's rows of the full-height target are its EDRAM rows plus its band.
      const int32_t fy0 = y0 + banda, fy1 = y1 + banda;
      static const int32_t volcar = REXCVAR_GET(fh1_dk_volcar_copia);
      if (volcar >= 0 && fotograma_ <= 1) {
        REXLOG_INFO("[deko3d] copy {}: target base {:03X} format {} {}x{}, rows {}..{} (band {}) -> texture {:08X} "
                    "{}x{} at {},{} (destination base {:08X})",
                    numero_copia, info_color & 0xFFF, formato_color, destino_render->ancho, destino_render->alto, fy0,
                    fy1, banda, base_resuelta, resuelta->imagen.ancho, resuelta->imagen.alto, dx, dy,
                    reg.rb_copy_dest_base);
      }
      const uint32_t pedido_ancho = std::min(uint32_t(x1 - x0), destino_render->ancho - uint32_t(x0));
      const uint32_t pedido_alto = std::min(uint32_t(y1 - y0), destino_render->alto - uint32_t(fy0));
      const uint32_t cabe_ancho = resuelta->imagen.ancho > dx ? resuelta->imagen.ancho - dx : 0;
      const uint32_t cabe_alto = resuelta->imagen.alto > dy ? resuelta->imagen.alto - dy : 0;
      const uint32_t ancho = std::min(pedido_ancho, cabe_ancho);
      const uint32_t alto = std::min(pedido_alto, cabe_alto);
      // A scene larger than its resolved texture (an internal resolution above the front buffer's) is shrunk with
      // a linear blit, as the Vulkan path does; otherwise it is copied texel for texel.
      const bool ms = destino_render->muestras > 1;  // fh1_msaa: read by Copiar3D's multisampled shader only
      if (ms && fy1 > int32_t(destino_render->alto)) {
        static bool avisado = false;
        if (!avisado) {
          avisado = true;
          REXLOG_WARN("[deko3d] a resolve of a {}x multisampled target asks for row {}, but those targets are {} rows "
                      "tall (fh1_msaa): the rest is cut off",
                      destino_render->muestras, fy1, destino_render->alto);
        }
      }
      const bool encoger = !ms && cabe_ancho && cabe_alto &&
                           (pedido_ancho * 4 >= cabe_ancho * 5 || pedido_alto * 4 >= cabe_alto * 5);
      // fh1_nativo_frontal_perezoso: the whole scene to the front buffer of the last Swap, not read back.
      const int32_t maximo_lectura = REXCVAR_GET(fh1_nativo_leer_resueltas_texels);
      const bool se_lee = maximo_lectura > 0 && uint64_t(ancho) * alto <= uint64_t(maximo_lectura);
      static const bool frontal_perezoso = REXCVAR_GET(fh1_nativo_frontal_perezoso);
      // FH1-nx: the exponent bias (RB_COPY_DEST_INFO bits 16-21, signed): only the 3D engine's copy can apply it.
      const int32_t sesgo = SesgoDeCopia(reg.rb_copy_dest_info);
      // A float texture holds the values before the bias (ImagenDk::sesgo): the copy does not scale them.
      const bool sin_sesgo = resuelta->imagen.formato == DkImageFormat_RGBA16_Float ||
                             resuelta->imagen.formato == DkImageFormat_RG16_Float ||
                             resuelta->imagen.formato == DkImageFormat_R32_Float;
      const float escala = sin_sesgo ? 1.0f : std::ldexp(1.0f, sesgo);
      const bool frontal = frontal_perezoso && !frontal_apagado_ && !ms && base_resuelta == ultimo_frontal_ && !encoger &&
                           sesgo == 0 && !se_lee && x0 == 0 && y0 == 0 && dx == 0 && dy == 0 && ancho == resuelta->imagen.ancho &&
                           alto == resuelta->imagen.alto;
      // What the resolve reads must be there: the useful area grows to it, a pending clear is done, the band too.
      if (fy1 > 0) {
        destino_render->alto_usado =
            std::max(destino_render->alto_usado, std::min(uint32_t(fy1), destino_render->alto));
      }
      HacerBorradoPendiente(*destino_render);
      CompletarBanda(*destino_render, uint32_t(std::max(fy1, 0)), false, 0);
      if (frontal && uint32_t(x0) < destino_render->ancho && ancho && alto) {
        if (frontal_.pendiente && frontal_.base != base_resuelta) {
          MaterializarFrontal();
        }
        frontal_ = {true, base_resuelta, destino_render, resuelta, ancho, alto};
        frontal_obsoleta_ = 0;
        resuelta->escrita = true;
        ++resuelta->imagen.version;
        SombraMinimoResueltaEscrita(base_resuelta);
        ++frontales_ahorrados_;
      } else if (uint32_t(x0) < destino_render->ancho && uint32_t(fy0) < destino_render->alto && ancho && alto) {
        const DkImageView origen_vista = VistaCompleta(destino_render->imagen);
        const DkImageView destino_vista = VistaCompleta(resuelta->imagen.imagen);
        // On the 3D engine, except the shrink (a linear blit) and the small resolves the game reads back (their
        // read-back is a copy engine transfer: both go there, one after the other, with no barrier between).
        static const bool copias_3d = REXCVAR_GET(fh1_dk_copias_3d);
        const bool otra_escala = destino_render->escala != resuelta->imagen.escala;
        if (escala != 1.0f && (encoger || otra_escala)) {
          Rechazar(32, "resolve exponent bias on a shrinking copy (a linear blit): not applied");
        }
        if (encoger || (se_lee && !copias_3d && escala == 1.0f && !ms && destino_render->escala == 1.0f) ||
            !Copiar3DBandas(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto, resuelta->imagen, dx, dy, escala)) {
          if (ms) {
            Rechazar(33, "a multisampled resolve could not be drawn (the multisampled copy shaders)");
          }
          // fh1_nativo_omitir_resueltas_repetidas: the copy engine or the 2D engine writes it from here on.
          Escribio(resuelta->imagen);
          MarcarGpu(kGpuCopias);
          AntesDeTransferir();
          if (ms) {
            // nothing: a multisampled image cannot go through the copy engine or the 2D engine
          } else if (encoger) {
            const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), pedido_ancho, pedido_alto);
            const DkImageRect b = RectoH(resuelta->imagen, dx, dy, cabe_ancho, cabe_alto);
            dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, DkBlitFlag_FilterLinear, 0);
            MarcarTransferencia(1, destino_render, &resuelta->imagen, cabe_ancho, cabe_alto);
          } else if (otra_escala) {
            // Dynamic resolution: a scaled target into a texture at the game's size (a read-back one): a linear blit.
            const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto);
            const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
            // The fallback when the stretching copy was refused: nearest (the 2D engine's linear filter on float formats is untried).
            dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, 0, 0);
            MarcarTransferencia(1, destino_render, &resuelta->imagen, ancho, alto);
          } else if (destino_render->formato != resuelta->imagen.formato) {
            // Another format (the 7e3 scene into a 2_10_10_10 texture): the 2D engine converts, texel for texel.
            const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto);
            const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
            dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, 0, 0);
            MarcarTransferencia(1, destino_render, &resuelta->imagen, ancho, alto);
          } else {
            DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto);
            const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
            a.width = b.width;  // one scale: the same size (the rounding of two offsets may differ by a pixel)
            a.height = b.height;
            dkCmdBufCopyImage(cmd, &origen_vista, &a, &destino_vista, &b, 0);
            MarcarTransferencia(2, destino_render, &resuelta->imagen, ancho, alto);
          }
        }
        resuelta->escrita = true;
        ++resuelta->imagen.version;
        SombraMinimoResueltaEscrita(base_resuelta);
        ++copias_;
        static const int32_t volcar_copia = REXCVAR_GET(fh1_dk_volcar_copia);
        if (volcar_copia >= 0 && numero_copia == uint32_t(volcar_copia)) {
          VolcarImagen(*destino_render, numero_copia, "target");
          VolcarImagen(resuelta->imagen, numero_copia, "texture");
        }
        if (encoger) {
          LeerResuelta(reg, resuelta->imagen, x0, y0, dx, dy, cabe_ancho, cabe_alto);
        } else {
          LeerResuelta(reg, resuelta->imagen, x0, y0, dx, dy, ancho, alto);
        }
        OlvidarEstado();
      }
    }
  }
  // fh1_nativo_saltar_borrados_repetidos: the target already holds that value and nothing has been drawn since.
  static const bool saltar_repetidos = REXCVAR_GET(fh1_nativo_saltar_borrados_repetidos);
  if (borrar_color && saltar_repetidos) {
    const uint64_t valor = uint64_t(reg.rb_color_clear) | (uint64_t(reg.rb_color_clear_lo) << 32);
    const auto it = borrado_previo_.find(destino_render->serie);
    if (it != borrado_previo_.end() && it->second.dibujos == dibujados_ && it->second.valor == valor &&
        it->second.Cubre(y0 + banda, y1 + banda, x0, x1)) {
      ++borrados_saltados_;
      borrar_color = false;
    }
  }
  if (borrar_color) {
    const uint64_t valor = uint64_t(reg.rb_color_clear) | (uint64_t(reg.rb_color_clear_lo) << 32);
    borrado_previo_[destino_render->serie] = {valor, dibujados_, y0 + banda, y1 + banda, x0, x1};
    ColorDeBorrado(formato_color, valor, destino_render->borrado_color);
    // Done when the target is next bound (EmpezarPase), resolved or painted, not now: the front buffer may still be
    // painted from it, and a later clear makes this one unnecessary.
    ++borrados_;
    if (BorradoDeBanda(*destino_render, y0 + banda, y1 + banda, x0, x1)) {
      // done: only the copied rows (the other bands of the untiled target are still to be resolved)
    } else {
      destino_render->borrado_pendiente = true;
      static const bool aplazar = REXCVAR_GET(fh1_dk_borrado_color_aplazado);
      if (aplazar) {
        ++borrados_aplazados_;
      } else {
        HacerBorradoPendiente(*destino_render);
      }
    }
  }
  if ((control >> 9) & 0x1) {
    BorrarProfundidad(reg, pitch);
  }
  return true;
}

// Untiled tiling (Pinyon Shift's fh1_native_executor Resolve): a later tile's window offset moves its screen rows to
// EDRAM row 0; the untiled target holds them at their screen rows, its band (the offset's negated y).
int32_t RenderDk::BandaDeMosaico(const RegistrosCopia& reg) {
  if (reg.alto_destilado) {
    return 0;  // the replay's untiling: the rectangle is in screen rows (Rectangulo)
  }
  return std::max(0, -ExtenderSigno15((reg.pa_sc_window_offset >> 16) & 0x7FFF));
}

// A resolve's clear covers its rectangle in EDRAM, not the whole surface. Untiled, the first tile's clear must not
// wipe the later tiles' rows before they are resolved: a clear that does not cover the target's used rows is done now,
// on those rows only (its values already in the image), without the deferred-clear bookkeeping. false: the clear
// covers the target, the usual (deferred) path does it.
bool RenderDk::BorradoDeBanda(ImagenDk& destino, int32_t desde, int32_t hasta, int32_t izquierda, int32_t derecha) {
  desde = std::max(desde, 0);
  hasta = std::min(hasta, int32_t(destino.alto));
  // FH1-nx: the clear covers the copy's rectangle, columns too. FH1's post chain resolves-and-clears small regions of
  // its 1280-wide 7e3 target (320x192, 64x32...): cleared as whole rows they wiped the scene's top tile, which the
  // next frame's first tile resolve then read as black.
  izquierda = std::max(izquierda, 0);
  derecha = std::min(derecha, int32_t(destino.ancho));
  const bool ancho_entero = izquierda <= 0 && uint32_t(derecha) >= destino.ancho;
  const uint32_t usados = std::max<uint32_t>(destino.alto_usado, 720);
  if (ancho_entero && desde <= 0 && uint32_t(hasta) >= std::min(usados, destino.alto)) {
    return false;
  }
  if (hasta <= desde || derecha <= izquierda) {
    return true;
  }
  AntesDeCambiarDestino(&destino);
  HacerBorradoPendiente(destino);
  AsegurarTrabajo();
  EmitirCieloPendiente();
  AntesDe3D();
  MarcarGpu(kGpuBorrados);
  DkCmdBuf cmd = nucleo_.comandos();
  const DkImageView vista = VistaCompleta(destino.imagen);
  const uint32_t izquierda_h = destino.H(uint32_t(izquierda)), desde_h = destino.H(uint32_t(desde));
  const DkScissor tijera = {izquierda_h, desde_h, destino.H(uint32_t(derecha)) - izquierda_h,
                            destino.H(uint32_t(hasta)) - desde_h};
  FijarMuestras(destino.muestras);
  if (destino.profundidad) {
    dkCmdBufBindRenderTargets(cmd, nullptr, 0, &vista);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    dkCmdBufClearDepthStencil(cmd, true, destino.borrado_z, 0xFF, destino.borrado_estencil);
  } else {
    dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
    dkCmdBufSetScissors(cmd, 0, &tijera, 1);
    const float* c = destino.borrado_color;
    dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, c[0], c[1], c[2], c[3]);
  }
  UnionBorrado(destino.serie, uint32_t(desde), uint32_t(hasta));
  ++borrados_de_banda_;
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the rows hold the clear value now
  OlvidarEstado();
  return true;
}

void RenderDk::BorrarProfundidad(const RegistrosCopia& reg, uint32_t pitch) {
  const uint32_t info = reg.rb_depth_info;
  ImagenDk* profundidad = DestinoProfundidad(info & 0xFFF, (info >> 16) & 0x1, pitch, MuestrasDeSuperficie(reg.rb_surface_info));
  if (!profundidad) {
    return;
  }
  SombraMinimoAntesDeBorrar(*profundidad);
  profundidad->contenido_invalido = false;  // cleared: what a swap took away is no longer needed
  static const bool saltar_repetidos = REXCVAR_GET(fh1_nativo_saltar_borrados_repetidos);
  // FH1-nx: the rows first, so a repeated clear is skipped only over the rows it already covered (EstadoBorrado).
  int32_t x0, y0, x1, y1;
  const bool con_rectangulo = Rectangulo(reg, pitch, x0, y0, x1, y1);
  const int32_t banda = con_rectangulo ? BandaDeMosaico(reg) : 0;
  const int32_t desde = con_rectangulo ? y0 + banda : 0, hasta = con_rectangulo ? y1 + banda : INT32_MAX;
  const int32_t izquierda = con_rectangulo ? x0 : 0, derecha = con_rectangulo ? x1 : INT32_MAX;
  EstadoBorrado& previo = borrado_previo_[profundidad->serie];
  if (saltar_repetidos && previo.dibujos == dibujados_ && previo.valor == reg.rb_depth_clear &&
      previo.Cubre(desde, hasta, izquierda, derecha)) {
    ++borrados_saltados_;
    return;
  }
  previo = {reg.rb_depth_clear, dibujados_, desde, hasta, izquierda, derecha};
  ++borrados_profundidad_;
  profundidad->borrado_z = float(reg.rb_depth_clear >> 8) / 16777215.0f;
  profundidad->borrado_estencil = uint8_t(reg.rb_depth_clear & 0xFF);
  if (con_rectangulo) {
    if (BorradoDeBanda(*profundidad, desde, hasta, izquierda, derecha)) {
      return;
    }
  }
  profundidad->borrado_pendiente = true;
  static const bool aplazar = REXCVAR_GET(fh1_dk_borrado_z_aplazado);
  if (aplazar) {
    ++borrados_aplazados_;  // done when the target is next bound (EmpezarPase), copied or swapped
    return;
  }
  HacerBorradoPendiente(*profundidad);
}

void RenderDk::HacerBorradoPendiente(ImagenDk& destino) {
  if (!destino.borrado_pendiente) {
    return;
  }
  AntesDeCambiarDestino(&destino);
  destino.borrado_pendiente = false;
  AsegurarTrabajo();
  EmitirCieloPendiente();
  AntesDe3D();
  MarcarGpu(kGpuBorrados);
  const DkImageView vista = VistaCompleta(destino.imagen);
  if (destino.profundidad) {
    dkCmdBufBindRenderTargets(nucleo_.comandos(), nullptr, 0, &vista);
  } else {
    dkCmdBufBindRenderTarget(nucleo_.comandos(), &vista, nullptr);
  }
  FijarMuestras(destino.muestras);
  BorrarFilas(destino, 0, 0, AltoDeBorrado(destino));
  OlvidarEstado();
}

uint32_t RenderDk::AltoDeBorrado(const ImagenDk& destino) const {
  static const bool area_util = REXCVAR_GET(fh1_dk_borrar_area_util);
  if (!area_util || !destino.alto_usado) {
    return destino.alto;
  }
  return std::min(destino.alto, (destino.alto_usado + 7) & ~7u);
}

void RenderDk::BorrarFilas(ImagenDk& destino, uint32_t i, uint32_t desde, uint32_t hasta) {
  if (hasta <= desde) {
    return;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  const uint32_t desde_h = destino.H(desde);
  const DkScissor tijera = {0, desde_h, destino.ancho_h, destino.H(hasta) - desde_h};
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);  // clears respect the scissor (HowToDeko3d.md, section 6, item 9)
  if (destino.profundidad) {
    // The clear also sets the ZCULL data of the bound depth (deko3d).
    dkCmdBufClearDepthStencil(cmd, true, destino.borrado_z, 0xFF, destino.borrado_estencil);
  } else {
    const float* c = destino.borrado_color;
    dkCmdBufClearColorFloat(cmd, i, DkColorMask_RGBA, c[0], c[1], c[2], c[3]);
  }
  UnionBorrado(destino.serie, desde, hasta);
  destino.alto_borrado = desde == 0 ? hasta : std::max(destino.alto_borrado, hasta);
  destino.banda_sucia = destino.alto_borrado < destino.alto;
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas
}

void RenderDk::CompletarBanda(ImagenDk& destino, uint32_t hasta, bool ligado, uint32_t i) {
  hasta = std::min(hasta, destino.alto);
  if (hasta > destino.alto_usado) {
    destino.alto_usado = hasta;
  }
  // A pending clear will cover the useful area as it is when it is done.
  if (!destino.banda_sucia || hasta <= destino.alto_borrado || destino.borrado_pendiente) {
    return;
  }
  const uint32_t desde = destino.alto_borrado;
  const uint32_t hasta_banda = std::max(AltoDeBorrado(destino), std::min(destino.alto, (hasta + 7) & ~7u));
  ++bandas_completadas_;
  if (ligado) {
    BorrarFilas(destino, i, desde, hasta_banda);  // the target is bound in the current pass
    g_.valido = false;  // the scissor is the clear's
    g_.vtx_mascara = 0;
    return;
  }
  AntesDeCambiarDestino(&destino);
  AsegurarTrabajo();
  EmitirCieloPendiente();
  AntesDe3D();
  MarcarGpu(kGpuBorrados);
  const DkImageView vista = VistaCompleta(destino.imagen);
  if (destino.profundidad) {
    dkCmdBufBindRenderTargets(nucleo_.comandos(), nullptr, 0, &vista);
  } else {
    dkCmdBufBindRenderTarget(nucleo_.comandos(), &vista, nullptr);
  }
  FijarMuestras(destino.muestras);
  BorrarFilas(destino, 0, desde, hasta_banda);
  OlvidarEstado();
}

void RenderDk::MaterializarFrontal() {
  if (!frontal_.pendiente) {
    return;
  }
  frontal_.pendiente = false;
  ++frontales_copiados_;
  ImagenDk& destino = frontal_.resuelta->imagen;
  if (!Copiar3D(*frontal_.destino, 0, 0, frontal_.ancho, frontal_.alto, destino, 0, 0)) {
    Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
    AsegurarTrabajo();
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    const DkImageView origen_vista = VistaCompleta(frontal_.destino->imagen);
    const DkImageView destino_vista = VistaCompleta(destino.imagen);
    const DkImageRect rect = {0, 0, 0, frontal_.destino->H(frontal_.ancho), frontal_.destino->H(frontal_.alto), 1};
    dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &rect, &destino_vista, &rect, 0);
    MarcarTransferencia(3, nullptr, nullptr, rect.width, rect.height);
  }
}

void RenderDk::IntercambiarImagenes(ImagenDk& destino, ImagenDk& resuelta) {
  std::swap(destino.imagen, resuelta.imagen);
  std::swap(destino.memoria, resuelta.memoria);
  std::swap(destino.serie, resuelta.serie);  // the descriptors go with their image
  // fh1_nativo_omitir_resueltas_repetidas: neither slot holds what it copied last (the write stamp stays with the image,
  // the record with the slot), so both forget theirs and take a new stamp.
  destino.ultima_copia = ImagenDk::UltimaCopia{};
  resuelta.ultima_copia = ImagenDk::UltimaCopia{};
  Escribio(destino);
  Escribio(resuelta);
  ++generacion_texturas_;  // the address now samples another image: the per-fetch cache looks again
  borrado_previo_.erase(destino.serie);  // the target holds another image: its last clear no longer holds
  OlvidarEstado();  // the bound target, if it was this one, is another image now
  invalidar_zcull_ |= destino.profundidad;
  ++intercambios_;
}

void RenderDk::RestaurarContenido(ImagenDk& destino, bool para_resolver) {
  if (!destino.contenido_invalido) {
    return;
  }
  destino.contenido_invalido = false;
  const auto it = resueltas_.find(destino.resuelta_base);
  if (it == resueltas_.end() || it->second.imagen.ancho != destino.ancho || it->second.imagen.alto != destino.alto ||
      it->second.imagen.formato != destino.formato || it->second.imagen.escala != destino.escala) {
    return;  // unknown where it went: the target keeps what it has, as the Vulkan path
  }
  // fh1_nativo_sombra_minimo: the car pass of the shadow map, drawn over a cleared target instead.
  if (!para_resolver && SombraMinimoEnVezDeRestaurar(destino)) {
    return;
  }
  AsegurarTrabajo();
  EmitirCieloPendiente();
  UnionBorrado(destino.serie, 0, destino.alto);  // the target is written whole
  if (!Copiar3D(it->second.imagen, 0, 0, destino.ancho, destino.alto, destino, 0, 0)) {
    Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    const DkImageView origen_vista = VistaCompleta(it->second.imagen.imagen);
    const DkImageView destino_vista = VistaCompleta(destino.imagen);
    const DkImageRect rect = {0, 0, 0, destino.ancho_h, destino.alto_h, 1};
    dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &rect, &destino_vista, &rect, 0);
    MarcarTransferencia(4, &it->second.imagen, &destino, rect.width, rect.height);
  }
  borrado_previo_.erase(destino.serie);
  invalidar_zcull_ |= destino.profundidad;
  destino.alto_borrado = destino.alto;  // all of it holds the texture's content now: no band left
  destino.banda_sucia = false;
  ++restauraciones_;
  OlvidarEstado();
}

// Depth to a resolved texture of the host depth format, which the draws sample as k_24_8: the Vulkan path's
// CopiarProfundidad without the scaled shadow map. A whole target resolved to a texture of its size and format (the
// 1600x1600 shadow maps) swaps images instead of copying (fh1_nativo_resolver_sin_copia), with or without the clear
// (fh1_nativo_intercambiar_sin_borrado); the target gets its content back if the game draws on it again first.
void RenderDk::CopiarProfundidad(const RegistrosCopia& reg, uint32_t pitch, bool borrara) {
  const uint32_t info_destino = reg.rb_copy_dest_info;
  if ((info_destino >> 3) & 0x1) {
    Rechazar(3, "copy to a 3D or array texture: not yet");
    return;
  }
  int32_t x0, y0, x1, y1;
  if (!Rectangulo(reg, pitch, x0, y0, x1, y1)) {
    return;
  }
  // Untiled tiling: the source rows are the EDRAM rows plus this tile's band (the destination stays as computed).
  const int32_t banda = BandaDeMosaico(reg);
  const uint32_t info = reg.rb_depth_info;
  ++copias_profundidad_;
  ImagenDk* profundidad = DestinoProfundidad(info & 0xFFF, (info >> 16) & 0x1, pitch, MuestrasDeSuperficie(reg.rb_surface_info));
  if (!profundidad) {
    return;
  }
  const uint32_t pitch_destino = reg.rb_copy_dest_pitch & 0x3FFF;
  const uint32_t alto_destino = (reg.rb_copy_dest_pitch >> 16) & 0x3FFF;
  // FH1-nx: the texture is the one at RB_COPY_DEST_BASE, the rectangle at its own place in it. FH1 resolves its far
  // shadow cascades as the four 512x512 quarters of one 1024x1024 atlas (rects 0,0 / 512,0 / 0,512 / 512,512, same
  // destination base): with the base moved to each rectangle's corner (the hardware's address of its first texel),
  // each quarter became a texture of its own, the atlas held only the first, and every shadow beyond the nearest
  // cascade was missing.
  uint32_t base = reg.rb_copy_dest_base & 0x1FFFFFFF;
  uint32_t dx = uint32_t(x0);
  uint32_t dy = uint32_t(y0);
  // And a destination that is a texture's base plus the tiled offset of a 32-row step goes into that texture at those
  // rows, as for color (Copiar): FH1 resolves its scene depth in three 256-row tiles, each to the base of the next
  // band (1DAC5000, 1DC05000 = + row 256, 1DD45000 = + row 512), and the scene depth held only its top band.
  if (resueltas_.find(base) == resueltas_.end()) {
    for (const auto& [direccion, otra] : resueltas_) {
      const ImagenDk& im = otra.imagen;
      if (!im.profundidad || im.ancho != pitch_destino || im.alto != alto_destino || base <= direccion) {
        continue;
      }
      bool hallada = false;
      for (uint32_t fila = 32; fila < im.alto; fila += 32) {
        if (uint32_t(DesplazamientoMosaico2D(0, int32_t(fila), pitch_destino, 2)) == base - direccion) {
          base = direccion;
          dy += fila;
          hallada = true;
          break;
        }
      }
      if (hallada) {
        break;
      }
    }
  }
  const uint32_t formato_textura = ((info >> 16) & 0x1) ? 23 : 22;  // k_24_8_FLOAT : k_24_8
  // Its width as for color (the pitch is padded to 32 texels; see Copiar).
  const uint32_t ancho_textura = pitch_destino;  // FH1-nx: the pitch, as for color (Copiar)
  Resuelta* resuelta = ObtenerResuelta(base, ancho_textura, alto_destino, formato_textura, false, true, 0,
                                       profundidad->escala);  // dynamic resolution: a depth texture at its target's scale
  // FH1-nx (diagnosis, the far shadow cascades): each depth copy destination once, with what it copies.
  if (copias_z_avisadas_.size() < 32 && copias_z_avisadas_.insert(base).second) {
    REXLOG_INFO("[deko3d] depth copy to {:08X} (pitch {}, height {}): rect {},{}..{},{} band {} from depth target "
                "base {:03X} {}x{} (format {}), to {},{} in a {}x{} texture",
                base, pitch_destino, alto_destino, x0, y0, x1, y1, banda, info & 0xFFF, profundidad->ancho,
                profundidad->alto, (info >> 16) & 0x1, dx, dy, resuelta ? resuelta->imagen.ancho : 0,
                resuelta ? resuelta->imagen.alto : 0);
  }
  if (!resuelta) {
    return;
  }
  const uint32_t ancho = std::min({uint32_t(x1 - x0), profundidad->ancho - uint32_t(x0), resuelta->imagen.ancho - dx});
  const uint32_t alto = std::min({uint32_t(y1 - y0), profundidad->alto - uint32_t(y0 + banda), resuelta->imagen.alto - dy});
  if (!ancho || !alto || uint32_t(x0) >= profundidad->ancho || uint32_t(y0 + banda) >= profundidad->alto ||
      dx >= resuelta->imagen.ancho || dy >= resuelta->imagen.alto) {
    return;
  }
  AsegurarTrabajo();
  EmitirCieloPendiente();
  // What is resolved must be the target's real content: a swap may have taken it away, a clear may be pending, the
  // useful area grows to what is read.
  RestaurarContenido(*profundidad, true);
  if (y1 + banda > 0) {
    profundidad->alto_usado = std::max(profundidad->alto_usado, std::min(uint32_t(y1 + banda), profundidad->alto));
  }
  HacerBorradoPendiente(*profundidad);
  CompletarBanda(*profundidad, uint32_t(std::max(y1 + banda, 0)), false, 0);
  static const bool sin_copia = REXCVAR_GET(fh1_nativo_resolver_sin_copia);
  const bool entero = x0 == 0 && y0 + banda == 0 && dx == 0 && dy == 0 && ancho == profundidad->ancho &&
                      alto == profundidad->alto && resuelta->imagen.ancho == profundidad->ancho &&
                      resuelta->imagen.alto == profundidad->alto && resuelta->imagen.formato == profundidad->formato &&
                      resuelta->imagen.escala == profundidad->escala;
  if (sin_copia && entero && profundidad->muestras <= 1 &&
      (borrara || REXCVAR_GET(fh1_nativo_intercambiar_sin_borrado))) {
    IntercambiarImagenes(*profundidad, resuelta->imagen);
    profundidad->contenido_invalido = true;  // its content is in the texture now
    profundidad->resuelta_base = base;
    resuelta->escrita = true;
    ++resuelta->imagen.version;
    SombraMinimoResueltaEscrita(base);
    SombraMinimoTrasIntercambio(*profundidad, base, borrara);
    return;
  }
  SombraMinimoCopiaDesde(*profundidad);
  // On the 3D engine (gl_FragDepth): compressed depth must not go through the copy engine.
  if (!Copiar3D(*profundidad, uint32_t(x0), uint32_t(y0 + banda), ancho, alto, resuelta->imagen, dx, dy)) {
    if (profundidad->muestras > 1) {
      Rechazar(33, "a multisampled depth resolve could not be drawn (the multisampled copy shaders)");
      return;
    }
    Escribio(resuelta->imagen);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    const DkImageView origen_vista = VistaCompleta(profundidad->imagen);
    const DkImageView destino_vista = VistaCompleta(resuelta->imagen.imagen);
    DkImageRect a = RectoH(*profundidad, uint32_t(x0), uint32_t(y0 + banda), ancho, alto);
    const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
    a.width = b.width;
    a.height = b.height;
    dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &a, &destino_vista, &b, 0);
    MarcarTransferencia(5, profundidad, &resuelta->imagen, ancho, alto);
  }
  resuelta->escrita = true;
  ++resuelta->imagen.version;
  SombraMinimoResueltaEscrita(base);
  ++copias_;
  OlvidarEstado();
}

// ---- fh1_nativo_sombra_minimo (the Vulkan backend's, fh1_nativo_destinos.cpp, with the same guards)

void RenderDk::SombraMinimoDiferencia(const char* motivo, uint32_t dato) {
  ++sm_diferencias_;
  if (sm_fase_ != kSmApagada) {
    sm_fase_ = kSmApagada;
    REXLOG_ERROR("[deko3d] shadow minimum: MISMATCH ({}; data {:08X}). Off for the session: the shadow map "
                 "is restored by copying again",
                 motivo, dato);
  }
}

void RenderDk::SombraMinimoNoApto(const char* motivo, uint32_t dato) {
  if (sm_fase_ != kSmApagada) {
    sm_fase_ = kSmApagada;
    REXLOG_WARN("[deko3d] shadow minimum: not applied this session ({}; data {:08X})", motivo, dato);
  }
}

void RenderDk::SombraMinimoFalloCiclo(const char* motivo, uint32_t dato, bool permanente) {
  sm_ciclo_limpio_ = false;
  if (sm_ciclo_borrado_) {
    SombraMinimoDiferencia(motivo, dato);
  } else if (permanente) {
    SombraMinimoNoApto(motivo, dato);
  }
}

bool RenderDk::SombraMinimoEncendido() const {
  return REXCVAR_GET(fh1_nativo_sombra_minimo) && REXCVAR_GET(fh1_nativo_pcf_barato);
}

// After a whole depth target was resolved by swapping: without a clear it starts a cycle (the texture got the world),
// with a clear after the car pass it ends it (the texture got the cars).
void RenderDk::SombraMinimoTrasIntercambio(const ImagenDk& destino, uint32_t base, bool borrara) {
  if (destino.ancho != kLadoSombras || destino.alto != kLadoSombras) {
    return;
  }
  if (!borrara) {
    if (sm_estado_ == kSmCoches && sm_ciclo_borrado_) {
      SombraMinimoDiferencia("the cars-only target is resolved without a clear", base);
    }
    if (sm_estado_ != kSmLibre) {
      sm_limpios_seguidos_ = 0;
    }
    sm_estado_ = kSmTrasMundo;
    sm_destino_ciclo_ = &destino;
    sm_mundo_ciclo_ = base;
    sm_ciclo_limpio_ = true;
    sm_ciclo_borrado_ = false;
    sm_mundo_reescrito_ = false;
    sm_encendido_ = SombraMinimoEncendido();
    return;
  }
  if (sm_estado_ != kSmCoches || &destino != sm_destino_ciclo_) {
    if (sm_estado_ != kSmLibre) {
      sm_limpios_seguidos_ = 0;
    }
    sm_estado_ = kSmLibre;
    return;
  }
  sm_estado_ = kSmLibre;
  ++sm_ciclos_;
  if (sm_ciclo_borrado_) {
    if (base != sm_coches_) {
      SombraMinimoDiferencia("the cars' resolve goes to another texture", base);
      sm_coches_ = base;
    }
    sm_virtual_ = true;
    sm_virtual_valida_ = !sm_mundo_reescrito_;
    if (sm_mundo_reescrito_) {
      SombraMinimoDiferencia("the world texture was written again inside the cycle", sm_mundo_);
    }
    ++sm_ciclos_aplicados_;
    return;
  }
  if (base != sm_coches_ || sm_mundo_ciclo_ != sm_mundo_ || sm_destino_ciclo_ != sm_destino_) {
    if (sm_fase_ == kSmAplicando) {
      SombraMinimoNoApto("a shadow map cycle different from the learned one appears (the data is its texture)", base);
      return;
    }
    sm_coches_ = base;
    sm_mundo_ = sm_mundo_ciclo_;
    sm_destino_ = sm_destino_ciclo_;
    sm_limpios_seguidos_ = 0;
  }
  sm_limpios_seguidos_ = (sm_ciclo_limpio_ && !sm_mundo_reescrito_) ? sm_limpios_seguidos_ + 1 : 0;
  if (sm_fase_ == kSmMirando && sm_encendido_ && sm_limpios_seguidos_ >= kSombraMinimoCiclos) {
    sm_fase_ = kSmAplicando;
    REXLOG_INFO("[deko3d] shadow minimum: APPLYING after {} clean cycles in a row (world at {:08X}, cars at "
                "{:08X}): the cars' pass is drawn over the cleared target and not copied",
                sm_limpios_seguidos_, sm_mundo_, sm_coches_);
  }
}

// From RestaurarContenido: the target lost its content in a swap and is about to be drawn on. While applying, the car
// pass gets a clear to 1.0 (done when the pass binds it) instead of the world copied back.
bool RenderDk::SombraMinimoEnVezDeRestaurar(ImagenDk& destino) {
  if (&destino != sm_destino_ciclo_ || sm_estado_ != kSmTrasMundo) {
    if (&destino == sm_destino_ciclo_ && sm_estado_ == kSmCoches) {
      SombraMinimoFalloCiclo("the cars' target is restored again", destino.resuelta_base, false);
    }
    return false;
  }
  if (destino.resuelta_base != sm_mundo_ciclo_) {
    SombraMinimoFalloCiclo("the target is restored from another texture", destino.resuelta_base, false);
    return false;
  }
  sm_estado_ = kSmCoches;
  if (sm_fase_ != kSmAplicando || !sm_encendido_ || &destino != sm_destino_ || sm_mundo_ciclo_ != sm_mundo_ ||
      !sm_coches_) {
    return false;
  }
  destino.borrado_z = 1.0f;
  destino.borrado_estencil = 0;
  destino.borrado_pendiente = true;  // EmpezarPase clears it right after binding it
  borrado_previo_.erase(destino.serie);  // not the game's clear: its next one cannot be skipped
  sm_ciclo_borrado_ = true;
  return true;
}

void RenderDk::SombraMinimoCopiaDesde(const ImagenDk& origen) {
  if (&origen == sm_destino_ciclo_ && sm_estado_ != kSmLibre) {
    SombraMinimoFalloCiclo("the shadow map target is copied from in the middle of the cycle", 0, false);
  }
}

void RenderDk::SombraMinimoAntesDeBorrar(const ImagenDk& destino) {
  if (&destino == sm_destino_ciclo_ && sm_estado_ != kSmLibre) {
    sm_limpios_seguidos_ = 0;
    sm_estado_ = kSmLibre;
  }
}

void RenderDk::SombraMinimoResueltaEscrita(uint32_t base) {
  if (sm_virtual_) {
    if (base == sm_coches_) {
      sm_virtual_ = false;
    } else if (base == sm_mundo_) {
      sm_virtual_valida_ = false;
    }
  }
  if (sm_estado_ != kSmLibre && base == sm_mundo_ciclo_) {
    sm_mundo_reescrito_ = true;
  }
}

bool RenderDk::PaseDeCochesSombra(const ImagenDk* profundidad, bool solo_profundidad) {
  if (!profundidad || profundidad != sm_destino_ciclo_ || sm_estado_ != kSmCoches) {
    return false;
  }
  if (!solo_profundidad) {
    SombraMinimoFalloCiclo("the cars' pass has a color target", 0, true);
  }
  return true;
}

void RenderDk::DibujoDeCochesSombra(bool exacto, uint32_t control_z) {
  ++sm_dibujos_coches_;
  if (!exacto) {
    ++sm_dibujos_no_exactos_;
    SombraMinimoFalloCiclo("a cars draw does not keep the minimum (the data is its Z control)", control_z, true);
  }
}

uint32_t RenderDk::DireccionSombraCoches() const {
  return (sm_virtual_ || (sm_encendido_ && sm_fase_ != kSmApagada)) ? sm_coches_ : 0;
}

const ImagenDk* RenderDk::CompaneraSombraCoches(bool capaz, uint32_t ps) {
  if (sm_virtual_) {
    const auto it = resueltas_.find(sm_mundo_);
    const bool mundo = it != resueltas_.end() && it->second.escrita;
    if (!sm_virtual_valida_ || !capaz || !mundo) {
      ++sm_lecturas_incapaces_;
      SombraMinimoDiferencia(!sm_virtual_valida_ ? "the cars-only texture is sampled and the world's is already from "
                                                   "another cycle (the data is the pixel shader)"
                             : !capaz ? "a pixel shader without tfetch2DSombraMin samples the cars-only texture "
                                        "(the data is its number)"
                                      : "the world texture is missing (the data is the pixel shader)",
                             ps);
      return nullptr;
    }
    ++sm_lecturas_minimo_;
    return &it->second.imagen;
  }
  if (sm_estado_ != kSmLibre) {
    ++sm_lecturas_a_destiempo_;
    SombraMinimoNoApto("the cars' texture is sampled between the two resolves (the data is the pixel shader)",
                       ps);
  }
  if (!capaz) {
    ++sm_lecturas_incapaces_;
    SombraMinimoNoApto("a pixel shader without tfetch2DSombraMin samples the cars' texture (the data is its number)",
                       ps);
    return nullptr;
  }
  const auto it = resueltas_.find(sm_coches_);
  if (!sm_encendido_ || sm_fase_ == kSmApagada || it == resueltas_.end() || !it->second.escrita) {
    ++sm_lecturas_normales_;
    return nullptr;
  }
  ++sm_lecturas_si_misma_;  // the minimum with itself: the variants with the bit already exist when applying starts
  return &it->second.imagen;
}

// ---- The replay's image check: a whole resolved texture read back

bool RenderDk::LeerResueltaEntera(uint32_t direccion, std::vector<uint8_t>& texeles, uint32_t& ancho, uint32_t& alto,
                                  uint32_t& formato) {
  if (direccion & 0x80000000u) {  // a parked one (DireccionesResueltas)
    uint32_t k = (direccion >> 29) & 0x3;
    for (auto [a, b] = resueltas_aparcadas_.equal_range(direccion & 0x1FFFFFFF); a != b; ++a) {
      if (!k--) {
        return LeerImagen(a->second.imagen, texeles, ancho, alto, formato);
      }
    }
    return false;
  }
  const auto it = resueltas_.find(direccion & 0x1FFFFFFF);
  if (it == resueltas_.end()) {  // FH1-nx: depth too (the shadow cascades), the 32-bit word as the GPU stores it
    return false;
  }
  return LeerImagen(it->second.imagen, texeles, ancho, alto, formato);
}

// A whole image read back as the GPU holds it (4 or 8 bytes a texel, color only), closing the open work and waiting
// for the GPU; a new work is opened after it.
bool RenderDk::LeerImagen(const ImagenDk& imagen, std::vector<uint8_t>& texeles, uint32_t& ancho, uint32_t& alto,
                          uint32_t& formato) {
  uint32_t bytes_texel = 0;
  switch (imagen.formato) {
    case DkImageFormat_RGBA8_Unorm:
    case DkImageFormat_RGB10A2_Unorm:
    case DkImageFormat_R32_Float:
    case DkImageFormat_RG16_Float:
      bytes_texel = 4;
      break;
    case DkImageFormat_RGBA16_Float:
    case DkImageFormat_RG32_Float:
      bytes_texel = 8;
      break;
    case DkImageFormat_Z24S8:  // the image check's depth snapshots: the 32-bit word as the GPU stores it
      bytes_texel = 4;
      break;
    default:
      return false;
  }
  ancho = imagen.ancho_h;  // the image's own pixels (dynamic resolution)
  alto = imagen.alto_h;
  formato = uint32_t(imagen.formato);
  const uint32_t bytes = ancho * alto * bytes_texel;
  // CPU-cached, GPU-uncached, as the renderer's read-backs (HowToDeko3d.md, 5.7).
  deko::Dispositivo& disp = proveedor_.dispositivo();
  DkMemBlock bloque = disp.CrearBloque((bytes + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1),
                                       DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached,
                                       "image check read-back");
  dkMemBlockFlushCpuCache(bloque, 0, bytes);
  AsegurarTrabajo();
  EmitirCieloPendiente();
  AntesDeTransferir();
  const DkImageView vista = VistaCompleta(imagen.imagen);
  const DkImageRect rect = {0, 0, 0, ancho, alto, 1};
  const DkCopyBuf destino = {dkMemBlockGetGpuAddr(bloque), ancho * bytes_texel, bytes};
  dkCmdBufCopyImageToBuffer(nucleo_.comandos(), &vista, &rect, &destino, 0);
  transferencia_sin_barrera_ = true;
  CerrarTrabajo();
  nucleo_.EsperarGpu();
  dkMemBlockFlushCpuCache(bloque, 0, bytes);
  const uint8_t* cpu = static_cast<const uint8_t*>(dkMemBlockGetCpuAddr(bloque));
  texeles.assign(cpu, cpu + bytes);
  disp.DestruirBloque(bloque);
  return true;
}

// fh1_dk_volcar_copia: the image to <folder>/copy<n>_<name>.bin (the replay's front.bin layout), the work reopened.
void RenderDk::VolcarImagen(const ImagenDk& imagen, uint32_t numero, const char* nombre) {
  std::vector<uint8_t> texeles;
  uint32_t ancho = 0, alto = 0, formato = 0;
  if (!LeerImagen(imagen, texeles, ancho, alto, formato)) {
    REXLOG_WARN("[deko3d] copy {}: the {} image (dk format {}) cannot be read back", numero, nombre,
                uint32_t(imagen.formato));
  } else {
    const std::string carpeta = REXCVAR_GET(fh1_dk_volcar_carpeta);
    std::error_code error;
    std::filesystem::create_directories(carpeta, error);
    const std::string ruta = carpeta + "/copy" + std::to_string(numero) + "_" + nombre + ".bin";
    if (FILE* f = std::fopen(ruta.c_str(), "wb")) {
      const uint32_t cabecera[3] = {ancho, alto, formato};
      std::fwrite(cabecera, sizeof(cabecera), 1, f);
      std::fwrite(texeles.data(), 1, texeles.size(), f);
      std::fclose(f);
      REXLOG_INFO("[deko3d] copy {}: {} image {}x{} (dk format {}) saved to {}", numero, nombre, ancho, alto, formato,
                  ruta);
    }
  }
  AsegurarTrabajo();
  OlvidarEstado();
}

std::vector<uint32_t> RenderDk::DireccionesResueltas() const {
  std::vector<uint32_t> direcciones;
  for (const auto& [direccion, resuelta] : resueltas_) {
    if (resuelta.escrita) {
      direcciones.push_back(direccion);
    }
  }
  // FH1-nx: the parked ones too (fh1_dk_conservar_resueltas: displaced at their address by another size or format,
  // as FH1's shadow maps are later in the frame), as 0x80000000 | k << 29 | address for the k-th at an address
  // (up to 4), which LeerResueltaEntera reads.
  for (auto it = resueltas_aparcadas_.begin(); it != resueltas_aparcadas_.end();) {
    const uint32_t direccion = it->first;
    uint32_t k = 0;
    for (auto [a, b] = resueltas_aparcadas_.equal_range(direccion); a != b; ++a, ++it) {
      if (k < 4) {
        direcciones.push_back(0x80000000u | (k++ << 29) | direccion);
      }
    }
  }
  std::sort(direcciones.begin(), direcciones.end());
  return direcciones;
}

// ---- Read-back of small resolved textures (the game's exposure)

void RenderDk::LeerResuelta(const RegistrosCopia& reg, const ImagenDk& imagen, int32_t x0, int32_t y0, uint32_t dx,
                            uint32_t dy, uint32_t ancho, uint32_t alto) {
  const int32_t maximo = REXCVAR_GET(fh1_nativo_leer_resueltas_texels);
  if (maximo <= 0 || uint64_t(ancho) * alto > uint64_t(maximo) || imagen.formato != DkImageFormat_RGBA8_Unorm ||
      imagen.escala != 1.0f) {  // a scaled texture (dynamic resolution) is not what the game's memory would hold
    return;
  }
  LecturasRanura& l = lecturas_[trabajo_ % kRanuras];
  const uint32_t bytes = ancho * alto * 4;
  if (l.usados + bytes > kBytesLecturaRanura) {
    if (lecturas_sin_sitio_++ == 0) {
      REXLOG_WARN("[deko3d] read-backs: no more fit in the slot ({} KB); the game will see the previous one",
                  kBytesLecturaRanura >> 10);
    }
    return;
  }
  const uint32_t offset = uint32_t(trabajo_ % kRanuras) * kBytesLecturaRanura + l.usados;
  l.usados += (bytes + 255) & ~255u;
  dkMemBlockFlushCpuCache(lectura_bloque_, offset, bytes);  // nothing of it stays in the CPU's cache
  const DkImageView vista = VistaCompleta(imagen.imagen);
  const DkImageRect rect = {dx, dy, 0, ancho, alto, 1};
  const DkCopyBuf destino = {lectura_gpu_ + offset, ancho * 4, ancho * 4 * alto};
  // A transfer like the resolve: the copy engine runs them in order, and CerrarTrabajo waits for it before the fence.
  AntesDeTransferir();
  dkCmdBufCopyImageToBuffer(nucleo_.comandos(), &vista, &rect, &destino, 0);
  MarcarTransferencia(6, &imagen, nullptr, ancho, alto);
  l.pendientes.push_back({offset, reg.rb_copy_dest_base, x0, y0, ancho, alto, reg.rb_copy_dest_pitch & 0x3FFF,
                          (reg.rb_copy_dest_pitch >> 16) & 0x3FFF, reg.rb_copy_dest_info,
                          dr_lecturas_congeladas_ != 0});  // just after a change of scale the game does not get it (no flash)
  if (lecturas_hechas_++ == 0) {
    REXLOG_INFO("[deko3d] read-back of resolved textures of up to {} texels (the first: {:08X}, {}x{})",
                maximo, reg.rb_copy_dest_base, ancho, alto);
  }
}

// Loaded with its fetch constant (GpuSwap per word and R8G8B8A8), each texel must give the same channels as the
// resolved texture on the GPU: (B, G, R, A) with copy_dest_swap and (R, G, B, A) without it. As the Vulkan path.
void RenderDk::EscribirLecturas(uint32_t ranura) {
  LecturasRanura& l = lecturas_[ranura];
  if (l.pendientes.empty()) {
    l.usados = 0;
    return;
  }
  uint8_t* const fisica = memoria_->TranslatePhysical(0);
  const auto& tabla = TablaMosaico2DTexel4();
  for (const LecturaDk& p : l.pendientes) {
    dkMemBlockFlushCpuCache(lectura_bloque_, p.offset, p.ancho * p.alto * 4);  // what the GPU wrote, not the cache
    const uint8_t* const datos = lectura_cpu_ + p.offset;
    {
      // The mean byte of the read-back (the game's exposure texture): after a change of scale the frozen ones are logged next
      // to the last one the game got, which says whether the exposure's input really goes wild (the white flash theory).
      uint64_t suma = 0;
      const size_t n = size_t(p.ancho) * p.alto * 4;
      for (size_t i = 0; i < n; ++i) {
        suma += datos[i];
      }
      const float media = n ? float(double(suma) / double(n)) : 0.0f;
      if (p.congelada) {
        if (lecturas_registradas_ < 600) {
          ++lecturas_registradas_;
          const auto previa = media_lectura_.find(p.base);
          REXLOG_INFO("[deko3d] dynamic resolution: exposure read-back {:08X} {}x{}: mean byte {:.1f} (the game keeps {:.1f})",
                      p.base, p.ancho, p.alto, media, previa != media_lectura_.end() ? previa->second : -1.0f);
        }
        continue;  // frozen: the game keeps the one it had
      }
      media_lectura_[p.base] = media;
    }
    const bool intercambio = (p.info >> 24) & 0x1;
    const uint32_t orden_copia = p.info & 0x7;  // Endian128: 0-3 as xenos::Endian
    const auto orden = orden_copia <= 3 ? static_cast<xenos::Endian>(orden_copia) : xenos::Endian::k8in32;
    // Each texel is a permutation of its 4 bytes (R/B swap plus GpuSwap), computed once with marked bytes.
    const uint32_t permutacion = xenos::GpuSwap(intercambio ? uint32_t(0x03000102) : uint32_t(0x03020100), orden);
    const uint8_t b0 = uint8_t(permutacion), b1 = uint8_t(permutacion >> 8), b2 = uint8_t(permutacion >> 16),
                  b3 = uint8_t(permutacion >> 24);
    const uint64_t base = uint64_t(p.base & 0x1FFFFFFF);
    const uint64_t baldosas_por_fila = ((p.pitch + 31) & ~uint32_t(31)) >> 5;
    for (uint32_t j = 0; j < p.alto; ++j) {
      const uint32_t ty = uint32_t(p.y0) + j;
      if (p.alto_destino && ty >= p.alto_destino) {
        break;
      }
      const uint64_t fila = base + ((uint64_t(ty >> 5) * baldosas_por_fila) << 12);
      const uint16_t* const local = tabla.data() + size_t(ty & 31) * 32;
      const uint8_t* s = datos + size_t(j) * p.ancho * 4;
      for (uint32_t i = 0; i < p.ancho; ++i, s += 4) {
        const uint32_t tx = uint32_t(p.x0) + i;
        if (tx >= p.pitch) {
          break;
        }
        const uint64_t direccion = fila + (uint64_t(tx >> 5) << 12) + local[tx & 31];
        if (direccion + 4 > 0x20000000) {
          continue;
        }
        const uint8_t t0 = s[b0], t1 = s[b1], t2 = s[b2], t3 = s[b3];
        uint8_t* const d = fisica + direccion;
        d[0] = t0;
        d[1] = t1;
        d[2] = t2;
        d[3] = t3;
      }
    }
    ++lecturas_escritas_;
  }
  l.pendientes.clear();
  l.usados = 0;
}

void RenderDk::EscribirLecturasTerminadas() {
  // Oldest work first: a later copy to the same address must be the one that stays.
  std::array<uint32_t, kRanuras> orden;
  for (uint32_t ranura = 0; ranura < kRanuras; ++ranura) {
    orden[ranura] = ranura;
  }
  std::sort(orden.begin(), orden.end(),
            [this](uint32_t a, uint32_t b) { return lecturas_[a].trabajo < lecturas_[b].trabajo; });
  for (const uint32_t ranura : orden) {
    LecturasRanura& l = lecturas_[ranura];
    if (l.pendientes.empty()) {
      continue;
    }
    // The open work's are not submitted yet: its slot's fence is still the previous use's.
    if ((nucleo_.TrabajoAbierto() && l.trabajo == trabajo_) || !nucleo_.TrabajoTerminado(l.trabajo)) {
      break;  // a newer one must not be written before this one
    }
    EscribirLecturas(ranura);
  }
}

// ---- Output

void RenderDk::RampaGamma(const std::array<std::array<uint16_t, 3>, 256>& rampa) {
  rampa_juego_ = rampa;
  RecalcularRampa();
}

// The output table: the game's ramp followed by the menu's post-processing, exactly as the Vulkan path computes it
// (fh1_nativo_destinos.cpp, RecalcularRampa, where the order is explained).
void RenderDk::RecalcularRampa() {
  const fh1::ajustes::Posproceso p =
      version_posproceso_ == UINT64_MAX ? fh1::ajustes::Posproceso{} : fh1::ajustes::LeerPosproceso();
  graduacion_ = p.activo && (p.saturacion != 1.0f || p.vibracion != 0.0f || p.vineta > 0.0f || p.lineas > 0.0f);
  const float tinte[3] = {p.tinte_r, p.tinte_g, p.tinte_b};
  const float inversa_gamma = p.gamma > 0.0f ? 1.0f / p.gamma : 1.0f;
  for (uint32_t i = 0; i < 256; ++i) {
    for (uint32_t c = 0; c < 3; ++c) {
      float x = float(rampa_juego_[i][c] & 0x3FF) / 1023.0f;
      if (p.activo) {
        x += c == 0 ? p.temperatura * 0.10f : c == 2 ? -p.temperatura * 0.10f : 0.0f;
        x += p.brillo;
        x = (x - 0.5f) * p.contraste + 0.5f;
        x = x + (x * tinte[c] - x) * p.tinte;
        if (!graduacion_) {
          x = std::clamp(std::pow(std::max(x, 0.0001f), inversa_gamma), 0.0f, 1.0f);
        }
      }
      rampa_valores_[i * 4 + c] = x;
    }
    rampa_valores_[i * 4 + 3] = 1.0f;
  }
  const size_t extra = 256 * 4;
  rampa_valores_[extra] = p.saturacion;
  rampa_valores_[extra + 1] = p.vibracion;
  rampa_valores_[extra + 2] = inversa_gamma;
  rampa_valores_[extra + 3] = 0.0f;
  rampa_valores_[extra + 4] = p.vineta;
  rampa_valores_[extra + 5] = p.lineas;
  rampa_valores_[extra + 6] = 0.0f;
  rampa_valores_[extra + 7] = 0.0f;
  rampa_subir_ = true;
}

// fh1_msaa: the copies that read a multisampled source, compiled once, when MSAA is first on.
bool RenderDk::CompilarCopiasMs() {
  if (fs_copia_ms_intentado_) {
    return fs_copia_ms_valido_;
  }
  fs_copia_ms_intentado_ = true;
  const deko::Compilador::Resultado color_ms = compilador_.Compilar(false, kFsCopiaColorMs);
  const deko::Compilador::Resultado z_ms = compilador_.Compilar(false, kFsCopiaProfundidadMs);
  fs_copia_ms_valido_ = color_ms.ok && z_ms.ok &&
                        nucleo_.CargarShader(fs_copia_color_ms_, color_ms.dksh, "color copy (MS)") &&
                        nucleo_.CargarShader(fs_copia_profundidad_ms_, z_ms.dksh, "depth copy (MS)");
  if (!fs_copia_ms_valido_) {
    REXLOG_ERROR("[deko3d] could not compile the multisampled copies (fh1_msaa) ({} / {}): its resolves are not drawn",
                 color_ms.log, z_ms.log);
  }
  return fs_copia_ms_valido_;
}

// At the end of a Swap (nothing bound): the single-sample twins of the multisampled targets are freed. A twin whose
// image a resolve without a copy gave away (contenido_invalido) stays: its bookkeeping points at it.
void RenderDk::SoltarGemelos1x() {
  ms_gemelos_pendientes_ = false;
  std::vector<uint64_t> colores, profundos;
  for (const auto& [clave, imagen] : destinos_) {
    if (imagen.muestras > 1) colores.push_back(clave & ~uint64_t(0xC000));
  }
  for (const auto& [clave, imagen] : profundidades_) {
    if (imagen.muestras > 1) profundos.push_back(clave & ~uint64_t(0xC000));
  }
  uint32_t soltados = 0;
  uint64_t bytes = 0;
  const auto soltar = [&](auto& mapa, const std::vector<uint64_t>& claves) {
    for (const uint64_t clave : claves) {
      const auto it = mapa.find(clave);
      if (it == mapa.end() || it->second.contenido_invalido) continue;
      AntesDeCambiarDestino(&it->second);  // a front buffer still to be painted from it is copied first
      bytes += it->second.memoria.bytes;
      DestruirImagen(it->second);
      mapa.erase(it);
      ++soltados;
    }
  };
  if (colores.empty() && profundos.empty()) return;
  soltar(destinos_, colores);
  soltar(profundidades_, profundos);
  if (soltados) {
    imagenes_pase_ = {};
    std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
    OlvidarEstado();
    REXLOG_INFO("[deko3d] {} single-sample targets of multisampled ones freed ({:.1f} MB, fh1_msaa)", soltados,
                double(bytes) / 1048576.0);
  }
}

// ---- Dynamic resolution (fh1_dk_dr)

float RenderDk::EscalaDeClase(uint32_t pitch, uint32_t muestras) const {
  // Only the screen-sized single-sample targets (pitch 1280: the scene, the post chain, the final image and its HUD); the
  // shadow maps (1040), reflections (640) and the small chain keep the game's size.
  return (escala_dr_ != 1.0f && muestras <= 1 && pitch >= 1280 && pitch < 1600) ? escala_dr_ : 1.0f;
}

// At a Swap's end (nothing is bound or pending): the targets of the old scale go, to be made again at the new one by
// the next pass that binds them. Resolved textures follow by themselves (ObtenerResuelta sees another scale).
void RenderDk::SoltarDestinosEscalados() {
  if (frontal_.pendiente) {
    MaterializarFrontal();
  }
  uint32_t soltados = 0;
  const auto soltar = [&](auto& mapa) {
    for (auto it = mapa.begin(); it != mapa.end();) {
      ImagenDk& imagen = it->second;
      if (imagen.escala != EscalaDeClase(uint32_t(it->first & 0x3FFF), imagen.muestras)) {
        AntesDeCambiarDestino(&imagen);
        DestruirImagen(imagen);
        it = mapa.erase(it);
        ++soltados;
      } else {
        ++it;
      }
    }
  };
  soltar(destinos_);
  soltar(profundidades_);
  // The parked textures of a scale that is neither the new one nor full size will not come back soon: freed (the image heap
  // grew to 680 MB when every visited scale kept its set).
  for (auto it = resueltas_aparcadas_.begin(); it != resueltas_aparcadas_.end();) {
    const float e = it->second.imagen.escala;
    if (e != 1.0f && e != escala_dr_) {
      DestruirImagen(it->second.imagen);
      it = resueltas_aparcadas_.erase(it);
    } else {
      ++it;
    }
  }
  imagenes_pase_ = {};
  std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
  union_copia_ = CadenaBandas{};
  ultima_banda_ = CadenaBandas{};
  patron_ = CadenaBandas{};
  n_copias_cadena_ = 0;
  OlvidarEstado();
  REXLOG_INFO("[deko3d] dynamic resolution: {} targets dropped for the new scale", soltados);
}

// blur-nx's governor (fh1_dk_dr.h has the rule and the host test): steps from full size down to fh1_dk_dr_min; the GPU's
// time a frame and the frame's own time smoothed over about 8 frames. The settings are read every Swap (the menu changes
// them live): off goes back to full size, a new lowest scale rebuilds the steps.
void RenderDk::GobernarResolucion() {
  const bool activo = REXCVAR_GET(fh1_dk_dr);
  const double minimo = activo ? std::clamp(REXCVAR_GET(fh1_dk_dr_min), 0.5, 1.0) : 1.0;
  const double presupuesto = REXCVAR_GET(fh1_dk_dr_ms);
  const double subir_s = REXCVAR_GET(fh1_dk_dr_up_s);
  const uint64_t ahora = deko::AhoraNs();
  // Before any early return (DR off included): the freeze must always run out.
  if (dr_lecturas_congeladas_ && --dr_lecturas_congeladas_ == 0) {
    REXLOG_INFO("[deko3d] dynamic resolution: the exposure read-backs run again");
  }
  if (dr_escalas_[0] == 0.0f || minimo != dr_minimo_) {
    dr_minimo_ = minimo;
    dr_pasos_ = fh1::dr::PasosDe(minimo, dr_escalas_.data());
    dr_paso_ = fh1::dr::PasoMasCercano(dr_escalas_.data(), dr_pasos_, escala_dr_);
  }
  const auto cambiar = [&](uint32_t paso, const char* motivo) {
    const float nueva = dr_escalas_[paso];
    if (nueva == escala_dr_) {
      dr_paso_ = paso;
      return;
    }
    if (!fh1::dr::CabeElCambio(nucleo_.HolguraImagenes())) {
      // No room for two sets of targets at once: wait (the next look asks again).
      if (ahora - dr_aviso_holgura_ns_ >= 10'000'000'000ull) {
        dr_aviso_holgura_ns_ = ahora;
        REXLOG_WARN("[deko3d] dynamic resolution: the change to {:.4f} waits, {} MB of room in the image heap (fh1_dk_imagenes_max_mb)",
                    nueva, nucleo_.HolguraImagenes() >> 20);
      }
      return;
    }
    REXLOG_INFO("[deko3d] dynamic resolution: {:.4f} -> {:.4f} ({}x{} of 1280x720): {} (GPU {:.1f} ms a frame, frame {:.1f} "
                "ms, budget {:.1f} ms)",
                escala_dr_, nueva, int(1280.0f * nueva + 0.5f), int(720.0f * nueva + 0.5f), motivo, dr_gpu_ms_,
                dr_cuadro_ms_, presupuesto);
    // The smoothed GPU time follows the step at once (the same prediction), so the next look is not on stale figures.
    dr_gpu_ms_ = fh1::dr::Prevision(dr_gpu_ms_, escala_dr_, nueva);
    const bool bajada = nueva < escala_dr_;
    if (bajada) {
      // A step down soon after a step up means the step up was wrong: wait twice as long before the next one.
      dr_espera_subir_s_ = fh1::dr::NuevaEspera(dr_espera_subir_s_, double(ahora - dr_ultima_subida_ns_) / 1e9);
    } else {
      dr_ultima_subida_ns_ = ahora;
    }
    dr_ultimo_fue_bajada_ = bajada;
    dr_mantener_ = uint32_t(std::max(REXCVAR_GET(fh1_dk_dr_mantener), 0));
    dr_lecturas_congeladas_ = std::max<uint32_t>(30, dr_mantener_ + 15);  // (logged when it ends) the exposure the game sees stays the one from before the change while the targets settle
    dr_paso_ = paso;
    escala_dr_ = nueva;
    dr_ultimo_cambio_ns_ = ahora;
    dr_encaja_desde_ns_ = 0;
    dr_cuadros_ = 0;
    dr_cuadros_tras_cambio_ = 3;  // the cost of the change is logged for the next three Swaps
    SoltarDestinosEscalados();
  };
  if (!activo) {
    // The GPU time is not read while off: the first read after turning it on must not cover the whole time off (7130 ms
    // a frame sent the scale to the floor, veinte30).
    dr_gpu_ns_previo_ = gpu_ns_;
    dr_ultimo_cuadro_ns_ = 0;
    dr_gpu_ms_ = 0.0;
    cambiar(0, "dynamic resolution off");
    return;
  }
  if (fh1::dr::BajoElPiso(escala_dr_, minimo)) {
    cambiar(dr_pasos_ - 1, "a new lowest scale");  // the menu raised the floor above the scale in use
    return;
  }
  // The GPU time of every work read since the last Swap is this frame's: a frame split into several works (the upload ring
  // slot full) counts whole.
  const uint64_t d_ns = gpu_ns_ - dr_gpu_ns_previo_;
  dr_gpu_ns_previo_ = gpu_ns_;
  {
    // The GPU's idle time between works since the last Swap (what its marks measured).
    const uint64_t hueco_total = gpu_categorias_ns_[kGpuHuecoEntreTrabajos];
    const double hueco = double(hueco_total - dr_hueco_ns_previo_) / 1e6;
    dr_hueco_ns_previo_ = hueco_total;
    if (hueco >= 0.0 && hueco < 100.0) {
      dr_hueco_ms_ = dr_hueco_ms_ == 0.0 ? hueco : dr_hueco_ms_ * 0.88 + hueco * 0.12;
    }
  }
  if (dr_ultimo_cuadro_ns_) {
    const double cuadro = double(ahora - dr_ultimo_cuadro_ns_) / 1e6;
    if (dr_cuadros_tras_cambio_) {
      // What a change of scale costs: the frame time after it (the targets and textures are made again) and the image heap.
      --dr_cuadros_tras_cambio_;
      REXLOG_INFO("[deko3d] dynamic resolution: frame {:.1f} ms after the change (smoothed before it {:.1f} ms), image heap {} MB, "
                  "{} MB at the top of the process heap",
                  cuadro, dr_cuadro_ms_, nucleo_.TomarEstadisticas().bytes_imagenes >> 20,
                  fh1::deko::Nucleo::SitioEnElHeapBytes() >> 20);
    }
    dr_cuadro_ms_ = dr_cuadro_ms_ == 0.0 ? cuadro : dr_cuadro_ms_ * 0.88 + cuadro * 0.12;
  }
  dr_ultimo_cuadro_ns_ = ahora;
  if (!d_ns) {
    return;  // nothing read yet
  }
  const double gpu = double(d_ns) / 1e6;
  if (gpu > 250.0) {
    return;  // a stall (a load, a pause, a menu): not a frame's cost
  }
  dr_gpu_ms_ = dr_gpu_ms_ == 0.0 ? gpu : dr_gpu_ms_ * 0.88 + gpu * 0.12;
  if (++dr_cuadros_ < 10 || dr_pasos_ < 2) {
    return;  // the marks of the frames before a change are still arriving
  }
  fh1::dr::Entrada e;
  e.gpu_ms = dr_gpu_ms_;
  e.cuadro_ms = dr_cuadro_ms_;
  e.presupuesto_ms = presupuesto;
  e.hueco_ms = dr_hueco_ms_;
  e.desde_cambio_s = double(ahora - dr_ultimo_cambio_ns_) / 1e9;
  e.encaja_s = dr_encaja_desde_ns_ ? double(ahora - dr_encaja_desde_ns_) / 1e9 : -1.0;
  e.subir_s = subir_s;
  e.espera_subir_s = dr_ultimo_fue_bajada_ ? dr_espera_subir_s_ : 4.0;
  e.escalas = dr_escalas_.data();
  e.paso = dr_paso_;
  e.pasos = dr_pasos_;
  const fh1::dr::Resultado r = fh1::dr::Decidir(e);
  if (r.paso >= 0) {
    cambiar(uint32_t(r.paso), uint32_t(r.paso) > dr_paso_ ? "over the budget" : "fits again");
    return;
  }
  if (r.encaja == fh1::dr::Resultado::Encaja::Empieza) {
    dr_encaja_desde_ns_ = ahora;
  } else if (r.encaja == fh1::dr::Resultado::Encaja::Reinicia) {
    dr_encaja_desde_ns_ = 0;
  }
  if (ahora - dr_informe_ns_ >= 10'000'000'000ull) {
    dr_informe_ns_ = ahora;
    REXLOG_INFO("[deko3d] dynamic resolution: {:.4f} ({}x{}), GPU {:.1f} ms a frame, frame {:.1f} ms", escala_dr_,
                int(1280.0f * escala_dr_ + 0.5f), int(720.0f * escala_dr_ + 0.5f), dr_gpu_ms_, dr_cuadro_ms_);
  }
}

void RenderDk::AplicarMsaaPedido() {
  const int32_t pedido = g_msaa_pedido.load(std::memory_order_relaxed);
  if (pedido == msaa_) {
    return;
  }
  // Nothing is bound or pending at a Swap's end (the work is closed): the multisampled targets are dropped, their
  // images freed when the GPU is done with the slot (DestruirImagen). A lazy front buffer is copied first.
  if (frontal_.pendiente) {
    MaterializarFrontal();
  }
  uint32_t soltados = 0;
  const auto soltar = [&](auto& mapa) {
    for (auto it = mapa.begin(); it != mapa.end();) {
      if (it->second.muestras > 1) {
        DestruirImagen(it->second);
        it = mapa.erase(it);
        ++soltados;
      } else {
        ++it;
      }
    }
  };
  soltar(destinos_);
  soltar(profundidades_);
  imagenes_pase_ = {};
  std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
  OlvidarEstado();
  ms_actual_ = 0xFF;
  const int32_t antes = msaa_;
  msaa_ = pedido;
  if (pedido > 0) {
    ms_usado_ = true;
    CompilarCopiasMs();
  }
  REXLOG_INFO("[deko3d] MSAA {}x -> {}x at frame {}: {} multisampled targets dropped (fh1_msaa, live)", antes ? antes : 1,
              pedido ? pedido : 1, fotograma_, soltados);
}

bool RenderDk::CrearShadersSalida() {
  const deko::Compilador::Resultado vs = compilador_.Compilar(true, kVsSalida);
  vs_salida_valido_ = vs.ok && nucleo_.CargarShader(vs_salida_, vs.dksh, "output (vertex)");
  if (!vs_salida_valido_) {
    REXLOG_ERROR("[deko3d] could not compile the output vertex shader: {}", vs.log);
  }
  const deko::Compilador::Resultado color = compilador_.Compilar(false, kFsCopiaColor);
  fs_copia_color_valido_ = color.ok && nucleo_.CargarShader(fs_copia_color_, color.dksh, "color copy");
  const deko::Compilador::Resultado z = compilador_.Compilar(false, kFsCopiaProfundidad);
  fs_copia_profundidad_valido_ = z.ok && nucleo_.CargarShader(fs_copia_profundidad_, z.dksh, "depth copy");
  const deko::Compilador::Resultado estirada = compilador_.Compilar(false, kFsCopiaEstirada);
  fs_copia_estirada_valido_ = estirada.ok && nucleo_.CargarShader(fs_copia_estirada_, estirada.dksh, "stretching copy");
  if (!fs_copia_estirada_valido_) {
    REXLOG_ERROR("[deko3d] could not compile the stretching copy (dynamic resolution): {}", estirada.log);
  }
  if (msaa_ > 0) {
    CompilarCopiasMs();
  }
  if (!fs_copia_color_valido_ || !fs_copia_profundidad_valido_) {
    REXLOG_ERROR("[deko3d] could not compile the 3D engine copies ({} / {}): copying with the copy engine",
                 color.log, z.log);
  }
  return vs_salida_valido_ && ShaderRampa(kRampaExacta) != nullptr;
}

const DkShader* RenderDk::ShaderRampa(uint32_t variante) {
  variante &= 15;
  if (rampas_[variante]) {
    return rampas_[variante].get();
  }
  if (rampas_intentadas_[variante]) {
    return nullptr;
  }
  rampas_intentadas_[variante] = true;
  std::string glsl = "#version 460\n";
  glsl += (variante & kRampaExacta) ? "#define EXACTA 1\n" : "#define EXACTA 0\n";
  glsl += (variante & kRampaGraduacion) ? "#define GRADUACION 1\n" : "#define GRADUACION 0\n";
  glsl += (variante & kRampaFxaa) ? "#define FXAA 1\n" : "#define FXAA 0\n";
  glsl += (variante & kRampaNitidez) ? "#define NITIDEZ 1\n" : "#define NITIDEZ 0\n";
  glsl += rampa_gamma_ ? "#define RAMPA 1\n" : "#define RAMPA 0\n";
  glsl += kFsRampa;
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
  auto shader = std::make_unique<DkShader>();
  if (!r.ok || !nucleo_.CargarShader(*shader, r.dksh, "output (ramp)")) {
    REXLOG_ERROR("[deko3d] could not compile variant {} of the output pixel shader: {}", variante, r.log);
    return nullptr;
  }
  REXLOG_INFO("[deko3d] output: variant {} (exact {}, grading {}, FXAA {}) compiled in {:.1f} ms", variante,
              (variante & kRampaExacta) != 0, (variante & kRampaGraduacion) != 0, (variante & kRampaFxaa) != 0,
              double(deko::AhoraNs() - inicio) / 1e6);
  rampas_[variante] = std::move(shader);
  return rampas_[variante].get();
}

bool RenderDk::PintarSalida(DkImage& salida, uint32_t ancho_salida, uint32_t alto_salida, const ImagenDk& origen,
                            uint32_t ancho, uint32_t alto) {
  AsegurarTrabajo();
  EmitirCieloPendiente();
  AntesDe3D();
  MarcarGpu(kGpuOtros);  // the output pass
  // The menu's post-processing, if it changed (an atomic counter; the cvars are only read then).
  const uint64_t version = fh1::ajustes::VersionPosproceso();
  if (version != version_posproceso_) {
    version_posproceso_ = version;
    RecalcularRampa();
  }
  // A scaled source (dynamic resolution) is sampled with the filter, never texel for texel: it is the upscale.
  const bool exacta = ancho_salida == ancho && alto_salida == alto && origen.escala == 1.0f;
  const bool fxaa = fh1::ajustes::AntialiasingFxaa();
  const bool smaa = fh1::ajustes::AntialiasingSmaa();
  if (int(fxaa) + 2 * int(smaa) != smaa_anotado_) {
    smaa_anotado_ = int(fxaa) + 2 * int(smaa);
    REXLOG_INFO("[deko3d] output antialiasing: {}", smaa ? "SMAA" : fxaa ? "FXAA" : "none");
  }
  // Sharpening (fh1_dk_dr_nitidez) only for a scaled source without FXAA: the upscale of dynamic resolution.
  const float nitidez = (origen.escala != 1.0f && !fxaa) ? float(std::clamp(REXCVAR_GET(fh1_dk_dr_nitidez), 0.0, 2.0)) : 0.0f;
  const DkShader* fs = ShaderRampa((exacta ? kRampaExacta : 0) | (graduacion_ ? kRampaGraduacion : 0) |
                                   (fxaa ? kRampaFxaa : 0) | (nitidez > 0.0f ? kRampaNitidez : 0));
  if (!fs) {
    fs = ShaderRampa(kRampaExacta);
  }
  if (!fs || !vs_salida_valido_) {
    return false;
  }
  // The ramp's texture, created once and uploaded in the pre-list when it changes (the game's ramp, the menu).
  if (!rampa_tabla_.viva &&
      !CrearImagen(rampa_tabla_, DkImageType_2D, DkImageFormat_RGBA32_Float, 256, 1, 1, 1, 0, "ramp table")) {
    return false;
  }
  if (rampa_subir_) {
    const deko::Subida datos = Reservar(256 * 16, 256);
    if (!datos) {
      return false;
    }
    std::memcpy(datos.cpu, rampa_valores_.data(), 256 * 16);
    DkImageView vista_tabla;
    dkImageViewDefaults(&vista_tabla, &rampa_tabla_.imagen);
    const DkCopyBuf desde = {datos.gpu, 256 * 16, 256 * 16};
    const DkImageRect rect = {0, 0, 0, 256, 1, 1};
    dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &desde, &vista_tabla, &rect, 0);
    rampa_subir_ = false;
  }
  const deko::Subida ubo = Reservar(kBytesUboRampa, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const int32_t desplazamiento[4] = {0, 0, 0, 0};
  const float inverso[4] = {1.0f / float(std::max(ancho, 1u)), 1.0f / float(std::max(alto, 1u)), nitidez, 0.0f};
  std::memcpy(ubo.cpu, rampa_valores_.data() + 256 * 4, 8 * sizeof(float));  // mezcla, efectos
  std::memcpy(ubo.cpu + 32, desplazamiento, sizeof(desplazamiento));
  std::memcpy(ubo.cpu + 48, inverso, sizeof(inverso));
  // SMAA: the three passes first (fh1_dk_smaa.cpp); the ramp then reads their result.
  const ImagenDk* fuente = &origen;
  if (smaa) {
    AplicarSmaa(origen, origen.H(ancho), origen.H(alto), fuente);  // at the image's own size
  }
  const uint32_t ranura = VistaDe(*fuente, 0x688 /* RGBA */, 0x688);
  const uint32_t ranura_tabla = VistaDe(rampa_tabla_, 0x688, 0x688);
  DkCmdBuf cmd = nucleo_.comandos();
  // The presenter may still be sampling this image from its previous paint (fh1_dk_presentador.h).
  dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
  const DkImageView vista = VistaCompleta(salida);
  dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
  FijarMuestras(1);
  const DkViewport vp = {0.0f, 0.0f, float(ancho_salida), float(alto_salida), 0.0f, 1.0f};
  const DkScissor tijera = {0, 0, ancho_salida, alto_salida};
  dkCmdBufSetViewports(cmd, 0, &vp, 1);
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);
  DkRasterizerState rs;
  dkRasterizerStateDefaults(&rs);
  rs.cullMode = DkFace_None;
  DkColorState cs;
  dkColorStateDefaults(&cs);
  DkColorWriteState cws;
  dkColorWriteStateDefaults(&cws);
  DkDepthStencilState ds;
  dkDepthStencilStateDefaults(&ds);
  ds.depthTestEnable = false;
  ds.depthWriteEnable = false;
  dkCmdBufBindRasterizerState(cmd, &rs);
  dkCmdBufBindColorState(cmd, &cs);
  dkCmdBufBindColorWriteState(cmd, &cws);
  dkCmdBufBindDepthStencilState(cmd, &ds);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
  dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  const DkShader* shaders[2] = {&vs_salida_, fs};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, kBytesUboRampa);
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_tabla, 0));
  dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  OlvidarEstado();
  return true;
}

bool RenderDk::Presentar(rex::ui::Presenter* presentador, const TexturaSwap& swap, uint32_t ancho, uint32_t alto) {
  RexSwitchPerfCount(0);  // the profiler's "juego N fps"
  const uint64_t ahora = deko::AhoraNs();
  if (ultimo_swap_ns_) {
    const double ms = double(ahora - ultimo_swap_ns_) / 1e6;
    const uint32_t cubeta = ms < 15.0    ? 0
                            : ms < 18.0  ? 1
                            : ms < 25.0  ? 2
                            : ms < 30.0  ? 3
                            : ms < 36.0  ? 4
                            : ms < 50.0  ? 5
                            : ms < 60.0  ? 6
                            : ms < 75.0  ? 7
                            : ms < 100.0 ? 8
                            : ms < 150.0 ? 9
                                         : 10;
    ++cubetas_swap_[cubeta];
    if (ms >= 100.0) {
      // A frame of 100 ms or more: what the renderer did since the last swap (the game's own waits, saves and loads show as
      // none of these), at most 40 lines a run. veinte41: 42 of 188 race windows had a frame over 150 ms and the log could
      // not say what it was.
      static uint32_t lineas = 0;
      if (lineas++ < 40) {
        const deko::EstadisticasNucleo n = nucleo_.TomarEstadisticas();
        REXLOG_INFO("[deko3d] hitch: a frame of {:.0f} ms (swap {}); since the last one: {} draws, {} textures created and {} "
                    "uploaded ({:.1f} MB), {} shaders loaded from the cache and {} compiled in the background, the ring waited "
                    "for the GPU {:.1f} ms, {} copies; image heap {} MB in {} chunks, shader code {} KB",
                    ms, dibujados_, dibujados_ - hitch_dibujos_, texturas_creadas_ - hitch_creadas_,
                    texturas_subidas_ - hitch_subidas_, double(bytes_subidos_ - hitch_bytes_) / 1048576.0,
                    aciertos_cache_ - hitch_cache_, compilados_en_fondo_ - hitch_fondo_,
                    double(nucleo_.NsEsperandoValla() - hitch_espera_ns_) / 1e6, copias_ - hitch_copias_, n.bytes_imagenes >> 20,
                    n.trozos_imagenes, n.bytes_codigo >> 10);
      }
    }
    hitch_dibujos_ = dibujados_;
    hitch_creadas_ = texturas_creadas_;
    hitch_subidas_ = texturas_subidas_;
    hitch_bytes_ = bytes_subidos_;
    hitch_cache_ = aciertos_cache_;
    hitch_fondo_ = compilados_en_fondo_;
    hitch_espera_ns_ = nucleo_.NsEsperandoValla();
    hitch_copias_ = copias_;
    peor_swap_ms_ = std::max(peor_swap_ms_, ms);
    fh1::guardia30::Latir(ms);
  }
  ultimo_swap_ns_ = ahora;
  RecogerCompilaciones();
  AsegurarTrabajo();
  bool pintado = false;
  bool llamada = false;
  const uint32_t base = (swap.dword[1] & 0xFFFFF000) & 0x1FFFFFFF;
  // After a change of scale the screen keeps the last picture (nothing is painted) while the frames settle: no black or
  // white flash reaches the player. A front buffer still in its target is copied, as for a draw that samples it.
  const bool mantener = dr_mantener_ > 0;
  if (mantener) {
    --dr_mantener_;
    if (frontal_.pendiente) {
      MaterializarFrontal();
    }
  }
  ultimo_frontal_ = base;  // fh1_nativo_frontal_perezoso: the next resolve here may go to the Swap directly
  // The front buffer is still in its render target (and the texture was not written): painted from there.
  const bool desde_destino = frontal_.pendiente && frontal_.base == base;
  const ImagenDk* origen = desde_destino ? frontal_.destino : TexturaResuelta(base);
  const uint32_t ancho_origen = desde_destino ? frontal_.ancho : (origen ? origen->ancho : 0);
  const uint32_t alto_origen = desde_destino ? frontal_.alto : (origen ? origen->alto : 0);
  if (!origen) {
    Rechazar(4, "Swap without a resolved texture");
  }
#ifdef FH1_REPLAY
  // The replay NRO reads the front buffer back itself (TexturaResuelta): nothing is painted here.
  (void)presentador;
  (void)ancho;
  (void)alto;
#else
  else if (presentador && !mantener) {
    const uint32_t w = std::min(ancho ? ancho : ancho_origen, ancho_origen);
    const uint32_t h = std::min(alto ? alto : alto_origen, alto_origen);
    presentador->RefreshGuestOutput(w, h, 1280, 720, [&](rex::ui::Presenter::GuestOutputRefreshContext& c) {
      llamada = true;
      auto& contexto = static_cast<ContextoSalidaDeko3d&>(c);
      contexto.SetIs8bpc(true);
      const ImagenDk* fuente = origen;
      if (desde_destino) {
        // From the target only texel for texel at the same size (it is taller than the front buffer); otherwise, or
        // with FXAA or SMAA, the copy is made now and painted as always.
        if (fh1::ajustes::AntialiasingFxaa() || fh1::ajustes::AntialiasingSmaa() || contexto.ancho() != w ||
            contexto.alto() != h || origen->escala != 1.0f) {
          MaterializarFrontal();
          fuente = TexturaResuelta(base);
        } else {
          frontal_.pendiente = false;
          frontal_obsoleta_ = base;
        }
      }
      pintado = fuente && PintarSalida(contexto.imagen(), contexto.ancho(), contexto.alto(), *fuente, w, h);
      CerrarTrabajo();  // submitted before returning, as RefreshGuestOutput requires
      return pintado;
    });
  }
#endif
  if (!llamada) {
    CerrarTrabajo();
  }
  ++fotograma_;
  {
    const uint64_t ahora_cuadro = deko::AhoraNs();
    if (cuadro_ns_) {
      const uint64_t dt = ahora_cuadro - cuadro_ns_;
      ++cuadros_medidos_;
      cuadros_sobre_35_ += dt > 35'000'000ull;
      cuadros_sobre_50_ += dt > 50'000'000ull;
      cuadro_max_ns_ = std::max(cuadro_max_ns_, dt);
      if (cuadros_us_.size() < 2048) cuadros_us_.push_back(uint32_t(std::min<uint64_t>(dt / 1000, UINT32_MAX)));
    }
    cuadro_ns_ = ahora_cuadro;
  }
  geometria_.NuevoFotograma(fotograma_);
  PerfilAlCambiarDeFotograma();
  if (pintado) {
    ++presentados_;
  }
  EscribirLecturasTerminadas();
  CerrarFotogramaDeLaGuardiaDelCielo();
  SoltarTexturasSiHaceFalta();
  GuardarCacheSiHaceFalta(false);
  GobernarResolucion();  // dynamic resolution (fh1_dk_dr): at a Swap's end, nothing bound or pending
  AplicarMsaaPedido();
  if (ms_gemelos_pendientes_) {
    SoltarGemelos1x();
  }
  InformePeriodico();
  return pintado;
}

// ---- The DKSH cache file and the report

void RenderDk::GuardarCacheSiHaceFalta(bool ya) {
  const uint64_t ahora = deko::AhoraNs();
  // Every save serialises the whole cache on this thread (~40 MB of the full package's variants, the render thread's
  // stall): 20 s while the cache is small, 60 s once it holds thousands of variants.
  // veinte41 saved a 9-11 MB file 82 times in 50 minutes (a whole-file write and fsync every 20 s on the SD the game also reads
  // and saves to: the 8 s no-swap stall of 22:02 coincided with one); a big file now waits 2 minutes, a huge one 5.
  const uint64_t intervalo_ns = cache_propia_.size() > 1500   ? 300'000'000'000ull
                                : cache_propia_.size() > 300 ? 120'000'000'000ull
                                                              : 20'000'000'000ull;
  if (!cache_sucia_ || (!ya && ahora - cache_guardada_ns_ < intervalo_ns)) {
    return;
  }
  cache_sucia_ = false;
  cache_guardada_ns_ = ahora;
  // Serialized here (the ring thread owns the cache), written on another thread: ~2 MB to the SD card would be a
  // stutter.
  auto datos = std::make_shared<std::vector<uint8_t>>(cache_propia_.Serializar());
  const size_t entradas = cache_propia_.size();
  // FH1-nx: the variants compiled since the last save (ShaderDe), appended to the list the PC tool compiles
  // (tools/dksh_precompile --list): the remapped vertex shaders it cannot enumerate, again after a package rebuild.
  auto lista = std::make_shared<std::string>(std::move(variantes_nuevas_));
  variantes_nuevas_.clear();
  auto escribir = [datos, entradas, lista] {
    std::error_code error;
    const std::filesystem::path ruta = RutaCache();
    std::filesystem::create_directories(ruta.parent_path(), error);
    // stdio and fsync, not ofstream: a game closed with HOME ends the process without flushing, and the card keeps
    // the old file (or none) unless the data reached it.
    auto volcar = [](const std::filesystem::path& r, const char* modo, const void* d, size_t n) {
      FILE* f = std::fopen(r.string().c_str(), modo);
      if (!f) {
        return false;
      }
      bool ok = std::fwrite(d, 1, n, f) == n && std::fflush(f) == 0;
      ok = fsync(fileno(f)) == 0 && ok;
      return std::fclose(f) == 0 && ok;
    };
    if (!lista->empty() && !volcar(ruta.parent_path() / "fh1_variants.txt", "ab", lista->data(), lista->size())) {
      REXLOG_WARN("[deko3d] could not append to the variant list");
    }
    const std::filesystem::path temporal = ruta.string() + ".tmp";
    if (!volcar(temporal, "wb", datos->data(), datos->size())) {
      REXLOG_WARN("[deko3d] could not write {}", temporal.string());
      return;
    }
    std::filesystem::rename(temporal, ruta, error);
    if (error) {
      std::filesystem::remove(ruta, error);
      std::filesystem::rename(temporal, ruta, error);
    }
    REXLOG_INFO("[deko3d] DKSH cache saved: {} entries, {} KB", entradas, datos->size() >> 10);
  };
  // One write at a time, on a thread that is joined, never detached: libnx has no pthread_detach, and
  // std::thread::detach() throws (std::system_error, "Function not implemented") and ends the process.
  if (guardando_.joinable()) {
    guardando_.join();  // the previous one, 20 s or more ago
  }
  if (ya) {
    escribir();
  } else {
    guardando_ = std::thread(escribir);
  }
}

void RenderDk::InformePeriodico() {
  const uint64_t ahora = deko::AhoraNs();
  auto tomar = [&] {
    informe_ns_ = ahora;
    informe_dibujos_ = dibujados_;
    informe_fotogramas_ = fotograma_;
    informe_copias_ = copias_;
    informe_borrados_ = borrados_ + borrados_profundidad_;
    informe_barreras_ = barreras_;
    informe_creadas_ = texturas_creadas_;
    informe_subidas_ = texturas_subidas_;
    informe_bytes_subidos_ = bytes_subidos_;
    informe_ns_grabando_ = ns_grabando_;
    informe_dibujos_medidos_ = dibujos_medidos_;
    informe_lecturas_ = lecturas_escritas_;
    informe_gpu_ns_ = gpu_ns_;
    informe_gpu_trabajos_ = gpu_trabajos_;
    informe_espera_ns_ = nucleo_.NsEsperandoValla();
    informe_saltados_ = borrados_saltados_;
    informe_z_temprana_ = dibujos_z_temprana_;
    informe_categorias_ = gpu_categorias_ns_;
    informe_etapas_ = ns_etapas_;
    informe_dedupe_bytes_ = dedupe_.bytes_ahorrados();
    informe_intercambios_ = intercambios_;
    informe_restauraciones_ = restauraciones_;
    informe_cubos_ = cubos_refrescados_;
    informe_cielos_ = cielo_aplazados_;
    informe_copias_3d_ = copias_3d_;
    informe_barreras_fragmentos_ = barreras_fragmentos_;
    informe_barreras_evitadas_ = barreras_evitadas_;
    informe_envios_parciales_ = envios_parciales_;
    informe_copias_unidas_ = copias_unidas_;
    informe_copias_repetidas_ = copias_repetidas_;
    informe_vs_espec_ = vs_espec_;
    informe_ps_recortados_ = ps_recortados_;
    informe_enlaces_vs_ = enlaces_vs_;
    informe_enlaces_ps_ = enlaces_ps_;
    informe_vs_espec_esperando_ = vs_espec_esperando_;
    informe_stencil_inertes_ = stencil_inertes_;
    informe_ps_espec_ = ps_espec_;
    informe_ps_espec_esperando_ = ps_espec_esperando_;
    informe_frontales_ = frontales_ahorrados_;
    informe_bandas_ = bandas_completadas_;
    informe_registros_empujados_ = registros_empujados_;
    informe_empujes_ = empujes_;
    informe_geometria_ = geometria_.estadisticas();
    informe_bytes_huella_ = bytes_huella_;
    informe_bytes_ahorrados_muestra_ = bytes_ahorrados_muestra_;
    informe_muestras_aciertos_ = muestras_aciertos_;
    informe_huellas_aplazadas_ = huellas_aplazadas_;
    informe_texturas_reusadas_ = texturas_reusadas_;
  };
  if (!informe_ns_) {
    tomar();
    return;
  }
  if (ahora - informe_ns_ < uint64_t(std::max(0, REXCVAR_GET(fh1_dk_informe_s))) * 1'000'000'000ull) {
    return;
  }
  // Everything per frame or per interval, except the totals marked as such.
  const double segundos = double(ahora - informe_ns_) / 1e9;
  const double fotogramas = std::max(1.0, double(fotograma_ - informe_fotogramas_));
  const uint64_t dibujos = dibujados_ - informe_dibujos_;
  const uint64_t medidos = dibujos_medidos_ - informe_dibujos_medidos_;  // the draws whose recording time was read (one in eight)
  const deko::EstadisticasNucleo n = nucleo_.TomarEstadisticas();
  FH1_INFORME_ANILLO(
      "[deko3d] last {:.0f} s: {:.1f} frames/s, {:.0f} draws per frame ({} rejected in total); GPU "
      "{:.2f} ms per frame ({} works measured); per frame: {:.1f} copies, {:.1f} clears, {:.1f} transfer barriers, {:.2f} MB uploaded (vertices, "
      "indices, constants, textures); recording a draw {:.2f} us in RenderDk (without GPU waits); textures: {} live ({} MB), {} created "
      "and {} uploaded ({} MB) in the interval; read-backs to the guest {}; {} works, {} slot changes for a "
      "full upload ring in total, commands max {} KB; images {} MB in {} chunks; shaders: {} from the cache, {} compiled "
      "on the spot, {} in the background (in total)",
      segundos, fotogramas / segundos, double(dibujos) / fotogramas, rechazados_,
      double(gpu_ns_ - informe_gpu_ns_) / 1e6 / fotogramas, gpu_trabajos_ - informe_gpu_trabajos_,
      double(copias_ - informe_copias_) / fotogramas,
      double(borrados_ + borrados_profundidad_ - informe_borrados_) / fotogramas,
      double(barreras_ - informe_barreras_) / fotogramas,
      n.trabajos ? double(n.bytes_subida) / fotogramas / 1048576.0 : 0.0,
      medidos ? double(ns_grabando_ - informe_ns_grabando_) / double(medidos) / 1000.0 : 0.0, texturas_.size(),
      bytes_texturas_ >> 20, texturas_creadas_ - informe_creadas_, texturas_subidas_ - informe_subidas_,
      (bytes_subidos_ - informe_bytes_subidos_) >> 20, lecturas_escritas_ - informe_lecturas_, n.trabajos,
      cambios_ranura_, n.bytes_comandos_max >> 10, n.bytes_imagenes >> 20, n.trozos_imagenes, aciertos_cache_,
      compilados_en_el_acto_, compilados_en_fondo_);
  if (cuadros_medidos_) {
    FH1_INFORME_ANILLO("[deko3d] frame times: {} frames, {} over 35 ms ({:.1f} %), {} over 50 ms ({:.1f} %), longest "
                       "{:.1f} ms",
                       cuadros_medidos_, cuadros_sobre_35_, 100.0 * cuadros_sobre_35_ / cuadros_medidos_,
                       cuadros_sobre_50_, 100.0 * cuadros_sobre_50_ / cuadros_medidos_, double(cuadro_max_ns_) / 1e6);
    sobre_50_pct_.store(100.0 * cuadros_sobre_50_ / cuadros_medidos_, std::memory_order_relaxed);
    cuadros_medidos_ = cuadros_sobre_35_ = cuadros_sobre_50_ = 0;
    cuadro_max_ns_ = 0;
  }
  if (!cuadros_us_.empty()) {
    // The 20 FPS target reads off this line: a stable 20 is "p95 at most 50 ms" (and 30 is 33.3).
    std::sort(cuadros_us_.begin(), cuadros_us_.end());
    const size_t n = cuadros_us_.size();
    const auto p = [&](double q) { return double(cuadros_us_[std::min(n - 1, size_t(q * double(n)))]) / 1e3; };
    const auto sobre = [&](uint32_t us) {
      return 100.0 * double(cuadros_us_.end() - std::upper_bound(cuadros_us_.begin(), cuadros_us_.end(), us)) / double(n);
    };
    double suma = 0.0;
    for (const uint32_t us : cuadros_us_) suma += us;
    FH1_INFORME_ANILLO("[deko3d] frame time percentiles: mean {:.1f} ms ({:.1f} FPS), p50 {:.1f}, p90 {:.1f}, p95 {:.1f} "
                       "({:.1f} FPS), p99 {:.1f}, shortest {:.1f}; over 40 ms {:.0f} %, over 45 {:.0f} %, over 50 "
                       "{:.0f} %, over 55 {:.0f} %, over 66.7 {:.0f} %, over 100 {:.0f} %",
                       suma / double(n) / 1e3, 1e6 * double(n) / suma, p(0.50), p(0.90), p(0.95), 1000.0 / p(0.95),
                       p(0.99), double(cuadros_us_.front()) / 1e3, sobre(40000), sobre(45000), sobre(50000),
                       sobre(55000), sobre(66667), sobre(100000));
    {
      // Where the frames fall, in 4.17 ms bins (a quarter of a 60 Hz refresh): frames quantized to the guest's vblank pairs
      // would stand in the bins around 33.3, 50 and 66.7 ms with nothing between them.
      std::string histograma;
      uint32_t bin[26] = {};
      for (const uint32_t us : cuadros_us_) {
        ++bin[std::min<uint32_t>(25, uint32_t(double(us) / 4166.67))];
      }
      for (uint32_t i = 8; i < 26; ++i) {
        histograma += fmt::format("{}{:.1f}", i == 8 ? "" : " ", 100.0 * double(bin[i]) / double(n));
      }
      FH1_INFORME_ANILLO("[deko3d] frame time histogram, % of frames per 4.17 ms bin from 33.3 ms (the first bin) to 100+: {}",
                         histograma);
    }
    cuadros_us_.clear();
  }
  {
    const auto d = [&](uint32_t c) { return double(dibujos_cat_[c] - informe_dibujos_cat_[c]) / fotogramas; };
    FH1_INFORME_ANILLO("[deko3d] draws per frame by pass: shadows {:.0f}, scene {:.0f} ({:.0f} of them depth-only), "
                       "reflection {:.0f}, 320 {:.0f}, smaller {:.0f}, scene without depth {:.0f}, rest {:.0f}",
                       d(kGpuSombras), d(kGpuEscena), double(dibujos_solo_z_ - informe_solo_z_) / fotogramas,
                       d(kGpuReflejo), d(kGpu320), d(kGpuMenores), d(kGpuEscenaSinProfundidad),
                       d(kGpuOtros) + d(kGpuCopias) + d(kGpuBorrados));
    informe_dibujos_cat_ = dibujos_cat_;
    informe_solo_z_ = dibujos_solo_z_;
  }
  const auto ms = [&](uint32_t c) { return double(gpu_categorias_ns_[c] - informe_categorias_[c]) / 1e6 / fotogramas; };
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: GPU shadows {:.2f} ms, scene {:.2f}, reflection {:.2f}, 320 {:.2f}, smaller {:.2f}, copies "
      "{:.2f}, clears {:.2f}, rest {:.2f}, scene without depth {:.2f}, GPU idle between works {:.2f}, SMAA {:.2f}; the "
      "ring waited for the GPU {:.2f} ms; clears skipped {:.1f}; draws with early Z {:.0f}",
      ms(kGpuSombras), ms(kGpuEscena), ms(kGpuReflejo), ms(kGpu320), ms(kGpuMenores), ms(kGpuCopias), ms(kGpuBorrados),
      ms(kGpuOtros), ms(kGpuEscenaSinProfundidad), ms(kGpuHuecoEntreTrabajos), ms(kGpuSmaa),
      double(nucleo_.NsEsperandoValla() - informe_espera_ns_) / 1e6 / fotogramas,
      double(borrados_saltados_ - informe_saltados_) / fotogramas,
      double(dibujos_z_temprana_ - informe_z_temprana_) / fotogramas);
  const auto us = [&](uint32_t e) { return medidos ? double(ns_etapas_[e] - informe_etapas_[e]) / double(medidos) / 1e3 : 0.0; };
  static constexpr const char* kFasesSm[3] = {"watching", "APPLYING", "off"};
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: {:.2f} swaps instead of copies, {:.2f} restores, {:.2f} cubes from resolved "
      "faces, {:.2f} skies deferred (guard {}), {:.2f} MB of vertices not copied (repeated in the work); "
      "shadow minimum: phase {}, {} cycles ({} clean in a row, {} applied), {} mismatches; per draw on the "
      "ring: setup {:.2f} us, textures {:.2f}, state {:.2f}, vertices {:.2f}, indices {:.2f}, constants and draw "
      "{:.2f}",
      double(intercambios_ - informe_intercambios_) / fotogramas,
      double(restauraciones_ - informe_restauraciones_) / fotogramas,
      double(cubos_refrescados_ - informe_cubos_) / fotogramas, double(cielo_aplazados_ - informe_cielos_) / fotogramas,
      cielo_guardia_ == kCieloAplazando ? "passed" : cielo_guardia_ == kCieloDescartado ? "dropped" : "watching",
      double(dedupe_.bytes_ahorrados() - informe_dedupe_bytes_) / 1048576.0 / fotogramas, kFasesSm[sm_fase_ % 3],
      sm_ciclos_, sm_limpios_seguidos_, sm_ciclos_aplicados_, sm_diferencias_, us(0), us(1), us(2), us(3), us(4), us(5));
  if (msaa_ > 0) {
    FH1_INFORME_ANILLO("[deko3d] MSAA (fh1_msaa = {}), in total: {} multisampled pass changes, {} resolves read by the "
                       "multisampled copy shaders, shaders {}",
                       msaa_, pases_ms_, copias_ms_, fs_copia_ms_valido_ ? "ok" : "NOT compiled");
  }
  if (faros_vistos_ || faros_sin_recorte_) {
    FH1_INFORME_ANILLO("[deko3d] headlight pools (fh1_dk_recorte_faros), in total: {} cut to their light ({} of them off "
                       "screen, not drawn), {} left full screen; {:.1f} Mpx not drawn ({:.0f} % of the cut passes' pixels)",
                       faros_vistos_, faros_fuera_, faros_sin_recorte_, double(faros_pixeles_ahorrados_) / 1e6,
                       faros_vistos_ ? 100.0 * double(faros_pixeles_ahorrados_) / (double(faros_vistos_) * 1280.0 * 720.0)
                                     : 0.0);
  }
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: {:.1f} copies on the 3D engine, {:.1f} fragment barriers ({:.1f} between copies left out), "
      "{:.2f} resolves skipped as repeats, "
      "{:.1f} partial submits, {:.2f} band copies merged, {:.2f} front buffers painted "
      "from their target without a copy ({} copied in total, {}), {:.2f} bands cleared; constants by difference: "
      "{:.1f} registers and {:.1f} pushes per draw",
      double(copias_3d_ - informe_copias_3d_) / fotogramas,
      double(barreras_fragmentos_ - informe_barreras_fragmentos_) / fotogramas,
      double(barreras_evitadas_ - informe_barreras_evitadas_) / fotogramas,
      double(copias_repetidas_ - informe_copias_repetidas_) / fotogramas,
      double(envios_parciales_ - informe_envios_parciales_) / fotogramas,
      double(copias_unidas_ - informe_copias_unidas_) / fotogramas,
      double(frontales_ahorrados_ - informe_frontales_) / fotogramas, frontales_copiados_,
      frontal_apagado_ ? "OFF after a late read" : "on", double(bandas_completadas_ - informe_bandas_) / fotogramas,
      dibujos ? double(registros_empujados_ - informe_registros_empujados_) / double(dibujos) : 0.0,
      dibujos ? double(empujes_ - informe_empujes_) / double(dibujos) : 0.0);
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: {:.1f} draws with a specialised vertex shader ({:.2f} on the generic one while the variant "
      "compiled), {:.1f} with a pixel shader given the draw's booleans ({:.2f} on the generic one), {:.2f} draws with a "
      "stencil test that cannot change anything (drawn without it); {:.1f} draws asking for trimmed colour outputs; {:.0f} vertex and {:.0f} pixel shader binds; shader code memory {} of {} KB",
      double(vs_espec_ - informe_vs_espec_) / fotogramas,
      double(vs_espec_esperando_ - informe_vs_espec_esperando_) / fotogramas,
      double(ps_espec_ - informe_ps_espec_) / fotogramas,
      double(ps_espec_esperando_ - informe_ps_espec_esperando_) / fotogramas,
      double(stencil_inertes_ - informe_stencil_inertes_) / fotogramas,
      double(ps_recortados_ - informe_ps_recortados_) / fotogramas,
      double(enlaces_vs_ - informe_enlaces_vs_) / fotogramas, double(enlaces_ps_ - informe_enlaces_ps_) / fotogramas,
      n.bytes_codigo >> 10, n.bytes_codigo_total >> 10);
  {
    // The copies by shape, a frame (2026-11-18): which resolves the frame is made of, to see what can be saved.
    std::vector<std::pair<uint64_t, uint64_t>> formas;
    for (const auto& [forma, c] : censo_copias_) formas.emplace_back(c.veces, forma);
    std::sort(formas.rbegin(), formas.rend());
    std::string lista;
    for (size_t k = 0; k < formas.size() && k < 14; ++k) {
      const uint64_t f = formas[k].second;
      lista += fmt::format("{} {}x{} from {}x{}{} x{:.1f};", (f >> 62) & 1 ? "depth" : "color", (f >> 36) & 0xFFF,
                           (f >> 24) & 0xFFF, (f >> 12) & 0xFFF, f & 0xFFF,
                           ((f >> 60) & 3) > 1 ? " MSAA" : "", double(formas[k].first) / fotogramas);
    }
    FH1_INFORME_ANILLO("[deko3d] 3D engine copies by shape, a frame ({} shapes): {}", formas.size(), lista);
    censo_copias_.clear();
  }
  FH1_INFORME_ANILLO(
      "[deko3d] texture checks: per frame {:.2f} MB read for their hashes, {:.2f} MB saved by "
      "sampling ({:.1f} rechecks with the sample only), {:.1f} deferred by the budget; sampling {} ({} "
      "with both hashes, {} different samples in total); {:.0f} % of the draws reuse the previous one's textures",
      double(bytes_huella_ - informe_bytes_huella_) / 1048576.0 / fotogramas,
      double(bytes_ahorrados_muestra_ - informe_bytes_ahorrados_muestra_) / 1048576.0 / fotogramas,
      double(muestras_aciertos_ - informe_muestras_aciertos_) / fotogramas,
      double(huellas_aplazadas_ - informe_huellas_aplazadas_) / fotogramas,
      muestreo_huellas_ > 0 ? "on" : muestreo_huellas_ == 0 ? "OFF" : "not started", muestras_comprobadas_,
      muestras_distintas_, dibujos ? 100.0 * double(texturas_reusadas_ - informe_texturas_reusadas_) / double(dibujos) : 0.0);
  if (geometria_.activo()) {
    const deko::AlmacenGeometria::Estadisticas& g = geometria_.estadisticas();
    const deko::AlmacenGeometria::Estadisticas& a = informe_geometria_;
    const auto mb = [&](uint64_t ahora_b, uint64_t antes_b) { return double(ahora_b - antes_b) / 1048576.0 / fotogramas; };
    FH1_INFORME_ANILLO(
        "[deko3d] geometry across frames: per frame {:.2f} MB not copied ({:.0f} of {:.0f} lookups), {:.2f} MB "
        "hashed, {:.3f} MB stored ({:.1f} ranges), {:.1f} changes, {:.1f} to the ring without a hash (changing); "
        "{} MB of {} used, {} known ranges; {} evictions, {} with no room, {} collisions (in the interval); "
        "sampling {} (1 phase in {}): {:.0f} sampled checks per frame, {} disagreements in total; {:.0f} stable "
        "ranges taken without a check per frame (interval up to {})",
        mb(g.bytes_aciertos, a.bytes_aciertos), double(g.aciertos - a.aciertos) / fotogramas,
        double(g.consultas - a.consultas) / fotogramas, mb(g.bytes_huella, a.bytes_huella),
        mb(g.bytes_admitidos, a.bytes_admitidos), double(g.admitidas - a.admitidas) / fotogramas,
        double(g.cambios - a.cambios) / fotogramas, double(g.volatiles - a.volatiles) / fotogramas,
        geometria_.bytes_usados() >> 20, geometria_.bytes_total() >> 20, geometria_.entradas(),
        g.desalojos - a.desalojos, g.sin_sitio - a.sin_sitio, g.colisiones - a.colisiones,
        geometria_.muestreo() ? (g.muestreos > 20000 ? "on" : "with the guard") : "OFF", geometria_.fases(),
        double(g.muestreos - a.muestreos) / fotogramas, g.desacuerdos,
        double(g.confiadas - a.confiadas) / fotogramas, geometria_.intervalo_max());
  }
  tomar();
}

// ---- Where the GPU stopped (fh1_dk_progreso_gpu, fh1_dk_cuelgue_s)

RenderDk::Progreso& RenderDk::MarcarProgreso(DkCmdBuf cmd, char tipo) {
  if (progreso_fotograma_ != fotograma_) {
    progreso_fotograma_ = fotograma_;
    progreso_en_fotograma_ = 0;
  }
  static const bool barrera = REXCVAR_GET(fh1_dk_barrera_cada_evento);
  if (barrera && (tipo == 'D' || tipo == 'C')) {
    dkCmdBufBarrier(cmd, DkBarrier_Full, 0);  // the mark then means every engine finished all before it
  }
  const uint32_t i = uint32_t(progreso_serie_ % kProgreso);
  // Zeroed in memory before the GPU can write it (the work is submitted later): a zero timestamp is an event not done.
  std::memset(progreso_cpu_ + size_t(i) * 16, 0, 16);
  dkMemBlockFlushCpuCache(progreso_bloque_, i * 16, 16);
  dkCmdBufReportCounter(cmd, DkCounter_Timestamp, progreso_gpu_ + DkGpuAddr(i) * 16);
  Progreso& e = progreso_[i];
  e = {};
  e.tipo = tipo;
  e.serie = ++progreso_serie_;
  e.fotograma = fotograma_;
  e.trabajo = trabajo_;
  e.en_fotograma = tipo == 'D' ? progreso_en_fotograma_++ : progreso_en_fotograma_;
  return e;
}

void RenderDk::MarcarPasoBarreraLento(uint32_t paso) {
  if (!progreso_bloque_ || !nucleo_.TrabajoAbierto()) {
    return;
  }
  dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full, 0);
  MarcarPaso(nucleo_.comandos(), paso);
}

void RenderDk::MarcarTransferencia(uint32_t sitio, const ImagenDk* origen, const ImagenDk* destino, uint32_t ancho,
                                   uint32_t alto) {
  if (!progreso_bloque_) {
    return;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
  Progreso& e = MarcarProgreso(cmd, 'X');
  auto describir = [](const ImagenDk* i) {
    return i ? (uint64_t(i->formato) << 32) | (uint64_t(i->ancho) << 16) | i->alto : 0;
  };
  e.a = describir(origen);
  e.b = describir(destino);
  e.c = sitio;
  e.d = (ancho << 16) | alto;
}

void RenderDk::InformeDeCuelgue() {
  REXLOG_ERROR("[deko3d] the GPU does not finish: open work {}, frame {}, queue in error: {}", trabajo_, fotograma_,
               proveedor_.dispositivo().EnError() ? "yes" : "off");
  if (!progreso_bloque_) {
    REXLOG_ERROR("[deko3d] without fh1_dk_progreso_gpu there is no telling where");
    return;
  }
  dkMemBlockFlushCpuCache(progreso_bloque_, 0, kProgreso * 16);
  const uint64_t n = std::min<uint64_t>(progreso_serie_, kProgreso);
  auto hecho = [&](uint64_t serie) {
    uint64_t t = 0;
    std::memcpy(&t, progreso_cpu_ + size_t((serie - 1) % kProgreso) * 16 + 8, sizeof(t));
    return t != 0;
  };
  auto escribir = [&](uint64_t s) {
    const Progreso& e = progreso_[(s - 1) % kProgreso];
    const char* estado = hecho(s) ? "done    " : "NOT done";
    switch (e.tipo) {
      case 'D':
        REXLOG_ERROR("[deko3d]   {} {} draw: frame {} draw {} work {} VS {:016X} PS {:016X} primitive {} "
                     "elements {} repetition {}",
                     estado, s, e.fotograma, e.en_fotograma, e.trabajo, e.a, e.b, e.c, e.d, e.e);
        break;
      case 'T':
        REXLOG_ERROR("[deko3d]   {} {} texture upload: frame {} after draw {} work {} at {:08X}, {} bytes, "
                     "dk format {}, {}x{}x{}, {} levels, type {}",
                     estado, s, e.fotograma, e.en_fotograma, e.trabajo, e.a, e.b, e.c, e.d >> 16, e.d & 0xFFFF, e.e,
                     e.f & 0xFF, e.f >> 8);
        break;
      case 'C':
        REXLOG_ERROR("[deko3d]   {} {} before a copy: frame {} after draw {} work {} control {:08X} "
                     "destination {:08X}",
                     estado, s, e.fotograma, e.en_fotograma, e.trabajo, e.a, e.b);
        break;
      case 'X': {
        static constexpr const char* kSitios[8] = {
            "?", "color resolve, shrinking blit (2D engine)", "color resolve, copy (copy engine)",
            "front buffer copy", "target restore copy", "depth resolve copy (copy engine)",
            "read-back to the guest (image to buffer)", "cube face copy"};
        REXLOG_ERROR("[deko3d]   {} {} transfer {} ({}): work {}, frame {} after draw {}; source dk format {} {}x{}, "
                     "destination dk format {} {}x{}, {}x{} texels",
                     estado, s, e.c, kSitios[e.c < 8 ? e.c : 0], e.trabajo, e.fotograma, e.en_fotograma, e.a >> 32,
                     (e.a >> 16) & 0xFFFF, e.a & 0xFFFF, e.b >> 32, (e.b >> 16) & 0xFFFF, e.b & 0xFFFF, e.d >> 16,
                     e.d & 0xFFFF);
        break;
      }
      case 'S': {
        static constexpr const char* kPasos[28] = {
            "?", "pre-list: first command", "pre-list: after its closing full barrier",
            "commands: after the start timestamp", "commands: after the fragment barrier",
            "commands: after the tiled cache disable", "pre-list: second report (past the first's TiledCacheFlush)",
            "pre-list: after a 3D-only wait for idle", "end: after a full barrier, right before the fence",
            "end: before the work's fence",
            "new target: before its first barrier (AntesDe3D)", "new target: after AntesDe3D",
            "new depth target: bound, before its first clear", "new depth target: after its first clear",
            "pass: targets found, restores done", "pass: after AntesDe3D", "pass: targets bound",
            "pass: after its pending clears", "draw: every state bound, right before the draw",
            "draw: after AntesDe3D", "draw: after the code invalidation", "draw: after the shader bind",
            "draw: after raster, color, blend, depth, stencil, bias, restart, viewport and scissor",
            "draw: after the vertex attribute and buffer states", "draw: after the texture binds",
            "draw: after the vertex buffer binds", "draw: after the storage buffer (vertex window) bind",
            "draw: after the index buffer bind (constants next)"};
        REXLOG_ERROR("[deko3d]   {} {} work {} step {}: {} (frame {}, after draw {})", estado, s, e.trabajo, e.c,
                     kPasos[e.c < 28 ? e.c : 0], e.fotograma, e.en_fotograma);
        break;
      }
      default:
        REXLOG_ERROR("[deko3d]   {} {} start of work {}: after the descriptor binds (frame {}, after draw {})",
                     estado, s, e.trabajo, e.fotograma, e.en_fotograma);
        break;
    }
  };
  // Every event of the stuck work, in recording order. "The last one done" alone misleads: the pre-list's marks are
  // recorded when the work closes (the highest numbers) but run before all of its commands.
  const uint64_t primero = progreso_serie_ - n + 1;
  const uint64_t trabajo = progreso_[(progreso_serie_ - 1) % kProgreso].trabajo;
  uint64_t eventos = 0, primero_sin_hacer = 0;
  for (uint64_t s = primero; s <= progreso_serie_; ++s) {
    const Progreso& e = progreso_[(s - 1) % kProgreso];
    if (e.trabajo == trabajo) {
      ++eventos;
      if (!primero_sin_hacer && !hecho(s) && e.tipo != 'T' && !(e.tipo == 'S' && (e.c == 1 || e.c == 2 || e.c == 6 ||
                                                                                   e.c == 7))) {
        primero_sin_hacer = s;  // the first of the commands (not the pre-list) the GPU did not reach
      }
    }
  }
  REXLOG_ERROR("[deko3d] events recorded: {}; work {} has {}; the first of its commands not done: {}",
               progreso_serie_, trabajo, eventos, primero_sin_hacer);
  uint64_t escritos = 0;
  for (uint64_t s = primero; s <= progreso_serie_ && escritos < 300; ++s) {
    if (progreso_[(s - 1) % kProgreso].trabajo == trabajo) {
      escribir(s);
      ++escritos;
    }
  }
  nucleo_.VolcarComandos(trabajo, 256);
}

// ---- The GPU profile by draw (fh1_dk_perfil_gpu_s)

void RenderDk::PerfilAlCambiarDeFotograma() {
  if (!perfil_bloque_) {
    return;
  }
  if (perfilando_) {
    // The profiled frame ended: its works are read once the GPU has done them.
    perfilando_ = false;
    perfil_pendiente_ = !perfil_marcas_.empty();
  }
  if (perfil_pendiente_) {
    // Its last work is submitted (the frame closed it); its fence then is its own. Not while it is still the one
    // being recorded.
    if ((nucleo_.TrabajoAbierto() && perfil_trabajo_ == trabajo_) || !nucleo_.TrabajoTerminado(perfil_trabajo_)) {
      return;
    }
    InformeDelPerfil();
    perfil_pendiente_ = false;
    perfil_marcas_.clear();
  }
  const uint64_t ahora = deko::AhoraNs();
  if (ahora - perfil_ns_ >= uint64_t(REXCVAR_GET(fh1_dk_perfil_gpu_s)) * 1'000'000'000ull) {
    perfil_ns_ = ahora;
    perfilando_ = true;
    perfil_fotograma_ = fotograma_;
    perfil_marcas_.clear();
  }
}

void RenderDk::InformeDelPerfil() {
  dkMemBlockFlushCpuCache(perfil_bloque_, 0, uint32_t(perfil_marcas_.size()) * 32);
  static constexpr const char* kCategorias[kGpuCategorias] = {"other",   "shadows", "scene",  "reflection",
                                                              "320",     "smaller", "copies",  "clears",
                                                              "scene without Z", "gap",     "SMAA"};
  struct Suma {
    double ns = 0;
    uint32_t dibujos = 0;
    uint64_t vertices = 0;
  };
  struct Pase {
    Suma suma;
    uint32_t categoria = 0, ancho = 0, alto = 0, orden = 0;
    uint64_t color = 0, profundidad = 0;
  };
  std::unordered_map<uint64_t, Pase> pases;
  std::unordered_map<const DkShader*, Suma> por_ps, por_vs;
  std::array<Suma, kGpuCategorias> por_categoria{};
  double total = 0, copias_ns = 0;
  uint32_t copias_n = 0;
  std::array<double, 4> smaa_ns{};  // SMAA passes 1-3 of the profiled frame
  std::array<std::pair<double, uint32_t>, 4> copias_clase{};  // by kind: color 1x, depth 1x, color MSAA, depth MSAA
  for (size_t i = 0; i < perfil_marcas_.size(); ++i) {
    uint64_t t0 = 0, t1 = 0;
    std::memcpy(&t0, perfil_cpu_ + i * 32 + 8, sizeof(t0));
    std::memcpy(&t1, perfil_cpu_ + i * 32 + 24, sizeof(t1));
    const double ns = t1 >= t0 ? double(t1 - t0) * deko::kNsPorUnidadGpu : 0.0;
    const MarcaPerfil& m = perfil_marcas_[i];
    if (m.repeticion) {
      continue;  // the repeat test's extra copy: not part of the frame
    }
    if (m.smaa) {
      smaa_ns[std::min<uint32_t>(m.smaa, 3)] += ns;
      continue;  // listed on their own below
    }
    if (m.copia) {
      copias_ns += ns;
      ++copias_n;
      const uint32_t clase = (m.texturas ? 1u : 0u) | (m.tex_formato > 1 ? 2u : 0u);
      copias_clase[clase].first += ns;
      ++copias_clase[clase].second;
      continue;  // the 3D engine copies are listed on their own below
    }
    total += ns;
    auto sumar = [&](Suma& s) {
      s.ns += ns;
      ++s.dibujos;
      s.vertices += m.vertices;
    };
    auto [pase, nuevo] = pases.try_emplace(m.pase);
    if (nuevo) {
      pase->second.categoria = m.categoria;
      pase->second.ancho = m.ancho;
      pase->second.alto = m.alto;
      pase->second.color = m.color;
      pase->second.profundidad = m.profundidad;
      pase->second.orden = uint32_t(pases.size());
    }
    sumar(pase->second.suma);
    sumar(por_ps[m.ps]);
    sumar(por_vs[m.vs]);
    sumar(por_categoria[std::min<uint32_t>(m.categoria, kGpuCategorias - 1)]);
  }
  std::string categorias;
  for (uint32_t c = 0; c < kGpuCategorias; ++c) {
    if (por_categoria[c].dibujos) {
      categorias += fmt::format("{}{} {:.2f} ms in {} draws", categorias.empty() ? "" : ", ", kCategorias[c],
                                por_categoria[c].ns / 1e6, por_categoria[c].dibujos);
    }
  }
  REXLOG_INFO("[deko3d] GPU profile of frame {}: {} draws measured one by one, {:.2f} ms inside the draws "
              "({} passes); by category: {}",
              perfil_fotograma_, perfil_marcas_.size(), total / 1e6, pases.size(), categorias);
  // The passes that cost most, in frame order within the top.
  std::vector<const Pase*> orden_pases;
  for (const auto& [serie, pase] : pases) {
    orden_pases.push_back(&pase);
  }
  std::sort(orden_pases.begin(), orden_pases.end(), [](const Pase* a, const Pase* b) { return a->suma.ns > b->suma.ns; });
  for (size_t i = 0; i < std::min<size_t>(orden_pases.size(), 12); ++i) {
    const Pase& p = *orden_pases[i];
    REXLOG_INFO("[deko3d] GPU profile: pass {} of the frame ({}, {}x{}, color {:016X}, Z {:016X}): {:.2f} ms, {} "
                "draws, {} vertices or indices",
                p.orden, kCategorias[std::min<uint32_t>(p.categoria, kGpuCategorias - 1)], p.ancho, p.alto, p.color,
                p.profundidad, p.suma.ns / 1e6, p.suma.dibujos, p.suma.vertices);
  }
  // The most expensive single draws, with what decides their cost (pixels, textures). The extra copies of the repeat
  // test follow their draw in the marks: listed with it, not on their own.
  auto ms_de = [&](size_t i) {
    uint64_t t0 = 0, t1 = 0;
    std::memcpy(&t0, perfil_cpu_ + i * 32 + 8, sizeof(t0));
    std::memcpy(&t1, perfil_cpu_ + i * 32 + 24, sizeof(t1));
    return t1 >= t0 ? double(t1 - t0) * deko::kNsPorUnidadGpu / 1e6 : 0.0;
  };
  // The 3D engine copies (Copiar3D), each timed whole: by kind, then the most expensive ones in frame order of the top.
  if (copias_n) {
    static constexpr const char* kClases[4] = {"color 1x", "depth 1x", "color MSAA", "depth MSAA"};
    std::string por_clase;
    for (uint32_t c = 0; c < 4; ++c) {
      if (copias_clase[c].second) {
        por_clase += fmt::format("{}{} {} copies {:.2f} ms", por_clase.empty() ? "" : "; ", kClases[c], copias_clase[c].second,
                                 copias_clase[c].first / 1e6);
      }
    }
    REXLOG_INFO("[deko3d] GPU profile of the 3D engine copies of frame {}: {} copies, {:.2f} ms in all (each timed alone, "
                "barrier included): {}",
                perfil_fotograma_, copias_n, copias_ns / 1e6, por_clase);
    std::vector<std::pair<double, size_t>> copias;
    for (size_t i = 0; i < perfil_marcas_.size(); ++i) {
      if (perfil_marcas_[i].copia) {
        copias.emplace_back(ms_de(i), i);
      }
    }
    std::sort(copias.begin(), copias.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t k = 0; k < std::min<size_t>(copias.size(), 14); ++k) {
      const MarcaPerfil& m = perfil_marcas_[copias[k].second];
      float escala = 1.0f;
      std::memcpy(&escala, &m.tex_sampler, sizeof(escala));
      REXLOG_INFO("[deko3d] GPU profile: copy {} ({:.3f} ms): {} {}x{} from a {}x{} source with {} samples, scale {} "
                  "(source image {} into image {}, {} draws since the last copy from it)",
                  copias[k].second, copias[k].first, m.texturas ? "depth" : "color", m.ancho, m.alto, m.tex_ancho,
                  m.tex_alto, m.tex_formato, escala, m.cop_origen, m.cop_destino, m.cop_dibujos);
    }
  }
  if (smaa_ns[1] + smaa_ns[2] + smaa_ns[3] > 0.0) {
    REXLOG_INFO("[deko3d] GPU profile of SMAA of frame {} (each pass timed alone, barrier included): edges and colour "
                "copy {:.2f} ms, weights {:.2f} ms, blend {:.2f} ms",
                perfil_fotograma_, smaa_ns[1] / 1e6, smaa_ns[2] / 1e6, smaa_ns[3] / 1e6);
  }
  std::vector<std::pair<double, size_t>> dibujos;
  for (size_t i = 0; i < perfil_marcas_.size(); ++i) {
    if (!perfil_marcas_[i].repeticion && !perfil_marcas_[i].copia && !perfil_marcas_[i].smaa) {
      dibujos.emplace_back(ms_de(i), i);
    }
  }
  std::sort(dibujos.begin(), dibujos.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  static constexpr const char* kVeces[5] = {"", "the same again", "with sampler 0", "with empty 1x1 textures",
                                            "writing target 0 only"};
  for (size_t k = 0; k < std::min<size_t>(dibujos.size(), 8); ++k) {
    const size_t i = dibujos[k].second;
    const MarcaPerfil& m = perfil_marcas_[i];
    const auto it = datos_shaders_.find(m.ps);
    std::string pruebas;
    for (size_t j = i + 1; j < perfil_marcas_.size() && perfil_marcas_[j].repeticion; ++j) {
      pruebas += fmt::format("; {} {:.2f} ms", kVeces[std::min<uint32_t>(perfil_marcas_[j].repeticion, 4)], ms_de(j));
    }
    REXLOG_INFO("[deko3d] GPU profile: draw {} ({:.2f} ms): PS {:016X} (n{}), pass {} {}x{}, viewport {:.0f}x{:.0f}, "
                "scissor {}x{}, masks {:04X}, RB_DEPTHCONTROL {:08X}, {} vertices or indices; {} textures, the first "
                "{}x{} format {} sampler {}{}",
                i, dibujos[k].first, it != datos_shaders_.end() ? it->second.huella : 0,
                it != datos_shaders_.end() ? it->second.numero : 0,
                kCategorias[std::min<uint32_t>(m.categoria, kGpuCategorias - 1)], m.ancho, m.alto, m.vp_ancho,
                m.vp_alto, m.tijera_ancho, m.tijera_alto, m.mascaras, m.profundidad_control, m.vertices, m.texturas,
                m.tex_ancho, m.tex_alto, m.tex_formato, m.tex_sampler, pruebas);
  }
  auto shaders = [&](const std::unordered_map<const DkShader*, Suma>& mapa, const char* que, size_t cuantos) {
    std::vector<std::pair<const DkShader*, Suma>> lista(mapa.begin(), mapa.end());
    std::sort(lista.begin(), lista.end(), [](const auto& a, const auto& b) { return a.second.ns > b.second.ns; });
    for (size_t i = 0; i < std::min(lista.size(), cuantos); ++i) {
      const auto& [shader, suma] = lista[i];
      const auto it = datos_shaders_.find(shader);
      const DatosShaderDk d = it != datos_shaders_.end() ? it->second : DatosShaderDk{};
      REXLOG_INFO("[deko3d] GPU profile: {} {:016X} (n{}, spec {:08X}, variant {:X}): {:.2f} ms in {} draws ({:.1f} "
                  "us per draw, {} vertices or indices); uam: {} registers, {} bytes of code, scratch {}",
                  que, d.huella, d.numero, d.espec, d.variante, suma.ns / 1e6, suma.dibujos,
                  suma.dibujos ? suma.ns / 1e3 / suma.dibujos : 0.0, suma.vertices, d.registros, d.bytes_codigo,
                  d.scratch);
    }
  };
  shaders(por_ps, "PS", 15);
  shaders(por_vs, "VS", 6);
}

// ---- Statistics for the system's report

void RenderDk::EstadisticasOclusion(uint64_t valores[5]) const { std::fill(valores, valores + 5, 0); }

EstadisticasDibujos RenderDk::EstadisticasDeDibujos() const {
  EstadisticasDibujos e;
  e.dibujados = dibujados_;
  e.rechazados = rechazados_;
  e.texturas = texturas_.size();
  e.subidas_textura = texturas_subidas_;
  e.megas_texturas = bytes_texturas_ >> 20;
  for (const auto& [causa, veces] : causas_) {
    e.causas.emplace_back(causa, veces);
  }
  std::sort(e.causas.begin(), e.causas.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  return e;
}

void RenderDk::Estadisticas(uint64_t& copias, uint64_t& borrados, uint64_t& presentados, uint64_t& rechazos) const {
  copias = copias_;
  borrados = borrados_;
  presentados = presentados_;
  rechazos = rechazados_;
}

void RenderDk::TiempoGpu(uint64_t& nanosegundos, uint64_t& trabajos) const {
  nanosegundos = gpu_ns_;
  trabajos = gpu_trabajos_;
}
void RenderDk::EsperasGpu(uint64_t& veces, uint64_t& nanosegundos) const { veces = nanosegundos = 0; }
void RenderDk::CosteGrabar(uint64_t coste[6]) const { std::fill(coste, coste + 6, 0); }
void RenderDk::EstadisticasPipeline(std::array<uint64_t, kGpuCategorias>& fragmentos,
                                    std::array<uint64_t, kGpuCategorias>& vertices,
                                    std::array<uint64_t, kGpuCategorias>& primitivas) const {
  fragmentos.fill(0);
  vertices.fill(0);
  primitivas.fill(0);
}
void RenderDk::CopiasPorTamano(std::array<uint64_t, 4>& copias, std::array<uint64_t, 4>& pixeles) const {
  copias.fill(0);
  pixeles.fill(0);
}
void RenderDk::EstadisticasPorShader(std::vector<uint64_t>& fragmentos, std::vector<uint64_t>& dibujos,
                                     uint64_t& fotogramas) const {
  fragmentos.clear();
  dibujos.clear();
  fotogramas = 0;
}
void RenderDk::IntervalosEntreSwaps(std::array<uint64_t, kCubetasSwap>& cubetas, uint64_t& solapes,
                                    double& peor_ms) const {
  cubetas = cubetas_swap_;
  solapes = 0;
  peor_ms = peor_swap_ms_;
}
void RenderDk::CostePresentar(uint64_t coste[12]) const { std::fill(coste, coste + 12, 0); }

std::unique_ptr<DestinosNativos> CrearDestinosDeko3d(deko::BaseDeko3d* proveedor, rex::memory::Memory* memoria,
                                                     const fh1::deko::PaqueteGlsl& paquete) {
  if (!proveedor) {
    return nullptr;
  }
  return std::make_unique<RenderDk>(*proveedor, memoria, paquete);
}

}  // namespace fh1::nativo
