#!/usr/bin/env bash
# Linux host test with the LSFG bench's renderer shim and the pipeline bench's mock GPU.
set -euo pipefail
cd "$(dirname "$0")/../.."
out="${TMPDIR:-/tmp}/fh1nx_lsfg_present_test"
mkdir -p "$out"
cp "${DEKO3D_INCLUDE:-${DEVKITPRO:-/opt/devkitpro}/libnx/include}/deko3d.h" "$out/"
cp src/renderer/fh1_dk_lsfg.cpp "$out/"
for header in fh1_ajustes_graficos fh1_dk_compilador fh1_dk_nucleo; do
  echo '#include "bench.h"' > "$out/$header.h"
done
cat > "$out/switch.h" <<'SHIM'
#pragma once
#include <chrono>
#include <thread>
struct Thread { std::thread thread; void (*entry)(void*); };
using Result = int;
#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
inline int threadCreate(Thread* t, void (*entry)(void*), void*, void*, int, int, int) {
  t->entry = entry;
  return 0;
}
inline int threadStart(Thread* t) { t->thread = std::thread(t->entry, nullptr); return 0; }
inline void threadWaitForExit(Thread* t) { t->thread.join(); }
inline void threadClose(Thread*) {}
inline void svcSleepThread(int64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }
inline uint64_t armGetSystemTick() { return std::chrono::steady_clock::now().time_since_epoch().count(); }
inline uint64_t armTicksToNs(uint64_t ticks) { return ticks; }
SHIM

L=thirdparty/lsfg-deko3d
g++ -std=c++20 -O1 -Wall -Wno-deprecated-declarations -pthread \
  -I"$out" -Itools/lsfg_bench/shim -Isrc/renderer -I"$L/include" -Ithirdparty/reblue-XenosRecomp/thirdparty/xxHash \
  tools/tests/lsfg_present_test.cpp tools/bench/gpu_pipeline_bench/mock_deko3d.cpp "$L"/src/*.cpp \
  -Wl,--wrap=dkQueueIsInErrorState,--wrap=dkQueueSignalFence,--wrap=dkQueueFlush,--wrap=dkQueuePresentImage,--wrap=dkFenceWait \
  -o "$out/test"
timeout 15 "$out/test"
