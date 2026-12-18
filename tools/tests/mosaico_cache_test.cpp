// FH1-nx: host test of app/src/fh1_mosaico_cache.h (fixed-size 4-way set-associative later-tile IB cache).
#include <cstdint>
#include <cstdio>
#include <vector>

#include "fh1_mosaico_cache.h"

namespace {

struct EntradaPrueba {
  bool valido = false;
  bool predicado = false;
  uint64_t bin_select = 0;
  uint64_t bin_mask = 0;
  uint32_t rechazos = 0;
  uint64_t etiqueta = 0;
  std::vector<uint32_t> tramos;

  void ReiniciarParaReuso() {
    valido = false;
    predicado = false;
    bin_select = 0;
    bin_mask = 0;
    rechazos = 0;
    etiqueta = 0;
    tramos.clear();  // preserves capacity
  }
};

static int fallos = 0;
#define COMPROBAR(c)                                            \
  do {                                                          \
    if (!(c)) {                                                 \
      std::printf("FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); \
      ++fallos;                                                 \
    }                                                           \
  } while (0)

}  // namespace

int main() {
  using fh1::nativo::CacheMosaico;

  // 1. Predicated Tile 1 and Tile 2 entries for the same key coexist in separate ways without overwriting each other.
  {
    CacheMosaico<EntradaPrueba, 16, 4> cache;
    constexpr uint64_t kClave = 0x0012345600000100ull;

    auto& t1 = cache.BuscarOAsignar(kClave, 0x4ull, 0xFFull);
    COMPROBAR(!t1.valido);
    t1.valido = true;
    t1.predicado = true;
    t1.etiqueta = 1;
    t1.tramos.assign(64, 0x11111111u);

    auto& t2 = cache.BuscarOAsignar(kClave, 0x10ull, 0xFFull);
    COMPROBAR(&t2 != &t1);
    COMPROBAR(!t2.valido);
    t2.valido = true;
    t2.predicado = true;
    t2.etiqueta = 2;
    t2.tramos.assign(32, 0x22222222u);

    // Alternating lookups across 100 frames hit their own way with zero ping-pong.
    for (int f = 0; f < 100; ++f) {
      auto& h1 = cache.BuscarOAsignar(kClave, 0x4ull, 0xFFull);
      auto& h2 = cache.BuscarOAsignar(kClave, 0x10ull, 0xFFull);
      COMPROBAR(&h1 == &t1 && h1.valido && h1.etiqueta == 1);
      COMPROBAR(&h2 == &t2 && h2.valido && h2.etiqueta == 2);
    }
    COMPROBAR(cache.size() == 2);
    COMPROBAR(cache.evicciones() == 0);
  }

  // 2. Non-predicated valid entry is shared across all (bin_select, bin_mask) combinations.
  {
    CacheMosaico<EntradaPrueba, 16, 4> cache;
    constexpr uint64_t kClave = 0x0099999900000040ull;

    auto& e1 = cache.BuscarOAsignar(kClave, 0x4ull, 0x1ull);
    e1.valido = true;
    e1.predicado = false;
    e1.etiqueta = 42;

    auto& e2 = cache.BuscarOAsignar(kClave, 0x10ull, 0x2ull);
    COMPROBAR(&e2 == &e1 && e2.valido && e2.etiqueta == 42);
    COMPROBAR(cache.size() == 1);
  }

  // 3. Refused (valido == false) slot is matched for the same (clave, bin_select, bin_mask) so rechazos accumulates.
  {
    CacheMosaico<EntradaPrueba, 16, 4> cache;
    constexpr uint64_t kClave = 0x0055555500000080ull;
    for (uint32_t i = 0; i < 4; ++i) {
      auto& r = cache.BuscarOAsignar(kClave, 0x4ull, 0xFFull);
      COMPROBAR(!r.valido && r.rechazos == i);
      ++r.rechazos;
    }
    auto& r = cache.BuscarOAsignar(kClave, 0x4ull, 0xFFull);
    COMPROBAR(r.rechazos == 4);
    COMPROBAR(cache.size() == 1);
  }

  // 4. LRU eviction reuses evicted slot in place, preserving vector capacity and never exceeding capacity().
  {
    // 1 set x 4 ways so every distinct key maps to set 0.
    CacheMosaico<EntradaPrueba, 1, 4> cache;
    std::vector<size_t> caps;
    for (uint64_t k = 1; k <= 4; ++k) {
      auto& e = cache.BuscarOAsignar(k, 0x4ull, 0xFFull);
      e.valido = true;
      e.predicado = false;
      e.etiqueta = k;
      e.tramos.resize(128, uint32_t(k));
      caps.push_back(e.tramos.capacity());
    }
    // Touch keys 2, 3, 4 so key 1 is strictly the LRU victim.
    COMPROBAR(cache.BuscarOAsignar(2, 0x4ull, 0xFFull).etiqueta == 2);
    COMPROBAR(cache.BuscarOAsignar(3, 0x4ull, 0xFFull).etiqueta == 3);
    COMPROBAR(cache.BuscarOAsignar(4, 0x4ull, 0xFFull).etiqueta == 4);

    // Insert key 5: must evict key 1 in place and preserve its vector capacity.
    auto& e5 = cache.BuscarOAsignar(5, 0x4ull, 0xFFull);
    COMPROBAR(!e5.valido && e5.etiqueta == 0 && e5.rechazos == 0);
    COMPROBAR(e5.tramos.empty());
    COMPROBAR(e5.tramos.capacity() >= 128);  // in-place reuse: capacity preserved!
    e5.valido = true;
    e5.etiqueta = 5;

    COMPROBAR(cache.size() == 4);
    COMPROBAR(cache.evicciones() == 1);
    // Keys 2, 3, 4 are still resident.
    COMPROBAR(cache.BuscarOAsignar(2, 0x4ull, 0xFFull).etiqueta == 2);
    COMPROBAR(cache.BuscarOAsignar(3, 0x4ull, 0xFFull).etiqueta == 3);
    COMPROBAR(cache.BuscarOAsignar(4, 0x4ull, 0xFFull).etiqueta == 4);
  }

  // 5. Default 1024x4 production dimensions: 20,000 sequential keys distribute well and never exceed 4096 slots.
  {
    CacheMosaico<EntradaPrueba, 1024, 4> cache;
    for (uint64_t i = 0; i < 20000; ++i) {
      const uint64_t clave = ((0x10000000ull + i * 64) << 32) | 16ull;
      auto& e = cache.BuscarOAsignar(clave, 0x4ull, 0xFFull);
      e.valido = true;
      e.predicado = true;
      e.etiqueta = i;
    }
    COMPROBAR(cache.size() <= cache.capacity());
    COMPROBAR(cache.size() > 3800);  // splitmix64 distributes evenly across 1024 sets
    COMPROBAR(cache.evicciones() > 15000);
  }

  if (fallos) {
    std::printf("%d failures\n", fallos);
    return 1;
  }
  std::printf("mosaico_cache_test: all passed\n");
  return 0;
}
