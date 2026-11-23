// FH1-nx: the game's graphics system on deko3d (Step 3).
//
// The SDK's command processor (ShiftGlue's, with sa2-nx's Horizon layer) reads the ring and runs every packet the CPU
// can see (fences, waits, interrupts, register and memory writes), as it did for the null backend in Step 2. This
// subclass hands what it would draw to the deko3d renderer in src/renderer, the same requests the replay NRO's walker
// builds (tools/switch/replay/source/anillo.cpp): a draw with its shaders identified in the FH1 library, a resolve or
// clear, and the swap. The window is nfsmw-nx's deko3d provider and presenter (fh1_dk_presentador.h).
//
// Predicated tiling is drawn untiled (Pinyon Shift's fh1_untile_predicated_tiling, as in the replay): the base class
// already selects the packets that way when untile_select_all_ is set, and a later tile's draws are dropped here.

#pragma once

#include <array>
#include <atomic>
#include <thread>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/graphics/pipeline/shader/shader.h>

#include "fh1_hash_corto.h"

namespace fh1::deko {
class PaqueteGlsl;
}
namespace rex::graphics {
class Fh1FrameDump;
}
namespace fh1::nativo {
class DestinosNativos;
class ShadersNativos;
struct EntradaShader;
}  // namespace fh1::nativo

namespace fh1nx {

// true when the app should use this system (cvar fh1_renderer = "deko3d", the default on the Switch).
bool Deko3dActivo();

class Deko3dGraphicsSystem final : public rex::graphics::GraphicsSystem {
 public:
  Deko3dGraphicsSystem();
  ~Deko3dGraphicsSystem() override;

  std::string name() const override { return "deko3d"; }

 protected:
  void CreateProvider(bool with_presentation) override;
  std::unique_ptr<rex::graphics::CommandProcessor> CreateCommandProcessor() override;
};

class Deko3dCommandProcessor final : public rex::graphics::CommandProcessor {
 public:
  Deko3dCommandProcessor(Deko3dGraphicsSystem* graphics_system, rex::system::KernelState* kernel_state);
  ~Deko3dCommandProcessor() override;

  void IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width, uint32_t frontbuffer_height) override;

 protected:
  bool SetupContext() override;
  void ShutdownContext() override;

  void WriteRegister(uint32_t index, uint32_t value) override;
  void WriteRegistersFromMem(uint32_t start_index, uint32_t* base, uint32_t num_registers) override;
  void WriteRegistersHost(uint32_t start_index, const uint32_t* values, uint32_t num_registers) override;

  rex::graphics::Shader* LoadShader(rex::graphics::xenos::ShaderType shader_type, uint32_t guest_address,
                                    const uint32_t* host_address, uint32_t dword_count) override;
  bool IssueDraw(rex::graphics::xenos::PrimitiveType prim_type, uint32_t index_count,
                 IndexBufferInfo* index_buffer_info, bool major_mode_explicit) override;
  bool IssueCopy() override;
  void ExecuteIndirectBuffer(uint32_t ptr, uint32_t length) override;
  bool DropsLaterTileDraws() const override;
  // gpu_record_thread (the SDK's decoder / recorder split): see their definitions.
  bool SupportsRecordThread() const override;
  bool SupportsDecoderShaderIdentity() const override { return true; }
  rex::graphics::Shader* IdentifyShaderOnDecoder(rex::graphics::xenos::ShaderType shader_type, uint32_t guest_address,
                                                 const uint32_t* host_address, uint32_t dword_count) override;
  void OnIdentifiedShaderLoaded(rex::graphics::xenos::ShaderType shader_type, rex::graphics::Shader* shader) override;

  // The game's gamma ramp (the base class keeps the 256-entry table from the DC_LUT registers): handed to the
  // renderer, which applies it in its output pass as the Xbox 360's display does, at the next swap.
  void OnGammaRamp256EntryTableValueWritten() override { rampa_256_cambiada_.store(true, std::memory_order_relaxed); }
  void OnGammaRampPWLValueWritten() override { rampa_pwl_cambiada_.store(true, std::memory_order_relaxed); }

 private:
  // A loaded microcode and the library's entry for it (nullptr: the library does not have it).
  class ShaderDk final : public rex::graphics::Shader {
   public:
    ShaderDk(rex::graphics::xenos::ShaderType type, uint64_t hash, const uint32_t* dwords, uint32_t count,
             const fh1::nativo::EntradaShader* entrada)
        : Shader(type, hash, dwords, count), entrada(entrada) {}
    const fh1::nativo::EntradaShader* entrada;
  };

  // Generations the renderer caches by (fh1_nativo_peticion.h): bumped when a register range may have changed.
  void Tocar(uint32_t primero, uint32_t ultimo);
  void TocarUno(uint32_t indice);  // Tocar(indice, indice), inlined into WriteRegister (single writes: ~10 % of the recorder)
  int32_t PaseDeMosaico() const;
  ShaderDk* IdentificarShader(rex::graphics::xenos::ShaderType shader_type, uint32_t guest_address,
                              const uint32_t* host_address, uint32_t dword_count);
  bool grabador_por_fijar_ = false;  // gpu_record_thread: the recorder pins itself at its first swap
  uint32_t hilo_decodificador_ = 0;   // its kernel handle (libnx Handle): the thread that runs SetupContext (decodes; with the split, only that)
  uint64_t ticks_decodificador_ = 0, ticks_grabador_ = 0;  // their CPU ticks at the last swap

  Deko3dGraphicsSystem* sistema_;
  std::unique_ptr<fh1::deko::PaqueteGlsl> paquete_;
  std::unique_ptr<fh1::nativo::ShadersNativos> biblioteca_;
  std::unique_ptr<fh1::nativo::DestinosNativos> destinos_;
  std::unordered_map<uint64_t, std::unique_ptr<ShaderDk>> shaders_;
  // LoadShader: per (address, size, stage), the bytes last loaded there and their shader, and for vertex shaders the
  // versions loaded before (D3D patches a vertex shader's fetches for each vertex declaration, and alternates a few
  // of them at one address): the newest first.
  static constexpr size_t kVersionesVs = 4;
  struct UltimoCargado {
    struct Version {
      std::vector<uint32_t> crudo;
      ShaderDk* shader = nullptr;
    };
    std::array<Version, kVersionesVs> versiones;
    uint32_t fase = 0;  // the pixel shaders' sampled compare: the eighth of the program compared this time
  };
  // Pixel shaders load unpatched: a load whose sample matches the last bytes there is that shader (fh1_cargas_por_bytes
  // >= 2). The first kMuestrasCargaGuardia sampled compares compare everything too; one disagreement turns it off.
  static constexpr uint64_t kMuestrasCargaGuardia = 20000;
  // Written by the decoding thread (IdentificarShader), read by the report on the recording one (gpu_record_thread):
  // one writer, so a relaxed load and store (Sumar) instead of an atomic increment.
  std::atomic<bool> cargas_muestreo_{true};
  struct CuentasCargas {
    std::atomic<uint64_t> cargas{0}, por_muestra{0}, por_bytes{0}, por_version{0}, con_huella{0}, guardia{0};
  } cargas_;
  static void Sumar(std::atomic<uint64_t>& c) { c.store(c.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }
  std::unordered_map<uint64_t, UltimoCargado> ultimos_cargados_;
  fh1::nativo::CacheDirecta<uint64_t, UltimoCargado> cache_cargados_;  // in front of it (fh1_hash_corto.h)

  uint64_t generacion_vs_ = 1, generacion_constantes_vs_ = 1, generacion_constantes_ps_ = 1;
  uint64_t generacion_fetch_ = 1, generacion_encuadre_ = 1;
  // The vec4 constants written since the renderer last took them (PeticionDibujo::constantes_sucias): all at first.
  std::array<uint64_t, 8> constantes_sucias_{~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull, ~0ull};

  struct Cuentas {
    uint64_t dibujos = 0, copias = 0, mosaicos_saltados = 0, sin_vs = 0, sin_ps = 0, sin_destinos = 0;
    uint64_t shaders = 0, shaders_sin_identificar = 0, swaps = 0;
    // fh1_saltar_buffers_mosaico: later-tile buffers replaced by their effect, captured, and refused.
    uint64_t buffers_saltados = 0, palabras_saltadas = 0, buffers_capturados = 0, buffers_rechazados = 0;
    uint64_t rechazos_paquete = 0, rechazos_registro = 0, rechazos_dibujo = 0, rechazos_cambiado = 0, rechazos_bins = 0;
    uint64_t rechazos_espera = 0;  // replacements not made: a captured wait's condition was false
    uint64_t rechazos_rasgunos = 0;  // replacements not made: one of its scratch registers is written back now
    // Ring thread time inside later-tile buffers (the outermost one, nested ones included): what skipping them could save.
    uint64_t mosaico_ticks = 0, mosaico_buffers = 0, mosaico_palabras = 0;
    std::array<uint64_t, 128> rechazos_por_opcode{};  // the type-3 opcodes that refused a capture (EscanearBufferMosaico)
    std::map<uint32_t, uint64_t> rechazos_por_registro;  // registers below 0x2000 that refused a capture
  } cuentas_;

  // A later tile's indirect buffer replaced by its effect (fh1_saltar_buffers_mosaico). Untiled, a later tile draws
  // nothing (IssueDraw drops its draws), yet its buffers were decoded in full: about half the ring thread's packets,
  // register writes and shader loads (console frame dumps). A buffer that only sets registers, constants and shaders
  // and draws is captured once in a later tile: the registers it writes with their values at its end, the shaders it
  // left bound, its nested buffers and the guest memory its constant and shader loads read. Run again in a later tile
  // with the same entry predication state and the same bytes everywhere (one hash), it writes those values and binds
  // those shaders instead: the state after it is the one decoding it gives, since its writes are absolute and its draws
  // are dropped. A buffer with a resolve, a kept draw, an event, a wait, a memory write or a register below 0x2000
  // (scratch, coherency, gamma) is never replaced.
  // A WAIT_REG_MEM of a captured buffer: replacing the buffer by its effect needs the wait's condition true then.
  struct EsperaMosaico {
    bool memoria;        // a memory word (else a register)
    uint32_t direccion;  // the physical address with the endianness in its low 2 bits, or the register
    uint32_t referencia, mascara, funcion;
  };
  struct BufferMosaico {
    bool valido = false;
    bool predicado = false;  // has predicated packets: valid only with the bins of its capture
    bool cambia_bins = false;  // sets the bins itself: its end bins are restored
    uint32_t rasgunos = 0;  // scratch registers it writes (bit k: SCRATCH_REG0 + k), none written back at its capture
    uint32_t rechazos = 0;  // captures refused: from 4 on it is only decoded
    uint64_t huella = 0;
    uint64_t bin_select = 0, bin_mask = 0;
    std::vector<std::pair<uint32_t, uint32_t>> anidados;  // (address, dwords), in call order
    std::vector<std::pair<uint32_t, uint32_t>> fuentes;   // (physical address, bytes) of LOAD_ALU_CONSTANT and IM_LOAD
    std::vector<uint32_t> tramos;  // runs: first register, count, then the values in guest byte order
    rex::graphics::Shader* vs = nullptr;
    rex::graphics::Shader* ps = nullptr;
    bool carga_vs = false, carga_ps = false;
    uint64_t salida_bin_select = 0, salida_bin_mask = 0;
    std::vector<EsperaMosaico> esperas;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> escrituras;  // memory it writes (EVENT_WRITE_EXT): end bytes
  };
  struct CapturaMosaico {
    bool limpia = true;
    bool predicado = false, cambia_bins = false;
    uint32_t rasgunos = 0;
    uint32_t generacion = 0;
    std::vector<uint32_t> generaciones;  // per register: the capture that wrote it last
    std::vector<uint32_t> escritos;
    std::vector<std::pair<uint32_t, uint32_t>> anidados, fuentes;
    bool carga_vs = false, carga_ps = false;
    std::vector<EsperaMosaico> esperas;
    std::vector<std::pair<uint32_t, uint32_t>> escrituras;  // (physical address, bytes)
  };
  // Whether a captured wait's condition holds now (WAIT_REG_MEM's test, once, without waiting).
  bool EsperaCumplida(const EsperaMosaico& e);
  // Whether the buffer's packets are all of the kinds a replacement covers; notes its loads' sources.
  bool EscanearBufferMosaico(uint32_t ptr, uint32_t length);
  uint64_t HuellaBufferMosaico(uint32_t ptr, uint32_t length, const BufferMosaico& b) const;
  void MarcarEscritos(uint32_t primero, uint32_t cuantos) {
    if (capturando_) MarcarEscritosCaptura(primero, cuantos);
  }
  void MarcarEscritosCaptura(uint32_t primero, uint32_t cuantos);
  // The capture's effect written instead of decoding the buffer; false if its bytes, waits or scratch registers
  // keep it from replacing the decode (counted).
  bool ReemplazarBufferMosaico(uint32_t ptr, uint32_t length, const BufferMosaico& b);
  // Its two halves: whether the effect may be written now (scratch registers, waits; counted), and writing it.
  bool EfectoAplicable(const BufferMosaico& b);
  void AplicarEfecto(const BufferMosaico& b);
  // Decodes the buffer, capturing its effect into b; false if the capture was refused.
  bool CapturarBufferMosaico(uint32_t ptr, uint32_t length, BufferMosaico& b);
  // The capture's set-up, and its written registers as runs of end values (BufferMosaico::tramos' layout).
  void EmpezarCaptura();
  void TramosDeCaptura(std::vector<uint32_t>& tramos);
  static uint64_t PalabrasBufferMosaico(uint32_t length, const BufferMosaico& b);
  std::unordered_map<uint64_t, BufferMosaico> buffers_mosaico_;
  CapturaMosaico captura_;
  bool capturando_ = false;

  bool registros_rapidos_ = true;  // fh1_registros_rapidos, read in SetupContext
  uint64_t informe_swaps_ = 0;
  // Builds the renderer's 256-entry ramp from the PWL ramp or the table and sends it.
  void EnviarRampa(bool pwl);
  // fh1_capture_every: the front buffer to captures/ next to the NRO.
  void Capturar(uint32_t direccion, uint32_t formato_guest);

  std::atomic<bool> rampa_256_cambiada_{false};
  std::atomic<bool> rampa_pwl_cambiada_{false};
  bool rampa_pwl_en_uso_ = false;
  uint64_t rampas_enviadas_ = 0;
  std::array<std::array<uint16_t, 3>, 256> rampa_actual_{};
  uint32_t capturas_ = 0;
  std::vector<std::pair<uint32_t, uint32_t>> literales_deshacer_;
  // The GPU hang watchdog: no swap for 4 s (after the first) writes fh1nx_hang.txt next to the NRO at once (the log's
  // last lines are lost when a GPU hang forces a hard restart) and asks the renderer for its hang report.
  void Vigilar();
  std::thread vigia_;
  std::atomic<bool> vigia_parar_{false};
  std::atomic<uint64_t> ultimo_swap_ns_{0};
  std::atomic<uint64_t> swaps_atomicos_{0}, dibujos_atomicos_{0}, copias_atomicas_{0};
  // Where the command processor thread is (for the watchdog): a backend call, or between them ("packets"), and since
  // when. With rptr == wptr between packets it has run all the ring holds: the guest is waiting on something else.
  void Fase(const char* fase);
  // Diagnosis (the prologue race's hang): the title's process heap handle, the guest word at 0x832DF034, read back
  // as 0 in the hang. Checked after every draw, copy and swap; a change is logged with what just ran.
  void VigilarPalabra(const char* tras, uint32_t detalle);
  uint32_t palabra_vista_ = 0;
  bool palabra_iniciada_ = false;
  uint32_t cambios_palabra_ = 0;
  std::atomic<const char*> fase_{"setup"};
  std::atomic<uint64_t> fase_desde_ticks_{0};
  bool trazando_ = false;
  uint32_t copias_trazadas_ = 0;
  std::map<uint64_t, uint32_t> dibujos_trazados_;
  std::unordered_set<uint64_t> vs_ausentes_avisados_;
  // A frame dump made on the console (Pinyon Shift's Fh1FrameDump, the replay NRO's input): holding both stick clicks
  // (L3 + R3) records the next frame to captures/frame_<swap>.fh1frame, once a run. Guest memory is read as the CPU
  // holds it (the renderer never writes its resolves back), so a texture resolved in an earlier frame is what the
  // replay gets from that frame's resolve, as in a PC dump of a frame whose resolves it runs.
  // fh1_limite_fps: the swap waits for its slot (1/30 or 1/60 s after the previous one).
  void LimitarRitmo();
  uint64_t proximo_swap_ns_ = 0;
  uint64_t exceso_limite_ns_ = 0;  // the last slot's wake overshoot (fh1_dk_limite_precision), for the 10 s report
  uint64_t latencia_limite_ns_ = 0;  // how late the limiter's sleep wakes, averaged: the aim of the next wait
  void VolcadoAlSwap(uint32_t frontbuffer_ptr);
  void VolcadoDeDibujo(IndexBufferInfo* index_buffer_info);
  std::unique_ptr<rex::graphics::Fh1FrameDump> volcado_;
  uint32_t volcados_hechos_ = 0;   // L3 + R3 frame dumps made this session
  bool volcado_soltado_ = true;    // the sticks released since the last one
  // The swap of the frame an L3 + R3 dump records: Capturar saves the live front buffer and every resolved texture
  // there (captures/frame_<N>.bin, frame_<N>_res/), to compare stage by stage with the replay of the same dump.
  uint64_t captura_de_volcado_ = 0;
};

}  // namespace fh1nx
