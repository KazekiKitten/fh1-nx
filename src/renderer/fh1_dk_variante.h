// FH1-nx - deko3d renderer: the variant of a shader for a draw's specialisation constants (RenderDk::ShaderDe), and the memo
// that spares walking the shader's declared constants against the draw's values on every draw. A host test is in
// tools/tests/variante_test.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "fh1_dk_shaders.h"
#include "fh1_hash_corto.h"

namespace fh1::deko {

// The hash of the declared constants whose value differs from the default (what Variante writes in a shader's text), and of
// the vertex inputs' key (clave_entradas, 0 for none). 0 when nothing differs and there is no key: the default variant.
inline uint64_t VarianteDeValores(std::span<const ConstanteEspecializacion> declaradas,
                                  std::span<const ConstanteEspecializacion> valores, uint64_t clave_entradas) {
  std::array<uint32_t, 2 * 72 + 2> datos;
  size_t n = 0;
  if (clave_entradas) {
    std::memcpy(&datos[0], &clave_entradas, sizeof(uint64_t));
    n = 2;
  }
  for (const ConstanteEspecializacion& d : declaradas) {
    for (const ConstanteEspecializacion& v : valores) {
      if (v.id == d.id) {
        if (v.valor != d.valor && n + 2 <= datos.size()) {
          datos[n++] = d.id;
          datos[n++] = v.valor;
        }
        break;
      }
    }
  }
  return n ? nativo::HuellaCorta(datos.data(), n * sizeof(uint32_t)) : 0;
}

// VarianteDeValores by the hash of the whole list of values: a draw whose list (and shader and inputs' key) repeats finds its
// variant without the walk (it was ~0.4 us a draw, twice a draw, once the booleans were specialised). Both the shader and the
// list's 64-bit hash must match; a collision (~2^-64 a draw) would give a draw another variant's shader.
template <typename Entrada>
class MemoVariantes {
 public:
  uint64_t Variante(const Entrada* entrada, std::span<const ConstanteEspecializacion> declaradas,
                    std::span<const ConstanteEspecializacion> valores, uint64_t clave_entradas) {
    static_assert(sizeof(ConstanteEspecializacion) == 8);
    const uint64_t lista = nativo::HuellaCorta(valores.data(), valores.size_bytes(),
                                               clave_entradas ? clave_entradas : 0x5CA1AB1Eull);
    Ranura& r = ranuras_[((lista ^ uint64_t(uintptr_t(entrada)) * 0x9E3779B97F4A7C15ull) >> (64 - kBits))];
    if (r.entrada == entrada && r.lista == lista) {
      ++aciertos_;
      return r.variante;
    }
    r = {entrada, lista, VarianteDeValores(declaradas, valores, clave_entradas)};
    return r.variante;
  }
  uint64_t aciertos() const { return aciertos_; }

 private:
  struct Ranura {
    const Entrada* entrada = nullptr;
    uint64_t lista = 0, variante = 0;
  };
  static constexpr unsigned kBits = 11;
  std::array<Ranura, size_t(1) << kBits> ranuras_{};
  uint64_t aciertos_ = 0;
};

}  // namespace fh1::deko
