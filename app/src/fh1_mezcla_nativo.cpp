// FH1-nx: the hooks of FMOD's mixing kernels written by hand in fh1_mezcla_nativo.h (sub_82F496F8, sub_83000278,
// sub_83000350, sub_82FCD580). Strong sub_X over the generated weak aliases; their callers' direct calls go through
// them (tools/switch/route_host_overrides.py, app/CMakeLists.txt).
//
// fh1_nativo_mezcla: 0 the recompiled copies; 1 the natives; 2 check: every call runs the copy and then the native on
// the same memory, compares what either can write, logs the first differences ("[mezcla]") and keeps the copy's
// result. A summary line every 20000 calls in check mode.

#include "fh1_mezcla_nativo.h"

#include <atomic>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_INT32(fh1_nativo_mezcla, 1, "FH1",
                     "FMOD's mixing kernels (IIR sub_82F496F8, mono/stereo mixes sub_83000278/sub_83000350, biquad "
                     "sub_82FCD580): 0 the "
                     "recompiled copies, 1 the hand-written natives, 2 check (both on every call, compared and "
                     "logged; the copies' results are kept)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82F496F8);
extern "C" REX_FUNC(__imp__sub_83000278);
extern "C" REX_FUNC(__imp__sub_83000350);
extern "C" REX_FUNC(__imp__sub_82FCD580);

namespace {

using fh1::cpu::Tramo;

std::atomic<uint32_t> comprobadas{0}, distintas{0}, declinadas{0}, nativas{0}, llamadas{0};

// Every call counts: a summary every 20,000 (what ran native, declined or was checked), in every mode.
int32_t Modo() {
  static const int32_t modo = REXCVAR_GET(fh1_nativo_mezcla);
  const uint32_t n = llamadas.fetch_add(1, std::memory_order_relaxed) + 1;
  if (n % 20000 == 0) {
    REXLOG_INFO("[mezcla] {} calls: {} native, {} declined, {} checked ({} with differences)", n,
                nativas.load(std::memory_order_relaxed), declinadas.load(std::memory_order_relaxed),
                comprobadas.load(std::memory_order_relaxed), distintas.load(std::memory_order_relaxed));
  }
  return PPCFPSCRRegister::FixedMode() ? modo : 0;
}

template <typename Copia, typename Nativo>
void Comprobar(const char* nombre, PPCContext& ctx, uint8_t* base, const Tramo* tramos, int n, Copia copia,
               Nativo nativo) {
  fh1::cpu::Diferencia d;
  const bool igual = fh1::cpu::Comprobar(ctx, base, tramos, n, copia, nativo, &d);
  if (!igual && distintas.fetch_add(1, std::memory_order_relaxed) < 16) {
    REXLOG_WARN("[mezcla] check: {} range {} +{}: copy {:08X} native {:08X}", nombre, d.tramo, d.desplazamiento,
                d.copia, d.nativo);
  }
  comprobadas.fetch_add(1, std::memory_order_relaxed);
}

// What a mix can touch: src and dst over its blocks and tail (rounded out to 16 bytes).
int TramosMezcla(const PPCContext& ctx, bool estereo, Tramo* t) {
  const uint32_t n = ctx.r5.u32;
  const uint32_t src = ctx.r3.u32 & ~0xFu, dst = ctx.r4.u32 & ~0xFu;
  t[0] = {src, ((n * (estereo ? 8u : 4u)) | 0xFu) + 17};
  t[1] = {dst, ((n * 8u) | 0xFu) + 17};
  return 2;
}

}  // namespace

extern "C" REX_FUNC(sub_82F496F8) {
  const int32_t modo = Modo();
  if (modo == 0 || !fh1::mezcla::IirPuede(ctx)) {
    if (modo != 0) declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82F496F8(ctx, base);
    return;
  }
  if (modo == 2) {
    const uint32_t n = ctx.r3.u32;
    const uint32_t bytes = n ? 16 * (((n - 1) >> 2) + 1) + 16 : 0;
    const Tramo t[6] = {{(ctx.r8.u32 + 16) & ~0xFu, 32},  {(ctx.r9.u32 + 16) & ~0xFu, 32},
                        {ctx.r6.u32 & ~0xFu, bytes},      {ctx.r7.u32 & ~0xFu, bytes},
                        {ctx.r4.u32 & ~0xFu, bytes},      {ctx.r5.u32 & ~0xFu, bytes}};
    Comprobar("sub_82F496F8", ctx, base, t, 6, __imp__sub_82F496F8, fh1::mezcla::Iir);
    return;
  }
  nativas.fetch_add(1, std::memory_order_relaxed);
  fh1::mezcla::Iir(ctx, base);
}

extern "C" REX_FUNC(sub_83000278) {
  const int32_t modo = Modo();
  if (modo == 0) {
    __imp__sub_83000278(ctx, base);
  } else if (modo == 2) {
    Tramo t[2];
    Comprobar("sub_83000278", ctx, base, t, TramosMezcla(ctx, false, t), __imp__sub_83000278,
              fh1::mezcla::Mezclar<false>);
  } else {
    nativas.fetch_add(1, std::memory_order_relaxed);
    fh1::mezcla::Mezclar<false>(ctx, base);
  }
}

extern "C" REX_FUNC(sub_83000350) {
  const int32_t modo = Modo();
  if (modo == 0) {
    __imp__sub_83000350(ctx, base);
  } else if (modo == 2) {
    Tramo t[2];
    Comprobar("sub_83000350", ctx, base, t, TramosMezcla(ctx, true, t), __imp__sub_83000350,
              fh1::mezcla::Mezclar<true>);
  } else {
    nativas.fetch_add(1, std::memory_order_relaxed);
    fh1::mezcla::Mezclar<true>(ctx, base);
  }
}

extern "C" REX_FUNC(sub_82FCD580) {
  const int32_t modo = Modo();
  if (modo == 0 || !fh1::mezcla::BiquadPuede(ctx, base)) {
    if (modo != 0) declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82FCD580(ctx, base);
    return;
  }
  if (modo == 2) {
    const uint32_t bytes = ctx.r7.s32 > 0 ? ctx.r6.u32 * uint32_t(ctx.r7.s32) * 4 : 0;
    const Tramo t[4] = {{ctx.r3.u32 + 332, 280}, {fh1::mezcla::kDesnormal, 4}, {ctx.r4.u32, bytes},
                        {ctx.r5.u32, bytes}};
    Comprobar("sub_82FCD580", ctx, base, t, 4, __imp__sub_82FCD580, fh1::mezcla::Biquad_);
    return;
  }
  nativas.fetch_add(1, std::memory_order_relaxed);
  fh1::mezcla::Biquad_(ctx, base);
}
