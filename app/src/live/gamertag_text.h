// FH1-nx: Gamertag sanitization (Xbox 360 15-char ASCII alnum + single spaces).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace forza {

inline constexpr size_t kGamertagMax = 15;

inline std::string SanitizeGamertag(std::string_view raw) {
  std::string out;
  bool space = false;
  for (unsigned char c : raw) {
    const bool alnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    if (alnum) {
      const bool sep = space && !out.empty();
      if (out.size() + (sep ? 1 : 0) + 1 > kGamertagMax) break;
      if (sep) out += ' ';
      space = false;
      out += char(c);
    } else if (c == ' ' || c < 0x20 || c == 0x7F) {
      space = true;
    }
  }
  return out;
}

inline void StoreGamertag(uint8_t* dst, size_t capacity, std::string_view raw) {
  if (!dst || !capacity) return;
  std::memset(dst, 0, capacity);
  const std::string name = SanitizeGamertag(raw);
  std::memcpy(dst, name.data(), name.size() < capacity - 1 ? name.size() : capacity - 1);
}

}  // namespace forza
