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
// Returns the length of the resulting (possibly merged) free run.
inline uint32_t Devolver(Libres& libres, uint32_t offset, uint32_t bytes) {
  auto it = std::lower_bound(libres.begin(), libres.end(), std::make_pair(offset, 0u));
  const bool junta_prev = it != libres.begin() && (it - 1)->first + (it - 1)->second == offset;
  const bool junta_sig = it != libres.end() && offset + bytes == it->first;
  if (junta_prev && junta_sig) {
    (it - 1)->second += bytes + it->second;
    const uint32_t tam = (it - 1)->second;
    libres.erase(it);
    return tam;
  }
  if (junta_prev) {
    (it - 1)->second += bytes;
    return (it - 1)->second;
  }
  if (junta_sig) {
    it->first = offset;
    it->second += bytes;
    return it->second;
  }
  libres.insert(it, {offset, bytes});
  return bytes;
}

inline uint32_t MaxLibre(const Libres& libres) {
  uint32_t maximo = 0;
  for (const auto& [inicio, largo] : libres) {
    if (largo > maximo) {
      maximo = largo;
    }
  }
  return maximo;
}

// First fit of `bytes` at `alineacion`: true and the offset in `at`, the run split around it in place.
// If `max_libre` is non-null, it is an upper bound on the largest run in `libres` (updated when needed).
inline bool Tomar(Libres& libres, uint32_t bytes, uint32_t alineacion, uint32_t& at, uint32_t* max_libre = nullptr) {
  if (max_libre && *max_libre < bytes) {
    return false;
  }
  const bool pot2 = alineacion && (alineacion & (alineacion - 1)) == 0;
  const uint32_t mascara = alineacion - 1;
  uint32_t mayor_visto = 0;
  for (size_t k = 0; k < libres.size(); ++k) {
    const uint32_t inicio = libres[k].first;
    const uint32_t largo = libres[k].second;
    if (largo > mayor_visto) {
      mayor_visto = largo;
    }
    if (largo < bytes) {
      continue;
    }
    const uint32_t alineado = pot2 ? ((inicio + mascara) & ~mascara) : ((inicio + mascara) / alineacion * alineacion);
    const uint32_t prefijo = alineado - inicio;
    if (uint64_t(prefijo) + bytes > largo) {
      continue;
    }
    const uint32_t sufijo = largo - prefijo - bytes;
    if (prefijo == 0 && sufijo == 0) {
      libres.erase(libres.begin() + std::ptrdiff_t(k));
    } else if (prefijo == 0) {
      libres[k].first = alineado + bytes;
      libres[k].second = sufijo;
    } else if (sufijo == 0) {
      libres[k].second = prefijo;
    } else {
      libres[k].second = prefijo;
      libres.insert(libres.begin() + std::ptrdiff_t(k + 1), {alineado + bytes, sufijo});
    }
    if (max_libre && largo == *max_libre) {
      *max_libre = MaxLibre(libres);
    }
    at = alineado;
    return true;
  }
  if (max_libre) {
    *max_libre = mayor_visto;
  }
  return false;
}

// Nothing in use: one run over the whole chunk. Only such a chunk can be released.
inline bool Vacio(const Libres& libres, uint32_t bytes_del_trozo) {
  return libres.size() == 1 && libres[0].first == 0 && libres[0].second == bytes_del_trozo;
}

}  // namespace fh1::deko::trozo
