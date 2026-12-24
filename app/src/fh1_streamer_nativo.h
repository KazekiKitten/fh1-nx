// FH1-nx: Streamer finished/cancelled request list purge (sub_82E47EA0), written by hand.
//
// Header only: the hook (fh1_streamer_nativo.cpp) and the host test (tools/tests/wave4_test.cpp) include it.
//
// WHAT IT IS (from generated/default/pinyon_shift_recomp.49.cpp:29247-29373):
//   sub_82E47EA0(list_ptr = r3) -> void
//   Walks the circular doubly-linked list rooted at head = L32(list_ptr + 0):
//     for (node = L32(head + 0); node != head; ) {
//       obj = L32(node + 8);
//       b40 = L8(obj + 40); b41 = L8(obj + 41);
//       if ((b40 == 4 && b41 == 4) || b40 == 6) {
//         prev = L32(node + 4); next = L32(node + 0);
//         E32(prev + 0, next); E32(next + 4, prev);
//         __imp__sub_824A5C78(node + 8);
//         __imp__sub_823FD208(node);
//         E32(list_ptr + 4, L32(list_ptr + 4) - 1);
//         node = next;
//       } else {
//         node = L32(node + 0);
//       }
//     }
//
// WHY IT WAS HOT:
//   14.4% of Guest 82E4B478 (~1.3 ms/frame on Core 2), held inside a critical section.
//   The recompiled walk runs volatile loads with zero prefetching, pushes a 128-byte guest stack
//   frame and saves r28-r31 unconditionally even when 0 nodes match, and chases node -> obj -> b40/b41
//   one serial DRAM miss at a time.
//
// OPTIMISATIONS:
//   - Lazy guest stack frame pushed only when a node actually matches and invokes guest callees.
//   - 4-wide MLP-pipelined batching for flat-heap nodes (< 0xDFFFE000): prefetches up to 4
//     obj+40 cache lines in parallel on Cortex-A57, then checks (b40, b41) sequentially.
//   - Immediately discards any prefetched remainder if a matching node invokes guest callees.

#pragma once

#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_82E47EA0);
extern "C" REX_FUNC(__imp__sub_82E4CF90);
extern "C" REX_FUNC(__imp__sub_824A5C78);
extern "C" REX_FUNC(__imp__sub_823FD208);
extern "C" REX_FUNC(__imp__sub_8247F018);
extern "C" REX_FUNC(__imp__RtlEnterCriticalSection);
extern "C" REX_FUNC(__imp__RtlLeaveCriticalSection);
extern "C" REX_FUNC(__imp__sub_82E4CEE0);
extern "C" REX_FUNC(__imp__sub_82E4CB78);
extern "C" REX_FUNC(__imp__sub_82E49C08);
extern "C" REX_FUNC(__imp__sub_82E48580);
extern "C" REX_FUNC(__imp__sub_82544510);
extern "C" REX_FUNC(__imp__sub_824AFB20);
extern "C" REX_FUNC(__imp__sub_82E4A4E0);
extern "C" REX_FUNC(__imp__sub_82DE7330);
extern "C" REX_FUNC(__imp__sub_82D8E600);
extern "C" REX_FUNC(sub_82E47EA0);

namespace fh1::streamer_purga {

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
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

inline uint32_t L32(uint8_t* base, uint32_t a) { return L32Raw(Hp(base, a)); }
inline void E32(uint8_t* base, uint32_t a, uint32_t v) { E32Raw(Hp(base, a), v); }

inline bool DebePurgar(const uint8_t* obj_p) {
  // Exact match of ((b40 == 4 && b41 == 4) || b40 == 6).
  uint16_t raw;
  std::memcpy(&raw, obj_p + 40, 2);
  // Little-endian: low byte is b40, high byte is b41.
  const uint8_t b40 = static_cast<uint8_t>(raw & 0xFFu);
  return (b40 == 6u) || (raw == 0x0404u);
}

inline bool EsPlano(uint32_t a) {
  return (a - 0x10000u) < (0xDFFFE000u - 0x10000u);
}

inline void Procesar(PPCContext& ctx, uint8_t* base) {
  const uint64_t saved_lr = ctx.lr;
  const uint32_t list_ptr = ctx.r3.u32;
  const uint32_t head = L32(base, list_ptr + 0);
  uint32_t node = L32(base, head + 0);

  if (node == head) {
    return;
  }

  uint8_t* const cnt_p = Hp(base, list_ptr + 4);
  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 128u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  auto unlink_and_free = [&](uint32_t dead) -> uint32_t {
    uint32_t prev, next;
    if (EsPlano(dead)) [[likely]] {
      const uint8_t* const dp = Hp(base, dead);
      next = L32Raw(dp + 0);
      prev = L32Raw(dp + 4);
    } else {
      next = L32(base, dead + 0);
      prev = L32(base, dead + 4);
    }
    E32(base, prev + 0, next);
    E32(base, next + 4, prev);
    push_frame();
    ctx.r3.u64 = static_cast<uint64_t>(dead) + 8u;
    ctx.lr = FH1_ADDR(0x82E47F20);
    __imp__sub_824A5C78(ctx, base);
    ctx.r3.u64 = dead;
    ctx.lr = FH1_ADDR(0x82E47F28);
    __imp__sub_823FD208(ctx, base);
    E32Raw(cnt_p, L32Raw(cnt_p) - 1u);
    return next;
  };

  uint32_t batch_lim = 4;
  while (node != head) {
    // Adaptive MLP-pipelined flat-heap scan: starts at 4, widens to 8 on clean batches
    // (overlapping up to 8 node -> obj+40 misses on Cortex-A57's 10 L1D LFBs), and
    // drops to 1 whenever a match fires so bursty purges never waste speculative walks.
    if (EsPlano(node)) [[likely]] {
      if (batch_lim == 1u) {
        const uint8_t* const np = Hp(base, node);
        const uint32_t nxt = L32Raw(np + 0);
        const uint32_t obj = L32Raw(np + 8);
        if (EsPlano(obj)) [[likely]] {
          if (nxt != head && EsPlano(nxt)) {
            __builtin_prefetch(Hp(base, nxt), 0, 1);
          }
          if (DebePurgar(Hp(base, obj))) {
            node = unlink_and_free(node);
          } else {
            node = nxt;
            batch_lim = 4u;
          }
          continue;
        }
      } else {
        uint32_t b_node[8];
        uint32_t b_obj[8];
        uint32_t k = 0;
        uint32_t cur = node;

        while (k < batch_lim && cur != head && EsPlano(cur)) {
          const uint8_t* const np = Hp(base, cur);
          const uint32_t nxt = L32Raw(np + 0);
          const uint32_t obj = L32Raw(np + 8);
          if (!EsPlano(obj)) break;
          __builtin_prefetch(Hp(base, obj + 40), 0, 1);
          b_node[k] = cur;
          b_obj[k] = obj;
          ++k;
          cur = nxt;
        }
        if (cur != head && EsPlano(cur)) {
          __builtin_prefetch(Hp(base, cur), 0, 1);
        }

        if (k > 0) [[likely]] {
          bool purged = false;
          for (uint32_t j = 0; j < k; ++j) {
            if (DebePurgar(Hp(base, b_obj[j]))) [[unlikely]] {
              node = unlink_and_free(b_node[j]);
              batch_lim = 1u;
              purged = true;
              break;
            }
          }
          if (!purged) {
            node = cur;
            batch_lim = 8u;
          }
          continue;
        }
      }
    }

    // Generic fallback for non-flat or low addresses.
    const uint32_t obj = L32(base, node + 8);
    const uint8_t b40 = *Hp(base, obj + 40);
    const bool match = (b40 == 6u) || (b40 == 4u && *Hp(base, obj + 41) == 4u);
    if (match) [[unlikely]] {
      node = unlink_and_free(node);
      batch_lim = 1u;
    } else {
      node = L32(base, node + 0);
    }
  }

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// Streamer dependency-map recursive check (sub_82E4CEE0) with inlined RB-tree
// hit path for std::map::operator[] (sub_82E4CB78).
// Generated:
//   sub_82E4CEE0: generated/default/pinyon_shift_recomp.36.cpp:28445-28572
//   sub_82E4CB78: generated/default/pinyon_shift_recomp.195.cpp:27522-27695
//
// Avoids 128B+160B guest frames, r28-r31 saves, and volatile RB-tree loads on
// every lookup hit; delegates to __imp__sub_82E4CB78 only on an insertion miss.
// ---------------------------------------------------------------------------
inline uint32_t BuscarMapaDependencias(PPCContext& ctx, uint8_t* base, uint32_t map_addr,
                                       uint32_t key_ptr, bool& frame_pushed, uint32_t r1_orig) {
  const uint32_t head = L32(base, map_addr + 4u);
  uint32_t y = head;
  uint32_t cur = L32(base, head + 4u);
  const uint32_t key = L32(base, key_ptr);
  if (*Hp(base, cur + 29u) == 0u) [[likely]] {
    do {
      const uint32_t nkey = L32(base, cur + 12u);
      if (nkey < key) {
        cur = L32(base, cur + 8u);
      } else {
        y = cur;
        cur = L32(base, cur + 0u);
      }
    } while (*Hp(base, cur + 29u) == 0u);
  }
  if (y != head && !(key < L32(base, y + 12u))) [[likely]] {
    return y + 16u;
  }
  // Miss: push lazy frame once and delegate insertion to __imp__sub_82E4CB78.
  if (!frame_pushed) [[unlikely]] {
    const uint32_t sp = r1_orig - 128u;
    E32(base, sp, r1_orig);
    ctx.r1.u32 = sp;
    frame_pushed = true;
  }
  ctx.r3.u64 = map_addr;
  ctx.r4.u64 = key_ptr;
  ctx.lr = FH1_ADDR(0x82E4CEFCu);
  __imp__sub_82E4CB78(ctx, base);
  return ctx.r3.u32;
}

inline uint32_t VerificarDependenciasRec(PPCContext& ctx, uint8_t* base, uint32_t self,
                                         uint32_t key_ptr, bool& frame_pushed, uint32_t r1_orig) {
  const uint32_t val = BuscarMapaDependencias(ctx, base, self + 92u, key_ptr, frame_pushed, r1_orig);
  uint32_t list_head = L32(base, val + 0u);
  uint32_t node = L32(base, list_head + 0u);
  while (node != list_head) {
    const uint32_t obj = L32(base, node + 8u);
    const uint8_t b40 = *Hp(base, obj + 40u);
    bool ok = false;
    if (b40 == 6u) {
      ok = true;
    } else if (b40 == 4u && *Hp(base, obj + 41u) == 4u) {
      ok = (VerificarDependenciasRec(ctx, base, self, node + 8u, frame_pushed, r1_orig) != 0u);
    }
    if (!ok) {
      return 0u;
    }
    node = L32(base, node + 0u);
    list_head = L32(base, val + 0u);
  }
  return 1u;
}

inline void VerificarDependenciasStreamer(PPCContext& ctx, uint8_t* base) {
  const uint64_t saved_lr = ctx.lr;
  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  const uint32_t res =
      VerificarDependenciasRec(ctx, base, ctx.r3.u32, ctx.r4.u32, frame_pushed, r1_orig);
  if (frame_pushed) [[unlikely]] {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
  ctx.r3.u64 = res;
}

// ---------------------------------------------------------------------------
// Streamer request state processor fast-path (sub_82E49C08)
// Generated: generated/default/pinyon_shift_recomp.204.cpp:27181-27641
//
// Fast-exits in 1 branch when req == 0; otherwise acquires req+4 CS with a
// lightweight 128B frame (instead of 432B + r27-r31 saves), checks (b40, b41),
// and when not in an actionable state (b41==4 && (b40==0 || b40==2)) releases
// CS and calls __imp__sub_82E48580(req) directly. Actionable requests release
// CS and delegate cleanly to __imp__sub_82E49C08.
// ---------------------------------------------------------------------------
inline void ProcesarEstadoStreamerRapido(PPCContext& ctx, uint8_t* base) {
  const uint32_t req = ctx.r4.u32;
  if (req == 0u) [[likely]] {
    return;
  }
  const uint32_t self = ctx.r3.u32;
  const uint64_t saved_lr = ctx.lr;
  const uint32_t r1_orig = ctx.r1.u32;
  const uint32_t sp = r1_orig - 128u;
  E32(base, sp, r1_orig);
  ctx.r1.u32 = sp;

  const uint32_t cs = req + 4u;
  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E49C30u);
  __imp__RtlEnterCriticalSection(ctx, base);

  const uint8_t b40 = *Hp(base, req + 40u);
  const uint8_t b41 = *Hp(base, req + 41u);
  const bool accionable = (b41 == 4u) && (b40 == 0u || b40 == 2u);

  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E49ED8u);
  __imp__RtlLeaveCriticalSection(ctx, base);

  if (!accionable) [[likely]] {
    ctx.r3.u64 = req;
    ctx.lr = FH1_ADDR(0x82E49EE0u);
    __imp__sub_82E48580(ctx, base);
    ctx.r1.u32 = r1_orig;
    ctx.lr = saved_lr;
    return;
  }

  ctx.r1.u32 = r1_orig;
  ctx.lr = saved_lr;
  ctx.r3.u64 = self;
  ctx.r4.u64 = req;
  __imp__sub_82E49C08(ctx, base);
}

// ---------------------------------------------------------------------------
// Streamer pending request list scan + dispatch + purge (sub_82E4CF90)
// Generated: generated/default/pinyon_shift_recomp.123.cpp:29418-29616
//
// Walks the same circular doubly-linked list at self+112 under critical section
// self+124, collecting entries whose obj+41 == 0 and sub_82E4CEE0(self, node+8)
// returns non-zero into a local list, then dispatches them outside the CS and
// calls sub_82E47EA0(self+112) under the CS.
//
// Optimisations:
//   - Adaptive 4->8-wide MLP-pipelined flat-heap scan overlapping up to 8
//     node -> obj+41 cache misses in flight with zero volatile loads or
//     REX_LOOP_BARRIER() per-iteration head reloads.
//   - Calls VerificarDependenciasRec directly in C++ (inlined RB-tree lookup).
//   - Drops to single-node mode on bursts of matches and reloads node->next
//     and head whenever a matching node invokes guest callees.
// ---------------------------------------------------------------------------
[[gnu::noinline]] inline void DispatchScanHit(PPCContext& ctx, uint8_t* base, uint32_t self,
                                              uint32_t sp, uint32_t hit) {
  const uint32_t obj_slot = hit + 8u;
#if defined(FH1_STREAMER_TEST_MOCK_CEE0)
  ctx.r3.u64 = self;
  ctx.r4.u64 = obj_slot;
  ctx.lr = FH1_ADDR(0x82E4CFE8);
  __imp__sub_82E4CEE0(ctx, base);
  const uint32_t ok = ctx.r3.u32 & 0xFFu;
#else
  bool frame_pushed = true;  // ProcesarEscaneo already pushed sp = r1_orig - 160u.
  const uint32_t ok = VerificarDependenciasRec(ctx, base, self, obj_slot, frame_pushed, sp);
#endif
  if (ok != 0u) {
    ctx.r3.u64 = sp + 88u;
    ctx.r4.u64 = L32(base, sp + 88u);
    ctx.r5.u64 = obj_slot;
    ctx.lr = FH1_ADDR(0x82E4D000);
    __imp__sub_82544510(ctx, base);
  }
}

inline void ProcesarEscaneo(PPCContext& ctx, uint8_t* base) {
  const uint64_t saved_lr = ctx.lr;
  const uint32_t r1_orig = ctx.r1.u32;
  const uint32_t self = ctx.r3.u32;

  const uint32_t sp = r1_orig - 160u;
  E32(base, sp, r1_orig);
  ctx.r1.u32 = sp;

  ctx.r3.u64 = sp + 88u;
  ctx.r4.u64 = sp + 80u;
  ctx.lr = FH1_ADDR(0x82E4CFAC);
  __imp__sub_8247F018(ctx, base);

  const uint32_t cs = self + 124u;
  const uint32_t list_ptr = self + 112u;
  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E4CFB8);
  __imp__RtlEnterCriticalSection(ctx, base);

  uint32_t head = L32(base, list_ptr);
  uint32_t node = L32(base, head + 0u);
  uint32_t batch_lim = 4u;
  while (node != head) {
    if (EsPlano(node)) [[likely]] {
      if (batch_lim == 1u) {
        const uint8_t* const np = Hp(base, node);
        const uint32_t nxt = L32Raw(np + 0u);
        const uint32_t obj = L32Raw(np + 8u);
        if (EsPlano(obj)) [[likely]] {
          if (nxt != head && EsPlano(nxt)) {
            __builtin_prefetch(Hp(base, nxt), 0, 1);
          }
          if (*(Hp(base, obj + 41u)) == 0u) {
            DispatchScanHit(ctx, base, self, sp, node);
            node = L32(base, node + 0u);
            head = L32(base, list_ptr);
          } else {
            node = nxt;
            batch_lim = 4u;
          }
          continue;
        }
      } else {
        uint32_t b_node[8];
        uint32_t b_obj[8];
        uint32_t k = 0;
        uint32_t cur = node;

        while (k < batch_lim && cur != head && EsPlano(cur)) {
          const uint8_t* const np = Hp(base, cur);
          const uint32_t nxt = L32Raw(np + 0u);
          const uint32_t obj = L32Raw(np + 8u);
          if (!EsPlano(obj)) break;
          __builtin_prefetch(Hp(base, obj + 41u), 0, 1);
          b_node[k] = cur;
          b_obj[k] = obj;
          ++k;
          cur = nxt;
        }
        if (cur != head && EsPlano(cur)) {
          __builtin_prefetch(Hp(base, cur), 0, 1);
        }

        if (k > 0) [[likely]] {
          bool matched = false;
          for (uint32_t j = 0; j < k; ++j) {
            if (*(Hp(base, b_obj[j] + 41u)) == 0u) [[unlikely]] {
              const uint32_t hit = b_node[j];
              DispatchScanHit(ctx, base, self, sp, hit);
              node = L32(base, hit + 0u);
              head = L32(base, list_ptr);
              batch_lim = 1u;
              matched = true;
              break;
            }
          }
          if (!matched) {
            node = cur;
            batch_lim = 8u;
          }
          continue;
        }
      }
    }

    // Generic fallback for non-flat or low addresses.
    const uint32_t obj = L32(base, node + 8u);
    if (*Hp(base, obj + 41u) == 0u) [[unlikely]] {
      DispatchScanHit(ctx, base, self, sp, node);
      batch_lim = 1u;
    }
    node = L32(base, node + 0u);
    head = L32(base, list_ptr);
  }

  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E4D018);
  __imp__RtlLeaveCriticalSection(ctx, base);

  const uint32_t local_head = L32(base, sp + 88u);
  uint32_t lnode = L32(base, local_head + 0u);
  while (lnode != local_head) {
    ctx.r3.u64 = sp + 84u;
    ctx.r4.u64 = lnode + 8u;
    ctx.lr = FH1_ADDR(0x82E4D038);
    __imp__sub_824AFB20(ctx, base);

    const uint32_t obj4 = L32(base, sp + 84u);
    if (*Hp(base, obj4 + 41u) != 4u) {
      ctx.r3.u64 = L32(base, FH1_ADDR(0x834B36A8u));
      ctx.r4.u64 = obj4;
      ctx.r5.u64 = L32(base, self + 108u);
      ctx.lr = FH1_ADDR(0x82E4D054);
      __imp__sub_82E4A4E0(ctx, base);
    }

    ctx.r3.u64 = sp + 84u;
    ctx.lr = FH1_ADDR(0x82E4D05C);
    __imp__sub_82DE7330(ctx, base);

    lnode = L32(base, lnode + 0u);
  }

  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E4D070);
  __imp__RtlEnterCriticalSection(ctx, base);

  *Hp(base, sp + 80u) = 0u;
  ctx.r3.u64 = list_ptr;
  ctx.r4.u64 = 0u;
  ctx.lr = FH1_ADDR(0x82E4D088);
  sub_82E47EA0(ctx, base);

  ctx.r3.u64 = cs;
  ctx.lr = FH1_ADDR(0x82E4D090);
  __imp__RtlLeaveCriticalSection(ctx, base);

  ctx.r3.u64 = sp + 88u;
  ctx.lr = FH1_ADDR(0x82E4D098);
  __imp__sub_82D8E600(ctx, base);

  ctx.r3.u64 = L32(base, sp + 88u);
  ctx.lr = FH1_ADDR(0x82E4D0A0);
  __imp__sub_823FD208(ctx, base);

  ctx.r3.s64 = 1;
  ctx.r1.u32 = r1_orig;
  ctx.lr = saved_lr;
}

}  // namespace fh1::streamer_purga
