// FH1-nx: Player 1 XamInputGetState hook for Forza Live gameplay shortcuts:
// - Horizon World Head-to-Head challenges (X behind another player, X accept / B decline)
// - Incoming game invite prompt (hold Minus + A to join, Minus + B to ignore)
// - Hold L3 + R3 (both sticks pressed, 600 ms; L3 alone is the paint shop's advanced camera) to open the native HostUi Social screen (Friends / Chat / Invites)

#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/kernel/xam/module.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <chrono>
#include <cstdint>

REXCVAR_DEFINE_BOOL(live_friends_pad_shortcut, true, "Network/Forza Live",
                    "Holding both stick presses (L3 + R3) for 600 ms opens the Forza Live Social "
                    "screen; off leaves them completely to the game");

namespace {

constexpr uint16_t kButtonsSocial = 0x0040 | 0x0080;  // L3 + R3
constexpr int64_t kSocialHoldMs = 600;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint16_t Load16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
void Store16(uint8_t* p, uint16_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}

int64_t g_social_since = 0;
bool g_social_triggered = false;

}  // namespace

// DWORD XamInputGetState(DWORD user_index, DWORD flags, X_INPUT_STATE* input_state)
extern "C" REX_FUNC(__imp__XamInputGetState) {
  static forza::GuestFunc sdk = FORZA_SDK_ORIG(XamInputGetState);
  const uint32_t user_index = ctx.r3.u32;
  const uint32_t state_ptr = ctx.r5.u32;
  if (sdk) sdk(ctx, base);
  if (ctx.r3.u32 != 0 || user_index != 0 || !state_ptr) return;
  // X_INPUT_STATE: u32 packet_number (+0), X_INPUT_GAMEPAD (+4):
  //   u16 buttons (+4), u8 lt (+6), u8 rt (+7), i16 lx (+8), i16 ly (+10), i16 rx (+12), i16 ry (+14)
  uint8_t* gp = forza::GuestPtr(base, state_ptr + 4);
  uint16_t buttons = Load16(gp);
  const int left_y = int(int16_t(Load16(gp + 6)));

  if (!forza::LiveSignin()) {
    g_social_since = 0;
    g_social_triggered = false;
    // Custom Race is offline-only, so it still watches/injects user 0 when signed out.
    if (!rex::kernel::xam::xeXamIsUIActive()) {
      const uint16_t out = forza::CustomRacePad(buttons);
      if (out != buttons) Store16(gp, out);
    }
    return;
  }

  uint16_t hide = 0;
  bool block_all = false;
  bool custom_race_changed = false;
  hide |= forza::LiveInvitePad(buttons, left_y, block_all);
  if (!block_all) {
    forza::CoopMapEventPad(buttons);
    hide |= forza::WorldChallengePad(buttons);
    if (!rex::kernel::xam::xeXamIsUIActive()) {
      const uint16_t cr = forza::CustomRacePad(buttons);
      if (cr != buttons) {
        buttons = cr;
        custom_race_changed = true;
      }
    }
  }

  // L3 + R3 hold shortcut to open native HostUi Social screen (only when no invite prompt is active).
  if (!block_all && !forza::LiveInviteBusy() && REXCVAR_GET(live_friends_pad_shortcut)) {
    if ((buttons & kButtonsSocial) == kButtonsSocial) {
      const int64_t now = NowMs();
      if (!g_social_since) {
        g_social_since = now;
      } else if (!g_social_triggered && now - g_social_since >= kSocialHoldMs) {
        g_social_triggered = true;
        hide |= kButtonsSocial;
        const auto preview = forza::LiveGetChatPreview();
        const auto page = preview.unread > 0 ? forza::LiveFriendsPage::Chat
                                             : forza::LiveFriendsPage::Friends;
        REXLOG_INFO("FORZA_LIVE: L3 + R3 hold -> opening native HostUi Social screen");
        forza::LiveOpenFriendsPage(page);
      }
    } else {
      g_social_since = 0;
      g_social_triggered = false;
    }
  } else {
    g_social_since = 0;
    g_social_triggered = false;
  }

  if (block_all) {
    for (int i = 0; i < 12; ++i) gp[i] = 0;
  } else if (hide || custom_race_changed) {
    Store16(gp, uint16_t(buttons & ~hide));
  }
}
