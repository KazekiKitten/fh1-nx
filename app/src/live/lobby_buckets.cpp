// FH1-nx: Find Game lobby team/role bucket redraw fix (Base disc sub_8289B618).
// Retries team/bucket assignment up to 32 times if the initial random shuffle fails the bucket
// bounds check (fixes Playground Games / Cat & Mouse lobbies stalling on "WAITING FOR PLAYERS").

#include "../fh1_tu4_addresses.h"
#include "guest_memory_nx.h"

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cstdint>
#include <string>

extern "C" REX_FUNC(__imp__sub_8289B618);

namespace {

constexpr uint32_t kOnlineGame = fh1nx::Fh1GuestAddr(0x83305CC4u);
constexpr uint32_t kMode = 0x28, kHost = 0x158;
constexpr uint32_t kModeFindGame = 7;
constexpr uint32_t kTable = FH1_IS_TITLE_UPDATE_V4 ? 2076 : 2052;
constexpr int kTries = 32;

uint32_t Load32(uint8_t* base, uint32_t addr) {
  const uint8_t* p = forza::GuestPtr(base, addr);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

std::string Table(uint8_t* base, uint32_t table) {
  std::string out;
  for (uint32_t team = 0; team < 4; ++team) {
    if (team) out += " |";
    for (uint32_t i = 0; i < 5; ++i) {
      out += fmt::format(" {}", int32_t(Load32(base, table + (team * 5 + i) * 4)));
    }
  }
  return out;
}

}  // namespace

extern "C" REX_FUNC(sub_8289B618) {
  const PPCContext entry = ctx;
  const uint32_t table = ctx.r3.u32;
  __imp__sub_8289B618(ctx, base);
  if (ctx.r3.u32 != 0) return;
  const uint32_t game = Load32(base, kOnlineGame);
  if (!game || table != game + kTable || Load32(base, game + kMode) != kModeFindGame ||
      !forza::GuestPtr(base, game)[kHost]) {
    return;
  }
  const std::string first = Table(base, table);
  int tries = 1;
  while (ctx.r3.u32 == 0 && tries < kTries) {
    ctx = entry;
    __imp__sub_8289B618(ctx, base);
    ++tries;
  }
  REXLOG_INFO("LOBBY: team/role draw outside buckets' limits (teams{}), drawn {} times: result {} (teams{})",
              first, tries, ctx.r3.u32, Table(base, table));
}
