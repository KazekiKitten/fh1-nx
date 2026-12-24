# The Switch 2 build

FH1-nx also builds as a native Nintendo Switch 2 program, on Windows without WSL.

> [!WARNING]
> It runs on a console, but little of the game has been played on it. What has been checked, and what has not, is in
> [State](#state).

- [What differs from the Switch 1 build](#what-differs-from-the-switch-1-build)
- [Build guide](#build-guide)
- [Installing](#installing)
- [State](#state)

## What differs from the Switch 1 build

| | Switch 1 | Switch 2 |
| --- | --- | --- |
| Toolchain | devkitA64, libnx | devkitA64 with libounce, `-mcpu=cortex-a78c+crypto`, `__SWITCH2__` |
| GPU API | deko3d | drako3d (deko3d's API for the Ampere GPU), through `tools/switch2/include/deko3d.h` |
| Shader compiler on the console | uam (Maxwell) | uam2rt (Mesa's GLSL front end and NAK, Ampere), `src/renderer/fh1_dk_uam2.cpp` |
| Shader cache files | `shadercache_dksh.bin` | `shadercache_dksh_sw2.bin`: the machine code of one GPU is nothing to the other |
| Guest memory | the 360's mirrored windows are mappings of the same memory | one copy; the mirrored addresses are folded onto it |
| Write watches | page faults | none: display lists are checked by their content hash (`gpu_d3d_list_watch = 2`) |
| Processor cores | 3 for the game, or 4 with the forwarder; the last one shared with the system | 6 (0 to 5), none shared; the main thread runs on 0, 2 and 3 (`switch_guest_priority_entries`), core 1 is the GPU recorder's |
| Output | 720p or 1080p | 1080p, upscaled from the game's 720p with FSR 1 (`fh1_upscale`) |
| Frame rate | 30, 60 or no cap (a 60 Hz screen) | the same, and up to 120 with a variable refresh rate on the console's screen |
| Resolution of the game | 1280x720, dynamic down to 960x540 | 1280x720; dynamic resolution and the game's motion blur are off by default |
| Built-in settings | `app/fh1_switch_defaults.toml` | `app/fh1_switch2_defaults.toml`: 60 FPS, SMAA, reflections every 2nd frame, the reduced AI car, AI physics and race detail, tree shadows on, no FPS counter |
| The player's `fh1nx.toml` | from `app/fh1_switch.toml` | from `app/fh1_switch2.toml` |

**Settings.** The two consoles share no settings file. Each has its built-in values and its template of the player's
`fh1nx.toml`, both complete by themselves, so a change to one console's never reaches the other. A setting that is added to
`fh1_switch_defaults.toml` needs its Switch 2 value in `fh1_switch2_defaults.toml` too: configuring the Switch 2 build warns
about each one that is missing. An `fh1nx.toml` already on the card is kept, whichever console wrote it: give each console its
own folder, or move the file aside, when one card serves both. The settings menu's rows are one table (`app/src/fh1_menu_filas.h`), where the Switch 2 has a
120 FPS choice, no frame generation and no VSYNC (a swap interval would turn the variable refresh rate off). There are no Switch 2 settings for Title Update 4 yet, and configuring it stops.

**Guest memory.** Homebrew on the Switch 2 can't map the same memory twice, nor resume after a CPU fault. The Xbox 360's
physical memory is visible at 0xA0000000, 0xC0000000 and 0xE0000000 (the last one 4 KB ahead); here only the first
exists, and every access computes its address: from 0xC0000000 on, minus 0x20000000; from 0xE0000000 on, minus
0x40000000 plus 0x1000. The generated code does it in the SDK's address macros, the hand-written functions in
`fh1_nativo_comun.h` and `src/renderer/fh1_mem_invitado.h`. A hand-written function that adds a guest address to the
base by itself is a bug on the Switch 2 for any address above 0xC0000000.

**Shaders.** NAK takes the same GLSL as uam but for `dk_h2op`, a built-in of uam: `src/renderer/fh1_dk_uam2_glsl.h` has it
in GLSL. One difference remains: uam's products give 0 for 0 times anything, as the Xbox 360's do, and NAK's follow IEEE
(0 times infinity is NaN). Black or flashing pixels in one material would be that.

**Over 60 FPS.** `fh1_limite_fps` "120" and "unlimited" follow the screen (`HzDePantalla`, `fh1_dk_nucleo.cpp`): the
swapchain asks for 120 Hz and a variable refresh rate, and the system decides. FH1 makes one frame every two guest vblanks,
so the vblanks run at 240 Hz then. Two things held the game at 60 before, whatever the cap: the vblanks, always at 120 Hz,
and the SDK presenter's own limiter (`host_present_fps_limit`), which now paces the settings menu's repaints only. The log
says the screen's rate, and whether VRR is on, at each change (`the screen runs at`).

**Upscaling.** The output pass paints a 1920x1080 image from the game's 1280x720 one, HUD included, so `fh1_upscale` (the
menu's UPSCALING row) always acts; the default is `fsr_full`. On the Switch 1 it only acts under dynamic resolution. EASU
has a second form of its arithmetic for this GPU (`EN_F32` in `fh1_dk_destinos.cpp`): plain floats, not `dk_h2op`'s halves.

Between frames the game waits until its render thread is nearly done if that one runs late
(`PinyonShiftWaitForRenderSync`). Late is measured against 60 FPS for every cap from 60 up. Against 120, which no race
reaches, it waited in every frame, and heavy races fell from 54 to 40 FPS (console logs, 2026-12-23).

**The SDK.** The Switch 2 platform code is in the `fh1-nx-switch` branch of
[shiftglue-sdk](https://github.com/KazekiKitten/shiftglue-sdk) (`REX_PLATFORM_SWITCH2`), and so is the address folding in the
headers that compute host addresses themselves (`rex/ppc/byte_loops.h`, `rex/ppc/vec_unaligned_loads.h`).

## Build guide

Everything runs on Windows, from PowerShell, through `tools/switch2/build.py`. A first build takes about an hour and a half
on a 6-core Ryzen 5 7600X3D with 32 GB, most of it unattended; later ones take from seconds to 20 minutes.

The game's files, the generated code, the shaders and the NRO are made from your copy of the game: none of them is in the
repository, and none may be added to it.

### 1. Install the tools

- **Windows 10 or 11**, about 30 GB of disk, and 16 GB of memory at least.
- **Git for Windows.** Its bash runs some of the steps.
- **Python 3.11 or newer**, with `pip install unicorn xxhash`.
- **Visual Studio 2022 Build Tools** with the C++ workload. Its CMake and Ninja are used.
- **LLVM 20 for Windows.** With the Build Tools it builds the code generator; 20.1.8 is the one used here.
- **MSYS2**, with `pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-zstd` for the program that lists the shaders.
  Found in `C:/msys64`; for another place, `--host-cxx`.
- **devkitPro** in `C:/devkitPro` (or `--devkitpro`), with `pacman -S switch-dev switch-zlib switch-libzstd` in its own MSYS2
  shell.
- **libounce**, Switch 2 support for devkitPro. It has to end up in `C:/devkitPro/libounce`: from the
  [ounce pacman repository](https://github.com/ouncebrew/pacman), or `make install` in
  [its source](https://github.com/ouncebrew/libounce).

### 2. Get the GPU libraries

- **[drako3d](https://github.com/ouncebrew/drako3d).** `make` in a devkitPro shell, with
  [drakotools](https://github.com/ouncebrew/drakotools)' `drakodef` and `drakomme` on the `PATH`, gives `lib/libdrako3d.a`. Use
  the header and the library of the same checkout; commit `1b8b4bb` is the one used here.
- **uam2rt, the version of the Switch 2 Mesa SDK** (`mesa-26.3.1-switch2-horizon-sdk`): `include/uam2rt.h` and
  `lib/libuam2rt.a` in its `opt/devkitpro/portlibs/switch2` folder. Nothing else of the SDK is used.

> [!IMPORTANT]
> The `libuam2rt` that [ouncebrew/uam2](https://github.com/ouncebrew/uam2) builds has the same file names but another
> interface: it takes SPIR-V only, and this program compiles GLSL. The right `uam2rt.h` declares `uam2rtCompileGlsl`. We know
> of no public download of the Mesa SDK that has it, so this is the one part you may have trouble finding.

### 3. Get your game's files

- **The extracted disc** (USA, `MS-2505`): a folder with `default.xex`, `SpeechFacade_default.xex`,
  `XMediaFacade_default.xex` and `media/`. `default.xex` must have the SHA-256 that [building.md](building.md) gives:

  ```powershell
  Get-FileHash D:/fh1/game_root/default.xex
  ```

- **The shader package**, a folder with `deko3d_glsl.bin` and `fh1_shaders.nfsspv`: the game's shaders translated to GLSL, the
  same for both consoles. [shaders.md](shaders.md) has how they are made (on Linux). FH1-nx's releases have files of these
  names too, but no Switch 2 build has been made from those. A Switch 1 `shadercache_dksh.bin` in the folder is optional: the
  `shaders` step only reports how much of it the new list covers.

### 4. Set the paths

Clone this repository, open PowerShell in it, and give the paths as variables (or as options:
`python tools/switch2/build.py --help`). They last until the window is closed:

```powershell
$env:FH1_SW2_SDK = "D:/fh1/sdk"                     # made by the first step
$env:FH1_SW2_GAME = "D:/fh1/game_root"
$env:FH1_SW2_SHADERS = "D:/fh1/shaders"
$env:FH1_SW2_UAM2RT = "D:/fh1/mesa-26.3.1-switch2-horizon-sdk/opt/devkitpro/portlibs/switch2"
$env:FH1_SW2_DRAKO3D_INCLUDE = "D:/fh1/drako3d/include"
$env:FH1_SW2_DRAKO3D_LIBRARY = "D:/fh1/drako3d/lib/libdrako3d.a"
$env:FH1_SW2_LLVM = "D:/fh1/llvm-20/bin"
```

### 5. Build

```powershell
python tools/switch2/build.py all --jobs 5
```

`--jobs` is how many compilers run at once, and each can take 1 to 2 GB: use 4 with 16 GB of memory. The steps, which can
also be given one or several at a time:

| Step | What it does | Time here |
| --- | --- | --- |
| `sdk` | clones [shiftglue-sdk](https://github.com/KazekiKitten/shiftglue-sdk) | the download |
| `generator` | builds the code generator, `rexglue.exe` | minutes |
| `codegen` | translates the game to C++ in `generated/`, and optimises that code | 25 min |
| `shaders` | compiles the 10,116 ordinary shaders for the Switch 2's GPU | 36 min, 8 at once (`--shader-jobs`) |
| `configure` | configures `out/switch2/title` | seconds |
| `build` | compiles and links `out/switch2/title/fh1nx.nro` | 25 min |
| `package` | gathers the folder for the SD card | seconds |

`shaders` runs the Switch 2's own compiler library on the PC, in the Unicorn emulator. If it is stopped, it goes on from where
it was. The variants specialised with values from the game's draws are compiled by the console the first time each is drawn,
and kept.

### 6. Check the result

```powershell
python tools/switch2/check_binary.py out/switch2/title/fh1nx out/switch2/title/fh1nx.nro
```

It fails if the program has something the console would refuse. The other checks, for changes to the SDK's PowerPC forms and
to the output pass's shaders:

```powershell
python tools/switch2/tests/run_ppc_forms_test.py --sdk $env:FH1_SW2_SDK   # and --devkitpro, if it is elsewhere
python tools/switch2/tests/check_output_shaders.py --elf out/switch2/uam2emu/uam2emu.elf
```

The package is in `out/switch2/sdmc/switch/fh1-nx`: see [Installing](#installing).

### After a change

| What changed | Steps to run |
| --- | --- |
| `app/`, `src/`, or the settings (`app/fh1_switch2_defaults.toml`, `app/fh1_switch2.toml`) | `build package` |
| `config/rexglue/`, `tools/codegen_post.sh` or the scripts it runs | `codegen configure build package` |
| the shader package, uam2rt, or `kRevisionGlsl` | `shaders build package` |
| the SDK's sources | `build package`, and first `generator codegen configure` if the code generator changed |

The `sdk` step does not update a checkout that exists: pull its branch, and run `generator codegen configure build package`.

### If it fails

- **`... not found: (not set)`**: the variable or option in the message is missing. PowerShell forgets the variables when its
  window closes.
- **`uam2rtCompileGlsl` undeclared or undefined**: the other uam2rt. See step 2.
- **The compiler is killed, or the PC runs out of memory**: a lower `--jobs`, then `build` again. What was compiled is kept.
- **libounce not found**: `C:/devkitPro/libounce/switch.specs` has to exist.

## Installing

1. Copy `out/switch2/sdmc/switch/fh1-nx` to `sdmc:/switch/`.
2. Copy your extracted game to `sdmc:/switch/fh1-nx/game_root/`.
3. Start the homebrew menu with full memory (hold R while a game starts) and run `fh1nx.nro`. The album's share of memory is
   far too small.

To update, replace the NRO and the three shader files together. Settings (`fh1nx.toml`), logs (`logs/fh1nx_NNN.log`) and
caches are written in the same folder.

## State

As of 2026-12-23, with FH1-nx's changes up to its commit `5d2c685` (v0.3.0 and performance waves 1 to 8).

**On a console**, the current code runs. In more detail, with the builds before that merge: it starts, plays and draws,
with the screen at 120 Hz and a variable refresh rate. The menus ran at 120 FPS, and races between 40 and 56, with 14 to
15 ms of GPU work a frame.

The route to the festival appears after resuming a save made during the opening's drive (`sub_828D8AB0` in
`app/src/fh1_guest_fixes.cpp`).

**On the PC**, with the current code:

- the whole program compiles and links, and `check_binary.py` finds no undefined symbols, no system call the console refuses
  and no read of the timer register that faults there;
- all 10,116 ordinary shader variants compile with the console's compiler, and the renderer's own loader reads the cache
  they are in (`tools/switch2/tests/check_shader_cache.cpp`);
- the output pass's shaders, which the console compiles itself, compile too;
- the SDK's instruction forms give the results of the ones they replace, on an emulated CPU.

**Not checked on a console yet:**

- the frame rates since the merge;
- glitches and long sessions, which nobody has looked at closely.

The newest `logs/fh1nx_NNN.log` has the frame times and any error.

**Since then: performance waves 9 and 10** (2026-12-24: new GLSL for the draw shaders, depth copies to R32F, clears, native
functions, prefetches). They were merged without a Switch 2 at hand: the hand-written C++ passes the compiler's syntax check with
this build's flags and the public libounce and drako3d headers (all but `fh1_dk_uam2.cpp`, whose `uam2rt.h` was not at hand),
but nothing was linked or run. The shaders have to be made
again (step "shaders" of `build.py`; an older `shadercache_dksh_sw2.bin` does not match). If a picture breaks that `5d2c685` draws,
look there first.

**Not in this build:** frame generation (its shaders are Maxwell's), the tiled cache (its sizes were measured for Maxwell),
the Switch 1's clock and SaltyNX handling, and link-time and profile-guided optimisation (`-D FH1_LTO=ON` is there, not
tried).
