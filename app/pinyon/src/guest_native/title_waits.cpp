// Title waits that spin (#431).
//
// The render thread's frame function (sub_8259F3E8, v4 sub_826164D0) returns
// early when the simulation has no new frame for it, after rebuilding the
// gamma ramp, reading the time and calling SleepEx(0, TRUE) (the wrapper
// sub_82A6D7D8, v4 sub_82B2A848). The host returns from a zero alertable sleep
// at once, so while the render thread waits for the simulation it runs that
// path back to back: on the Odin it then retired six times the instructions
// of a run without the wait, mostly clock reads, guest memcpy and the gamma
// path. With pinyon_shift_render_idle_sleep_us above zero (200 by default), a
// sleep from that call site first waits that long on a host timer (Windows'
// own alertable SleepEx cannot sleep under a millisecond), then runs the
// original, which delivers any APC that arrived meanwhile, so the title's
// view of the call is unchanged. In-run A/B on the Odin (fh1-race-sustained, 30 fps limit):
// the render thread's CPU fell from 477-839 to 242-253 ms a second, other
// threads unchanged, and frames over 40 ms from 8-13 to 3-4 a run.
//
// The replacement never handles a call itself: it always returns false, so
// guest_native.summary counts every call of the wrapper as declined.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/thread.h>

#include "fh1_guest_address.h"
#include "guest_native/guest_native.h"
#include "pinyon_shift_runtime_hooks.h"

REXCVAR_DEFINE_UINT32(pinyon_shift_render_idle_sleep_us, 200, "Pinyon Shift",
                      "Microseconds the render thread sleeps when it has no new frame to "
                      "draw, instead of yielding and polling again (#431; 0 = the title's own "
                      "spin)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(pinyon_shift_render_idle_wake, true, "Pinyon Shift",
                    "Wake the render thread from SleepIdle immediately when the simulation "
                    "advances, using pinyon_shift_render_idle_sleep_us as a fallback timeout")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace pinyon_shift::guest_native {
namespace {

// Return address of the render frame's idle SleepEx(0, TRUE).
constexpr uint32_t kRenderIdleReturn =
    pinyon_shift::fh1::kTitleUpdateV4 ? 0x82616CD4u : 0x8259FBECu;

std::mutex g_render_wake_mutex;
std::condition_variable g_render_wake_cv;
std::atomic<uint64_t> g_render_wake_epoch{0};
std::atomic<int> g_render_wake_waiters{0};

bool SleepIdle(PPCContext& ctx, uint8_t*) {
  const uint32_t sleep_us = REXCVAR_GET(pinyon_shift_render_idle_sleep_us);
  if (sleep_us && ctx.r3.u32 == 0 && static_cast<uint32_t>(ctx.lr) == kRenderIdleReturn) {
    // Entering SleepIdle proves FH1's render handoff has 0 unread finished steps:
    // realign step_gate if skipped-step drift left StepLead() > 1.
    PinyonShiftNoteRenderIdle();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(sleep_us);
    if (REXCVAR_GET(pinyon_shift_render_idle_wake)) {
      const uint64_t seen = g_render_wake_epoch.load(std::memory_order_seq_cst);
      g_render_wake_waiters.fetch_add(1, std::memory_order_seq_cst);
      struct WaiterGuard {
        ~WaiterGuard() { g_render_wake_waiters.fetch_sub(1, std::memory_order_relaxed); }
      } guard;
      if (g_render_wake_epoch.load(std::memory_order_seq_cst) == seen) {
        std::unique_lock<std::mutex> lock(g_render_wake_mutex);
        g_render_wake_cv.wait_until(lock, deadline, [seen] {
          return g_render_wake_epoch.load(std::memory_order_seq_cst) != seen;
        });
      }
    } else {
      rex::thread::WaitUntil(deadline);
    }
  }
  return false;
}

bool SleepEnabled() { return REXCVAR_GET(pinyon_shift_render_idle_sleep_us) != 0; }

Replacement sleep_replacement = {
    .name = "title.sleep_ex",
    .guest_address = pinyon_shift::fh1::kTitleUpdateV4 ? 0x82B2A848u : 0x82A6D7D8u,
    .guest_code_size = 56,
    .guest_code_fnv1a = 0x55426CA58921F8BEull,
    .returns = kReturnR3,
    .enabled = SleepEnabled,
    .native = SleepIdle,
    .written = nullptr,
};

}  // namespace

void WakeRenderIdle() {
  // seq_cst pairs with SleepIdle's fetch_add(1, seq_cst) on g_render_wake_waiters and seq_cst
  // load on g_render_wake_epoch so a wake cannot be lost while avoiding any mutex lock when the
  // render thread is busy.
  g_render_wake_epoch.fetch_add(1, std::memory_order_seq_cst);
  if (g_render_wake_waiters.load(std::memory_order_seq_cst) > 0) {
    {
      std::lock_guard<std::mutex> lock(g_render_wake_mutex);
    }
    g_render_wake_cv.notify_all();
  }
}

}  // namespace pinyon_shift::guest_native

PINYON_GUEST_NATIVE(82A6D7D8, 82B2A848, ::pinyon_shift::guest_native::sleep_replacement)
