// FH1-nx: Unified Forza Live subsystem interface (Phases 1-4).
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "social_presence.h"

namespace forza {

// --- Core network / server state ---
bool NetworkOn();
bool LiveConnected();
int32_t LiveServerPingMs();  // lock-free relaxed atomic: live server UDP RTT in ms, or -1 if offline/disconnected
bool LiveServerHttp(uint32_t& ip, uint16_t& port);
std::string LiveConnectionSummary();
void LiveReconnectNow();
void LiveNoteObservedSignin(bool live_signin);
void LiveNotifySigninChanged(bool force = false);
void LiveShutdown();
void LiveResumed(double seconds);

// --- Roster & presence ---
struct LiveFriend {
  uint32_t id = 0;
  uint64_t xuid = 0;
  std::string gamertag;
  uint32_t state = 0;
  uint8_t session[0x3C] = {};
  std::string status;
  std::vector<uint8_t> extra;
};

std::vector<LiveFriend> LiveRoster();
void LiveSetPresence(uint32_t state, const uint8_t* session_info, const std::string& status,
                     const std::vector<uint8_t>& extra = {});
void LiveSelfXnAddr(uint8_t* xnaddr);
bool LiveLocalActivity(uint32_t& presence, uint32_t& region);
void LiveRosterChanged(bool membership_changed);

// --- Invites ---
struct LiveInvite {
  uint64_t inviter_xuid = 0;
  std::string inviter;
  uint8_t session[0x3C] = {};
};

void LiveSendInvite(uint64_t xuid, const uint8_t* session_info);
bool LiveTakeInvite(LiveInvite& out);
bool LoaderTakeBootInvite(uint8_t* out);
void LiveInviteReceived(const LiveInvite& invite);
void LiveOpenInvitePicker(const uint8_t* session_info, const char* from);
std::vector<LiveInvite> LivePendingInvites();
bool LiveAcceptPendingInvite(size_t index);
void LiveDeclinePendingInvite(size_t index);
bool LiveInviteBusy();

// --- Matchmaking, World Events, Challenges, Stats ---
bool LiveSendMatch(bool search, const std::vector<uint8_t>& body);
void LiveMatchResults(const uint8_t* body, size_t size);
uint32_t LiveMatchPlaylist();
inline bool LiveIsWorldPlaylist(uint32_t playlist) { return playlist == 3 || playlist == 20; }
void LiveMatchTick();
void LiveWorldEvent(const uint8_t* body, size_t size);
void LiveSendChallenge(const std::vector<uint8_t>& body);
void LiveChallenge(const uint8_t* body, size_t size);
void LiveSendStats(const std::vector<uint8_t>& body);
void LiveStatsRows(const uint8_t* body, size_t size);
int OnlineGameIsHost();

// --- Friends, Chat & Clubs ---
enum class LiveRelationKind : uint8_t { kFriend = 1, kAsksUs = 2, kWeAsked = 3, kBlocked = 4 };
struct LiveRelation {
  uint64_t xuid = 0;
  std::string gamertag;
  LiveRelationKind kind = LiveRelationKind::kFriend;
  uint32_t state = 0;
  std::string status;
};

bool LiveFriendsActive();
std::vector<LiveRelation> LiveRelations();
std::vector<LiveFriend> LiveFriendsList();
bool LiveIsFriend(uint64_t xuid);
bool LiveIsBlocked(uint64_t xuid);
bool LiveSendFriend(const std::vector<uint8_t>& body);
void LiveFriendMessage(const uint8_t* body, size_t size);
void LiveFriendsTick();
void LiveOnlineNotice(const std::string& text);

// Social actions invoked by HostUi Social screens
bool LiveAddFriendByGamertag(const std::string& gamertag);
bool LiveAddFriendByXuid(uint64_t xuid, const std::string& gamertag);
bool LiveAcceptFriend(uint64_t xuid);
bool LiveDeclineOrRemoveFriend(uint64_t xuid);
bool LiveBlockPlayer(uint64_t xuid, const std::string& gamertag = {});
bool LiveUnblockPlayer(uint64_t xuid);
bool LiveIsMuted(uint64_t xuid);
bool LiveSetMuted(uint64_t xuid, bool mute);
std::string LiveClubTag();

struct LiveSearchResult {
  uint64_t xuid = 0;
  std::string gamertag;
  bool online = false;
};
void LiveSearchPlayers(const std::string& query);
std::vector<LiveSearchResult> LiveSearchResults();

struct LiveChatEntry {
  uint8_t channel = 0;  // 1=Session, 2=World, 3=Direct, 4=Club, 0=Notice
  std::string sender;
  std::string target;   // recipient gamertag for outgoing direct messages
  std::string text;
  bool mine = false;
  uint64_t timestamp_ms = 0;
};

struct LiveChatPreview {
  size_t unread = 0;
  std::string latest;
};

bool LiveSendChat(const std::vector<uint8_t>& body);
void LiveChatSay(uint8_t channel, const std::string& text);
bool LiveChatDirect(uint64_t target_xuid, const std::string& target_name, const std::string& text);
bool LiveChatCommand(const std::string& text);
void LiveChatMessage(const uint8_t* body, size_t size);
std::vector<LiveChatEntry> LiveChatHistory(uint8_t channel_filter = 0);
LiveChatPreview LiveGetChatPreview();
void LiveMarkChatRead();

// --- Sessions & content manifest ---
std::vector<uint64_t> LiveSessionIds();
void SetInstalledDlcOffers(const std::set<uint32_t>& offers);
void NoteLoadedMod(const std::string& name, bool changes_cars);
std::string CurrentContentManifest();

struct LiveSessionView {
  uint64_t id = 0;
  uint32_t flags = 0;
  bool hosted = false;
  uint32_t players = 0, capacity = 0;
  std::array<uint8_t, 0x3C> info{};
  std::vector<uint64_t> members;
  social_presence::Car local_car;
};
std::optional<LiveSessionView> LiveCurrentSession();
void LiveSetCarDetails(const social_presence::Car& car);
bool LiveRequestJoin(uint64_t xuid);
bool LiveInvitePickerSession(std::array<uint8_t, 0x3C>& out);

// --- Pad hooks (called by live_input_nx.cpp on Player 1's XamInputGetState) ---
uint16_t LiveInvitePad(uint16_t buttons, int left_y, bool& block_all);
uint16_t WorldChallengePad(uint16_t buttons);
void CoopMapEventPad(uint16_t buttons);
uint16_t CustomRacePad(uint16_t buttons);

// --- Native HostUi Social opener (wired by MenuFh1) ---
enum class LiveFriendsPage { Friends, Requests, AddFriend, Blocked, Chat, Clubs, Invites };
void SetOpenFriendsHandler(std::function<void(LiveFriendsPage)> handler);
void LiveOpenFriendsPage(LiveFriendsPage page);

// --- Native Forza Horizon Presenter HUD Toast & Challenge banner (fh1_fps_overlay) ---
struct LiveHudChallenge {
  bool active = false;
  std::string title;
  std::string progress;
  std::string timer;
};
void LiveSetHudChallenge(const LiveHudChallenge& ch);
LiveHudChallenge LiveGetHudChallenge();
void LivePushHudToast(const std::string& title, const std::string& body, uint32_t duration_ms = 6000);
void LiveClearHudToast();
bool LiveHasHudToast();          // lock-free relaxed atomic fast path for fh1_fps_overlay
uint32_t LiveHudToastRevision(); // lock-free counter bumped on every push/clear
bool LivePeekHudToast(std::string& title, std::string& body);

}  // namespace forza
