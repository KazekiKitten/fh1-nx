// FH1-nx: the hook of FMOD's SFX reverb (sub_8300D580), written by hand in fh1_reverb_nativo.h.
//
// fh1_reverb_nativo: 0 the recompiled copy; 1 the native (the copy when the native declines a call: overlapping
// buffers, see Rangos_); 2 check: every call runs the copy and then the native on the same input, compares every
// byte either can write, logs the first differences, and keeps the copy's result. A summary line every 2000 calls.
// The native is a strong sub_8300D580 over the generated weak alias; the caller's direct call goes through it
// (tools/switch/route_host_overrides.py, app/CMakeLists.txt).

#include "fh1_reverb_nativo.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_INT32(fh1_nativo_reverb, 1, "FH1",
                     "FMOD's SFX reverb (sub_8300D580): 0 the recompiled copy, 1 the hand-written native, 2 check "
                     "(both on every call, compared and logged; the copy's result is kept)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_8300D580);

namespace {

std::atomic<uint32_t> llamadas{0}, declinadas{0}, comprobadas{0}, distintas{0};

// Equal words, or two NaNs (their payloads follow the compiler's operand order in both).
bool MismaPalabra(const uint8_t* a, const uint8_t* b) {
  uint32_t x, y;
  std::memcpy(&x, a, 4);
  std::memcpy(&y, b, 4);
  if (x == y) return true;
  x = __builtin_bswap32(x);
  y = __builtin_bswap32(y);
  float fx, fy;
  std::memcpy(&fx, &x, 4);
  std::memcpy(&fy, &y, 4);
  return std::isnan(fx) && std::isnan(fy);
}

void Resumen(uint32_t n) {
  if (n % 2000 == 0) {
    REXLOG_INFO("[reverb] {} calls: {} declined, {} checked, {} with differences", n,
                declinadas.load(std::memory_order_relaxed), comprobadas.load(std::memory_order_relaxed),
                distintas.load(std::memory_order_relaxed));
  }
}

void Comprobar(PPCContext& ctx, uint8_t* base, const fh1::reverb::Rangos& r) {
  using fh1::reverb::Hp;
  std::vector<std::vector<uint8_t>> antes(r.n), copia(r.n);
  for (int i = 0; i < r.n; ++i) {
    antes[i].assign(Hp(base, r.dir[i]), Hp(base, r.dir[i]) + r.bytes[i]);
  }
  PPCContext c1 = ctx;
  __imp__sub_8300D580(c1, base);
  for (int i = 0; i < r.n; ++i) copia[i].assign(Hp(base, r.dir[i]), Hp(base, r.dir[i]) + r.bytes[i]);
  for (int i = 0; i < r.n; ++i) std::memcpy(Hp(base, r.dir[i]), antes[i].data(), r.bytes[i]);
  PPCContext c2 = ctx;
  fh1::reverb::Procesar(c2, base);
  static const char* const kNombres[] = {"S",      "[S+500]", "[S+504]", "pre",    "taps",   "ap1",
                                         "ap2",    "line0",   "line1",   "line2",  "line3",  "line4",
                                         "line5",  "line6",   "line7",   "mono",   "in",     "out"};
  bool igual = true;
  for (int i = 0; i < r.n; ++i) {
    const uint8_t* nativo = Hp(base, r.dir[i]);
    for (uint64_t k = 0; k + 4 <= r.bytes[i]; k += 4) {
      if (MismaPalabra(nativo + k, copia[i].data() + k)) continue;
      if (igual && distintas.fetch_add(1, std::memory_order_relaxed) < 16) {
        uint32_t x, y;
        std::memcpy(&x, copia[i].data() + k, 4);
        std::memcpy(&y, nativo + k, 4);
        REXLOG_WARN("[reverb] check: {} +{} copy {:08X} native {:08X} (S {:08X}, {} channels, {} frames, mask {:04X})",
                    kNombres[i], k, __builtin_bswap32(x), __builtin_bswap32(y), ctx.r3.u32, ctx.r6.s32, ctx.r7.u32,
                    ctx.r10.u32 & 0xFFFF);
      }
      igual = false;
      break;
    }
  }
  comprobadas.fetch_add(1, std::memory_order_relaxed);
  for (int i = 0; i < r.n; ++i) std::memcpy(Hp(base, r.dir[i]), copia[i].data(), r.bytes[i]);
  ctx = c1;
}

}  // namespace

extern "C" REX_FUNC(sub_8300D580) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_reverb);
  if (modo == 0 || !PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_8300D580(ctx, base);
    return;
  }
  fh1::reverb::Rangos r;
  if (!fh1::reverb::Rangos_(ctx, base, r)) [[unlikely]] {
    if (declinadas.fetch_add(1, std::memory_order_relaxed) < 4) {
      // The ranges in Rangos_'s order: 0-1 S's two field blocks, 2 [S+500], 3 [S+504], 4-7 the pre-delay, 8-tap and
      // two allpass lines, 8-15 the 8 delay lines, 16 the mono input [S+4], 17 in, 18 out.
      std::string rangos;
      for (int i = 0; i < r.n; ++i) {
        rangos += fmt::format(" {}:{:08X}+{:X}", i, r.dir[i], r.bytes[i]);
      }
      REXLOG_WARN("[reverb] native declined (S {:08X}, in {:08X}, out {:08X}, {} channels, {} frames, {} lines): {} "
                  "(ranges {} and {}); the copy runs. Ranges:{}",
                  ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.s32, ctx.r7.u32,
                  ctx.r3.u32 ? int32_t(fh1::reverb::L32(base, ctx.r3.u32 + 720)) : 0, r.motivo ? r.motivo : "?", r.a, r.b, rangos);
    }
    __imp__sub_8300D580(ctx, base);
    if (modo == 2) Resumen(llamadas.fetch_add(1, std::memory_order_relaxed) + 1);
    return;
  }
  if (modo == 2) [[unlikely]] {
    const uint32_t n = llamadas.fetch_add(1, std::memory_order_relaxed) + 1;
    Comprobar(ctx, base, r);
    Resumen(n);
    return;
  }
  fh1::reverb::Procesar(ctx, base);
}
