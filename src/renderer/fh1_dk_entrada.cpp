// FH1-nx: a draw's vertex input. See fh1_dk_entrada.h.

#include "fh1_dk_entrada.h"

#include <algorithm>

#include "nfsmw_nativo_shaders.h"

namespace fh1::deko {

namespace {

// Components a fetch swizzle writes (the ones that are not 7), as a mask (nfsmw_nativo_xenos.h's MascaraEscrita).
uint32_t Escritos(uint32_t swizzle) {
  uint32_t m = 0;
  for (uint32_t i = 0; i < 4; ++i) {
    m |= ((swizzle >> (i * 3)) & 0x7) != 7 ? 1u << i : 0u;
  }
  return m;
}

// The shader writes r[i] = input[original[i]], the patched fetch r[i] = data[patched[i]] (or 0 / 1): the input's
// component original[i] has to come from patched[i] (nfsmw_nativo_xenos.h's CodigoRemapeo).
uint16_t Remapeo(uint32_t original, uint32_t parcheado) {
  uint32_t codigo = kRemapeoIdentidad;
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t o = (original >> (i * 3)) & 0x7;
    const uint32_t d = (parcheado >> (i * 3)) & 0x7;
    if (o <= 3 && d != 7) {
      codigo = (codigo & ~(0x7u << (o * 3))) | (d << (o * 3));
    }
  }
  // A component taken from itself is the identity's 7.
  for (uint32_t c = 0; c < 4; ++c) {
    if (((codigo >> (c * 3)) & 0x7) == c) {
      codigo |= 0x7u << (c * 3);
    }
  }
  return uint16_t(codigo);
}

// An element as the patched fetch reads it: the patched fetch that writes the same register (Direct3D reorders the
// fetches, but keeps their registers), of several the one writing the same components. false if there is none.
bool Describir(const nfsmw::nativo::EntradaShader& vs, std::span<const uint32_t> parcheado,
               const nfsmw::nativo::ElementoVertice& el, ElementoFh1& e) {
  const uint32_t registro = (vs.microcodigo[size_t(el.instruccion) * 3] >> 12) & 0x3F;
  size_t q = SIZE_MAX;
  for (const nfsmw::nativo::ElementoVertice& otro : vs.elementos) {
    const size_t i = size_t(otro.instruccion) * 3;
    if (((parcheado[i] >> 12) & 0x3F) != registro || (parcheado[i] & 0x1F) != 0) {
      continue;
    }
    if (q == SIZE_MAX) {
      q = i;
    }
    if (Escritos(parcheado[i + 1] & 0xFFF) == Escritos(el.swizzle)) {
      q = i;
      break;
    }
  }
  if (q == SIZE_MAX) {
    return false;
  }
  const uint32_t d0 = parcheado[q], d1 = parcheado[q + 1], d2 = parcheado[q + 2];
  e.ranura = ((d0 >> 20) & 0x1F) * 3 + ((d0 >> 25) & 0x3);
  e.formato = (d1 >> 16) & 0x3F;
  e.zancada = (d2 & 0xFF) * 4;
  e.offset = (int32_t(d2 << 1) >> 9) * 4;
  e.con_signo = (d1 >> 12) & 0x1;
  e.entero = (d1 >> 13) & 0x1;
  e.entrada.remapeo = Remapeo(el.swizzle, d1 & 0xFFF);
  if (e.formato == 16 || e.formato == 17) {  // k_10_11_11, k_11_11_10: no deko3d attribute
    e.entrada.empaquetado = e.formato == 16 ? Empaquetado::k10_11_11 : Empaquetado::k11_11_10;
    e.entrada.con_signo = e.con_signo;
    e.entrada.normalizado = !e.entero;
  }
  return true;
}

}  // namespace

std::array<uint32_t, 4> ElementoFh1::Atado() const {
  uint32_t tipo = formato | (uint32_t(con_signo) << 8) | (uint32_t(entero) << 9);
  for (uint32_t c = 0; c < 4; ++c) {
    const uint32_t d = (entrada.remapeo >> (c * 3)) & 0x7;
    tipo |= (d == 7 ? c : d) << (10 + 3 * c);  // 7: the component itself
  }
  return {ranura, uint32_t(offset / 4), zancada / 4, tipo};
}

const char* ElementosFh1(const nfsmw::nativo::EntradaShader& vs, std::span<const uint32_t> parcheado,
                         std::span<const uint32_t> ubicaciones, std::vector<ElementoFh1>& elementos) {
  elementos.clear();
  if (parcheado.size() != vs.microcodigo.size()) {
    return "the ring's VS does not have the container's length";
  }
  uint32_t dadas = 0;  // GLSL locations already given (an element fetched by several instructions gives one)
  for (const nfsmw::nativo::ElementoVertice& el : vs.elementos) {
    const int32_t renut = UbicacionRenut(el.uso, el.indice_uso);
    const auto it = std::find(ubicaciones.begin(), ubicaciones.end(), uint32_t(renut));
    if (renut < 0 || it == ubicaciones.end()) {
      continue;  // not an input of the GLSL
    }
    const uint32_t ubicacion = uint32_t(it - ubicaciones.begin());
    if (ubicacion >= 16 || ((dadas >> ubicacion) & 0x1)) {
      continue;
    }
    ElementoFh1 e;
    e.ubicacion = ubicacion;
    if (!Describir(vs, parcheado, el, e)) {
      return "vertex fetch not found in the patched VS";
    }
    elementos.push_back(e);
    dadas |= 1u << ubicacion;
  }
  return nullptr;
}

const char* AtadosFh1(const nfsmw::nativo::EntradaShader& vs, std::span<const uint32_t> parcheado,
                      std::span<const UsoShader::Atado> atados, std::array<std::array<uint32_t, 4>, 16>& descripciones,
                      uint32_t ranuras[3]) {
  if (parcheado.size() != vs.microcodigo.size()) {
    return "the ring's VS does not have the container's length";
  }
  for (const UsoShader::Atado& a : atados) {
    const auto el = std::find_if(vs.elementos.begin(), vs.elementos.end(), [&](const auto& x) {
      return x.uso == a.uso && x.indice_uso == a.indice_uso;
    });
    ElementoFh1 e;
    if (a.entrada >= 16 || el == vs.elementos.end() || !Describir(vs, parcheado, *el, e)) {
      return "bound element (vfetchBound) without a fetch in the patched VS";
    }
    descripciones[a.entrada] = e.Atado();
    ranuras[e.ranura / 32] |= 1u << (e.ranura % 32);
  }
  return nullptr;
}

}  // namespace fh1::deko
