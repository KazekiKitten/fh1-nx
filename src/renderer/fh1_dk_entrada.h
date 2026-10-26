// FH1-nx: a draw's vertex input from the vertex shader the ring loaded (nfsmw-nx's CalcularEntrada, for FH1's GLSL).
//
// The container's elements say which fetch instruction reads which declaration usage; the patched microcode says
// how the bound declaration reads it (fetch constant, format, stride, offset, swizzle). FH1's GLSL numbers its inputs
// 0..n-1 in the order of its banjo-dk vin= list, which gives each one's Renut location (RENUT_VERTEX_INPUT_LOCATIONS).
// Elements the shader does not take as inputs (read through vfetchBound or vfetchMemory, or not at all) get none.
//
// Pure C++: the renderer turns the result into deko3d state (RenderDk::CalcularEntrada), the host test
// (tools/switch/replay/test) compiles the variants it implies.

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "fh1_dk_shaders.h"

namespace nfsmw::nativo {
struct EntradaShader;
}

namespace fh1::deko {

struct ElementoFh1 {
  uint32_t ubicacion = 0;  // the GLSL input location
  uint32_t ranura = 0;     // vertex fetch constant (0-95)
  uint32_t formato = 0;    // xenos::VertexFormat
  uint32_t zancada = 0;    // bytes
  int32_t offset = 0;      // bytes
  bool con_signo = false;  // format_comp_all
  bool entero = false;     // num_format_all: an integer, not a fraction
  EntradaVs entrada;       // what the variant rebuilds (RemapearEntradas)

  // SharedConstants.bound_fetch for this element, what vfetchBound reads (shader_common.h): its stream's fetch
  // constant, offset and stride in dwords, and the format with its sign, integer and the swizzle that makes the
  // input from the fetched components (0-3, 4 zero, 5 one).
  std::array<uint32_t, 4> Atado() const;
};

// The elements of `vs` the GLSL takes as inputs, as `parcheado` (the loaded microcode, host order) reads them.
// `ubicaciones` is UbicacionesRenut of its GLSL. Returns nullptr, or why the input cannot be made.
const char* ElementosFh1(const nfsmw::nativo::EntradaShader& vs, std::span<const uint32_t> parcheado,
                         std::span<const uint32_t> ubicaciones, std::vector<ElementoFh1>& elementos);

// The bound fetch descriptions (SharedConstants.bound_fetch, by vfetchBound's input index) of the shader's bound
// inputs (UsoShader::atados), as `parcheado` reads them, and the fetch slots they name (bit k of word k / 32).
const char* AtadosFh1(const nfsmw::nativo::EntradaShader& vs, std::span<const uint32_t> parcheado,
                      std::span<const UsoShader::Atado> atados, std::array<std::array<uint32_t, 4>, 16>& descripciones,
                      uint32_t ranuras[3]);

}  // namespace fh1::deko
