// FH1-nx: native versions of the main thread's most executed leaf functions (instruction counts of a race frame):
//   1. sub_824E3B38 colour-grading table: blends four 16x16x16 ARGB8 tables into the one the post pass samples
//   2. sub_82F2DDC8 UI property search by key, and sub_82F2FE00, the clamp test that runs it twice
//   3. sub_82F23088, sub_82F231E0 UI state copy (72 bytes), and sub_82F24848, the push onto the state stack
//   4. sub_823F4FE8 deferred command queue push (the guest code is an unoptimised build)
//   5. sub_82442528 D3DDevice::SetTexture (render thread)
//   6. sub_82D14DD8 collision triangles of the grid cells a box touches
//   7. sub_8246A598 insertion sort of 20-byte records by the key at +8
//
// Header only: included by the hook TU (fh1_marco_nativo.cpp) and the host test (tools/tests/marco_nativo_test.cpp).
// Each function leaves the memory and the result of its generated copy; the paths it does not handle run the copy
// before anything is written.

#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#else
#include <simde/arm/neon.h>
#endif

#include "fh1_nativo_comun.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_824E3B38);
extern "C" REX_FUNC(__imp__sub_82462098);
extern "C" REX_FUNC(__imp__sub_82C014C0);
extern "C" REX_FUNC(__imp__sub_82C01530);
extern "C" REX_FUNC(__imp__sub_82F2DDC8);
extern "C" REX_FUNC(__imp__sub_82F2FE00);
extern "C" REX_FUNC(__imp__sub_82F23088);
extern "C" REX_FUNC(__imp__sub_82F231E0);
extern "C" REX_FUNC(__imp__sub_82F24848);
extern "C" REX_FUNC(__imp__sub_823F4FE8);
extern "C" REX_FUNC(__imp__sub_82442528);
extern "C" REX_FUNC(__imp__sub_82D14DD8);
extern "C" REX_FUNC(__imp__sub_82D132B0);
extern "C" REX_FUNC(__imp__sub_8246A598);

namespace fh1::marco {

using cpu::E32;
using cpu::Hp;
using cpu::L32;
using cpu::MemGuest;
using cpu::MemPlana;

// ---- 1. sub_824E3B38 -------------------------------------------------------------------------------------------------

// The four pixels of one table row step, widened. The guest unpacks a byte b as 1 + b * 2^-23 and computes
// fma(0x47008081, that, -0x47008081): the exact product b * 0x3B808081 rounded once, which is this multiply.
struct Fila4 {
  float32x4_t p[4];
};
[[gnu::always_inline]] inline Fila4 Desempaquetar(const uint8_t* h) {
  const float32x4_t k = vdupq_n_f32(std::bit_cast<float>(0x3B808081u));
  const uint8x16_t b = vld1q_u8(h);
  const uint16x8_t lo = vmovl_u8(vget_low_u8(b)), hi = vmovl_u8(vget_high_u8(b));
  return {{vmulq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(lo))), k),
           vmulq_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(lo))), k),
           vmulq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(hi))), k),
           vmulq_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(hi))), k)}};
}

inline void MezclarTablasColor(PPCContext& ctx, uint8_t* base) {
  const float w1 = float(ctx.f1.f64), w0 = float(ctx.f2.f64), w2 = float(ctx.f3.f64);
  // The first call also builds a constant (its guard bit); weights this small keep every value finite, so the guest's
  // min / max / pack order for NaN never matters.
  if (!PPCFPSCRRegister::FixedMode() || !(L32(MemGuest{base}, FH1_ADDR(0x832E2960u)) & 1) ||
      !(std::fabs(w0) < 1e6f && std::fabs(w1) < 1e6f && std::fabs(w2) < 1e6f)) [[unlikely]] {
    __imp__sub_824E3B38(ctx, base);
    return;
  }
  const uint32_t destino = ctx.r3.u32, paso_y = ctx.r5.u32 << 2, paso_z = ctx.r4.u32 << 2;
  const uint32_t l0 = ctx.r7.u32, l1 = ctx.r6.u32, l2 = ctx.r8.u32, l3 = ctx.r9.u32;
  const uint64_t lr = ctx.lr;
  const PPCRegister r1 = ctx.r1;
  ctx.r1.u64 = r1.u32 - 432;
  E32(MemGuest{base}, ctx.r1.u32, r1.u32);
  ctx.r3.u64 = ctx.r1.u32 + 224;
  ctx.r4.s64 = -1;
  ctx.lr = FH1_ADDR(0x824E3B78);
  __imp__sub_82462098(ctx, base);
  ctx.r3.u64 = ctx.r1.u32 + 224;
  ctx.lr = FH1_ADDR(0x824E3B80);
  __imp__sub_82C014C0(ctx, base);

  float t[16];
  for (int i = 0; i < 16; ++i) t[i] = float(double(i) * std::bit_cast<double>(0x3FB1111120000000ull));
  const float32x4_t v255 = vdupq_n_f32(255.0f);
  for (uint32_t z = 0; z < 16; ++z) {
    for (uint32_t y = 0; y < 16; ++y) {
      const uint32_t fila = z * 1024 + y * 64;
      for (uint32_t x = 0; x < 16; x += 4) {
        const uint32_t d = fila + x * 4;
        const auto lee = [&](uint32_t tabla) __attribute__((always_inline)) {
          return Desempaquetar(Hp(base, (tabla + d) & ~0xFu));
        };
        const Fila4 a0 = lee(l0), a1 = lee(l1), a2 = lee(l2), a3 = lee(l3);
        uint32x4_t n[4];
        for (int i = 0; i < 4; ++i) {
          // Bytes in memory order A R G B: the identity table's colour for this cell.
          const float32x4_t b = {t[z], t[y], t[x + i], 0.0f};
          const float32x4_t e = vfmaq_n_f32(vmulq_n_f32(vsubq_f32(a0.p[i], b), w0), vsubq_f32(a1.p[i], b), w1);
          const float32x4_t f = vfmaq_n_f32(vmulq_n_f32(vsubq_f32(a3.p[i], b), w0), vsubq_f32(a2.p[i], b), w1);
          const float32x4_t c = vaddq_f32(b, vfmaq_n_f32(e, vsubq_f32(f, e), w2));
          // The guest clamps c to [0, 1] and adds c * 255 * 2^-22 to 3.0 (ulp 2^-22, ties to even): this conversion;
          // its saturation and the narrowing's are the clamp.
          n[i] = vcvtnq_u32_f32(vmulq_f32(c, v255));
        }
        const uint16x8_t n01 = vcombine_u16(vqmovn_u32(n[0]), vqmovn_u32(n[1]));
        const uint16x8_t n23 = vcombine_u16(vqmovn_u32(n[2]), vqmovn_u32(n[3]));
        vst1q_u8(Hp(base, (destino + z * paso_z + y * paso_y + x * 4) & ~0xFu),
                 vcombine_u8(vqmovn_u16(n01), vqmovn_u16(n23)));
      }
    }
  }

  ctx.r3.u64 = ctx.r1.u32 + 224;
  ctx.lr = FH1_ADDR(0x824E3F5C);
  __imp__sub_82C01530(ctx, base);
  ctx.r1 = r1;
  ctx.lr = lr;
}

// ---- 2. sub_82F2DDC8, sub_82F2FE00 -----------------------------------------------------------------------------------

// A node's properties: n = u8(node + 31) entries of 8 bytes {key << 5 | flags, value}, big-endian.
inline uint32_t TablaPropiedades(uint8_t* base, uint32_t nodo) {
  uint16_t banderas;
  std::memcpy(&banderas, Hp(base, nodo + 28), 2);
  return nodo + (banderas & 0x0100 ? 68 : 32);
}

// Guest address of the first entry with this key, or 0. Keys are compared as stored: a key above 27 bits matches none.
[[gnu::always_inline]] inline uint32_t BuscarEntrada(uint8_t* base, uint32_t tabla, uint32_t n, uint32_t clave) {
  if (n == 0 || clave >> 27) return 0;
  constexpr uint32_t kMascara = 0xE0FFFFFFu;  // the flags are the low 5 bits of the big-endian word
  const uint32_t buscada = __builtin_bswap32(clave << 5);
  const uint8_t* const p = Hp(base, tabla);
  uint32_t i = 0;
  const uint32x4_t vm = vdupq_n_u32(kMascara), vb = vdupq_n_u32(buscada);
  for (; i + 4 <= n; i += 4) {
    const uint32x4_t a = vreinterpretq_u32_u8(vld1q_u8(p + i * 8));
    const uint32x4_t b = vreinterpretq_u32_u8(vld1q_u8(p + i * 8 + 16));
    const uint32x4_t igual = vceqq_u32(vandq_u32(vuzp1q_u32(a, b), vm), vb);
    const uint64_t bits = vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(igual)), 0);
    if (bits) return tabla + (i + (uint32_t(__builtin_ctzll(bits)) >> 4)) * 8;
  }
  for (; i < n; ++i) {
    uint32_t w;
    std::memcpy(&w, p + i * 8, 4);
    if ((w & kMascara) == buscada) return tabla + i * 8;
  }
  return 0;
}

inline void BuscarPropiedad(PPCContext& ctx, uint8_t* base) {
  const uint32_t nodo = ctx.r3.u32;
  const uint32_t tabla = TablaPropiedades(base, nodo);
  __builtin_prefetch(Hp(base, tabla) + 128);
  ctx.r3.u64 = BuscarEntrada(base, tabla, *Hp(base, nodo + 31), ctx.r4.u32);
}

inline void DentroDeLimites(PPCContext& ctx, uint8_t* base) {
  const MemGuest m{base};
  const uint32_t nodo = ctx.r4.u32;
  const int32_t valor = ctx.r5.s32;
  E32(m, nodo + 24, uint32_t(valor));
  ctx.r3.u64 = 1;
  uint16_t banderas;
  std::memcpy(&banderas, Hp(base, nodo + 28), 2);
  if (!(banderas & 0x0200)) return;
  const uint32_t tabla = TablaPropiedades(base, nodo), n = *Hp(base, nodo + 31);
  const uint32_t minimo = BuscarEntrada(base, tabla, n, L32(m, FH1_ADDR(0x834BE690u)));
  if (minimo && valor < int32_t(L32(m, minimo + 4))) {
    ctx.r3.u64 = 0;
    return;
  }
  const uint32_t maximo = BuscarEntrada(base, tabla, n, L32(m, FH1_ADDR(0x834BE720u)));
  if (maximo && valor > int32_t(L32(m, maximo + 4))) ctx.r3.u64 = 0;
}

// ---- 3. sub_82F23088, sub_82F231E0, sub_82F24848 ---------------------------------------------------------------------

// The 72 bytes of a state: a 4x4 matrix, a float, two bytes and a pair. False (nothing written) on a partial overlap.
[[gnu::always_inline]] inline bool CopiarEstado(uint8_t* base, uint32_t destino, uint32_t origen) {
  if (destino - origen < 72 || origen - destino < 72) return destino == origen;
  uint8_t* const d = Hp(base, destino);
  const uint8_t* const o = Hp(base, origen);
  const uint8x16_t a = vld1q_u8(o), b = vld1q_u8(o + 16), c = vld1q_u8(o + 32), e = vld1q_u8(o + 48);
  uint64_t f;
  std::memcpy(&f, o + 64, 8);
  vst1q_u8(d, a);
  vst1q_u8(d + 16, b);
  vst1q_u8(d + 32, c);
  vst1q_u8(d + 48, e);
  std::memcpy(d + 64, &f, 8);
  return true;
}

inline void CopiarEstadoA(PPCContext& ctx, uint8_t* base) {
  if (!CopiarEstado(base, ctx.r3.u32, ctx.r4.u32)) [[unlikely]] __imp__sub_82F23088(ctx, base);
}
inline void CopiarEstadoB(PPCContext& ctx, uint8_t* base) {
  if (!CopiarEstado(base, ctx.r3.u32, ctx.r4.u32)) [[unlikely]] __imp__sub_82F231E0(ctx, base);
}

// Stack object: +32 states, +36 capacity, +40 count.
inline void ApilarEstado(PPCContext& ctx, uint8_t* base) {
  const MemGuest m{base};
  const uint32_t pila = ctx.r3.u32, n = L32(m, pila + 40);
  const uint32_t destino = L32(m, pila + 32) + n * 72;
  // A full stack grows in the copy, and so does a state that would land on the stack object itself.
  if (n == L32(m, pila + 36) || (destino < pila + 44 && pila < destino + 72) ||
      !CopiarEstado(base, destino, ctx.r4.u32)) [[unlikely]] {
    __imp__sub_82F24848(ctx, base);
    return;
  }
  E32(m, pila + 40, n + 1);
  ctx.r3.u64 = destino;
}

// ---- 4. sub_823F4FE8 -------------------------------------------------------------------------------------------------

// Queue object: +0 ring, +4 bytes, +8 read, +12 write, +52 list {first, last}, +124 sequence, +144 pending limit,
// +148 run at once, +149 limited, +172 state. Command: function, object, data, sequence, u8 flag, next.
inline void EncolarOrden(PPCContext& ctx, uint8_t* base) {
  const MemGuest m{base};
  const MemPlana cola{Hp(base, L32(m, ctx.r3.u32 + 4))};
  const uint32_t estado = L32(cola, 172);
  const uint8_t bandera = ctx.r8.u8;
  const auto copia = [&] { __imp__sub_823F4FE8(ctx, base); };
  // States 1 and 2 record the command, 3 and 4 drop it.
  if (estado - 1 < 4 || !ctx.r7.u32 || !ctx.r5.u32 || *cola.H(148) ||
      (*cola.H(149) && !bandera && int32_t(L32(cola, 144)) <= 0)) [[unlikely]]
    return copia();

  // sub_823F5040 for 24 bytes at a multiple of 16; it needs 40 free, else its error path runs.
  constexpr int32_t kLibres = 40;
  const uint32_t inicio = L32(cola, 0), lectura = L32(cola, 8), escritura = L32(cola, 12);
  uint32_t desde = escritura;
  if (lectura < escritura) {
    if (int32_t(L32(cola, 4) - escritura + inicio) < kLibres) {
      if (int32_t(lectura - inicio) < kLibres) [[unlikely]] return copia();
      desde = inicio;
    }
  } else if (lectura > escritura ? int32_t(lectura - escritura) < kLibres : escritura != inicio) [[unlikely]] {
    return copia();
  }
  const uint32_t orden = (desde + 15) & ~15u;
  if (!orden) [[unlikely]] return copia();
  E32(cola, 12, desde + ((orden - desde + 24 + 3) & ~3u));
  const MemPlana nueva{Hp(base, orden)};
  __builtin_prefetch(nueva.H(128));

  const uint32_t secuencia = L32(cola, 124);
  E32(cola, 124, secuencia + 1);
  E32(nueva, 0, ctx.r4.u32);
  E32(nueva, 4, ctx.r5.u32);
  E32(nueva, 8, ctx.r7.u32);
  E32(nueva, 12, secuencia);
  *nueva.H(16) = bandera;
  E32(nueva, 20, 0);
  const MemPlana lista{Hp(base, L32(cola, 52))};
  if (const uint32_t ultima = L32(lista, 4)) {
    E32(m, ultima + 20, orden);
  } else {
    E32(lista, 0, orden);
  }
  E32(lista, 4, orden);
  ctx.r3.u64 = orden;
}

// ---- 5. sub_82442528 -------------------------------------------------------------------------------------------------

// a with the bits of mascara taken from b (rlwimi without rotation).
constexpr uint32_t Mezcla(uint32_t a, uint32_t b, uint32_t mascara) { return (a & ~mascara) | (b & mascara); }

inline void PonerTextura(PPCContext& ctx, uint8_t* base) {
  const MemGuest m{base};
  const uint32_t ranura = ctx.r4.u32, textura = ctx.r5.u32;
  const MemPlana disp{Hp(base, ctx.r3.u32)}, enlace{disp.H((ranura + 3230) * 4)}, p{disp.H((ranura + 48) * 24)};
  const uint32_t anterior = L32(enlace, 0);
  uint32_t valla = 0;
  if (anterior) {
    valla = L32(disp, 11036);
    // The outgoing texture goes on the recorded command buffer's reference list.
    if (!valla && (L32(disp, 11040) & L32(m, anterior))) [[unlikely]] {
      __imp__sub_82442528(ctx, base);
      return;
    }
  }
  if (textura) {
    const MemPlana t{Hp(base, textura)};
    // Texture header +28: the six words of a fetch constant. The guest address goes in as a physical one.
    const uint32_t t0 = L32(t, 28), t1 = L32(t, 32), t2 = L32(t, 36);
    const uint32_t t3 = L32(t, 40), t4 = L32(t, 44), t5 = L32(t, 48);
    const uint32_t p0 = L32(p, 0), p1 = L32(p, 4), p3 = L32(p, 12), p4 = L32(p, 16), p5 = L32(p, 20);
    const uint32_t nivel_min = std::max<uint32_t>((t4 >> 2) & 15, disp.H(ranura)[12356]);
    const uint32_t nivel_max = std::min<uint32_t>((t4 >> 6) & 15, disp.H(ranura)[12382]);
    E32(p, 0, Mezcla(t0, p0, 0x003FFC00u));
    E32(p, 4, Mezcla((((t1 >> 20) + 512) & 0x1000) + (t1 & 0x1FFFFFFFu), p1, 0x800u));
    E32(p, 8, t2);
    E32(p, 12, Mezcla(t3, p3, 0x7FF80000u));
    E32(p, 16, (p4 & 0xFFFFFC03u) | ((nivel_min << 2) & 0x3Cu) | (nivel_max << 6));
    E32(p, 20, Mezcla((((t5 >> 20) + 512) & 0x1000) + (t5 & 0x1FFFFE00u), p5, 0x1FFu));
    uint64_t sucio;
    std::memcpy(&sucio, disp.H(24), 8);
    sucio |= __builtin_bswap64(ctx.r6.u64);
    std::memcpy(disp.H(24), &sucio, 8);
  } else {
    E32(p, 0, L32(p, 0) & ~3u);
  }
  E32(enlace, 0, textura);
  if (valla) E32(m, anterior + 8, valla);
}

// ---- 6. sub_82D14DD8 -------------------------------------------------------------------------------------------------

// Three floats in guest order; lane 3 is 0.
[[gnu::always_inline]] inline float32x4_t Vertice(const uint8_t* h) {
  uint64_t xy;
  uint32_t z;
  std::memcpy(&xy, h, 8);
  std::memcpy(&z, h + 8, 4);
  return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_u64(vcombine_u64(vcreate_u64(xy), vcreate_u64(z)))));
}

// Object: +12 triangles (32 bytes: u8 group, u16 flags at +2, three vertex pointers at +4), +16 grid, +56 cells
// ({u16 count, u16 index...} each), u16 at +126 flag filter. r4 box {min, -, max}, r5 room in the output, r6 output,
// r7 group filter. Returns the triangles left in the output.
inline void TriangulosDeCaja(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_82D14DD8(ctx, base);
    return;
  }
  const MemGuest m{base};
  const uint32_t objeto = ctx.r3.u32, caja = ctx.r4.u32, sitio = ctx.r5.u32, salida = ctx.r6.u32;
  const uint32_t grupo = ctx.r7.u32 & 0xFF;
  const uint32_t filtro = (L32(m, objeto + 124) & 0xFFFF) | 0x8000u;
  const uint32_t triangulos = L32(m, objeto + 12);
  const uint64_t lr = ctx.lr;
  const PPCRegister r1 = ctx.r1;
  const uint32_t sp = r1.u32 - 12384;
  E32(m, sp, r1.u32);
  ctx.r1.u64 = sp;
  ctx.r3.u64 = objeto + 16;
  ctx.r5.u64 = 1000;
  ctx.r6.u64 = sp + 80;
  ctx.lr = FH1_ADDR(0x82D14E24);
  __imp__sub_82D132B0(ctx, base);
  ctx.r1 = r1;
  ctx.lr = lr;
  const uint32_t celdas = ctx.r3.u32;

  uint32_t total = 0;
  // The guest reads ahead 128-byte lines; here the 64-byte lines the triangle and its vertices are in.
  const auto anade = [&](uint32_t indice) __attribute__((always_inline)) {
    const uint32_t t = triangulos + indice * 32;
    E32(m, salida + total++ * 4, t);
    const uint8_t* const h = m.H(t);
    for (int i = 4; i <= 12; i += 4) {
      uint32_t v;
      std::memcpy(&v, h + i, 4);
      __builtin_prefetch(m.H(__builtin_bswap32(v)));
    }
  };
  const auto l16 = [&](uint32_t a) __attribute__((always_inline)) {
    uint16_t v;
    std::memcpy(&v, m.H(a), 2);
    return uint32_t(__builtin_bswap16(v));
  };
  if (celdas == 1) {
    const uint32_t celda = L32(m, L32(m, objeto + 56) + L32(m, sp + 80) * 4);
    const uint32_t n = celda ? l16(celda) : 0;
    if (n <= sitio)
      for (uint32_t i = 0; i < n; ++i) anade(l16(celda + 2 + i * 2));
  } else if (celdas) {
    uint32_t vistos[2048] = {};  // one bit per triangle index
    for (uint32_t c = 0; c < celdas; ++c) {
      const uint32_t celda = L32(m, L32(m, objeto + 56) + L32(m, sp + 80 + c * 4) * 4);
      const uint32_t n = celda ? l16(celda) : 0;
      if (n + total > sitio) continue;
      for (uint32_t i = 0; i < n; ++i) {
        const uint32_t indice = l16(celda + 2 + i * 2), bit = 1u << (indice & 31);
        uint32_t& palabra = vistos[indice >> 5];
        // The guest does not test the first cell for repeats.
        if (c && (palabra & bit)) continue;
        palabra |= bit;
        anade(indice);
      }
    }
  }

  uint32_t quedan = 0;
  if (total) {
    const float32x4_t minimo = Vertice(m.H(caja)), maximo = Vertice(m.H(caja + 16));
    for (uint32_t i = 0; i < total; ++i) {
      const uint32_t t = L32(m, salida + i * 4);
      const uint8_t* const h = m.H(t);
      if (!(h[0] & grupo) || !(l16(t + 2) & filtro)) continue;
      const float32x4_t a = Vertice(m.H(L32(m, t + 4))), b = Vertice(m.H(L32(m, t + 8)));
      const float32x4_t c = Vertice(m.H(L32(m, t + 12)));
      // Outside when the three vertices are past the same face; FMIN and FMAX keep a NaN, which compares false as the
      // guest's vertex by vertex test does.
      const uint32x4_t fuera = vorrq_u32(vcgtq_f32(vminq_f32(vminq_f32(a, b), c), maximo),
                                         vcltq_f32(vmaxq_f32(vmaxq_f32(a, b), c), minimo));
      if (vmaxvq_u32(fuera)) continue;
      E32(m, salida + quedan++ * 4, t);
    }
  }
  ctx.r3.u64 = quedan;
}

// ---- 7. sub_8246A598 -------------------------------------------------------------------------------------------------

inline void OrdenarPorClave(PPCContext& ctx, uint8_t* base) {
  struct Registro {
    uint8_t b[20];
    uint32_t Clave() const {
      uint32_t v;
      std::memcpy(&v, b + 8, 4);
      return __builtin_bswap32(v);
    }
  };
  if (ctx.r3.u32 == ctx.r4.u32) return;
  Registro* const primero = reinterpret_cast<Registro*>(Hp(base, ctx.r3.u32));
  Registro* const fin = reinterpret_cast<Registro*>(Hp(base, ctx.r4.u32));
  for (Registro* i = primero + 1; i != fin; ++i) {
    const Registro r = *i;
    const uint32_t clave = r.Clave();
    Registro* j = i;
    if (clave < primero->Clave()) {
      for (; j != primero; --j) *j = j[-1];
    } else {
      for (; clave < j[-1].Clave(); --j) *j = j[-1];
    }
    *j = r;
  }
}

}  // namespace fh1::marco
