#pragma once

#include <cstdint>

namespace pinyon_shift {

// TOCTOU-proof phantom-lead detector for the simulation step gate (#381).
//
// FH1's render thread calls SleepIdle() only after checking the title's
// simulation->render handoff and finding 0 unread finished steps. Because the
// main thread can execute at most 1 simulation step at a time, at most 1 step
// can truly be in flight when Render is idle. Any StepLead() > 1 is phantom
// drift from an earlier overwritten/skipped step, which would otherwise
// silently turn lead=2 into effective lead=1 (zero-overlap Main+Render
// ping-pong).
//
// A single SleepIdle() observation is subject to a priority-preemption TOCTOU:
// Render (prio 0x2D) can see an empty handoff, be preempted by Main (prio 0x2B)
// finishing step N and starting step N+1 (raising StepLead to 2), and then
// enter SleepIdle(). Requiring TWO consecutive SleepIdle() observations with
// the exact same (steps, swaps) counters eliminates that race completely:
// - If Main published step N before poll #1, Render consumes it before poll #2
//   and never calls SleepIdle() again with the same swaps.
// - If Render reaches poll #2 with unchanged (steps, swaps), steps was already
//   at its current value before Render's second handoff check proved 0 unread
//   finished steps, so at most 1 step (the currently running one) is in flight.
struct RenderIdleRealignTracker {
  bool armed = false;
  uint64_t armed_steps = 0;
  uint64_t armed_swaps = 0;

  void Disarm() { armed = false; }

  bool IsArmedFor(uint64_t steps, uint64_t swaps) const {
    return armed && armed_steps == steps && armed_swaps == swaps;
  }

  void Arm(uint64_t steps, uint64_t swaps) {
    armed = true;
    armed_steps = steps;
    armed_swaps = swaps;
  }

  // Single-step state transition (used both by tests and under g_step_gate_mutex
  // after verifying the fast path). Returns the base increment (lead - 1) > 0
  // only when a second consecutive observation matches (steps, swaps) with
  // lead > 1; otherwise returns 0.
  int64_t Observe(uint64_t steps, uint64_t swaps, int64_t lead) {
    if (lead <= 1) {
      armed = false;
      return 0;
    }
    if (armed && armed_steps == steps && armed_swaps == swaps) {
      armed = false;
      return lead - 1;
    }
    armed = true;
    armed_steps = steps;
    armed_swaps = swaps;
    return 0;
  }
};

}  // namespace pinyon_shift
