// FH1-nx host test for app/src/fh1_system_language.h. Argument: app/pinyon/src/ui/settings_menu.cpp, whose LANGUAGE row
// must offer every pair.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <vector>

#include "fh1_system_language.h"

using fh1nx::GameLanguage;
using fh1nx::StartLanguage;

static int failures = 0;
#define EXPECT(c) \
  if (!(c)) std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c), ++failures

// {"RUSSIAN", 12, 88} of the menu's table.
struct MenuLanguage {
  std::string label;
  GameLanguage game;
};
static std::vector<MenuLanguage> MenuLanguages(const char* file) {
  std::ifstream in(file);
  const std::string text((std::istreambuf_iterator<char>(in)), {});
  static const std::regex row(R"re(\{"([A-Z() ]+)", (\d+), (\d+)\})re");
  std::vector<MenuLanguage> found;
  for (std::sregex_iterator it(text.begin(), text.end(), row), end; it != end; ++it)
    found.push_back({(*it)[1], {uint32_t(std::stoul((*it)[2])), uint32_t(std::stoul((*it)[3]))}});
  return found;
}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s settings_menu.cpp\n", argv[0]);
    return 2;
  }
  // Every language of libnx's SetLanguage, by the label the menu gives the game's language.
  static constexpr struct {
    const char *code, *label;
  } kExpected[] = {
      {"ja", "JAPANESE"},
      {"en-US", "ENGLISH (US)"},
      {"fr", "FRENCH"},
      {"de", "GERMAN"},
      {"it", "ITALIAN"},
      {"es", "SPANISH (SPAIN)"},
      {"zh-CN", "CHINESE (TRADITIONAL)"},
      {"ko", "KOREAN"},
      {"nl", "DUTCH"},
      {"pt", "PORTUGUESE (BRAZIL)"},
      {"ru", "RUSSIAN"},
      {"zh-TW", "CHINESE (TRADITIONAL)"},
      {"en-GB", "ENGLISH (UK)"},
      {"fr-CA", "FRENCH"},
      {"es-419", "SPANISH (MEXICO)"},
      {"zh-Hans", "CHINESE (TRADITIONAL)"},
      {"zh-Hant", "CHINESE (TRADITIONAL)"},
      {"pt-BR", "PORTUGUESE (BRAZIL)"},
  };
  EXPECT(std::size(kExpected) == std::size(fh1nx::kSystemLanguages));
  const auto menu = MenuLanguages(argv[1]);
  EXPECT(menu.size() >= 20);
  for (const auto& [code, label] : kExpected) {
    const GameLanguage game = StartLanguage(fh1nx::kEnglishUs, false, code);
    bool same = false;
    for (const auto& m : menu) same |= m.label == label && m.game == game;
    if (!same) std::fprintf(stderr, "%s: %u, %u is not the menu's %s\n", code, game.language, game.country, label);
    EXPECT(same);
  }
  // A console that did not answer, and languages the game does not have: US English.
  for (const char* code : {"", "th", "xx-YY", "PT-br", "pt-BRx", "e"})
    EXPECT(StartLanguage(fh1nx::kEnglishUs, false, code) == fh1nx::kEnglishUs);
  // The player's choice stays, English too, and a country the player left alone.
  EXPECT(StartLanguage({12, 88}, true, "pt-BR") == (GameLanguage{12, 88}));
  EXPECT(StartLanguage({12, 103}, true, "en-US") == (GameLanguage{12, 103}));
  EXPECT(StartLanguage({1, 103}, true, "de") == (GameLanguage{1, 103}));
  if (!failures) std::puts("system_language: ok");
  return failures != 0;
}
