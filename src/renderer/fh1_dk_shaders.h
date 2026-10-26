// FH1-nx: the game shaders for the deko3d renderer, from the GLSL package (tools/deko3d_shader_package.py, "BDKG").
//
// nfsmw-nx's RenderDk takes SPIR-V from its own library and specializes it with one constant (id 0). FH1's shaders
// are Renut's XenosRecomp translation (docs/architecture.md, "What the code is built from"), already GLSL for uam,
// one per container hash, with sa2-nx's variant scheme: a variant is the same text with
// "#define SPIRV_CROSS_CONSTANT_ID_<id> <value>u" after its #version line, for each constant the shader declares
// whose value differs from its default (plume_deko3d.cpp, loadVariant). Same text, same DKSH as sa2-nx would make.
//
// Ids (tools/deko3d_glsl_opt.py, sa2-nx render/pipeline.cpp): 900 blend skip, 901 output trim, 902 trim poison,
// 903 alpha function + 1, 904 tessellation kind + 1, 905 vertex outputs the pixel shader reads, 906 pixel inputs the
// vertex shader writes as zero, 907 early hoist, 908 texture sizes, 909 early Z, 910 32 GPRs, 911 light branch,
// 912 null pixel shader; 1000 + n the Xenos boolean constant n.
//
// Pure C++ with zstd: built for the PC (the host test, tools/switch/replay/test) and the Switch.

#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct ZSTD_DCtx_s;
struct ZSTD_DDict_s;

namespace fh1::deko {

inline constexpr uint32_t kConstanteBooleanos = 1000;

struct ConstanteEspecializacion {
  uint32_t id = 0;
  uint32_t valor = 0;
};

class PaqueteGlsl {
 public:
  struct Entrada {
    uint64_t hash = 0;
    uint32_t desplazamiento = 0, comprimido = 0, bytes = 0;
    uint32_t etapa = 0;          // DkStage: 0 vertex, 4 fragment
    uint32_t booleanos[8] = {};  // bit n: the shader declares constant 1000 + n
    bool vertices() const { return etapa == 0; }
  };
  static_assert(sizeof(Entrada) == 56, "tools/deko3d_shader_package.py's entry");

  PaqueteGlsl() = default;
  PaqueteGlsl(const PaqueteGlsl&) = delete;
  PaqueteGlsl& operator=(const PaqueteGlsl&) = delete;
  ~PaqueteGlsl();

  // Replaces the content with the file's. false (and empty) if it is not a package this reads; `motivo` says why.
  bool Cargar(std::vector<uint8_t> archivo, std::string& motivo);
  bool Cargar(const std::filesystem::path& ruta, std::string& motivo);

  // nullptr if the package does not have it. Valid until the next Cargar.
  const Entrada* Buscar(uint64_t hash) const;
  // The shader's GLSL; empty if its data is damaged. Thread-safe (one decompression context, locked).
  std::string Glsl(const Entrada& entrada) const;

  std::span<const Entrada> entradas() const { return entradas_; }

 private:
  void Vaciar();

  std::vector<uint8_t> archivo_;
  std::span<const Entrada> entradas_;
  const uint8_t* datos_ = nullptr;
  ZSTD_DDict_s* diccionario_ = nullptr;
  mutable std::mutex mutex_;
  ZSTD_DCtx_s* contexto_ = nullptr;
};

// The specialization constants the GLSL declares, with their defaults, sorted by id (plume's parseSpecDefaults).
std::vector<ConstanteEspecializacion> ConstantesDeclaradas(std::string_view glsl);

// A variant's text: `glsl` with a define after its first line for each declared constant (`declaradas`, from
// ConstantesDeclaradas) whose value in `valores` differs from its default. Constants the shader does not declare
// are ignored, so one list serves both stages. Also returns the text's FNV-1a 64 (plume's variant key) in `clave`.
std::string Variante(std::string_view glsl, std::span<const ConstanteEspecializacion> declaradas,
                     std::span<const ConstanteEspecializacion> valores, uint64_t* clave = nullptr);

uint64_t Fnv1a64(std::string_view texto);

// ---- Vertex inputs as the draw's fetches deliver them
//
// A translated vertex shader reads each input with its container's fetch swizzle, as if Renut's input layout had
// decoded the element from the vertex declaration. On the ring the game's Direct3D has patched every fetch for the
// bound declaration instead (format, and a swizzle that undoes the memory order: 16-bit pairs swapped, D3DCOLOR's
// BGRA, 0 or 1 for a missing component). The draw binds the data as the patched fetch reads it, and the variant
// rebuilds the input the shader expects: input[c] = data[remap[c]] (nfsmw-nx did it in the shader with a uniform
// table, g_InputRemap; FH1's GLSL has none, and a swizzle in the text costs nothing on the GPU). Packed formats with
// no deko3d attribute arrive as one uint and are decoded here.

inline constexpr uint16_t kRemapeoIdentidad = 0xFFF;  // nfsmw_nativo_xenos.h's

enum class Empaquetado : uint8_t {
  kNinguno,
  k10_11_11,  // x 11 bits at 0, y 11 at 11, z 10 at 22 (xenia's VertexFormat::k_10_11_11)
  k11_11_10,  // x 10 at 0, y 11 at 10, z 11 at 21
};

struct EntradaVs {
  // Per component c, 3 bits at 3c: the delivered component it takes (0-3), 4 for 0, 5 for 1, 7 itself
  // (nfsmw-nx's CodigoRemapeo).
  uint16_t remapeo = kRemapeoIdentidad;
  Empaquetado empaquetado = Empaquetado::kNinguno;
  bool con_signo = false;    // packed only: signed (the fetch's format_comp_all)
  bool normalizado = true;   // packed only: a fraction, not an integer (num_format_all 0)
  bool Identidad() const { return remapeo == kRemapeoIdentidad && empaquetado == Empaquetado::kNinguno; }
  bool operator==(const EntradaVs&) const = default;
};

// `glsl` with each input at location n (its "layout(location = n) in vec4 NAME;") rebuilt as `entradas[n]` says.
// Inputs whose entry is the identity, and entries past the shader's inputs, change nothing. `error` is set (and the
// text returned unchanged) if an input to rebuild is not declared that way.
std::string RemapearEntradas(std::string_view glsl, std::span<const EntradaVs> entradas, std::string* error = nullptr);

// The `vin=` list of the GLSL's banjo-dk line: the Renut location (shader_common.h, RENUT_VERTEX_INPUT_LOCATIONS) of
// the input at each location, in order.
std::vector<uint32_t> UbicacionesRenut(std::string_view glsl);

// RENUT_VERTEX_INPUT_LOCATIONS: the Renut location of a DeclUsage and usage index; -1 if it has none.
int32_t UbicacionRenut(uint8_t uso, uint8_t indice);

// ---- What a shader binds (docs/shaders.md, "The interface each GLSL declares")

inline constexpr uint16_t kSinPalabra = 65535;

struct UsoShader {
  uint32_t ubos = 0;      // bit n: UBO binding n (0 vertex floats, 1 pixel floats, 2 SharedConstants, 3 texture sizes)
  uint32_t ssbos = 0;     // bit 15: the guest memory window
  uint32_t txq = 0;       // bit k: texture binding k's size comes from UBO 3 (constant 908 = 1)
  struct Textura {
    uint16_t textura = kSinPalabra;  // byte offset in SharedConstants.texture_indices: dimension t / 128, fetch t % 128 / 4
    uint16_t sampler = kSinPalabra;  // byte offset in SharedConstants.sampler_indices (from 384): fetch (s - 384) / 4
  };
  std::vector<Textura> texturas;    // by binding
  std::vector<uint32_t> entradas;   // vertex shaders: vin=, the Renut location of each input
  uint32_t lee = 0;                 // pixel shaders: the input locations below 32 it declares
  uint32_t escribe = 0;             // vertex shaders: the output locations below 32 it declares
  uint32_t escribe_cero = 0;        // vertex shaders: the outputs it writes as zero (banjo-vszero)
  // Vertex shaders that read guest memory themselves (SSBO 15): the vertex fetch slots (SharedConstants 576-959, one
  // word per fetch constant) it names by literal index, bit k of word k / 32.
  uint32_t ranuras_fetch[3] = {};
  // It reads bound fetch descriptions (SharedConstants 1056-1311, vfetchBound): their index is the element's place
  // in XenosRecomp's vertexInputs, which the GLSL does not carry (an element read only that way is no GLSL input).
  // The package adds it (tools/deko3d_shader_package.py, from XenosRecomp's shader cache): a "// fh1-bound=" line.
  bool lee_atados = false;
  struct Atado {
    uint8_t entrada = 0;  // vfetchBound's input index
    uint8_t uso = 0, indice_uso = 0;  // the element: DeclUsage and usage index
  };
  std::vector<Atado> atados;
};

// From the GLSL's banjo-dk line and its in/out declarations (plume_deko3d.cpp, parseUsage). false if it has no
// banjo-dk line.
bool LeerUso(std::string_view glsl, UsoShader& uso);

}  // namespace fh1::deko
