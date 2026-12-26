// FH1-nx: the game's graphics system on deko3d (fh1_dk_graphics.h).

#include "fh1_dk_graphics.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/graphics/fh1_frame_dump.h>
#include <rex/graphics/flags.h>
#include <rex/graphics/registers.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>
#include <rex/ui/presenter.h>

#include <switch.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif
#include <xxhash.h>

#include "fh1_ajustes_graficos.h"
#include "fh1_tu4_addresses.h"
#include "fh1_dk_estado_sucio.h"
#include "fh1_dk_lsfg.h"
#include "fh1_dlc.h"
#include "fh1_dk_oclusion.h"
#include "fh1_dk_shaders.h"
#include "fh1_dk_presentador.h"
#include "fh1_dk_render.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_peticion.h"
#include "fh1_nativo_shaders.h"
#include "fh1_fps_overlay.h"
#include "fh1_perfil.h"
#include "fh1_shader_library.h"
#include "fh1_weather_sky.h"

extern "C" bool RexSwitchPinCurrentThreadToCore(int core);  // the SDK's core/threading_switch.h
extern "C" void RexSwitchSystemCoreDescribe(char* out, size_t out_len);
extern "C" void RexSwitchSampleCoreIdle(void);
extern "C" bool RexSwitchCoreIdleSample(int core, unsigned long long* idle_ticks, unsigned long long* at_ticks);
extern "C" uint32_t RexSwitchCaptureButtonPresses();  // the SDK's windowed_app_context_switch.cpp
extern "C" bool RexSwitchWantCaptureButton(bool want);
extern "C" bool RexSwitchSetCurrentThreadPriorityOk(int priority);  // the SDK's core/threading_switch.h
extern "C" unsigned RexSwitchAppCoreMask(void);
extern "C" bool RexSwitchSetCurrentThreadMask(int preferred, unsigned long long mask);
REXCVAR_DEFINE_STRING(fh1_volcado_disparo, "captura", "FH1",
                      "What dumps the next frame to captures/ (the debug frame capture, only without gpu_record_thread): "
                      "captura (default): the Switch's Capture button; the system then takes no screenshot of its own "
                      "for a short press. palancas: L3 + R3 held together, the system's screenshots as usual")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_INT32(fh1_hilo_decodificador_nucleo, -1, "FH1",
                     "With gpu_record_thread (the command thread split in two): the core of the thread that decodes the "
                     "game's GPU commands; the one that records the draws takes fh1_hilo_comandos_nucleo. -1: not "
                     "pinned (any of the game's cores)")
    .range(-1, 3)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_hilo_decodificador_prioridad, -1, "FH1",
                     "With gpu_record_thread: the Horizon priority (0x1C-0x3B, lower is higher) of the thread that decodes the "
                     "game's GPU commands, set when it starts. -1: the SDK's (0x2C). Meant for the decoder on core 3 "
                     "(fh1_hilo_decodificador_nucleo = 3) at 0x2E, below the mixer (0x2D) and the XMA decoder (0x2B), so that core's "
                     "idle time (the audio threads use about a quarter of it) goes to the decoder, which would otherwise take 53 % of "
                     "a game core, and the audio threads still preempt it")
    .range(-1, 0x3B)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DECLARE(bool, gpu_record_thread);
extern std::atomic<uint64_t> g_fh1_fence_wait_calls, g_fh1_fence_wait_blocks, g_fh1_fence_wait_ns;  // graphics_hooks.cpp
REXCVAR_DECLARE(bool, fh1_saltar_buffers_mosaico);
REXCVAR_DEFINE_INT32(fh1_hilo_comandos_nucleo, 1, "FH1",
                     "Core the GPU command thread is pinned to (-1: free over the process's cores)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(fh1_renderer, "deko3d", "FH1",
                      "deko3d: the native renderer (Step 3); null: the SDK's null backend (nothing drawn, Step 2)");
// The SDK's Switch profiler reads these by name (src/ui/switch_perf.cpp): stack sampling every 1 ms into
// logs/rex/rex_profile.log, for finding where a thread spins (sa2-nx defines them in its app the same way).
REXCVAR_DEFINE_BOOL(switch_profile_stacks, true, "FH1",
                    "Sample the threads' stacks into the profile report every switch_profile_stacks_ms (10 by default; slows the game a little; set false for release runs)");
REXCVAR_DEFINE_INT32(fh1_capture_every, 0, "FH1",
                     "Every N swaps, save the front buffer to captures/ next to the NRO (0 = never; see "
                     "fh1_capture_max)");
REXCVAR_DEFINE_INT32(fh1_capture_max, 10, "FH1", "The most front buffer captures fh1_capture_every saves in a run");
REXCVAR_DEFINE_BOOL(fh1_registros_rapidos, true, "FH1",
                    "Shader constant runs copied with NEON and their change marks set a word at a time. false: one "
                    "register at a time, as before (for an A/B)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_cargas_por_bytes, 2, "FH1",
                     "Shader loads (LoadShader): 0 hash every load; 1 reuse a shader reloaded from the same address when "
                     "its bytes equal the last ones there (vertex shaders: any of their last 4 versions); 2 as 1, and a "
                     "pixel shader compared by a sample (its first and last 64 bytes and a rotating eighth), the first "
                     "20000 such compares checked against the whole")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Off by default since 2026-10-28: the console's sessions replaced 8-15 buffers in thousands of swaps while its scans,
// captures and their lists cost the ring thread about 4-5 % (docs/progress.md).
REXCVAR_DEFINE_BOOL(fh1_sin_hash_estado, true, "FH1",
                    "Command thread: skip the SDK's register state hash, which only the Vulkan backend reads (the same "
                    "registers either way)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(fh1_saltar_buffers_mosaico, false, "FH1",
                    "Untiled predicated tiling: a later tile's indirect buffer that only sets state and draws, and "
                    "whose bytes and loaded memory repeat a capture, is replaced by the registers and shaders it "
                    "leaves instead of decoded (its draws are dropped anyway)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_mosaico_registros_sin_efecto, true, "FH1",
                    "fh1_saltar_buffers_mosaico: a buffer that writes WAIT_UNTIL or a scratch register not written "
                    "back (SCRATCH_UMSK) can still be captured (false: refused, as before 2026-10-28)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_dk_compiled_chunks, false, "FH1",
                    "Recorder: compile and replay immutable kRecordRef slices directly on the recorder thread "
                    "(experimental, off by default: FH1's 1-draw chunks + per-frame resolved texture swaps thrash "
                    "expiry on Switch). Hot-reloadable for A/B testing.")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_dk_medir_decodificador, false, "FH1",
                    "Sample decoder packet-class timing for 1 s after each 10 s report (disables the linear IB "
                    "fast path during the 1 s sample window; keep false for normal play and FPS benchmarks)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fh1_capture_trace, true, "FH1",
                    "With fh1_capture_every: log every resolve and the draws per tile pass of the frame before each "
                    "capture from the second on");
REXCVAR_DEFINE_BOOL(fh1_capture_resolved, true, "FH1",
                    "With fh1_capture_every: each capture from the second on also saves every resolved texture "
                    "(swap<N>_res/)");
// Predicated tiling drawn untiled, as in the replay: the guest screen height, 0 to draw the tiles as the GPU does.
// Defined by the SDK's Vulkan backend (compiled into the Switch build too), default 720.
#if !FH1_IS_TITLE_UPDATE_V4
namespace fh1::video_nativo {
void AlSwap(uint64_t ultimo_gpu_ns);  // fh1_video_nativo.cpp
}
#endif
REXCVAR_DECLARE(int32_t, fh1_untile_height);
// The FPS cap (src/renderer/fh1_ajustes_graficos.cpp): "30", "60", "120" or "unlimited".
REXCVAR_DECLARE(std::string, fh1_limite_fps);
// The rate the guest's vblanks allow, in frames a second (two vblanks each; the SDK's graphics_system.cpp).
REXCVAR_DECLARE(uint32_t, pinyon_shift_fh1_render_fps_limit);
// 2026-11-21, from blur-nx's display-sync round (docs/cpu-threads-breakdown-1118.md and display_sync.cpp there): its
// limiter's own 33.3 ms timer slid against the display's refresh, so a frame finished just after a refresh waited
// almost a refresh more and now and then one was shown three refreshes and the next one. The same shape shows in FH1's
// own console logs: veinte31's 53-199-draw windows (CPU work 0.3-3.2 ms a frame) had the limiter waiting about 29 ms,
// yet the frames took 35.0-35.4 ms (28.3-28.6 fps): the wait's wake latency went on top of the slot. This wakes in
// steps shorter than the time left and yields the last stretch, so a late wake shortens the next step instead of being
// added to the frame. false = one sleep for the whole slot, as before (the A/B).
REXCVAR_DEFINE_BOOL(fh1_dk_limite_precision, true, "FH1",
                    "The FPS cap's wait aims its sleep earlier by the lateness it has measured and holds the last "
                    "stretch by yielding, so a sleeping thread is not rescheduled after the slot (false: as before)");
REXCVAR_DEFINE_INT32(fh1_dk_limite_giro_us, 2000, "FH1",
                     "fh1_dk_limite_precision: the last stretch, in microseconds before the slot, spent yielding "
                     "instead of sleeping (0: none; up to 5000). A sleeping thread on this console was not scheduled "
                     "again for about as long as it slept, so the frame's release has to be held by a running one")
    .range(0, 5000);

namespace fh1nx {

namespace gr = rex::graphics;

namespace {

// Register indices (rex/graphics/register_table.inc), as the replay's walker names them.
constexpr uint32_t kRegSurfaceInfo = 0x2000, kRegColorInfo = 0x2001, kRegDepthInfo = 0x2002;
constexpr uint32_t kRegColor1Info = 0x2003, kRegColor2Info = 0x2004, kRegColor3Info = 0x2005;
constexpr uint32_t kRegModeControl = 0x2208;
constexpr uint32_t kRegCopyControl = 0x2318, kRegCopyDestBase = 0x2319, kRegCopyDestPitch = 0x231A;
constexpr uint32_t kRegCopyDestInfo = 0x231B;
constexpr uint32_t kRegColorClear = 0x231E, kRegColorClearLo = 0x231F, kRegDepthClear = 0x231D;
constexpr uint32_t kRegWindowOffset = 0x2080, kRegScissorTl = 0x2081, kRegScissorBr = 0x2082;
constexpr uint32_t kRegScModeCntl = 0x2205, kRegVtxCntl = 0x2302;
constexpr uint32_t kRegFetch = 0x4800;

// Plain bool latched on SetupContext / IssueSwap and CVar callback so TryExecuteRecordRefFast /
// WantsRecordRefFast avoid per-slice atomic loads and function-local static init guards.
bool g_compiled_chunks_enabled = false;
bool g_compiled_chunks_cb_registered = false;

// The renderer's files, the GLSL package and the FH1 shader library: next to the NRO, or else in replay/ beside it,
// where the replay NRO's setup put them (docs/console-testing.md).
std::filesystem::path Carpeta() {
  const std::filesystem::path junto = rex::filesystem::GetExecutableFolder();
  std::error_code error;
  if (!std::filesystem::is_regular_file(junto / "deko3d_glsl.bin", error) &&
      std::filesystem::is_regular_file(junto / "replay" / "deko3d_glsl.bin", error)) {
    return junto / "replay";
  }
  return junto;
}

}  // namespace

bool Deko3dActivo() {
  return REXCVAR_GET(fh1_renderer) == "deko3d";
}

// ---- The graphics system

Deko3dGraphicsSystem::Deko3dGraphicsSystem() = default;
Deko3dGraphicsSystem::~Deko3dGraphicsSystem() = default;

void Deko3dGraphicsSystem::CreateProvider(bool with_presentation) {
  (void)with_presentation;
  // The device, its queue and the shader compile worker; a deko3d failure ends the process (logged).
  provider_ = fh1::deko::ProveedorDeko3d::Crear();
}

std::unique_ptr<gr::CommandProcessor> Deko3dGraphicsSystem::CreateCommandProcessor() {
  return std::make_unique<Deko3dCommandProcessor>(this, kernel_state_);
}

// ---- The command processor

Deko3dCommandProcessor::Deko3dCommandProcessor(Deko3dGraphicsSystem* graphics_system,
                                               rex::system::KernelState* kernel_state)
    : CommandProcessor(graphics_system, kernel_state), sistema_(graphics_system) {
  // The renderer follows register changes through Tocar's generations; the SDK's state hash and epochs are the
  // Vulkan backend's, and updating them per changed register cost about 13 % of the command thread.
  track_register_state_ = false;
}

Deko3dCommandProcessor::~Deko3dCommandProcessor() = default;

bool Deko3dCommandProcessor::SetupContext() {
  g_compiled_chunks_enabled = REXCVAR_GET(fh1_dk_compiled_chunks);
  if (!g_compiled_chunks_cb_registered) {
    g_compiled_chunks_cb_registered = true;
    rex::cvar::RegisterChangeCallback("fh1_dk_compiled_chunks", [](std::string_view, std::string_view) {
      g_compiled_chunks_enabled = REXCVAR_GET(fh1_dk_compiled_chunks);
    });
  }
  SetWantsRecordRefFast(g_compiled_chunks_enabled);
  // FH1-nx: the command thread floated over the three cores and lost its cache on each move (renut-nx banjo_ring_core).
  char nucleos[192];
  RexSwitchSystemCoreDescribe(nucleos, sizeof(nucleos));
  REXLOG_INFO("{}", nucleos);
  // gpu_record_thread: this thread only decodes, and the recorder (the draws, deko3d) takes the command thread's core
  // at its first swap (IssueSwap).
  const bool partido = REXCVAR_GET(gpu_record_thread) && SupportsRecordThread();
  const int32_t nucleo = partido ? REXCVAR_GET(fh1_hilo_decodificador_nucleo) : REXCVAR_GET(fh1_hilo_comandos_nucleo);
  if (nucleo >= 0) {
    REXLOG_INFO("{} thread on core {}: {}", partido ? "Decoder" : "Command", nucleo,
                RexSwitchPinCurrentThreadToCore(nucleo) ? "pinned" : "refused");
  } else if (partido) {
    // Keep the decoder off the recorder's exclusively-pinned core (both run at priority 0x2C, so
    // letting the decoder land on the recorder's core FIFO-blocks the recorder until the decoder yields).
    const int32_t nucleo_grabador = REXCVAR_GET(fh1_hilo_comandos_nucleo);
    if (nucleo_grabador >= 0 && nucleo_grabador < 4) {
      const unsigned mascara = RexSwitchAppCoreMask() & ~(1u << nucleo_grabador);
      if (mascara != 0) {
        const int preferido = __builtin_ctz(mascara);
        REXLOG_INFO("Decoder thread avoiding recorder core {} (preferred {}, mask 0x{:X}): {}", nucleo_grabador,
                    preferido, mascara, RexSwitchSetCurrentThreadMask(preferido, mascara) ? "set" : "refused");
      }
    }
  }
  if (partido) {
    if (const int32_t prioridad = REXCVAR_GET(fh1_hilo_decodificador_prioridad); prioridad >= 0) {
      REXLOG_INFO("Decoder thread priority 0x{:X}: {}", prioridad,
                  RexSwitchSetCurrentThreadPriorityOk(prioridad) ? "set" : "refused");
    }
  }
  grabador_por_fijar_ = partido;
  {
    // The settings a performance log is read with, in one line (2026-11-13).
    static constexpr const char* kAjustes[] = {
        "gpu_record_thread", "gpu_decode_time_callbacks", "gpu_decode_time_max_lag", "gpu_wait_sees_pending_fences", "gpu_skip_later_tiles", "gpu_prefetch_ib_bytes",
        "fh1_saltar_buffers_mosaico", "fh1_hilo_comandos_nucleo", "fh1_hilo_decodificador_nucleo", "fh1_hilo_decodificador_prioridad",
        "switch_system_core", "thread_event_address_wait", "switch_guest_priority_entries", "switch_audio_avoid_core", "fh1_limite_fps",
        "fh1_antialiasing", "fh1_msaa", "fh1_dk_recorte_faros", "fh1_sombras_sin_vegetacion", "fh1_fisica_ia_factor",
        "fh1_coches_ia_lod_min", "fh1_coches_lod_cerca", "fh1_coches_lod_lejos", "fh1_coches_lod_muy_lejos",
        "fh1_publico_cantidad", "fh1_publico_sprites_distancia", "fh1_trafico_lod_distancia", "fh1_hierba_distancia",
        "fh1_area_pantalla_escena", "fh1_area_pantalla_reflejos", "fh1_area_pantalla_profundidad",
        "pinyon_shift_fh1_env_map_rate", "fh1_dk_geometria_mb", "fh1_dk_perfil_gpu_s", "fh1_switch_gpu_mhz",
        "fh1_nativo_fisica", "fh1_nativo_mezcla", "fh1_nativo_reverb", "fh1_audio_mezcla_hz", "fh1_dk_envio_parcial",
        "fh1_dk_copias_sin_barrera", "fh1_dk_copias_union", "fh1_smaa_mascara",
        "switch_profile_stacks", "switch_profile_stacks_ms", "switch_profile_report"};
    std::string linea;
    for (const char* nombre : kAjustes) {
      linea += fmt::format(" {}={}", nombre, rex::cvar::GetFlagByName(nombre));
    }
    REXLOG_INFO("[fh1-dk] settings:{}", linea);
  }
  hilo_decodificador_ = threadGetCurHandle();
  // The settings the output pass reads while playing (fh1_antialiasing, fh1_posproceso*): without this they were
  // never read, and FXAA could not be turned on.
  fh1::ajustes::VigilarAjustesEnVivo();
  const uint32_t alto = uint32_t(std::max(0, REXCVAR_GET(fh1_untile_height)));
  alto_destilado_ = alto;
  untile_tiling_ = alto != 0;
  untile_select_all_ = untile_tiling_;
  registros_rapidos_ = REXCVAR_GET(fh1_registros_rapidos);  // read once: a static local is an atomic guard per call
  oclusion_activa_ = REXCVAR_GET(occlusion_query_enable);
  cargas_por_bytes_ = REXCVAR_GET(fh1_cargas_por_bytes);
  mosaico_rasgunos_ = REXCVAR_GET(fh1_mosaico_registros_sin_efecto);
  saltar_buffers_mosaico_ = REXCVAR_GET(fh1_saltar_buffers_mosaico);
  // The base class's register state hash and epochs are read only by the Vulkan backend: without them a state run is
  // one swap-copy and a single write skips the hash (fh1_sin_hash_estado).
  track_register_state_ = !REXCVAR_GET(fh1_sin_hash_estado);

  // Without the files the game still runs (as with the null backend) and the log says what is missing.
  const std::filesystem::path carpeta = Carpeta();
  std::string motivo;
  paquete_ = std::make_unique<fh1::deko::PaqueteGlsl>();
  if (!paquete_->Cargar(carpeta / "deko3d_glsl.bin", motivo)) {
    REXLOG_ERROR("[fh1-dk] GLSL package {}: {}; nothing will be drawn", (carpeta / "deko3d_glsl.bin").string(),
                 motivo);
    return true;
  }
  biblioteca_ = std::make_unique<fh1::nativo::ShadersNativos>();
  if (!biblioteca_->Cargar(carpeta / "fh1_shaders.nfsspv")) {
    REXLOG_ERROR("[fh1-dk] shader library {} not loaded; nothing will be drawn",
                 (carpeta / "fh1_shaders.nfsspv").string());
    return true;
  }
  auto* proveedor = static_cast<fh1::deko::ProveedorDeko3d*>(sistema_->provider());
  if (!proveedor) {
    REXLOG_ERROR("[fh1-dk] no deko3d provider; nothing will be drawn");
    return true;
  }
  destinos_ = fh1::nativo::CrearDestinosDeko3d(proveedor, memory_, *paquete_);
  vigia_ = std::thread([this] { Vigilar(); });
  REXLOG_INFO("[fh1-dk] renderer ready: {} shaders in the package, untiled tiling {}", paquete_->entradas().size(),
              alto ? std::to_string(alto) + " px" : std::string("off"));
  return true;
}

namespace {
uint64_t AhoraNs() {
#if defined(__SWITCH__)
  return armTicksToNs(armGetSystemTick());
#else
  return uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}
// Sets the phase for a backend call and goes back to "packets" when it returns.
}  // namespace

void Deko3dCommandProcessor::VigilarPalabra(const char* tras, uint32_t detalle) {
  const uint32_t addr = fh1nx::Fh1GuestAddr(0x832DF034u);
  if (!addr) return;
  const uint32_t valor = rex::byte_swap(*memory_->TranslateVirtual<const uint32_t*>(addr));
  if (!palabra_iniciada_) {
    palabra_iniciada_ = true;
    palabra_vista_ = valor;
    REXLOG_INFO("[fh1-dk] watch: guest {:08X} (the process heap handle) = {:08X}", addr, valor);
    return;
  }
  if (valor != palabra_vista_ && cambios_palabra_++ < 32) {
    REXLOG_ERROR("[fh1-dk] watch: guest {:08X} changed {:08X} -> {:08X}, seen after {} ({:08X}), swap {}, draw {}, "
                 "copy {}",
                 addr, palabra_vista_, valor, tras, detalle, cuentas_.swaps, cuentas_.dibujos, cuentas_.copias);
  }
  palabra_vista_ = valor;
}

void Deko3dCommandProcessor::Fase(const char* fase) {
  fase_.store(fase, std::memory_order_relaxed);
  // The system tick (a register read): steady_clock::now was 1.1 % of the ring thread at a few calls a draw.
  fase_desde_ticks_.store(armGetSystemTick(), std::memory_order_relaxed);
}

void Deko3dCommandProcessor::Vigilar() {
  uint64_t avisado_en = 0;
  while (!vigia_parar_.load()) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const uint64_t ultimo = ultimo_swap_ns_.load();
    const uint64_t ahora = AhoraNs();
    if (!ultimo || avisado_en == ultimo) {
      continue;
    }
    const uint64_t sin_swap_ns = ahora > ultimo ? ahora - ultimo : 0;
    const uint32_t lectura = read_ptr_index_;
    const uint32_t escritura = write_ptr_index_.load();
    const char* fase_actual = fase_.load();
    const uint64_t fase_ns = armTicksToNs(armGetSystemTick() - fase_desde_ticks_.load());
    // When the ring is empty and the command processor is either idle waiting for guest packets ("packets") or has
    // only just entered a phase (< 2 s, e.g. waking up right after a 5-6 s SD asset load), wait 15 s and log info
    // rather than firing a false hang error and fh1nx_hang.txt dump at 4 s.
    const bool en_espera_paquetes = fase_actual && std::strcmp(fase_actual, "packets") == 0;
    const bool anillo_vacio = (lectura == escritura) && (en_espera_paquetes || fase_ns < 2'000'000'000ull);
    const uint64_t umbral_ns = anillo_vacio ? 15'000'000'000ull : 4'000'000'000ull;
    if (sin_swap_ns < umbral_ns) {
      continue;
    }
    avisado_en = ultimo;
    if (anillo_vacio) {
      REXLOG_INFO("[fh1-dk] watchdog: no swap for {:.1f} s (ring idle at {}, guest busy/loading)",
                  double(sin_swap_ns) / 1e9, lectura);
      continue;
    }
    const std::filesystem::path ruta = rex::filesystem::GetExecutableFolder() / "fh1nx_hang.txt";
    if (FILE* f = std::fopen(ruta.string().c_str(), "a")) {
      std::fprintf(f, "no swap for %.1f s after swap %llu: %llu draws and %llu copies handed to the renderer so far\n",
                   double(sin_swap_ns) / 1e9, (unsigned long long)swaps_atomicos_.load(),
                   (unsigned long long)dibujos_atomicos_.load(), (unsigned long long)copias_atomicas_.load());
      std::fprintf(f, "command processor: in %s for %.1f s; ring read %u, write %u\n", fase_.load(),
                   double(fase_ns) / 1e9, lectura, escritura);
      std::fclose(f);
    }
    REXLOG_ERROR("[fh1-dk] watchdog: no swap for {:.1f} s; command processor in {} for {:.1f} s, ring read {} write {}; "
                 "renderer hang report follows",
                 double(sin_swap_ns) / 1e9, fase_.load(), double(fase_ns) / 1e9, lectura, escritura);
    if (destinos_) {
      destinos_->InformeDeCuelgue();
    }
  }
}

void Deko3dCommandProcessor::ShutdownContext() {
  vigia_parar_.store(true);
  if (vigia_.joinable()) {
    vigia_.join();  // never detached: libnx has no thread detach
  }
  destinos_.reset();
  cache_shaders_hash_.Vaciar();
  shaders_.clear();
}

// ---- Register writes: the generations

void Deko3dCommandProcessor::Tocar(uint32_t primero, uint32_t ultimo) {
  if (primero <= 0x47FF && ultimo >= 0x4000) {
    if (primero <= 0x43FF) ++generacion_constantes_vs_;
    if (ultimo >= 0x4400) ++generacion_constantes_ps_;
    // The vec4 registers written, for the renderer to look at only those (PeticionDibujo::constantes_sucias).
    const uint32_t desde = (std::max<uint32_t>(primero, 0x4000) - 0x4000) >> 2;
    const uint32_t hasta = (std::min<uint32_t>(ultimo, 0x47FF) - 0x4000) >> 2;
    if (!registros_rapidos_) {
      for (uint32_t i = desde; i <= hasta; ++i) {
        constantes_sucias_[i >> 6] |= uint64_t(1) << (i & 63);
      }
    } else {
      for (uint32_t palabra = desde >> 6; palabra <= hasta >> 6; ++palabra) {
        const uint32_t bajo = palabra == desde >> 6 ? desde & 63 : 0;
        const uint32_t alto = palabra == hasta >> 6 ? hasta & 63 : 63;
        constantes_sucias_[palabra] |= (~uint64_t(0) >> (63 - alto)) & (~uint64_t(0) << bajo);
      }
    }
  }
  if (primero < 0x48C0 && ultimo >= kRegFetch) {
    ++generacion_fetch_;
    const uint32_t d = (std::max<uint32_t>(primero, kRegFetch) - kRegFetch) / 6;
    const uint32_t h = (std::min<uint32_t>(ultimo, 0x48BFu) - kRegFetch) / 6;
    fetch_sucias_mask_ |= (~0u >> (31 - h)) & (~0u << d);
  }
  if (primero <= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_31 && ultimo >= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00) {
    ++generacion_bucles_;
  }
  if (primero <= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_224_255 && ultimo >= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031) {
    ++generacion_booleanos_;
  }
  if (primero < 0x2400 && ultimo >= 0x2000) {
    const uint32_t m = fh1::nativo::MascaraEstadoRango(primero, ultimo);
    if (m) {
      estado_sucio_mask_ |= m;
      if (m & fh1::nativo::kEstadoSucioEncuadre) {
        ++generacion_encuadre_;
      }
    }
  }
}

// Tocar(i, i) without the range arithmetic: a single write touches at most one of the generations.
inline __attribute__((always_inline)) void Deko3dCommandProcessor::TocarUno(uint32_t i) {
  if (i >= 0x4000) {
    if (i <= 0x47FF) {
      if (i <= 0x43FF) {
        ++generacion_constantes_vs_;
      } else {
        ++generacion_constantes_ps_;
      }
      const uint32_t r = (i - 0x4000) >> 2;
      constantes_sucias_[r >> 6] |= uint64_t(1) << (r & 63);
    } else if (i < 0x48C0) {
      ++generacion_fetch_;  // kRegFetch is 0x4800
      fetch_sucias_mask_ |= 1u << (((i - kRegFetch) * 0xAAABu) >> 18);
    } else if (i >= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00 && i <= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_31) {
      ++generacion_bucles_;
    } else if (i >= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031 && i <= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_224_255) {
      ++generacion_booleanos_;
    }
  } else if (i >= 0x2000 && i < 0x2400) {
    const uint32_t m = fh1::nativo::MascaraEstadoRegistro(i);
    if (m) {
      estado_sucio_mask_ |= m;
      if (m & fh1::nativo::kEstadoSucioEncuadre) {
        ++generacion_encuadre_;
      }
    }
  }
}

void Deko3dCommandProcessor::WriteRegister(uint32_t index, uint32_t value) {
  // The state registers (0x2000 on: render state, constants, fetch, booleans and loops) store their value and nothing
  // else in the base class (its side effects are scratch, coherency and the gamma ramp, all below 0x2000), and with
  // fh1_sin_hash_estado it keeps no state hash: stored here without its virtual call, bounds checks and switch. Most
  // single writes are these; with gpu_record_thread every one reaches the recorder this way (~18 % of it, 2026-11-10).
  if (index >= 0x2000 && index < gr::RegisterFile::kRegisterCount && !track_register_state_ && !CapturandoEnHilo()) {
    uint32_t& registro = register_file_->values[index];
    if (registro != value) {
      TocarUno(index);
      registro = value;
    }
    return;
  }
  if (index < gr::RegisterFile::kRegisterCount && register_file_->values[index] != value) {
    TocarUno(index);
  }
  MarcarEscritos(index, 1);
  CommandProcessor::WriteRegister(index, value);
}

void Deko3dCommandProcessor::WriteRegistersFromMem(uint32_t start_index, uint32_t* base, uint32_t num_registers) {
  if (!num_registers) {
    return;
  }
  Tocar(start_index, start_index + num_registers - 1);
  MarcarEscritos(start_index, num_registers);
  // A run of shader constants (ALU, fetch, boolean and loop: SET_CONSTANT and LOAD_ALU_CONSTANT, thousands a frame)
  // is stored in one swap-copy. The base class writes such runs one register at a time through the virtual
  // WriteRegister (for backends that track constants by register; Tocar above covers the run here), and for a
  // constant that only stores the value: no state hash, no side effect. It was about a third of the ring thread's
  // time with the other register paths (console profile, 2026-10-26).
  if (start_index >= gr::XE_GPU_REG_SHADER_CONSTANT_000_X &&
      uint64_t(start_index) + num_registers - 1 <= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_31) {
    uint32_t* valores = register_file_->values + start_index;
    uint32_t i = 0;
#if defined(__aarch64__)
    for (; registros_rapidos_ && i + 4 <= num_registers; i += 4) {  // one vec4 register a step
      // The source (a constant buffer in guest memory, written by the title's Direct3D on another core) two lines
      // ahead: its first load was this function's largest stall.
      __builtin_prefetch(base + i + 32);
      vst1q_u8(reinterpret_cast<uint8_t*>(valores + i), vrev32q_u8(vld1q_u8(reinterpret_cast<const uint8_t*>(base + i))));
    }
#endif
    for (; i < num_registers; ++i) {
      valores[i] = rex::byte_swap(base[i]);
    }
    return;
  }
  CommandProcessor::WriteRegistersFromMem(start_index, base, num_registers);
}

void Deko3dCommandProcessor::WriteRegistersHost(uint32_t start_index, const uint32_t* values,
                                                uint32_t num_registers) {
  if (num_registers) {
    Tocar(start_index, start_index + num_registers - 1);
  }
  // The recorder's runs are ~12 a draw of 3-4 registers: through the base class each one cost a range test for side
  // effects and a libc memcpy call (8.7 % + 6.7 % of the recorder, console profile 2026-11-18). State registers
  // (0x2000 on) have no side effect (see WriteRegister above): copied here, four at a time and the tail unrolled.
  if (start_index >= 0x2000 && uint64_t(start_index) + num_registers <= gr::RegisterFile::kRegisterCount &&
      !track_register_state_ && !CapturandoEnHilo()) {
    uint32_t* destino = register_file_->values + start_index;
    uint32_t i = 0;
#if defined(__aarch64__)
    for (; i + 4 <= num_registers; i += 4) {
      vst1q_u32(destino + i, vld1q_u32(values + i));
    }
#endif
    switch (num_registers - i) {  // 0-3 left (or all of them off arm64: a loop)
      case 3: destino[i + 2] = values[i + 2]; [[fallthrough]];
      case 2: destino[i + 1] = values[i + 1]; [[fallthrough]];
      case 1: destino[i] = values[i]; [[fallthrough]];
      case 0: return;
      default:
        std::memcpy(destino + i, values + i, size_t(num_registers - i) * sizeof(uint32_t));
        return;
    }
  }
  // Host-order values stored as they are (the recorder's register runs with gpu_record_thread: the base class's
  // WriteRegistersHost swaps them into a scratch buffer and back).
  WriteRegistersHostBase(start_index, values, num_registers);
}

template <bool AllowDraw>
[[gnu::hot]] size_t Deko3dCommandProcessor::ExecuteRecordWordSliceImpl(const uint32_t* words, size_t count,
                                                                        int32_t tiling_override) {
  if (track_register_state_ || CapturandoEnHilo()) {
    return 0;
  }
  uint32_t* const regs = register_file_->values;
  uint64_t local_const[8] = {};
  uint32_t local_estado = 0;
  uint32_t local_fetch = 0;
  const auto flush_local_masks = [&]() {
    if (local_const[0] | local_const[1] | local_const[2] | local_const[3]) {
      ++generacion_constantes_vs_;
      constantes_sucias_[0] |= local_const[0];
      constantes_sucias_[1] |= local_const[1];
      constantes_sucias_[2] |= local_const[2];
      constantes_sucias_[3] |= local_const[3];
      local_const[0] = 0;
      local_const[1] = 0;
      local_const[2] = 0;
      local_const[3] = 0;
    }
    if (local_const[4] | local_const[5] | local_const[6] | local_const[7]) {
      ++generacion_constantes_ps_;
      constantes_sucias_[4] |= local_const[4];
      constantes_sucias_[5] |= local_const[5];
      constantes_sucias_[6] |= local_const[6];
      constantes_sucias_[7] |= local_const[7];
      local_const[4] = 0;
      local_const[5] = 0;
      local_const[6] = 0;
      local_const[7] = 0;
    }
    if (local_fetch) {
      ++generacion_fetch_;
      fetch_sucias_mask_ |= local_fetch;
      local_fetch = 0;
    }
    if (local_estado) {
      estado_sucio_mask_ |= local_estado;
      if (local_estado & fh1::nativo::kEstadoSucioEncuadre) {
        ++generacion_encuadre_;
      }
      local_estado = 0;
    }
  };
  const auto diff_vec4_bit = [](uint32_t* dst, const uint32_t* src) noexcept -> uint64_t {
    uint64_t v0, v1, c0, c1;
    std::memcpy(&v0, src, 8);
    std::memcpy(&v1, src + 2, 8);
    std::memcpy(&c0, dst, 8);
    std::memcpy(&c1, dst + 2, 8);
    std::memcpy(dst, &v0, 8);
    std::memcpy(dst + 2, &v1, 8);
    return ((v0 ^ c0) | (v1 ^ c1)) != 0 ? uint64_t(1) : uint64_t(0);
  };
  size_t pos = 0;
  size_t next_prefetch_pos = 0;
  while (pos < count) {
    if (pos >= next_prefetch_pos) {
      __builtin_prefetch(words + pos + 64);
      __builtin_prefetch(words + pos + 128, 0, 2);
      next_prefetch_pos = pos + 16;
    }
    const uint32_t op = words[pos];
    if (op == kRecordRun) {
      const uint32_t start = words[pos + 1];
      const uint32_t run = words[pos + 2];
      if (start < 0x2000 || uint64_t(start) + run > gr::RegisterFile::kRegisterCount) {
        break;
      }
      const uint32_t* const values = words + pos + 3;
      if (run) {
        const uint32_t ultimo = start + run - 1;
        uint32_t* const destino = regs + start;
        if (start >= 0x4000 && ultimo <= 0x47FF) {
          if (((start | run) & 3u) == 0u) [[likely]] {
            // Aligned vec4 float constant runs: branchless 64-bit GPR XOR diff-on-write so
            // unchanged vec4s never set dirty bits in local_const (zero branch mispredictions,
            // avoids Cortex-A57 vmaxvq_u32 stalls, filters unchanged vec4s from GPU upload).
            const uint32_t desde = (start - 0x4000) >> 2;
            const uint32_t bit = desde & 63u;
            if (run == 4) {
              local_const[desde >> 6] |= diff_vec4_bit(destino, values) << bit;
            } else if (run == 8) {
              const uint64_t b0 = diff_vec4_bit(destino, values);
              const uint64_t b1 = diff_vec4_bit(destino + 4, values + 4);
              if (bit <= 62u) [[likely]] {
                local_const[desde >> 6] |= (b0 | (b1 << 1)) << bit;
              } else {
                local_const[desde >> 6] |= b0 << 63u;
                local_const[(desde + 1) >> 6] |= b1;
              }
            } else if (run == 12) {
              const uint64_t b0 = diff_vec4_bit(destino, values);
              const uint64_t b1 = diff_vec4_bit(destino + 4, values + 4);
              const uint64_t b2 = diff_vec4_bit(destino + 8, values + 8);
              if (bit <= 61u) [[likely]] {
                local_const[desde >> 6] |= (b0 | (b1 << 1) | (b2 << 2)) << bit;
              } else {
                local_const[desde >> 6] |= b0 << bit;
                local_const[(desde + 1) >> 6] |= b1 << ((desde + 1) & 63u);
                local_const[(desde + 2) >> 6] |= b2 << ((desde + 2) & 63u);
              }
            } else if (run == 16) {
              const uint64_t b0 = diff_vec4_bit(destino, values);
              const uint64_t b1 = diff_vec4_bit(destino + 4, values + 4);
              const uint64_t b2 = diff_vec4_bit(destino + 8, values + 8);
              const uint64_t b3 = diff_vec4_bit(destino + 12, values + 12);
              if (bit <= 60u) [[likely]] {
                local_const[desde >> 6] |= (b0 | (b1 << 1) | (b2 << 2) | (b3 << 3)) << bit;
              } else {
                local_const[desde >> 6] |= b0 << bit;
                local_const[(desde + 1) >> 6] |= b1 << ((desde + 1) & 63u);
                local_const[(desde + 2) >> 6] |= b2 << ((desde + 2) & 63u);
                local_const[(desde + 3) >> 6] |= b3 << ((desde + 3) & 63u);
              }
            } else {
              for (uint32_t i = 0, s = desde; i < run; i += 4, ++s) {
                if (i + 48 < run) {
                  __builtin_prefetch(values + i + 48);
                }
                local_const[s >> 6] |= diff_vec4_bit(destino + i, values + i) << (s & 63u);
              }
            }
          } else {
            // Unaligned or non-multiple-of-4 float constant run: copy + mark full vec4 span dirty.
            std::memcpy(destino, values, size_t(run) * sizeof(uint32_t));
            const uint32_t desde = (start - 0x4000) >> 2;
            const uint32_t hasta = (ultimo - 0x4000) >> 2;
            const uint32_t p0 = desde >> 6;
            const uint32_t p1 = hasta >> 6;
            if (p0 == p1) [[likely]] {
              local_const[p0] |= (~uint64_t(0) >> (63 - (hasta & 63))) & (~uint64_t(0) << (desde & 63));
            } else {
              for (uint32_t palabra = p0; palabra <= p1; ++palabra) {
                const uint32_t bajo = palabra == p0 ? (desde & 63) : 0;
                const uint32_t alto = palabra == p1 ? (hasta & 63) : 63;
                local_const[palabra] |= (~uint64_t(0) >> (63 - alto)) & (~uint64_t(0) << bajo);
              }
            }
          }
        } else if (run == 6 && start >= kRegFetch && ultimo < 0x48C0) {
          // Single texture fetch constant (6 dwords): unrolled 3x64-bit XOR/copy + division-free slot index.
          uint64_t v0, v1, v2, c0, c1, c2;
          std::memcpy(&v0, values, 8);
          std::memcpy(&v1, values + 2, 8);
          std::memcpy(&v2, values + 4, 8);
          std::memcpy(&c0, destino, 8);
          std::memcpy(&c1, destino + 2, 8);
          std::memcpy(&c2, destino + 4, 8);
          const uint64_t diff64 = (c0 ^ v0) | (c1 ^ v1) | (c2 ^ v2);
          if (diff64) {
            std::memcpy(destino, &v0, 8);
            std::memcpy(destino + 2, &v1, 8);
            std::memcpy(destino + 4, &v2, 8);
            const uint32_t off = start - kRegFetch;
            const uint32_t d = (off * 0xAAABu) >> 18;
            if (off + 5 < (d + 1) * 6) [[likely]] {
              local_fetch |= (1u << d);
            } else {
              const uint32_t h = ((ultimo - kRegFetch) * 0xAAABu) >> 18;
              local_fetch |= (~0u >> (31 - h)) & (~0u << d);
            }
          }
        } else {
          // State, fetch, boolean, and loop registers: preserve exact diff check so dirty masks and
          // generacion_encuadre_ never false-trigger; use pure 64-bit integer XOR/copy for runs < 16
          // (all 6-word fetch constants, 6-word viewports, 4-word blend constants, 8-word booleans)
          // to avoid Cortex-A57's 10-12 cycle vmaxvq_u32 SIMD-to-GPR cross-domain stall.
          uint64_t diff64 = 0;
          uint32_t i = 0;
#if defined(__aarch64__)
          if (run >= 16) {
            uint32x4_t diff_v = vdupq_n_u32(0);
            for (; i + 16 <= run; i += 16) {
              if (i + 48 < run) {
                __builtin_prefetch(values + i + 48);
              }
              const uint32x4_t v0 = vld1q_u32(values + i);
              const uint32x4_t v1 = vld1q_u32(values + i + 4);
              const uint32x4_t c0 = vld1q_u32(destino + i);
              const uint32x4_t c1 = vld1q_u32(destino + i + 4);
              const uint32x4_t d0 = vorrq_u32(veorq_u32(v0, c0), veorq_u32(v1, c1));
              vst1q_u32(destino + i, v0);
              vst1q_u32(destino + i + 4, v1);
              const uint32x4_t v2 = vld1q_u32(values + i + 8);
              const uint32x4_t v3 = vld1q_u32(values + i + 12);
              const uint32x4_t c2 = vld1q_u32(destino + i + 8);
              const uint32x4_t c3 = vld1q_u32(destino + i + 12);
              const uint32x4_t d1 = vorrq_u32(veorq_u32(v2, c2), veorq_u32(v3, c3));
              vst1q_u32(destino + i + 8, v2);
              vst1q_u32(destino + i + 12, v3);
              diff_v = vorrq_u32(diff_v, vorrq_u32(d0, d1));
            }
            const uint64x2_t d64 = vreinterpretq_u64_u32(diff_v);
            diff64 = vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1);
          }
#endif
          for (; i + 2 <= run; i += 2) {
            uint64_t v, c;
            std::memcpy(&v, values + i, 8);
            std::memcpy(&c, destino + i, 8);
            if (c != v) {
              diff64 |= c ^ v;
              std::memcpy(destino + i, &v, 8);
            }
          }
          if (i < run) {
            const uint32_t v = values[i];
            if (destino[i] != v) {
              diff64 |= uint64_t(destino[i] ^ v);
              destino[i] = v;
            }
          }
          if (diff64) {
            if (ultimo < 0x2400) {
              const uint32_t m =
                  run == 1 ? fh1::nativo::MascaraEstadoRegistro(start) : fh1::nativo::MascaraEstadoRango(start, ultimo);
              local_estado |= m;
            } else if (start >= kRegFetch && ultimo < 0x48C0) {
              const uint32_t off = start - kRegFetch;
              const uint32_t d = (off * 0xAAABu) >> 18;
              if (run <= 6 && (off + run - 1) < (d + 1) * 6) [[likely]] {
                local_fetch |= (1u << d);
              } else {
                const uint32_t h = ((ultimo - kRegFetch) * 0xAAABu) >> 18;
                local_fetch |= (~0u >> (31 - h)) & (~0u << d);
              }
            } else {
              Tocar(start, ultimo);
            }
          }
        }
      }
      pos += 3 + run;
    } else if (op == kRecordOne) {
      const uint32_t idx = words[pos + 1];
      if (idx < 0x2000 || idx >= gr::RegisterFile::kRegisterCount) {
        break;
      }
      const uint32_t val = words[pos + 2];
      if (regs[idx] != val) {
        regs[idx] = val;
        if (idx < 0x2400) [[likely]] {
          local_estado |= fh1::nativo::MascaraEstadoRegistro(idx);
        } else {
          TocarUno(idx);
        }
      }
      pos += 3;
    } else if (op == kRecordLoadShader && pos + 1 + kLoadShaderRecordWords <= count &&
               words[pos + 3] == kIdentifiedLoad) {
      // Handle decoder-identified shader loads inline inside the flat loop so dirty masks stay in CPU
      // registers across shader binds until kRecordDraw (eliminates ~2,100 virtual exits/frame).
      const auto shader_type = gr::xenos::ShaderType(words[pos + 1]);
      uint64_t shader_ptr_bits = 0;
      std::memcpy(&shader_ptr_bits, words + pos + 4, sizeof(shader_ptr_bits));
      gr::Shader* const shader = reinterpret_cast<gr::Shader*>(uintptr_t(shader_ptr_bits));
      if (shader_type == gr::xenos::ShaderType::kVertex) {
        ++generacion_vs_;
        active_vertex_shader_ = shader;
      } else {
        active_pixel_shader_ = shader;
      }
      pos += 1 + kLoadShaderRecordWords;
    } else if constexpr (AllowDraw) {
      if (op == kRecordDraw && pos + 1 + kDrawRecordWords <= count) {
        flush_local_masks();
        ExecuteRecordDrawWords(words + pos + 1, tiling_override);
        pos += 1 + kDrawRecordWords;
        continue;
      }
      break;
    } else {
      break;
    }
  }
  flush_local_masks();
  return pos;
}

[[gnu::hot]] size_t Deko3dCommandProcessor::ExecuteRecordRegisterRun(const uint32_t* words, size_t count) {
  return ExecuteRecordWordSliceImpl<false>(words, count, kTilingPassNoOverride);
}

[[gnu::hot]] size_t Deko3dCommandProcessor::ExecuteRecordWordSliceFast(const uint32_t* words, size_t count,
                                                                        int32_t tiling_override) {
  return ExecuteRecordWordSliceImpl<true>(words, count, tiling_override);
}

namespace {
inline bool ChunkRegPassChanging(uint32_t reg) {
  return reg == gr::XE_GPU_REG_PA_SC_WINDOW_OFFSET ||
         reg == gr::XE_GPU_REG_RB_SAMPLE_COUNT_ADDR;
}

inline void MarkChunkRegWritten(uint32_t reg, uint64_t state_mask[16], uint64_t high_mask[5]) {
  if (reg >= 0x2000u && reg < 0x2400u) {
    const uint32_t off = reg - 0x2000u;
    state_mask[off >> 6] |= uint64_t(1) << (off & 63u);
  } else if (reg >= 0x4800u && reg < 0x4940u) {
    const uint32_t off = reg - 0x4800u;
    high_mask[off >> 6] |= uint64_t(1) << (off & 63u);
  }
}
}  // namespace

void Deko3dCommandProcessor::OnPackedWordsRetired(const uint32_t* base, size_t word_count) {
  if (destinos_) {
    destinos_->InvalidarChunksEnRango(base, word_count);
  }
}

bool Deko3dCommandProcessor::WantsRecordRefFast() const {
  return g_compiled_chunks_enabled;
}

[[gnu::hot]] bool Deko3dCommandProcessor::TryExecuteRecordRefFast(const uint32_t* slice, uint32_t word_count,
                                                                   int32_t tiling_override) {
  if (!g_compiled_chunks_enabled || !destinos_ || !slice || word_count < 16u ||
      HasDebugDrawHooksActive() || CapturandoEnHilo() || track_register_state_ ||
      record_cost_enabled_ || volcado_ || trazando_) {
    return false;
  }
  using DN = fh1::nativo::DestinosNativos;
  DN::ChunkReplayContext ctx{};
  ctx.regs = register_file_->values;
  ctx.constantes_sucias = constantes_sucias_.data();
  ctx.fetch_sucias_mask = &fetch_sucias_mask_;
  ctx.estado_sucio_mask = &estado_sucio_mask_;
  ctx.generacion_vs = generacion_vs_;
  ctx.generacion_constantes_vs = generacion_constantes_vs_;
  ctx.generacion_constantes_ps = generacion_constantes_ps_;
  ctx.generacion_fetch = generacion_fetch_;
  ctx.generacion_encuadre = generacion_encuadre_;
  ctx.generacion_bucles = generacion_bucles_;
  ctx.generacion_booleanos = generacion_booleanos_;
  ctx.alto_destilado = alto_destilado_;
  ctx.primer_mosaico = alto_destilado_ && (tiling_override == 0);
  ctx.active_vs = active_vertex_shader_;
  ctx.active_ps = active_pixel_shader_;

  const DN::ChunkReplayOut rep = destinos_->IntentarReproducirChunk(slice, word_count, tiling_override, ctx);
  if (rep.hit) [[likely]] {
    if (rep.loads_vs) {
      active_vertex_shader_ = static_cast<gr::Shader*>(rep.end_vs);
      ++generacion_vs_;
    }
    if (rep.loads_ps) {
      active_pixel_shader_ = static_cast<gr::Shader*>(rep.end_ps);
    }
    if (rep.writes_vs_const) ++generacion_constantes_vs_;
    if (rep.writes_ps_const) ++generacion_constantes_ps_;
    if (rep.writes_bool) ++generacion_booleanos_;
    if (rep.writes_loop) ++generacion_bucles_;
    if (rep.writes_encuadre) ++generacion_encuadre_;
    if (rep.end_fetch_sucias_mask) {
      ++generacion_fetch_;
      fetch_sucias_mask_ |= rep.end_fetch_sucias_mask;
    }
    if (rep.end_estado_sucio_mask) {
      estado_sucio_mask_ |= rep.end_estado_sucio_mask;
    }
    debug_frame_draw_index_ += rep.draws_executed;
    return true;
  }
  if (!rep.need_compile) {
    return false;
  }

  // Check EmpezarCapturaChunk BEFORE pre-scanning slice so ineligible renderer states never waste a scan.
  if (!destinos_->EmpezarCapturaChunk(slice, word_count, tiling_override, ctx)) {
    return false;
  }

  // ---- Compile-on-first-replay: O(word_count) structural pre-scan + single normal capture replay.
  DN::ChunkEndDesc desc{};
  desc.entry_vs = active_vertex_shader_;
  desc.entry_ps = active_pixel_shader_;
  desc.end_vs = active_vertex_shader_;
  desc.end_ps = active_pixel_shader_;
  uint32_t draw_count = 0;
  bool seen_draw = false;
  static thread_local std::vector<std::pair<uint32_t, uint32_t>> end_state_tmp;
  end_state_tmp.clear();
  auto touch_end_state = [&](uint32_t reg, uint32_t val) {
    for (auto& kv : end_state_tmp) {
      if (kv.first == reg) {
        kv.second = val;
        return;
      }
    }
    end_state_tmp.emplace_back(reg, val);
  };
  for (uint32_t i = 0; i < word_count;) {
    const uint32_t op = slice[i];
    if (op == kRecordRun) {
      if (i + 3 > word_count) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      const uint32_t start = slice[i + 1];
      const uint32_t run = slice[i + 2];
      if (i + 3 + run > word_count || start < 0x2000u ||
          uint64_t(start) + run > gr::RegisterFile::kRegisterCount) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      const uint32_t ultimo = run ? start + run - 1u : start;
      if (run && start >= 0x4000u && ultimo <= 0x47FFu) {
        if (run > 0xFFFFu || (start - 0x4000u) > 0xFFFFu) {
          destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
          return false;
        }
        if (start <= 0x43FFu) desc.writes_vs_const = true;
        if (ultimo >= 0x4400u) desc.writes_ps_const = true;
        desc.float_writes.push_back({uint16_t(start - 0x4000u), uint16_t(run), i + 3u});
      } else if (run) {
        for (uint32_t k = 0; k < run; ++k) {
          const uint32_t reg = start + k;
          if (ChunkRegPassChanging(reg)) {
            destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 4);
            return false;
          }
          touch_end_state(reg, slice[i + 3u + k]);
        }
        if (start < 0x2400u) {
          const uint32_t m = fh1::nativo::MascaraEstadoRango(start, std::min<uint32_t>(ultimo, 0x23FFu));
          desc.end_estado_sucio_mask |= m;
          if (m & fh1::nativo::kEstadoSucioEncuadre) desc.writes_encuadre = true;
        }
        if (start < 0x48C0u && ultimo >= kRegFetch) {
          const uint32_t d = (std::max<uint32_t>(start, kRegFetch) - kRegFetch) / 6u;
          const uint32_t h = (std::min<uint32_t>(ultimo, 0x48BFu) - kRegFetch) / 6u;
          desc.end_fetch_sucias_mask |= (~0u >> (31u - h)) & (~0u << d);
        }
        if (start <= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_224_255 &&
            ultimo >= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031) {
          desc.writes_bool = true;
        }
        if (start <= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_31 &&
            ultimo >= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00) {
          desc.writes_loop = true;
        }
      }
      i += 3u + run;
    } else if (op == kRecordOne) {
      if (i + 3 > word_count) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      const uint32_t reg = slice[i + 1];
      const uint32_t val = slice[i + 2];
      if (reg < 0x2000u || reg >= gr::RegisterFile::kRegisterCount) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      if (ChunkRegPassChanging(reg)) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 4);
        return false;
      }
      if (reg >= 0x4000u && reg <= 0x47FFu) {
        if (reg <= 0x43FFu) desc.writes_vs_const = true;
        else desc.writes_ps_const = true;
        desc.float_writes.push_back({uint16_t(reg - 0x4000u), 1u, i + 2u});
      } else {
        touch_end_state(reg, val);
        if (reg < 0x2400u) {
          const uint32_t m = fh1::nativo::MascaraEstadoRegistro(reg);
          desc.end_estado_sucio_mask |= m;
          if (m & fh1::nativo::kEstadoSucioEncuadre) desc.writes_encuadre = true;
        } else if (reg >= kRegFetch && reg < 0x48C0u) {
          desc.end_fetch_sucias_mask |= 1u << ((reg - kRegFetch) / 6u);
        } else if (reg >= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_000_031 &&
                   reg <= gr::XE_GPU_REG_SHADER_CONSTANT_BOOL_224_255) {
          desc.writes_bool = true;
        } else if (reg >= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_00 &&
                   reg <= gr::XE_GPU_REG_SHADER_CONSTANT_LOOP_31) {
          desc.writes_loop = true;
        }
      }
      i += 3u;
    } else if (op == kRecordLoadShader) {
      if (i + 1u + kLoadShaderRecordWords > word_count || slice[i + 3u] != kIdentifiedLoad) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      const auto st = gr::xenos::ShaderType(slice[i + 1u]);
      uint64_t ptr_bits = 0;
      std::memcpy(&ptr_bits, slice + i + 4u, sizeof(ptr_bits));
      void* const sh = reinterpret_cast<void*>(uintptr_t(ptr_bits));
      if (st == gr::xenos::ShaderType::kVertex) {
        desc.loads_vs = true;
        desc.end_vs = sh;
        if (!seen_draw) desc.loads_vs_before_first_draw = true;
      } else {
        desc.loads_ps = true;
        desc.end_ps = sh;
        if (!seen_draw) desc.loads_ps_before_first_draw = true;
      }
      i += 1u + kLoadShaderRecordWords;
    } else if (op == kRecordDraw) {
      if (i + 1u + kDrawRecordWords > word_count) {
        destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
        return false;
      }
      seen_draw = true;
      ++draw_count;
      i += 1u + kDrawRecordWords;
    } else {
      destinos_->AbortarCapturaChunk(slice, word_count, tiling_override, 15);
      return false;
    }
  }
  if (!draw_count) {
    destinos_->CancelarCapturaChunk();
    return false;
  }
  desc.draw_count = draw_count;
  desc.end_state_regs.reserve(end_state_tmp.size());
  for (const auto& kv : end_state_tmp) {
    desc.end_state_regs.push_back({kv.first, kv.second});
  }

  // Execute the slice normally once while RenderDk captures each resolved draw.
  uint64_t written_state_mask[16] = {};
  uint64_t written_high_mask[5] = {};
  uint32_t fw_cursor = 0;
  uint32_t fw_draw_begin = 0;
  for (uint32_t i = 0; i < word_count;) {
    const uint32_t op = slice[i];
    if (op == kRecordRun) {
      const uint32_t start = slice[i + 1];
      const uint32_t run = slice[i + 2];
      WriteRegistersHost(start, slice + i + 3, run);
      if (run && start >= 0x4000u && start + run - 1u <= 0x47FFu) {
        ++fw_cursor;
      } else {
        for (uint32_t k = 0; k < run; ++k) {
          MarkChunkRegWritten(start + k, written_state_mask, written_high_mask);
        }
      }
      i += 3u + run;
    } else if (op == kRecordOne) {
      const uint32_t reg = slice[i + 1];
      const uint32_t val = slice[i + 2];
      WriteRegister(reg, val);
      if (reg >= 0x4000u && reg <= 0x47FFu) {
        ++fw_cursor;
      } else {
        MarkChunkRegWritten(reg, written_state_mask, written_high_mask);
      }
      i += 3u;
    } else if (op == kRecordLoadShader) {
      ExecuteRecordLoadShaderWords(slice + i + 1u);
      i += 1u + kLoadShaderRecordWords;
    } else if (op == kRecordDraw) {
      destinos_->NotificarFloatWritesAntesDeDibujoChunk(fw_draw_begin, fw_cursor, written_state_mask,
                                                        written_high_mask);
      fw_draw_begin = fw_cursor;
      ExecuteRecordDrawWords(slice + i + 1u, tiling_override);
      i += 1u + kDrawRecordWords;
    } else {
      break;
    }
  }
  desc.tail_fw_begin = fw_draw_begin;
  desc.tail_fw_end = fw_cursor;
  destinos_->FinalizarCapturaChunk(std::move(desc));
  return true;
}

// ---- gpu_record_thread: the SDK's decoder / recorder split (docs/command-thread-plan.md section C)

bool Deko3dCommandProcessor::SupportsRecordThread() const {
  return true;
}

gr::Shader* Deko3dCommandProcessor::IdentifyShaderOnDecoder(gr::xenos::ShaderType shader_type, uint32_t guest_address,
                                                            const uint32_t* host_address, uint32_t dword_count) {
  gr::Shader* shader = IdentificarShader(shader_type, guest_address, host_address, dword_count);
  if (capturando_) {
    if (!shader) {
      captura_.limpia = false;
    } else if (shader_type == gr::xenos::ShaderType::kVertex) {
      captura_.carga_vs = true;
      captura_.vs = shader;
    } else {
      captura_.carga_ps = true;
      captura_.ps = shader;
    }
  }
  return shader;
}

bool Deko3dCommandProcessor::GetVertexShaderPatchOffsets(gr::Shader* shader, uint32_t dword_count,
                                                         uint16_t* out_offsets,
                                                         uint32_t max_offsets,
                                                         uint32_t* out_count) const {
  const auto* s = static_cast<const ShaderDk*>(shader);
  if (!s || !s->entrada || s->entrada->elementos.size() > max_offsets) {
    return false;
  }
  uint32_t n = 0;
  for (const fh1::nativo::ElementoVertice& el : s->entrada->elementos) {
    const uint32_t off = uint32_t(el.instruccion) * 3u;
    if (off + 2u >= dword_count || off > 0xFFFFu) {
      return false;
    }
    out_offsets[n++] = uint16_t(off);
  }
  *out_count = n;
  return true;
}

void Deko3dCommandProcessor::OnIdentifiedShaderLoaded(gr::xenos::ShaderType shader_type, gr::Shader* shader) {
  (void)shader;
  if (shader_type == gr::xenos::ShaderType::kVertex) {
    ++generacion_vs_;  // as LoadShader: every VS load
  }
}

void Deko3dCommandProcessor::OnDecoderRegisterWrite(uint32_t start_index, uint32_t num_registers) {
  if (record_split() && capturando_) {
    MarcarEscritosCaptura(start_index, num_registers);
  }
}

void Deko3dCommandProcessor::OnDecoderDrawRecorded() {
  if (record_split() && capturando_) {
    if (captura_.limpia) ++cuentas_.rechazos_dibujo;
    captura_.limpia = false;
  }
}

void Deko3dCommandProcessor::OnDecoderInterrupt(uint32_t cpu_mask) {
  if (capturando_ && captura_.limpia) {
    captura_.interrupciones.push_back(cpu_mask);
  }
}

void Deko3dCommandProcessor::OnDecoderEventWriteZpd(uint32_t sample_count_addr) {
  if (capturando_ && captura_.limpia) {
    const bool desde_entrada =
        captura_.generaciones[gr::XE_GPU_REG_RB_SAMPLE_COUNT_ADDR] != captura_.generacion;
    captura_.zpds.push_back({sample_count_addr, desde_entrada});
  }
}

bool Deko3dCommandProcessor::SupportsRecorderOcclusionQueries() const {
  return destinos_ != nullptr && oclusion_activa_;
}

bool Deko3dCommandProcessor::IsLaterTileZpd() const {
  if (!DropsLaterTileDraws()) {
    return false;
  }
  const uint32_t* r = decode_regs().values;
  const int32_t ventana_y = int32_t(((r[kRegWindowOffset] >> 16) & 0x7FFF) << 17) >> 17;
  return ventana_y != 0 && PaseDeMosaico() != 0;
}

void Deko3dCommandProcessor::ExecuteEventWriteZpd(uint32_t sample_count_addr, bool later_tile) {
  auto* s = memory_->TranslatePhysical<gr::xenos::xe_gpu_depth_sample_counts*>(sample_count_addr);
  if (!s) {
    return;
  }
  auto escribir_invitado = [s](uint32_t muestras) {
    s->Total_A = muestras;
    s->Total_B = 0;
    s->ZFail_A = 0;
    s->ZFail_B = 0;
    s->StencilFail_A = 0;
    s->StencilFail_B = 0;
    std::atomic_thread_fence(std::memory_order_release);
    // ZPass_A (+16) and ZPass_B (+20) are 8-byte aligned on 32-byte Xenos sample_count_addr slots:
    // publish both words atomically so a guest polling GetData() never observes a transient 0 before
    // the count is stored, and Tile 0's writes are visible before Tile 2 clears the 0xFFFFFEED sentinel.
    auto* zpass_pair = reinterpret_cast<uint64_t*>(&s->ZPass_A);
    if ((reinterpret_cast<uintptr_t>(zpass_pair) & 7u) == 0u) {
      __atomic_store_n(zpass_pair, uint64_t(muestras), __ATOMIC_RELEASE);
    } else {
      s->ZPass_A = muestras;
      s->ZPass_B = 0;
    }
  };
  const auto accion = fh1::nativo::ClasificarZpd(sample_count_addr, later_tile);
  if (!destinos_ || accion == fh1::nativo::AccionZpd::kMosaicoPosterior) {
    escribir_invitado(0);
    return;
  }
  const uint32_t base = fh1::nativo::BaseSlotZpd(sample_count_addr);
  if (accion == fh1::nativo::AccionZpd::kInicio) {
    escribir_invitado(0);
    destinos_->EmpezarOclusion(base);
  } else {
    uint64_t muestras = 0;
    uint32_t valor = 0;
    if (destinos_->TerminarOclusion(base, muestras)) {
      valor = muestras > UINT32_MAX ? UINT32_MAX : uint32_t(muestras);
    }
    escribir_invitado(valor);
  }
}

// ---- Shaders

gr::Shader* Deko3dCommandProcessor::LoadShader(gr::xenos::ShaderType shader_type, uint32_t guest_address,
                                               const uint32_t* host_address, uint32_t dword_count) {
  Fase("shader load");
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  const bool vertices = shader_type == gr::xenos::ShaderType::kVertex;
  if (vertices) {
    ++generacion_vs_;  // every VS load: D3D patches the microcode (fh1_nativo_peticion.h)
  }
  if (CapturandoEnHilo()) {
    (vertices ? captura_.carga_vs : captura_.carga_ps) = true;
  }
  return IdentificarShader(shader_type, guest_address, host_address, dword_count);
}

namespace {

inline bool IgualesDwords(const uint32_t* a, const uint32_t* b, uint32_t n) {
  uint32_t i = 0;
#if defined(__aarch64__)
  if (n >= 4) {
    uint32x4_t diff0 = vdupq_n_u32(0);
    uint32x4_t diff1 = vdupq_n_u32(0);
    for (; i + 16 <= n; i += 16) {
      if (i + 32 < n) {
        __builtin_prefetch(a + i + 32);
        __builtin_prefetch(b + i + 32);
      }
      const uint32x4_t d0 = veorq_u32(vld1q_u32(a + i), vld1q_u32(b + i));
      const uint32x4_t d1 = veorq_u32(vld1q_u32(a + i + 4), vld1q_u32(b + i + 4));
      const uint32x4_t d2 = veorq_u32(vld1q_u32(a + i + 8), vld1q_u32(b + i + 8));
      const uint32x4_t d3 = veorq_u32(vld1q_u32(a + i + 12), vld1q_u32(b + i + 12));
      diff0 = vorrq_u32(diff0, vorrq_u32(d0, d1));
      diff1 = vorrq_u32(diff1, vorrq_u32(d2, d3));
    }
    if (i + 8 <= n) {
      diff0 = vorrq_u32(diff0, veorq_u32(vld1q_u32(a + i), vld1q_u32(b + i)));
      diff1 = vorrq_u32(diff1, veorq_u32(vld1q_u32(a + i + 4), vld1q_u32(b + i + 4)));
      i += 8;
    }
    if (i + 4 <= n) {
      diff0 = vorrq_u32(diff0, veorq_u32(vld1q_u32(a + i), vld1q_u32(b + i)));
      i += 4;
    }
    const uint64x2_t d64 = vreinterpretq_u64_u32(vorrq_u32(diff0, diff1));
    if ((vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1)) != 0) {
      return false;
    }
  }
#endif
  uint32_t tail = 0;
  for (; i < n; ++i) {
    tail |= a[i] ^ b[i];
  }
  return tail == 0;
}

inline bool IgualesDwordsSwap(const uint32_t* le, const uint32_t* be, uint32_t n) {
  uint32_t i = 0;
#if defined(__aarch64__)
  if (n >= 4) {
    uint32x4_t diff0 = vdupq_n_u32(0);
    uint32x4_t diff1 = vdupq_n_u32(0);
    for (; i + 16 <= n; i += 16) {
      if (i + 32 < n) {
        __builtin_prefetch(le + i + 32);
        __builtin_prefetch(be + i + 32);
      }
      const uint32x4_t b0 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i))));
      const uint32x4_t b1 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i + 4))));
      const uint32x4_t b2 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i + 8))));
      const uint32x4_t b3 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i + 12))));
      diff0 = vorrq_u32(diff0, vorrq_u32(veorq_u32(vld1q_u32(le + i), b0), veorq_u32(vld1q_u32(le + i + 4), b1)));
      diff1 = vorrq_u32(diff1, vorrq_u32(veorq_u32(vld1q_u32(le + i + 8), b2), veorq_u32(vld1q_u32(le + i + 12), b3)));
    }
    if (i + 8 <= n) {
      const uint32x4_t b0 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i))));
      const uint32x4_t b1 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i + 4))));
      diff0 = vorrq_u32(diff0, veorq_u32(vld1q_u32(le + i), b0));
      diff1 = vorrq_u32(diff1, veorq_u32(vld1q_u32(le + i + 4), b1));
      i += 8;
    }
    if (i + 4 <= n) {
      const uint32x4_t b0 = vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(be + i))));
      diff0 = vorrq_u32(diff0, veorq_u32(vld1q_u32(le + i), b0));
      i += 4;
    }
    const uint64x2_t d64 = vreinterpretq_u64_u32(vorrq_u32(diff0, diff1));
    if ((vgetq_lane_u64(d64, 0) | vgetq_lane_u64(d64, 1)) != 0) {
      return false;
    }
  }
#endif
  uint32_t tail = 0;
  for (; i < n; ++i) {
    tail |= le[i] ^ __builtin_bswap32(be[i]);
  }
  return tail == 0;
}

inline uint32_t PrimerDiferenteDword(const uint32_t* a, const uint32_t* b, uint32_t n) {
  uint32_t i = 0;
#if defined(__aarch64__)
  for (; i + 16 <= n; i += 16) {
    const uint32x4_t c0 = vceqq_u32(vld1q_u32(a + i), vld1q_u32(b + i));
    const uint32x4_t c1 = vceqq_u32(vld1q_u32(a + i + 4), vld1q_u32(b + i + 4));
    const uint32x4_t c2 = vceqq_u32(vld1q_u32(a + i + 8), vld1q_u32(b + i + 8));
    const uint32x4_t c3 = vceqq_u32(vld1q_u32(a + i + 12), vld1q_u32(b + i + 12));
    if (vminvq_u32(vandq_u32(vandq_u32(c0, c1), vandq_u32(c2, c3))) == 0) {
      break;
    }
  }
  for (; i + 4 <= n; i += 4) {
    if (vminvq_u32(vceqq_u32(vld1q_u32(a + i), vld1q_u32(b + i))) == 0) {
      break;
    }
  }
#endif
  for (; i < n; ++i) {
    if (a[i] != b[i]) {
      return i;
    }
  }
  return n;
}

// 4-lane 128-bit hardware CRC32C fingerprint over big-endian shader microcode in L1-hot host_address.
// Zero ucode_dwords() reads, zero byte-swap; 4 independent CRC chains hide pipeline latency on Cortex-A57.
inline void HuellaCrc128Shader(const uint32_t* p, uint32_t n, uint64_t& out0, uint64_t& out1) {
#if defined(__ARM_FEATURE_CRC32)
  uint32_t c0 = 0x13198A2Eu ^ n;
  uint32_t c1 = 0x03707344u ^ (n * 0x9E3779B1u);
  uint32_t c2 = 0xA4093822u;
  uint32_t c3 = 0x299F31D0u;
  uint32_t i = 0;
  for (; i + 16 <= n; i += 16) {
    if (i + 48 <= n) {
      __builtin_prefetch(p + i + 32);
    }
    uint64_t w0, w1, w2, w3, w4, w5, w6, w7;
    std::memcpy(&w0, p + i, 8);
    std::memcpy(&w1, p + i + 2, 8);
    std::memcpy(&w2, p + i + 4, 8);
    std::memcpy(&w3, p + i + 6, 8);
    c0 = __crc32cd(c0, w0);
    c1 = __crc32cd(c1, w1);
    c2 = __crc32cd(c2, w2);
    c3 = __crc32cd(c3, w3);
    std::memcpy(&w4, p + i + 8, 8);
    std::memcpy(&w5, p + i + 10, 8);
    std::memcpy(&w6, p + i + 12, 8);
    std::memcpy(&w7, p + i + 14, 8);
    c0 = __crc32cd(c0, w4);
    c1 = __crc32cd(c1, w5);
    c2 = __crc32cd(c2, w6);
    c3 = __crc32cd(c3, w7);
  }
  if (i + 8 <= n) {
    uint64_t w0, w1, w2, w3;
    std::memcpy(&w0, p + i, 8);
    std::memcpy(&w1, p + i + 2, 8);
    std::memcpy(&w2, p + i + 4, 8);
    std::memcpy(&w3, p + i + 6, 8);
    c0 = __crc32cd(c0, w0);
    c1 = __crc32cd(c1, w1);
    c2 = __crc32cd(c2, w2);
    c3 = __crc32cd(c3, w3);
    i += 8;
  }
  if (i + 4 <= n) {
    uint64_t w0, w1;
    std::memcpy(&w0, p + i, 8);
    std::memcpy(&w1, p + i + 2, 8);
    c0 = __crc32cd(c0, w0);
    c1 = __crc32cd(c1, w1);
    i += 4;
  }
  if (i + 2 <= n) {
    uint64_t w0;
    std::memcpy(&w0, p + i, 8);
    c2 = __crc32cd(c2, w0);
    i += 2;
  }
  if (i < n) {
    c3 = __crc32cw(c3, p[i]);
  }
  out0 = uint64_t(c0) | (uint64_t(c1) << 32);
  out1 = uint64_t(c2) | (uint64_t(c3) << 32);
#else
  const XXH128_hash_t h = XXH3_128bits(p, size_t(n) * sizeof(uint32_t));
  out0 = h.low64;
  out1 = h.high64;
#endif
}

}  // namespace

// The shader of a load, from its microcode as it is now. With gpu_record_thread this runs on the decoder and nothing
// else touches what it uses (ultimos_cargados_, cache_cargados_, shaders_, cargas_, the library's lookup): the
// recorder only reads the ShaderDk it returns, which never changes once made.
[[gnu::hot]] Deko3dCommandProcessor::ShaderDk* Deko3dCommandProcessor::IdentificarShader(
    gr::xenos::ShaderType shader_type, uint32_t guest_address, const uint32_t* host_address, uint32_t dword_count) {
  const bool vertices = shader_type == gr::xenos::ShaderType::kVertex;
  const bool es_inline = guest_address == 0u;
  const uint32_t dwords_tipo = (dword_count << 1) | (vertices ? 1u : 0u);
  const int32_t por_bytes = cargas_por_bytes_;
  Sumar(cargas_.cargas);
  const size_t bytes = size_t(dword_count) * 4;

  // Address-based cache is skipped completely for inline (IM_LOAD_IMMEDIATE, guest_address == 0) loads so they
  // go straight into the 2048-entry 2-way HW-CRC32C content cache without touching ultimos_cargados_.
  uint64_t direccion = 0;
  uint64_t hash_direccion = 0;
  uint64_t ordinal = 0;
  UltimoCargado* encontrado = nullptr;
  if (!es_inline) {
    direccion = (uint64_t(guest_address) << 32) | uint64_t(dwords_tipo);
    ordinal = ++cargas_visto_;
    hash_direccion = decltype(cache_cargados_)::HashDe(direccion);
    encontrado = cache_cargados_.Buscar(direccion, hash_direccion);
    if (!encontrado) {
      if (const auto it = ultimos_cargados_.find(direccion); it != ultimos_cargados_.end()) {
        encontrado = &it->second;
        cache_cargados_.Poner(direccion, hash_direccion, encontrado);
      }
    }
  }
  if (encontrado) {
    UltimoCargado& ultimo = *encontrado;
    ultimo.visto = ordinal;
    if (por_bytes >= 1) {
      UltimoCargado::Version& ultima = ultimo.versiones[0];
      const uint32_t sonda = ultimo.parche_off;
      const bool tiene_sonda = vertices && sonda < dword_count;
      const uint32_t valor_sonda = tiene_sonda ? host_address[sonda] : 0;
      if (ultima.shader && ultima.crudo.size() == dword_count) {
        // A pixel shader by a sample of its words (it loads unpatched: the same address holds the same program until
        // the game puts another one there, which changes the sample).
        if (!vertices && por_bytes >= 2 && cargas_muestreo_local_) {
          const uint32_t* a = ultima.crudo.data();
          const uint32_t n = dword_count;
          const uint32_t borde = std::min<uint32_t>(n, 8);
          bool igual = IgualesDwords(a, host_address, borde) &&
                       (n <= 8 || IgualesDwords(a + n - borde, host_address + n - borde, borde));
          if (igual && n > 16) {
            ultimo.fase = (ultimo.fase + 1) & 7;
            for (uint32_t i = ultimo.fase ? ultimo.fase * 8 : 64; igual && i < n - 8; i += 64) {
              const uint32_t m = std::min<uint32_t>(8, n - i);
              igual = IgualesDwords(a + i, host_address + i, m);
            }
          }
          if (igual && !guardia_cargas_completa_) [[unlikely]] {
            const uint64_t g = cargas_.guardia.load(std::memory_order_relaxed);
            if (g < kMuestrasCargaGuardia) {
              cargas_.guardia.store(g + 1, std::memory_order_relaxed);
              if (!IgualesDwords(a, host_address, n)) {
                cargas_muestreo_local_ = false;
                cargas_muestreo_.store(false, std::memory_order_relaxed);
                igual = false;
                REXLOG_WARN("[fh1-dk] shader loads: the SAMPLE of the pixel shader at {:08X} ({} dwords) missed a "
                            "difference the whole compare saw, after {} sampled compares: sampling is turned OFF",
                            guest_address, dword_count, g + 1);
              }
            } else {
              guardia_cargas_completa_ = true;
            }
          }
          if (igual) {
            Sumar(cargas_.por_muestra);
            return ultima.shader;
          }
        } else if (vertices && por_bytes >= 2 && cargas_muestreo_vs_local_ && ultima.shader->entrada) {
          // Vertex shader sampled compare: verifies parche_off, EVERY vfetch instruction word from
          // entrada->elementos (100% exact against D3D9 vertex-fetch patching), head/tail 16 dwords,
          // and a rotating 16-dword slice. Guarded by 20,000 full compares that auto-disable on any miss.
          const uint32_t* a = ultima.crudo.data();
          const uint32_t n = dword_count;
          bool igual = (!tiene_sonda || a[sonda] == valor_sonda);
          if (igual) {
            for (const fh1::nativo::ElementoVertice& el : ultima.shader->entrada->elementos) {
              const uint32_t p = uint32_t(el.instruccion) * 3u;
              if (p + 2u < n &&
                  (a[p] != host_address[p] || a[p + 1u] != host_address[p + 1u] ||
                   a[p + 2u] != host_address[p + 2u])) {
                igual = false;
                break;
              }
            }
          }
          if (igual) {
            const uint32_t borde = std::min<uint32_t>(n, 8);
            igual = IgualesDwords(a, host_address, borde) &&
                    (n <= 8 || IgualesDwords(a + n - borde, host_address + n - borde, borde));
            if (igual && n > 16) {
              ultimo.fase = (ultimo.fase + 1) & 7;
              for (uint32_t i = ultimo.fase ? ultimo.fase * 8 : 64; igual && i < n - 8; i += 64) {
                const uint32_t m = std::min<uint32_t>(8, n - i);
                igual = IgualesDwords(a + i, host_address + i, m);
              }
            }
          }
          if (igual && !guardia_cargas_vs_completa_) [[unlikely]] {
            const uint64_t g = cargas_.guardia_vs.load(std::memory_order_relaxed);
            if (g < kMuestrasCargaGuardia) {
              cargas_.guardia_vs.store(g + 1, std::memory_order_relaxed);
              if (!IgualesDwords(a, host_address, n)) {
                cargas_muestreo_vs_local_ = false;
                cargas_muestreo_vs_.store(false, std::memory_order_relaxed);
                igual = false;
                REXLOG_WARN("[fh1-dk] shader loads: the SAMPLE of the vertex shader at {:08X} ({} dwords) missed a "
                            "difference the whole compare saw, after {} sampled compares: VS sampling is turned OFF",
                            guest_address, dword_count, g + 1);
              }
            } else {
              guardia_cargas_vs_completa_ = true;
            }
          }
          if (igual) {
            Sumar(cargas_.por_muestra_vs);
            return ultima.shader;
          }
        } else if ((!tiene_sonda || ultima.crudo[sonda] == valor_sonda) &&
                   IgualesDwords(ultima.crudo.data(), host_address, dword_count)) {
          Sumar(cargas_.por_bytes);
          return ultima.shader;
        }
      }
      // A vertex shader's earlier version at this address (D3D alternating its patches): moved to the front.
      for (size_t v = 1; vertices && v < kVersionesVs; ++v) {
        UltimoCargado::Version& version = ultimo.versiones[v];
        if (version.shader && version.crudo.size() == dword_count &&
            (!tiene_sonda || version.crudo[sonda] == valor_sonda) &&
            IgualesDwords(version.crudo.data(), host_address, dword_count)) {
          std::rotate(ultimo.versiones.begin(), ultimo.versiones.begin() + std::ptrdiff_t(v),
                      ultimo.versiones.begin() + std::ptrdiff_t(v) + 1);
          Sumar(cargas_.por_version);
          return ultimo.versiones[0].shader;
        }
      }
    }
  }
  // 2048-entry 2-way 128-bit HW-CRC32C content cache: catches all repeated inline (IM_LOAD_IMMEDIATE) shaders
  // and address-table misses/overflows reading only L1-hot host_address (no ucode_dwords reads, no XXH3).
  uint64_t crc0 = 0, crc1 = 0;
  ContenidoShaderSet* contenido_set = nullptr;
  ShaderDk* shader_ptr = nullptr;
  if (dword_count > 0) {
    HuellaCrc128Shader(host_address, dword_count, crc0, crc1);
    const size_t idx_c = size_t(((crc0 ^ crc1 ^ (uint64_t(dwords_tipo) * 0x9E3779B97F4A7C15ull)) *
                                 0xBF58476D1CE4E5B9ull) >> 54) &
                         (cache_shaders_contenido_.size() - 1);
    contenido_set = &cache_shaders_contenido_[idx_c];
    for (uint32_t via = 0; via < 2; ++via) {
      ContenidoShaderEntry& e = contenido_set->vias[via];
      if (e.shader && e.crc0 == crc0 && e.crc1 == crc1 && e.dwords_tipo == dwords_tipo) {
        ShaderDk* const hit = e.shader;
        if (via == 1) {
          std::swap(contenido_set->vias[0], contenido_set->vias[1]);
        }
        Sumar(cargas_.por_bytes);
        if (es_inline) {
          return hit;
        }
        shader_ptr = hit;
        break;
      }
    }
  }
  if (!shader_ptr) {
    Sumar(cargas_.con_huella);
    // The guest's microcode (big-endian), hashed as stored, with the type: the same bytes load thousands of times.
    const uint64_t hash = XXH3_64bits(host_address, bytes) ^ (vertices ? 0 : 0x9E3779B97F4A7C15ull);
    const uint64_t hash_key_h = decltype(cache_shaders_hash_)::HashDe(hash);
    shader_ptr = cache_shaders_hash_.Buscar(hash, hash_key_h);
    if (!shader_ptr) {
      auto it = shaders_.find(hash);
      if (it == shaders_.end()) {
        auto shader = std::make_unique<ShaderDk>(shader_type, hash, host_address, dword_count, nullptr);
        if (biblioteca_) {
          shader->entrada = biblioteca_->Identificar(
              vertices, std::span<const uint32_t>(shader->ucode_dwords(), shader->ucode_dword_count()));
          shader->tiene_literales = shader->entrada && !shader->entrada->literales.empty();
        }
        ++cuentas_.shaders;
        if (!shader->entrada) {
          ++cuentas_.shaders_sin_identificar;
        }
        it = shaders_.emplace(hash, std::move(shader)).first;
      }
      shader_ptr = it->second.get();
      cache_shaders_hash_.Poner(hash, hash_key_h, shader_ptr);
    }
    if (contenido_set) {
      contenido_set->vias[1] = contenido_set->vias[0];
      contenido_set->vias[0] = {crc0, crc1, dwords_tipo, 0u, shader_ptr};
    }
    if (es_inline) {
      return shader_ptr;
    }
  }
  // Only promote an address into ultimos_cargados_ on its second sighting so one-off primary-ring IM_LOAD_IMMEDIATE
  // addresses never allocate microcode copies or trigger map wipes.
  if (!encontrado) {
    uint64_t& filtro = vistos_shader_[hash_direccion & (vistos_shader_.size() - 1)];
    if (filtro != direccion) {
      filtro = direccion;
      return shader_ptr;
    }
    // Cap the map with age-based selective eviction instead of clearing all hot entries.
    if (ultimos_cargados_.size() >= 4096) {
      const uint64_t limite_visto = ordinal > 16384 ? ordinal - 16384 : 0;
      for (auto uit = ultimos_cargados_.begin(); uit != ultimos_cargados_.end();) {
        if (uit->second.visto < limite_visto) {
          uit = ultimos_cargados_.erase(uit);
        } else {
          ++uit;
        }
      }
      if (ultimos_cargados_.size() >= 4096) {
        ultimos_cargados_.clear();
      }
      cache_cargados_.Vaciar();
    }
    encontrado = &ultimos_cargados_[direccion];
    cache_cargados_.Poner(direccion, hash_direccion, encontrado);
  }
  UltimoCargado& ultimo = *encontrado;
  ultimo.visto = ordinal;
  // The newest version first; a pixel shader keeps only it, a vertex shader its last kVersionesVs.
  if (vertices) {
    if (ultimo.versiones[0].shader && ultimo.versiones[0].crudo.size() == dword_count) {
      const uint32_t diff = PrimerDiferenteDword(ultimo.versiones[0].crudo.data(), host_address, dword_count);
      if (diff < dword_count) {
        ultimo.parche_off = diff;
      }
    }
    std::rotate(ultimo.versiones.begin(), ultimo.versiones.end() - 1, ultimo.versiones.end());
  }
  ultimo.versiones[0].crudo.assign(host_address, host_address + dword_count);
  ultimo.versiones[0].shader = shader_ptr;
  return shader_ptr;
}

// ---- Later-tile buffers replaced by their effect (fh1_saltar_buffers_mosaico, fh1_dk_graphics.h)

namespace {
// The memory coherency registers: below 0x2000, but storing them has no effect beyond the dirty bit of the status,
// which the next WAIT_REG_MEM on it clears (CommandProcessor::MakeCoherent only zeroes it): their end values are the
// effect of a buffer's coherency request and wait.
bool RegistroDeCoherencia(uint32_t r) {
  return r == gr::XE_GPU_REG_COHER_BASE_HOST || r == gr::XE_GPU_REG_COHER_SIZE_HOST ||
         r == gr::XE_GPU_REG_COHER_STATUS_HOST;
}
bool RegistroDeRasguno(uint32_t r) { return r >= gr::XE_GPU_REG_SCRATCH_REG0 && r <= gr::XE_GPU_REG_SCRATCH_REG7; }
}  // namespace

void Deko3dCommandProcessor::MarcarEscritosCaptura(uint32_t primero, uint32_t cuantos) {
  if (!captura_.limpia) {
    return;
  }
  // Below 0x2000 only the registers whose store has no effect beyond their value: the coherency registers, WAIT_UNTIL
  // (CommandProcessor::WriteRegister only stores it) and the scratch registers while SCRATCH_UMSK keeps them from
  // being written back to memory (FH1 writes SCRATCH_REG6 2-4 times a draw, never written back: the replay checks
  // the mask again, BufferMosaico::rasgunos).
  bool sin_efecto = primero < 0x2000;
  const bool rasgunos = mosaico_rasgunos_;
  const uint32_t* reg_vals = decode_regs().values;
  for (uint32_t i = primero; sin_efecto && i < primero + cuantos; ++i) {
    if (RegistroDeCoherencia(i)) continue;
    if (!rasgunos) {
      sin_efecto = false;
    } else if (i == gr::XE_GPU_REG_WAIT_UNTIL || i == gr::XE_GPU_REG_RB_BC_CONTROL) {
      continue;
    } else if (RegistroDeRasguno(i)) {
      const uint32_t bit = 1u << (i - gr::XE_GPU_REG_SCRATCH_REG0);
      sin_efecto = !(reg_vals[gr::XE_GPU_REG_SCRATCH_UMSK] & bit);
      captura_.rasgunos |= bit;
    } else {
      sin_efecto = false;
    }
  }
  if ((primero < 0x2000 && !sin_efecto) || uint64_t(primero) + cuantos > gr::RegisterFile::kRegisterCount) {
    if (captura_.limpia) {
      ++cuentas_.rechazos_registro;
      if (primero < 0x2000) ++cuentas_.rechazos_por_registro[primero];
    }
    captura_.limpia = false;  // side-effect registers, or past the register file
    return;
  }
  uint32_t* generaciones = captura_.generaciones.data();
  for (uint32_t i = primero; i < primero + cuantos; ++i) {
    if (generaciones[i] != captura_.generacion) {
      generaciones[i] = captura_.generacion;
      captura_.escritos.push_back(i);
    }
  }
}

bool Deko3dCommandProcessor::EscanearBufferMosaico(uint32_t ptr, uint32_t length) {
  const uint32_t* p = memory_->TranslatePhysical<const uint32_t*>(ptr);
  uint32_t i = 0;
  while (i < length) {
    const uint32_t paquete = rex::byte_swap(p[i]);
    const uint32_t tipo = paquete >> 30;
    if (paquete == 0 || tipo == 2) {
      ++i;
      continue;
    }
    if (tipo == 1) {
      i += 3;
      continue;
    }
    const uint32_t n = ((paquete >> 16) & 0x3FFF) + 1;
    if (tipo == 3) {
      if (paquete & 1) {
        captura_.predicado = true;  // its effect depends on the bins it is entered with
      }
      const uint32_t* cuerpo = p + i + 1;
      switch ((paquete >> 8) & 0x7F) {
        case gr::xenos::PM4_NOP:
        case gr::xenos::PM4_INDIRECT_BUFFER:      // decoded through this override: noted and scanned there
        case gr::xenos::PM4_INDIRECT_BUFFER_PFD:
        case gr::xenos::PM4_DRAW_INDX:            // dropped in a later tile, or the capture is refused
        case gr::xenos::PM4_DRAW_INDX_2:
        case gr::xenos::PM4_SET_CONSTANT:
        case gr::xenos::PM4_SET_CONSTANT2:
        case gr::xenos::PM4_SET_SHADER_CONSTANTS:
          break;
        case gr::xenos::PM4_SET_BIN_MASK:
        case gr::xenos::PM4_SET_BIN_MASK_LO:
        case gr::xenos::PM4_SET_BIN_MASK_HI:
        case gr::xenos::PM4_SET_BIN_SELECT:
        case gr::xenos::PM4_SET_BIN_SELECT_LO:
        case gr::xenos::PM4_SET_BIN_SELECT_HI:
          captura_.cambia_bins = true;  // its end bins are its own: restored with the rest
          break;
        case gr::xenos::PM4_LOAD_ALU_CONSTANT:
          if (n < 3 || i + 3 >= length) return false;
          captura_.fuentes_alu.emplace_back(rex::byte_swap(cuerpo[0]) & 0x3FFFFFFF,
                                            (rex::byte_swap(cuerpo[2]) & 0xFFF) * 4);
          break;
        case gr::xenos::PM4_IM_LOAD: {
          if (n < 2 || i + 2 >= length) return false;
          const uint32_t tipo_direccion = rex::byte_swap(cuerpo[0]);
          captura_.fuentes_shader.emplace_back(tipo_direccion & ~3u, (rex::byte_swap(cuerpo[1]) & 0xFFFF) * 4);
          break;
        }
        case gr::xenos::PM4_INVALIDATE_STATE:  // no effect here
        case gr::xenos::PM4_EVENT_WRITE:       // VGT_EVENT_INITIATOR, captured as a register write
          break;
        case gr::xenos::PM4_EVENT_WRITE_EXT:   // the same, and fixed screen extents (12 bytes) written to memory
          if (n < 2 || i + 2 >= length) return false;
          captura_.escrituras.emplace_back(rex::byte_swap(cuerpo[1]) & ~3u & 0x1FFFFFFFu, 12);
          break;
        case gr::xenos::PM4_EVENT_WRITE_ZPD:   // occlusion query: executed ones captured via OnDecoderEventWriteZpd
          if (n != 1 || i + 1 >= length) return false;
          break;
        case gr::xenos::PM4_INTERRUPT:         // CPU interrupt: executed ones captured via OnDecoderInterrupt
          if (n < 1 || i + 1 >= length) return false;
          break;
        case gr::xenos::PM4_WAIT_REG_MEM: {  // no effect: its condition is checked when the buffer is replaced
          if (n < 5 || i + 5 >= length) return false;
          const uint32_t info = rex::byte_swap(cuerpo[0]), direccion = rex::byte_swap(cuerpo[1]);
          const bool memoria = (info & 0x10) != 0;
          if (!memoria && direccion == gr::XE_GPU_REG_COHER_STATUS_HOST) {
            break;  // a coherency wait: its effect is the COHER registers' end values (RegistroDeCoherencia)
          }
          captura_.esperas.push_back({memoria, direccion, rex::byte_swap(cuerpo[2]), rex::byte_swap(cuerpo[3]),
                                      info & 0x7});
          break;
        }
        case gr::xenos::PM4_IM_LOAD_IMMEDIATE:  // the microcode is in the buffer's own bytes
          if (n < 1 || i + 1 >= length) return false;
          break;
        default:
          ++cuentas_.rechazos_paquete;
          ++cuentas_.rechazos_por_opcode[(paquete >> 8) & 0x7F];
          return false;  // events, waits, memory writes, swaps, unsupported packets
      }
    }
    i += 1 + n;
  }
  return true;
}

bool Deko3dCommandProcessor::EsperaCumplida(const EsperaMosaico& e) {
  uint32_t valor;
  if (e.memoria) {
    valor = *memory_->TranslatePhysical<const uint32_t*>(e.direccion & ~3u);
    valor = gr::xenos::GpuSwap(valor, static_cast<gr::xenos::Endian>(e.direccion & 3));
  } else {
    valor = decode_regs().values[e.direccion];
  }
  valor &= e.mascara;
  switch (e.funcion) {  // CommandProcessor::ExecutePacketType3_WAIT_REG_MEM's
    case 1: return valor < e.referencia;
    case 2: return valor <= e.referencia;
    case 3: return valor == e.referencia;
    case 4: return valor != e.referencia;
    case 5: return valor >= e.referencia;
    case 6: return valor > e.referencia;
    case 7: return true;
    default: return false;  // 0: never
  }
}

namespace {

constexpr uint32_t kLineaMosaico = 64;
constexpr uint32_t kGuardiaMosaicoChequeos = 2000;

inline uint64_t PlegarMosaico(uint64_t h, uint64_t v) {
  h ^= v;
  h *= 0x9E3779B97F4A7C15ull;
  return h ^ (h >> 29);
}

inline uint64_t HuellaLineaMosaico(const uint8_t* datos, size_t bytes, uint32_t i) {
  const size_t inicio = size_t(i) * kLineaMosaico;
  const uint32_t n = uint32_t(std::min<size_t>(kLineaMosaico, bytes - inicio));
#if defined(__ARM_FEATURE_CRC32)
  const uint8_t* p = datos + inicio;
  uint32_t a = ~0u, b = 0x6A09E667u ^ n;
  if (n == kLineaMosaico) [[likely]] {
    uint64_t v0, v1, v2, v3, v4, v5, v6, v7;
    std::memcpy(&v0, p + 0, 8);
    std::memcpy(&v1, p + 8, 8);
    std::memcpy(&v2, p + 16, 8);
    std::memcpy(&v3, p + 24, 8);
    a = __crc32cd(a, v0);
    b = __crc32cd(b, v1);
    a = __crc32cd(a, v2);
    b = __crc32cd(b, v3);
    std::memcpy(&v4, p + 32, 8);
    std::memcpy(&v5, p + 40, 8);
    std::memcpy(&v6, p + 48, 8);
    std::memcpy(&v7, p + 56, 8);
    a = __crc32cd(a, v4);
    b = __crc32cd(b, v5);
    a = __crc32cd(a, v6);
    b = __crc32cd(b, v7);
    return (uint64_t(a) << 32) | b;
  }
  uint32_t k = 0;
  for (; k + 16 <= n; k += 16) {
    uint64_t v0, v1;
    std::memcpy(&v0, p + k, 8);
    std::memcpy(&v1, p + k + 8, 8);
    a = __crc32cd(a, v0);
    b = __crc32cd(b, v1);
  }
  for (; k + 8 <= n; k += 8) {
    uint64_t v0;
    std::memcpy(&v0, p + k, 8);
    a = __crc32cd(a, v0);
  }
  for (; k < n; ++k) {
    b = __crc32cb(b, p[k]);
  }
  return (uint64_t(a) << 32) | b;
#else
  return XXH3_64bits(datos + inicio, n);
#endif
}

inline void PlegarRangoCompleto(const uint8_t* datos, size_t bytes, uint64_t& completa,
                                uint64_t f[8], uint32_t& total_lineas) {
  const uint32_t lineas = uint32_t((bytes + kLineaMosaico - 1) / kLineaMosaico);
  total_lineas += lineas;
  if (lineas == 0) {
    return;
  }
  for (uint32_t i = 0; i < lineas; ++i) {
    if (i + 4 < lineas) {
      __builtin_prefetch(datos + size_t(i + 4) * kLineaMosaico);
    }
    const uint64_t lh = HuellaLineaMosaico(datos, bytes, i);
    completa = PlegarMosaico(completa, lh);
    if (lineas <= 8 || i == 0 || i == lineas - 1) {
      for (uint32_t p = 0; p < 8; ++p) {
        f[p] = PlegarMosaico(f[p], lh);
      }
    } else {
      f[i & 7u] = PlegarMosaico(f[i & 7u], lh);
    }
  }
}

inline uint64_t PlegarRangoSoloCompleto(uint64_t completa, const uint8_t* datos, size_t bytes) {
  const uint32_t lineas = uint32_t((bytes + kLineaMosaico - 1) / kLineaMosaico);
  for (uint32_t i = 0; i < lineas; ++i) {
    if (i + 4 < lineas) {
      __builtin_prefetch(datos + size_t(i + 4) * kLineaMosaico);
    }
    completa = PlegarMosaico(completa, HuellaLineaMosaico(datos, bytes, i));
  }
  return completa;
}

inline uint64_t PlegarRangoFase(uint64_t h, const uint8_t* datos, size_t bytes, uint32_t fase) {
  const uint32_t lineas = uint32_t((bytes + kLineaMosaico - 1) / kLineaMosaico);
  if (lineas == 0) {
    return h;
  }
  if (lineas <= 8) {
    for (uint32_t i = 0; i < lineas; ++i) {
      h = PlegarMosaico(h, HuellaLineaMosaico(datos, bytes, i));
    }
    return h;
  }
  __builtin_prefetch(datos + size_t(lineas - 1) * kLineaMosaico);
  h = PlegarMosaico(h, HuellaLineaMosaico(datos, bytes, 0));
  const uint32_t primero = fase == 0 ? 8u : fase;
  for (uint32_t i = primero; i < lineas - 1; i += 8) {
    if (i + 32 < lineas - 1) {
      __builtin_prefetch(datos + size_t(i + 32) * kLineaMosaico);
    }
    h = PlegarMosaico(h, HuellaLineaMosaico(datos, bytes, i));
  }
  h = PlegarMosaico(h, HuellaLineaMosaico(datos, bytes, lineas - 1));
  return h;
}

}  // namespace

void Deko3dCommandProcessor::CalcularHuellasMosaico(uint32_t length, BufferMosaico& b) const {
  uint64_t completa = 0x243F6A8885A308D3ull;
  uint64_t f[BufferMosaico::kFasesMosaico];
  for (uint32_t p = 0; p < BufferMosaico::kFasesMosaico; ++p) {
    f[p] = 0x13198A2E03707344ull + p;
  }
  uint32_t total_lineas = 0;
  PlegarRangoCompleto(b.ptr_host, size_t(length) * 4, completa, f, total_lineas);
  for (const RangoMosaico& r : b.anidados) {
    PlegarRangoCompleto(r.host, size_t(r.tamano) * 4, completa, f, total_lineas);
  }
  for (const RangoMosaico& r : b.fuentes) {
    PlegarRangoCompleto(r.host, size_t(r.tamano), completa, f, total_lineas);
  }
  b.huella = completa;
  for (uint32_t p = 0; p < BufferMosaico::kFasesMosaico; ++p) {
    b.huellas_fase[p] = f[p];
  }
  // Only sample buffers > 4 KB (> 64 cache lines): small dynamic buffers (<= 4 KB, e.g. 271-992 dwords)
  // full-hash in ~100-350 ns via ARMv8 HW CRC32 and accounted for every sampling escape in console logs.
  constexpr uint32_t kMinLineasMuestreo = 64;
  b.muestreado = total_lineas > kMinLineasMuestreo;
  b.fase_siguiente = 0;
  b.chequeos = 0;
  b.estables = 0;
}

uint64_t Deko3dCommandProcessor::HuellaCompletaMosaico(uint32_t length, const BufferMosaico& b) const {
  uint64_t h = 0x243F6A8885A308D3ull;
  h = PlegarRangoSoloCompleto(h, b.ptr_host, size_t(length) * 4);
  for (const RangoMosaico& r : b.anidados) {
    h = PlegarRangoSoloCompleto(h, r.host, size_t(r.tamano) * 4);
  }
  for (const RangoMosaico& r : b.fuentes) {
    h = PlegarRangoSoloCompleto(h, r.host, size_t(r.tamano));
  }
  return h;
}

uint64_t Deko3dCommandProcessor::HuellaFaseMosaico(uint32_t length, const BufferMosaico& b, uint32_t fase) const {
  uint64_t h = 0x13198A2E03707344ull + fase;
  h = PlegarRangoFase(h, b.ptr_host, size_t(length) * 4, fase);
  for (const RangoMosaico& r : b.anidados) {
    h = PlegarRangoFase(h, r.host, size_t(r.tamano) * 4, fase);
  }
  for (const RangoMosaico& r : b.fuentes) {
    h = PlegarRangoFase(h, r.host, size_t(r.tamano), fase);
  }
  return h;
}

// gpu_skip_later_tiles (SDK): IssueDraw below drops a later tile's draws exactly then; not while a dump records them.
bool Deko3dCommandProcessor::DropsLaterTileDraws() const {
  return untile_tiling_ && alto_destilado_ > 0 && !volcado_;
}

void Deko3dCommandProcessor::ExecuteIndirectBuffer(uint32_t ptr, uint32_t length) {
  // Depth 0: a segment of the primary ring (Direct3D's own stream); 1 and deeper: the display lists it runs.
  // The outermost buffer entered in a later tile is timed, at any depth (the [fh1-dk] later-tile time line every 600
  // swaps); the buffers nested in it are inside its time.
  const int32_t pase_mosaico = untile_tiling_ ? PaseDeMosaico() : 0;
  struct Medida {
    Cuentas* c = nullptr;
    bool* flag = nullptr;
    uint64_t desde = 0;
    ~Medida() {
      if (c) {
        c->mosaico_ticks += armGetSystemTick() - desde;
        *flag = false;
      }
    }
  } medida;
  if (pase_mosaico > 0 && !midiendo_mosaico_) {
    midiendo_mosaico_ = true;
    medida.c = &cuentas_;
    medida.flag = &midiendo_mosaico_;
    medida.desde = armGetSystemTick();
    ++cuentas_.mosaico_buffers;
    cuentas_.mosaico_palabras += length;
  }
  if (capturando_) {  // a nested buffer of the one being captured
    captura_.anidados.emplace_back(ptr, length);
    if (!EscanearBufferMosaico(ptr, length)) {
      captura_.limpia = false;
    }
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    return;
  }
  const bool activo = saltar_buffers_mosaico_;
  // Depth 0 segments are rotating per-frame primary-ring slices containing resolves and ~640 nested
  // display lists: never capture them (setting capturando_ = true on Depth 0 disables CacheMosaico
  // for every nested Depth 1+ static display list and evicts static entries; veinte45 regression).
  if (pase_mosaico <= 0 || !activo || trace_ib_depth() == 0 || volcado_ || alto_destilado_ == 0) {
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    return;
  }
  // By address, size, select_all, and whether window_y != 0 (SkipMode depends on window_y != 0).
  // Fixed-size 4-way set-associative cache separates predicated entries by (bin_select_, bin_mask_) so Tile 1 and
  // Tile 2 coexist without ping-pong thrashing, and reuses evicted slots' vectors in place (no periodic clear() freeze).
  const bool ventana_y_nz = ((decode_regs().values[kRegWindowOffset] >> 16) & 0x7FFFu) != 0;
  const uint64_t clave = ((uint64_t(ptr) << 32) | length) ^ (uint64_t(untile_select_all_) << 63) ^
                         (uint64_t(ventana_y_nz) << 62);
  BufferMosaico& b = buffers_mosaico_.BuscarOAsignar(clave, bin_select_, bin_mask_);
  if (b.rechazos >= 4) {  // never replaceable so far: decoded without the capture's cost
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    return;
  }
  const int32_t modo_salto_actual = SkipModeFast();
  if (b.valido && b.predicado && (b.bin_select != bin_select_ || b.bin_mask != bin_mask_)) {
    ++cuentas_.rechazos_bins;
  } else if (b.valido && b.modo_salto == modo_salto_actual && ReemplazarBufferMosaico(ptr, length, b)) {
    ++cuentas_.buffers_saltados;
    cuentas_.palabras_saltadas += PalabrasBufferMosaico(length, b);
    return;
  }
  if (CapturarBufferMosaico(ptr, length, b)) {
    ++cuentas_.buffers_capturados;
  }
}

uint64_t Deko3dCommandProcessor::PalabrasBufferMosaico(uint32_t length, const BufferMosaico& b) {
  uint64_t palabras = length;
  for (const RangoMosaico& r : b.anidados) palabras += r.tamano;
  return palabras;
}

bool Deko3dCommandProcessor::ReemplazarBufferMosaico(uint32_t ptr, uint32_t length, BufferMosaico& b) {
  constexpr uint32_t kEstableMosaico = 16;
  constexpr uint32_t kMaxMosaicoEscapes = 256;
  constexpr size_t kMaxSinMuestreo = 4096;
  const uint32_t chequeo = ++b.chequeos;
  const bool puede_muestrear =
      mosaico_muestreo_activo_ && b.muestreado && !b.sin_muestreo && b.estables >= kEstableMosaico;
  if (!puede_muestrear) {
    if (HuellaCompletaMosaico(length, b) != b.huella) {
      b.sin_muestreo = true;
      ++cuentas_.rechazos_cambiado;
      return false;
    }
    if (b.estables < kEstableMosaico) {
      ++b.estables;
    }
  } else {
    const uint32_t fase = b.fase_siguiente;
    b.fase_siguiente = (fase + 1u) & (BufferMosaico::kFasesMosaico - 1u);
    const bool fase_igual = (HuellaFaseMosaico(length, b, fase) == b.huellas_fase[fase]);
    const bool comprobar_completa =
        (mosaico_guardia_chequeos_ < kGuardiaMosaicoChequeos) || ((chequeo & 63u) == 0u);
    if (comprobar_completa) {
      if (mosaico_guardia_chequeos_ < kGuardiaMosaicoChequeos) {
        ++mosaico_guardia_chequeos_;
      }
      if (!mosaico_sin_muestreo_.empty() && mosaico_sin_muestreo_.count(ptr) != 0) {
        b.sin_muestreo = true;
      }
      const bool completa_igual = (HuellaCompletaMosaico(length, b) == b.huella);
      if (!completa_igual) {
        b.sin_muestreo = true;
        if (mosaico_sin_muestreo_.size() < kMaxSinMuestreo) {
          mosaico_sin_muestreo_.insert(ptr);
        }
        if (fase_igual) {
          ++mosaico_muestreo_escapes_;
          if (mosaico_muestreo_escapes_ <= 8) {
            REXLOG_DEBUG("[fh1-dk] CacheMosaico sampling missed a change at {:08X} (len {}, escape {}); "
                         "always full-hashing that address from now on",
                         ptr, length, mosaico_muestreo_escapes_);
          }
          if (mosaico_muestreo_escapes_ >= kMaxMosaicoEscapes ||
              mosaico_sin_muestreo_.size() >= kMaxSinMuestreo) {
            mosaico_muestreo_activo_ = false;
            REXLOG_WARN("[fh1-dk] CacheMosaico sampling reached {} escapes ({} blacklisted addresses); "
                        "disabling sampling for this session",
                        mosaico_muestreo_escapes_, mosaico_sin_muestreo_.size());
          }
        }
        ++cuentas_.rechazos_cambiado;
        return false;
      }
    } else if (!fase_igual) {
      b.sin_muestreo = true;
      if (mosaico_sin_muestreo_.size() < kMaxSinMuestreo) {
        mosaico_sin_muestreo_.insert(ptr);
      }
      ++cuentas_.rechazos_cambiado;
      return false;
    }
  }
  if (!EfectoAplicable(b)) {
    return false;
  }
  AplicarEfecto(b);
  return true;
}

bool Deko3dCommandProcessor::EfectoAplicable(const BufferMosaico& b) {
  // Its scratch registers: replaced only while none of them is written back to memory.
  if (b.rasgunos & decode_regs().values[gr::XE_GPU_REG_SCRATCH_UMSK]) {
    ++cuentas_.rechazos_rasgunos;
    return false;
  }
  // Its waits: each condition true now, or the buffer is decoded (and waits) as it is.
  for (const EsperaMosaico& e : b.esperas) {
    if (!EsperaCumplida(e)) {
      ++cuentas_.rechazos_espera;
      return false;
    }
  }
  return true;
}

void Deko3dCommandProcessor::AplicarEfecto(const BufferMosaico& b) {
  const uint32_t addr_zpd_entrada = decode_regs().values[gr::XE_GPU_REG_RB_SAMPLE_COUNT_ADDR];
  const uint32_t* t = b.tramos.data();
  const uint32_t* fin = t + b.tramos.size();
  if (record_split()) {
    while (t < fin) {
      const uint32_t primero = t[0], cuantos = t[1];
      PacketWriteRegistersHost(primero, t + 2, cuantos);
      t += 2 + cuantos;
    }
    if (b.salto_vs) {
      SetSkippedShaderLoad(false, b.carga_saltada_vs);
    } else if (b.carga_vs) {
      ClearSkippedShaderLoad(false);
      RecordIdentifiedShaderPointer(gr::xenos::ShaderType::kVertex, b.vs);
    }
    if (b.salto_ps) {
      SetSkippedShaderLoad(true, b.carga_saltada_ps);
    } else if (b.carga_ps) {
      ClearSkippedShaderLoad(true);
      RecordIdentifiedShaderPointer(gr::xenos::ShaderType::kPixel, b.ps);
    }
  } else {
    while (t < fin) {
      const uint32_t primero = t[0], cuantos = t[1];
      WriteRegistersHost(primero, t + 2, cuantos);
      t += 2 + cuantos;
    }
    if (b.salto_vs) {
      SetSkippedShaderLoad(false, b.carga_saltada_vs);
    } else if (b.carga_vs) {
      ClearSkippedShaderLoad(false);
      ++generacion_vs_;
      active_vertex_shader_ = b.vs;
    }
    if (b.salto_ps) {
      SetSkippedShaderLoad(true, b.carga_saltada_ps);
    } else if (b.carga_ps) {
      ClearSkippedShaderLoad(true);
      active_pixel_shader_ = b.ps;
    }
  }
  for (const EscrituraMosaico& esc : b.escrituras) {
    std::memcpy(memory_->TranslatePhysical(esc.direccion), esc.bytes, esc.longitud);
  }
  for (const ZpdMosaico& zpd : b.zpds) {
    ReplayEventWriteZpd(zpd.desde_entrada ? addr_zpd_entrada : zpd.direccion);
  }
  if (b.cambia_bins) {
    bin_select_ = b.salida_bin_select;
    bin_mask_ = b.salida_bin_mask;
  }
  for (const uint32_t cpu_mask : b.interrupciones) {
    ReplayInterrupt(cpu_mask);
  }
}

void Deko3dCommandProcessor::EmpezarCaptura() {
  CapturaMosaico& c = captura_;
  if (c.generaciones.empty()) {
    c.generaciones.resize(gr::RegisterFile::kRegisterCount);
  }
  if (!++c.generacion) {
    std::fill(c.generaciones.begin(), c.generaciones.end(), 0);
    c.generacion = 1;
  }
  c.escritos.clear();
  c.anidados.clear();
  c.fuentes_alu.clear();
  c.fuentes_shader.clear();
  c.esperas.clear();
  c.escrituras.clear();
  c.zpds.clear();
  c.interrupciones.clear();
  c.carga_vs = c.carga_ps = false;
  c.vs = c.ps = nullptr;
  c.predicado = c.cambia_bins = false;
  c.rasgunos = 0;
  c.limpia = true;
}

void Deko3dCommandProcessor::TramosDeCaptura(std::vector<uint32_t>& tramos) {
  // The written registers as runs of their end values, already in host byte order (PacketWriteRegistersHost / WriteRegistersHost).
  CapturaMosaico& c = captura_;
  const uint32_t* reg_vals = decode_regs().values;
  std::sort(c.escritos.begin(), c.escritos.end());
  tramos.clear();
  for (size_t k = 0; k < c.escritos.size();) {
    size_t f = k + 1;
    while (f < c.escritos.size() && c.escritos[f] == c.escritos[f - 1] + 1) {
      ++f;
    }
    tramos.push_back(c.escritos[k]);
    tramos.push_back(uint32_t(f - k));
    for (size_t j = k; j < f; ++j) {
      tramos.push_back(reg_vals[c.escritos[j]]);
    }
    k = f;
  }
}

bool Deko3dCommandProcessor::CapturarBufferMosaico(uint32_t ptr, uint32_t length, BufferMosaico& b) {
  // Decode it, capturing its effect.
  const uint64_t entrada_select = bin_select_, entrada_mask = bin_mask_;
  const int32_t modo_salto = SkipModeFast();
  const uint64_t skip_seq_vs = skipped_shader_load_seq(false);
  const uint64_t skip_seq_ps = skipped_shader_load_seq(true);
  CapturaMosaico& c = captura_;
  EmpezarCaptura();
  c.limpia = EscanearBufferMosaico(ptr, length);
  if (!c.limpia) {
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    b.valido = false;
    b.bin_select = entrada_select;
    b.bin_mask = entrada_mask;
    ++cuentas_.buffers_rechazados;
    ++b.rechazos;
    return false;
  }
  capturando_ = true;
  SetDecoderCaptureHook(true);
  CommandProcessor::ExecuteIndirectBuffer(ptr, length);
  SetDecoderCaptureHook(false);
  capturando_ = false;
  b.valido = false;
  b.bin_select = entrada_select;
  b.bin_mask = entrada_mask;
  if (!c.limpia) {
    ++cuentas_.buffers_rechazados;
    ++b.rechazos;
    return false;
  }
  b.predicado = c.predicado;
  b.cambia_bins = c.cambia_bins;
  b.modo_salto = modo_salto;
  b.rasgunos = c.rasgunos;
  b.ptr_host = memory_->TranslatePhysical<const uint8_t*>(ptr);
  b.anidados.clear();
  b.anidados.reserve(c.anidados.size());
  for (const auto& [direccion, palabras] : c.anidados) {
    b.anidados.push_back({direccion, palabras, memory_->TranslatePhysical<const uint8_t*>(direccion)});
  }
  b.esperas = c.esperas;
  b.escrituras.clear();
  for (const auto& [direccion, bytes] : c.escrituras) {  // the bytes as the decode left them
    if (bytes > sizeof(EscrituraMosaico::bytes)) {
      ++cuentas_.buffers_rechazados;
      ++b.rechazos;
      return false;
    }
    EscrituraMosaico esc;
    esc.direccion = direccion;
    esc.longitud = uint8_t(bytes);
    const uint8_t* origen = memory_->TranslatePhysical<const uint8_t*>(direccion);
    std::memcpy(esc.bytes, origen, bytes);
    b.escrituras.push_back(esc);
  }
  b.zpds = c.zpds;
  b.interrupciones = c.interrupciones;
  if (skipped_shader_load_seq(false) != skip_seq_vs && skipped_shader_load(false).valid) {
    b.salto_vs = true;
    b.carga_saltada_vs = skipped_shader_load(false);
    b.carga_vs = false;
    b.vs = nullptr;
  } else {
    b.salto_vs = false;
    b.carga_vs = c.carga_vs;
    b.vs = record_split() ? c.vs : active_vertex_shader_;
  }
  if (skipped_shader_load_seq(true) != skip_seq_ps && skipped_shader_load(true).valid) {
    b.salto_ps = true;
    b.carga_saltada_ps = skipped_shader_load(true);
    b.carga_ps = false;
    b.ps = nullptr;
  } else {
    b.salto_ps = false;
    b.carga_ps = c.carga_ps;
    b.ps = record_split() ? c.ps : active_pixel_shader_;
  }
  if ((b.carga_vs && !b.vs) || (b.carga_ps && !b.ps)) {
    ++cuentas_.buffers_rechazados;
    ++b.rechazos;
    return false;
  }
  b.salida_bin_select = bin_select_;
  b.salida_bin_mask = bin_mask_;
  TramosDeCaptura(b.tramos);
  // Only hash external sources that the decode actually read (with gpu_skip_later_tiles >= 2 and unchanged
  // window offset and bin select, LOAD_ALU_CONSTANT is skipped; with skipped IM_LOAD, microcode bytes are not read).
  const bool escribio_ventana =
      std::binary_search(c.escritos.begin(), c.escritos.end(), uint32_t(kRegWindowOffset));
  const bool salto_estable = !escribio_ventana && !c.cambia_bins;
  b.fuentes.clear();
  if (modo_salto < 2 || !salto_estable) {
    for (const auto& [direccion, bytes] : c.fuentes_alu) {
      b.fuentes.push_back({direccion, bytes, memory_->TranslatePhysical<const uint8_t*>(direccion)});
    }
  }
  if (b.carga_vs || b.carga_ps || !salto_estable) {
    for (const auto& [direccion, bytes] : c.fuentes_shader) {
      b.fuentes.push_back({direccion, bytes, memory_->TranslatePhysical<const uint8_t*>(direccion)});
    }
  }
  CalcularHuellasMosaico(length, b);
  b.sin_muestreo = !mosaico_sin_muestreo_.empty() && mosaico_sin_muestreo_.count(ptr) != 0;
  b.valido = true;
  return true;
}

// ---- Draws, resolves, swaps

int32_t Deko3dCommandProcessor::PaseDeMosaico() const {
  const uint32_t select = uint32_t(bin_select());
  if (select == 0xFFFFFFFFu || !(select & 0x7FFFFFFFu)) {
    return -1;
  }
  return int32_t(__builtin_ctz(select & 0x7FFFFFFFu) / 2);
}

bool Deko3dCommandProcessor::CieloCubierto(uint64_t huella_ps, uint64_t huella_vs) {
  const fh1::rain::Shared& tiempo = fh1::rain::g_shared;
  fh1::rain::Sky cielo;
  cielo.cloud = tiempo.cloud.load(std::memory_order_relaxed);
  if (cielo.cloud <= 0.0f) {
    return false;
  }
  for (uint32_t c = 0; c < 3; ++c) {
    cielo.air[c] = tiempo.air[c].load(std::memory_order_relaxed);
  }
  cielo.storm = tiempo.storm.load(std::memory_order_relaxed);
  cielo.snow = tiempo.snow.load(std::memory_order_relaxed);
  cielo.flash = tiempo.flash.load(std::memory_order_relaxed);
  cielo_deshacer_.clear();
  constexpr uint32_t kConstantesVs = 0x4000;
  constexpr uint32_t kConstantesPs = 0x4400;
  auto leer = [this](uint32_t base, uint32_t registro, uint32_t c) {
    return std::bit_cast<float>(register_file_->values[base + registro * 4 + c]);
  };
  auto escribir = [this](uint32_t base, uint32_t registro, uint32_t c, float valor) {
    const uint32_t indice = base + registro * 4 + c;
    cielo_deshacer_.emplace_back(indice, register_file_->values[indice]);
    WriteRegister(indice, std::bit_cast<uint32_t>(valor));
  };
  fh1::rain::OvercastSky(
      huella_ps, cielo,
      [&](uint32_t registro, uint32_t c) { return leer(kConstantesPs, registro, c); },
      [&](uint32_t registro, uint32_t c, float valor) { escribir(kConstantesPs, registro, c, valor); });
  fh1::rain::OvercastSkyVs(
      huella_vs, cielo,
      [&](uint32_t registro, uint32_t c) { return leer(kConstantesVs, registro, c); },
      [&](uint32_t registro, uint32_t c, float valor) { escribir(kConstantesVs, registro, c, valor); });
  if (static bool anotado = false; !anotado) {
    anotado = true;
    REXLOG_INFO("[weather] first overcast sky draw: PS {:016X} VS {:016X}, {} constants", huella_ps, huella_vs,
                cielo_deshacer_.size());
  }
  if (static bool anotado_cubo = false;
      !anotado_cubo && (huella_vs == fh1::rain::kCumulusCubeVs || huella_vs == fh1::rain::kSkyCubeVs)) {
    anotado_cubo = true;
    REXLOG_INFO("[weather] first overcast cubemap sky draw: PS {:016X} VS {:016X}, {} constants", huella_ps, huella_vs,
                cielo_deshacer_.size());
  }
  return !cielo_deshacer_.empty();
}

bool Deko3dCommandProcessor::IssueDraw(gr::xenos::PrimitiveType prim_type, uint32_t index_count,
                                       IndexBufferInfo* index_buffer_info, bool major_mode_explicit) {
  if ((cuentas_.dibujos & 255u) == 0) [[unlikely]] {
    Fase("draw");
  } else {
    FaseRapida("draw");
  }
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->FaseRapida("packets"); } } fin_fase{this};
  (void)prim_type;
  (void)index_count;
  (void)index_buffer_info;
  (void)major_mode_explicit;
  const uint32_t* r = register_file_->values;
  if ((r[kRegModeControl] & 0x7) == 6) {  // copy mode: a resolve and/or a clear
    if (CapturandoEnHilo()) {
      if (captura_.limpia) ++cuentas_.rechazos_dibujo;
      captura_.limpia = false;
    }
    return IssueCopy();
  }
  if (volcado_) [[unlikely]] {
    VolcadoDeDibujo(index_buffer_info);
  }
  if (!destinos_) {
    ++cuentas_.sin_destinos;
    return true;
  }
  const uint32_t alto = alto_destilado_;
  if (alto) {
    // A later tile's draw: the first tile drew its objects over the whole height.
    const int32_t ventana_y = int32_t(((r[kRegWindowOffset] >> 16) & 0x7FFF) << 17) >> 17;
    if (ventana_y && DrawTilingPass() != 0) {
      ++cuentas_.mosaicos_saltados;  // (untile_skipped_draws_ is the decoder's count)
      return true;
    }
  }
  if (CapturandoEnHilo()) {
    if (captura_.limpia) ++cuentas_.rechazos_dibujo;
    captura_.limpia = false;  // a draw that is kept: its buffer is never replaced
  }
  auto* vs = static_cast<ShaderDk*>(active_vertex_shader_);
  auto* ps = static_cast<ShaderDk*>(active_pixel_shader_);
  const bool solo_profundidad = (r[kRegModeControl] & 0x7) == 5;  // the Xenos runs no pixel shader
  if (!vs || !vs->entrada) {
    ++cuentas_.sin_vs;
    if (vs && vs_ausentes_avisados_.insert(vs->ucode_data_hash()).second) {
      REXLOG_WARN("[fh1-dk] vertex shader not in the library: {} dwords, hash {:016X}, first dwords {:08X} {:08X} "
                  "{:08X} {:08X}; its draws are skipped",
                  vs->ucode_dword_count(), vs->ucode_data_hash(), vs->ucode_dwords()[0],
                  vs->ucode_dword_count() > 1 ? vs->ucode_dwords()[1] : 0,
                  vs->ucode_dword_count() > 2 ? vs->ucode_dwords()[2] : 0,
                  vs->ucode_dword_count() > 3 ? vs->ucode_dwords()[3] : 0);
      // Its microcode (host-order dwords) beside the captures, to find the library program it was patched from.
      std::error_code error;
      const std::filesystem::path carpeta = rex::filesystem::GetExecutableFolder() / "captures";
      std::filesystem::create_directories(carpeta, error);
      const std::string nombre = fmt::format("vs_{:016X}.bin", vs->ucode_data_hash());
      if (FILE* f = std::fopen((carpeta / nombre).string().c_str(), "wb")) {
        std::fwrite(vs->ucode_dwords(), sizeof(uint32_t), vs->ucode_dword_count(), f);
        std::fclose(f);
      }
    }
    return true;
  }
  if (!solo_profundidad && (!ps || !ps->entrada)) {
    ++cuentas_.sin_ps;
    return true;
  }
  // Under a closed sky the stars' alpha is 0 (OvercastSky sets c1.w): the draw changes no pixel.
  if (!solo_profundidad && ps && ps->entrada && ps->entrada->shader &&
      ps->entrada->shader->huella == fh1::rain::kStarsPs && fh1::rain::g_shared.wanted.load(std::memory_order_relaxed) &&
      fh1::rain::g_shared.cloud.load(std::memory_order_relaxed) >= 1.0f) [[unlikely]] {
    return true;
  }
  // RenderDk handles shader literals directly inside its GPU UBO shadows without mutating register_file_->values
  // (eliminates per-draw mutate+restore double-dirtying). Keep the register-file path only for capture/debug tools.
  const bool hay_literales_captura =
      (track_register_state_ || CapturandoEnHilo()) && (vs->tiene_literales || (ps && ps->tiene_literales));
  if (hay_literales_captura) [[unlikely]] {
    literales_deshacer_.clear();
    auto escribir = [this](uint32_t indice, uint32_t valor) { WriteRegister(indice, valor); };
    fh1::nativo::PonerLiterales(vs->entrada, r, literales_deshacer_, escribir);
    if (ps) {
      fh1::nativo::PonerLiterales(ps->entrada, r, literales_deshacer_, escribir);
    }
  }
  // fh1_weather: the sky's own shaders with an overcast sky's constants, put back after the draw (fh1_rain_core.h).
  const uint64_t huella_cielo = fh1::rain::g_shared.wanted.load(std::memory_order_relaxed) && ps && ps->entrada &&
                                        ps->entrada->shader
                                    ? ps->entrada->shader->huella
                                    : 0;
  const bool cielo_lluvia =
      fh1::rain::IsSky(huella_cielo) &&
      CieloCubierto(huella_cielo, vs->entrada->shader ? vs->entrada->shader->huella : 0);
  fh1::nativo::PeticionDibujo peticion;
  peticion.registros = r;
  peticion.vs = vs->entrada;
  peticion.ps = ps ? ps->entrada : nullptr;
  peticion.vs_microcodigo = std::span<const uint32_t>(vs->ucode_dwords(), vs->ucode_dword_count());
  peticion.generacion_vs = generacion_vs_;
  peticion.generacion_constantes_vs = generacion_constantes_vs_;
  peticion.generacion_constantes_ps = generacion_constantes_ps_;
  peticion.constantes_sucias = constantes_sucias_.data();
  peticion.generacion_fetch = generacion_fetch_;
  peticion.fetch_sucias_mask = &fetch_sucias_mask_;
  peticion.estado_sucio_mask = &estado_sucio_mask_;
  peticion.generacion_encuadre = generacion_encuadre_;
  peticion.generacion_bucles = generacion_bucles_;
  peticion.generacion_booleanos = generacion_booleanos_;
  peticion.vs_entrada_cache = &vs->entrada_dk_cache;
  peticion.vs_entrada_owner = &vs->entrada_dk_owner;
  peticion.alto_destilado = alto;
  peticion.primer_mosaico = alto && DrawTilingPass() == 0;  // the decoder's at this draw's packet
  destinos_->Dibujar(peticion);
  ++cuentas_.dibujos;
  if (cielo_lluvia) [[unlikely]] {
    for (const auto& [registro, valor] : cielo_deshacer_) {
      WriteRegister(registro, valor);
    }
  }
  if (hay_literales_captura && !literales_deshacer_.empty()) [[unlikely]] {
    for (auto it = literales_deshacer_.rbegin(); it != literales_deshacer_.rend(); ++it) {
      WriteRegister(it->first, it->second);
    }
  }
  if (trazando_) {
    // Per (tile pass, window offset, color target base): how the traced frame's draws are spread.
    const uint64_t clave = (uint64_t(uint32_t(DrawTilingPass() + 1)) << 48) | (uint64_t(r[kRegWindowOffset]) << 16) |
                           (r[kRegColorInfo] & 0xFFF);
    ++dibujos_trazados_[clave];
  }
  return true;
}

bool Deko3dCommandProcessor::IssueCopy() {
  Fase("copy");
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  if (!destinos_) {
    return true;
  }
  const uint32_t* v = register_file_->values;
  fh1::nativo::RegistrosCopia r;
  r.rb_surface_info = v[kRegSurfaceInfo];
  r.rb_color_info[0] = v[kRegColorInfo];
  r.rb_color_info[1] = v[kRegColor1Info];
  r.rb_color_info[2] = v[kRegColor2Info];
  r.rb_color_info[3] = v[kRegColor3Info];
  r.rb_depth_info = v[kRegDepthInfo];
  r.rb_copy_control = v[kRegCopyControl];
  r.rb_copy_dest_base = v[kRegCopyDestBase];
  r.rb_copy_dest_pitch = v[kRegCopyDestPitch];
  r.rb_copy_dest_info = v[kRegCopyDestInfo];
  r.rb_color_clear = v[kRegColorClear];
  r.rb_color_clear_lo = v[kRegColorClearLo];
  r.rb_depth_clear = v[kRegDepthClear];
  r.pa_sc_window_offset = v[kRegWindowOffset];
  r.pa_sc_window_scissor_tl = v[kRegScissorTl];
  r.pa_sc_window_scissor_br = v[kRegScissorBr];
  r.pa_su_sc_mode_cntl = v[kRegScModeCntl];
  r.pa_su_vtx_cntl = v[kRegVtxCntl];
  // 0 as in the replay (anillo.cpp, Copiar): a later tile's resolve keeps its own window offset, so only that tile's
  // piece is resolved, as on the Xenos.
  r.alto_destilado = 0;
  r.fetch_vertices[0] = v[kRegFetch];
  r.fetch_vertices[1] = v[kRegFetch + 1];
  if (volcado_) {
    volcado_->RecordCopyInputs();
  }
  if (trazando_) {
    // fh1_capture_every's traced frame (the one before the second capture): every resolve and clear, raw.
    const uint32_t info = r.rb_copy_dest_info;
    REXLOG_INFO("[fh1-dk] trace copy {}: dest {:08X} pitch {:08X} info {:08X} (format {}, bias {}) control {:08X} | "
                "surface {:08X} color {:08X} depth {:08X} | window {:08X} scissor {:08X}-{:08X} | bins mask {:016X} "
                "select {:016X} pass {} | rect fetch {:08X} {:08X}",
                copias_trazadas_++, r.rb_copy_dest_base, r.rb_copy_dest_pitch, info, (info >> 7) & 0x3F,
                int32_t(((info >> 16) & 0x3F) << 26) >> 26, r.rb_copy_control, r.rb_surface_info,
                r.rb_color_info[0], r.rb_depth_info, r.pa_sc_window_offset, r.pa_sc_window_scissor_tl,
                r.pa_sc_window_scissor_br, bin_mask(), bin_select(), DrawTilingPass(), r.fetch_vertices[0],
                r.fetch_vertices[1]);
  }
  destinos_->Copiar(r);
  ++cuentas_.copias;
  VigilarPalabra("a copy to", r.rb_copy_dest_base);
  return true;
}

void Deko3dCommandProcessor::EnviarRampa(bool pwl) {
  std::array<std::array<uint16_t, 3>, 256> rampa;
  if (pwl) {
    // The PWL ramp evaluated at each table entry's 10-bit value (the renderer's table is indexed by 8 bits): 128
    // segments of 8 values, output = base + delta * (v & 7) / 8, 16 bits where 0xFFC0 is 1.0 (the Vulkan backend's
    // ApplyPwl).
    const gr::reg::DC_LUT_PWL_DATA* tabla = gamma_ramp_pwl_rgb();
    for (uint32_t i = 0; i < 256; ++i) {
      const uint32_t v = (i * 1023 + 127) / 255;
      for (uint32_t c = 0; c < 3; ++c) {
        const gr::reg::DC_LUT_PWL_DATA& e = tabla[(v >> 3) * 3 + c];
        const double salida = (double(e.base) + double((v & 7) * e.delta) * 0.125) / 65472.0;
        rampa[i][c] = uint16_t(std::clamp(salida, 0.0, 1.0) * 1023.0 + 0.5);
      }
    }
  } else {
    // DC_LUT_30_COLOR: 10 bits per channel, red in bits 20-29 (nfsmw-nx's AnotarRampaGamma reads the same table).
    const gr::reg::DC_LUT_30_COLOR* tabla = gamma_ramp_256_entry_table();
    for (uint32_t i = 0; i < 256; ++i) {
      rampa[i] = {uint16_t(tabla[i].color_10_red), uint16_t(tabla[i].color_10_green),
                  uint16_t(tabla[i].color_10_blue)};
    }
  }
  destinos_->RampaGamma(rampa);
  rampa_actual_ = rampa;
  if (rampas_enviadas_++ < 6) {
    REXLOG_INFO("[fh1-dk] gamma ramp ({}): red at 0/32/64/128/192/255 = {} {} {} {} {} {} (identity: 0 128 257 513 770 "
                "1023)",
                pwl ? "PWL" : "256-entry table", rampa[0][0], rampa[32][0], rampa[64][0], rampa[128][0],
                rampa[192][0], rampa[255][0]);
  }
}

// fh1_capture_every: the front buffer as the renderer holds it (before the gamma ramp), read back every N swaps to
// captures/swap<N>.bin next to the NRO, in the replay's front.bin layout (u32 width, height, DkImageFormat, then rows
// of width * 4 bytes), with the ramp in force beside it (swap<N>_ramp.bin: 256 x RGB u16, 10 bits).
// tools/fh1_compare_front.py --decode makes a PNG of it.
void Deko3dCommandProcessor::Capturar(uint32_t direccion, uint32_t formato_guest) {
  const int32_t cada = REXCVAR_GET(fh1_capture_every);
  // FH1-nx: an L3 + R3 dump's own frame is always captured, with its resolved textures (captura_de_volcado_).
  const bool de_volcado = captura_de_volcado_ && cuentas_.swaps == captura_de_volcado_;
  if (de_volcado) {
    captura_de_volcado_ = 0;
  } else if (cada <= 0 || cuentas_.swaps % uint64_t(cada) ||
             capturas_ >= uint32_t(std::max(0, REXCVAR_GET(fh1_capture_max)))) {
    return;
  }
  std::vector<uint8_t> texeles;
  uint32_t ancho = 0, alto = 0, formato = 0;
  if (!destinos_->LeerResueltaEntera(direccion, texeles, ancho, alto, formato)) {
    REXLOG_WARN("[fh1-dk] capture at swap {}: no resolved texture at {:08X} to read", cuentas_.swaps, direccion);
    return;
  }
  if (!de_volcado) {
    ++capturas_;
  }
  std::error_code error;
  const std::filesystem::path carpeta = rex::filesystem::GetExecutableFolder() / "captures";
  std::filesystem::create_directories(carpeta, error);
  const std::string nombre = (de_volcado ? "frame_" : "swap") + std::to_string(cuentas_.swaps);
  if (FILE* f = std::fopen((carpeta / (nombre + ".bin")).string().c_str(), "wb")) {
    const uint32_t cabecera[3] = {ancho, alto, formato};
    std::fwrite(cabecera, sizeof(cabecera), 1, f);
    std::fwrite(texeles.data(), 1, texeles.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((carpeta / (nombre + "_ramp.bin")).string().c_str(), "wb")) {
    std::fwrite(rampa_actual_.data(), sizeof(rampa_actual_), 1, f);
    std::fclose(f);
  }
  REXLOG_INFO("[fh1-dk] capture {}: front buffer {:08X} (guest format {}), {}x{}, DkImageFormat {}, ramp {}",
              nombre, direccion, formato_guest, ancho, alto, formato, rampa_pwl_en_uso_ ? "PWL" : "table");
  // fh1_capture_resolved: each capture from the second on also saves every resolved texture the renderer holds now
  // (the scene, the bloom and luminance levels, the exposure value) to swap<N>_res/<address>.bin, the same layout.
  // FH1-nx: not the second only: the cockpit camera's grey windows showed up on a later capture.
  if (de_volcado || (capturas_ >= 2 && REXCVAR_GET(fh1_capture_resolved))) {
    const std::filesystem::path sub = carpeta / (nombre + "_res");
    std::filesystem::create_directories(sub, error);
    uint32_t guardadas = 0;
    for (const uint32_t d : destinos_->DireccionesResueltas()) {
      if (!destinos_->LeerResueltaEntera(d, texeles, ancho, alto, formato)) {
        continue;
      }
      char archivo[16];
      std::snprintf(archivo, sizeof(archivo), "%08X.bin", d);
      if (FILE* f = std::fopen((sub / archivo).string().c_str(), "wb")) {
        const uint32_t cabecera[3] = {ancho, alto, formato};
        std::fwrite(cabecera, sizeof(cabecera), 1, f);
        std::fwrite(texeles.data(), 1, texeles.size(), f);
        std::fclose(f);
        ++guardadas;
      }
    }
    REXLOG_INFO("[fh1-dk] capture {}: {} resolved textures saved to {}", nombre, guardadas, sub.string());
  }
}

namespace {
// Fh1FrameDump's mirror on the console: guest memory as the CPU holds it, copied at once (no GPU readback).
class EspejoCpu final : public gr::Fh1FrameDumpMirror {
 public:
  explicit EspejoCpu(rex::memory::Memory& memoria) : memoria_(memoria) {}
  bool CreateChunk(uint32_t) override {
    trozos_.emplace_back();
    return true;
  }
  bool Copy(uint32_t chunk, uint32_t offset, uint32_t address, uint32_t length) override {
    if (chunk >= trozos_.size()) {
      return false;
    }
    std::vector<uint8_t>& t = trozos_[chunk];
    if (t.size() < size_t(offset) + length) {
      t.resize(size_t(offset) + length);
    }
    std::memcpy(t.data() + offset, memoria_.TranslatePhysical(address & 0x1FFFFFFF), length);
    return true;
  }
  std::vector<const uint8_t*> AwaitAndMap() override {
    std::vector<const uint8_t*> mapas;
    for (const auto& t : trozos_) {
      mapas.push_back(t.data());
    }
    return mapas;
  }
  void Release() override {
    trozos_.clear();
    trozos_.shrink_to_fit();
  }

 private:
  rex::memory::Memory& memoria_;
  std::vector<std::vector<uint8_t>> trozos_;
};
}  // namespace

void Deko3dCommandProcessor::VolcadoAlSwap(uint32_t frontbuffer_ptr) {
  if (volcado_) {
    volcado_->OnSwap(cuentas_.swaps, frontbuffer_ptr);
    if (!volcado_->recording() && cuentas_.swaps >= 2) {
      volcado_.reset();  // written at its own swap
    }
    return;
  }
  if (record_split()) {
    return;  // a frame dump records packets on the decoder and draws on the recorder: not with gpu_record_thread
  }
  // The Capture button (fh1_volcado_disparo captura, the default) or L3 + R3 dumps the next frame; each new press
  // (for the sticks, released in between) another, up to kMaxVolcados a session (each is about 75 MB on the SD card).
  constexpr uint32_t kMaxVolcados = 8;
  static const bool con_captura = REXCVAR_GET(fh1_volcado_disparo) != "palancas";
  if (volcados_hechos_ >= kMaxVolcados) {
    // The dumps are used up: the Capture button goes back to the system's screenshots.
    static bool devuelto = false;
    if (con_captura && !devuelto) {
      devuelto = true;
      RexSwitchWantCaptureButton(false);
    }
    return;
  }
  const char* disparo = "Capture";
  if (con_captura) {
    // A short press of the Capture button, counted by the SDK's applet hook. Asking for the message is what makes the
    // system leave its own screenshot out for it, so it is asked for only once a dump can happen.
    static uint32_t vistas = 0;
    static bool pedido = false;
    if (!pedido) {
      pedido = true;
      vistas = RexSwitchCaptureButtonPresses();
      REXLOG_INFO("[fh1-dk] the Capture button dumps a frame (fh1_volcado_disparo = captura): {}",
                  RexSwitchWantCaptureButton(true) ? "asked the system for its press" : "refused");
      return;
    }
    const uint32_t ahora = RexSwitchCaptureButtonPresses();
    if (ahora == vistas) {
      return;
    }
    vistas = ahora;
  } else {
    static PadState mando{};
    static bool preparado = false;
    if (!preparado) {
      padInitializeAny(&mando);  // HID is configured by the SDK's input driver
      preparado = true;
    }
    padUpdate(&mando);
    const uint64_t botones = padGetButtons(&mando);
    const bool pulsados = (botones & HidNpadButton_StickL) && (botones & HidNpadButton_StickR);
    if (!pulsados) {
      volcado_soltado_ = true;
      return;
    }
    if (!volcado_soltado_) {
      return;  // still held from the last dump
    }
    volcado_soltado_ = false;
    disparo = "L3 + R3";
  }
  ++volcados_hechos_;
  std::error_code error;
  const std::filesystem::path carpeta = rex::filesystem::GetExecutableFolder() / "captures";
  std::filesystem::create_directories(carpeta, error);
  const uint64_t cuadro = cuentas_.swaps + 2;  // begins at the next swap, ends at its own
  volcado_ = std::make_unique<gr::Fh1FrameDump>(*this, *register_file_, *memory_,
                                                std::make_unique<EspejoCpu>(*memory_), cuadro,
                                                carpeta / ("frame_" + std::to_string(cuadro) + ".fh1frame"));
  captura_de_volcado_ = cuadro;
  REXLOG_INFO("[fh1-dk] {}: dumping frame {} to captures/frame_{}.fh1frame ({} of {} this session); its front "
              "buffer and resolved textures to captures/frame_{}.bin and frame_{}_res/",
              disparo, cuadro, cuadro, volcados_hechos_, kMaxVolcados, cuadro, cuadro);
}

// The draw's inputs for the frame dump: the vertex buffers its library entry fetches (ShaderDk is never analyzed,
// so Fh1FrameDump finds no vertex bindings of its own), the index buffer and the textures its samplers name.
void Deko3dCommandProcessor::VolcadoDeDibujo(IndexBufferInfo* index_buffer_info) {
  if (!volcado_ || !volcado_->recording()) {
    return;
  }
  auto* vs = static_cast<ShaderDk*>(active_vertex_shader_);
  auto* ps = static_cast<ShaderDk*>(active_pixel_shader_);
  if (!vs) {
    return;
  }
  if (vs->entrada) {
    for (const fh1::nativo::ElementoVertice& e : vs->entrada->elementos) {
      const size_t i = size_t(e.instruccion) * 3;
      if (i >= vs->ucode_dword_count()) {
        continue;
      }
      const uint32_t d0 = vs->ucode_dwords()[i];
      const auto fetch = register_file_->GetVertexFetch(((d0 >> 20) & 0x1F) * 3 + ((d0 >> 25) & 0x3));
      if (fetch.type == gr::xenos::FetchConstantType::kVertex && fetch.size) {
        volcado_->RecordGpuRange(fetch.address << 2, fetch.size << 2);
      }
    }
  }
  uint32_t texturas = 0;
  for (const ShaderDk* s : {vs, ps}) {
    if (s && s->entrada) {
      for (const fh1::nativo::SamplerShader& m : s->entrada->samplers) {
        texturas |= m.registro < 32 ? 1u << m.registro : 0u;
      }
    }
  }
  volcado_->RecordDrawInputs(texturas, *vs, index_buffer_info ? index_buffer_info->guest_base : 0,
                             index_buffer_info ? uint32_t(index_buffer_info->length) : 0);
}

// fh1_limite_fps: each swap waits until 1/N s after the previous one's slot. The ring thread waits, so the guest
// waits on its fences and paces itself. A frame slower than the slot keeps its time (the next slot starts from it).
void Deko3dCommandProcessor::LimitarRitmo() {
  const std::string limite = REXCVAR_GET(fh1_limite_fps);
  const int user_fps = limite == "30" ? 30 : limite == "60" ? 60 : 0;
#if defined(__SWITCH2__)
  // "120" and "unlimited" follow the screen. FH1 makes one frame every two guest vblanks, so the vblanks are what lets it
  // past 60; more frames than the screen shows would only queue up.
  const uint32_t ritmo = user_fps ? 60u : fh1::deko::HzDePantalla();
  if (REXCVAR_GET(pinyon_shift_fh1_render_fps_limit) != ritmo) {
    REXLOG_INFO("[fh1-dk] FPS cap {}: the game may make {} frames a second", limite, user_fps ? uint32_t(user_fps) : ritmo);
    REXCVAR_SET(pinyon_shift_fh1_render_fps_limit, ritmo);
  }
#endif
  // Ports 742 + 750: when LSFG is actively running, hold real frames at 30 / 25 / 20 FPS on the game's own
  // limiter so no extra frame queues up behind the one on screen (low latency).
  const int lsfg_fps = fh1::deko::lsfg::HoldFps();
  const int eff_fps = lsfg_fps > 0 ? (user_fps > 0 ? std::min(user_fps, lsfg_fps) : lsfg_fps) : user_fps;
  const uint64_t periodo = eff_fps > 0 ? 1'000'000'000ull / uint64_t(eff_fps) : 0;
  uint64_t ahora = AhoraNs();
  exceso_limite_ns_ = 0;
  if (periodo && proximo_swap_ns_ > ahora && proximo_swap_ns_ - ahora <= periodo) {
    static const bool precision = REXCVAR_GET(fh1_dk_limite_precision);
    if (!precision) {
      std::this_thread::sleep_for(std::chrono::nanoseconds(proximo_swap_ns_ - ahora));
      ahora = AhoraNs();
    } else {
      // fh1_dk_limite_precision: a sleep that long woke after the slot on the console (veinte31's low-draw windows:
      // about 1.7 ms of a 35.0 ms frame), so the sleep is aimed earlier by the lateness measured so far and the last
      // stretch is held by yielding. Yielding costs the recorder thread (the one waiting, and here with the core to
      // itself) the stretch's CPU, but only when the frame has that much slack: at 2,000+ draws the limiter does not
      // wait at all and none of this runs.
      constexpr uint64_t kPasoNs = 1'500'000, kCortoNs = 150'000;
      const uint64_t giro = std::min<uint64_t>(uint64_t(REXCVAR_GET(fh1_dk_limite_giro_us)) * 1000, periodo / 2);
      if (latencia_limite_ns_ > periodo / 4) latencia_limite_ns_ = periodo / 4;  // a stall, not this wait's shape
      const uint64_t atraso = giro + latencia_limite_ns_;
      const uint64_t objetivo = proximo_swap_ns_ > atraso ? proximo_swap_ns_ - atraso : 0;
      uint64_t despierto = ahora;
      for (uint32_t vueltas = 0; vueltas < 4096 && despierto < objetivo; ++vueltas) {
        const uint64_t resto = objetivo - despierto;
        std::this_thread::sleep_for(std::chrono::nanoseconds(resto > kPasoNs + kCortoNs ? resto - kPasoNs : kCortoNs));
        despierto = AhoraNs();
      }
      if (despierto > objetivo && despierto - objetivo < periodo / 4) {
        latencia_limite_ns_ = (latencia_limite_ns_ * 7 + (despierto - objetivo)) / 8;
      }
      ahora = despierto;
      for (uint32_t vueltas = 0; vueltas < 65536 && ahora < proximo_swap_ns_; ++vueltas) {
        const uint64_t resto = proximo_swap_ns_ - ahora;
        if (resto > 80'000) {
          std::this_thread::sleep_for(std::chrono::microseconds(50));
        } else {
#if defined(__aarch64__)
          asm volatile("yield" ::: "memory");
#else
          std::this_thread::yield();
#endif
        }
        ahora = AhoraNs();
      }
    }
    if (ahora > proximo_swap_ns_) exceso_limite_ns_ = ahora - proximo_swap_ns_;
  }
  // From the slot when on time (no drift), from now when late or after a change of cap.
  proximo_swap_ns_ = periodo ? (proximo_swap_ns_ + periodo > ahora ? proximo_swap_ns_ : ahora) + periodo : 0;
}

void Deko3dCommandProcessor::IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width,
                                       uint32_t frontbuffer_height) {
  Fase("swap (present)");
  RexSwitchSampleCoreIdle();  // the recorder's core, for the "cores idle" line
  g_compiled_chunks_enabled = REXCVAR_GET(fh1_dk_compiled_chunks);
  SetWantsRecordRefFast(g_compiled_chunks_enabled);
  alto_destilado_ = untile_tiling_ ? uint32_t(std::max(0, REXCVAR_GET(fh1_untile_height))) : 0;
  if (grabador_por_fijar_) {
    // gpu_record_thread: this is the recorder (every draw, copy and swap runs here): the command thread's core.
    grabador_por_fijar_ = false;
    if (const int32_t nucleo = REXCVAR_GET(fh1_hilo_comandos_nucleo); nucleo >= 0) {
      REXLOG_INFO("Recorder thread on core {}: {}", nucleo,
                  RexSwitchPinCurrentThreadToCore(nucleo) ? "pinned" : "refused");
    }
  }
  static uint64_t ultimo_ns = 0;  // GPU time of the works finished since the last swap
  if (destinos_) {  // the movies' CPU boost, from it
    static uint64_t ns_previos = 0;
    uint64_t ns = 0, trabajos = 0;
    destinos_->TiempoGpu(ns, trabajos);
    if (ns > ns_previos) {
      ultimo_ns = ns - ns_previos;
      ns_previos = ns;
    }
#if !FH1_IS_TITLE_UPDATE_V4
    fh1::video_nativo::AlSwap(ultimo_ns);
#endif
  }
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  // The command threads' CPU in this frame: this one's and, with gpu_record_thread, the decoder's (the busier one
  // decides whether the CPU sets the frame rate).
  double cpu_ms = 0.0, grabador_ms = 0.0, decodificador_ms = 0.0;
  {
    uint64_t propio = 0, decodificador = 0;
    svcGetInfo(&propio, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
    if (record_split() && hilo_decodificador_) {
      svcGetInfo(&decodificador, InfoType_ThreadTickCount, hilo_decodificador_, UINT64_MAX);
    }
    if (ticks_grabador_ && propio >= ticks_grabador_) {
      grabador_ms = double(armTicksToNs(propio - ticks_grabador_)) / 1e6;
      cpu_ms = grabador_ms;
    }
    if (ticks_decodificador_ && decodificador >= ticks_decodificador_) {
      decodificador_ms = double(armTicksToNs(decodificador - ticks_decodificador_)) / 1e6;
      cpu_ms = std::max(cpu_ms, decodificador_ms);
    }
    ticks_grabador_ = propio;
    ticks_decodificador_ = decodificador;
  }
  const uint64_t antes_de_esperar = AhoraNs();
  LimitarRitmo();
  const uint64_t tras_esperar = AhoraNs();
  const double espera_ms = double(tras_esperar - antes_de_esperar) / 1e6;
  const double exceso_ms = double(exceso_limite_ns_) / 1e6;
  const float escala_dr = destinos_ ? destinos_->EscalaDr() : 1.0f;
  static uint64_t dibujos_swap_prev = 0;
  const uint32_t dibujos_cuadro =
      cuentas_.dibujos >= dibujos_swap_prev ? uint32_t(cuentas_.dibujos - dibujos_swap_prev) : 0u;
  dibujos_swap_prev = cuentas_.dibujos;
  fh1::fps_overlay::AlSwap(tras_esperar, float(double(ultimo_ns) / 1e6), float(cpu_ms),
                           record_split() ? float(decodificador_ms) : -1.0f, float(grabador_ms), escala_dr,
                           dibujos_cuadro);
  fh1::perfil::AlSwap(double(ultimo_ns) / 1e6, destinos_ ? destinos_->HuecoGpuMs() : -1.0, double(escala_dr),
                      espera_ms, cpu_ms, cuentas_.dibujos);
  fh1::perfil::Detalle(record_split() ? decodificador_ms : -1.0, grabador_ms,
                       destinos_ ? destinos_->CuadrosSobre50() : 0.0);
  static uint64_t inicio_muestra_ns = 0, swaps_muestra = 0;  // the decoder timing sample below
  {
    // The decoder's time by packet class, sampled for ~1 s after each 10 s report (decode_timing_: two counter reads a
    // packet, so not left on). Per frame: the time and the number of packets of each class, and the time a packet takes.
    if (decode_timing_.load(std::memory_order_relaxed) && AhoraNs() - inicio_muestra_ns >= 1'000'000'000ull) {
      decode_timing_.store(false, std::memory_order_relaxed);
      static constexpr const char* kClases[kDecodeTimingClasses] = {"type-0 registers", "draws", "constants",
                                                                    "shader loads", "bin masks", "other type-3",
                                                                    "type-1/2", "-"};
      const double cuadros_m = double(std::max<uint64_t>(1, cuentas_.swaps - swaps_muestra));
      double total_ms = 0.0;
      std::string lista;
      for (uint32_t k = 0; k < 7; ++k) {
        const double ms = double(armTicksToNs(decode_timing_ticks_[k])) / 1e6 / cuadros_m;
        total_ms += ms;
        if (decode_timing_calls_[k]) {
          lista += fmt::format(" {} {:.2f} ms ({:.0f} packets, {:.2f} us each);", kClases[k], ms,
                               double(decode_timing_calls_[k]) / cuadros_m,
                               double(armTicksToNs(decode_timing_ticks_[k])) / 1e3 / double(decode_timing_calls_[k]));
        }
      }
      REXLOG_INFO("[fh1-dk] decoder time by packet class (sampled {:.1f} s, {:.0f} frames), a frame:{} timed in all "
                  "{:.1f} ms (the rest of the decoder's CPU is the loop between packets, indirect buffers and waits)",
                  double(AhoraNs() - inicio_muestra_ns) / 1e9, cuadros_m, lista, total_ms);
    }
  }
  {
    // Every 10 s: where the command threads' time went, a frame (2026-11-13, for the 20 FPS work).
    static double suma_dec = 0.0, suma_grab = 0.0, suma_espera = 0.0, max_dec = 0.0, max_grab = 0.0;
    static double suma_exceso = 0.0, max_exceso = 0.0;
    static uint64_t cuadros = 0, desde_ns = 0, dibujos_antes = 0;
    suma_dec += decodificador_ms, suma_grab += grabador_ms, suma_espera += espera_ms;
    suma_exceso += exceso_ms, max_exceso = std::max(max_exceso, exceso_ms);
    max_dec = std::max(max_dec, decodificador_ms), max_grab = std::max(max_grab, grabador_ms);
    ++cuadros;
    const uint64_t ahora_ns = AhoraNs();
    if (!desde_ns) desde_ns = ahora_ns;
    if (ahora_ns - desde_ns >= 10'000'000'000ull) {
      const double n = double(cuadros), s = double(ahora_ns - desde_ns) / 1e9;
      REXLOG_INFO("[fh1-dk] command threads, last {:.0f} s: {:.1f} frames/s (frame {:.1f} ms), {:.0f} draws a frame; "
                  "CPU a frame: {} {:.1f} ms (longest {:.1f}), {} {:.1f} ms (longest {:.1f}); the frame limiter "
                  "waited {:.1f} ms a frame and woke {:.2f} ms late (longest {:.2f}); {}",
                  s, n / s, 1000.0 * s / n, double(cuentas_.dibujos - dibujos_antes) / n,
                  record_split() ? "decoder" : "(no decoder thread)", suma_dec / n, max_dec,
                  record_split() ? "recorder" : "command thread", suma_grab / n, max_grab, suma_espera / n,
                  suma_exceso / n, max_exceso,
                  record_split() ? "two threads (gpu_record_thread)" : "one thread");
      suma_exceso = 0.0, max_exceso = 0.0;
      if (record_split() && REXCVAR_GET(fh1_dk_medir_decodificador) &&
          !decode_timing_.load(std::memory_order_relaxed)) {
        std::memset(decode_timing_ticks_, 0, sizeof(decode_timing_ticks_));
        std::memset(decode_timing_calls_, 0, sizeof(decode_timing_calls_));
        inicio_muestra_ns = AhoraNs();
        swaps_muestra = cuentas_.swaps;
        decode_timing_.store(true, std::memory_order_relaxed);
      }
      {
        // The game's render thread against the fence the recorder stores (EVENT_WRITE_SHD): how often it found the
        // fence not reached, how often it then blocked, and for how long, a frame.
        static uint64_t llamadas_antes = 0, bloqueos_antes = 0, ns_antes = 0;
        const uint64_t llamadas = g_fh1_fence_wait_calls.load(std::memory_order_relaxed);
        const uint64_t bloqueos = g_fh1_fence_wait_blocks.load(std::memory_order_relaxed);
        const uint64_t ns_fence = g_fh1_fence_wait_ns.load(std::memory_order_relaxed);
        REXLOG_INFO("[fh1-dk] the game's fence waits, a frame: {:.1f} checks with the fence not reached, {:.1f} blocked, "
                    "{:.2f} ms blocked ({:.2f} ms each)",
                    double(llamadas - llamadas_antes) / n, double(bloqueos - bloqueos_antes) / n,
                    double(ns_fence - ns_antes) / 1e6 / n,
                    bloqueos > bloqueos_antes ? double(ns_fence - ns_antes) / 1e6 / double(bloqueos - bloqueos_antes) : 0.0);
        llamadas_antes = llamadas;
        bloqueos_antes = bloqueos;
        ns_antes = ns_fence;
        static uint64_t retro_antes = 0, interrupciones_antes = 0;
        static uint64_t esperas_antes = 0;
        REXLOG_INFO("[fh1-dk] D3D callbacks at decode time (gpu_decode_time_callbacks), a frame: {:.1f} scratch "
                    "write-backs, {:.1f} interrupts; the recorder was at most {} batches behind at one (limit {}), the "
                    "decoder waited for it {} times",
                    double(decode_time_writebacks_ - retro_antes) / n,
                    double(decode_time_interrupts_ - interrupciones_antes) / n, decode_lag_max_,
                    decode_time_max_lag(), decode_lag_waits_ - esperas_antes);
        {
          // Where the chain (game -> decoder -> recorder) waits, a frame (2026-11-23, for the CPU trimming): the decoder with
          // the ring empty (the game has not written yet), held by the lag guard, and the recorder with nothing queued.
          static uint64_t dec_ocioso_antes = 0, dec_guardia_antes = 0, grab_ocioso_antes = 0;
          const uint64_t dec_ocioso = decoder_idle_ns_.load(std::memory_order_relaxed);
          const uint64_t dec_guardia = decoder_lag_wait_ns_.load(std::memory_order_relaxed);
          const uint64_t grab_ocioso = recorder_idle_ns_.load(std::memory_order_relaxed);
          REXLOG_INFO("[fh1-dk] waits a frame: the decoder {:.1f} ms with the ring empty (waiting for the game) and {:.1f} ms "
                      "held for the recorder; the recorder {:.1f} ms with nothing queued (waiting for the decoder)",
                      double(dec_ocioso - dec_ocioso_antes) / 1e6 / n, double(dec_guardia - dec_guardia_antes) / 1e6 / n,
                      double(grab_ocioso - grab_ocioso_antes) / 1e6 / n);
          dec_ocioso_antes = dec_ocioso;
          dec_guardia_antes = dec_guardia;
          grab_ocioso_antes = grab_ocioso;
        }
        decode_lag_max_ = 0;
        esperas_antes = decode_lag_waits_;
        retro_antes = decode_time_writebacks_;
        interrupciones_antes = decode_time_interrupts_;
        // The D3D-level draw path (pinyon_shift_d3d_draw / _slice, off by default): the draws the decoder issued from the
        // game's draw-call descriptions instead of parsing their PM4, against all the draws a frame.
        static uint64_t descritos_antes = 0, saltados_antes = 0, rodajas_antes = 0;
        const std::string modo_d3d = rex::cvar::GetFlagByName("pinyon_shift_d3d_draw");
        const std::string rodaja_d3d = rex::cvar::GetFlagByName("pinyon_shift_d3d_slice");
        if (modo_d3d != "0" || rodaja_d3d != "0" || d3d_draw_drawn_ != descritos_antes ||
            d3d_draw_slice_drawn_ != rodajas_antes) {
          const double total = double(cuentas_.dibujos - dibujos_antes) / n;
          const double descritos = double(d3d_draw_drawn_ - descritos_antes) / n;
          const double rodajas = double(d3d_draw_slice_drawn_ - rodajas_antes) / n;
          REXLOG_INFO("[fh1-dk] D3D draw path (pinyon_shift_d3d_draw {} scope {}, slice {}), a frame: {:.1f} draws "
                      "issued from a description ({:.1f} % of {:.0f} draws), {:.1f} slice draws, {:.1f} PM4 packets "
                      "skipped",
                      modo_d3d, rex::cvar::GetFlagByName("pinyon_shift_d3d_draw_scope"), rodaja_d3d, descritos,
                      total > 0 ? 100.0 * (descritos + rodajas) / total : 0.0, total, rodajas,
                      double(d3d_draw_skipped_ - saltados_antes) / n);
        }
        descritos_antes = d3d_draw_drawn_;
        saltados_antes = d3d_draw_skipped_;
        rodajas_antes = d3d_draw_slice_drawn_;
      }
      suma_dec = suma_grab = suma_espera = max_dec = max_grab = 0.0;
      cuadros = 0;
      desde_ns = ahora_ns;
      dibujos_antes = cuentas_.dibujos;
    }
  }
  ++cuentas_.swaps;
#if FH1_IS_TITLE_UPDATE_V4
  if (cuentas_.swaps == 600) fh1nx::dlc::TitleUpdateRuns();
#endif
  swaps_atomicos_.store(cuentas_.swaps);
  dibujos_atomicos_.store(cuentas_.dibujos);
  copias_atomicas_.store(cuentas_.copias);
  ultimo_swap_ns_.store(AhoraNs());
  // The front buffer's format (fetch constant 0, dword 1 bits 0-5) picks the ramp, as the Vulkan backend does
  // (D3D's InitializePresentationParameters): the PWL ramp for 2_10_10_10, the 256-entry table otherwise.
  const uint32_t formato_frontal = register_file_->values[kRegFetch + 1] & 0x3F;
  const bool pwl = formato_frontal == 7 || formato_frontal == 54;
  if (destinos_ && (pwl != rampa_pwl_en_uso_ || rampa_256_cambiada_.exchange(false, std::memory_order_relaxed) ||
                    rampa_pwl_cambiada_.exchange(false, std::memory_order_relaxed))) {
    rampa_pwl_en_uso_ = pwl;
    EnviarRampa(pwl);
  }
  if (destinos_) {
    // The front buffer's texture fetch (fetch constant 0) with the swap's address, as the replay's Swap.
    fh1::nativo::TexturaSwap swap;
    std::memcpy(swap.dword, register_file_->values + kRegFetch, sizeof(swap.dword));
    if (frontbuffer_ptr) {
      swap.dword[1] = frontbuffer_ptr;
    }
    destinos_->Presentar(sistema_->presenter(), swap, frontbuffer_width, frontbuffer_height);
    Capturar((swap.dword[1] & 0xFFFFF000) & 0x1FFFFFFF, formato_frontal);
    VolcadoAlSwap(swap.dword[1]);
    VigilarPalabra("a swap of", swap.dword[1]);
    if (trazando_) {
      for (const auto& [clave, n] : dibujos_trazados_) {
        REXLOG_INFO("[fh1-dk] trace draws: {} in pass {}, window offset {:08X}, color info {:03X}", n,
                    int32_t(clave >> 48) - 1, uint32_t(clave >> 16), uint32_t(clave & 0xFFF));
      }
      REXLOG_INFO("[fh1-dk] trace end: {} copies, swap {}", copias_trazadas_, cuentas_.swaps);
      dibujos_trazados_.clear();
    }
    // The frame before each capture from the second on is traced (fh1_capture_trace).
    const int32_t cada = REXCVAR_GET(fh1_capture_every);
    trazando_ = REXCVAR_GET(fh1_capture_trace) && cada > 0 && capturas_ >= 1 &&
                capturas_ < uint32_t(std::max(0, REXCVAR_GET(fh1_capture_max))) &&
                (cuentas_.swaps + 1) % uint64_t(cada) == 0;
    copias_trazadas_ = 0;
  }
  // Every 600 swaps: what reached the renderer and what did not.
  if (cuentas_.swaps - informe_swaps_ >= 600) {
    informe_swaps_ = cuentas_.swaps;
    // Four-core mode: what the system and the audio threads leave of core 3 (renut-nx saw audio stutter at 1-2 %).
    // Cores 0-2 too: near 0 % in slow windows = the CPU is full (only less work helps), 10 % and more = threads wait.
    static unsigned long long idle_antes[4] = {}, en_antes[4] = {};
    std::string libres;
    for (int nucleo = 0; nucleo < 4; ++nucleo) {
      unsigned long long idle = 0, en = 0;
      if (!RexSwitchCoreIdleSample(nucleo, &idle, &en)) continue;
      if (en_antes[nucleo] && en > en_antes[nucleo]) {
        libres += fmt::format(" {}: {:.1f} %", nucleo,
                              100.0 * double(idle - idle_antes[nucleo]) / double(en - en_antes[nucleo]));
      }
      idle_antes[nucleo] = idle;
      en_antes[nucleo] = en;
    }
    if (!libres.empty()) REXLOG_INFO("[fh1-dk] cores idle:{}", libres);
    REXLOG_INFO("[fh1-dk] {} swaps: {} draws, {} copies, {} later-tile draws skipped, {} without VS, {} without "
                "PS, {} without renderer; {} shaders loaded, {} not in the library",
                cuentas_.swaps, cuentas_.dibujos, cuentas_.copias, untile_skipped_draws_, cuentas_.sin_vs,
                cuentas_.sin_ps, cuentas_.sin_destinos, cuentas_.shaders, cuentas_.shaders_sin_identificar);
    {
      static uint64_t ticks_antes = 0, buffers_antes = 0, palabras_antes = 0, swaps_antes = 0;
      const double cuadros = double(std::max<uint64_t>(1, cuentas_.swaps - swaps_antes));
      REXLOG_INFO("[fh1-dk] later-tile time: {:.2f} ms of the ring thread per frame in {:.0f} buffers ({:.0f} dwords)",
                  double(armTicksToNs(cuentas_.mosaico_ticks - ticks_antes)) / 1e6 / cuadros,
                  double(cuentas_.mosaico_buffers - buffers_antes) / cuadros,
                  double(cuentas_.mosaico_palabras - palabras_antes) / cuadros);
      ticks_antes = cuentas_.mosaico_ticks;
      buffers_antes = cuentas_.mosaico_buffers;
      palabras_antes = cuentas_.mosaico_palabras;
      swaps_antes = cuentas_.swaps;
    }
    {
      // What the decoder ran, per frame since the last report (docs/command-thread-plan.md step 0).
      static DecodeCounts antes;
      static uint64_t swaps_antes = 0;
      const double cuadros = double(std::max<uint64_t>(1, cuentas_.swaps - swaps_antes));
      const DecodeCounts& c = decode_counts_;
      std::vector<std::pair<uint64_t, uint32_t>> opcodes;
      for (uint32_t o = 0; o < 128; ++o) {
        if (c.type3[o] > antes.type3[o]) opcodes.emplace_back(c.type3[o] - antes.type3[o], o);
      }
      std::sort(opcodes.rbegin(), opcodes.rend());
      std::string lista;
      for (size_t k = 0; k < opcodes.size() && k < 10; ++k) {
        lista += fmt::format(" 0x{:02X}: {:.0f}", opcodes[k].second, double(opcodes[k].first) / cuadros);
      }
      REXLOG_INFO("[fh1-dk] decoder per frame: {:.0f} type-0, {:.0f} type-1, {:.0f} type-3 packets; {:.0f} indirect "
                  "buffers ({:.0f} dwords); {:.1f} waits for the recorder; type-3 by opcode:{}",
                  double(c.packets[0] - antes.packets[0]) / cuadros, double(c.packets[1] - antes.packets[1]) / cuadros,
                  double(c.packets[3] - antes.packets[3]) / cuadros, double(c.ibs - antes.ibs) / cuadros,
                  double(c.ib_dwords - antes.ib_dwords) / cuadros,
                  double(c.record_syncs - antes.record_syncs) / cuadros, lista);
      antes = c;
      swaps_antes = cuentas_.swaps;
    }
    REXLOG_INFO("[fh1-dk] shader loads: {} in total; {} PS by sample (sampling {}, {} checked whole), {} VS by sample "
                "(sampling {}, {} checked whole), {} by their bytes, {} VS by earlier version, {} hashed",
                cargas_.cargas.load(), cargas_.por_muestra.load(), cargas_muestreo_.load() ? "on" : "OFF",
                cargas_.guardia.load(), cargas_.por_muestra_vs.load(), cargas_muestreo_vs_.load() ? "on" : "OFF",
                cargas_.guardia_vs.load(), cargas_.por_bytes.load(), cargas_.por_version.load(),
                cargas_.con_huella.load());
    REXLOG_INFO("[fh1-dk] later-tile buffers: {} replaced by their effect ({} dwords not decoded), {} captured, {} "
                "captures refused (packets {}, registers {}, draws or resolves kept {}), {} changed since their "
                "capture, {} entered with other bins, {} with a wait not yet met, {} with a scratch register written "
                "back; {} known",
                cuentas_.buffers_saltados, cuentas_.palabras_saltadas, cuentas_.buffers_capturados,
                cuentas_.buffers_rechazados, cuentas_.rechazos_paquete, cuentas_.rechazos_registro,
                cuentas_.rechazos_dibujo, cuentas_.rechazos_cambiado, cuentas_.rechazos_bins,
                cuentas_.rechazos_espera, cuentas_.rechazos_rasgunos, buffers_mosaico_.size());
    if (cuentas_.rechazos_paquete) {
      // Which packets refused the captures (type-3 opcodes, most frequent first).
      std::vector<std::pair<uint64_t, uint32_t>> opcodes;
      for (uint32_t o = 0; o < 128; ++o) {
        if (cuentas_.rechazos_por_opcode[o]) opcodes.emplace_back(cuentas_.rechazos_por_opcode[o], o);
      }
      std::sort(opcodes.rbegin(), opcodes.rend());
      std::string lista;
      for (const auto& [veces, o] : opcodes) lista += fmt::format(" 0x{:02X}: {}", o, veces);
      REXLOG_INFO("[fh1-dk] later-tile captures refused by packet (opcode: count):{}", lista);
    }
    if (!cuentas_.rechazos_por_registro.empty()) {
      // Which registers below 0x2000 refused captures (the first of each refused run, most frequent first).
      std::vector<std::pair<uint64_t, uint32_t>> registros;
      for (const auto& [r, veces] : cuentas_.rechazos_por_registro) registros.emplace_back(veces, r);
      std::sort(registros.rbegin(), registros.rend());
      std::string lista;
      for (size_t k = 0; k < registros.size() && k < 12; ++k) {
        lista += fmt::format(" 0x{:04X}: {}", registros[k].second, registros[k].first);
      }
      REXLOG_INFO("[fh1-dk] later-tile captures refused by register (register: count):{}", lista);
    }
    if (destinos_) {
      // The renderer's rejections by cause (RenderDk::Rechazar numbers), most frequent first.
      std::string causas;
      for (const auto& [causa, veces] : destinos_->EstadisticasDeDibujos().causas) {
        causas += fmt::format("{}{}: {}", causas.empty() ? "" : ", ", causa, veces);
      }
      REXLOG_INFO("[fh1-dk] rejections by cause (cause: count): {}", causas.empty() ? "none" : causas);
    }
  }
}

}  // namespace fh1nx
