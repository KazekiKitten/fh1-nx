// FH1-nx: Speed trap / speed zone leaderboard bounds clamp (Base disc sub_828C8070 / sub_828C80A0).
// Prevents out-of-bounds guest memory reads when the server's Friends & Club / global ranking
// places the player beyond the 200 rows held in CAmbientChallengeLeaderboard.

#include "../fh1_tu4_addresses.h"
#include "ambient_leaderboard.h"
#include "guest_memory_nx.h"

#if !FH1_IS_TITLE_UPDATE_V4

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <bit>
#include <cstdint>
#include <mutex>

extern "C" REX_FUNC(__imp__sub_828C8070);
extern "C" REX_FUNC(__imp__sub_828C80A0);

namespace {
namespace lb = forza::ambient_leaderboard;

constexpr uint32_t kRows = 0x58;
constexpr uint32_t kRowSize = 0xC0;
constexpr uint32_t kRowScore = 0x58;
constexpr uint32_t kUserPosition = 0x9658;
constexpr uint32_t kRowCount = 0x9718;
constexpr uint32_t kBoard = 0x9724;

uint32_t Load32(const uint8_t* base, uint32_t address) {
  const uint8_t* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

lb::Start StartOf(const uint8_t* base, uint32_t object) {
  return lb::StartPlace(int32_t(Load32(base, object + kUserPosition)),
                        int32_t(Load32(base, object + kRowCount)));
}

void Report(const uint8_t* base, uint32_t object, lb::Start start) {
  static std::mutex mutex;
  static uint32_t last_object = 0, last_position = 0, last_rows = 0, reports = 0;
  const uint32_t position = Load32(base, object + kUserPosition);
  const uint32_t rows = Load32(base, object + kRowCount);
  std::lock_guard<std::mutex> lock(mutex);
  if (object == last_object && position == last_position && rows == last_rows) return;
  last_object = object;
  last_position = position;
  last_rows = rows;
  if (++reports > 20) return;
  REXLOG_WARN("SPEEDTRAP: board {} answer puts you at place {} with {} rows; placing new scores "
              "from place {} (object {:08X})",
              int32_t(Load32(base, object + kBoard)), int32_t(position), int32_t(rows),
              start.place, object);
}

}  // namespace

extern "C" REX_FUNC(sub_828C8070) {
  const lb::Start start = StartOf(base, ctx.r3.u32);
  if (!start.clamped) {
    __imp__sub_828C8070(ctx, base);
    return;
  }
  Report(base, ctx.r3.u32, start);
  ctx.r3.u64 = uint32_t(start.place);
}

extern "C" REX_FUNC(sub_828C80A0) {
  const uint32_t object = ctx.r3.u32;
  const lb::Start start = StartOf(base, object);
  if (!start.clamped) {
    __imp__sub_828C80A0(ctx, base);
    return;
  }
  Report(base, object, start);
  ctx.fpscr.disableFlushMode();
  const int32_t place = lb::NewPlace(start.place, ctx.f1.f64, [&](int32_t row) {
    return std::bit_cast<float>(
        Load32(base, object + kRows + uint32_t(row) * kRowSize + kRowScore));
  });
  ctx.r3.u64 = uint32_t(place);
}

#endif  // !FH1_IS_TITLE_UPDATE_V4
