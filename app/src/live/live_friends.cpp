// FH1-nx: Forza Live Friends, Requests, Blocks, Search, Chat (Session/World/Direct/Club),
// Car Club tag sync, and Content Manifest — pure protocol & state core (zero ImGui).
// UI is rendered natively via HostUi (online_ui.cpp) and HUD toasts via fh1_fps_overlay.

#include "gamertag_text.h"
#include "identity.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace forza {
namespace {

// Friend protocol ops (server/forza_live/social/friends.py).
constexpr uint8_t kList = 1, kSearch = 2, kRequest = 3, kAccept = 4, kDecline = 5, kRemove = 6,
                  kBlock = 7, kUnblock = 8;
constexpr uint8_t kRList = 16, kRSame = 17, kRResults = 18, kRNotice = 19;
constexpr uint32_t kOnline = 0x1, kPlaying = 0x2;

// Chat protocol ops (server/forza_live/social/chat.py).
constexpr uint8_t kChatSessions = 1, kChatSay = 2, kChatMute = 3, kChatClub = 4, kChatContent = 5;
constexpr uint8_t kChatRMessage = 16, kChatRNotice = 17, kChatRMuted = 18, kChatRClubTag = 19;
constexpr uint8_t kToSession = 1, kToWorld = 2, kToDirect = 3, kToClub = 4;

constexpr int64_t kClubSyncMs = 10000;
constexpr size_t kMaxMessage = 200;
constexpr size_t kChatLogMax = 80;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint16_t Load16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
uint32_t Load32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
uint64_t Load64(const uint8_t* p) { return (uint64_t(Load32(p)) << 32) | Load32(p + 4); }

void Put64(std::vector<uint8_t>& b, uint64_t v) {
  for (int i = 7; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}

void PutText(std::vector<uint8_t>& b, const std::string& s) {
  const size_t n = std::min<size_t>(s.size(), 255);
  b.push_back(uint8_t(n));
  b.insert(b.end(), s.begin(), s.begin() + n);
}

bool ReadText(const uint8_t* p, size_t n, size_t& pos, std::string& out) {
  if (pos >= n || pos + 1 + p[pos] > n) return false;
  out.assign(reinterpret_cast<const char*>(p + pos + 1), p[pos]);
  pos += 1 + p[pos];
  return true;
}

bool SendFriendOp(uint8_t op, uint64_t xuid, const std::string& name = {}, bool with_name = false) {
  std::vector<uint8_t> body{op};
  Put64(body, xuid);
  if (with_name) PutText(body, name);
  return LiveSendFriend(body);
}

std::string FormatChatPreview(const LiveChatEntry& e) {
  if (e.channel == kToDirect) {
    return e.mine ? ("[TO " + e.target + "] YOU: " + e.text)
                  : ("[DM] " + e.sender + ": " + e.text);
  }
  if (e.channel == 0) return "* " + e.text;
  const char* ch = e.channel == kToSession ? "SESSION" : e.channel == kToWorld ? "WORLD" : "CLUB";
  return std::string("[") + ch + "] " + (e.mine ? "YOU" : e.sender) + ": " + e.text;
}

std::mutex g_mutex;

// Friends state
bool g_active = false;
uint32_t g_version = 0;
std::vector<LiveRelation> g_relations, g_parts;
uint16_t g_parts_seen = 0;
uint32_t g_parts_version = 0;
std::atomic<int64_t> g_next_list{0};

// Search state
uint16_t g_search_request = 0;
std::vector<LiveSearchResult> g_search_results;

// Chat & Club state
std::deque<LiveChatEntry> g_chat_log;
size_t g_unread = 0;
std::unordered_set<uint64_t> g_muted;
std::vector<uint64_t> g_sessions_sent;
int64_t g_next_sessions = 0;
std::string g_club_tag;
int64_t g_next_club = 0;
int64_t g_next_content = 0;

// Content manifest state
std::mutex g_content_mutex;
std::set<uint32_t> g_dlc_offers;
std::vector<std::pair<std::string, bool>> g_loaded_mods;

const LiveRelation* FindLocked(uint64_t xuid) {
  for (const auto& r : g_relations) {
    if (r.xuid == xuid) return &r;
  }
  return nullptr;
}

}  // namespace

void SetInstalledDlcOffers(const std::set<uint32_t>& offers) {
  std::lock_guard<std::mutex> lock(g_content_mutex);
  g_dlc_offers = offers;
}

void NoteLoadedMod(const std::string& name, bool changes_cars) {
  if (name.empty()) return;
  std::lock_guard<std::mutex> lock(g_content_mutex);
  for (auto& [n, c] : g_loaded_mods) {
    if (n == name) {
      c = c || changes_cars;
      return;
    }
  }
  g_loaded_mods.emplace_back(name, changes_cars);
}

std::string CurrentContentManifest() {
  std::lock_guard<std::mutex> lock(g_content_mutex);
  std::ostringstream os;
  os << "platform=switch";
  if (!g_dlc_offers.empty()) {
    os << ";dlc=";
    bool first = true;
    for (uint32_t offer : g_dlc_offers) {
      if (!first) os << ',';
      first = false;
      char hex[16];
      std::snprintf(hex, sizeof(hex), "%08X", offer);
      os << hex;
    }
  }
  if (!g_loaded_mods.empty()) {
    os << ";mods=";
    bool first = true;
    for (const auto& [name, cars] : g_loaded_mods) {
      if (!first) os << ',';
      first = false;
      os << name << (cars ? "*" : "");
    }
  }
  return os.str();
}

bool LiveFriendsActive() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_active;
}

std::vector<LiveRelation> LiveRelations() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_relations;
}

std::vector<LiveFriend> LiveFriendsList() {
  auto roster = LiveRoster();
  std::vector<LiveRelation> rels;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_active) return roster;
    rels = g_relations;
  }
  std::vector<LiveFriend> here, elsewhere, offline;
  for (const auto& r : rels) {
    if (r.kind != LiveRelationKind::kFriend) continue;
    auto it = std::find_if(roster.begin(), roster.end(),
                           [&](const LiveFriend& f) { return f.xuid == r.xuid; });
    if (it != roster.end()) {
      here.push_back(*it);
      continue;
    }
    LiveFriend f;
    f.xuid = r.xuid;
    f.gamertag = r.gamertag;
    f.state = r.state & (kOnline | kPlaying);
    f.status = r.status;
    (f.state ? elsewhere : offline).push_back(std::move(f));
  }
  here.insert(here.end(), elsewhere.begin(), elsewhere.end());
  here.insert(here.end(), offline.begin(), offline.end());
  return here;
}

bool LiveIsFriend(uint64_t xuid) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_active) {
      const LiveRelation* r = FindLocked(xuid);
      return r && r->kind == LiveRelationKind::kFriend;
    }
  }
  for (const auto& f : LiveRoster()) {
    if (f.xuid == xuid) return true;
  }
  return false;
}

bool LiveIsBlocked(uint64_t xuid) {
  std::lock_guard<std::mutex> lock(g_mutex);
  const LiveRelation* r = FindLocked(xuid);
  return r && r->kind == LiveRelationKind::kBlocked;
}

bool LiveAddFriendByGamertag(const std::string& gamertag) {
  const std::string clean = SanitizeGamertag(gamertag);
  if (clean.empty()) return false;
  const bool ok = SendFriendOp(kRequest, 0, clean, true);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: sent request to '{}'", clean);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveAddFriendByXuid(uint64_t xuid, const std::string& gamertag) {
  const std::string clean = SanitizeGamertag(gamertag);
  if (!xuid && clean.empty()) return false;
  const bool ok = SendFriendOp(kRequest, xuid, clean, true);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: sent request to '{}' ({:016X})", clean, xuid);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveAcceptFriend(uint64_t xuid) {
  if (!xuid) return false;
  const bool ok = SendFriendOp(kAccept, xuid);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: accepted {:016X}", xuid);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveDeclineOrRemoveFriend(uint64_t xuid) {
  if (!xuid) return false;
  uint8_t op = kDecline;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (const LiveRelation* r = FindLocked(xuid); r && r->kind == LiveRelationKind::kFriend) {
      op = kRemove;
    }
  }
  const bool ok = SendFriendOp(op, xuid);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: {} {:016X}", op == kRemove ? "removed" : "declined", xuid);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveBlockPlayer(uint64_t xuid, const std::string& gamertag) {
  if (!xuid) return false;
  const bool ok = SendFriendOp(kBlock, xuid, SanitizeGamertag(gamertag), true);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: blocked {:016X}", xuid);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveUnblockPlayer(uint64_t xuid) {
  if (!xuid) return false;
  const bool ok = SendFriendOp(kUnblock, xuid);
  if (ok) {
    REXLOG_INFO("FORZA_LIVE: friends: unblocked {:016X}", xuid);
    g_next_list.store(0, std::memory_order_relaxed);
  }
  return ok;
}

bool LiveIsMuted(uint64_t xuid) {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_muted.count(xuid) != 0;
}

bool LiveSetMuted(uint64_t xuid, bool mute) {
  if (!xuid) return false;
  std::vector<uint8_t> body{kChatMute};
  Put64(body, xuid);
  body.push_back(mute ? 1 : 0);
  const bool ok = LiveSendChat(body);
  if (ok) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (mute) g_muted.insert(xuid);
    else g_muted.erase(xuid);
  }
  return ok;
}

std::string LiveClubTag() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_club_tag;
}

void LiveSearchPlayers(const std::string& query) {
  std::vector<uint8_t> body;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_search_results.clear();
    const uint16_t req = ++g_search_request;
    body = {kSearch, uint8_t(req >> 8), uint8_t(req)};
    PutText(body, query);
  }
  LiveSendFriend(body);
}

std::vector<LiveSearchResult> LiveSearchResults() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_search_results;
}

void LiveChatSay(uint8_t channel, const std::string& text) {
  if (channel != kToSession && channel != kToWorld && channel != kToClub) return;
  if (text.find_first_not_of(' ') == std::string::npos) return;
  const std::string clipped = text.substr(0, kMaxMessage);
  std::vector<uint8_t> body{kChatSay, channel};
  Put64(body, 0);
  const size_t n = clipped.size();
  body.push_back(uint8_t(n >> 8));
  body.push_back(uint8_t(n));
  body.insert(body.end(), clipped.begin(), clipped.end());
  if (!LiveSendChat(body)) return;

  LiveChatEntry entry;
  entry.channel = channel;
  entry.sender = IdentityGamertag();
  entry.text = clipped;
  entry.mine = true;
  entry.timestamp_ms = uint64_t(NowMs());
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_chat_log.push_back(std::move(entry));
    if (g_chat_log.size() > kChatLogMax) g_chat_log.pop_front();
  }
  REXLOG_INFO("FORZA_LIVE: chat ch {}: {}", channel, clipped);
}

bool LiveChatDirect(uint64_t target_xuid, const std::string& target_name, const std::string& text) {
  if (!target_xuid || text.find_first_not_of(' ') == std::string::npos) return false;
  const std::string clipped = text.substr(0, kMaxMessage);
  std::vector<uint8_t> body{kChatSay, kToDirect};
  Put64(body, target_xuid);
  const size_t n = clipped.size();
  body.push_back(uint8_t(n >> 8));
  body.push_back(uint8_t(n));
  body.insert(body.end(), clipped.begin(), clipped.end());
  if (!LiveSendChat(body)) return false;

  LiveChatEntry entry;
  entry.channel = kToDirect;
  entry.sender = IdentityGamertag();
  entry.target = target_name;
  entry.text = clipped;
  entry.mine = true;
  entry.timestamp_ms = uint64_t(NowMs());
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_chat_log.push_back(std::move(entry));
    if (g_chat_log.size() > kChatLogMax) g_chat_log.pop_front();
  }
  REXLOG_INFO("FORZA_LIVE: direct chat to {}: {}", target_name, clipped);
  return true;
}

bool LiveChatCommand(const std::string& text) {
  if (text.empty()) return false;
  const size_t n = std::min(text.size(), kMaxMessage * 4);
  std::vector<uint8_t> body{kChatSay, kToWorld};
  Put64(body, 0);
  body.push_back(uint8_t(n >> 8));
  body.push_back(uint8_t(n));
  body.insert(body.end(), text.begin(), text.begin() + n);
  return LiveSendChat(body);
}

std::vector<LiveChatEntry> LiveChatHistory(uint8_t channel_filter) {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::vector<LiveChatEntry> out;
  for (const auto& e : g_chat_log) {
    if (channel_filter == 0 || e.channel == channel_filter || e.channel == 0) {
      out.push_back(e);
    }
  }
  return out;
}

LiveChatPreview LiveGetChatPreview() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return {g_unread, g_chat_log.empty() ? std::string{} : FormatChatPreview(g_chat_log.back())};
}

void LiveMarkChatRead() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g_unread = 0;
}

void LiveFriendsTick() {
  if (!LiveSignin()) return;
  const int64_t now = NowMs();

  auto ids = LiveSessionIds();
  if (ids.size() > 4) ids.resize(4);
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const bool first_sessions = (g_next_sessions == 0);
    if (ids != g_sessions_sent || now >= g_next_sessions) {
      std::vector<uint8_t> body{kChatSessions, uint8_t(first_sessions ? 0xFF : ids.size())};
      if (!first_sessions) {
        for (uint64_t id : ids) Put64(body, id);
      }
      if (LiveSendChat(body)) {
        if (!first_sessions) g_sessions_sent = ids;
        g_next_sessions = first_sessions ? 1 : now + 10000;
      }
    }
    if (now >= g_next_club && LiveSendChat({kChatClub})) {
      g_next_club = now + kClubSyncMs;
    }
    if (g_next_sessions != 0 && now >= g_next_content) {
      const std::string text = CurrentContentManifest();
      std::vector<uint8_t> body{kChatContent, uint8_t(text.size() >> 8), uint8_t(text.size())};
      body.insert(body.end(), text.begin(), text.end());
      if (LiveSendChat(body)) g_next_content = now + 30000;
    }
  }

  if (now < g_next_list.load(std::memory_order_relaxed)) return;
  uint32_t v = 0;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    v = g_version;
  }
  std::vector<uint8_t> body{kList, uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
  if (LiveSendFriend(body)) g_next_list.store(now + 10000, std::memory_order_relaxed);
}

void LiveFriendMessage(const uint8_t* p, size_t n) {
  if (!p || !n) return;
  bool friends_changed = false;
  std::string toast_title, toast_body;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    switch (p[0]) {
      case kRList: {
        if (n < 11) return;
        const uint32_t v = Load32(p + 1);
        const uint16_t total = Load16(p + 5), first = Load16(p + 7), count = Load16(p + 9);
        if (first == 0) {
          g_parts.clear();
          g_parts_seen = 0;
          g_parts_version = v;
        }
        if (first != g_parts_seen || v != g_parts_version) return;
        size_t pos = 11;
        for (uint16_t i = 0; i < count; ++i) {
          if (pos + 13 > n) return;
          LiveRelation r;
          r.xuid = Load64(p + pos);
          r.kind = LiveRelationKind(p[pos + 8]);
          r.state = Load32(p + pos + 9);
          pos += 13;
          if (!ReadText(p, n, pos, r.gamertag) || !ReadText(p, n, pos, r.status)) return;
          r.gamertag = SanitizeGamertag(r.gamertag);
          g_parts.push_back(std::move(r));
          ++g_parts_seen;
        }
        if (g_parts_seen < total) return;
        auto friend_set = [](const std::vector<LiveRelation>& rels) {
          std::vector<uint64_t> out;
          for (const auto& r : rels) {
            if (r.kind == LiveRelationKind::kFriend) out.push_back(r.xuid);
          }
          std::sort(out.begin(), out.end());
          return out;
        };
        friends_changed = !g_active || friend_set(g_parts) != friend_set(g_relations);
        if (!g_active) {
          REXLOG_INFO("FORZA_LIVE: friends list from server: {} friends, {} requests",
                      friend_set(g_parts).size(),
                      std::count_if(g_parts.begin(), g_parts.end(), [](const LiveRelation& r) {
                        return r.kind == LiveRelationKind::kAsksUs;
                      }));
        } else if (friends_changed) {
          REXLOG_INFO("FORZA_LIVE: friends: now {}", friend_set(g_parts).size());
        }
        g_relations = std::move(g_parts);
        g_parts.clear();
        g_parts_seen = 0;
        g_version = v;
        g_active = true;
        break;
      }
      case kRSame:
        g_active = true;
        break;
      case kRResults: {
        if (n < 4 || Load16(p + 1) != g_search_request) return;
        g_search_results.clear();
        size_t pos = 4;
        for (uint8_t i = 0; i < p[3]; ++i) {
          if (pos + 10 > n) break;
          LiveSearchResult r;
          r.xuid = Load64(p + pos);
          r.online = p[pos + 8] != 0;
          pos += 10;
          if (!ReadText(p, n, pos, r.gamertag)) break;
          r.gamertag = SanitizeGamertag(r.gamertag);
          g_search_results.push_back(std::move(r));
        }
        break;
      }
      case kRNotice: {
        if (n < 10) return;
        const uint8_t event = p[1];
        size_t pos = 10;
        std::string name, text;
        if (!ReadText(p, n, pos, name) || !ReadText(p, n, pos, text)) return;
        std::string line = event == 1   ? (name + " SENT YOU A FRIEND REQUEST (HOLD L3 + R3)")
                           : event == 2 ? (name + " ACCEPTED YOUR FRIEND REQUEST")
                                        : text;
        if (!line.empty()) {
          REXLOG_INFO("FORZA_LIVE: friends: {}", line);
          toast_title = "FRIENDS";
          toast_body = std::move(line);
        }
        g_next_list.store(0, std::memory_order_relaxed);
        break;
      }
      default:
        return;
    }
  }
  if (!toast_body.empty()) LivePushHudToast(toast_title, toast_body, 6500);
  if (friends_changed) LiveRosterChanged(true);
}

void LiveChatMessage(const uint8_t* p, size_t n) {
  if (!p || !n) return;
  std::string toast_title, toast_body;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    switch (p[0]) {
      case kChatRMessage: {
        if (n < 11) return;
        LiveChatEntry line;
        line.channel = p[1];
        line.timestamp_ms = uint64_t(NowMs());
        size_t pos = 10;
        if (!ReadText(p, n, pos, line.sender) || pos + 2 > n) return;
        const size_t size = std::min<size_t>(Load16(p + pos), n - pos - 2);
        line.text.assign(reinterpret_cast<const char*>(p + pos + 2), size);
        const std::string formatted = FormatChatPreview(line);
        REXLOG_INFO("FORZA_LIVE: chat: {}", formatted);
        g_chat_log.push_back(std::move(line));
        if (g_chat_log.size() > kChatLogMax) g_chat_log.pop_front();
        ++g_unread;
        toast_title = "CHAT";
        toast_body = formatted;
        break;
      }
      case kChatRNotice: {
        if (n < 3) return;
        const std::string text(reinterpret_cast<const char*>(p + 3),
                               std::min<size_t>(Load16(p + 1), n - 3));
        REXLOG_INFO("FORZA_LIVE: chat: {}", text);
        LiveChatEntry line;
        line.channel = 0;
        line.text = text;
        line.timestamp_ms = uint64_t(NowMs());
        g_chat_log.push_back(std::move(line));
        if (g_chat_log.size() > kChatLogMax) g_chat_log.pop_front();
        toast_title = "FORZA LIVE";
        toast_body = text;
        break;
      }
      case kChatRClubTag: {
        std::string tag;
        size_t pos = 1;
        if (!ReadText(p, n, pos, tag)) return;
        if (tag != g_club_tag) {
          REXLOG_INFO("FORZA_LIVE: chat: car club {}", tag.empty() ? "none" : tag);
        }
        g_club_tag = std::move(tag);
        break;
      }
      case kChatRMuted: {
        if (n < 3) return;
        g_muted.clear();
        for (size_t i = 0, count = Load16(p + 1); i < count && 3 + 8 * i + 8 <= n; ++i) {
          g_muted.insert(Load64(p + 3 + 8 * i));
        }
        break;
      }
      default:
        return;
    }
  }
  if (!toast_body.empty()) LivePushHudToast(toast_title, toast_body, 6000);
}

}  // namespace forza
