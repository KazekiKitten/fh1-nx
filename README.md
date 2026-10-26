# FH1-nx

A native Nintendo Switch port of Forza Horizon (Xbox 360), using static recompilation and a deko3d renderer.

It's not an emulator. The game's PowerPC code gets translated to C++ ahead of time and compiled for the Switch, and
the GPU work is drawn straight through deko3d (no Vulkan or OpenGL in between).

## Status

Work in progress. The game boots and you can drive, but there are still graphics bugs: lighting looks flat, bloom is
off, shadows only show near the car, and the minimap/GPS line is white instead of green. Performance isn't at the
target yet either. See docs/progress.md for the details.

## Goals

- deko3d rendering with no graphical glitches
- Stable 30 FPS at 720p on stock clocks (CPU 1020 MHz, GPU 460 MHz, RAM 1331 MHz)

## What you need

- Your own dump of the USA retail disc (serial MS-2505, title ID 4D5309C9)
- A Switch that runs homebrew, launched through a title override or a forwarder (applet mode doesn't have enough
  memory)

No game files, translated code or shaders are included here. You build it from your own disc.

## Docs

- docs/building.md - how to generate the code and build
- docs/console-testing.md - what to copy to the console and what logs to send back
- docs/progress.md - what's been done so far
- docs/plan.md - the overall plan
- docs/architecture.md - how the renderer works
- docs/shaders.md - how the shaders get translated
- docs/feasibility.md - whether the performance target is doable

## Credits

- Playground Games and Turn 10 for making Forza Horizon. This is an unofficial fan port.
- arcanite24 for Pinyon Shift and the ShiftGlue SDK (https://github.com/arcanite24/pinyon-shift)
- Tom Clay for the ReXGlue SDK (https://github.com/rexglue/rexglue-sdk), built on Xenia (https://xenia.jp)
- depende3000 for the nfsmw-nx deko3d renderer this one is based on
- StevensND for nfsmw-nx, the first ReXGlue Switch port (https://github.com/StevensND/nfsmw-nx)
- nebadasSwifty for masseffect-nx (https://github.com/nebadasSwifty/masseffect-nx)
- ChanseyIsTheBest for sa2-nx and its shader tools (https://github.com/ChanseyIsTheBest/sa2-nx)
- banjo-nx for the deko3d back end and shader chain
- masterspike52 for reNut and its XenosRecomp fork (https://github.com/masterspike52/reNut)
- hedge-dev for XenosRecomp
- SwitchWakerHD for the uam patches
- fincs and devkitPro for deko3d, uam and devkitA64, and switchbrew for libnx
- Mesa, SPIRV-Cross, zstd, xxHash and {fmt}

## Legal

Forza Horizon is a trademark of Microsoft. This project isn't affiliated with Microsoft, Playground Games, Turn 10 or
Nintendo, and doesn't include any part of the game.

Code is GPL-3.0 (see LICENSE). Vendored code in thirdparty/ keeps its own license: XenosRecomp is MIT, uam uses
fincs's license, and its mesa-imported/ folder uses Mesa's.
