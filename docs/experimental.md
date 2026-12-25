# Experimental features

The plan for the branch `experimental` (2026-12-25, from main a78fecb). Five features from the PC ports and rain. Everything here
is a setting on one new menu page, EXPERIMENTAL, off by default. With all of them off the picture and the speed stay main's.
Costs are estimates until a line says "measured".

## Overview

| Feature | Setting | Versions | Source | Cost (estimate) |
|---|---|---|---|---|
| Short loading screens | `fh1_short_loading` = false | both | Pinyon Shift `src/guest_native/loading_screen.cpp` (BSD-3-Clause) | none |
| Fast radio | `fh1_radio_switch` = "game", "fast", "instant" | both | ReImagined `hooks/radio_station.cpp` (GPL-3.0-or-later) | none |
| Realistic lighting | `fh1_world_lighting` = "console", "realistic" | both | ReImagined `hooks/world_lighting.cpp`, `platform/world_lighting.h` | none on the GPU |
| Immersive camera | `fh1_immersive_camera` = false (restart), then Pinyon Shift's four strengths live | both | Pinyon Shift `mods_src/builtin/immersive_camera`, `tools/build-mod-archives.py` | none; one 0.2-11 MB file written once |
| Custom Race | `fh1_custom_race` = false | TU4, offline | ReImagined `hooks/custom_race.cpp`, `platform/custom_race.h` | none |
| Rain | `fh1_rain` = "off", "on", "changing" | both | ours | 0.5-1.5 ms of GPU |

Order: loading, radio, lighting and camera in parallel, Custom Race beside them, rain on its own. One build at the end of the batch.

## The guest functions

Every pair below is an exact twin in `out/tu4_map/functions.tsv` (the same code, only relocated addresses).

| Feature | Base | TU4 | Reached by |
|---|---|---|---|
| Loading screen's show method | 825A2CB8 | 8261A100 | pointer |
| Radio: may the station change | 82596958 | 8260D7D0 | direct call |
| Radio: change station | 82BDA720 | 82C99A98 | pointer |
| Radio: fade update | 82BDA820 | 82C99B98 | direct call |
| Light: SetAnimatedSettings | 82D4F258 | 82E114D8 | pointer |
| Light: CDynamicPost::Update | 824F1AE0 | 8255D848 | direct call |
| Camera layer (hook already generated) | 82857B00 | 82907F88 | mid-function hook |
| Custom Race | - | 82755D60 827472D0 8275FEF8 8274DF78 8275FFA8 (hub), 827303E8 82739190 827142C0 82736B08 (page) | pointer |
| Custom Race: the event card, shared with Co-op Festival | - | 82733A68 82738948 82727530 | already ours (`live/coop_map_event_nx.cpp`) |

A replaced function that is called directly has to be in the route list of `app/CMakeLists.txt` and in `host_overridden_functions`,
or the replacement never runs. `tools/check_overrides.py` finds a missed one. No codegen run is needed: the route step only turns
`__imp__sub_X` calls into `sub_X`. It rewrites `generated/`, so this branch builds from its own copy of both trees (btrfs
reflink copies: no disk space), never from main's.

## What can go wrong

- **Lighting:** upstream never tested it at night or on the base game. Test noon, dusk, night, a tunnel, on both.
- **Radio:** a press while the old station fades out must reach the newest station, not leave the radio silent.
- **Loading:** if the Switch loads slower than the 1-3 s minimum there is nothing to gain. The log says how long a screen was up.
- **Camera:** the game reads archives through `zipmanifest.xml`; a wrong directory offset there is a game that does not start. The
  patched archive is only used when its check passes, and the original is never written. The asset pack must work too.
- **Custom Race:** shadow tables in the game's own database, and a pressed A handed to the event card. Its tables must be gone when
  the race ends, is left, or fails. Offline only, so no online session sees it.

## Tests

- PC: a host test for each piece of logic (`tools/tests/run_*`), and a compile of every file for both programs.
- Console, by the user, stock clocks 1020/460/1333: first everything off against v1.0.0 in the same spot (GPU ms, FPS), then each
  setting on its own, then all of them, on the base game and on TU4.

## Rain

One rain amount from 0 to 1 drives every layer.
