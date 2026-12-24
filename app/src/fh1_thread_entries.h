// FH1-nx: guest thread entry points in the settings (switch_guest_priority_entries and the like).
//
// The base game and Title Update 4 share one fh1nx.toml, and the same thread starts at another address in each. A list
// written for one matched no thread in the other: every thread then ran at the default priority (the 2026-12-24 TU4
// sessions). Each program translates the other's addresses at startup. Both directions, because the settings menu
// writes the translated list back to the shared file.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace fh1nx {

struct ThreadEntry {
  uint32_t base, tu4;
};
inline constexpr ThreadEntry kThreadEntries[] = {
    {0x8255AE10, 0x825CEC88},  // main
    {0x825A6320, 0x8261E318},  // render
    {0x82BAF5C8, 0x82C6DD70},  // CAudioThread
    {0x82FB4AF8, 0x83075D18},  // FMOD mixer
    {0x82C0C8C8, 0x82CCC368},  // physics workers
    {0x82DCA9E8, 0x82E8CA08},  // scene cull hand-out
    {0x82DBB740, 0x82E7D408},  // scene cull workers
    {0x82589AE8, 0x826000A0},  // animation / render jobs
    {0x82E4B478, 0x82F0CF00},  // world streamer
    {0x82E4B3A0, 0x82F0CE28},  // streamer I/O
    {0x82E217A0, 0x82EE37A0},
};

inline uint32_t TranslateThreadEntry(uint32_t entry, bool to_tu4) {
  for (const ThreadEntry& e : kThreadEntries) {
    if (entry == (to_tu4 ? e.base : e.tu4)) return to_tu4 ? e.tu4 : e.base;
  }
  return entry;
}

// "8255AE10:2B:mask5,82FB4AF8" with each item's address translated; everything else stays as written.
inline std::string TranslateThreadEntries(std::string_view list, bool to_tu4) {
  std::string out(list);
  for (size_t at = 0; at < out.size(); at = out.find(',', at), at += at != std::string::npos) {
    at = out.find_first_not_of(" \t", at);
    if (at == std::string::npos) break;
    if (out[at] == '0' && at + 1 < out.size() && (out[at + 1] | 0x20) == 'x') at += 2;  // the SDK reads these too
    const size_t end = out.find_first_not_of("0123456789abcdefABCDEF", at);
    if ((end == std::string::npos ? out.size() : end) - at != 8) continue;
    const auto entry = uint32_t(std::stoul(out.substr(at, 8), nullptr, 16));
    if (const uint32_t other = TranslateThreadEntry(entry, to_tu4); other != entry) {
      char text[9];
      std::snprintf(text, sizeof text, "%08X", other);
      out.replace(at, 8, text);
    }
  }
  return out;
}

}  // namespace fh1nx
