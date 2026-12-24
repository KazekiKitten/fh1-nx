# One NRO for the base game and Title Update 4

2026-12-24. Players get one `fh1nx.nro`. It runs the base game (0.0.0.10), or Title Update 4 (TU4) when the update's files
are in `title-update-v4/`; base players lose nothing. Implemented as design B below, after the user's yes to its costs.
It runs on the console since 2026-12-24 and is in the release since v1.0.0 ([progress.md](progress.md)).

## How it works

The TU4 program (`fh1nx_v4.nro`) travels compressed in `fh1nx.nro`'s RomFS, is unpacked once per release to the SD card, and the
homebrew loader starts it in the base game's place.

| Part | Where |
|---|---|
| The start: libnx calls `userAppInit` with the SD card mounted, before the C++ constructors | `app/src/fh1_tu4_launcher.cpp` (Switch 1, base program only) |
| The choice, the checks, the unpacker, the copy of the saves, the failed starts | `app/src/fh1_tu4_launch_core.h` (C stdio only, tested on the PC) |
| **The default of the setting, one line** | `kTitleUpdateDefault` there |
| TU4's folders, the log line, the menu row, a raw package | `app/src/fh1_dlc.cpp` |
| "It got to a running game": 600 images presented, or closed by the player | `IssueSwap` in `app/src/fh1_dk_graphics.cpp`, `OnShutdown` in `main.cpp` |
| Building both and packing | `tools/switch/build_single_nro.sh` ([building.md](building.md)) |
| Test | `tools/tests/run_tu4_launch_test.sh` |

Every start of `fh1nx.nro`, in this order; the first "no" starts the base game, and the log's `[tu4] program:` line says why:

1. `fh1_title_update` in `fh1nx.toml` is not `"off"`. (Read by a small parser: the SDK loads the file much later.)
2. `title-update-v4/` exists (or `fh1_update_root`). A base player's start ends here: two small file reads.
3. The four files have their sizes, and the three `.xexp` their SHA-256 (4.6 MB). `media.zip` (11 MB) by size only.
4. The loader can start a next program, and the RomFS has the payload.
5. Not two failed starts in a row: with `"auto"` the base game then stays until the setting changes or a new release comes; with
   `"on"` it gets one start and TU4 is tried again.
6. `tu4/fh1nx-tu4-<hash>.bin` is there with its size (after a failed start its SHA-256 too), or is unpacked: other releases'
   files are removed, free space checked, written to `.part`, checked against the manifest's size and SHA-256, renamed. It is not
   named `.nro`, so hbmenu does not list it.
7. The base saves are copied to `fh1nx-tu4/`, if that folder does not exist.
8. The start is counted in `tu4/failed-starts.txt`. If that cannot be written, a crash could not be noticed: base game.
9. `envSetNextLoad` with this program's own arguments, and the program ends. TU4 sees `argv[0]` = `fh1nx.nro`: the same folder,
   `fh1nx.toml`, logs and shader files.

**Saves.** TU4 loads base saves, but the base game stays on PRESS START with a TU4 save (Pinyon Shift measured it). So TU4 plays in
`fh1nx-tu4/`, its guest `cache:` too, and only reads `fh1nx/`, once. The copy is made in `fh1nx-tu4.partial` and renamed, so an
interrupted one is thrown away and made again. Installed DLC packs are not copied, both read the same ones. The older
`fh1nx_v4.nro` saved into `fh1nx/` after a one-time backup to `backups/pre-v4/`: no release ever had it, so this is a log warning
and a README paragraph, not a migration. That backup is still made when `--user_data_root` names a folder of the player's own.

**A raw Xbox 360 package** in `title-update-v4/` is unpacked by the base game, and the next start plays TU4.

**Crash reports.** Two ELFs per release. The `[tu4] program:` line says which one the report belongs to.

**Switch 2:** no launcher, no payload, no menu row; its build is unchanged.

## The shaders

The release's shader files are made from the disc. TU4's containers (its `default.xex` and `media.zip`) were compared with them on
the PC:

- `default.xex`: 497 containers, 496 with a microcode the library has, 1 missing in both games (the memory-export one).
- `media.zip` ships six car shader files again (2,530 shaders). **The renderer would have recognised none of them**: every microcode
  ends in 8 bytes that name its file's debug information, and those are new. Every car would have been invisible. For 2,499 the
  code, constants and header are the library's, so `ShadersNativos::Identificar` now compares a program it does not find again
  without those 8 bytes. With the real function and packages: 0 found before, 2,499 after, all with GLSL. The base game's
  shaders are found by the first comparison, as before.
- **31 (28 different ones) are really new:** the pixel shaders of the cars' lights and glass (they got `alphaDirtAmount` and damage
  textures) and one drop shadow. Their draws are skipped: on TU4 **the cars' light lenses and light glass are missing**, with
  a log line "shader not identified". No stutter, no crash.

What it needs: the shader chain of [shaders.md](shaders.md) with TU4's `media.zip` added to the containers, then new
`fh1_shaders.nfsspv`, `deko3d_glsl.bin` and `shadercache_dksh.bin`. These are files next to the NRO; no program changes.

## TU4's generated code

Since 2026-12-24 TU4 is translated, processed and built like the base game. Until then it was the generator's plain output (no passes,
volatile guest accesses, no LTO, no profile) and the slowest form there is. The steps, in this order:

1. `tools/switch/setup_tu4_codegen.py` stages the files, writes TU4's own program headers (`patched/`, from
   `tools/switch/tu4_header.cpp`: its import records are at other addresses) and runs the generator with the base game's speed options
   (`config/rexglue/analysis-v4/fh1-nx-*.toml`).
2. `tools/codegen_post.sh --tu4` runs the exact passes on `generated-v4/`, with the lists that name guest addresses translated.
3. `tools/switch/tu4_pgo.py`, then `tools/switch/tu4_pgo.py --fit`: the base game's profile under TU4's names (`pgo-v4/`). GCC drops
   the record of a function whose control flow differs, and the base's hooks and prefetch rules make it differ in functions with the
   same guest code: `--fit` moves those counts onto TU4's own flow graph (it compiles every guest file once).
4. `tools/switch/build_title_v4.sh`: LTO, that profile, TU4's hot function order.

**Every guest address comes from `tools/switch/tu4_map.py`** (`map`, `lists`, `natives`): 60,977 of the base's 77,003 functions have an
exact twin, the same code apart from relocated addresses. Only those carry a list entry or a native over; a
prefetch rule, which changes no result, may also follow its load into a changed function. After a change of the
base's lists: `tu4_map.py map`, then `lists`.

**Natives.** The 15 native files serve both programs (`app/src/fh1_tu4_natives.h`). TU4 changed the wheel and car structs the car
physics reads: those natives and the AI physics hook take their offsets from `app/src/fh1_fisica_nativo_campos.h`, and
`tools/reverb_test/run.sh --tu4` and `tools/tests/run_fisica_nativo2_test.sh --tu4` compare them with TU4's own code (`--mal`: with one
offset wrong, which must fail). **A function the host replaces has to be in two lists**, the route list in
`app/CMakeLists.txt` and `host_overridden_functions` in `fh1-nx-codegen.toml`, or generated code calls it directly and the
replacement never runs. `tools/check_overrides.py` finds those: the plain build of 2026-12-24 had 5 (`pow` among them).

**Settings with a guest address.** Both programs read one `fh1nx.toml`. A thread list with the other version's addresses matches no
thread, so the first TU4 sessions ran with no thread priorities. Each program translates the known ones at start
(`app/src/fh1_thread_entries.h`).

## Limits

- The first start is black for as long as the unpacking takes: an estimated 10 to 20 s, not measured on a console.
- A TU4 start loads two programs (94 + 102 MB), a few seconds more than the base game's.
- Closing TU4 from the HOME menu before 600 images were shown counts as a failed start if the program gets no time to end.
- A fatal crash of TU4 costs two starts before `"auto"` gives the base game back; `"off"` works at once.
- `nxlink -s` output does not reach the PC from TU4.

# The study it came from

## Measured on the PC

The W10 base NRO (LTO, PGO, 2026-12-24) and the last TU4 NRO (no LTO, no PGO, volatile guest accesses, 2026-12-19):

| | base | TU4 |
|---|---:|---:|
| NRO | 94.3 MB | 101.6 MB |
| NRO, zstd -19 | 33.4 MB | 29.3 MB |
| build (ninja log, wall time) | 29 min | 22 min |

- TU4's generated code and its two facades are 76.6 MB of text, unwind data and tables: the least a second game adds to one image.
- zstd against the base NRO as a dictionary (`--patch-from`) gives 25.2 MB instead of 29.3: not worth the extra step.
- Room left at the top of the process heap, lowest value logged: 67 MB (2026-11-23), 149 MB (2026-11-23), 313, 356, 361, 405 and
  417 MB (2026-12-24, five sessions). The image heap is capped since, but it still takes what the scene needs.

## The designs compared

| | A: both linked into one program | **B: TU4 in RomFS, started by hbloader (chosen)** | C: our own loader maps TU4 in the process |
|---|---|---|---|
| RAM, base players | **+77 MB or more**, always | 0 | 0 |
| `fh1nx.nro` | about 175 MB (estimate) | 123.6 MB | 123.6 MB |
| NRO alone, zipped (today 45.0 MB) | not measured | 74.2 MB | 74.2 MB |
| SD write | none | 101.6 MB once per release, TU4 players only | none |
| start, base players | 77 MB more to load | the same (Sphaira: +29 MB read) | as B |
| start, TU4 players | 77 MB more to load | two NRO loads (94 + 102 MB) | two loads |
| build | one link over both trees | today's two builds in a row, about 51 min | as B |
| new code | large: ~28 files compiled twice, every `sub_` renamed | small: a start-up check and an unpacker | small but delicate |
| main risk | out of memory; LTO over 680 MB of source | the SD write | cannot be tested off a console |

**A** loses the goal by itself: a scene that left 67 MB would not have fitted. The LTO link of one tree was already tuned to stay
within 16 GB of PC memory (`FH1_LTO` in `app/CMakeLists.txt`).

**C** would save the SD write. But hbloader sends every CPU exception to the address where *it* mapped the NRO (`g_nroAddr`,
`trampoline.s`), and this port runs on handled faults. TU4, which is larger, would have to be mapped at exactly the base NRO's
address, after unmapping the code that is doing it. A possible later step if the SD write turns out to bother people.

Also looked at: a small launcher with both games in RomFS (then base players pay the SD write too), and loading only the game
code as a module (the app's code is version-dependent too, and a module cannot be part of the LTO build).

## Why B works: what the sources say

nx-hbloader 82b9512, libnx 846b36e, Sphaira 201445a (its forwarders use their own hbloader).

- hbloader opens the next NRO with only `sdmc:` mounted, so the path must be a file on the SD card: RomFS cannot be named. It
  checks the NRO magic, not the extension.
- hbloader reads `header->size` bytes: icon, NACP and RomFS stay on the card. **Sphaira's reads the whole file**, but gives the
  memory after the NRO's own size to the program's heap. So the payload costs no RAM in either, only reading time in Sphaira's;
  that is why it is compressed.
- `envSetNextLoad(path, argv)` takes the two apart. With `argv[0]` left as `fh1nx.nro`, TU4 finds the same folder, settings and
  logs, `SphairaForwarderOfThisNro` still recognises the forwarder, and the title's own relaunch goes through `fh1nx.nro` again
  (`RelaunchSwitch` names that file; today a relaunch in `fh1nx_v4.nro` would start the base game).
- Four-core mode belongs to the process, and the process stays the same. Sphaira's also resets the main thread's cores before
  every NRO.
- Handing over must happen before the program has threads (the SDK's note in `windowed_app_main_switch.cpp`: hbmenu crashed on
  leftover threads). libnx calls `userAppInit` before the C++ constructors, with the SD card mounted.
- Leaving the game is unchanged: the SDK ends the process through the applet service, so TU4 closes to the HOME menu too.
