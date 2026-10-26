// FH1-nx replay NRO (docs/plan.md, step 1, item 3): one FH1 frame, dumped on the PC (Pinyon Shift's FH1FRM01), drawn
// on the console by the deko3d renderer (src/renderer) with no game code at all. It measures the frame's GPU time at
// the target clocks, and its rejections are the renderer's to-do list.
//
// SD card, under sdmc:/switch/fh1-nx/replay/ (docs/console-testing.md):
//   frame.fh1frame        the dump (made on the PC: --fh1_frame_dump_frame=N --fh1_frame_dump_path=...)
//   fh1_shaders.nfsspv    the shader library (tools/fh1_shader_library.py)
//   deko3d_glsl.bin       the GLSL package (tools/deko3d_shader_package.py)
//   flags.txt             optional: renderer flags, one name=value per line (they override the replay's defaults)
// Written there: results.txt, log.txt, and the DKSH cache the renderer keeps (the second run compiles nothing).

#include <switch.h>

#include <sys/stat.h>

#include <atomic>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>

#include "anillo.h"
#include "fh1_dk_base.h"
#include "fh1_dk_shaders.h"
#include "nfsmw_dk_nucleo.h"
#include "nfsmw_dk_render.h"
#include "nfsmw_nativo_shaders.h"
#include "prueba_cubos.h"
#include "prueba_nucleo.h"
#include "volcado.h"

REXCVAR_DEFINE_BOOL(fh1_replay_zcull, true, "FH1",
                    "replay: the queue with ZCULL (DkQueueFlags_EnableZcull), as the game's; false = without");
REXCVAR_DEFINE_BOOL(fh1_replay_prueba_nucleo, true, "FH1",
                    "replay: before the frame, a ladder of minimal deko3d works with no FH1 data (prueba_nucleo.h)");
REXCVAR_DEFINE_BOOL(fh1_replay_prueba_cubos, true, "FH1",
                    "replay: before the frame, upload synthetic 2D and cubemap textures one at a time (prueba_cubos.h)");

namespace {

constexpr const char* kCarpeta = "sdmc:/switch/fh1-nx/replay";
constexpr uint32_t kConfiguracion = 0x92220008;  // GPU 460.8 MHz, EMC 1331.2 MHz (as the GPU probe)
constexpr uint32_t kVueltas = 12;                // runs of the frame: the first compiles, the rest measure
constexpr uint32_t kAltoPantalla = 720;          // untiled tiling's screen height (fh1_untile_height)

FILE* g_resultados = nullptr;

void Resultado(const char* formato, ...) {
  char linea[1024];
  va_list a;
  va_start(a, formato);
  std::vsnprintf(linea, sizeof(linea), formato, a);
  va_end(a);
  std::fputs(linea, stdout);
  if (g_resultados) {
    std::fputs(linea, g_resultados);
    std::fflush(g_resultados);
  }
  consoleUpdate(nullptr);
}

uint64_t Reloj(PcvModuleId modulo) {
  ClkrstSession s;
  uint32_t hz = 0;
  if (R_SUCCEEDED(clkrstOpenSession(&s, modulo, 3))) {
    clkrstGetClockRate(&s, &hz);
    clkrstCloseSession(&s);
  }
  return hz;
}

// The replay's flags: a hung GPU ends the run after 10 s with the draw it stopped at (log.txt), instead of waiting
// for ever. Then flags.txt, if there is one.
void Ajustes(const std::string& carpeta) {
  rex::cvar::SetFlagByName("fh1_dk_cuelgue_s", "10");
  rex::cvar::SetFlagByName("fh1_dk_progreso_gpu", "true");
  FILE* f = std::fopen((carpeta + "/flags.txt").c_str(), "r");
  if (!f) {
    return;
  }
  char linea[256];
  while (std::fgets(linea, sizeof(linea), f)) {
    std::string l = linea;
    while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) {
      l.pop_back();
    }
    const size_t igual = l.find('=');
    if (l.empty() || l[0] == '#' || igual == std::string::npos) {
      continue;
    }
    const bool ok = rex::cvar::SetFlagByName(l.substr(0, igual), l.substr(igual + 1));
    Resultado("flag %s%s\n", l.c_str(), ok ? "" : ": no such flag");
  }
  std::fclose(f);
}

// The watchdog: a run that takes longer than this is a hung GPU that also blocked the recording thread (a submission
// waiting for room in the GPFIFO ring), which then never reaches its own fence timeout and report.
constexpr uint64_t kVueltaMaximaNs = 90'000'000'000ull;  // past a first run's shader compiles
std::atomic<uint64_t> g_vuelta_desde{0};  // armGetSystemTick of the current run's start, 0 between runs

class Deko3dReplay final : public nfsmw::deko::BaseDeko3d {
 public:
  Deko3dReplay() { CrearBase(REXCVAR_GET(fh1_replay_zcull)); }
};

// The console's ZCULL storage, and what deko3d asks of it for the frame's depth target sizes
// (Device::calcZcullStorageInfo: aligned width x height / pixels per aliquot).
void RegistrarZcull() {
  const nvioctl_zcull_info* z = nvGpuGetZcullInfo();
  if (!z) {
    REXLOG_INFO("[replay] ZCULL info not available");
    return;
  }
  REXLOG_INFO("[replay] ZCULL: align {}x{} px, {} px per aliquot, {} aliquots in total, region bytes x{}, headers {} "
              "+ {}, subregions {} of {}x{} px",
              z->width_align_pixels, z->height_align_pixels, z->pixel_squares_by_aliquots, z->aliquot_total,
              z->region_byte_multiplier, z->region_header_size, z->subregion_header_size, z->subregion_count,
              z->subregion_width_align_pixels, z->subregion_height_align_pixels);
  static constexpr uint32_t kTamanos[][2] = {{80, 720}, {320, 720}, {640, 720}, {1040, 1040}, {1280, 720},
                                            {1280, 1280}};
  for (const auto& t : kTamanos) {
    const uint32_t w = (t[0] + z->width_align_pixels - 1) / z->width_align_pixels * z->width_align_pixels;
    const uint32_t h = (t[1] + z->height_align_pixels - 1) / z->height_align_pixels * z->height_align_pixels;
    const uint32_t alicuotas = (w * h + z->pixel_squares_by_aliquots - 1) / z->pixel_squares_by_aliquots;
    REXLOG_INFO("[replay] ZCULL for a {}x{} depth target: {} aliquots{}", t[0], t[1], alicuotas,
                alicuotas > z->aliquot_total ? " (MORE THAN THE TOTAL)" : "");
  }
}

bool Reproducir() {
  const std::string carpeta = kCarpeta;
  fh1::replay::Volcado volcado;
  std::string motivo;
  if (!volcado.Cargar(carpeta + "/frame.fh1frame", motivo)) {
    Resultado("dump: %s\n", motivo.c_str());
    return false;
  }
  Resultado("dump: frame %" PRIu64 ", %zu packet dwords, %zu blocks (%zu MB)\n", volcado.fotograma,
            volcado.paquetes.size(), volcado.bloques.size(), volcado.datos.size() >> 20);

  fh1::deko::PaqueteGlsl paquete;
  if (!paquete.Cargar(std::filesystem::path(carpeta + "/deko3d_glsl.bin"), motivo)) {
    Resultado("GLSL package: %s\n", motivo.c_str());
    return false;
  }
  nfsmw::nativo::ShadersNativos shaders;
  if (!shaders.Cargar(carpeta + "/fh1_shaders.nfsspv")) {
    Resultado("shader library: not loaded (log.txt says why)\n");
    return false;
  }
  Resultado("shaders: %zu in the package\n", paquete.entradas().size());

  // The guest's physical memory, filled from the dump's blocks before every run (resolves write to it).
  auto* memoria = static_cast<uint8_t*>(std::aligned_alloc(0x1000, rex::memory::kMemoriaFisica));
  if (!memoria) {
    Resultado("could not allocate the 512 MB of guest memory\n");
    return false;
  }
  std::memset(memoria, 0, rex::memory::kMemoriaFisica);
  auto llenar = [&] {
    for (const fh1::replay::Volcado::Bloque& b : volcado.bloques) {
      if (uint64_t(b.direccion & 0x1FFFFFFF) + b.bytes <= rex::memory::kMemoriaFisica) {
        std::memcpy(memoria + (b.direccion & 0x1FFFFFFF), volcado.datos.data() + b.desplazamiento, b.bytes);
      }
    }
  };
  rex::memory::Memory memoria_guest(memoria);
  Ajustes(carpeta);

  bool ok = true;
  {
    Deko3dReplay deko3d;
    REXLOG_INFO("[replay] queue ZCULL: {}", REXCVAR_GET(fh1_replay_zcull) ? "on" : "off");
    RegistrarZcull();
    if (REXCVAR_GET(fh1_replay_prueba_nucleo)) {
      Resultado("core test: running (log.txt has each rung)\n");
      if (!fh1::replay::ProbarNucleo(deko3d.dispositivo(), deko3d.compilador(), paquete)) {
        Resultado("core test: a rung did not finish, the GPU is stuck (log.txt says which)\n");
        std::free(memoria);
        return false;
      }
      Resultado("core test: every rung finished\n");
    }
    if (REXCVAR_GET(fh1_replay_prueba_cubos)) {
      Resultado("upload test: running (log.txt has each case)\n");
      if (!fh1::replay::ProbarSubidas(deko3d.dispositivo())) {
        Resultado("upload test: a case did not finish, the GPU is stuck (log.txt says which)\n");
        std::free(memoria);
        return false;
      }
      Resultado("upload test: every case finished\n");
    }
    auto destinos = nfsmw::nativo::CrearDestinosDeko3d(&deko3d, &memoria_guest, paquete);
    fh1::replay::Anillo anillo(volcado, shaders, *destinos, memoria, kAltoPantalla);
    uint64_t gpu_previo = 0, trabajos_previos = 0;
    Resultado("\nrun   CPU ms   GPU ms (works read back by then)   draws  copies  rejected\n");
    uint64_t rechazos_previos = 0;
    std::atomic<bool> terminar{false};
    std::thread vigia([&] {
      while (!terminar.load()) {
        svcSleepThread(1'000'000'000LL);
        const uint64_t desde = g_vuelta_desde.load();
        if (desde && armTicksToNs(armGetSystemTick() - desde) > kVueltaMaximaNs) {
          REXLOG_ERROR("[replay] watchdog: a run has taken more than {} s; the GPU looks hung and the recording "
                       "thread is blocked",
                       kVueltaMaximaNs / 1'000'000'000ull);
          destinos->InformeDeCuelgue();
          REXLOG_ERROR("[replay] watchdog: report written; another in {} s if it is still stuck",
                       kVueltaMaximaNs / 1'000'000'000ull);
          g_vuelta_desde.store(armGetSystemTick());
        }
      }
    });
    for (uint32_t v = 0; v < kVueltas; ++v) {
      llenar();
      REXLOG_INFO("[replay] run {}: start", v);
      const uint64_t inicio = armGetSystemTick();
      g_vuelta_desde.store(inicio);
      const fh1::replay::CuentasAnillo c = anillo.Reproducir();
      REXLOG_INFO("[replay] run {}: packets walked", v);
      if (!c.swaps) {
        // No swap in the packets: the frame's work is closed here, or the GPU never runs it.
        nfsmw::nativo::TexturaSwap swap;
        swap.dword[1] = volcado.frontal_direccion;
        destinos->Presentar(nullptr, swap, 0, 0);
      }
      const uint64_t cpu_ns = armTicksToNs(armGetSystemTick() - inicio);
      uint64_t gpu_ns = 0, trabajos = 0, copias = 0, borrados = 0, presentados = 0, rechazos = 0;
      destinos->TiempoGpu(gpu_ns, trabajos);
      destinos->Estadisticas(copias, borrados, presentados, rechazos);
      g_vuelta_desde.store(0);
      REXLOG_INFO("[replay] run {}: closed", v);
      Resultado("%3u  %7.2f  %7.2f (%" PRIu64 ")  %8" PRIu64 "  %6" PRIu64 "  %8" PRIu64 "\n", v, double(cpu_ns) / 1e6,
                double(gpu_ns - gpu_previo) / 1e6, trabajos - trabajos_previos, c.dibujos, c.copias,
                rechazos - rechazos_previos);
      gpu_previo = gpu_ns;
      trabajos_previos = trabajos;
      rechazos_previos = rechazos;
      if (v + 1 == kVueltas) {
        Resultado("\nlast run: %" PRIu64 " packets, %" PRIu64 " draws handed over, %" PRIu64 " copies, %" PRIu64
                  " predicated out, %" PRIu64 " later-tile draws dropped (untiled), %" PRIu64
                  " draws without a VS, %" PRIu64 " without a PS, %" PRIu64 " shader loads not identified, %" PRIu64
                  " swaps\n",
                  c.paquetes, c.dibujos, c.copias, c.predicados_fuera, c.mosaicos_saltados, c.sin_vs, c.sin_ps,
                  c.cargas_sin_identificar, c.swaps);
      }
    }
    terminar.store(true);
    vigia.join();
    const nfsmw::nativo::EstadisticasDibujos e = destinos->EstadisticasDeDibujos();
    Resultado("\nrejections by cause over all runs (cause: count; the causes are RenderDk's Rechazar numbers, "
              "log.txt has their text):\n");
    for (const auto& [causa, cuenta] : e.causas) {
      Resultado("  %4u: %" PRIu64 "\n", causa, cuenta);
    }
    std::array<uint64_t, nfsmw::nativo::kGpuCategorias> categorias{};
    destinos->TiempoGpuPorCategoria(categorias);
    Resultado("\nGPU time by pass kind over all runs (ms): shadows %.1f, scene %.1f, reflection %.1f, 320 %.1f, "
              "smaller %.1f, copies %.1f, clears %.1f, full-screen %.1f, other %.1f\n",
              categorias[1] / 1e6, categorias[2] / 1e6, categorias[3] / 1e6, categorias[4] / 1e6,
              categorias[5] / 1e6, categorias[6] / 1e6, categorias[7] / 1e6, categorias[8] / 1e6,
              categorias[0] / 1e6);
    // The image check: the front buffer's resolved texture as the GPU holds it, for tools/fh1_compare_front.py
    // against the PC replay's front buffer. front.bin: u32 width, height, DkImageFormat, then rows of width * 4 bytes.
    {
      std::vector<uint8_t> texeles;
      uint32_t ancho = 0, alto = 0, formato = 0;
      if (destinos->LeerResueltaEntera(volcado.frontal_direccion, texeles, ancho, alto, formato)) {
        const std::string ruta = carpeta + "/front.bin";
        if (FILE* f = std::fopen(ruta.c_str(), "wb")) {
          const uint32_t cabecera[3] = {ancho, alto, formato};
          std::fwrite(cabecera, sizeof(cabecera), 1, f);
          std::fwrite(texeles.data(), 1, texeles.size(), f);
          std::fclose(f);
          Resultado("\nfront buffer: %ux%u, DkImageFormat %u, saved to replay/front.bin\n", ancho, alto, formato);
        }
      } else {
        Resultado("\nfront buffer: no resolved texture at %08X to save\n", volcado.frontal_direccion);
      }
    }
    // Every resolved texture written in the frame, as it is at the end (the stages before the front buffer):
    // replay/resolved/<address>.bin, the front.bin layout. tools/fh1_compare_front.py --decode turns them into PNGs.
    {
      const std::string carpeta_resueltas = carpeta + "/resolved";
      std::filesystem::create_directories(carpeta_resueltas);
      uint32_t guardadas = 0;
      for (const uint32_t direccion : destinos->DireccionesResueltas()) {
        std::vector<uint8_t> texeles;
        uint32_t ancho = 0, alto = 0, formato = 0;
        if (!destinos->LeerResueltaEntera(direccion, texeles, ancho, alto, formato)) {
          continue;
        }
        char nombre[32];
        std::snprintf(nombre, sizeof(nombre), "/%08X.bin", direccion);
        if (FILE* f = std::fopen((carpeta_resueltas + nombre).c_str(), "wb")) {
          const uint32_t cabecera[3] = {ancho, alto, formato};
          std::fwrite(cabecera, sizeof(cabecera), 1, f);
          std::fwrite(texeles.data(), 1, texeles.size(), f);
          std::fclose(f);
          ++guardadas;
        }
      }
      Resultado("resolved textures: %u saved to replay/resolved/\n", guardadas);
    }
    destinos.reset();  // saves the DKSH cache
  }
  std::free(memoria);
  return ok;
}

}  // namespace

int main(int, char**) {
  consoleInit(nullptr);
  mkdir("sdmc:/switch/fh1-nx", 0777);
  mkdir(kCarpeta, 0777);
  g_resultados = std::fopen((std::string(kCarpeta) + "/results.txt").c_str(), "w");
  // The renderer's own lines ([dk]: fence waits, deko3d errors, Fatal) go to log.txt too, not to the screen only.
  nfsmw::deko::FijarRegistro([](const char* linea) { fh1::replay::LogLine('D', linea); }, [] {});
  Resultado("FH1-nx frame replay 0.1.0\n");

  // 512 MB of guest memory and the dump: only an application (the Homebrew Menu started over a game, holding R) has
  // that much; an applet has about 400 MB.
  const AppletType tipo = appletGetAppletType();
  if (tipo != AppletType_Application && tipo != AppletType_SystemApplication) {
    Resultado("started as an applet: start the Homebrew Menu over a game (hold R while launching it) and run the\n"
              "replay from there. Press + to quit.\n");
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
      padUpdate(&pad);
      if (padGetButtonsDown(&pad) & HidNpadButton_Plus) {
        break;
      }
      consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 0;
  }

  apmInitialize();
  clkrstInitialize();
  ApmPerformanceMode modo = ApmPerformanceMode_Invalid;
  apmGetPerformanceMode(&modo);
  uint32_t original = 0;
  const bool con_original = R_SUCCEEDED(apmGetPerformanceConfiguration(modo, &original));
  if (modo == ApmPerformanceMode_Normal) {
    const ::Result rc = apmSetPerformanceConfiguration(modo, kConfiguracion);
    Resultado("handheld: asked for 0x%08X: %s\n", kConfiguracion, R_SUCCEEDED(rc) ? "accepted" : "refused");
    svcSleepThread(1'500'000'000LL);
  } else {
    Resultado("docked: clocks left as they are (the targets are handheld's)\n");
  }
  Resultado("clocks: CPU %.1f MHz, GPU %.1f MHz, memory %.1f MHz\n", Reloj(PcvModuleId_CpuBus) / 1e6,
            Reloj(PcvModuleId_GPU) / 1e6, Reloj(PcvModuleId_EMC) / 1e6);

  const bool ok = Reproducir();

  if (con_original && modo == ApmPerformanceMode_Normal) {
    apmSetPerformanceConfiguration(modo, original);
  }
  clkrstExit();
  apmExit();
  Resultado("%s\n", ok ? "done" : "failed");
  if (g_resultados) {
    std::fclose(g_resultados);
  }
  svcSleepThread(3'000'000'000LL);
  consoleExit(nullptr);
  return 0;
}
