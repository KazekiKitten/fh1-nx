// FH1-nx: Local Forza Live player identity (see identity.h).

#include "identity.h"

#include "../fh1_tu4_addresses.h"
#include "identity_file.h"
#include "live_signing.h"
#include "platform_socket.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>

REXCVAR_DEFINE_STRING(
    live_server, "forza-reimagined.playit.plus:56677", "Network/Forza Live",
    "Forza Live server, host[:port] (default port 21200; public: forza-reimagined.playit.plus:56677). Empty: offline");
REXCVAR_DEFINE_BOOL(live_signin, true, "Network/Forza Live",
                    "Sign in to Xbox LIVE through the Forza Live server (Horizon World, Leaderboards, Rivals, Storefront, Friends)");
REXCVAR_DEFINE_STRING(live_saved_servers, "", "Network/Forza Live",
                      "Comma-separated custom Forza Live server addresses saved by the Server Browser");
REXCVAR_DEFINE_STRING(live_room, "", "Network/Forza Live",
                      "Optional private room name on the Forza Live server (empty = public room)");
REXCVAR_DEFINE_STRING(gamertag, "", "Network/Forza Live",
                      "Your gamertag (15 characters max). Empty: uses live_identity.txt");
REXCVAR_DEFINE_STRING(profile_xuid, "", "Profile",
                      "Optional offline profile XUID (16 hex digits) for saves imported from Xenia");

namespace forza {

namespace {

std::mutex g_id_mutex;
std::filesystem::path g_data_dir_override;
bool g_loaded = false;

struct IdentityData {
  uint64_t xuid = 0;
  std::string gamertag;
  std::string friends_key;   // 16 raw bytes
  std::string signing_seed;  // 32 raw bytes
};
IdentityData g_id;

std::string EnvOr(const char* name, const std::string& setting) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : setting;
}

bool IsHex(const std::string& s) {
  for (char c : s) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

std::string Trim(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(0, 1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
  return s;
}

std::string HexToBytes(const std::string& hex) {
  std::string out;
  out.reserve(hex.size() / 2);
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    const int v = std::stoi(hex.substr(i, 2), nullptr, 16);
    out.push_back(char(v));
  }
  return out;
}

bool SaveLocked(std::string& err) {
  const std::filesystem::path path = DataDir() / "live_identity.txt";
  char xuid_hex[17] = {};
  std::snprintf(xuid_hex, sizeof(xuid_hex), "%016llX", static_cast<unsigned long long>(g_id.xuid));
  const std::string key_hex = live_signing::Hex(g_id.friends_key, true);
  const std::string seed_hex = live_signing::Hex(g_id.signing_seed, true);

  std::ostringstream out;
  out << "# Forza Live identity for FH1-nx (Nintendo Switch)\n"
      << "# Keep friends_key and signing_seed private. Copy this file to transfer your\n"
      << "# online profile, friends list, clubs, and leaderboard identity between devices.\n"
      << "xuid=" << xuid_hex << "\n"
      << "gamertag=" << g_id.gamertag << "\n"
      << "friends_key=" << key_hex << "\n"
      << "signing_seed=" << seed_hex << "\n";
  if (!identity_file::WriteChecked(path, out.str(), err)) {
    REXLOG_WARN("FORZA_LIVE: could not save {}: {}", path.string(), err);
    return false;
  }
  return true;
}

void LoadLocked() {
  if (g_loaded) return;
  g_loaded = true;
  IdentityData id;
  const std::filesystem::path path = DataDir() / "live_identity.txt";
  if (std::ifstream in(path); in) {
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      const auto eq = line.find('=');
      if (eq == std::string::npos) continue;
      const std::string key = Trim(line.substr(0, eq));
      const std::string value = Trim(line.substr(eq + 1));
      if (key == "xuid" && !value.empty() && IsHex(value)) {
        id.xuid = std::strtoull(value.c_str(), nullptr, 16);
      } else if (key == "gamertag") {
        id.gamertag = CleanGamertag(value);
      } else if (key == "friends_key" && value.size() == 32 && IsHex(value)) {
        id.friends_key = HexToBytes(value);
      } else if (key == "signing_seed" && value.size() == 64 && IsHex(value)) {
        id.signing_seed = HexToBytes(value);
      }
    }
  }

  bool changed = false;
  if ((id.xuid >> 48) != 0x0009u) {
    id.xuid = 0x0009000000000000ull | (sock::RandomU64() & 0x0000FFFFFFFFFFFFull);
    changed = true;
  }
  if (id.friends_key.size() != 16) {
    id.friends_key = sock::RandomBytes(16);
    changed = true;
  }
  if (id.signing_seed.size() != 32) {
    id.signing_seed = sock::RandomBytes(32);
    changed = true;
  }
  if (id.gamertag.empty()) {
    const uint64_t suffix = 1000u + (sock::RandomU64() % 9000u);
    id.gamertag = "Driver" + std::to_string(suffix);
    changed = true;
  }
  g_id = std::move(id);
  if (changed) {
    std::string err;
    if (SaveLocked(err)) {
      REXLOG_INFO("FORZA_LIVE: created identity {} ({})", g_id.gamertag, path.string());
    }
  }
}

}  // namespace

std::string CleanGamertag(const std::string& raw) {
  std::string out;
  for (char c : raw) {
    if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ') out += c;
    if (out.size() == 15) break;
  }
  while (!out.empty() && out.front() == ' ') out.erase(0, 1);
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

void SetDataDirOverride(const std::filesystem::path& dir) {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  g_data_dir_override = dir;
  g_loaded = false;
  g_id = IdentityData{};
}

std::filesystem::path DataDir() {
  if (!g_data_dir_override.empty()) return g_data_dir_override;
#if defined(__SWITCH__)
  const auto exe = rex::filesystem::GetExecutableFolder();
  if (!exe.empty()) return exe;
#endif
  return rex::filesystem::GetUserFolder() / "forza" / "4D5309C9";
}

std::string LiveServerSpec() { return Trim(EnvOr("FORZA_SERVER", REXCVAR_GET(live_server))); }

std::string LiveSavedServersRaw() { return Trim(REXCVAR_GET(live_saved_servers)); }

std::string LiveRoom() {
  std::string room = Trim(EnvOr("FORZA_ROOM", REXCVAR_GET(live_room)));
  if (room.size() > 32) room.resize(32);
#if FH1_IS_TITLE_UPDATE_V4
  // Title Update 4 and base disc clients cannot join each other's sessions,
  // so TU4 builds join the "#TU4" room just like ForzaHorizon1-ReImagined.
  room += "#TU4";
#endif
  return room;
}

bool LiveMode() { return !LiveServerSpec().empty(); }

bool LiveSignin() {
  const char* v = std::getenv("FORZA_LIVE_SIGNIN");
  const bool want = v ? (*v && *v != '0') : REXCVAR_GET(live_signin);
  return LiveMode() && want;
}

void EnsureIdentityLoaded() {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  LoadLocked();
}

uint64_t IdentityXuid() {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  if (!LiveMode() && !g_loaded) return 0;
  LoadLocked();
  return g_id.xuid;
}

std::string IdentityFriendsKey() {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  if (!LiveMode() && !g_loaded) return {};
  LoadLocked();
  return g_id.friends_key;
}

std::string IdentitySigningSeed() {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  if (!LiveMode() && !g_loaded) return {};
  LoadLocked();
  return g_id.signing_seed;
}

std::string IdentityPublicKeyHex() {
  const std::string seed = IdentitySigningSeed();
  if (seed.size() != 32) return {};
  const auto key = live_signing::SigningKey::FromSeed(seed);
  return live_signing::Hex(key.Public());
}

std::string IdentityXuidHex() {
  const uint64_t x = IdentityXuid();
  if (!x) return "OFFLINE";
  char buf[17] = {};
  std::snprintf(buf, sizeof(buf), "%016llX", static_cast<unsigned long long>(x));
  return buf;
}

uint64_t ProfileXuid() {
  const std::string v = Trim(EnvOr("FORZA_XUID", REXCVAR_GET(profile_xuid)));
  return v.empty() ? 0 : std::strtoull(v.c_str(), nullptr, 16);
}

std::string IdentityGamertag() {
  const std::string override_tag = CleanGamertag(EnvOr("FORZA_GAMERTAG", REXCVAR_GET(gamertag)));
  if (!override_tag.empty()) return override_tag;
  std::lock_guard<std::mutex> lock(g_id_mutex);
  if (!LiveMode() && !g_loaded) return {};
  LoadLocked();
  return g_id.gamertag;
}

bool UpdateIdentityGamertag(const std::string& raw_tag, std::string& err) {
  const std::string clean = CleanGamertag(raw_tag);
  if (clean.size() < 3) {
    err = "Gamertag must be 3 to 15 letters/numbers";
    return false;
  }
  std::lock_guard<std::mutex> lock(g_id_mutex);
  LoadLocked();
  g_id.gamertag = clean;
  return SaveLocked(err);
}

bool ImportIdentityKeyString(const std::string& input, std::string& err) {
  // Accepts:
  //   1) 64-hex signing_seed
  //   2) 16-hex XUID + ":" + 64-hex signing_seed
  //   3) 16-hex XUID + ":" + 64-hex signing_seed + ":" + 32-hex friends_key
  const std::string s = Trim(input);
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= s.size()) {
    const size_t colon = s.find(':', start);
    if (colon == std::string::npos) {
      parts.push_back(Trim(s.substr(start)));
      break;
    }
    parts.push_back(Trim(s.substr(start, colon - start)));
    start = colon + 1;
  }

  std::lock_guard<std::mutex> lock(g_id_mutex);
  LoadLocked();

  if (parts.size() == 1) {
    if (parts[0].size() != 64 || !IsHex(parts[0])) {
      err = "Expected 64-hex signing seed or XUID:SEED[:FRIENDS_KEY]";
      return false;
    }
    g_id.signing_seed = HexToBytes(parts[0]);
  } else if (parts.size() == 2 || parts.size() == 3) {
    if (parts[0].size() != 16 || !IsHex(parts[0])) {
      err = "XUID must be 16 hex digits (starting with 0009)";
      return false;
    }
    const uint64_t xuid = std::strtoull(parts[0].c_str(), nullptr, 16);
    if ((xuid >> 48) != 0x0009u) {
      err = "Online XUID must start with 0009";
      return false;
    }
    if (parts[1].size() != 64 || !IsHex(parts[1])) {
      err = "Signing seed must be 64 hex digits";
      return false;
    }
    if (parts.size() == 3 && (parts[2].size() != 32 || !IsHex(parts[2]))) {
      err = "Friends key must be 32 hex digits";
      return false;
    }
    g_id.xuid = xuid;
    g_id.signing_seed = HexToBytes(parts[1]);
    if (parts.size() == 3) {
      g_id.friends_key = HexToBytes(parts[2]);
    }
  } else {
    err = "Invalid key format";
    return false;
  }
  return SaveLocked(err);
}

bool RegenerateIdentityKeys(std::string& err) {
  std::lock_guard<std::mutex> lock(g_id_mutex);
  LoadLocked();
  g_id.xuid = 0x0009000000000000ull | (sock::RandomU64() & 0x0000FFFFFFFFFFFFull);
  g_id.friends_key = sock::RandomBytes(16);
  g_id.signing_seed = sock::RandomBytes(32);
  return SaveLocked(err);
}

}  // namespace forza
