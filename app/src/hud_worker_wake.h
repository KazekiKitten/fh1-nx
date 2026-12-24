#pragma once

#include <atomic>
#include <cstdint>

namespace fh1 {

// When the render thread may wake the HUD worker by hand (#512) while it waits for a HUD command-buffer slot.
//
// The title publishes every main-loop step as two lists: one for the render thread (render object +0x9D8) and one for the HUD
// worker (+0xB00). Each render pass takes one list and kicks the worker once (event +0x1A0C), and each kick makes the worker take
// one list, drawn or skipped as the flag at +0x1A1C says at that moment. A skipped list still opens and closes its slots but
// draws nothing into them. So a wake while the worker is only slow (its kick not scheduled yet, or its loop still running) makes it
// take the NEXT step's list as well: when the pass skips a step, the drawn step after it gets an empty slot, one frame with no HUD.
//
// Only a worker that has done this pass's kick and sleeps again can need a wake, so that is what this checks.
struct HudWorkerLoops {
  std::atomic<uint32_t> waits{0};   // the worker went to wait for its start event
  std::atomic<uint32_t> starts{0};  // that wait returned: a loop started
};

// One per render thread.
class HudWakeGate {
 public:
  // At the start of a render pass: the previous pass waited for the worker, so its loop has started by now.
  void BeginPass(const HudWorkerLoops& loops) {
    base_ = loops.starts.load(std::memory_order_acquire);
    woken_ = idle_ = false;
  }

  // After a slice of the slot wait timed out. `kicked`: this pass has set the worker's start event.
  bool MayWake(const HudWorkerLoops& loops, bool kicked) {
    const uint32_t starts = loops.starts.load(std::memory_order_acquire);
    const uint32_t waits = loops.waits.load(std::memory_order_acquire);
    if (waits != starts + 1 || ((kicked || woken_) && starts == base_)) {
      idle_ = false;
      return false;
    }
    // The worker can have filled the slot just before it went to sleep: wait one more slice before believing it did not.
    if (!idle_) {
      idle_ = true;
      return false;
    }
    base_ = starts;
    woken_ = true;
    idle_ = false;
    return true;
  }

 private:
  uint32_t base_ = 0;   // the worker's loops before the last start event of this pass
  bool woken_ = false;  // that event was ours
  bool idle_ = false;   // the last slice already ended with the worker asleep
};

}  // namespace fh1
