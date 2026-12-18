// FH1-nx: Signed requests to the Forza Live server (Ed25519 FORZA-ED25519-V1).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace forza::live_auth {

enum class Status {
  kNotReady = 0,
  kConnecting,
  kProven,
  kLegacyServer,
  kXuidTaken,
  kLegacyBlocked,
};

void SetServer(const std::string& host);
bool OnWelcome(const uint8_t* tail, size_t size);
std::vector<uint8_t> HelloTail(const std::vector<uint8_t>& signed_part);
std::string RequestLines(const std::string& head, const std::string& body);
bool Ready();
Status CurrentStatus();
std::string StatusLabel();
int64_t ServerUnixTimeNow();

}  // namespace forza::live_auth
