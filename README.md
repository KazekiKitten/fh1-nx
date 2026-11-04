# FH1-nx
# THIS IS NOT FINISHED FOR FUCK SAKE DONT DOWNLOAD AND EXPECT ANYTHING BETTER THAN 10FPS
> [!CAUTION]
> **FH1-nx is in alpha.** Expect bugs, graphics glitches and crashes. **Performance is not final**: it doesn't hold
> 30 FPS yet, and frame rates change from build to build while the optimisation work goes on. Don't judge the
> finished port by this version.

A native Nintendo Switch port of Forza Horizon (Xbox 360), using static recompilation and a deko3d renderer.

It's not an emulator. The game's PowerPC code gets translated to C++ ahead of time and compiled for the Switch, and
the GPU work is drawn straight through deko3d (no Vulkan or OpenGL in between).

## Status

Work in progress. The game boots, you can drive in free roam and race, with sound. Known problems:

- random blurry lines and black lines that sometimes appear on the screen;
- the lighting at night looks wrong: flat and washed out, with a cyan tint (much like the daytime lighting looked
  before it was fixed);
- in the first-person (cockpit) view, shadows still smear;
- one part of the world draws completely black (found 2026-10-28, frame dumps kept for the fix);
- it doesn't reach 30 FPS: about 16 FPS on average in free roam at stock clocks (7-28 depending on the area). The
  CPU is the limit, so overclocking the CPU helps most.

See
[docs/performance-history.md](docs/performance-history.md) for where the time goes and what's been done about it.

> [!WARNING]
> **Official sources only:** this repository's releases and the installer page. FH1-nx is free and never comes with the
> game's files. If you paid for it, or got it as an NSP with the game inside, it's a pirated repack: it isn't official,
> it may be modified, and it isn't supported.

## What you need

- **Your own copy of the game:** the USA retail disc (serial MS-2505, title ID 4D5309C9), as an ISO or as its extracted
  files. Other editions aren't supported.
- **A Switch that runs homebrew** (Atmosphère).
- **Launching through a title override or a forwarder.** Hold R while starting any game (title override), or use a
  forwarder set to a 39-bit address space. Album/applet mode doesn't have enough memory.
- About 7.5 GB free on the SD card.

## Installing

### The easy way: the installer page

1. Open **https://kazekikitten.github.io/fh1-nx-installer/** on a computer (Chrome or Edge work best).
2. Pick your ISO or your extracted game folder. It's read in your browser and never uploaded anywhere.
3. It downloads the program and its shader files, checks them, and gives you `fh1-nx.zip` with your game files in it.
4. Extract the zip into `sdmc:/switch/`.

### By hand, from the release

1. Download `fh1-nx-<version>.zip` from the [Releases](https://github.com/KazekiKitten/fh1-nx/releases) page and
   extract it into `sdmc:/switch/`.
2. Copy your game's files into `sdmc:/switch/fh1-nx/game_root/`: `default.xex`, `SpeechFacade_default.xex`,
   `XMediaFacade_default.xex` and the `media` folder, as they are on the disc. From an ISO, any Xbox 360 ISO extractor
   (for example extract-xiso) gives you those.

Either way you should end up with:

```text
sdmc:/switch/fh1-nx/
  fh1nx.nro
  deko3d_glsl.bin         the game's shaders, translated for the Switch
  fh1_shaders.nfsspv      how the renderer recognises them
  shadercache_dksh.bin    the same shaders, already compiled for the Switch's GPU
  game_root/              your game files
```

`fh1nx.toml` (the settings) gets written next to the NRO on the first start.

### Updating

Replace `fh1nx.nro` and the three shader files with the new release's (or tick "Update only" on the installer page,
which skips the game files). They go together: an NRO only works right with the shader files of its own release.
Your `fh1nx.toml` and `game_root` stay as they are.

## Settings

`fh1nx.toml` next to the NRO lists every setting with what it does. Remove the `#` in front of one to change it. The
ones you're most likely to want:

| Setting | What it does |
|---|---|
| `fh1_limite_fps` | the FPS cap: `"30"` (default), `"60"` or `"unlimited"` |
| `fh1_switch_gpu_mhz` | the GPU in handheld mode: 460 (default, the console's official profile, not an overclock) or 0 for 307 MHz |
| `fh1_antialiasing` | `"fxaa"` smooths jagged edges for a little GPU time |
| `fh1_posproceso` | colour filters (film, sepia, noir, warm, cold, vivid, CRT, custom) |
| `input_xbox_layout` | `true` maps the buttons by position like an Xbox pad instead of by letter |

## Reporting a problem

Turn on `log_to_file = true` in `fh1nx.toml` (it's on by default), reproduce the problem, and attach
`sdmc:/switch/fh1-nx/logs/fh1nx_NNN.log` (the newest one) to the issue. For a picture problem, a screenshot helps. Say
where in the game it happened and whether you changed any setting. [docs/console-testing.md](docs/console-testing.md)
has more.

## Performance

The target is a stable 30 FPS at 720p at the Switch's stock clocks (CPU 1020 MHz, GPU 460.8 MHz, memory 1331.2 MHz),
without overclocking. What's been done so far, in short (the details and numbers are in
[docs/performance-history.md](docs/performance-history.md)):

- **A native deko3d renderer** instead of GPU emulation: it reads the game's GPU command list and draws it directly.
  One replayed race frame went from 53 to 29-31 ms of GPU work once FH1's shaders got variants without the alpha test
  where it's off, and early depth testing.
- **All shaders compiled ahead of time on the PC**, with the same compiler the console has, and shipped with the
  release: nothing gets compiled while you drive. Vertex shaders read their input layout from a table, so one
  compiled shader covers every mesh.
- **The renderer's CPU cost cut**: its thread went from 57.9 to 41.5 ms a frame (shader constants pushed by change
  marks, reloaded shaders compared instead of hashed, cheaper hashes, faster lookups) and lower since.
- **The game's own code made faster:** the hottest functions laid out together, the 55 hottest translated with their
  registers in locals, link-time optimisation, and hand-written native versions of FMOD's mixer (its reverb, filters
  and mixes), exact to the bit. On the console the reverb's cost halved.
- **A broken copy routine found and replaced:** the translated code ran about 30 % faster without its `volatile`
  memory accesses, but drew exploded vertices. A file-by-file, then function-by-function bisection on the console
  found the cause, the game's own bulk memory copy, now replaced by a native copy.
- **The GPU at the console's official 460.8 MHz profile** in handheld mode.

Right now the CPU is the limit: the GPU waits 30-50 ms a frame for work while all three cores are full. The renderer's
command thread is the largest single consumer (about 61 ms a frame) and the next target. The next steps are in the
history's last section.

## Building from source

[docs/building.md](docs/building.md) has the full steps. In short: Linux with clang, CMake, Ninja and Python;
devkitPro with devkitA64, libnx, deko3d and uam; your own extracted disc in `../game_root`; the ShiftGlue code
generator translates the game into C++ (it stays on your machine); then the Switch build. The translated code, the
shaders and anything else made from the game is never committed here.

## Docs

- [docs/building.md](docs/building.md) - how to generate the code and build
- [docs/console-testing.md](docs/console-testing.md) - what to copy to the console and what logs to send back
- [docs/performance-history.md](docs/performance-history.md) - what's been done for speed, with the numbers
- [docs/progress.md](docs/progress.md) - the full work log
- [docs/plan.md](docs/plan.md) - the overall plan
- [docs/architecture.md](docs/architecture.md) - how the renderer works
- [docs/shaders.md](docs/shaders.md) - how the shaders get translated
- [docs/installer.md](docs/installer.md) - the installer page and how a release is made
- [docs/feasibility.md](docs/feasibility.md) - whether the performance target is doable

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

Forza Horizon is a trademark of Microsoft. This project isn't affiliated with Microsoft, Playground Games, Turn 10,
Firelight Technologies or Nintendo. You need your own copy of the game: the game files come from your disc. The
releases include the program and the game's shaders translated and compiled for the Switch.

FH1-nx is free software under the GNU GPL v3 ([LICENSE](LICENSE)) with the additional terms in
[NOTICE.md](NOTICE.md): forks and modifications are welcome, as long as they keep the notices, ship the license and
the source, are marked as modified, and don't use the FH1-nx name ([TRADEMARK.md](TRADEMARK.md)). Vendored code in
thirdparty/ keeps its own license: XenosRecomp is MIT, uam uses fincs's license, and its mesa-imported/ folder uses
Mesa's; Pinyon Shift's code in app/pinyon/ is BSD 3-Clause.

**Repacks:** FH1-nx is never distributed with the game's files. NSPs or "ready to play" downloads that bundle it with
the game are piracy, not official, not supported, and usually also break FH1-nx's license
([docs/takedowns.md](docs/takedowns.md)). The only official sources are this repository's
[releases](https://github.com/KazekiKitten/fh1-nx/releases) and the
[installer page](https://kazekikitten.github.io/fh1-nx-installer/).

Contributing: see [CONTRIBUTING.md](CONTRIBUTING.md).
