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

// The pixel shader constant that is its alpha, whole and unchanged (FH1's cars: their fade), as 4 * register +
// component; -1 if its alpha is anything else. The alpha test then gives every pixel of a draw the same answer.
int32_t ConstanteDeAlfa(std::string_view glsl);

// The alpha test as the shaders' dk_alpha_pass does it (function: bit 0 less, 1 equal, 2 greater).
inline bool PasaPruebaAlfa(uint32_t funcion, float alfa, float referencia) {
  return ((funcion & 1) && alfa < referencia) || ((funcion & 2) && alfa == referencia) ||
         ((funcion & 4) && alfa > referencia);
}

// Fixes the XenosRecomp vfetch_mini bug where a preceding vfetch_full overwrote the vertex-index register (e.g.
// r0.x -> _416 = _415.x) before vfetch_mini consumed the latched index (24 tire/morph VS in FH1). Returns true
// if `glsl` was patched (which also produces a distinct FNV-1a DKSH cache key automatically).
bool CorregirVfetchMiniSobrescrito(std::string& glsl);

// Fixes the XenosRecomp cube-map index in a loop: its cube() stores each direction in cubeDirections[cubeIndex++], an
// array of two, so from the third iteration on a loop's fetches read past the array. FH1's two environment prefilters
// (4096 fetches a texel) make the workshop's light and glossy cube maps that way. The index wraps around the array.
// Returns true if `glsl` was patched (a distinct DKSH cache key, as above).
bool CorregirIndiceCuboEnBucle(std::string& glsl);

// ---- Vertex inputs as the draw's fetches deliver them
//
// A translated vertex shader reads each input with its container's fetch swizzle, as if Renut's input layout had
// decoded the element from the vertex declaration. On the ring the game's Direct3D has patched every fetch for the
// bound declaration instead (format, and a swizzle that undoes the memory order: 16-bit pairs swapped, D3DCOLOR's
// BGRA, 0 or 1 for a missing component). The draw binds the data as the patched fetch reads it, and the shader
// rebuilds the input it expects, input[c] = data[remap[c]], from a table the draw writes after SharedConstants
// (nfsmw-nx's g_InputRemap): one text per vertex shader whatever declaration it is drawn with, so the PC compiles
// them all (a swizzle in the text made one variant per shader and declaration, which only the console met). Packed
// formats with no deko3d attribute arrive as one 32-bit float whose bits the shader decodes.

// SharedConstants grows by the table: 16 inputs, one 16-bit code each (PalabraEntrada), two to a word, after the
// 372 words of shader_common.h's layout. 0 is the identity, so a draw that writes no table changes nothing.
inline constexpr uint32_t kPalabraTablaEntradas = 372;
inline constexpr uint32_t kPalabrasTablaEntradas = 8;
// Specialization constants 940..955 fix each vertex input's 16-bit PalabraEntrada at compile time (default 65536u: read
// from g_UboShared at run time). Keeps identical float attribute bindings between generic fallback and specialized VS.
inline constexpr uint32_t kConstanteEntradas = 940;
inline constexpr uint32_t kEntradaDinamica = 65536u;
// Specialization constants 958..961 pack the 16 bound-fetch slot numbers (4 x 8 bits each, 0xFF = read at run time)
// declared by tools/deko3d_glsl_opt.py's boundslot pass.
inline constexpr uint32_t kConstanteRanurasAtadas = 958;

inline constexpr uint16_t kRemapeoIdentidad = 0xFFF;  // fh1_nativo_xenos.h's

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

// An input's code in the table: bits 0-11 the remap XOR the identity, 12-13 the packed format, 14 signed, 15 a
// fraction (the last two for packed formats only).
uint32_t PalabraEntrada(const EntradaVs& e);

// `glsl` (a vertex shader) with each input at locations 0-15 (its "layout(location = n) in vec4 NAME;") rebuilt
// from its compile-time constant (940 + n, default 65536u) or, when default, from the runtime table after g_UboShared.
// A shader without such inputs is returned unchanged; `error` is set (and the text returned unchanged) if one has
// inputs but no g_UboShared of 93 registers.
std::string RemapearEntradas(std::string_view glsl, std::string* error = nullptr);

// The earlier form, kept behind fh1_dk_tabla_entradas = false: each input at location n rebuilt in the text as
// `entradas[n]` says, so one variant per shader and declaration (the console compiles those the PC has not). Packed
// inputs are declared uint (bound as one Uint). `error` is set if an input to rebuild is not declared as a vec4.
std::string RemapearEntradasFijas(std::string_view glsl, std::span<const EntradaVs> entradas,
                                  std::string* error = nullptr);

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
  // Float constant registers (0..255) referenced by g_UboVertex.v[...] / g_UboPixel.v[...].
  // If any index is non-literal (e.g. skinning bones), const_dinamico is true and all 256 bits are set.
  uint64_t lee_const[4] = {};
  bool const_dinamico = false;
};

// From the GLSL's banjo-dk line and its in/out declarations (plume_deko3d.cpp, parseUsage). false if it has no
// banjo-dk line.
bool LeerUso(std::string_view glsl, UsoShader& uso);

}  // namespace fh1::deko
