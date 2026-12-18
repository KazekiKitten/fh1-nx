// FH1-nx: Forza Live server sign-in timing, error text, and log throttling.
#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace forza::live_signin {

using Clock = std::chrono::steady_clock;

constexpr auto kWelcomeFresh = std::chrono::seconds(12);
constexpr auto kResignGrace = std::chrono::seconds(5);
constexpr int kLinesPerCode = 10;

inline bool MaySendSignedIn(uint32_t player_id, bool held, Clock::time_point welcomed,
                            Clock::time_point now) {
  return player_id && !held && welcomed != Clock::time_point{} && now >= welcomed &&
         now - welcomed <= kWelcomeFresh;
}

class Resign {
 public:
  void Asked(Clock::time_point now) {
    if (since_ == Clock::time_point{}) since_ = now;
  }
  void Welcomed() {
    since_ = {};
    warned_ = false;
  }
  bool ShouldWarn(Clock::time_point now) {
    if (since_ == Clock::time_point{} || warned_ || now - since_ < kResignGrace) return false;
    warned_ = true;
    return true;
  }
  bool Pending() const { return since_ != Clock::time_point{}; }

 private:
  Clock::time_point since_{};
  bool warned_ = false;
};

class ErrorLog {
 public:
  bool Take(uint8_t code, bool& last) {
    int& n = counts_[code];
    last = n == kLinesPerCode - 1;
    if (n >= kLinesPerCode) return false;
    ++n;
    return true;
  }

 private:
  int counts_[256] = {};
};

inline bool IsRefusal(uint8_t code) { return code >= 2 && code <= 5; }

inline std::string ErrorText(uint8_t code, const std::string& server, const std::string& detail) {
  const std::string pick = "pick another server in Settings > Online";
  switch (code) {
    case 1:
      return server + " asked this game to sign in again (it restarted, or dropped this game "
                      "after a pause or 30 s without contact); signing in again";
    case 2:
      return server + " refused this game: protocol mismatch (" + detail + "). Update FH1-nx, or " +
             pick;
    case 3:
      return server + " refused this game: server is full (" + detail + "). Try again later, or " +
             pick;
    case 4:
      return server + " refused this game: this player was kicked or banned (" + detail +
             "). Online stays off on this server, or " + pick;
    case 5:
      return server + " refused this game: unsupported event-unlock requirement (" + detail + "). " +
             pick;
    case 6:
      return server + " asked this game to slow down: rate limited (" + detail +
             "); retrying shortly";
    default:
      return server + " sent error " + std::to_string(code) + ": " + detail;
  }
}

inline std::string NoticeText(uint8_t code) {
  switch (code) {
    case 2:
      return "Protocol version mismatch with server. Update FH1-nx or change server in Settings > Online.";
    case 3:
      return "Server is full. Try again later or change server in Settings > Online.";
    case 4:
      return "This account was kicked or banned on this server. Change server in Settings > Online.";
    case 5:
      return "Server requires unsupported features. Change server in Settings > Online.";
    default:
      return {};
  }
}

}  // namespace forza::live_signin
