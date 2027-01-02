# FH1-nx
 ![Banner](Banner2.png)


A native Nintendo Switch port of Forza Horizon (Xbox 360), using static recompilation and a deko3d renderer.

It's not an emulator. The game's PowerPC code gets translated to C++ ahead of time and compiled for the Switch, and
the GPU work is drawn straight through deko3d (no Vulkan or OpenGL in between).

## Status

Free roam, races, the workshop and the paint shop work, with sound, the DLC packs and Title Update 4. Forza Live online (Horizon World, Co-op Festival, friends, chat and car clubs, leaderboards
and Rivals, storefront and photo mode) is implemented natively on the Switch, ported from ForzaHorizon1-ReImagined (see
[docs/online-switch.md](docs/online-switch.md)). It connects to the public server by default; for pure offline play set
`live_server = ""` in `fh1nx.toml`, or choose OFFLINE in SETTINGS > ONLINE > SERVERS. Known problems:

- **Not a locked 30 FPS everywhere at stock clocks.** Free roam and ordinary races run at 30 with short dips; the heaviest
  race starts (3,500+ draws a frame) run at about 27-29. See [Performance](#performance).
- **Rarely, the minimap or the scene can be missing after leaving the paint shop.** It was seen once before v1.0.0, has not
  come back since and its cause is not known. Restarting the game brings the picture back. Please report it with a log.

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

1. **The program:** download `fh1-nx-v1.zip` from the [Releases](https://github.com/KazekiKitten/fh1-nx/releases)
   page and extract it into `sdmc:/switch/`.
2. **Your game files**, one of two ways:
   - **The installer page:** open **https://kazekikitten.github.io/fh1-nx-installer/** on a computer (Chrome or Edge
     work best) and pick your ISO or your extracted game folder. It's read in your browser and never uploaded
     anywhere. It gives you `fh1-nx.zip` with `fh1-nx/game_root/` in it: extract it into `sdmc:/switch/` too.
   - **By hand:** copy `default.xex`, `SpeechFacade_default.xex`, `XMediaFacade_default.xex` and the `media` folder,
     as they are on the disc, into `sdmc:/switch/fh1-nx/game_root/`. From an ISO, any Xbox 360 ISO extractor (for
     example extract-xiso) gives you those.

You should end up with:

```text
sdmc:/switch/fh1-nx/
  fh1nx.nro
  deko3d_glsl.bin         the game's shaders, translated for the Switch
  fh1_shaders.nfsspv      how the renderer recognises them
  shadercache_dksh.bin    the same shaders, already compiled for the Switch's GPU
  fh1nx.toml              the settings
  cache/                  a few more compiled shaders
  game_root/              your game files
```

### Updating

Replace `fh1nx.nro`, the three shader files and `cache/` with the new release's. They go together: an NRO only works right with the shader files of its own release. `game_root` stays as it
is. Extracting the whole release zip also replaces your `fh1nx.toml`; to keep yours, leave that file out.

### Title Update 4

Since v1.0.0 the same `fh1nx.nro` can also play the game with Title Update 4, which Horizon Rally and the 1000 Club
Expansion Pack need. Without the update's files nothing changes: you play the base game.

1. Put the update's four files (`default.xexp`, `media.zip`, `SpeechFacade_default.xexp`, `XMediaFacade_default.xexp`) in
   `sdmc:/switch/fh1-nx/title-update-v4/`. The installer page makes that folder. The update's original Xbox 360 package works
   too: put it there as it is, start the game once, close it and start it again.
2. Choose with `fh1_title_update` in `fh1nx.toml`, or TITLE UPDATE 4 in the settings menu's DLC page, and restart:
   `"auto"` plays Title Update 4 when its files are complete, `"off"` always plays the base game, `"on"` is `"auto"` and
   also tries again after failed starts. The menu shows your release's default.
3. The first start unpacks the Title Update 4 program to `tu4/` on the SD card. It takes 102 MB and some 10 to 20 seconds
   (an estimate) with a black screen. Each new release does it once again and removes the old one.

**Your saves:** Title Update 4 has its own, in `fh1nx-tu4/`, copied from the base game's the first time. The base game's
saves in `fh1nx/` are never changed by it, and progress does not travel between the two afterwards. To start again from
the base game's progress, delete `fh1nx-tu4/`.

**If Title Update 4 does not start:** after two starts in a row that never got to a running game, `"auto"` stays with the
base game by itself. Set `"off"` to go back at once; `"off"` and then `"auto"`, or `"on"`, tries it again. The log's
`[tu4] program:` line says which one runs and why (with `log_level = "info"`). If anything is missing or damaged, or the SD card is full, the base
game starts. To remove it all, delete `title-update-v4/` and `tu4/`.

If you played with a separate `fh1nx_v4.nro` before: that one saved into the base game's folder, and the base game can stay
on PRESS START with such a save. Your earlier saves are in `backups/pre-v4/`: start Title Update 4 once (it copies the
newer saves), then replace what is in `fh1nx/` with them.

## Settings

`fh1nx.toml` next to the NRO lists every setting with what it does. Remove the `#` in front of one to change it. The
ones you're most likely to want:

| Setting | What it does |
|---|---|
| `fh1_limite_fps` | the FPS cap: `"30"` (default), `"60"` or `"unlimited"`; on the Switch 2 `"60"` is the default and there is a `"120"` too |
| `fh1_switch_gpu_mhz` | (Switch 1) the GPU in handheld mode: 460 (default, the console's official profile, not an overclock) or 0 for 307 MHz |
| `fh1_antialiasing` | `"fxaa"` smooths jagged edges for a little GPU time |
| `fh1_posproceso` | colour filters (film, sepia, noir, warm, cold, vivid, CRT, or custom: the values the menu's LIGHTING page sets) |
| `fh1_vsync` | (Switch 1) `true` keeps every image on the screen for at least one refresh (60 FPS at most); `false` (default) always shows the newest one |
| `input_xbox_layout` | `true` maps the buttons by position like an Xbox pad instead of by letter |
| `input_right_stick_triggers` | `true` makes the right stick analog triggers: up is the throttle, down the brake |
| `input_ctb_triggers` | `true` (default) reads analog L2/R2 from a DualSense or DualShock 4 through [Controller ToolBox](https://github.com/zktvml/Controller-ToolBox-CTB) (its Mission Control for Bluetooth, sys-con for USB). Without CTB it does nothing and ZL/ZR work as before |

The settings menu (**L + R + Minus**, or SETTINGS in the pause menu) changes these while you play: VSYNC is on its
PERFORMANCE page, FACE BUTTONS, RIGHT STICK TRIGGERS and ANALOG TRIGGERS (CTB) on CONTROLS, and LIGHTING has saturation, contrast, brightness,
gamma and colour temperature. **L + R + right stick click** also turns the right stick's triggers on and off. Any controller you connect plays right away, together with the ones already there.

With CTB installed, gas and brake are analog and work together, and the right stick stays the camera. It covers player
slots 1-4; the Joy-Con in handheld mode, and pads without analog triggers, stay on/off. Keep CTB's own "gas/brake on
the right stick" (`trigger_stick`) off, or CTB takes the stick before the game sees it.

GAMEPLAY has the dynamic weather (WEATHER, COLD FRONT, and RACE WEATHER, which keeps races clear unless you change it),
CUSTOM RACE (Title Update 4: Minus on the card of an event you've won), SHORTER LOADING and IMMERSIVE CAMERA, all on by
default. WIPERS there is experimental and off by default: two simple blades on the windscreen in the cockpit when it rains or snows.
Fast radio switching is on AUDIO, and WORLD LIGHTING on LIGHTING keeps the console's look unless you change it.
FIELD OF VIEW is on DISPLAY (50 to 200 %), and HUD SIZE on HUD makes the speedometer and minimap 80 to 150 % of their size after a restart.
Rain and snow cost GPU time: if you want every frame, set WEATHER to OFF. A `fh1nx.toml` that already has these settings keeps its own values.

The game uses the console's system language (Switch 1). To play in another one, set LANGUAGE on the menu's PROFILE page (scroll down past CONTROLS) and restart the game.

## Reporting a problem

The release only logs warnings and errors, to save time and SD writes. Set `log_level = "info"` in `fh1nx.toml`,
reproduce the problem, close the game, and attach `sdmc:/switch/fh1-nx/logs/fh1nx_NNN.log` (the newest one) to the issue. For a picture problem, a screenshot helps. Say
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

### Current performance (measured)

v1.0.0 on a console at stock clocks (CPU 1020, GPU 460.8, memory 1331.2 MHz), handheld, native 720p, SMAA, frame generation
off, with the release's settings plus the log at `info` and the FPS overlay on. Medians of 10-second reports from two sessions, a race with free roam in Title Update 4 and the
festival at night in the base game:

| Draws a frame | FPS (Title Update 4 / base game) | p99 frame time |
|---|---|---|
| 800-1,499 | 30.0 / 30.0 | 33.5 / 33.4 ms |
| 1,500-1,999 | 30.0 / 30.0 | 33.6 / 33.6 ms |
| 2,000-2,499 | 30.0 / 30.0 | 35.2 / 33.6 ms |
| 2,500-3,499 | 29.9 / 29.7 | 45.1 / 46.9 ms |
| 3,500 and up | 28.2 / 28.0 | 48.6 / 46.3 ms |

A build of 24 November did 18.4 FPS at 3,500+ draws. **A locked 30 FPS (p99 of 33.5 ms or less over a continuous 10-minute
drive) at stock clocks is still the goal, and it isn't reached yet:** in heavy races the GPU is busy 30-34 ms a frame and the
four CPU cores are nearly full.

### Recommended overclock

`fh1nx.toml` itself can only ask for the console's official handheld GPU profiles (`fh1_switch_gpu_mhz` accepts
0, 384 or 460 — 460.8 MHz is the default); anything faster is a system-level overclock (e.g. sys-clk):

| Clock | Stock handheld | Recommended |
|---|---|---|
| CPU | 1020 MHz | **1785 MHz** (boost maximum) |
| GPU | 460.8 MHz | **768 MHz** (docked clock) |
| Memory | 1331.2 MHz | **1600 MHz** |

At 1785/768/1600 an earlier build held 28-31 FPS at 1,500-2,000 draws a frame, and the CPU demand measured at
stock clocks (142 CPU-ms a frame in the heaviest races against ~115 usable at 1020 MHz) is why the 1785 MHz CPU
boost is the single biggest lever. v1.0.0 needs less of both, but has not been measured at these clocks.
Overclocking costs battery and heat, and running homebrew/overclocks violates Nintendo's terms — your call. To check what actually took effect, the log's `relojes:` line reports the
real CPU/GPU/memory frequencies.

## Building from source

[docs/building.md](docs/building.md) has the full steps. In short: Linux with clang, CMake, Ninja and Python;
devkitPro with devkitA64, libnx, deko3d and uam; your own extracted disc in `../game_root`; the ShiftGlue code
generator translates the game into C++ (it stays on your machine); then the Switch build. The translated code, the
shaders and anything else made from the game is never committed here.

There is also a native Switch 2 build, made on Windows: [docs/switch2.md](docs/switch2.md) has its build guide, what
differs from the Switch 1 build and what has been checked.

## Docs

- [docs/building.md](docs/building.md) - how to generate the code and build
- [docs/switch2.md](docs/switch2.md) - the Switch 2 build
- [docs/console-testing.md](docs/console-testing.md) - what to copy to the console and what logs to send back
- [docs/performance-history.md](docs/performance-history.md) - what's been done for speed, with the numbers
- [docs/progress.md](docs/progress.md) - the full work log
- [docs/plan.md](docs/plan.md) - the overall plan
- [docs/architecture.md](docs/architecture.md) - how the renderer works
- [docs/shaders.md](docs/shaders.md) - how the shaders get translated
- [docs/installer.md](docs/installer.md) - the installer page and how a release is made
- [docs/switch-frame-tap.md](docs/switch-frame-tap.md) - streaming the game to a computer with Switch Frame Tap
- [docs/feasibility.md](docs/feasibility.md) - whether the performance target is doable

## Credits

- Playground Games and Turn 10 for making Forza Horizon. This is an unofficial fan port.
- [ForzaHorizon1-ReImagined](https://github.com/FH1-ReImagined/ForzaHorizon1-ReImagined) (FH1-ReImagined,
  https://forza.dyotson.dev) for recompiling Forza Horizon natively on PC and bringing it online again after the
  official services closed in 2023. FH1-nx's Switch Forza Live suite — Horizon World free roam, Co-op Festival,
  friends, chat and car clubs, leaderboards/Rivals, storefront, photo mode, and importing a PC ReImagined account —
  is ported from it (see [docs/online-switch.md](docs/online-switch.md)). So are Custom Race, realistic
  lighting and fast radio ([docs/experimental.md](docs/experimental.md)).
- [ChanseyIsTheBest](https://github.com/ChanseyIsTheBest) for
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), which collects every
  universal fix and optimisation from the Xbox 360 Switch ports in one place. Many are ported here, including SMAA,
  event waits on an address, the XMA lock-free kick, SDK PGO/LTO with its inliner settings, forced-inline helpers,
  async present, and shader-optimiser passes measured against FH1's own shaders (see
  [docs/performance-round-2026-11-16.md](docs/performance-round-2026-11-16.md) and
  [docs/opt-veinte62.md](docs/opt-veinte62.md)).
- [santiagax99](https://github.com/santiagax99) for the workshop's car paint, the image memory on long drives, the Chinese,
  Japanese and Korean text, the map's flash, the memory loss of the frame generation, and finding the HUD flash's cause
- [HDErick](https://github.com/HDErick) for the native Switch 2 build, and the route to the festival after a resumed opening
- arcanite24 for Pinyon Shift and the ShiftGlue SDK (https://github.com/arcanite24/pinyon-shift); the
  immersive camera and shorter loading screens are Pinyon Shift's too
- Tom Clay for the ReXGlue SDK (https://github.com/rexglue/rexglue-sdk), built on Xenia (https://xenia.jp)
- depende3000 for the nfsmw-nx deko3d renderer this one is based on
- StevensND for nfsmw-nx, the first ReXGlue Switch port (https://github.com/StevensND/nfsmw-nx)
- nebadasSwifty for masseffect-nx (https://github.com/nebadasSwifty/masseffect-nx)
- ChanseyIsTheBest for sa2-nx and its shader tools (https://github.com/ChanseyIsTheBest/sa2-nx)
- banjo-nx for the deko3d back end and shader chain
- masterspike52 for reNut and its XenosRecomp fork (https://github.com/masterspike52/reNut)
- hedge-dev for XenosRecomp
- SwitchWakerHD for the uam patches
- TomasUribe for Switch Frame Tap (https://github.com/TomasUribe/switch-frame-tap)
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
