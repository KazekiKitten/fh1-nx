# One NRO for the base game and Title Update 4: the designs compared

2026-12-24. A study only: nothing here is implemented or has run on a console. Goal: players get one `fh1nx.nro`; it runs
the base game (0.0.0.10), or Title Update 4 (TU4) when the update's files are in `title-update-v4/`, and base players lose
nothing.

**Recommendation: design B.** The TU4 program travels compressed in `fh1nx.nro`'s RomFS, is unpacked once to the SD card, and
hbloader starts it. It waits for the user's yes to its costs (last section).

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

## The designs

| | A: both linked into one program | **B: TU4 in RomFS, started by hbloader** | C: our own loader maps TU4 in the process |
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
  leftover threads). libnx calls `userAppInit` before the C++ constructors, with the SD card mounted; nobody defines it yet.
- Leaving the game is unchanged: the SDK ends the process through the applet service, so TU4 closes to the HOME menu too.

## How it would behave

- **Choice:** `fh1_title_update = "auto"` (default), `"off"` or `"on"` in `fh1nx.toml`, read by a small parser in `userAppInit`. `auto`
  starts TU4 when all four files have the right sizes and the three `.xexp` the right SHA-256 (`kTu4Files`; today only their
  existence is checked). `media.zip` (11 MB) by size only. A raw STFS package is unpacked first by the base program, as
  `fh1_dlc.cpp` does now, and TU4 starts the next time.
- **Anything missing or wrong** (files, payload, SD space, no next-load support): the base game starts and the log says why. `"on"`
  does the same; it cannot run what is not there.
- **Unpacking:** to a `.part` file, renamed when its size and hash are right, without the `.nro` extension so that hbmenu does not
  list it. The NRO's build ID tells whether a new release needs it again.
- **Saves:** TU4 loads base saves. The base game cannot load a TU4 save: it stays on PRESS START (Pinyon Shift measured it,
  `TITLE_UPDATE_V4_BACKLOG.md`). With an automatic choice, a deleted update file would do exactly that to a player. So TU4 gets
  its own save folder, copied from the base one at its first start; the base saves are never touched. Progress does not travel
  between the two afterwards.
- **Settings:** one `fh1nx.toml`. The guest thread addresses are in the built-in defaults of each program, not in the player's file.
- **Shader files:** shared: a cache entry's key is the shader itself, and the header names the compiler. Pinyon Shift saw TU4 use 163 shaders the base game does not; whether the release's
  packages have them is unknown.
- **Crash symbols:** two ELFs per release; the log must name the version in its first lines.
- **Installer site:** no change, it already writes `title-update-v4/`. **Switch 2:** no payload, no check, same build.

## What is not known

- No session log in `.local/sessions` mentions TU4: **there is no record of the TU4 program ever starting on a console.**
- TU4 would be slower than the base game: no LTO, no PGO profile (it needs its own capture drive), generated code without the later
  passes, and none of the 15 base-only native files (FMOD, physics, D3D, videos).
- Console times. Estimates: the unpacking 7-9 s at the 12-15 MB/s the frame dumps were written with (2026-11-15, while the game
  ran), plus decompression (0.2 s on the PC); the second load a few seconds on every TU4 start.

## The decision

1. Accept B's costs? The last release zip goes from 69.7 to about 99 MB for everyone; TU4 players also get a 102 MB file on
   the SD card, written once per release.
2. `auto` from the first release, or `off` until TU4 has been played on a console? The installer already gives people
   `title-update-v4/`, so with `auto` they move to TU4, today the slower and untried program, by updating the NRO.
   Recommended: build it with `auto`, and change the default to `off` if TU4 has not passed a console test by release day.
3. Separate saves for TU4, as above? Recommended.
