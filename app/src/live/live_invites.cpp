// FH1-nx: Forza Live game invites (native HostUi Invite Picker / Pending Invites + live HUD
// toast prompt with Minus + A hold to join, Minus + B to ignore). Zero ImGui.

#include "identity.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

REXCVAR_DEFINE_BOOL(live_accept_invites, true, "Network/Forza Live",
                    "Show other players' game invites and let you join them (hold Minus + A, or "
                    "accept in Social -> Invites); false ignores every invite");

namespace forza {
namespace {

constexpr uint16_t kStart = 0x0010, kBack = 0x0020, kA = 0x1000, kB = 0x2000;
constexpr int64_t kPromptMs = 20000;
constexpr int64_t kHoldMs = 600;
constexpr int64_t kMuteMs = 120000;
constexpr int64_t kAcceptedMs = 30000;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

std::mutex g_mutex;
uint16_t g_latched = 0;

// Active live prompt (on-the-fly HUD toast + Minus+A / Minus+B shortcut)
bool g_prompt = false;
bool g_presence_join = false;
LiveInvite g_prompt_invite;
int64_t g_prompt_deadline = 0;
int64_t g_both_since = 0;
int64_t g_last_toast = 0;
std::unordered_map<uint64_t, int64_t> g_muted;

// Pending invite list surfaced in HostUi Social -> INVITES
struct PendingEntry {
  LiveInvite invite;
  int64_t expires_ms = 0;
};
std::vector<PendingEntry> g_pending;

// Accepted invite waiting for XInviteGetAcceptedInfo
LiveInvite g_accepted;
int64_t g_accepted_at = 0;

// Session captured when the game calls XamShowFriendsUI / XamShowGameInviteUI / XInviteSend
bool g_has_picker_session = false;
std::array<uint8_t, 0x3C> g_picker_session{};

void PrunePendingLocked(int64_t now) {
  g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(),
                                 [now](const PendingEntry& e) { return now >= e.expires_ms; }),
                  g_pending.end());
}

void ShowPromptToastLocked(int64_t now) {
  g_last_toast = now;
  const int64_t left = std::max<int64_t>(1, (g_prompt_deadline - now + 999) / 1000);
  const std::string title = g_presence_join ? "JOIN GAME" : "GAME INVITE";
  const std::string body = g_presence_join
                               ? ("JOIN " + g_prompt_invite.inviter + " | HOLD MINUS+A (" +
                                  std::to_string(left) + "S) | MINUS+B CANCEL")
                               : (g_prompt_invite.inviter + " INVITED YOU | HOLD MINUS+A (" +
                                  std::to_string(left) + "S) | MINUS+B IGNORE");
  LivePushHudToast(title, body, 2200);
}

void ClosePromptLocked(uint16_t buttons, const char* why, const std::string& toast_msg) {
  g_prompt = false;
  g_latched |= buttons & (kBack | kStart | kA | kB);
  REXLOG_INFO("FORZA_LIVE: {} from {}: {}", g_presence_join ? "join request" : "invite",
              g_prompt_invite.inviter, why);
  LivePushHudToast(g_presence_join ? "JOIN GAME" : "GAME INVITE", toast_msg, 3000);
}

std::optional<LiveFriend> JoinTarget(uint64_t xuid) {
  if (!LiveConnected() || !xuid || xuid == IdentityXuid() || LiveIsBlocked(xuid)) return {};
  const bool is_friend = LiveIsFriend(xuid);
  const auto ids = LiveSessionIds();
  for (const auto& player : LiveRoster()) {
    if (player.xuid != xuid) continue;
    uint64_t id = 0;
    for (unsigned i = 0; i < 8; ++i) id = (id << 8) | player.session[i];
    if (!social_presence::Joinable(player.state, id, is_friend, false,
                                   std::find(ids.begin(), ids.end(), id) != ids.end())) {
      return {};
    }
    if (player.extra.size() >= 4) {
      const unsigned capacity = unsigned(player.extra[0]) + player.extra[1];
      if (capacity && unsigned(player.extra[2]) + player.extra[3] >= capacity) return {};
    }
    return player;
  }
  return {};
}

void BroadcastInviteAccepted() {
  if (auto* kernel = REX_KERNEL_STATE()) {
    kernel->BroadcastNotification(0x02000002, 0);  // XN_LIVE_INVITE_ACCEPTED
  }
}

}  // namespace

void LiveOpenInvitePicker(const uint8_t* session_info, const char* from) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (session_info) {
      std::copy_n(session_info, g_picker_session.size(), g_picker_session.begin());
      g_has_picker_session = true;
    }
  }
  REXLOG_INFO("FORZA_LIVE: {}: opening native HostUi Invite Picker", from ? from : "picker");
  LiveOpenFriendsPage(LiveFriendsPage::Invites);
}

bool LiveInvitePickerSession(std::array<uint8_t, 0x3C>& out) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_has_picker_session) {
      out = g_picker_session;
      return true;
    }
  }
  if (auto cur = LiveCurrentSession()) {
    out = cur->info;
    return true;
  }
  return false;
}

void LiveInviteReceived(const LiveInvite& invite) {
  if (!LiveSignin() || !REXCVAR_GET(live_accept_invites)) {
    REXLOG_INFO("FORZA_LIVE: {} invited you (ignored: live_accept_invites is off)", invite.inviter);
    return;
  }
  const int64_t now = NowMs();
  std::lock_guard<std::mutex> lock(g_mutex);
  if (auto it = g_muted.find(invite.inviter_xuid); it != g_muted.end() && now < it->second) {
    REXLOG_INFO("FORZA_LIVE: {} invited you (ignored: muted)", invite.inviter);
    return;
  }

  // Always keep in the HostUi Pending Invites queue (up to 60 seconds).
  PrunePendingLocked(now);
  auto existing = std::find_if(g_pending.begin(), g_pending.end(), [&](const PendingEntry& e) {
    return e.invite.inviter_xuid == invite.inviter_xuid;
  });
  if (existing != g_pending.end()) {
    existing->invite = invite;
    existing->expires_ms = now + 60000;
  } else {
    if (g_pending.size() >= 8) g_pending.erase(g_pending.begin());
    g_pending.push_back(PendingEntry{invite, now + 60000});
  }

  if (g_prompt && g_prompt_invite.inviter_xuid != invite.inviter_xuid) {
    REXLOG_INFO("FORZA_LIVE: {} invited you (queued in Social -> Invites)", invite.inviter);
    return;
  }

  REXLOG_INFO("FORZA_LIVE: {} invited you; showing HUD prompt", invite.inviter);
  const bool fresh = !g_prompt;
  g_presence_join = false;
  g_prompt = true;
  g_prompt_invite = invite;
  g_prompt_deadline = now + kPromptMs;
  if (fresh) g_both_since = 0;
  ShowPromptToastLocked(now);
}

std::vector<LiveInvite> LivePendingInvites() {
  std::lock_guard<std::mutex> lock(g_mutex);
  PrunePendingLocked(NowMs());
  std::vector<LiveInvite> out;
  out.reserve(g_pending.size());
  for (const auto& e : g_pending) out.push_back(e.invite);
  return out;
}

bool LiveAcceptPendingInvite(size_t index) {
  std::string inviter;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const int64_t now = NowMs();
    PrunePendingLocked(now);
    if (index >= g_pending.size()) return false;
    g_accepted = g_pending[index].invite;
    g_accepted_at = now;
    inviter = g_accepted.inviter;
    g_pending.erase(g_pending.begin() + std::ptrdiff_t(index));
    if (g_prompt && g_prompt_invite.inviter_xuid == g_accepted.inviter_xuid) {
      g_prompt = false;
    }
  }
  REXLOG_INFO("FORZA_LIVE: accepted invite from {} via HostUi", inviter);
  LivePushHudToast("GAME INVITE", "JOINING " + inviter + "'S GAME...", 4000);
  BroadcastInviteAccepted();
  return true;
}

void LiveDeclinePendingInvite(size_t index) {
  std::lock_guard<std::mutex> lock(g_mutex);
  const int64_t now = NowMs();
  PrunePendingLocked(now);
  if (index >= g_pending.size()) return;
  const auto inv = g_pending[index].invite;
  g_pending.erase(g_pending.begin() + std::ptrdiff_t(index));
  g_muted[inv.inviter_xuid] = now + kMuteMs;
  if (g_prompt && g_prompt_invite.inviter_xuid == inv.inviter_xuid) {
    g_prompt = false;
    LiveClearHudToast();
  }
  REXLOG_INFO("FORZA_LIVE: declined invite from {} via HostUi", inv.inviter);
}

bool LiveRequestJoin(uint64_t xuid) {
  const auto player = JoinTarget(xuid);
  if (!player) return false;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_accepted = {};
    g_accepted.inviter_xuid = xuid;
    g_accepted.inviter = player->gamertag;
    std::copy_n(player->session, sizeof(g_accepted.session), g_accepted.session);
    g_accepted_at = NowMs();
    g_prompt = false;
  }
  REXLOG_INFO("FORZA_LIVE: explicit HostUi join request for {}", player->gamertag);
  LivePushHudToast("JOIN GAME", "JOINING " + player->gamertag + "'S GAME...", 4000);
  BroadcastInviteAccepted();
  return true;
}

bool LiveInviteBusy() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_prompt;
}

bool LiveTakeInvite(LiveInvite& out) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_accepted.inviter_xuid || NowMs() - g_accepted_at > kAcceptedMs) return false;
  out = g_accepted;
  g_accepted = {};
  return true;
}

uint16_t LiveInvitePad(uint16_t buttons, int /*left_y*/, bool& block_all) {
  block_all = false;
  bool notify = false;
  uint16_t hide = 0;
  uint64_t joining = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_prompt && g_presence_join) joining = g_prompt_invite.inviter_xuid;
  }
  const auto target = joining ? JoinTarget(joining) : std::optional<LiveFriend>{};
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_latched &= buttons;
    const int64_t now = NowMs();
    if (g_prompt && g_presence_join && joining == g_prompt_invite.inviter_xuid) {
      if (!target || std::memcmp(target->session, g_prompt_invite.session, 8) != 0) {
        ClosePromptLocked(buttons, "no longer joinable", "THAT GAME IS NO LONGER JOINABLE");
      } else {
        std::copy_n(target->session, sizeof(g_prompt_invite.session), g_prompt_invite.session);
      }
    }
    if (g_prompt) {
      const bool both_accept = (buttons & (kBack | kA)) == (kBack | kA);
      if (!both_accept) g_both_since = 0;
      if (both_accept && !g_both_since) g_both_since = now;
      if (g_both_since && now - g_both_since >= kHoldMs) {
        g_accepted = g_prompt_invite;
        g_accepted_at = now;
        notify = true;
        // Remove from pending list too
        g_pending.erase(std::remove_if(g_pending.begin(), g_pending.end(),
                                       [&](const PendingEntry& e) {
                                         return e.invite.inviter_xuid == g_accepted.inviter_xuid;
                                       }),
                        g_pending.end());
        ClosePromptLocked(buttons, "joining", "JOINING " + g_prompt_invite.inviter + "'S GAME...");
      } else if ((buttons & (kBack | kB)) == (kBack | kB)) {
        if (!g_presence_join) g_muted[g_prompt_invite.inviter_xuid] = now + kMuteMs;
        ClosePromptLocked(buttons, "ignored",
                          g_presence_join ? "JOIN CANCELLED"
                                          : "INVITE FROM " + g_prompt_invite.inviter + " IGNORED");
      } else if (now >= g_prompt_deadline) {
        ClosePromptLocked(buttons, "ignored (no answer)",
                          g_presence_join ? "JOIN CANCELLED"
                                          : "INVITE FROM " + g_prompt_invite.inviter + " IGNORED");
      } else if (now - g_last_toast >= 500) {
        ShowPromptToastLocked(now);
      }
    }
    hide = g_latched;
    if (g_prompt) hide |= kBack | kStart | ((buttons & kBack) ? (kA | kB) : 0);
  }
  if (notify) BroadcastInviteAccepted();
  return hide;
}

}  // namespace forza
