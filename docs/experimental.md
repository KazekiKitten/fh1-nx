# Weather and the features from the PC ports

Made on the branch `experimental` (2026-12-25), in main since 2026-12-26: five features from the PC ports and weather. All are on
by default but the realistic lighting and the wipers. The settings menu has the radio on AUDIO, the realistic lighting on LIGHTING and the rest on
GAMEPLAY. With all of them off the picture and the speed are what they were before.
Costs are estimates until a line says "measured".

## Overview

| Feature | Setting | Versions | Source | Cost (estimate) |
|---|---|---|---|---|
| Short loading screens | `fh1_short_loading` = true | both | Pinyon Shift `src/guest_native/loading_screen.cpp` (BSD-3-Clause) | none |
| Fast radio | `fh1_radio_switch` = "fast" (default), "game", "instant" | both | ReImagined `hooks/radio_station.cpp` (GPL-3.0-or-later) | none |
| Realistic lighting | `fh1_world_lighting` = "console", "realistic" | both | ReImagined `hooks/world_lighting.cpp`, `platform/world_lighting.h` | none on the GPU |
| Immersive camera | `fh1_immersive_camera` = true (restart), then Pinyon Shift's four strengths live | both | Pinyon Shift `mods_src/builtin/immersive_camera`, `tools/build-mod-archives.py` | none; one 0.2-11 MB file written once |
| Custom Race | `fh1_custom_race` = true | TU4, offline | ReImagined `hooks/custom_race.cpp`, `platform/custom_race.h` | none |
| Weather | `fh1_weather` = "changing"/"dynamic" (default), "off", "overcast", "rain", "storm", "snow", "blizzard", "winter"; `fh1_weather_cold_front` = "auto", "off", "on"; `fh1_weather_race` = "clear", "overcast", "rain", "storm", "snow", "blizzard", "match", "dynamic" | both | ours | build 4, measured: 1-2.5 ms of GPU standing, about 3 in a race (overcast/clear: none); build 5 about 2-2.5 in a race (estimate) |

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
| Custom Race: the event card | - | 82733A68 82738948 82727530 | pointer (`live/coop_map_event_nx.cpp` hooks its base twins only) |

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

## Weather

A weather is seven amounts (`Look` in `fh1_rain_core.h`): cloud, rain, snow, storm, snow on the ground, how thick the air is, wind.
Each fades on its own (15 s; the ground's snow 40-60 s), so any weather runs into any other. The look only: grip does not change.

| Weather | Looks like | Is made of |
|---|---|---|
| Overcast | Soft grey daylight, no hard shadows, far hills pale | Constants of the game's own light, fog and sky. Nothing drawn |
| Rain | A steady shower | The above and the rain's layers (below) at 0.8 |
| Thunderstorm | Forza Horizon 2's: dark blue-grey clouds, slanting rain, lightning that lights the clouds and the land, thunder after it | Rain at 1.0, darker light, wind, a bolt and its glow in the sky for a second |
| Snow | Large calm flakes, white verges and trees, grey tracks on the road, bright soft light | Ground snow and flakes. No wet road and no water on cars, the rain's two dearest layers |
| Blizzard | Forza Horizon 3's Blizzard Mountain: a white-out at 130 m, flakes flying sideways, snow snaking over the road | The same with a gale: more flakes, thicker fog |
| Dynamic (`changing`/`dynamic`) | Natural Colorado weather fronts: ~49 % clear, ~27 % overcast, ~20 % rain or snow, ~4 % storm or blizzard. No hard cuts (60-90 s blends, 4-6 min dwell, 2-3 min severe peaks) | `src/renderer/fh1_dynamic_weather.h`: elevation snowline at Y = 210 m (±15 m hysteresis; Festival -12 m, Carson -15 m, lower Red Rock 12-160 m get Rain->Storm; Eagle Ridge 228-331 m, East Peaks 250-430 m, Red Rock Pass 270-357 m get Snow->Blizzard). `fh1_weather_cold_front` ("auto" ~12 % rare cycle, "off", "on") lowers the snowline to -100 m. Races obey `fh1_weather_race` (default "clear", or preset / "match" / "dynamic") and Custom Race's WEATHER row (TU4) |
| Winter (`winter`) | The same dynamic cycle with snow everywhere; the ground stays white between showers | Same controller with permanent cold front and persistent ground snow |

What costs nothing does most of the work: light, fog and sky are the game's own constants. GPU time of what is drawn, on the PC in the
same scene (a car, traffic, 1280 x 720), and what that would be on the console if it scales as the rain did (an estimate until measured):

| | PC | Console, handheld |
|---|---|---|
| Overcast | 0 | 0 |
| Rain, storm | 0.031 ms, 0.030 in the cockpit (0.036 and 0.047 before the drops' cells); a lightning adds under 0.001 for a second | about 2 ms |
| Snow | 0.022 ms: the ground 0.020, flakes 0.001 | about 1.5 ms |
| Blizzard | 0.030 ms: the ground 0.025, flakes 0.004 | about 2 ms |

| Part | File |
|---|---|
| Which weather, its amounts, the constants of every shader | `src/renderer/fh1_rain_core.h` |
| Dynamic weather state machine, elevation gating, cold fronts, race overrides | `src/renderer/fh1_dynamic_weather.h` (`tools/tests/run_dynamic_weather_test.sh`) |
| Light and fog | `app/src/fh1_world_lighting.h`, `.cpp` |
| Sky, clouds and sun | `src/renderer/fh1_weather_sky.h` |
| When lightning strikes, its flash and thunder | `src/renderer/fh1_storm_core.h` |
| Sounds | `app/src/fh1_rain_sound.h` (rain), `fh1_weather_sound.h` (wind, thunder) |
| The pass, and the rain's layers | `src/renderer/fh1_dk_rain.cpp` |
| Snow on the ground, flakes, lightning | `fh1_dk_snow_ground.cpp`, `fh1_dk_snowfall.cpp`, `fh1_dk_lightning.cpp` |

Lightning brightens at most twice in any second (`storm_test`) and never fills the screen with white (photosensitivity, WCAG 2.3.1).

The ground's snow lies on what faces up and is not a car, from the scene's depth and stencil; people get a dusting too. On the road
(the same stencil bit as the wet road's) it is slush. Painted lines are drawn over the road with a depth offset and no depth: they leave the
bit alone, or the snow would cover their whole patch. Not there: snow on cars, tyre tracks, and snow in the mirrors.

### The rain's layers

| Layer | How | Where | Cost (estimate) |
|---|---|---|---|
| Streaks | Up to 7600 quads in a 30 x 13 x 30 m box that repeats over the world, made in the vertex shader from `gl_VertexID`. Length and direction are 21 ms of the drop's movement against the camera's | `src/renderer/fh1_dk_rain.cpp`, `fh1_rain_core.h` | 7600 quads, about 0.06 of a screen in pixels |
| Light and fog | Darker sun, brighter grey sky light, thicker and nearer fog in the track's own light block, after the realistic lighting | `app/src/fh1_world_lighting.cpp` | none on the GPU |
| Wet road | Darker, puddles, and a search of up to 7 steps in the last frame's picture for the reflection (the overcast sky where it finds none), for one pixel in four into a 640 x 360 image. Then a full-size pass over the road's pixels lays it down and adds the ripples. Wet in 18 s, dry in 45 s | `fh1_dk_rain.cpp` (`kRoadFs`, `kWaterFs`) | the dearest layer: 65-90 % of build 3's rain on the PC, where the half size takes 40-55 % off it |
| Water on the cars | Resting beads and drops that run down, on the cars closer than 17 m, in the car's own space so they move with it | `kCarFs`, `kDrops` | 0.2-0.5 ms |
| Cells of the drops | What a resting or running drop and a ring need this frame, worked out once a cell in a 128 x 128 image instead of once a pixel; it takes most of the sines out of the car, windscreen and road shaders (768 to 492, 576 to 312 and 180 to 132 instructions). The puddles' pattern is an image too, drawn once | `kCellsFs`, `kHollowsFs` | under 0.1 ms |
| Splashes | Up to 640 quads that find the ground in the scene's depth | `kSplashVs` | under 0.1 ms |
| Wheel spray | 28 soft puffs behind each of the 8 nearest cars, from their speed. All of what weather costs more when moving; 28 octagons took over from 32 quads | `kSprayVs` | none standing, 1.2-1.8 ms in a race with 32 quads (build 4, measured as the difference), about half of it now |
| Drops on the lens | 64 small drops that show the picture bent; outside views only | `kLensVs` | under 0.1 ms |
| Drops on the windscreen | Cockpit view only, instead of the lens: they run down, and up at speed. Drawn 1.3 m away, so the cabin hides them | `kGlassFs` | 0.8-1.5 ms, instead of the lens drops |
| Wipers | `fh1_wipers` = false (default). Cockpit view only. Two simple blades in the windscreen drops' own shader, placed from the car's middle and mirrored for right-hand drive. They clear the drops, which come back in about 2 s. The less falls, the longer they rest. One set of values for every car, the middle of where the cars' own wipers are; those stay where they are. A second pass draws the blades over the hood and the body, which are told from the cabin by the draw's own middle and radius. The driver's wiper ends at the pillar (`PastThePillar`). The wet road mirrors a 640x360 copy of the scene made before the blades (`espejo`). None on the six open cars without a real windscreen (`HasWindscreen`) | `kGlassFs` (`Wiper`), `kMirrorFs`, `rain::Wipers`, `rain::OutsideTheGlass` | not measured |
| Sky | Constants of the game's own sky, cloud, sun and star shaders, changed for those draws only | `fh1_weather_sky.h`, `app/src/fh1_dk_graphics.cpp` (`CieloCubierto`) | none |
| Sound | An 8 s loop made from noise and drops at the first shower (83 frames, a piece each), 3 MB of memory | `app/src/fh1_rain_sound.h` | two multiply-adds a sample on the audio thread |

- **Draw point:** once a frame at the first copy after the sky draw, so before the HUD and the post effects. Depth test on, no depth
  write: cars, walls and roofs hide the drops behind them. None within 1.3 m of the camera, so none inside the cockpit.
- **Camera:** read from the vertex constants the scene leaves behind (c128-c131 projection, c243-c245 view).
- **The scene target holds the square root of the light**, and is mirrored and upside down until the game's last pass.
- **Shader fingerprints:** the renderer keeps two for each shader. The sky's are `Shader::huella` (the container's hash). The first
  console build compared the microcode's own hash, so it had the rain's light and no streaks or grey sky. To check a change here on
  the PC: `gpu_pipeline_bench --workload a` with the rain's shared values set has exactly one draw more a frame.
- **Fog in CTrackPresentation:** colour +0x510, density +0x520, start +0x524 (m), scatter +0x530. Density and start move together: the game's own fog can be dense from 1 km on. Values out of range are left alone.
- **Off:** no draw, no shader compile, no memory, no sound; the light hook reads one setting a frame.
- **The sound needs the SDK's branch `experimental`** (`RexSwitchSetAmbientLoop`, `RexSwitchPlayAmbientOnce`). The calls are weak: with another SDK
  the weather is silent.
- **Measured on the console** (build 3, TU4, handheld, logs of 2026-12-25; the full-size road): rain 2.3-3.0 ms a frame on average, 4.2-4.8 in a race
  with 2400-2800 draws. The race took 35-37 ms of GPU and ran at 27 fps; free roam held 30 with 1-2 ms to spare.
- **Build 4**, scripted races (TU4, handheld, 1020/460/1333), fps / GPU ms / frames over 35 ms: off 29.9 / 30.5 / 6 %, overcast 29.7 / 31.6 /
  11 %, snow 29.2 / 33.4 / 25 %, blizzard 28.7 / 33.0 / 33 %, rain 28.6 / 33.8 / 43 %, storm 28.3 / 34.5 / 49 %. Weather itself took 2.9-3.1 ms.
- **Shaders:** the thirteen rain shaders are compiled on the console by the compile thread when the setting is first on, not taken from
  the package. Nothing is drawn until all are ready (some seconds), and the game does not wait.
- **What is road and what is a car:** the scene's stencil. The game writes 0 for the world and a number of 1-63 for each car; with the
  rain on, draws with a road pixel shader (`kRoadPs`) write bit 64 too, those with a depth offset and no depth (painted lines) keep it, and the game's own stencil tests are told to ignore that bit.
- **Roofs:** the game's reverb zones (`app/src/fh1_rain_tunnels.cpp`): tunnels, underpasses, car parks and warehouses are triangles on
  the map with a height band. They go into a 96 x 96 m map around the camera that every layer looks at, and mute the sound. The
  function is an exact twin (base 82B9B668, TU4 82C59DC8), reached by pointer. The same call says which camera is in use.
- **With `fh1_msaa`** only the streaks are drawn.

Not there: wet grass and dirt, water on people and buildings, and true reflections of what is outside the picture (past
its sides the picture is read turned over). A roof the game has no echo for (a bridge, a petrol station) does not stop the rain.

Checked on the PC: `tools/tests/run_rain_test.sh`, `run_storm_test.sh`, `run_weather_sky_test.sh`, `run_weather_sound_test.sh`, and the real renderer over three captured frames through an OpenGL stand-in for
deko3d (chase, cockpit, a scene with people), dry, wet and under a test roof; every rain shader compiles with uam. To check on the console: the shader compile when the setting goes on and the sound pieces at the first shower (a hitch?), GPU ms with rain on against off in the
same spot, day and night, cockpit and chase, a tunnel (in and out), the pause menu and a loading screen (the sound must fade), both versions.
