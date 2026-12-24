// FH1-nx replay NRO: the dump's packets as the GPU's command processor runs them, handed to the renderer as draws and
// copies (what nfsmw-nx's front end, fh1_nativo_sistema.cpp, does with the game's ring).
//
// Kept: the register file and what writes it (type 0 and 1 packets, SET_CONSTANT and its variants,
// LOAD_ALU_CONSTANT, REG_RMW), the shader loads (IM_LOAD, IM_LOAD_IMMEDIATE: identified in the library), the bin mask
// and select, the draws (a draw in copy mode is a resolve) and the swap. The rest (waits, memory writes, events,
// queries) answers the CPU, which the replay does not have.
//
// Predicated tiling is drawn untiled by default, with Pinyon Shift's rules (fh1_untile_predicated_tiling, sdk-pinyon
// CommandProcessor::PredicatedOut and VulkanCommandProcessor::IssueDraw): the first tile's pass runs every object,
// except packets predicated on one later tile (they set that tile's window offset, scissor and resolve), and a later
// tile's draws, moved by a window offset, are dropped.

#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

#include "volcado.h"

namespace fh1::nativo {
class DestinosNativos;
class ShadersNativos;
struct EntradaShader;
}  // namespace fh1::nativo

namespace fh1::replay {

struct CuentasAnillo {
  uint64_t paquetes = 0;
  uint64_t dibujos = 0;          // handed to the renderer
  uint64_t copias = 0;           // resolves and clears handed to it
  uint64_t predicados_fuera = 0;  // packets the bin select drops
  uint64_t mosaicos_saltados = 0;  // later tiles' draws (untiled)
  uint64_t sin_vs = 0, sin_ps = 0;  // draws whose shader the library does not have
  uint64_t cargas_sin_identificar = 0;
  uint64_t swaps = 0;
  uint64_t opcodes_desconocidos = 0;
};

class Anillo {
 public:
  // alto_destilado: the screen height for untiled tiling, 0 to draw the tiles as the GPU does.
  Anillo(const Volcado& volcado, fh1::nativo::ShadersNativos& shaders, fh1::nativo::DestinosNativos& destinos,
         uint8_t* memoria, uint32_t alto_destilado);

  // One run of the frame from the dump's starting state (registers, shaders, bin mask and select).
  CuentasAnillo Reproducir();
  // The vertex shaders seen, with what the renderer keeps in each (PeticionDibujo::vs_entrada_cache): to be forgotten
  // when a renderer is destroyed.
  static void OlvidarShaders() {
    vertices_.clear();
    vistos_.clear();
    azar_ = semilla;
  }
  // The bench's --fuzz: before one draw in four, a state register, a fetch constant, a boolean word or the
  // primitive becomes another value seen there (or that value with a bit changed). The same seed makes the same draws,
  // so two versions of the renderer can be compared on orders of state the captures do not have. 0: off.
  static inline uint32_t semilla = 0;

 private:
  // The front end's shader object (ShaderDk): one per microcode, kept for the whole run.
  struct ShaderVertices {
    const fh1::nativo::EntradaShader* entrada = nullptr;
    const void* cache = nullptr;
    const void* dueno = nullptr;
  };
  static inline std::map<std::vector<uint32_t>, ShaderVertices> vertices_;
  void Escribir(uint32_t indice, uint32_t valor);
  void Tipo3(uint32_t cabecera, const uint32_t* cuerpo, uint32_t palabras);
  void CargarShader(uint32_t tipo, std::vector<uint32_t> microcodigo);
  bool PredicadoFuera(uint32_t cabecera, uint32_t opcode) const;
  int32_t PaseDeMosaico() const;
  void Dibujar();
  void Copiar();
  void Swap(const uint32_t* cuerpo, uint32_t palabras);

  const Volcado& volcado_;
  fh1::nativo::ShadersNativos& shaders_;
  fh1::nativo::DestinosNativos& destinos_;
  uint8_t* memoria_;
  uint32_t alto_destilado_;

  std::vector<uint32_t> registros_;
  uint64_t bin_mask_ = ~0ull, bin_select_ = ~0ull;
  const fh1::nativo::EntradaShader* vs_ = nullptr;
  const fh1::nativo::EntradaShader* ps_ = nullptr;
  std::pair<const std::vector<uint32_t>, ShaderVertices>* vs_objeto_ = nullptr;
  // The generations go on from frame to frame, as the console's: a renderer that lives through several replays must
  // not see an old number again with other contents.
  static inline uint64_t generacion_vs_ = 0, generacion_constantes_vs_ = 0, generacion_constantes_ps_ = 0;
  std::array<uint64_t, 8> constantes_sucias_{};  // PeticionDibujo::constantes_sucias
  static inline uint64_t generacion_fetch_ = 0, generacion_encuadre_ = 0;
  static inline uint64_t generacion_bucles_ = 0, generacion_booleanos_ = 0;
  void Azar();
  static inline uint32_t azar_ = 0;
  static inline std::unordered_map<uint32_t, std::vector<std::array<uint32_t, 6>>> vistos_;  // Azar: by first register
  uint32_t fetch_sucias_ = 0, estado_sucio_ = 0;  // PeticionDibujo::fetch_sucias_mask, estado_sucio_mask
  CuentasAnillo cuentas_;
};

}  // namespace fh1::replay
