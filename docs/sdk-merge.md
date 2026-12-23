# The SDK for the Switch: ShiftGlue + sa2-nx's Horizon layer

Step 2's first piece ([plan.md](plan.md)): one SDK that is ShiftGlue (Pinyon Shift's ReXGlue fork, which FH1's code is
generated and tested with) and has sa2-nx's Horizon layer (the Switch platform: threads, clock, files, audio, input,
the NRO build).

## How it was made (2026-10-25)

- `~/Port/sdk-fh1nx`: a git worktree of `~/Port/sdk-pinyon` (whose own checkout is untouched: detached at
  `79d3e6fa`, with its three uncommitted changes).
- Branch `sa2-horizon`: rexglue-sdk `c94f5eb` ("Release v0.10.0", which is in ShiftGlue's history) plus sa2-nx 1.0.3.1's
  `patches/rexglue-sdk-v0.10.0.patch` (208 files; it applies cleanly there). Upstream sa2-nx is cloned into the session
  scratchpad (`sa2-nx-up`), since the local `~/Port/sa2-nx` is 1.0.2.1, whose patch has no `REXGLUE_SWITCH_NO_NVK`.
- Branch `fh1-nx-switch`: ShiftGlue `79d3e6fa` merged with `sa2-horizon`. 143 of the 208 files merged by themselves;
  65 conflicted (170 hunks), resolved as below.

## The rule

Where the two sides are independent additions, both are kept. Where they rewrote the same machinery two ways:

- **Platform core (Horizon-facing): sa2-nx's whole file**, because it is what runs on the console.
- **Guest-facing behaviour and the code generator: ShiftGlue's**, because FH1 is generated and validated with it.
- **Vulkan: ShiftGlue's**: sa2-nx's Vulkan changes are for NVK on the Switch, which FH1-nx never links.

## File by file

| Area | Files | Resolution |
|---|---|---|
| Code generator | all of `src/codegen`, `include/rex/codegen`, `resources/templates/codegen/{pch_h,register_cpp}.inja` | **ShiftGlue's exactly** (sa2-nx's args-in-registers, D-form split, register shards and scanner changes left out; `args_in_registers.*` and `register_shard_cpp.inja` removed). ShiftGlue's output already builds for ARM64 (Pinyon runs on Android). sa2-nx's CMake templates (cross builds have no codegen target) kept. |
| Generated-code runtime | `include/rex/ppc/context.h`, `intrinsics.h` | both: sa2-nx's census counters and NEON VMX helpers, ShiftGlue's fixed FP mode and vmsum |
| Vulkan | `src/ui/vulkan/*`, `src/graphics/vulkan/*`, `include/rex/ui/vulkan/*` | ShiftGlue's |
| Threads | `src/core/threading_posix.cpp` | **sa2-nx's** (Horizon wake points, stack pool, lock timeouts). Left out: ShiftGlue's event-driven waits and Android/Linux scheduling, and three fixes to port if FH1 shows the symptom: APC delivery to their thread, user callbacks for finished threads, reaping a thread once |
| Clock, timers | `src/core/clock.cpp`, `src/core/timer_queue.cpp` | **sa2-nx's** (ShiftGlue's lock-free clock segments, high-resolution waits and disruptor queue left out) |
| Fibers | `include/rex/thread/fiber.h` | merged: ShiftGlue's stack-switch fibers off on the Switch, which has its own |
| Logging, files | `src/core/logging.cpp`, `filesystem_posix.cpp` | sa2-nx's writer sink; both executable-path branches (Android, Switch) |
| XMA audio | `xma_context.cpp`, `xma_decoder.cpp`, `xma/context.h` | **ShiftGlue's** (FH1's packet handling); sa2-nx's Switch audio output is in its own new files |
| Audio, SDL | `audio_system.cpp`, `sdl_audio_driver.*` | both (frame source and before-frame hook; both extra threads joined) |
| Input | `input_system.*`, `src/input/CMakeLists.txt`, `mnk_input_driver.*` | ShiftGlue's (DualSense, chords, rumble strength) + sa2-nx's Switch driver, refresh throttle and `input_script`; keyboard: ShiftGlue's |
| Kernel | `xboxkrnl_rtl.cpp`, `xboxkrnl_io.cpp`, `xam_info.cpp` | ShiftGlue's (sa2-nx's SD read cache and I/O census left out: a candidate if loading is slow) |
| Kernel | `crt/memory.cpp` | sa2-nx's (guest memcpy/memset mark store cards) |
| Kernel | `xam_content.cpp` | both log lines |
| Memory | `xmemory.cpp` | ShiftGlue's (its run-time physical offset is what its templates use) + sa2-nx's Switch crash dump |
| System | `kernel_state.cpp`, `runtime.cpp` | sa2-nx's static modules (NRO) and asset pack, ShiftGlue's messages |
| System | `object_table.cpp`, `xobject.cpp` | ShiftGlue's locks |
| System | `xthread.cpp` | both: ShiftGlue's CPU cvars, sa2-nx's guest core layout |
| Files | `virtual_file_system.cpp` | both conditions (own children, writable devices only) |
| Graphics | `command_processor.cpp`, `graphics_system.cpp`, `src/graphics/CMakeLists.txt` | both (ShiftGlue's record thread and FPS limit; sa2-nx's Switch wake-ups and vblank per swap); `rexgpu-fh1` static on the Switch |
| Graphics | `primitive_processor.cpp`, `spirv_translator_fetch.cpp` | ShiftGlue's |
| UI | `presenter.cpp`, `rex_app.cpp`, `debug_overlay.cpp`, `window_sdl.cpp` | both (sa2-nx's present-from-game-thread setting, pack-aware checks, Switch gamepad focus, overlay counter) |

## Fixes after the merge (the Linux build, 2026-10-25)

The merged SDK builds on Linux (Release: the runtime, `rexglue`, `librexgpu-fh1.so`) after five fixes where an
auto-merged file met a resolved one:

- `include/rex/audio/xma/context.h` and `src/kernel/xboxkrnl/xboxkrnl_audio_xma.cpp`: ShiftGlue's whole files (sa2-nx's
  auto-merged changes used members and helpers of its own XMA rewrite).
- `src/system/xobject.cpp`: ShiftGlue's out-of-line `Retain` / `Release` removed (sa2-nx's header has them inline).
- `src/filesystem/devices/pack_device.cpp` (sa2-nx's asset pack): `Dump` locks the device's tree mutex, as ShiftGlue's
  devices do since it resolved paths without the global critical region.
- `src/core/threading_posix.cpp` and `clock.cpp` (sa2-nx's): ShiftGlue's `GuestCpuAffinityMask` (0: no topology),
  `SleepUntil` and the `high_resolution_timer_waits` cvar added, which its graphics, presenter and thread code call.

## The Switch build of the SDK (2026-10-25)

```sh
cd ~/Port/sdk-fh1nx
git -C thirdparty/FFmpeg apply <sa2-nx>/patches/ffmpeg-0604b46.patch   # once per submodule checkout
cmake -G Ninja -S . -B out/nx -DCMAKE_TOOLCHAIN_FILE=$HOME/Port/FH1-nx/tools/switch/cmake/switch-devkitA64.cmake \
    -DREXGLUE_SWITCH_NO_NVK=ON -DCMAKE_BUILD_TYPE=Release
cmake --build out/nx        # out/switch-arm64/librexruntime.a, librexgpu-fh1.a and the third-party libraries
```

(cmake 3.31 and ninja from `~/Port/pinyon-shift/.local/toolchain`, `DEVKITPRO=/opt/devkitpro`.) It builds with devkitA64's
GCC 16.1 after these changes (commit "The merged SDK builds for the Switch"), and the Linux build still passes:

- `pch_h.inja`: sa2-nx's GCC branch of `DEFINE_REX_FUNC` restored (lost with the revert to ShiftGlue's template;
  without it GCC drops the weak aliases and the title's link fails with every `sub_` undefined). (A
  `[[gnu::musttail]]` `REX_TAIL_CALL` was tried and removed: GCC refuses it in the 9 generated units whose functions
  call `setjmp`; `-O3` turns the other tail branches into sibling calls by itself, as in sa2-nx.)
- `cmake/rexglue_switch.cmake`: the Mesa SDK's `libvulkan.a` is required only when NVK is linked.
- `CMakeLists.txt`: a standalone Switch build includes no install rules (no codegen tool there).
- `src/core/CMakeLists.txt`: `math_gcc.cpp` out of the Switch list (ShiftGlue inlined the bit scans).
- **`REX_PLATFORM_LINUX` is also 1 on the Switch** (platform.h, to reuse the POSIX layer). ShiftGlue's newer Linux code
  never had to exclude it: `xmemory.cpp`'s four mmap blocks now do (so sa2-nx's Horizon mapping applies), and
  `mmio_handler.cpp` has no `dladdr` there. More such blocks may compile and misbehave at run time: suspect them first.
- `SwitchAudioSystem` implements ShiftGlue's `SubmitHostFrame`; `host_music_switch.cpp` is the Switch host music player
  (WAV/MP3 on its own decode thread, mixed into the audout stereo buffer by `SwitchAudioSystem`).
- FH1-nx's toolchain file (sa2-nx's) turns the FidelityFX loader off.

## The title links (2026-10-25, commit "FH1's title links on the Switch")

Building FH1's generated code and Pinyon Shift's host against the SDK ([progress.md](progress.md), 2.2) needed:

- `include/rex/image_info.h`: `PPCImageInfo`'s fields in the order `init_cpp.inja` designates them (Clang only warns
  about out-of-order designated initializers; GCC rejects them).
- `perf/counter.cpp` is built on the Switch even with the counters off (ShiftGlue's graphics and presenter call it
  unconditionally); no per-thread or process CPU clock there (0).
- sa2-nx's platform files gained what ShiftGlue's code calls: `Clock::set_guest_time_paused` / `guest_time_paused`
  (`clock.cpp`), `thread::WaitUntil` (`threading_posix.cpp`), `MapFileViewOffsetsAreExact` (always: 4 KB views) and
  `IsHostReadable` (the guest window's page state) in `memory_switch.cpp`.
- Input: `sdl/wheel.cpp` (no SDL in it) and `input/switch/sdl_absent_switch.cpp`, the SDL controller API answering "no
  controllers" plus the `pad_gyro_*` settings, for Pinyon Shift's settings screens.
- `thirdparty/crypto/sha256.cpp`: devkitA64 has no `<endian.h>`.

## Not done yet

Running the title on the console (Step 2's exit: it boots with a null renderer, reaches the title screen's logic and
plays audio).
