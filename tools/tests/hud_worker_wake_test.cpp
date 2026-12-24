// FH1-nx host test: a wake sent to a HUD worker that is only slow makes one frame lose its HUD (issue 18).
//
// Model of the title's two lists a step (sub_8257DFE8 publishes the worker's first), its render pass (sub_8259F3E8) and its HUD
// worker (sub_82472908), 1 ms a tick. The slot wait is the host's (FfcbSlotWaitBody): 2 ms slices, a wake after a slice when the
// policy allows it. `old_policy` is the code before hud_worker_wake.h: a wake after every slice.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>

#include "hud_worker_wake.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {

struct List { int id; int slots; };  // slots: how many HUD command buffers the step opens (0: no HUD on screen)

struct Model {
  bool old_policy;
  int latency = 0, build = 1;  // ms from the event to the worker running, ms of a drawn HUD (a skipped list takes 0)
  int tail = 1;                // ms from the worker's done event to the next pass writing the skip flag
  std::deque<List> hud_list;   // +0xB00
  std::deque<int> slots;       // filled slots in ring order: the step's id, or 0 when the list was skipped (nothing drawn)
  bool start_event = false, done_event = false, skip_flag = false, kicked = false;
  enum { kWaiting, kWaking, kBuilding } state = kWaiting;
  int left = 0, wakes = 0;
  bool building_skip = false, have = false;
  List cur{};
  fh1::HudWorkerLoops loops;
  fh1::HudWakeGate gate;

  explicit Model(bool old) : old_policy(old) { loops.waits = 1; }

  void Tick() {
    if (state == kWaiting && start_event) {
      start_event = false;
      state = kWaking;
      left = latency;
    }
    if (state == kWaking && left-- <= 0) {
      ++loops.starts;
      building_skip = skip_flag;
      have = !hud_list.empty();
      if (have) { cur = hud_list.front(); hud_list.pop_front(); }
      state = kBuilding;
      left = have && !building_skip ? build : 0;
    }
    if (state == kBuilding && left-- <= 0) {
      for (int i = 0; have && i < cur.slots; ++i) slots.push_back(building_skip ? 0 : cur.id);
      done_event = true;
      ++loops.waits;
      state = kWaiting;
      if (start_event) {  // set while it worked: the wait returns at once, it never slept
        start_event = false;
        state = kWaking;
        left = 0;
      }
    }
  }

  // One render pass over a step with `n` slots; returns what the last slot holds, or -1 if it never comes.
  int Pass(bool skip, int n, bool kick = true, int before_slot = 0) {
    skip_flag = skip;
    kicked = false;
    gate.BeginPass(loops);
    if (kick) kicked = start_event = true;
    for (int i = 0; i < before_slot; ++i) Tick();
    int got = -1;
    for (int k = 0; k < n; ++k) {
      for (int slice = 0; slots.empty(); ++slice) {
        if (slice > 1000) return -1;
        Tick();
        Tick();
        if (slots.empty() && (old_policy || gate.MayWake(loops, kicked))) { start_event = true; ++wakes; }
      }
      got = slots.front();
      slots.pop_front();
    }
    while (kick && !done_event) Tick();
    done_event = false;
    for (int i = 0; i < tail; ++i) Tick();
    return got;
  }
};

// The step 2 is skipped (step 3 is already published) and the worker needs 5 ms to get a core.
void SkippedPassWithSleepyWorker(bool old_policy, int expected) {
  Model m(old_policy);
  m.hud_list = {{1, 1}};
  CHECK(m.Pass(false, 1, true, 10) == 1);
  m.hud_list = {{2, 1}, {3, 1}};
  m.latency = 5;
  m.Pass(true, 1);
  m.latency = 0;
  CHECK(m.Pass(false, 1, true, 10) == expected);
}

// The HUD of step 1 takes 7 ms while steps 2 and 3 are published; step 2 is skipped.
void SlowBuildThenSkip(bool old_policy, int expected) {
  Model m(old_policy);
  m.hud_list = {{1, 1}, {2, 1}, {3, 1}};
  m.build = 7;
  CHECK(m.Pass(false, 1) == 1);
  m.Pass(true, 1);
  CHECK(m.Pass(false, 1) == expected);
}

// #512, what the wake is for: the worker is a list behind (or was not kicked), so the slot never comes by itself.
void StuckWorkerIsStillWoken(bool old_policy) {
  Model behind(old_policy);
  behind.hud_list = {{1, 0}, {2, 1}};
  CHECK(behind.Pass(false, 1) == 2);
  CHECK(behind.wakes >= 1);
  Model not_kicked(old_policy);
  not_kicked.hud_list = {{1, 1}};
  CHECK(not_kicked.Pass(false, 1, false) == 1);
  Model far_behind(old_policy);
  far_behind.hud_list = {{1, 0}, {2, 0}, {3, 0}, {4, 2}};
  far_behind.latency = 3;
  CHECK(far_behind.Pass(false, 2) == 4);
}

// Random worker delays, HUD costs, slots a step and skipped steps. Returns the drawn frames whose HUD is empty or another step's.
int Fuzz(bool old_policy, unsigned seed, int& wakes) {
  std::mt19937 rng(seed);
  Model m(old_policy);
  std::deque<List> render_list;
  int id = 0, bad = 0;
  for (int pass = 0; pass < 20000; ++pass) {
    const int ahead = rng() % 4 == 0 ? 2 : 1;
    while (int(render_list.size()) < ahead) {
      const List l{++id, 1 + int(rng() % 3)};
      m.hud_list.push_back(l);
      render_list.push_back(l);
    }
    const bool skip = render_list.size() > 1;
    const List l = render_list.front();
    render_list.pop_front();
    m.latency = rng() % 8 == 0 ? int(rng() % 12) : 0;
    m.build = 1 + int(rng() % 9);
    m.tail = int(rng() % 3);
    const int got = m.Pass(skip, l.slots, true, skip ? 0 : int(rng() % 8));
    CHECK(got != -1);
    if (!skip) bad += got != l.id;
  }
  wakes = m.wakes;
  return bad;
}

}  // namespace

int main() {
  SkippedPassWithSleepyWorker(true, 0);  // the old wake: the drawn step has an empty HUD
  SkippedPassWithSleepyWorker(false, 3);
  SlowBuildThenSkip(true, 0);
  SlowBuildThenSkip(false, 3);
  StuckWorkerIsStillWoken(true);
  StuckWorkerIsStillWoken(false);
  int old_wakes = 0, new_wakes = 0, old_bad = 0;
  for (unsigned seed = 1; seed <= 10; ++seed) {
    int w = 0;
    old_bad += Fuzz(true, seed, w);
    old_wakes += w;
    CHECK(Fuzz(false, seed, w) == 0);
    new_wakes += w;
  }
  CHECK(old_bad > 0);
  CHECK(new_wakes == 0);
  std::printf("hud_worker_wake_test: OK (old wake: %d of 200000 passes with a wrong or empty HUD, %d wakes; new: 0 and 0)\n", old_bad,
              old_wakes);
  return 0;
}
