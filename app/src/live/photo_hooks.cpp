// FH1-nx Phase 2: Base-disc guest hooks for Deko3d on-demand GPU readback:
//   1. Big Shot (8.3 MP 3x3 tiles): sub_8259D848 (BigShotStart) / sub_82C33CA0 (BigShotEnd)
//   2. Photo Mode Camera, Focus (WorldDepth) & Save (1280x720 + 416x240): sub_8274BF00
//   3. Online Photo Mode (Base disc): sub_827290F8 (Pause builder), sub_8257E090 (Accumulation),
//      sub_827515E0 (CameraScreen vtable +0xE0 Big Shot RB gate)
//   4. Car Purchase & Storefront Design Thumbnails: sub_82546460, sub_824DDCE8 (CCarThumbnail)
//   5. Storefront Custom Livery / Paint Job CPU DXT5 Bake: sub_82C92390, sub_8253C9D0
//
// All addresses verified directly against FH1-nx/generated/default/ and out/images/default_image.bin.

#include "../fh1_tu4_addresses.h"
#include "guest_memory_nx.h"
#include "online_photo.h"
#include "platform_socket.h"
#include "readback_wait.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

REXCVAR_DEFINE_BOOL(forza_online_photo, true, "Network/Forza Live",
                    "Enable Photo Mode in online free roam and lobbies (one-frame shutter)");

#if FH1_IS_TITLE_UPDATE_V4
#define FH1_BIGSHOT_START sub_82614850
#define FH1_IMP_BIGSHOT_START __imp__sub_82614850
#define FH1_BIGSHOT_END sub_82CF45C8
#define FH1_IMP_BIGSHOT_END __imp__sub_82CF45C8
#define FH1_CAMERA_SCREEN sub_827DBE70
#define FH1_IMP_CAMERA_SCREEN __imp__sub_827DBE70
#define FH1_THUMB_PURCHASE sub_825B63B8
#define FH1_IMP_THUMB_PURCHASE __imp__sub_825B63B8
#define FH1_THUMB_MANAGER sub_8254C450
#define FH1_IMP_THUMB_MANAGER __imp__sub_8254C450
#define FH1_LIVERY_SETUP sub_82D53420
#define FH1_IMP_LIVERY_SETUP __imp__sub_82D53420
#define FH1_LIVERY_COMPRESS sub_825AC118
#define FH1_IMP_LIVERY_COMPRESS __imp__sub_825AC118
#else
#define FH1_BIGSHOT_START sub_8259D848
#define FH1_IMP_BIGSHOT_START __imp__sub_8259D848
#define FH1_BIGSHOT_END sub_82C33CA0
#define FH1_IMP_BIGSHOT_END __imp__sub_82C33CA0
#define FH1_CAMERA_SCREEN sub_8274BF00
#define FH1_IMP_CAMERA_SCREEN __imp__sub_8274BF00
#define FH1_THUMB_PURCHASE sub_82546460
#define FH1_IMP_THUMB_PURCHASE __imp__sub_82546460
#define FH1_THUMB_MANAGER sub_824DDCE8
#define FH1_IMP_THUMB_MANAGER __imp__sub_824DDCE8
#define FH1_LIVERY_SETUP sub_82C92390
#define FH1_IMP_LIVERY_SETUP __imp__sub_82C92390
#define FH1_LIVERY_COMPRESS sub_8253C9D0
#define FH1_IMP_LIVERY_COMPRESS __imp__sub_8253C9D0
#endif

namespace {

using Clock = std::chrono::steady_clock;

// Verified globals & struct offsets (Base disc & TU4).
#if FH1_IS_TITLE_UPDATE_V4
constexpr uint32_t kRenderTargets = 0x833D4728;
constexpr uint32_t kTileState = 0x83539F20 + 148;
#else
constexpr uint32_t kGameServicesPtr = 0x832DF024;
constexpr uint32_t kRenderTargets = 0x832E6B18;
constexpr uint32_t kTileState = 0x834448E0 + 148;
#endif
constexpr uint32_t kRenderTargetTableBytes = 0xA28;
constexpr uint32_t kFrontBuffers = kRenderTargets + 2600;
constexpr uint32_t kTextureSize = 52;  // D3DTexture: 7 words + fetch constant
#if !FH1_IS_TITLE_UPDATE_V4
constexpr uint32_t kPauseLocMgr = 0x8204B424;
constexpr uint32_t kPausePhotoStringIdAddr = 0x8331012C;  // 0x83310000 + 300
constexpr uint32_t kPausePhotoActionId = 10;              // Base disc Photo Mode action ID

// Base-disc verified helper functions (called via ResolveIndirectFunction on clean stack frame).
constexpr uint32_t kFnGetSettings = 0x82479E88;
constexpr uint32_t kFnGetSession = 0x82D6ADD0;
constexpr uint32_t kFnGetSessionHolder = 0x82519B10;
constexpr uint32_t kFnGetSessionType = 0x824878D0;
constexpr uint32_t kFnPauseEventGate = 0x826A1080;
constexpr uint32_t kFnPausePhotoDisabled = 0x8269BF38;
constexpr uint32_t kFnLookupLocString = 0x82CABB80;
constexpr uint32_t kFnCopyStringRef = 0x824AFB20;
constexpr uint32_t kFnPauseListAdd = 0x8283AE80;
constexpr uint32_t kFnFreeTempString = 0x82DE7330;

// Base-disc accumulation callers (return addresses in ctx.lr when sub_8257E090 is called).
constexpr uint32_t kLrCameraUpdate = 0x82656F20;
constexpr uint32_t kLrPhotoShutter = 0x8272140C;
constexpr uint32_t kLrCameraScreenFull = 0x8274C434;
constexpr uint32_t kLrCameraScreenOne = 0x8274C454;
constexpr uint32_t kLrPhotoStart = 0x827448E8;
#endif

uint32_t Load32(const uint8_t* base, uint32_t address) {
  const uint8_t* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

#if !FH1_IS_TITLE_UPDATE_V4
void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  uint8_t* p = forza::GuestPtr(base, address);
  p[0] = uint8_t(value >> 24);
  p[1] = uint8_t(value >> 16);
  p[2] = uint8_t(value >> 8);
  p[3] = uint8_t(value);
}

class GuestCaller {
 public:
  GuestCaller(const PPCContext& ctx, uint8_t* base) : ctx_(ctx), base_(base) {
    ctx_.r1.u64 = ctx.r1.u32 - 0x400;
  }

  uint32_t Call(uint32_t fn, uint32_t r3 = 0, uint32_t r4 = 0, uint32_t r5 = 0, uint32_t r6 = 0,
                uint32_t r7 = 0) {
    auto* resolved = rex::runtime::ResolveIndirectFunction(fn);
    if (!resolved) return 0;
    ctx_.r3.u64 = r3;
    ctx_.r4.u64 = r4;
    ctx_.r5.u64 = r5;
    ctx_.r6.u64 = r6;
    ctx_.r7.u64 = r7;
    resolved(ctx_, base_);
    return ctx_.r3.u32;
  }

 private:
  PPCContext ctx_;
  uint8_t* base_;
};
#endif

// ---- 1. Big Shot (8.3 MP 3x3 tiles) ----
std::mutex g_bigshot_mutex;
uint64_t g_bigshot_gen = 0;
bool g_bigshot_active = false;
Clock::time_point g_bigshot_started{};

uint64_t FrontBufferRange(const uint8_t* base) {
  uint32_t start = UINT32_MAX;
  uint32_t end = 0;
  for (uint32_t i = 0; i < 2; ++i) {
    const uint32_t fetch = kFrontBuffers + i * kTextureSize + 28;
    const uint32_t address = Load32(base, fetch + 4) & 0x1FFFF000u;
    const uint32_t size = Load32(base, fetch + 8);
    const uint32_t width = (size & 0x1FFFu) + 1;
    const uint32_t height = ((size >> 13) & 0x1FFFu) + 1;
    if (!address || width > 4096 || height > 4096) return 0;
    const uint32_t bytes = ((width + 31u) & ~31u) * ((height + 31u) & ~31u) * 4u;
    start = std::min(start, address);
    end = std::max(end, address + bytes);
  }
  return end > start ? forza::readback_wait::Pack(start, end - start) : 0;
}

// ---- 2. Photo Mode Camera (Focus WorldDepth + Photo Save) ----
std::mutex g_photo_mutex;
bool g_focus_held = false;
bool g_save_held = false;
uint64_t g_photo_gen = 0;
Clock::time_point g_photo_last_frame{};
constexpr auto kPhotoGone = std::chrono::milliseconds(300);

uint64_t WorldDepthRange(const uint8_t* base) {
  static constexpr char kName[] = "WorldDepth";
  for (uint32_t at = kRenderTargets; at < kRenderTargets + kRenderTargetTableBytes; at += 4) {
    const uint32_t name = Load32(base, at);
    if (name < 0x82000000u || name >= 0x83000000u) continue;
    if (std::memcmp(forza::GuestPtr(base, name), kName, sizeof(kName)) != 0) continue;
    const uint32_t size = Load32(base, at + 4);
    const uint32_t address = Load32(base, at + 8) & 0x1FFFFFFFu;
    if (!address || size < 0x100000u || size > 0x1000000u) return 0;
    return forza::readback_wait::Pack(address, size);
  }
  return 0;
}

void ReleasePhotoLocked(const char* why) {
  if (g_focus_held) {
    forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoFocus, 0);
    g_focus_held = false;
  }
  if (g_save_held) {
    forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoSave, 0);
    g_save_held = false;
  }
  ++g_photo_gen;
  REXLOG_INFO("Photo readback: released ({})", why);
}

void WakeReadbackWatchdog();

void StartPhotoWatchdogLocked(uint64_t /*gen*/) { WakeReadbackWatchdog(); }

// ---- 3. Online Photo Mode ----
std::atomic<bool> g_online_photo_active{false};
std::atomic<bool> g_online_in_photo{false};
std::mutex g_shutter_mutex;
forza::online_photo::Shutter g_shutter;
bool g_online_rb_set = false;
Clock::time_point g_shutter_time{};

void SetOnlinePhotoReadbackLocked(bool on) {
  if (on == g_online_rb_set) return;
  forza::readback_wait::Request(forza::readback_wait::Owner::kOnlinePhoto,
                                on ? forza::readback_wait::kAllPhysical : 0);
  g_online_rb_set = on;
}

#if !FH1_IS_TITLE_UPDATE_V4
uint32_t QuerySessionType(const PPCContext& ctx, uint8_t* base) {
  const uint32_t services = Load32(base, kGameServicesPtr);
  if (!services) return 0;
  GuestCaller caller(ctx, base);
  const uint32_t session = caller.Call(kFnGetSession, services);
  if (!session) return 0;
  const uint32_t holder = caller.Call(kFnGetSessionHolder, session);
  if (!holder) return 0;
  const uint32_t inner = Load32(base, holder);
  if (!inner) return 0;
  return caller.Call(kFnGetSessionType, inner);
}
#endif

// ---- 4 & 5. Timed readback windows for Car/Storefront Thumbnails & Livery Bake ----
struct TimedReadback {
  forza::readback_wait::Owner owner;
  const char* label;
  std::chrono::milliseconds hold_duration;
  std::mutex mutex;
  bool held = false;
  uint64_t gen = 0;
  Clock::time_point last_touch{};

  void Touch(bool start_if_idle) {
    bool wake = false;
    {
      std::lock_guard lock(mutex);
      if (!held && !start_if_idle) return;
      last_touch = Clock::now();
      if (held) return;
      forza::readback_wait::Request(owner, forza::readback_wait::kAllPhysical);
      held = true;
      ++gen;
      wake = true;
      REXLOG_INFO("Readback: {} window opened ({} ms)", label, int(hold_duration.count()));
    }
    if (wake) WakeReadbackWatchdog();
  }

  bool PollExpiry(Clock::time_point now) {
    std::lock_guard g(mutex);
    if (!held) return false;
    if (now - last_touch > hold_duration) {
      forza::readback_wait::Request(owner, 0);
      held = false;
      REXLOG_INFO("Readback: {} window closed", label);
      return false;
    }
    return true;
  }
};

TimedReadback g_thumb_rb{forza::readback_wait::Owner::kThumbnail, "car/storefront thumbnail",
                         std::chrono::milliseconds(4000)};
TimedReadback g_livery_rb{forza::readback_wait::Owner::kLiveryBake, "livery bake",
                          std::chrono::milliseconds(2000)};

// Single lazy joinable watchdog thread (libnx has no pthread_detach; std::thread::detach throws).
class ReadbackWatchdog {
 public:
  ~ReadbackWatchdog() {
    {
      std::lock_guard lock(mtx_);
      stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
  }

  void Wake() {
    std::lock_guard lock(mtx_);
    if (stop_) return;
    ++wake_seq_;
    if (!thread_.joinable()) {
      thread_ = std::thread([this] { Run(); });
    }
    cv_.notify_one();
  }

 private:
  void Run() {
    forza::sock::LowerBackgroundThreadPriority();
    std::unique_lock lock(mtx_);
    uint64_t seen = 0;
    for (;;) {
      cv_.wait(lock, [&] { return stop_ || wake_seq_ != seen; });
      if (stop_) return;
      seen = wake_seq_;
      lock.unlock();

      bool any_active = false;
      const auto now = Clock::now();
      {
        std::lock_guard g(g_photo_mutex);
        if (g_focus_held || g_save_held) {
          if (now - g_photo_last_frame > kPhotoGone) {
            ReleasePhotoLocked("photo camera closed");
          } else {
            any_active = true;
          }
        }
      }
      {
        std::lock_guard g(g_bigshot_mutex);
        if (g_bigshot_active) {
          if (now - g_bigshot_started > std::chrono::minutes(10)) {
            forza::readback_wait::Request(forza::readback_wait::Owner::kBigShot, 0);
            g_bigshot_active = false;
            REXLOG_WARN("Big Shot: safety timeout reached; readback returned to normal");
          } else {
            any_active = true;
          }
        }
      }
      if (g_thumb_rb.PollExpiry(now)) any_active = true;
      if (g_livery_rb.PollExpiry(now)) any_active = true;

      lock.lock();
      if (stop_) return;
      if (wake_seq_ != seen) continue;
      if (!any_active) continue;
      cv_.wait_for(lock, std::chrono::milliseconds(100),
                   [&] { return stop_ || wake_seq_ != seen; });
      if (stop_) return;
      if (any_active) {
        // Keep polling every 100 ms while any readback owner remains active.
        seen = wake_seq_ - 1;
      }
    }
  }

  std::mutex mtx_;
  std::condition_variable cv_;
  std::thread thread_;
  uint64_t wake_seq_ = 0;
  bool stop_ = false;
};

ReadbackWatchdog g_readback_watchdog;

void WakeReadbackWatchdog() { g_readback_watchdog.Wake(); }

}  // namespace

namespace forza::online_photo {

bool Enabled() { return REXCVAR_GET(forza_online_photo); }
bool Active() { return g_online_photo_active.load(std::memory_order_relaxed); }

void OnCameraScreen(uint32_t state) {
  if (!Active() || state != 0) return;
  std::lock_guard lock(g_shutter_mutex);
  if (!g_shutter.Held()) return;
  g_shutter.Reset();
  SetOnlinePhotoReadbackLocked(false);
  REXLOG_INFO("Online photo: returned to camera after {:.1f}s",
              std::chrono::duration<double>(Clock::now() - g_shutter_time).count());
}

}  // namespace forza::online_photo

// ---- Hook 1a: BigShotStart (Base sub_8259D848 / TU4 sub_82614850) ----
extern "C" REX_FUNC(FH1_IMP_BIGSHOT_START);
extern "C" REX_FUNC(FH1_BIGSHOT_START) {
  FH1_IMP_BIGSHOT_START(ctx, base);
  if (!*forza::GuestPtr(base, kTileState + 88) || !Load32(base, kTileState + 352)) return;
  const uint64_t range = FrontBufferRange(base);
  if (!range) return;
  {
    std::lock_guard lock(g_bigshot_mutex);
    forza::readback_wait::Request(forza::readback_wait::Owner::kBigShot, range);
    g_bigshot_active = true;
    g_bigshot_started = Clock::now();
    ++g_bigshot_gen;
  }
  REXLOG_INFO("Big Shot: front buffer readback active ({:08X}, {} bytes)", uint32_t(range >> 32),
              uint32_t(range));
  WakeReadbackWatchdog();
}

// ---- Hook 1b: BigShotEnd (Base sub_82C33CA0 / TU4 sub_82CF45C8) ----
extern "C" REX_FUNC(FH1_IMP_BIGSHOT_END);
extern "C" REX_FUNC(FH1_BIGSHOT_END) {
  FH1_IMP_BIGSHOT_END(ctx, base);
  std::lock_guard lock(g_bigshot_mutex);
  if (!g_bigshot_active) return;
  forza::readback_wait::Request(forza::readback_wait::Owner::kBigShot, 0);
  g_bigshot_active = false;
  REXLOG_INFO("Big Shot: complete, readback returned to normal");
}

// ---- Hook 2: Photo Mode CameraScreen (Base sub_8274BF00 / TU4 sub_827DBE70) ----
// State (+0x748): 0 = camera (WorldDepth for FOCUS), 1 = effects, 3 = shutter / PREPARING PHOTO / SAVE.
extern "C" REX_FUNC(FH1_IMP_CAMERA_SCREEN);
extern "C" REX_FUNC(FH1_CAMERA_SCREEN) {
  if (ctx.r3.u32) {
    const uint32_t state = Load32(base, ctx.r3.u32 + 0x748);
    forza::online_photo::OnCameraScreen(state);

    std::lock_guard lock(g_photo_mutex);
    g_photo_last_frame = Clock::now();
    if (state == 0) {
      if (g_save_held) {
        forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoSave, 0);
        g_save_held = false;
      }
      if (!g_focus_held) {
        static uint64_t s_depth_range = 0;
        if (!s_depth_range) s_depth_range = WorldDepthRange(base);
        if (s_depth_range) {
          forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoFocus, s_depth_range);
          g_focus_held = true;
          const uint64_t gen = ++g_photo_gen;
          REXLOG_INFO("Photo focus: WorldDepth readback active ({:08X}, {} bytes)",
                      uint32_t(s_depth_range >> 32), uint32_t(s_depth_range));
          StartPhotoWatchdogLocked(gen);
        }
      }
    } else if (state == 3) {
      if (g_focus_held) {
        forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoFocus, 0);
        g_focus_held = false;
      }
      if (!g_save_held) {
        forza::readback_wait::Request(forza::readback_wait::Owner::kPhotoSave,
                                      forza::readback_wait::kAllPhysical);
        g_save_held = true;
        const uint64_t gen = ++g_photo_gen;
        REXLOG_INFO("Photo save: full-res color readback active");
        StartPhotoWatchdogLocked(gen);
      }
    } else if (g_focus_held || g_save_held) {
      ReleasePhotoLocked("effects/other camera state");
    }
  }
  FH1_IMP_CAMERA_SCREEN(ctx, base);
}

#if !FH1_IS_TITLE_UPDATE_V4
// ---- Hook 3a: Base-disc Pause Menu Builder (sub_827290F8) ----
extern "C" REX_FUNC(__imp__sub_827290F8);
extern "C" REX_FUNC(sub_827290F8) {
  const uint32_t menu = ctx.r3.u32;
  {
    std::lock_guard lock(g_shutter_mutex);
    g_shutter.Reset();
    SetOnlinePhotoReadbackLocked(false);
  }
  g_online_in_photo.store(false, std::memory_order_relaxed);
  g_online_photo_active.store(false, std::memory_order_relaxed);

  __imp__sub_827290F8(ctx, base);

  if (!menu || !forza::online_photo::Enabled()) return;
  const uint32_t session_type = QuerySessionType(ctx, base);
  if (!forza::online_photo::IsOnlineType(session_type)) return;

  GuestCaller caller(ctx, base);
  const uint32_t settings = caller.Call(kFnGetSettings);
  const bool event_gate = (caller.Call(kFnPauseEventGate, menu) & 0xFFu) != 0;
  const bool disabled_by_settings = (caller.Call(kFnPausePhotoDisabled, menu) & 0xFFu) != 0;
  const bool override_event = settings && forza::GuestPtr(base, settings)[0x957] != 0;
  if (!settings || (event_gate && !override_event) || disabled_by_settings) return;

  // Read current rows in menu + 0x170 + 0x28.
  const uint32_t rows_vec = menu + 0x170u + 0x28u;
  auto read_ids = [&]() {
    std::vector<uint32_t> out;
    const uint32_t begin = Load32(base, rows_vec);
    const uint32_t end = Load32(base, rows_vec + 4);
    if (!begin || end < begin || end - begin > 1024 || (end - begin) % 4 != 0) return out;
    for (uint32_t a = begin; a < end; a += 4) {
      const uint32_t row = Load32(base, a);
      out.push_back(row ? Load32(base, row + 8) : 0);
    }
    return out;
  };

  const auto before = read_ids();
  if (std::find(before.begin(), before.end(), kPausePhotoActionId) != before.end()) {
    g_online_photo_active.store(true, std::memory_order_relaxed);
    return;
  }

  auto* mem = REX_KERNEL_MEMORY();
  if (!mem) return;
  const uint32_t scratch = mem->SystemHeapAlloc(256);
  if (!scratch) return;
  std::memset(forza::GuestPtr(base, scratch), 0, 256);

  const uint32_t str_id = Load32(base, kPausePhotoStringIdAddr);
  const uint32_t temp_str = scratch;
  const uint32_t copy_str = scratch + 64;
  const uint32_t looked_up = caller.Call(kFnLookupLocString, temp_str, kPauseLocMgr, str_id);
  const uint32_t ref = caller.Call(kFnCopyStringRef, copy_str, looked_up);
  caller.Call(kFnPauseListAdd, menu + 0x170u, ref, kPausePhotoActionId, 1, 0);
  caller.Call(kFnFreeTempString, temp_str);
  mem->SystemHeapFree(scratch);

  const auto after = read_ids();
  if (after.size() == before.size() + 1 && after.back() == kPausePhotoActionId) {
    const uint32_t begin = Load32(base, rows_vec);
    const size_t pos = forza::online_photo::RowPosition(before);
    const uint32_t added_row = Load32(base, begin + uint32_t(before.size()) * 4u);
    for (size_t i = before.size(); i > pos; --i) {
      Store32(base, begin + uint32_t(i) * 4u, Load32(base, begin + uint32_t(i - 1) * 4u));
    }
    Store32(base, begin + uint32_t(pos) * 4u, added_row);
    g_online_photo_active.store(true, std::memory_order_relaxed);
    REXLOG_INFO("Online photo: added Photo Mode row (action {}) at position {} of {} (session type {})",
                kPausePhotoActionId, pos + 1, after.size(), session_type);
  }
}

// ---- Hook 3b: Accumulation Request (Base disc sub_8257E090) ----
extern "C" REX_FUNC(__imp__sub_8257E090);
extern "C" REX_FUNC(sub_8257E090) {
  const uint32_t from = uint32_t(ctx.lr);
  const bool is_camera = (from == kLrCameraUpdate);
  if (forza::online_photo::Active() &&
      (is_camera || from == kLrPhotoShutter || from == kLrCameraScreenFull ||
       from == kLrCameraScreenOne || from == kLrPhotoStart)) {
    g_online_in_photo.store(true, std::memory_order_relaxed);
  }
  if (!forza::online_photo::Active() || !g_online_in_photo.load(std::memory_order_relaxed)) {
    __imp__sub_8257E090(ctx, base);
    return;
  }

  const uint32_t mode = ctx.r5.u32;
  forza::online_photo::Accumulation req;
  {
    std::lock_guard lock(g_shutter_mutex);
    const bool was_held = g_shutter.Held();
    req = g_shutter.Request(ctx.r4.u32, mode, is_camera);
    if (mode == 1) {
      g_shutter_time = Clock::now();
      SetOnlinePhotoReadbackLocked(true);
      REXLOG_INFO("Online photo: shutter (1 sample, requested {})", int32_t(ctx.r4.u32));
    } else if (was_held && !g_shutter.Held()) {
      SetOnlinePhotoReadbackLocked(false);
    }
  }
  if (!req.send) return;
  ctx.r4.u64 = req.samples;
  __imp__sub_8257E090(ctx, base);
}

// ---- Hook 3c: CameraScreen vtable +0xE0 Big Shot RB gate (Base disc sub_827515E0) ----
extern "C" REX_FUNC(__imp__sub_827515E0);
extern "C" REX_FUNC(sub_827515E0) {
  if (forza::online_photo::Active()) {
    ctx.r3.u64 = 0;  // Disable Big Shot in online sessions so RB stays STANDARD.
    return;
  }
  __imp__sub_827515E0(ctx, base);
}
#endif  // !FH1_IS_TITLE_UPDATE_V4

// ---- Hook 4: Car Purchase & Storefront Design Thumbnails (Base 82546460/824DDCE8, TU4 825B63B8/8254C450) ----
extern "C" REX_FUNC(FH1_IMP_THUMB_PURCHASE);
extern "C" REX_FUNC(FH1_THUMB_PURCHASE) {
  g_thumb_rb.Touch(true);
  FH1_IMP_THUMB_PURCHASE(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_THUMB_MANAGER);
extern "C" REX_FUNC(FH1_THUMB_MANAGER) {
  g_thumb_rb.Touch(true);
  FH1_IMP_THUMB_MANAGER(ctx, base);
}

// ---- Hook 5: Storefront Custom Livery / Paint Job CPU DXT5 Bake (Base 82C92390/8253C9D0, TU4 82D53420/825AC118) ----
extern "C" REX_FUNC(FH1_IMP_LIVERY_SETUP);
extern "C" REX_FUNC(FH1_LIVERY_SETUP) {
  g_livery_rb.Touch(true);
  FH1_IMP_LIVERY_SETUP(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_LIVERY_COMPRESS);
extern "C" REX_FUNC(FH1_LIVERY_COMPRESS) {
  g_livery_rb.Touch(false);
  FH1_IMP_LIVERY_COMPRESS(ctx, base);
  g_livery_rb.Touch(false);
}
