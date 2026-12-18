// FH1-nx host test: TOCTOU-proof step_gate phantom-lead realignment (P0).
#include <cassert>
#include <cstdint>
#include <cstdio>

#include "step_gate_realign.h"

namespace {

struct SimGate {
  uint64_t steps = 0;
  uint64_t swaps = 0;
  int64_t base = 0;
  int lead_limit = 2;
  bool held = false;
  uint64_t realigns = 0;
  uint64_t idle_raises = 0;
  pinyon_shift::RenderIdleRealignTracker tracker;

  int64_t Lead() const { return int64_t(steps) - int64_t(swaps) - base; }

  // Mirrors PinyonShiftGateSimulationStep vblank decision.
  bool VblankRaise() {
    int64_t lead = Lead();
    if (lead < 0) {
      base += lead;
      lead = 0;
    }
    if (lead >= lead_limit) {
      held = true;
      return false;
    }
    held = false;
    return true;
  }

  void MainStartStep() { ++steps; }

  bool RenderSwap() {
    ++swaps;
    if (held && Lead() < lead_limit) {
      held = false;
      return true;
    }
    return false;
  }

  // Mirrors PinyonShiftNoteRenderIdle().
  bool RenderIdlePoll() {
    const int64_t fast_lead = Lead();
    if (fast_lead <= 1) {
      tracker.Disarm();
      if (!held) return false;
    } else if (!tracker.IsArmedFor(steps, swaps)) {
      tracker.Arm(steps, swaps);
      return false;
    }
    int64_t lead = Lead();
    if (const int64_t delta = tracker.Observe(steps, swaps, lead); delta > 0) {
      base += delta;
      ++realigns;
      lead -= delta;
    }
    if (held && lead < lead_limit) {
      held = false;
      ++idle_raises;
      return true;
    }
    return false;
  }
};

void TestSteadyStateNeverRealigns() {
  SimGate g;
  g.MainStartStep();  // step 1
  for (int i = 0; i < 100; ++i) {
    assert(g.Lead() == 1);
    // Render finishes previous step, Main runs next step in parallel.
    assert(g.VblankRaise());
    g.MainStartStep();  // lead == 2 while Render draws previous
    assert(g.Lead() == 2);
    assert(!g.VblankRaise());  // held at lead == 2
    assert(g.RenderSwap());    // swap releases held raise, lead drops to 1
    assert(g.Lead() == 1);
    // Render briefly polls idle while Main finishes current step.
    assert(!g.RenderIdlePoll());
    assert(!g.RenderIdlePoll());
    assert(g.realigns == 0);
  }
}

void TestToctouPreemptionRaceDoesNotFalseRealign() {
  SimGate g;
  g.steps = 100;
  g.swaps = 99;
  g.base = 0;
  assert(g.Lead() == 1);

  // Render checks handoff (empty), gets preempted by Main publishing step 100
  // and starting step 101 (steps=101, lead=2).
  g.MainStartStep();
  assert(g.Lead() == 2);

  // Poll #1 enters SleepIdle with (101, 99, lead=2): MUST arm only, NOT realign!
  assert(!g.RenderIdlePoll());
  assert(g.realigns == 0);
  assert(g.base == 0);
  assert(g.tracker.IsArmedFor(101, 99));

  // Render wakes, consumes step 100 from handoff, swaps -> swaps=100, lead=1.
  g.RenderSwap();
  assert(g.Lead() == 1);

  // Even if another TOCTOU preemption happens on the very next frame:
  g.MainStartStep();  // steps=102, swaps=100, lead=2
  assert(!g.RenderIdlePoll());
  assert(g.realigns == 0);
  assert(g.base == 0);
}

void TestOverwrittenStepDriftRealignsOnSecondIdlePoll() {
  SimGate g;
  // After loading/menu, lead == 0.
  g.steps = 50;
  g.swaps = 50;
  g.base = 0;

  // Step 51 runs, then before Render wakes, vblank raises Step 52, which
  // overwrites Step 51 in FH1's single-slot handoff.
  assert(g.VblankRaise());
  g.MainStartStep();  // 51, lead=1
  assert(g.VblankRaise());
  g.MainStartStep();  // 52, lead=2 (Step 51 overwritten!)

  // Render wakes, draws Step 52, swaps -> swaps=51, lead=1.
  g.RenderSwap();
  assert(g.VblankRaise());
  g.MainStartStep();  // 53, lead=2 while handoff is EMPTY!

  // Without P0, vblank would hold Step 54 forever at lead=2, causing strict
  // Main+Render ping-pong. With P0, Render enters SleepIdle:
  assert(!g.RenderIdlePoll());  // poll #1 arms (53, 51)
  assert(g.realigns == 0);
  assert(g.Lead() == 2);

  assert(!g.RenderIdlePoll());  // poll #2 confirms unchanged (53, 51) -> realigns!
  assert(g.realigns == 1);
  assert(g.base == 1);
  assert(g.Lead() == 1);

  // Next vblank while Render draws Step 53 now ALLOWS Step 54 -> overlap restored!
  assert(g.VblankRaise());
}

void TestHeldRaiseReleasedWhenRealigned() {
  SimGate g;
  g.steps = 20;
  g.swaps = 18;
  g.base = 0;
  assert(g.Lead() == 2);
  assert(!g.VblankRaise());  // holds step 21
  assert(g.held);

  // Render finds empty handoff twice with unchanged (20, 18).
  assert(!g.RenderIdlePoll());
  assert(g.held);
  assert(g.RenderIdlePoll());  // realigns to lead=1 AND releases held raise!
  assert(!g.held);
  assert(g.realigns == 1);
  assert(g.idle_raises == 1);
  assert(g.Lead() == 1);
}

void TestMultiStepDriftAndLead3() {
  SimGate g;
  g.lead_limit = 3;
  g.steps = 14;
  g.swaps = 10;
  g.base = 0;  // lead == 4 (3 phantom steps)
  assert(!g.RenderIdlePoll());
  assert(g.realigns == 0);
  assert(!g.RenderIdlePoll());
  assert(g.realigns == 1);
  assert(g.Lead() == 1);
  assert(g.base == 3);
}

void TestMainAdvancesBetweenPollsRearmsInsteadOfFiring() {
  SimGate g;
  g.steps = 10;
  g.swaps = 8;
  g.base = 0;  // lead == 2
  assert(!g.RenderIdlePoll());  // armed for (10, 8)
  g.MainStartStep();            // steps=11, lead=3
  assert(!g.RenderIdlePoll());  // mismatch (11, 8) != (10, 8) -> re-arms!
  assert(g.realigns == 0);
  assert(!g.RenderIdlePoll());  // confirmed (11, 8) -> trims lead 3 -> 1
  assert(g.realigns == 1);
  assert(g.Lead() == 1);
}

}  // namespace

int main() {
  TestSteadyStateNeverRealigns();
  TestToctouPreemptionRaceDoesNotFalseRealign();
  TestOverwrittenStepDriftRealignsOnSecondIdlePoll();
  TestHeldRaiseReleasedWhenRealigned();
  TestMultiStepDriftAndLead3();
  TestMainAdvancesBetweenPollsRearmsInsteadOfFiring();
  std::puts("step_gate_realign_test: OK (6/6)");
  return 0;
}
