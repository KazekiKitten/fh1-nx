// FH1-nx: Native HostUi ONLINE Settings page (Phase 1) and full Forza Live SOCIAL hub & sub-screens
// (Phase 3: Friends, Requests, Add Friend/Search, Blocked, Chat, Car Club, Game Invites) using
// Pinyon Shift's native HostUi and Switch native swkbd. Zero ImGui.

#include "online_ui.h"

#include "coop_grant_nx.h"
#include "identity.h"
#include "live.h"
#include "live_auth.h"
#include "online_photo.h"
#include "server_browser.h"
#include "social_presence.h"
#include "switch_keyboard.h"
#include "world_session.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace forza::ui {
namespace {

using pinyon_shift::config::HostConfig;
using pinyon_shift::hostui::HostUi;
using pinyon_shift::hostui::MenuRow;
using pinyon_shift::hostui::MenuScreen;

std::string Upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return c < 0x80 ? char(std::toupper(c)) : char(c); });
  return s;
}

std::string QuoteToml(const std::string& raw) {
  std::string out = "\"";
  for (char c : raw) {
    if (c == '\\' || c == '"') out.push_back('\\');
    out.push_back(c);
  }
  out.push_back('"');
  return out;
}

std::string Trim(std::string s) {
  auto is_space = [](unsigned char c) { return c <= ' '; };
  while (!s.empty() && is_space(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
  while (!s.empty() && is_space(static_cast<unsigned char>(s.back()))) s.pop_back();
  return s;
}

std::string Truncate(std::string s, size_t max_chars) {
  if (s.size() <= max_chars) return s;
  if (max_chars <= 3) return s.substr(0, max_chars);
  return s.substr(0, max_chars - 3) + "...";
}

bool GetBoolFlag(const char* name, bool fallback) {
  const std::string v = rex::cvar::GetFlagByName(name);
  if (v.empty()) return fallback;
  return v == "true" || v == "1";
}

void PersistOnlineSetting(HostConfig& config, HostUi& host_ui, const std::string& key,
                          const std::string& value, bool is_bool = false) {
  rex::cvar::SetFlagByName(key, value);
  config.Set(key, is_bool ? value : QuoteToml(value));
  if (!config.Save()) {
    REXLOG_ERROR("Online Settings: failed to save {} to {}", key, config.path().string());
    host_ui.ShowToast("ONLINE", "NOT SAVED", "COULD NOT WRITE FH1NX.TOML", nullptr);
  }
}

void ReplaceScreen(HostUi& host_ui, const MenuScreen* current, std::unique_ptr<MenuScreen> next) {
  if (!next) return;
  host_ui.Finish(current);
  host_ui.Push(std::move(next));
}

bool SessionHasJoinableInfo(const uint8_t session[0x3C]) {
  for (size_t i = 0; i < 8; ++i) {
    if (session[i] != 0) return true;
  }
  return false;
}

std::string FormatFriendStatus(const forza::LiveFriend* online_entry,
                               const forza::LiveRelation& rel) {
  if (!online_entry && rel.state == 0) return "OFFLINE";
  const std::string& status = online_entry ? online_entry->status : rel.status;
  if (!status.empty()) {
    return Upper(Truncate(status, 28));
  }
  if (online_entry && SessionHasJoinableInfo(online_entry->session)) {
    return "ONLINE (JOINABLE)";
  }
  return "ONLINE";
}

std::string CurrentSessionBadge() {
  const auto cur = forza::LiveCurrentSession();
  if (!cur) return "NOT IN SESSION";
  std::string label =
      forza::LiveIsWorldPlaylist(forza::LiveMatchPlaylist()) ? "HORIZON WORLD" : "ONLINE SESSION";
  if (cur->capacity > 0) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), " (%u/%u)", cur->players, cur->capacity);
    label += buf;
  }
  return label;
}

// Forward declarations for recursive Social screen refresh & cross-navigation
std::unique_ptr<MenuScreen> CreateSocialHubScreen(HostUi& host_ui);
std::unique_ptr<MenuScreen> CreateFriendsListScreen(HostUi& host_ui);
std::unique_ptr<MenuScreen> CreateRequestsScreen(HostUi& host_ui);
std::unique_ptr<MenuScreen> CreateAddFriendScreen(HostUi& host_ui, std::string last_query = {});
std::unique_ptr<MenuScreen> CreateBlockedScreen(HostUi& host_ui);
std::unique_ptr<MenuScreen> CreateChatScreen(HostUi& host_ui, uint8_t channel_filter = 0);
std::unique_ptr<MenuScreen> CreateClubsScreen(HostUi& host_ui);
std::unique_ptr<MenuScreen> CreateInvitesScreen(HostUi& host_ui);

// ---- Account & Sign-in Key sub-screens ----

std::unique_ptr<MenuScreen> CreateConfirmRegenerateScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows(2);
  rows[0].label = "GENERATE NEW ACCOUNT KEYS";
  rows[0].activate = [&host_ui, self] {
    std::string err;
    if (forza::RegenerateIdentityKeys(err)) {
      forza::LiveReconnectNow();
      forza::LiveNotifySigninChanged(true);
      host_ui.ShowToast("FORZA LIVE", "NEW ACCOUNT CREATED",
                        "XUID " + forza::IdentityXuidHex(), nullptr);
    } else {
      host_ui.ShowToast("FORZA LIVE", "FAILED", Upper(err), nullptr);
    }
    host_ui.Finish(*self);
  };
  rows[1].label = "CANCEL";
  rows[1].activate = [&host_ui, self] { host_ui.Finish(*self); };

  auto screen = std::make_unique<MenuScreen>("NEW ONLINE ACCOUNT?", std::move(rows));
  screen->set_body("Generates a brand-new Online XUID and Ed25519 signing key in "
                   "live_identity.txt. Your local career save is untouched, but your old "
                   "online leaderboards and friends list will belong to the previous key.");
  screen->SetFocus(1);
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateAccountScreen(HostUi& host_ui) {
  forza::EnsureIdentityLoaded();
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "ONLINE XUID";
    row.value = [] { return forza::IdentityXuidHex(); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "ED25519 KEY";
    row.value = [] {
      const std::string pub = forza::IdentityPublicKeyHex();
      if (pub.size() < 16) return std::string("NONE");
      return Upper(pub.substr(0, 8) + "..." + pub.substr(pub.size() - 8));
    };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "AUTH STATUS";
    row.value = [] { return forza::live_auth::StatusLabel(); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "IMPORT ACCOUNT KEY";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui] {
      forza::kbd::Options opt;
      opt.title = "Import Forza Live Account Key";
      opt.sub_text = "Enter XUID:64-HEX-SEED (or 64-HEX-SEED only)";
      opt.guide_text = "0009XXXXXXXXXXXX:64hexseed";
      opt.max_chars = 160;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      std::string err;
      if (forza::ImportIdentityKeyString(entered, err)) {
        forza::LiveReconnectNow();
        forza::LiveNotifySigninChanged(true);
        host_ui.ShowToast("FORZA LIVE", "ACCOUNT IMPORTED",
                          "XUID " + forza::IdentityXuidHex(), nullptr);
      } else {
        host_ui.ShowToast("FORZA LIVE", "INVALID KEY", Upper(err), nullptr);
      }
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "NEW RANDOM ACCOUNT";
    row.activate = [&host_ui] { host_ui.Push(CreateConfirmRegenerateScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  auto screen = std::make_unique<MenuScreen>(
      "ACCOUNT & SIGN-IN KEY", std::move(rows), [] {
        return std::string("SAVED IN SDMC:/SWITCH/FH1-NX/LIVE_IDENTITY.TXT");
      });
  screen->set_body("Your Forza Live account is authenticated with a local Ed25519 key. "
                   "To share your PC account on Switch, import XUID:SEED from your PC's "
                   "live_identity.txt.");
  return screen;
}

// ---- Phase 3 Native HostUi Social Screens ----

std::unique_ptr<MenuScreen> CreateFriendActionScreen(HostUi& host_ui, uint64_t xuid,
                                                     std::string gamertag, bool joinable,
                                                     std::string status_text) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;

  if (joinable) {
    MenuRow row;
    row.label = "JOIN GAME";
    row.value = [] { return std::string("SESSION"); };
    row.activate = [&host_ui, xuid, gamertag] {
      if (forza::LiveRequestJoin(xuid)) {
        host_ui.ShowToast("FORZA LIVE", "JOINING SESSION", Upper(gamertag), nullptr);
        host_ui.Close();
      } else {
        host_ui.ShowToast("FORZA LIVE", "CANNOT JOIN", "PLAYER SESSION UNAVAILABLE", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }

  {
    std::array<uint8_t, 0x3C> session{};
    if (forza::LiveInvitePickerSession(session)) {
      MenuRow row;
      row.label = "INVITE TO MY SESSION";
      row.activate = [&host_ui, xuid, gamertag, session] {
        forza::LiveSendInvite(xuid, session.data());
        host_ui.ShowToast("FORZA LIVE", "INVITE SENT", Upper(gamertag), nullptr);
      };
      rows.push_back(std::move(row));
    }
  }

  {
    MenuRow row;
    row.label = "SEND DIRECT MESSAGE";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui, xuid, gamertag] {
      forza::kbd::Options opt;
      opt.title = "Message " + gamertag;
      opt.sub_text = "Direct message (up to 160 characters)";
      opt.guide_text = "Type message...";
      opt.max_chars = 160;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (entered.empty()) return;
      if (forza::LiveChatDirect(xuid, gamertag, entered)) {
        host_ui.ShowToast("CHAT", "SENT TO " + Upper(gamertag), Upper(Truncate(entered, 48)),
                          nullptr);
      } else {
        host_ui.ShowToast("CHAT", "NOT SENT", "NOT CONNECTED TO SERVER", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "CHAT MUTE";
    row.value = [xuid] { return forza::LiveIsMuted(xuid) ? std::string("MUTED") : std::string("OFF"); };
    row.adjust = [&host_ui, xuid, gamertag](int) {
      const bool next = !forza::LiveIsMuted(xuid);
      forza::LiveSetMuted(xuid, next);
      host_ui.ShowToast("SOCIAL", next ? "PLAYER MUTED" : "PLAYER UNMUTED", Upper(gamertag),
                        nullptr);
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "REMOVE FRIEND";
    row.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveDeclineOrRemoveFriend(xuid);
      host_ui.ShowToast("FRIENDS", "REMOVED FRIEND", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "BLOCK PLAYER";
    row.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveBlockPlayer(xuid, gamertag);
      host_ui.ShowToast("FRIENDS", "BLOCKED PLAYER", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(row));
  }

  auto screen = std::make_unique<MenuScreen>(Upper(gamertag), std::move(rows));
  if (!status_text.empty()) {
    screen->set_body("Status: " + status_text);
  }
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateFriendsListScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const auto rels = forza::LiveRelations();
  const auto roster = forza::LiveRoster();

  std::unordered_map<uint64_t, forza::LiveFriend> online_by_xuid;
  for (const auto& r : roster) {
    online_by_xuid[r.xuid] = r;
  }

  struct FriendItem {
    forza::LiveRelation rel;
    bool online = false;
    bool joinable = false;
    std::string status;
  };
  std::vector<FriendItem> friends;
  for (const auto& r : rels) {
    if (r.kind != forza::LiveRelationKind::kFriend) continue;
    auto it = online_by_xuid.find(r.xuid);
    const forza::LiveFriend* on = (it != online_by_xuid.end()) ? &it->second : nullptr;
    FriendItem item;
    item.rel = r;
    item.online = (on != nullptr) || (r.state != 0);
    item.joinable = on && SessionHasJoinableInfo(on->session);
    item.status = FormatFriendStatus(on, r);
    friends.push_back(std::move(item));
  }
  std::sort(friends.begin(), friends.end(), [](const FriendItem& a, const FriendItem& b) {
    if (a.online != b.online) return a.online > b.online;
    return a.rel.gamertag < b.rel.gamertag;
  });

  std::vector<MenuRow> rows;
  {
    MenuRow row;
    row.label = "REFRESH FRIENDS";
    row.value = [n = friends.size()] { return std::to_string(n) + " TOTAL"; };
    row.activate = [&host_ui, self] {
      ReplaceScreen(host_ui, *self, CreateFriendsListScreen(host_ui));
    };
    rows.push_back(std::move(row));
  }

  if (friends.empty()) {
    MenuRow row;
    row.label = "NO FRIENDS YET";
    row.value = [] { return std::string("USE ADD FRIEND"); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  } else {
    for (const auto& f : friends) {
      MenuRow row;
      row.label = Upper(f.rel.gamertag.empty() ? "DRIVER" : f.rel.gamertag);
      std::string val = f.status;
      row.value = [val] { return val; };
      row.activate = [&host_ui, xuid = f.rel.xuid, tag = f.rel.gamertag, joinable = f.joinable,
                      status = f.status] {
        host_ui.Push(CreateFriendActionScreen(host_ui, xuid, tag, joinable, status));
      };
      rows.push_back(std::move(row));
    }
  }

  auto screen = std::make_unique<MenuScreen>("FRIENDS", std::move(rows), [] {
    return forza::LiveConnected() ? std::string("SELECT A FRIEND TO JOIN, INVITE, OR MESSAGE")
                                  : forza::LiveConnectionSummary();
  });
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateRequestActionScreen(HostUi& host_ui, uint64_t xuid,
                                                      std::string gamertag, bool incoming) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;
  if (incoming) {
    MenuRow accept;
    accept.label = "ACCEPT FRIEND REQUEST";
    accept.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveAcceptFriend(xuid);
      host_ui.ShowToast("FRIENDS", "REQUEST ACCEPTED", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(accept));

    MenuRow decline;
    decline.label = "DECLINE REQUEST";
    decline.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveDeclineOrRemoveFriend(xuid);
      host_ui.ShowToast("FRIENDS", "REQUEST DECLINED", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(decline));

    MenuRow block;
    block.label = "BLOCK PLAYER";
    block.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveBlockPlayer(xuid, gamertag);
      host_ui.ShowToast("FRIENDS", "BLOCKED PLAYER", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(block));
  } else {
    MenuRow cancel;
    cancel.label = "CANCEL OUTGOING REQUEST";
    cancel.activate = [&host_ui, self, xuid, gamertag] {
      forza::LiveDeclineOrRemoveFriend(xuid);
      host_ui.ShowToast("FRIENDS", "REQUEST CANCELLED", Upper(gamertag), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(cancel));
  }

  auto screen = std::make_unique<MenuScreen>(
      incoming ? ("REQUEST FROM " + Upper(gamertag)) : ("SENT TO " + Upper(gamertag)),
      std::move(rows));
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateRequestsScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const auto rels = forza::LiveRelations();
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "REFRESH REQUESTS";
    row.activate = [&host_ui, self] {
      ReplaceScreen(host_ui, *self, CreateRequestsScreen(host_ui));
    };
    rows.push_back(std::move(row));
  }

  size_t count = 0;
  for (const auto& r : rels) {
    if (r.kind != forza::LiveRelationKind::kAsksUs) continue;
    ++count;
    MenuRow row;
    row.label = Upper(r.gamertag);
    row.value = [] { return std::string("INCOMING - ACCEPT / DECLINE"); };
    row.activate = [&host_ui, xuid = r.xuid, tag = r.gamertag] {
      host_ui.Push(CreateRequestActionScreen(host_ui, xuid, tag, true));
    };
    rows.push_back(std::move(row));
  }
  for (const auto& r : rels) {
    if (r.kind != forza::LiveRelationKind::kWeAsked) continue;
    ++count;
    MenuRow row;
    row.label = Upper(r.gamertag);
    row.value = [] { return std::string("SENT - PENDING"); };
    row.activate = [&host_ui, xuid = r.xuid, tag = r.gamertag] {
      host_ui.Push(CreateRequestActionScreen(host_ui, xuid, tag, false));
    };
    rows.push_back(std::move(row));
  }

  if (count == 0) {
    MenuRow empty;
    empty.label = "NO PENDING FRIEND REQUESTS";
    empty.enabled = [] { return false; };
    rows.push_back(std::move(empty));
  }

  auto screen = std::make_unique<MenuScreen>("FRIEND REQUESTS", std::move(rows));
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateAddFriendScreen(HostUi& host_ui, std::string last_query) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "SEND REQUEST BY GAMERTAG";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui] {
      forza::kbd::Options opt;
      opt.title = "Add Forza Live Friend";
      opt.sub_text = "Enter exact Gamertag";
      opt.guide_text = "Gamertag";
      opt.max_chars = 15;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (entered.empty()) return;
      if (forza::LiveAddFriendByGamertag(entered)) {
        host_ui.ShowToast("FRIENDS", "REQUEST SENT", Upper(entered), nullptr);
      } else {
        host_ui.ShowToast("FRIENDS", "FAILED", "NOT CONNECTED TO SERVER", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "SEARCH PLAYERS";
    row.value = [last_query] {
      return last_query.empty() ? std::string("KEYBOARD") : Upper(last_query);
    };
    row.activate = [&host_ui, self, last_query] {
      forza::kbd::Options opt;
      opt.title = "Search Forza Live Players";
      opt.sub_text = "Enter part of a Gamertag";
      opt.guide_text = "Search...";
      opt.initial_text = last_query;
      opt.max_chars = 15;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (entered.empty()) return;
      forza::LiveSearchPlayers(entered);
      host_ui.ShowToast("SEARCH", "SEARCHING SERVER", Upper(entered), nullptr);
      ReplaceScreen(host_ui, *self, CreateAddFriendScreen(host_ui, entered));
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "REFRESH RESULTS";
    row.activate = [&host_ui, self, last_query] {
      ReplaceScreen(host_ui, *self, CreateAddFriendScreen(host_ui, last_query));
    };
    rows.push_back(std::move(row));
  }

  // Build set of existing relations so we don't offer duplicate requests
  std::unordered_set<uint64_t> known;
  known.insert(forza::IdentityXuid());
  for (const auto& r : forza::LiveRelations()) known.insert(r.xuid);

  const auto results = forza::LiveSearchResults();
  for (const auto& r : results) {
    if (known.count(r.xuid)) continue;
    known.insert(r.xuid);
    MenuRow row;
    row.label = Upper(r.gamertag);
    row.value = [on = r.online] {
      return on ? std::string("SEARCH (ONLINE) - ADD") : std::string("SEARCH - ADD");
    };
    row.activate = [&host_ui, self, last_query, xuid = r.xuid, tag = r.gamertag] {
      if (forza::LiveAddFriendByXuid(xuid, tag)) {
        host_ui.ShowToast("FRIENDS", "REQUEST SENT", Upper(tag), nullptr);
        ReplaceScreen(host_ui, *self, CreateAddFriendScreen(host_ui, last_query));
      }
    };
    rows.push_back(std::move(row));
  }

  const auto roster = forza::LiveRoster();
  for (const auto& p : roster) {
    if (known.count(p.xuid)) continue;
    known.insert(p.xuid);
    MenuRow row;
    row.label = Upper(p.gamertag);
    row.value = [] { return std::string("IN ROOM - ADD FRIEND"); };
    row.activate = [&host_ui, self, last_query, xuid = p.xuid, tag = p.gamertag] {
      if (forza::LiveAddFriendByXuid(xuid, tag)) {
        host_ui.ShowToast("FRIENDS", "REQUEST SENT", Upper(tag), nullptr);
        ReplaceScreen(host_ui, *self, CreateAddFriendScreen(host_ui, last_query));
      }
    };
    rows.push_back(std::move(row));
  }

  auto screen = std::make_unique<MenuScreen>("ADD FRIEND", std::move(rows), [] {
    return std::string("PRESS REFRESH AFTER SEARCHING TO VIEW SERVER RESULTS");
  });
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateBlockedScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const auto rels = forza::LiveRelations();
  std::vector<MenuRow> rows;

  size_t count = 0;
  for (const auto& r : rels) {
    if (r.kind != forza::LiveRelationKind::kBlocked) continue;
    ++count;
    MenuRow row;
    row.label = Upper(r.gamertag);
    row.value = [] { return std::string("UNBLOCK"); };
    row.activate = [&host_ui, self, xuid = r.xuid, tag = r.gamertag] {
      forza::LiveUnblockPlayer(xuid);
      host_ui.ShowToast("FRIENDS", "PLAYER UNBLOCKED", Upper(tag), nullptr);
      ReplaceScreen(host_ui, *self, CreateBlockedScreen(host_ui));
    };
    rows.push_back(std::move(row));
  }
  if (count == 0) {
    MenuRow empty;
    empty.label = "NO BLOCKED PLAYERS";
    empty.enabled = [] { return false; };
    rows.push_back(std::move(empty));
  }

  auto screen = std::make_unique<MenuScreen>("BLOCKED PLAYERS", std::move(rows));
  *self = screen.get();
  return screen;
}

const char* ChatChannelName(uint8_t ch) {
  switch (ch) {
    case 1: return "SESSION";
    case 2: return "HORIZON WORLD";
    case 3: return "DIRECT";
    case 4: return "CAR CLUB";
    default: return "ALL CHANNELS";
  }
}

std::unique_ptr<MenuScreen> CreateChatMessageDetailScreen(HostUi& host_ui,
                                                          forza::LiveChatEntry entry) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;
  MenuRow close;
  close.label = "BACK TO CHAT";
  close.activate = [&host_ui, self] { host_ui.Finish(*self); };
  rows.push_back(std::move(close));

  std::string heading = Upper(entry.sender.empty() ? "SERVER" : entry.sender);
  if (entry.channel == 3 && entry.mine && !entry.target.empty()) {
    heading = "TO " + Upper(entry.target);
  }
  auto screen = std::make_unique<MenuScreen>(heading, std::move(rows), [ch = entry.channel] {
    return std::string("CHANNEL: ") + ChatChannelName(ch);
  });
  screen->set_body(entry.text);
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateChatScreen(HostUi& host_ui, uint8_t channel_filter) {
  forza::LiveMarkChatRead();
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;

  // Channel filter cycle: 0 (ALL) -> 1 (SESSION) -> 2 (WORLD) -> 4 (CLUB) -> 3 (DIRECT)
  static constexpr std::array<uint8_t, 5> kChannels = {0, 1, 2, 4, 3};
  {
    MenuRow row;
    row.label = "CHANNEL";
    row.value = [channel_filter] {
      if (channel_filter == 4) {
        const std::string tag = forza::LiveClubTag();
        return tag.empty() ? std::string("CAR CLUB") : ("CLUB [" + Upper(tag) + "]");
      }
      return std::string(ChatChannelName(channel_filter));
    };
    row.adjust = [&host_ui, self, channel_filter](int dir) {
      size_t idx = 0;
      for (size_t i = 0; i < kChannels.size(); ++i) {
        if (kChannels[i] == channel_filter) idx = i;
      }
      idx = (idx + kChannels.size() + (dir >= 0 ? 1 : kChannels.size() - 1)) % kChannels.size();
      ReplaceScreen(host_ui, *self, CreateChatScreen(host_ui, kChannels[idx]));
    };
    rows.push_back(std::move(row));
  }

  {
    const uint8_t send_ch = (channel_filter == 0 || channel_filter == 3) ? uint8_t(2) : channel_filter;
    MenuRow row;
    row.label = "SEND MESSAGE";
    row.value = [send_ch] { return std::string("KEYBOARD (") + ChatChannelName(send_ch) + ")"; };
    row.activate = [&host_ui, self, channel_filter, send_ch] {
      forza::kbd::Options opt;
      opt.title = std::string("Chat - ") + ChatChannelName(send_ch);
      opt.sub_text = "Type a message or /command (e.g. /club, /w <name> <msg>)";
      opt.guide_text = "Type message...";
      opt.max_chars = 160;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (entered.empty()) return;
      if (entered[0] == '/') {
        forza::LiveChatCommand(entered);
      } else {
        forza::LiveChatSay(send_ch, entered);
      }
      ReplaceScreen(host_ui, *self, CreateChatScreen(host_ui, channel_filter));
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "REFRESH CHAT";
    row.activate = [&host_ui, self, channel_filter] {
      ReplaceScreen(host_ui, *self, CreateChatScreen(host_ui, channel_filter));
    };
    rows.push_back(std::move(row));
  }

  const auto history = forza::LiveChatHistory(channel_filter);
  if (history.empty()) {
    MenuRow empty;
    empty.label = "NO MESSAGES YET";
    empty.enabled = [] { return false; };
    rows.push_back(std::move(empty));
  } else {
    // Show up to 12 most recent messages, newest first, so recent chat is immediately visible.
    const size_t max_show = 12;
    const size_t start = history.size() > max_show ? history.size() - max_show : 0;
    for (size_t i = history.size(); i > start; --i) {
      const auto& e = history[i - 1];
      MenuRow row;
      std::string sender = e.sender.empty() ? "SERVER" : e.sender;
      if (e.channel == 3 && e.mine && !e.target.empty()) sender = "TO " + e.target;
      row.label = Upper(Truncate(sender, 16));
      std::string preview = Upper(Truncate(e.text, 34));
      row.value = [preview] { return preview; };
      row.activate = [&host_ui, e] { host_ui.Push(CreateChatMessageDetailScreen(host_ui, e)); };
      rows.push_back(std::move(row));
    }
  }

  auto screen = std::make_unique<MenuScreen>("FORZA LIVE CHAT", std::move(rows), [] {
    return std::string("SELECT ANY MESSAGE TO READ FULL TEXT");
  });
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateClubsScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const std::string tag = forza::LiveClubTag();
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "YOUR CAR CLUB";
    row.value = [tag] { return tag.empty() ? std::string("NONE") : ("[" + Upper(tag) + "]"); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "LIST CLUBMATES (/CLUB)";
    row.activate = [&host_ui] {
      if (forza::LiveChatCommand("/club")) {
        host_ui.ShowToast("CAR CLUB", "REQUESTED ROSTER", "CHECK CHAT OR HUD NOTICE", nullptr);
      } else {
        host_ui.ShowToast("CAR CLUB", "OFFLINE", "NOT CONNECTED TO SERVER", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }
  if (!tag.empty()) {
    MenuRow row;
    row.label = "SEND CLUB CHAT";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui] {
      forza::kbd::Options opt;
      opt.title = "Car Club Chat";
      opt.sub_text = "Message your Car Club";
      opt.guide_text = "Type message...";
      opt.max_chars = 160;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (!entered.empty()) {
        forza::LiveChatSay(4, entered);
        host_ui.ShowToast("CAR CLUB", "MESSAGE SENT", Upper(Truncate(entered, 48)), nullptr);
      }
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "RUN CLUB COMMAND";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui, self] {
      forza::kbd::Options opt;
      opt.title = "Car Club Command";
      opt.sub_text = "/club create <TAG> <Name> | /club join <TAG> | /club leave";
      opt.guide_text = "/club ";
      opt.initial_text = "/club ";
      opt.max_chars = 96;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      if (entered.empty()) return;
      if (entered[0] != '/') entered = "/" + entered;
      if (forza::LiveChatCommand(entered)) {
        host_ui.ShowToast("CAR CLUB", "COMMAND SENT", Upper(Truncate(entered, 48)), nullptr);
        ReplaceScreen(host_ui, *self, CreateClubsScreen(host_ui));
      } else {
        host_ui.ShowToast("CAR CLUB", "OFFLINE", "NOT CONNECTED TO SERVER", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "OPEN CLUB CHAT HISTORY";
    row.activate = [&host_ui] { host_ui.Push(CreateChatScreen(host_ui, 4)); };
    rows.push_back(std::move(row));
  }

  auto screen = std::make_unique<MenuScreen>("CAR CLUB", std::move(rows));
  screen->set_body("Manage your Forza Live Car Club with server commands: "
                   "/club create <TAG> <Name>, /club join <TAG>, /club invite <Gamertag>, "
                   "/club leave, or /club for online clubmates.");
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateInviteActionScreen(HostUi& host_ui, size_t index,
                                                     std::string inviter) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows(2);
  rows[0].label = "ACCEPT & JOIN SESSION";
  rows[0].activate = [&host_ui, index, inviter] {
    if (forza::LiveAcceptPendingInvite(index)) {
      host_ui.ShowToast("INVITES", "JOINING SESSION", Upper(inviter), nullptr);
      host_ui.Close();
    } else {
      host_ui.ShowToast("INVITES", "EXPIRED", "INVITE NO LONGER AVAILABLE", nullptr);
    }
  };
  rows[1].label = "DECLINE INVITE";
  rows[1].activate = [&host_ui, self, index, inviter] {
    forza::LiveDeclinePendingInvite(index);
    host_ui.ShowToast("INVITES", "DECLINED", Upper(inviter), nullptr);
    host_ui.Finish(*self);
  };
  auto screen = std::make_unique<MenuScreen>("INVITE FROM " + Upper(inviter), std::move(rows));
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateInvitesScreen(HostUi& host_ui) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "REFRESH INVITES";
    row.activate = [&host_ui, self] {
      ReplaceScreen(host_ui, *self, CreateInvitesScreen(host_ui));
    };
    rows.push_back(std::move(row));
  }

  // 1. Incoming pending game invites
  const auto pending = forza::LivePendingInvites();
  for (size_t i = 0; i < pending.size(); ++i) {
    MenuRow row;
    row.label = "JOIN: " + Upper(pending[i].inviter);
    row.value = [] { return std::string("INCOMING INVITE"); };
    row.activate = [&host_ui, i, inv = pending[i].inviter] {
      host_ui.Push(CreateInviteActionScreen(host_ui, i, inv));
    };
    rows.push_back(std::move(row));
  }

  // 2. Invite online friends & room players to current session (if in a session)
  std::array<uint8_t, 0x3C> session{};
  if (forza::LiveInvitePickerSession(session)) {
    const auto roster = forza::LiveRoster();
    std::vector<forza::LiveFriend> friends_first;
    std::vector<forza::LiveFriend> others;
    for (const auto& p : roster) {
      if (p.xuid == forza::IdentityXuid() || forza::LiveIsBlocked(p.xuid)) continue;
      if (forza::LiveIsFriend(p.xuid)) {
        friends_first.push_back(p);
      } else {
        others.push_back(p);
      }
    }
    auto append_invitee = [&](const forza::LiveFriend& p, bool is_friend) {
      MenuRow row;
      row.label = "INVITE " + Upper(p.gamertag);
      row.value = [is_friend] { return is_friend ? std::string("FRIEND") : std::string("IN ROOM"); };
      row.activate = [&host_ui, xuid = p.xuid, tag = p.gamertag, session] {
        forza::LiveSendInvite(xuid, session.data());
        host_ui.ShowToast("INVITES", "INVITE SENT", Upper(tag), nullptr);
      };
      rows.push_back(std::move(row));
    };
    for (const auto& p : friends_first) append_invitee(p, true);
    for (const auto& p : others) append_invitee(p, false);
    if (friends_first.empty() && others.empty() && pending.empty()) {
      MenuRow none;
      none.label = "NO OTHER PLAYERS ONLINE";
      none.enabled = [] { return false; };
      rows.push_back(std::move(none));
    }
  } else if (pending.empty()) {
    MenuRow none;
    none.label = "NO PENDING INVITES";
    none.value = [] { return std::string("JOIN A SESSION TO INVITE"); };
    none.enabled = [] { return false; };
    rows.push_back(std::move(none));
  }

  auto screen = std::make_unique<MenuScreen>("GAME INVITES", std::move(rows), [] {
    return std::string("IN-GAME SHORTCUT: HOLD MINUS+A TO JOIN, MINUS+B TO IGNORE");
  });
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateSocialHubScreen(HostUi& host_ui) {
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "FRIENDS";
    row.value = [] {
      const auto rels = forza::LiveRelations();
      const auto roster = forza::LiveRoster();
      std::unordered_set<uint64_t> on;
      for (const auto& r : roster) on.insert(r.xuid);
      size_t total = 0, online = 0;
      for (const auto& r : rels) {
        if (r.kind == forza::LiveRelationKind::kFriend) {
          ++total;
          if (r.state != 0 || on.count(r.xuid)) ++online;
        }
      }
      return std::to_string(online) + " ONLINE / " + std::to_string(total);
    };
    row.activate = [&host_ui] { host_ui.Push(CreateFriendsListScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "FRIEND REQUESTS";
    row.value = [] {
      size_t inc = 0, out = 0;
      for (const auto& r : forza::LiveRelations()) {
        if (r.kind == forza::LiveRelationKind::kAsksUs) ++inc;
        if (r.kind == forza::LiveRelationKind::kWeAsked) ++out;
      }
      if (inc > 0) return std::to_string(inc) + " INCOMING";
      if (out > 0) return std::to_string(out) + " SENT";
      return std::string("NONE");
    };
    row.activate = [&host_ui] { host_ui.Push(CreateRequestsScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "ADD FRIEND";
    row.value = [] {
      const size_t room = forza::LiveRoster().size();
      return room > 0 ? (std::to_string(room) + " IN ROOM") : std::string("SEARCH");
    };
    row.activate = [&host_ui] { host_ui.Push(CreateAddFriendScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "CHAT";
    row.value = [] {
      const auto p = forza::LiveGetChatPreview();
      return p.unread > 0 ? (std::to_string(p.unread) + " UNREAD") : std::string("OPEN");
    };
    row.activate = [&host_ui] { host_ui.Push(CreateChatScreen(host_ui, 0)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "CAR CLUB";
    row.value = [] {
      const std::string tag = forza::LiveClubTag();
      return tag.empty() ? std::string("NONE") : ("[" + Upper(tag) + "]");
    };
    row.activate = [&host_ui] { host_ui.Push(CreateClubsScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "GAME INVITES";
    row.value = [] {
      const size_t n = forza::LivePendingInvites().size();
      if (n > 0) return std::to_string(n) + " PENDING";
      std::array<uint8_t, 0x3C> s{};
      return forza::LiveInvitePickerSession(s) ? std::string("INVITE PLAYERS") : std::string("NONE");
    };
    row.activate = [&host_ui] { host_ui.Push(CreateInvitesScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "BLOCKED PLAYERS";
    row.value = [] {
      size_t n = 0;
      for (const auto& r : forza::LiveRelations()) {
        if (r.kind == forza::LiveRelationKind::kBlocked) ++n;
      }
      return std::to_string(n);
    };
    row.activate = [&host_ui] { host_ui.Push(CreateBlockedScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "CURRENT SESSION";
    row.value = [] { return CurrentSessionBadge(); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }

  return std::make_unique<MenuScreen>("FORZA LIVE SOCIAL", std::move(rows), [] {
    return forza::LiveConnectionSummary() + "  |  HOLD L3 + R3 IN GAME TO OPEN";
  });
}

// ---- Native HostUi Server Browser & Online Options ----

std::string ServerKindLabel(const forza::server_browser::ServerEntry& entry) {
  switch (entry.kind) {
    case forza::server_browser::ServerKind::kMain:
      return "Official main server (shared leaderboards)";
    case forza::server_browser::ServerKind::kListed:
      return entry.verified ? "Verified community server" : "Community server";
    case forza::server_browser::ServerKind::kAdded:
    default:
      return "Custom server";
  }
}

bool IsActiveServer(const std::string& address) {
  const std::string cur = forza::server_browser::NormalizeAddress(forza::LiveServerSpec());
  const std::string target = forza::server_browser::NormalizeAddress(address);
  return !cur.empty() && cur == target;
}

bool IsSavedServerPresent(const std::string& address) {
  const std::string norm = forza::server_browser::NormalizeAddress(address);
  if (norm.empty()) return false;
  if (IsActiveServer(norm)) return true;
  const auto saved = forza::server_browser::SavedServers();
  return std::find(saved.begin(), saved.end(), norm) != saved.end();
}

std::string FormatServerRowValue(const std::string& address, bool is_added) {
  if (is_added && !IsSavedServerPresent(address)) return "REMOVED";
  const bool active = IsActiveServer(address);
  const auto st = forza::server_browser::StatusOf(address);
  std::string out = active ? "ACTIVE  " : "";
  if (st.probing) {
    out += "CHECKING...";
  } else if (!st.checked) {
    if (out.empty()) out = "SELECT";
  } else if (st.up) {
    if (st.players >= 0 && st.ping_ms > 0) {
      out += std::to_string(st.players) + " PLR  " + std::to_string(st.ping_ms) + " MS";
    } else if (st.ping_ms > 0) {
      out += "UP  " + std::to_string(st.ping_ms) + " MS";
    } else {
      out += "UP";
    }
  } else {
    out += (st.error == "NO WI-FI") ? "NO WI-FI" : "DOWN";
  }
  return out;
}

std::string FormatServerDetailStatus(const std::string& address) {
  const auto st = forza::server_browser::StatusOf(address);
  if (st.probing) return "CHECKING...";
  if (!st.checked) return "NOT CHECKED";
  if (st.up) {
    std::string out = "UP";
    if (st.players >= 0) {
      out += " - " + std::to_string(st.players) + (st.players == 1 ? " PLAYER" : " PLAYERS");
    }
    if (st.ping_ms > 0) {
      out += " - " + std::to_string(st.ping_ms) + " MS";
    }
    return out;
  }
  return st.error.empty() ? std::string("DOWN") : ("DOWN (" + Upper(st.error) + ")");
}

std::unique_ptr<MenuScreen> CreateServerDetailScreen(HostUi& host_ui, HostConfig& config,
                                                     forza::server_browser::ServerEntry entry) {
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const std::string addr = entry.address;
  const std::string display_name = entry.name.empty() ? addr : entry.name;
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "STATUS";
    row.value = [addr] { return FormatServerDetailStatus(addr); };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "CONNECT TO SERVER";
    row.value = [addr] {
      return IsActiveServer(addr) ? std::string("ACTIVE (RECONNECT)") : std::string("SELECT");
    };
    row.activate = [&host_ui, &config, self, addr, display_name] {
      PersistOnlineSetting(config, host_ui, "live_server", addr);
      PersistOnlineSetting(config, host_ui, "live_signin", "true", true);
      forza::LiveReconnectNow();
      host_ui.ShowToast("FORZA LIVE", "SERVER SELECTED", Upper(Truncate(display_name, 36)),
                        nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(row));
  }

  {
    MenuRow row;
    row.label = "PING SERVER";
    row.value = [addr] {
      return forza::server_browser::StatusOf(addr).probing ? std::string("CHECKING...")
                                                           : std::string("TEST");
    };
    row.activate = [addr] { forza::server_browser::ProbeSingleAsync(addr); };
    rows.push_back(std::move(row));
  }

  if (entry.kind == forza::server_browser::ServerKind::kAdded) {
    MenuRow row;
    row.label = "REMOVE SERVER";
    row.value = [addr] {
      return IsActiveServer(addr) ? std::string("IN USE") : std::string("DELETE");
    };
    row.enabled = [addr] { return !IsActiveServer(addr); };
    row.activate = [&host_ui, &config, self, addr] {
      const std::string csv = forza::server_browser::BuildRemoveSavedServerCsv(addr);
      PersistOnlineSetting(config, host_ui, "live_saved_servers", csv);
      forza::server_browser::NotifySavedServersChanged();
      host_ui.ShowToast("SERVERS", "SERVER REMOVED", Upper(addr), nullptr);
      host_ui.Finish(*self);
    };
    rows.push_back(std::move(row));
  }

  std::string body = "Address: " + addr + "\nType: " + ServerKindLabel(entry);
  if (!entry.region.empty()) body += "\nRegion: " + entry.region;
  if (!entry.contact.empty()) body += "\nContact: " + entry.contact;

  auto screen = std::make_unique<MenuScreen>(Upper(Truncate(display_name, 30)), std::move(rows),
                                             [addr] {
                                               return IsActiveServer(addr)
                                                          ? ("CONNECTION: " +
                                                             forza::LiveConnectionSummary())
                                                          : std::string("SELECT CONNECT TO SWITCH "
                                                                        "IMMEDIATELY");
                                             });
  screen->set_body(std::move(body));
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateOnlineOptionsScreen(HostUi& host_ui, HostConfig& config) {
  std::vector<MenuRow> rows;

  {
    MenuRow row;
    row.label = "ONLINE PHOTO MODE";
    row.value = [] {
      return forza::online_photo::Enabled() ? std::string("ON") : std::string("OFF");
    };
    row.adjust = [&host_ui, &config](int) {
      const bool next = !forza::online_photo::Enabled();
      PersistOnlineSetting(config, host_ui, "forza_online_photo", next ? "true" : "false", true);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "ACCEPT GAME INVITES";
    row.value = [] {
      return GetBoolFlag("live_accept_invites", true) ? std::string("ON") : std::string("OFF");
    };
    row.adjust = [&host_ui, &config](int) {
      const bool next = !GetBoolFlag("live_accept_invites", true);
      PersistOnlineSetting(config, host_ui, "live_accept_invites", next ? "true" : "false", true);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "L3 + R3 SOCIAL SHORTCUT";
    row.value = [] {
      return GetBoolFlag("live_friends_pad_shortcut", true) ? std::string("ON")
                                                            : std::string("OFF");
    };
    row.adjust = [&host_ui, &config](int) {
      const bool next = !GetBoolFlag("live_friends_pad_shortcut", true);
      PersistOnlineSetting(config, host_ui, "live_friends_pad_shortcut", next ? "true" : "false",
                           true);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "CO-OP CAREER SYNC";
    row.value = [] { return forza::coop_grant::StatusSummary(); };
    row.enabled = [] { return forza::LiveMode(); };
    row.activate = [&host_ui] {
      forza::coop_grant::SyncNow(true);
      host_ui.ShowToast("CO-OP CAREER", "CHECKING CO-OP RESULTS",
                        Upper(forza::LiveServerSpec()), nullptr);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "AUTO CO-OP CAREER";
    row.value = [] {
      return GetBoolFlag("coop_results", true) ? std::string("ON") : std::string("OFF");
    };
    row.adjust = [&host_ui, &config](int) {
      const bool next = !GetBoolFlag("coop_results", true);
      PersistOnlineSetting(config, host_ui, "coop_results", next ? "true" : "false", true);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "CO-OP MAP EVENTS";
    row.value = [] {
      return GetBoolFlag("coop_map_events", true) ? std::string("ON") : std::string("OFF");
    };
    row.adjust = [&host_ui, &config](int) {
      const bool next = !GetBoolFlag("coop_map_events", true);
      PersistOnlineSetting(config, host_ui, "coop_map_events", next ? "true" : "false", true);
    };
    rows.push_back(std::move(row));
  }
  {
    MenuRow row;
    row.label = "RECONNECT NOW";
    row.enabled = [] { return forza::LiveMode(); };
    row.activate = [&host_ui] {
      forza::LiveReconnectNow();
      host_ui.ShowToast("FORZA LIVE", "RECONNECTING", Upper(forza::LiveServerSpec()), nullptr);
    };
    rows.push_back(std::move(row));
  }

  return std::make_unique<MenuScreen>("ONLINE OPTIONS", std::move(rows), [] {
    return forza::LiveConnectionSummary();
  });
}

}  // namespace

std::unique_ptr<MenuScreen> CreateServerBrowserScreen(HostUi& host_ui, HostConfig& config) {
  forza::server_browser::EnsureFreshAsync(30000);
  auto self = std::make_shared<const MenuScreen*>(nullptr);
  const auto snap = forza::server_browser::Snapshot();
  const uint32_t built_rev = snap.list_revision;

  std::vector<MenuRow> rows;

  // 1. Refresh signed server list + re-ping all servers (or apply newly loaded list)
  {
    MenuRow row;
    row.label = "REFRESH SERVERS";
    row.value = [built_rev] {
      if (forza::server_browser::ListRevision() != built_rev) return std::string("UPDATE LIST");
      if (forza::server_browser::IsRefreshing()) return std::string("CHECKING...");
      return std::string("REFRESH");
    };
    row.activate = [&host_ui, &config, self, built_rev] {
      if (forza::server_browser::ListRevision() == built_rev) {
        forza::server_browser::RefreshAsync(true);
      }
      ReplaceScreen(host_ui, *self, CreateServerBrowserScreen(host_ui, config));
    };
    rows.push_back(std::move(row));
  }

  // 2. Add a custom server address via Switch on-screen keyboard
  {
    MenuRow row;
    row.label = "ADD CUSTOM SERVER";
    row.value = [] { return std::string("KEYBOARD"); };
    row.activate = [&host_ui, &config, self] {
      forza::kbd::Options opt;
      opt.title = "Add Forza Live Server";
      opt.sub_text = "Enter host or host:port (default UDP port 21200)";
      opt.guide_text = "192.168.1.50:21200";
      opt.max_chars = 96;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      std::string norm, csv, err;
      if (!forza::server_browser::BuildAddSavedServerCsv(entered, norm, csv, err)) {
        host_ui.ShowToast("SERVERS", "INVALID ADDRESS", Upper(err), nullptr);
        return;
      }
      PersistOnlineSetting(config, host_ui, "live_saved_servers", csv);
      forza::server_browser::NotifySavedServersChanged();
      forza::server_browser::ProbeSingleAsync(norm);
      host_ui.ShowToast("SERVERS", "SERVER ADDED", Upper(norm), nullptr);
      ReplaceScreen(host_ui, *self, CreateServerBrowserScreen(host_ui, config));
    };
    rows.push_back(std::move(row));
  }

  // 3. Main server, verified/community servers from /servers.json, and user-added servers
  for (const auto& item : snap.servers) {
    MenuRow row;
    const auto entry = item.entry;
    const bool is_added = (entry.kind == forza::server_browser::ServerKind::kAdded);
    std::string label = Upper(Truncate(entry.name.empty() ? entry.address : entry.name, 26));
    if (!entry.region.empty() && entry.kind != forza::server_browser::ServerKind::kAdded) {
      label += " [" + Upper(Truncate(entry.region, 8)) + "]";
    }
    row.label = std::move(label);
    row.value = [addr = entry.address, is_added] {
      return FormatServerRowValue(addr, is_added);
    };
    if (is_added) {
      row.enabled = [addr = entry.address] { return IsSavedServerPresent(addr); };
    }
    row.activate = [&host_ui, &config, entry] {
      host_ui.Push(CreateServerDetailScreen(host_ui, config, entry));
    };
    rows.push_back(std::move(row));
  }

  // 4. Offline mode (disconnect / pure singleplayer)
  {
    MenuRow row;
    row.label = "OFFLINE (NO SERVER)";
    row.value = [] {
      return forza::LiveMode() ? std::string("DISCONNECT") : std::string("ACTIVE");
    };
    row.activate = [&host_ui, &config] {
      PersistOnlineSetting(config, host_ui, "live_server", "");
      PersistOnlineSetting(config, host_ui, "live_signin", "false", true);
      forza::LiveReconnectNow();
      host_ui.ShowToast("FORZA LIVE", "OFFLINE MODE", "DISCONNECTED FROM SERVER", nullptr);
    };
    rows.push_back(std::move(row));
  }

  auto note = [built_rev]() -> std::string {
    if (forza::server_browser::ListRevision() != built_rev) {
      return "SERVER LIST UPDATED — PRESS REFRESH SERVERS TO DISPLAY";
    }
    if (forza::server_browser::IsRefreshing()) {
      return "FETCHING SIGNED SERVER LIST & CHECKING PING...";
    }
    const std::string err = forza::server_browser::LastListError();
    if (!err.empty()) {
      return Upper(err) + "  |  MAIN & CUSTOM SERVERS STILL AVAILABLE";
    }
    return "SELECT A SERVER TO CONNECT  |  COMMUNITY SERVERS KEEP SEPARATE LEADERBOARDS";
  };

  auto screen = std::make_unique<MenuScreen>("SERVERS", std::move(rows), std::move(note));
  *self = screen.get();
  return screen;
}

std::unique_ptr<MenuScreen> CreateOnlineSettingsScreen(HostUi& host_ui, HostConfig& config) {
  forza::EnsureIdentityLoaded();
  std::vector<MenuRow> rows;

  // 1. Live connection summary (read-only)
  {
    MenuRow row;
    row.label = "STATUS";
    row.value = [] {
      const std::string conn = forza::LiveConnectionSummary();
      if (!forza::LiveMode()) return conn;
      const std::string auth = forza::live_auth::StatusLabel();
      if (auth == "KEY REJECTED" || auth == "AUTH FAILED") {
        return conn + " (" + auth + ")";
      }
      return conn;
    };
    row.enabled = [] { return false; };
    rows.push_back(std::move(row));
  }

  // 2. Server Browser (Main server, signed community servers, custom servers, Offline)
  {
    MenuRow row;
    row.label = "SERVERS";
    row.value = [] {
      return Upper(Truncate(forza::server_browser::ActiveServerDisplayName(), 26));
    };
    row.activate = [&host_ui, &config] {
      host_ui.Push(CreateServerBrowserScreen(host_ui, config));
    };
    rows.push_back(std::move(row));
  }

  // 3. Forza Live Social Hub (Friends / Requests / Chat / Car Club / Invites)
  {
    MenuRow row;
    row.label = "SOCIAL";
    row.value = [] {
      if (!forza::LiveMode()) return std::string("OFFLINE");
      const size_t inv = forza::LivePendingInvites().size();
      if (inv > 0) return std::to_string(inv) + " INVITE" + (inv > 1 ? "S" : "");
      size_t req = 0;
      for (const auto& r : forza::LiveRelations()) {
        if (r.kind == forza::LiveRelationKind::kAsksUs) ++req;
      }
      if (req > 0) return std::to_string(req) + " REQUEST" + (req > 1 ? "S" : "");
      const auto chat = forza::LiveGetChatPreview();
      if (chat.unread > 0) return std::to_string(chat.unread) + " UNREAD";
      return std::string("FRIENDS / CHAT / INVITES");
    };
    row.enabled = [] { return forza::LiveMode(); };
    row.activate = [&host_ui] { host_ui.Push(CreateSocialHubScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  // 4. Gamertag (Switch swkbd)
  {
    MenuRow row;
    row.label = "GAMERTAG";
    row.value = [] { return Upper(forza::IdentityGamertag()); };
    row.activate = [&host_ui, &config] {
      forza::kbd::Options opt;
      opt.title = "Online Gamertag";
      opt.sub_text = "3-15 letters, digits, or spaces";
      opt.guide_text = "Driver";
      opt.initial_text = forza::IdentityGamertag();
      opt.max_chars = 15;
      opt.allow_empty = false;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      std::string err;
      if (forza::UpdateIdentityGamertag(entered, err)) {
        const std::string clean = forza::IdentityGamertag();
        PersistOnlineSetting(config, host_ui, "gamertag", clean);
        forza::LiveReconnectNow();
        forza::LiveNotifySigninChanged(true);
        host_ui.ShowToast("FORZA LIVE", "GAMERTAG UPDATED", Upper(clean), nullptr);
      } else {
        host_ui.ShowToast("FORZA LIVE", "INVALID GAMERTAG", Upper(err), nullptr);
      }
    };
    rows.push_back(std::move(row));
  }

  // 5. Room (Switch swkbd)
  {
    MenuRow row;
    row.label = "ROOM";
    row.value = [] {
      const std::string room = forza::LiveRoom();
      return room.empty() ? std::string("PUBLIC") : Upper(room);
    };
    row.activate = [&host_ui, &config] {
      forza::kbd::Options opt;
      opt.title = "Forza Live Room";
      opt.sub_text = "Leave blank for Public room, or enter a private room name";
      opt.guide_text = "Public";
      opt.initial_text = forza::LiveRoom();
      opt.max_chars = 32;
      opt.allow_empty = true;
      std::string entered;
      if (!forza::kbd::ShowSwitchKeyboard(opt, entered)) return;
      entered = Trim(entered);
      PersistOnlineSetting(config, host_ui, "live_room", entered);
      forza::LiveReconnectNow();
      host_ui.ShowToast("FORZA LIVE", "ROOM UPDATED",
                        entered.empty() ? "PUBLIC ROOM" : Upper(entered), nullptr);
    };
    rows.push_back(std::move(row));
  }

  // 6. Account & Sign-In Key sub-screen
  {
    MenuRow row;
    row.label = "ACCOUNT & SIGN-IN KEY";
    row.value = [] { return forza::live_auth::StatusLabel(); };
    row.activate = [&host_ui] { host_ui.Push(CreateAccountScreen(host_ui)); };
    rows.push_back(std::move(row));
  }

  // 7. Secondary online options (Photo Mode, Invites, L3 + R3 Shortcut, Co-op Career, Reconnect)
  {
    MenuRow row;
    row.label = "ONLINE OPTIONS";
    row.value = [] { return std::string("CONFIGURE"); };
    row.activate = [&host_ui, &config] {
      host_ui.Push(CreateOnlineOptionsScreen(host_ui, config));
    };
    rows.push_back(std::move(row));
  }

  auto note = []() -> std::string {
    if (!forza::LiveMode()) {
      return "OFFLINE — OPEN SERVERS TO CONNECT FOR MULTIPLAYER";
    }
    return "SERVER: " + Upper(forza::LiveServerSpec()) + "  |  HOLD L3 + R3 IN GAME FOR SOCIAL";
  };
  return std::make_unique<MenuScreen>("ONLINE", std::move(rows), std::move(note));
}

std::unique_ptr<MenuScreen> CreateSocialScreen(HostUi& host_ui, LiveFriendsPage page) {
  switch (page) {
    case LiveFriendsPage::Requests:
      return CreateRequestsScreen(host_ui);
    case LiveFriendsPage::AddFriend:
      return CreateAddFriendScreen(host_ui);
    case LiveFriendsPage::Blocked:
      return CreateBlockedScreen(host_ui);
    case LiveFriendsPage::Chat:
      return CreateChatScreen(host_ui, 0);
    case LiveFriendsPage::Clubs:
      return CreateClubsScreen(host_ui);
    case LiveFriendsPage::Invites:
      return CreateInvitesScreen(host_ui);
    case LiveFriendsPage::Friends:
    default:
      return CreateSocialHubScreen(host_ui);
  }
}

}  // namespace forza::ui
