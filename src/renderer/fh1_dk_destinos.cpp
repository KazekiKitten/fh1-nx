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
#include <tuple>
#include <utility>

#include <unistd.h>  // fsync

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_lsfg.h"
#include "fh1_dk_compilador.h"
#include "fh1_dk_base.h"
#ifndef FH1_REPLAY
#include "fh1_dk_presentador.h"
#endif
#include "fh1_dk_readback_tile.h"
#include "fh1_dk_render.h"
#include "fh1_dk_texturas_conv.h"
#include "fh1_nativo_shaders.h"
#ifndef FH1_REPLAY
#include "live/readback_wait.h"
#endif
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
REXCVAR_DEFINE_BOOL(fh1_sombras_lejanas_sin_vegetacion, false, "FH1",
                    "Omitir vegetacion con prueba de alfa unicamente en las cascadas lejanas de sombras (512x512); "
                    "false por defecto para respetar TREE SHADOWS = ON en todas las cascadas");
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
REXCVAR_DEFINE_BOOL(fh1_dk_copias_z_r32f, true, "FH1",
                    "Renderizador deko3d: las copias de profundidad que no pueden ser un intercambio van a una textura "
                    "R32F (sin gl_FragDepth). Misma imagen. false = a Z24S8, como antes");
REXCVAR_DEFINE_BOOL(fh1_dk_borrados_dibujados, true, "FH1",
                    "Renderizador deko3d: los borrados que el XDK dibuja como rectangulos (VS 9082EF4063102B45) se dan a la "
                    "GPU como borrados cuando el resultado es el mismo bit a bit. false = dibujarlos, como antes");
REXCVAR_DEFINE_INT32(fh1_nativo_reintentar_swap_fotogramas, 600, "FH1",
                    "Renderizador nativo: cada cuantos fotogramas se olvida la mascara no_intercambiar_mascara (que "
                    "bloquea para siempre el intercambio sin copia de una ranura de resolve que alguna vez necesito "
                    "restaurar) y se reintenta el intercambio sin copia. 0: nunca reintentar (comportamiento anterior). "
                    "Un slot realmente malo paga una restauracion por reintento (como mucho una cada N fotogramas)");
REXCVAR_DEFINE_BOOL(fh1_nativo_sombra_minimo, true, "FH1",
                    "Renderizador nativo (25/09, build 184): el mapa de sombras del mundo ya no se restaura copiando "
                    "1600x1600; los coches se dibujan sobre el destino borrado y el mundo muestrea el minimo de las dos "
                    "texturas. Misma imagen. Necesita la biblioteca con tfetch2DSombraMin. Se comprueba sola. false = "
                    "copiar como antes");
REXCVAR_DECLARE(bool, fh1_nativo_pcf_barato);  // fh1_dk_dibujos.cpp
// Off: opening the map samples the last front buffer after its target has changed. Nothing was kept of it, so one frame shows
// the guest memory there (the legal text of the boot).
REXCVAR_DEFINE_BOOL(fh1_nativo_frontal_perezoso, false, "FH1",
                    "Renderizador nativo (25/09, build 184): el Swap pinta el frontal desde su destino de render en vez "
                    "de copiarlo antes a la textura. Misma imagen; con FXAA se copia como siempre. false = copiar "
                    "siempre");
REXCVAR_DEFINE_BOOL(fh1_dk_frontal_directo_estricto, false, "FH1",
                    "deko3d (opt-in): cuando un frontal pintado directamente desde su destino va a cambiar o liberarse, "
                    "copiar sus pixeles a la textura resuelta en el acto para que una lectura tardia recupere los pixeles "
                    "exactos. false (por defecto): el frontal perezoso no copia al reusar el destino; se suelta el registro "
                    "directo y se invalida la textura resuelta (una lectura tardia copia 120 fotogramas como siempre)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// deko3d only.
REXCVAR_DEFINE_BOOL(fh1_dk_recortar_destinos, true, "FH1",
                    "deko3d: trim idle render targets when image-pool headroom drops below 128 MiB (FH1RE 0112)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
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
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_ms, 28.5, "FH1", "Dynamic resolution: the GPU time a frame it keeps under (veinte65: 28.5 leaves the 33.3 ms frame its submission gap; Dec 15 logs sat at 29.8 ms GPU / 0.85 with GPU idle 12.9 ms and missed 30 fps)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_min, 0.75, "FH1",
                      "Dynamic resolution: the lowest scale, 0.5 to 1 (the menu: 0.5, 0.6, 0.65, 0.7, 0.75, 0.85, 0.9); steps of 1/16 "
                      "above it (veinte65 default 0.75: 960x540 floor, no major visual compromise; 0.85 was the measured stall floor)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_up_s, 1.0, "FH1", "Dynamic resolution: seconds of fitting before a step up (blur-nx: 1)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
// The game hooks (app/pinyon graphics_hooks.cpp) ask whether dynamic resolution is on: the motion blur goes off with it.
bool Fh1EscalaDinamicaActiva() { return REXCVAR_GET(fh1_dk_dr); }
REXCVAR_DEFINE_DOUBLE(fh1_dk_dr_nitidez, 0.6, "FH1",
                      "Dynamic resolution: sharpening of the upscaled picture (0 off, 0.6 default, 2 hard); only while the 3D image is "
                      "below full size and FXAA is off. Live")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fh1_dk_dr_mantener, 0, "FH1",
                     "Dynamic resolution: Swaps after a change of scale in which the last picture stays on the screen while the "
                     "frames settle. 0 (default): show every frame with zero freeze (resolved textures carry over content across "
                     "scale transitions). Live")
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
REXCVAR_DEFINE_BOOL(fh1_dk_cubo_pingpong, true, "FH1",
                    "deko3d: alterna dos imagenes de respaldo en los destinos scratch de caras_cubo_directo_ tras "
                    "cada resolucion directa con borrado, evitando barreras WAR consecutivas entre la copia y el "
                    "borrado/dibujo de la siguiente cara del cubemap")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_dk_cubo_mip_directo, true, "FH1",
                    "deko3d: renderiza los mips del cubemap dinamico (PS n1479) directamente al slice destino del "
                    "cubemap, evitando el render target scratch, CopiarCarasCubo3D y el borrado por mip")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_dk_cubo_copyengine, false, "FH1",
                    "deko3d (opt-in, off by default): copy batched (n_caras >= 4) cubemap slices from resolved faces "
                    "through the 2D engine (dkCmdBufCopyImage) when the copy is exact (bias scale 1, same format, "
                    "uncompressed, 1x source, no channel swap, no dynamic resolution) instead of one fullscreen draw "
                    "per face/mip. Single-slice resolves stay on the 3D path (each copy-engine call forces a full "
                    "barrier pair). The cubemap image is created with UsageRender|Usage2DEngine. false: the 3D draw "
                    "path")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_copias_copyengine, false, "FH1",
                    "deko3d (experimental, off by default): route a plain uncompressed, non-aliasing, same-format "
                    "1:1 colour copy (Copiar3D without bias, custom shader, stretch, resize, MSAA or active "
                    "occlusion, with matching nonzero physical extents inside both images) through the copy engine "
                    "(dkCmdBufCopyImage) instead of a fullscreen-triangle draw on the 3D engine. Depth/stencil "
                    "always stays on the 3D path. false (default): every plain copy is a 3D draw")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_barreras_por_imagen, true, "FH1",
                    "deko3d: rastrea peligros RAW/WAR/WAW por imagen (ImagenDk::serie) en vez de banderas globales, "
                    "emitiendo DkBarrier_Fragments solo cuando un pase, borrado o copia toca una imagen escrita o "
                    "leida desde la ultima barrera. Misma imagen; false = barreras globales legacy")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_tiled_cache, true, "FH1",
                    "deko3d: activa la cache de teselas por hardware de Maxwell (DkTiledCacheOp_Enable) en pases 3D "
                    "con profundidad, con vaciado y desactivacion antes de cualquier barrera, copia, borrado o envio. "
                    "Misma imagen; reduce trafico DRAM de color/Z en L2 de 256 KB")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_dk_tiled_cache_sombras, true, "FH1",
                    "deko3d: incluye los pases de mapas de sombras (solo profundidad) en fh1_dk_tiled_cache. "
                    "false = solo pases de color+profundidad")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fh1_dk_tiled_cache_tamano, 0, "FH1",
                     "deko3d: lado fijo de tesela para fh1_dk_tiled_cache en pixeles (potencia de dos 16..256; "
                     "0 = automatico segun bytes/pixel del pase para caber en <= 64 KB de L2)")
    .range(0, 256)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fh1_dk_tiled_cache_min_dibujos, 8, "FH1",
                     "deko3d: dibujos minimos en un pase antes de activar fh1_dk_tiled_cache (<= 1 = activar en el "
                     "acto, como antes). Los pases de 1 a 7 dibujos no pagan Enable+Flush")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fh1_dk_envio_parcial, 500, "FH1",
                     "deko3d: envia a la GPU lo grabado cada tantos dibujos, sin cerrar el trabajo (EnviarParcial), para "
                     "que la GPU empiece el fotograma mientras el hilo de grabacion graba el resto; los envios caen en "
                     "cambios de pase (el primero en fh1_dk_envio_parcial_primero), nunca a mitad de pase salvo el tope "
                     "duro (2x). Defecto 500: con el trabajo enviado solo al final la GPU quedaba ociosa 8.2 ms/fotograma "
                     "(log 2026-12-18, DR 0.85); a 800 el primer envio caia tras la escena (~1500 dibujos), a 500 el tope "
                     "duro lo adelanta a ~1000. 0: se envia solo al final del trabajo")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_envio_parcial_primero, 100, "FH1",
                     "deko3d: dibujos minimos antes del PRIMER envio parcial de cada trabajo en un cambio de pase "
                     "(0 = mismo umbral que fh1_dk_envio_parcial). Lanza sombras/profundidad a la GPU antes sin "
                     "partir pases a medias ni multiplicar barreras en el resto del fotograma")
    .range(0, 10000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_dk_marcas_gpu_cada, 16, "Deko3D",
                     "Emit per-pass/copy GPU timestamp reports every N works (1 = every work; "
                     "16 = full category breakdown 1 in 16 works, coarse start/partial/end only "
                     "on the rest to avoid Deko3d TiledCacheFlush per timestamp; 0 = coarse only)")
    .range(0, 64)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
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
REXCVAR_DEFINE_INT32(fh1_dk_geometria_intervalo_max, 64, "FH1",
                     "deko3d: un rango guardado que una comprobacion encuentra igual se da por bueno sin comprobarlo "
                     "en sus fotogramas siguientes, el intervalo doblandose con cada comprobacion igual hasta este "
                     "numero de fotogramas (default 32 with phase-rotation sampling; 1 = check every frame, "
                     "max rollback safety at higher recorder cost). Un cambio lo devuelve a cada fotograma")
    .range(1, 64)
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
// FH1-nx: the targets wider than the screen are the sides of a car's paint, up to 1882x724, but for the 1600 shadow map and
// the 2048 layout. As high as wide, a car's five sides took over 100 MB and the image heap ran out (2026-12-25).
constexpr uint32_t kAltoCostado = 768;
constexpr bool EsPitchDeCostado(uint32_t pitch) { return pitch > 1280 && pitch < 2048 && pitch != 1600; }
constexpr uint32_t kRanuras = 3;
// Read-backs per work slot: a frame has two of 64x64 (32 KB); room for 16 of them.
constexpr uint32_t kBytesLecturaRanura = 256u << 10;
// The shadow map (fh1_nativo_sombra_minimo): its side, and the clean cycles watched before applying (~10 s of race).
constexpr uint32_t kLadoSombras = 1600;
constexpr uint64_t kSombraMinimoCiclos = 300;
// GPU timestamps per work slot (16 bytes each in the core's report block) and the end-of-work category.
constexpr uint32_t kMarcasPorRanura = 384;  // a heavy frame has 40 copies, 45 clears and 100+ pass changes: at 128 the last marks were absorbed by "copies"
constexpr uint8_t kGpuFin = 0xFF;

// FH1-nx: front buffers registered in Swap (double or triple buffering).
static std::array<uint32_t, 4> s_frontales_swap{};
static uint32_t s_num_frontales_swap = 0;

static void RegistrarFrontalSwap(uint32_t base) {
  if (!base) return;
  for (uint32_t i = 0; i < s_num_frontales_swap; ++i) {
    if (s_frontales_swap[i] == base) {
      return;
    }
  }
  if (s_num_frontales_swap < s_frontales_swap.size()) {
    s_frontales_swap[s_num_frontales_swap++] = base;
  } else {
    s_frontales_swap[0] = base;
  }
}

static bool EsFrontalSwap(uint32_t base) {
  if (!base) return false;
  for (uint32_t i = 0; i < s_num_frontales_swap; ++i) {
    if (s_frontales_swap[i] == base) {
      return true;
    }
  }
  return false;
}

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

// The Switch 2's shaders are other code: other names, so one card can serve both consoles.
#if defined(__SWITCH2__)
constexpr const char* kCachePropia = "fh1_dksh_sw2.bin";
constexpr const char* kCacheDelPc = "shadercache_dksh_sw2.bin";
#else
constexpr const char* kCachePropia = "fh1_dksh.bin";
constexpr const char* kCacheDelPc = "shadercache_dksh.bin";
#endif
std::filesystem::path RutaCache() { return rex::filesystem::GetExecutableFolder() / "cache" / kCachePropia; }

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
  vec4 mezcla;       // saturacion, vibracion (GRADUACION)
  vec4 efectos;      // vineta, lineas, 1 with vibrance, vignette or scanlines (GRADUACION)
  ivec4 desplazamiento;
  vec4 inverso;      // 1 / ancho, 1 / alto, nitidez, plano
  vec4 paso_origen;  // 1 / fuente->ancho_h, 1 / fuente->alto_h, src_w / dst_w, src_h / dst_h
} rampa;
layout(location = 0) out vec4 color;

// This output pixel in the source, which may be of another size than the output and have rows below the picture.
vec2 UvOrigen(ivec2 pixel) { return (vec2(uvec2(pixel)) + 0.5) * rampa.paso_origen.zw * rampa.paso_origen.xy; }

// Port 728 (renut-ultimate): Console FXAA 3.11 (Lottes) with green-as-luma and 2 textureGather calls.
// Non-edge pixels exit after 2 gathers + 1 bilinear sample (~1.76 ms at 720p, fused with ramp/grading here).
vec3 Fxaa(vec2 uv) {
  const vec2 rcp = rampa.paso_origen.xy;
  const vec4 ul = textureGather(origen, uv - 0.5 * rcp, 1);
  const vec4 lr = textureGather(origen, uv + 0.5 * rcp, 1);
  const float lumaM = ul.y;
  const float lumaMax5 = max(max(max(ul.z, lr.x), max(ul.x, lr.z)), lumaM);
  const float lumaMin5 = min(min(min(ul.z, lr.x), min(ul.x, lr.z)), lumaM);
  if (lumaMax5 - lumaMin5 < max(0.0625, lumaMax5 * 0.125)) {
    return textureLod(origen, uv, 0.0).rgb;
  }
  const float lumaNw = dot(ul, vec4(0.25));
  const float lumaSe = dot(lr, vec4(0.25));
  const float lumaNe = textureLod(origen, uv + 0.5 * vec2(rcp.x, -rcp.y), 0.0).g + (1.0 / 384.0);
  const float lumaSw = textureLod(origen, uv + 0.5 * vec2(-rcp.x, rcp.y), 0.0).g;
  const float lumaMax = max(max(lumaNw, lumaSw), max(lumaNe, lumaSe));
  const float lumaMin = min(min(lumaNw, lumaSw), min(lumaNe, lumaSe));
  const float dirSwMinusNe = lumaSw - lumaNe;
  const float dirSeMinusNw = lumaSe - lumaNw;
  const vec2 dir = vec2(dirSwMinusNe + dirSeMinusNw, dirSwMinusNe - dirSeMinusNw);
  const float dirLen2 = dot(dir, dir);
  if (dirLen2 < 1e-12) {
    return textureLod(origen, uv, 0.0).rgb;
  }
  const vec2 dir1 = dir * inversesqrt(dirLen2);
  const vec3 rgbN1 = textureLod(origen, uv - dir1 * (0.5 * rcp), 0.0).rgb;
  const vec3 rgbP1 = textureLod(origen, uv + dir1 * (0.5 * rcp), 0.0).rgb;
  const float dirAbsMinTimesC = max(min(abs(dir1.x), abs(dir1.y)) * 8.0, 1e-6);
  const vec2 dir2 = clamp(dir1 / dirAbsMinTimesC, vec2(-2.0), vec2(2.0));
  const vec3 rgbN2 = textureLod(origen, uv - dir2 * (2.0 * rcp), 0.0).rgb;
  const vec3 rgbP2 = textureLod(origen, uv + dir2 * (2.0 * rcp), 0.0).rgb;
  const vec3 rgbA = rgbN1 + rgbP1;
  vec3 rgbB = (rgbN2 + rgbP2) * 0.25 + rgbA * 0.25;
  if (rgbB.g < lumaMin || rgbB.g > lumaMax) {
    rgbB = rgbA * 0.5;
  }
  return rgbB;
}

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy) - rampa.desplazamiento.xy;
  vec3 texel;
#if FXAA
  texel = Fxaa(UvOrigen(pixel));
#elif EXACTA
  texel = texelFetch(origen, pixel, 0).rgb;
#elif NITIDEZ
  {
    const vec2 uv = UvOrigen(pixel);
    if (rampa.inverso.z < 0.0) {
      // Nearest-neighbour upscaling (fh1_upscale = nearest).
      ivec2 sp = ivec2(floor(gl_FragCoord.xy * rampa.paso_origen.zw));
      texel = texelFetch(origen, sp, 0).rgb;
    } else {
      // Clamped 5-tap sharpen upscale (fh1_upscale = sharpen).
      const vec2 t = rampa.paso_origen.xy;
      const vec3 c0 = textureLod(origen, uv, 0.0).rgb;
      const vec3 n = textureLod(origen, uv + vec2(0.0, -t.y), 0.0).rgb;
      const vec3 s = textureLod(origen, uv + vec2(0.0, t.y), 0.0).rgb;
      const vec3 e = textureLod(origen, uv + vec2(t.x, 0.0), 0.0).rgb;
      const vec3 w = textureLod(origen, uv + vec2(-t.x, 0.0), 0.0).rgb;
      const vec3 mn = min(c0, min(min(n, s), min(e, w)));
      const vec3 mx = max(c0, max(max(n, s), max(e, w)));
      texel = clamp(c0 + rampa.inverso.z * (c0 - 0.25 * (n + s + e + w)), mn, mx);
    }
  }
#else
  texel = textureLod(origen, UvOrigen(pixel), 0.0).rgb;
#endif
#if RAMPA
  ivec3 i = ivec3(clamp(texel, 0.0, 1.0) * 255.0 + 0.5);
  vec3 c = vec3(texelFetch(tabla, ivec2(i.r, 0), 0).r,
                texelFetch(tabla, ivec2(i.g, 0), 0).g,
                texelFetch(tabla, ivec2(i.b, 0), 0).b);
#else
  vec3 c = texel;
#endif
#if GRADUACION
  float luma = dot(max(c, 0.0), vec3(0.2126, 0.7152, 0.0722));
  c = mix(vec3(luma), c, rampa.mezcla.x);
  if (rampa.efectos.z != 0.0) {
    float saturado = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    c = mix(vec3(luma), c, 1.0 + rampa.mezcla.y * (1.0 - clamp(saturado, 0.0, 1.0)));
    vec2 uv = (vec2(uvec2(pixel)) + 0.5) * rampa.inverso.xy;
    float v = rampa.efectos.x;
    c *= (1.0 - v * max(0.0, 1.0 - uv.y / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.y) / 0.42)) *
         (1.0 - v * max(0.0, 1.0 - uv.x / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.x) / 0.42));
    if ((uint(pixel.y) % 3u) == 0u) {
      c *= 1.0 - rampa.efectos.y * 0.7;
    }
  }
  c = clamp(c, 0.0, 1.0);
#endif
  color = vec4(c, 1.0);
}
)";

// Port 728 + 729 (renut-ultimate): FSR 1 EASU using uam Patch 15 packed FP16 dk_h2op + TLD4S.F16 + flat early exit,
// with optional inline gamma ramp and color grading fused for FSR 1 Lite (single-pass).
// EN_F32 (Switch 2): the same pairs of values as plain vec2. dk_h2op is emulated there (fh1_dk_uam2_glsl.h), and each
// operation would unpack and pack its halves.
constexpr const char* kFsFsrEasu = R"(
layout(binding = 0) uniform sampler2D origen;
layout(binding = 1) uniform sampler2D tabla;
layout(std140, binding = 0) uniform Rampa {
  vec4 mezcla;
  vec4 efectos;
  ivec4 desplazamiento;
  vec4 inverso;      // 1 / dst_w, 1 / dst_h, sharpness, flat_threshold
  vec4 paso_origen;  // 1 / src_w, 1 / src_h, src_w / dst_w, src_h / dst_h
} rampa;
layout(location = 0) out vec4 color;

#define H2_ADD 0u
#define H2_MUL 1u
#define H2_FMA 2u
#define H2_F32 1u
#define H2_YY 3u
#define H2_SWA(s) ((s) << 2)
#define H2_SWB(s) ((s) << 4)
#define H2_SWC(s) ((s) << 10)
#define H2_NEGB 128u
#define H2_OUTF 16384u
#define H2_PACK 32768u
#define H2_SAT 65536u
#define FU(x) floatBitsToUint(x)
#define UF(x) uintBitsToFloat(x)

#if EN_F32
#define PAR vec2
float h2x(vec2 p) { return p.x; }
float h2y(vec2 p) { return p.y; }
float h2sum(vec2 p) { return p.x + p.y; }
#else
#define PAR uint
float h2x(uint p) { return UF(dk_h2op(H2_ADD | H2_OUTF, p, 0u, 0u)); }
float h2y(uint p) { return UF(dk_h2op(H2_ADD | H2_OUTF | H2_SWA(H2_YY), p, 0u, 0u)); }
float h2sum(uint p) { return UF(dk_h2op(H2_ADD | H2_OUTF | H2_SWB(H2_YY), p, p, 0u)); }
#endif
float rcpLo(float x) { return uintBitsToFloat(0x7ef07ebbu - floatBitsToUint(x)); }
float rsqLo(float x) { return uintBitsToFloat(0x5f347d74u - (floatBitsToUint(x) >> 1u)); }

vec3 AplicarFinal(vec3 texel, ivec2 pixel, vec2 uv) {
#if RAMPA
  ivec3 idx = ivec3(clamp(texel, 0.0, 1.0) * 255.0 + 0.5);
  vec3 c = vec3(texelFetch(tabla, ivec2(idx.r, 0), 0).r,
                texelFetch(tabla, ivec2(idx.g, 0), 0).g,
                texelFetch(tabla, ivec2(idx.b, 0), 0).b);
#else
  vec3 c = texel;
#endif
#if GRADUACION
  float luma = dot(max(c, 0.0), vec3(0.2126, 0.7152, 0.0722));
  c = mix(vec3(luma), c, rampa.mezcla.x);
  if (rampa.efectos.z != 0.0) {
    float saturado = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    c = mix(vec3(luma), c, 1.0 + rampa.mezcla.y * (1.0 - clamp(saturado, 0.0, 1.0)));
    float v = rampa.efectos.x;
    c *= (1.0 - v * max(0.0, 1.0 - uv.y / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.y) / 0.42)) *
         (1.0 - v * max(0.0, 1.0 - uv.x / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.x) / 0.42));
    if ((uint(pixel.y) % 3u) == 0u) {
      c *= 1.0 - rampa.efectos.y * 0.7;
    }
  }
  c = clamp(c, 0.0, 1.0);
#endif
  return c;
}

void main() {
  ivec2 pixel = ivec2(gl_FragCoord.xy) - rampa.desplazamiento.xy;
  vec2 uv = gl_FragCoord.xy * rampa.inverso.xy;
  vec2 rcpIn = rampa.paso_origen.xy;
  vec3 bilinear = textureLod(origen, gl_FragCoord.xy * rampa.paso_origen.zw * rcpIn, 0.0).rgb;
  vec2 pp = gl_FragCoord.xy * rampa.paso_origen.zw - 0.5;
  vec2 fp = floor(pp);
  pp -= fp;
  vec2 p0 = (fp + vec2(1.0, -1.0)) * rcpIn;
  vec2 p1 = (fp + vec2(0.0, 1.0)) * rcpIn;
  vec2 p2 = (fp + vec2(2.0, 1.0)) * rcpIn;
  vec2 p3 = (fp + vec2(1.0, 2.0)) * rcpIn;
#if EN_F32
#define GH(P, C, LO, HI) vec2 LO, HI; { vec4 q = textureGather(origen, P, C); LO = q.xy; HI = q.zw; }
#define GH1(P, C, LO) vec2 LO = textureGather(origen, P, C).xy;
#else
#define GH(P, C, LO, HI) uint LO = 0u, HI = 0u; { vec4 q = textureGather(origen, P, C); \
  LO = dk_h2op(H2_PACK, FU(q.x), FU(q.y), 0u); HI = dk_h2op(H2_PACK, FU(q.z), FU(q.w), 0u); }
#define GH1(P, C, LO) uint LO = 0u; { vec4 q = textureGather(origen, P, C); LO = dk_h2op(H2_PACK, FU(q.x), FU(q.y), 0u); }
#endif
  GH(p1, 1, ijG, feG)
  GH(p2, 1, klG, hgG)
  GH(p1, 0, ijR, feR)
  GH(p1, 2, ijB, feB)
  GH(p2, 0, klR, hgR)
  GH(p2, 2, klB, hgB)
  vec3 f3 = vec3(h2x(feR), h2x(feG), h2x(feB)), g3 = vec3(h2y(hgR), h2y(hgG), h2y(hgB));
  vec3 j3 = vec3(h2y(ijR), h2y(ijG), h2y(ijB)), k3 = vec3(h2x(klR), h2x(klG), h2x(klB));
  vec3 min4 = min(min(f3, g3), min(j3, k3));
  vec3 max4 = max(max(f3, g3), max(j3, k3));
  vec3 range4 = max4 - min4;
  if (max(max(range4.r, range4.g), range4.b) < rampa.inverso.w) {
    color = vec4(AplicarFinal(bilinear, pixel, uv), 1.0);
    return;
  }
  GH1(p0, 1, bcG)
  GH1(p3, 1, noG)
  GH1(p0, 0, bcR)
  GH1(p0, 2, bcB)
  GH1(p3, 0, noR)
  GH1(p3, 2, noB)
#if EN_F32
#define LUMA(R, G, B) ((R + B) * 0.5 + G)
#else
#define LUMA(R, G, B) dk_h2op(H2_FMA | H2_SWB(H2_F32), dk_h2op(H2_ADD, R, B, 0u), FU(0.5), G)
#endif
  PAR bcL = LUMA(bcR, bcG, bcB), ijL = LUMA(ijR, ijG, ijB), feL = LUMA(feR, feG, feB);
  PAR klL = LUMA(klR, klG, klB), hgL = LUMA(hgR, hgG, hgB), noL = LUMA(noR, noG, noB);
  float bL = h2x(bcL), cL = h2y(bcL), iL = h2x(ijL), jL = h2y(ijL), fL = h2x(feL), eL = h2y(feL);
  float kL = h2x(klL), lL = h2y(klL), hL = h2x(hgL), gL = h2y(hgL), nL = h2x(noL), oL = h2y(noL);
  float gf = gL - fL, fe = fL - eL, jf = jL - fL, fb = fL - bL;
  float hg = hL - gL, kg = kL - gL, gc = gL - cL;
  float kj = kL - jL, ji = jL - iL, nj = nL - jL;
  float lk = lL - kL, ok = oL - kL;
  float ix = 1.0 - pp.x, iy = 1.0 - pp.y;
  float wS = ix * iy, wT = pp.x * iy, wU = ix * pp.y, wV = pp.x * pp.y;
  float dXS = gL - eL, dYS = jL - bL;
  float lXS = clamp(abs(dXS) * rcpLo(max(abs(gf), abs(fe))), 0.0, 1.0);
  float lYS = clamp(abs(dYS) * rcpLo(max(abs(jf), abs(fb))), 0.0, 1.0);
  float dXT = hL - fL, dYT = kL - cL;
  float lXT = clamp(abs(dXT) * rcpLo(max(abs(hg), abs(gf))), 0.0, 1.0);
  float lYT = clamp(abs(dYT) * rcpLo(max(abs(kg), abs(gc))), 0.0, 1.0);
  float dXU = kL - iL, dYU = nL - fL;
  float lXU = clamp(abs(dXU) * rcpLo(max(abs(kj), abs(ji))), 0.0, 1.0);
  float lYU = clamp(abs(dYU) * rcpLo(max(abs(nj), abs(jf))), 0.0, 1.0);
  float dXV = lL - jL, dYV = oL - gL;
  float lXV = clamp(abs(dXV) * rcpLo(max(abs(lk), abs(kj))), 0.0, 1.0);
  float lYV = clamp(abs(dYV) * rcpLo(max(abs(ok), abs(kg))), 0.0, 1.0);
  vec2 dir = vec2(dXS * wS + dXT * wT + dXU * wU + dXV * wV, dYS * wS + dYT * wT + dYU * wU + dYV * wV);
  float len = (lXS * lXS + lYS * lYS) * wS + (lXT * lXT + lYT * lYT) * wT + (lXU * lXU + lYU * lYU) * wU +
              (lXV * lXV + lYV * lYV) * wV;
  vec2 dir2 = dir * dir;
  float dirR = dir2.x + dir2.y;
  bool zro = dirR < (1.0 / 32768.0);
  dirR = zro ? 1.0 : rsqLo(dirR);
  dir.x = zro ? 1.0 : dir.x;
  dir *= dirR;
  len = len * 0.5;
  len *= len;
  float stretch = (dir.x * dir.x + dir.y * dir.y) * rcpLo(max(abs(dir.x), abs(dir.y)));
  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
  float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
  float q = lob * inversesqrt(lob);
  float lx = len2.x * q, ly = len2.y * q;
  float dxX = dir.x * lx, dyX = dir.y * lx, dxY = -dir.y * ly, dyY = dir.x * ly;
  float K = 0.5 / lob;
  float X0 = -(pp.x * dxX + pp.y * dyX), Y0 = -(pp.x * dxY + pp.y * dyY);
  float Xm = X0 - dyX, Ym = Y0 - dyY, Xp = X0 + dyX, Yp = Y0 + dyY, Xpp = Xp + dyX, Ypp = Yp + dyY;
  PAR aR = PAR(0), aG = PAR(0), aB = PAR(0), aW = PAR(0);
#if EN_F32
#define DESP(BITS, X, Y) vec2(X, Y)
#define PAIR(CX, XB, YB, R, G, B) { \
  vec2 vX = CX * dxX + XB; \
  vec2 vY = CX * dxY + YB; \
  vec2 s = min(vX * vX + vY * vY, 1.0); \
  vec2 t = s - 1.0; \
  vec2 u = s * K - 1.25; \
  vec2 w = (u * u - 0.5625) * t * t; \
  aR += R * w; aG += G * w; aB += B * w; aW += w; }
#else
#define DESP(BITS, X, Y) BITS
#define PAIR(CX, XB, YB, R, G, B) { \
  uint vX = dk_h2op(H2_FMA | H2_SWB(H2_F32) | H2_SWC(H2_F32), CX, FU(dxX), FU(XB)); \
  uint vY = dk_h2op(H2_FMA | H2_SWB(H2_F32) | H2_SWC(H2_F32), CX, FU(dxY), FU(YB)); \
  uint s = dk_h2op(H2_FMA | H2_SAT, vX, vX, dk_h2op(H2_MUL, vY, vY, 0u)); \
  uint t = dk_h2op(H2_ADD | H2_SWB(H2_F32) | H2_NEGB, s, FU(1.0), 0u); \
  uint u = dk_h2op(H2_FMA | H2_SWB(H2_F32) | H2_SWC(H2_F32), s, FU(K), FU(-1.25)); \
  uint wb = dk_h2op(H2_FMA | H2_SWC(H2_F32), u, u, FU(-0.5625)); \
  uint w = dk_h2op(H2_MUL, dk_h2op(H2_MUL, wb, t, 0u), t, 0u); \
  aR = dk_h2op(H2_FMA, R, w, aR); aG = dk_h2op(H2_FMA, G, w, aG); aB = dk_h2op(H2_FMA, B, w, aB); \
  aW = dk_h2op(H2_ADD, w, aW, 0u); }
#endif
  PAIR(DESP(0x3C000000u, 0.0, 1.0), Xm, Ym, bcR, bcG, bcB)
  PAIR(DESP(0x0000BC00u, -1.0, 0.0), Xp, Yp, ijR, ijG, ijB)
  PAIR(DESP(0xBC000000u, 0.0, -1.0), X0, Y0, feR, feG, feB)
  PAIR(DESP(0x40003C00u, 1.0, 2.0), Xp, Yp, klR, klG, klB)
  PAIR(DESP(0x3C004000u, 2.0, 1.0), X0, Y0, hgR, hgG, hgB)
  PAIR(DESP(0x3C000000u, 0.0, 1.0), Xpp, Ypp, noR, noG, noB)
  vec3 aC = vec3(h2sum(aR), h2sum(aG), h2sum(aB));
  vec3 easu = min(max4, max(min4, aC * (1.0 / h2sum(aW))));
  color = vec4(AplicarFinal(easu, pixel, uv), 1.0);
}
)";

// Port 728 (renut-ultimate): FSR 1 RCAS sharpening pass (fused with optional gamma ramp & color grading).
constexpr const char* kFsFsrRcas = R"(
layout(binding = 0) uniform sampler2D origen;
layout(binding = 1) uniform sampler2D tabla;
layout(std140, binding = 0) uniform Rampa {
  vec4 mezcla;
  vec4 efectos;
  ivec4 desplazamiento;
  vec4 inverso;      // 1 / dst_w, 1 / dst_h, sharpness (linear), flat_threshold
  vec4 paso_origen;
} rampa;
layout(location = 0) out vec4 color;

void main() {
  ivec2 sp = ivec2(gl_FragCoord.xy);
  vec3 b = texelFetch(origen, ivec2(sp.x, sp.y - 1), 0).rgb;
  vec3 d = texelFetch(origen, ivec2(sp.x - 1, sp.y), 0).rgb;
  vec3 e = texelFetch(origen, sp, 0).rgb;
  vec3 f = texelFetch(origen, ivec2(sp.x + 1, sp.y), 0).rgb;
  vec3 h = texelFetch(origen, ivec2(sp.x, sp.y + 1), 0).rgb;
  float mnG = min(min(b.g, d.g), min(f.g, h.g));
  float mxG = max(max(b.g, d.g), max(f.g, h.g));
  vec3 texel = e;
  if (max(mxG, e.g) - min(mnG, e.g) >= rampa.inverso.w) {
    vec3 mn4 = vec3(min(min(b.r, d.r), min(f.r, h.r)), mnG, min(min(b.b, d.b), min(f.b, h.b)));
    vec3 mx4 = vec3(max(max(b.r, d.r), max(f.r, h.r)), mxG, max(max(b.b, d.b), max(f.b, h.b)));
    // Black or white all around divides by 0. uam's products give 0 for 0 times infinity, NAK's (Switch 2) NaN: with the
    // bounds (under any other 8-bit value) both give 0.
    vec3 hitMin = min(mn4, e) * (1.0 / max(4.0 * mx4, 1.0 / 1024.0));
    vec3 hitMax = (1.0 - max(mx4, e)) * (1.0 / min(4.0 * mn4 - 4.0, -1.0 / 1024.0));
    vec3 lobe3 = max(-hitMin, hitMax);
    float lobe = max(-0.1875, min(max(max(lobe3.r, lobe3.g), lobe3.b), 0.0)) * rampa.inverso.z;
    float l4 = 4.0 * lobe + 1.0;
    float rcpL = uintBitsToFloat(0x7ef19fffu - floatBitsToUint(l4));
    rcpL = rcpL * (-rcpL * l4 + 2.0);
    texel = (lobe * (b + d + h + f) + e) * rcpL;
  }
#if RAMPA
  ivec3 idx = ivec3(clamp(texel, 0.0, 1.0) * 255.0 + 0.5);
  vec3 c = vec3(texelFetch(tabla, ivec2(idx.r, 0), 0).r,
                texelFetch(tabla, ivec2(idx.g, 0), 0).g,
                texelFetch(tabla, ivec2(idx.b, 0), 0).b);
#else
  vec3 c = texel;
#endif
#if GRADUACION
  float luma = dot(max(c, 0.0), vec3(0.2126, 0.7152, 0.0722));
  c = mix(vec3(luma), c, rampa.mezcla.x);
  if (rampa.efectos.z != 0.0) {
    float saturado = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    c = mix(vec3(luma), c, 1.0 + rampa.mezcla.y * (1.0 - clamp(saturado, 0.0, 1.0)));
    vec2 uv = gl_FragCoord.xy * rampa.inverso.xy;
    float v = rampa.efectos.x;
    c *= (1.0 - v * max(0.0, 1.0 - uv.y / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.y) / 0.42)) *
         (1.0 - v * max(0.0, 1.0 - uv.x / 0.42)) * (1.0 - v * max(0.0, 1.0 - (1.0 - uv.x) / 0.42));
    if ((uint(sp.y) % 3u) == 0u) {
      c *= 1.0 - rampa.efectos.y * 0.7;
    }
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
// Dynamic resolution / shrinking copy: a colour copy between two scales using hardware bilinear filtering (sampler 0
// is DkFilter_Linear + ClampToEdge), clamped to the source sub-rectangle texel centers so neighbours outside never bleed.
constexpr const char* kFsCopiaEstirada = R"(#version 460
layout(binding = 0) uniform sampler2D origen;
layout(std140, binding = 0) uniform Copia {
  vec4 uv_xform;  // (sx_scale, sy_scale, sx_bias, sy_bias) in normalized UV
  vec4 uv_clamp;  // (lo_u, lo_v, hi_u, hi_v) at source sub-rect texel centers
  vec4 escala;
} copia;
layout(location = 0) out vec4 color;
void main() {
  const vec2 uv = clamp(gl_FragCoord.xy * copia.uv_xform.xy + copia.uv_xform.zw, copia.uv_clamp.xy, copia.uv_clamp.zw);
  color = textureLod(origen, uv, 0.0) * copia.escala;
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

constexpr uint32_t kRampaExacta = 1, kRampaGraduacion = 2, kRampaFxaa = 4, kRampaNitidez = 8, kRampaTabla = 16;
constexpr uint32_t kBytesUboRampa = 5 * 16;  // mezcla, efectos, desplazamiento, inverso, paso_origen (the ramp is a texture)

}  // namespace

// ---- Construction

RenderDk::RenderDk(deko::BaseDeko3d& proveedor, rex::memory::Memory* memoria, const fh1::deko::PaqueteGlsl& paquete)
    : proveedor_(proveedor), paquete_(paquete), compilador_(proveedor.compilador()), memoria_(memoria) {
  // fh1_msaa is live: the menu's change reaches AplicarMsaaPedido through g_msaa_pedido.
  msaa_ = NormalizarMsaa(REXCVAR_GET(fh1_msaa));
  ms_usado_ = msaa_ > 0;
  g_msaa_pedido.store(msaa_, std::memory_order_relaxed);
  cuadros_ns_.reserve(2048);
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
  config.kb_comandos = 4096;
  config.kb_previos = 512;
  // 24 MB (was 16, 11.2 MB used in veinte39 with the p4 variants): the output-mask variants (fh1_dk_vs_salidas) are more code,
  // and the block is bump allocated. 8 MB of the process heap's ~67 MB of room at its top.
  config.mb_codigo = 24;
  config.mb_trozo_imagenes = 32;
  config.descriptores_imagen = 16384;
  config.descriptores_sampler = 1024;
  static_assert(kRanurasOclusion == kRanuras, "occlusion slot count must match kRanuras");
  static_assert((size_t(kRanuras) * kMarcasPorRanura + size_t(kRanurasOclusion) * kReportesOclusionPorRanura) * 16 <=
                    128u * 1024u,
                "GPU query block must fit timestamp marks and occlusion reports");
  config.kb_consultas = 128;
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
  barreras_por_imagen_ = REXCVAR_GET(fh1_dk_barreras_por_imagen);
  cache_fetch_sets_ = std::make_unique<CacheFetchSet[]>(kCacheFetchSets);
  RefrescarCalientes();
  descriptores_por_liberar_.resize(kRanuras);
  serie_por_ranura_.assign(config.descriptores_imagen, 0);
  ranuras_con_serie_.assign((config.descriptores_imagen + 63u) / 64u, 0);
  lecturas_.resize(kRanuras);
  marcas_.resize(kRanuras);
  chunk_page_head_.fill(UINT32_MAX);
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
#if defined(__SWITCH2__)
    const bool renombrar = false;  // that cache is the Switch 1's
#else
    const bool renombrar = true;
#endif
    if (renombrar && !std::filesystem::exists(RutaCache(), error) && std::filesystem::exists(antigua, error)) {
      std::filesystem::rename(antigua, RutaCache(), error);
      REXLOG_INFO("[deko3d] DKSH cache {} renamed to {}{}", antigua.filename().string(), RutaCache().filename().string(),
                  error ? " (failed: " + error.message() + ")" : "");
    }
  }
  for (const std::filesystem::path& ruta :
       {RutaCache(), antigua, rex::filesystem::GetExecutableFolder() / kCacheDelPc}) {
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
              "{}, gamma ramp {}; copy route: plain copies on the 3D engine (fh1_dk_copias_copyengine={}, "
              "fh1_dk_copias_3d={})",
              config.mb_subida, REXCVAR_GET(fh1_dk_compresion_color) ? "ON" : "off", rampa_gamma_ ? "ON" : "off",
              REXCVAR_GET(fh1_dk_copias_copyengine) ? "ON (experimental)" : "off", REXCVAR_GET(fh1_dk_copias_3d) ? "ON" : "off");
}

RenderDk::~RenderDk() {
  for (const auto& [entrada, _] : info_shaders_) {
    if (entrada && entrada->dk_info_dueno == this) {
      entrada->dk_info_dueno = nullptr;
      entrada->dk_info = nullptr;
    }
  }
  if (nucleo_.TrabajoAbierto()) {
    CerrarTrabajo();
  }
  nucleo_.EsperarGpu();
  GuardarCacheSiHaceFalta(true);
  if (guardando_.joinable()) {
    guardando_.join();
  }
  geometria_.Destruir();
  tex_slots_.clear();
  tex_free_slots_.clear();
  if (captura_cmdbuf_) {
    dkCmdBufDestroy(captura_cmdbuf_);
    captura_cmdbuf_ = nullptr;
  }
  if (lectura_sincrona_bloque_) {
    proveedor_.dispositivo().DestruirBloque(lectura_sincrona_bloque_);
    lectura_sincrona_bloque_ = nullptr;
    lectura_sincrona_cpu_ = nullptr;
    lectura_sincrona_gpu_ = 0;
    lectura_sincrona_bytes_ = 0;
  }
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
  // The same square for the stars, without the 25 outputs they do not use and without the points out of sight.
  const std::string estrellas = R"(#version 460
layout(points) in;
layout(triangle_strip, max_vertices = 4) out;
layout(binding = 2, std140) uniform Compartidas { uvec4 v[93]; } g;
layout(location = 0) in vec4 e0[];
layout(location = 0) out vec4 s0;
void main() {
  vec4 p = gl_in[0].gl_Position;
  if (!(p.w > 0.0 && p.z >= 0.0 && p.z <= p.w)) return;
  vec4 estado = uintBitsToFloat(g.v[82]);
  vec2 lado = estado.xy;
  if (estado.w > 0.0) lado = min(lado, vec2(estado.w));
  lado = max(lado, vec2(estado.z));
  vec2 medio = lado / uintBitsToFloat(g.v[83].xy) * p.w;
  if (any(greaterThan(abs(p.xy), vec2(p.w) + abs(medio)))) return;
  vec4 v = e0[0];
  s0 = v; gl_Position = vec4(p.x - medio.x, p.y + medio.y, p.zw); EmitVertex();
  s0 = v; gl_Position = vec4(p.x + medio.x, p.y + medio.y, p.zw); EmitVertex();
  s0 = v; gl_Position = vec4(p.x - medio.x, p.y - medio.y, p.zw); EmitVertex();
  s0 = v; gl_Position = vec4(p.x + medio.x, p.y - medio.y, p.zw); EmitVertex();
  EndPrimitive();
}
)";
  const deko::Compilador::Resultado e = compilador_.CompilarGeometria(estrellas);
  gs_estrellas_valido_ = e.ok && nucleo_.CargarShader(gs_estrellas_, e.dksh, "star geometry shader");
  if (!gs_estrellas_valido_) {
    REXLOG_WARN("[deko3d] the star geometry shader does not compile, the general one is used: {}", e.log);
  }
}

// ---- Frames and work slots

void RenderDk::AsegurarTrabajo() {
  if (nucleo_.TrabajoAbierto()) {
    return;
  }
  if (!primer_trabajo_cuadro_ns_) {
    primer_trabajo_cuadro_ns_ = deko::AhoraNs();
  }
  nucleo_.EmpezarTrabajo(++trabajo_);
  // The descriptors freed the last time this slot was recorded: its fence has just been waited for. The same for
  // the read-backs recorded then, if Presentar has not written them yet.
  auto& libres = descriptores_por_liberar_[trabajo_ % kRanuras];
  for (uint32_t r : libres) {
    FijarSerieRanura(r, 0);
  }
  descriptores_libres_.insert(descriptores_libres_.end(), libres.begin(), libres.end());
  libres.clear();
  EscribirLecturas(uint32_t(trabajo_ % kRanuras));
  lecturas_[trabajo_ % kRanuras].trabajo = trabajo_;
  LeerMarcasGpu(uint32_t(trabajo_ % kRanuras));
  LeerOclusionesGpu(uint32_t(trabajo_ % kRanuras));
  oclusion_trabajo_[trabajo_ % kRanuras] = trabajo_;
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
  const uint32_t ranura_inicio = uint32_t(trabajo_ % kRanuras);
  const int32_t cada_marcas = REXCVAR_GET(fh1_dk_marcas_gpu_cada);
  marcas_detalladas_[ranura_inicio] =
      perfilando_ || progreso_bloque_ || (cada_marcas == 1) ||
      (cada_marcas > 1 && (trabajo_ % uint64_t(cada_marcas) == 0));
  marcas_[ranura_inicio].clear();
  dibujos_trabajo_ = 0;
  dibujos_desde_envio_ = 0;
  primer_envio_parcial_pendiente_ = true;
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
  n_copias_cadena_ = 0;
  peligros_.AlBarrera();
  // What an earlier submission sampled or wrote (the previous output pass, the presenter's paint of the same image)
  // is done before this one's draws; the caches forget what the CPU rewrote in this slot's memory.
  dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
  MarcarPaso(cmd, 4);
  dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Disable);
  tiled_cache_activo_ = false;
  pase_admite_tiled_cache_ = false;
  tiled_cache_w_ = 0;
  tiled_cache_h_ = 0;
  MarcarPaso(cmd, 5);
  nucleo_.BindDescriptores();
  OlvidarEstado();
  if (progreso_bloque_) {
    MarcarProgreso(cmd, 'W');  // the pre-list and the barrier above are done
  }
  if (oclusion_.Abierta()) {
    AbrirTramoOclusion();  // resume a cross-slot occlusion query after the barrier and tiled-cache disable
  }
}

void RenderDk::CerrarTrabajo() {
  if (!nucleo_.TrabajoAbierto()) {
    return;
  }
  EmitirCieloPendiente();  // the deferred sky belongs to this work's pass
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  if (oclusion_.TramoAbierto()) {
    CerrarTramoOclusion(false);  // split cross-slot occlusion query cleanly before unbinding/submitting
  }
  EmitirLecturasDiferidas(0);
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
  const uint32_t ranura = uint32_t(trabajo_ % kRanuras);
  std::vector<uint8_t>& m = marcas_[ranura];
  if (!marcas_detalladas_[ranura]) {
    // Non-detailed works emit only coarse timestamps (start, partial-submit gap begin/end, end)
    // to avoid Deko3d's per-timestamp Maxwell TiledCacheFlush mid-pass.
    const bool es_inicio = m.empty();
    const bool es_hueco = (categoria == kGpuHuecoEntreTrabajos);
    const bool cierra_hueco = (!m.empty() && m.back() == kGpuHuecoEntreTrabajos);
    const bool es_fin = (categoria == kGpuFin);
    if (!es_inicio && !es_hueco && !cierra_hueco && !es_fin) {
      return;
    }
  }
  // The same category goes on; past the limit the last segment absorbs the rest (the end always fits).
  // The last marks are kept for the end of the frame (SMAA, the output pass, the work's end).
  // kGpuHuecoEntreTrabajos keeps 1 extra slot beyond normal categories (7 vs 6) so the immediately
  // following EmpezarPase mark is guaranteed to fit and close the gap interval.
  const size_t reserva = (categoria == kGpuFin || categoria == kGpuSmaa || categoria == kGpuOtros)
                             ? 0
                             : (categoria == kGpuHuecoEntreTrabajos ? 7 : 6);
  if (categoria != kGpuFin && ((!m.empty() && m.back() == categoria) || m.size() + 2 + reserva > kMarcasPorRanura)) {
    return;
  }
  dkCmdBufReportCounter(nucleo_.comandos(), DkCounter_Timestamp,
                        nucleo_.ConsultasGpu() + (ranura * kMarcasPorRanura + m.size()) * 16);
  m.push_back(uint8_t(categoria));
}

void RenderDk::LeerMarcasGpu(uint32_t ranura) {
  std::vector<uint8_t>& m = marcas_[ranura];
  if (m.size() < 2 || m.back() != kGpuFin) {
    m.clear();
    return;
  }
  const bool detallada = marcas_detalladas_[ranura];
  const uint8_t* const base = nucleo_.ConsultasCpu() + size_t(ranura) * kMarcasPorRanura * 16;
  auto marca = [&](size_t i) {
    uint64_t t = 0;
    std::memcpy(&t, base + i * 16 + 8, sizeof(t));
    return t;
  };
  uint64_t previa = marca(0);
  const uint64_t inicio = previa;
  uint64_t activo_ticks = 0;
  for (size_t i = 1; i < m.size(); ++i) {
    const uint64_t t = marca(i);
    if (t >= previa && m[i - 1] < kGpuCategorias) {
      const uint64_t dt = t - previa;
      const double ns = double(dt) * deko::kNsPorUnidadGpu;
      if (m[i - 1] == kGpuHuecoEntreTrabajos) {
        // Intra-work GPU idle gap between partial submissions: ignore > 100 ms pauses (same rule as inter-work gaps)
        // and do not bill idle starvation time to gpu_ns_ or the preceding pass/copy category.
        if (ns < 100e6) {
          gpu_categorias_ns_[kGpuHuecoEntreTrabajos] += uint64_t(ns);
        }
      } else {
        if (detallada) {
          gpu_categorias_ns_[m[i - 1]] += uint64_t(ns);
        }
        activo_ticks += dt;
      }
    }
    previa = t;
  }
  if (activo_ticks > 0) {
    gpu_ns_ += uint64_t(double(activo_ticks) * deko::kNsPorUnidadGpu);
    ++gpu_trabajos_;
    if (detallada) {
      ++gpu_trabajos_detallados_;
    }
  } else if (previa > inicio) {
    ++gpu_trabajos_;
    if (detallada) {
      ++gpu_trabajos_detallados_;
    }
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

namespace {
constexpr size_t kOffsetConsultasOclusion = size_t(kRanuras) * kMarcasPorRanura * 16;
}  // namespace

void RenderDk::AbrirTramoOclusion() {
  if (!nucleo_.TrabajoAbierto() || !oclusion_.Abierta() || oclusion_.TramoAbierto()) {
    return;
  }
  const uint32_t ranura = uint32_t(trabajo_ % kRanuras);
  uint32_t idx_inicio = 0;
  if (!oclusion_.AbrirTramo(ranura, idx_inicio)) {
    return;
  }
  const DkGpuAddr addr = nucleo_.ConsultasGpu() + kOffsetConsultasOclusion +
                         (size_t(ranura) * kReportesOclusionPorRanura + idx_inicio) * 16;
  dkCmdBufReportCounter(nucleo_.comandos(), DkCounter_SamplesPassed, addr);
}

void RenderDk::CerrarTramoOclusion(bool es_final) {
  uint32_t idx_fin = 0;
  if (oclusion_.CerrarTramo(es_final, idx_fin) && nucleo_.TrabajoAbierto()) {
    const uint32_t ranura = uint32_t(trabajo_ % kRanuras);
    const DkGpuAddr addr = nucleo_.ConsultasGpu() + kOffsetConsultasOclusion +
                           (size_t(ranura) * kReportesOclusionPorRanura + idx_fin) * 16;
    dkCmdBufReportCounter(nucleo_.comandos(), DkCounter_SamplesPassed, addr);
  }
}

void RenderDk::EmpezarOclusion(uint32_t base) {
  AsegurarTrabajo();
  EmitirCieloPendiente();       // deferred sky must land before this query's begin counter
  DesactivarTiledCache(true);   // flush and keep tiled cache disabled while occlusion queries run
  if (oclusion_.Abierta()) {
    CerrarTramoOclusion(true);  // defensive: close any unclosed previous query
  }
  oclusion_.IniciarConsulta(base);
  AbrirTramoOclusion();
}

bool RenderDk::TerminarOclusion(uint32_t base, uint64_t& muestras) {
  if (oclusion_.Abierta() && oclusion_.BaseAbierta() == base) {
    CerrarTramoOclusion(true);
  }
  return oclusion_.ConsultarResultado(base, muestras);
}

void RenderDk::LeerOclusionesGpu(uint32_t ranura) {
  const uint8_t* const base =
      nucleo_.ConsultasCpu() + kOffsetConsultasOclusion + size_t(ranura) * kReportesOclusionPorRanura * 16;
  oclusion_.LeerRanura(ranura, base);
}

void RenderDk::LeerOclusionesTerminadas() {
  std::array<uint32_t, kRanuras> orden;
  for (uint32_t ranura = 0; ranura < kRanuras; ++ranura) {
    orden[ranura] = ranura;
  }
  std::sort(orden.begin(), orden.end(),
            [this](uint32_t a, uint32_t b) { return oclusion_trabajo_[a] < oclusion_trabajo_[b]; });
  for (const uint32_t ranura : orden) {
    if (!oclusion_.TienePendientesEnRanura(ranura)) {
      continue;
    }
    const uint64_t t = oclusion_trabajo_[ranura];
    if ((nucleo_.TrabajoAbierto() && t == trabajo_) || !nucleo_.TrabajoTerminado(t)) {
      break;  // oldest first: preserve chronological order for cross-slot queries
    }
    LeerOclusionesGpu(ranura);
  }
}

bool RenderDk::CambiarDeRanura() {
  ++cambios_ranura_;
  CerrarTrabajo();
  AsegurarTrabajo();
  return true;
}

void RenderDk::CortarTrabajoSiToca() {
  static const int32_t cada = REXCVAR_GET(fh1_dk_dibujos_por_trabajo);
  if (cada > 0 && nucleo_.TrabajoAbierto() && !oclusion_.Abierta() && ++dibujos_trabajo_ > uint32_t(cada)) {
    CambiarDeRanura();
    dibujos_trabajo_ = 1;
  }
}

// fh1_dk_envio_parcial: the GPU gets what is recorded so far (its pre-list first) while the rest of the work is still being
// recorded. The upload ring, the fence and the marks stay the work's; the next list starts as a work does, minus the
// slot's rewinding (InicioDeTrabajo's barrier, the descriptors, the forgotten state).
void RenderDk::EnviarParcialSiToca(bool cambio_pase) {
  static const int32_t cada = REXCVAR_GET(fh1_dk_envio_parcial);
  static const int32_t primero = REXCVAR_GET(fh1_dk_envio_parcial_primero);
  if (cada <= 0 || !nucleo_.TrabajoAbierto() || oclusion_.Abierta()) {
    return;
  }
  const uint32_t cont = ++dibujos_desde_envio_;
  // Splitting mid-pass injects a heavy Fragments+Image+Shader+Descriptors barrier,
  // forgets all bound state/targets, and leaves the GPU starved inside the pass
  // (+9 ms phantom pass time in Latest 43). On the first kick of a work, kick early
  // at the first pass boundary once fh1_dk_envio_parcial_primero draws are recorded
  // so shadows/depth reach the GPU right away; subsequent kicks use fh1_dk_envio_parcial.
  if (!DebeEnviarParcial(cont, cambio_pase, uint32_t(cada), uint32_t(std::max(primero, 0)),
                         primer_envio_parcial_pendiente_)) {
    return;
  }
  primer_envio_parcial_pendiente_ = false;
  dibujos_desde_envio_ = 0;
  EmitirCieloPendiente();  // the deferred sky belongs to the pass in progress: in this list
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  if (transferencia_sin_barrera_) {
    BarreraTransferencia();
    transferencia_sin_barrera_ = false;
  }
  // Close the preceding GPU category before submitting the partial command list so any GPU idle wait
  // for the next partial list is measured as kGpuHuecoEntreTrabajos instead of inflating kGpuCopias
  // and gpu_ns_. OlvidarEstado() forces EmpezarPase() on the immediately following draw, which re-opens
  // the next pass's category mark.
  MarcarGpu(kGpuHuecoEntreTrabajos);
  nucleo_.EnviarParcial();
  ++envios_parciales_;
  DkCmdBuf cmd = nucleo_.comandos();
  dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors);
  if (!marcas_detalladas_[trabajo_ % kRanuras]) {
    // Close the partial-submit idle gap right after the barrier so no timestamp lands mid-pass.
    MarcarGpu(kGpuOtros);
  }
  nucleo_.BindDescriptores();
  trabajo_3d_sin_barrera_ = true;
  rop_sin_barrera_ = false;
  copia3d_pendiente_ = false;
  n_copias_cadena_ = 0;
  peligros_.AlBarrera();
  tiled_cache_w_ = 0;
  tiled_cache_h_ = 0;
  if (ms_usado_) {
    ms_actual_ = 0xFF;
  }
  OlvidarEstado();
}

void RenderDk::OlvidarEstado() {
  // Port 706 (renut_reset_bound_in_place): reset only tag/validity fields (~96 B) instead of
  // zero-constructing and copying the entire ~1.1 KB Grabado struct on every resolve/clear/pass.
  g_.valido = false;
  g_.vtx_mascara = 0;
  g_.pase_valido = false;
  g_.pase_ancho = 0;
  g_.pase_alto = 0;
  g_.pase_serie = 0;
  for (uint64_t& k : g_.pase) k = 0;
  g_.vs = nullptr;
  g_.ps = nullptr;
  g_.gs = nullptr;
  g_.entrada = nullptr;
  g_.n_texturas = 0;
  g_.n_texturas_vs = 0;
  g_.ubo[0] = 0;
  g_.ubo[1] = 0;
  g_.ubo[2] = 0;
  g_.ubo_compartidas_fs = 0;
  g_.ubo_compartidas_gs = 0;
  g_.ventana_base = 0;
  g_.idx_dir = 0;
  g_.idx_fmt = UINT32_MAX;
  g_.viewport_pase_serie = UINT64_MAX;
  g_.texturas_ps_version = 0;
  g_.raw_estado_fijo = UINT64_MAX;
  g_.sesgo_valido = false;
  pase_alto_cubierto_ = 0;
  estado_sucio_pendiente_ = kEstadoSucioTodo;
  rt_cache_valido_ = false;
  constantes_trabajo_ = UINT64_MAX;
  compartidas_trabajo_ = UINT64_MAX;
  // vinte68: every bind since the last copy call is unknown now (its fixed copy state may no longer hold).
  ++copia_epoca_;
}

void RenderDk::OlvidarTrasBorrado() {
  // Clears only call BindRenderTarget(s), SetScissors, and ClearColor/ClearDepthStencil.
  // Preserve shaders, fixed state (except scissor), vertex/index buffers, textures, UBOs,
  // SSBO 15, and constant/shared upload blocks.
  g_.pase_valido = false;
  g_.pase_ancho = 0;
  g_.pase_alto = 0;
  g_.pase_serie = 0;
  for (uint64_t& k : g_.pase) k = 0;
  g_.tijera = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
  pase_alto_cubierto_ = 0;
  rt_cache_valido_ = false;
  estado_sucio_pendiente_ |= kEstadoSucioDestinos;
  ++copia_epoca_;
}

void RenderDk::OlvidarTrasCopia3D(bool con_tex1) {
  // Copiar3D / CopiarCarasCubo3D bind render target(s), viewport, viewport swizzle (PositiveY),
  // scissor, rasterizer/color/colorWrite/depthStencil, vtxAttrib/vtxBuffer(null), VS/FS shaders,
  // FS UBO slot 0 (unused by Dibujar, which binds VS:0, FS:1, VS/FS/GS:2, FS:3), and FS texture
  // slot 0 (plus slot 1 when con_tex1).
  // Preserve g_.vtx_mascara, g_.idx_dir/fmt, g_.ubo[*], g_.ubo_compartidas_fs/gs, g_.ventana_base,
  // g_.n_texturas_vs, g_.mezcla_constante, g_.stencil, g_.reinicio, g_.sesgo*, and upload blocks.
  g_.pase_valido = false;
  g_.pase_ancho = 0;
  g_.pase_alto = 0;
  g_.pase_serie = 0;
  for (uint64_t& k : g_.pase) k = 0;
  g_.vs = nullptr;
  g_.ps = nullptr;
  g_.gs = nullptr;
  g_.entrada = nullptr;
  g_.vs_inputs_atributos = ~0u;
  g_.raw_raster = UINT32_MAX;
  std::memset(&g_.raster, 0xFF, sizeof(g_.raster));
  g_.raw_color_mask = UINT32_MAX;
  std::memset(&g_.color, 0xFF, sizeof(g_.color));
  std::memset(&g_.mascaras, 0xFF, sizeof(g_.mascaras));
  g_.raw_ds_flags = UINT32_MAX;
  g_.raw_ds_ctrl = UINT32_MAX;
  g_.raw_estado_fijo = UINT64_MAX;
  std::memset(&g_.profundidad, 0xFF, sizeof(g_.profundidad));
  const uint32_t vp_nan_bits = 0xFFFFFFFFu;
  std::memcpy(&g_.raw_viewport[0], &vp_nan_bits, sizeof(vp_nan_bits));
  std::memcpy(&g_.viewport[0], &vp_nan_bits, sizeof(vp_nan_bits));
  g_.viewport_pase_serie = UINT64_MAX;
  g_.volteado = false;  // Copiar3D / CopiarCarasCubo3D bind PositiveY swizzle
  g_.tijera = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
  g_.texturas[0] = UINT32_MAX;
  if (con_tex1) {
    g_.texturas[1] = UINT32_MAX;
  }
  g_.texturas_ps_version = 0;
  pase_alto_cubierto_ = 0;
  rt_cache_valido_ = false;
  estado_sucio_pendiente_ |= kEstadoSucioDestinos;
  ++copia_epoca_;
}

namespace {

// vinte68: the fixed state both 3D copy paths bind per call, built once instead of per call. Copiar3D's depth
// variant differs only in the colour masks and depth test/write; CopiarCarasCubo3D is the plain colour set.
struct EstadoCopiaFijo {
  DkRasterizerState rs{};
  DkColorState cs{};
  DkColorWriteState cws_color{};
  DkColorWriteState cws_sin_color{};
  DkDepthStencilState ds_color{};
  DkDepthStencilState ds_profundidad{};
  EstadoCopiaFijo() {
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    dkColorStateDefaults(&cs);
    dkColorWriteStateDefaults(&cws_color);
    dkColorWriteStateDefaults(&cws_sin_color);
    cws_sin_color.masks = 0;
    dkDepthStencilStateDefaults(&ds_color);
    ds_color.depthTestEnable = false;
    ds_color.depthWriteEnable = false;
    dkDepthStencilStateDefaults(&ds_profundidad);
    ds_profundidad.depthTestEnable = true;
    ds_profundidad.depthWriteEnable = true;
    ds_profundidad.depthCompareOp = DkCompareOp_Always;
    ds_profundidad.stencilTestEnable = false;
  }
};
const EstadoCopiaFijo& EstadoCopia() {
  static const EstadoCopiaFijo estado;
  return estado;
}

}  // namespace
void RenderDk::DesactivarTiledCache(bool flush) {
  if (!tiled_cache_activo_) {
    return;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  if (flush) {
    dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Flush);
  }
  dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Disable);
  tiled_cache_activo_ = false;
}

void RenderDk::ActivarTiledCache() {
  if (!pase_admite_tiled_cache_ || tiled_cache_activo_ || perfilando_ || oclusion_.Abierta()) {
    return;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  if (pase_tile_w_ != tiled_cache_w_ || pase_tile_h_ != tiled_cache_h_) {
    dkCmdBufSetTileSize(cmd, pase_tile_w_, pase_tile_h_);
    tiled_cache_w_ = pase_tile_w_;
    tiled_cache_h_ = pase_tile_h_;
  }
  dkCmdBufTiledCacheOp(cmd, DkTiledCacheOp_Enable);
  tiled_cache_activo_ = true;
  ++pases_tiled_cache_;
}

void RenderDk::ActivarTiledCacheSiToca(const std::array<ImagenDk*, 5>& imagenes, uint32_t n_colores, uint32_t ancho,
                                       uint32_t alto) {
  pase_admite_tiled_cache_ = false;
  // Only enable Maxwell tiled caching on large multi-draw passes (main scene down to 50% DR 640x360 and 1024x1024
  // shadows); tiny 160x720 mip-gen and 320x720 reflection passes pay binning+flush overhead with negligible reuse.
  if (!REXCVAR_GET(fh1_dk_tiled_cache) || perfilando_ || !imagenes[4] || ancho < 512 || alto < 320) {
    return;
  }
  if (n_colores == 0 && !REXCVAR_GET(fh1_dk_tiled_cache_sombras)) {
    return;
  }
  uint32_t bpp = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    if (const ImagenDk* c = imagenes[i]) {
      const uint32_t b = (c->formato == DkImageFormat_RGBA16_Float || c->formato == DkImageFormat_RG32_Float) ? 8u : 4u;
      bpp += b * std::max(c->muestras, 1u);
    }
  }
  bpp += 4u * std::max(imagenes[4]->muestras, 1u);
  TamanoTeselaTiledCache(bpp, REXCVAR_GET(fh1_dk_tiled_cache_tamano), pase_tile_w_, pase_tile_h_);
  pase_admite_tiled_cache_ = true;
  const int32_t min_dibujos = hot_.tiled_cache_min_dibujos;
  if (min_dibujos <= 1) {
    ActivarTiledCache();
  }
}

void RenderDk::EmitirBarreraFragmentos() {
  DesactivarTiledCache(true);
  dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Fragments,
                  DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
  ++barreras_fragmentos_;
  rop_sin_barrera_ = false;
  copia3d_pendiente_ = false;
  invalidar_zcull_ = false;
  n_copias_cadena_ = 0;
  peligros_.AlBarrera();
}

void RenderDk::RegistrarLecturasPeligros(const DkResHandle* handles, uint32_t n) {
  if (!barreras_por_imagen_ || !n || peligros_.Desbordado()) {
    return;
  }
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t ranura = handles[i] & 0xFFFFFu;
    if (const uint64_t s = SerieDeRanura(ranura)) {
      peligros_.RegistrarLectura(s);
    }
  }
}

void RenderDk::BarreraTransferencia() {
  DesactivarTiledCache(true);
  dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full,
                  DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
  ++barreras_;
  invalidar_zcull_ = false;
  rop_sin_barrera_ = false;
  copia3d_pendiente_ = false;
  n_copias_cadena_ = 0;
  peligros_.AlBarrera();
}

void RenderDk::AntesDeTransferir() {
  DesactivarTiledCache(true);
  if (trabajo_3d_sin_barrera_) {
    BarreraTransferencia();  // the draws that wrote the source, and the ones that sampled the destination
    trabajo_3d_sin_barrera_ = false;
  }
  transferencia_sin_barrera_ = true;
}

void RenderDk::AntesDe3D(const uint64_t* destinos_escritos, uint32_t n_destinos, const DkResHandle* lecturas_ps,
                         uint32_t n_lecturas_ps, const DkResHandle* lecturas_vs, uint32_t n_lecturas_vs) {
  if (transferencia_sin_barrera_) {
    // The transfer is done and the texture caches forget the old texels (and ZCULL, if a depth changed).
    BarreraTransferencia();
    transferencia_sin_barrera_ = false;
  } else if (barreras_por_imagen_) {
    bool peligro = peligros_.Desbordado();
    if (!peligro && n_destinos && peligros_.TieneLecturasOCopias()) {
      peligro = peligros_.RequiereBarreraPase(destinos_escritos, n_destinos);
    }
    if (!peligro && peligros_.TieneEscrituras()) {
      for (uint32_t i = 0; i < n_lecturas_ps; ++i) {
        const uint32_t ranura = lecturas_ps[i] & 0xFFFFFu;
        if (const uint64_t s = SerieDeRanura(ranura); s && peligros_.RequiereBarreraLectura(s)) {
          peligro = true;
          break;
        }
      }
      if (!peligro) {
        for (uint32_t i = 0; i < n_lecturas_vs; ++i) {
          const uint32_t ranura = lecturas_vs[i] & 0xFFFFFu;
          if (const uint64_t s = SerieDeRanura(ranura); s && peligros_.RequiereBarreraLectura(s)) {
            peligro = true;
            break;
          }
        }
      }
    }
    if (peligro) {
      EmitirBarreraFragmentos();
    } else {
      if (copia3d_pendiente_) {
        ++barreras_evitadas_;
        copia3d_pendiente_ = false;
      }
      if (invalidar_zcull_) {
        DesactivarTiledCache(true);
        dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_None, DkInvalidateFlags_Zcull);
        invalidar_zcull_ = false;
      }
    }
  } else if (copia3d_pendiente_) {
    // Legacy global barrier path (fh1_dk_barreras_por_imagen = false).
    EmitirBarreraFragmentos();
  } else if (invalidar_zcull_) {
    DesactivarTiledCache(true);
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
                        uint32_t ranura_estencil, uint32_t ancho_destino, uint32_t alto_destino) {
  const bool z = destino.profundidad;
  const bool ms = origen.muestras > 1;  // fh1_msaa: a multisampled source is read by the sampler2DMS shaders
  if (!vs_salida_valido_ || !(fs || (z ? fs_copia_profundidad_valido_ : fs_copia_color_valido_)) ||
      (ms && (fs || !fs_copia_ms_valido_))) {
    return false;
  }
  const uint32_t ancho_d = ancho_destino ? ancho_destino : ancho;
  const uint32_t alto_d = alto_destino ? alto_destino : alto;
  const bool redimensionada = ancho_d != ancho || alto_d != alto;
  // Dynamic resolution & shrinking resolves: a copy at one scale with matching dimensions is texel-for-texel;
  // between two scales or with different source/dest dimensions, a colour copy is bilinear-stretched on the 3D
  // engine (kFsCopiaEstirada), avoiding 2D-engine DkBarrier_Full stalls.
  const bool estirada = destino.escala != origen.escala || redimensionada;
  if (estirada && (z || ms || fs || !fs_copia_estirada_valido_)) {
    Avisar(64, "a copy between two scales that cannot be stretched (depth, multisampled, decoded or no shader): refused");
    return false;
  }
  const uint32_t dx_h = destino.H(dx), dy_h = destino.H(dy);
  const uint32_t ancho_h = destino.H(dx + ancho_d) - dx_h, alto_h = destino.H(dy + alto_d) - dy_h;
  const uint32_t sx_h = origen.H(x0), sy_h = origen.H(y0);
  const uint32_t sw_h = origen.H(x0 + ancho) - sx_h, sh_h = origen.H(y0 + alto) - sy_h;
  if (!ancho_h || !alto_h || (estirada && (!sw_h || !sh_h))) {
    return false;
  }
  // fh1_nativo_omitir_resueltas_repetidas: the guest asked for this same copy again and neither image has been written
  // since the last one made it: the destination already holds those texels, so nothing is emitted. Only the plain
  // copies (a stencil decode reads another texture, a multisampled source another sample, and a resized copy differs in dest size).
  if (!fs && !ms && !redimensionada &&
      CopiaRepetida(origen, destino, uint32_t(x0), uint32_t(y0), uint32_t(ancho), uint32_t(alto), dx, dy, escala,
                    false)) {
    return true;  // the record stays: the next identical one is a repeat too
  }
  // fh1_dk_copias_copyengine (opt-in, off by default): only an uncompressed, non-aliasing, same-format 1:1 colour
  // copy whose physical source and destination rectangles are nonzero, equal and inside both images may go through
  // the copy engine. dkCmdBufCopyImage does not check bounds, convert formats or decode compressed kinds (reNut's
  // Plume wrapper near plume_deko3d_commands.cpp:1964 clamps the same way), so anything else stays on the 3D path.
  // Depth/stencil, MSAA, bias, custom shaders, stretch, resize and active occlusion never take this path.
  static const bool copias_copyengine = REXCVAR_GET(fh1_dk_copias_copyengine);
  bool copia_motor = false;
  DkImageRect recto_origen{};
  DkImageRect recto_destino{};
  if (copias_copyengine && !z && !fs && !ms && !redimensionada && !estirada && escala == 1.0f && ancho_d == ancho &&
      alto_d == alto && origen.formato == destino.formato && origen.muestras == 1 && destino.muestras == 1 &&
      !origen.comprimido && !destino.comprimido && origen.tipo == DkImageType_2D && destino.tipo == DkImageType_2D &&
      origen.capas == 1 && destino.capas == 1 && origen.niveles == 1 && destino.niveles == 1 &&
      !oclusion_.TramoAbierto()) {
    const bool misma_imagen = origen.serie == destino.serie;
    const bool solapa_memoria = origen.memoria.bloque && destino.memoria.bloque &&
                                origen.memoria.bloque == destino.memoria.bloque &&
                                origen.memoria.offset < destino.memoria.offset + destino.memoria.bytes &&
                                destino.memoria.offset < origen.memoria.offset + origen.memoria.bytes;
    if (!misma_imagen && !solapa_memoria) {
      recto_origen = {origen.H(x0), origen.H(y0), 0, origen.H(x0 + ancho) - origen.H(x0),
                      origen.H(y0 + alto) - origen.H(y0), 1};
      recto_destino = {destino.H(dx), destino.H(dy), 0, destino.H(dx + ancho_d) - destino.H(dx),
                       destino.H(dy + alto_d) - destino.H(dy), 1};
      const auto dentro = [](const ImagenDk& im, const DkImageRect& r) {
        return r.width > 0 && r.height > 0 && r.x < im.ancho_h && r.y < im.alto_h &&
               uint64_t(r.x) + r.width <= im.ancho_h && uint64_t(r.y) + r.height <= im.alto_h;
      };
      copia_motor = recto_origen.width == recto_destino.width && recto_origen.height == recto_destino.height &&
                    dentro(origen, recto_origen) && dentro(destino, recto_destino);
    }
  }
  AsegurarTrabajo();
  EmitirCieloPendiente();  // the copy binds other targets
  if (!lecturas_diferidas_.empty()) {
    EmitirLecturasDiferidas(destino.serie);
  }
  // fh1_dk_copias_copyengine: a plain 1:1 same-format copy through the copy engine instead of a
  // fullscreen-triangle draw. Same bookkeeping as the 3D path below (pending reads flushed above, transfer barrier,
  // progress marks, write stamp and repeated-copy record); the census/profile tail is duplicated so the copy profile
  // stays comparable with the cvar off.
  if (copia_motor) {
    DkCmdBuf cmd2 = nucleo_.comandos();
    const DkImageView origen_vista = VistaCompleta(origen.imagen);
    const DkImageView destino_vista = VistaCompleta(destino.imagen);
    const bool marcar_copia2 = perfilando_ && perfil_marcas_.size() < kMarcasPerfil;
    const DkGpuAddr marca_copia2 = perfil_gpu_ + DkGpuAddr(perfil_marcas_.size()) * 32;
    if (marcar_copia2) {
      dkCmdBufBarrier(cmd2, DkBarrier_Full, 0);
      dkCmdBufReportCounter(cmd2, DkCounter_Timestamp, marca_copia2);
    }
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    DkImageRect a = recto_origen;
    DkImageRect b = recto_destino;
    dkCmdBufCopyImage(cmd2, &origen_vista, &a, &destino_vista, &b, 0);
    MarcarTransferencia(2, &origen, &destino, ancho_d, alto_d);
    if (marcar_copia2) {
      dkCmdBufReportCounter(cmd2, DkCounter_Timestamp, marca_copia2 + 16);
      uint32_t escala_bits = 0;
      std::memcpy(&escala_bits, &escala, sizeof(escala_bits));
      MarcaPerfil m{};
      m.categoria = kGpuCopias;
      m.ancho = ancho_d;
      m.alto = alto_d;
      m.tex_ancho = origen.ancho;
      m.tex_alto = origen.alto;
      m.tex_formato = origen.muestras;
      m.tex_sampler = escala_bits;
      m.texturas = z ? 1 : 0;
      m.copia = 2;  // experimental copy-engine transfer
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
    ++copias_motor_;
    pixeles_copias_motor_ += uint64_t(ancho_d) * alto_d;
    {
      const uint64_t forma = (1ull << 63) | (uint64_t(z) << 62) | (uint64_t(std::min(origen.muestras, 3u)) << 60) |
                             (uint64_t(ancho_d & 0xFFF) << 36) | (uint64_t(alto_d & 0xFFF) << 24) |
                             (uint64_t(origen.ancho & 0xFFF) << 12) | uint64_t(origen.alto & 0xFFF);
      uint32_t idx = 0;
      for (; idx < censo_copias_n_; ++idx) {
        if (censo_copias_forma_[idx] == forma) {
          ++censo_copias_veces_[idx];
          break;
        }
      }
      if (idx == censo_copias_n_ && censo_copias_n_ < kMaxFormasCopia) {
        censo_copias_forma_[censo_copias_n_] = forma;
        censo_copias_veces_[censo_copias_n_] = 1;
        ++censo_copias_n_;
      }
    }
    Escribio(destino);
    CopiaRepetida(origen, destino, uint32_t(x0), uint32_t(y0), uint32_t(ancho), uint32_t(alto), dx, dy, escala,
                  true);
    OlvidarEstado();
    return true;
  }
  const deko::Subida ubo = Reservar(256, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const int32_t desplazamiento[4] = {int32_t(sx_h) - int32_t(dx_h), int32_t(sy_h) - int32_t(dy_h), 0, 0};
  const float escalas[4] = {escala, escala, escala, escala};
  if (estirada) {
    const float inv_w = 1.0f / float(std::max(origen.ancho_h, 1u));
    const float inv_h = 1.0f / float(std::max(origen.alto_h, 1u));
    const float rx = float(sw_h) / float(std::max(ancho_h, 1u));
    const float ry = float(sh_h) / float(std::max(alto_h, 1u));
    const float params[8] = {
        rx * inv_w,
        ry * inv_h,
        (float(sx_h) - float(dx_h) * rx) * inv_w,
        (float(sy_h) - float(dy_h) * ry) * inv_h,
        (float(sx_h) + 0.5f) * inv_w,
        (float(sy_h) + 0.5f) * inv_h,
        (float(sx_h + sw_h) - 0.5f) * inv_w,
        (float(sy_h + sh_h) - 0.5f) * inv_h,
    };
    std::memcpy(ubo.cpu, params, sizeof(params));
    std::memcpy(static_cast<uint8_t*>(ubo.cpu) + sizeof(params), escalas, sizeof(escalas));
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
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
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
  }
  static const bool copias_sin_barrera = REXCVAR_GET(fh1_dk_copias_sin_barrera);
  if (barreras_por_imagen_) {
    const bool peligro =
        peligros_.RequiereBarreraCopia(origen.serie, destino.serie, dx, dy, ancho_d, alto_d, copias_sin_barrera);
    if (peligro) {
      EmitirBarreraFragmentos();
    } else {
      if (rop_sin_barrera_ || copia3d_pendiente_) {
        ++barreras_evitadas_;
      }
      if (invalidar_zcull_ && z) {
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Zcull);
        invalidar_zcull_ = false;
      }
    }
    peligros_.RegistrarCopia(origen.serie, destino.serie, dx, dy, ancho_d, alto_d);
  } else {
    // Legacy global barrier path (fh1_dk_barreras_por_imagen = false).
    if (!copia3d_pendiente_) {
      n_copias_cadena_ = 0;
    }
    bool peligro = rop_sin_barrera_ || (copia3d_pendiente_ && !copias_sin_barrera);
    if (copia3d_pendiente_ && !peligro) {
      peligro = n_copias_cadena_ + 2 > copias_cadena_.size();
      for (uint32_t i = 0; i < n_copias_cadena_ && !peligro; i += 2) {
        const auto& r = rects_cadena_[i / 2];
        const bool mismo_destino = copias_cadena_[i + 1] == &destino;
        const bool se_cruzan = dx < r[0] + r[2] && r[0] < dx + ancho_d && dy < r[1] + r[3] && r[1] < dy + alto_d;
        peligro = copias_cadena_[i + 1] == &origen || copias_cadena_[i] == &destino || (mismo_destino && se_cruzan);
      }
    }
    if (peligro) {
      EmitirBarreraFragmentos();
    } else if (copia3d_pendiente_) {
      ++barreras_evitadas_;
    }
    rects_cadena_[n_copias_cadena_ / 2] = {dx, dy, ancho_d, alto_d};
    copias_cadena_[n_copias_cadena_++] = &origen;
    copias_cadena_[n_copias_cadena_++] = &destino;
  }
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
  // vinte68: build the fixed state once (function-local static) instead of per call; and when the immediately
  // preceding recorded work was this same copy's state with the same fragment shader (no OlvidarEstado, no draw
  // in between by the epoca check), the identical binds are already in the command buffer: restating them would
  // only cost recorder words. MSAA copies never skip (their UBO sample select can differ call to call).
  const DkShader* fs_enlazado = fs ? fs
                                   : estirada ? &fs_copia_estirada_
                                   : ms ? (z ? &fs_copia_profundidad_ms_ : &fs_copia_color_ms_)
                                        : (z ? &fs_copia_profundidad_ : &fs_copia_color_);
  const bool reutilizar_estado = !ms && !fs && copia_epoca_enlazada_ == copia_epoca_ &&
                                 copia_fs_enlazado_ == fs_enlazado && copia_color_enlazado_ == !z;
  if (!reutilizar_estado) {
    const EstadoCopiaFijo& st = EstadoCopia();
    dkCmdBufBindRasterizerState(cmd, &st.rs);
    dkCmdBufBindColorState(cmd, &st.cs);
    dkCmdBufBindColorWriteState(cmd, z ? &st.cws_sin_color : &st.cws_color);
    dkCmdBufBindDepthStencilState(cmd, z ? &st.ds_profundidad : &st.ds_color);
    dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
    const DkShader* shaders[2] = {&vs_salida_, fs_enlazado};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    copia_fs_enlazado_ = fs_enlazado;
    copia_color_enlazado_ = !z;
    // The token is recorded after this call's closing OlvidarEstado() below (which bumps the epoca):
    // the next copy may skip only if nothing at all bound in between.
  }
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 256);
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
  if (fs) {
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_estencil, 0));
  }
  const bool pausar_oclusion = oclusion_.TramoAbierto();
  if (pausar_oclusion) [[unlikely]] {
    CerrarTramoOclusion(false);  // exclude internal 3D restore/blit pixels from the active occlusion query
  }
  dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  if (pausar_oclusion) [[unlikely]] {
    AbrirTramoOclusion();
  }
  if (marcar_copia) {
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, marca_copia + 16);
    uint32_t escala_bits = 0;
    std::memcpy(&escala_bits, &escala, sizeof(escala_bits));
    MarcaPerfil m{};
    m.categoria = kGpuCopias;
    m.ancho = ancho_d;
    m.alto = alto_d;
    m.tex_ancho = origen.ancho;
    m.tex_alto = origen.alto;
    m.tex_formato = origen.muestras;
    m.tex_sampler = escala_bits;
    m.texturas = z ? 1 : 0;
    m.copia = 1;  // 3D engine copy draw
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
  pixeles_copias_3d_ += uint64_t(ancho_d) * alto_d;
  {
    // Census (logged every 10 s): flat 32-entry linear table (Port 638b: no unordered_map in Copiar3D).
    const uint64_t forma = (uint64_t(z) << 62) | (uint64_t(std::min(origen.muestras, 3u)) << 60) |
                           (uint64_t(ancho_d & 0xFFF) << 36) | (uint64_t(alto_d & 0xFFF) << 24) |
                           (uint64_t(origen.ancho & 0xFFF) << 12) | uint64_t(origen.alto & 0xFFF);
    uint32_t idx = 0;
    for (; idx < censo_copias_n_; ++idx) {
      if (censo_copias_forma_[idx] == forma) {
        ++censo_copias_veces_[idx];
        break;
      }
    }
    if (idx == censo_copias_n_ && censo_copias_n_ < kMaxFormasCopia) {
      censo_copias_forma_[censo_copias_n_] = forma;
      censo_copias_veces_[censo_copias_n_] = 1;
      ++censo_copias_n_;
    }
  }
  copia3d_pendiente_ = true;
  trabajo_3d_sin_barrera_ = true;  // for a copy engine transfer that comes next
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the image holds other texels now
  if (!fs && !ms && !redimensionada) {
    CopiaRepetida(origen, destino, uint32_t(x0), uint32_t(y0), uint32_t(ancho), uint32_t(alto), dx, dy, escala, true);
  }
  OlvidarTrasCopia3D(fs != nullptr);
  if (!ms && !fs) {
    copia_epoca_enlazada_ = copia_epoca_;
  }
  return true;
}

// A clear of rows [desde, hasta) of the image `serie`: a chain in use that still has valid rows there is over.
void RenderDk::UnionBorrado(uint64_t serie, uint32_t desde, uint32_t hasta) {
  for (CadenaBandas& u : union_copia_) {
    if (u.viva && u.serie_origen == serie && desde < u.hasta && hasta > u.desde) {
      u.viva = false;
      u.intercambio = false;
    }
  }
}

void RenderDk::OlvidarBandasDe(const ImagenDk* imagen, bool conservar_patrones) {
  if (!imagen) {
    return;
  }
  for (uint32_t c = 0; c < 2; ++c) {
    CadenaBandas& u = union_copia_[c];
    if (u.viva && (u.origen_ptr == imagen || u.destino_ptr == imagen)) {
      if (u.intercambio && u.desde < u.hasta && u.origen_ptr && u.destino_ptr && u.origen_ptr != imagen &&
          u.origen_ptr->viva && u.destino_ptr->viva) {
        const uint32_t desde = u.desde;
        const uint32_t hasta = std::min(u.hasta, u.origen_ptr->alto);
        ImagenDk* org = u.origen_ptr;
        ImagenDk* dst = u.destino_ptr;
        u.viva = false;
        u.intercambio = false;
        u.frontal = false;
        if (hasta > desde) {
          Copiar3D(*dst, 0, desde, org->ancho, hasta - desde, *org, 0, desde, 1.0f);
          BorrarBorradoPrevio(org->serie);
          invalidar_zcull_ |= org->profundidad;
          ++restauraciones_;
        }
      } else {
        u.viva = false;
        u.intercambio = false;
        u.frontal = false;
      }
    }
    if (ultima_banda_[c].viva && (ultima_banda_[c].origen_ptr == imagen || ultima_banda_[c].destino_ptr == imagen)) {
      ultima_banda_[c].viva = false;
    }
    if (!conservar_patrones) {
      for (CadenaBandas& pat : patron_[c]) {
        if (pat.viva && (pat.origen_ptr == imagen || pat.destino_ptr == imagen)) {
          pat.viva = false;
        }
      }
    } else {
      // Destination was parked in resueltas_aparcadas_: detach raw pointer but keep the learned pattern keyed by
      // (origen_ptr, base_destino) so targets that alternate formats at one address (e.g. 1DAC5000) keep merging.
      for (CadenaBandas& pat : patron_[c]) {
        if (pat.viva && pat.origen_ptr == imagen) {
          pat.viva = false;
        } else if (pat.viva && pat.destino_ptr == imagen) {
          pat.destino_ptr = nullptr;
        }
      }
    }
  }
}

bool RenderDk::EsContinuacionIntercambioSinBorrado(const ImagenDk& origen, const ImagenDk& destino, uint32_t x0,
                                                   uint32_t y0, uint32_t ancho, uint32_t alto, uint32_t dx, uint32_t dy,
                                                   float escala, bool borrara) const {
  if (borrara || !ancho || !alto) {
    return false;
  }
  const uint32_t carril = origen.profundidad ? 1u : 0u;
  const CadenaBandas& u = union_copia_[carril];
  if (!u.viva || !u.intercambio || !u.intercambio_sin_borrado) {
    return false;
  }
  const int32_t desfase_x = int32_t(x0) - int32_t(dx), desfase_y = int32_t(y0) - int32_t(dy);
  return u.serie_origen == origen.serie && u.serie_destino == destino.serie && u.dibujos == dibujados_ &&
         u.version_destino == destino.version && u.escala == escala && u.desfase_x == desfase_x &&
         u.desfase_y == desfase_y && x0 >= u.x0 && x0 + ancho <= u.x0 + u.ancho && y0 >= u.desde &&
         y0 + alto <= u.hasta;
}

bool RenderDk::Copiar3DBandas(ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto,
                              ImagenDk& destino, uint32_t dx, uint32_t dy, float escala, bool borrara,
                              bool puede_intercambiar, bool* intercambio, uint32_t base_destino, bool puede_frontal,
                              bool* frontal_diferido, bool puede_intercambiar_sin_borrado,
                              const ImagenDk* resto) {
  if (intercambio) {
    *intercambio = false;
  }
  if (frontal_diferido) {
    *frontal_diferido = false;
  }
  static const bool activo = REXCVAR_GET(fh1_dk_copias_union);
  // `resto`: what the texture held in its other format; the rows this copy leaves are brought first.
  const auto traer_resto = [&](uint32_t filas) {
    if (resto && (dx || dy || ancho < destino.ancho || filas < destino.alto)) {
      Copiar3D(*resto, 0, 0, destino.ancho, destino.alto, destino, 0, 0, 1.0f);
    }
  };
  if (!activo || origen.muestras > 1 || !ancho || !alto) {
    traer_resto(alto);
    return Copiar3D(origen, x0, y0, ancho, alto, destino, dx, dy, escala);
  }
  const uint32_t carril = origen.profundidad ? 1u : 0u;  // a depth copy into R32F too
  const int32_t desfase_x = int32_t(x0) - int32_t(dx), desfase_y = int32_t(y0) - int32_t(dy);
  CadenaBandas& u = union_copia_[carril];
  auto coincide_destino = [&](const CadenaBandas& pat, const ImagenDk* dst_ptr, uint32_t base_dst) {
    return (base_dst != 0 && pat.base_destino == base_dst) || (dst_ptr != nullptr && pat.destino_ptr == dst_ptr);
  };
  auto olvidar_patron_de = [&](const ImagenDk* org, const ImagenDk* dst, uint32_t base_dst) {
    for (CadenaBandas& pat : patron_[carril]) {
      if (pat.viva && pat.origen_ptr == org && coincide_destino(pat, dst, base_dst)) {
        pat.viva = false;
      }
    }
  };
  // 1. A band inside rows an earlier copy/swap/deferred-front of the chain already handled: nothing to copy.
  if (u.viva && u.serie_origen == origen.serie && u.serie_destino == destino.serie && u.dibujos == dibujados_ &&
      u.version_destino == destino.version && u.escala == escala && u.desfase_x == desfase_x &&
      u.desfase_y == desfase_y && x0 >= u.x0 && x0 + ancho <= u.x0 + u.ancho && y0 >= u.desde &&
      y0 + alto <= u.hasta) {
    if (u.intercambio && !u.intercambio_sin_borrado && !borrara) {
      // Unexpected non-clearing band inside a clearing swapped chain: restore its rows to `origen` and disable swapping on it.
      for (CadenaBandas& pat : patron_[carril]) {
        if (pat.viva && pat.origen_ptr == &origen && coincide_destino(pat, &destino, base_destino)) {
          pat.todos_borran = false;
        }
      }
      Copiar3D(destino, x0, y0, ancho, alto, origen, x0, y0, 1.0f);
      BorrarBorradoPrevio(origen.serie);
      invalidar_zcull_ |= origen.profundidad;
      ++restauraciones_;
    } else if (u.intercambio && u.intercambio_sin_borrado && borrara) {
      // Unexpected clearing band inside a non-clearing swapped chain: stop non-clearing swaps on this pattern.
      for (CadenaBandas& pat : patron_[carril]) {
        if (pat.viva && pat.origen_ptr == &origen && coincide_destino(pat, &destino, base_destino)) {
          pat.alguno_borra = true;
        }
      }
    } else if (u.frontal && borrara) {
      // Unexpected clearing band inside a deferred-front chain: materialize before the clear runs and stop deferring.
      for (CadenaBandas& pat : patron_[carril]) {
        if (pat.viva && pat.origen_ptr == &origen && coincide_destino(pat, &destino, base_destino)) {
          pat.alguno_borra = true;
        }
      }
      MaterializarFrontal();
      u.frontal = false;
    }
    u.desde = y0 + alto;  // the rows above it are served (the caller clears them next)
    u.version_destino = destino.version + 1;  // the caller counts this resolve as a write of the texture
    ++copias_unidas_;
    if (intercambio && u.intercambio) {
      *intercambio = true;
    }
    if (frontal_diferido && u.frontal) {
      *frontal_diferido = true;
    }
    return true;
  }
  if (u.viva && u.desde < u.hasta) {
    if (u.intercambio && !u.intercambio_sin_borrado && u.origen_ptr == &origen && u.destino_ptr && u.destino_ptr->viva) {
      // Chain aborted before finishing after a band-0 swap: restore remaining uncleared rows before reading `origen`.
      const uint32_t desde = u.desde;
      const uint32_t hasta = std::min(u.hasta, origen.alto);
      ImagenDk* dst = u.destino_ptr;
      olvidar_patron_de(u.origen_ptr, u.destino_ptr, u.base_destino);
      u.viva = false;
      u.intercambio = false;
      u.intercambio_sin_borrado = false;
      u.frontal = false;
      if (hasta > desde) {
        Copiar3D(*dst, 0, desde, origen.ancho, hasta - desde, origen, 0, desde, 1.0f);
        BorrarBorradoPrevio(origen.serie);
        invalidar_zcull_ |= origen.profundidad;
        ++restauraciones_;
      }
    } else if (u.dibujos != dibujados_) {
      olvidar_patron_de(u.origen_ptr, u.destino_ptr, u.base_destino);
    }
  }
  u.viva = false;
  u.intercambio = false;
  u.intercambio_sin_borrado = false;
  u.frontal = false;
  // 2. Learn the chain: this copy continues the previous one (same images and mapping, the next rows, no draw between).
  CadenaBandas& p = ultima_banda_[carril];
  const bool continua = p.viva && p.origen_ptr == &origen && p.destino_ptr == &destino &&
                        p.serie_origen == origen.serie && p.serie_destino == destino.serie &&
                        p.dibujos == dibujados_ && y0 == p.y_fin && x0 == p.x0 && ancho == p.ancho &&
                        desfase_x == p.desfase_x && desfase_y == p.desfase_y && escala == p.escala;
  if (continua) {
    p.y_fin = y0 + alto;
    p.todos_borran = p.todos_borran && borrara;
    p.alguno_borra = p.alguno_borra || borrara;
    ++p.n;
    // Three bands in a row (FH1's scene), or any chain that already covers the whole source from its first row: a
    // single full-frame resolve never reached n>=3, so it was never learned as a swap pattern and copied every frame.
    if (p.n >= 3 || (p.y_ini == 0 && p.y_fin >= origen.alto)) {
      CadenaBandas* hueco = nullptr;
      for (CadenaBandas& pat : patron_[carril]) {
        if (pat.viva && pat.origen_ptr == &origen && coincide_destino(pat, &destino, base_destino)) {
          hueco = &pat;
          break;
        }
        if (!hueco && !pat.viva) {
          hueco = &pat;
        }
      }
      if (!hueco) {
        hueco = &patron_[carril][patron_cursor_[carril]];
        patron_cursor_[carril] = (patron_cursor_[carril] + 1) % kPatronesBandas;
      }
      *hueco = p;
      hueco->viva = true;
    }
  } else {
    p = CadenaBandas{};
    p.viva = true;
    p.origen_ptr = &origen;
    p.destino_ptr = &destino;
    p.base_destino = base_destino;
    p.ancho_img = origen.ancho;
    p.alto_img = origen.alto;
    p.formato_img = origen.formato;
    p.escala_img = origen.escala;
    p.ancho_dst = destino.ancho;
    p.alto_dst = destino.alto;
    p.formato_dst = destino.formato;
    p.escala_dst = destino.escala;
    p.todos_borran = borrara;
    p.alguno_borra = borrara;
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
  // 3. The first band of a chain seen before: defer lazy front buffer (if full-frame non-clearing front resolve),
  // zero-copy swap (if all bands clear and cover the full target), or copy all of its rows in one pass.
  const CadenaBandas* pat_hallado = nullptr;
  for (CadenaBandas& pat : patron_[carril]) {
    if (pat.viva && pat.origen_ptr == &origen && coincide_destino(pat, &destino, base_destino) &&
        pat.ancho_img == origen.ancho && pat.alto_img == origen.alto && pat.formato_img == origen.formato &&
        pat.escala_img == origen.escala && pat.ancho_dst == destino.ancho && pat.alto_dst == destino.alto &&
        pat.formato_dst == destino.formato && pat.escala_dst == destino.escala && pat.x0 == x0 &&
        pat.ancho == ancho && pat.desfase_x == desfase_x && pat.desfase_y == desfase_y && pat.escala == escala &&
        pat.y_ini == y0 && pat.alto0 == alto && pat.y_fin > y0 + alto && pat.y_fin <= origen.alto &&
        (!origen.banda_sucia || pat.y_fin <= origen.alto_borrado) &&
        uint64_t(pat.y_fin) - uint64_t(y0) + dy <= destino.alto) {
      pat.destino_ptr = &destino;
      pat_hallado = &pat;
      break;
    }
  }
  uint32_t alto_copia = alto;
  if (pat_hallado) {
    const bool puede_frontal_banda =
        puede_frontal && !borrara && !pat_hallado->alguno_borra && x0 == 0 && y0 == 0 && dx == 0 && dy == 0 &&
        ancho == origen.ancho && pat_hallado->y_fin == origen.alto && destino.ancho == origen.ancho &&
        destino.alto == origen.alto && escala == 1.0f && origen.muestras <= 1 &&
        (!origen.banda_sucia || origen.alto_borrado >= origen.alto);
    if (puede_frontal_banda) {
      u = *pat_hallado;
      u.destino_ptr = &destino;
      u.serie_origen = origen.serie;
      u.serie_destino = destino.serie;
      u.dibujos = dibujados_;
      u.version_destino = destino.version + 1;
      u.desde = y0 + alto;
      u.hasta = pat_hallado->y_fin;
      u.intercambio = false;
      u.frontal = true;
      u.viva = true;
      if (frontal_diferido) {
        *frontal_diferido = true;
      }
      return true;
    }
    const bool puede_swap_con_borrado = puede_intercambiar && borrara && pat_hallado->todos_borran;
    const bool puede_swap_sin_borrado =
        puede_intercambiar && puede_intercambiar_sin_borrado && !borrara && !pat_hallado->alguno_borra;
    const bool puede_swap =
        (puede_swap_con_borrado || puede_swap_sin_borrado) && x0 == 0 && y0 == 0 && dx == 0 && dy == 0 &&
        ancho == origen.ancho && pat_hallado->y_fin == origen.alto && destino.ancho == origen.ancho &&
        destino.alto == origen.alto && destino.formato == origen.formato && destino.escala == origen.escala &&
        escala == 1.0f && origen.muestras <= 1 && (!origen.banda_sucia || origen.alto_borrado >= origen.alto);
    if (puede_swap) {
      AntesDeCambiarDestino(&origen);
      IntercambiarImagenes(origen, destino);
      if (puede_swap_sin_borrado) {
        origen.contenido_invalido = true;
        origen.resuelta_base = base_destino;
      }
      u = *pat_hallado;
      u.destino_ptr = &destino;
      u.serie_origen = origen.serie;
      u.serie_destino = destino.serie;
      u.dibujos = dibujados_;
      u.version_destino = destino.version + 1;
      u.desde = y0 + alto;
      u.hasta = pat_hallado->y_fin;
      u.intercambio = true;
      u.intercambio_sin_borrado = puede_swap_sin_borrado;
      u.frontal = false;
      u.viva = true;
      if (intercambio) {
        *intercambio = true;
      }
      return true;
    }
    alto_copia = pat_hallado->y_fin - y0;
  }
  traer_resto(alto_copia);
  const bool ok = Copiar3D(origen, x0, y0, ancho, alto_copia, destino, dx, dy, escala);
  if (ok && pat_hallado && alto_copia > alto) {
    u = *pat_hallado;
    u.destino_ptr = &destino;
    u.serie_origen = origen.serie;
    u.serie_destino = destino.serie;
    u.dibujos = dibujados_;
    u.version_destino = destino.version + 1;
    u.desde = y0 + alto;
    u.hasta = y0 + alto_copia;
    u.intercambio = false;
    u.frontal = false;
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
  const bool destino = (flags & DkImageFlags_UsageRender) != 0;
  imagen.memoria = nucleo_.ReservarImagen(uint32_t(bytes), dkImageLayoutGetAlignment(&disposicion), destino);
  if (!imagen.memoria) {
    imagen_rechazada_ = true;
    // Free what is parked for the next requests: the memory comes back after the fence of this slot, so there is no retry
    // here. First the targets of the other DR scale, which only save time when that scale returns.
    for (auto* parque : {&destinos_aparcados_, &profundidades_aparcadas_}) {
      for (auto it = parque->begin(); it != parque->end();) {
        if (it->second.escala != escala_dr_) {
          DestruirImagen(it->second);
          it = parque->erase(it);
        } else {
          ++it;
        }
      }
    }
    // Then the parked resolved textures (e.g. previous DR scale when switching to MSAA), only the idle ones: FH1's shadow
    // map is parked and taken back every few frames, and freeing it made all shadows flicker.
    constexpr uint64_t kFotogramasAparcada = 30;
    for (auto it = resueltas_aparcadas_.begin(); it != resueltas_aparcadas_.end();) {
      ImagenDk& aparcada = it->second.imagen;
      if (aparcada.ultimo_uso_fotograma + kFotogramasAparcada < fotograma_) {
        OlvidarBandasDe(&aparcada);
        DestruirImagen(aparcada);
        it = resueltas_aparcadas_.erase(it);
      } else {
        ++it;
      }
    }
  }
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
  imagen.comprimido = (flags & DkImageFlags_HwCompression) != 0 ||
                      (formato >= DkImageFormat_RGB_BC1 && formato <= DkImageFormat_RG_BC5_Snorm);
  imagen.rastrear_peligros = (flags & DkImageFlags_UsageRender) != 0;
  imagen.viva = true;
  imagen.serie = ++serie_imagenes_;
  return true;
}

void RenderDk::DestruirImagen(ImagenDk& imagen) {
  if (!imagen.viva) {
    return;
  }
  AntesDeSoltarDestino(&imagen);
  if (!lecturas_diferidas_.empty()) {
    EmitirLecturasDiferidas(imagen.serie);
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
  PonerBorradoPrevio(imagen.serie) = {0, dibujados_};
  EmitirCieloPendiente();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  MarcarPasoBarrera(10);
  AntesDe3D(&imagen.serie, 1);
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
  peligros_.RegistrarEscrituraNoCopia(imagen.serie);
  OlvidarTrasBorrado();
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
    case uint32_t(xenos::ColorFormat::k_8):  // FH1-nx: a mask of the paint shop, the target's red
      return DkImageFormat_R8_Unorm;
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
    it->second.ultimo_uso_fotograma = fotograma_;
    return &it->second;
  }
  // The height from the pitch, as the Vulkan path (fh1_nativo_destinos.cpp, ObtenerDestino explains why).
  // FH1's screen-sized pitch-1280 targets never resolve beyond 720 rows (verified across full gameplay); allocating them
  // at exact 1280x720 saves ~45% VRAM per target and allows zero-copy image swaps with 1280x720 resolved textures.
  const uint32_t alto = (muestras > 1 || pitch == 1280u)
                            ? 720u
                            : EsPitchDeCostado(pitch)
                                  ? kAltoCostado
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
  // Port 593 (renut_dynamic_keep_sets): reuse a parked target matching this key & scale before allocating.
  for (auto [it, fin] = destinos_aparcados_.equal_range(clave); it != fin; ++it) {
    if (it->second.escala == escala_dr && it->second.formato == formato_host) {
      ImagenDk& nueva = destinos_.emplace(clave, it->second).first->second;
      destinos_aparcados_.erase(it);
      nueva.ultimo_uso_fotograma = fotograma_;
      ms_gemelos_pendientes_ = ms_gemelos_pendientes_ || muestras > 1;
      PrepararDestino(nueva);
      return &nueva;
    }
  }
  if (!CrearImagen(imagen, DkImageType_2D, formato_host, pitch, alto, 1, 1, flags, "color target", muestras,
                   escala_dr)) {
    Rechazar(8, "could not create a render target");
    return nullptr;
  }
  REXLOG_INFO("[deko3d] render target base {:03X}, format {}, {}x{}{}{}", base, formato, pitch, alto,
              muestras > 1 ? fmt::format(", {}x MSAA (fh1_msaa)", muestras) : std::string(),
              escala_dr != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala_dr) : std::string());
  ImagenDk& nueva = destinos_.emplace(clave, imagen).first->second;
  nueva.ultimo_uso_fotograma = fotograma_;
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
    it->second.ultimo_uso_fotograma = fotograma_;
    return &it->second;
  }
  // FH1's pitch-1280 scene depth is 1280x720, and its pitch-1040 shadow cascade depth (1024 rounded to 80-px Xenos
  // EDRAM tiles = 13*80 = 1040) is 1024x1024: exact dimensions enable zero-copy swaps with their resolved textures.
  const uint32_t ancho_img = (pitch == 1040u) ? 1024u : pitch;
  const uint32_t alto = (muestras > 1 || pitch == 1280u)
                            ? 720u
                            : (pitch == 1040u) ? 1024u
                            : EsPitchDeCostado(pitch) ? kAltoCostado
                                               : std::min(kAltoMaximoDestino, std::max<uint32_t>(720, (pitch + 15) & ~15u));
  ImagenDk imagen;
  // Both guest depth formats (24-bit fixed and float) as D24S8, as the Vulkan path does on the console. No
  // compression: untested on deko3d, and copies broke it on nouveau (HowToDeko3d.md, section 5.10).
  static const uint32_t flags_z =
      DkImageFlags_UsageRender | (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u);
  const float escala_dr = EscalaDeClase(pitch, muestras);
  // Port 593 (renut_dynamic_keep_sets): reuse a parked depth target matching this key & scale before allocating.
  for (auto [it, fin] = profundidades_aparcadas_.equal_range(clave); it != fin; ++it) {
    if (it->second.escala == escala_dr) {
      ImagenDk& nueva = profundidades_.emplace(clave, it->second).first->second;
      profundidades_aparcadas_.erase(it);
      nueva.ultimo_uso_fotograma = fotograma_;
      ms_gemelos_pendientes_ = ms_gemelos_pendientes_ || muestras > 1;
      PrepararDestino(nueva);
      return &nueva;
    }
  }
  if (!CrearImagen(imagen, DkImageType_2D, DkImageFormat_Z24S8, ancho_img, alto, 1, 1, flags_z, "depth target", muestras,
                   escala_dr)) {
    Rechazar(12, "could not create a depth target");
    return nullptr;
  }
  REXLOG_INFO("[deko3d] depth target base {:03X}, format {}, {}x{} (pitch {}){}{}", base, formato, ancho_img, alto,
              pitch, muestras > 1 ? fmt::format(", {}x MSAA (fh1_msaa)", muestras) : std::string(),
              escala_dr != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala_dr) : std::string());
  ImagenDk& nueva = profundidades_.emplace(clave, imagen).first->second;
  nueva.ultimo_uso_fotograma = fotograma_;
  ms_gemelos_pendientes_ = ms_gemelos_pendientes_ || muestras > 1;
  PrepararDestino(nueva);
  return &nueva;
}

RenderDk::Resuelta* RenderDk::ObtenerResuelta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t formato,
                                              bool intercambio_rb, bool profundidad, int32_t sesgo, float escala,
                                              bool z_en_color) {
  if (base == kMascaraSombras) {
    mascara_resuelta_en_ = fotograma_;
    g_mascara_sombras_vista.store(true, std::memory_order_relaxed);
  }
  if (!ancho || !alto) {
    Rechazar(9, "copy to a texture of size 0");
    return nullptr;
  }
  DkImageFormat formato_host = z_en_color    ? DkImageFormat_R32_Float
                               : profundidad ? DkImageFormat_Z24S8
                                             : FormatoResuelta(formato);
  if (formato_host == DkImageFormat_None) {
    Rechazar(200 + formato, "copy format not supported yet");
    return nullptr;
  }
  // FH1-nx: a biased resolve keeps its values before the bias (ImagenDk::sesgo), so a unorm format becomes a float one.
  if (sesgo && (formato_host == DkImageFormat_RGBA8_Unorm || formato_host == DkImageFormat_RGB10A2_Unorm)) {
    formato_host = DkImageFormat_RGBA16_Float;
  }
  if (frontales_directos_[0].valido && frontales_directos_[0].base == base ||
      frontales_directos_[1].valido && frontales_directos_[1].base == base) {
    // A resolve at this address replaces what the directly presented front had; the old pixels cannot be recovered
    // from a resolved texture this resolve is about to overwrite or recycle.
    OlvidarFrontalDirecto(base);
    if (frontales_obsoletas_[0] == base) frontales_obsoletas_[0] = 0;
    if (frontales_obsoletas_[1] == base) frontales_obsoletas_[1] = 0;
  }
  const ImagenDk* origen_escala = nullptr;
  ImagenDk imagen_previa{};
  bool destruir_previa = false;
  int32_t sesgo_previo = 0;
  bool ya_era_resuelta_escrita = false;  // and not `pisada`: the fetches of that address already read a resolve
  // Whether a texture cached as read from memory may be read from this resolve now: a 2D fetch of an address without one
  // until now, or a cube of memory that this one could complete (a square color face at one of its six addresses).
  // The square alone was the test: 1CA95000 and 1CAD1000 change size every frame and flushed every texture twice.
  const auto cambia_memoria = [&] {
    return !ya_era_resuelta_escrita || (ancho == alto && !profundidad && caras_cubo_memoria_.count(base));
  };
  auto anotar = [&](Resuelta& r) {  // for ResueltaPisada
    if (r.pisada) {
      r.pisada = false;
      ++generacion_texturas_;  // that address is sampled from the resolved texture again
    }
    if (r.ultima_resolucion + 60 < fotograma_ || !r.ultima_resolucion) {
      r.muestra_memoria = MuestraBajoResuelta(base, r);
      r.fotogramas_racha = 0;
    }
    r.fotogramas_racha += r.ultima_resolucion != fotograma_;
    r.ultima_resolucion = fotograma_;
  };
  if (auto it = resueltas_.find(base); it != resueltas_.end()) {
    Resuelta& r = it->second;
    ya_era_resuelta_escrita = r.escrita && !r.pisada;
    if (r.imagen.ancho == ancho && r.imagen.alto == alto && r.imagen.formato == formato_host &&
        r.imagen.escala == escala && r.imagen.z_en_color == z_en_color) {
      if (r.formato_guest != formato || r.imagen.intercambio_rb != intercambio_rb) {
        ++generacion_resueltas_;  // changes the swizzle of an existing resolved texture only
      }
      r.formato_guest = formato;
      r.imagen.intercambio_rb = intercambio_rb;
      if (recortadas_.count(base)) {
        ++generacion_resueltas_;  // a fetch of it later in this frame copies the new contents
      }
      anotar(r);
      return &r;
    }
    // Another size or format at the same address. Its memory and descriptors are only reused after the fence of
    // this slot, so nothing waits here.
    if (frontal_.pendiente && frontal_.resuelta == &r) {
      frontal_.pendiente = false;  // its texture goes: nothing to copy into
    }
    const bool conservar = REXCVAR_GET(fh1_dk_conservar_resueltas);
    OlvidarBandasDe(&r.imagen, conservar);
    // Zero-flash DR carry-over (renut_nx_ultimate_base sasrt_resolve_remake_carry): when a color resolved
    // texture is remade solely for a scale transition, carry its previous pixels into the new-scale image
    // via stretched 3D copy so HDR auto-exposure / luminance history / partial-band resolves never read
    // stale or uninitialized VRAM.
    const bool puede_arrastrar = !profundidad && r.escrita && r.imagen.ancho == ancho && r.imagen.alto == alto &&
                                 r.imagen.formato == formato_host && r.imagen.escala != escala &&
                                 fs_copia_estirada_valido_;
    if (puede_arrastrar) {
      sesgo_previo = r.imagen.sesgo;
    }
    // Parked whatever its scale: two textures of different sizes (and scales) take turns at one address every frame (1CA95000,
    // 1DAC5000), and without it each frame made and freed images (veinte29: 7000 in 2 min, the picture shook).
    // SoltarDestinosEscalados frees the parked ones of the scales left behind.
    if (conservar) {
      r.escrita = false;
      r.imagen.ultimo_uso_fotograma = fotograma_;
      auto aparcada = resueltas_aparcadas_.emplace(base, std::move(r));
      if (puede_arrastrar) {
        // std::unordered_multimap guarantees reference stability across subsequent erases of other elements.
        origen_escala = &aparcada->second.imagen;
      }
    } else if (puede_arrastrar) {
      imagen_previa = std::move(r.imagen);
      destruir_previa = true;
      origen_escala = &imagen_previa;
    } else {
      DestruirImagen(r.imagen);
    }
    resueltas_.erase(it);
    InvalidarResueltasRapida();
    SombraMinimoResueltaEscrita(base);
  }
  auto finalizar = [&](Resuelta& destino, bool creada_nueva) -> Resuelta* {
    anotar(destino);
    bool arrastrada = false;
    if (origen_escala) {
      arrastrada = Copiar3D(*origen_escala, 0, 0, ancho, alto, destino.imagen, 0, 0, 1.0f);
      if (arrastrada) {
        destino.imagen.sesgo = sesgo_previo;
        destino.escrita = true;
      }
    }
    if (destruir_previa) {
      DestruirImagen(imagen_previa);
      destruir_previa = false;
    }
    if (!arrastrada && creada_nueva) {
      // Brand-new VRAM allocation: clear cleanly so uninitialized heap memory never feeds HDR/exposure shaders.
      PrepararDestino(destino.imagen);
    }
    return &destino;
  };
  // One this address had before, of this size and format: taken back (its image and descriptors as they were).
  for (auto [a, b] = resueltas_aparcadas_.equal_range(base); a != b; ++a) {
    const ImagenDk& im = a->second.imagen;
    if (im.ancho == ancho && im.alto == alto && im.formato == formato_host && im.escala == escala &&
        im.z_en_color == z_en_color) {
      Resuelta r = std::move(a->second);
      resueltas_aparcadas_.erase(a);
      r.formato_guest = formato;
      r.imagen.intercambio_rb = intercambio_rb;
      // If base was already a written non-square resolved texture (e.g. 1CA95000 / 1DAC5000 alternating two sizes
      // every frame), every fetch to it is already tagged es_resuelta=true and no cube read from memory has a face there;
      // bumping generacion_resueltas_ alone invalidates all resolved fetches without flushing 8,300 static textures.
      if (cambia_memoria()) {
        ++generacion_texturas_;
      }
      ++generacion_resueltas_;
      InvalidarResueltasRapida();
      return finalizar(resueltas_.emplace(base, std::move(r)).first->second, false);
    }
  }
  Resuelta r;
  // Color and depth resolved textures both use hardware compression when enabled (lossless Maxwell compression,
  // matching DestinoColor/DestinoProfundidad and keeping resolved color buffers compressed across post-process).
  const uint32_t flags =
      profundidad && !z_en_color
          ? DkImageFlags_UsageRender |
                        (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u)
                  : DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine |
                        (REXCVAR_GET(fh1_dk_compresion_color) && formato_host != DkImageFormat_R8_Unorm
                             ? DkImageFlags_HwCompression : 0u);
  if (!CrearImagen(r.imagen, DkImageType_2D, formato_host, ancho, alto, 1, 1, flags, "resolved texture", 1, escala)) {
    if (destruir_previa) {
      DestruirImagen(imagen_previa);
    }
    Rechazar(10, "could not create a resolved texture");
    return nullptr;
  }
  r.formato_guest = formato;
  r.imagen.intercambio_rb = intercambio_rb;
  r.imagen.z_en_color = z_en_color;
  REXLOG_INFO("[deko3d] resolved texture at {:08X}, {}x{}, format {}{}{}", base, ancho, alto, formato,
              z_en_color ? " (depth, as R32F)" : profundidad ? " (depth)" : "",
              escala != 1.0f ? fmt::format(", at {:.4f} of it (dynamic resolution)", escala) : std::string());
  if (cambia_memoria()) {
    ++generacion_texturas_;  // that address is now sampled from the resolved texture
  }
  ++generacion_resueltas_;
  InvalidarResueltasRapida();
  return finalizar(resueltas_.emplace(base, std::move(r)).first->second, true);
}

// FH1-nx: 64 words spread over the guest memory a resolved texture covers.
uint64_t RenderDk::MuestraBajoResuelta(uint32_t base, const Resuelta& r) const {
  FormatoDk f;
  const uint32_t bytes = FormatoDe(r.formato_guest, f) ? f.bytes : 4;
  const uint64_t extension = uint64_t((r.imagen.ancho + 31) & ~31u) * ((r.imagen.alto + 31) & ~31u) * bytes;
  if (base + extension > kMemoriaFisica) {
    return 0;
  }
  const uint8_t* const memoria = memoria_->TranslatePhysical(base);
  if (!memoria) {
    return 0;
  }
  std::array<uint64_t, 64> palabras;
  const uint64_t paso = (extension / palabras.size()) & ~uint64_t(7);
  for (size_t i = 0; i < palabras.size(); ++i) {
    std::memcpy(&palabras[i], memoria + i * paso, sizeof(uint64_t));
  }
  return HuellaCorta(palabras.data(), sizeof(palabras));
}

// A read-back wrote the resolve itself there: that is not another texture.
void RenderDk::MemoriaEscrita(uint32_t base) {
  if (const auto it = resueltas_.find(base & 0x1FFFFFFF); it != resueltas_.end() && !it->second.pisada) {
    it->second.muestra_memoria = MuestraBajoResuelta(it->first, it->second);
  }
}

// FH1-nx: true when the memory of an old resolve holds a texture the game loaded there since: the resolved texture outlives
// the game's memory, and a tiled uncompressed fetch does not tell the two apart. The car pictures of the Autoshow
// (768x288, format 6) showed blurred lights instead (2026-12-24). Only for one not resolved in the last 60 frames, when the
// memory under it changed or the fetch asks for more than it has.
bool RenderDk::ResueltaPisada(uint32_t base, const uint32_t* fetch) {
  const auto it = resueltas_.find(base);
  if (it == resueltas_.end()) {
    return false;
  }
  Resuelta& r = it->second;
  if (r.pisada) {
    return true;
  }
  if (r.ultima_resolucion + 60 >= fotograma_) {
    return false;
  }
  const uint32_t ancho = (fetch[2] & 0x1FFF) + 1, alto = ((fetch[2] >> 13) & 0x1FFF) + 1;
  if (fh1::nativo::EsDestinoPropio(ancho == r.imagen.ancho && alto == r.imagen.alto, r.formato_guest, fetch[1] & 0x3F,
                                   r.fotogramas_racha)) {
    return false;
  }
  const bool no_cabe = ((fetch[5] >> 9) & 0x3) == uint32_t(xenos::DataDimension::k2DOrStacked) &&
                       (ancho > r.imagen.ancho || alto > r.imagen.alto) &&
                       !ResueltaCompuesta(base, ancho, alto, ((fetch[0] >> 22) & 0x1FF) << 5, (fetch[0] >> 31) & 0x1);
  if (!no_cabe && MuestraBajoResuelta(base, r) == r.muestra_memoria) {
    return false;
  }
  r.pisada = true;
  ++generacion_resueltas_;
  if (++pisadas_ <= 64) {
    REXLOG_INFO("[deko3d] resolved texture at {:08X} {}x{}, {} frames old: the game loaded another there ({}x{} format {}{}), "
                "read from memory",
                base, r.imagen.ancho, r.imagen.alto, fotograma_ - r.ultima_resolucion, ancho, alto, fetch[1] & 0x3F, no_cabe ? ", larger" : "");
  }
  return true;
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
    if (!p[k] || (p[k]->formato != primera->formato && !(p[k]->EsZ() && primera->EsZ())) || p[k]->ancho != ancho || p[k]->alto != h ||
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
    const uint32_t flags =
        primera->profundidad ? DkImageFlags_UsageRender |
                                   (REXCVAR_GET(fh1_dk_compresion_profundidad) ? DkImageFlags_HwCompression : 0u)
                             : DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine |
                                   (REXCVAR_GET(fh1_dk_compresion_color) ? DkImageFlags_HwCompression : 0u);
    if (!CrearImagen(c.imagen, DkImageType_2D, primera->formato, ancho, alto, 1, 1, flags,
                     "texture of resolved pieces", 1, primera->escala)) {
      compuestas_.erase(base);
      return nullptr;
    }
    REXLOG_INFO("[deko3d] texture {:08X} {}x{} from {} resolved pieces of {} rows{}", base, ancho, alto, piezas, h,
                primera->profundidad ? " (depth)" : "");
  }
  c.imagen.z_en_color = primera->z_en_color;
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
bool RenderDk::PrepararImagenDerivada(Escalada& e, DkImageFormat formato, const ImagenDk& fuente, const char* que, bool& nueva,
                                      uint32_t ancho) {
  nueva = false;
  ancho = ancho ? ancho : fuente.ancho;
  if (e.imagen.viva && (e.imagen.formato != formato || e.imagen.ancho != ancho || e.imagen.alto != fuente.alto ||
                        e.imagen.escala != fuente.escala)) {
    DestruirImagen(e.imagen);
    e = Escalada{};
  }
  if (e.imagen.viva) {
    return true;
  }
  // At the source's scale: a copy between scales is a stretch, which is not what a derived texture needs (and a refused copy
  // left the motion blur smeared, 2026-11-19).
  const uint32_t flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine |
                         (REXCVAR_GET(fh1_dk_compresion_color) ? DkImageFlags_HwCompression : 0u);
  if (!CrearImagen(e.imagen, DkImageType_2D, formato, ancho, fuente.alto, 1, 1,
                   flags, que, 1, fuente.escala)) {
    return false;
  }
  nueva = true;
  return true;
}

// FH1-nx: a resolved texture at the width its fetch declares, without the padding of its rows (EsRellenoDeFila).
const ImagenDk* RenderDk::ResueltaRecortada(uint32_t base, const ImagenDk& fuente, uint32_t ancho) {
  Escalada& e = recortadas_[base];
  bool nueva = false;
  if (!PrepararImagenDerivada(e, fuente.formato, fuente, "resolved texture without its padding", nueva, ancho)) {
    recortadas_.erase(base);
    return nullptr;
  }
  if (nueva) {
    REXLOG_INFO("[deko3d] resolved texture {:08X} {}x{} read {} wide", base, fuente.ancho, fuente.alto, ancho);
  }
  if (e.serie != fuente.serie || e.version != fuente.version) {
    if (!Copiar3D(fuente, 0, 0, ancho, fuente.alto, e.imagen, 0, 0, 1.0f)) {
      return nullptr;
    }
    e.serie = fuente.serie;
    e.version = fuente.version;
  }
  e.imagen.sesgo = fuente.sesgo;
  e.imagen.intercambio_rb = fuente.intercambio_rb;
  e.imagen.ultimo_uso_fotograma = fotograma_;
  return &e.imagen;
}

const ImagenDk* RenderDk::ResueltaEscalada(uint32_t base, const ImagenDk& fuente, int32_t ajuste) {
  const int32_t exponente = fuente.sesgo + ajuste;
  const uint64_t clave = (uint64_t(base) << 8) | uint8_t(int8_t(ajuste));
  Escalada& e = escaladas_[clave];
  // UNORM resolved textures scaled upward (exp_adjust > 0) need RGBA16_Float so values above 1.0 are preserved;
  // downward scaling (e.g. exp_adjust < 0, tone-map/HDR darkening) stays in the source UNORM format.
  const DkImageFormat formato_salida =
      ((fuente.formato == DkImageFormat_RGBA8_Unorm || fuente.formato == DkImageFormat_RGB10A2_Unorm) &&
       exponente > 0)
          ? DkImageFormat_RGBA16_Float
          : fuente.formato;
  bool nueva = false;
  if (!PrepararImagenDerivada(e, formato_salida, fuente, "scaled resolved texture", nueva)) {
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

const ImagenDk* RenderDk::AparcadaR32(uint32_t base, const ImagenDk& como) const {
  for (auto [a, b] = resueltas_aparcadas_.equal_range(base); a != b; ++a) {
    const ImagenDk& im = a->second.imagen;
    if (im.z_en_color && im.ancho == como.ancho && im.alto == como.alto && im.escala == como.escala) {
      return &im;
    }
  }
  return nullptr;
}

// A depth resolve kept as R32F that is fetched as bytes, whose stencil it does not have: back to the Z24S8 image the
// copy would have gone to (its stencil is the one that image keeps), for good.
const ImagenDk* RenderDk::DevolverProfundidad(uint32_t base) {
  const auto it = resueltas_.find(base);
  if (it == resueltas_.end() || !it->second.imagen.z_en_color) {
    return nullptr;
  }
  const Resuelta antes = it->second;  // the copy only of its record: the image goes on, parked
  Resuelta* r = ObtenerResuelta(base, antes.imagen.ancho, antes.imagen.alto, antes.formato_guest, false, true, 0,
                                antes.imagen.escala);
  const ImagenDk* r32 = r ? AparcadaR32(base, r->imagen) : nullptr;
  if (!r32 || !Copiar3D(*r32, 0, 0, r->imagen.ancho, r->imagen.alto, r->imagen, 0, 0, 1.0f)) {
    return nullptr;
  }
  r->no_intercambiar_mascara = antes.no_intercambiar_mascara;
  r->fotograma_resolucion = antes.fotograma_resolucion;
  r->indice_resolucion_fotograma = antes.indice_resolucion_fotograma;
  r->sin_r32 = true;
  r->escrita = true;
  ++r->imagen.version;
  InvalidarResueltasRapida();
  return &r->imagen;
}

const ImagenDk* RenderDk::TexturaResuelta(uint32_t direccion) {
  if (frontal_.pendiente && direccion == frontal_.base) {
    MaterializarFrontal();  // a draw samples the front buffer: it gets the copy now
  } else if ((frontales_directos_[0].valido && direccion == frontales_directos_[0].base) ||
             (frontales_directos_[1].valido && direccion == frontales_directos_[1].base)) {
    // Painted directly from its target at the Swap and sampled afterwards (e.g. pause menu blur): recover only while
    // the target is provably the same image at the same write epoch and the resolved texture is still the one it would
    // be copied into. A late read also starts the 120-frame cooldown so transitions materialize eagerly.
    const bool recuperado = MaterializarFrontalDirectoBase(direccion);
    if (frontales_obsoletas_[0] == direccion) frontales_obsoletas_[0] = 0;
    if (frontales_obsoletas_[1] == direccion) frontales_obsoletas_[1] = 0;
    const bool era_apagado = FrontalApagado();
    frontal_apagado_hasta_ = fotograma_ + 120u;
    if (!era_apagado) {
      REXLOG_INFO("[deko3d] lazy front buffer: front buffer {:08X} sampled after Swap; {}; copying for 120 frames "
                  "before resuming",
                  direccion, recuperado ? "recovered from its unchanged target" : "STALE (target changed or was recycled), "
                                                                             "not returned");
    }
  } else if (direccion && (direccion == frontales_obsoletas_[0] || direccion == frontales_obsoletas_[1])) {
    // Painted from its target and sampled afterwards with no recoverable direct record: never return the stale resolved
    // pixels. Invalidate the resolved texture and copy front buffers for 120 frames (~4 s), then automatically resume
    // lazy front during gameplay instead of permanently disabling it for the whole session.
    if (frontales_obsoletas_[0] == direccion) frontales_obsoletas_[0] = 0;
    if (frontales_obsoletas_[1] == direccion) frontales_obsoletas_[1] = 0;
    if (const auto it = resueltas_.find(direccion); it != resueltas_.end() && it->second.escrita) {
      it->second.escrita = false;
      InvalidarResueltasRapida();
    }
    const bool era_apagado = FrontalApagado();
    frontal_apagado_hasta_ = fotograma_ + 120u;
    if (!era_apagado) {
      REXLOG_INFO("[deko3d] lazy front buffer: front buffer {:08X} sampled after Swap with no recoverable target; stale "
                  "resolved texture invalidated, copying for 120 frames before resuming",
                  direccion);
    }
  }
  const uint32_t ranura = ((direccion >> 12) ^ (direccion >> 19)) & 127u;
  EntradaResueltaRapida& cache = resueltas_rapida_[ranura];
  if (__builtin_expect(cache.gen == resueltas_gen_ && cache.direccion == direccion, 1)) {
    return cache.imagen;
  }
  const auto it = resueltas_.find(direccion);
  const ImagenDk* resultado = (it == resueltas_.end() || !it->second.escrita) ? nullptr : &it->second.imagen;
  cache.direccion = direccion;
  cache.gen = resueltas_gen_;
  cache.imagen = resultado;
  return resultado;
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
    // Valid D3D9 scissor/window-clipped empty copy no-op: keep rejection counter without WARN spam.
    ++rechazados_;
    ++causas_[6];
    if (avisados_.emplace(6, true).second) {
      REXLOG_DEBUG("[deko3d] empty copy rectangle (cause 6)");
    }
    return false;
  }
  return true;
}

// A rectangle of guest pixels of an image, in the image's own pixels (dynamic resolution): both edges rounded alike.
static DkImageRect RectoH(const ImagenDk& im, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
  const uint32_t x_h = im.H(x), y_h = im.H(y);
  return {x_h, y_h, 0, im.H(x + w) - x_h, im.H(y + h) - y_h, 1};
}

// A copy-engine rectangle pair: equal, nonzero and inside both physical images, clamped to the overlap so neither
// source nor destination rectangle is ever expanded past its allocation (dkCmdBufCopyImage does not check bounds).
static bool RectoMotorCopia(const ImagenDk& origen, const DkImageRect& a_in, const ImagenDk& destino,
                            const DkImageRect& b_in, DkImageRect& a, DkImageRect& b) {
  a = a_in;
  b = b_in;
  if (!a.width || !a.height || !b.width || !b.height || a.x >= origen.ancho_h || a.y >= origen.alto_h ||
      b.x >= destino.ancho_h || b.y >= destino.alto_h) {
    return false;
  }
  const uint32_t w = std::min({a.width, b.width, origen.ancho_h - a.x, destino.ancho_h - b.x});
  const uint32_t h = std::min({a.height, b.height, origen.alto_h - a.y, destino.alto_h - b.y});
  if (!w || !h) {
    return false;
  }
  a.width = b.width = w;
  a.height = b.height = h;
  return true;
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
  if (lluvia_registros_) [[unlikely]] {
    DibujarLluvia();  // fh1_weather: the last thing in the scene
  }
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
  if (!copiar && cubo_render_directo_.activo && cubo_render_directo_.destino_scratch == destino_render) {
    MaterializarCuboRenderDirecto(destino_render);
  }
  if (copiar) {
    const uint32_t info_destino = reg.rb_copy_dest_info;
    const uint32_t formato_destino = (info_destino >> 7) & 0x3F;
    Resuelta* resuelta = nullptr;
    uint32_t dx = 0, dy = 0;
    uint32_t base_resuelta = 0;
    uint32_t pitch_destino = 0, alto_destino = 0;
    bool espera_lectura = false;
    float escala_entera = 0.0f;  // not 0: a piece of a texture of that scale
    if ((info_destino >> 3) & 0x1) {
      Rechazar(3, "copy to a 3D or array texture: not yet");
    } else if (FormatoResuelta(formato_destino) == DkImageFormat_None) {
      Rechazar(200 + formato_destino, "copy format not supported yet");
    } else {
      pitch_destino = reg.rb_copy_dest_pitch & 0x3FFF;
      alto_destino = (reg.rb_copy_dest_pitch >> 16) & 0x3FFF;
      // The base in multiples of 32 texels (GetResolveInfo), 4 or 8 bytes each.
      const DkImageFormat fmt_destino = FormatoResuelta(formato_destino);
      const auto Log2Texel = [](DkImageFormat f) -> uint32_t {
        return f == DkImageFormat_RGBA16_Float || f == DkImageFormat_RGBA16_Unorm ? 3 : f == DkImageFormat_R8_Unorm ? 0 : 2;
      };
      const uint32_t log2_texel = Log2Texel(fmt_destino);
      const uint32_t base_x = uint32_t(x0) & ~uint32_t(31);
      const uint32_t base_y = uint32_t(y0) & ~uint32_t(31);
      const uint32_t base = reg.rb_copy_dest_base + uint32_t(DesplazamientoMosaico2D(int32_t(base_x), int32_t(base_y),
                                                                                     pitch_destino, log2_texel));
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
      // FH1-nx: a piece of a texture whose height is given as the rows left below it (PiezaDeTextura). FH1 makes a car's
      // paint that way: each panel in bands, then every panel into the 2048x2048 or 1024x1024 layout. Each piece became a
      // texture of its own and the layout kept its first band only (2026-12-25). A texture of its own at that address
      // wins while it is the newer one; the same height says little, so then the whole texture has to be fresh (two car
      // pictures of the storefront, a second apart, overlap like that).
      {
        const uint32_t destino = reg.rb_copy_dest_base & 0x1FFFFFFF;
        const auto propia = resueltas_.find(base_textura);
        const uint64_t propia_en = propia == resueltas_.end() ? 0 : propia->second.ultima_resolucion;
        const bool sigue = propia != resueltas_.end() && propia->second.imagen.ancho == ancho_textura &&
                           propia->second.imagen.alto == alto_destino && propia_en + 1 >= fotograma_;
        const bool estrecha = ((uint32_t(x1 - x0) + 31) & ~31u) < pitch_destino;
        const Resuelta* entera = nullptr;
        uint32_t direccion_entera = 0, pieza_x = 0, pieza_y = 0;
        for (auto it = resueltas_.begin(); !sigue && it != resueltas_.end(); ++it) {
          const Resuelta& r = it->second;
          uint32_t x, y;
          if (it->first >= destino || r.imagen.EsZ() || r.pisada || r.formato_guest != formato_destino ||
              r.imagen.ancho != ancho_textura || r.imagen.alto < alto_destino || r.ultima_resolucion < propia_en ||
              !fh1::nativo::AdmitePiezas(r.imagen.alto, alto_destino, fotograma_ - r.ultima_resolucion, estrecha) ||
              (entera && (r.ultima_resolucion < entera->ultima_resolucion ||
                          (r.ultima_resolucion == entera->ultima_resolucion && r.imagen.alto <= entera->imagen.alto))) ||
              !PiezaDeTextura(destino - it->first, pitch_destino, r.imagen.alto, alto_destino, log2_texel, x, y)) {
            continue;
          }
          entera = &r;
          direccion_entera = it->first;
          pieza_x = x;
          pieza_y = y;
        }
        if (entera) {
          base_textura = base_resuelta = direccion_entera;
          alto_destino = entera->imagen.alto;
          escala_entera = entera->imagen.escala;
          dx = pieza_x + uint32_t(x0);
          dy = pieza_y + uint32_t(y0);
          ++piezas_resueltas_;
        }
      }
      // FH1-nx: a piece of a texture already resolved whole. FH1 resolves its scene in three 256-row tiles into one
      // texture (1C4E1000, 1280x720): each later tile's RB_COPY_DEST_BASE is the texture's base plus the tiled offset
      // of its first row (1C621000 = + row 256, 1C761000 = + row 512), so each became a texture of its own and the
      // scene texture kept only its top tile. A destination with no texture of its own that falls at a whole
      // 32-row step inside a texture of the same width and height goes into that texture at those rows.
      if (resueltas_.find(base_textura) == resueltas_.end()) {
        for (const auto& [direccion, otra] : resueltas_) {
          const ImagenDk& im = otra.imagen;
          if (direccion >= base_textura || im.EsZ() || im.ancho != ancho_textura || im.alto != alto_destino) {
            continue;
          }
          // The scene keeps its place, and after a pause a later tile of it may come first.
          if (!(im.ancho == 1280 && im.alto == 720) &&
              !fh1::nativo::AdmitePiezas(im.alto, alto_destino, fotograma_ - otra.ultima_resolucion, false)) {
            continue;
          }
          // By guest format: a biased 8888 has a float image, but 4-byte guest texels.
          if (Log2Texel(FormatoResuelta(otra.formato_guest)) != log2_texel) {
            continue;
          }
          const uint32_t distancia = base_textura - direccion;
          for (uint32_t fila = 32; fila < im.alto; fila += 32) {
            if (uint32_t(DesplazamientoMosaico2D(0, int32_t(fila), pitch_destino, log2_texel)) == distancia) {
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
      const uint32_t num_destino = (info_destino >> 13) & 0x7;
      const bool destino_flotante = fmt_destino == DkImageFormat_RGBA16_Float ||
                                    fmt_destino == DkImageFormat_RG16_Float ||
                                    fmt_destino == DkImageFormat_R32_Float;
      // xenos::SurfaceNumberFormat: 0 = kUFraction, 7 = kFloat (normal for float16/float32 resolves).
      if (num_destino != 0 && !(num_destino == 7 && destino_flotante)) {
        Avisar(41, "a resolve to a signed or integer copy_dest_number: written as an unsigned fraction");
      }
      // Dynamic resolution (fh1_dk_dr.h, EscalaDelDestino): the bloom and luminance chain's small resolves stay at the game's size,
      // filled by the stretching copy: scaled with the scene, the exposure and bloom taps that assume those sizes read
      // differently at each scale and the exposure swung at every change (the black flash and brighter edges, 2026-11-19).
      float escala_destino = fh1::dr::EscalaDelDestino(destino_render->escala, x1 - x0, fs_copia_estirada_valido_);
#ifndef FH1_REPLAY
      const bool es_frontal_base =
          base_resuelta != 0 && (base_resuelta == ultimos_frontales_[0] || base_resuelta == ultimos_frontales_[1]);
      if (fmt_destino == DkImageFormat_RGBA8_Unorm || fmt_destino == DkImageFormat_RGB10A2_Unorm) {
        const uint32_t bytes_resuelta = pitch_destino * alto_destino * 4u;
        const uint32_t destino_orig = reg.rb_copy_dest_base & 0x1FFFFFFFu;
        espera_lectura = forza::readback_wait::MatchesColor(base_resuelta, bytes_resuelta) ||
                         (base_resuelta != destino_orig &&
                          forza::readback_wait::MatchesColor(destino_orig, bytes_resuelta));
        // Owner::kLiveryBake opens a 2 s window on world/race load (photo_hooks.cpp): restrict it to power-of-two
        // RGBA8 livery textures and their mips so front buffers (1280x720 RGB10A2), post-process targets (640x360),
        // and GPU-only intermediate side panels (704x306, 680x414, 1888x690) never stall the GPU synchronously.
        if (!espera_lectura && fmt_destino == DkImageFormat_RGBA8_Unorm && !es_frontal_base &&
            (forza::readback_wait::MatchesLivery(base_resuelta, bytes_resuelta) ||
             (base_resuelta != destino_orig && forza::readback_wait::MatchesLivery(destino_orig, bytes_resuelta))) &&
            fh1::nativo::EsFormaDeLivery(pitch_destino, alto_destino, fotograma_ < pintura_hasta_)) {
          espera_lectura = true;
          if (pitch_destino >= 128 || alto_destino >= 128) {
            pintura_hasta_ = fotograma_ + 2;
          }
        }
        // Whatever the timed window of live/photo_hooks.cpp says: it opens only for a driving car's final textures.
        if (fmt_destino == DkImageFormat_RGBA8_Unorm &&
            fh1::nativo::EsFormaDePintura(pitch_destino, alto_destino, fotograma_ < pintura_hasta_) &&
            pinturas_[base_resuelta].SeLee(fotograma_)) {
          espera_lectura = true;
          pintura_hasta_ = fotograma_ + 2;
        }
      } else if (fmt_destino == DkImageFormat_RGBA16_Float && pitch_destino == 256 && alto_destino == 128) {
        // The spherical map of a car's surroundings (sub_82DC8970): the game's CPU locks it, projects it to the car's
        // ambient light (sub_82DC8B30, VS c37-c39) and keeps the result. Never read back, that light was zero and the
        // paint in the workshop had no reflections. A run of them waits until one frame is read; one made over and over does not.
        CapturaPequena& c = capturas_pequenas_[base_resuelta];
        if (fotograma_ + 1 - c.ultimo > 120) {
          c.leido = 0;
        }
        c.ultimo = fotograma_ + 1;
        espera_lectura = !c.leido || c.leido == c.ultimo;
      }
      if (espera_lectura) {
        escala_destino = 1.0f;
      }
#endif
      if (escala_entera != 0.0f) {
        escala_destino = escala_entera;  // or the whole texture would be made again for a narrow piece
      }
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
      if (lluvia_.espera_escena && y0 == 0 && resuelta->imagen.ancho == 1280) [[unlikely]] {
        lluvia_.espera_escena = false;
        lluvia_.escena_base = base_resuelta;  // fh1_weather: next frame's reflections
      }
      const bool ms = destino_render->muestras > 1;  // fh1_msaa: read by Copiar3D's multisampled shader only
      if (fy1 > int32_t(destino_render->alto)) {
        static bool avisado_ms = false, avisado_1x = false;
        if (ms && !avisado_ms) {
          avisado_ms = true;
          REXLOG_WARN("[deko3d] a resolve of a {}x multisampled target asks for row {}, but those targets are {} rows "
                      "tall (fh1_msaa): the rest is cut off",
                      destino_render->muestras, fy1, destino_render->alto);
        } else if (!ms && !avisado_1x) {
          avisado_1x = true;
          REXLOG_WARN("[deko3d] a resolve of a {}x{} color target (pitch {}) asks for row {}: the rest is cut off",
                      destino_render->ancho, destino_render->alto, pitch, fy1);
        }
      }
      const bool encoger = !ms && cabe_ancho && cabe_alto && escala_entera == 0.0f &&
                           (pedido_ancho * 4 >= cabe_ancho * 5 || pedido_alto * 4 >= cabe_alto * 5);
      // fh1_nativo_frontal_perezoso: the whole scene to the front buffer of either of the last two Swaps, not read back.
      const int32_t maximo_lectura = REXCVAR_GET(fh1_nativo_leer_resueltas_texels);
      const bool se_lee = espera_lectura ||
                          (maximo_lectura > 0 && uint64_t(ancho) * alto <= uint64_t(maximo_lectura) &&
                           resuelta->imagen.formato == DkImageFormat_RGBA8_Unorm && resuelta->imagen.escala == 1.0f);
      static const bool frontal_perezoso = REXCVAR_GET(fh1_nativo_frontal_perezoso);
      // FH1-nx: the exponent bias (RB_COPY_DEST_INFO bits 16-21, signed): only the 3D engine's copy can apply it.
      const int32_t sesgo = SesgoDeCopia(reg.rb_copy_dest_info);
      // A float texture holds the values before the bias (ImagenDk::sesgo): the copy does not scale them.
      const bool sin_sesgo = resuelta->imagen.formato == DkImageFormat_RGBA16_Float ||
                             resuelta->imagen.formato == DkImageFormat_RG16_Float ||
                             resuelta->imagen.formato == DkImageFormat_R32_Float;
      const float escala = sin_sesgo ? 1.0f : std::ldexp(1.0f, sesgo);
      const bool es_frontal =
          base_resuelta != 0 && (base_resuelta == ultimos_frontales_[0] || base_resuelta == ultimos_frontales_[1]);
      // FH1-nx: PintarSalida and AplicarSmaa always sample straight RGBA (0x688), and Copiar3D never swaps R/B in
      // texels (intercambio_rb only tells guest texture fetches to undo copy_dest_swap via VistaDe), so a front
      // buffer resolved with copy_dest_swap=1 (FH1's 0x1bdb1000) can safely stay lazy on its render target.
      const bool frontal = frontal_perezoso && !FrontalApagado() && !ms && es_frontal && !encoger &&
                           sesgo == 0 && !se_lee && x0 == 0 && y0 == 0 &&
                           dx == 0 && dy == 0 && ancho == resuelta->imagen.ancho && alto == resuelta->imagen.alto;
      // What the resolve reads must be there: the useful area grows to it, a pending clear is done, the band too.
      // Skip RestaurarContenido on bands 1..N of a non-clearing 3-band swap chain (the full target already swapped on band 0).
      const bool cont_sin_borrado =
          !frontal && !encoger && !ms &&
          EsContinuacionIntercambioSinBorrado(*destino_render, resuelta->imagen, uint32_t(x0), uint32_t(fy0), ancho,
                                              alto, dx, dy, escala, borrar_color);
      if (!cont_sin_borrado) {
        RestaurarContenido(*destino_render, true);
      }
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
        OlvidarFrontalDirecto(base_resuelta);
        frontal_ = {true, base_resuelta, destino_render, resuelta, ancho, alto};
        if (frontales_obsoletas_[0] == base_resuelta) frontales_obsoletas_[0] = 0;
        if (frontales_obsoletas_[1] == base_resuelta) frontales_obsoletas_[1] = 0;
        if (!resuelta->escrita) {
          resuelta->escrita = true;
          InvalidarResueltasRapida();
        }
        ++resuelta->imagen.version;
        SombraMinimoResueltaEscrita(base_resuelta);
        ++frontales_ahorrados_;
      } else if (uint32_t(x0) < destino_render->ancho && uint32_t(fy0) < destino_render->alto && ancho && alto) {
        if (frontales_obsoletas_[0] == base_resuelta) frontales_obsoletas_[0] = 0;
        if (frontales_obsoletas_[1] == base_resuelta) frontales_obsoletas_[1] = 0;
        static const bool sin_copia = REXCVAR_GET(fh1_nativo_resolver_sin_copia);
        static const int32_t volcar_copia = REXCVAR_GET(fh1_dk_volcar_copia);
        // IntercambiarImagenes swaps image/memory/serie without swapping intercambio_rb (and VistaDe keys by
        // swizzle_host), so copy_dest_swap=1 resolves (e.g. 0x1ce2d000, 0x1ca95000) preserve exact RGBA/BGRA views.
        const bool puede_intercambiar = sin_copia && volcar_copia < 0 && !ms && !encoger && !se_lee &&
                                        escala == 1.0f &&
                                        destino_render->formato == resuelta->imagen.formato &&
                                        destino_render->ancho == resuelta->imagen.ancho &&
                                        destino_render->alto == resuelta->imagen.alto &&
                                        destino_render->escala == resuelta->imagen.escala;
        static const bool intercambiar_sin_borrado = REXCVAR_GET(fh1_nativo_intercambiar_sin_borrado);
        if (x0 == 0 && fy0 == 0) {
          if (resuelta->fotograma_resolucion != fotograma_) {
            resuelta->fotograma_resolucion = fotograma_;
            resuelta->indice_resolucion_fotograma = 0;
          } else if (resuelta->indice_resolucion_fotograma < 31) {
            ++resuelta->indice_resolucion_fotograma;
          }
        }
        const uint8_t idx_res_color = resuelta->indice_resolucion_fotograma;
        const bool sin_borrado_color = !borrar_color && intercambiar_sin_borrado &&
                                       ((resuelta->no_intercambiar_mascara & (1u << idx_res_color)) == 0);
        const bool intercambio_entero = puede_intercambiar && (borrar_color || sin_borrado_color) &&
                                        x0 == 0 && fy0 == 0 && dx == 0 && dy == 0 &&
                                        ancho == destino_render->ancho && alto == destino_render->alto;
        // Full-frame colour resolve census: whether the swap happened and, if not, what blocked it. The 2026-12-18
        // logs copied 3.9-5.9 full-frame 1280x720 resolves every frame with 0.00 skipped as repeats and 2.00 swaps.
        if (x0 == 0 && fy0 == 0 && dx == 0 && dy == 0 && ancho == destino_render->ancho &&
            alto == destino_render->alto) {
          ++res_completas_;
          if (intercambio_entero) {
            ++res_completas_swap_;
          } else if (ms || encoger) {
            ++res_completas_otras_;
          } else if (se_lee) {
            ++res_completas_lee_;
          } else if (!puede_intercambiar) {
            ++res_completas_formato_;
          } else if (!borrar_color && !sin_borrado_color) {
            if ((resuelta->no_intercambiar_mascara & (1u << idx_res_color)) != 0) {
              ++res_completas_mascara_;
            } else {
              ++res_completas_sinborrado_;
            }
          } else {
            ++res_completas_otras_;
          }
        }
        // Direct cubemap slice resolve: if this address maps directly to a (nivel, cara) slice of an active
        // dynamic cubemap (e.g. FH1's 1C879000 54-slice chain) with matching format/bias and no 2D reads, draw
        // straight from destino_render into the cubemap slice, eliminating 54 redundant 2D copies + CopiarCarasCubo3D.
        bool cubo_directo_hecho = false;
        bool cubo_mip_directo_hecho = false;
        if (cubo_render_directo_.activo && cubo_render_directo_.destino_scratch == destino_render) {
          const auto it_cubo = caras_cubo_directo_.find(base_resuelta);
          // Xenos EDRAM resolves have an 8-texel minimum block (so 4x4/2x2/1x1 mips report pedido <= 8 and trip `encoger`).
          const bool encoger_bloque_min = encoger && pedido_ancho <= 8 && pedido_alto <= 8;
          const bool match_directo =
              !intercambio_entero && !ms && (!encoger || encoger_bloque_min) && !se_lee && volcar_copia < 0 &&
              x0 == 0 && fy0 == 0 && dx == 0 && dy == 0 && escala == 1.0f && destino_render->escala == 1.0f &&
              it_cubo != caras_cubo_directo_.end() &&
              it_cubo->second.clave_cubo == cubo_render_directo_.clave_cubo &&
              it_cubo->second.serie_cubo == cubo_render_directo_.serie_cubo &&
              it_cubo->second.nivel == cubo_render_directo_.nivel &&
              it_cubo->second.cara == cubo_render_directo_.cara &&
              ancho >= cubo_render_directo_.ancho && alto >= cubo_render_directo_.alto;
          if (match_directo) {
            const DestinoCaraCubo dc = it_cubo->second;
            auto it_tex = texturas_.find(dc.clave_cubo);
            if (it_tex != texturas_.end() && it_tex->second.imagen.viva &&
                it_tex->second.imagen.serie == dc.serie_cubo && !it_tex->second.imagen.comprimido &&
                it_tex->second.imagen.formato == dc.formato && resuelta->imagen.formato == dc.formato &&
                sesgo == dc.sesgo) {
              cubo_render_directo_.activo = false;
              cubo_directo_hecho = true;
              cubo_mip_directo_hecho = true;
              resuelta->en_cubo_directo = true;
              if (!resuelta->escrita) {
                resuelta->escrita = true;
                InvalidarResueltasRapida();
              }
              ++resuelta->imagen.version;
              it_tex->second.caras_version[size_t(dc.nivel) * 6u + dc.cara] = resuelta->imagen.version + 1u;
              SombraMinimoResueltaEscrita(base_resuelta);
              ++copias_;
              ++cubo_mip_directos_;
            } else {
              MaterializarCuboRenderDirecto(destino_render);
            }
          } else {
            MaterializarCuboRenderDirecto(destino_render);
          }
        }
        const bool encoger_cubo_min = encoger && pedido_ancho <= 8 && pedido_alto <= 8;
        if (!cubo_directo_hecho && !intercambio_entero && !ms && (!encoger || encoger_cubo_min) && !se_lee &&
            volcar_copia < 0 && x0 == 0 && fy0 == 0 && dx == 0 && dy == 0 && destino_render->escala == 1.0f &&
            !caras_cubo_directo_.empty()) {
          if (const auto it_cubo = caras_cubo_directo_.find(base_resuelta); it_cubo != caras_cubo_directo_.end()) {
            const DestinoCaraCubo dc = it_cubo->second;
            auto it_tex = texturas_.find(dc.clave_cubo);
            if (it_tex != texturas_.end() && it_tex->second.imagen.viva &&
                it_tex->second.imagen.serie == dc.serie_cubo && !it_tex->second.imagen.comprimido &&
                it_tex->second.imagen.formato == dc.formato &&
                resuelta->imagen.formato == dc.formato && sesgo == dc.sesgo &&
                ancho >= dc.ancho && alto >= dc.alto) {
              const CaraCubo3D cara_3d = {dc.nivel, dc.cara, dc.ancho, dc.alto, destino_render};
              if (CopiarCarasCubo3D(it_tex->second.imagen, &cara_3d, 1, escala)) {
                cubo_directo_hecho = true;
                resuelta->en_cubo_directo = true;
                if (!resuelta->escrita) {
                  resuelta->escrita = true;
                  InvalidarResueltasRapida();
                }
                ++resuelta->imagen.version;
                it_tex->second.caras_version[size_t(dc.nivel) * 6u + dc.cara] = resuelta->imagen.version + 1u;
                SombraMinimoResueltaEscrita(base_resuelta);
                ++copias_;
                ++cubo_directo_copias_;
              }
            } else {
              caras_cubo_directo_.erase(it_cubo);
            }
          }
        }
        if (cubo_directo_hecho) {
          // Resolved straight into cubemap slice; skip 2D Resuelta copy and second-pass CopiarCarasCubo3D.
          // W3-4: when this resolve clears the cubemap scratch target, ping-pong its backing image with a spare so
          // the next slice's clear/draw targets an image not just read by CopiarCarasCubo3D, avoiding the per-slice
          // WAR fragment barrier while preserving the RAW barrier before the next copy.
          if (!cubo_mip_directo_hecho && REXCVAR_GET(fh1_dk_cubo_pingpong) && borrar_color &&
              !destino_render->profundidad && destino_render->escala == 1.0f && destino_render->muestras == 1 &&
              destino_render->ancho <= 512 && !destino_render->banda_sucia && !destino_render->borrado_pendiente &&
              x0 == 0 && y0 + banda == 0 && x1 > 0 && y1 + banda > 0 &&
              (!frontal_.pendiente || frontal_.destino != destino_render) &&
              (!union_copia_[0].viva || union_copia_[0].origen_ptr != destino_render)) {
            auto it_pp = cubo_pingpong_.find(destino_render);
            if (it_pp != cubo_pingpong_.end() &&
                (!it_pp->second.imagen.viva || it_pp->second.imagen.formato != destino_render->formato ||
                 it_pp->second.imagen.ancho != destino_render->ancho ||
                 it_pp->second.imagen.alto != destino_render->alto ||
                 it_pp->second.imagen.escala != destino_render->escala ||
                 it_pp->second.imagen.muestras != destino_render->muestras ||
                 it_pp->second.imagen.comprimido != destino_render->comprimido)) {
              DestruirImagen(it_pp->second.imagen);
              cubo_pingpong_.erase(it_pp);
              it_pp = cubo_pingpong_.end();
            }
            if (it_pp == cubo_pingpong_.end()) {
              ImagenDk spare{};
              const uint32_t flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine |
                                     (destino_render->comprimido ? DkImageFlags_HwCompression : 0u);
              if (CrearImagen(spare, DkImageType_2D, destino_render->formato, destino_render->ancho,
                              destino_render->alto, 1, 1, flags, "cube scratch ping-pong")) {
                PrepararDestino(spare);
                it_pp = cubo_pingpong_.emplace(destino_render, CuboPingPong{spare, 0u, 0u}).first;
              }
            }
            if (it_pp != cubo_pingpong_.end() && it_pp->second.imagen.viva &&
                uint32_t(x1) >= it_pp->second.ancho_sucio && uint32_t(y1 + banda) >= it_pp->second.alto_sucio) {
              ImagenDk& spare = it_pp->second.imagen;
              if (!lecturas_diferidas_.empty()) {
                EmitirLecturasDiferidas(destino_render->serie);
                EmitirLecturasDiferidas(spare.serie);
              }
              DesactivarTiledCache(true);
              pase_admite_tiled_cache_ = false;
              std::swap(destino_render->imagen, spare.imagen);
              std::swap(destino_render->memoria, spare.memoria);
              std::swap(destino_render->serie, spare.serie);
              std::swap(destino_render->vista_cache_serie, spare.vista_cache_serie);
              std::swap(destino_render->vista_cache_swz, spare.vista_cache_swz);
              std::swap(destino_render->vista_cache_ranura, spare.vista_cache_ranura);
              std::swap(destino_render->rastrear_peligros, spare.rastrear_peligros);
              std::swap(destino_render->comprimido, spare.comprimido);
              destino_render->ultima_copia = ImagenDk::UltimaCopia{};
              spare.ultima_copia = ImagenDk::UltimaCopia{};
              destino_render->contenido_invalido = false;
              destino_render->resuelta_base = 0;
              destino_render->resuelta_indice_swap = 0;
              it_pp->second.ancho_sucio = uint32_t(x1);
              it_pp->second.alto_sucio = uint32_t(y1 + banda);
              Escribio(*destino_render);
              Escribio(spare);
              BorrarBorradoPrevio(destino_render->serie);
              g_.pase_valido = false;
              g_.pase_ancho = 0;
              g_.pase_alto = 0;
              g_.pase_serie = 0;
              for (uint64_t& k : g_.pase) k = 0;
              g_.n_texturas = 0;
              g_.n_texturas_vs = 0;
              g_.texturas_ps_version = 0;
              pase_alto_cubierto_ = 0;
              rt_cache_valido_ = false;
              estado_sucio_pendiente_ |= kEstadoSucioDestinos;
              ++copia_epoca_;
              ++cubo_pingpongs_;
            }
          }
        } else if (intercambio_entero) {
          resuelta->en_cubo_directo = false;
          AntesDeCambiarDestino(destino_render);
          IntercambiarImagenes(*destino_render, resuelta->imagen);
          if (sin_borrado_color) {
            destino_render->contenido_invalido = true;
            destino_render->resuelta_base = base_resuelta;
            destino_render->resuelta_indice_swap = idx_res_color;
          }
          if (!resuelta->escrita) {
            resuelta->escrita = true;
            InvalidarResueltasRapida();
          }
          ++resuelta->imagen.version;
          SombraMinimoResueltaEscrita(base_resuelta);
        } else {
          resuelta->en_cubo_directo = false;
          const DkImageView origen_vista = VistaCompleta(destino_render->imagen);
          const DkImageView destino_vista = VistaCompleta(resuelta->imagen.imagen);
          // On the 3D engine, including shrinking copies (bilinear kFsCopiaEstirada, avoiding 2D-engine
          // DkBarrier_Full stalls and applying resolve exponent bias), except small resolves the game reads back when
          // fh1_dk_copias_3d is off (their read-back is a copy engine transfer: both go there with no barrier between).
          static const bool copias_3d = REXCVAR_GET(fh1_dk_copias_3d);
          static const bool compresion_color = REXCVAR_GET(fh1_dk_compresion_color);
          const bool otra_escala = destino_render->escala != resuelta->imagen.escala;
          const bool puede_frontal_bandas = frontal_perezoso && !FrontalApagado() && volcar_copia < 0 && !ms &&
                                            es_frontal && !encoger && sesgo == 0 && !se_lee && !borrar_color;
          bool intercambio = false;
          bool frontal_diferido = false;
          // Keep 1.00x read-back resolves on the 3D engine when hardware color compression is active or
          // formats differ (matching the 0.85x path and avoiding 2D-engine-to-copy-engine hazards).
          const bool omitir_3d_para_lectura =
              se_lee && !copias_3d && !compresion_color && escala == 1.0f && !ms &&
              destino_render->escala == 1.0f && destino_render->formato == resuelta->imagen.formato;
          const uint64_t epoca_antes_copiar = copia_epoca_;
          const bool hecho_3d =
              encoger
                  ? Copiar3D(*destino_render, uint32_t(x0), uint32_t(fy0), pedido_ancho, pedido_alto,
                             resuelta->imagen, dx, dy, escala, nullptr, 0, cabe_ancho, cabe_alto)
                  : !omitir_3d_para_lectura &&
                        Copiar3DBandas(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto,
                                       resuelta->imagen, dx, dy, escala, borrar_color, puede_intercambiar,
                                       &intercambio, base_resuelta, puede_frontal_bandas, &frontal_diferido,
                                       sin_borrado_color);
          if (intercambio && sin_borrado_color) {
            destino_render->resuelta_indice_swap = idx_res_color;
          }
          // A rejected fallback records nothing and must never mark the resolved texture written or publish its old
          // pixels as current.
          bool volcado_motor = false;
          if (!hecho_3d) {
            if (!lecturas_diferidas_.empty()) {
              EmitirLecturasDiferidas(resuelta->imagen.serie);
            }
            if (escala != 1.0f && (encoger || otra_escala)) {
              Rechazar(32, "resolve exponent bias on a shrinking copy (a linear blit): not applied");
            }
            if (ms) {
              Rechazar(33, "a multisampled resolve could not be drawn (the multisampled copy shaders)");
            } else if (destino_render->comprimido || resuelta->imagen.comprimido) {
              Rechazar(66, "a compressed resolve could not be drawn and the copy/2D engine cannot read compressed images");
            } else {
              const auto emitir = [&] {
                // fh1_nativo_omitir_resueltas_repetidas: the copy engine or the 2D engine writes it from here on.
                MarcarGpu(kGpuCopias);
                AntesDeTransferir();
                Escribio(resuelta->imagen);
              };
              if (encoger) {
                emitir();
                const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), pedido_ancho, pedido_alto);
                const DkImageRect b = RectoH(resuelta->imagen, dx, dy, cabe_ancho, cabe_alto);
                dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, DkBlitFlag_FilterLinear, 0);
                MarcarTransferencia(1, destino_render, &resuelta->imagen, cabe_ancho, cabe_alto);
                volcado_motor = true;
              } else if (otra_escala) {
                // Dynamic resolution: a scaled target into a texture at the game's size (a read-back one): a linear blit.
                emitir();
                const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto);
                const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
                // The fallback when the stretching copy was refused: nearest (the 2D engine's linear filter on float formats is untried).
                dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, 0, 0);
                MarcarTransferencia(1, destino_render, &resuelta->imagen, ancho, alto);
                volcado_motor = true;
              } else if (destino_render->formato != resuelta->imagen.formato) {
                // Another format (the 7e3 scene into a 2_10_10_10 texture): the 2D engine converts, texel for texel.
                emitir();
                const DkImageRect a = RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto);
                const DkImageRect b = RectoH(resuelta->imagen, dx, dy, ancho, alto);
                dkCmdBufBlitImage(cmd, &origen_vista, &a, &destino_vista, &b, 0, 0);
                MarcarTransferencia(1, destino_render, &resuelta->imagen, ancho, alto);
                volcado_motor = true;
              } else {
                DkImageRect a, b;
                if (RectoMotorCopia(*destino_render, RectoH(*destino_render, uint32_t(x0), uint32_t(fy0), ancho, alto),
                                    resuelta->imagen, RectoH(resuelta->imagen, dx, dy, ancho, alto), a, b)) {
                  emitir();
                  dkCmdBufCopyImage(cmd, &origen_vista, &a, &destino_vista, &b, 0);
                  MarcarTransferencia(2, destino_render, &resuelta->imagen, a.width, a.height);
                  volcado_motor = true;
                } else {
                  Rechazar(68, "a copy-engine resolve rectangle does not fit both images");
                }
              }
            }
          }
          if (frontal_diferido) {
            if (frontal_.pendiente && frontal_.base != base_resuelta) {
              MaterializarFrontal();
            }
            if (!frontal_.pendiente || frontal_.base != base_resuelta) {
              OlvidarFrontalDirecto(base_resuelta);
              frontal_ = {true, base_resuelta, destino_render, resuelta, destino_render->ancho, destino_render->alto};
              ++frontales_ahorrados_;
            }
          }
          if (hecho_3d || volcado_motor) {
            if (!resuelta->escrita) {
              resuelta->escrita = true;
              InvalidarResueltasRapida();
            }
            ++resuelta->imagen.version;
            SombraMinimoResueltaEscrita(base_resuelta);
            if (!intercambio && !frontal_diferido) {
              ++copias_;
            }
            if (!frontal_diferido) {
              if (volcar_copia >= 0 && numero_copia == uint32_t(volcar_copia)) {
                VolcarImagen(*destino_render, numero_copia, "target");
                VolcarImagen(resuelta->imagen, numero_copia, "texture");
              }
              if (espera_lectura) {
                const uint32_t w_sync = encoger ? cabe_ancho : ancho;
                const uint32_t h_sync = encoger ? cabe_alto : alto;
                LeerResueltaSincrona(reg, resuelta->imagen, base_resuelta, dx, dy, w_sync, h_sync, pitch_destino,
                                     alto_destino);
              } else if (encoger) {
                LeerResuelta(reg, resuelta->imagen, x0, y0, dx, dy, cabe_ancho, cabe_alto);
              } else {
                LeerResuelta(reg, resuelta->imagen, x0, y0, dx, dy, ancho, alto);
              }
              if (volcado_motor || espera_lectura || copia_epoca_ == epoca_antes_copiar) {
                OlvidarEstado();
              }
            }
          } else {
            if (resuelta->escrita) {
              resuelta->escrita = false;
              InvalidarResueltasRapida();
            }
            OlvidarEstado();
          }
        }
      }
    }
  }
  // Xenos 64bpp color clears (k_16_16_16_16 = 5, k_16_16_16_16_FLOAT = 7, k_32_32_FLOAT = 15) store
  // the low 32 bits (R/G) in RB_COLOR_CLEAR_LO and the high 32 bits (B/A) in RB_COLOR_CLEAR; 32bpp
  // formats use only RB_COLOR_CLEAR (FH1RE patch 0011).
  const auto empaquetar_borrado_color = [&](uint32_t fmt) -> uint64_t {
    const bool es_64bpp = (fmt == 5u || fmt == 7u || fmt == 15u);
    return es_64bpp ? (uint64_t(reg.rb_color_clear_lo) | (uint64_t(reg.rb_color_clear) << 32))
                    : uint64_t(reg.rb_color_clear);
  };
  // fh1_nativo_saltar_borrados_repetidos: the target already holds that value and nothing has been drawn since.
  static const bool saltar_repetidos = REXCVAR_GET(fh1_nativo_saltar_borrados_repetidos);
  if (borrar_color && saltar_repetidos) {
    const uint64_t valor = empaquetar_borrado_color(formato_color);
    if (const EstadoBorrado* prev = BuscarBorradoPrevio(destino_render->serie);
        prev && prev->dibujos == dibujados_ && prev->valor == valor &&
        prev->Cubre(y0 + banda, y1 + banda, x0, x1)) {
      ++borrados_saltados_;
      borrar_color = false;
    }
  }
  if (borrar_color) {
    const uint64_t valor = empaquetar_borrado_color(formato_color);
    PonerBorradoPrevio(destino_render->serie) = {valor, dibujados_, y0 + banda, y1 + banda, x0, x1};
    ColorDeBorrado(formato_color, valor, destino_render->borrado_color);
    // Done when the target is next bound (EmpezarPase), resolved or painted, not now: the front buffer may still be
    // painted from it, and a later clear makes this one unnecessary.
    ++borrados_;
    if (BorradoDeBanda(*destino_render, y0 + banda, y1 + banda, x0, x1)) {
      // done: only the copied rows (the other bands of the untiled target are still to be resolved)
    } else {
      destino_render->contenido_invalido = false;  // whole target cleared: swapped-out pixels are no longer needed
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
  if (cubo_render_directo_.activo && cubo_render_directo_.destino_scratch == &destino) {
    MaterializarCuboRenderDirecto(&destino);
  }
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
  // A clearing 3-band swap (intercambio && !intercambio_sin_borrado) clears its already-served bands
  // [0..u.desde) one by one before the remaining bands [u.desde..u.hasta) are resolved; do not abort the
  // swap or restore remaining rows when clearing rows already handed off by the chain.
  const uint32_t carril_banda = destino.profundidad ? 1u : 0u;
  const CadenaBandas& u_banda = union_copia_[carril_banda];
  const bool borrado_de_cadena_intercambiada =
      u_banda.viva && u_banda.intercambio && !u_banda.intercambio_sin_borrado &&
      u_banda.origen_ptr == &destino && u_banda.serie_origen == destino.serie &&
      !destino.contenido_invalido && uint32_t(hasta) <= u_banda.desde;
  if (!borrado_de_cadena_intercambiada) {
    RestaurarContenido(destino, false);
  }
  HacerBorradoPendiente(destino);
  AsegurarTrabajo();
  EmitirCieloPendiente();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  AntesDe3D(&destino.serie, 1);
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
  peligros_.RegistrarEscrituraNoCopia(destino.serie);
  UnionBorrado(destino.serie, uint32_t(desde), uint32_t(hasta));
  ++borrados_de_banda_;
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the rows hold the clear value now
  OlvidarTrasBorrado();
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
  if (const EstadoBorrado* previo = BuscarBorradoPrevio(profundidad->serie);
      saltar_repetidos && previo && previo->dibujos == dibujados_ && previo->valor == reg.rb_depth_clear &&
      previo->Cubre(desde, hasta, izquierda, derecha)) {
    ++borrados_saltados_;
    return;
  }
  PonerBorradoPrevio(profundidad->serie) = {reg.rb_depth_clear, dibujados_, desde, hasta, izquierda, derecha};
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

bool RenderDk::LeerBorradoDibujado(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5],
                                   uint32_t mascaras, uint32_t cuenta, const float escala[2],
                                   const float desplazamiento[2], float pase, BorradoDibujado& b, bool z_exacta) {
  static const bool activo = REXCVAR_GET(fh1_dk_borrados_dibujados);
  constexpr uint32_t kPalabrasVertice = 7;
  if (!activo || p.vs->shader->huella != kHuellaVsBorrado || !cuenta || cuenta % 3 || cuenta > b.rects.size() * 3 ||
      claves[1] || claves[2] || claves[3]) {
    return false;
  }
  const uint32_t* r = p.registros;
  b.con_color = claves[0] && (mascaras & 0xF);
  if (b.con_color && (huella_ps != kHuellaPsBorrado || (mascaras & 0xF) != 0xF ||
                      (r[gr::XE_GPU_REG_RB_BLENDCONTROL0] & 0x1FFF1FFF) != 0x00010001)) {
    return false;
  }
  if (huella_ps) {  // no pixel may be discarded: alpha test (but "always") and alpha to mask
    const uint32_t control = r[gr::XE_GPU_REG_RB_COLORCONTROL];
    if (huella_ps != kHuellaPsBorrado || (((control >> 3) & 0x1) && (control & 0x7) != 7) || ((control >> 4) & 0x1)) {
      return false;
    }
  }
  // Depth and stencil: always pass, and replace or keep.
  const uint32_t control_z = claves[4] ? r[gr::XE_GPU_REG_RB_DEPTHCONTROL] : 0;
  const uint32_t estencil = r[gr::XE_GPU_REG_RB_STENCILREFMASK];
  b.con_z = (control_z & 0x6) == 0x6;
  b.con_estencil = control_z & 0x1;
  b.estencil = uint8_t(estencil & 0xFF);
  if (((control_z & 0x2) && ((control_z >> 4) & 0x7) != 7) || (control_z & 0x80) ||
      (b.con_estencil && (((control_z >> 8) & 0x7) != 7 || ((control_z >> 14) & 0x7) != 2 ||
                          ((estencil >> 16) & 0xFF) != 0xFF)) ||
      !(b.con_color || b.con_z || b.con_estencil)) {
    return false;
  }
  const uint32_t d0 = r[kRegFetch], d1 = r[kRegFetch + 1];  // the shader fetches slot 0 itself
  const uint32_t direccion = d0 & 0x1FFFFFFC;
  const uint32_t bytes = ((d1 >> 2) & 0xFFFFFF) * 4;
  if ((d0 & 0x3) != uint32_t(xenos::FetchConstantType::kVertex) || cuenta * kPalabrasVertice * 4 > bytes ||
      uint64_t(direccion) + bytes > kMemoriaFisica) {
    return false;
  }
  const uint8_t* datos = memoria_->TranslatePhysical(direccion);
  b.n = cuenta / 3;
  for (uint32_t i = 0; i < b.n; ++i) {
    float v[3][kPalabrasVertice];
    for (uint32_t k = 0; k < 3 * kPalabrasVertice; ++k) {
      uint32_t palabra;
      std::memcpy(&palabra, datos + (i * 3 * kPalabrasVertice + k) * 4, 4);
      v[k / kPalabrasVertice][k % kPalabrasVertice] =
          Flotante(xenos::GpuSwap(palabra, static_cast<xenos::Endian>(d1 & 0x3)));
    }
    if (!LeerRectanguloBorrado(v, escala, desplazamiento, pase, b.con_color, b.rects[i], z_exacta)) {
      return false;
    }
  }
  return true;
}

void RenderDk::PreverBorradoEntero(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5],
                                   uint32_t mascaras, uint32_t cuenta, float pase) {
  const uint32_t* r = p.registros;
  const uint32_t br = r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR];
  // Plain pixel positions only (as CalcularEncuadre reads them): no viewport transform, no window offset, scissor from 0,0.
  if ((r[gr::XE_GPU_REG_PA_CL_VTE_CNTL] & 0x3F) || (r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET] & 0x7FFF7FFF) ||
      (r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL] & 0x7FFF7FFF)) {
    return;
  }
  const float centro = (r[gr::XE_GPU_REG_PA_SU_VTX_CNTL] & 0x1) ? 0.0f : 0.5f;
  const float uno[2] = {1.0f, 1.0f}, desplazamiento[2] = {centro, centro};
  BorradoDibujado b;
  if (!LeerBorradoDibujado(p, huella_ps, claves, mascaras, cuenta, uno, desplazamiento, pase, b) || b.rects[0].x0 > 0 ||
      b.rects[0].y0 > 0) {
    return;
  }
  borrado_entero_ancho_ = uint32_t(std::min(float(b.rects[0].x1), float(br & 0x7FFF) * pase));
  borrado_entero_alto_ = uint32_t(std::min(float(b.rects[0].y1), float((br >> 16) & 0x7FFF) * pase));
  borrado_entero_color_ = b.con_color;
  borrado_entero_z_ = b.con_z;
}

void RenderDk::BorrarColorPorAlias(const PeticionDibujo& p, uint64_t huella_ps, uint32_t cuenta, uint32_t pitch) {
  const uint32_t* r = p.registros;
  const float centro = (r[gr::XE_GPU_REG_PA_SU_VTX_CNTL] & 0x1) ? 0.0f : 0.5f;
  const float uno[2] = {1.0f, 1.0f}, desplazamiento[2] = {centro, centro};
  const uint64_t claves[5] = {0, 0, 0, 0, 1};  // depth and stencil only
  BorradoDibujado b;
  if ((r[gr::XE_GPU_REG_PA_CL_VTE_CNTL] & 0x3F) || (r[gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET] & 0x7FFF7FFF) ||
      !LeerBorradoDibujado(p, huella_ps, claves, 0, cuenta, uno, desplazamiento, 1.0f, b, false) || b.n != 1 ||
      !b.con_z || !b.con_estencil) {
    static bool avisado = false;
    if (!avisado) {
      avisado = true;
      REXLOG_WARN("[deko3d] depth rectangle at colour base 000, pitch {}, not read as a colour clear", pitch);
    }
    return;
  }
  const uint32_t tl = r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_TL], br = r[gr::XE_GPU_REG_PA_SC_WINDOW_SCISSOR_BR];
  const RectanguloBorrado& q = b.rects[0];
  const int32_t x0 = std::max(q.x0, int32_t(tl & 0x7FFF)), y0 = std::max(q.y0, int32_t((tl >> 16) & 0x7FFF));
  const int32_t x1 = std::min(q.x1, int32_t(br & 0x7FFF)), y1 = std::min(q.y1, int32_t((br >> 16) & 0x7FFF));
  if (x1 <= x0 || y1 <= y0) {
    return;
  }
  const uint32_t formato = (r[gr::XE_GPU_REG_RB_COLOR_INFO] >> 16) & 0xF;
  const uint32_t valor = ValorDeAlias(q.z, b.estencil);
  const uint32_t muestras = MuestrasDeSuperficie(r[gr::XE_GPU_REG_RB_SURFACE_INFO]);
  // The rectangle is 4x: a 1x target of twice the pitch has its samples as pixels, a 4x one of the same pitch its pixels.
  const uint32_t pitches[2] = {2 * pitch, pitch | (muestras == 4 ? 0x8000u : muestras == 2 ? 0x4000u : 0u)};
  for (uint32_t i = 0; i < 2; ++i) {
    const auto it = destinos_.find((uint64_t(FormatoDestinoColor(formato)) << 16) | pitches[i]);
    if (it == destinos_.end()) {
      continue;
    }
    ImagenDk& destino = it->second;
    const int32_t e = i == 0 ? 2 : 1;
    ColorDeBorrado(formato, valor, destino.borrado_color);
    ++borrados_;
    if (!BorradoDeBanda(destino, y0 * e, y1 * e, x0 * e, x1 * e)) {
      destino.contenido_invalido = false;  // cleared whole when it is next bound or resolved
      destino.borrado_pendiente = true;
    }
  }
}

bool RenderDk::BorradoPorRectangulos(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5],
                                     uint32_t mascaras, uint32_t cuenta, const float viewport[6],
                                     const EncuadreRenut& renut, const DkScissor& tijera) {
  BorradoDibujado b;
  if (!renut.pantalla || viewport[4] != 0.0f || viewport[5] != 1.0f ||
      !LeerBorradoDibujado(p, huella_ps, claves, mascaras, cuenta, renut.escala, renut.desplazamiento, pase_escala_, b)) {
    return false;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  DesactivarTiledCache(true);  // the pass's next draws turn it on again
  for (uint32_t i = 0; i < b.n; ++i) {
    const RectanguloBorrado& q = b.rects[i];
    const int32_t x0 = std::max(q.x0, int32_t(tijera.x)), y0 = std::max(q.y0, int32_t(tijera.y));
    const int32_t x1 = std::min(q.x1, int32_t(tijera.x + tijera.width));
    const int32_t y1 = std::min(q.y1, int32_t(tijera.y + tijera.height));
    if (x1 <= x0 || y1 <= y0) {
      continue;
    }
    const DkScissor zona = {uint32_t(x0), uint32_t(y0), uint32_t(x1 - x0), uint32_t(y1 - y0)};
    dkCmdBufSetScissors(cmd, 0, &zona, 1);
    if (b.con_color) {
      dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, q.color[0], q.color[1], q.color[2], q.color[3]);
    }
    if (b.con_z || b.con_estencil) {
      dkCmdBufClearDepthStencil(cmd, b.con_z, q.z, b.con_estencil ? 0xFF : 0, b.estencil);
    }
  }
  dkCmdBufSetScissors(cmd, 0, &tijera, 1);
  ++borrados_dibujados_;
  return true;
}

void RenderDk::HacerBorradoPendiente(ImagenDk& destino) {
  if (!destino.borrado_pendiente) {
    return;
  }
  AntesDeCambiarDestino(&destino);
  destino.borrado_pendiente = false;
  AsegurarTrabajo();
  EmitirCieloPendiente();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  AntesDe3D(&destino.serie, 1);
  MarcarGpu(kGpuBorrados);
  const DkImageView vista = VistaCompleta(destino.imagen);
  if (destino.profundidad) {
    dkCmdBufBindRenderTargets(nucleo_.comandos(), nullptr, 0, &vista);
  } else {
    dkCmdBufBindRenderTarget(nucleo_.comandos(), &vista, nullptr);
  }
  FijarMuestras(destino.muestras);
  BorrarFilas(destino, 0, 0, AltoDeBorrado(destino));
  OlvidarTrasBorrado();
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
  g_.tijera = tijera;
  estado_sucio_pendiente_ |= kEstadoSucioEncuadre;
  if (destino.profundidad) {
    // The clear also sets the ZCULL data of the bound depth (deko3d).
    dkCmdBufClearDepthStencil(cmd, true, destino.borrado_z, 0xFF, destino.borrado_estencil);
  } else {
    const float* c = destino.borrado_color;
    dkCmdBufClearColorFloat(cmd, i, DkColorMask_RGBA, c[0], c[1], c[2], c[3]);
  }
  peligros_.RegistrarEscrituraNoCopia(destino.serie);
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
    DesactivarTiledCache(true);
    BorrarFilas(destino, i, desde, hasta_banda);  // the target is bound in the current pass
    if (pase_admite_tiled_cache_) {
      const int32_t min_dibujos = hot_.tiled_cache_min_dibujos;
      if (min_dibujos <= 1 || dibujos_en_pase_ >= uint32_t(min_dibujos)) {
        ActivarTiledCache();
      }
    }
    return;
  }
  AntesDeCambiarDestino(&destino);
  AsegurarTrabajo();
  EmitirCieloPendiente();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  AntesDe3D(&destino.serie, 1);
  MarcarGpu(kGpuBorrados);
  const DkImageView vista = VistaCompleta(destino.imagen);
  if (destino.profundidad) {
    dkCmdBufBindRenderTargets(nucleo_.comandos(), nullptr, 0, &vista);
  } else {
    dkCmdBufBindRenderTarget(nucleo_.comandos(), &vista, nullptr);
  }
  FijarMuestras(destino.muestras);
  BorrarFilas(destino, 0, desde, hasta_banda);
  OlvidarTrasBorrado();
}

bool RenderDk::CopiarFrontalA(ImagenDk& origen, ImagenDk& destino, uint32_t ancho, uint32_t alto) {
  if (Copiar3D(origen, 0, 0, ancho, alto, destino, 0, 0)) {
    return true;
  }
  if (origen.comprimido || destino.comprimido) {
    Avisar(66, "a compressed front-buffer copy could not be drawn (the copy engine cannot read compressed images)");
    return false;
  }
  DkImageRect a, b;
  if (!RectoMotorCopia(origen, RectoH(origen, 0, 0, ancho, alto), destino, RectoH(destino, 0, 0, ancho, alto), a, b)) {
    Avisar(68, "a front-buffer copy rectangle does not fit both images");
    return false;
  }
  Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
  AsegurarTrabajo();
  MarcarGpu(kGpuCopias);
  AntesDeTransferir();
  const DkImageView origen_vista = VistaCompleta(origen.imagen);
  const DkImageView destino_vista = VistaCompleta(destino.imagen);
  dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &a, &destino_vista, &b, 0);
  MarcarTransferencia(3, nullptr, nullptr, a.width, a.height);
  return true;
}

void RenderDk::OlvidarFrontalDirecto(uint32_t base) {
  for (FrontalDirecto& d : frontales_directos_) {
    if (d.valido && d.base == base) {
      d = {};
    }
  }
}

// Default lazy front: no eager full-screen copy when the painted target is about to change. Drop the direct record
// and invalidate the resolved texture so its stale pixels can never be returned; frontales_obsoletas_ is kept so a
// later sample still starts the 120-frame eager cooldown.
void RenderDk::DescartarFrontalDirecto(FrontalDirecto& d) {
  if (!d.valido) {
    return;
  }
  const uint32_t base = d.base;
  const ImagenDk* resuelta_ptr = d.resuelta_ptr;
  const uint64_t serie_resuelta = d.serie_resuelta;
  d = {};
  if (const auto it = resueltas_.find(base);
      it != resueltas_.end() && &it->second.imagen == resuelta_ptr && it->second.imagen.viva &&
      it->second.imagen.serie == serie_resuelta) {
    if (it->second.escrita) {
      it->second.escrita = false;
      InvalidarResueltasRapida();
    }
  }
}

void RenderDk::AntesDeCambiarDestino(const ImagenDk* destino) {
  if (cubo_render_directo_.activo && cubo_render_directo_.destino_scratch == destino) {
    MaterializarCuboRenderDirecto(destino);
  }
  if (frontal_.pendiente && frontal_.destino == destino) {
    MaterializarFrontal();
  }
  static const bool estricto = REXCVAR_GET(fh1_dk_frontal_directo_estricto);
  for (FrontalDirecto& d : frontales_directos_) {
    if (d.valido && d.destino_ptr == destino) {
      if (estricto) {
        MaterializarFrontalDirecto(d);
      } else {
        DescartarFrontalDirecto(d);
      }
    }
  }
}

bool RenderDk::MaterializarFrontalDirecto(FrontalDirecto& d) {
  if (!d.valido) {
    return true;
  }
  const FrontalDirecto copia = d;
  d = {};
  if (copia.base == frontales_obsoletas_[0]) frontales_obsoletas_[0] = 0;
  if (copia.base == frontales_obsoletas_[1]) frontales_obsoletas_[1] = 0;
  ImagenDk* destino = nullptr;
  for (auto& [clave, img] : destinos_) {
    if (&img == copia.destino_ptr) {
      destino = &img;
      break;
    }
  }
  Resuelta* resuelta = nullptr;
  if (const auto it = resueltas_.find(copia.base);
      it != resueltas_.end() && &it->second.imagen == copia.resuelta_ptr) {
    resuelta = &it->second;
  }
  const bool identidad = destino && resuelta && destino->viva && destino->serie == copia.serie_destino &&
                         destino->escritura == copia.escritura_destino && resuelta->imagen.viva &&
                         resuelta->imagen.serie == copia.serie_resuelta && copia.ancho && copia.alto &&
                         copia.ancho <= destino->ancho && copia.alto <= destino->alto &&
                         copia.ancho <= resuelta->imagen.ancho && copia.alto <= resuelta->imagen.alto;
  if (!identidad) {
    // The target changed, was parked/destroyed or the resolved texture was recycled: its pixels cannot be recovered.
    // Never leave the stale resolved image marked written.
    if (resuelta && resuelta->imagen.viva && resuelta->imagen.serie == copia.serie_resuelta) {
      resuelta->escrita = false;
      InvalidarResueltasRapida();
    }
    return false;
  }
  ++frontales_copiados_;
  if (!CopiarFrontalA(*destino, resuelta->imagen, copia.ancho, copia.alto)) {
    resuelta->escrita = false;
    InvalidarResueltasRapida();
    return false;
  }
  resuelta->escrita = true;
  ++resuelta->imagen.version;
  InvalidarResueltasRapida();
  SombraMinimoResueltaEscrita(copia.base);
  return true;
}

bool RenderDk::MaterializarFrontalDirectoBase(uint32_t base) {
  for (FrontalDirecto& d : frontales_directos_) {
    if (d.valido && d.base == base) {
      return MaterializarFrontalDirecto(d);
    }
  }
  return false;
}

void RenderDk::AntesDeSoltarDestino(const ImagenDk* destino) {
  if (cubo_render_directo_.activo &&
      (cubo_render_directo_.destino_scratch == destino ||
       (destino && cubo_render_directo_.serie_cubo == destino->serie))) {
    MaterializarCuboRenderDirecto(nullptr);
  }
  if (frontal_.pendiente && frontal_.destino == destino) {
    MaterializarFrontal();
  }
  for (FrontalDirecto& d : frontales_directos_) {
    if (!d.valido) {
      continue;
    }
    if (d.destino_ptr == destino) {
      static const bool estricto = REXCVAR_GET(fh1_dk_frontal_directo_estricto);
      if (estricto) {
        MaterializarFrontalDirecto(d);
      } else {
        DescartarFrontalDirecto(d);
      }
    } else if (d.resuelta_ptr == destino) {
      // Its resolved texture goes: no place to recover the directly presented pixels into.
      if (d.base == frontales_obsoletas_[0]) frontales_obsoletas_[0] = 0;
      if (d.base == frontales_obsoletas_[1]) frontales_obsoletas_[1] = 0;
      d = {};
    }
  }
}

void RenderDk::MaterializarFrontal() {
  if (!frontal_.pendiente) {
    return;
  }
  frontal_.pendiente = false;
  if (union_copia_[0].viva && union_copia_[0].frontal && union_copia_[0].origen_ptr == frontal_.destino) {
    union_copia_[0].viva = false;
    union_copia_[0].frontal = false;
  }
  OlvidarFrontalDirecto(frontal_.base);
  if (frontales_obsoletas_[0] == frontal_.base) frontales_obsoletas_[0] = 0;
  if (frontales_obsoletas_[1] == frontal_.base) frontales_obsoletas_[1] = 0;
  ++frontales_copiados_;
  ImagenDk& destino = frontal_.resuelta->imagen;
  if (!CopiarFrontalA(*frontal_.destino, destino, frontal_.ancho, frontal_.alto)) {
    // The lazy resolve marked the resolved texture written although its pixels were never copied: never return stale.
    frontal_.resuelta->escrita = false;
    InvalidarResueltasRapida();
  }
}

void RenderDk::IntercambiarImagenes(ImagenDk& destino, ImagenDk& resuelta) {
  if (!lecturas_diferidas_.empty()) {
    EmitirLecturasDiferidas(destino.serie);
    EmitirLecturasDiferidas(resuelta.serie);
  }
  AntesDeCambiarDestino(&destino);
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  std::swap(destino.imagen, resuelta.imagen);
  std::swap(destino.memoria, resuelta.memoria);
  std::swap(destino.serie, resuelta.serie);  // the descriptors go with their image
  std::swap(destino.vista_cache_serie, resuelta.vista_cache_serie);
  std::swap(destino.vista_cache_swz, resuelta.vista_cache_swz);
  std::swap(destino.vista_cache_ranura, resuelta.vista_cache_ranura);
  std::swap(destino.rastrear_peligros, resuelta.rastrear_peligros);
  std::swap(destino.comprimido, resuelta.comprimido);
  // fh1_nativo_omitir_resueltas_repetidas: neither slot holds what it copied last (the write stamp stays with the image,
  // the record with the slot), so both forget theirs and take a new stamp.
  destino.ultima_copia = ImagenDk::UltimaCopia{};
  resuelta.ultima_copia = ImagenDk::UltimaCopia{};
  Escribio(destino);
  Escribio(resuelta);
  ++generacion_resueltas_;  // only resolved-texture entries swap images; static memory textures stay cached
  BorrarBorradoPrevio(destino.serie);  // the target holds another image: its last clear no longer holds
  OlvidarEstado();  // the bound target, if it was this one, is another image now
  // Ensure the next 3D draw/clear/sample emits a Fragments | Image (| Zcull) barrier: prior ROP writes to the
  // swapped-out target must reach texture units, and prior texture reads of the swapped-in image must drain before clear.
  copia3d_pendiente_ = true;
  trabajo_3d_sin_barrera_ = true;
  rop_sin_barrera_ = true;
  n_copias_cadena_ = 0;
  invalidar_zcull_ |= destino.profundidad;
  ++intercambios_;
}

void RenderDk::RestaurarContenido(ImagenDk& destino, bool para_resolver) {
  if (!para_resolver) {
    // Safety guard: if a draw binds a target in the middle of a swapped 3-band chain before all bands were cleared,
    // restore the remaining uncleared rows from the swapped resolved texture and disable the pattern.
    const uint32_t carril = destino.profundidad ? 1u : 0u;
    CadenaBandas& u = union_copia_[carril];
    if (u.viva && u.intercambio && !u.intercambio_sin_borrado && u.origen_ptr == &destino && u.desde < u.hasta &&
        u.destino_ptr && u.destino_ptr->viva) {
      const uint32_t desde = u.desde;
      const uint32_t hasta = std::min(u.hasta, destino.alto);
      ImagenDk* fuente_bandas = u.destino_ptr;
      const uint32_t base_bandas = u.base_destino;
      u.viva = false;
      u.intercambio = false;
      u.intercambio_sin_borrado = false;
      u.frontal = false;
      for (CadenaBandas& pat : patron_[carril]) {
        if (pat.viva && pat.origen_ptr == &destino &&
            ((base_bandas != 0 && pat.base_destino == base_bandas) || pat.destino_ptr == fuente_bandas)) {
          pat.viva = false;
        }
      }
      if (hasta > desde) {
        Copiar3D(*fuente_bandas, 0, desde, destino.ancho, hasta - desde, destino, 0, desde, 1.0f);
        BorrarBorradoPrevio(destino.serie);
        invalidar_zcull_ |= destino.profundidad;
        ++restauraciones_;
      }
    }
  }
  if (!destino.contenido_invalido) {
    return;
  }
  destino.contenido_invalido = false;
  {
    const uint32_t carril = destino.profundidad ? 1u : 0u;
    CadenaBandas& u = union_copia_[carril];
    if (u.viva && u.intercambio_sin_borrado && u.origen_ptr == &destino) {
      u.viva = false;
      u.intercambio = false;
      u.intercambio_sin_borrado = false;
    }
  }
  const auto it = resueltas_.find(destino.resuelta_base);
  if (it == resueltas_.end() || it->second.imagen.ancho != destino.ancho || it->second.imagen.alto != destino.alto ||
      (it->second.imagen.formato != destino.formato && !(it->second.imagen.z_en_color && destino.profundidad)) ||
      it->second.imagen.escala != destino.escala) {
    return;  // unknown where it went: the target keeps what it has, as the Vulkan path
  }
  // fh1_nativo_sombra_minimo: the car pass of the shadow map, drawn over a cleared target instead.
  if (!para_resolver && SombraMinimoEnVezDeRestaurar(destino)) {
    return;
  }
  // Learned per resolved texture and per-frame resolve slot: swapping this resolve without a clear forced an immediate
  // full restore copy plus extra ZCULL & texture cache invalidations (e.g. 1DAC5000's mid-scene depth resolve, while
  // its end-of-scene depth resolve can still zero-copy swap cleanly).
  const uint32_t bit_mascara = 1u << std::min<uint32_t>(destino.resuelta_indice_swap, 31u);
  const uint32_t mascara_antes = it->second.no_intercambiar_mascara;
  const bool bit_nuevo = (mascara_antes & bit_mascara) == 0;
  it->second.no_intercambiar_mascara = mascara_antes | bit_mascara;
  if (aviso_mascara_fotograma_ != fotograma_ &&
      (bit_nuevo || aviso_mascara_fotograma_ == UINT64_MAX ||
       fotograma_ - aviso_mascara_fotograma_ >= 600)) {
    aviso_mascara_fotograma_ = fotograma_;
    REXLOG_INFO("[deko3d] mask restore: base {:08X} {}x{} depth {} slot {} mask {:08X} -> {:08X} frame {}",
                destino.resuelta_base, destino.ancho, destino.alto, destino.profundidad ? "yes" : "no",
                destino.resuelta_indice_swap, mascara_antes, it->second.no_intercambiar_mascara, fotograma_);
  }
  AsegurarTrabajo();
  EmitirCieloPendiente();
  UnionBorrado(destino.serie, 0, destino.alto);  // the target is written whole
  if (!Copiar3D(it->second.imagen, 0, 0, destino.ancho, destino.alto, destino, 0, 0)) {
    if (destino.comprimido || it->second.imagen.comprimido) {
      Avisar(67, "a compressed target restore could not be drawn (the copy engine cannot read compressed images)");
      destino.contenido_invalido = true;
      return;
    }
    DkImageRect a, b;
    if (!RectoMotorCopia(it->second.imagen, RectoH(it->second.imagen, 0, 0, destino.ancho, destino.alto), destino,
                         RectoH(destino, 0, 0, destino.ancho, destino.alto), a, b)) {
      Avisar(68, "a target restore rectangle does not fit both images");
      destino.contenido_invalido = true;
      return;
    }
    Escribio(destino);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    const DkImageView origen_vista = VistaCompleta(it->second.imagen.imagen);
    const DkImageView destino_vista = VistaCompleta(destino.imagen);
    dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &a, &destino_vista, &b, 0);
    MarcarTransferencia(4, &it->second.imagen, &destino, a.width, a.height);
  }
  BorrarBorradoPrevio(destino.serie);
  invalidar_zcull_ |= destino.profundidad;
  destino.alto_borrado = destino.alto;  // all of it holds the texture's content now: no band left
  destino.banda_sucia = false;
  ++restauraciones_;
  OlvidarEstado();
}

// Depth to a resolved texture of the host depth format, which the draws sample as k_24_8: the Vulkan path's
// CopiarProfundidad without the scaled shadow map. A whole target resolved to a texture of its size and format (the
// 1600x1600 shadow maps, 1024x1024 cascades, and 3-band 1280x720 scene depth) swaps images instead of copying
// (fh1_nativo_resolver_sin_copia), with or without the clear (fh1_nativo_intercambiar_sin_borrado); the target gets
// its content back if the game draws on it again first.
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
      if (!im.EsZ() || im.ancho != pitch_destino || im.alto != alto_destino || base <= direccion) {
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
#ifndef FH1_REPLAY
  const uint32_t bytes_z = pitch_destino * alto_destino * 4u;
  const bool espera_z = forza::readback_wait::MatchesDepth(base, bytes_z) ||
                        (base != (reg.rb_copy_dest_base & 0x1FFFFFFFu) &&
                         forza::readback_wait::MatchesDepth(reg.rb_copy_dest_base & 0x1FFFFFFFu, bytes_z));
#else
  const bool espera_z = false;
#endif
  // A copy no swap can replace goes to R32F: no gl_FragDepth (0.35 ms instead of 0.76 at 1280x720). Every fetch of a
  // depth resolve is unfiltered, and D24 -> float -> D24 gives each value back, so what they read is the same
  // (tools/tests/run_z_r32f_test.sh).
  static const bool copias_r32 = REXCVAR_GET(fh1_dk_copias_z_r32f) && REXCVAR_GET(fh1_dk_conservar_resueltas);
  bool z_en_color = false, sin_r32 = false, era_r32 = false;
  uint32_t mascara_swap = 0;
  uint64_t fotograma_resolucion = UINT64_MAX;
  uint8_t indice_resolucion = 0;
  const bool cubre = x0 == 0 && y0 + banda == 0 && dx == 0 && dy == 0 && x1 >= int32_t(ancho_textura) &&
                     y1 + banda >= int32_t(alto_destino) && profundidad->ancho >= ancho_textura &&
                     profundidad->alto >= alto_destino;
  // Its two images (Z24S8 and R32F) share the record of its resolves: the one resolved last has the newest.
  const Resuelta* registro = nullptr;
  const auto it_actual = resueltas_.find(base);
  if (it_actual != resueltas_.end() && it_actual->second.imagen.EsZ()) {
    registro = &it_actual->second;
  } else {
    const auto orden = [](const Resuelta& r) {
      return std::tuple(r.fotograma_resolucion + 1, r.indice_resolucion_fotograma, r.no_intercambiar_mascara);
    };
    for (auto [a, b] = resueltas_aparcadas_.equal_range(base); a != b; ++a) {
      const Resuelta& r = a->second;
      if (r.imagen.EsZ() && r.imagen.ancho == ancho_textura && r.imagen.alto == alto_destino &&
          r.imagen.escala == profundidad->escala && (!registro || orden(r) > orden(*registro))) {
        registro = &r;
      }
    }
  }
  if (registro) {
    era_r32 = registro->imagen.z_en_color;
    sin_r32 = registro->sin_r32;
    mascara_swap = registro->no_intercambiar_mascara;
    fotograma_resolucion = registro->fotograma_resolucion;
    indice_resolucion = registro->indice_resolucion_fotograma;
  }
  if (copias_r32 && !espera_z && !sin_r32 && profundidad->muestras <= 1) {
    const uint32_t indice = fotograma_resolucion != fotograma_ ? 0u : std::min<uint32_t>(indice_resolucion + 1u, 31u);
    // Whole: when this resolve of the frame has shown it cannot be swapped. A narrower one: from the texture's first.
    z_en_color = cubre ? !borrara && ((mascara_swap >> indice) & 1u) != 0
                       : uint32_t(x1 - x0) < ancho_textura && (era_r32 || !registro);
  }
  Resuelta* resuelta = ObtenerResuelta(base, ancho_textura, alto_destino, formato_textura, false, true, 0,
                                       profundidad->escala,  // dynamic resolution: a depth texture at its target's scale
                                       z_en_color);
  const ImagenDk* resto = nullptr;
  if (resuelta) {
    resuelta->sin_r32 = sin_r32;
    resuelta->no_intercambiar_mascara = mascara_swap;
    resuelta->fotograma_resolucion = fotograma_resolucion;
    resuelta->indice_resolucion_fotograma = indice_resolucion;
    if (era_r32 && !z_en_color && !cubre) {
      resto = AparcadaR32(base, resuelta->imagen);
    }
  }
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
  if (x1 > int32_t(profundidad->ancho) || y1 + banda > int32_t(profundidad->alto)) {
    static bool avisado_z = false;
    if (!avisado_z) {
      avisado_z = true;
      REXLOG_WARN("[deko3d] depth resolve asks for {}x{} (band {}), exceeding depth target {}x{} (pitch {})",
                  x1, y1 + banda, banda, profundidad->ancho, profundidad->alto, pitch);
    }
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
  const bool cont_sin_borrado_z =
      EsContinuacionIntercambioSinBorrado(*profundidad, resuelta->imagen, uint32_t(x0), uint32_t(y0 + banda), ancho,
                                          alto, dx, dy, 1.0f, borrara);
  if (!cont_sin_borrado_z) {
    RestaurarContenido(*profundidad, true);
  }
  if (y1 + banda > 0) {
    profundidad->alto_usado = std::max(profundidad->alto_usado, std::min(uint32_t(y1 + banda), profundidad->alto));
  }
  HacerBorradoPendiente(*profundidad);
  CompletarBanda(*profundidad, uint32_t(std::max(y1 + banda, 0)), false, 0);
  static const bool sin_copia = REXCVAR_GET(fh1_nativo_resolver_sin_copia);
  if (x0 == 0 && y0 + banda == 0) {
    if (resuelta->fotograma_resolucion != fotograma_) {
      resuelta->fotograma_resolucion = fotograma_;
      resuelta->indice_resolucion_fotograma = 0;
    } else if (resuelta->indice_resolucion_fotograma < 31) {
      ++resuelta->indice_resolucion_fotograma;
    }
  }
  const uint8_t idx_res_z = resuelta->indice_resolucion_fotograma;
  const bool sin_borrado_z = REXCVAR_GET(fh1_nativo_intercambiar_sin_borrado) &&
                             ((resuelta->no_intercambiar_mascara & (1u << idx_res_z)) == 0);
  const bool entero = x0 == 0 && y0 + banda == 0 && dx == 0 && dy == 0 && ancho == profundidad->ancho &&
                      alto == profundidad->alto && resuelta->imagen.ancho == profundidad->ancho &&
                      resuelta->imagen.alto == profundidad->alto && resuelta->imagen.formato == profundidad->formato &&
                      resuelta->imagen.escala == profundidad->escala;
  if (sin_copia && entero && profundidad->muestras <= 1 && (borrara || sin_borrado_z)) {
    IntercambiarImagenes(*profundidad, resuelta->imagen);
    profundidad->contenido_invalido = true;  // its content is in the texture now
    profundidad->resuelta_base = base;
    profundidad->resuelta_indice_swap = idx_res_z;
    if (!resuelta->escrita) {
      resuelta->escrita = true;
      InvalidarResueltasRapida();
    }
    ++resuelta->imagen.version;
    SombraMinimoResueltaEscrita(base);
    SombraMinimoTrasIntercambio(*profundidad, base, borrara);
    if (espera_z) {
      LeerProfundidadSincrona(reg, resuelta->imagen, base, dx, dy, ancho, alto, pitch_destino, alto_destino,
                              formato_textura == 23);
    }
    return;
  }
  const bool puede_intercambiar = sin_copia && profundidad->muestras <= 1 &&
                                  resuelta->imagen.ancho == profundidad->ancho &&
                                  resuelta->imagen.alto == profundidad->alto &&
                                  resuelta->imagen.formato == profundidad->formato &&
                                  resuelta->imagen.escala == profundidad->escala;
  bool intercambio = false;
  bool hizo_copy_engine = false;
  const uint64_t epoca_antes_copiar_z = copia_epoca_;
  // On the 3D engine (gl_FragDepth): compressed depth must not go through the copy engine.
  if (!Copiar3DBandas(*profundidad, uint32_t(x0), uint32_t(y0 + banda), ancho, alto, resuelta->imagen, dx, dy, 1.0f,
                      borrara, puede_intercambiar, &intercambio, base, false, nullptr, sin_borrado_z, resto)) {
    SombraMinimoCopiaDesde(*profundidad);
    if (profundidad->muestras > 1) {
      Rechazar(33, "a multisampled depth resolve could not be drawn (the multisampled copy shaders)");
      if (resuelta->escrita) {
        resuelta->escrita = false;
        InvalidarResueltasRapida();
      }
      return;
    }
    if (profundidad->comprimido || resuelta->imagen.comprimido) {
      Rechazar(66, "a compressed depth resolve could not be drawn (the copy engine cannot read compressed depth)");
      if (resuelta->escrita) {
        resuelta->escrita = false;
        InvalidarResueltasRapida();
      }
      return;
    }
    DkImageRect a, b;
    if (!RectoMotorCopia(*profundidad, RectoH(*profundidad, uint32_t(x0), uint32_t(y0 + banda), ancho, alto),
                         resuelta->imagen, RectoH(resuelta->imagen, dx, dy, ancho, alto), a, b)) {
      Rechazar(68, "a depth resolve copy rectangle does not fit both images");
      if (resuelta->escrita) {
        resuelta->escrita = false;
        InvalidarResueltasRapida();
      }
      return;
    }
    if (!lecturas_diferidas_.empty()) {
      EmitirLecturasDiferidas(resuelta->imagen.serie);
    }
    Escribio(resuelta->imagen);  // fh1_nativo_omitir_resueltas_repetidas: the copy engine writes it
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    const DkImageView origen_vista = VistaCompleta(profundidad->imagen);
    const DkImageView destino_vista = VistaCompleta(resuelta->imagen.imagen);
    dkCmdBufCopyImage(nucleo_.comandos(), &origen_vista, &a, &destino_vista, &b, 0);
    MarcarTransferencia(5, profundidad, &resuelta->imagen, a.width, a.height);
    hizo_copy_engine = true;
  } else if (intercambio) {
    if (sin_borrado_z) {
      profundidad->resuelta_indice_swap = idx_res_z;
    }
  } else {
    SombraMinimoCopiaDesde(*profundidad);
  }
  if (!resuelta->escrita) {
    resuelta->escrita = true;
    InvalidarResueltasRapida();
  }
  ++resuelta->imagen.version;
  SombraMinimoResueltaEscrita(base);
  if (!intercambio) {
    ++copias_;
  }
  if (espera_z) {
    LeerProfundidadSincrona(reg, resuelta->imagen, base, dx, dy, ancho, alto, pitch_destino, alto_destino,
                            formato_textura == 23);
  }
  if (hizo_copy_engine || espera_z || copia_epoca_ == epoca_antes_copiar_z) {
    OlvidarEstado();
  }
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
  BorrarBorradoPrevio(destino.serie);  // not the game's clear: its next one cannot be skipped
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
  // Defer CopyImageToBuffer to CerrarTrabajo() (or right before this image is overwritten/destroyed) so all
  // small 64x64 read-backs in a frame run together behind ONE transfer barrier instead of ~7.5 mid-frame Full stalls.
  lecturas_diferidas_.push_back({imagen.imagen, imagen.serie, offset, dx, dy, ancho, alto});
  l.pendientes.push_back({offset, reg.rb_copy_dest_base, x0, y0, ancho, alto, reg.rb_copy_dest_pitch & 0x3FFF,
                          (reg.rb_copy_dest_pitch >> 16) & 0x3FFF, reg.rb_copy_dest_info,
                          dr_lecturas_congeladas_ != 0});  // just after a change of scale the game does not get it (no flash)
  if (lecturas_hechas_++ == 0) {
    REXLOG_INFO("[deko3d] read-back of resolved textures of up to {} texels (the first: {:08X}, {}x{})",
                maximo, reg.rb_copy_dest_base, ancho, alto);
  }
}

void RenderDk::EmitirLecturasDiferidas(uint64_t solo_serie) {
  if (lecturas_diferidas_.empty()) {
    return;
  }
  bool hay_alguna = (solo_serie == 0);
  if (!hay_alguna) {
    for (const LecturaDiferida& d : lecturas_diferidas_) {
      if (d.serie == solo_serie) {
        hay_alguna = true;
        break;
      }
    }
    if (!hay_alguna) {
      return;
    }
  }
  AsegurarTrabajo();
  MarcarGpu(kGpuCopias);
  AntesDeTransferir();
  DkCmdBuf cmd = nucleo_.comandos();
  size_t escribir = 0;
  for (size_t i = 0; i < lecturas_diferidas_.size(); ++i) {
    const LecturaDiferida& d = lecturas_diferidas_[i];
    if (solo_serie == 0 || d.serie == solo_serie) {
      const DkImageView vista = VistaCompleta(d.imagen);
      const DkImageRect rect = {d.dx, d.dy, 0, d.ancho, d.alto, 1};
      const DkCopyBuf destino = {lectura_gpu_ + d.offset, d.ancho * 4, d.ancho * 4 * d.alto};
      dkCmdBufCopyImageToBuffer(cmd, &vista, &rect, &destino, 0);
      MarcarTransferencia(6, nullptr, nullptr, d.ancho, d.alto);
    } else {
      if (escribir != i) {
        lecturas_diferidas_[escribir] = d;
      }
      ++escribir;
    }
  }
  lecturas_diferidas_.resize(escribir);
}

uint8_t* RenderDk::AsegurarBloqueLecturaSincrona(uint32_t bytes, DkGpuAddr& gpu_addr) {
  // Start at >= 4 MiB (covers both 1280x720 = 3600 KiB and 1024x1024 = 4096 KiB) so the first read-back does not
  // allocate 3600 KiB and immediately wait-idle + destroy + reallocate 4096 KiB on the next copy.
  constexpr uint32_t kMinBloqueLecturaSincrona = 4u << 20;
  const uint32_t pedido = std::max(bytes, kMinBloqueLecturaSincrona);
  const uint32_t aligned = (pedido + DK_MEMBLOCK_ALIGNMENT - 1u) & ~(DK_MEMBLOCK_ALIGNMENT - 1u);
  if (lectura_sincrona_bloque_ && lectura_sincrona_bytes_ >= aligned) {
    gpu_addr = lectura_sincrona_gpu_;
    return lectura_sincrona_cpu_;
  }
  deko::Dispositivo& disp = proveedor_.dispositivo();
  if (lectura_sincrona_bloque_) {
    if (nucleo_.TrabajoAbierto()) {
      CerrarTrabajo();
    }
    nucleo_.EsperarGpu();
    disp.DestruirBloque(lectura_sincrona_bloque_);
    lectura_sincrona_bloque_ = nullptr;
    lectura_sincrona_cpu_ = nullptr;
    lectura_sincrona_gpu_ = 0;
    lectura_sincrona_bytes_ = 0;
    AsegurarTrabajo();
    OlvidarEstado();
  }
  lectura_sincrona_bloque_ = disp.CrearBloque(
      aligned, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached, "sync read-back");
  if (!lectura_sincrona_bloque_) {
    gpu_addr = 0;
    return nullptr;
  }
  lectura_sincrona_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(lectura_sincrona_bloque_));
  lectura_sincrona_gpu_ = dkMemBlockGetGpuAddr(lectura_sincrona_bloque_);
  lectura_sincrona_bytes_ = aligned;
  gpu_addr = lectura_sincrona_gpu_;
  return lectura_sincrona_cpu_;
}

void RenderDk::LeerResueltaSincrona(const RegistrosCopia& reg, const ImagenDk& imagen, uint32_t base_resuelta,
                                    uint32_t dx, uint32_t dy, uint32_t ancho, uint32_t alto, uint32_t pitch_destino,
                                    uint32_t alto_destino) {
  if (!memoria_ || !ancho || !alto) {
    return;
  }
  const uint64_t t0_sync = deko::AhoraNs();
  const bool medio = imagen.formato == DkImageFormat_RGBA16_Float;
  if (!medio && imagen.formato != DkImageFormat_RGBA8_Unorm && imagen.formato != DkImageFormat_RGB10A2_Unorm) {
    return;
  }
  // A biased 8888 or 2101010 resolve lives in a float image too (ObtenerResuelta): its guest texels are 4 bytes.
  if (medio && FormatoResuelta((reg.rb_copy_dest_info >> 7) & 0x3F) != DkImageFormat_RGBA16_Float) {
    return;
  }
  const DkImageRect rect = RectoH(imagen, dx, dy, ancho, alto);
  if (!rect.width || !rect.height) {
    return;
  }
  const uint32_t bytes_fila = rect.width * (medio ? 8u : 4u);
  const uint32_t bytes = bytes_fila * rect.height;
  DkGpuAddr gpu_addr = 0;
  uint8_t* const cpu = AsegurarBloqueLecturaSincrona(bytes, gpu_addr);
  if (!cpu) {
    return;
  }
  dkMemBlockFlushCpuCache(lectura_sincrona_bloque_, 0, bytes);
  const DkImageView vista = VistaCompleta(imagen.imagen);
  const DkCopyBuf destino = {gpu_addr, bytes_fila, bytes};
  AntesDeTransferir();
  dkCmdBufCopyImageToBuffer(nucleo_.comandos(), &vista, &rect, &destino, 0);
  transferencia_sin_barrera_ = true;
  CerrarTrabajo();
  nucleo_.EsperarGpu();
  dkMemBlockFlushCpuCache(lectura_sincrona_bloque_, 0, bytes);

  uint8_t* const fisica = memoria_->TranslatePhysical(0);
  const auto& tabla = TablaMosaico2DTexel4();
  const uint32_t copy_w = std::min(ancho, rect.width);
  const uint32_t copy_h = std::min(alto, rect.height);
  if (medio) {
    // The image holds the values before the resolve's exponent bias (ImagenDk::sesgo): the game's memory has it applied.
    if (const int32_t sesgo = SesgoDeCopia(reg.rb_copy_dest_info)) {
      EscalarHalfEnSitio(cpu, bytes, std::ldexp(1.0f, sesgo));
    }
    const bool intercambio = (reg.rb_copy_dest_info >> 24) & 0x1;
    for (uint32_t y = 0; y < copy_h; ++y) {
      for (uint32_t x = 0; x < copy_w; ++x) {
        uint16_t h[4];
        std::memcpy(h, cpu + size_t(y) * bytes_fila + size_t(x) * 8, 8);
        if (intercambio) {
          std::swap(h[0], h[2]);
        }
        uint32_t palabras[2];
        std::memcpy(palabras, h, 8);
        for (uint32_t& p : palabras) {
          p = fh1::readback::SwapWordEndian(p, reg.rb_copy_dest_info & 0x3);
        }
        const uint64_t a = uint64_t(base_resuelta) +
                           uint32_t(DesplazamientoMosaico2D(int32_t(dx + x), int32_t(dy + y), pitch_destino, 3));
        if (a + 8 <= 0x20000000u) {
          std::memcpy(fisica + a, palabras, 8);
        }
      }
    }
    if (const auto it = capturas_pequenas_.find(base_resuelta); it != capturas_pequenas_.end()) {
      it->second.leido = fotograma_ + 1;
    }
  } else if (imagen.formato == DkImageFormat_RGB10A2_Unorm) {
    fh1::readback::WriteTiledRGB10A2ToGuest(cpu, rect.width * 4u, fisica, 0x20000000u, base_resuelta, dx, dy, copy_w,
                                            copy_h, pitch_destino, alto_destino, reg.rb_copy_dest_info, tabla.data());
  } else {
    fh1::readback::WriteTiledRGBA8ToGuest(cpu, rect.width * 4u, fisica, 0x20000000u, base_resuelta, dx, dy, copy_w,
                                          copy_h, pitch_destino, alto_destino, reg.rb_copy_dest_info, tabla.data());
  }
  MemoriaEscrita(base_resuelta);
  if (++lecturas_sincronas_ <= 16) {
    REXLOG_INFO("[deko3d] sync color read-back #{}: base {:08X} ({},{}) {}x{} pitch {} fmt {}",
                lecturas_sincronas_, base_resuelta, dx, dy, copy_w, copy_h, pitch_destino, uint32_t(imagen.formato));
  }
  AsegurarTrabajo();
  OlvidarEstado();
  const uint64_t dt_sync = deko::AhoraNs() - t0_sync;
  ++hitch_sync_n_;
  hitch_sync_ns_ += dt_sync;
  if (dt_sync >= hitch_sync_max_ns_) {
    hitch_sync_max_ns_ = dt_sync;
    hitch_sync_base_ = base_resuelta;
    hitch_sync_w_ = copy_w;
    hitch_sync_h_ = copy_h;
    hitch_sync_fmt_ = uint32_t(imagen.formato);
  }
}

void RenderDk::LeerProfundidadSincrona(const RegistrosCopia& reg, const ImagenDk& imagen, uint32_t base_resuelta,
                                       uint32_t dx, uint32_t dy, uint32_t ancho, uint32_t alto, uint32_t pitch_destino,
                                       uint32_t alto_destino, bool profundidad_flotante) {
  if (!memoria_ || !ancho || !alto || imagen.formato != DkImageFormat_Z24S8) {
    return;
  }
  const uint64_t t0_sync = deko::AhoraNs();
  const DkImageRect rect = RectoH(imagen, dx, dy, ancho, alto);
  if (!rect.width || !rect.height) {
    return;
  }
  const uint32_t bytes = rect.width * rect.height * 4u;
  DkGpuAddr gpu_addr = 0;
  uint8_t* const cpu = AsegurarBloqueLecturaSincrona(bytes, gpu_addr);
  if (!cpu) {
    return;
  }
  dkMemBlockFlushCpuCache(lectura_sincrona_bloque_, 0, bytes);
  const DkImageView vista = VistaCompleta(imagen.imagen);
  const DkCopyBuf destino = {gpu_addr, rect.width * 4u, bytes};
  AntesDeTransferir();
  dkCmdBufCopyImageToBuffer(nucleo_.comandos(), &vista, &rect, &destino, 0);
  transferencia_sin_barrera_ = true;
  CerrarTrabajo();
  nucleo_.EsperarGpu();
  dkMemBlockFlushCpuCache(lectura_sincrona_bloque_, 0, bytes);

  uint8_t* const fisica = memoria_->TranslatePhysical(0);
  const auto& tabla = TablaMosaico2DTexel4();
  fh1::readback::WriteTiledDepth24S8ToGuest(cpu, rect.width, rect.height, rect.width * 4u, fisica, 0x20000000u,
                                            base_resuelta, dx, dy, ancho, alto, pitch_destino, alto_destino,
                                            reg.rb_copy_dest_info, profundidad_flotante, tabla.data());
  MemoriaEscrita(base_resuelta);
  if (++lecturas_sincronas_ <= 16) {
    REXLOG_INFO("[deko3d] sync depth read-back #{}: base {:08X} ({},{}) {}x{} (gpu {}x{}) pitch {} float={}",
                lecturas_sincronas_, base_resuelta, dx, dy, ancho, alto, rect.width, rect.height, pitch_destino,
                profundidad_flotante ? 1 : 0);
  }
  AsegurarTrabajo();
  OlvidarEstado();
  const uint64_t dt_sync = deko::AhoraNs() - t0_sync;
  ++hitch_sync_n_;
  hitch_sync_ns_ += dt_sync;
  if (dt_sync >= hitch_sync_max_ns_) {
    hitch_sync_max_ns_ = dt_sync;
    hitch_sync_base_ = base_resuelta;
    hitch_sync_w_ = ancho;
    hitch_sync_h_ = alto;
    hitch_sync_fmt_ = uint32_t(imagen.formato);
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
    // The mean byte of the read-back is only logged for frozen read-backs after a dynamic-resolution scale change:
    // skip the 16 KB byte-sum loop when dynamic resolution is off (dr_pasos_ <= 1 and !p.congelada).
    if (p.congelada || dr_pasos_ > 1) {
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
    const uint32_t ancho_eff = uint32_t(p.x0) < p.pitch ? std::min(p.ancho, p.pitch - uint32_t(p.x0)) : 0;
    auto escribir_todos = [&](auto&& transformar) {
      if (!ancho_eff) {
        return;
      }
      const uint32_t tx_ini = uint32_t(p.x0);
      const uint32_t tx_fin = tx_ini + ancho_eff - 1;
      for (uint32_t j = 0; j < p.alto; ++j) {
        const uint32_t ty = uint32_t(p.y0) + j;
        if (p.alto_destino && ty >= p.alto_destino) {
          break;
        }
        const uint64_t fila = base + ((uint64_t(ty >> 5) * baldosas_por_fila) << 12);
        const uint16_t* const local = tabla.data() + size_t(ty & 31) * 32;
        const uint8_t* s = datos + size_t(j) * p.ancho * 4;
        if (fila + (uint64_t(tx_fin >> 5) << 12) + 4096 <= 0x20000000) {
          for (uint32_t i = 0; i < ancho_eff; ++i, s += 4) {
            const uint32_t tx = tx_ini + i;
            const uint64_t direccion = fila + (uint64_t(tx >> 5) << 12) + local[tx & 31];
            const uint32_t out = transformar(s);
            std::memcpy(fisica + direccion, &out, 4);
          }
        } else {
          for (uint32_t i = 0; i < ancho_eff; ++i, s += 4) {
            const uint32_t tx = tx_ini + i;
            const uint64_t direccion = fila + (uint64_t(tx >> 5) << 12) + local[tx & 31];
            if (direccion + 4 > 0x20000000) {
              continue;
            }
            const uint32_t out = transformar(s);
            std::memcpy(fisica + direccion, &out, 4);
          }
        }
      }
    };
    if (permutacion == 0x03020100u) {
      escribir_todos([](const uint8_t* s) {
        uint32_t w;
        std::memcpy(&w, s, 4);
        return w;
      });
    } else if (permutacion == 0x00010203u) {
      escribir_todos([](const uint8_t* s) {
        uint32_t w;
        std::memcpy(&w, s, 4);
        return std::byteswap(w);
      });
    } else if (permutacion == 0x02010003u) {
      escribir_todos([](const uint8_t* s) {
        uint32_t w;
        std::memcpy(&w, s, 4);
        return (w << 8) | (w >> 24);
      });
    } else if (permutacion == 0x03000102u) {
      escribir_todos([](const uint8_t* s) {
        uint32_t w;
        std::memcpy(&w, s, 4);
        return (w & 0xFF00FF00u) | ((w & 0x00FF0000u) >> 16) | ((w & 0x000000FFu) << 16);
      });
    } else {
      escribir_todos([b0, b1, b2, b3](const uint8_t* s) {
        return uint32_t(s[b0]) | (uint32_t(s[b1]) << 8) | (uint32_t(s[b2]) << 16) | (uint32_t(s[b3]) << 24);
      });
    }
    ++lecturas_escritas_;
    MemoriaEscrita(uint32_t(base));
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

// The output table: the game's ramp followed by the menu's post-processing, all of it but what mixes channels
// (Posproceso::Canal): the shaders do saturation and the extras after it.
void RenderDk::RecalcularRampa() {
  // Byte-exact for 8-bit RGBA8_Unorm swapchain output: round(x * 255) stored as UNORM8 fetches back as k / 255.0f,
  // which hardware re-quantizes to the exact same byte k (round((k / 255.0f) * 255.0f) == k for all k in 0..255).
  const auto a_u8 = [](float v) -> uint8_t {
    return uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
  };
  const fh1::ajustes::Posproceso p =
      version_posproceso_ == UINT64_MAX ? fh1::ajustes::Posproceso{} : fh1::ajustes::LeerPosproceso();
  graduacion_ = p.PorPixel();
  bool identidad = true;
  for (uint32_t i = 0; i < 256; ++i) {
    const float lineal = float(i) / 255.0f;
    for (uint32_t c = 0; c < 3; ++c) {
      const float x = p.Canal(int(c), float(rampa_juego_[i][c] & 0x3FF) / 1023.0f);
      if (std::abs(x - lineal) > (0.25f / 255.0f)) {
        identidad = false;
      }
      rampa_valores_[i * 4 + c] = x;
      rampa_u8_[i * 4 + c] = a_u8(x);
    }
    rampa_valores_[i * 4 + 3] = 1.0f;
    rampa_u8_[i * 4 + 3] = 255u;
  }
  rampa_identidad_ = identidad;
  const size_t extra = 256 * 4;
  rampa_valores_[extra] = p.saturacion;
  rampa_valores_[extra + 1] = p.vibracion;
  rampa_valores_[extra + 2] = 0.0f;
  rampa_valores_[extra + 3] = 0.0f;
  rampa_valores_[extra + 4] = p.vineta;
  rampa_valores_[extra + 5] = p.lineas;
  rampa_valores_[extra + 6] = p.Extras() ? 1.0f : 0.0f;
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

// FH1-nx: resolved textures whose memory the game has used for something else since: a newer resolve over it, or bytes of
// its own (as in ResueltaPisada; a target of the driving frame is left out). They stayed for good, and each visit to the
// paint shop left its pictures at other addresses.
void RenderDk::RecortarResueltas() {
  if (fotograma_ < siguiente_recorte_resueltas_) {
    return;
  }
  siguiente_recorte_resueltas_ = fotograma_ + 60;
  constexpr uint64_t kFotogramasInactiva = 300;
  const auto fin = [](uint32_t base, const Resuelta& r) {
    FormatoDk f;
    const uint32_t bytes = FormatoDe(r.formato_guest, f) ? f.bytes : 4;
    return uint64_t(base) + uint64_t((r.imagen.ancho + 31) & ~31u) * ((r.imagen.alto + 31) & ~31u) * bytes;
  };
  uint32_t soltadas = 0;
  uint64_t bytes = 0;
  for (auto it = resueltas_.begin(); it != resueltas_.end();) {
    const uint32_t base = it->first;
    Resuelta& r = it->second;
    if (r.ultima_resolucion + kFotogramasInactiva >= fotograma_ || r.en_cubo_directo ||
        (frontal_.pendiente && frontal_.resuelta == &r) || base == ultimos_frontales_[0] || base == ultimos_frontales_[1]) {
      ++it;
      continue;
    }
    bool muerta = !r.imagen.EsZ() && (r.fotogramas_racha < kFotogramasDestinoPropio || r.imagen.ancho > 1280) &&
                  MuestraBajoResuelta(base, r) != r.muestra_memoria;
    for (auto otra = resueltas_.begin(); !muerta && otra != resueltas_.end(); ++otra) {
      muerta = otra->second.ultima_resolucion > r.ultima_resolucion && otra->first < fin(base, r) &&
               base < fin(otra->first, otra->second);
    }
    if (!muerta) {
      ++it;
      continue;
    }
    OlvidarBandasDe(&r.imagen);
    bytes += r.imagen.memoria.bytes;
    DestruirImagen(r.imagen);
    it = resueltas_.erase(it);
    SombraMinimoResueltaEscrita(base);
    ++soltadas;
  }
  if (soltadas) {
    InvalidarResueltasRapida();
    ++generacion_resueltas_;
    ++generacion_texturas_;  // those addresses are sampled from the game's memory again
    REXLOG_INFO("[deko3d] resolved textures: {} freed whose memory the game has reused ({:.1f} MB)", soltadas,
                double(bytes) / 1048576.0);
  }
}

// At the end of a Swap (nothing bound): the single-sample twins of the multisampled targets are freed. A twin whose
// image a resolve without a copy gave away (contenido_invalido) stays: its bookkeeping points at it.
void RenderDk::RecortarDestinosSiHaceFalta() {
  if (!REXCVAR_GET(fh1_dk_recortar_destinos) || fotograma_ < siguiente_recorte_destinos_) {
    return;
  }
  constexpr uint64_t kHolguraMinima = uint64_t(128) << 20;
  // A refused image counts as low room: the free bytes may all be in pieces too small for a target.
  if (nucleo_.HolguraImagenes() >= kHolguraMinima && !imagen_rechazada_) {
    return;
  }
  imagen_rechazada_ = false;
  constexpr uint64_t kFotogramasInactivo = 300u;    // ~10 s unused
  uint32_t soltados = 0;
  uint64_t bytes = 0;
  const auto es_protegido = [&](const ImagenDk* img) {
    if (img->contenido_invalido) return true;
    if (img == sm_destino_ || img == sm_destino_ciclo_) return true;
    if (frontal_.pendiente && frontal_.destino == img) return true;
    for (const ImagenDk* b : imagenes_pase_) {
      if (b == img) return true;
    }
    return false;
  };
  const auto recortar = [&](auto& mapa) {
    for (auto it = mapa.begin(); it != mapa.end();) {
      ImagenDk& img = it->second;
      if (img.ultimo_uso_fotograma + kFotogramasInactivo < fotograma_ && !es_protegido(&img)) {
        OlvidarBandasDe(&img);
        SoltarCuboPingPong(&img);
        bytes += img.memoria.bytes;
        DestruirImagen(img);
        it = mapa.erase(it);
        ++soltados;
      } else {
        ++it;
      }
    }
  };
  recortar(destinos_);
  recortar(profundidades_);
  RecortarResueltas();
  std::erase_if(recortadas_, [&](auto& par) {
    ImagenDk& img = par.second.imagen;
    if (img.ultimo_uso_fotograma + kFotogramasInactivo >= fotograma_) {
      return false;
    }
    bytes += img.memoria.bytes;
    DestruirImagen(img);
    ++soltados;
    return true;
  });
  if (soltados) {
    siguiente_recorte_destinos_ = fotograma_ + 180u;  // ~6 s cooldown at 30 fps, only after a trim that freed something
    std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
    OlvidarEstado();
    REXLOG_INFO("[deko3d] RT cache trim: freed {} idle targets ({:.1f} MB, headroom {:.1f} MB)",
                soltados, double(bytes) / 1048576.0, double(nucleo_.HolguraImagenes()) / 1048576.0);
  }
}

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
      OlvidarBandasDe(&it->second);
      SoltarCuboPingPong(&it->second);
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
  // shadow maps (1040), reflections (640) and the small chain keep the game's size, and a car side in the paint shop (1480-1568).
  return (escala_dr_ != 1.0f && muestras <= 1 && pitch == 1280) ? escala_dr_ : 1.0f;
}

// At a Swap's end (nothing is bound or pending): the targets of the old scale go, to be made again at the new one by
// the next pass that binds them. Resolved textures follow by themselves (ObtenerResuelta sees another scale).
void RenderDk::SoltarDestinosEscalados() {
  if (frontal_.pendiente) {
    MaterializarFrontal();
  }
  uint32_t soltados = 0, aparcados = 0;
  // Port 593 (renut_dynamic_keep_sets): park old-scale color & depth targets when image heap headroom is
  // comfortable (>=128 MiB) so DR scale ping-pong transitions reuse them with 0 allocations / 0 ms hitches.
  const bool conservar_previa =
      dr_escala_previa_ != 1.0f && dr_escala_previa_ != escala_dr_ &&
      nucleo_.HolguraImagenes() >= (uint64_t(128) << 20);
  const auto mover_o_soltar = [&](auto& mapa, auto& parque) {
    for (auto it = mapa.begin(); it != mapa.end();) {
      ImagenDk& imagen = it->second;
      if (imagen.escala != EscalaDeClase(uint32_t(it->first & 0x3FFF), imagen.muestras)) {
        AntesDeCambiarDestino(&imagen);
        OlvidarBandasDe(&imagen);
        SoltarCuboPingPong(&imagen);
        if (conservar_previa && imagen.escala == dr_escala_previa_) {
          parque.emplace(it->first, imagen);
          ++aparcados;
        } else {
          DestruirImagen(imagen);
          ++soltados;
        }
        it = mapa.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = parque.begin(); it != parque.end();) {
      const float e = it->second.escala;
      if (e != 1.0f && e != escala_dr_ && (!conservar_previa || e != dr_escala_previa_)) {
        DestruirImagen(it->second);
        it = parque.erase(it);
        ++soltados;
      } else {
        ++it;
      }
    }
  };
  mover_o_soltar(destinos_, destinos_aparcados_);
  mover_o_soltar(profundidades_, profundidades_aparcadas_);
  for (auto it = resueltas_aparcadas_.begin(); it != resueltas_aparcadas_.end();) {
    const float e = it->second.imagen.escala;
    if (e != 1.0f && e != escala_dr_ && (!conservar_previa || e != dr_escala_previa_)) {
      DestruirImagen(it->second.imagen);
      it = resueltas_aparcadas_.erase(it);
    } else {
      ++it;
    }
  }
  imagenes_pase_ = {};
  std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
  union_copia_ = {};
  ultima_banda_ = {};
  patron_ = {};
  patron_cursor_ = {};
  n_copias_cadena_ = 0;
  OlvidarEstado();
  REXLOG_INFO("[deko3d] dynamic resolution: {} targets parked, {} dropped for the new scale", aparcados, soltados);
}

// blur-nx's governor (fh1_dk_dr.h has the rule and the host test): steps from full size down to fh1_dk_dr_min; the GPU's
// time a frame and the frame's own time smoothed over about 8 frames. The settings are read every Swap (the menu changes
// them live): off goes back to full size, a new lowest scale rebuilds the steps.
void RenderDk::GobernarResolucion() {
  const bool activo = REXCVAR_GET(fh1_dk_dr);
  const double minimo = activo ? std::clamp(REXCVAR_GET(fh1_dk_dr_min), 0.5, 1.0) : 1.0;
  double presupuesto = REXCVAR_GET(fh1_dk_dr_ms);
  // Couple DR GPU budget with LSFG compute overhead so native real frames stay locked at the target cadence.
  if (fh1::deko::lsfg::Active()) {
    const double overhead = fh1::deko::lsfg::EstimatedGpuOverheadMs();
    const int hold_fps = fh1::deko::lsfg::HoldFps();
    const double slack = hold_fps == 25 ? 6.0 : hold_fps == 20 ? 14.0 : 0.0;
    presupuesto = std::max(14.0, presupuesto + slack - overhead);
  }
  const double subir_s = REXCVAR_GET(fh1_dk_dr_up_s);
  const uint64_t ahora = deko::AhoraNs();
  // Before any early return (DR off included): the freeze must always run out.
  if (dr_lecturas_congeladas_ && --dr_lecturas_congeladas_ == 0) {
    REXLOG_INFO("[deko3d] dynamic resolution: the exposure read-backs run again");
  }
  // fh1_nativo_reintentar_swap_fotogramas: retry zero-copy swaps whose mask bit was learned in another scene.
  static const int32_t reintento = REXCVAR_GET(fh1_nativo_reintentar_swap_fotogramas);
  if (reintento > 0 && fotograma_ - mask_reintento_fotograma_ >= uint64_t(reintento)) {
    mask_reintento_fotograma_ = fotograma_;
    for (auto& [clave, r] : resueltas_) {
      if (r.imagen.viva) {
        r.no_intercambiar_mascara = 0;
      }
    }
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
    dr_lecturas_congeladas_ = std::max<uint32_t>(6, dr_mantener_ + 4);  // brief read-back settle without freezing display
    dr_paso_ = paso;
    dr_escala_previa_ = escala_dr_;
    escala_dr_ = nueva;
    escala_dr_pub_.store(nueva, std::memory_order_relaxed);
    dr_ultimo_cambio_ns_ = ahora;
    dr_encaja_desde_ns_ = 0;
    dr_cuadros_ = 0;
    dr_cuadros_tras_cambio_ = 8;  // skip EMA pollution for 8 settling frames; log the first 3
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
  const bool tras_cambio = dr_cuadros_tras_cambio_ > 0;
  {
    // The GPU's idle time between works since the last Swap (what its marks measured).
    const uint64_t hueco_total = gpu_categorias_ns_[kGpuHuecoEntreTrabajos];
    const double hueco = double(hueco_total - dr_hueco_ns_previo_) / 1e6;
    dr_hueco_ns_previo_ = hueco_total;
    if (!tras_cambio && hueco >= 0.0 && hueco < 100.0) {
      dr_hueco_ms_ = dr_hueco_ms_ == 0.0 ? hueco : dr_hueco_ms_ * 0.88 + hueco * 0.12;
    }
  }
  if (dr_ultimo_cuadro_ns_) {
    const double cuadro = double(ahora - dr_ultimo_cuadro_ns_) / 1e6;
    if (tras_cambio) {
      // What a change of scale costs: the frame time after it (the targets and textures are made again) and the image heap.
      --dr_cuadros_tras_cambio_;
      if (dr_cuadros_tras_cambio_ >= 5) {
        REXLOG_INFO("[deko3d] dynamic resolution: frame {:.1f} ms after the change (smoothed before it {:.1f} ms), image heap {} MB, "
                    "{} MB at the top of the process heap",
                    cuadro, dr_cuadro_ms_, nucleo_.TomarEstadisticas().bytes_imagenes >> 20,
                    fh1::deko::Nucleo::SitioEnElHeapBytes() >> 20);
      }
    } else if (cuadro <= 120.0) {
      // Exclude post-change target-recreation spikes and load/pause stalls (> 120 ms) from dr_cuadro_ms_,
      // matching the > 250 ms stall filter on dr_gpu_ms_: folding a 60-373 ms recreation spike into
      // dr_cuadro_ms_ pushed it over 34.5 ms and caused a step back down 2 seconds later (veinte44).
      dr_cuadro_ms_ = dr_cuadro_ms_ == 0.0 ? cuadro : dr_cuadro_ms_ * 0.88 + cuadro * 0.12;
    }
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
  e.espera_subir_s = dr_ultimo_fue_bajada_ ? dr_espera_subir_s_ : 8.0;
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
        SoltarCuboPingPong(&it->second);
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
  for (auto& [clave_ap, r_ap] : resueltas_aparcadas_) {
    OlvidarBandasDe(&r_ap.imagen);
    DestruirImagen(r_ap.imagen);
    ++soltados;
  }
  resueltas_aparcadas_.clear();
  imagenes_pase_ = {};
  std::fill(std::begin(claves_pase_previo_), std::end(claves_pase_previo_), uint64_t{0});
  union_copia_ = {};
  ultima_banda_ = {};
  patron_ = {};
  patron_cursor_ = {};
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

bool RenderDk::CopiarCarasCubo3D(ImagenDk& cubo, const CaraCubo3D* caras, uint32_t n_caras, float escala) {
  if (!n_caras || !vs_salida_valido_ || !fs_copia_color_valido_) {
    return false;
  }
  // fh1_dk_cubo_copyengine: exact 1:1 same-format slices go through the 2D engine, one transfer per slice
  // instead of bind-render-target/viewport/scissor/texture/draw each (54 tiny draws a frame, ~0.5 Mpx). Any
  // scaling, format conversion, channel swap, compression or DR-scaled source stays on the 3D shader path.
  static const bool cubo_copyengine = REXCVAR_GET(fh1_dk_cubo_copyengine);
  bool por_motor = cubo_copyengine && n_caras >= 4 && escala == 1.0f && cubo.tipo == DkImageType_Cubemap &&
                   !cubo.comprimido && cubo.muestras == 1 && cubo.escala == 1.0f;
  if (por_motor) {
    for (uint32_t idx = 0; idx < n_caras; ++idx) {
      const CaraCubo3D& cc = caras[idx];
      const ImagenDk* o = cc.origen;
      if (!o || !o->viva || o->comprimido || o->profundidad || o->muestras != 1 || o->formato != cubo.formato ||
          o->tipo != DkImageType_2D || o->capas != 1 || o->intercambio_rb || o->escala != 1.0f ||
          !cc.w || !cc.h || cc.w > o->ancho_h || cc.h > o->alto_h || cc.nivel >= cubo.niveles || cc.cara >= 6u ||
          cc.w > cubo.ancho_h || cc.h > cubo.alto_h) {
        por_motor = false;
        break;
      }
    }
  }
  if (por_motor) {
    AsegurarTrabajo();
    DkCmdBuf cmd = nucleo_.comandos();
    DesactivarTiledCache(true);
    pase_admite_tiled_cache_ = false;
    const bool tenia_pase = g_.pase_valido;
    const uint32_t cat_previa = categoria_pase_;
    MarcarGpu(kGpuCopias);
    AntesDeTransferir();
    for (uint32_t idx = 0; idx < n_caras; ++idx) {
      const CaraCubo3D& cc = caras[idx];
      DkImageView origen;
      dkImageViewDefaults(&origen, &cc.origen->imagen);
      DkImageView destino;
      dkImageViewDefaults(&destino, &cubo.imagen);
      destino.mipLevelOffset = uint8_t(cc.nivel);
      destino.mipLevelCount = 1;
      const DkImageRect a = {0, 0, 0, cc.w, cc.h, 1};
      const DkImageRect b = {0, 0, cc.cara, cc.w, cc.h, 1};
      dkCmdBufCopyImage(cmd, &origen, &a, &destino, &b, 0);
      ++copias_motor_;
      pixeles_copias_motor_ += uint64_t(cc.w) * cc.h;
      MarcarTransferencia(7, cc.origen, &cubo, cc.w, cc.h);
      peligros_.RegistrarCopia(cc.origen->serie, cubo.serie, cc.cara * 32u + cc.nivel, 0, 1, 1);
    }
    // Copy engine transfer, not 3D work: transferencia_sin_barrera_ (set by AntesDeTransferir) is the guard.
    trabajo_3d_sin_barrera_ = false;
    rop_sin_barrera_ = false;
    copia3d_pendiente_ = false;
    n_copias_cadena_ = 0;
    Escribio(cubo);
    OlvidarEstado();
    copia_epoca_enlazada_ = copia_epoca_;
    if (tenia_pase) {
      MarcarGpu(cat_previa);
    }
    return true;
  }
  AsegurarTrabajo();
  DkCmdBuf cmd = nucleo_.comandos();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  const bool tenia_pase = g_.pase_valido;
  const uint32_t cat_previa = categoria_pase_;
  MarcarGpu(kGpuCopias);
  if (transferencia_sin_barrera_) {
    dkCmdBufBarrier(cmd, DkBarrier_Full,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_;
    transferencia_sin_barrera_ = false;
    invalidar_zcull_ = false;
    peligros_.AlBarrera();
  } else if (barreras_por_imagen_) {
    static const bool copias_sin_barrera = REXCVAR_GET(fh1_dk_copias_sin_barrera);
    bool peligro = false;
    for (uint32_t idx = 0; idx < n_caras && !peligro; ++idx) {
      const CaraCubo3D& cc = caras[idx];
      peligro = peligros_.RequiereBarreraCopia(cc.origen->serie, cubo.serie, cc.cara * 32u + cc.nivel, 0, 1, 1,
                                               copias_sin_barrera);
    }
    if (peligro) {
      EmitirBarreraFragmentos();
    } else if (rop_sin_barrera_ || copia3d_pendiente_) {
      ++barreras_evitadas_;
    }
  } else if (copia3d_pendiente_ || rop_sin_barrera_) {
    dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_fragmentos_;
    invalidar_zcull_ = false;
    peligros_.AlBarrera();
  }
  const deko::Subida ubo = Reservar(32, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const int32_t desp[4] = {0, 0, 0, 0};
  const float esc[4] = {escala, escala, escala, escala};
  std::memcpy(ubo.cpu, desp, sizeof(desp));
  std::memcpy(ubo.cpu + 16, esc, sizeof(esc));

  FijarMuestras(1);
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  // vinte68: same fixed state as Copiar3D's colour variant, hoisted to one static; skipped outright when the
  // immediately preceding recorded work left exactly this state bound (epoca check; a draw or any pass/clear
  // ends the epoca via Dibujar entry / OlvidarEstado). Per-slice draws still bind target/viewport/texture.
  const bool reutilizar_estado = copia_epoca_enlazada_ == copia_epoca_ &&
                                 copia_fs_enlazado_ == &fs_copia_color_ && copia_color_enlazado_;
  if (!reutilizar_estado) {
    const EstadoCopiaFijo& st = EstadoCopia();
    dkCmdBufBindRasterizerState(cmd, &st.rs);
    dkCmdBufBindColorState(cmd, &st.cs);
    dkCmdBufBindColorWriteState(cmd, &st.cws_color);
    dkCmdBufBindDepthStencilState(cmd, &st.ds_color);
    dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
    const DkShader* shaders[2] = {&vs_salida_, &fs_copia_color_};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    copia_fs_enlazado_ = &fs_copia_color_;
    copia_color_enlazado_ = true;
  }
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 32);

  for (uint32_t idx = 0; idx < n_caras; ++idx) {
    const CaraCubo3D& cc = caras[idx];
    DkImageView vista;
    dkImageViewDefaults(&vista, &cubo.imagen);
    vista.type = DkImageType_2D;
    vista.mipLevelOffset = uint8_t(cc.nivel);
    vista.mipLevelCount = 1;
    vista.layerOffset = uint16_t(cc.cara);
    vista.layerCount = 1;
    dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
    const DkViewport vp = {0.0f, 0.0f, float(cc.w), float(cc.h), 0.0f, 1.0f};
    const DkScissor tij = {0, 0, cc.w, cc.h};
    dkCmdBufSetViewports(cmd, 0, &vp, 1);
    dkCmdBufSetScissors(cmd, 0, &tij, 1);
    const uint32_t ranura = VistaDe(*cc.origen, 0x688, 0x688);
    dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    peligros_.RegistrarCopia(cc.origen->serie, cubo.serie, cc.cara * 32u + cc.nivel, 0, 1, 1);
  }
  copia3d_pendiente_ = true;
  rop_sin_barrera_ = true;
  trabajo_3d_sin_barrera_ = true;
  Escribio(cubo);
  OlvidarTrasCopia3D(false);
  copia_epoca_enlazada_ = copia_epoca_;
  if (tenia_pase) {
    MarcarGpu(cat_previa);
  }
  return true;
}

void RenderDk::SoltarCuboPingPong(const ImagenDk* destino) {
  const auto it = cubo_pingpong_.find(const_cast<ImagenDk*>(destino));
  if (it == cubo_pingpong_.end()) {
    return;
  }
  DestruirImagen(it->second.imagen);
  cubo_pingpong_.erase(it);
}

void RenderDk::LimpiarCarasCuboDe(uint64_t clave_cubo, uint32_t min_nivel) {
  if (caras_cubo_directo_.empty()) {
    return;
  }
  bool borro = false;
  for (auto it = caras_cubo_directo_.begin(); it != caras_cubo_directo_.end();) {
    if (it->second.clave_cubo == clave_cubo && it->second.nivel >= min_nivel) {
      if (const auto it_res = resueltas_.find(it->first); it_res != resueltas_.end()) {
        it_res->second.en_cubo_directo = false;
      }
      it = caras_cubo_directo_.erase(it);
      borro = true;
    } else {
      ++it;
    }
  }
  if (borro) {
    ++generacion_resueltas_;
  }
}

void RenderDk::MaterializarCuboRenderDirecto(const ImagenDk* destino_o_null) {
  if (!cubo_render_directo_.activo) {
    return;
  }
  if (destino_o_null && cubo_render_directo_.destino_scratch != destino_o_null) {
    return;
  }
  const CuboRenderDirecto crd = cubo_render_directo_;
  cubo_render_directo_.activo = false;
  ImagenDk* dst = crd.destino_scratch;
  const auto it_tex = texturas_.find(crd.clave_cubo);
  if (!dst || !dst->viva || it_tex == texturas_.end() || !it_tex->second.imagen.viva ||
      it_tex->second.imagen.serie != crd.serie_cubo) {
    return;
  }
  const ImagenDk& cubo = it_tex->second.imagen;
  if (!vs_salida_valido_ || !fs_copia_color_valido_ || dst->muestras != 1 || cubo.muestras != 1 ||
      crd.ancho == 0 || crd.alto == 0 || crd.ancho > dst->ancho_h || crd.alto > dst->alto_h) {
    return;
  }
  AsegurarTrabajo();
  DkCmdBuf cmd = nucleo_.comandos();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  const bool tenia_pase = g_.pase_valido;
  const uint32_t cat_previa = categoria_pase_;
  MarcarGpu(kGpuCopias);
  if (transferencia_sin_barrera_) {
    dkCmdBufBarrier(cmd, DkBarrier_Full,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_;
    transferencia_sin_barrera_ = false;
    invalidar_zcull_ = false;
    peligros_.AlBarrera();
  } else if (barreras_por_imagen_) {
    static const bool copias_sin_barrera = REXCVAR_GET(fh1_dk_copias_sin_barrera);
    if (peligros_.RequiereBarreraCopia(cubo.serie, dst->serie, 0, 0, crd.ancho, crd.alto, copias_sin_barrera)) {
      EmitirBarreraFragmentos();
    }
  } else if (copia3d_pendiente_ || rop_sin_barrera_) {
    EmitirBarreraFragmentos();
  }
  const deko::Subida ubo = Reservar(32, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return;
  }
  const int32_t desp[4] = {0, 0, 0, 0};
  const float esc[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  std::memcpy(ubo.cpu, desp, sizeof(desp));
  std::memcpy(ubo.cpu + 16, esc, sizeof(esc));
  FijarMuestras(1);
  static const DkViewportSwizzle kIdentidad = {DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ,
                                                DkSwizzle_PositiveW};
  dkCmdBufSetViewportSwizzles(cmd, 0, &kIdentidad, 1);
  const EstadoCopiaFijo& st = EstadoCopia();
  dkCmdBufBindRasterizerState(cmd, &st.rs);
  dkCmdBufBindColorState(cmd, &st.cs);
  dkCmdBufBindColorWriteState(cmd, &st.cws_color);
  dkCmdBufBindDepthStencilState(cmd, &st.ds_color);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
  dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  const DkShader* shaders[2] = {&vs_salida_, &fs_copia_color_};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  copia_fs_enlazado_ = &fs_copia_color_;
  copia_color_enlazado_ = true;
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, 32);
  const DkImageView vista_dst = VistaCompleta(dst->imagen);
  dkCmdBufBindRenderTarget(cmd, &vista_dst, nullptr);
  const DkViewport vp = {0.0f, 0.0f, float(crd.ancho), float(crd.alto), 0.0f, 1.0f};
  const DkScissor tij = {0, 0, crd.ancho, crd.alto};
  dkCmdBufSetViewports(cmd, 0, &vp, 1);
  dkCmdBufSetScissors(cmd, 0, &tij, 1);
  const uint32_t ranura = VistaDeSliceCubo(cubo, crd.nivel, crd.cara, 0x688, 0x688);
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
  dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  peligros_.RegistrarCopia(cubo.serie, dst->serie, 0, 0, crd.ancho, crd.alto);
  copia3d_pendiente_ = true;
  rop_sin_barrera_ = true;
  trabajo_3d_sin_barrera_ = true;
  Escribio(*dst);
  BorrarBorradoPrevio(dst->serie);
  OlvidarTrasCopia3D(false);
  copia_epoca_enlazada_ = copia_epoca_;
  g_.pase_valido = false;
  g_.pase_ancho = 0;
  g_.pase_alto = 0;
  g_.pase_serie = 0;
  for (uint64_t& k : g_.pase) k = 0;
  pase_alto_cubierto_ = 0;
  rt_cache_valido_ = false;
  estado_sucio_pendiente_ |= kEstadoSucioDestinos;
  if (tenia_pase) {
    MarcarGpu(cat_previa);
  }
}

void RenderDk::MaterializarCaraCubo2D(uint32_t base) {
  const auto it_cubo = caras_cubo_directo_.find(base);
  if (it_cubo == caras_cubo_directo_.end()) {
    return;
  }
  const DestinoCaraCubo dc = it_cubo->second;
  caras_cubo_directo_.erase(it_cubo);
  caras_cubo_bloqueadas_.insert(base);
  ++generacion_resueltas_;
  const auto it_res = resueltas_.find(base);
  if (it_res == resueltas_.end() || !it_res->second.en_cubo_directo) {
    return;
  }
  it_res->second.en_cubo_directo = false;
  const auto it_tex = texturas_.find(dc.clave_cubo);
  const bool copiable = it_tex != texturas_.end() && it_tex->second.imagen.viva &&
                        it_tex->second.imagen.serie == dc.serie_cubo && it_res->second.imagen.viva &&
                        !it_tex->second.imagen.comprimido && !it_res->second.imagen.comprimido &&
                        it_tex->second.imagen.formato == it_res->second.imagen.formato &&
                        it_tex->second.imagen.muestras == 1 && it_res->second.imagen.muestras == 1 && dc.ancho && dc.alto &&
                        dc.ancho <= it_tex->second.imagen.ancho_h && dc.alto <= it_tex->second.imagen.alto_h &&
                        dc.ancho <= it_res->second.imagen.ancho_h && dc.alto <= it_res->second.imagen.alto_h;
  if (!copiable) {
    // The cube face cannot be materialized into the 2D resolved texture: never leave the older 2D pixels marked as
    // current. The address stays blocked from direct cube slices so later resolves take the normal 2D path.
    Avisar(66, "a compressed or oversized cube-face copy cannot use the copy engine");
    if (it_res->second.escrita) {
      it_res->second.escrita = false;
      InvalidarResueltasRapida();
    }
    return;
  }
  AsegurarTrabajo();
  MarcarGpu(kGpuCopias);
  AntesDeTransferir();
  DkImageView origen;
  dkImageViewDefaults(&origen, &it_tex->second.imagen.imagen);
  origen.mipLevelOffset = dc.nivel;
  origen.mipLevelCount = 1;
  DkImageView destino;
  dkImageViewDefaults(&destino, &it_res->second.imagen.imagen);
  const DkImageRect a = {0, 0, dc.cara, dc.ancho, dc.alto, 1};
  const DkImageRect b = {0, 0, 0, dc.ancho, dc.alto, 1};
  dkCmdBufCopyImage(nucleo_.comandos(), &origen, &a, &destino, &b, 0);
  Escribio(it_res->second.imagen);
  OlvidarEstado();
}

const DkShader* RenderDk::ShaderFsrEasu(uint32_t variante) {
  variante &= 3u;
  if (fsr_easu_[variante]) {
    return fsr_easu_[variante].get();
  }
  if (fsr_easu_intentadas_[variante]) {
    return nullptr;
  }
  fsr_easu_intentadas_[variante] = true;
  std::string glsl = "#version 460\n";
  glsl += (variante & 1u) ? "#define RAMPA 1\n" : "#define RAMPA 0\n";
  glsl += (variante & 2u) ? "#define GRADUACION 1\n" : "#define GRADUACION 0\n";
#if defined(__SWITCH2__)
  glsl += "#define EN_F32 1\n";
#else
  glsl += "#define EN_F32 0\n";
#endif
  glsl += kFsFsrEasu;
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
  auto shader = std::make_unique<DkShader>();
  if (!r.ok || !nucleo_.CargarShader(*shader, r.dksh, "output (FSR 1 EASU)")) {
    REXLOG_ERROR("[deko3d] could not compile FSR 1 EASU variant {}: {}", variante, r.log);
    return nullptr;
  }
  REXLOG_INFO("[deko3d] output: FSR 1 EASU variant {} (ramp {}, grading {}) compiled in {:.1f} ms", variante,
              (variante & 1u) != 0, (variante & 2u) != 0, double(deko::AhoraNs() - inicio) / 1e6);
  fsr_easu_[variante] = std::move(shader);
  return fsr_easu_[variante].get();
}

const DkShader* RenderDk::ShaderFsrRcas(uint32_t variante) {
  variante &= 3u;
  if (fsr_rcas_[variante]) {
    return fsr_rcas_[variante].get();
  }
  if (fsr_rcas_intentadas_[variante]) {
    return nullptr;
  }
  fsr_rcas_intentadas_[variante] = true;
  std::string glsl = "#version 460\n";
  glsl += (variante & 1u) ? "#define RAMPA 1\n" : "#define RAMPA 0\n";
  glsl += (variante & 2u) ? "#define GRADUACION 1\n" : "#define GRADUACION 0\n";
  glsl += kFsFsrRcas;
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
  auto shader = std::make_unique<DkShader>();
  if (!r.ok || !nucleo_.CargarShader(*shader, r.dksh, "output (FSR 1 RCAS)")) {
    REXLOG_ERROR("[deko3d] could not compile FSR 1 RCAS variant {}: {}", variante, r.log);
    return nullptr;
  }
  REXLOG_INFO("[deko3d] output: FSR 1 RCAS variant {} (ramp {}, grading {}) compiled in {:.1f} ms", variante,
              (variante & 1u) != 0, (variante & 2u) != 0, double(deko::AhoraNs() - inicio) / 1e6);
  fsr_rcas_[variante] = std::move(shader);
  return fsr_rcas_[variante].get();
}

const DkShader* RenderDk::ShaderRampa(uint32_t variante) {
  variante &= 31;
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
  glsl += (variante & kRampaTabla) ? "#define RAMPA 1\n" : "#define RAMPA 0\n";
  glsl += kFsRampa;
  const uint64_t inicio = deko::AhoraNs();
  const deko::Compilador::Resultado r = compilador_.Compilar(false, glsl);
  auto shader = std::make_unique<DkShader>();
  if (!r.ok || !nucleo_.CargarShader(*shader, r.dksh, "output (ramp)")) {
    REXLOG_ERROR("[deko3d] could not compile variant {} of the output pixel shader: {}", variante, r.log);
    return nullptr;
  }
  REXLOG_INFO("[deko3d] output: variant {} (exact {}, grading {}, FXAA {}, sharpen {}, ramp {}) compiled in {:.1f} ms",
              variante, (variante & kRampaExacta) != 0, (variante & kRampaGraduacion) != 0,
              (variante & kRampaFxaa) != 0, (variante & kRampaNitidez) != 0, (variante & kRampaTabla) != 0,
              double(deko::AhoraNs() - inicio) / 1e6);
  rampas_[variante] = std::move(shader);
  return rampas_[variante].get();
}

bool RenderDk::PintarSalida(DkImage& salida, uint32_t ancho_salida, uint32_t alto_salida, const ImagenDk& origen,
                            uint32_t ancho, uint32_t alto) {
  AsegurarTrabajo();
  EmitirCieloPendiente();
  MarcarGpu(kGpuOtros);  // the output pass
  // The menu's post-processing, if it changed (an atomic counter; the cvars are only read then).
  const uint64_t version = fh1::ajustes::VersionPosproceso();
  if (version != version_posproceso_) {
    version_posproceso_ = version;
    RecalcularRampa();
  }
  if (!vs_salida_valido_) {
    return false;
  }
  // A scaled source (dynamic resolution) is sampled with the filter, never texel for texel: it is the upscale.
  const bool exacta = ancho_salida == ancho && alto_salida == alto && origen.escala == 1.0f;
  const bool fxaa = fh1::ajustes::AntialiasingFxaa();
  const bool smaa = fh1::ajustes::AntialiasingSmaa();
  if (int(fxaa) + 2 * int(smaa) != smaa_anotado_) {
    smaa_anotado_ = int(fxaa) + 2 * int(smaa);
    REXLOG_INFO("[deko3d] output antialiasing: {}", smaa ? "SMAA" : fxaa ? "FXAA" : "none");
  }
  const bool usa_rampa = rampa_gamma_ && !rampa_identidad_;
  // 256x1 RGBA8 gamma ramp LUT (1 KB = 16 cache lines, 100% resident in Maxwell L1 texture cache without
  // evicting SMAA's 720p color/edges/weights buffers from L2).
  if (usa_rampa) {
    if (!rampa_tabla_.viva &&
        !CrearImagen(rampa_tabla_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, 256, 1, 1, 1, 0, "ramp table")) {
      return false;
    }
    if (rampa_subir_) {
      constexpr uint32_t kTotalBytes = 256 * 4;
      const deko::Subida datos = Reservar(kTotalBytes, 256);
      if (!datos) {
        return false;
      }
      std::memcpy(datos.cpu, rampa_u8_.data(), kTotalBytes);
      DkImageView vista_tabla;
      dkImageViewDefaults(&vista_tabla, &rampa_tabla_.imagen);
      const DkCopyBuf desde = {datos.gpu, kTotalBytes, kTotalBytes};
      const DkImageRect rect = {0, 0, 0, 256, 1, 1};
      dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &desde, &vista_tabla, &rect, 0);
      rampa_subir_ = false;
    }
  }
  DkCmdBuf cmd = nucleo_.comandos();
  DesactivarTiledCache(true);
  pase_admite_tiled_cache_ = false;
  // Single pre-output barrier covering: (a) prior draws/copies into `origen` reaching texture units, and
  // (b) the presenter finishing any prior read of `salida` before we overwrite it.
  if (transferencia_sin_barrera_) {
    dkCmdBufBarrier(cmd, DkBarrier_Full,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_;
    transferencia_sin_barrera_ = false;
  } else {
    dkCmdBufBarrier(cmd, DkBarrier_Fragments,
                    DkInvalidateFlags_Image | (invalidar_zcull_ ? DkInvalidateFlags_Zcull : 0u));
    ++barreras_fragmentos_;
  }
  copia3d_pendiente_ = false;
  rop_sin_barrera_ = false;
  invalidar_zcull_ = false;
  peligros_.AlBarrera();
  trabajo_3d_sin_barrera_ = true;

  // Port 728 (renut-ultimate): output upscaling mode (bypassed where the output has the picture's own size: never on the
  // Switch 2, which paints the output at the screen's 1920x1080).
  const fh1::ajustes::ModoEscalado modo_escalado = fh1::ajustes::Escalado();
  if (int(modo_escalado) != escalado_anotado_) {
    escalado_anotado_ = int(modo_escalado);
    const char* nombre = modo_escalado == fh1::ajustes::ModoEscalado::kFsrFull   ? "FSR 1 Full (EASU+RCAS)"
                         : modo_escalado == fh1::ajustes::ModoEscalado::kFsrLite ? "FSR 1 Lite (EASU)"
                         : modo_escalado == fh1::ajustes::ModoEscalado::kBilinear ? "Bilinear"
                         : modo_escalado == fh1::ajustes::ModoEscalado::kNearest ? "Nearest"
                                                                                  : "Sharpen";
    REXLOG_INFO("[deko3d] output upscaler: {}", nombre);
  }
  const bool usa_fsr = !exacta && (modo_escalado == fh1::ajustes::ModoEscalado::kFsrLite ||
                                   modo_escalado == fh1::ajustes::ModoEscalado::kFsrFull);
  const bool fsr_full = usa_fsr && modo_escalado == fh1::ajustes::ModoEscalado::kFsrFull;
  const float nitidez =
      (!exacta && !fxaa && !usa_fsr)
          ? (modo_escalado == fh1::ajustes::ModoEscalado::kNearest
                 ? -1.0f
                 : modo_escalado == fh1::ajustes::ModoEscalado::kBilinear
                       ? 0.0f
                       : float(std::clamp(REXCVAR_GET(fh1_dk_dr_nitidez), 0.0, 2.0)))
          : 0.0f;
  // SMAA: without FXAA/FSR or the grading's extras, pass 3 writes directly into `salida` with inline gamma ramp (and
  // saturation, in the shaders that have the ramp).
  const ImagenDk* fuente = &origen;
  if (smaa) {
    const uint32_t ancho_in = origen.H(ancho), alto_in = origen.H(alto);
    const bool tamano_exacto_origen = ancho_in == origen.ancho_h && alto_in == origen.alto_h;
    const float* const graduacion = rampa_valores_.data() + 256 * 4;  // mezcla, efectos
    const bool gradua_smaa = !graduacion_ || (usa_rampa && graduacion[6] == 0.0f);
    const bool fusionar = gradua_smaa && !fxaa && !usa_fsr && nitidez >= 0.0f && (exacta || tamano_exacto_origen);
    AplicarSmaa(origen, ancho_in, alto_in, fuente, fusionar ? &salida : nullptr, ancho_salida, alto_salida, usa_rampa,
                nitidez > 0.0f ? nitidez : 0.0f, graduacion_ ? graduacion[0] : 1.0f);
    if (!fuente) {
      rop_sin_barrera_ = true;
      return true;
    }
    if (fuente != &origen) {
      // SMAA wrote smaa_salida_: make it visible to the output ramp/upscale pass below.
      dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
      ++barreras_fragmentos_;
      peligros_.AlBarrera();
    }
  }
  // Helper to configure common full-screen output pipeline state.
  auto preparar_estado_salida = [&](uint32_t w, uint32_t h) {
    FijarMuestras(1);
    const DkViewport vp = {0.0f, 0.0f, float(w), float(h), 0.0f, 1.0f};
    const DkScissor tijera = {0, 0, w, h};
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
  };
  const uint32_t ranura_tabla = usa_rampa ? VistaDe(rampa_tabla_, 0x688, 0x688) : 0u;
  // Port 728: FSR 1 Lite (1-pass EASU + fused ramp/grading) and FSR 1 Full (EASU -> RCAS + fused ramp/grading).
  if (usa_fsr) {
    // If FXAA is also enabled alongside FSR 1 under DR, run DR-sized Console FXAA first into fxaa_salida_.
    if (fxaa) {
      const uint32_t fx_w = std::max(fuente->ancho_h, 1u);
      const uint32_t fx_h = std::max(fuente->alto_h, 1u);
      if (!fxaa_salida_.viva || fxaa_salida_.ancho != fx_w || fxaa_salida_.alto != fx_h) {
        if (fxaa_salida_.viva) DestruirImagen(fxaa_salida_);
        CrearImagen(fxaa_salida_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, fx_w, fx_h, 1, 1,
                    DkImageFlags_UsageRender, "FXAA DR output");
      }
      if (const DkShader* fs_fxaa = fxaa_salida_.viva ? ShaderRampa(kRampaFxaa) : nullptr) {
        if (const deko::Subida ubo_fx = Reservar(kBytesUboRampa, DK_UNIFORM_BUF_ALIGNMENT)) {
          const int32_t desp[4] = {0, 0, 0, 0};
          const float inv_fx[4] = {1.0f / float(fx_w), 1.0f / float(fx_h), 0.0f, 0.0f};
          const float paso_fx[4] = {1.0f / float(fx_w), 1.0f / float(fx_h), 1.0f, 1.0f};
          std::memcpy(ubo_fx.cpu, rampa_valores_.data() + 256 * 4, 8 * sizeof(float));
          std::memcpy(ubo_fx.cpu + 32, desp, sizeof(desp));
          std::memcpy(ubo_fx.cpu + 48, inv_fx, sizeof(inv_fx));
          std::memcpy(ubo_fx.cpu + 64, paso_fx, sizeof(paso_fx));
          const DkImageView vista_fx = VistaCompleta(fxaa_salida_.imagen);
          dkCmdBufBindRenderTarget(cmd, &vista_fx, nullptr);
          preparar_estado_salida(fx_w, fx_h);
          const DkShader* sh_fx[2] = {&vs_salida_, fs_fxaa};
          dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh_fx, 2);
          dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo_fx.gpu, kBytesUboRampa);
          dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(VistaDe(*fuente, 0x688, 0x688), 0));
          dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_tabla, 0));
          dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
          dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
          ++barreras_fragmentos_;
          peligros_.AlBarrera();
          fuente = &fxaa_salida_;
        }
      }
    }
    const uint32_t var_final = (usa_rampa ? 1u : 0u) | (graduacion_ ? 2u : 0u);
    const DkShader* fs_easu = ShaderFsrEasu(fsr_full ? 0u : var_final);
    const DkShader* fs_rcas = fsr_full ? ShaderFsrRcas(var_final) : nullptr;
    if (fs_easu && (!fsr_full || fs_rcas)) {
      bool ok_inter = !fsr_full;
      if (fsr_full) {
        if (!fsr_intermedia_.viva || fsr_intermedia_.ancho != ancho_salida || fsr_intermedia_.alto != alto_salida) {
          if (fsr_intermedia_.viva) DestruirImagen(fsr_intermedia_);
          CrearImagen(fsr_intermedia_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, ancho_salida, alto_salida, 1, 1,
                      DkImageFlags_UsageRender, "FSR 1 EASU intermediate");
        }
        ok_inter = fsr_intermedia_.viva;
      }
      if (ok_inter) {
        const float fsr_sharp = fh1::ajustes::FsrNitidez();
        const float fsr_flat = fh1::ajustes::FsrPlano();
        const uint32_t src_w = std::max(fuente->ancho_h, 1u);
        const uint32_t src_h = std::max(fuente->alto_h, 1u);
        // The picture in it: a resolved texture may have more rows or columns than the front buffer's.
        const uint32_t pic_w = std::clamp(origen.H(ancho), 1u, src_w);
        const uint32_t pic_h = std::clamp(origen.H(alto), 1u, src_h);
        const uint32_t dst_w = std::max(ancho_salida, 1u);
        const uint32_t dst_h = std::max(alto_salida, 1u);
        if (const deko::Subida ubo_fsr = Reservar(kBytesUboRampa, DK_UNIFORM_BUF_ALIGNMENT)) {
          const int32_t desp[4] = {0, 0, 0, 0};
          const float inv_fsr[4] = {1.0f / float(dst_w), 1.0f / float(dst_h), fsr_sharp, fsr_flat};
          const float paso_fsr[4] = {1.0f / float(src_w), 1.0f / float(src_h), float(pic_w) / float(dst_w),
                                     float(pic_h) / float(dst_h)};
          std::memcpy(ubo_fsr.cpu, rampa_valores_.data() + 256 * 4, 8 * sizeof(float));
          std::memcpy(ubo_fsr.cpu + 32, desp, sizeof(desp));
          std::memcpy(ubo_fsr.cpu + 48, inv_fsr, sizeof(inv_fsr));
          std::memcpy(ubo_fsr.cpu + 64, paso_fsr, sizeof(paso_fsr));
          // Pass 1: FSR 1 EASU -> fsr_intermedia_ (Full) or salida (Lite, fused ramp+grading).
          const DkImageView vista_p1 = VistaCompleta(fsr_full ? fsr_intermedia_.imagen : salida);
          dkCmdBufBindRenderTarget(cmd, &vista_p1, nullptr);
          preparar_estado_salida(ancho_salida, alto_salida);
          const DkShader* sh_easu[2] = {&vs_salida_, fs_easu};
          dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh_easu, 2);
          dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo_fsr.gpu, kBytesUboRampa);
          dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(VistaDe(*fuente, 0x688, 0x688), 0));
          dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_tabla, 0));
          dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
          if (fsr_full) {
            // Pass 2: FSR 1 RCAS -> salida (fused ramp+grading).
            dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
            ++barreras_fragmentos_;
            peligros_.AlBarrera();
            const DkImageView vista_p2 = VistaCompleta(salida);
            dkCmdBufBindRenderTarget(cmd, &vista_p2, nullptr);
            const DkShader* sh_rcas[2] = {&vs_salida_, fs_rcas};
            dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh_rcas, 2);
            dkCmdBufBindTexture(cmd, DkStage_Fragment, 0,
                                dkMakeTextureHandle(VistaDe(fsr_intermedia_, 0x688, 0x688), 0));
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
          }
          rop_sin_barrera_ = true;
          OlvidarEstado();
          return true;
        }
      }
    }
  }
  const uint32_t flag_rampa = usa_rampa ? kRampaTabla : 0u;
  const DkShader* fs = ShaderRampa((exacta ? kRampaExacta : 0) | (graduacion_ ? kRampaGraduacion : 0) |
                                   (fxaa ? kRampaFxaa : 0) | (nitidez != 0.0f ? kRampaNitidez : 0) | flag_rampa);
  if (!fs) {
    fs = ShaderRampa((exacta ? kRampaExacta : 0) | flag_rampa);
  }
  if (!fs) {
    return false;
  }
  const deko::Subida ubo = Reservar(kBytesUboRampa, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ubo) {
    return false;
  }
  const int32_t desplazamiento[4] = {0, 0, 0, 0};
  const float inverso[4] = {1.0f / float(std::max(ancho_salida, 1u)), 1.0f / float(std::max(alto_salida, 1u)), nitidez,
                            0.0f};
  const float paso_origen[4] = {1.0f / float(std::max(fuente->ancho_h, 1u)),
                                1.0f / float(std::max(fuente->alto_h, 1u)),
                                float(std::clamp(origen.H(ancho), 1u, std::max(fuente->ancho_h, 1u))) /
                                    float(std::max(ancho_salida, 1u)),
                                float(std::clamp(origen.H(alto), 1u, std::max(fuente->alto_h, 1u))) /
                                    float(std::max(alto_salida, 1u))};
  std::memcpy(ubo.cpu, rampa_valores_.data() + 256 * 4, 8 * sizeof(float));  // mezcla, efectos
  std::memcpy(ubo.cpu + 32, desplazamiento, sizeof(desplazamiento));
  std::memcpy(ubo.cpu + 48, inverso, sizeof(inverso));
  std::memcpy(ubo.cpu + 64, paso_origen, sizeof(paso_origen));
  const uint32_t ranura = VistaDe(*fuente, 0x688 /* RGBA */, 0x688);
  const DkImageView vista = VistaCompleta(salida);
  dkCmdBufBindRenderTarget(cmd, &vista, nullptr);
  preparar_estado_salida(ancho_salida, alto_salida);
  const DkShader* shaders[2] = {&vs_salida_, fs};
  dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo.gpu, kBytesUboRampa);
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(ranura, 0));
  dkCmdBufBindTexture(cmd, DkStage_Fragment, 1, dkMakeTextureHandle(ranura_tabla, 0));
  dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  rop_sin_barrera_ = true;
  OlvidarEstado();
  return true;
}

void RenderDk::AnotarDibujoHud() {
  ++hud_intentos_fotograma_;
  if (hud_ultimo_fotograma_ != fotograma_) {
    if (hud_ultimo_fotograma_ != 0) {
      const uint64_t hueco = fotograma_ > hud_ultimo_fotograma_ ? fotograma_ - hud_ultimo_fotograma_ - 1 : 0;
      if (hueco) {
        hud_huecos_ += hueco;
        if (hueco > hud_hueco_max_) hud_hueco_max_ = hueco;
        hud_ultimo_hueco_desde_ = hud_ultimo_fotograma_ + 1;
        hud_ultimo_hueco_hasta_ = fotograma_ - 1;
        if (hud_lineas_hueco_ < 32) {
          ++hud_lineas_hueco_;
          REXLOG_WARN("[deko3d] HUD anomaly: {} frame(s) without a format-10 draw attempt between frame {} and frame {} "
                      "(total gap frames {}, longest {}; total attempts {})",
                      hueco, hud_ultimo_fotograma_, fotograma_, hud_huecos_, hud_hueco_max_, hud_dibujos_);
        }
      }
    }
    hud_ultimo_fotograma_ = fotograma_;
  }
  ++hud_dibujos_;
}

void RenderDk::CerrarFotogramaHud(uint64_t fotograma_cerrado) {
  if (!fotograma_cerrado) {
    hud_intentos_fotograma_ = 0;
    hud_emitidos_fotograma_ = 0;
    return;
  }
  if (hud_intentos_fotograma_ == 0) {
    // Frames before the first HUD draw (boot/title) are not missing submissions.
    if (hud_ultimo_fotograma_ != 0) {
      ++hud_fotogramas_sin_intento_;
      hud_ultimo_sin_intento_ = fotograma_cerrado;
      if (hud_lineas_sin_intento_ < 32) {
        ++hud_lineas_sin_intento_;
        REXLOG_WARN("[deko3d] HUD anomaly: frame {} had no format-10 draw attempt (last attempt frame {}, total attempts {}, "
                    "total issued {})",
                    fotograma_cerrado, hud_ultimo_fotograma_, hud_dibujos_, hud_emitidos_);
      }
    }
  } else {
    ++hud_fotogramas_;
    if (hud_intentos_fotograma_ < hud_min_) hud_min_ = uint32_t(hud_intentos_fotograma_);
    if (hud_intentos_fotograma_ > hud_max_) hud_max_ = uint32_t(hud_intentos_fotograma_);
    if (hud_emitidos_fotograma_ == 0) {
      ++hud_fotogramas_todos_rechazados_;
      hud_ultimo_todos_rechazados_ = fotograma_cerrado;
      if (hud_lineas_todos_rechazados_ < 32) {
        ++hud_lineas_todos_rechazados_;
        REXLOG_WARN("[deko3d] HUD anomaly: frame {} had {} format-10 draw attempts and none was issued (last attempt frame {}, "
                    "total issued {})",
                    fotograma_cerrado, hud_intentos_fotograma_, hud_ultimo_fotograma_, hud_emitidos_);
      }
    }
  }
  hud_intentos_fotograma_ = 0;
  hud_emitidos_fotograma_ = 0;
}

bool RenderDk::Presentar(rex::ui::Presenter* presentador, const TexturaSwap& swap, uint32_t ancho, uint32_t alto) {
  RexSwitchPerfCount(0);  // the profiler's "juego N fps"
  const uint64_t hud_intentos_cuadro = hud_intentos_fotograma_;
  CerrarFotogramaHud(fotograma_);
  const uint64_t ahora = deko::AhoraNs();
  const deko::Dispositivo& disp_hitch = proveedor_.dispositivo();
  const uint64_t geo_hash_ahora = geometria_.activo() ? geometria_.estadisticas().bytes_huella : 0;
  const uint64_t bloques_ahora = disp_hitch.BloquesCreados();
  const uint64_t bloques_ns_ahora = disp_hitch.NsCreandoBloques();
  const uint64_t wait_idle_ahora = disp_hitch.EsperasInactiva();
  const uint64_t wait_idle_ns_ahora = disp_hitch.NsEsperaInactiva();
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
    if (ms >= 50.0) {
      // A frame of 50 ms or more: what the renderer did since the last swap (the game's own waits, saves and loads show as
      // gap ms before first work), at most 120 lines a run from 100 ms, 200 below.
      static uint32_t lineas = 0, lineas_largas = 0;
      if (ms >= 100.0 ? lineas_largas++ < 120 : lineas++ < 200) {
        const deko::EstadisticasNucleo n = nucleo_.TomarEstadisticas();
        const double prev_present_ms =
            ultimo_swap_fin_ns_ > ultimo_swap_ns_ ? double(ultimo_swap_fin_ns_ - ultimo_swap_ns_) / 1e6 : 0.0;
        const uint64_t inicio_espera = ultimo_swap_fin_ns_ > ultimo_swap_ns_ ? ultimo_swap_fin_ns_ : ultimo_swap_ns_;
        const double gap_ms =
            primer_trabajo_cuadro_ns_ > inicio_espera ? double(primer_trabajo_cuadro_ns_ - inicio_espera) / 1e6 : 0.0;
        const double work_ms =
            (primer_trabajo_cuadro_ns_ && ahora > primer_trabajo_cuadro_ns_)
                ? double(ahora - primer_trabajo_cuadro_ns_) / 1e6
                : 0.0;
        std::string sync_detalle;
        if (hitch_sync_n_) {
          sync_detalle = fmt::format(" (max {:08X} {}x{} fmt {} {:.1f} ms)", hitch_sync_base_, hitch_sync_w_,
                                     hitch_sync_h_, hitch_sync_fmt_, double(hitch_sync_max_ns_) / 1e6);
        }
        REXLOG_INFO("[deko3d] hitch: a frame of {:.0f} ms (swap {}); since the last one: {} draws, {} textures created and {} "
                    "uploaded ({:.1f} MB), {} shaders loaded from the cache and {} compiled in the background, the ring waited "
                    "for the GPU {:.1f} ms, {} copies; image heap {} MB in {} chunks, shader code {} KB; "
                    "prev_present {:.1f} ms, gap {:.1f} ms, first work to swap {:.1f} ms (waits included), wait_idle {:.1f} ms ({}x), sync_rb {} ({:.1f} ms){}, "
                    "memblk {} ({:.1f} ms), hud {} draws, hash {:.1f} MB tex + {:.1f} MB geo",
                    ms, dibujados_, dibujados_ - hitch_dibujos_, texturas_creadas_ - hitch_creadas_,
                    texturas_subidas_ - hitch_subidas_, double(bytes_subidos_ - hitch_bytes_) / 1048576.0,
                    aciertos_cache_ - hitch_cache_, compilados_en_fondo_ - hitch_fondo_,
                    double(nucleo_.NsEsperandoValla() - hitch_espera_ns_) / 1e6, copias_ - hitch_copias_, n.bytes_imagenes >> 20,
                    n.trozos_imagenes, n.bytes_codigo >> 10, prev_present_ms, gap_ms, work_ms,
                    double(wait_idle_ns_ahora - hitch_wait_idle_ns_) / 1e6, wait_idle_ahora - hitch_wait_idle_,
                    hitch_sync_n_, double(hitch_sync_ns_) / 1e6, sync_detalle, bloques_ahora - hitch_bloques_,
                    double(bloques_ns_ahora - hitch_bloques_ns_) / 1e6, hud_intentos_cuadro,
                    double(bytes_huella_ - hitch_tex_hash_) / 1048576.0,
                    double(geo_hash_ahora - hitch_geo_hash_) / 1048576.0);
      }
    }
    peor_swap_ms_ = std::max(peor_swap_ms_, ms);
    fh1::guardia30::Latir(ms);
  }
  hitch_dibujos_ = dibujados_;
  hitch_creadas_ = texturas_creadas_;
  hitch_subidas_ = texturas_subidas_;
  hitch_bytes_ = bytes_subidos_;
  hitch_cache_ = aciertos_cache_;
  hitch_fondo_ = compilados_en_fondo_;
  hitch_espera_ns_ = nucleo_.NsEsperandoValla();
  hitch_copias_ = copias_;
  hitch_tex_hash_ = bytes_huella_;
  hitch_geo_hash_ = geo_hash_ahora;
  hitch_bloques_ = bloques_ahora;
  hitch_bloques_ns_ = bloques_ns_ahora;
  hitch_wait_idle_ = wait_idle_ahora;
  hitch_wait_idle_ns_ = wait_idle_ns_ahora;
  hitch_sync_n_ = 0;
  hitch_sync_ns_ = 0;
  hitch_sync_max_ns_ = 0;
  primer_trabajo_cuadro_ns_ = 0;
  ultimo_swap_ns_ = ahora;
  RecogerCompilaciones();
  AsegurarTrabajo();
  MaterializarCuboRenderDirecto(nullptr);
  bool pintado = false;
  bool llamada = false;
  bool pintado_desde_destino = false;
  const uint32_t base = (swap.dword[1] & 0xFFFFF000) & 0x1FFFFFFF;
  // After a change of scale the screen keeps the last picture (nothing is painted) while the frames settle: no black or
  // white flash reaches the player. A front buffer still in its target is copied, as for a draw that samples it.
  const bool mantener = dr_mantener_ > 0;
  if (mantener) {
    --dr_mantener_;
    ++cuadros_mantenidos_;
    if (frontal_.pendiente) {
      MaterializarFrontal();
    }
  }
  // FH1 double-buffers its front buffer across two addresses (e.g. 1D728000 / 1C149000): remember both.
  if (base != ultimos_frontales_[0]) {
    ultimos_frontales_[1] = ultimos_frontales_[0];
    ultimos_frontales_[0] = base;
  }
  // The front buffer is still in its render target (and the texture was not written): painted from there.
  const bool desde_destino = frontal_.pendiente && frontal_.base == base;
  const ImagenDk* origen = desde_destino ? frontal_.destino : TexturaResuelta(base);
  const uint32_t ancho_origen = desde_destino ? frontal_.ancho : (origen ? origen->ancho : 0);
  const uint32_t alto_origen = desde_destino ? frontal_.alto : (origen ? origen->alto : 0);
  if (!origen) {
    ++frontales_sin_fuente_;
    if (resueltas_.empty()) {
      // Initial boot swap before the first resolved frame: benign, keep counter without WARN spam.
      ++rechazados_;
      ++causas_[4];
      REXLOG_DEBUG("[deko3d] Swap without a resolved texture at boot (cause 4)");
    } else {
      Rechazar(4, "Swap without a resolved texture");
    }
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
#if defined(__SWITCH2__)
    // The output is the screen's size: fh1_upscale takes the picture there, not the presenter's bilinear filter.
    uint32_t w_salida = 0, h_salida = 0;
    deko::TamanoDePantalla(w_salida, h_salida);
#else
    const uint32_t w_salida = w, h_salida = h;
#endif
    presentador->RefreshGuestOutput(w_salida, h_salida, 1280, 720, [&](rex::ui::Presenter::GuestOutputRefreshContext& c) {
      llamada = true;
      auto& contexto = static_cast<ContextoSalidaDeko3d&>(c);
      contexto.SetIs8bpc(true);
      const ImagenDk* fuente = origen;
      bool desde_destino_esta = desde_destino;
      if (desde_destino) {
        // Safe to paint directly from the render target (even with SMAA, FXAA, and DR) whenever its guest dimensions
        // match the front buffer's (w x h): exact 1280x720 targets have no padded rows below h.
        if (origen->ancho != w || origen->alto != h) {
          MaterializarFrontal();
          fuente = TexturaResuelta(base);
          desde_destino_esta = false;
        } else {
          frontal_.pendiente = false;
          if (frontales_obsoletas_[0] != base) {
            frontales_obsoletas_[1] = frontales_obsoletas_[0];
            frontales_obsoletas_[0] = base;
          }
        }
      }
      pintado = fuente && PintarSalida(contexto.imagen(), contexto.ancho(), contexto.alto(), *fuente, w, h);
      pintado_desde_destino = pintado && desde_destino_esta;
      if (pintado_desde_destino && frontal_.destino && frontal_.resuelta) {
        FrontalDirecto* ranura = nullptr;
        for (FrontalDirecto& d : frontales_directos_) {
          if (d.valido && d.base == base) {
            ranura = &d;
            break;
          }
        }
        if (!ranura) {
          for (FrontalDirecto& d : frontales_directos_) {
            if (!d.valido) {
              ranura = &d;
              break;
            }
          }
        }
        if (!ranura) {
          // Third distinct front address: reuse the oldest record's slot (strict preserves it by copying first;
          // default lazy drops it and invalidates its resolved texture without an eager copy).
          ranura = &frontales_directos_[0];
          for (FrontalDirecto& d : frontales_directos_) {
            if (d.fotograma < ranura->fotograma) ranura = &d;
          }
          static const bool estricto = REXCVAR_GET(fh1_dk_frontal_directo_estricto);
          if (estricto) {
            MaterializarFrontalDirecto(*ranura);
          } else {
            DescartarFrontalDirecto(*ranura);
          }
        }
        ranura->valido = true;
        ranura->base = base;
        ranura->destino_ptr = frontal_.destino;
        ranura->resuelta_ptr = &frontal_.resuelta->imagen;
        ranura->serie_destino = frontal_.destino->serie;
        ranura->escritura_destino = frontal_.destino->escritura;
        ranura->serie_resuelta = frontal_.resuelta->imagen.serie;
        ranura->ancho = frontal_.ancho;
        ranura->alto = frontal_.alto;
        ranura->fotograma = fotograma_;
      } else {
        OlvidarFrontalDirecto(base);
      }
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
      ++intervalos_swap_;
      cuadros_sobre_35_ += dt > 35'000'000ull;
      cuadros_sobre_50_ += dt > 50'000'000ull;
      cuadro_max_ns_ = std::max(cuadro_max_ns_, dt);
      // Unrounded durations: the interval percentiles and the run p99 both use these exact ns values.
      cuadros_ns_.push_back(dt);
      corrida_.Anotar(dt, ahora_cuadro, corrida_primer_swap_ns_);
    } else {
      corrida_primer_swap_ns_ = ahora_cuadro;
    }
    cuadro_ns_ = ahora_cuadro;
  }
  geometria_.NuevoFotograma(fotograma_);
  PerfilAlCambiarDeFotograma();
  if (pintado) {
    ++presentados_;
    if (pintado_desde_destino) {
      ++frontales_pintados_destino_;
    } else {
      ++frontales_pintados_resuelta_;
      if (frontales_obsoletas_[0] == base) frontales_obsoletas_[0] = 0;
      if (frontales_obsoletas_[1] == base) frontales_obsoletas_[1] = 0;
      OlvidarFrontalDirecto(base);
    }
  } else if (mantener) {
    // held: counted above
  } else if (llamada) {
    ++presentados_fallidos_;
  } else {
    ++cuadros_sin_pintar_;
  }
  {
    const uint32_t dibujos_cuadro = uint32_t(dibujados_ - dibujados_ultimo_swap_);
    dibujados_ultimo_swap_ = dibujados_;
    Fh1NotificarDibujosFotograma(dibujos_cuadro);
  }
  EscribirLecturasTerminadas();
  LeerOclusionesTerminadas();
  CerrarFotogramaDeLaGuardiaDelCielo();
  SoltarTexturasSiHaceFalta();
  RecortarDestinosSiHaceFalta();
  GuardarCacheSiHaceFalta(false);
  GobernarResolucion();  // dynamic resolution (fh1_dk_dr): at a Swap's end, nothing bound or pending
  AplicarMsaaPedido();
  RefrescarCalientes();  // Ports 654/712: refresh single-cache-line hot switch table once per Swap
  if (ms_gemelos_pendientes_) {
    SoltarGemelos1x();
  }
  InformePeriodico();
  ultimo_swap_fin_ns_ = deko::AhoraNs();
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
    informe_gpu_trabajos_detallados_ = gpu_trabajos_detallados_;
    informe_espera_ns_ = nucleo_.NsEsperandoValla();
    informe_saltados_ = borrados_saltados_;
    informe_z_temprana_ = dibujos_z_temprana_;
    informe_categorias_ = gpu_categorias_ns_;
    informe_etapas_ = ns_etapas_;
    informe_ns_cat_ = ns_cat_;
    informe_medidos_cat_ = dibujos_medidos_cat_;
    informe_dedupe_bytes_ = dedupe_.bytes_ahorrados();
    informe_intercambios_ = intercambios_;
    informe_restauraciones_ = restauraciones_;
    informe_cubos_ = cubos_refrescados_;
    informe_cubo_directo_copias_ = cubo_directo_copias_;
    informe_cubo_mip_directos_ = cubo_mip_directos_;
    informe_cubo_pingpongs_ = cubo_pingpongs_;
    informe_cielos_ = cielo_aplazados_;
    informe_copias_3d_ = copias_3d_;
    informe_copias_motor_ = copias_motor_;
    informe_pixeles_copias_3d_ = pixeles_copias_3d_;
    informe_pixeles_copias_motor_ = pixeles_copias_motor_;
    informe_barreras_fragmentos_ = barreras_fragmentos_;
    informe_intervalos_swap_ = intervalos_swap_;
    informe_presentados_ = presentados_;
    informe_presentados_fallidos_ = presentados_fallidos_;
    informe_cuadros_mantenidos_ = cuadros_mantenidos_;
    informe_cuadros_sin_pintar_ = cuadros_sin_pintar_;
    informe_barreras_evitadas_ = barreras_evitadas_;
    informe_desbordes_peligros_ = peligros_.Desbordes();
    informe_pases_tiled_cache_ = pases_tiled_cache_;
    informe_envios_parciales_ = envios_parciales_;
    informe_copias_unidas_ = copias_unidas_;
    informe_copias_repetidas_ = copias_repetidas_;
    informe_res_completas_ = res_completas_;
    informe_res_completas_swap_ = res_completas_swap_;
    informe_res_completas_lee_ = res_completas_lee_;
    informe_res_completas_formato_ = res_completas_formato_;
    informe_res_completas_mascara_ = res_completas_mascara_;
    informe_res_completas_sinborrado_ = res_completas_sinborrado_;
    informe_res_completas_otras_ = res_completas_otras_;
    informe_vs_espec_ = vs_espec_;
    informe_ps_recortados_ = ps_recortados_;
    informe_enlaces_vs_ = enlaces_vs_;
    informe_enlaces_ps_ = enlaces_ps_;
    informe_vs_espec_esperando_ = vs_espec_esperando_;
    informe_stencil_inertes_ = stencil_inertes_;
    informe_ps_espec_ = ps_espec_;
    informe_ps_espec_esperando_ = ps_espec_esperando_;
    informe_frontales_ = frontales_ahorrados_;
    informe_hud_dibujos_ = hud_dibujos_;
    informe_hud_fotogramas_ = hud_fotogramas_;
    informe_hud_huecos_ = hud_huecos_;
    informe_hud_emitidos_ = hud_emitidos_;
    informe_hud_sin_intento_ = hud_fotogramas_sin_intento_;
    informe_hud_todos_rechazados_ = hud_fotogramas_todos_rechazados_;
    informe_frontales_pintados_destino_ = frontales_pintados_destino_;
    informe_frontales_pintados_resuelta_ = frontales_pintados_resuelta_;
    informe_frontales_sin_fuente_ = frontales_sin_fuente_;
    informe_bandas_ = bandas_completadas_;
    informe_registros_empujados_ = registros_empujados_;
    informe_empujes_ = empujes_;
    informe_geometria_ = geometria_.estadisticas();
    informe_bytes_huella_ = bytes_huella_;
    informe_bytes_ahorrados_muestra_ = bytes_ahorrados_muestra_;
    informe_muestras_aciertos_ = muestras_aciertos_;
    informe_huellas_aplazadas_ = huellas_aplazadas_;
    informe_texturas_reusadas_ = texturas_reusadas_;
    informe_chunk_hits_ = chunk_stats_.hits;
    informe_chunk_draws_ = chunk_stats_.draws_replayed;
    informe_chunk_built_ = chunk_stats_.built;
    informe_chunk_expired_ = chunk_stats_.expired;
    informe_chunk_ctx_mismatch_ = chunk_stats_.ctx_mismatch;
    informe_chunk_unsupported_ = chunk_stats_.unsupported;
    informe_chunk_invalidated_ = chunk_stats_.invalidated;
    informe_chunk_exp_sh_ = chunk_stats_.exp_sh;
    informe_chunk_exp_tx_ = chunk_stats_.exp_tx;
    informe_chunk_exp_rs_ = chunk_stats_.exp_rs;
    informe_chunk_exp_mt_ = chunk_stats_.exp_mt;
    informe_chunk_exp_geo_ = chunk_stats_.exp_geo;
    informe_chunk_rs_refreshed_ = chunk_stats_.rs_refreshed;
    informe_chunk_mt_revalidated_ = chunk_stats_.mt_revalidated;
    informe_chunk_geo_revalidated_ = chunk_stats_.geo_revalidated;
    informe_chunk_replay_cmds_draws_ = chunk_stats_.replay_cmds_draws;
    std::memcpy(informe_chunk_reasons_, chunk_stats_.unsupported_reasons, sizeof(informe_chunk_reasons_));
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
      "[deko3d] last {:.0f} s: {:.1f} swap intervals/s ({} swap intervals; {} successful paints, {} failed paints, {} "
      "held, {} without a paint attempt), {:.0f} draws per frame ({} rejected in total); GPU "
      "{:.2f} ms per frame ({} works measured); per frame: {:.1f} copies, {:.1f} clears, {:.1f} full barriers, {:.2f} MB uploaded (vertices, "
      "indices, constants, textures); recording a draw {:.2f} us in RenderDk (without GPU waits); textures: {} live ({} MB), {} created "
      "and {} uploaded ({} MB) in the interval; read-backs to the guest {}; {} works, {} slot changes for a "
      "full upload ring in total, commands max {} KB; images {} MB in {} chunks; shaders: {} from the cache, {} compiled "
      "on the spot, {} in the background (in total)",
      segundos, double(intervalos_swap_ - informe_intervalos_swap_) / segundos,
      intervalos_swap_ - informe_intervalos_swap_, presentados_ - informe_presentados_,
      presentados_fallidos_ - informe_presentados_fallidos_, cuadros_mantenidos_ - informe_cuadros_mantenidos_,
      cuadros_sin_pintar_ - informe_cuadros_sin_pintar_, double(dibujos) / fotogramas, rechazados_,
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
  if (!cuadros_ns_.empty()) {
    // The 20 FPS target reads off this line: a stable 20 is "p95 at most 50 ms" (and 30 is 33.3).
    std::sort(cuadros_ns_.begin(), cuadros_ns_.end());
    const size_t n = cuadros_ns_.size();
    // Nearest-rank percentile at ceil(q * N), exact unrounded ns durations.
    const auto p = [&](double q) {
      const size_t rango = std::clamp<size_t>(size_t(std::ceil(q * double(n))), 1, n);
      return double(cuadros_ns_[rango - 1]) / 1e6;
    };
    const auto sobre = [&](uint64_t ns) {
      return 100.0 * double(cuadros_ns_.end() - std::upper_bound(cuadros_ns_.begin(), cuadros_ns_.end(), ns)) /
             double(n);
    };
    uint64_t suma = 0;
    for (const uint64_t ns : cuadros_ns_) suma += ns;
    FH1_INFORME_ANILLO("[deko3d] frame time percentiles (swap intervals, nearest rank ceil(q*N), unrounded): mean {:.2f} ms "
                       "({:.1f} FPS), p50 {:.2f}, p90 {:.2f}, p95 {:.2f} ({:.1f} FPS), p99 {:.2f}, shortest {:.2f}; over "
                       "40 ms {:.0f} %, over 45 {:.0f} %, over 50 {:.0f} %, over 55 {:.0f} %, over 66.7 {:.0f} %, over "
                       "100 {:.0f} %",
                       double(suma) / double(n) / 1e6, 1e9 * double(n) / double(suma), p(0.50), p(0.90), p(0.95),
                       1000.0 / p(0.95), p(0.99), double(cuadros_ns_.front()) / 1e6, sobre(40'000'000),
                       sobre(45'000'000), sobre(50'000'000), sobre(55'000'000), sobre(66'666'667), sobre(100'000'000));
    {
      // Where the frames fall, in 4.17 ms bins (a quarter of a 60 Hz refresh): frames quantized to the guest's vblank pairs
      // would stand in the bins around 33.3, 50 and 66.7 ms with nothing between them.
      std::string histograma;
      uint32_t bin[26] = {};
      for (const uint64_t ns : cuadros_ns_) {
        ++bin[std::min<uint32_t>(25, uint32_t(double(ns) / 4'166'666.6667))];
      }
      for (uint32_t i = 8; i < 26; ++i) {
        histograma += fmt::format("{}{:.1f}", i == 8 ? "" : " ", 100.0 * double(bin[i]) / double(n));
      }
      FH1_INFORME_ANILLO("[deko3d] frame time histogram, % of frames per 4.17 ms bin from 33.3 ms (the first bin) to 100+: {}",
                         histograma);
    }
    cuadros_ns_.clear();
  }
  if (!corrida_.Vacia()) {
    // Bounded, warmup-excluded last 600 s window (fh1_dk_corrida.h): exact nearest-rank p99 at ceil(0.99 * N) from
    // unrounded ns durations, never the since-boot counter that included startup and unbounded history.
    fh1::nativo::ResumenCuadros rc;
    corrida_.Resumen(rc);
    const double media_ms = rc.suma_ns ? double(rc.suma_ns) / double(rc.n) / 1e6 : 0.0;
    const double fps = rc.suma_ns ? 1e9 * double(rc.n) / double(rc.suma_ns) : 0.0;
    FH1_INFORME_ANILLO("[deko3d] run frame times (bounded last 600 s window after 30 s warmup; {} swap intervals over "
                       "{:.1f} s; nearest-rank p99 at ceil(0.99*N) from unrounded durations): mean {:.2f} ms ({:.1f} FPS), "
                       "p50 {:.2f}, p95 {:.2f}, p99 {:.2f}, longest {:.2f} ms",
                       rc.n, double(rc.ultimo_fin_ns - rc.primero_fin_ns) / 1e9, media_ms, fps, rc.p50_ms, rc.p95_ms,
                       rc.p99_ms, double(rc.max_ns) / 1e6);
  }
  uint64_t delta_cat[kGpuCategorias] = {};  // vinte66: per-category draw deltas, captured before informe_dibujos_cat_ advances
  {
    const auto d = [&](uint32_t c) { delta_cat[c] = dibujos_cat_[c] - informe_dibujos_cat_[c]; return double(delta_cat[c]) / fotogramas; };
    FH1_INFORME_ANILLO("[deko3d] draws per frame by pass: shadows {:.0f}, scene {:.0f} ({:.0f} of them depth-only), "
                       "reflection {:.0f}, 320 {:.0f}, smaller {:.0f}, scene without depth {:.0f}, rest {:.0f}",
                       d(kGpuSombras), d(kGpuEscena), double(dibujos_solo_z_ - informe_solo_z_) / fotogramas,
                       d(kGpuReflejo), d(kGpu320), d(kGpuMenores), d(kGpuEscenaSinProfundidad),
                       d(kGpuOtros) + d(kGpuCopias) + d(kGpuBorrados));
    informe_dibujos_cat_ = dibujos_cat_;
    informe_solo_z_ = dibujos_solo_z_;
  }
  {
    // vinte66 (instrumentation only): estimated ring-thread (recorder CPU) time per frame by pass. The stage cuts
    // are 1-in-8 sampled, so each category's sampled ns are scaled by (that category's draws this interval /
    // sampled draws that reached the final cut in this category). Stage-0 prep is attributed to the previous
    // draw's pass (categoria_pase_ is set when a pass begins); copies/clears do not record draws, so they read 0.
    const auto rec = [&](uint32_t c) {
      const uint64_t med = dibujos_medidos_cat_[c] - informe_medidos_cat_[c];
      if (!med) return 0.0;
      const double draws_c = double(delta_cat[c]);
      return double(ns_cat_[c] - informe_ns_cat_[c]) * (draws_c / double(med)) / 1e6 / fotogramas;
    };
    FH1_INFORME_ANILLO("[deko3d] recorder CPU per frame by pass (estimated, ring thread): shadows {:.2f} ms, scene "
                       "{:.2f}, reflection {:.2f}, 320 {:.2f}, smaller {:.2f}, scene without depth {:.2f}, rest {:.2f}",
                       rec(kGpuSombras), rec(kGpuEscena), rec(kGpuReflejo), rec(kGpu320), rec(kGpuMenores),
                       rec(kGpuEscenaSinProfundidad), rec(kGpuOtros));
  }
  const uint64_t trabajos_totales = gpu_trabajos_ - informe_gpu_trabajos_;
  const uint64_t trabajos_detallados = gpu_trabajos_detallados_ - informe_gpu_trabajos_detallados_;
  const double escala_cat =
      (trabajos_detallados > 0 && trabajos_totales > 0) ? (double(trabajos_totales) / double(trabajos_detallados)) : 0.0;
  const auto ms = [&](uint32_t c) {
    const double base = double(gpu_categorias_ns_[c] - informe_categorias_[c]) / 1e6 / fotogramas;
    if (c == kGpuHuecoEntreTrabajos) {
      return base;
    }
    return base * escala_cat;
  };
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: GPU shadows {:.2f} ms, scene {:.2f}, reflection {:.2f}, 320 {:.2f}, smaller {:.2f}, copies "
      "{:.2f}, clears {:.2f}, rest {:.2f}, scene without depth {:.2f}, GPU idle between works {:.2f}, SMAA {:.2f}, rain {:.2f}; the "
      "ring waited for the GPU {:.2f} ms; clears skipped {:.1f}; draws with early Z {:.0f}",
      ms(kGpuSombras), ms(kGpuEscena), ms(kGpuReflejo), ms(kGpu320), ms(kGpuMenores), ms(kGpuCopias), ms(kGpuBorrados),
      ms(kGpuOtros), ms(kGpuEscenaSinProfundidad), ms(kGpuHuecoEntreTrabajos), ms(kGpuSmaa), ms(kGpuLluvia),
      double(nucleo_.NsEsperandoValla() - informe_espera_ns_) / 1e6 / fotogramas,
      double(borrados_saltados_ - informe_saltados_) / fotogramas,
      double(dibujos_z_temprana_ - informe_z_temprana_) / fotogramas);
  const auto us = [&](uint32_t e) { return medidos ? double(ns_etapas_[e] - informe_etapas_[e]) / double(medidos) / 1e3 : 0.0; };
  static constexpr const char* kFasesSm[3] = {"watching", "APPLYING", "off"};
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: {:.2f} swaps instead of copies, {:.2f} restores, {:.2f} cubes from resolved "
      "faces (direct cube: {:.1f} resolves, {:.1f} mip-direct, {:.1f} ping-pongs), {:.2f} skies deferred (guard {}), {:.2f} MB of vertices not copied (repeated in the work); "
      "shadow minimum: phase {}, {} cycles ({} clean in a row, {} applied), {} mismatches; per draw on the "
      "ring: setup {:.2f} us, textures {:.2f}, state {:.2f}, vertices {:.2f}, indices {:.2f}, constants and draw "
      "{:.2f}",
      double(intercambios_ - informe_intercambios_) / fotogramas,
      double(restauraciones_ - informe_restauraciones_) / fotogramas,
      double(cubos_refrescados_ - informe_cubos_) / fotogramas,
      double(cubo_directo_copias_ - informe_cubo_directo_copias_) / fotogramas,
      double(cubo_mip_directos_ - informe_cubo_mip_directos_) / fotogramas,
      double(cubo_pingpongs_ - informe_cubo_pingpongs_) / fotogramas,
      double(cielo_aplazados_ - informe_cielos_) / fotogramas,
      cielo_guardia_ == kCieloAplazando ? "passed" : cielo_guardia_ == kCieloDescartado ? "dropped" : "watching",
      double(dedupe_.bytes_ahorrados() - informe_dedupe_bytes_) / 1048576.0 / fotogramas, kFasesSm[sm_fase_ % 3],
      sm_ciclos_, sm_limpios_seguidos_, sm_ciclos_aplicados_, sm_diferencias_, us(0), us(1), us(2), us(3), us(4), us(5));
  if (cielo_guardia_ != kCieloAplazando || cielo_rej_cat_ || cielo_rej_opaco_ || cielo_rej_z_ || cielo_rej_stencil_ ||
      cielo_rej_salidas_ || cielo_rej_idx_ || cielo_rej_dib0_ || cielo_rej_ocl_) {
    FH1_INFORME_ANILLO("[deko3d] sky guard detail: seen {} rej cat={} opaco={} z={} stencil={} out={} idx={} dib0={} "
                       "ocl={}",
                       cielo_ps_visto_, cielo_rej_cat_, cielo_rej_opaco_, cielo_rej_z_, cielo_rej_stencil_,
                       cielo_rej_salidas_, cielo_rej_idx_, cielo_rej_dib0_, cielo_rej_ocl_);
  }
  if (msaa_ > 0) {
    FH1_INFORME_ANILLO("[deko3d] MSAA (fh1_msaa = {}), in total: {} multisampled pass changes, {} resolves read by the "
                       "multisampled copy shaders, shaders {}",
                       msaa_, pases_ms_, copias_ms_, fs_copia_ms_valido_ ? "ok" : "NOT compiled");
  }
  if (faros_shader_ || faros_vistos_ || faros_sin_recorte_) {
    FH1_INFORME_ANILLO("[deko3d] headlight pools (fh1_dk_recorte_faros), in total: {} pools, {} cut to their light ({} "
                       "of them off screen, not drawn), {} left full screen; {:.1f} Mpx not drawn ({:.0f} % of the cut "
                       "passes' pixels), {} with depth bounds; full-screen reasons: {} gate (blend/window/tiled), {} cookie, {} ramp, {} "
                       "rect constants, {} det, {} VTE, {} behind camera, {} empty rect",
                       faros_shader_, faros_vistos_, faros_fuera_, faros_sin_recorte_,
                       double(faros_pixeles_ahorrados_) / 1e6,
                       faros_vistos_ ? 100.0 * double(faros_pixeles_ahorrados_) / (double(faros_vistos_) * 1280.0 * 720.0)
                                     : 0.0,
                       faros_con_z_, faros_gate_, faros_galleta_, faros_rampa_, faros_rect_const_, faros_rect_det_, faros_rect_vte_,
                       faros_rect_camara_, faros_rect_vacia_);
  }
  {
    const uint64_t hud_frames = hud_fotogramas_ - informe_hud_fotogramas_;
    const uint64_t hud_intentos = hud_dibujos_ - informe_hud_dibujos_;
    const uint64_t hud_emitidos = hud_emitidos_ - informe_hud_emitidos_;
    FH1_INFORME_ANILLO(
        "[deko3d] HUD format-10 passes: {:.1f} attempts and {:.1f} issued draws per frame ({} attempts, {} issued in the "
        "interval; {} frames with attempts, min {}, max {}), {} frames without an attempt (last frame {}), {} all-rejected "
        "frames (last frame {}), {} frames without attempts between them (longest gap {} frames, last gap frames {}..{}); "
        "{} attempts and {} issued in total; HUD skips a frame: viz {}, cuenta0 {}, invisibles {}, sin destino {}, "
        "resets {}, encuadre {}, entrada/ps {}, pase {}",
        double(hud_intentos) / fotogramas, double(hud_emitidos) / fotogramas, hud_intentos, hud_emitidos, hud_frames,
        hud_frames ? hud_min_ : 0u, hud_frames ? hud_max_ : 0u,
        hud_fotogramas_sin_intento_ - informe_hud_sin_intento_, hud_ultimo_sin_intento_,
        hud_fotogramas_todos_rechazados_ - informe_hud_todos_rechazados_, hud_ultimo_todos_rechazados_,
        hud_huecos_ - informe_hud_huecos_, hud_hueco_max_,
        hud_ultimo_hueco_desde_, hud_ultimo_hueco_hasta_, hud_dibujos_, hud_emitidos_,
        hud_saltados_[0] - informe_hud_saltados_[0], hud_saltados_[1] - informe_hud_saltados_[1],
        hud_saltados_[2] - informe_hud_saltados_[2], hud_saltados_[3] - informe_hud_saltados_[3],
        hud_saltados_[4] - informe_hud_saltados_[4], hud_saltados_[5] - informe_hud_saltados_[5],
        hud_saltados_[6] - informe_hud_saltados_[6], hud_saltados_[7] - informe_hud_saltados_[7]);
    informe_hud_saltados_ = hud_saltados_;
    hud_min_ = UINT32_MAX;
    hud_max_ = 0;
    hud_hueco_max_ = 0;
  }
  {
    const uint64_t swaps = intervalos_swap_ - informe_intervalos_swap_;
    const double d = double(std::max<uint64_t>(swaps, 1));
    FH1_INFORME_ANILLO(
        "[deko3d] per swap ({} swap intervals): {:.2f} successful paints ({:.2f} painted from their target, {:.2f} from "
        "a resolved image), {:.2f} failed paints, {:.2f} held, {:.2f} without a paint attempt, {:.2f} without a front "
        "source",
        swaps, double(presentados_ - informe_presentados_) / d,
        double(frontales_pintados_destino_ - informe_frontales_pintados_destino_) / d,
        double(frontales_pintados_resuelta_ - informe_frontales_pintados_resuelta_) / d,
        double(presentados_fallidos_ - informe_presentados_fallidos_) / d,
        double(cuadros_mantenidos_ - informe_cuadros_mantenidos_) / d,
        double(cuadros_sin_pintar_ - informe_cuadros_sin_pintar_) / d,
        double(frontales_sin_fuente_ - informe_frontales_sin_fuente_) / d);
  }
  if (const auto& oc = oclusion_.estadisticas(); oc.tramos_contados || oc.tramos_sin_espacio) {
    FH1_INFORME_ANILLO("[deko3d] occlusion queries (DkCounter_SamplesPassed), in total: {} spans ({} full-slot drops), "
                       "{} published (avg {:.1f}, max {} samples)",
                       oc.tramos_contados, oc.tramos_sin_espacio, oc.consultas_publicadas,
                       oc.consultas_publicadas ? double(oc.muestras_publicadas) / double(oc.consultas_publicadas) : 0.0,
                       oc.max_muestras);
  }
  FH1_INFORME_ANILLO(
      "[deko3d] per frame: {:.1f} copy draws on the 3D engine ({:.2f} Mpx), {:.1f} experimental copy-engine transfers "
      "({:.2f} Mpx), {:.1f} fragment barriers ({:.1f} avoided, {:.2f} hazard overflows, vinte67), {:.1f} full barriers, "
      "{:.1f} tiled-cache passes, {:.2f} resolves skipped as repeats, "
      "{:.1f} partial submits, {:.2f} band copies merged, {:.2f} front buffers painted "
      "from their target without a copy ({} copied in total, {}), {:.2f} bands cleared; full-frame colour resolves "
      "{:.2f}/frame: swapped {:.2f}, read-non-swap {:.2f}, format/scale {:.2f}, mask {:.2f}, no-clear {:.2f}, other {:.2f}; "
      "constants by difference: {:.1f} registers and {:.1f} pushes per draw",
      double(copias_3d_ - informe_copias_3d_) / fotogramas,
      double(pixeles_copias_3d_ - informe_pixeles_copias_3d_) / 1e6 / fotogramas,
      double(copias_motor_ - informe_copias_motor_) / fotogramas,
      double(pixeles_copias_motor_ - informe_pixeles_copias_motor_) / 1e6 / fotogramas,
      double(barreras_fragmentos_ - informe_barreras_fragmentos_) / fotogramas,
      double(barreras_evitadas_ - informe_barreras_evitadas_) / fotogramas,
      double(peligros_.Desbordes() - informe_desbordes_peligros_) / fotogramas,
      double(barreras_ - informe_barreras_) / fotogramas,
      double(pases_tiled_cache_ - informe_pases_tiled_cache_) / fotogramas,
      double(copias_repetidas_ - informe_copias_repetidas_) / fotogramas,
      double(envios_parciales_ - informe_envios_parciales_) / fotogramas,
      double(copias_unidas_ - informe_copias_unidas_) / fotogramas,
      double(frontales_ahorrados_ - informe_frontales_) / fotogramas, frontales_copiados_,
      FrontalApagado() ? "cooldown after a late read" : "on", double(bandas_completadas_ - informe_bandas_) / fotogramas,
      double(res_completas_ - informe_res_completas_) / fotogramas,
      double(res_completas_swap_ - informe_res_completas_swap_) / fotogramas,
      double(res_completas_lee_ - informe_res_completas_lee_) / fotogramas,
      double(res_completas_formato_ - informe_res_completas_formato_) / fotogramas,
      double(res_completas_mascara_ - informe_res_completas_mascara_) / fotogramas,
      double(res_completas_sinborrado_ - informe_res_completas_sinborrado_) / fotogramas,
      double(res_completas_otras_ - informe_res_completas_otras_) / fotogramas,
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
    formas.reserve(censo_copias_n_);
    for (uint32_t i = 0; i < censo_copias_n_; ++i) {
      formas.emplace_back(censo_copias_veces_[i], censo_copias_forma_[i]);
    }
    std::sort(formas.rbegin(), formas.rend());
    std::string lista;
    for (size_t k = 0; k < formas.size() && k < 14; ++k) {
      const uint64_t f = formas[k].second;
      const char* ruta = (f >> 63) & 1 ? "copy-engine" : "3D-draw";
      lista += fmt::format("{} {} {}x{} from {}x{}{} x{:.1f};", ruta, (f >> 62) & 1 ? "depth" : "color",
                           (f >> 36) & 0xFFF, (f >> 24) & 0xFFF, (f >> 12) & 0xFFF, f & 0xFFF,
                           ((f >> 60) & 3) > 1 ? " MSAA" : "", double(formas[k].first) / fotogramas);
    }
    FH1_INFORME_ANILLO("[deko3d] copies by shape and route, a frame ({} shapes): {}", formas.size(), lista);
    censo_copias_n_ = 0;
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
  if (chunk_stats_.hits || chunk_stats_.misses || chunk_stats_.built || chunk_stats_.unsupported ||
      chunk_stats_.ctx_mismatch || chunk_stats_.expired || chunk_stats_.invalidated) {
    char reasons_buf[192];
    size_t rpos = 0;
    reasons_buf[0] = '\0';
    for (uint32_t k = 0; k < 16u; ++k) {
      const uint64_t delta = chunk_stats_.unsupported_reasons[k] - informe_chunk_reasons_[k];
      if (!delta || rpos >= sizeof(reasons_buf)) continue;
      const int n = std::snprintf(reasons_buf + rpos, sizeof(reasons_buf) - rpos, " r%u=%llu", k,
                                  static_cast<unsigned long long>(delta));
      if (n > 0) rpos += std::min<size_t>(size_t(n), sizeof(reasons_buf) - rpos - 1u);
    }
    FH1_INFORME_ANILLO(
        "[deko3d] compiled chunks: {:.1f} hits/f ({:.1f} draws/f, {} replay_cmds), built {}, expired {} "
        "(sh={} tx={} rs={} mt={} geo={}), reval (rs_ref={} mt_rev={} geo_rev={}), ctx_mismatch {}, unsupported {}, "
        "invalidated {}, table {}/{}/{}{}",
        double(chunk_stats_.hits - informe_chunk_hits_) / fotogramas,
        double(chunk_stats_.draws_replayed - informe_chunk_draws_) / fotogramas,
        chunk_stats_.replay_cmds_draws - informe_chunk_replay_cmds_draws_,
        chunk_stats_.built - informe_chunk_built_,
        chunk_stats_.expired - informe_chunk_expired_,
        chunk_stats_.exp_sh - informe_chunk_exp_sh_,
        chunk_stats_.exp_tx - informe_chunk_exp_tx_,
        chunk_stats_.exp_rs - informe_chunk_exp_rs_,
        chunk_stats_.exp_mt - informe_chunk_exp_mt_,
        chunk_stats_.exp_geo - informe_chunk_exp_geo_,
        chunk_stats_.rs_refreshed - informe_chunk_rs_refreshed_,
        chunk_stats_.mt_revalidated - informe_chunk_mt_revalidated_,
        chunk_stats_.geo_revalidated - informe_chunk_geo_revalidated_,
        chunk_stats_.ctx_mismatch - informe_chunk_ctx_mismatch_,
        chunk_stats_.unsupported - informe_chunk_unsupported_,
        chunk_stats_.invalidated - informe_chunk_invalidated_,
        chunks_live_,
        chunks_tombstones_,
        kChunkTableSize,
        reasons_buf);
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
    DesactivarTiledCache(true);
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
  DesactivarTiledCache(true);
  dkCmdBufBarrier(nucleo_.comandos(), DkBarrier_Full, 0);
  MarcarPaso(nucleo_.comandos(), paso);
}

void RenderDk::MarcarTransferencia(uint32_t sitio, const ImagenDk* origen, const ImagenDk* destino, uint32_t ancho,
                                   uint32_t alto) {
  if (!progreso_bloque_) {
    return;
  }
  DkCmdBuf cmd = nucleo_.comandos();
  DesactivarTiledCache(true);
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
                                                              "scene without Z", "gap",     "SMAA",    "rain"};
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
  double total = 0;
  std::array<double, 3> copias_ns{};  // 1: 3D engine copy draws, 2: experimental copy-engine transfers
  std::array<uint32_t, 3> copias_n{};
  std::array<double, 4> smaa_ns{};  // SMAA passes 1-3 of the profiled frame
  // by route and kind: color 1x, depth 1x, color MSAA, depth MSAA
  std::array<std::array<std::pair<double, uint32_t>, 4>, 3> copias_clase{};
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
      const uint32_t ruta = m.copia == 2 ? 2u : 1u;
      copias_ns[ruta] += ns;
      ++copias_n[ruta];
      const uint32_t clase = (m.texturas ? 1u : 0u) | (m.tex_formato > 1 ? 2u : 0u);
      copias_clase[ruta][clase].first += ns;
      ++copias_clase[ruta][clase].second;
      continue;  // copies and transfers are listed on their own below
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
  // Copies and transfers, each timed whole: split by route (3D engine copy draw vs experimental copy-engine
  // transfer), by kind, then the most expensive ones in frame order of the top.
  if (copias_n[1] || copias_n[2]) {
    static constexpr const char* kClases[4] = {"color 1x", "depth 1x", "color MSAA", "depth MSAA"};
    static constexpr const char* kRutas[3] = {"", "3D engine copy draws", "copy-engine transfers"};
    for (uint32_t ruta = 1; ruta <= 2; ++ruta) {
      if (!copias_n[ruta]) {
        continue;
      }
      std::string por_clase;
      for (uint32_t c = 0; c < 4; ++c) {
        if (copias_clase[ruta][c].second) {
          por_clase += fmt::format("{}{} {} copies {:.2f} ms", por_clase.empty() ? "" : "; ", kClases[c],
                                   copias_clase[ruta][c].second, copias_clase[ruta][c].first / 1e6);
        }
      }
      REXLOG_INFO("[deko3d] GPU profile of the {} of frame {}: {} operations, {:.2f} ms in all (each timed alone, "
                  "barrier included): {}",
                  kRutas[ruta], perfil_fotograma_, copias_n[ruta], copias_ns[ruta] / 1e6, por_clase);
    }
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
      const char* ruta = m.copia == 2 ? "copy-engine transfer" : "3D engine copy draw";
      REXLOG_INFO("[deko3d] GPU profile: {} {} ({:.3f} ms): {} {}x{} from a {}x{} source with {} samples, scale {} "
                  "(source image {} into image {}, {} draws since the last copy from it)",
                  ruta, copias[k].second, copias[k].first, m.texturas ? "depth" : "color", m.ancho, m.alto,
                  m.tex_ancho, m.tex_alto, m.tex_formato, escala, m.cop_origen, m.cop_destino, m.cop_dibujos);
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

void RenderDk::EstadisticasOclusion(uint64_t valores[5]) const { oclusion_.EstadisticasArray(valores); }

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
