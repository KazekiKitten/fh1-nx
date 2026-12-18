#include <cassert>
#include <cstdint>
#include <cstdio>

#include "fh1_nativo_vertices_dedupe.h"

int main() {
  using fh1::nativo::DedupeVertices;
  DedupeVertices d;
  d.NuevoFotograma(1);

  // Test 1: Raw vfetch copy (orden = 4) must NOT collide with Endian::kNone (orden = 0)
  // or any other endianness (1, 2, 3) at the exact same 48-bit host address and byte length.
  constexpr uint64_t addr = 0x00007F8A12345680ull;
  constexpr uint32_t bytes = 4096;
  d.Anotar(addr, bytes, 0, 0x100000ull);
  d.Anotar(addr, bytes, 1, 0x200000ull);
  d.Anotar(addr, bytes, 2, 0x300000ull);
  d.Anotar(addr, bytes, 3, 0x400000ull);
  d.Anotar(addr, bytes, 4, 0x500000ull);

  for (uint32_t orden = 0; orden <= 4; ++orden) {
    uint64_t out = 0;
    const bool hit = d.Buscar(addr, bytes, orden, out);
    assert(hit);
    assert(out == (uint64_t(orden + 1) << 20));
  }

  // Test 2: High address bits (up to bit 60) must be preserved when shifting by 3.
  constexpr uint64_t addr_hi = 0x0000FFFF12345680ull;
  d.Anotar(addr_hi, bytes, 4, 0x600000ull);
  uint64_t out = 0;
  assert(d.Buscar(addr_hi, bytes, 4, out) && out == 0x600000ull);
  assert(!d.Buscar(addr_hi, bytes, 0, out));

  // Test 3: Olvidar() invalidates all entries in O(1).
  d.Olvidar();
  assert(!d.Buscar(addr, bytes, 4, out));
  assert(!d.Buscar(addr, bytes, 0, out));

  // Test 4: New frame invalidates entries.
  d.Anotar(addr, bytes, 4, 0x700000ull);
  assert(d.Buscar(addr, bytes, 4, out) && out == 0x700000ull);
  d.NuevoFotograma(2);
  assert(!d.Buscar(addr, bytes, 4, out));

  std::printf("dedupe_vertices_test: ALL PASS\n");
  return 0;
}
