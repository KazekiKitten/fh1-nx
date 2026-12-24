// FH1-nx: guest functions replaced on the Switch (strong sub_X over the generated weak alias, as Pinyon Shift's
// guest_native does; __imp__sub_X stays the original).
//
// The prologue race's hang (2026-10-26): sub_831190B0 opens an object through sub_83133430, which fails on the
// Switch (seen: 0x80004001, the info its interface returns is under 48 bytes), so the object's handle at this+8 stays
// 0. The close, sub_83119200, still hands that handle to sub_831335F0, which enters the critical section at
// handle+0x38: guest address 0x38, never initialized, so the main thread waits there for ever. The close now skips a
// null handle, and the failure is logged with what the interface answered, to find why it fails here and not on PC.

#include <atomic>
#include <cstdint>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_addresses.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_83133430);
extern "C" REX_FUNC(__imp__sub_831335F0);

namespace {

uint32_t Leer32(const uint8_t* base, uint32_t direccion) {
  if (direccion < 0x1000) return 0;
  uint32_t v;
  __builtin_memcpy(&v, fh1::Host(base, direccion), 4);
  return __builtin_bswap32(v);
}

std::atomic<uint32_t> avisos_apertura{0};
std::atomic<uint32_t> avisos_cierre{0};

}  // namespace

// sub_83133430(context, interface, out handle, mode): the open.
extern "C" REX_FUNC(sub_83133430) {
  const uint32_t contexto = ctx.r3.u32, interfaz = ctx.r4.u32, salida = ctx.r5.u32, modo = ctx.r6.u32;
  const uint32_t pila = ctx.r1.u32;
  const uint64_t lr = ctx.lr;
  __imp__sub_83133430(ctx, base);
  const uint32_t resultado = ctx.r3.u32;
  if (resultado != 0 && avisos_apertura.fetch_add(1, std::memory_order_relaxed) < 8) {
    const uint32_t vtabla = Leer32(base, interfaz);
    // The info struct the interface's slot 16 filled ({size, -1} in, at the callee's frame + 96).
    // Confirmed offline Xbox Live / XNet UDP transport (sub_83141210) returning 0x80004001 (E_NOTIMPL);
    // the null-handle guard in sub_831335F0 handles this cleanly without hanging.
    const uint32_t info = pila - 192 + 96;
    REXLOG_DEBUG(
        "FH1-nx: sub_83133430 failed {:08X} (caller lr {:08X}): context {:08X} flags {:08X}, interface {:08X} "
        "vtable {:08X} [3] {:08X} [4] {:08X} [16] {:08X}, out {:08X}, mode {}; info {:08X} {:08X} {:08X} {:08X} "
        "{:08X} {:08X} {:08X} {:08X} {:08X} {:08X}",
        resultado, static_cast<uint32_t>(lr), contexto, Leer32(base, contexto), interfaz, vtabla,
        Leer32(base, vtabla + 12), Leer32(base, vtabla + 16), Leer32(base, vtabla + 64), salida, modo,
        Leer32(base, info), Leer32(base, info + 4), Leer32(base, info + 8), Leer32(base, info + 12),
        Leer32(base, info + 16), Leer32(base, info + 20), Leer32(base, info + 24), Leer32(base, info + 28),
        Leer32(base, info + 32), Leer32(base, info + 36));
  }
}

// sub_831335F0(context, handle): the close. A null handle (the open failed) has nothing to close.
extern "C" REX_FUNC(sub_831335F0) {
  if (ctx.r4.u32 == 0) {
    if (avisos_cierre.fetch_add(1, std::memory_order_relaxed) < 8) {
      REXLOG_DEBUG("FH1-nx: sub_831335F0 called with a null handle (caller lr {:08X}); skipped",
                   static_cast<uint32_t>(ctx.lr));
    }
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_831335F0(ctx, base);
}

// The opening's drive to the festival without a route (2026-12-23). The cutscene before that drive sets the GPS to the
// festival's gate and locks it there (sub_828CE228, called only by its script, CSetupDriveToFestivalPlayer). The game
// never saves in the middle of the drive, but the port does (PinyonShiftPersistPostViperCheckpoint, stage 2), and a
// session that resumes there never runs the cutscene: no route, and the map stays closed until the festival (stage 7).
// sub_828D8AB0 is the game's own repair of a lost destination, run on each load before the fade in
// (CRestoreGameElementsIE), for the stages it does save: 7, 8 and 12. This adds stage 2 to them.
extern "C" REX_FUNC(__imp__sub_828D8AB0);
extern "C" REX_FUNC(__imp__sub_828CE228);

namespace {

constexpr uint32_t kEtapaCarrera = FH1_ADDR(0x833067E0);  // the opening's stage
constexpr uint32_t kRanuraGps = FH1_ADDR(0x832FF054);     // the GPS's slot in the game's component table
constexpr uint32_t kEtapaViajeFestival = 2;

// The destinations the GPS holds (what sub_82999820 looks at), -1 without a GPS.
int32_t DestinosGps(const uint8_t* base, uint32_t actividad) {
  const uint32_t tabla = Leer32(base, Leer32(base, actividad + 4));
  if (!tabla) return -1;
  const uint32_t gps = Leer32(base, tabla + Leer32(base, kRanuraGps) * 4);
  return gps ? static_cast<int32_t>(Leer32(base, gps + 60)) : -1;
}

}  // namespace

// sub_828D8AB0(first time career activity).
extern "C" REX_FUNC(sub_828D8AB0) {
  const uint32_t actividad = ctx.r3.u32;
  __imp__sub_828D8AB0(ctx, base);
  if (Leer32(base, kEtapaCarrera) != kEtapaViajeFestival || DestinosGps(base, actividad) != 0) return;
  ctx.r3.u64 = actividad;
  __imp__sub_828CE228(ctx, base);
  REXLOG_INFO("FH1-nx: drive to the festival resumed from a save: route to the festival set ({} destination(s))",
              DestinosGps(base, actividad));
}
