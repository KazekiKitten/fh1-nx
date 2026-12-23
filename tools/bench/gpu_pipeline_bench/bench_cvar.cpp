// Minimal rex::cvar registry implementation (avoids CLI11 dependency in sdk-fh1nx/src/core/cvar.cpp).
#include <rex/cvar.h>

#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace rex::cvar {

namespace {
std::mutex g_mu;
}

std::vector<FlagEntry>& GetRegistry() {
  static std::vector<FlagEntry> reg;
  return reg;
}

std::optional<size_t> RegisterFlag(FlagEntry entry) {
  std::lock_guard<std::mutex> lock(g_mu);
  auto& reg = GetRegistry();
  for (size_t i = 0; i < reg.size(); ++i) {
    if (reg[i].name == entry.name) return std::nullopt;
  }
  const size_t idx = reg.size();
  reg.push_back(std::move(entry));
  return idx;
}

bool SetFlagByName(std::string_view name, std::string_view value) {
  std::lock_guard<std::mutex> lock(g_mu);
  for (auto& e : GetRegistry()) {
    if (e.name == name && e.setter) {
      return e.setter(value);
    }
  }
  return false;
}

bool SetFlagFromCommandLine(std::string_view name, std::string_view value) {
  return SetFlagByName(name, value);
}

std::string GetFlagByName(std::string_view name) {
  std::lock_guard<std::mutex> lock(g_mu);
  for (const auto& e : GetRegistry()) {
    if (e.name == name && e.getter) {
      return e.getter();
    }
  }
  return {};
}

std::vector<std::string> ListFlags() {
  std::lock_guard<std::mutex> lock(g_mu);
  std::vector<std::string> out;
  for (const auto& e : GetRegistry()) out.push_back(e.name);
  return out;
}

std::vector<std::string> ListFlagsByCategory(std::string_view category) {
  std::lock_guard<std::mutex> lock(g_mu);
  std::vector<std::string> out;
  for (const auto& e : GetRegistry()) {
    if (e.category == category) out.push_back(e.name);
  }
  return out;
}

std::vector<std::string> ListFlagsByLifecycle(Lifecycle lc) {
  std::lock_guard<std::mutex> lock(g_mu);
  std::vector<std::string> out;
  for (const auto& e : GetRegistry()) {
    if (e.lifecycle == lc) out.push_back(e.name);
  }
  return out;
}

}  // namespace rex::cvar
