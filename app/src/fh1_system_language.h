// FH1-nx: the console's system language as the game's language (main.cpp, FollowSystemLanguage).
//
// The game picks its texts from the Xbox 360's language and country. The pairs here are the ones the LANGUAGE row of
// the menu's PROFILE page writes (app/pinyon/src/ui/settings_menu.cpp); tools/tests/system_language_test.cpp checks it.
#pragma once

#include <cstdint>
#include <string_view>

namespace fh1nx {

struct GameLanguage {
  uint32_t language, country;  // user_language, user_country
  bool operator==(const GameLanguage&) const = default;
};
inline constexpr GameLanguage kEnglishUs{1, 103};

struct SystemLanguage {
  std::string_view code;  // the Switch's LanguageCode, https://switchbrew.org/wiki/Settings_services#LanguageCode
  GameLanguage game;
};
inline constexpr SystemLanguage kSystemLanguages[] = {
    {"en-US", kEnglishUs}, {"en-GB", {1, 35}},   {"ja", {2, 53}},       {"de", {3, 24}},       {"fr", {4, 34}},
    {"fr-CA", {4, 34}},    {"es", {5, 31}},      {"es-419", {5, 71}},   {"it", {6, 50}},       {"ko", {7, 56}},
    {"ru", {12, 88}},      {"nl", {16, 74}},
    {"pt", {9, 13}},       {"pt-BR", {9, 13}},  // the game has only Brazilian Portuguese
    {"zh-CN", {8, 101}},   {"zh-Hans", {8, 101}}, {"zh-TW", {8, 101}}, {"zh-Hant", {8, 101}},  // and traditional Chinese
};

// The language the game starts in: the player's own choice, else the console's, else (one the game does not have, or a
// console that did not answer: "") US English.
constexpr GameLanguage StartLanguage(GameLanguage current, bool chosen, std::string_view system_code) {
  if (chosen) return current;
  for (const SystemLanguage& s : kSystemLanguages) {
    if (s.code == system_code) return s.game;
  }
  return kEnglishUs;
}

}  // namespace fh1nx
