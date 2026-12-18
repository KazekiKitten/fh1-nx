// FH1-nx: Native Nintendo Switch On-Screen Keyboard (swkbd) wrapper & UTF-8/UTF-16BE codecs.
// Used for all in-game XamShowKeyboardUI prompts (photos, designs, tunes, search, clubs)
// AND all Online Settings / Sign-In / Gamertag / Server / Chat / Friends text inputs.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace forza::kbd {

struct Options {
  std::string title;
  std::string sub_text;
  std::string guide_text;
  std::string initial_text;
  size_t max_chars = 64;  // clamped to SwkbdConfig max (500)
  bool password = false;
  bool allow_empty = false;
};

// Displays the Nintendo Switch system On-Screen Keyboard (swkbd) modally.
// Returns true if the user pressed OK (out_utf8 populated), false if canceled or unavailable.
// Thread-safe: serialized by an internal mutex so two swkbd applets can never overlap.
bool ShowSwitchKeyboard(const Options& opt, std::string& out_utf8);

// True while a keyboard applet is currently open.
bool IsKeyboardActive();

// Pure UTF-8 <-> UTF-16BE helpers (host-unit-testable without libnx/runtime).
std::string DecodeUtf16Be(const uint8_t* bytes, size_t max_units = 512);
size_t EncodeUtf16Be(const std::string& utf8, uint8_t* out_bytes, size_t capacity_units);
size_t Utf16CodeUnitCount(const std::string& utf8);
std::string ClampUtf8ToUtf16Units(const std::string& utf8, size_t max_units);

}  // namespace forza::kbd
