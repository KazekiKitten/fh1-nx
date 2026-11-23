# Performance round, 2026-11-16 (from the fh1nx-veinte19 log)

The goal the player set: a stable 20 FPS in heavy races and 30 FPS in light scenes at stock clocks (CPU 1020, GPU 460.8,
memory 1331.2 MHz, handheld), with the picture as it is (4x MSAA is now the default), and the audio thread on core 3
left alone. This page is the reading of that log, what was found wrong, the decisions, and what comes next. The numbers
are from `.local/sessions/2026-11-16-veinte19` (137 windows, 23 minutes of a race and free roam).

## What the log says

FPS by draws a frame (veinte19, 4x MSAA, the command thread on one thread):

| Draws | FPS | Command thread | GPU busy | Frame |
|---|---|---|---|---|
| 1,000-1,499 | 25.1 | 25 ms | 38.6 ms | 40.6 ms |
| 1,500-1,999 | 22.7 | 33 ms | 40.9 ms | 45.8 ms |
| 2,000-2,499 | 21.1 | 41 ms | 43.5 ms | 47 ms |
| 2,500-2,999 | 18.5 | 48 ms | 44.5 ms | 50.4 ms |
| 3,000-3,499 | 15.5 | 61 ms | 49.3 ms | 65.3 ms |
| 3,500-3,999 | 13.5 | 70 ms | 52.1 ms | 75.6 ms |
| 4,000+ | 12.6 | 76 ms | 54.4 ms | 78.4 ms |

- Up to about 2,500 draws the GPU and the command thread are both near 45 ms: one is the limit as much as the other.
  Above 3,000 the command thread (98 % of core 1) is the limit by far.
- The GPU has a floor: at 1,000-1,500 draws it is already 38.6 ms (scene 21.5, copies 8.1, post-processing 6.1). That
  is why light scenes do not reach 30: 30 FPS needs under 33 ms. Against the MSAA-off runs (veinte17) 4x MSAA costs
  about 2.5 ms in copies and 1-3 ms in the scene.
- Core 3 (the mixer, the audio output, 37 % of a core) is 60 % idle, cores 0 and 2 about 93 % full.

## What was wrong (found by reading the log against the earlier ones)

1. **The command thread split was off.** `gpu_record_thread = false` in the staged toml, left from the black-lines
   investigation (a frame dump needs one thread). veinte5-veinte8 ran with the split; it gave heavy scenes
   15.0 -> 18.5 FPS (2026-11-10) and 20.8 / 18.3 / 16.8 / 15.3 FPS at 2,000 / 2,500 / 3,000 / 3,500 draws against
   18.8 / 16.3 / 14.4 / 13.9 without it. Since veinte11 every run had the one thread at 98 %.
   **Fixed:** `gpu_record_thread = true` is the built-in default again (`app/fh1_switch_defaults.toml`), and the staged
   toml no longer turns it off. A frame dump needs `gpu_record_thread = false` in `fh1nx.toml`.
2. **The 32 kHz default broke the native audio output (my change, veinte19).** The native output only played 48 and
   24 kHz; at 32 kHz it declined and the game's XAudio2 pass played FMOD's voice: **1.81 % of the audio blocks without
   data in 99 of 137 windows, against 0.00 % in every earlier run.** That is audible stutter, not a frame-rate matter.
   **Fixed:** the native output has a 32 kHz path (`ReadBlockThird` in `fmod_output.cpp`): three host blocks take 512
   FMOD frames (170, 171, 171), each output frame a cubic (Catmull-Rom) interpolation, no drift, nothing read ahead of
   FMOD's cursor. Checked on the PC against an ideal 3 kHz sine (worst error 0.0017 of 0.5) and for the group sums.
3. **The mixer's priority on core 3 was overwritten.** `switch_system_core_mixer_priority` gives it 0x2D, but
   `switch_guest_priority_entries` (which lists 82FB4AF8) set it to 0x3A right after: the profile showed
   "Guest 82FB4AF8 ... priority 0x3A, preferred core 3". **Fixed** in the SDK (`xthread.cpp`): a guest thread moved to
   the system core keeps the priority it got there. Core 3's order is now audio output 0x2A, Audio Worker 0x2B, mixer
   0x2D, everything else lower.
4. **Stale PGO profile.** `pgo/` is from 2026-11-05. The renderer, the command processor and the app have changed a
   lot since (the split, MSAA, the headlight cut...), and a function changed after the profile loses it
   (`-Wno-coverage-mismatch`). On 2026-11-10 the recording of a draw went from 7.8-8.6 to 9.2-10.2 us for that reason;
   veinte19 shows 8.9-9.4. **Not fixed in this round** (the profile must be taken on the final code): see "Next".
5. Smaller: the per-draw GPU profile every 20 s is now every 60 s in the staged toml (its frame costs a few ms more; the
   median "longest frame" of the windows that held one was 88 ms against 84).

Checked and found fine: the stall lines at 23:25 are the console being put to sleep (385 s without a frame), not a
hitch; XMA warnings (551) are the same as in veinte8 (496); the geometry store hit rate is 98.8 %; the 3 D3D draw
modes' counters are small; no per-draw cost rose since the earlier logs (18-20 us of command thread a draw).

## Decisions

- **Core 3 keeps only audio.** FMOD's second thread (82BAF5C8, 13 % of a core) and the world streamer (82E4B478,
  11 %) would relieve cores 0 and 2, but renut-nx found core 3 "full, audio stuttered" with more on it and 82E4B478
  spins when raised. The SDK has the option now (`switch_system_core_entries = "82BAF5C8:2E,82E4B478:3B"`, off) for an
  A/B whose pass condition is the profiler's `audio:` line staying at 0 requests without data.
- **XMA stays on cores 0 and 2** (the same reason).
- **No quality cuts.** 4x MSAA stays; the density settings already in the staged toml are the player's earlier choice
  and are not touched.
- **No adaptive frame pacing yet.** A lock to 20 FPS when the frame is over 36 ms would make 22-27 FPS regions steady
  at the cost of a few FPS; the earlier branch's "smooth/20" pacing was left out on purpose. Offer, do not impose.

## Expectation (not a measurement)

The split should give heavy scenes about +10 % (veinte2 against v0.2.0: +8 to +20 % across 2,000-3,500 draws), so about
21 / 19 / 17 / 15.5 FPS at 2,000 / 2,500 / 3,000 / 3,500 draws. The goal needs more:

- **Above 3,000 draws** the two threads together need about 140 ms of CPU a frame next to the main (44 ms) and render
  (26 ms) threads on cores 0-2: more than three cores give at 20 FPS. That is the heaviest 20 % of the race.
- **GPU:** 20 FPS needs under about 45 ms: the scenes above 3,000 draws are at 49-54 ms.

## Next (needs the console, in this order)

1. Test the build of this round: `audio:` line at 0 requests without data, FPS by draws, "decoding and recording on
   separate threads" in the log, no hang with the split and 4x MSAA together (the two have not run together before;
   `gpu_record_thread = false` in `fh1nx.toml` is the way back).
2. **Fresh PGO profile on this round's code** (`FH1_PGO=generate`, one play session of a heavy race, free roam and the
   menus, then `FH1_PGO=use`): expected 5-10 % of the command threads (the recording of a draw back to 7.8-8.6 us).
3. GPU: the copies cost 8 ms a frame at any load (47 a frame, 31 on the 3D engine, 55-60 fragment barriers): list the
   expensive ones (size, samples, ms) in the next GPU profile frame, then look at the MSAA resolves; the 6 ms of
   post-processing passes (n764 1.4 ms, n715 1.2 ms x2) are the other fixed block.
4. The 640-pitch "reflection" category is 15-20 % of the draws (600-900 in heavy frames, 12-14 ms of command thread):
   find out what it draws (the cube map faces or something the chase camera never shows) before touching it.

## Addendum: what a heavy frame is made of (PC walk of the race dump frame_3087, 4,346 draws, 2026-11-17)

`/tmp` script over `.local/dumps/lines-2026-11-14/frame_3087.fh1frame` (passes = runs of draws with the same target
registers):

- **"reflection" (the 640..1279-pitch category) is the car cube map**: six passes at pitch 1040, viewports 512x512 (x5)
  and 1024x1024, about 390-460 draws, four 1024x1024 depth resolves. So the 12-14 ms of command thread those draws cost
  in heavy frames is the env map (`pinyon_shift_fh1_env_map_rate` 0.25 already thins it), not the rear-view mirror.
- **The scene is tiled three ways**: 1,204 + 130 draws submitted twice (tiles 1 and 2) and 379 once (tile 3), each
  group followed by a 1280x720 4x depth resolve and three colour resolves into the same texture. `gpu_skip_later_tiles
  = 3` drops the repeated draws on the decoder; the resolves always run (they are band copies: the code adds the tile's
  band, so the pixels copied add up to one screen).
- **Depth-only draws** ("scene", 871 in the heavy log): the depth pre-pass / shadow-mask passes at 1280x720 with no
  colour (259 + 114 draws in that dump), part of the sun's shadows.
- 64,161 type-0 register writes, 14,625 SET_BIN_MASK_LO and 4,860 + 4,845 SET_CONSTANT packets a frame: the decoder's
  work is register traffic, which is why `PacketWriteRegistersFromMem` was 33 % of it in the veinte8 split profile.

Plan for the PGO step (needs the go-ahead to build): build the instrumented NRO (`.local/build_pgo_gen.sh`) from this
round's source, play it once (a heavy race, free roam, menus, the intro), merge with `tools/pgo_merge.sh`, then build
the release with `FH1_PGO=use`. That instrumented build also shows whether the split, 4x MSAA and the 32 kHz output
work together; the release build is then the one to measure.

## Addendum 2: the profile run and veinte20 (2026-11-17)

- The instrumented build (15 min, 90 windows, up to 4,498 draws) ran with the split and 4x MSAA together: no hang, audio 0 requests
  without data in 73 of 73 windows, the mixer at priority 0x2D on core 3. It ran with FMOD at 48 kHz (the console's own `fh1nx.toml` had
  `fh1_audio_mezcla_hz = 48000`), so the native 32 kHz output is still untested on the console and has no counts in the profile.
- Profile merged (345 .gcda files, 1 session; the 2026-11-05 files are in `.local/pgo-old-2026-11-05`). veinte20 = this round's source
  + LTO + that profile; staged. Measure it against the veinte19 table above before more work: the recording of a draw should be back
  near 7.8-8.6 us (8.9-9.4 in veinte19) and the heavy scenes about +10 % from the split plus 5-10 % from the profile.

## Addendum 2026-11-18: the copies (step 3) and SMAA

- **SMAA was never ported to FH1-nx** (no mention of it in the code or the docs; it exists only in the ultimate base's reNut renderer, `banjo_renut_smaa`, which FH1 does not use). FH1-nx has MSAA (`fh1_msaa` 0/2/4, 4 default) and an optional FXAA (`fh1_antialiasing`); it was not mistaken for MSAA, it simply is not there. SMAA would be a post-process pass (about 1-2 ms at 720p) replacing 4x MSAA's cost (~2.5 ms of copies and 1-3 ms in the scene): a picture-quality trade, the player's call.
- **Where the copies' 6-8 ms go (heavy frame, veinte19: 49 copies, 31 of them on the 3D engine, 41 transfer barriers, 46 clears 0.65 ms):** `Copiar3D` rebinds the render target, sets the full raster/colour/depth state and draws a full-screen triangle with a fragment barrier before it, for each copy (~0.13 ms on average). Not known per copy. **Instrumented (not built yet):** a profiled frame now times every `Copiar3D` alone (a full barrier and a timestamp before its commands and after its draw) and logs "GPU profile of the 3D engine copies": the count and ms by kind (colour / depth, 1x / MSAA) and the 14 most expensive (size, source size, samples, scale). `fh1_dk_perfil_gpu_s` = 60 s; a heavy frame is wanted.
- **Candidates once measured:** (1) consecutive copies from the same source into the same texture with adjacent rectangles (the three tile bands of the scene's resolves; no draw between them when `gpu_skip_later_tiles = 3`) merged into one; (2) fewer fragment barriers between copies that read different sources; (3) the MSAA depth resolve (a shader reading 4 samples) as a depth-only pass without colour state.

### SMAA ported (2026-11-18, written, shaders checked offline, not yet run on the console)

- `src/renderer/fh1_dk_smaa.cpp`: reNut's SMAA 1x, medium preset (threshold 0.1, 8 search steps, no diagonal/corner handling), three
  full-screen passes on the output pass's source (edges RG8, weights RGBA8, blend RGBA8 into `smaa_salida_`), then the ramp pass reads
  that image. The reference text is `thirdparty/smaa/SMAA.hlsl` as GLSL (`tools/smaa_a_glsl.py` writes `fh1_dk_smaa_fuente.inc`, the
  file without its comments) under a macro prelude: point samples are clamped `texelFetch` (as the base's), linear ones sampler 0.
  The edge pass is written out (no `discard`: 0 where SMAA would discard). `tools/smaa_probar_glsl.py` assembles the three shaders
  and compiles them with glslangValidator; all three also compile with the PC uam (1.8 / 2.3 / 1.0 KB of DKSH).
- Differences from the base: it runs on the whole frame the output pass sees (HUD included; the base smooths the scene before the
  HUD); no depth mask (the base's passes 2 and 3 shade only pixels with an edge or next to one: add it if the profile says the
  passes cost too much); a separate output image instead of a colour copy. Targets are made at the first frame's size (1280x720);
  another size is left unsmoothed (a warning in the log).
- Settings: `fh1_antialiasing = "smaa"` is now the default (off / fxaa / smaa), and `fh1_msaa` defaults to 0 (it was 4 from
  2026-11-16): SMAA instead of the game's multisampled targets, which also takes the MSAA resolves out of the copy cost. The
  menu's ANTI-ALIASING row is OFF / FXAA / SMAA / 2X MSAA / 4X MSAA; `fh1_release.toml` sets "smaa".
- To check on the console: SMAA's picture against 4x MSAA (the edges of the cars, the road markings, the HUD text) and its GPU cost
  (the log's output-pass lines; the profiled frame's "other" category now holds the three passes), and the copy timings in the
  same log ("GPU profile of the 3D engine copies").

### veinte21 on the console (2026-11-18 03:29-03:40, log `.local/sessions/2026-11-18-veinte21`)

- SMAA ran first try: three shaders compiled in 382 ms at the first frame, targets 1280x720, no errors from it; the menu's ANTI-ALIASING row
  switched OFF / 2X / 4X MSAA / SMAA live (03:30:38-03:31:45) without trouble. (The two `sub_83133430 failed 80004001` lines and the
  `update:\` device errors are the old ones.) GPU clock 460.8 MHz as in veinte19; native 32 kHz FMOD mix started (audio not judged here).
- FPS by draws, SMAA (windows after 03:31:54) against veinte19 with 4x MSAA: 2,000-2,499 20.5 / 21.1 (3 windows); 2,500-2,999 19.2 / 18.5
  (14); 3,000-3,499 17.4 / 15.5 (14); 3,500-3,999 15.6 (7); 4,000-4,499 13.9 (5); 5,000+ 11.8. About +0.7 to +1.9 FPS where the
  command threads are not the limit. In the same run 4x MSAA at ~2,100 draws: 46.6 ms GPU a frame (scene 29.2 ms); SMAA at 2,172 draws:
  37.5 ms (scene 19.4 ms).
- SMAA's own cost is not isolated (it lands in "clears" + "rest", 5-7 ms a frame in the SMAA windows against about 0.6 in two 4x windows,
  but the two categories swap 0.01 / 3-7 ms between windows: the attribution of the end-of-frame work is loose). Add timestamps around
  the three passes if the number is needed.
- Copies, profiled heavy SMAA frames (1x targets): 19-31 copies, 2.8-5.3 ms (each timed alone with a full barrier, so a little more than in
  the frame): colour 1x 15-23 copies 1.8-3.2 ms, depth 1x 4-9 copies 1.0-2.2 ms; with 4x MSAA 27-31 copies 6.4-6.8 ms (MSAA colour 4 copies
  2.3 ms). Costliest single copies every frame: the shadow map's depth 1024x1024 from 1040x1040 0.58 ms; depth 1280x720 from 1280x1280
  0.51 ms; colour 1280x720 0.34-0.62 ms (three of them); the scene's tile bands 1280x256 + 1280x256 + 1280x208, colour 0.32 + 0.34 +
  0.25 ms and depth 0.19 + 0.19 + 0.15 ms (1.4 ms together), where one 1280x720 copy of the same colour costs 0.34-0.45 ms.
  Candidates, in order: merge the bands (about 0.7 ms), skip or swap the shadow map's depth copy (0.58), the full-frame depth copy (0.5).

### veinte22 (2026-11-18, written, shaders checked offline, not yet run): what the veinte21 log pointed at

- The veinte21 profile windows showed the **GPU idle 5-9 ms a frame between works** (GPU busy 42.8 of 51.6 ms at 2,955 draws): the frame is
  submitted only at its Swap, so the GPU cannot start a frame the recorder has not finished. **`fh1_dk_envio_parcial = N`** (the core's
  `EnviarParcial`, unused until now): every N draws the pre-list and the recorded commands go to the GPU, recording goes on in the same
  work (same upload ring, fence and marks); the new list starts with InicioDeTrabajo's barrier and descriptors, and the state is forgotten.
  Staged toml: 500. The log's "partial submits" per frame and "GPU idle between works" say whether it worked.
- **The GPU category marks ran out in heavy frames** (`kMarcasPorRanura` 128 a work; the last segment absorbed the rest), which is why
  "clears" and "rest" swapped 0.6 / 7 ms between windows: the end of the frame, SMAA and the output pass included, was counted under whichever
  category was last. `MarcarGpu` now keeps 6 marks for SMAA (new category `kGpuSmaa`, "SMAA" in the per-frame line), "other" and the
  work's end. The next log has SMAA's own cost.
- **SMAA depth mask** (reNut's): pass 1 writes the edges, a copy of the colour (the smoothed frame's starting point) and a depth (1 edge, 0.5
  next to one, 0 none); passes 2 and 3 test it (LESS at 0.75 / 0.25) and shade only those pixels; the weights target is cleared first.
  `fh1_smaa_mascara = false` goes back to full-screen passes. Risk: ZCULL on the mask's depth (invalidated between passes); a wrong
  mask would show as unsmoothed or garbled edges.
- **Copies in a row without a barrier** (`fh1_dk_copias_sin_barrera`, default on): `Copiar3D` tracks the images of the copies since the last
  barrier and leaves out the fragment barrier when the next one's source and destination are not among them (the scene's three tile
  bands, colour and depth alternating; the log counts "between copies left out"). Not done: merging the bands into one draw (the
  resolve clears the band's rows right after copying it, so a deferred merged copy would read cleared rows).
- Where the CPU goes (stack sampling, heavy windows): GPU Commands (decoder) 34 % in `PacketWriteRegistersFromMem` + 20 % in
  `ExecuteIndirectBuffer`; GPU Recorder 30 % `RenderDk::Dibujar`, 13 % `WriteRegister`, 9 % `AlmacenGeometria::Consultar`; the guest
  threads (8255AE10, 825A6320) 40-58 % each, flat (no function above 5 %); audio on core 3 27 %. The three game cores carry ~250 % of
  their 300 %: the CPU is near saturated, so anything that removes CPU work shows. No decoder change this round (its register-write
  path already elides unchanged runs, prefetches and merges runs).

### veinte22 on the console (2026-11-18 15:22-15:48, log `.local/sessions/2026-11-18-veinte22`): analysis (nothing changed after it)

- Ran 26 minutes: no hang, no new errors (the old `sub_83133430` and `update:\` ones only). SMAA shaders 398 ms at the first use.
- **Partial submits work, and cost more than they save.** "GPU idle between works" 5-9 ms -> 0.6-1.3 ms (4-5 partial submits a frame at 500 draws).
  But FPS by draws: 2,500-2,999 17.6 (veinte21 19.2), 3,000-3,499 15.6 (17.4), 3,500-3,999 14.1 (15.6); the content differs between runs,
  the cost evidence does not: recording a draw in RenderDk 7.1-7.6 -> 9.2-9.9 us, its "state" stage (where the submit sits) 1.5 -> 3.2 us a
  draw, libnx kickoffs 62-78 -> 167-185 a second at 0.3-0.5 ms each (60-88 ms a second in heavy windows).
- **The machine is CPU-bound, not GPU-bound.** Heavy windows (8-18.5 FPS): CPU total 350 of 400 % in both runs; GPU Commands 66-73 %, GPU Recorder
  63-65 %, Guest 8255AE10 51-53 %, Guest 825A6320 37-39 %, mixer 31 %, XMA 19 %. The profiled frames' true GPU busy time is the same in both
  runs (36 ms at 3,100-4,000 draws, per-draw timed) while those frames take 55-70 ms: the GPU waits for the producers. The category times of the
  per-frame line in veinte22 (scene 40-55 ms) include the GPU starving inside a work for the next partial list.
- SMAA with the mask: 2.2-3.6 ms a frame (own category), creeping 2.2 -> 3.6 over the session. Copies in the frame 3.7-4.5 ms (heavy 1x windows;
  7-9 ms in the area from 15:37 where 8 depth copies run); the barrier elision left out 3.0-3.4 of ~48 fragment barriers a frame (small).
- Pause/photo-like windows (15:25, 15:28): "scene without depth" 17.5 ms with 124 draws (a full-screen effect chain).

### A/B of fh1_dk_envio_parcial (2026-11-18 16:02-16:44; logs `2026-11-18-veinte22-envio0`, `-envio1500`, and the 500 run above)

FPS by draws (windows with the GPU idle under 8 ms), recording a draw in RenderDk:
| draws | 500 | 0 | 1500 |
|---|---|---|---|
| 1,000-1,499 | 25.0 (9.3 us) | 25.4 (8.3 us) | 24.2 (8.6 us) |
| 1,500-1,999 | 22.9 (9.1) | 23.8 (8.2) | 23.0 (8.6) |
| 2,000-2,499 | 20.2 (9.4) | 21.6 (8.0) | 20.2 (8.6) |
| 2,500-2,999 | 17.6 (9.7), 11 windows | 19.0 (7.7), 2 | 20.0 (8.8), 3 |
| 3,000+ | 15.6 / 14.1 (11 / 10 windows) | no route there | 18.0 / 16.2 (1 / 1) |
GPU idle between works 1.1 (500) / 3.7 (0) / 2.0 ms (1500). **Result: partial submits are not worth it: 0 is best where the windows are many
(+0.8 to +1.4 FPS over 500 and over 1500 at 1,000-2,499 draws); 1500 costs less than 500 (8.6 against 9.3 us a draw) but still more than 0.**
The 3,000+ cells of 0 and 1500 are single windows: not evidence. Default stays 0 (the code default); the staged toml is back to 0.
The XMA decoder logged one "Invalid data" at 16:13:24 (run 0), nothing else new.

### veinte23 (2026-11-18, written; a deeper look at CPU and GPU after the A/B)

What the line-level profile (stack sampling + `addr2line`, heavy windows of the veinte22 run) says:
- **Recorder** (GPU Recorder, ~41 ms a frame at 3,400 draws, 80 % of it inside `Dibujar` at ~9 us a draw, the rest register application and batch parsing): flat. `Dibujar` 16 %, `memcpy` 8.7 %, `WriteRegistersHostBase` 6.7 %, `WriteRegister` 6.1 %, `Consultar` 4.8 %, `Tocar` 4.6 %, `HuellaLinea` 3.9 % (CRC32 of geometry lines, already NEON/CRC with prefetch), XXH3 3.4 %, geometry hash map 2.9 %, `EmpujarSucias` 2.8 % (already NEON), `MarcarPasoBarrera` 1.7 % (a debug call made 14 times a draw), `armDCacheFlush` 1.3 %.
- **Decoder** (GPU Commands, ~38 ms): 54 % in the packet loop and `PacketWriteRegistersFromMem`; the hot instructions are the command-word load (the title's Direct3D wrote it on another core: coherence misses), already prefetched; SET_BIN_MASK (40 % of the type-3 packets) and constants already have fast paths. 69,000 packets a frame (36,000 type-0, 33,000 type-3), 656,000 dwords.
- **Guest threads** are flat: the hottest function over all of them is 3.1 % (`sub_823E6F88`), the top 40 together 35 %: no hand-native target worth its risk. Audio is a third of the non-command CPU (mixer 14 %, FMOD's second thread 9 %, XMA 6 % of the samples).
- Cores: the heavy-window load is 350 of 400 %, cores 0-2 saturated, core 3 ~35 %.
- GPU at light loads (no partial submits, 1,000-1,500 draws, 36.8 ms GPU a frame): scene 18.8, **copies 6.5**, scene without depth 5.0, SMAA 2.4, clears 1.7, reflection 0.8, other 1.6. Copies are the biggest non-scene cost.

Changes in this build:
1. `MarcarPasoBarrera` is an inline test now (the debug work is out of line); `Tocar` for a single register (`TocarUno`) is inlined into `WriteRegister`; the geometry store's front cache 8,192 -> 32,768 slots (5,000 lookups a frame of ~40,000 known ranges collided in it). Expected ~1.5-3 ms of recorder a frame in all (~5 %).
2. **Profiler**: the decoder's time by packet class (type-0 / draws / constants / shader loads / bin masks / other, per frame, us a packet), sampled for ~1 s after every 10 s report (`decode_timing_`, SDK); SMAA's three passes timed in the profiled frame ("GPU profile of SMAA"); a **census of the 3D engine copies by shape** every 10 s ("3D engine copies by shape, a frame"); and the GPU category "SMAA" from veinte22.
3. `fh1_dk_envio_parcial` stays 0 (the A/B result).
4. NOT done, with the reasons: **merging the scene's tile-band copies** (a deferred copy reads rows the next resolve's clear already wiped; a copy of the union at the first band needs every writer of the source invalidated, and the gain is ~0.8 ms: too much risk for it until the census says which copies matter); **fusing SMAA's blend into the output pass** (saves ~0.2 ms: a colour copy write and a draw's setup, against three extra weight fetches a pixel); **a fresh PGO round** (the profile is from 2026-11-17 and the changed functions are few: little to gain until more code changes); **hand-native guest functions** (flat); **the D3D description path** (slower in earlier rounds).
5. toml-only A/Bs prepared in `.local/old-builds/fh1nx-veinte23-*.toml` (base, core3a, core3b, core3c, dec2, dec0). Each differs from `base` by a few lines at the `fh1_dk_envio_parcial` line. Pass condition for the core 3 ones: the profiler's `audio:` line keeps "0 requests without data" and no audio stutter by ear; the gain to look for is FPS by draws at 2,500+ and the recorder/decoder ms.

### veinte23, second part (2026-11-18): what was held back and is now in

- **Tile-band copy merge (`fh1_dk_copias_union`, default on; colour resolves only).** `Copiar3DBandas` watches the colour resolves: three bands in a row from one target into one texture with the same mapping and no draw between (`dibujados_` unchanged) are a chain (FH1's scene: 1280x256, 256, 208). From the next frame on, the first band copies all the chain's rows and the other two are skipped (the log counts "band copies merged" a frame; the census shows the three shapes disappear). Safety: a skip needs the same source and destination images (their `serie`), the same mapping and scale, no draw since, the destination's `version` as the first band left it, and the rows still valid; a clear of rows of the source (`BorrarFilas`, the direct band clear in `BorradoDeBanda`) that touches the valid rows, a restore into the source (`RestaurarContenido`) or a chain that did not run to its end ends it (`UnionBorrado`, `patron_`). The band's own clear (its rows, already served) does not. Depth bands are not merged (the shadow-minimum hooks sit around them). Expected: ~0.5 ms of GPU a frame (colour 0.91 ms for the three bands -> ~0.4). If the picture breaks (a stale or half-updated post-process input), `fh1_dk_copias_union = false`.
- **Recorder register runs.** `WriteRegistersHost` (the recorder's run application) stores state-register runs (0x2000 on, no side effects) with NEON four at a time and an unrolled tail instead of the base class's side-effect range test and a libc `memcpy` call per run (~12 runs of 3-4 registers a draw; memcpy 8.7 % + WriteRegistersHostBase 6.7 % of the recorder in the veinte22 profile). Expected 1-2 ms of recorder a frame.
- **Not done, final:** SMAA blend fused into the output pass (~0.2 ms by estimate; the new pass timing in the profiled frame will say where SMAA's 2.5 ms really is before anything is rewritten); hand-native guest functions (flat profile, the top one 3.1 % of the non-command CPU); the D3D description path (slower and wrong in earlier rounds); a PGO round (the profile is from 2026-11-17 and the changed functions are few; the procedure when wanted: `sh .local/build_pgo_gen.sh`, one 15-minute play with a heavy race, free roam, menus and the intro, `tools/pgo_merge.sh`, then the normal build; do it after this build's A/Bs settle the code).

### veinte23 on the console (2026-11-18 20:35-21:02, log `.local/sessions/2026-11-18-veinte23b-base`), and what came next

- The first veinte23 crashed 13 s in (`rex_crash.log`): the decoder timing read `cntvct_el0`, which Horizon traps at EL0 (ESR EC 0x18). Fixed (`cntpct_el0`), rebuilt, 27 min with no crash. Lesson in memory.
- **Recorder**: -2.3 to -3.4 ms a frame at the same draws (14.3 / 17.7 / 21.3 / 25.8 ms at 1,000 / 1,500 / 2,000 / 2,500 draws against 16.6 / 20.3 / 24.7 / 28.2 in veinte22 with partial submits off): the register-run fast path. FPS +0.2 to +1.6 where the CPU limits (22.3 against 21.6 at 2,000-2,499, 20.6 against 19.0 at 2,500-2,999); none at 1,000-1,499 (GPU-bound there: 36.7 ms against 36.8). The run had no 3,000+ draw stretch.
- **The decoder is now the longer thread** (32 ms against the recorder's 26 at 2,500-2,999 draws). Its time by packet class (sampled seconds, a frame): **type-0 register packets 10-22 ms** (28,000-46,000 packets at 0.26-0.77 us each), draws 1.4-3.6, shader loads 2-3, constants 0.9-1.8, other type-3 1.0-1.4, bin masks 0.4-1.0 (0.06 us each), type-1/2 0.4-0.8. Line level (SDK has no debug lines: instruction offsets): the hot instructions are the loads of the guest's register payloads in the unchanged-register compare (the title's Direct3D wrote them on another core): memory-bound, not compute. toml A/Bs of the L2 reach (`gpu_prefetch_ib_bytes` 2048 default): `pf0`, `pf8k`, `pf16k`.
- **SMAA** timed per pass (alone, barrier included): edges + colour copy 1.6 ms, weights 0.75-1.1, blend 0.36-0.54: ~2.9 ms. The edge pass is the cost (a depth export and two targets over 921,000 pixels). Written next (not run): `fh1_smaa_mascara = false` now runs pass 1 with the edges only (no colour copy, no depth); an A/B of the pass lines shows if the mask is worth its pass-1 cost.
- **Band copies merged**: 2.0 a frame in light windows (the colour band shapes are gone from the census). GPU a frame unchanged (36.7 ms) within the categories' noise: the saving is below what a 10 s average shows.
- **Copy census** (a frame): colour 1280x720 from 1280x1280 **x4**, colour 320x192 x3, depth 1280x256 x2 + 1280x208 + 1280x720 + 1024x1024 + 520x520 x2 + 512x512 x1.4 (the shadow cascades), colour 640x360 x2, 160x96 x2, colour 1280x720 from 1280x720 x1 (a restore or the front buffer). The four full-frame colour resolves (~2 ms alone) are the next copy target; the profiled frame's copy lines now say which source image goes into which image and how many draws since the last copy from that source (zero draws = the same content copied twice).

### From renut_nx_ultimate_base (2026-11-18): what was taken, what was not, and why

Read: the base's changelog (ports 1-154) and ultimate-fixes.md rows. What applies to FH1-nx's bottlenecks (the GPU command decoder and recorder, the XMA thread, locks) and needs no new code generation:
- **Port 89 (SDK libraries in PGO/LTO), the one that matters:** the decoder is `CommandProcessor` in `librexgpu-fh1.a`, compiled `-O3` with **no PGO and no LTO** (the PGO and LTO of FH1-nx cover only `fh1nx` and `fh1nx_recomp`; the profile in `pgo/` has no SDK object). `app/CMakeLists.txt` now adds the generate/use options to `rexgpu-fh1`, `rexruntime`, `rexcore`, `rexaudio` and `rexfilesystem` (profile only; the base keeps four SDK files out of LTO, and LTO's inlining across the SDK is not the point here). A configure-only run showed `-fprofile-generate` on their objects. The decoder is memory-bound, so the gain is a guess (5-10 % of the decoder); it needs the instrumented run: `sh .local/build_pgo_gen.sh`, one 15-minute session (a heavy race, free roam, menus, the intro), `tools/pgo_merge.sh` (move `pgo/*.gcda` aside first), then the normal build.
- **Port 120, XMA kick without the context's lock** (blur-nx, +5.9 % FPS in a CPU-bound game): `audio_xma_kick_without_lock` in `src/audio/xma_context.cpp` (off in the code, on in `.local/old-builds/fh1nx-veinte24-base.toml`), with `Work` taking the enable flag by one `exchange` as in the base.
- **Port 71 (forced-inline small helpers, NEON `setFromMask`):** `REX_SMALL_HELPER` (`[[gnu::always_inline]]`) on the SDK's fctiwz/fctid/divides/SingleToDoublePure/QuietSingleBits, `CRRegister::raw/set_raw/compare` and the flush-mode helpers (the base counted 33,000 out-of-line calls in SASRT's copies); `setFromMask` of a `vcmp*.` cr6 in NEON. Header-only; the generated code recompiles with them (a full rebuild). Compiled with the real flags (no stale PCH): rc 0.
- **Not taken, with the reasons:** ports 47/48 (Renut's record lookups and a faster guest clock: `Clock` is 0.3 % and `RtlEnter/Leave` 1.4 % of the non-command CPU here; the base's gains were in its own renderer's object lookups), 87/88 (tiled replays and redundant multisample resolves: FH1-nx's `gpu_skip_later_tiles` is the first; the second is the idea behind checking the new copy-source lines for "0 draws since the last copy"), 90/72/73/85/96/107/121 (code generation and post-codegen passes: the ultimate rebase of 2026-11-17/18 ran all of them on FH1 and the draws-per-FPS curve did not move; the limit is the command threads, not the guest code), 49-51/91-95/99 (Renut's own deko3d renderer rounds: FH1-nx has its own renderer), 52 (dynamic resolution: lowers the picture), 105 (lock-free render queue: the decoder-to-recorder queue's locks are under 1 %).

## veinte24 on the console, and the blur-nx comparison (2026-11-19)

User: "the fps is still really bad, look at blur-nx and their performance, optimise fh1-nx until we achieve the same
performance" (then: "look at ARM64 NEON XMA audio decoding"). Logs: `.local/sessions/2026-11-19-veinte24-base`.

**veinte24 (LTO + fresh PGO incl. the SDK libs, XMA lock-free kick) vs veinte23b, by draws a frame:** the same within
noise: 1,200-1,600 draws 23.6 vs 24.7 FPS, 2,000-2,600 22.7 vs 22.2, 2,600+ 19.6 vs 19.0, under 800 27.5 vs 27.8. The
decoder costs 0.375 us a type-0 packet in both (57k packets a frame in the heavy windows): PGO of the SDK did nothing for a
memory-latency-bound loop. Statistics script: scratchpad `tab.py` (FPS, decoder, recorder and GPU categories by draw bucket).

**What the numbers say (the same in veinte22/23b/24):**
- Under 800 draws (menus, light scenes): 36 ms a frame, the GPU idle 22 ms: the game's own CPU (guest threads) is the limit.
- 1,200-2,600 draws (most of a race): the GPU is busy 37-43 ms whatever the draw count (scene 18-22 ms, copies 7-9,
  scene-without-depth 3-4, SMAA 2.9, clears 1.8-4): a floor near 40 ms, so 25 FPS at best. Partial submits (envio 500/1500)
  empty the "idle between works" column but leave the frame time unchanged: the idle was an attribution, the GPU is busy.
- 2,600+ draws: decoder 29 ms, recorder 27 ms and GPU 46 ms all near the 51 ms frame: nothing alone moves it.
- blur-nx: 106 ms of CPU a frame (FH1: about 90 ms guest + 50 ms decoder and recorder), GPU 28.5 ms against FH1's 40-46,
  720p with SMAA like FH1. Blur has no PM4 decoder (reNut hooks Direct3D), runs its guest threads on core 3 as well
  (banjo_system_core 2: +5.9 %, no underruns) and ships static 720p. FH1's GPU load per frame is 40 % above Blur's.
- Copies: 36.8 a frame; each full 1280x720 RGBA16F copy is 0.51 ms (the 2D engine's 4 pixels a clock at 460.8 MHz), 4 colour
  + 1 depth + 3 depth bands + 1 colour-from-depth a frame. Their bandwidth would halve with 32-bit targets (the Xbox's
  2_10_10_10 formats are RGBA16 here), but R11G11B10F is 5-6 mantissa bits against the 7e3's 7: banding in blue skies, so no.

**Decisions taken (written down, not asked):**
1. `switch_system_core = 3` (new SDK mode, built in veinte25): as mode 1 (core 3 keeps the audio and the mixer) plus every
   guest thread whose Horizon priority ends below the mixer's (0x3A/0x3B workers) may use core 3 too. The main thread
   (0x2B), GPU Commands (0x2C), the recorder (pinned core 1) and the XMA decoder never go there, so the mixer (0x2D) and the
   audio output threads are never preempted by them. Core 3 carried only the mixer (37 % of it) while cores 0-2 ran at 300 %.
   Staged toml: `switch_system_core = 3`. Check the profiler `audio:` line: "requests without data" must stay 0.
   If audio stutters: `switch_system_core = 1`.
2. XMA (the NEON request): FFmpeg's xmaframes decoder already runs on NEON where it matters (ff_imdct_half_neon, fft_pass_neon,
   vector_fmul_scalar/window_neon); the C parts are decode_frame (21.8 % of the thread) and ff_wma_run_level_decode (8.7 %,
   VLC walks: no useful NEON form). The profile of the XMA Decoder thread (1,615 samples) showed 13 % on ONE instruction: the
   `ldarb` of XmaContext::Work()'s first flag read, a cache miss per context for 320 contexts a sweep. Fixed: a hint bitmask
   (XmaContext::enabled_hint_, set by set_is_enabled(true)); the worker visits only marked contexts and clears the bit before
   Work(). Also removed an 8 KB zero fill (input_buffer_, zeroed again by AssemblePacketPayloads) and cut the 4 KB xma_frame_
   fill to the frame plus FFmpeg's padding (memset was 6.4 % of the thread). Expected: about a fifth of the XMA thread, 3-4 %
   of a core.
3. Not done, with reasons: depth-prepass skipping (the colour pass may test EQUAL; unverifiable here), RGB10A2 for the LDR targets
   (1-1.5 ms, the alpha channel's use unverified), R11G11B10F for the 7e3 scene (banding), fp16 shaders (uam's GM107 emitter has no
   HFMA2), dynamic resolution (the user's earlier verdict: saved nothing, and quality), more LOD cuts (the user's quality rule).

### GPU micro-fixes (2026-11-19, after "do all the micro fixes for more GPU headroom"; not built)
- Copy chain (fh1_dk_destinos.cpp, Copiar3D): copies in a row now skip the barrier when each one's source is not an earlier
  copy's destination, its destination is not an earlier copy's source, and its destination rectangle does not overlap an earlier
  copy's into the same image. Before, ANY shared image (two bands of one source, three depth bands into one texture) forced a
  Fragments barrier. Effect: the scene's tile-band copies (3 depth + 2-3 colour a frame) lose 2-4 of the ~71 barriers; about
  0.1-0.2 ms (a barrier costs 10-20 us when the GPU is full of long draws). Syntax-checked, not run: the A/B is the log's
  "fragment barriers" count and the copy rows of the picture (shadows, depth effects) staying clean; `fh1_dk_copias_sin_barrera=false` reverts.
- Checked and already in place (no change): CPU-cached upload ring (fh1_dk_subida_con_cache), CRC32 geometry fingerprints with
  prefetch, BC1/3/4/5 textures native, LDR targets RGB10A2, banded clears limited to the used rows, per-frame GPU marks without
  barriers (the per-event progress marks are off), anisotropy off, 22 banjo GLSL passes (p2), early Z for non-writing draws,
  radial blur removed (fh1_nativo_sin_desenfoque).
- Left, each worth under 0.3 ms and unverifiable without the console picture: the SMAA weights clear, the SMAA edge pass's 4-byte
  colour copy, the duplicate 1280x720 colour resolve (a draw sits between the two copies).

### Quality trade-offs accepted (2026-11-19): draw-distance round 4 (toml, no build) and why dynamic resolution is not in yet
- The user: "a quality trade-off such as draw-distance cuts or dynamic resolution, and make the algorithm exactly like blur-nx".
- **Draw cuts, round 4** (`.local/old-builds/fh1nx-veinte24-cuts4.toml`, staged as fh1nx.toml with the veinte24 NRO, no build needed):
  crowd count 0.35 -> 0.20, crowd sprites 0.45 -> 0.30, traffic LOD distances 0.45 -> 0.30, grass 0.45 -> 0.30, main-scene
  small-object distance 0.7 -> 0.5, reflection/mirror 0.5 -> 0.35, car LOD distances 6/10/20 -> 4/7/14. Left: the depth pass's
  0.5 (it feeds the shadow mask: a small object it drops takes the shadow of what is behind it). Back to round 3:
  fh1nx-veinte24-base.toml. Expected: fewer draws a frame (CPU in decoder and recorder, and scene GPU time); how many is
  the next log's "draws a frame" at the same places.
- **Resolution tests, toml only**: `fh1nx-veinte24-cuts4-vm1024.toml` and `-vm960.toml` set the guest's video mode
  (video_mode_width/height, SDK VdQueryVideoMode). Unknown whether FH1 then draws smaller (its own mode table: 1280x720 is the
  only hi-def mode; below it (is_hi_def false) it may take an SD path). The old fh1_resolucion_interna / escena_WxH path
  (nfsmw-nx's patch of the game's render-target table, fh1_render_targets.cpp) is NOT in this tree.
- **Dynamic resolution like blur-nx** (surfaces.cpp: 6 heights 540-720, GPU-time governor with 1 s to step up and 5 s to step
  down, targets re-made per height): not written. Blur's renderer scales every 3D target and resolve; FH1's is a PM4/EDRAM
  replay whose scene, post passes and 47 copies a frame share 1280x1280 targets. FH1's own 2026-11-10/11 version (scene drawn in
  the corner of the full-size target at 70 %, stretched back at each resolve) measured a net LOSS (GPU 39.6-40.6 ms on against
  35.1-36.5 off at 2,000 draws: the stretches and clears cost more than the raster saved) and the user reverted it. The
  design that would win is resolves into scaled textures with the front buffer scaled and upscaled by the presenter (HUD
  softer), which touches every rectangle in fh1_dk_destinos.cpp/fh1_dk_dibujos.cpp (clears, bands, copies, MSAA twins,
  read-backs) and cannot be verified without the console picture.

### Dynamic resolution, written 2026-11-19 (not built; the build was held)
User: "Dynamic resolution like blur-nx". Design (fh1_dk_destinos.cpp "Dynamic resolution", fh1_dk_render.h ImagenDk):
- ImagenDk keeps the GUEST's ancho/alto (every rule of the renderer reads them) and gains `escala`, `ancho_h`, `alto_h`, `Hx/Hy`
  (guest column/row -> the image's own, rounded alike at both edges). Steps are n/16 (1, 15/16 ... 12/16 = 540 lines) so the 256-row
  tile bands, 1280 and 720 stay whole numbers.
- Scaled: single-sample targets of pitch 1280..1599 (scene, post chain, final image + HUD) and the textures resolved from them
  (same scale: a resolve is a texel-for-texel copy). Not scaled: shadows (1040), reflections (640), the small chain, MSAA twins.
  A small 8888 resolve the game reads back from memory (LeerResuelta, no exponent bias) stays at the game's size and is filled by a
  2D-engine blit (nearest); a scaled texture is never read back.
- Leaves converted to the image's own pixels: draw viewport/scissor (the existing pase_escala_, now x the target scale; the shaders'
  gl_FragCoord / v[83].z already divides by it), Copiar3D (viewport, scissor, source offset; refuses two scales), clears (BorrarFilas,
  BorradoDeBanda, PrepararDestino), the copy-engine and blit fallbacks (RectoH), the depth resolve (+ the image swap needs equal
  scales), RestaurarContenido, MaterializarFrontal, stacked pieces, LeerImagen. The output pass samples a scaled source with the filter
  (the upscale; never texelFetch) and Presentar copies a scaled front buffer first; SMAA runs at the image's size and re-makes its
  images when it changes.
- Governor (GobernarResolucion, blur-nx's rule: surfaces.cpp banjo_renut_dynamic_*): GPU ms a frame (smoothed) over 34.5 (fh1_dk_dr_ms):
  down at once to the highest step predicted to fit (pred = busy x (0.3 + 0.7 r^2)); up one step after the next has fitted with 1.5 ms
  to spare for fh1_dk_dr_up_s (1 s) and 4 s since the last change; no step down where the GPU is idle 8 ms or more a frame (CPU-bound).
  Targets of the old scale are dropped at the Swap's end (SoltarDestinosEscalados). Log: "[deko3d] dynamic resolution:" on each change and
  every 10 s. cvars: fh1_dk_dr (off in code, on in fh1nx-veinte25-dr.toml), _ms, _min (0.75), _up_s, _fija (a fixed scale for tests).
- Known costs: the headlight cut (fh1_dk_recorte_faros) is skipped while a pass is scaled; shader tap widths follow the real texture size
  (textureSize), so blurs are wider in UV at a lower scale; the HUD and text are softer (the whole frame is upscaled by the output pass).
- Verification possible: syntax only (rc 0 on the renderer, SMAA and app files). Everything else is for the console: look at the
  picture first with `fh1nx-veinte25-dr-fija75.toml` (a fixed 0.75), then the governor.

### Review fixes before the veinte25 build (2026-11-19, ponytail review 1-7)
1. Governor: a frame's GPU time is the whole delta of the works read since the last Swap (a frame split into several works counts whole).
2. Headlight cut: works under dynamic resolution (the guest rectangle x the pass scale, widened a host pixel); the scale-1 guard is gone.
3. Core-3 mode: a thread named in switch_guest_priority_entries (raised on purpose, e.g. 825A6320) stays on cores 0-2.
4. Host test of the rounding and the governor rule: tools/tests/run_dr_test.sh (rule in src/renderer/fh1_dk_dr.h); passes.
5. XMA: the memset's reliance on BitStream::Copy's one extra byte is written at the site.
6. Blurs are wider in UV at a lower scale (shaders call textureSize): by design, as in blur-nx; first thing to check if bloom or DOF looks off.
7. Lean: Hx/Hy merged into H, AnchoH/AltoH replaced by the fields, dr_cambios_ and the work counter removed.

## veinte25 on the console (fixed 0.75) and the next round (2026-11-19, logs .local/sessions/2026-11-19-veinte25-dr)

User: everything works; races still slow, some light scenes under 20/16 FPS. Goal: 30 locked under 2,500 draws, 20 at 3,000+.

**Result of the run (fixed 0.75, core-3 mode 3, draw cuts round 4):** 27.6 FPS on average against 24.1 (veinte24); by draws
(veinte24 -> veinte25): 800-1,200 27.4 -> 29.1, 1,200-1,600 23.6 -> 26.2, 1,600-2,000 22.1 -> 25.4, 2,000-2,600 22.7 -> 25.1, 2,600+
19.6 -> 21.6. Audio: 0 blocks without data of 205,468 (core 3 safe). 61 % of frames still over 35 ms, 10 % over 50. The light
scenes (900 draws) are held at 30.0 by the limiter with 21 ms to spare: those are fine. The slow windows are 1,900-3,700 draws.

**The bottleneck is the game's step gate, not one thread.** In the slow windows every stage is about half busy: main 59 %, GPU
Commands 53 %, GPU Recorder 52 %, render thread (825A6320) 52 % of a core (CPU 331 % of 400); 80 % of both guest threads' samples
are recompiled game code, flat (top function 3.9 %). The main thread waits 47 % of the time, and Pinyon Shift's step gate
(app/pinyon/src/pinyon_shift_runtime_hooks.cpp, `pinyon_shift_step_backpressure`, #381) holds the simulation step's raise for 7.5-8.5 s
of every 10 (the `simulation.step_gate` events: raises ~10, swap_raises ~250, held_ms ~8,000 a window). A step is started only when
the render thread has swapped all but one: with a step of s ms and s-to-swap latency L, the period is (s + L) / 2, so a 28 ms step and
a 68 ms latency give 48 ms. The stages have throughput for about 30 ms a frame; the gate keeps them from overlapping.
- Fix: `pinyon_shift_step_backpressure_lead` (new, hot reload; 2 is the old rule). With 3 the period is (s + L) / 3. The tomls:
  veinte26 (lead 3), -lead4, -lead2 (the old rule, for the A/B) and -gateoff (`pinyon_shift_step_backpressure = false`). The
  step_gate event now also logs `step_to_swap_ms`, `step_period_ms`, `swap_period_ms` and the lead, so the next log shows s and L.
  Costs: a frame of input delay, and some frames show two steps of motion.
- GPU marks: a work had room for 128 marks and a heavy frame has more, so the last ones were absorbed by "copies" (windows with scene
  4 ms and copies 22 ms): 384 now, the per-category table is trustworthy again.
- Also from the log: the decoder waits for the recorder (the 16-batch lag limit of the decode-time callbacks) 70-300 times a 10 s window;
  not touched (it protects guest memory the recorder has not read yet).

**Dynamic resolution** (menu row PERFORMANCE > DYNAMIC RESOLUTION: OFF, 50, 70, 75 (default), 85, 90 %; live): the share is the lowest
scale. Steps are 1/16 down to it, then the share itself (fh1_dk_dr.h `PasosDe`, host test in tools/tests/run_dr_test.sh). cvars live:
fh1_dk_dr (default on), fh1_dk_dr_min (0.75), fh1_dk_dr_ms (34.5 in code, 32 in the tomls), fh1_dk_dr_up_s, fh1_dk_dr_fija.
`switch_system_core_xma = true` in the veinte26 tomls (the XMA decoder, 12 % of a core, on core 3 beside the mixer; blur-nx does).

### Review fixes before the veinte26 build (2026-11-19, ponytail review 1-5)
1. A raised lowest scale takes effect at once (`BajoElPiso`: the scale in use below the new floor goes to it; the dead step check is gone).
2. `step_to_swap_ms` matches each swap with the OLDEST step in flight (a small queue of step start times), so with a lead of 3 it is the latency L.
3. Each change of scale logs the next three frames' time and the image heap ("frame N ms after the change ... image heap N MB"): the cost of
   rebuilding the targets is measured, not guessed; a per-height target cache (blur-nx port 79) only if that shows a hitch.
4. Host test covers the floor/nearest-step glue (tools/tests/run_dr_test.sh).
5. Removed `fh1_dk_dr_fija` and the lead-4 toml.

### Dynamic resolution visual bugs, veinte26 (the player, 2026-11-19)
- **Motion blur smear back, only with dynamic resolution:** `ResueltaBytesProfundidad` (the depth resolve sampled as 8_8_8_8 bytes, the 2026-11-02 fix) and
  `ResueltaEscalada` (a float resolved texture also scaled by 2^exponent) made their image at scale 1 from the source's guest size. With the depth at
  0.75, Copiar3D (texel for texel, one scale only) refused the copy, the image was never made, and the callers fell back to the old wrong inputs:
  depth read as an object id (the smear) and an exposure that lacked its 2^k (brighter or darker bloom). Both images now take the source's scale.
- **Black flash and brighter edges at each change (about 0.5 s):** the small post-chain textures (resolves under 640 columns: bloom 320x192 and
  below, the luminance levels 64x32, 32x32) were scaled with the scene, so FH1's exposure and bloom taps (written for those sizes) read differently at each
  scale: the measured exposure jumped at a change and adapted back. They now stay at the game's size (filled from the scaled target by a blit, linear when
  the formats match), so the chain reads the same at every scale. Not for a copy with an exponent bias into a fixed-point format the blit cannot scale.
  If a flash remains, the next suspects are the SMAA images made again at the change (fh1_dk_smaa.cpp) and the targets dropped zeroed.

### Review fixes for the dynamic resolution visual fixes (2026-11-19, ponytail review 1-5; not built)
1. The small resolves no longer go through the 2D engine (a full barrier after each): Copiar3D now stretches a colour copy between two scales on the
   3D engine (kFsCopiaEstirada: four texelFetch taps, bilinear, the exponent bias as the same multiplier; validated with glslangValidator).
   The blit stays only as a nearest fallback.
2. Copiar3D logs once (cause 64) when it refuses a copy between scales (depth, multisampled, stencil-decoded or no shader).
3. The rule for which resolves stay at the game's size is `fh1::dr::EscalaDelDestino` (under 640 columns, stretching shader available), with 6 host test cases.
4. The linear 2D-engine blit is gone (nearest only, as the fallback).
5. `PrepararImagenDerivada` is the one place the depth-as-bytes image and the exponent-scaled texture are made again when the source's size,
   scale or format changes.

## veinte26 on the console: the crash and the next bottleneck (2026-11-19, logs .local/sessions/2026-11-19-veinte26)

**The crash:** the log ends 0.2 s after the player cycled ANTI-ALIASING to 2X and then 4X MSAA, at "creating a memory block: image chunk 32" (the 33rd
chunk of 32 MB). Nucleo logs and flushes before every block because "a failed creation ends the process inside deko3d": deko3d aborted on an out of
memory. The image heap held 884 MB in 30 chunks (487 MB of game textures, the rest targets and resolved textures), and only grew: dynamic resolution
makes a new set of targets at every step, MSAA 4x asks for ~100 MB more, and no chunk was ever released.
- Fixed (fh1_dk_nucleo.cpp): chunks after the first that stay entirely free for 150 works (~5 s) are released and their places reused;
  `fh1_dk_imagenes_max_mb` (1024, the chunks that succeeded) caps the heap and an image past it is not made (a warning, the draw is skipped) instead of the
  process dying; the presenter's own heap use checks too. tomls: `fh1_nativo_texturas_mb_max = 448` leaves room for a scale change or an MSAA switch.

**Bottleneck (race windows, 91 of 187, video thread idle): total CPU 350 % of 400.** Main 58 %, render thread 53 %, GPU Commands 53 %, GPU Recorder 51 %,
streamer threads 19 + 15 %, XMA decoder 14 %: cores 0-2 are full. Lead 3 changed nothing by draws against lead 2 (26.2 / 25.4 / 25.2 / 22.6 against 26.2 /
25.4 / 25.1 / 21.6 FPS): the gate still held the step 77 % of the time, so the render thread's swap cadence (about 38 ms) is the limit, not the
gate's depth; lead 2 is back in the tomls (no input delay). The step_to_swap figure read 300 ms because the queue of step starts kept steps the gate had not
counted (fixed: it is trimmed to the steps in flight). New in the report: a frame time histogram in 4.17 ms bins (clusters at 33.3, 50 and 66.7 ms
would show quantization to the guest's vblank pairs).
- The stack sampler (`switch_profile_stacks`) pauses a thread every 1 ms, three system calls, and its own thread is in no CPU table (blur-nx
  cpu-15ms-batch-1116.md, #197; the listed threads add to 305 % of the process' 350 %). New `switch_profile_stacks_ms` (SDK; blur ships 5): the veinte27
  tomls use 10; `-nosample` turns it off for the A/B.
- A/B tomls (no build): `-lag48` (the decoder waits for the recorder 70-300 times a 10 s window at the 16-batch lag limit), `-prio2c` (the render thread
  at the decoder's priority 0x2C: it runs at 0x3A, below the main thread and the decoder).
- Memory in the log: textures 13,452 live (487 MB), images 884 MB in 30 chunks; copies 29.7 a frame on the 3D engine, 57 fragment barriers, 25 transfer barriers.
- Looked at and left: vmsum3fp128 is 4.4 % of the main thread (an exact double-accumulating NEON form, 3,236 call sites; forcing it inline is under 1 %),
  the clock read (18.7 k calls a second), the kernel lookups (0 contended), the XMA frame cache (FH1 measured 2-5 % answered).

### More micro-optimizations and test-config cuts for the CPU-bound race (2026-11-19, after "take from renut-nx even micro optimizations")
- Checked the base's post-codegen passes (vec_cvt_fixed, vec_dcbz_zva, vec_lvlx_splat, vec_shift_whole, vec_dp_merge, stack_forward, fma_single, card groups ...)
  against FH1's generated code: lvlx 2,452 sites, vspltw 9,711, vmaddfp 6,927, fmadds 8,333, vslw 529, dcbt 501, vctsxs 296, vcfsx 27, dcbz128 0. They are
  exact but each changes generated functions, which drops their PGO profile (a regeneration, a new instrumented run and a merge, about two hours) for a
  gain that blur-nx measured at 2-5 ms of CPU a frame in all. Not done now; the sites are listed for the next regeneration.
- The hottest guest function over all guest threads (3.5 %, sub_82FB76C0) is FMOD's DSP graph walk on the mixer thread (core 3), as docs/progress.md
  already found; the main and render threads have a flat profile (top function 2 %). RtlEnter/LeaveCriticalSection take their thread from r13 already,
  and asserts compile out in Release (the base's kernel_critsec_pcr_owner is in).
- Test-config cuts (veinte27 tomls; each is CPU the game threads or the cores do not get back otherwise): the profiler overlay off (blur-nx: ~7 % of a core,
  and it makes the presenter repaint), switch_log_waits off (a timestamp and a map update at every guest wait), the stack sampler at 10 ms. Variants:
  `-overlay` (overlay on), `-nosample`, `-lag48`, `-prio2c`, `-d3d0`, and `-dec3`.
- `-dec3`: the decoder on core 3 at priority 0x2E (new `fh1_hilo_decodificador_prioridad`), below the mixer (0x2D), the XMA decoder (0x2B) and the audio output
  threads, so it only takes core 3's idle time (the audio threads use about a quarter of it) and frees about half a game core; 2026-11-14 it stuttered at 0x2C,
  which preempts the mixer. Check the profiler `audio:` line stays 0.

### Review fixes for the image heap round (2026-11-19, ponytail review 1-6; not built)
1. A change of scale waits when the image heap has under 96 MB of room (`CabeElCambio`, `Nucleo::HolguraImagenes`): two sets of targets at once would be refused at the cap.
2. A failed image creation logs once (cause 65) instead of at every attempt.
3. Every memory block logs "created: NAME" after its creation (a log ending on "creating" with no "created" is a failed allocation: the crash theory is checkable).
4. The free-list logic is `fh1_dk_trozo.h` with a host test (tools/tests/run_trozo_test.sh: first fit, splitting, joining, which chunk may be released).
5. The frame time histogram prints one decimal.
6. The A/B tomls are one table (`.local/old-builds/veinte27-ab.md`) instead of seven files; the sampler help text says the interval.
