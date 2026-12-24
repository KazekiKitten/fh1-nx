// FH1-nx: FMOD's DSP graph traversal & read (DSPI::read, sub_82FB76C0), written by hand.
//
// Header only: the hook (fh1_dsp_grafo_nativo.cpp) and the host test (tools/tests/wave4_test.cpp) include it.
//
// WHAT IT IS (from generated/default/pinyon_shift_recomp.3.cpp:33642-34770):
//   sub_82FB76C0(self = r3, outbuffer = r4, outchannels = r5, length = r6,
//                speakermode = r7, speakermodechannels = r8, tick = r9) -> r3 (FMOD_RESULT)
//   Traverses self's circular doubly-linked input connection list (head at self+44), skips inactive/bypassed/paused
//   inputs, recursively calls active inputs' vtable[2] (usually DSPI::read itself), mixes active connections into
//   self->mBuffer, snaps ramping matrices on silent connections (D3D half-float unpack/pack), invokes self's DSP read
//   callback (self+156) if present and unbypassed, caches multi-output fanout buffers, and writes history ring buffer.
//
// WHY IT WAS HOT:
//   184 profile samples (25.6% of all 4 FMOD threads, #1 guest function in heavy races). 118 of those samples were
//   pointer-chasing inactive nodes in the input list with volatile loads, zero prefetching, redundant dirty stores to
//   inp->mFlags (even when IDLE bit 0x10 was already set), 304B guest stack frames + 15 GPR/2 FPR saves per recursion,
//   and indirect dispatch table lookups even when vtable[2] == 0x82FB76C0 (direct self-recursion).
//
// OPTIMISATIONS:
//   - Non-volatile guest loads/stores with fast low-address host pointer conversion (< 0xDFFFE000).
//   - Software prefetch of the next linked-list node before checking the current node.
//   - Avoid dirtying inp->mFlags / self->mFlags cache lines when bit 0x10 is already in the desired state.
//   - Direct C++ recursion when child vtable[2] == 0x82FB76C0 (skips indirect dispatch, guest stack frame, and
//     30-register ctx save/restore).
//   - Lazy single 128-byte guest linkage frame pushed only if a non-native guest callee is actually invoked.
//   - Native std::memset / std::memcpy for buffer clears/copies when within a single host view region.
//   - Exact scalar D3D half-float unpack/pack matching vupkd3d128/vpkd3d128 without 16-byte stack round-trips.
//   - Falls back cleanly to __imp__sub_82FB76C0 if FMOD profiling (sys->mFlags & 0x20) is enabled.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_82FB76C0);
extern "C" REX_FUNC(__imp__sub_82FAC780);
extern "C" REX_FUNC(__imp__sub_82FAB640);
extern "C" REX_FUNC(__imp__sub_82FAC8A8);
extern "C" REX_FUNC(sub_82FAE0B8);
extern "C" REX_FUNC(__imp__sub_8245E938);
extern "C" REX_FUNC(sub_823F3138);

namespace fh1::dsp_grafo {

// FH1 default.xex indirect dispatch table layout (matches pinyon_shift_pch.h REX_LOOKUP_FUNC).
constexpr uint64_t kImagenBase = 0x82000000ull;
constexpr uint64_t kImagenTam = FH1_ADDR(0x1620000ull);
constexpr uint64_t kCodigoBase = FH1_ADDR(0x823E0000ull);
constexpr uint64_t kCodigoTam = FH1_ADDR(0xE0F59Cull);
constexpr uint64_t kReservaThunks = 0x10000ull;
constexpr uint32_t kAddrDspRead = FH1_ADDR(0x82FB76C0u);

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
  return ultimo <= 0xFFFFFFFFull;
#else
  if (ultimo < fh1::kFinLlano) [[likely]] return true;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) == rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
#endif
}

inline uint32_t L32Raw(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

inline void E32Raw(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

inline uint64_t L64Raw(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}

inline void E64Raw(uint8_t* p, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(p, &v, 8);
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  return L32Raw(Hp(base, a));
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  E32Raw(Hp(base, a), v);
}

inline uint16_t L16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, Hp(base, a), 2);
  return __builtin_bswap16(v);
}

inline void E16(uint8_t* base, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(Hp(base, a), &v, 2);
}

inline float Lf(uint8_t* base, uint32_t a) {
  const uint32_t v = L32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

inline void LlamarIndirecta(PPCContext& ctx, uint8_t* base, uint32_t destino) {
  PPCFunc* f = nullptr;
  if (uint64_t(uint32_t(destino - uint32_t(kCodigoBase))) < kCodigoTam + kReservaThunks) [[likely]] {
    f = *reinterpret_cast<PPCFunc**>(base + kImagenBase + kImagenTam +
                                     (uint64_t(destino - uint32_t(kCodigoBase)) * 2));
  }
  if (!f) [[unlikely]] {
    ctx.last_indirect_target = destino;
    f = rex::runtime::ResolveIndirectFunction(destino);
  }
  f(ctx, base);
}

// Exact bit-for-bit match of generated vupkd3d128(..., 20) on lane 0.
inline float UnpackF16D3D(uint16_t h) {
  const uint32_t t = h;
  uint32_t bits;
  if ((t & 0x7C00u) == 0) {
    bits = (t & 0x8000u) << 16;
  } else {
    bits = ((t & 0x8000u) << 16) | (((t & 0x7C00u) + 0x1C000u) << 13) | ((t & 0x03FFu) << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

// Exact bit-for-bit match of generated vpkd3d128(..., 5, 2, 0) on lane 2.
inline uint16_t PackF16D3D(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  const uint32_t abs_u = u & 0x7FFFFFFFu;
  float abs_f;
  std::memcpy(&abs_f, &abs_u, 4);
  const uint8_t exp = (abs_f != abs_f) || (abs_f > 65504.0f) ? 0xFFu : uint8_t((u & 0x7F800000u) >> 23);
  const uint16_t mant = (exp != 0xFFu) ? uint16_t((u & 0x7FE000u) >> 13) : 0u;
  uint16_t res;
  if (exp != 0xFFu) {
    if (exp > 0x70u) {
      res = uint16_t(((exp - 0x70u) << 10) + mant);
    } else if (0x71u - exp > 31u) {
      res = 0u;
    } else {
      res = uint16_t((0x400u + mant) >> (0x71u - exp));
    }
  } else {
    res = 0x7FFFu;
  }
  res |= uint16_t((u & 0x80000000u) >> 16);
  return res;
}

struct MarcoPila {
  PPCContext& ctx;
  uint8_t* base;
  uint32_t r1_orig;
  bool empujado = false;

  inline void Asegurar() {
    if (!empujado) [[unlikely]] {
      const uint32_t nuevo = r1_orig - 128u;
      E32(base, nuevo, r1_orig);
      ctx.r1.u32 = nuevo;
      empujado = true;
    }
  }
  inline void Restaurar() {
    if (empujado) {
      ctx.r1.u32 = r1_orig;
    }
  }
};

inline void CeroMem(MarcoPila& marco, uint32_t dst, uint32_t bytes) {
  if (bytes == 0) return;
  if (UnaRegion(dst, bytes)) [[likely]] {
    std::memset(Hp(marco.base, dst), 0, bytes);
    return;
  }
  marco.Asegurar();
  marco.ctx.r3.u64 = dst;
  marco.ctx.r4.s64 = 0;
  marco.ctx.r5.u64 = bytes;
  marco.ctx.lr = FH1_ADDR(0x82FB7958);
  __imp__sub_8245E938(marco.ctx, marco.base);
}

inline void CopiaMem(MarcoPila& marco, uint32_t dst, uint32_t src, uint32_t bytes) {
  if (bytes == 0) return;
  const bool solapan =
      uint64_t(dst) < uint64_t(src) + bytes && uint64_t(src) < uint64_t(dst) + bytes;
  if (!solapan && UnaRegion(dst, bytes) && UnaRegion(src, bytes)) [[likely]] {
    std::memcpy(Hp(marco.base, dst), Hp(marco.base, src), bytes);
    return;
  }
  marco.Asegurar();
  marco.ctx.r3.u64 = dst;
  marco.ctx.r4.u64 = src;
  marco.ctx.r5.u64 = bytes;
  marco.ctx.lr = FH1_ADDR(0x82FB7AE4);
  sub_823F3138(marco.ctx, marco.base);
}

// Exact match of sub_82FAC780(conn = r3, outch = r4, spk_ch = r5) -> r3 (0 if identity, 37/65 otherwise).
// Generated: generated/default/pinyon_shift_recomp.5.cpp:32855-33004
inline int32_t EsMatrizIdentidad(uint8_t* base, uint32_t conn, int32_t outch, int32_t spk_ch) {
  if (spk_ch != outch) return 37;
  if (L16(base, conn + 144u) != 0u) return 65;
  if (double(Lf(base, conn + 148u)) != 1.0) return 65;
  for (int32_t r = 0; r < outch; ++r) {
    const uint32_t row_ptr = L32(base, conn + 40u + static_cast<uint32_t>(r) * 4u);
    for (int32_t c = 0; c < spk_ch; ++c) {
      const uint16_t h = L16(base, row_ptr + static_cast<uint32_t>(c) * 2u);
      if (r == c) {
        // UnpackF16D3D(h) == 1.0f iff h == 0x3C00u.
        if (h != 0x3C00u) return 65;
      } else {
        if (h != 0u) return 65;
      }
    }
  }
  return 0;
}

// Recursive native body of DSPI::read (sub_82FB76C0).
inline uint64_t DspReadRec(MarcoPila& marco, uint32_t self, uint32_t outbuffer_ptr,
                           uint32_t outchannels_ptr, uint32_t length_ptr, uint64_t speakermode_u64,
                           uint64_t speakermodechannels_u64, uint32_t tick) {
  uint8_t* const base = marco.base;
  PPCContext& ctx = marco.ctx;
#if defined(__SWITCH__)
  constexpr bool self_flat = true;
  uint8_t* const self_p = Hp(base, self);
  const uint32_t sys = L32Raw(self_p + 20);
  constexpr bool sys_flat = true;
  const uint8_t* const sys_p = Hp(base, sys);
#else
  const bool self_flat = (self < 0xDFFFE000u);
  uint8_t* const self_p = self_flat ? (Hp(base, self)) : nullptr;
  const uint32_t sys = self_flat ? L32Raw(self_p + 20) : L32(base, self + 20);
  const bool sys_flat = (sys < 0xDFFFE000u);
  const uint8_t* const sys_p = sys_flat ? (Hp(base, sys)) : nullptr;
#endif

  // If FMOD profiling is active on this system, delegate this node to the recompiled copy.
  const uint32_t sys_flags = sys_flat ? L32Raw(sys_p + 28) : L32(base, sys + 28);
  if (sys_flags & 0x20u) [[unlikely]] {
    marco.Asegurar();
    ctx.r3.u64 = self;
    ctx.r4.u64 = outbuffer_ptr;
    ctx.r5.u64 = outchannels_ptr;
    ctx.r6.u64 = length_ptr;
    ctx.r7.u64 = speakermode_u64;
    ctx.r8.u64 = speakermodechannels_u64;
    ctx.r9.u64 = tick;
    ctx.lr = FH1_ADDR(0x82FB7804);
    __imp__sub_82FB76C0(ctx, base);
    return ctx.r3.u64;
  }

  const uint32_t max_len = sys_flat ? L32Raw(sys_p + 1212) : L32(base, sys + 1212);
  uint8_t* const len_p = Hp(base, length_ptr);
  if (L32Raw(len_p) > max_len) {
    E32Raw(len_p, max_len);
  }

  uint8_t* const outbuf_p = Hp(base, outbuffer_ptr);
  uint8_t* const outch_p = Hp(base, outchannels_ptr);

  // Read self tick (+280) and flags (+284) together; check cached tick BEFORE dirtying self+284 or
  // zeroing outbuffer/outchannels to avoid up to 4 wasted stores on fanout cache hits.
  uint32_t self_tick, self_flags;
  if (self_flat) [[likely]] {
    const uint64_t tf = L64Raw(self_p + 280);
    self_tick = static_cast<uint32_t>(tf >> 32);
    self_flags = static_cast<uint32_t>(tf);
  } else {
    self_tick = L32(base, self + 280);
    self_flags = L32(base, self + 284);
  }

  if (self_tick == tick) {
    E32Raw(outbuf_p, self_flat ? L32Raw(self_p + 272) : L32(base, self + 272));
    E32Raw(outch_p, self_flat ? L32Raw(self_p + 304) : L32(base, self + 304));
    if (self_flags & 0x10u) {
      if (self_flat) {
        E32Raw(self_p + 284, self_flags & ~0x10u);
      } else {
        E32(base, self + 284, self_flags & ~0x10u);
      }
    }
    return 0;
  }

  // Mark self IDLE (0x10) only if not already set (avoids dirtying shared cache lines).
  if ((self_flags & 0x10u) == 0) {
    if (self_flat) {
      E32Raw(self_p + 284, self_flags | 0x10u);
    } else {
      E32(base, self + 284, self_flags | 0x10u);
    }
  }
  E32Raw(outbuf_p, 0);
  E32Raw(outch_p, 0);

  uint64_t res = 0;
  bool has_mixed = false;
  const int32_t spk_ch = static_cast<int32_t>(speakermodechannels_u64);
  const uint32_t head = self + 44;
  uint32_t node = self_flat ? L32Raw(self_p + 44) : L32(base, head);

  while (node != head) {
    // Fast MLP-pipelined batch for flat-heap nodes: overlap up to 12 independent
    // node -> conn -> inp cache misses on Cortex-A57 (10 L1D line-fill buffers) before
    // checking flags sequentially. Single-input lists bypass the 12-wide stack buffer.
#if defined(__SWITCH__)
    auto es_plano = [](uint32_t a) -> bool { return a >= 0x10000u; };
#else
    auto es_plano = [](uint32_t a) -> bool { return (a - 0x10000u) < 0xDFFEE000u; };
#endif
    uint32_t conn = 0;
    uint32_t inp = 0;
    bool active_found = false;

    if (es_plano(node)) [[likely]] {
      const uint8_t* const np0 = Hp(base, node);
      const uint32_t nxt0 = L32Raw(np0 + 0);
      if (nxt0 == head) {
        // 1-input fast path (very common for effect DSPs): skip 12-wide stack arrays.
        const uint32_t c0 = L32Raw(np0 + 8);
        if (es_plano(c0)) [[likely]] {
          const uint32_t ip0 = L32Raw(Hp(base, c0 + 136));
          if (es_plano(ip0)) [[likely]] {
            uint8_t* const ip = Hp(base, ip0);
            const uint64_t tf = L64Raw(ip + 280);
            const uint32_t inp_flags = static_cast<uint32_t>(tf);
            if ((inp_flags & 0x2u) == 0 || (inp_flags & 0x108u) != 0) [[likely]] {
              const uint64_t new_tf = (static_cast<uint64_t>(tick) << 32) | (inp_flags | 0x10u);
              if (new_tf != tf) {
                E64Raw(ip + 280, new_tf);
              }
              break;
            }
            conn = c0;
            inp = ip0;
            active_found = true;
          }
        }
      } else {
        constexpr uint32_t kBatch = 12;
        uint32_t b_node[kBatch];
        uint32_t b_conn[kBatch];
        uint32_t b_inp[kBatch];
        uint32_t k = 0;
        uint32_t cur = node;

        // Stage 1: gather up to 12 list nodes & prefetch their DSPConnectionI::mInput (+136).
        while (k < kBatch && cur != head && es_plano(cur)) {
          const uint8_t* const np = Hp(base, cur);
          const uint32_t nxt = L32Raw(np + 0);
          const uint32_t c = L32Raw(np + 8);
          if (!es_plano(c)) break;
          __builtin_prefetch(Hp(base, c + 136), 0, 1);
          b_node[k] = cur;
          b_conn[k] = c;
          ++k;
          cur = nxt;
        }
        if (cur != head && es_plano(cur)) {
          __builtin_prefetch(Hp(base, cur), 0, 1);
        }

        if (k > 0) [[likely]] {
          // Stage 2: resolve inp = conn->mInput (+136) and prefetch inp+280.
          uint32_t valid_k = 0;
          for (; valid_k < k; ++valid_k) {
            const uint32_t ip = L32Raw(Hp(base, b_conn[valid_k] + 136));
            if (!es_plano(ip)) break;
            __builtin_prefetch(Hp(base, ip + 280), 0, 1);
            b_inp[valid_k] = ip;
          }

          // Stage 3: sequentially inspect each input so aliasing inputs (inp[a] == inp[b])
          // observe prior writes in exact program order.
          for (uint32_t j = 0; j < valid_k; ++j) {
            uint8_t* const ip = Hp(base, b_inp[j]);
            const uint64_t tf = L64Raw(ip + 280);
            const uint32_t inp_flags = static_cast<uint32_t>(tf);
            if ((inp_flags & 0x2u) == 0 || (inp_flags & 0x108u) != 0) [[likely]] {
              const uint32_t new_flags = inp_flags | 0x10u;
              const uint64_t new_tf = (static_cast<uint64_t>(tick) << 32) | new_flags;
              if (new_tf != tf) {
                E64Raw(ip + 280, new_tf);
              }
              continue;
            }
            // Active node found at index j! Prefetch vtable/sys/head (inp+0..63) and callback (inp+156).
            __builtin_prefetch(ip, 0, 1);
            __builtin_prefetch(ip + 128, 0, 1);
            node = b_node[j];
            conn = b_conn[j];
            inp = b_inp[j];
            active_found = true;
            break;
          }

          if (!active_found) {
            node = (valid_k == k) ? cur : b_node[valid_k];
            if (valid_k == k) {
              continue;
            }
            // Fall through to generic single-node path for b_node[valid_k].
          }
        }
      }
    }

    if (!active_found) {
      const uint32_t next_node = L32(base, node + 0);
      if (next_node != head) {
        __builtin_prefetch(Hp(base, next_node), 0, 1);
      }
      conn = L32(base, node + 8);
      inp = L32(base, conn + 136);
      const uint32_t inp_flags = L32(base, inp + 284);

      // Active (0x2) and none of paused/bypassed/etc. (0x108 = 0x1F8 & ~0xF0).
      if ((inp_flags & 0x2u) == 0 || (inp_flags & 0x108u) != 0) [[likely]] {
        if ((inp_flags & 0x10u) == 0) {
          E32(base, inp + 284, inp_flags | 0x10u);
        }
        if (L32(base, inp + 280) != tick) {
          E32(base, inp + 280, tick);
        }
        node = next_node;
        continue;
      }
    }

    // Active input: dispatch vtable[2] (DSPI::read or subclass override).
    const uint32_t vtbl = L32(base, inp + 0);
    const uint32_t fn = L32(base, vtbl + 8);
    if (fn == kAddrDspRead) {
      res = DspReadRec(marco, inp, outbuffer_ptr, outchannels_ptr, length_ptr, speakermode_u64,
                       speakermodechannels_u64, tick);
    } else {
      marco.Asegurar();
      ctx.r3.u64 = inp;
      ctx.r4.u64 = outbuffer_ptr;
      ctx.r5.u64 = outchannels_ptr;
      ctx.r6.u64 = length_ptr;
      ctx.r7.u64 = speakermode_u64;
      ctx.r8.u64 = speakermodechannels_u64;
      ctx.r9.u64 = tick;
      ctx.lr = FH1_ADDR(0x82FB7804);
      LlamarIndirecta(ctx, base, fn);
      res = ctx.r3.u64;
    }
    if (static_cast<int32_t>(res) != 0) {
      break;
    }

    const uint32_t inp_after = L32(base, conn + 136);
    bool need_mix = true;
    if (L32(base, inp_after + 284) & 0x10u) {
      need_mix = false;
    } else {
      const uint32_t sf = L32(base, self + 284);
      if (sf & 0x10u) {
        E32(base, self + 284, sf & ~0x10u);
      }
      if (static_cast<int32_t>(L32(base, self + 68)) <= 1 &&
          double(Lf(base, conn + 148)) == 1.0) {
        need_mix = false;
        if (static_cast<int32_t>(L32(base, self + 220)) == 6 &&
            static_cast<int32_t>(L32(base, outchannels_ptr)) != spk_ch) {
          need_mix = true;
        } else {
          if (L16(base, conn + 146) != 0) {
#if defined(FH1_DSP_TEST_MOCK_C780)
            marco.Asegurar();
            ctx.r3.u64 = conn;
            ctx.r4.u64 = L32(base, outchannels_ptr);
            ctx.r5.u64 = speakermodechannels_u64;
            ctx.lr = FH1_ADDR(0x82FB78A8);
            __imp__sub_82FAC780(ctx, base);
            if (ctx.r3.s32 != 0) {
              need_mix = true;
            }
#else
            const int32_t outch_cur = static_cast<int32_t>(L32(base, outchannels_ptr));
            if (EsMatrizIdentidad(base, conn, outch_cur, spk_ch) != 0) {
              need_mix = true;
            }
#endif
          }
          if (!need_mix && L32(base, self + 156) != 0) {
            const int32_t ch140 = static_cast<int32_t>(L32(base, self + 140));
            if (ch140 != 0 && ch140 != static_cast<int32_t>(L32(base, outchannels_ptr))) {
              need_mix = true;
            }
          }
        }
      }
    }

    if (need_mix) {
      if (L16(base, conn + 146) == 0) {
        const int32_t outch = static_cast<int32_t>(L32(base, outchannels_ptr));
        if ((spk_ch == outch || outch == 0) && double(Lf(base, conn + 148)) == 1.0) {
          marco.Asegurar();
          ctx.r3.u64 = conn;
          ctx.lr = FH1_ADDR(0x82FB7918);
          __imp__sub_82FAB640(ctx, base);
        } else {
          marco.Asegurar();
          ctx.r3.u64 = conn;
          ctx.f1.f64 = 0.0;
          ctx.r5.u64 = speakermodechannels_u64;
          ctx.r6.u64 = static_cast<uint32_t>(outch);
          ctx.r7.u64 = speakermode_u64;
          ctx.lr = FH1_ADDR(0x82FB7930);
          __imp__sub_82FAC8A8(ctx, base);
        }
        E16(base, conn + 146, 1);
      }
      if (!has_mixed) {
        const uint32_t len = L32(base, length_ptr);
        const uint32_t bytes = static_cast<uint32_t>(static_cast<int32_t>(len) * spk_ch) << 2;
        CeroMem(marco, L32(base, self + 272), bytes);
      }
      marco.Asegurar();
      ctx.r3.u64 = conn;
      ctx.r4.u64 = L32(base, self + 272);
      ctx.r5.u64 = L32(base, outbuffer_ptr);
      ctx.r6.u64 = speakermodechannels_u64;
      ctx.r7.u64 = L32(base, outchannels_ptr);
      ctx.r8.u64 = L32(base, length_ptr);
      ctx.lr = FH1_ADDR(0x82FB7974);
      sub_82FAE0B8(ctx, base);
      has_mixed = true;
    } else if (L16(base, conn + 144) != 0) {
      // Silent connection with active ramp: snap current matrix to target * volume and zero deltas.
      int16_t rows = static_cast<int16_t>(L16(base, conn + 36));
      for (int32_t row = 0; row < rows; ++row) {
        int16_t cols = static_cast<int16_t>(L16(base, conn + 38));
        const uint32_t row_off = static_cast<uint32_t>(row) * 4u;
        for (int32_t col = 0; col < cols; ++col) {
          const uint32_t src_row = L32(base, conn + 40 + row_off);
          const uint32_t dst_row = L32(base, conn + 72 + row_off);
          const uint32_t delta_row = L32(base, conn + 104 + row_off);
          const double vol = double(Lf(base, conn + 148));
          const uint32_t col_off = static_cast<uint32_t>(col) * 2u;
          const float v = UnpackF16D3D(L16(base, src_row + col_off));
          const float scaled = float(vol * double(v));
          E16(base, dst_row + col_off, PackF16D3D(scaled));
          E16(base, delta_row + col_off, 0);
          cols = static_cast<int16_t>(L16(base, conn + 38));
        }
        rows = static_cast<int16_t>(L16(base, conn + 36));
      }
      E16(base, conn + 144, 0);
    }

    const uint32_t inp_end = L32(base, conn + 136);
    E32(base, inp_end + 280, tick);
    // Re-read node->next in case an active child mutated the graph.
    node = L32(base, node + 0);
  }

  if (has_mixed) {
    E32(base, outbuffer_ptr, L32(base, self + 272));
    E32(base, outchannels_ptr, static_cast<uint32_t>(spk_ch));
  }

  // Invoke DSP read callback if present and not bypassed (mFlags & 4 == 0).
  const uint32_t cb = L32(base, self + 156);
  if (cb != 0 && (L32(base, self + 284) & 4u) == 0) {
    uint32_t inbuf = L32(base, outbuffer_ptr);
    const uint32_t selfbuf = L32(base, self + 272);
    if (inbuf == selfbuf) {
      if (inbuf != 0) {
        const uint32_t ch = L32(base, outchannels_ptr);
        const uint32_t len = L32(base, length_ptr);
        const uint32_t tempbuf = L32(base, L32(base, self + 20) + 1220);
        const uint32_t bytes =
            static_cast<uint32_t>(static_cast<int32_t>(ch) * static_cast<int32_t>(len)) << 2;
        CopiaMem(marco, tempbuf, inbuf, bytes);
      }
      inbuf = L32(base, L32(base, self + 20) + 1220);
    } else if (inbuf == 0) {
      inbuf = L32(base, L32(base, self + 20) + 1220);
    }

    const int32_t fixed_ch = static_cast<int32_t>(L32(base, self + 140));
    if (fixed_ch != 0) {
      E32(base, outchannels_ptr, static_cast<uint32_t>(fixed_ch));
      const uint32_t len = L32(base, length_ptr);
      const int32_t ch140 = static_cast<int32_t>(L32(base, self + 140));
      const uint32_t bytes = static_cast<uint32_t>(static_cast<int32_t>(len) * ch140) << 2;
      CeroMem(marco, inbuf, bytes);
    } else if (static_cast<int32_t>(L32(base, outchannels_ptr)) == 0) {
      E32(base, outchannels_ptr, static_cast<uint32_t>(spk_ch));
    }

    if (L32(base, self + 284) & 0x10u) {
      const uint32_t ch = L32(base, outchannels_ptr);
      const uint32_t len = L32(base, length_ptr);
      const uint32_t bytes =
          static_cast<uint32_t>(static_cast<int32_t>(ch) * static_cast<int32_t>(len)) << 2;
      CeroMem(marco, inbuf, bytes);
    }

    E32(base, self + 28, self);
    marco.Asegurar();
    const uint32_t outch_cb = L32(base, outchannels_ptr);
    ctx.r3.u64 = self + 28;
    ctx.r4.u64 = inbuf;
    ctx.r5.u64 = L32(base, self + 272);
    ctx.r6.u64 = L32(base, length_ptr);
    ctx.r7.u64 = outch_cb;
    ctx.r8.u64 = outch_cb;
    ctx.lr = FH1_ADDR(0x82FB7B80);
    LlamarIndirecta(ctx, base, cb);

    E32(base, outbuffer_ptr, L32(base, self + 272));
    const uint32_t sf = L32(base, self + 284);
    if (sf & 0x10u) {
      E32(base, self + 284, sf & ~0x10u);
    }
  }

  // Multi-output fanout caching (mNumOutputs > 1 && mType != 8).
  if (static_cast<int32_t>(L32(base, self + 72)) > 1 &&
      static_cast<int32_t>(L32(base, self + 220)) != 8) {
    if (!has_mixed) {
      const uint32_t cur_out = L32(base, outbuffer_ptr);
      const uint32_t selfbuf = L32(base, self + 272);
      if (cur_out != selfbuf) {
        const uint32_t ch = L32(base, outchannels_ptr);
        const uint32_t len = L32(base, length_ptr);
        const uint32_t bytes =
            static_cast<uint32_t>(static_cast<int32_t>(ch) * static_cast<int32_t>(len)) << 2;
        if (cur_out != 0) {
          CopiaMem(marco, selfbuf, cur_out, bytes);
        } else {
          CeroMem(marco, selfbuf, bytes);
        }
        E32(base, outbuffer_ptr, L32(base, self + 272));
      }
    }
    E32(base, self + 304, L32(base, outchannels_ptr));
    const uint32_t sf = L32(base, self + 284);
    if (sf & 0x10u) {
      E32(base, self + 284, sf & ~0x10u);
    }
  }

  // History ring buffer (mHistoryBuff at self + 296).
  const uint32_t hist = L32(base, self + 296);
  if (hist != 0) {
    uint32_t src_ptr = L32(base, outbuffer_ptr);
    if (static_cast<int32_t>(L32(base, outchannels_ptr)) == 0) {
      E32(base, outchannels_ptr, static_cast<uint32_t>(spk_ch));
    }
    uint32_t rem = L32(base, length_ptr);
    while (rem != 0) {
      const uint32_t hpos = L32(base, self + 300);
      const uint32_t chunk = (hpos + rem > 16384u) ? (16384u - hpos) : rem;
      const uint32_t outbuf_cur = L32(base, outbuffer_ptr);
      const uint32_t ch = L32(base, outchannels_ptr);
      const uint32_t dst =
          hist + (static_cast<uint32_t>(static_cast<int32_t>(ch) * static_cast<int32_t>(hpos)) << 2);
      const uint32_t bytes =
          static_cast<uint32_t>(static_cast<int32_t>(ch) * static_cast<int32_t>(chunk)) << 2;
      if (outbuf_cur == 0) {
        CeroMem(marco, dst, bytes);
      } else {
        CopiaMem(marco, dst, src_ptr, bytes);
      }
      const uint32_t ch2 = L32(base, outchannels_ptr);
      rem -= chunk;
      const uint32_t nhpos = L32(base, self + 300) + chunk;
      E32(base, self + 300, nhpos);
      src_ptr += static_cast<uint32_t>(static_cast<int32_t>(ch2) * static_cast<int32_t>(chunk)) << 2;
      if (nhpos >= 16384u) {
        E32(base, self + 300, 0);
      }
    }
  }

  return res;
}

inline void Procesar(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint64_t saved_lr = ctx.lr;
  MarcoPila marco{ctx, base, ctx.r1.u32, false};
  const uint64_t res =
      DspReadRec(marco, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u64, ctx.r8.u64, ctx.r9.u32);
  marco.Restaurar();
  ctx.lr = saved_lr;
  ctx.r12.u64 = saved_lr;
  ctx.r3.u64 = res;
}

}  // namespace fh1::dsp_grafo
