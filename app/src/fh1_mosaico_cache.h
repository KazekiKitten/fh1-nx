// FH1-nx - fixed-size 4-way set-associative cache for later-tile indirect buffers (fh1_saltar_buffers_mosaico).
// Replaces std::unordered_map<uint64_t, BufferMosaico> + clear() at 8192 (which caused 204-1205 ms freezes every ~60 s
// and wiped hot static entries) and separates predicated entries by (bin_select, bin_mask) so Tile 1 and Tile 2 no
// longer ping-pong overwrite each other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fh1::nativo {

// Fixed-size set-associative cache with in-place LRU eviction (reuses evicted slots' vector capacities).
// Valor must provide:
//   bool valido;
//   bool predicado;
//   uint64_t bin_select;
//   uint64_t bin_mask;
//   void ReiniciarParaReuso();
template <typename Valor, size_t kConjuntos = 1024, size_t kVias = 4>
class CacheMosaico {
  static_assert(kConjuntos > 0 && (kConjuntos & (kConjuntos - 1)) == 0, "kConjuntos must be a power of two");
  static_assert(kVias > 0, "kVias must be positive");

 public:
  struct Ranura {
    bool ocupado = false;
    uint64_t clave = 0;
    uint64_t ultimo_uso = 0;
    Valor valor{};
  };

  CacheMosaico() : ranuras_(kConjuntos * kVias) {}

  Valor& BuscarOAsignar(uint64_t clave, uint64_t bin_select, uint64_t bin_mask) {
    const size_t base = IndiceConjunto(clave) * kVias;
    Ranura* conjunto = ranuras_.data() + base;

    // Pass 1: exact valid match (non-predicated matches any bins; predicated requires exact bins).
    for (size_t w = 0; w < kVias; ++w) {
      Ranura& r = conjunto[w];
      if (!r.ocupado || r.clave != clave || !r.valor.valido) {
        continue;
      }
      if (!r.valor.predicado || (r.valor.bin_select == bin_select && r.valor.bin_mask == bin_mask)) {
        r.ultimo_uso = ++reloj_;
        return r.valor;
      }
    }

    // Pass 2: match an existing invalid/refused slot for the same (clave, bin_select, bin_mask),
    // while tracking a free slot and the LRU victim in the same loop.
    size_t libre = kVias;
    size_t lru = 0;
    uint64_t lru_uso = UINT64_MAX;
    for (size_t w = 0; w < kVias; ++w) {
      Ranura& r = conjunto[w];
      if (!r.ocupado) {
        if (libre == kVias) {
          libre = w;
        }
        continue;
      }
      if (r.clave == clave && !r.valor.valido && r.valor.bin_select == bin_select && r.valor.bin_mask == bin_mask) {
        r.ultimo_uso = ++reloj_;
        return r.valor;
      }
      if (r.ultimo_uso < lru_uso) {
        lru_uso = r.ultimo_uso;
        lru = w;
      }
    }

    const size_t destino = libre < kVias ? libre : lru;
    Ranura& r = conjunto[destino];
    if (r.ocupado) {
      r.valor.ReiniciarParaReuso();
      ++evicciones_;
    } else {
      r.ocupado = true;
      ++ocupados_;
    }
    r.clave = clave;
    r.valor.bin_select = bin_select;
    r.valor.bin_mask = bin_mask;
    r.ultimo_uso = ++reloj_;
    return r.valor;
  }

  size_t size() const { return ocupados_; }
  static constexpr size_t capacity() { return kConjuntos * kVias; }
  uint64_t evicciones() const { return evicciones_; }

 private:
  static size_t IndiceConjunto(uint64_t x) {
    // splitmix64 finalizer so consecutive ring-buffer addresses distribute evenly across sets.
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return size_t(x) & (kConjuntos - 1);
  }

  std::vector<Ranura> ranuras_;
  uint64_t reloj_ = 0;
  size_t ocupados_ = 0;
  uint64_t evicciones_ = 0;
};

}  // namespace fh1::nativo
