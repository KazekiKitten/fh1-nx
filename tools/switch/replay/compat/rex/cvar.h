// FH1-nx replay NRO: the part of ReXGlue's cvar API the renderer uses, without ReXGlue's runtime.
//
// The replay runs the renderer (src/renderer) on a frame dump, before the Switch build of the SDK exists (docs/plan.md,
// step 2). The macros keep ReXGlue's shapes (rex/cvar.h in sdk-pinyon): a typed storage function per flag, a
// registrar that lists it by name, and the builder calls the definitions chain (.range, .lifecycle). Values can be set
// by name (SetFlagByName), which the replay does from its command file.

#pragma once

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rex::cvar {

enum class Lifecycle { kInitOnly, kHotReload, kRequiresRestart };

struct FlagInfo {
  std::string name;
  std::string category;
  std::function<std::string()> get;
  std::function<void(std::string_view)> set;
};

using ChangeCallback = std::function<void(std::string_view name, std::string_view value)>;

inline std::map<std::string, FlagInfo, std::less<>>& Registry() {
  static std::map<std::string, FlagInfo, std::less<>> registry;
  return registry;
}

inline std::map<std::string, std::vector<ChangeCallback>, std::less<>>& Callbacks() {
  static std::map<std::string, std::vector<ChangeCallback>, std::less<>> callbacks;
  return callbacks;
}

inline const FlagInfo* GetFlagInfo(std::string_view name) {
  auto& registry = Registry();
  auto it = registry.find(name);
  return it == registry.end() ? nullptr : &it->second;
}

inline std::string GetFlagByName(std::string_view name) {
  const FlagInfo* info = GetFlagInfo(name);
  return info ? info->get() : std::string();
}

inline bool SetFlagByName(std::string_view name, std::string_view value) {
  auto& registry = Registry();
  auto it = registry.find(name);
  if (it == registry.end()) return false;
  it->second.set(value);
  auto callbacks = Callbacks().find(name);
  if (callbacks != Callbacks().end()) {
    for (auto& callback : callbacks->second) callback(name, value);
  }
  return true;
}

inline void RegisterChangeCallback(std::string_view name, ChangeCallback callback) {
  Callbacks()[std::string(name)].push_back(std::move(callback));
}

// What a definition's builder calls accept; the replay keeps no ranges or lifecycles.
struct FlagBuilder {
  FlagBuilder& range(double, double) { return *this; }
  FlagBuilder& lifecycle(Lifecycle) { return *this; }
  FlagBuilder& allowed(std::initializer_list<const char*>) { return *this; }
};

template <typename T>
inline std::string ToString(const T& value) {
  if constexpr (std::is_same_v<T, bool>) {
    return value ? "true" : "false";
  } else if constexpr (std::is_same_v<T, std::string>) {
    return value;
  } else {
    return std::to_string(value);
  }
}

template <typename T>
inline void FromString(T& value, std::string_view text) {
  const std::string s(text);
  if constexpr (std::is_same_v<T, bool>) {
    value = s == "true" || s == "1";
  } else if constexpr (std::is_same_v<T, std::string>) {
    value = s;
  } else if constexpr (std::is_floating_point_v<T>) {
    value = T(std::strtod(s.c_str(), nullptr));
  } else {
    value = T(std::strtoll(s.c_str(), nullptr, 0));
  }
}

template <typename T>
inline FlagBuilder Register(const char* name, const char* category, T& storage) {
  Registry()[name] = FlagInfo{name, category, [&storage] { return ToString(storage); },
                              [&storage](std::string_view text) { FromString(storage, text); }};
  return FlagBuilder{};
}

}  // namespace rex::cvar

#define REXCVAR_DECLARE(type, name) type& FLAGS_##name##_storage_()
#define REXCVAR_GET(name) (FLAGS_##name##_storage_())
#define REXCVAR_SET(name, value) (FLAGS_##name##_storage_() = (value))

#define REXCVAR_DEFINE_TYPED_(type, name, default_val, category)                       \
  type& FLAGS_##name##_storage_() {                                                     \
    static type storage = (default_val);                                                \
    return storage;                                                                     \
  }                                                                                     \
  [[maybe_unused]] static ::rex::cvar::FlagBuilder _cvar_reg_##name =                   \
      ::rex::cvar::Register<type>(#name, category, FLAGS_##name##_storage_())

#define REXCVAR_DEFINE_BOOL(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(bool, name, default_val, category)
#define REXCVAR_DEFINE_INT32(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(int32_t, name, default_val, category)
#define REXCVAR_DEFINE_UINT32(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(uint32_t, name, default_val, category)
#define REXCVAR_DEFINE_INT64(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(int64_t, name, default_val, category)
#define REXCVAR_DEFINE_DOUBLE(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(double, name, default_val, category)
#define REXCVAR_DEFINE_STRING(name, default_val, category, desc) \
  REXCVAR_DEFINE_TYPED_(std::string, name, std::string(default_val), category)
