// FH1-nx: the game's graphics system on deko3d (fh1_dk_graphics.h).

#include "fh1_dk_graphics.h"

#include <algorithm>
#include <bit>
#include <array>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <filesystem>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/graphics/fh1_frame_dump.h>
#include <rex/graphics/registers.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>
#include <rex/ui/presenter.h>

#include <switch.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include <xxhash.h>

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_shaders.h"
#include "fh1_dk_presentador.h"
#include "fh1_dk_render.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_peticion.h"
#include "fh1_nativo_shaders.h"

extern "C" bool RexSwitchPinCurrentThreadToCore(int core);  // the SDK's core/threading_switch.h
extern "C" void RexSwitchSystemCoreDescribe(char* out, size_t out_len);
extern "C" bool RexSwitchCoreIdleSample(int core, unsigned long long* idle_ticks, unsigned long long* at_ticks);

REXCVAR_DEFINE_INT32(fh1_hilo_comandos_nucleo, 1, "FH1",
                     "Core the GPU command thread is pinned to (-1: free over the process's cores)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(fh1_renderer, "deko3d", "FH1",
                      "deko3d: the native renderer (Step 3); null: the SDK's null backend (nothing drawn, Step 2)");
// The SDK's Switch profiler reads these by name (src/ui/switch_perf.cpp): stack sampling every 1 ms into
// logs/rex/rex_profile.log, for finding where a thread spins (sa2-nx defines them in its app the same way).
REXCVAR_DEFINE_BOOL(switch_profile_stacks, false, "FH1",
                    "Sample every thread's stack each 1 ms into the profile report (slows the game a little)");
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
REXCVAR_DEFINE_BOOL(fh1_saltar_buffers_mosaico, false, "FH1",
                    "Untiled predicated tiling: a later tile's indirect buffer that only sets state and draws, and "
                    "whose bytes and loaded memory repeat a capture, is replaced by the registers and shaders it "
                    "leaves instead of decoded (its draws are dropped anyway)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_mosaico_registros_sin_efecto, true, "FH1",
                    "fh1_saltar_buffers_mosaico: a buffer that writes WAIT_UNTIL or a scratch register not written "
                    "back (SCRATCH_UMSK) can still be captured (false: refused, as before 2026-10-28)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_capture_trace, true, "FH1",
                    "With fh1_capture_every: log every resolve and the draws per tile pass of the frame before each "
                    "capture from the second on");
REXCVAR_DEFINE_BOOL(fh1_capture_resolved, true, "FH1",
                    "With fh1_capture_every: each capture from the second on also saves every resolved texture "
                    "(swap<N>_res/)");
// Predicated tiling drawn untiled, as in the replay: the guest screen height, 0 to draw the tiles as the GPU does.
// Defined by the SDK's Vulkan backend (compiled into the Switch build too), default 720.
namespace fh1::video_nativo {
void AlSwap(uint64_t ultimo_gpu_ns);  // fh1_video_nativo.cpp
}
REXCVAR_DECLARE(int32_t, fh1_untile_height);
// The FPS cap (src/renderer/fh1_ajustes_graficos.cpp): "30", "60" or "unlimited".
REXCVAR_DECLARE(std::string, fh1_limite_fps);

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
  // FH1-nx: the command thread floated over the three cores and lost its cache on each move (renut-nx banjo_ring_core).
  char nucleos[192];
  RexSwitchSystemCoreDescribe(nucleos, sizeof(nucleos));
  REXLOG_INFO("{}", nucleos);
  const int32_t nucleo = REXCVAR_GET(fh1_hilo_comandos_nucleo);
  if (nucleo >= 0) {
    REXLOG_INFO("Command thread on core {}: {}", nucleo, RexSwitchPinCurrentThreadToCore(nucleo) ? "pinned" : "refused");
  }
  // The settings the output pass reads while playing (fh1_antialiasing, fh1_posproceso*): without this they were
  // never read, and FXAA could not be turned on.
  fh1::ajustes::VigilarAjustesEnVivo();
  const uint32_t alto = uint32_t(std::max(0, REXCVAR_GET(fh1_untile_height)));
  untile_tiling_ = alto != 0;
  untile_select_all_ = untile_tiling_;
  registros_rapidos_ = REXCVAR_GET(fh1_registros_rapidos);  // read once: a static local is an atomic guard per call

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
  return uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
// Sets the phase for a backend call and goes back to "packets" when it returns.
}  // namespace

void Deko3dCommandProcessor::VigilarPalabra(const char* tras, uint32_t detalle) {
  const uint32_t valor = rex::byte_swap(*memory_->TranslateVirtual<const uint32_t*>(0x832DF034));
  if (!palabra_iniciada_) {
    palabra_iniciada_ = true;
    palabra_vista_ = valor;
    REXLOG_INFO("[fh1-dk] watch: guest 832DF034 (the process heap handle) = {:08X}", valor);
    return;
  }
  if (valor != palabra_vista_ && cambios_palabra_++ < 32) {
    REXLOG_ERROR("[fh1-dk] watch: guest 832DF034 changed {:08X} -> {:08X}, seen after {} ({:08X}), swap {}, draw {}, "
                 "copy {}",
                 palabra_vista_, valor, tras, detalle, cuentas_.swaps, cuentas_.dibujos, cuentas_.copias);
  }
  palabra_vista_ = valor;
}

void Deko3dCommandProcessor::Fase(const char* fase) {
  fase_.store(fase, std::memory_order_relaxed);
  // The system tick (a register read): steady_clock::now was 1.1 % of the ring thread at a few calls a draw.
  fase_desde_ticks_.store(armGetSystemTick(), std::memory_order_relaxed);
}

void Deko3dCommandProcessor::Vigilar() {
  using Reloj = std::chrono::steady_clock;
  uint64_t avisado_en = 0;
  while (!vigia_parar_.load()) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const uint64_t ultimo = ultimo_swap_ns_.load();
    const uint64_t ahora = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                        Reloj::now().time_since_epoch()).count());
    if (!ultimo || ahora - ultimo < 4'000'000'000ull || avisado_en == ultimo) {
      continue;
    }
    avisado_en = ultimo;
    const std::filesystem::path ruta = rex::filesystem::GetExecutableFolder() / "fh1nx_hang.txt";
    if (FILE* f = std::fopen(ruta.string().c_str(), "a")) {
      std::fprintf(f, "no swap for %.1f s after swap %llu: %llu draws and %llu copies handed to the renderer so far\n",
                   double(ahora - ultimo) / 1e9, (unsigned long long)swaps_atomicos_.load(),
                   (unsigned long long)dibujos_atomicos_.load(), (unsigned long long)copias_atomicas_.load());
      std::fprintf(f, "command processor: in %s for %.1f s; ring read %u, write %u\n", fase_.load(),
                   double(armTicksToNs(armGetSystemTick() - fase_desde_ticks_.load())) / 1e9, read_ptr_index_, write_ptr_index_.load());
      std::fclose(f);
    }
    REXLOG_ERROR("[fh1-dk] watchdog: no swap for {:.1f} s; command processor in {} for {:.1f} s, ring read {} write {}; "
                 "renderer hang report follows",
                 double(ahora - ultimo) / 1e9, fase_.load(), double(armTicksToNs(armGetSystemTick() - fase_desde_ticks_.load())) / 1e9,
                 read_ptr_index_, write_ptr_index_.load());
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
  }
  if (primero < 0x2400 && ultimo >= 0x2000) {
    ++generacion_encuadre_;
  }
}

void Deko3dCommandProcessor::WriteRegister(uint32_t index, uint32_t value) {
  if (index < gr::RegisterFile::kRegisterCount && register_file_->values[index] != value) {
    Tocar(index, index);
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
  CommandProcessor::WriteRegistersHost(start_index, values, num_registers);
}

// ---- Shaders

gr::Shader* Deko3dCommandProcessor::LoadShader(gr::xenos::ShaderType shader_type, uint32_t guest_address,
                                               const uint32_t* host_address, uint32_t dword_count) {
  Fase("shader load");
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  (void)guest_address;
  const bool vertices = shader_type == gr::xenos::ShaderType::kVertex;
  if (vertices) {
    ++generacion_vs_;  // every VS load: D3D patches the microcode (fh1_nativo_peticion.h)
  }
  if (capturando_) {
    (vertices ? captura_.carga_vs : captura_.carga_ps) = true;
  }
  // The same program reloaded from the same address (most of the ~3,900 loads a frame): its bytes compared with the
  // ones that address held last time instead of hashed (XXH3 over ~0.7 KB a load was a few ms a frame at 1 GHz).
  // Any byte that differs (D3D's patches of a vertex shader's fetches) takes the hash below.
  const uint64_t direccion = (uint64_t(guest_address) << 32) | (uint64_t(dword_count) << 1) | (vertices ? 1 : 0);
  // Inline loads (IM_LOAD_IMMEDIATE) are keyed by where they sit in the ring, which moves: the map is emptied when it
  // grows past 4,096 addresses (each holds a copy of its microcode).
  if (ultimos_cargados_.size() > 4096) {
    ultimos_cargados_.clear();
    cache_cargados_.Vaciar();
  }
  const uint64_t hash_direccion = decltype(cache_cargados_)::HashDe(direccion);
  UltimoCargado* encontrado = cache_cargados_.Buscar(direccion, hash_direccion);
  if (!encontrado) {
    encontrado = &ultimos_cargados_[direccion];
    cache_cargados_.Poner(direccion, hash_direccion, encontrado);
  }
  UltimoCargado& ultimo = *encontrado;
  static const int32_t por_bytes = REXCVAR_GET(fh1_cargas_por_bytes);
  ++cargas_.cargas;
  const size_t bytes = size_t(dword_count) * 4;
  if (por_bytes >= 1) {
    UltimoCargado::Version& ultima = ultimo.versiones[0];
    if (ultima.shader && ultima.crudo.size() == dword_count) {
      // A pixel shader by a sample of its words (it loads unpatched: the same address holds the same program until
      // the game puts another one there, which changes the sample).
      if (!vertices && por_bytes >= 2 && cargas_muestreo_) {
        const uint32_t* a = ultima.crudo.data();
        const uint32_t n = dword_count;
        const uint32_t borde = std::min<uint32_t>(n, 16);
        bool igual = std::memcmp(a, host_address, borde * 4) == 0 &&
                     std::memcmp(a + n - borde, host_address + n - borde, borde * 4) == 0;
        ultimo.fase = (ultimo.fase + 1) & 7;
        for (uint32_t i = ultimo.fase * 16; igual && i < n; i += 128) {
          const uint32_t m = std::min<uint32_t>(16, n - i);
          igual = std::memcmp(a + i, host_address + i, m * 4) == 0;
        }
        if (igual && cargas_.guardia < kMuestrasCargaGuardia) {
          ++cargas_.guardia;
          if (std::memcmp(a, host_address, bytes) != 0) {
            cargas_muestreo_ = false;
            igual = false;
            REXLOG_WARN("[fh1-dk] shader loads: the SAMPLE of the pixel shader at {:08X} ({} dwords) missed a "
                        "difference the whole compare saw, after {} sampled compares: sampling is turned OFF",
                        guest_address, dword_count, cargas_.guardia);
          }
        }
        if (igual) {
          ++cargas_.por_muestra;
          return ultima.shader;
        }
      } else if (std::memcmp(ultima.crudo.data(), host_address, bytes) == 0) {
        ++cargas_.por_bytes;
        return ultima.shader;
      }
    }
    // A vertex shader's earlier version at this address (D3D alternating its patches): moved to the front.
    for (size_t v = 1; vertices && v < kVersionesVs; ++v) {
      UltimoCargado::Version& version = ultimo.versiones[v];
      if (version.shader && version.crudo.size() == dword_count &&
          std::memcmp(version.crudo.data(), host_address, bytes) == 0) {
        std::rotate(ultimo.versiones.begin(), ultimo.versiones.begin() + std::ptrdiff_t(v),
                    ultimo.versiones.begin() + std::ptrdiff_t(v) + 1);
        ++cargas_.por_version;
        return ultimo.versiones[0].shader;
      }
    }
  }
  ++cargas_.con_huella;
  // The guest's microcode (big-endian), hashed as stored, with the type: the same bytes load thousands of times.
  const uint64_t hash = XXH3_64bits(host_address, bytes) ^ (vertices ? 0 : 0x9E3779B97F4A7C15ull);
  auto it = shaders_.find(hash);
  if (it == shaders_.end()) {
    auto shader = std::make_unique<ShaderDk>(shader_type, hash, host_address, dword_count, nullptr);
    if (biblioteca_) {
      shader->entrada = biblioteca_->Identificar(
          vertices, std::span<const uint32_t>(shader->ucode_dwords(), shader->ucode_dword_count()));
    }
    ++cuentas_.shaders;
    if (!shader->entrada) {
      ++cuentas_.shaders_sin_identificar;
    }
    it = shaders_.emplace(hash, std::move(shader)).first;
  }
  // The newest version first; a pixel shader keeps only it, a vertex shader its last kVersionesVs.
  if (vertices) {
    std::rotate(ultimo.versiones.begin(), ultimo.versiones.end() - 1, ultimo.versiones.end());
  }
  ultimo.versiones[0].crudo.assign(host_address, host_address + dword_count);
  ultimo.versiones[0].shader = it->second.get();
  return it->second.get();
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
  // Below 0x2000 only the registers whose store has no effect beyond their value: the coherency registers, WAIT_UNTIL
  // (CommandProcessor::WriteRegister only stores it) and the scratch registers while SCRATCH_UMSK keeps them from
  // being written back to memory (FH1 writes SCRATCH_REG6 2-4 times a draw, never written back: the replay checks
  // the mask again, BufferMosaico::rasgunos).
  bool sin_efecto = primero < 0x2000;
  static const bool rasgunos = REXCVAR_GET(fh1_mosaico_registros_sin_efecto);
  for (uint32_t i = primero; sin_efecto && i < primero + cuantos; ++i) {
    if (RegistroDeCoherencia(i)) continue;
    if (!rasgunos) {
      sin_efecto = false;
    } else if (i == gr::XE_GPU_REG_WAIT_UNTIL) {
      continue;
    } else if (RegistroDeRasguno(i)) {
      const uint32_t bit = 1u << (i - gr::XE_GPU_REG_SCRATCH_REG0);
      sin_efecto = !(register_file_->values[gr::XE_GPU_REG_SCRATCH_UMSK] & bit);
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
          captura_.fuentes.emplace_back(rex::byte_swap(cuerpo[0]) & 0x3FFFFFFF,
                                        (rex::byte_swap(cuerpo[2]) & 0xFFF) * 4);
          break;
        case gr::xenos::PM4_IM_LOAD: {
          if (n < 2 || i + 2 >= length) return false;
          const uint32_t tipo_direccion = rex::byte_swap(cuerpo[0]);
          (tipo_direccion & 3) == 0 ? captura_.carga_vs = true : captura_.carga_ps = true;
          captura_.fuentes.emplace_back(tipo_direccion & ~3u, (rex::byte_swap(cuerpo[1]) & 0xFFFF) * 4);
          break;
        }
        case gr::xenos::PM4_INVALIDATE_STATE:  // no effect here
        case gr::xenos::PM4_EVENT_WRITE:       // VGT_EVENT_INITIATOR, captured as a register write
          break;
        case gr::xenos::PM4_EVENT_WRITE_EXT:   // the same, and fixed screen extents (12 bytes) written to memory
          if (n < 2 || i + 2 >= length) return false;
          captura_.escrituras.emplace_back(rex::byte_swap(cuerpo[1]) & ~3u & 0x1FFFFFFFu, 12);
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
          (rex::byte_swap(cuerpo[0]) & 3) == 0 ? captura_.carga_vs = true : captura_.carga_ps = true;
          break;
        default:
          ++cuentas_.rechazos_paquete;
          ++cuentas_.rechazos_por_opcode[(paquete >> 8) & 0x7F];
          return false;  // events, waits, memory writes, interrupts, swaps, queries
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
    valor = register_file_->values[e.direccion];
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

uint64_t Deko3dCommandProcessor::HuellaBufferMosaico(uint32_t ptr, uint32_t length, const BufferMosaico& b) const {
  uint64_t h = XXH3_64bits(memory_->TranslatePhysical(ptr), size_t(length) * 4);
  for (const auto& [direccion, palabras] : b.anidados) {
    h = XXH3_64bits_withSeed(memory_->TranslatePhysical(direccion), size_t(palabras) * 4, h);
  }
  for (const auto& [direccion, bytes] : b.fuentes) {
    h = XXH3_64bits_withSeed(memory_->TranslatePhysical(direccion), bytes, h);
  }
  return h;
}

// gpu_skip_later_tiles (SDK): IssueDraw below drops a later tile's draws exactly then; not while a dump records them.
bool Deko3dCommandProcessor::DropsLaterTileDraws() const {
  return untile_tiling_ && REXCVAR_GET(fh1_untile_height) > 0 && !volcado_;
}

void Deko3dCommandProcessor::ExecuteIndirectBuffer(uint32_t ptr, uint32_t length) {
  // The outermost buffer entered in a later tile is timed, at any depth (the [fh1-dk] later-tile time line every 600
  // swaps); the buffers nested in it are inside its time.
  static thread_local bool midiendo = false;
  struct Medida {
    Cuentas* c = nullptr;
    uint64_t desde = 0;
    ~Medida() {
      if (c) {
        c->mosaico_ticks += armGetSystemTick() - desde;
        midiendo = false;
      }
    }
  } medida;
  if (!midiendo && untile_tiling_ && PaseDeMosaico() > 0) {
    midiendo = true;
    medida.c = &cuentas_;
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
  static const bool activo = REXCVAR_GET(fh1_saltar_buffers_mosaico);
  if (!activo || !untile_tiling_ || REXCVAR_GET(fh1_untile_height) <= 0 || volcado_ || PaseDeMosaico() <= 0) {
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    return;
  }
  // By address and size: the later tiles of a pass run the same buffers. One with predicated packets runs by the bins
  // it is entered with (PredicatedOut), so its capture serves only the same bins (checked below).
  const uint64_t clave = ((uint64_t(ptr) << 32) | length) ^ (uint64_t(untile_select_all_) << 63);
  if (buffers_mosaico_.size() > 8192) {
    buffers_mosaico_.clear();
  }
  BufferMosaico& b = buffers_mosaico_[clave];
  if (b.rechazos >= 4) {  // never replaceable so far: decoded without the capture's cost
    CommandProcessor::ExecuteIndirectBuffer(ptr, length);
    return;
  }
  bool repetido = false;
  if (b.valido && (!b.predicado || (b.bin_select == bin_select_ && b.bin_mask == bin_mask_))) {
    repetido = HuellaBufferMosaico(ptr, length, b) == b.huella;
    if (!repetido) ++cuentas_.rechazos_cambiado;
    // Its scratch registers: replaced only while none of them is written back to memory.
    if (repetido && (b.rasgunos & register_file_->values[gr::XE_GPU_REG_SCRATCH_UMSK])) {
      repetido = false;
      ++cuentas_.rechazos_rasgunos;
    }
    // Its waits: each condition true now, or the buffer is decoded (and waits) as it is.
    for (const EsperaMosaico& e : b.esperas) {
      if (repetido && !EsperaCumplida(e)) {
        repetido = false;
        ++cuentas_.rechazos_espera;
      }
    }
  } else if (b.valido) {
    ++cuentas_.rechazos_bins;
  }
  if (repetido) {
    const uint32_t* t = b.tramos.data();
    const uint32_t* fin = t + b.tramos.size();
    while (t < fin) {
      const uint32_t primero = t[0], cuantos = t[1];
      WriteRegistersFromMem(primero, const_cast<uint32_t*>(t + 2), cuantos);
      t += 2 + cuantos;
    }
    if (b.carga_vs) {
      ++generacion_vs_;
      active_vertex_shader_ = b.vs;
    }
    if (b.carga_ps) {
      active_pixel_shader_ = b.ps;
    }
    if (b.cambia_bins) {
      bin_select_ = b.salida_bin_select;
      bin_mask_ = b.salida_bin_mask;
    }
    for (const auto& [direccion, bytes] : b.escrituras) {
      std::memcpy(memory_->TranslatePhysical(direccion), bytes.data(), bytes.size());
    }
    ++cuentas_.buffers_saltados;
    cuentas_.palabras_saltadas += length;
    for (const auto& [direccion, palabras] : b.anidados) {
      cuentas_.palabras_saltadas += palabras;
    }
    return;
  }
  // Decode it, capturing its effect.
  const uint64_t entrada_select = bin_select_, entrada_mask = bin_mask_;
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
  c.fuentes.clear();
  c.esperas.clear();
  c.escrituras.clear();
  c.carga_vs = c.carga_ps = false;
  c.predicado = c.cambia_bins = false;
  c.rasgunos = 0;
  c.limpia = true;
  c.limpia = EscanearBufferMosaico(ptr, length);
  capturando_ = true;
  CommandProcessor::ExecuteIndirectBuffer(ptr, length);
  capturando_ = false;
  b.valido = false;
  if (!c.limpia) {
    ++cuentas_.buffers_rechazados;
    ++b.rechazos;
    return;
  }
  b.predicado = c.predicado;
  b.cambia_bins = c.cambia_bins;
  b.rasgunos = c.rasgunos;
  b.bin_select = entrada_select;
  b.bin_mask = entrada_mask;
  b.anidados = c.anidados;
  b.fuentes = c.fuentes;
  b.esperas = c.esperas;
  b.escrituras.clear();
  for (const auto& [direccion, bytes] : c.escrituras) {  // the bytes as the decode left them
    const uint8_t* origen = memory_->TranslatePhysical<const uint8_t*>(direccion);
    b.escrituras.emplace_back(direccion, std::vector<uint8_t>(origen, origen + bytes));
  }
  b.carga_vs = c.carga_vs;
  b.carga_ps = c.carga_ps;
  b.vs = active_vertex_shader_;
  b.ps = active_pixel_shader_;
  b.salida_bin_select = bin_select_;
  b.salida_bin_mask = bin_mask_;
  // The written registers as runs of their end values, in guest byte order (WriteRegistersFromMem's input).
  std::sort(c.escritos.begin(), c.escritos.end());
  b.tramos.clear();
  for (size_t k = 0; k < c.escritos.size();) {
    size_t f = k + 1;
    while (f < c.escritos.size() && c.escritos[f] == c.escritos[f - 1] + 1) {
      ++f;
    }
    b.tramos.push_back(c.escritos[k]);
    b.tramos.push_back(uint32_t(f - k));
    for (size_t j = k; j < f; ++j) {
      b.tramos.push_back(rex::byte_swap(register_file_->values[c.escritos[j]]));
    }
    k = f;
  }
  b.huella = HuellaBufferMosaico(ptr, length, b);
  b.valido = true;
  ++cuentas_.buffers_capturados;
}

// ---- Draws, resolves, swaps

int32_t Deko3dCommandProcessor::PaseDeMosaico() const {
  const uint32_t select = uint32_t(bin_select());
  if (select == 0xFFFFFFFFu || !(select & 0x7FFFFFFFu)) {
    return -1;
  }
  return int32_t(__builtin_ctz(select & 0x7FFFFFFFu) / 2);
}

bool Deko3dCommandProcessor::IssueDraw(gr::xenos::PrimitiveType prim_type, uint32_t index_count,
                                       IndexBufferInfo* index_buffer_info, bool major_mode_explicit) {
  Fase("draw");
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  (void)prim_type;
  (void)index_count;
  (void)index_buffer_info;
  (void)major_mode_explicit;
  const uint32_t* r = register_file_->values;
  if ((r[kRegModeControl] & 0x7) == 6) {  // copy mode: a resolve and/or a clear
    if (capturando_ && captura_.limpia) ++cuentas_.rechazos_dibujo;
    captura_.limpia = false;
    return IssueCopy();
  }
  VolcadoDeDibujo(index_buffer_info);
  if (!destinos_) {
    ++cuentas_.sin_destinos;
    return true;
  }
  const uint32_t alto = untile_tiling_ ? uint32_t(std::max(0, REXCVAR_GET(fh1_untile_height))) : 0;
  if (alto) {
    // A later tile's draw: the first tile drew its objects over the whole height.
    const int32_t ventana_y = int32_t(((r[kRegWindowOffset] >> 16) & 0x7FFF) << 17) >> 17;
    if (ventana_y && PaseDeMosaico() != 0) {
      ++cuentas_.mosaicos_saltados;
      ++untile_skipped_draws_;
      return true;
    }
  }
  if (capturando_ && captura_.limpia) ++cuentas_.rechazos_dibujo;
  captura_.limpia = false;  // a draw that is kept: its buffer is never replaced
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
  // The shaders' literals Renut's XenosRecomp reads from their constant registers, for this draw only.
  literales_deshacer_.clear();
  auto escribir = [this](uint32_t indice, uint32_t valor) { WriteRegister(indice, valor); };
  fh1::nativo::PonerLiterales(vs->entrada, r, literales_deshacer_, escribir);
  if (ps) {
    fh1::nativo::PonerLiterales(ps->entrada, r, literales_deshacer_, escribir);
  }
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
  peticion.generacion_encuadre = generacion_encuadre_;
  peticion.alto_destilado = alto;
  peticion.primer_mosaico = alto && PaseDeMosaico() == 0;
  destinos_->Dibujar(peticion);
  ++cuentas_.dibujos;
  VigilarPalabra("a draw", 0);
  for (auto it = literales_deshacer_.rbegin(); it != literales_deshacer_.rend(); ++it) {
    WriteRegister(it->first, it->second);
  }
  if (trazando_) {
    // Per (tile pass, window offset, color target base): how the traced frame's draws are spread.
    const uint64_t clave = (uint64_t(uint32_t(PaseDeMosaico() + 1)) << 48) | (uint64_t(r[kRegWindowOffset]) << 16) |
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
                r.pa_sc_window_scissor_br, bin_mask(), bin_select(), PaseDeMosaico(), r.fetch_vertices[0],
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
  // L3 + R3 dumps the next frame; each new press (the sticks released in between) another, up to kMaxVolcados a
  // session (each is about 75 MB on the SD card).
  constexpr uint32_t kMaxVolcados = 8;
  if (volcados_hechos_ >= kMaxVolcados) {
    return;
  }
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
  ++volcados_hechos_;
  std::error_code error;
  const std::filesystem::path carpeta = rex::filesystem::GetExecutableFolder() / "captures";
  std::filesystem::create_directories(carpeta, error);
  const uint64_t cuadro = cuentas_.swaps + 2;  // begins at the next swap, ends at its own
  volcado_ = std::make_unique<gr::Fh1FrameDump>(*this, *register_file_, *memory_,
                                                std::make_unique<EspejoCpu>(*memory_), cuadro,
                                                carpeta / ("frame_" + std::to_string(cuadro) + ".fh1frame"));
  captura_de_volcado_ = cuadro;
  REXLOG_INFO("[fh1-dk] L3 + R3: dumping frame {} to captures/frame_{}.fh1frame ({} of {} this session); its front "
              "buffer and resolved textures to captures/frame_{}.bin and frame_{}_res/",
              cuadro, cuadro, volcados_hechos_, kMaxVolcados, cuadro, cuadro);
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
  const uint64_t periodo = limite == "30" ? 1'000'000'000ull / 30 : limite == "60" ? 1'000'000'000ull / 60 : 0;
  uint64_t ahora = AhoraNs();
  if (periodo && proximo_swap_ns_ > ahora && proximo_swap_ns_ - ahora <= periodo) {
    std::this_thread::sleep_for(std::chrono::nanoseconds(proximo_swap_ns_ - ahora));
    ahora = AhoraNs();
  }
  // From the slot when on time (no drift), from now when late or after a change of cap.
  proximo_swap_ns_ = periodo ? (proximo_swap_ns_ + periodo > ahora ? proximo_swap_ns_ : ahora) + periodo : 0;
}

void Deko3dCommandProcessor::IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width,
                                       uint32_t frontbuffer_height) {
  Fase("swap (present)");
  if (destinos_) {  // the movies' CPU boost, from the GPU time of the works finished since the last swap
    static uint64_t ns_previos = 0, ultimo_ns = 0;
    uint64_t ns = 0, trabajos = 0;
    destinos_->TiempoGpu(ns, trabajos);
    if (ns > ns_previos) {
      ultimo_ns = ns - ns_previos;
      ns_previos = ns;
    }
    fh1::video_nativo::AlSwap(ultimo_ns);
  }
  struct Fin { Deko3dCommandProcessor* c; ~Fin() { c->Fase("packets"); } } fin_fase{this};
  LimitarRitmo();
  ++cuentas_.swaps;
  swaps_atomicos_.store(cuentas_.swaps);
  dibujos_atomicos_.store(cuentas_.dibujos);
  copias_atomicas_.store(cuentas_.copias);
  ultimo_swap_ns_.store(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch()).count()));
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
    static unsigned long long idle_antes = 0, en_antes = 0;
    unsigned long long idle = 0, en = 0;
    if (RexSwitchCoreIdleSample(3, &idle, &en)) {
      if (en_antes && en > en_antes) {
        REXLOG_INFO("[fh1-dk] core 3 idle: {:.0f} %", 100.0 * double(idle - idle_antes) / double(en - en_antes));
      }
      idle_antes = idle;
      en_antes = en;
    }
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
    REXLOG_INFO("[fh1-dk] shader loads: {} in total; {} pixel shaders by a sample (sampling {}, {} checked whole), {} by "
                "their bytes, {} vertex shaders by an earlier version, {} hashed",
                cargas_.cargas, cargas_.por_muestra, cargas_muestreo_ ? "on" : "OFF", cargas_.guardia,
                cargas_.por_bytes, cargas_.por_version, cargas_.con_huella);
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
