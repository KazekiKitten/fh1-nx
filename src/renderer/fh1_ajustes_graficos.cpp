// FH1-nx - graphics settings in the menu (F4) that work with the native renderer (see fh1_ajustes_graficos.h).

#include "fh1_ajustes_graficos.h"

#include "fh1_nativo_sistema.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/overlay/settings_overlay.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

REXCVAR_DEFINE_STRING(fh1_resolucion_interna, "automatico", "Graficos",
                      "Resolucion a la que dibuja el juego. automatico: 1920x1080 en sobremesa y 1280x720 en "
                      "portatil, cambiando en marcha al meter y sacar la consola de la base Y siguiendo tambien a "
                      "Reverse-NX. Ojo: con Reverse-NX los relojes no suben, asi que ahi el 1080p cuesta un tercio "
                      "de los FPS. 1280x720 es la de la Xbox 360. 1920x1080 la fija siempre. 1024x576 es el modo de "
                      "menos resolucion del propio juego: 36 % menos pixeles (este pide reiniciar). "
                      "640x360 y 640x480 bajan mas, pero OJO: medido el 20/09, esto NO cambia la resolucion a la "
                      "que DIBUJA el juego -sigue en 1280x720- sino solo el tamano al que se encoge al resolver. "
                      "Lo que ahorra es el posproceso, las copias y el cubo; la escena no se mueve. De 1280x720 a "
                      "1024x576 son 2,14 ms reales y el posproceso ya baja a 0,03, asi que por debajo queda poco "
                      "que rascar y el escalado si se ve"
#if FH1_DEKO3D
                      ". escena_1120x630, escena_1024x576 y escena_960x540 SI bajan la resolucion a la que dibuja el "
                      "juego: la escena, el posproceso, el HUD y el bufer frontal (por el mismo camino que el "
                      "1080p), y el presentador lo escala a la pantalla; 77 %, 64 % y 56 % de los pixeles (piden "
                      "reiniciar). Solo en la build de deko3d: la de Vulkan crea las texturas resueltas con el ancho "
                      "de su pitch, y con anchos que no son multiplo de 32 el posproceso sale corrido a la izquierda"
#endif
                      )
    .allowed({"automatico", "1280x720", "1920x1080", "1024x576", "640x360", "640x480"
#if FH1_DEKO3D
              , "escena_1120x630", "escena_1024x576", "escena_960x540"
#endif
             });

/*
 * GPU MHz in handheld mode.
 *
 * The console starts games at 307.2 MHz. Nintendo later made a 460.8 MHz profile available for
 * the games that need it, and this one does: 25 FPS with the GPU at its limit. This is not an
 * overclock (no KIP or sysmodule is touched): it is requested through the official API (apm), the
 * same one any commercial game uses. Not every game requests it because the ones that do not
 * need it get longer battery life.
 *
 * 307.2 -> 460.8 is +50 % GPU. It costs battery and heat; with 0 the console stays
 * exactly as it was.
 *
 * How to check that it worked: the profiler reports the real frequency in every report
 * ("relojes: CPU 1020.0 MHz, GPU 307.2 MHz, ..."). If it still says 307.2, it did not take effect.
 */
REXCVAR_DEFINE_INT32(fh1_switch_gpu_mhz, 460, "Graficos",
                     "Switch: MHz de GPU que se piden al sistema en portatil (0 = no tocar nada, 384, "
                     "460). 460,8 MHz es un perfil oficial de Horizon, no un overclock; gasta mas "
                     "bateria y calienta mas")
    .allowed({"0", "384", "460"});

/*
 * The trade-off, just in case.
 *
 * The high GPU configurations come in two flavors: memory at 1331.2 (0x92220008) and memory at
 * 1600 (0x92220007). We want the first, because raising the RAM clock costs battery and heat
 * without giving anything back: our measurements put bandwidth at 27 %, and what saturates is the
 * fragment ALU. If this firmware lacks it, the default is to leave the GPU as it was rather than
 * raise the RAM clock. With this set to true the trade-off is accepted: high GPU with RAM at 1600.
 */
REXCVAR_DEFINE_BOOL(fh1_switch_ram_1600, false, "Graficos",
                    "Switch: aceptar el perfil de GPU alta aunque suba la memoria a 1600 MHz. Por "
                    "defecto NO: si no hay ninguno que deje la RAM donde estaba, la GPU se queda como "
                    "estaba. El log [apm] dice cual entro");

REXCVAR_DEFINE_BOOL(fh1_switch_saltynx, true, "Graficos",
                    "Switch: publica los FPS y la resolucion donde los leen los overlays de la consola "
                    "(SaltyNX) y sigue el modo portatil/sobremesa de Reverse-NX. Sin SaltyNX no hace nada");

REXCVAR_DEFINE_BOOL(fh1_switch_relojes_reverse, false, "Graficos",
                    "Switch: que los relojes sigan a Reverse-NX cuando no coincida con el hardware, en los DOS "
                    "sentidos, pidiendoselo al sysmodule (Horizon OC y demas forks de sys-clk). Si finge SOBREMESA con "
                    "la consola en la mano, se aplica TU columna de sobremesa (la del perfil del juego o la global): "
                    "eso es overclock y no sirve para medir. Si finge PORTATIL con la consola en la base, se baja a la "
                    "columna de portatil y, si la tienes vacia, a los relojes de serie (GPU 307,2 MHz y memoria "
                    "1331,2). Se suelta al coincidir otra vez y al salir");
/*
 * The rate it really ticks at, measured on the console (race, no overclock).
 *
 * fh1_limite_fps ends up in video_mode_refresh_rate, and BucleVblank (fh1_nativo_sistema.cpp) reads
 * it from there to know how often to fire the guest interrupt. With "60" the vblank thread ticks at
 * exactly 60.1 Hz: 601 vblanks per 10 s of log, spot on in every interval.
 *
 * It neither throttles nor drops work, and both are measured, not assumed:
 *   - It does not throttle: the game runs at 24.5 swaps/s, far below 60. The vblanks/swaps ratio is
 *     2.45, which is not an integer; if the game limited itself by counting vblanks it would be 2.00
 *     or 3.00. The pace is set by the work, not by the vblank.
 *   - Nothing is dropped: "presentados=6260 rechazos=0" in the log, and the profiler checks that the
 *     game presents 25.35/s and 25.35/s reach the window (nwindowQueueBuffer), deviation +0.0 %. Not
 *     a single frame is lost in the output mailbox.
 * Conclusion: at 60 there is nothing to gain or lose here. Setting "30" would only lower the guest
 * interrupt to 30 Hz (0.25 % of a core) and tell the game that the panel runs at 30; as long as a
 * frame takes 39 ms nothing changes. The time missing to reach 33.3 ms is not in this setting: it is
 * in the PM4 ring thread spending 6.4-7.5 ms per frame inside presentation without recording the next
 * frame.
 */
// FH1-nx: the comments above are nfsmw-nx's, whose game paced itself by vblanks; FH1-nx never applies that (its
// AplicarAjustesGraficos is not called). Here the cap is the swap's pacing (fh1_dk_graphics.cpp, LimitarRitmo):
// each frame is held until 1/N s after the previous one, so a slower frame keeps its own time (vsync interval 2
// would round a 40 ms frame up to 50). Read every swap: it applies at once.
#if defined(__SWITCH2__)
REXCVAR_DEFINE_STRING(fh1_limite_fps, "60", "Graficos",
                      "FPS cap. 30: FH1's own rate on the Xbox 360; holds the menus at 30. 60 (default): up to 60. "
                      "120 and unlimited: up to the screen's refresh rate (120 on the console's own screen)")
    .allowed({"30", "60", "120", "unlimited"});
#else
REXCVAR_DEFINE_STRING(fh1_limite_fps, "30", "Graficos",
                      "FPS cap. 30 (default): FH1's own rate on the Xbox 360; holds the menus at 30. 60: up to 60. "
                      "unlimited: no cap")
    .allowed({"30", "60", "unlimited"});
#endif

/*
 * Pace fixed by hardware, not by software.
 *
 * fh1_limite_fps does not limit presentation: it tells the native renderer's vblank thread at
 * what rate to fire the guest interrupt, and the game limits itself by counting vblanks. Those are two
 * different free-running 30 Hz clocks (the process timer and the panel), and they beat against each
 * other: most frames at 33.3 ms and every few seconds one at 50. Micro-stutters with the counter
 * showing 30.
 *
 * This is the other approach: it asks the compositor for one image every N vblanks. With 2 there is a
 * single clock, the panel's, and its cadence propagates back through backpressure to the PM4 ring
 * thread. The WSI sets it to 1 when the swapchain is created, so it is reapplied on every presentation
 * (switch_perf.cpp).
 */
/*
 * The default is 0, and this matters.
 *
 * The console swapchain is created in IMMEDIATE mode, which in the Horizon WSI means
 * nwindowSetSwapInterval(nw, 0): the queue stops blocking the producer. That is what closes the
 * 6.3-7.8 ms gap in which the GPU sits idle while the PM4 ring thread is inside presentation
 * (measured on the console: frame = GPU work + gap, exactly).
 *
 * But AnotarRitmo reapplies the interval on every presentation (on purpose, because the swapchain is
 * recreated when switching from docked to handheld mode). With the default at 2, or with a 1 in the
 * toml, the WSI's 0 was overwritten on the first frame and IMMEDIATE did nothing. With 0 it is left
 * alone and the swapchain mode applies, which is what we want.
 *
 * If the panel ever has to be locked again: 2 still works, but it only makes sense when the work
 * really fits in 33.3 ms. Because of the gap it does not fit, and with the gap closed interval 0
 * gives the same result without the risk of dropping to the next step.
 */
REXCVAR_DEFINE_UINT32(fh1_intervalo_swap, 0, "Graficos",
                      "Switch: vblanks entre imagenes. 0 = no tocarlo, manda el modo de la swapchain (lo normal "
                      "desde la compilacion 113: IMMEDIATE, o sea intervalo 0, que es lo que quita el hueco). "
                      "2 = 30 FPS clavados por el panel, solo util si el trabajo cabe en 33,3 ms. 1 = hasta 60");

// The swapchain's own interval (fh1_dk_presentador.cpp), unlike fh1_intervalo_swap, which nothing applies in FH1-nx. The
// compositor never shows half an image either way: off, it takes the newest one at each refresh of the screen.
REXCVAR_DEFINE_BOOL(fh1_vsync, false, "Graficos",
                    "Switch 1: every image stays at least one refresh of the screen, so none is skipped and there are "
                    "never more than 60 a second; up to two images of delay when the game is faster than the screen. "
                    "false (default): the newest image at each refresh. Frame generation keeps its own pace. The "
                    "Switch 2 ignores it (variable refresh rate)");

// Optional antialiasing on the output, applied live. The Xbox 360 draws the scene with 4x MSAA; the Switch
// has none (it costs GPU time and hung NVK in another port), and FXAA smooths the edges with little work.
REXCVAR_DEFINE_STRING(fh1_antialiasing, "smaa", "Graficos",
                      "Anti-aliasing of the output. smaa (default): SMAA 1x, three passes over the finished frame "
                      "(from renut_nx_ultimate_base). fxaa: console FXAA 3.11 (green-as-luma, 2 gathers, cheaper than "
                      "SMAA). off: none (fh1_msaa is the game's own MSAA, a separate setting). apagado: alias of off")
    .allowed({"off", "fxaa", "smaa", "apagado"});

// Port 728 (renut-ultimate): output upscaler for dynamic resolution (<1.0x).
#if defined(__SWITCH2__)
REXCVAR_DEFINE_STRING(fh1_upscale, "fsr_full", "Graficos",
                      "Upscaler from the 3D image to the 1920x1080 output, always on. fsr_full (default): FSR 1 EASU + "
                      "RCAS; fsr_lite: FSR 1 EASU, no RCAS; sharpen: clamped 5-tap sharpen; bilinear: linear filter; "
                      "nearest: nearest neighbour")
    .allowed({"bilinear", "sharpen", "fsr_lite", "fsr_full", "nearest"});
#else
REXCVAR_DEFINE_STRING(fh1_upscale, "sharpen", "Graficos",
                      "Dynamic resolution upscaler (bypassed at 1.0x). sharpen (default): clamped 5-tap sharpen; "
                      "bilinear: linear filter; fsr_lite: FSR 1 EASU (FP16 dk_h2op, no RCAS); fsr_full: FSR 1 EASU + "
                      "RCAS; nearest: nearest neighbour")
    .allowed({"bilinear", "sharpen", "fsr_lite", "fsr_full", "nearest"});
#endif
REXCVAR_DEFINE_DOUBLE(fh1_fsr_sharpness, 0.25, "Graficos",
                      "FSR 1 RCAS sharpness in stops (0.0 = sharpest, 2.0 = softest; default 0.25)")
    .range(0.0, 2.0);
REXCVAR_DEFINE_DOUBLE(fh1_fsr_flat, 0.03125, "Graficos",
                      "FSR 1 flat-pixel early-exit threshold (default 1/32 = 0.03125; 0 disables early exit)")
    .range(0.0, 0.25);

// Ports 731-733 / 750 (renut-ultimate): LSFG frame generation (30->60, 25->50, 20->40).
REXCVAR_DEFINE_STRING(fh1_lsfg, "off", "Graficos",
                      "LSFG 2x frame generation on Switch deko3d (requires Cache/Deko3D shader cache). "
                      "off (default), 30x2 (30->60), 25x2 (25->50), 20x2 (20->40)")
    .allowed({"off", "30x2", "25x2", "20x2"});
REXCVAR_DEFINE_STRING(fh1_lsfg_quality, "performance", "Graficos",
                      "LSFG model quality: performance (default, cheaper on Tegra X1) or quality")
    .allowed({"performance", "quality"});
REXCVAR_DEFINE_STRING(fh1_lsfg_folder, "sdmc:/config/lsfg", "Graficos",
                      "Shared LSFG shader cache folder (searches <folder>/Cache/Deko3D/{Performance,Quality})");
REXCVAR_DEFINE_INT32(fh1_lsfg_flow, 4, "Graficos",
                     "LSFG motion detail: the motion search runs at 1/this of the generated frame's size (4 default, 2, 1)")
    .range(1, 4);
REXCVAR_DEFINE_INT32(fh1_lsfg_max_height, 720, "Graficos",
                     "LSFG: the most lines the motion search works from (default 720); the generated picture has the screen's size")
    .range(360, 1080);

// Sky glow, applied live. The game's bright pass (PS n137) subtracts the threshold per channel: with an
// intense blue sky only the blue channel passes and leaves blue edges over the trees. natural: the same
// glow energy with the hue of the source color. suave: the threshold is applied to luminance, with much
// less halo.
// natural is the default: compared on the console, original still showed a noticeable blue halo.
REXCVAR_DEFINE_STRING(fh1_resplandor_cielo, "natural", "Graficos",
                      "Resplandor del cielo. natural (por defecto): el resplandor del juego sin el azul saturado que deja "
                      "bordes en arboles y tejados; las luces de colores igual. original: como la Xbox 360, con esos "
                      "bordes azules. suave: casi sin halo del cielo; las luces de un solo color (freno, policia) brillan "
                      "menos. Sin coste")
    .allowed({"original", "natural", "suave"});

// The game's color filter, applied live: its "visual treatment" (the yellow tint, the desaturation and the
// vignette of the final composite). Some players find the tint too strong in some areas of the city.
REXCVAR_DEFINE_STRING(fh1_tratamiento_visual, "original", "Graficos",
                      "Filtro de color del juego (el tono amarillo, la desaturacion y la vineta). original (por "
                      "defecto): como la Xbox 360. suave: a mitad de fuerza. apagado: sin filtro; el resplandor y los "
                      "fundidos siguen igual. Sin coste")
    .allowed({"original", "suave", "apagado"});

// Optional post-processing, applied live (visible when changed with the menu open). Option lists for the
// gamepad. The presets use the values from GoldenEye-Recomp (ge_postfx.cpp, public domain).
REXCVAR_DEFINE_STRING(fh1_posproceso, "personalizado", "Graficos/Posproceso",
                      "Posproceso de la imagen. personalizado (por defecto): los valores de abajo, neutros mientras no se "
                      "cambien (pagina LIGHTING del menu). apagado: como la Xbox 360. Preajustes: cine, sepia, noir, frio, "
                      "calido, vivo, matrix y crt. La gradacion de un solo canal no cuesta "
                      "nada; saturacion, vibracion, vineta y lineas hacen algo de trabajo por pixel")
    .allowed({"apagado", "cine", "sepia", "noir", "frio", "calido", "vivo", "matrix", "crt", "personalizado"});
REXCVAR_DEFINE_STRING(fh1_posproceso_brillo, "0.00", "Graficos/Posproceso",
                      "Personalizado: brillo que se suma (0.00 = sin cambio)")
    .allowed({"-0.20", "-0.15", "-0.10", "-0.05", "0.00", "+0.05", "+0.10", "+0.15", "+0.20"});
REXCVAR_DEFINE_STRING(fh1_posproceso_contraste, "1.00", "Graficos/Posproceso",
                      "Personalizado: contraste alrededor del gris medio (1.00 = sin cambio)")
    .allowed({"0.70", "0.80", "0.90", "1.00", "1.10", "1.20", "1.30", "1.40"});
REXCVAR_DEFINE_STRING(fh1_posproceso_saturacion, "1.00", "Graficos/Posproceso",
                      "Personalizado: saturacion (0.00 = blanco y negro, 1.00 = sin cambio)")
    .allowed({"0.00", "0.25", "0.50", "0.75", "1.00", "1.10", "1.20", "1.35", "1.50", "2.00"});
REXCVAR_DEFINE_STRING(fh1_posproceso_vibracion, "0.00", "Graficos/Posproceso",
                      "Personalizado: vibracion, sube mas los colores menos saturados (0.00 = sin cambio)")
    .allowed({"-0.50", "-0.25", "0.00", "+0.15", "+0.25", "+0.50", "+0.75", "+1.00"});
REXCVAR_DEFINE_STRING(fh1_posproceso_temperatura, "0.00", "Graficos/Posproceso",
                      "Personalizado: temperatura, calida (+) o fria (-) (0.00 = sin cambio)")
    .allowed({"-1.00", "-0.75", "-0.50", "-0.25", "0.00", "+0.25", "+0.50", "+0.75", "+1.00"});
REXCVAR_DEFINE_STRING(fh1_posproceso_gamma, "1.00", "Graficos/Posproceso",
                      "Personalizado: gamma, mas de 1 aclara los medios tonos (1.00 = sin cambio)")
    .allowed({"0.70", "0.80", "0.90", "1.00", "1.10", "1.20", "1.30"});
REXCVAR_DEFINE_STRING(fh1_posproceso_vineta, "0.00", "Graficos/Posproceso",
                      "Personalizado: vineta, oscurece los bordes (0.00 = sin vineta)")
    .allowed({"0.00", "0.20", "0.30", "0.40", "0.55", "0.70", "1.00"});
REXCVAR_DEFINE_STRING(fh1_posproceso_lineas, "0.00", "Graficos/Posproceso",
                      "Personalizado: lineas de television antigua, una fila de cada tres (0.00 = sin lineas)")
    .allowed({"0.00", "0.25", "0.50", "0.75", "1.00"});

namespace fh1::ajustes {
namespace {

std::atomic<uint64_t> g_version_posproceso{1};
std::atomic<bool> g_fxaa{false};
std::atomic<bool> g_smaa{false};
std::atomic<int> g_escalado{int(ModoEscalado::kSharpen)};
std::atomic<float> g_fsr_nitidez{0.8408964f};  // exp2(-0.25)
std::atomic<float> g_fsr_plano{0.03125f};
std::atomic<int> g_lsfg_modo{int(ModoLsfg::kOff)};
std::atomic<bool> g_lsfg_calidad{false};
std::atomic<int> g_resplandor_cielo{0};  // 0 original, 1 natural, 2 soft
std::atomic<int> g_tratamiento_visual{0};  // 0 original, 1 soft, 2 off

int ParseModoEscalado(std::string_view v) {
  if (v == "bilinear") return int(ModoEscalado::kBilinear);
  if (v == "fsr_lite") return int(ModoEscalado::kFsrLite);
  if (v == "fsr_full") return int(ModoEscalado::kFsrFull);
  if (v == "nearest") return int(ModoEscalado::kNearest);
  return int(ModoEscalado::kSharpen);
}

int ParseModoLsfg(std::string_view v) {
  if (v == "30x2") return int(ModoLsfg::k30x2);
  if (v == "25x2") return int(ModoLsfg::k25x2);
  if (v == "20x2") return int(ModoLsfg::k20x2);
  return int(ModoLsfg::kOff);
}

float ParseFsrNitidez(std::string_view v) {
  char* fin = nullptr;
  const std::string s(v);
  const double stops = std::strtod(s.c_str(), &fin);
  const double clamped = (fin && fin != s.c_str()) ? std::clamp(stops, 0.0, 2.0) : 0.25;
  return float(std::exp2(-clamped));
}

float ParseFsrPlano(std::string_view v) {
  char* fin = nullptr;
  const std::string s(v);
  const double val = std::strtod(s.c_str(), &fin);
  return float((fin && fin != s.c_str()) ? std::clamp(val, 0.0, 0.25) : 0.03125);
}

constexpr const char* kCvarsPosproceso[] = {
    "fh1_posproceso",           "fh1_posproceso_brillo",      "fh1_posproceso_contraste",
    "fh1_posproceso_saturacion", "fh1_posproceso_vibracion",  "fh1_posproceso_temperatura",
    "fh1_posproceso_gamma",     "fh1_posproceso_vineta",      "fh1_posproceso_lineas",
};

// fh1_resplandor_cielo: 0 original, 1 natural, 2 suave.
int ModoResplandor(std::string_view valor) {
  return valor == "natural" ? 1 : valor == "suave" ? 2 : 0;
}

// fh1_tratamiento_visual: 0 original, 1 suave, 2 apagado.
int ModoTratamiento(std::string_view valor) {
  return valor == "suave" ? 1 : valor == "apagado" ? 2 : 0;
}

float Numero(const char* nombre, float por_defecto) {
  const std::string texto = rex::cvar::GetFlagByName(nombre);
  char* fin = nullptr;
  const double valor = std::strtod(texto.c_str(), &fin);
  return fin && fin != texto.c_str() ? float(valor) : por_defecto;
}

// The command line takes precedence (PC tests with --video_mode_width=...). Whatever comes from the
// configuration file is replaced: SaveConfig saves the cvars that differ from their default value, and an
// old video mode must not win over the new settings.
void Poner(const char* nombre, const std::string& valor) {
  if (rex::cvar::GetFlagInfo(nombre) == nullptr) {
    REXLOG_WARN("[ajustes] cvar {} does not exist: {} not applied", nombre, valor);
    return;
  }
  if (rex::cvar::GetFlagSource(nombre) == rex::cvar::Source::kCommandLine) {
    REXLOG_INFO("[ajustes] {} comes from the command line ({}): left alone", nombre,
                rex::cvar::GetFlagByName(nombre));
    return;
  }
  if (!rex::cvar::SetFlagByName(nombre, valor)) {
    REXLOG_WARN("[ajustes] could not set {} = {}", nombre, valor);
  }
}

}  // namespace

#if REX_PLATFORM_SWITCH
// Provided by the SaltyNX module so that the console overlays can show the resolution.
extern "C" void RexSwitchPerfResolution(unsigned ancho, unsigned alto);
extern "C" void RexSwitchPerfIntervalSwap(unsigned vblanks);
extern "C" void RexSwitchSaltyNxEnable(int habilitado);
extern "C" void RexSwitchClocksReverseEnable(int habilitado);
extern "C" void RexSwitchApmRequestGpuMhz(int mhz);
extern "C" void RexSwitchApmAllowRam1600(int permitir);
extern "C" void RexSwitchApmApply(void);
#endif

void PedirPerfilGpu() {
#if REX_PLATFORM_SWITCH
  const int mhz = REXCVAR_GET(fh1_switch_gpu_mhz);
  RexSwitchApmRequestGpuMhz(mhz);
  RexSwitchApmAllowRam1600(REXCVAR_GET(fh1_switch_ram_1600) ? 1 : 0);
  RexSwitchApmApply();  // handheld only; checks the memory clock for 1.5 s (switch_apm.cpp)
  REXLOG_INFO("[ajustes] GPU profile: {} MHz requested in handheld mode (the profiler's clocks line shows what "
              "the console runs at)",
              mhz);
#endif
}

void AplicarAjustesGraficos() {
  const std::string resolucion = REXCVAR_GET(fh1_resolucion_interna);
  // 1920x1080 is not requested through the video mode. The game has its own table and above 1280x720 it
  // stays at 1280x720, so asking for it does nothing. What does work is writing the size into the mode
  // table of its renderer: fh1_render_targets.cpp does that, reading this same cvar, and also switches
  // it on the fly when the console enters or leaves the dock (automatic mode). The video mode stays at
  // 720p, which is what is presented. Setting the video mode to 1920x1080 so that the game's front buffer
  // would grow with it was tried and does not work: the front buffer is registered earlier and stays at
  // 1280x720.
  // The escena_WxH choices go through the same path as 1080p (fh1_render_targets.cpp): the video mode stays 720p.
  const bool reducida = resolucion.rfind("escena_", 0) == 0;
  const bool interno_1080p = resolucion == "1920x1080" || resolucion == "automatico" || reducida;
  const std::string modo_video = interno_1080p ? std::string("1280x720") : resolucion;
  const size_t x = modo_video.find('x');
  if (x != std::string::npos) {
    Poner("video_mode_width", modo_video.substr(0, x));
    Poner("video_mode_height", modo_video.substr(x + 1));
  }
#if REX_PLATFORM_SWITCH
  // FPS and resolution for the console overlays, and honoring Reverse-NX. Can be turned off if it gets in the way.
  RexSwitchSaltyNxEnable(REXCVAR_GET(fh1_switch_saltynx) ? 1 : 0);
  RexSwitchClocksReverseEnable(REXCVAR_GET(fh1_switch_relojes_reverse) ? 1 : 0);
  // GPU profile in handheld mode. See fh1_switch_gpu_mhz.
  PedirPerfilGpu();
  RexSwitchPerfIntervalSwap(unsigned(REXCVAR_GET(fh1_intervalo_swap)));
#endif
  Poner("resolution", "");  // empty preset: the width and height above apply
  const std::string limite = REXCVAR_GET(fh1_limite_fps);
  Poner("video_mode_refresh_rate", limite == "30" ? "30" : "60");
  REXLOG_INFO("[ajustes] internal resolution {} and FPS limit {}: video mode {}x{} at {} Hz", resolucion, limite,
              rex::cvar::GetFlagByName("video_mode_width"), rex::cvar::GetFlagByName("video_mode_height"),
              rex::cvar::GetFlagByName("video_mode_refresh_rate"));
#if REX_PLATFORM_SWITCH
  {
    // The overlay shows the resolution the game draws at, so with the 1080p internal mode it has to be
    // told 1920x1088, which is the real scene render target, not the video mode.
    unsigned ancho = unsigned(std::strtoul(rex::cvar::GetFlagByName("video_mode_width").c_str(), nullptr, 10));
    unsigned alto = unsigned(std::strtoul(rex::cvar::GetFlagByName("video_mode_height").c_str(), nullptr, 10));
    // fh1_render_targets.cpp publishes the real size every time the mode changes, because with
    // "automatico" it changes on the fly. Only the startup value is set here.
    if (resolucion == "1920x1080") {
      ancho = 1920;
      alto = 1080;
    } else if (reducida) {
      ancho = unsigned(std::strtoul(resolucion.c_str() + 7, nullptr, 10));
      alto = unsigned(std::strtoul(resolucion.c_str() + resolucion.find('x') + 1, nullptr, 10));
    }
    if (ancho && alto) {
      RexSwitchPerfResolution(ancho, alto);  // for the console overlay
    }
  }
#endif
}

void OcultarAjustesSinEfecto() {
  if (!fh1::nativo::Activo()) {
    return;  // with emulation, all of them do something
  }
  const std::vector<std::string> ocultos = {
      // From the emulated path: they do nothing with the native renderer.
      "resolution_scale", "draw_resolution_scale_x", "draw_resolution_scale_y", "vsync", "anisotropic_override",
      "swap_post_effect",
      // Replaced by fh1_resolucion_interna and fh1_limite_fps.
      "video_mode_width", "video_mode_height", "resolution", "video_mode_refresh_rate",
  };
  // On PC, the emulated path settings are registered by the GPU plugin, which is not loaded with the
  // native renderer: they do not exist there. On the Switch they are built into the executable and do show
  // up in the menu. They are hidden by name in both cases.
  std::string registrados;
  std::string sin_registrar;
  for (const std::string& nombre : ocultos) {
    std::string& lista = rex::cvar::GetFlagInfo(nombre) ? registrados : sin_registrar;
    lista += (lista.empty() ? "" : ", ") + nombre;
  }
  // FH1-nx: not hidden. nfsmw-nx's SDK hides them in its ImGui settings menu (OcultarAjustesEnMenu); FH1's settings are
  // Pinyon Shift's host screens, and the merged SDK has no such call.
  REXLOG_INFO("[ajustes] menu: left out because they do nothing with the native renderer or the category "
              "Graphics replaces them: {}; not registered in this build: {}",
              registrados.empty() ? "none" : registrados, sin_registrar.empty() ? "none" : sin_registrar);
}

Posproceso LeerPosproceso() {
  struct Preajuste {
    const char* nombre;
    Posproceso valores;
  };
  // The GoldenEye-Recomp ones (ge_postfx.cpp): brightness, contrast, saturation, vibrance, temperature,
  // gamma, tint (red, green, blue and strength), vignette and scanlines.
  static const Preajuste kPreajustes[] = {
      {"cine", {true, -0.04f, 1.15f, 1.05f, 0.15f, -0.10f, 1.0f, 1.0f, 0.95f, 0.85f, 0.12f, 0.40f, 0.0f}},
      {"sepia", {true, -0.02f, 1.05f, 0.20f, 0.0f, 0.25f, 1.0f, 1.0f, 0.82f, 0.55f, 0.50f, 0.30f, 0.0f}},
      {"noir", {true, -0.03f, 1.35f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.55f, 0.0f}},
      {"frio", {true, 0.0f, 1.05f, 1.0f, 0.10f, -0.55f, 1.0f, 0.70f, 0.85f, 1.0f, 0.15f, 0.18f, 0.0f}},
      {"calido", {true, 0.02f, 1.05f, 1.05f, 0.15f, 0.55f, 1.0f, 1.0f, 0.85f, 0.60f, 0.12f, 0.18f, 0.0f}},
      {"vivo", {true, 0.0f, 1.10f, 1.20f, 0.50f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f}},
      {"matrix", {true, -0.03f, 1.10f, 0.85f, 0.20f, 0.0f, 1.0f, 0.55f, 1.0f, 0.60f, 0.30f, 0.30f, 0.25f}},
      {"crt", {true, -0.02f, 1.05f, 1.10f, 0.10f, 0.0f, 1.0f, 0.90f, 1.0f, 0.90f, 0.10f, 0.20f, 0.50f}},
  };
  const std::string modo = rex::cvar::GetFlagByName("fh1_posproceso");
  for (const Preajuste& p : kPreajustes) {
    if (modo == p.nombre) {
      return p.valores;
    }
  }
  Posproceso resultado;
  if (modo != "personalizado") {
    return resultado;  // apagado
  }
  resultado.brillo = Numero("fh1_posproceso_brillo", 0.0f);
  resultado.contraste = Numero("fh1_posproceso_contraste", 1.0f);
  resultado.saturacion = Numero("fh1_posproceso_saturacion", 1.0f);
  resultado.vibracion = Numero("fh1_posproceso_vibracion", 0.0f);
  resultado.temperatura = Numero("fh1_posproceso_temperatura", 0.0f);
  resultado.gamma = Numero("fh1_posproceso_gamma", 1.0f);
  resultado.vineta = Numero("fh1_posproceso_vineta", 0.0f);
  resultado.lineas = Numero("fh1_posproceso_lineas", 0.0f);
  resultado.activo = resultado != Posproceso{};  // all neutral: exactly as if it were off
  return resultado;
}

uint64_t VersionPosproceso() {
  return g_version_posproceso.load(std::memory_order_relaxed);
}

bool AntialiasingFxaa() {
  return g_fxaa.load(std::memory_order_relaxed);
}

bool AntialiasingSmaa() {
  return g_smaa.load(std::memory_order_relaxed);
}

ModoEscalado Escalado() {
  return static_cast<ModoEscalado>(g_escalado.load(std::memory_order_relaxed));
}

float FsrNitidez() {
  return g_fsr_nitidez.load(std::memory_order_relaxed);
}

float FsrPlano() {
  return g_fsr_plano.load(std::memory_order_relaxed);
}

ModoLsfg LsfgModo() {
  return static_cast<ModoLsfg>(g_lsfg_modo.load(std::memory_order_relaxed));
}

bool LsfgCalidad() {
  return g_lsfg_calidad.load(std::memory_order_relaxed);
}

int ResplandorCielo() {
  return g_resplandor_cielo.load(std::memory_order_relaxed);
}

int TratamientoVisual() {
  return g_tratamiento_visual.load(std::memory_order_relaxed);
}

void VigilarAjustesEnVivo() {
  // The notification arrives with the registry lock held (SetFlagFromSource): only atomics are touched.
  for (const char* nombre : kCvarsPosproceso) {
    rex::cvar::RegisterChangeCallback(nombre, [](std::string_view, std::string_view) {
      g_version_posproceso.fetch_add(1, std::memory_order_relaxed);
    });
  }
  g_fxaa.store(rex::cvar::GetFlagByName("fh1_antialiasing") == "fxaa", std::memory_order_relaxed);
  g_smaa.store(rex::cvar::GetFlagByName("fh1_antialiasing") == "smaa", std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_antialiasing", [](std::string_view, std::string_view valor) {
    g_fxaa.store(valor == "fxaa", std::memory_order_relaxed);
    g_smaa.store(valor == "smaa", std::memory_order_relaxed);
  });
  g_escalado.store(ParseModoEscalado(rex::cvar::GetFlagByName("fh1_upscale")), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_upscale", [](std::string_view, std::string_view valor) {
    g_escalado.store(ParseModoEscalado(valor), std::memory_order_relaxed);
  });
  g_fsr_nitidez.store(ParseFsrNitidez(rex::cvar::GetFlagByName("fh1_fsr_sharpness")), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_fsr_sharpness", [](std::string_view, std::string_view valor) {
    g_fsr_nitidez.store(ParseFsrNitidez(valor), std::memory_order_relaxed);
  });
  g_fsr_plano.store(ParseFsrPlano(rex::cvar::GetFlagByName("fh1_fsr_flat")), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_fsr_flat", [](std::string_view, std::string_view valor) {
    g_fsr_plano.store(ParseFsrPlano(valor), std::memory_order_relaxed);
  });
  g_lsfg_modo.store(ParseModoLsfg(rex::cvar::GetFlagByName("fh1_lsfg")), std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_lsfg", [](std::string_view, std::string_view valor) {
    g_lsfg_modo.store(ParseModoLsfg(valor), std::memory_order_relaxed);
  });
  g_lsfg_calidad.store(rex::cvar::GetFlagByName("fh1_lsfg_quality") == "quality", std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_lsfg_quality", [](std::string_view, std::string_view valor) {
    g_lsfg_calidad.store(valor == "quality", std::memory_order_relaxed);
  });
  g_resplandor_cielo.store(ModoResplandor(rex::cvar::GetFlagByName("fh1_resplandor_cielo")),
                          std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_resplandor_cielo", [](std::string_view, std::string_view valor) {
    g_resplandor_cielo.store(ModoResplandor(valor), std::memory_order_relaxed);
  });
  g_tratamiento_visual.store(ModoTratamiento(rex::cvar::GetFlagByName("fh1_tratamiento_visual")),
                             std::memory_order_relaxed);
  rex::cvar::RegisterChangeCallback("fh1_tratamiento_visual", [](std::string_view, std::string_view valor) {
    g_tratamiento_visual.store(ModoTratamiento(valor), std::memory_order_relaxed);
  });
}

}  // namespace fh1::ajustes
