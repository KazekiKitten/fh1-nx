// FH1-nx host test for app/src/fh1_thread_entries.h. Arguments: fh1_switch_defaults.toml fh1_switch_defaults_v4.toml
//   g++ -std=c++20 -I app/src tools/tests/thread_entries_test.cpp -o /tmp/t && /tmp/t app/fh1_switch_defaults{,_v4}.toml
#include <cstdio>
#include <fstream>
#include <string>

#include "fh1_thread_entries.h"

using fh1nx::TranslateThreadEntries;

static int failures = 0;
#define EXPECT(c) \
  if (!(c)) std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c), ++failures

static std::string Priorities(const char* file) {
  std::ifstream in(file);
  for (std::string line; std::getline(in, line);)
    if (line.starts_with("switch_guest_priority_entries")) return line.substr(line.find('"'));
  return {};
}

int main(int argc, char** argv) {
  EXPECT(TranslateThreadEntries("", true) == "");
  EXPECT(TranslateThreadEntries("8255AE10:2B:mask5:pref2,82FB4AF8", true) == "825CEC88:2B:mask5:pref2,83075D18");
  EXPECT(TranslateThreadEntries(" 8255ae10:2B , 82BAF5C8,", true) == " 825CEC88:2B , 82C6DD70,");
  EXPECT(TranslateThreadEntries("0x8255AE10:2B,0X82FB4AF8,0x,0", true) == "0x825CEC88:2B,0X83075D18,0x,0");
  EXPECT(TranslateThreadEntries("12345678:2E,8255AE1,8255AE100,,x", true) == "12345678:2E,8255AE1,8255AE100,,x");
  for (const auto& e : fh1nx::kThreadEntries) {
    EXPECT(fh1nx::TranslateThreadEntry(e.tu4, true) == e.tu4);  // a list already in this program's addresses stays
    EXPECT(fh1nx::TranslateThreadEntry(e.base, false) == e.base);
    EXPECT(fh1nx::TranslateThreadEntry(fh1nx::TranslateThreadEntry(e.base, true), false) == e.base);
  }
  if (argc == 3) {  // both programs' built-in lists say the same
    const std::string base = Priorities(argv[1]), tu4 = Priorities(argv[2]);
    EXPECT(!base.empty() && base.find(',') != std::string::npos);
    std::string quoted = base;
    EXPECT("\"" + TranslateThreadEntries(quoted.substr(1), true) == tu4);
  }
  if (!failures) std::puts("thread_entries: ok");
  return failures != 0;
}
