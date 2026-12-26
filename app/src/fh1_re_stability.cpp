// FH1-nx: Tier 2 stability, hang, menu-spin, and gameplay fixes ported from
// ForzaHorizon1-ReImagined (FH1RE). Supports both Base Retail Disc
// (FH1_IS_TITLE_UPDATE_V4 == 0) and Title Update 4 (FH1_IS_TITLE_UPDATE_V4 == 1).

#include "fh1_tu4_addresses.h"
#if FH1_IS_TITLE_UPDATE_V4
#include "fh1_custom_race_core.h"
#endif
#include "hud_worker_wake.h"
#include "live/guest_memory_nx.h"
#include "pinyon_shift_runtime_hooks.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/thread.h>
#include <rex/thread/mutex.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

REXCVAR_DEFINE_BOOL(fh1_fix_compressed_stream_stall, true, "Stability",
                    "Break infinite zero-progress loop in CCompressedCacheStream::DecodeStep (FH1RE #86)");
REXCVAR_DEFINE_BOOL(fh1_ffcb_wake, true, "Stability",
                    "Wake HUD command buffer worker on slot-wait timeout (FH1RE #512)");
REXCVAR_DEFINE_BOOL(fh1_main_waits_render, true, "Stability",
                    "Hold main loop when a render pass stalls over 1s so HUD 12-slot ring cannot lap (FH1RE #725)");
REXCVAR_DEFINE_BOOL(fh1_movie_memory_fallback, true, "Stability",
                    "Fallback to XPhysicalAllocEx when streamingGPU heap 0x20 lacks room for a movie buffer (FH1RE #262)");
REXCVAR_DEFINE_UINT32(fh1_fixed_gpu_overflow_mb, 32, "Stability",
                      "Max MiB for fixedGPU heap 0x21 physical overflow arena on Switch (0 = off; FH1RE #857)");
REXCVAR_DEFINE_BOOL(fh1_car_livery_fallback, true, "Stability",
                    "Fallback to factory paint when a garage car's livery fails to load instead of faulting (FH1RE #922)");
REXCVAR_DEFINE_BOOL(fh1_fix_render_empty_spin, true, "Performance",
                    "Sleep 50us steps instead of busy-spinning on empty render passes in menus (FH1RE #234)");
REXCVAR_DEFINE_BOOL(fh1_fix_gamma_transition, true, "Performance",
                    "Terminate screen gamma transition at progress >= 1.0 instead of rebuilding ramp every pass (FH1RE #259)");
REXCVAR_DEFINE_BOOL(fh1_fix_teleport_velocity, true, "Gameplay",
                    "Refresh reported car velocity immediately after teleport/fast-travel (FH1RE #349)");
REXCVAR_DEFINE_BOOL(fh1_fix_map_entity_time, true, "Gameplay",
                    "Split map entity updates > 1/30s in two halves so entities keep true speed on sub-30 dips (FH1RE #263)");
REXCVAR_DEFINE_BOOL(fh1_fix_garage_camera, true, "Gameplay",
                    "Keep garage auto-orbit and animated showroom camera at real-time speed (FH1RE #243)");

namespace {

using Clock = std::chrono::steady_clock;
using rex::X_STATUS;

inline uint32_t LoadBe32(const uint8_t* base, uint32_t address) {
  const uint8_t* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint16_t LoadBe16(const uint8_t* p) {
  return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

inline uint32_t LoadBe32Ptr(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline void StoreBe32(uint8_t* base, uint32_t address, uint32_t value) {
  uint8_t* p = forza::GuestPtr(base, address);
  p[0] = uint8_t(value >> 24);
  p[1] = uint8_t(value >> 16);
  p[2] = uint8_t(value >> 8);
  p[3] = uint8_t(value);
}

inline float LoadBeFloat(const uint8_t* base, uint32_t address) {
  const uint32_t bits = LoadBe32(base, address);
  float v = 0.0f;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

inline void StoreBeFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  StoreBe32(base, address, bits);
}

inline uint32_t LoadBe32Volatile(const uint8_t* base, uint32_t address) {
  const auto* p = reinterpret_cast<const volatile uint8_t*>(forza::GuestPtr(base, address));
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline bool ValidGuestPtr(uint32_t address) {
  return address >= 0x00100000u && address < 0xF0000000u;
}

inline int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

inline uint64_t NowMs() {
  return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

}  // namespace

// ============================================================================
// 1. Compressed Cache Stream Infinite-Stall Guard (FH1RE #86)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_STREAM_DECODE sub_82D37380
#define FH1_IMP_STREAM_DECODE __imp__sub_82D37380
#else
#define FH1_STREAM_DECODE sub_82C76508
#define FH1_IMP_STREAM_DECODE __imp__sub_82C76508
#endif

extern "C" REX_FUNC(FH1_IMP_STREAM_DECODE);
extern "C" REX_FUNC(FH1_STREAM_DECODE) {
  static const bool enabled = REXCVAR_GET(fh1_fix_compressed_stream_stall);
  if (!enabled) {
    FH1_IMP_STREAM_DECODE(ctx, base);
    return;
  }
  constexpr uint32_t kOutPos = 0x24u, kMethod = 0x28u, kOutSize = 0x2Cu, kInSize = 0x30u;
  constexpr uint32_t kBlock = 0x38u, kPages = 0x3Cu, kInPos = 0x4Cu, kInLeft = 0x50u;
  constexpr int kStallsBeforeEnd = 8;

  static thread_local uint32_t t_stall_stream = 0;
  static thread_local int t_stalls = 0;
  static std::atomic<int> g_reports{0};
  static std::atomic<uint32_t> g_last_reported{0};

  const uint32_t stream = ctx.r3.u32;
  const uint32_t wanted_ptr = ctx.r5.u32;
  if (!ValidGuestPtr(stream)) {
    FH1_IMP_STREAM_DECODE(ctx, base);
    return;
  }
  const uint8_t* s = forza::GuestPtr(base, stream);
  const uint32_t out0 = LoadBe32Ptr(s + kOutPos);
  const uint32_t in0 = LoadBe32Ptr(s + kInPos);
  const uint32_t wanted = wanted_ptr ? LoadBe32(base, wanted_ptr) : 0u;

  FH1_IMP_STREAM_DECODE(ctx, base);

  if (!(ctx.r3.u32 & 0xFFu) || !wanted || LoadBe32Ptr(s + kOutPos) != out0 ||
      LoadBe32Ptr(s + kInPos) != in0) {
    if (t_stall_stream == stream) t_stalls = 0;
    return;
  }
  if (t_stall_stream != stream) {
    t_stall_stream = stream;
    t_stalls = 0;
  }
  if (++t_stalls < kStallsBeforeEnd) return;

  t_stalls = 0;
  ctx.r3.u64 = 0;
  if (g_last_reported.exchange(stream, std::memory_order_relaxed) != stream &&
      g_reports.fetch_add(1, std::memory_order_relaxed) < 20) {
    const uint32_t block = LoadBe32Ptr(s + kBlock);
    const uint8_t* b = block ? forza::GuestPtr(base, block) : nullptr;
    REXLOG_ERROR("[fh1-re] zipread: stream {:08X} (method {}, {}/{} out, {}/{} in, {} left, "
                 "block {:08X} state {}/{}, pages {:08X}) stalled; ending short (#86)",
                 stream, LoadBe16(s + kMethod), LoadBe32Ptr(s + kOutPos), LoadBe32Ptr(s + kOutSize),
                 LoadBe32Ptr(s + kInPos), LoadBe32Ptr(s + kInSize), LoadBe32Ptr(s + kInLeft),
                 block, b ? b[0x28] : 0u, b ? b[0x29] : 0u, LoadBe32Ptr(s + kPages));
  }
}

// ============================================================================
// 2. Render-Pass Stall Hold (#725) + HUD FFCB Worker Wake (#512)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_FFCB_CONSUME sub_824A1E40
#define FH1_IMP_FFCB_CONSUME __imp__sub_824A1E40
#define FH1_SLOT_WAIT sub_82419270
#define FH1_IMP_SLOT_WAIT __imp__sub_82419270
#define FH1_RAW_WAIT sub_824957B0
#define FH1_SET_EVENT_HANDLE sub_824AA568
constexpr uint32_t kFfcbSlotWaitReturn = 0x8249E108u;
constexpr uint32_t kHudWorkerWaitReturns[] = {0x824A20C4u, 0x824A2124u};  // sub_824A2080

#define FH1_RENDER_PASS sub_826164D0
#define FH1_IMP_RENDER_PASS __imp__sub_826164D0
#define FH1_FRAME_TIME_CHECK sub_824AB6C8
#define FH1_IMP_FRAME_TIME_CHECK __imp__sub_824AB6C8
constexpr uint32_t kFrameTimeCallReturn = 0x8241DBC8u;
#else
#define FH1_FFCB_CONSUME sub_824726C8
#define FH1_IMP_FFCB_CONSUME __imp__sub_824726C8
#define FH1_SLOT_WAIT sub_823E91C0
#define FH1_IMP_SLOT_WAIT __imp__sub_823E91C0
#define FH1_RAW_WAIT sub_82465EB8
#define FH1_SET_EVENT_HANDLE sub_8247AF78
constexpr uint32_t kFfcbSlotWaitReturn = 0x8246E920u;
constexpr uint32_t kHudWorkerWaitReturns[] = {0x8247294Cu, 0x824729ACu};  // sub_82472908

#define FH1_RENDER_PASS sub_8259F3E8
#define FH1_IMP_RENDER_PASS __imp__sub_8259F3E8
#define FH1_FRAME_TIME_CHECK sub_8247C168
#define FH1_IMP_FRAME_TIME_CHECK __imp__sub_8247C168
constexpr uint32_t kFrameTimeCallReturn = 0x823EDB08u;
#endif

namespace {

struct HeldPassState {
  std::mutex mutex;
  std::condition_variable ended;
  std::atomic<int64_t> since_ns{0};
  std::atomic<uint32_t> waiters{0};
} g_held_pass;

thread_local bool t_in_render_pass = false;

inline void EndHeldPass() {
  g_held_pass.since_ns.store(0, std::memory_order_seq_cst);
  if (g_held_pass.waiters.load(std::memory_order_seq_cst) != 0) [[unlikely]] {
    {
      std::lock_guard<std::mutex> lock(g_held_pass.mutex);
    }
    g_held_pass.ended.notify_all();
  }
}

inline void WorkerWaitBegin() {
  if (t_in_render_pass) [[unlikely]] EndHeldPass();
}

inline void WorkerWaitEnd() {
  if (t_in_render_pass) [[unlikely]] {
    g_held_pass.since_ns.store(NowNs(), std::memory_order_release);
  }
}

void WaitForHeldPass() {
  constexpr int64_t kHeldThresholdNs = 1'000'000'000LL;  // 1 second
  const int64_t since = g_held_pass.since_ns.load(std::memory_order_acquire);
  if (!since) [[likely]] return;
  if (!REXCVAR_GET(fh1_main_waits_render)) return;
  if ((NowNs() - since) < kHeldThresholdNs) [[likely]] return;
  const auto start = Clock::now();
  g_held_pass.waiters.fetch_add(1, std::memory_order_seq_cst);
  {
    std::unique_lock<std::mutex> lock(g_held_pass.mutex);
    g_held_pass.ended.wait_for(lock, std::chrono::seconds(10), [since] {
      return g_held_pass.since_ns.load(std::memory_order_acquire) != since;
    });
  }
  g_held_pass.waiters.fetch_sub(1, std::memory_order_relaxed);
  static std::atomic<uint32_t> logged{0};
  if (logged.fetch_add(1, std::memory_order_relaxed) < 20) {
    REXLOG_INFO("[fh1-re] frame pacing: main loop waited {} ms for stalled render pass (#725)",
                std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
  }
}

struct FfcbConsumeScope;
thread_local const FfcbConsumeScope* t_ffcb_consuming = nullptr;
fh1::HudWorkerLoops g_hud_worker_loops;
thread_local fh1::HudWakeGate t_hud_wake_gate;

struct FfcbConsumeScope {
  uint32_t object;
  uint32_t event;
  const FfcbConsumeScope* previous = t_ffcb_consuming;
  FfcbConsumeScope(uint32_t obj, uint32_t ev) : object(obj), event(ev) { t_ffcb_consuming = this; }
  ~FfcbConsumeScope() { t_ffcb_consuming = previous; }
};

void LogFfcbWake(bool ready, int64_t us) {
  static std::atomic<uint64_t> wakes{0}, summarized{10};
  static std::atomic<int64_t> next_summary{0};
  const uint64_t n = wakes.fetch_add(1, std::memory_order_relaxed) + 1;
  const int64_t now_s = std::chrono::duration_cast<std::chrono::seconds>(
      Clock::now().time_since_epoch()).count();
  if (n <= 10) {
    REXLOG_INFO("[fh1-re] ffcb: woke HUD command-buffer worker ({}, after {} us, #512, {} total)",
                ready ? "slot ready" : "native wait resumed", us, n);
    if (n == 10) next_summary.store(now_s + 10, std::memory_order_relaxed);
  } else if (now_s >= next_summary.load(std::memory_order_relaxed)) {
    next_summary.store(now_s + 10, std::memory_order_relaxed);
    const uint64_t before = summarized.exchange(n, std::memory_order_relaxed);
    REXLOG_INFO("[fh1-re] ffcb: woke HUD worker {} more times (#512, {} total)", n - before, n);
  }
}

}  // namespace

extern "C" REX_FUNC(FH1_IMP_FFCB_CONSUME);
extern "C" REX_FUNC(FH1_FFCB_CONSUME) {
  if (!REXCVAR_GET(fh1_ffcb_wake)) {
    FH1_IMP_FFCB_CONSUME(ctx, base);
    return;
  }
  const uint32_t r = ctx.r3.u32;
  if (!ValidGuestPtr(r)) {
    FH1_IMP_FFCB_CONSUME(ctx, base);
    return;
  }
  const uint32_t slot = LoadBe32(base, r + 0x75Cu);
  if (slot >= 12u) {
    FH1_IMP_FFCB_CONSUME(ctx, base);
    return;
  }
  FfcbConsumeScope scope(r, r + 0x470u + 60u * slot + 28u);
  FH1_IMP_FFCB_CONSUME(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_SLOT_WAIT);
extern "C" REX_FUNC(FH1_RAW_WAIT);
extern "C" REX_FUNC(FH1_SET_EVENT_HANDLE);
namespace {

void FfcbSlotWaitBody(PPCContext& ctx, uint8_t* base) {
  if (uint32_t(ctx.lr) != kFfcbSlotWaitReturn || !t_ffcb_consuming ||
      ctx.r3.u32 != t_ffcb_consuming->event || ctx.r4.u32 != 0xFFFFFFFFu) [[likely]] {
    FH1_IMP_SLOT_WAIT(ctx, base);
    return;
  }
  const uint32_t wake = LoadBe32(base, t_ffcb_consuming->object + 0x764u);
  if (!wake) {
    FH1_IMP_SLOT_WAIT(ctx, base);
    return;
  }
  const uint32_t handle = LoadBe32(base, ctx.r3.u32);
  const auto start = Clock::now();
  bool woke = false;
  while (Clock::now() - start < std::chrono::seconds(2)) {
    PPCContext call = ctx;
    call.r1.u64 = ctx.r1.u32 - 0x400u;
    call.r3.u64 = handle;
    call.r4.u64 = 2u;  // 2 ms non-alertable slice
    FH1_RAW_WAIT(call, base);
    if (call.r3.u32 != 0x102u) {  // !STATUS_TIMEOUT
      ctx.r3.u64 = (call.r3.u32 == 0u) ? 1u : 0u;
      if (woke) {
        LogFfcbWake(call.r3.u32 == 0u,
                    std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
      }
      return;
    }
    // Never wake a worker that is only slow: it would take the next step's list too, and that frame loses its HUD
    // (hud_worker_wake.h). After 250 ms wake it whatever the counters say, as before.
    const uint32_t kick = LoadBe32(base, t_ffcb_consuming->object + 0x768u);
    const bool kicked = kick && *forza::GuestPtr(base, kick) != 0;
    if (!t_hud_wake_gate.MayWake(g_hud_worker_loops, kicked) &&
        Clock::now() - start < std::chrono::milliseconds(250)) {
      continue;
    }
    call = ctx;
    call.r1.u64 = ctx.r1.u32 - 0x400u;
    call.r3.u64 = LoadBe32(base, wake);
    FH1_SET_EVENT_HANDLE(call, base);
    woke = true;
  }
  if (woke) {
    LogFfcbWake(false,
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
  }
  FH1_IMP_SLOT_WAIT(ctx, base);
}

}  // namespace

extern "C" REX_FUNC(FH1_SLOT_WAIT) {
  const uint32_t lr = uint32_t(ctx.lr);
  if (lr == kHudWorkerWaitReturns[0] || lr == kHudWorkerWaitReturns[1]) {
    g_hud_worker_loops.waits.fetch_add(1, std::memory_order_release);
    FH1_IMP_SLOT_WAIT(ctx, base);
    g_hud_worker_loops.starts.fetch_add(1, std::memory_order_release);
    return;
  }
#if FH1_IS_TITLE_UPDATE_V4
  const bool worker = (lr == kFfcbSlotWaitReturn || lr == 0x82616B9Cu || lr == 0x82616C28u);
#else
  const bool worker = (lr == kFfcbSlotWaitReturn);
#endif
  if (worker) WorkerWaitBegin();
  FfcbSlotWaitBody(ctx, base);
  if (worker) WorkerWaitEnd();
}

extern "C" REX_FUNC(FH1_IMP_RENDER_PASS);
extern "C" REX_FUNC(FH1_RENDER_PASS) {
  g_held_pass.since_ns.store(NowNs(), std::memory_order_release);
  t_in_render_pass = true;
  t_hud_wake_gate.BeginPass(g_hud_worker_loops);
  FH1_IMP_RENDER_PASS(ctx, base);
  t_in_render_pass = false;
  EndHeldPass();
}

extern "C" REX_FUNC(FH1_IMP_FRAME_TIME_CHECK);
extern "C" REX_FUNC(FH1_FRAME_TIME_CHECK) {
  const uint32_t lr = uint32_t(ctx.lr);
  FH1_IMP_FRAME_TIME_CHECK(ctx, base);
  if (lr == kFrameTimeCallReturn) {
    WaitForHeldPass();
    PinyonShiftWaitForRenderSync();
#if FH1_IS_TITLE_UPDATE_V4
    forza::custom_race::Tick(ctx, base);
#endif
  }
}

// ============================================================================
// 3. Movie Memory Physical Fallback (#262) + FixedGPU Heap 0x21 Overflow (#857)
//    (Supported on BOTH Base Disc and Title Update 4)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_MOVIE_ALLOC sub_82F1D3F0
#define FH1_IMP_MOVIE_ALLOC __imp__sub_82F1D3F0
#define FH1_XMEM_FREE sub_82D83820
#define FH1_IMP_XMEM_FREE __imp__sub_82D83820
#define FH1_XMEM_SIZE sub_82D83958
#define FH1_IMP_XMEM_SIZE __imp__sub_82D83958
#define FH1_XPHYS_ALLOC_EX sub_82B2C348
#define FH1_XPHYS_FREE sub_82D7CE38
#define FH1_FIXED_GPU_ALLOC sub_82423000
#define FH1_IMP_FIXED_GPU_ALLOC __imp__sub_82423000
#define FH1_FIXED_GPU_FREE sub_82423490
#define FH1_IMP_FIXED_GPU_FREE __imp__sub_82423490
constexpr uint32_t kGameArenasAddr = 0x8339664Cu;
#else
#define FH1_MOVIE_ALLOC sub_82E5B7C8
#define FH1_IMP_MOVIE_ALLOC __imp__sub_82E5B7C8
#define FH1_XMEM_FREE sub_82CC1DA0
#define FH1_IMP_XMEM_FREE __imp__sub_82CC1DA0
#define FH1_XMEM_SIZE sub_82CC1ED8
#define FH1_IMP_XMEM_SIZE __imp__sub_82CC1ED8
#define FH1_XPHYS_ALLOC_EX sub_82A6F2D8
#define FH1_XPHYS_FREE sub_82CBB348
#define FH1_FIXED_GPU_ALLOC sub_823F3048
#define FH1_IMP_FIXED_GPU_ALLOC __imp__sub_823F3048
#define FH1_FIXED_GPU_FREE sub_823F34A0
#define FH1_IMP_FIXED_GPU_FREE __imp__sub_823F34A0
constexpr uint32_t kGameArenasAddr = 0x832AAC24u;
#endif

namespace {

constexpr uint32_t kArenaSize = 0x314u;
constexpr uint32_t kArenaEnabled = 0x310u;
constexpr uint32_t kLowHeapOffset = 0x10u;
constexpr uint32_t kHighHeapOffset = 0x190u;
constexpr uint32_t kHeapSizeOffset = 0x34u;
constexpr uint32_t kHeapUsedOffset = 0x44u;
constexpr uint32_t kHeapNextOffset = 0x160u;
constexpr uint32_t kHeapNextOverrideOffset = 0x164u;
constexpr uint32_t kHeapStopFlagOffset = 0x174u;
constexpr uint32_t kFixedGpuCategory = 0x21u;
constexpr uint32_t kFixedGpuHeapAddr =
    kGameArenasAddr + (kFixedGpuCategory & 0xFu) * kArenaSize + kHighHeapOffset;
constexpr uint32_t kOverflowPage = 4096u;
constexpr uint32_t kOverflowChunkBytes = 8u << 20;  // 8 MiB chunks
constexpr uint32_t kOverflowMaxAlignment = 64u << 10;
constexpr uint64_t kOverflowReuseDelayMs = 2000u;
constexpr uint64_t kOverflowRetryMs = 1000u;

constexpr bool XMemIsPhysical(uint32_t attributes) { return (attributes >> 31) != 0; }
constexpr bool XMemZeroInit(uint32_t attributes) { return ((attributes >> 30) & 1u) != 0; }
constexpr uint32_t XMemPhysProtect(uint32_t attributes) {
  switch ((attributes >> 28) & 3u) {
    case 0: return 0x20000404u;
    case 1: return 0x204u;
    case 3: return 0x404u;
    default: return 0x4u;
  }
}
constexpr uint32_t XMemPhysAlign(uint32_t attributes) {
  const uint32_t field = (attributes >> 24) & 0xFu;
  return field > 12u ? (1u << field) : 0x1000u;
}

class MovieFallbackBlocks {
 public:
  void Add(uint32_t address, uint32_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (blocks_.emplace(address, size).second) count_.fetch_add(1, std::memory_order_release);
  }
  bool Take(uint32_t address) {
    if (Empty()) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!blocks_.erase(address)) return false;
    count_.fetch_sub(1, std::memory_order_release);
    return true;
  }
  uint32_t Size(uint32_t address) const {
    if (Empty()) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = blocks_.find(address);
    return it == blocks_.end() ? 0u : it->second;
  }
  bool Empty() const { return count_.load(std::memory_order_acquire) == 0; }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<uint32_t, uint32_t> blocks_;
  std::atomic<uint32_t> count_{0};
};

MovieFallbackBlocks& MovieBlocks() {
  static MovieFallbackBlocks blocks;
  return blocks;
}

class PhysicalPageArena {
 public:
  explicit PhysicalPageArena(uint64_t reuse_delay_ms = kOverflowReuseDelayMs, bool best_fit = false)
      : reuse_delay_ms_(reuse_delay_ms), best_fit_(best_fit) {}

  void AddChunk(uint32_t address, uint32_t bytes) {
    ++chunks_;
    capacity_ += bytes;
    refused_ = false;
    FreeRange(address, bytes);
  }

  bool MayAddChunk(uint64_t now_ms) const { return now_ms >= ask_again_ms_; }

  bool ChunkRefused(uint64_t now_ms) {
    ask_again_ms_ = now_ms + kOverflowRetryMs;
    const bool first = !refused_;
    refused_ = true;
    return first;
  }

  uint32_t Take(uint32_t bytes, uint32_t alignment, uint64_t now_ms) {
    Settle(now_ms);
    if (bytes > UINT32_MAX - (kOverflowPage - 1u)) return 0;
    if (alignment < kOverflowPage) alignment = kOverflowPage;
    if (alignment & (alignment - 1u)) return 0;
    bytes = ((bytes ? bytes : 1u) + kOverflowPage - 1u) & ~(kOverflowPage - 1u);
    auto found = free_.end();
    uint32_t found_start = 0;
    for (auto it = free_.begin(); it != free_.end(); ++it) {
      const uint64_t start = (uint64_t(it->first) + alignment - 1u) & ~uint64_t(alignment - 1u);
      if (start + bytes > uint64_t(it->first) + it->second) continue;
      if (found != free_.end() && it->second >= found->second) continue;
      found = it;
      found_start = uint32_t(start);
      if (!best_fit_ || it->second == bytes) break;
    }
    if (found == free_.end()) return 0;
    const uint32_t run = found->first, length = found->second;
    const uint32_t before = found_start - run, rest = length - before - bytes;
    free_.erase(found);
    if (before) free_.emplace(run, before);
    if (rest) free_.emplace(found_start + bytes, rest);
    used_.emplace(found_start, bytes);
    held_ += bytes;
    return found_start;
  }

  bool Give(uint32_t address, uint64_t now_ms) {
    auto it = used_.find(address);
    if (it == used_.end()) return false;
    cooling_.push_back({address, it->second, now_ms + reuse_delay_ms_});
    held_ -= it->second;
    used_.erase(it);
    return true;
  }

  uint64_t capacity() const { return capacity_; }
  uint64_t held() const { return held_; }

 private:
  struct Cooling {
    uint32_t address;
    uint32_t bytes;
    uint64_t ready_ms;
  };
  void Settle(uint64_t now_ms) {
    while (!cooling_.empty() && cooling_.front().ready_ms <= now_ms) {
      FreeRange(cooling_.front().address, cooling_.front().bytes);
      cooling_.pop_front();
    }
  }
  void FreeRange(uint32_t address, uint32_t bytes) {
    auto next = free_.lower_bound(address);
    if (next != free_.begin()) {
      auto before = std::prev(next);
      if (before->first + before->second == address) {
        address = before->first;
        bytes += before->second;
        free_.erase(before);
      }
    }
    if (next != free_.end() && address + bytes == next->first) {
      bytes += next->second;
      free_.erase(next);
    }
    free_.emplace(address, bytes);
  }

  std::map<uint32_t, uint32_t> free_;
  std::unordered_map<uint32_t, uint32_t> used_;
  std::deque<Cooling> cooling_;
  uint64_t capacity_ = 0, held_ = 0, ask_again_ms_ = 0;
  uint64_t reuse_delay_ms_;
  bool best_fit_;
  uint32_t chunks_ = 0;
  bool refused_ = false;
};

class FixedGpuOverflow {
 public:
  static constexpr uint64_t Span(uint32_t size, uint32_t alignment) {
    return uint64_t(size) + (alignment > kOverflowPage ? (alignment - kOverflowPage) : 0u);
  }
  static constexpr bool IsLarge(uint64_t span) { return span > kOverflowChunkBytes; }
  static constexpr uint64_t ChunkFor(uint64_t span) {
    return IsLarge(span) ? ((span - 1u) / kOverflowChunkBytes + 1u) * kOverflowChunkBytes
                         : kOverflowChunkBytes;
  }

  uint32_t Take(uint32_t size, uint32_t alignment, uint64_t now_ms) {
    return Pool(Span(size, alignment)).Take(size, alignment, now_ms);
  }
  uint32_t Grow(uint32_t size, uint32_t alignment, uint64_t now_ms, uint64_t max_bytes) const {
    const uint64_t span = Span(size, alignment);
    if (!size || span > max_bytes) return 0;
    const uint64_t bytes = ChunkFor(span);
    if (capacity() + bytes > max_bytes) return 0;
    return Pool(span).MayAddChunk(now_ms) ? uint32_t(bytes) : 0u;
  }
  void AddChunk(uint32_t address, uint32_t bytes) { Pool(bytes).AddChunk(address, bytes); }
  bool Refused(uint32_t size, uint32_t alignment, uint64_t now_ms) {
    return Pool(Span(size, alignment)).ChunkRefused(now_ms);
  }
  bool Give(uint32_t address, uint64_t now_ms) {
    return small_.Give(address, now_ms) || large_.Give(address, now_ms);
  }
  uint64_t capacity() const { return small_.capacity() + large_.capacity(); }
  uint64_t held() const { return small_.held() + large_.held(); }

 private:
  PhysicalPageArena& Pool(uint64_t span) { return IsLarge(span) ? large_ : small_; }
  const PhysicalPageArena& Pool(uint64_t span) const { return IsLarge(span) ? large_ : small_; }
  PhysicalPageArena small_;
  PhysicalPageArena large_{0, true};
};

uint32_t ResolveGameHeap(const uint8_t* base, uint32_t category, uint32_t thread_arena,
                         uint32_t default_arena) {
  for (int step = 0; step < 32; ++step) {
    if ((category & 0xFu) == 9u) {
      uint32_t arena = thread_arena;
      if ((arena & 0xFu) == 9u) arena = default_arena;
      category = (arena == 8u) ? 8u : ((arena & 0xFu) | (category & 0x30u));
    }
    if (category == 8u) return 0;
    const uint32_t index = category & 0xFu, kind = category & 0x30u;
    if (index >= 8u || (kind != 0x10u && kind != 0x20u)) return 0;
    const uint32_t arena = kGameArenasAddr + index * kArenaSize;
    const uint32_t heap = arena + (kind == 0x10u ? kLowHeapOffset : kHighHeapOffset);
    if (*forza::GuestPtr(base, arena + kArenaEnabled) && LoadBe32(base, heap + kHeapSizeOffset)) {
      return heap;
    }
    const uint32_t over = LoadBe32(base, heap + kHeapNextOverrideOffset);
    category = (over == 8u) ? LoadBe32(base, heap + kHeapNextOffset) : over;
  }
  return 0;
}

uint32_t LastGameHeap(const uint8_t* base, uint32_t category, uint32_t thread_arena,
                      uint32_t default_arena) {
  uint32_t last = 0;
  for (int step = 0; step < 16; ++step) {
    const uint32_t heap = ResolveGameHeap(base, category, thread_arena, default_arena);
    if (!heap) break;
    last = heap;
    category = LoadBe32(base, heap + kHeapNextOffset);
  }
  return last;
}

std::mutex g_fixed_gpu_mutex;
thread_local bool t_in_fixed_gpu_call = false;
thread_local uint8_t t_fixed_gpu_stop_was = 0;
FixedGpuOverflow g_fixed_gpu_arena;
std::unordered_map<uint32_t, uint32_t> g_fixed_gpu_sizes;
std::atomic<bool> g_fixed_gpu_any{false};
bool g_fixed_gpu_full_logged = false;
uint64_t g_fixed_gpu_taken = 0;

std::unique_lock<std::mutex> LockFixedGpu() {
  return t_in_fixed_gpu_call ? std::unique_lock<std::mutex>(g_fixed_gpu_mutex, std::defer_lock)
                             : std::unique_lock<std::mutex>(g_fixed_gpu_mutex);
}

bool FixedGpuAddChunk(uint32_t bytes) {
  auto* kernel = rex::system::kernel_state();
  if (!kernel || !kernel->memory()) return false;
  auto* memory = kernel->memory();
  auto* heap = memory->LookupHeapByType(true, kOverflowPage);
  uint32_t chunk = 0;
  if (!heap ||
      !heap->Alloc(bytes, kOverflowPage,
                   rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                   rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, true, &chunk) ||
      !chunk) {
    return false;
  }
  g_fixed_gpu_arena.AddChunk(chunk, bytes);
  g_fixed_gpu_full_logged = false;
  memory->EnablePhysicalMemoryAccessCallbacks(memory->GetPhysicalAddress(chunk), bytes, true, false);
  memory->TriggerPhysicalMemoryCallbacks(rex::thread::global_critical_region::AcquireDirect(), chunk,
                                         bytes, true, true, true);
  return true;
}

bool FixedGpuFreeBlock(uint32_t address) {
  if (!address || !g_fixed_gpu_any.load(std::memory_order_acquire)) return false;
  const auto lock = LockFixedGpu();
  if (!g_fixed_gpu_arena.Give(address, NowMs())) return false;
  g_fixed_gpu_sizes.erase(address);
  return true;
}

uint32_t FixedGpuBlockSize(uint32_t address) {
  if (!address || !g_fixed_gpu_any.load(std::memory_order_acquire)) return 0;
  const auto lock = LockFixedGpu();
  auto it = g_fixed_gpu_sizes.find(address);
  return it == g_fixed_gpu_sizes.end() ? 0u : it->second;
}

}  // namespace

extern "C" REX_FUNC(FH1_IMP_FIXED_GPU_ALLOC);
extern "C" REX_FUNC(FH1_FIXED_GPU_ALLOC) {
  const uint32_t cap_mb = REXCVAR_GET(fh1_fixed_gpu_overflow_mb);
  if (cap_mb == 0u || !ctx.r3.u32 || !ctx.r13.u32) {
    FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
    return;
  }
  const uint32_t tls_ptr = LoadBe32(base, ctx.r13.u32);
  if (!tls_ptr) {
    FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
    return;
  }
  const uint32_t size = ctx.r5.u32;
  const uint32_t alignment = ctx.r6.u32;
  const uint32_t last = LastGameHeap(base, ctx.r4.u32, LoadBe32(base, tls_ptr + 12380u),
                                     LoadBe32(base, ctx.r3.u32 + 12u));
  if (last != kFixedGpuHeapAddr) {
    FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
    return;
  }

  uint8_t* stop = forza::GuestPtr(base, kFixedGpuHeapAddr + kHeapStopFlagOffset);
  if (t_in_fixed_gpu_call) {
    const uint8_t now_was = *stop;
    *stop = t_fixed_gpu_stop_was;
    FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
    *stop = now_was;
    return;
  }

  const PPCContext call_saved = ctx;
  const uint64_t max_bytes = uint64_t(cap_mb) << 20;
  std::lock_guard<std::mutex> lock(g_fixed_gpu_mutex);
  struct InCallGuard {
    InCallGuard() { t_in_fixed_gpu_call = true; }
    ~InCallGuard() { t_in_fixed_gpu_call = false; }
  } in_call;

  t_fixed_gpu_stop_was = *stop;
  const bool eligible =
      size > 0u && uint64_t(size) <= max_bytes && alignment <= kOverflowMaxAlignment &&
      !(alignment & (alignment - 1u));
  if (eligible) *stop = 0;
  FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
  *stop = t_fixed_gpu_stop_was;
  if (ctx.r3.u32 || !eligible) return;

  const uint64_t now = NowMs();
  uint32_t block = g_fixed_gpu_arena.Take(size, alignment, now);
  bool added = false;
  if (!block) {
    if (const uint32_t bytes = g_fixed_gpu_arena.Grow(size, alignment, now, max_bytes)) {
      added = FixedGpuAddChunk(bytes);
      if (added) {
        block = g_fixed_gpu_arena.Take(size, alignment, now);
      } else if (g_fixed_gpu_arena.Refused(size, alignment, now)) {
        REXLOG_WARN("[fh1-re] fixedGPU: failed to allocate {} MiB physical chunk ({} MiB taken, {} MiB held) (#857)",
                    bytes >> 20, g_fixed_gpu_arena.capacity() >> 20, g_fixed_gpu_arena.held() >> 20);
      }
    }
  }
  if (!block) {
    if (!g_fixed_gpu_full_logged) {
      g_fixed_gpu_full_logged = true;
      REXLOG_WARN("[fh1-re] fixedGPU: overflow full for {} bytes ({} of {} MiB taken, {} KiB held); "
                  "falling back to game allocator (#857)",
                  size, g_fixed_gpu_arena.capacity() >> 20, cap_mb, g_fixed_gpu_arena.held() / 1024);
    }
    ctx = call_saved;
    FH1_IMP_FIXED_GPU_ALLOC(ctx, base);
    return;
  }
  g_fixed_gpu_sizes[block] = size;
  g_fixed_gpu_any.store(true, std::memory_order_release);
  ++g_fixed_gpu_taken;
  if (added || (g_fixed_gpu_taken & (g_fixed_gpu_taken - 1u)) == 0u) {
    REXLOG_INFO("[fh1-re] fixedGPU (0x21): overflowed {} bytes ({}/{} KiB used, lr {:08X}); "
                "{} blocks ({} MiB taken, {} KiB held) (#857)",
                size, LoadBe32(base, kFixedGpuHeapAddr + kHeapUsedOffset) / 1024u,
                LoadBe32(base, kFixedGpuHeapAddr + kHeapSizeOffset) / 1024u,
                uint32_t(call_saved.lr), g_fixed_gpu_taken, g_fixed_gpu_arena.capacity() >> 20,
                g_fixed_gpu_arena.held() / 1024u);
  }
  ctx.r3.u64 = block;
}

extern "C" REX_FUNC(FH1_IMP_FIXED_GPU_FREE);
extern "C" REX_FUNC(FH1_FIXED_GPU_FREE) {
  if (FixedGpuFreeBlock(ctx.r4.u32)) {
    ctx.r3.u64 = 1u;
    return;
  }
  FH1_IMP_FIXED_GPU_FREE(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_MOVIE_ALLOC);
extern "C" REX_FUNC(FH1_XPHYS_ALLOC_EX);
extern "C" REX_FUNC(FH1_MOVIE_ALLOC) {
  const uint32_t size = ctx.r4.u32;
  const uint32_t attributes = ctx.r5.u32;
  constexpr uint32_t kSmallBlock = 0x10000u;
  const bool eligible =
      REXCVAR_GET(fh1_movie_memory_fallback) && size >= kSmallBlock && !XMemIsPhysical(attributes);
  FH1_IMP_MOVIE_ALLOC(ctx, base);
  if (ctx.r3.u32 || !eligible) return;

  PPCContext call = ctx;
  call.r1.u64 = ctx.r1.u32 - 0x400u;
  call.r3.u64 = size;
  call.r4.u64 = 0xFFFFFFFFu;
  call.r5.u64 = XMemPhysAlign(attributes);
  call.r6.u64 = XMemPhysProtect(attributes);
  FH1_XPHYS_ALLOC_EX(call, base);
  const uint32_t block = call.r3.u32;
  if (!block) {
    REXLOG_ERROR("[fh1-re] movie alloc: {} bytes (attr {:08X}) failed in heap 0x20 and physical RAM (#262)",
                 size, attributes);
    ctx.r3.u64 = 0;
    return;
  }
  if (XMemZeroInit(attributes)) std::memset(forza::GuestPtr(base, block), 0, size);
  MovieBlocks().Add(block, size);
  REXLOG_WARN("[fh1-re] movie alloc: {} bytes (attr {:08X}) overflowed heap 0x20 -> physical {:08X} (#262)",
              size, attributes, block);
  ctx.r3.u64 = block;
}

extern "C" REX_FUNC(FH1_IMP_XMEM_FREE);
extern "C" REX_FUNC(FH1_XPHYS_FREE);
extern "C" REX_FUNC(FH1_XMEM_FREE) {
  if (FixedGpuFreeBlock(ctx.r3.u32)) return;
  if (MovieBlocks().Take(ctx.r3.u32)) {
    REXLOG_INFO("[fh1-re] movie alloc: freeing physical fallback block {:08X}", ctx.r3.u32);
    PPCContext call = ctx;
    call.r1.u64 = ctx.r1.u32 - 0x400u;
    FH1_XPHYS_FREE(call, base);
    return;
  }
  FH1_IMP_XMEM_FREE(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_XMEM_SIZE);
extern "C" REX_FUNC(FH1_XMEM_SIZE) {
  if (const uint32_t size = FixedGpuBlockSize(ctx.r3.u32)) {
    ctx.r3.u64 = size;
    return;
  }
  if (const uint32_t size = MovieBlocks().Size(ctx.r3.u32)) {
    ctx.r3.u64 = size;
    return;
  }
  FH1_IMP_XMEM_SIZE(ctx, base);
}

// ============================================================================
// 4. Car Livery Fallback (FH1RE #922)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_LIVERY_VARIANT sub_82D5D538
#define FH1_IMP_LIVERY_VARIANT __imp__sub_82D5D538
#define FH1_LIVERY_WAIT_LOAD sub_82442638
#define FH1_LIVERY_FRESH sub_825B7FA0
#define FH1_IMP_LIVERY_FRESH __imp__sub_825B7FA0
#define FH1_LIVERY_FACTORY sub_82D55428
constexpr uint32_t kLiveryGetInLr = 0x825E77D8u;
constexpr uint32_t kLiveryCareerLr = 0x825E7960u;
constexpr uint32_t kProfileDbAddr = 0x833D2FFCu;
constexpr uint32_t kLiveryCacheAddr = 0x8357C0B8u;
#else
#define FH1_LIVERY_VARIANT sub_82C9C440
#define FH1_IMP_LIVERY_VARIANT __imp__sub_82C9C440
#define FH1_LIVERY_WAIT_LOAD sub_82412688
#define FH1_LIVERY_FRESH sub_82547EB8
#define FH1_IMP_LIVERY_FRESH __imp__sub_82547EB8
#define FH1_LIVERY_FACTORY sub_82C94398
constexpr uint32_t kLiveryGetInLr = 0x82571990u;
constexpr uint32_t kLiveryCareerLr = 0x82571B18u;
constexpr uint32_t kProfileDbAddr = 0x832E5510u;
constexpr uint32_t kLiveryCacheAddr = 0x8348695Cu;
#endif

extern "C" REX_FUNC(FH1_IMP_LIVERY_VARIANT);
extern "C" REX_FUNC(FH1_LIVERY_WAIT_LOAD);
extern "C" REX_FUNC(FH1_IMP_LIVERY_FRESH);
extern "C" REX_FUNC(FH1_LIVERY_FACTORY);
extern "C" REX_FUNC(__imp__RtlEnterCriticalSection);
extern "C" REX_FUNC(__imp__RtlLeaveCriticalSection);

namespace {

constexpr uint8_t kLiveryStateFailed = 6u;
constexpr uint32_t kLiveryKeyFile = 1u;
constexpr uint32_t kLiveryDrivingFlags = 0x80000u;
constexpr uint32_t kLiveryCacheBegin = 28u, kLiveryCacheEnd = 32u;
constexpr uint32_t kLiveryRefs = 32u, kLiveryFlags = 42u, kLiveryListed = 0x40u;
constexpr uint32_t kLiveryQuerySlot = 0x20u, kLiveryReleaseSlot = 12u;
constexpr uint32_t kLiveryRowCountSlot = 0xB8u, kLiveryIntSlot = 0x90u;
constexpr uint32_t kLiveryStateByte = 40u, kLiveryKeyType = 0x40u, kLiveryKeyName = 0x44u;
constexpr uint32_t kLiveryFreshLocal = 92u;

enum class LiveryFileState { kUnknown, kMissing, kEmpty, kPresent };
enum class LiveryAction { kGame, kFactory, kDetach };

struct RememberedLivery {
  std::string path;
  LiveryFileState file = LiveryFileState::kUnknown;
  uint64_t size = 0;
  uint64_t hash = 0;
  int32_t car = 0;
};

bool ValidSqlIdent(std::string_view s) {
  if (s.empty() || s.size() > 64) return false;
  for (char c : s) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_';
    if (!ok) return false;
  }
  return true;
}

std::string LiveryProfileRoot(std::string_view path) {
  const size_t colon = path.find(':');
  if (colon == std::string_view::npos || colon == 0 || colon > 32) return {};
  if (path.find("..") != std::string_view::npos) return {};
  for (size_t i = 0; i < colon; ++i) {
    const char c = path[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return {};
  }
  constexpr std::string_view kDir = ":\\liveries\\";
  if (path.size() <= colon + kDir.size()) return {};
  for (size_t i = 0; i < kDir.size(); ++i) {
    char c = path[colon + i];
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    if (c != kDir[i]) return {};
  }
  if (path.find('\\', colon + kDir.size()) != std::string_view::npos) return {};
  return std::string(path.substr(0, colon));
}

uint64_t LiveryFingerprint(const uint8_t* data, size_t size) {
  uint64_t h = 0xCBF29CE484222325ull;
  for (size_t i = 0; i < size; ++i) h = (h ^ data[i]) * 0x100000001B3ull;
  return h;
}

bool StillRememberedLivery(const RememberedLivery& then, LiveryFileState file, uint64_t size,
                           uint64_t hash, int32_t car) {
  if (car != then.car || file != then.file) return false;
  return file != LiveryFileState::kPresent || (size == then.size && hash == then.hash);
}

uint32_t LiveryVirtual(const PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t slot,
                       std::initializer_list<uint32_t> args) {
  const uint32_t table = object ? LoadBe32(base, object) : 0u;
  const uint32_t addr = table ? LoadBe32(base, table + slot) : 0u;
  PPCFunc* fn = addr ? rex::runtime::ResolveIndirectFunction(addr) : nullptr;
  if (!fn) return 0u;
  PPCContext call = ctx;
  call.r1.u64 = ctx.r1.u32 - 0x400u;
  unsigned i = 3;
  for (uint32_t v : args) {
    switch (i++) {
      case 3: call.r3.u64 = v; break;
      case 4: call.r4.u64 = v; break;
      case 5: call.r5.u64 = v; break;
    }
  }
  fn(call, base);
  return call.r3.u32;
}

void LiveryReleaseSlot(const PPCContext& ctx, uint8_t* base, uint32_t slot_addr) {
  const uint32_t obj = LoadBe32(base, slot_addr);
  StoreBe32(base, slot_addr, 0u);
  if (obj) LiveryVirtual(ctx, base, obj, kLiveryReleaseSlot, {obj});
}

std::string LiveryTableName(uint8_t* base, uint32_t career_car) {
  if (!career_car) return {};
  const uint32_t size = LoadBe32(base, career_car + 20u);
  const uint32_t capacity = LoadBe32(base, career_car + 24u);
  if (size == 0u || size > 64u || capacity < size) return {};
  const uint32_t chars = capacity >= 16u ? LoadBe32(base, career_car + 4u) : (career_car + 4u);
  if (!chars) return {};
  return std::string(reinterpret_cast<const char*>(forza::GuestPtr(base, chars)), size);
}

bool LiveryRunSql(const PPCContext& ctx, uint8_t* base, const std::string& sql, int32_t* value) {
  const uint32_t db = LoadBe32(base, kProfileDbAddr);
  auto* kernel = rex::system::kernel_state();
  if (!db || sql.empty() || !kernel || !kernel->memory()) return false;
  auto* memory = kernel->memory();
  const uint32_t block = memory->SystemHeapAlloc(uint32_t(8u + sql.size() + 1u));
  if (!block) return false;
  StoreBe32(base, block, 0u);
  std::memcpy(forza::GuestPtr(base, block + 8u), sql.c_str(), sql.size() + 1u);
  LiveryVirtual(ctx, base, db, kLiveryQuerySlot, {block, db, block + 8u});
  bool found = false;
  const uint32_t records = LoadBe32(base, block);
  if (records) {
    if (!value) {
      found = true;
    } else if (int32_t(LiveryVirtual(ctx, base, records, kLiveryRowCountSlot, {records})) > 0) {
      *value = int32_t(LiveryVirtual(ctx, base, records, kLiveryIntSlot, {records, 0u}));
      found = true;
    }
    LiveryVirtual(ctx, base, records, kLiveryReleaseSlot, {records});
  }
  memory->SystemHeapFree(block);
  return found;
}

std::string LiveryKeyName(uint8_t* base, uint32_t livery) {
  const uint32_t chars = LoadBe32(base, livery + kLiveryKeyName);
  if (chars < 0x10000u || chars >= 0xE0000000u) return {};
  const char* p = reinterpret_cast<const char*>(forza::GuestPtr(base, chars));
  std::string name;
  for (size_t i = 0; i < 260 && p[i]; ++i) {
    if (p[i] < 32 || p[i] > 126) return {};
    name += p[i];
  }
  return name;
}

LiveryFileState LiveryHostFile(const std::string& name, uint64_t* size, uint64_t* hash) {
  *size = 0;
  *hash = 0;
  const std::string root = LiveryProfileRoot(name);
  auto* kernel = rex::system::kernel_state();
  auto* vfs = kernel ? kernel->file_system() : nullptr;
  if (root.empty() || !vfs) return LiveryFileState::kUnknown;
  if (!vfs->ResolvePath(root + ":\\")) return LiveryFileState::kUnknown;
  rex::filesystem::Entry* entry = vfs->ResolvePath(name);
  if (!entry) return LiveryFileState::kMissing;
  entry->update();
  *size = entry->size();
  if (*size == 0) return LiveryFileState::kEmpty;
  rex::filesystem::File* file = nullptr;
  if (*size <= (1u << 20) &&
      entry->Open(rex::filesystem::FileAccess::kFileReadData, &file) == X_STATUS_SUCCESS && file) {
    std::string data(size_t(*size), '\0');
    size_t bytes_read = 0;
    if (file->ReadSync(std::span<uint8_t>(reinterpret_cast<uint8_t*>(data.data()), data.size()), 0,
                       &bytes_read) == X_STATUS_SUCCESS) {
      *hash = LiveryFingerprint(reinterpret_cast<const uint8_t*>(data.data()), bytes_read);
    }
    file->Destroy();
  }
  return LiveryFileState::kPresent;
}

void LiveryEvict(const PPCContext& ctx, uint8_t* base, uint32_t failed, const std::string& path) {
  PPCContext lock = ctx;
  lock.r1.u64 = ctx.r1.u32 - 0x400u;
  lock.r3.u64 = kLiveryCacheAddr;
  __imp__RtlEnterCriticalSection(lock, base);
  const uint32_t begin = LoadBe32(base, kLiveryCacheAddr + kLiveryCacheBegin);
  uint32_t end = LoadBe32(base, kLiveryCacheAddr + kLiveryCacheEnd);
  if (begin && end >= begin && (end - begin) < (1u << 20) && ((end - begin) & 3u) == 0u) {
    for (uint32_t at = begin; at < end;) {
      const uint32_t res = LoadBe32(base, at);
      bool evict = false;
      if (res) {
        if (res == failed) {
          evict = true;
        } else if (!path.empty()) {
          const uint8_t state = forza::GuestPtr(base, res + kLiveryStateByte)[0];
          const uint32_t type = LoadBe32(base, res + kLiveryKeyType);
          const uint32_t refs = LoadBe32(base, res + kLiveryRefs);
          evict = (refs > 0u && state == kLiveryStateFailed && type == kLiveryKeyFile &&
                   LiveryKeyName(base, res) == path);
        }
      }
      if (!evict) {
        at += 4u;
        continue;
      }
      uint8_t* flags = forza::GuestPtr(base, res + kLiveryFlags);
      *flags = uint8_t(*flags & ~kLiveryListed);
      std::memmove(forza::GuestPtr(base, at), forza::GuestPtr(base, at + 4u), end - at - 4u);
      end -= 4u;
      StoreBe32(base, kLiveryCacheAddr + kLiveryCacheEnd, end);
    }
  }
  lock.r3.u64 = kLiveryCacheAddr;
  __imp__RtlLeaveCriticalSection(lock, base);
}

std::mutex g_livery_kept_mutex;
std::map<std::pair<std::string, uint32_t>, RememberedLivery> g_livery_kept;

void KeepLivery(const std::string& table, uint32_t garage_id, RememberedLivery row) {
  std::lock_guard<std::mutex> hold(g_livery_kept_mutex);
  const auto key = std::make_pair(table, garage_id);
  if (g_livery_kept.size() < 256 || g_livery_kept.count(key)) g_livery_kept[key] = std::move(row);
}

bool AnyKeptLivery() {
  std::lock_guard<std::mutex> hold(g_livery_kept_mutex);
  return !g_livery_kept.empty();
}

std::optional<RememberedLivery> GetKeptLivery(const std::string& table, uint32_t garage_id) {
  std::lock_guard<std::mutex> hold(g_livery_kept_mutex);
  auto it = g_livery_kept.find({table, garage_id});
  if (it == g_livery_kept.end()) return std::nullopt;
  return it->second;
}

void ForgetLivery(const std::string& table, uint32_t garage_id) {
  std::lock_guard<std::mutex> hold(g_livery_kept_mutex);
  g_livery_kept.erase({table, garage_id});
}

bool QueryFactoryColour(const PPCContext& ctx, uint8_t* base, const std::string& table,
                        uint32_t garage_id, int32_t* car, int32_t* colour) {
  if (!ValidSqlIdent(table)) return false;
  const std::string id_str = std::to_string(garage_id);
  return LiveryRunSql(ctx, base, "SELECT CarId FROM " + table + " WHERE Id=" + id_str, car) &&
         LiveryRunSql(ctx, base,
                      "SELECT DefaultManufacturerColorIndex FROM " + table + " WHERE Id=" + id_str,
                      colour);
}

void MakeFactoryLivery(const PPCContext& ctx, uint8_t* base, uint32_t slot, int32_t car,
                       int32_t colour) {
  StoreBe32(base, slot, 0u);
  PPCContext make = ctx;
  make.r1.u64 = ctx.r1.u32 - 0x400u;
  make.r3.u64 = slot;
  make.r4.u64 = uint32_t(car);
  make.r5.u64 = uint32_t(colour) & 0xFFu;
  FH1_LIVERY_FACTORY(make, base);
}

bool LiveryLoaded(const PPCContext& ctx, uint8_t* base, uint32_t resource) {
  if (!ValidGuestPtr(resource)) return false;
  const uint8_t* state = forza::GuestPtr(base, resource + kLiveryStateByte);
  if (state[0] == 4u && state[1] == 4u) return true;
  PPCContext wait = ctx;
  wait.r1.u64 = ctx.r1.u32 - 0x400u;
  wait.r3.u64 = resource;
  FH1_LIVERY_WAIT_LOAD(wait, base);
  return (wait.r3.u32 & 0xFFu) != 0u;
}

uint32_t MakeUsableFactory(const PPCContext& ctx, uint8_t* base, uint32_t slot, int32_t car,
                           int32_t colour, uint32_t failed) {
  for (int attempt = 0; attempt < 2; ++attempt) {
    MakeFactoryLivery(ctx, base, slot, car, colour);
    const uint32_t made = LoadBe32(base, slot);
    if (made && made != failed && LiveryLoaded(ctx, base, made)) return made;
    StoreBe32(base, slot, 0u);
    if (!made) continue;
    LiveryEvict(ctx, base, made, std::string());
    LiveryVirtual(ctx, base, made, kLiveryReleaseSlot, {made});
  }
  return 0u;
}

bool FirstLiveryReport(uint32_t garage_id) {
  static std::mutex lock;
  static std::set<uint32_t> reported;
  std::lock_guard<std::mutex> hold(lock);
  return reported.size() < 256 && reported.insert(garage_id).second;
}

}  // namespace

extern "C" REX_FUNC(FH1_LIVERY_VARIANT) {
  const uint32_t out = ctx.r3.u32, holder = ctx.r4.u32;
  const uint32_t livery = holder ? LoadBe32(base, holder) : 0u;
  const uint32_t lr = uint32_t(ctx.lr);
  if (!REXCVAR_GET(fh1_car_livery_fallback) ||
      (lr != kLiveryGetInLr && lr != kLiveryCareerLr) || !out || !livery) {
    FH1_IMP_LIVERY_VARIANT(ctx, base);
    return;
  }
  if (LiveryLoaded(ctx, base, livery)) {
    FH1_IMP_LIVERY_VARIANT(ctx, base);
    return;
  }
  const uint32_t key_type = LoadBe32(base, livery + kLiveryKeyType);
  const std::string name = key_type == kLiveryKeyFile ? LiveryKeyName(base, livery) : std::string();
  uint64_t size = 0, hash = 0;
  const LiveryFileState file =
      name.empty() ? LiveryFileState::kUnknown : LiveryHostFile(name, &size, &hash);
  const LiveryAction action =
      (key_type == kLiveryKeyFile &&
       (file == LiveryFileState::kMissing || file == LiveryFileState::kEmpty))
          ? LiveryAction::kDetach
          : LiveryAction::kFactory;
  LiveryEvict(ctx, base, livery, name);

  const bool get_in = (lr == kLiveryGetInLr);
  const uint32_t career_car = get_in ? ctx.r29.u32 : ctx.r30.u32;
  const uint32_t garage_id = get_in ? ctx.r30.u32 : ctx.r29.u32;
  const std::string table = LiveryTableName(base, career_car);
  int32_t car = 0, colour = 0;
  const bool has_row = QueryFactoryColour(ctx, base, table, garage_id, &car, &colour);
  const uint32_t local = ctx.r1.u32 + kLiveryFreshLocal;
  StoreBe32(base, local, 0u);
  uint32_t made = 0;

  bool reloaded = false;
  if (action == LiveryAction::kFactory && file == LiveryFileState::kPresent && has_row) {
    const auto then = GetKeptLivery(table, garage_id);
    if (!then || !StillRememberedLivery(*then, file, size, hash, car)) {
      PPCContext fresh = ctx;
      fresh.r1.u64 = ctx.r1.u32 - 0x400u;
      fresh.r3.u64 = local;
      fresh.r4.u64 = career_car;
      fresh.r5.u64 = garage_id;
      fresh.r6.u64 = kLiveryDrivingFlags;
      FH1_IMP_LIVERY_FRESH(fresh, base);
      made = LoadBe32(base, local);
      if (made && made != livery && LiveryLoaded(ctx, base, made)) {
        reloaded = (LoadBe32(base, made + kLiveryKeyType) == kLiveryKeyFile);
      } else {
        StoreBe32(base, local, 0u);
        if (made) {
          LiveryEvict(ctx, base, made, name);
          LiveryVirtual(ctx, base, made, kLiveryReleaseSlot, {made});
        }
        made = 0;
      }
    }
  }

  bool cleared = false;
  if (reloaded) {
    ForgetLivery(table, garage_id);
  } else {
    if (action == LiveryAction::kDetach && ValidSqlIdent(table)) {
      const std::string id_str = std::to_string(garage_id);
      int32_t clear_count = 0;
      cleared = LiveryRunSql(ctx, base,
                             "UPDATE " + table + " SET LiveryFileName='' WHERE Id=" + id_str,
                             nullptr) &&
                LiveryRunSql(ctx, base,
                             "SELECT COUNT(*) FROM " + table + " WHERE Id=" + id_str +
                                 " AND LiveryFileName=''",
                             &clear_count) &&
                clear_count == 1;
    }
    if (key_type == kLiveryKeyFile && !cleared && has_row) {
      KeepLivery(table, garage_id, RememberedLivery{name, file, size, hash, car});
    }
    if (has_row && !made) {
      made = MakeUsableFactory(ctx, base, local, car, colour, livery);
    }
  }

  if (reloaded) {
    REXLOG_INFO("[fh1-re] livery: garage car {} (car {}): paint file reloaded cleanly (#922)",
                garage_id, car);
  } else if (FirstLiveryReport(garage_id)) {
    REXLOG_WARN("[fh1-re] livery: garage car {} (car {}): failed to load paint; using {} (#922)",
                garage_id, car, made ? "factory paint" : "empty paint");
  }

  const uint32_t previous = LoadBe32(base, out);
  StoreBe32(base, out, made);
  StoreBe32(base, local, 0u);
  if (previous) LiveryVirtual(ctx, base, previous, kLiveryReleaseSlot, {previous});
  LiveryReleaseSlot(ctx, base, holder);
}

extern "C" REX_FUNC(FH1_LIVERY_FRESH) {
  if (!REXCVAR_GET(fh1_car_livery_fallback)) {
    FH1_IMP_LIVERY_FRESH(ctx, base);
    return;
  }
  const uint32_t out = ctx.r3.u32, career_car = ctx.r4.u32, garage_id = ctx.r5.u32;
  const std::string table = (out && AnyKeptLivery()) ? LiveryTableName(base, career_car) : std::string();
  const auto then = table.empty() ? std::nullopt : GetKeptLivery(table, garage_id);
  int32_t car = 0, colour = 0;
  if (!then || !QueryFactoryColour(ctx, base, table, garage_id, &car, &colour)) {
    FH1_IMP_LIVERY_FRESH(ctx, base);
    return;
  }
  uint64_t size = 0, hash = 0;
  const LiveryFileState file = LiveryHostFile(then->path, &size, &hash);
  if (!StillRememberedLivery(*then, file, size, hash, car)) {
    ForgetLivery(table, garage_id);
    LiveryEvict(ctx, base, 0u, then->path);
    FH1_IMP_LIVERY_FRESH(ctx, base);
    return;
  }
  MakeFactoryLivery(ctx, base, out, car, colour);
  ctx.r3.u64 = out;
}

// ============================================================================
// 5. Render-Thread Empty-Pass Busy-Spin Fix (FH1RE #234)
//    Note: Idle pass SleepEx is already handled by title_waits.cpp; this hooks
//    ONLY the empty pass (menus, mode 0) where SleepEx is never called.
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_RENDER_PASS_END sub_82E9C3B8
#define FH1_IMP_RENDER_PASS_END __imp__sub_82E9C3B8
constexpr uint32_t kRenderPassEndLr = 0x82616C44u;
constexpr uint32_t kRenderJobManagerAddr = 0x835A90B8u;
#else
#define FH1_RENDER_PASS_END sub_82DD9D58
#define FH1_IMP_RENDER_PASS_END __imp__sub_82DD9D58
constexpr uint32_t kRenderPassEndLr = 0x8259FB5Cu;
constexpr uint32_t kRenderJobManagerAddr = 0x834B36A8u;
#endif

namespace {

bool RenderEmptyPassWorkReady(uint8_t* base, uint32_t render) {
  constexpr uint32_t kMessages = 0x8u;
  constexpr uint32_t kQueue = 0x9D8u;
  constexpr uint32_t kQueueList = 0x20u;
  constexpr uint32_t kQueueCurrent = 0x38u;
  constexpr uint32_t kJobList = 0x280u;
  if (LoadBe32Volatile(base, render + kQueue + kQueueList) != 0u ||
      LoadBe32Volatile(base, render + kQueue + kQueueCurrent) != 0u ||
      LoadBe32Volatile(base, render + kMessages) != 0u) {
    return true;
  }
  const uint32_t jobs = LoadBe32Volatile(base, kRenderJobManagerAddr);
  if (jobs < 0x10000u || jobs >= 0xF0000000u) return false;
  return LoadBe32Volatile(base, jobs + kJobList + 4u) !=
         LoadBe32Volatile(base, jobs + kJobList + 8u);
}

void WaitEmptyRenderPass(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kTakenOffset = 0x94Cu;
  constexpr auto kSpin = std::chrono::microseconds(20);
  constexpr auto kYield = std::chrono::microseconds(200);
  constexpr auto kStep = std::chrono::microseconds(50);
  constexpr auto kMaxWait = std::chrono::milliseconds(1);

  static thread_local uint32_t t_last_taken = 0xFFFFFFFFu;
  static thread_local Clock::time_point t_idle_start{};

  const uint32_t render = ctx.r31.u32;
  if (!ValidGuestPtr(render)) return;
  const uint32_t taken = LoadBe32Volatile(base, render + kTakenOffset);
  auto now = Clock::now();
  if (taken != t_last_taken) {
    t_last_taken = taken;
    t_idle_start = now;
  }
  const auto idle = now - t_idle_start;
  if (idle < kSpin) return;
  if (idle < kYield) {
    rex::thread::MaybeYield();
    return;
  }
  if (RenderEmptyPassWorkReady(base, render)) return;

  const auto deadline = now + kMaxWait;
  while (now < deadline) {
    rex::thread::Sleep(kStep);
    now = Clock::now();
    if (RenderEmptyPassWorkReady(base, render)) break;
  }
}

}  // namespace

extern "C" REX_FUNC(FH1_IMP_RENDER_PASS_END);
extern "C" REX_FUNC(FH1_RENDER_PASS_END) {
  if (REXCVAR_GET(fh1_fix_render_empty_spin) && uint32_t(ctx.lr) == kRenderPassEndLr &&
      ctx.r30.s32 < 0) {
    WaitEmptyRenderPass(ctx, base);
  }
  FH1_IMP_RENDER_PASS_END(ctx, base);
}

// ============================================================================
// 6. Screen Gamma Transition True Termination (FH1RE #259)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_GAMMA_RAMP_SET sub_825FCC28
#define FH1_IMP_GAMMA_RAMP_SET __imp__sub_825FCC28
constexpr uint32_t kGammaTransitionLr = 0x825FCDF8u;
#else
#define FH1_GAMMA_RAMP_SET sub_82586BB0
#define FH1_IMP_GAMMA_RAMP_SET __imp__sub_82586BB0
constexpr uint32_t kGammaTransitionLr = 0x82586D80u;
#endif

extern "C" REX_FUNC(FH1_IMP_GAMMA_RAMP_SET);
extern "C" REX_FUNC(FH1_GAMMA_RAMP_SET) {
  constexpr uint32_t kGammaStartOffset = 0x16E0u;
  const bool done = REXCVAR_GET(fh1_fix_gamma_transition) &&
                    uint32_t(ctx.lr) == kGammaTransitionLr && ctx.f30.f64 >= 1.0;
  const uint32_t render = ctx.r3.u32;
  FH1_IMP_GAMMA_RAMP_SET(ctx, base);
  if (done && ValidGuestPtr(render)) {
    std::memset(forza::GuestPtr(base, render + kGammaStartOffset), 0, 8);
  }
}

// ============================================================================
// 7. Teleport Reported Velocity Refresh (FH1RE #349)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_VEHICLE_TELEPORT sub_82525C98
#define FH1_IMP_VEHICLE_TELEPORT __imp__sub_82525C98
constexpr uint32_t kCarGetVelocityAddr = 0x82DDED58u;
constexpr uint32_t kCarSetVelocityAddr = 0x82DEC860u;
#else
#define FH1_VEHICLE_TELEPORT sub_824B87A8
#define FH1_IMP_VEHICLE_TELEPORT __imp__sub_824B87A8
constexpr uint32_t kCarGetVelocityAddr = 0x82D1CE18u;
constexpr uint32_t kCarSetVelocityAddr = 0x82D2A788u;
#endif

extern "C" REX_FUNC(FH1_IMP_VEHICLE_TELEPORT);
extern "C" REX_FUNC(FH1_VEHICLE_TELEPORT) {
  const uint32_t vehicle = ctx.r3.u32;
  FH1_IMP_VEHICLE_TELEPORT(ctx, base);
  if (!REXCVAR_GET(fh1_fix_teleport_velocity) || !ValidGuestPtr(vehicle)) return;

  constexpr uint32_t kVehicleCarOffset = 0x2D90u;
  constexpr uint32_t kGetVelSlot = 83u * 4u;
  constexpr uint32_t kSetVelSlot = 84u * 4u;
  const uint32_t car = LoadBe32(base, vehicle + kVehicleCarOffset);
  if (!ValidGuestPtr(car)) return;
  const uint32_t vtable = LoadBe32(base, car);
  if (!ValidGuestPtr(vtable)) return;
  if (LoadBe32(base, vtable + kGetVelSlot) != kCarGetVelocityAddr ||
      LoadBe32(base, vtable + kSetVelSlot) != kCarSetVelocityAddr) {
    return;
  }
  const uint32_t state = car - 0xA10u;
  const uint32_t reported = car + 0xB10u;
  std::memcpy(forza::GuestPtr(base, reported), forza::GuestPtr(base, state), 16);
}

// ============================================================================
// 8. Map Entity Frame-Time Halving Below 30 FPS (FH1RE #263)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_MAP_ACTIVITIES sub_825D2528
#define FH1_IMP_MAP_ACTIVITIES __imp__sub_825D2528
#define FH1_MAP_BARN_FINDS sub_825CBBD8
#define FH1_IMP_MAP_BARN_FINDS __imp__sub_825CBBD8
#else
#define FH1_MAP_ACTIVITIES sub_8255DE80
#define FH1_IMP_MAP_ACTIVITIES __imp__sub_8255DE80
#define FH1_MAP_BARN_FINDS sub_825581E8
#define FH1_IMP_MAP_BARN_FINDS __imp__sub_825581E8
#endif

namespace {

using GuestFn = void (*)(PPCContext&, uint8_t*);

void StepMapEntitiesInHalves(PPCContext& ctx, uint8_t* base, GuestFn original) {
  constexpr double kLongestStep = double(1.0f / 30.0f);
  const double dt = ctx.f1.f64;
  if (!REXCVAR_GET(fh1_fix_map_entity_time) || !(dt > kLongestStep)) {
    original(ctx, base);
    return;
  }
  const uint64_t self = ctx.r3.u64;
  const uint64_t saved_lr = ctx.lr;
  const double half = double(float(dt * 0.5));
  ctx.f1.f64 = half;
  original(ctx, base);
  ctx.r3.u64 = self;
  ctx.lr = saved_lr;
  ctx.f1.f64 = half;
  original(ctx, base);
}

}  // namespace

extern "C" REX_FUNC(FH1_IMP_MAP_ACTIVITIES);
extern "C" REX_FUNC(FH1_MAP_ACTIVITIES) {
  StepMapEntitiesInHalves(ctx, base, FH1_IMP_MAP_ACTIVITIES);
}

extern "C" REX_FUNC(FH1_IMP_MAP_BARN_FINDS);
extern "C" REX_FUNC(FH1_MAP_BARN_FINDS) {
  StepMapEntitiesInHalves(ctx, base, FH1_IMP_MAP_BARN_FINDS);
}

// ============================================================================
// 9. Garage Auto-Orbit & Showroom Animated Camera Speed (FH1RE #243)
// ============================================================================
#if FH1_IS_TITLE_UPDATE_V4
#define FH1_UI_TIMER sub_8249E390
#define FH1_GARAGE_ORBIT sub_826EFFC8
#define FH1_IMP_GARAGE_ORBIT __imp__sub_826EFFC8
#define FH1_CAM_ANIM_1 sub_829128B8
#define FH1_IMP_CAM_ANIM_1 __imp__sub_829128B8
#define FH1_CAM_ANIM_2 sub_82913530
#define FH1_IMP_CAM_ANIM_2 __imp__sub_82913530
constexpr uint32_t kGarageOrbitLr = 0x826FD0D8u;
constexpr uint32_t kCamAnimLr = 0x826F2974u;
#else
#define FH1_UI_TIMER sub_8246EBB8
#define FH1_GARAGE_ORBIT sub_82647B78
#define FH1_IMP_GARAGE_ORBIT __imp__sub_82647B78
#define FH1_CAM_ANIM_1 sub_82862170
#define FH1_IMP_CAM_ANIM_1 __imp__sub_82862170
#define FH1_CAM_ANIM_2 sub_82862CD0
#define FH1_IMP_CAM_ANIM_2 __imp__sub_82862CD0
constexpr uint32_t kGarageOrbitLr = 0x82653588u;
constexpr uint32_t kCamAnimLr = 0x826499D4u;
#endif

namespace {

float CorrectGarageOrbitAngle(float angle, double dt) {
  constexpr double kMaxOrbitStep = 0.25;
  if (!std::isfinite(dt) || dt < 0.0 || dt > kMaxOrbitStep) return angle;
  constexpr double kStep = 0.001745329238474369;  // 0.1 deg in radians
  constexpr double kTurn = 6.283185307179586;
  double corrected = std::fmod(angle - kStep + kStep * 30.0 * dt, kTurn);
  if (corrected < 0.0) corrected += kTurn;
  return float(corrected);
}

double AnimatedCameraDelta(uint32_t camera, double initial) {
  static std::mutex mutex;
  static std::unordered_map<uint32_t, Clock::time_point> clocks;
  const auto now = Clock::now();
  std::lock_guard<std::mutex> lock(mutex);
  if (clocks.size() > 64) clocks.clear();
  auto [it, inserted] = clocks.try_emplace(camera, now);
  const double dt = std::chrono::duration<double>(now - it->second).count();
  it->second = now;
  return (inserted || dt > 0.25) ? initial : dt;
}

}  // namespace

extern "C" REX_FUNC(FH1_UI_TIMER);
extern "C" REX_FUNC(FH1_IMP_GARAGE_ORBIT);
extern "C" REX_FUNC(FH1_GARAGE_ORBIT) {
  if (REXCVAR_GET(fh1_fix_garage_camera) && uint32_t(ctx.lr) == kGarageOrbitLr) {
    const uint32_t camera = ctx.r3.u32;
    if (ValidGuestPtr(camera) && LoadBe32(base, camera + 0x150u) == 2u) {
      const uint32_t timer_obj = LoadBe32(base, camera + 0x70u);
      if (ValidGuestPtr(timer_obj)) {
        PPCContext timer = ctx;
        timer.r1.u64 = ctx.r1.u32 - 0x400u;
        timer.r3.u64 = timer_obj;
        FH1_UI_TIMER(timer, base);
        const double dt = timer.f1.f64;
        StoreBeFloat(base, camera + 0x80u,
                     CorrectGarageOrbitAngle(LoadBeFloat(base, camera + 0x80u), dt));
      }
    }
  }
  FH1_IMP_GARAGE_ORBIT(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_CAM_ANIM_1);
extern "C" REX_FUNC(FH1_CAM_ANIM_1) {
  if (REXCVAR_GET(fh1_fix_garage_camera) && uint32_t(ctx.lr) == kCamAnimLr) {
    ctx.f1.f64 = AnimatedCameraDelta(ctx.r3.u32, ctx.f1.f64);
  }
  FH1_IMP_CAM_ANIM_1(ctx, base);
}

extern "C" REX_FUNC(FH1_IMP_CAM_ANIM_2);
extern "C" REX_FUNC(FH1_CAM_ANIM_2) {
  if (REXCVAR_GET(fh1_fix_garage_camera) && uint32_t(ctx.lr) == kCamAnimLr) {
    ctx.f1.f64 = AnimatedCameraDelta(ctx.r3.u32, ctx.f1.f64);
  }
  FH1_IMP_CAM_ANIM_2(ctx, base);
}
