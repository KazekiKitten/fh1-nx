// FH1-nx: what the hand-written natives share (fh1_reverb_nativo.h, fh1_mezcla_nativo.h): guest memory access with
// the generated code's addressing, VMX vectors in memory order, the generated code's double-rounded fma, and the
// check mode that runs the copy and the native on the same memory and compares every byte either can write.
//
// Vectors here are simde__m128 with lane k = guest word k (the generated code keeps them byte-reversed, lane k =
// word 3 - k; element-wise operations agree, and the shuffles below are written for memory order). Arithmetic goes
// through the same simde calls as the generated code, so it rounds the same on every host.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include <simde/x86/fma.h>
#include <simde/x86/sse2.h>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"

namespace fh1::cpu {

inline uint8_t* Hp(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

// Guest memory as the generated code addresses it: base + address, plus the 0xE0000000 view's host offset where the
// runtime needs one (a compare on every access, as in the generated code).
struct MemGuest {
  uint8_t* base;
  uint8_t* H(uint32_t a) const { return Hp(base, a); }
};
// The same for addresses known to be all below 0xE0000000 or all at or above it: the offset is taken once.
struct MemPlana {
  uint8_t* p;
  uint8_t* H(uint32_t a) const { return p + a; }
};

// Runs f with a MemPlana when every [inicio, fin) range is on one side of 0xE0000000, else with a MemGuest.
struct Rango {
  uint64_t inicio, fin;
};
template <typename F>
inline void ConMemoria(uint8_t* base, std::initializer_list<Rango> rangos, F&& f) {
  constexpr uint64_t kLlano = fh1::kFinLlano;  // the Switch 2 moves 0xC0000000 too
  bool bajo = true, alto = true;
  for (const Rango& r : rangos) {
    if (r.fin <= r.inicio) continue;
    if (r.inicio < 0xE0000000ull) alto = false;
    if (r.fin > kLlano) bajo = false;
  }
  if (bajo) {
    f(MemPlana{base});
  } else if (alto) {
    f(MemPlana{base + rex::memory::detail::PhysicalHostOffset(0xE0000000u)});
  } else {
    f(MemGuest{base});
  }
}

template <typename M>
inline uint32_t L32(const M& m, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, m.H(a), 4);
  return __builtin_bswap32(v);
}
template <typename M>
inline void E32(const M& m, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(m.H(a), &v, 4);
}
template <typename M>
inline float Lf(const M& m, uint32_t a) {
  const uint32_t v = L32(m, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
template <typename M>
inline void Ef(const M& m, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  E32(m, a, v);
}

// lvx / stvx: the 16 bytes at a & ~15, big-endian words (on arm64 one load and a byte reverse per word).
template <typename M>
inline simde__m128 LV(const M& m, uint32_t a) {
  a &= ~0xFu;
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(m.H(a)))));
#else
  uint32_t w[4];
  std::memcpy(w, m.H(a), 16);
  for (uint32_t& x : w) x = __builtin_bswap32(x);
  simde__m128 v;
  std::memcpy(&v, w, 16);
  return v;
#endif
}
template <typename M>
inline void EV(const M& m, uint32_t a, simde__m128 v) {
  a &= ~0xFu;
#if defined(__aarch64__)
  vst1q_u8(m.H(a), vrev32q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v))));
#else
  uint32_t w[4];
  std::memcpy(w, &v, 16);
  for (uint32_t& x : w) x = __builtin_bswap32(x);
  std::memcpy(m.H(a), w, 16);
#endif
}
// vspltw v, k (memory order).
template <int k>
inline simde__m128 Splat(simde__m128 v) {
  return simde_mm_shuffle_ps(v, v, SIMDE_MM_SHUFFLE(k, k, k, k));
}
// vsel d, a, b, mask: b where the mask bit is set, a elsewhere.
inline simde__m128 Sel(simde__m128 a, simde__m128 b, simde__m128 mascara) {
  return simde_mm_or_ps(simde_mm_andnot_ps(mascara, a), simde_mm_and_ps(mascara, b));
}

// fmadds where the generated code computes a double fma rounded to float.
inline float FmaD(double a, double b, double c) { return float(std::fma(a, b, c)); }

// Two half-open guest ranges overlap.
inline bool Solapan(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) { return a0 < b1 && b0 < a1; }

// A guest range a check compares.
struct Tramo {
  uint32_t dir;
  uint32_t bytes;
};

// Check mode: the copy, then the native on the memory the copy started from; every range compared word by word
// (two NaNs are equal: their sign and payload follow operand order); the copy's memory and context are kept.
// Returns false on a difference, with the first one in *diferencia (range index, byte offset, copy word, native word).
struct Diferencia {
  int tramo = -1;
  uint32_t desplazamiento = 0, copia = 0, nativo = 0;
};
template <typename Copia, typename Nativo>
bool Comprobar(PPCContext& ctx, uint8_t* base, const Tramo* tramos, int n, Copia&& copia, Nativo&& nativo,
               Diferencia* diferencia) {
  std::vector<std::vector<uint8_t>> antes(n), despues(n);
  for (int i = 0; i < n; ++i) antes[i].assign(Hp(base, tramos[i].dir), Hp(base, tramos[i].dir) + tramos[i].bytes);
  PPCContext c1 = ctx;
  copia(c1, base);
  for (int i = 0; i < n; ++i) {
    despues[i].assign(Hp(base, tramos[i].dir), Hp(base, tramos[i].dir) + tramos[i].bytes);
  }
  for (int i = 0; i < n; ++i) std::memcpy(Hp(base, tramos[i].dir), antes[i].data(), tramos[i].bytes);
  PPCContext c2 = ctx;
  nativo(c2, base);
  bool igual = true;
  for (int i = 0; i < n && igual; ++i) {
    const uint8_t* p = Hp(base, tramos[i].dir);
    for (uint32_t k = 0; k + 4 <= tramos[i].bytes; k += 4) {
      uint32_t x, y;
      std::memcpy(&x, despues[i].data() + k, 4);
      std::memcpy(&y, p + k, 4);
      if (x == y) continue;
      x = __builtin_bswap32(x);
      y = __builtin_bswap32(y);
      const bool nan_x = (x & 0x7F800000u) == 0x7F800000u && (x & 0x7FFFFFu);
      const bool nan_y = (y & 0x7F800000u) == 0x7F800000u && (y & 0x7FFFFFu);
      if (nan_x && nan_y) continue;
      if (diferencia) *diferencia = {i, k, x, y};
      igual = false;
      break;
    }
  }
  for (int i = 0; i < n; ++i) std::memcpy(Hp(base, tramos[i].dir), despues[i].data(), tramos[i].bytes);
  ctx = c1;
  return igual;
}

}  // namespace fh1::cpu
