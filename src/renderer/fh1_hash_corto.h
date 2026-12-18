// FH1-nx - deko3d renderer: a hash for short in-memory keys, and a direct-mapped cache in front of a map.
//
// HuellaCorta: CRC32C and CRC32 of the words side by side (the CPU's CRC instructions), for keys of a few to a few
// hundred bytes that never leave the process (a draw's vertex inputs, a shader variant, a texture's fetch words).
// XXH3 spends most of a short input on its call and length dispatch; on the ring thread its short calls were about
// 11 % of the time (console profile, 2026-10-27). The two polynomials are coprime, so two inputs collide only when
// their difference is a multiple of their degree-64 product. The result goes through a splitmix finaliser so that
// every bit depends on every input bit (the map buckets and CacheDirecta take the low or the high bits).
//
// CacheDirecta: the last pointer found for each of 2^bits slots of keys, checked before a std::unordered_map lookup
// (a prime modulo and a node chase each, ~7 % of the ring thread). The map's values are nodes, so the pointer stays
// valid until that key is erased: the owner forgets the key on erase and empties the cache on clear.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <xxhash.h>

#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

namespace fh1::nativo {

inline uint64_t Mezclar64(uint64_t x) {
  x ^= x >> 30;
  x *= 0xBF58476D1CE4E5B9ull;
  x ^= x >> 27;
  x *= 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

inline uint64_t HuellaCorta(const void* datos, size_t bytes, uint64_t semilla = 0) {
#if defined(__ARM_FEATURE_CRC32)
  const uint8_t* p = static_cast<const uint8_t*>(datos);
  uint32_t a = ~uint32_t(semilla), b = uint32_t(semilla >> 32) ^ uint32_t(bytes) ^ 0x6A09E667u;
  size_t k = 0;
  for (; k + 8 <= bytes; k += 8) {
    uint64_t v;
    std::memcpy(&v, p + k, 8);
    a = __crc32cd(a, v);
    b = __crc32d(b, v);
  }
  for (; k < bytes; ++k) {
    a = __crc32cb(a, p[k]);
    b = __crc32b(b, p[k]);
  }
  return Mezclar64((uint64_t(a) << 32) | b);
#else
  return XXH3_64bits_withSeed(datos, bytes, semilla);
#endif
}

template <typename K, typename V, unsigned kBits = 9>
class CacheDirecta {
  static_assert(kBits >= 1, "CacheDirecta requires at least 2 slots");

 public:
  V* Buscar(const K& clave, uint64_t hash) const {
    const Conjunto& c = conjuntos_[Indice(hash)];
    if (c.a.valor && c.a.clave == clave) {
      return c.a.valor;
    }
    if (c.b.valor && c.b.clave == clave) {
      return c.b.valor;
    }
    return nullptr;
  }
  void Poner(const K& clave, uint64_t hash, V* valor) {
    Conjunto& c = conjuntos_[Indice(hash)];
    if (c.a.valor && c.a.clave == clave) {
      c.a.valor = valor;
      return;
    }
    c.b = c.a;
    c.a = {clave, valor};
  }
  void Olvidar(const K& clave, uint64_t hash) {
    Conjunto& c = conjuntos_[Indice(hash)];
    if (c.a.valor && c.a.clave == clave) {
      c.a.valor = nullptr;
    }
    if (c.b.valor && c.b.clave == clave) {
      c.b.valor = nullptr;
    }
  }
  void Vaciar() {
    for (Conjunto& c : conjuntos_) {
      c.a.valor = nullptr;
      c.b.valor = nullptr;
    }
  }
  // A 64-bit key's slot hash (keys that are already good hashes can pass themselves).
  static uint64_t HashDe(uint64_t clave) { return clave * 0x9E3779B97F4A7C15ull; }

 private:
  struct Ranura {
    K clave{};
    V* valor = nullptr;
  };
  struct Conjunto {
    Ranura a{};
    Ranura b{};
  };
  static size_t Indice(uint64_t hash) { return size_t(hash >> (64 - (kBits - 1))); }
  std::array<Conjunto, size_t(1) << (kBits - 1)> conjuntos_{};
};

}  // namespace fh1::nativo
