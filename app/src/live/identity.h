// FH1-nx: Local Forza Live player identity (XUID, Gamertag, Ed25519 signing seed, friends key).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace forza {

// Directory for per-installation data (sdmc:/switch/fh1-nx on Switch).
std::filesystem::path DataDir();

// Overrides the data directory (used by host unit tests).
void SetDataDirOverride(const std::filesystem::path& dir);

// Default public Forza Live server and default UDP port (matching ForzaHorizon1-ReImagined).
inline constexpr const char* kPublicServer = "forza-reimagined.playit.plus:56677";
inline constexpr uint16_t kDefaultServerPort = 21200;

// The Forza Live server, host[:port] (empty = offline).
std::string LiveServerSpec();

// Raw comma-separated custom servers saved by the Server Browser (live_saved_servers CVAR).
std::string LiveSavedServersRaw();

// The room on the server (empty = default public room).
std::string LiveRoom();

// True when a Forza Live server is configured.
bool LiveMode();

// True when LiveMode() && live_signin CVAR is enabled.
bool LiveSignin();

// Online XUID (0009...) when in Live mode, else 0.
uint64_t IdentityXuid();

// 16-byte legacy friends key (empty outside Live mode).
std::string IdentityFriendsKey();

// 32-byte Ed25519 signing seed (empty outside Live mode).
std::string IdentitySigningSeed();

// 32-byte Ed25519 public key as 64-char lowercase hex (empty outside Live mode).
std::string IdentityPublicKeyHex();

// 16-char uppercase hex XUID (or "OFFLINE" if 0).
std::string IdentityXuidHex();

// Offline XUID override (profile_xuid), else 0.
uint64_t ProfileXuid();

// Active gamertag (15 chars max, ASCII alphanumeric + spaces).
std::string IdentityGamertag();

// Sanitizes a gamertag to Xbox Live rules (<= 15 chars, ASCII alnum + spaces, trimmed).
std::string CleanGamertag(const std::string& raw);

// Ensures live_identity.txt exists on disk (even if initially offline, e.g. when user opens Online Settings).
void EnsureIdentityLoaded();

// Updates gamertag in memory and persists to live_identity.txt. Returns false on invalid/write failure.
bool UpdateIdentityGamertag(const std::string& raw_tag, std::string& err);

// Imports an existing account key (either "XUID:SIGNING_SEED_HEX" or 64-hex signing seed,
// optionally with ":FRIENDS_KEY_HEX") entered via Switch swkbd, persists to live_identity.txt,
// and refreshes in-memory identity. Returns true on success.
bool ImportIdentityKeyString(const std::string& input, std::string& err);

// Generates a fresh XUID + Ed25519 signing seed + friends key (keeping gamertag) and saves it.
bool RegenerateIdentityKeys(std::string& err);

}  // namespace forza
