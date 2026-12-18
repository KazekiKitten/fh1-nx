// FH1-nx: Native Nintendo Switch On-Screen Keyboard (swkbd) wrapper & UTF-8/UTF-16BE codecs.

#include "switch_keyboard.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace forza::kbd {

namespace {
std::mutex g_swkbd_mutex;
std::atomic<bool> g_active{false};

void AppendUtf8(std::string& out, uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(char(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(char(0xC0u | (cp >> 6)));
    out.push_back(char(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(char(0xE0u | (cp >> 12)));
    out.push_back(char(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(char(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0x10FFFFu) {
    out.push_back(char(0xF0u | (cp >> 18)));
    out.push_back(char(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(char(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(char(0x80u | (cp & 0x3Fu)));
  }
}

bool NextUtf8(const std::string& s, size_t& i, uint32_t& cp) {
  if (i >= s.size()) return false;
  const uint8_t b0 = uint8_t(s[i]);
  if (b0 < 0x80u) {
    cp = b0;
    i += 1;
    return true;
  }
  if ((b0 & 0xE0u) == 0xC0u && i + 1 < s.size()) {
    const uint8_t b1 = uint8_t(s[i + 1]);
    if ((b1 & 0xC0u) == 0x80u) {
      cp = ((uint32_t(b0 & 0x1Fu) << 6) | uint32_t(b1 & 0x3Fu));
      i += 2;
      return true;
    }
  } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < s.size()) {
    const uint8_t b1 = uint8_t(s[i + 1]);
    const uint8_t b2 = uint8_t(s[i + 2]);
    if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
      cp = (uint32_t(b0 & 0x0Fu) << 12) | (uint32_t(b1 & 0x3Fu) << 6) | uint32_t(b2 & 0x3Fu);
      i += 3;
      return true;
    }
  } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < s.size()) {
    const uint8_t b1 = uint8_t(s[i + 1]);
    const uint8_t b2 = uint8_t(s[i + 2]);
    const uint8_t b3 = uint8_t(s[i + 3]);
    if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
      cp = (uint32_t(b0 & 0x07u) << 18) | (uint32_t(b1 & 0x3Fu) << 12) |
           (uint32_t(b2 & 0x3Fu) << 6) | uint32_t(b3 & 0x3Fu);
      i += 4;
      return true;
    }
  }
  cp = '?';
  i += 1;
  return true;
}

}  // namespace

std::string DecodeUtf16Be(const uint8_t* bytes, size_t max_units) {
  if (!bytes || max_units == 0) return {};
  std::string out;
  for (size_t i = 0; i < max_units; ++i) {
    const uint16_t u = uint16_t((uint16_t(bytes[2 * i]) << 8) | bytes[2 * i + 1]);
    if (u == 0) break;
    if (u >= 0xD800u && u <= 0xDBFFu && i + 1 < max_units) {
      const uint16_t lo = uint16_t((uint16_t(bytes[2 * (i + 1)]) << 8) | bytes[2 * (i + 1) + 1]);
      if (lo >= 0xDC00u && lo <= 0xDFFFu) {
        const uint32_t cp = 0x10000u + ((uint32_t(u - 0xD800u) << 10) | uint32_t(lo - 0xDC00u));
        AppendUtf8(out, cp);
        ++i;
        continue;
      }
    }
    AppendUtf8(out, u);
  }
  return out;
}

size_t Utf16CodeUnitCount(const std::string& utf8) {
  size_t units = 0;
  size_t i = 0;
  uint32_t cp = 0;
  while (NextUtf8(utf8, i, cp)) {
    units += (cp > 0xFFFFu) ? 2 : 1;
  }
  return units;
}

std::string ClampUtf8ToUtf16Units(const std::string& utf8, size_t max_units) {
  std::string out;
  size_t units = 0;
  size_t i = 0;
  uint32_t cp = 0;
  while (NextUtf8(utf8, i, cp)) {
    const size_t need = (cp > 0xFFFFu) ? 2 : 1;
    if (units + need > max_units) break;
    AppendUtf8(out, cp);
    units += need;
  }
  return out;
}

size_t EncodeUtf16Be(const std::string& utf8, uint8_t* out_bytes, size_t capacity_units) {
  if (!out_bytes || capacity_units == 0) return 0;
  const size_t max_units = capacity_units - 1;
  size_t written = 0;
  size_t i = 0;
  uint32_t cp = 0;
  auto put = [&](uint16_t u) {
    out_bytes[2 * written] = uint8_t(u >> 8);
    out_bytes[2 * written + 1] = uint8_t(u & 0xFFu);
    ++written;
  };
  while (NextUtf8(utf8, i, cp)) {
    if (cp <= 0xFFFFu) {
      if (written + 1 > max_units) break;
      put(uint16_t(cp));
    } else if (cp <= 0x10FFFFu) {
      if (written + 2 > max_units) break;
      const uint32_t v = cp - 0x10000u;
      put(uint16_t(0xD800u | (v >> 10)));
      put(uint16_t(0xDC00u | (v & 0x3FFu)));
    }
  }
  out_bytes[2 * written] = 0;
  out_bytes[2 * written + 1] = 0;
  return written;
}

bool IsKeyboardActive() { return g_active.load(std::memory_order_acquire); }

bool ShowSwitchKeyboard(const Options& opt, std::string& out_utf8) {
#if defined(__SWITCH__)
  std::lock_guard<std::mutex> lock(g_swkbd_mutex);
  g_active.store(true, std::memory_order_release);
  struct Guard {
    ~Guard() { g_active.store(false, std::memory_order_release); }
  } guard;

  SwkbdConfig kbd{};
  if (R_FAILED(swkbdCreate(&kbd, 0))) {
    return false;
  }
  if (opt.password) {
    swkbdConfigMakePresetPassword(&kbd);
  } else {
    swkbdConfigMakePresetDefault(&kbd);
  }
  swkbdConfigSetBlurBackground(&kbd, 1);
  if (!opt.title.empty()) {
    swkbdConfigSetHeaderText(&kbd, opt.title.c_str());
  }
  if (!opt.sub_text.empty()) {
    swkbdConfigSetSubText(&kbd, opt.sub_text.c_str());
  }
  if (!opt.guide_text.empty()) {
    swkbdConfigSetGuideText(&kbd, opt.guide_text.c_str());
  }
  if (!opt.initial_text.empty()) {
    swkbdConfigSetInitialText(&kbd, opt.initial_text.c_str());
  }
  const u32 max_len = u32(std::clamp<size_t>(opt.max_chars ? opt.max_chars : 64, 1, 500));
  swkbdConfigSetStringLenMax(&kbd, max_len);
  swkbdConfigSetStringLenMin(&kbd, opt.allow_empty ? 0u : 1u);

  char buf[512] = {};
  const Result rc = swkbdShow(&kbd, buf, sizeof(buf));
  swkbdClose(&kbd);
  if (R_FAILED(rc)) {
    return false;
  }
  out_utf8 = ClampUtf8ToUtf16Units(std::string(buf), opt.max_chars ? opt.max_chars : 500);
  return true;
#else
  (void)opt;
  (void)out_utf8;
  return false;
#endif
}

}  // namespace forza::kbd
