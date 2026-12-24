// FH1-nx: the vehicle physics natives (fh1_fisica_nativo.h): the overrides, their setting and their guard.
//
// fh1_nativo_fisica: 0 the generated copies; 1 the natives, with the guard (below); 2 verify: every call runs the
// native without writing and then the generated copy, and compares what each writes (the generated copy's writes
// stay: the game runs as with 0).
//
// The guard (docs/native-plan.md, porting guide 9.3): the first 512 calls of each native, then 1 in 4,096, are
// verified as in mode 2; one difference logs both sides and turns that native off for the session. Two NaNs count as
// equal (their payload follows the compiler's operand order). A summary every 200,000 calls.

#include "fh1_fisica_nativo.h"

#include <atomic>
#include <chrono>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_INT32(fh1_nativo_fisica, 1, "FH1",
                     "Hand-written natives of the vehicle physics (the tyre forces sub_82D21DB0, the wheels' moving "
                     "averages sub_82D2B168, the impulse between two bodies sub_82D2F070, a separation along a frame "
                     "sub_82D1D4E8, a wheel's contact load sub_82D2EC70, the box planes sub_82D123D0): 0 the recompiled code, 1 the natives (their first "
                     "calls and 1 in 4096 checked against the recompiled code; a difference turns that native off; the "
                     "contact load cannot be checked, its virtual call would run twice), 2 every call checked (slow)")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82D21DB0);
extern "C" REX_FUNC(__imp__sub_82D2B168);
extern "C" REX_FUNC(__imp__sub_82D2F070);
extern "C" REX_FUNC(__imp__sub_82D1D4E8);
extern "C" REX_FUNC(__imp__sub_82D2EC70);
extern "C" REX_FUNC(__imp__sub_82D123D0);
extern "C" REX_FUNC(__imp__sub_82D145B8);

namespace {

using namespace fh1::fisica;

struct Guardia {
  const char* nombre;
  bool es_145b8 = false;
  std::atomic<bool> apagada{false};
  std::atomic<bool> calentado{false};  // set once warmup (< 512 exact verified calls) completes
  // Keep mutated global counters off the read-mostly apagada/calentado cache line.
  alignas(64) std::atomic<uint64_t> llamadas{0};
  std::atomic<uint64_t> nativas{0}, verificadas{0}, declinadas{0}, diferencias{0};
  std::atomic<uint64_t> contactos{0}, sin_confirmar{0};  // used by sub_82D145B8

  bool Verificar(uint64_t n, int32_t modo) const { return modo == 2 || n <= 512; }

  void LogResumen(uint64_t n) const {
    if (es_145b8) {
      REXLOG_INFO("[fisica] {}: {} calls, {} native (no contact), {} native contacts, {} verified, {} "
                  "declined, {} differences, {} contacts the check could not confirm{}",
                  nombre, n, nativas.load(std::memory_order_relaxed), contactos.load(std::memory_order_relaxed),
                  verificadas.load(std::memory_order_relaxed), declinadas.load(std::memory_order_relaxed),
                  diferencias.load(std::memory_order_relaxed), sin_confirmar.load(std::memory_order_relaxed),
                  apagada.load(std::memory_order_relaxed) ? " (turned OFF)" : "");
    } else {
      REXLOG_INFO("[fisica] {}: {} calls, {} native, {} verified, {} declined, {} differences{}", nombre, n,
                  nativas.load(std::memory_order_relaxed), verificadas.load(std::memory_order_relaxed),
                  declinadas.load(std::memory_order_relaxed), diferencias.load(std::memory_order_relaxed),
                  apagada.load(std::memory_order_relaxed) ? " (turned OFF)" : "");
    }
  }

  // Exact per-call path (warmup <= 512, modo == 0, or modo == 2).
  // Once 512 verified warmup calls pass with 0 differences in modo == 1, calentado flips true and
  // subsequent calls take the zero-bookkeeping fast path (no counter writes, no 1-in-4096 live re-verify,
  // no periodic Main-thread SD-card REXLOG_INFO flushes).
  uint64_t ContarLlamadaExacta(int32_t modo) {
    const uint64_t n = llamadas.fetch_add(1, std::memory_order_relaxed) + 1;
    if (modo == 1 && n > 512 && !calentado.load(std::memory_order_relaxed)) {
      if (!calentado.exchange(true, std::memory_order_release) && !apagada.load(std::memory_order_relaxed)) {
        REXLOG_INFO("[fisica] {}: warmup verified (512/512, 0 diffs); switching to zero-overhead fast path", nombre);
      }
    }
    if (modo == 2 && n % 200000 == 0) {
      LogResumen(n);
    }
    return n;
  }
};

#if !FH1_IS_TITLE_UPDATE_V4
Guardia g21DB0{"tyre forces sub_82D21DB0"};
Guardia g2B168{"moving averages sub_82D2B168"};
Guardia g2F070{"two-body impulse sub_82D2F070"};
Guardia g1D4E8{"frame separation sub_82D1D4E8"};
Guardia g2EC70{"contact load sub_82D2EC70"};
#endif
Guardia g123D0{"box planes sub_82D123D0"};
Guardia g145B8{"box contact sub_82D145B8", true};
// While sub_82D145B8's check runs the copy, sub_82D123D0 inside it must not run its own copy (which writes below the
// frame, where the check looks for the collector's calls).
thread_local bool t_planos_solo_nativo = false;

bool MismoValor(uint32_t x, uint32_t y) {
  auto nan = [](uint32_t v) { return (v & 0x7F800000u) == 0x7F800000u && (v & 0x007FFFFFu) != 0; };
  return x == y || (nan(x) && nan(y));
}

bool MismoVector(const uint8_t* memoria, V calculado) {
  alignas(16) uint8_t b[16];
  StoreV(b, calculado);
  for (int k = 0; k < 16; k += 4) {
    if (!MismoValor(Load32(memoria + k), Load32(b + k))) return false;
  }
  return true;
}

}  // namespace

#if !FH1_IS_TITLE_UPDATE_V4  // TU4 changed the wheel and car structs these read: base game only
extern "C" REX_FUNC(sub_82D21DB0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  Guardia& g = g21DB0;
  const uint32_t o = ctx.r3.u32, a = ctx.r4.u32, b = ctx.r5.u32, sp = ctx.r1.u32;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones21DB0 m;
    if (__builtin_expect(Resolver21DB0(base, o, a, b, sp, m), 1)) {
      const Neumatico r = FuerzasNeumatico(m);
      Escribir21DB0(m, o, a, b, r);
      return;
    }
    __imp__sub_82D21DB0(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  Regiones21DB0 m;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver21DB0(base, o, a, b, sp, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D21DB0(ctx, base);
    return;
  }
  const Neumatico r = FuerzasNeumatico(m);
  if (!verificar) [[likely]] {
    Escribir21DB0(m, o, a, b, r);
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  // Verified: the generated copy writes; its writes are compared with the native's.
  __imp__sub_82D21DB0(ctx, base);
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  const struct {
    uint32_t off, valor;
  } palabras[] = {{6332, r.o6332}, {6336, r.o6336}, {7404, r.o7404}, {8428, r.o8428}, {9452, r.o9452}, {10476, r.o10476}};
  bool igual = MismoVector(m.a, r.fuerza) && MismoVector(m.b, r.par);
  for (const auto& p : palabras) igual = igual && MismoValor(Load32(m.o + p.off), p.valor);
  if (!igual) {
    g.diferencias.fetch_add(1, std::memory_order_relaxed);
    if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
    if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
      alignas(16) uint8_t fa[16], pa[16];
      StoreV(fa, r.fuerza);
      StoreV(pa, r.par);
      REXLOG_WARN("[fisica] {}: the native DIFFERS from the recompiled code (call {}, wheel {:08X}): force {:08X} "
                  "{:08X} {:08X} {:08X} vs {:08X} {:08X} {:08X} {:08X}; torque {:08X} {:08X} {:08X} vs {:08X} {:08X} "
                  "{:08X}; 6332 {:08X} vs {:08X}, 6336 {:08X} vs {:08X}, 7404 {:08X} vs {:08X}, 10476 {:08X} vs "
                  "{:08X}{}",
                  g.nombre, n, o, Load32(fa), Load32(fa + 4), Load32(fa + 8), Load32(fa + 12), Load32(m.a),
                  Load32(m.a + 4), Load32(m.a + 8), Load32(m.a + 12), Load32(pa), Load32(pa + 4), Load32(pa + 8),
                  Load32(m.b), Load32(m.b + 4), Load32(m.b + 8), r.o6332, Load32(m.o + 6332), r.o6336,
                  Load32(m.o + 6336), r.o7404, Load32(m.o + 7404), r.o10476, Load32(m.o + 10476),
                  modo != 2 ? ": this native is turned OFF for the session" : "");
    }
  }
}

// The moving averages write the car as they go: a verified call runs the generated copy on the car and the native on
// a copy of the car taken just before (never writing guest memory from the native, which another thread may be
// reading), and compares the two cars.
extern "C" REX_FUNC(sub_82D2B168) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  constexpr uint32_t kCoche = 10496;
  Guardia& g = g2B168;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones2B168 m;
    if (__builtin_expect(Resolver2B168(base, ctx.r3.u32, ctx.r4.u32, m), 1)) {
      MediasRuedas(m, ctx.r4.u32);
      return;
    }
    __imp__sub_82D2B168(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  Regiones2B168 m;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver2B168(base, ctx.r3.u32, ctx.r4.u32, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D2B168(ctx, base);
    return;
  }
  const uint32_t p4 = ctx.r4.u32;
  if (!verificar) [[likely]] {
    MediasRuedas(m, p4);
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  alignas(16) static thread_local uint8_t copia[kCoche];
  std::memcpy(copia, m.o, kCoche);
  __imp__sub_82D2B168(ctx, base);
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  Regiones2B168 privada = m;
  privada.o = copia;
  MediasRuedas(privada, p4);
  for (uint32_t k = 0; k < kCoche; k += 4) {
    if (MismoValor(Load32(m.o + k), Load32(copia + k))) continue;
    g.diferencias.fetch_add(1, std::memory_order_relaxed);
    if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
    if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
      REXLOG_WARN("[fisica] {}: the native DIFFERS from the recompiled code (call {}, car {:08X} + {}: {:08X} vs "
                  "{:08X}){}",
                  g.nombre, n, ctx.r3.u32, k, Load32(copia + k), Load32(m.o + k),
                  modo != 2 ? ": this native is turned OFF for the session" : "");
    }
    break;
  }
}

// The impulse writes four singles of the two bodies: a verified call runs the generated copy, and the native on private
// copies of the contact, the record and the bodies (one copy when they are the same body), and compares the four.
extern "C" REX_FUNC(sub_82D2F070) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  constexpr uint32_t kO = 5808, kC = 800;
  Guardia& g = g2F070;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones2F070 m;
    if (__builtin_expect(Resolver2F070(base, ctx.r3.u32, ctx.r4.u32, m), 1)) {
      ImpulsoCuerpos(m);
      return;
    }
    __imp__sub_82D2F070(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  Regiones2F070 m;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver2F070(base, ctx.r3.u32, ctx.r4.u32, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D2F070(ctx, base);
    return;
  }
  if (!verificar) [[likely]] {
    ImpulsoCuerpos(m);
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  alignas(16) static thread_local uint8_t o[kO], c0[kC], c1[kC], rec[16];
  std::memcpy(o, m.o, kO);
  std::memcpy(c0, m.c0, kC);
  std::memcpy(c1, m.c1, kC);
  std::memcpy(rec, m.rec, 16);
  __imp__sub_82D2F070(ctx, base);
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  Regiones2F070 privada = m;
  privada.o = o;
  privada.rec = rec;
  privada.c0 = c0;
  privada.c1 = m.c1g == m.c0g ? c0 : c1;
  ImpulsoCuerpos(privada);
  const struct {
    const uint8_t* real;
    const uint8_t* nativo;
  } salidas[] = {{m.c0 + 716, privada.c0 + 716}, {m.c0 + 720, privada.c0 + 720},
                 {m.c1 + 716, privada.c1 + 716}, {m.c1 + 720, privada.c1 + 720}};
  for (const auto& s : salidas) {
    if (MismoValor(Load32(s.real), Load32(s.nativo))) continue;
    g.diferencias.fetch_add(1, std::memory_order_relaxed);
    if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
    if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
      REXLOG_WARN("[fisica] {}: the native DIFFERS from the recompiled code (call {}, contact {:08X}: {:08X} vs "
                  "{:08X}){}",
                  g.nombre, n, ctx.r3.u32, Load32(s.nativo), Load32(s.real),
                  modo != 2 ? ": this native is turned OFF for the session" : "");
    }
    break;
  }
}

// The frame separation returns f1 and writes only its stack: a verified call compares the two f1.
extern "C" REX_FUNC(sub_82D1D4E8) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  Guardia& g = g1D4E8;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones1D4E8 m;
    if (__builtin_expect(Resolver1D4E8(base, ctx.r3.u32, ctx.r4.u32, m), 1)) {
      ctx.f1.f64 = SeparacionMarco(m);
      return;
    }
    __imp__sub_82D1D4E8(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  Regiones1D4E8 m;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver1D4E8(base, ctx.r3.u32, ctx.r4.u32, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D1D4E8(ctx, base);
    return;
  }
  const double f1 = SeparacionMarco(m);
  if (!verificar) [[likely]] {
    ctx.f1.f64 = f1;
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  __imp__sub_82D1D4E8(ctx, base);
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  const uint32_t nativo = BitsF(f1), copia = BitsF(ctx.f1.f64);
  if (ctx.f1.f64 == f1 || MismoValor(nativo, copia)) return;
  g.diferencias.fetch_add(1, std::memory_order_relaxed);
  if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
  if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
    REXLOG_WARN("[fisica] {}: the native DIFFERS from the recompiled code (call {}, r3 {:08X} r4 {}): f1 {} vs {}{}",
                g.nombre, n, ctx.r3.u32, ctx.r4.u32, f1, ctx.f1.f64,
                modo != 2 ? ": this native is turned OFF for the session" : "");
  }
}

// The contact load makes a virtual call in its middle, so it cannot run twice to compare: no verified calls here, only
// the setting and the regions it declines (tools/reverb_test/fisica_test.cpp checks it on the PC).
extern "C" REX_FUNC(sub_82D2EC70) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  Guardia& g = g2EC70;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones2EC70 m;
    if (__builtin_expect(Resolver2EC70(base, ctx, m), 1)) {
      CargaContacto(ctx, base, m);
      return;
    }
    __imp__sub_82D2EC70(ctx, base);
    return;
  }
  (void)g.ContarLlamadaExacta(modo);
  Regiones2EC70 m;
  if (modo == 0 || !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver2EC70(base, ctx, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D2EC70(ctx, base);
    return;
  }
  CargaContacto(ctx, base, m);
  g.nativas.fetch_add(1, std::memory_order_relaxed);
}

#endif  // !FH1_IS_TITLE_UPDATE_V4

// The box planes write two vectors and return r3: a verified call runs the copy and compares the three.
extern "C" REX_FUNC(sub_82D123D0) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  Guardia& g = g123D0;
  const uint32_t sp = ctx.r1.u32;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    const bool pila = !(sp & 0xF) && UnaRegion(sp + 96, 16);
    const uint32_t pa = pila ? Load32(Hp(base, sp + 100)) & ~0xFu : 0;
    const uint32_t na = pila ? Load32(Hp(base, sp + 108)) & ~0xFu : 0;
    if (__builtin_expect(pila && UnaRegion(pa, 16) && UnaRegion(na, 16), 1)) {
      const ResultadoPlanos r = Planos(ctx);
      StoreV(Hp(base, pa), r.punto);
      StoreV(Hp(base, na), r.normal);
      ctx.r3.s64 = r.r3;
      return;
    }
    __imp__sub_82D123D0(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  const bool pila = !(sp & 0xF) && UnaRegion(sp + 96, 16);
  const uint32_t pa = pila ? Load32(Hp(base, sp + 100)) & ~0xFu : 0, na = pila ? Load32(Hp(base, sp + 108)) & ~0xFu : 0;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) || !pila ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !UnaRegion(pa, 16) || !UnaRegion(na, 16)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D123D0(ctx, base);
    return;
  }
  const ResultadoPlanos r = Planos(ctx);
  uint8_t* const hp = Hp(base, pa);
  uint8_t* const hn = Hp(base, na);
  if (!verificar) [[likely]] {
    StoreV(hp, r.punto);
    StoreV(hn, r.normal);
    ctx.r3.s64 = r.r3;
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if (t_planos_solo_nativo) {
    StoreV(hp, r.punto);
    StoreV(hn, r.normal);
    ctx.r3.s64 = r.r3;
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  __imp__sub_82D123D0(ctx, base);
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  if (MismoVector(hp, r.punto) && MismoVector(hn, r.normal) && ctx.r3.s64 == r.r3) return;
  g.diferencias.fetch_add(1, std::memory_order_relaxed);
  if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
  if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
    alignas(16) uint8_t pb[16], nb[16];
    StoreV(pb, r.punto);
    StoreV(nb, r.normal);
    REXLOG_WARN("[fisica] {}: the native DIFFERS from the recompiled code (call {}): r3 {} vs {}; "
                "punto {:08X} {:08X} {:08X} {:08X} vs {:08X} {:08X} {:08X} {:08X}; "
                "normal {:08X} {:08X} {:08X} {:08X} vs {:08X} {:08X} {:08X} {:08X}{}",
                g.nombre, n, r.r3, ctx.r3.s64, Load32(pb), Load32(pb + 4), Load32(pb + 8), Load32(pb + 12),
                Load32(hp), Load32(hp + 4), Load32(hp + 8), Load32(hp + 12), Load32(nb), Load32(nb + 4),
                Load32(nb + 8), Load32(nb + 12), Load32(hn), Load32(hn + 4), Load32(hn + 8), Load32(hn + 12),
                modo != 2 ? ": this native is turned OFF for the session" : "");
  }
}

// The box contact computes its tests without writing anything; with a contact the copy runs the whole call (and makes
// the collector's two calls). A checked call runs the copy and looks at the 32 bytes below the copy's frame, where a
// callee of the collector saves its link register and registers: touched there with "no contact" from the native is
// a difference (the native is turned off); untouched with "contact" is only counted (a callee without a frame).
extern "C" REX_FUNC(sub_82D145B8) {
  const int32_t modo = REXCVAR_GET(fh1_nativo_fisica);
  Guardia& g = g145B8;
  const uint32_t sp = ctx.r1.u32;
  if (__builtin_expect(modo == 1 && g.calentado.load(std::memory_order_relaxed) &&
                           !g.apagada.load(std::memory_order_relaxed) &&
                           rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed),
                       1)) {
    Regiones145B8 m;
    if (__builtin_expect(Resolver145B8(base, ctx.r3.u32, sp, m), 1)) {
      const Choque145B8 c = ChoqueCaja(m);
      if (!c.contacto) [[likely]] {
        ctx.r3.s64 = c.r3;
        return;
      }
      if (DespacharContacto145B8(ctx, base, c)) {
        return;
      }
    }
    __imp__sub_82D145B8(ctx, base);
    return;
  }
  const uint64_t n = g.ContarLlamadaExacta(modo);
  const bool verificar = g.Verificar(n, modo);
  Regiones145B8 m;
  if (modo == 0 || g.apagada.load(std::memory_order_relaxed) ||
      !rex::ppc::g_fixed_fp_mode.load(std::memory_order_relaxed) || !Resolver145B8(base, ctx.r3.u32, sp, m)) {
    if (modo != 0) g.declinadas.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_82D145B8(ctx, base);
    return;
  }
  const Choque145B8 c = ChoqueCaja(m);
  constexpr uint32_t kMarco = 400, kCentinela = 32;
  if (!verificar) [[likely]] {
    if (c.contacto) {
      if (DespacharContacto145B8(ctx, base, c)) {
        g.contactos.fetch_add(1, std::memory_order_relaxed);
        return;
      }
      g.declinadas.fetch_add(1, std::memory_order_relaxed);
      __imp__sub_82D145B8(ctx, base);
      return;
    }
    ctx.r3.s64 = c.r3;
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const bool comprobable = sp > kMarco + kCentinela && UnaRegion(sp - kMarco - kCentinela, kCentinela) &&
                           !g123D0.apagada.load(std::memory_order_relaxed);
  if (!comprobable) {
    if (c.contacto) {
      if (DespacharContacto145B8(ctx, base, c)) {
        g.contactos.fetch_add(1, std::memory_order_relaxed);
        return;
      }
      __imp__sub_82D145B8(ctx, base);
      return;
    }
    ctx.r3.s64 = c.r3;
    g.nativas.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  uint8_t* const centinela = Hp(base, sp - kMarco - kCentinela);
  std::memset(centinela, 0xA5, kCentinela);  // free stack below the copy's frame
  t_planos_solo_nativo = true;
  __imp__sub_82D145B8(ctx, base);
  t_planos_solo_nativo = false;
  g.verificadas.fetch_add(1, std::memory_order_relaxed);
  bool tocado = false;
  for (uint32_t k = 0; k < kCentinela; ++k) tocado = tocado || centinela[k] != 0xA5;
  if (c.contacto) {
    g.contactos.fetch_add(1, std::memory_order_relaxed);
    if (!tocado) g.sin_confirmar.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if (!tocado) return;
  g.diferencias.fetch_add(1, std::memory_order_relaxed);
  if (modo != 2) g.apagada.store(true, std::memory_order_relaxed);
  if (g.diferencias.load(std::memory_order_relaxed) <= 4) {
    REXLOG_WARN("[fisica] {}: the native saw NO contact where the recompiled code called the collector (call {}, "
                "object {:08X}){}",
                g.nombre, n, ctx.r3.u32, modo != 2 ? ": this native is turned OFF for the session" : "");
  }
}

// AI car physics at a lower rate (docs/progress.md, "four-core A/B" and the physics notes before it). sub_82D3A528 is
// one car's update: steps = max(1, ceil(|dt| x rate / f2)), each step dt / steps, every step the whole model; the
// rate is CarPhysicsUpdateHz (359) by the car's class (+20504: 1 reads global +372, others +368). Multiplying f2 by
// fh1_fisica_ia_factor for class 0 cars gives them that many times fewer, longer steps. That class 0 are the AI cars is
// a reading of sub_82D4CFF8 (class 0 go to the list run as a job), not confirmed: the log counts the cars of each class.
// Title Update 4 only keeps the setting (its car class is at another offset, so the hook below is the base game's).
REXCVAR_DEFINE_DOUBLE(fh1_fisica_ia_factor, 1.0, "FH1",
                      "Physics steps of the class 0 cars (taken to be the AI cars) divided by this: 1 the game's "
                      "(359 a second), 2 half. Larger steps can make springs and contacts less stable")
    .range(1.0, 4.0)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if !FH1_IS_TITLE_UPDATE_V4
REXCVAR_DEFINE_BOOL(fh1_fisica_censo, false, "FH1",
                    "Log every 30 s how many cars of each class sub_82D3A528 updates. Off: the hook takes no lock "
                    "(it runs for every car update, on the game's main thread)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" REX_FUNC(__imp__sub_82D3A528);

namespace {
struct CochesPorClase {
  std::mutex m;
  uint32_t vistos[2][32] = {};
  uint32_t n[2] = {};
  uint64_t llamadas[2] = {};
  std::chrono::steady_clock::time_point desde = std::chrono::steady_clock::now();
};
CochesPorClase g_clases;
}  // namespace

extern "C" REX_FUNC(sub_82D3A528) {
  const double factor = REXCVAR_GET(fh1_fisica_ia_factor);
  const uint32_t coche = ctx.r3.u32;
  const uint32_t clase = Load32(Hp(base, coche + 20504));
  // Only the world tick's call (sub_82D46EF8, f2 = 1.0); sub_82D3A978 and sub_82D3AAA8 pass their own f2, not studied.
  if (clase == 0 && factor != 1.0 && ctx.lr == 0x82D46F54) ctx.f2.f64 *= factor;
  const bool censo = REXCVAR_GET(fh1_fisica_censo);
  if (censo) {
    // shortcut: 32 cars a class per report, enough for FH1's grids (8-12); a larger count shows as "32+".
    CochesPorClase& c = g_clases;
    const int k = clase == 0 ? 0 : 1;
    std::lock_guard<std::mutex> lock(c.m);
    ++c.llamadas[k];
    bool visto = false;
    for (uint32_t i = 0; i < c.n[k]; ++i) visto = visto || c.vistos[k][i] == coche;
    if (!visto && c.n[k] < 32) c.vistos[k][c.n[k]++] = coche;
    const auto ahora = std::chrono::steady_clock::now();
    if (ahora - c.desde >= std::chrono::seconds(30)) {
      const double s = std::chrono::duration<double>(ahora - c.desde).count();
      REXLOG_INFO("[fisica] car updates sub_82D3A528, last {:.0f} s: class 0 {}{} cars {:.0f}/s, other classes {}{} "
                  "cars {:.0f}/s; class 0 steps divided by {:.2f}",
                  s, c.n[0], c.n[0] == 32 ? "+" : "", c.llamadas[0] / s, c.n[1], c.n[1] == 32 ? "+" : "",
                  c.llamadas[1] / s, factor);
      c.n[0] = c.n[1] = 0;
      c.llamadas[0] = c.llamadas[1] = 0;
      c.desde = ahora;
    }
  }
  __imp__sub_82D3A528(ctx, base);
}
#endif  // !FH1_IS_TITLE_UPDATE_V4
