# Plan

FH1-nx is a native Nintendo Switch port of the Xbox 360 release of *Forza Horizon* (USA retail disc, serial `MS-2505`,
title ID `4D5309C9`). It starts from [Pinyon Shift](https://github.com/arcanite24/pinyon-shift), which already
recompiles the game for Windows, Linux, macOS and Android with ShiftGlue (a ReXGlue 0.10 fork), and adds what the
Switch needs: the Horizon layer of the sibling ports, and a renderer written for deko3d, the Switch's own graphics API.

This page is the order of work. [architecture.md](architecture.md) explains the renderer design and why it was chosen;
[feasibility.md](feasibility.md) says what the targets cost and what is known and unknown about meeting them;
[progress.md](progress.md) records each finished step.

## Targets

| Target | Meaning |
|---|---|
| Native deko3d rendering | No Vulkan driver in the NRO, no Xenos emulation, no PM4 interpretation through ReXGlue's emulated GPU |
| No graphical glitches | Every mode of the [frame contract](#the-frame-contract) drawn as on the console: boot, menus, free roam, races, map, photo mode, movies |
| 30 FPS, stable | Measured on the console, handheld, 1280x720 |
| Stock clocks | CPU 1020 MHz, GPU 460.8 MHz, memory 1331.2 MHz (the `0x92220008` performance configuration) |

## What Pinyon Shift already gives

Steps 1 to 4 of the [porting guide](../../docs/porting-guide.md) are done there, on the PC and on Android (arm64):

- the code generator's manifest and analysis for `default.xex`, `SpeechFacade_default.xex` and
  `XMediaFacade_default.xex` (`config/rexglue/`), with every function fix and its evidence;
- the kernel and XAM behaviour the game needs, saves, DLC and the title update v4 (`src/`);
- a PM4-level FH1 renderer on Vulkan inside ShiftGlue (`src/graphics/`, the "native executor"): EDRAM, resolves,
  surface aliasing and the FH1 render contract;
- the reverse-engineering record (`site/findings/*.toml`): the Direct3D command buffers, the device class, the draw and
  resolve entry points, the render passes.

The port does not need steps 1-4 again. It needs the generated code (made locally from the player's disc, never
committed) and the two missing pieces: the Switch platform layer and the deko3d renderer.

## Steps

Each step ends with a document in `docs/` and a line in [progress.md](progress.md).

### Step 0: survey, decision, generated code (this step)

- Survey the reference ports and docs. Decide the renderer architecture ([architecture.md](architecture.md)).
- Write the feasibility estimate ([feasibility.md](feasibility.md)).
- Build ShiftGlue's `rexglue` on Linux and translate the game with Pinyon Shift's manifest.

### Step 1: GPU first, before any game code runs on the console

The rough test said the GPU is the first limit, and nothing else is worth building if the GPU cannot fit. So:

1. **Shader chain for deko3d.** Pinyon Shift's shader corpus (`tools/extract-fh1-shader-corpus.py`) → Xenos
   microcode → HLSL (XenosRecomp, Renut's copy, with the deko3d define) → DXC → SPIR-V → SPIRV-Cross → GLSL → uam →
   DKSH. Exit: every FH1 shader (the census counts about 260 shader pairs) compiles with uam, no fp64, no integer
   division warnings.
2. **GPU budget probe** (a small NRO, like nfsmw-nx's `dk_prueba`): the heaviest FH1 pixel shaders on full-screen
   1280x720 passes at 460.8 MHz, timed with `dkCmdBufReportCounter`. Exit: the GPU cost of the scene, the shadow
   maps and the post chain is known before the renderer is written.
3. **Frame replay probe.** Pinyon Shift's frame dump (`fh1_frame_dump.cpp`, format `FH1FRM01`) records one frame's
   PM4 packets and the 512 MB of guest physical memory they read. Replaying that frame on deko3d in the probe NRO gives
   the real GPU time of a race frame on the console, with no game code at all. This is the go / no-go for the targets.
   The replay NRO is also the renderer's first home: its PM4 reader, surfaces, resolves and textures are the ones the
   game will use, developed against a fixed frame in Ryujinx and on the console, and compared with the PC's image of
   the same dump. A dump is made with the PC build of Pinyon Shift (`--fh1_frame_dump_frame=N
   --fh1_frame_dump_path=...`), so the Linux PC build of the generated code comes first.

### Step 2: the Switch platform layer

- Merge the Horizon layer (sa2-nx's `patches/rexglue-sdk-v0.10.0.patch`, 208 files) onto ShiftGlue, with
  `REXGLUE_SWITCH_NO_NVK` from the start: no Vulkan driver is ever linked.
- devkitA64 build of the generated code and Pinyon Shift's host code (`tools/switch/cmake/switch-devkitA64.cmake`),
  the asset pack, the 39-bit forwarder.
- Exit: the game boots on the console with a null renderer (fences and interrupts answered, nothing drawn), reaches
  the title screen's logic and plays audio.

### Step 3: the native renderer on deko3d

The design is in [architecture.md](architecture.md). In order: present and boot screens, menus, free roam, races,
movies, the map and photo mode. Each mode is compared with the PC build frame by frame before going on.

### Step 4: CPU

Measure first ([porting guide](../../docs/porting-guide.md), sections 8-9): codegen options, direct calls, LTO, PGO,
hot function ordering, then native versions of the hottest game functions, each with its guard.
[cpu-optimization.md](cpu-optimization.md) is the working list: where the CPU time goes, what was done and what it
gave, what comes next and the ideas from the other ports.

### Step 5: GPU and render thread

The display-list compiler, store cards, device deltas, chain reuse, wake batching, core layout
([deko3d renderer guide](../../docs/Deko3d-docs/deko3d-renderer-guide.md), section 7), and the GPU passes that keep the
picture identical (untiled scene, resolves without copies, ZCULL, early depth).

### Step 6: shipping

Installer page for the shaders and the asset pack, compiled-in defaults, logging off, PGO from a console session.

## The frame contract

Pinyon Shift measured what the game draws in every mode (`docs/native-renderer/NATIVE_FRAME_CONTRACT.md` there):
29 surface configurations, 20 resolve kinds, 22 texture formats, five primitive types (strips, lists, quads, points,
rectangles), one 1280x720 front buffer, no memory export, occlusion queries only while loading. A mode is done when
every row of the contract for it is drawn natively and matches the PC.
