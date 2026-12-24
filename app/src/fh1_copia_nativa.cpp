// FH1-nx: the game's bulk copy from an unaligned source (sub_82A7B3C4) as a native byte copy.
//
// The game's memcpy (sub_82A6DAD0) copies under 256 bytes with sub_82A7D730; above, it aligns the destination to
// 128 bytes, copies the whole 128-byte blocks with sub_82A7B0A0 (a 16-byte aligned source) or sub_82A7B3C4 (any
// other), and the rest with sub_82A7D730. sub_82A7B3C4 (r3 the destination, r4 the source, r5 the bytes, a multiple of
// 128) reads the source in aligned 16-byte loads, realigns them with vperm and stores them with stvlx; v64 and v65,
// r30 and r31 are saved below r1 and restored. Its effect a caller can see is the copied bytes.
//
// Its generated form (22,000 arm64 instructions of 128-bit shuffles over ctx) broke the game's data when GCC compiled
// it differently: with its loop barriers (build C), without volatile, with PGO (docs/progress.md, the barrier
// bisection). The native copies the same bytes; it declines (the generated copy runs) for a size that is not a
// multiple of 128, a destination not 16-byte aligned, overlapping ranges, or a range across a host-offset boundary.
//
// fh1_nativo_copia: 0 the generated copy, 1 the native (default).

#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_tu4_natives.h"

REXCVAR_DEFINE_INT32(fh1_nativo_copia, 1, "FH1",
                     "The game's bulk copy from an unaligned source (sub_82A7B3C4): 0 the recompiled copy, 1 a native "
                     "byte copy (the same bytes)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82A7B3C4);
extern "C" REX_FUNC(__imp__sub_823F3138);

namespace {

std::atomic<uint32_t> declinadas{0};

uint8_t* Host(uint8_t* base, uint32_t a) { return base + a + rex::memory::detail::PhysicalHostOffset(a); }

// [a, a + n) in one host region (one host offset), not past 4 GB.
bool UnaRegion(uint32_t a, uint32_t n) {
  const uint64_t ultimo = uint64_t(a) + n - 1;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) == rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
}

}  // namespace

extern "C" REX_FUNC(sub_82A7B3C4) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_copia);
  const uint32_t destino = ctx.r3.u32, origen = ctx.r4.u32, bytes = ctx.r5.u32;
  const bool solapan = uint64_t(destino) < uint64_t(origen) + bytes && uint64_t(origen) < uint64_t(destino) + bytes;
  if (modo == 0 || bytes == 0 || (bytes & 127) || (destino & 15) || solapan || !UnaRegion(destino, bytes) ||
      !UnaRegion(origen, bytes)) {
    if (modo != 0 && bytes && declinadas.fetch_add(1, std::memory_order_relaxed) < 4) {
      REXLOG_WARN("[copia] native declined (destination {:08X}, source {:08X}, {} bytes): the generated copy runs",
                  destino, origen, bytes);
    }
    __imp__sub_82A7B3C4(ctx, base);
    return;
  }
  std::memcpy(Host(base, destino), Host(base, origen), bytes);
  // As the generated copy leaves them: the pointers past the copy, nothing left to copy.
  ctx.r3.u64 = uint64_t(destino) + bytes;
  ctx.r4.u64 = uint64_t(origen) + 16 + bytes;  // its first lvx reads from r4 + 16
  ctx.r5.u64 = 0;
}

// The game's other memcpy (sub_823F3138: r3 the destination, returned, r4 the source, r5 the bytes), used by FMOD and the
// main thread. Without overlap the result is the same bytes (its dcbzl only touches lines it then fills).
extern "C" REX_FUNC(sub_823F3138) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_copia);
  const uint32_t destino = ctx.r3.u32, origen = ctx.r4.u32, bytes = ctx.r5.u32;
  if (modo == 0 || bytes == 0 || (uint64_t(destino) < uint64_t(origen) + bytes && uint64_t(origen) < uint64_t(destino) + bytes) ||
      !UnaRegion(destino, bytes) || !UnaRegion(origen, bytes)) {
    __imp__sub_823F3138(ctx, base);
    return;
  }
  std::memcpy(Host(base, destino), Host(base, origen), bytes);
}
