// FH1-nx: analog L2/R2 from Controller ToolBox (CTB, thirdparty/ctb-client): DualSense and DualShock 4 through its
// Mission Control (Bluetooth) or sys-con (USB). Without CTB nothing is published and ZL/ZR work as before.
//
// The reads are on their own thread: they are usually shared memory, but can fall back to synchronous IPC and even
// reconnect (which touches the SD card), and the SDK's Poll, on the guest thread, must not block. The library is not
// thread-safe either, so that thread is the only one that calls it.
//
// Sleep/wake: whether the system tick advances in sleep is unverified; at worst one old sample is used until the
// thread's next read (a few ms). The 100 ms age check covers a stuck thread; a CTB sysmodule that stops is only
// noticed by the library's own heartbeat (about 3 s).
//
// The library remembers which Bluetooth pad is on each slot until that pad disconnects, so pads reordered while
// connected would be read on the wrong slot: the thread watches the slots' pad ids and restarts the library.

#include "fh1_ctb_triggers.h"

#include <atomic>
#include <cstdint>

#include <switch.h>

#include <rex/cvar.h>
#include <rex/input/switch/analog_trigger_provider.h>
#include <rex/input/switch/analog_triggers.h>
#include <rex/logging.h>

#include "mctrig.h"

extern "C" int RexSwitchSystemCore(void);  // the SDK's core/threading_switch.h

REXCVAR_DEFINE_BOOL(input_ctb_triggers, true, "Input",
                    "Analog L2/R2 from DualSense and DualShock 4 through Controller ToolBox (CTB); ZL/ZR without it");

namespace fh1nx::ctb {
namespace {

constexpr uint32_t kSlots = 4;  // players 1-4 (CTB has no analog data for handheld)
constexpr uint64_t kReadEveryNs = 4'000'000;
constexpr uint64_t kOffSleepNs = 50'000'000;
constexpr uint64_t kRetryEveryS = 5;
// Below the audio output, the Audio Worker and the mixer (0x2A, 0x2B, 0x2D), above the game's threads (up to 0x3B), so
// they do not keep it off its core; it sleeps almost all the time.
constexpr int kPriority = 0x2E;

struct Slot {
  std::atomic<uint32_t> value{0};  // connected | left << 8 | right << 16
  std::atomic<uint64_t> read_tick{0};
};

Slot g_slots[kSlots];
std::atomic<bool> g_stop{false};
Thread g_thread{};
bool g_thread_started = false;

void Clear() {
  for (Slot& slot : g_slots) slot.value.store(0, std::memory_order_relaxed);
}

struct PadIds {
  s32 count = 0;
  u64 id[2]{};  // a Joy-Con pair has two
};

// Whether a slot that had pads now has other ones, or none. A failed call leaves the slot as it was.
bool PadsMoved(PadIds (&seen)[kSlots]) {
  bool moved = false;
  for (uint32_t i = 0; i < kSlots; ++i) {
    HidsysUniquePadId pads[2]{};
    s32 total = 0;
    const auto npad = static_cast<HidNpadIdType>(HidNpadIdType_No1 + i);
    if (R_FAILED(hidsysGetUniquePadsFromNpad(npad, pads, 2, &total))) continue;
    PadIds now;
    now.count = total < 0 ? 0 : total > 2 ? 2 : total;
    for (s32 p = 0; p < now.count; ++p) now.id[p] = pads[p].id;
    const PadIds& was = seen[i];
    if (was.count != 0 && (was.count != now.count || was.id[0] != now.id[0] || was.id[1] != now.id[1])) moved = true;
    seen[i] = now;
  }
  return moved;
}

void ReadSlots() {
  for (uint32_t i = 0; i < kSlots; ++i) {
    McTrigState state{};
    const Result rc = mctrigGetForNpad(static_cast<HidNpadIdType>(HidNpadIdType_No1 + i), &state);
    uint32_t value = 0;
    if (R_SUCCEEDED(rc) && state.connected) {
      value = 1u | (uint32_t{state.left} >> 8) << 8 | (uint32_t{state.right} >> 8) << 16;
    }
    g_slots[i].value.store(value, std::memory_order_relaxed);
    g_slots[i].read_tick.store(armGetSystemTick(), std::memory_order_release);
  }
}

void Worker(void*) {
  bool initialised = false;
  bool said_found = false;
  bool said_missing = false;
  bool have_hidsys = false;
  PadIds seen[kSlots];
  uint64_t next_try = 0;
  uint64_t next_pad_check = 0;
  while (!g_stop.load(std::memory_order_relaxed)) {
    if (!REXCVAR_GET(input_ctb_triggers)) {
      Clear();
      svcSleepThread(kOffSleepNs);
      continue;
    }
    if (!initialised) {
      // The library does not retry by itself. Short sleeps in between, so Stop does not wait for the next try.
      if (armGetSystemTick() >= next_try) {
        initialised = R_SUCCEEDED(mctrigInitialize());
        if (initialised) {
          if (!said_found) {
            said_found = true;
            REXLOG_INFO("[ctb] Controller ToolBox found (Mission Control: {}, sys-con: {})",
                        mctrigHasMissionControl() ? "yes" : "no", mctrigHasSysCon() ? "yes" : "no");
          }
        } else {
          next_try = armGetSystemTick() + armGetSystemTickFreq() * kRetryEveryS;
          if (!said_missing) {
            said_missing = true;
            REXLOG_INFO("[ctb] Controller ToolBox not found: ZL/ZR stay on/off");
          }
        }
      }
      if (!initialised) {
        svcSleepThread(kOffSleepNs);
        continue;
      }
    }
    if (armGetSystemTick() >= next_pad_check) {
      next_pad_check = armGetSystemTick() + armGetSystemTickFreq() / 2;  // 500 ms
      if (mctrigHasMissionControl()) {
        // Our own reference (libnx counts them), apart from the library's.
        if (!have_hidsys) have_hidsys = R_SUCCEEDED(hidsysInitialize());
        if (have_hidsys && PadsMoved(seen)) {
          Clear();
          mctrigExit();
          initialised = false;
          next_try = 0;  // initialised again at once
          continue;
        }
      }
    }
    ReadSlots();
    svcSleepThread(kReadEveryNs);
  }
  Clear();
  if (initialised) mctrigExit();
  if (have_hidsys) hidsysExit();
}

bool Provide(uint32_t npad_id, uint8_t* left, uint8_t* right) {
  if (!REXCVAR_GET(input_ctb_triggers)) return false;
  const uint32_t i = npad_id - HidNpadIdType_No1;
  if (i >= kSlots) return false;
  const uint64_t tick = g_slots[i].read_tick.load(std::memory_order_acquire);
  const uint64_t max_age = armGetSystemTickFreq() / 10;  // 100 ms
  if (!rex::input::nx::IsFreshSample(armGetSystemTick(), tick, max_age)) return false;
  const uint32_t value = g_slots[i].value.load(std::memory_order_relaxed);
  if (!(value & 1u)) return false;
  *left = static_cast<uint8_t>(value >> 8);
  *right = static_cast<uint8_t>(value >> 16);
  return true;
}

Result StartThread(int core) {
  Result rc = threadCreate(&g_thread, Worker, nullptr, nullptr, 64 * 1024, kPriority, core);
  if (R_SUCCEEDED(rc)) {
    rc = threadStart(&g_thread);
    if (R_FAILED(rc)) threadClose(&g_thread);
  }
  return rc;
}

}  // namespace

void Start() {
  if (g_thread_started) return;
  g_stop.store(false, std::memory_order_relaxed);
  // The system core when the SDK has one (four cores granted), else the process's default core (-2).
  const int system_core = RexSwitchSystemCore();
  Result rc = StartThread(system_core >= 0 ? system_core : -2);
  if (R_FAILED(rc) && system_core >= 0) rc = StartThread(-2);
  if (R_FAILED(rc)) {
    REXLOG_WARN("[ctb] no thread for the analog triggers (0x{:X})", rc);
    return;
  }
  g_thread_started = true;
  rex::input::nx::SetAnalogTriggerProvider(Provide);
}

void Stop() {
  rex::input::nx::SetAnalogTriggerProvider(nullptr);
  if (!g_thread_started) return;
  g_stop.store(true, std::memory_order_relaxed);
  threadWaitForExit(&g_thread);
  threadClose(&g_thread);
  g_thread_started = false;
}

}  // namespace fh1nx::ctb
