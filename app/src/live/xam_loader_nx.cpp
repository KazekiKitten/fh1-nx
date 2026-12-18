// FH1-nx: Title self-relaunch (XamLoaderLaunchTitle) for Nintendo Switch via libnx envSetNextLoad.
// Accepting an invite while driving in Free Roam asks XamLoaderLaunchTitle to soft-reboot into the
// invited session with X_INVITE_INFO as launch data. Also clears soft-reboot byte +39 in sub_823ED888
// (Base disc) so Single Player continues to load cleanly after leaving a party.

#include "../fh1_tu4_addresses.h"
#include "guest_memory_nx.h"
#include "identity.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#if defined(__SWITCH__)
#include <switch.h>
#endif

using forza::GuestFunc;
using forza::GuestPtr;

REXCVAR_DEFINE_BOOL(title_relaunch, true, "Network/Forza Live",
                    "When the game restarts itself (accepting an invite in free roam), "
                    "relaunch the Switch NRO instead of closing");

REXCVAR_DEFINE_BOOL(skip_startup_movies, false, "Gameplay",
                    "Skip the startup movies by booting as a soft reboot");

namespace {

constexpr uint32_t kErrorNotFound = 0x490;
constexpr uint32_t kErrorInvalidParameter = 0x57;
constexpr uint32_t kLaunchMagic = 0x46483152u;  // "FH1R"
constexpr int64_t kMaxLaunchAgeSec = 120;       // ignore stale relaunch files older than 2 min

std::mutex g_mutex;
std::vector<uint8_t> g_set_data;
bool g_boot_loaded = false;
bool g_boot_present = false;
std::vector<uint8_t> g_boot_data;
bool g_invite_taken = false;

std::filesystem::path LaunchDataFile() { return forza::DataDir() / "relaunch_launch_data.bin"; }

int64_t EpochSecondsNow() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

void LoadBootDataLocked() {
  if (g_boot_loaded) return;
  g_boot_loaded = true;

  const auto path = LaunchDataFile();
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> raw;
    if (in) {
      raw.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    in.close();
    std::filesystem::remove(path, ec);

    if (raw.size() >= 12) {
      uint32_t magic = 0;
      int64_t written_at = 0;
      std::memcpy(&magic, raw.data(), 4);
      std::memcpy(&written_at, raw.data() + 4, 8);
      const int64_t age = EpochSecondsNow() - written_at;
      if (magic == kLaunchMagic && age >= -60 && age <= kMaxLaunchAgeSec) {
        g_boot_data.assign(raw.begin() + 12, raw.end());
        g_boot_present = !g_boot_data.empty();
        REXLOG_INFO("FORZA_LOADER: relaunched with {} bytes of launch data (age {} s)",
                    g_boot_data.size(), age);
        return;
      }
      REXLOG_WARN("FORZA_LOADER: discarding stale relaunch launch data (magic {:08X}, age {} s)",
                  magic, age);
    }
  }

  if (REXCVAR_GET(skip_startup_movies)) {
    static const char kSoftReboot[] = "softreboot";
    g_boot_data.assign(kSoftReboot, kSoftReboot + sizeof(kSoftReboot));
    g_boot_present = true;
    REXLOG_INFO("FORZA_LOADER: skip_startup_movies: booting as a soft reboot");
  }
}

std::string Hex(const std::vector<uint8_t>& data, size_t max) {
  static const char digits[] = "0123456789ABCDEF";
  std::string s;
  for (size_t i = 0; i < data.size() && i < max; ++i) {
    s += digits[data[i] >> 4];
    s += digits[data[i] & 15];
  }
  return s;
}

bool WriteLaunchData(const std::vector<uint8_t>& payload) {
  std::error_code ec;
  std::filesystem::create_directories(forza::DataDir(), ec);
  std::ofstream out(LaunchDataFile(), std::ios::binary | std::ios::trunc);
  if (!out) return false;
  const uint32_t magic = kLaunchMagic;
  const int64_t now = EpochSecondsNow();
  out.write(reinterpret_cast<const char*>(&magic), 4);
  out.write(reinterpret_cast<const char*>(&now), 8);
  if (!payload.empty()) {
    out.write(reinterpret_cast<const char*>(payload.data()), std::streamsize(payload.size()));
  }
  out.flush();
  return bool(out);
}

void RelaunchSwitch() {
  forza::LiveShutdown();
  rex::FlushLogging();
#if defined(__SWITCH__)
  const std::string nro = (forza::DataDir() / "fh1nx.nro").string();
  const std::string arg = "\"" + nro + "\"";
  if (envHasNextLoad()) {
    const Result rc = envSetNextLoad(nro.c_str(), arg.c_str());
    if (R_SUCCEEDED(rc)) {
      REXLOG_INFO("FORZA_LOADER: envSetNextLoad('{}') succeeded; exiting to relaunch", nro);
      rex::FlushLogging();
      std::exit(0);
    }
    REXLOG_ERROR("FORZA_LOADER: envSetNextLoad('{}') failed: 0x{:X}", nro, rc);
  } else {
    REXLOG_WARN("FORZA_LOADER: hbmenu next-load chain unavailable (applet/NSP mode?)");
  }
#endif
}

}  // namespace

// Base-disc main loop sub_823ED888(game object): clear soft-reboot flag (+39) once boot finishes.
extern "C" REX_FUNC(__imp__sub_823ED888);
extern "C" REX_FUNC(sub_823ED888) {
  const uint32_t game = ctx.r3.u32;
  if (game && *GuestPtr(base, game + 39)) {
    *GuestPtr(base, game + 39) = 0;
    REXLOG_INFO("FORZA_LOADER: soft reboot: boot done, flag cleared");
  }
  __imp__sub_823ED888(ctx, base);
}

namespace forza {

bool LoaderTakeBootInvite(uint8_t* out) {
  std::lock_guard<std::mutex> lock(g_mutex);
  LoadBootDataLocked();
  if (g_invite_taken || !g_boot_present || g_boot_data.size() < 0x54) return false;
  g_invite_taken = true;
  std::memcpy(out, g_boot_data.data(), 0x54);
  return true;
}

}  // namespace forza

extern "C" REX_FUNC(__imp__XamLoaderSetLaunchData) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    const uint32_t data = ctx.r3.u32, size = ctx.r4.u32;
    if (data && size && size <= 0x10000) {
      const uint8_t* p = GuestPtr(base, data);
      g_set_data.assign(p, p + size);
    } else {
      g_set_data.clear();
    }
    REXLOG_INFO("FORZA_LOADER: XamLoaderSetLaunchData {} bytes {}", g_set_data.size(),
                Hex(g_set_data, 32));
  }
  static GuestFunc sdk = FORZA_SDK_ORIG(XamLoaderSetLaunchData);
  if (sdk) sdk(ctx, base);
}

extern "C" REX_FUNC(__imp__XamLoaderGetLaunchDataSize) {
  std::lock_guard<std::mutex> lock(g_mutex);
  LoadBootDataLocked();
  const uint32_t out = ctx.r3.u32;
  if (!out) {
    ctx.r3.u64 = kErrorInvalidParameter;
    return;
  }
  const uint32_t size = g_boot_present ? uint32_t(g_boot_data.size()) : 0;
  uint8_t* p = GuestPtr(base, out);
  p[0] = uint8_t(size >> 24);
  p[1] = uint8_t(size >> 16);
  p[2] = uint8_t(size >> 8);
  p[3] = uint8_t(size);
  ctx.r3.u64 = g_boot_present ? 0 : kErrorNotFound;
}

extern "C" REX_FUNC(__imp__XamLoaderGetLaunchData) {
  std::lock_guard<std::mutex> lock(g_mutex);
  LoadBootDataLocked();
  const uint32_t buffer = ctx.r3.u32, size = ctx.r4.u32;
  if (!g_boot_present) {
    ctx.r3.u64 = kErrorNotFound;
    return;
  }
  if (buffer) {
    std::memcpy(GuestPtr(base, buffer), g_boot_data.data(),
                std::min<size_t>(size, g_boot_data.size()));
  }
  REXLOG_INFO("FORZA_LOADER: XamLoaderGetLaunchData: {} bytes", g_boot_data.size());
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__XamLoaderLaunchTitle) {
  const uint32_t path_ptr = ctx.r3.u32, flags = ctx.r4.u32;
  const std::string path =
      path_ptr ? reinterpret_cast<const char*>(GuestPtr(base, path_ptr)) : "";
  std::vector<uint8_t> data;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    data = g_set_data;
  }
  REXLOG_INFO("FORZA_LIVE: XamLoaderLaunchTitle('{}', flags {:08X}), launch data {} bytes", path,
              flags, data.size());
  if (!path.empty() && REXCVAR_GET(title_relaunch)) {
    if (WriteLaunchData(data)) {
      RelaunchSwitch();
    } else {
      REXLOG_ERROR("FORZA_LOADER: could not write {}", LaunchDataFile().string());
    }
  }
  static GuestFunc sdk = FORZA_SDK_ORIG(XamLoaderLaunchTitle);
  if (sdk) sdk(ctx, base);
}

extern "C" REX_FUNC(__imp__XamLoaderTerminateTitle) {
  REXLOG_INFO("FORZA_LOADER: XamLoaderTerminateTitle");
  static GuestFunc sdk = FORZA_SDK_ORIG(XamLoaderTerminateTitle);
  if (sdk) sdk(ctx, base);
}
