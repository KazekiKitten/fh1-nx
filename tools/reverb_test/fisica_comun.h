// FH1-nx: what both car physics tests (fisica_test.cpp, tools/tests/fisica_nativo2_test.cpp) check beside their own
// results, and the edge values they mix into their random cases.
#pragma once

#include <simde/x86/sse.h>
#include <sys/mman.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <random>
#include <vector>

#include <rex/ppc/context.h>

namespace prueba {

constexpr uint32_t kPagina = 4096;

// Zeros, denormals, the largest numbers, infinities and NaNs of both signs.
inline float ValorExtremo(uint32_t n) {
  using L = std::numeric_limits<float>;
  static const float v[] = {0.0f,   L::denorm_min(), 1e-39f, L::min(), 1e-30f, 1e30f, L::max(), L::infinity(), L::quiet_NaN(),
                            16777216.0f};
  const float x = v[(n >> 1) % std::size(v)];
  return (n & 1) ? -x : x;
}

// The host's rounding and flush bits (the sticky exception flags left out).
inline uint32_t ModoFP() { return _mm_getcsr() & 0xFFC0u; }

// The registers a PPC function gives back unchanged, and FPSCR (with the flush mode the context remembers).
struct NoVolatiles {
  uint8_t b[PPCContext::kNonVolatileSaveSize];
  uint64_t r1;
  explicit NoVolatiles(const PPCContext& c) : r1(c.r1.u64) {
    c.SaveNonVolatiles(b);
    std::memset(b + 288, 0, 288);  // v14-v31, which the game's own code does not save
  }
  bool operator==(const NoVolatiles& o) const { return r1 == o.r1 && std::memcmp(b, o.b, sizeof b) == 0; }
  size_t Distinto(const NoVolatiles& o) const {  // the first byte of the saved ones that differs
    size_t i = 0;
    while (i < sizeof b && b[i] == o.b[i]) ++i;
    return i;
  }
};

// Different bits in each of them, so that one lost is one seen.
inline void MarcarNoVolatiles(PPCContext& c) {
  uint8_t b[PPCContext::kNonVolatileSaveSize];
  c.SaveNonVolatiles(b);
  for (size_t i = 0; i < sizeof b - 16; ++i) b[i] = uint8_t(i * 37 + 11);  // the CR fields and FPSCR stay as they are
  c.RestoreNonVolatiles(b);
  c.fpscr.csr &= ~0x3Fu;  // the host's sticky exception flags, which the restore takes along
}

inline bool EsNaN(uint32_t palabra_guest) {
  const uint32_t v = __builtin_bswap32(palabra_guest);
  return (v & 0x7F800000u) == 0x7F800000u && (v & 0x007FFFFFu) != 0;
}

// Whole pages of guest memory: taken before the copy, put back before the native, compared after it word by word
// (two NaNs are equal, as in the natives' own guard on the console).
struct Memoria {
  struct Zona {
    uint32_t dir, bytes;
  };
  std::vector<Zona> zonas;
  std::vector<uint8_t> Foto(const uint8_t* base) const {
    std::vector<uint8_t> f;
    for (const Zona& z : zonas) f.insert(f.end(), base + z.dir, base + z.dir + z.bytes);
    return f;
  }
  void Poner(uint8_t* base, const std::vector<uint8_t>& f) const {
    size_t p = 0;
    for (const Zona& z : zonas) {
      std::memcpy(base + z.dir, f.data() + p, z.bytes);
      p += z.bytes;
    }
  }
  bool Igual(const uint8_t* base, const std::vector<uint8_t>& copia, const char* nombre, int caso) const {
    size_t p = 0;
    for (const Zona& z : zonas) {
      if (std::memcmp(copia.data() + p, base + z.dir, z.bytes) != 0) {
        for (uint32_t k = 0; k < z.bytes; k += 4) {
          uint32_t x, y;
          std::memcpy(&x, copia.data() + p + k, 4);
          std::memcpy(&y, base + z.dir + k, 4);
          if (x == y || (EsNaN(x) && EsNaN(y))) continue;
          std::printf("%s case %d: memory %08X: copy %08X native %08X\n", nombre, caso, z.dir + k, __builtin_bswap32(x),
                      __builtin_bswap32(y));
          return false;
        }
      }
      p += z.bytes;
    }
    return true;
  }
};

// Guest pages in use that no test declared: a read or write out of place, by either side. Call it at the end.
inline int PaginasDeMas(uint8_t* base, const std::vector<Memoria::Zona>& conocidas) {
  std::vector<unsigned char> en(1u << 20);
  if (mincore(base, 1ull << 32, en.data()) != 0) return 1;
  int n = 0;
  for (uint32_t p = 0; p < en.size(); ++p) {
    if (!(en[p] & 1)) continue;
    const uint64_t dir = uint64_t(p) * kPagina;
    bool conocida = false;
    for (const auto& z : conocidas) conocida = conocida || (dir + kPagina > z.dir && dir < uint64_t(z.dir) + z.bytes);
    if (!conocida && ++n <= 10) std::printf("guest page %08X was touched and no test declares it\n", uint32_t(dir));
  }
  return n;
}

}  // namespace prueba
