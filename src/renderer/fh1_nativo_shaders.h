// FH1-nx - native renderer, part C5a: identify in the NFSSPV library the
// shaders the game's D3D uploads to the ring (PM4_IM_LOAD and
// IM_LOAD_IMMEDIATE).
//
// The ring only carries the microcode. The library stores the original
// compiled container (header, constant table, definitions and microcode)
// with its SPIR-V translation made by XenosRecomp.
//
// Pixel shaders arrive as is and are identified by their microcode. Vertex
// shaders do not: D3D reorders the fetches, changes their swizzles and
// nulls the outputs the pixel shader does not read (measured), so their
// identity comes from the device objects (fh1_nativo_ganchos.h) and only
// the vertex input is read from the patched microcode.

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace fh1::native {
struct Shader;
}

namespace fh1::nativo {

// Vertex declaration element of the container (XenosRecomp shader.h).
struct ElementoVertice {
  uint16_t instruccion = 0;  // index of the fetch instruction in the microcode
  uint8_t uso = 0;           // DeclUsage: 0 posicion, 3 normal, 5 texcoord, 10 color...
  uint8_t indice_uso = 0;
  uint16_t swizzle = 0;  // FH1-nx: the fetch's own destination swizzle, before the mask (kFetchConservaFh1 clears it)
};

// Sampler from the constant table: the register is the texture's fetch constant
// in pixel shaders.
struct SamplerShader {
  uint16_t registro = 0;
  uint16_t tipo = 0;  // D3DXPARAMETER_TYPE: 10-12 = 2D, 13 = 3D, 14 = cubo
  // It is called SHADOWMAP_SAMPLER in the constant table: it is the shadow map sampling the library rewrites
  // (tfetch2DSombra and tfetch2DSombraMin). fh1_nativo_sombra_minimo.
  bool mapa_sombras = false;
};

struct EntradaShader {
  const fh1::native::Shader* shader = nullptr;  // contenedor original y SPIR-V
  bool vertices = false;
  bool contenedor_fh1 = false;  // FH1-nx: the 2008 layout (flags 0x102A11xx), with kFetchConservaFh1
  uint32_t numero = 0;  // position in the library, for the reports
  std::vector<uint32_t> microcodigo;  // in host byte order, with the fetches masked
  uint64_t huella = 0;                // XXH3 of that masked microcode
  std::vector<ElementoVertice> elementos;
  std::vector<SamplerShader> samplers;
  uint32_t salidas = 0;  // pixel shader: bits COLOR0..3 y DEPTH (PixelShaderOutputs)
  // OpKill in the SPIR-V. XenosRecomp puts one in every pixel shader for the alpha test (guarded by
  // SPEC_CONSTANT_ALPHA_TEST), so it only really discards if there is more than one.
  uint32_t kills = 0;
  bool descarta = false;
  // Its SPIR-V has tfetch2DSombraMin (the FH1_MARCA_SOMBRA_MINIMO constant from shader_common.h): with
  // kSpecSombraMinimo it takes the minimum of the shadow map and its pair. fh1_nativo_sombra_minimo.
  bool sombra_minimo = false;
  // Bytes of its float constant buffer that the SPIR-V reads (16 per register).
  uint32_t constantes_bytes = 256 * 16;
  // FH1-nx: the shader's literals (its container's float4 definitions) that Renut's XenosRecomp reads from the
  // shader's own constant register instead of inlining them (banjo_gpu_literals_cbuf: a component with any of its
  // low 12 mantissa bits set), as Direct3D would have loaded them at SetShader: the register file index
  // (0x4000 + 4 * register, pixel registers from 256) and its four words. The front end writes them for the draw.
  struct Literal {
    uint32_t registro = 0;
    uint32_t valores[4] = {};
  };
  std::vector<Literal> literales;
  // Intrusive 1-entry cache for RenderDk::InfoDe (cleared in RenderDk::~RenderDk).
  mutable const void* dk_info_dueno = nullptr;
  mutable void* dk_info = nullptr;
};

// FH1-nx: the front ends (the game's command processor, the replay's walker) put a draw's shader literals in the
// register file for that draw (EntradaShader::literales), through `escribir` so the generations see them, and take
// them out after: `escribir(indice, valor)`; returns the writes to undo, in order.
template <typename Escribir>
void PonerLiterales(const EntradaShader* e, const uint32_t* registros,
                    std::vector<std::pair<uint32_t, uint32_t>>& deshacer, Escribir&& escribir) {
  if (!e || e->literales.empty()) {
    return;
  }
  for (const EntradaShader::Literal& l : e->literales) {
    for (uint32_t k = 0; k < 4; ++k) {
      const uint32_t indice = l.registro + k;
      if (registros[indice] != l.valores[k]) {
        deshacer.emplace_back(indice, registros[indice]);
        escribir(indice, l.valores[k]);
      }
    }
  }
}

struct EstadisticasShaders {
  uint64_t cargas = 0;           // IM_LOAD recibidos
  uint64_t distintos = 0;        // microcodigos distintos (con sus parches)
  uint64_t identificados = 0;    // of the distinct ones
  uint64_t sin_identificar = 0;  // of the distinct ones
  uint64_t ambiguos = 0;
  uint64_t reordenados = 0;  // FH1-nx: candidates that match with their fetches put back in order (EnOrdenDelContenedor)
  uint64_t podados = 0;  // FH1-nx: candidates that match only with pruned exports (IgualSalvoNops)         // distinct ones with more than one possible container
};

class ShadersNativos {
 public:
  ShadersNativos();
  ~ShadersNativos();

  // false, with a warning in the log, if the library is missing or damaged.
  bool Cargar(const std::filesystem::path& archivo);
  bool cargada() const;

  // Full original container (the one the D3D constructors receive).
  // nullptr if it is not in the library. Can be called from any thread
  // once the library is loaded.
  const EntradaShader* IdentificarContenedor(std::span<const uint8_t> contenedor) const;

  // The entry with that number (its position in the library), or nullptr. Like IdentificarContenedor, from any
  // thread once loaded: entries do not change after Cargar. Pipeline prewarming (fh1_nativo_dibujos.cpp) uses
  // it to recreate the pipelines of the previous session.
  const EntradaShader* PorNumero(uint32_t numero) const;

  // Microcode already in host byte order. nullptr if it is not in the library.
  // Only the ring thread uses it.
  const EntradaShader* Identificar(bool vertices, std::span<const uint32_t> microcodigo);

  EstadisticasShaders Estadisticas() const;

 private:
  struct Datos;
  std::unique_ptr<Datos> datos_;
};

// Short name of a DeclUsage for the reports.
const char* NombreUso(uint8_t uso);

// Whether a patched microcode from the ring can belong to that vertex shader: every
// declaration element has, at one of the element positions, a fetch that writes the
// same temporary register as the original. D3D reorders the fetches and changes
// formats and swizzles, but not the registers.
bool FetchCoherentes(const EntradaShader& vs, std::span<const uint32_t> parcheado);

}  // namespace fh1::nativo
