// FH1-nx: Signed requests to the Forza Live server (Ed25519 FORZA-ED25519-V1).

#include "live_auth.h"

#include "../fh1_tu4_addresses.h"
#include "identity.h"
#include "live_signing.h"
#include "lsp_request_header.h"
#include "platform_socket.h"

#include <rex/logging.h>

#include <ctime>
#include <mutex>

#ifndef FORZA_BUILD_ID
#define FORZA_BUILD_ID "fh1-nx"
#endif
#ifndef FORZA_TITLE_UPDATE
#if FH1_IS_TITLE_UPDATE_V4
#define FORZA_TITLE_UPDATE 4
#else
#define FORZA_TITLE_UPDATE 0
#endif
#endif

namespace forza::live_auth {

namespace ls = forza::live_signing;

namespace {

std::mutex g_mutex;
struct State {
  bool ready = false;
  std::string name;
  bool main = false;
  ls::SigningKey key;
  std::string friends_key;
  std::string old_key;
  bool welcomed = false;
  bool signed_server = false;
  ls::WelcomeAuth last;
  int64_t offset = 0;
  std::string answered;
  std::string hurried;
  std::string upgraded;
  bool told_old = false, told_taken = false, told_legacy = false;
  Status status = Status::kNotReady;
} st;

int64_t NowLocked() { return int64_t(std::time(nullptr)) + st.offset; }

}  // namespace

void SetServer(const std::string& host) {
  const std::string friends_key = forza::IdentityFriendsKey();
  const std::string seed = forza::IdentitySigningSeed();
  std::lock_guard<std::mutex> lock(g_mutex);
  st = State{};
  if (friends_key.size() != 16 || seed.size() != 32) return;
  st.name = ls::ServerName(host);
  if (st.name.empty() || st.name.size() > ls::kMaxName) {
    REXLOG_WARN("FORZA_LIVE: server name {} cannot be signed for: requests go unsigned", host);
    return;
  }
  st.main = ls::IsMain(st.name);
  st.key = ls::SigningKey::FromSeed(seed);
  st.friends_key = friends_key;
  st.old_key = ls::OldServerKey(friends_key, st.name);
  st.ready = true;
  st.status = Status::kConnecting;
  REXLOG_INFO("FORZA_LIVE: requests to {} are signed (public key {})", st.name,
              ls::Hex(st.key.Public()).substr(0, 16));
}

bool Ready() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return st.ready;
}

Status CurrentStatus() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return st.status;
}

std::string StatusLabel() {
  switch (CurrentStatus()) {
    case Status::kProven:
      return "SIGNED IN (ED25519)";
    case Status::kLegacyServer:
      return "CONNECTED (LEGACY SERVER)";
    case Status::kConnecting:
      return "CONNECTING...";
    case Status::kXuidTaken:
      return "XUID BOUND TO ANOTHER KEY";
    case Status::kLegacyBlocked:
      return "LEGACY KEY BLOCKED";
    case Status::kNotReady:
    default:
      return "OFFLINE";
  }
}

int64_t ServerUnixTimeNow() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return NowLocked();
}

bool OnWelcome(const uint8_t* tail, size_t size) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!st.ready) return false;
  const bool first = !st.welcomed;
  st.welcomed = true;
  ls::WelcomeAuth w;
  if (!ls::ParseWelcomeAuth(tail, size, w)) {
    st.signed_server = false;
    st.status = Status::kLegacyServer;
    if (!st.told_old) {
      st.told_old = true;
      REXLOG_INFO("FORZA_LIVE: {} does not use signed requests", st.name);
    }
    return first && !st.main;
  }
  st.signed_server = true;
  st.offset = w.server_time - int64_t(std::time(nullptr));
  st.last = w;
  if (w.flags & ls::kProven) {
    st.status = Status::kProven;
    return false;
  }
  const bool refused = (w.flags & ls::kChecked) && st.answered == w.challenge;
  if (refused && (w.flags & ls::kBound)) {
    st.status = Status::kXuidTaken;
    if (!st.told_taken) {
      st.told_taken = true;
      REXLOG_WARN("FORZA_LIVE: {} has this XUID linked to another signing key", st.name);
    }
  }
  if (refused && (w.flags & ls::kLegacy) && !st.main) {
    st.status = Status::kLegacyBlocked;
    if (!st.told_legacy) {
      st.told_legacy = true;
      REXLOG_WARN("FORZA_LIVE: {} keeps this XUID under an older friends key", st.name);
    }
  }
  if (st.answered != w.challenge && st.hurried != w.challenge) {
    st.hurried = w.challenge;
    return true;
  }
  return false;
}

std::vector<uint8_t> HelloTail(const std::vector<uint8_t>& signed_part) {
  std::lock_guard<std::mutex> lock(g_mutex);
  std::string data;
  if (st.ready && st.welcomed && st.signed_server) {
    const bool upgrade = st.main && (st.last.flags & ls::kLegacy) && st.upgraded != st.last.challenge;
    data = ls::HelloBlock(st.key, st.name, forza::IdentityXuid(), NowLocked(), st.last.challenge,
                          std::string(signed_part.begin(), signed_part.end()),
                          upgrade ? &st.friends_key : nullptr);
    st.answered = st.last.challenge;
    if (upgrade) {
      st.upgraded = st.last.challenge;
      REXLOG_INFO("FORZA_LIVE: upgrading legacy binding on {} to Ed25519 public key", st.name);
    }
  } else if (st.ready && st.welcomed && !st.main) {
    data = st.old_key;
  }
  std::vector<uint8_t> out;
  out.push_back(uint8_t(data.size()));
  out.insert(out.end(), data.begin(), data.end());
  return out;
}

std::string RequestLines(const std::string& head, const std::string& body) {
  std::string lines = LspRequestHeader::BuildLine(head, FORZA_BUILD_ID, FORZA_TITLE_UPDATE);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!st.ready || LspRequestHeader::Has(head, "x-forza-auth")) return lines;
  lines += ls::AuthHeaderLine(st.key, st.name, forza::IdentityXuid(), NowLocked(),
                              ls::Hex(sock::RandomBytes(16)), head, body);
  if (st.welcomed && !st.signed_server && !st.main) {
    lines += "X-Friends-Key: " + ls::Hex(st.old_key, true) + "\r\n";
  }
  return lines;
}

}  // namespace forza::live_auth
