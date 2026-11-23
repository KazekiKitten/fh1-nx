// The image heap's free lists, apart from deko3d so a host test can check them (tools/tests/run_trozo_test.sh).
// A chunk's free list holds (offset, bytes) runs sorted by offset, never touching each other.
#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace fh1::deko::trozo {

using Libres = std::vector<std::pair<uint32_t, uint32_t>>;

// A run given back: put in its place and joined with the neighbours it touches.
inline void Devolver(Libres& libres, uint32_t offset, uint32_t bytes) {
  auto it = std::lower_bound(libres.begin(), libres.end(), std::make_pair(offset, 0u));
  it = libres.insert(it, {offset, bytes});
  if (it + 1 != libres.end() && it->first + it->second == (it + 1)->first) {
    it->second += (it + 1)->second;
    libres.erase(it + 1);
  }
  if (it != libres.begin() && (it - 1)->first + (it - 1)->second == it->first) {
    (it - 1)->second += it->second;
    libres.erase(it);
  }
}

// First fit of `bytes` at `alineacion`: true and the offset in `at`, the run split around it.
inline bool Tomar(Libres& libres, uint32_t bytes, uint32_t alineacion, uint32_t& at) {
  for (size_t k = 0; k < libres.size(); ++k) {
    const auto [inicio, largo] = libres[k];
    const uint32_t alineado = (inicio + alineacion - 1) / alineacion * alineacion;
    if (uint64_t(alineado - inicio) + bytes > largo) {
      continue;
    }
    libres.erase(libres.begin() + std::ptrdiff_t(k));
    if (alineado > inicio) {
      Devolver(libres, inicio, alineado - inicio);
    }
    if (uint64_t(alineado) + bytes < uint64_t(inicio) + largo) {
      Devolver(libres, alineado + bytes, inicio + largo - alineado - bytes);
    }
    at = alineado;
    return true;
  }
  return false;
}

// Nothing in use: one run over the whole chunk. Only such a chunk can be released.
inline bool Vacio(const Libres& libres, uint32_t bytes_del_trozo) {
  return libres.size() == 1 && libres[0].first == 0 && libres[0].second == bytes_del_trozo;
}

}  // namespace fh1::deko::trozo
