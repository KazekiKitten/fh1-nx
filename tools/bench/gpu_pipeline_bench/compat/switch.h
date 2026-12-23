// Thin Linux compatibility shim for Switch/libnx types and timing used by FH1-nx production TUs.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <pthread.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t Result;
typedef uint32_t Handle;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;
typedef uint8_t u8;
typedef uint16_t u16;

#ifndef R_SUCCEEDED
#define R_SUCCEEDED(res) ((res) == 0)
#endif
#ifndef R_FAILED
#define R_FAILED(res) ((res) != 0)
#endif

#ifndef CUR_THREAD_HANDLE
#define CUR_THREAD_HANDLE ((Handle)0xFFFF8000u)
#endif

#ifndef BIT
#define BIT(n) (1ULL << (n))
#endif

enum InfoType {
  InfoType_CoreMask = 0,
  InfoType_PriorityMask = 1,
  InfoType_AliasRegionAddress = 2,
  InfoType_AliasRegionSize = 3,
  InfoType_HeapRegionAddress = 4,
  InfoType_HeapRegionSize = 5,
  InfoType_TotalMemorySize = 6,
  InfoType_UsedMemorySize = 7,
  InfoType_ThreadTickCount = 17,
};

enum AppletOperationMode {
  AppletOperationMode_Handheld = 0,
  AppletOperationMode_Console = 1,
};

static inline AppletOperationMode appletGetOperationMode(void) {
  return AppletOperationMode_Handheld;
}

typedef struct NWindow NWindow;
static inline NWindow* nwindowGetDefault(void) { return nullptr; }

// Switch hardware tick runs at 19.2 MHz; map directly to CLOCK_MONOTONIC ns so armTicksToNs is exact.
static inline uint64_t armGetSystemTick(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static inline uint64_t armTicksToNs(uint64_t tick) {
  return tick;
}

static inline uint64_t armNsToTicks(uint64_t ns) {
  return ns;
}

static inline Result svcGetInfo(uint64_t* out, uint32_t id0, Handle /*handle*/, uint64_t /*id1*/) {
  if (!out) return 1;
  if (id0 == InfoType_ThreadTickCount) {
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    *out = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
    return 0;
  }
  *out = 0;
  return 0;
}

static inline void svcSleepThread(int64_t ns) {
  if (ns <= 0) return;
  struct timespec req;
  req.tv_sec = ns / 1000000000LL;
  req.tv_nsec = ns % 1000000000LL;
  nanosleep(&req, nullptr);
}

static inline Handle threadGetCurHandle(void) {
  return (Handle)(uintptr_t)pthread_self();
}

typedef struct PadState {
  uint64_t buttons;
} PadState;

static inline void padConfigureInput(uint32_t, uint32_t) {}
static inline void padInitializeDefault(PadState* pad) { if (pad) pad->buttons = 0; }
static inline void padInitializeAny(PadState* pad) { if (pad) pad->buttons = 0; }
static inline void padUpdate(PadState*) {}
static inline uint64_t padGetButtons(const PadState* pad) { return pad ? pad->buttons : 0; }
static inline uint64_t padGetButtonsDown(const PadState*) { return 0; }

enum {
  HidNpadButton_StickL = BIT(4),
  HidNpadButton_StickR = BIT(5),
  HidNpadButton_LStick = BIT(4),
  HidNpadButton_RStick = BIT(5),
  HidNpadButton_Plus = BIT(10),
  HidNpadButton_Minus = BIT(11),
};

static inline void dcacheFlush(const void*, size_t) {}
static inline void dcacheClean(const void*, size_t) {}
static inline void dcacheInvalidate(void*, size_t) {}

static inline void consoleUpdate(void*) {}

extern char* fake_heap_end;

#ifdef __cplusplus
}
#endif
