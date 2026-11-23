# Performance history

This page tells how FH1-nx's speed came to where it is, in the order it happened: what was measured, what changed and
what it gave. The reasoning behind each step is in [progress.md](progress.md); this page is the timeline. It follows
nfsmw-nx's [performance history](https://github.com/StevensND/nfsmw-nx), whose steps FH1-nx took in much the same
order.

All the numbers are from the console in handheld mode unless a line says otherwise. The stock clocks a game gets: the
CPU at 1020 MHz, with three cores for the game; the GPU at 307.2 MHz in handheld mode (460.8 MHz with the official
performance profile FH1-nx asks for, step 10) and 768 MHz docked; the memory at 1331.2 MHz in handheld mode. Frame
rates depend a lot on where you drive, so each one says where it was taken.

## In short

| Step | What it gave |
|---|---|
| 1. The GPU budget, measured before any code | a frame of FH1's shaders fits 33 ms of GPU at stock clocks |
| 2. The frame replayed with deko3d | GPU 53 ms -> 29-31 ms a frame (one replayed race frame) |
| 3. The game running on the renderer | 18-23 FPS in free roam, but overclocked |
| 4. The first measurement at stock clocks | 19-28 FPS, about 10 in heavy areas, 4-9 while shaders compiled |
| 5. Shaders compiled on the PC | no more compile stalls |
| 6. The renderer's CPU cost (ring thread rounds 1-3) | ring thread 57.9 -> 41.5 ms a frame (rounds 1-2) |
| 7. Guest memory without `volatile` | game threads faster, but a broken picture: fixed in step 13 |
| 8. Function ordering, specialised hot functions, LTO | no change you can see on its own |
| 9. Every vertex shader on the PC | no shader is compiled on the console any more |
| 10. The GPU at 460.8 MHz, for real | the request had never reached the console |
| 11. Hand-written natives of FMOD's mixer | the reverb from 3.9 % to 1.8 % of the console's CPU samples |
| 12. PGO | broke the picture (exploded vertices): the same cause as step 7 |
| 13. The game's bulk copy found and replaced | no-`volatile` works: the game threads about 30 % cheaper |
| 14. No-`volatile` + LTO + PGO as one build; the list compiler tried | 14.7 FPS; the list compiler saved ~1 ms |
| 15. The command thread's leftovers (a settings file, memory waits, an allocation per shader load) | command thread 55.9 -> 37.3 ms a frame, 15.8 FPS |
| 16. FMOD mixing at 24 kHz | FMOD's thread 26.0 -> 14.5 ms a frame, all threads 199 -> 178 ms, 17.6 FPS |
| 17. The command thread, rounds 6-8 | command thread 42.9 -> 38.3 ms a frame (20.2 us a draw) |
| 18. Native vehicle physics | the tyres' 36 -> 6 ms of CPU a second; physics about 550 -> 432 ms a second |
| 19. The movies through FFmpeg | 35-40 -> 13-16 ms a movie frame: a locked 30 FPS |
| 20. Four cores, 157 more register locals | no gain; FMOD on the fourth core cost about 6 % FPS (left to the system) |
| 21. Later-tile skip, a 128 MB geometry store, thread priorities | +16 / +11 / +6 % FPS at 1,500 / 1,800 / 2,100 draws |
| 22. Shader passes from banjo-nx | GPU 7-10 % less a frame; no FPS at stock (the CPU was the limit) |
| 23. Two generator options and a fresh PGO profile | heavy scenes 16.3 -> 19.2 FPS (+18 %) |
| 24. renut-nx's CPU passes and a new profile | heavy scenes 53.6 -> 49.2 ms a frame (-8 %); code 125 -> 86 MB |
| 25. The command split back on, the audio on core 3, dynamic resolution (2026-11-16 to 20) | heavy races 3,000+ draws 14.2 -> 19.9-20.5 FPS; 1,500-2,000 draws 21.7 -> 26.0 FPS with dynamic resolution on |
| 26. Release 0.2.0 against the current build, the same event | the Mustang vs Mustang event on a new save: 20.4 -> 22.2 FPS (dynamic resolution mostly off), 25.0 FPS with it on |
| 27. The GPU found as the limit: the governor's floor, the draw count, the copies at the fill limit (2026-11-21 to 22) | low-draw scenes locked at 30.0 FPS; heavy races declared GPU-bound (the decoder line closed); the governor allowed to reach its floor for ~1 FPS (the scene pass is geometry-bound); copies measured at the console's fill limit, the copy engine retired, one duplicated resolve made free (0.43 ms a frame when it fires) |

Where it stands (2026-11-05, fh1nx-renut): at stock clocks in handheld mode, scenes with 1,500-2,800 draws run about
49 ms a frame (17-25 FPS by load), light ones 24-28 FPS. Per frame, the renderer's command thread takes 35 ms (16 us
a draw), the game's main thread 22 and its render thread 17. The GPU at 460.8 MHz is busy 36-42 ms a frame and,
in the 1,500-1,750 draw scenes, idle only about 5 ms between works: it is close to being the limit again, and it caps
those scenes near 25 FPS even with no CPU cost.

## 1. The GPU budget, before any renderer code

Before writing a renderer, a probe NRO (`tools/switch/probe`) drew each of the 133 pixel shaders of one frame of the
opening drive over a full 1280x720 target, timed with GPU timestamps. FH1's lit materials cost 2.4-3.5 ms a
full-screen pass, the most expensive 6.8 ms, a trivial pass 0.28 ms. The rough estimate for a whole frame was 15-30 ms:
inside the 33.3 ms of 30 FPS, so the plan (a native deko3d renderer, no GPU emulation) went ahead. The full table is
in [results/probe-2026-10-24.txt](results/probe-2026-10-24.txt).

## 2. One frame replayed with deko3d: 53 to 29-31 ms

A replay NRO plays back a frame dumped from the PC build (the opening drive) through the deko3d renderer, so the GPU
cost could be measured before the game ran on the console. It took 21 console runs to get a hang-free frame, then:

- **53 ms of GPU a frame** at first. The per-draw profile found FH1's light passes, 19.9 ms in 11 full-screen draws:
  every FH1 pixel shader carries the alpha test's `discard`, so the GPU had to shade every pixel before testing depth
  and stencil.
- **Pixel shader variants with the alpha function known** (constant 903: the compiler removes the `discard` when the
  test is off) **and early Z** (constant 909) for draws that test depth without writing it, as sa2-nx does.
- Result: **29.2-30.7 ms a frame**, from 53, under the 33.3 ms of 30 FPS, with no tiling, ZCULL or compression work.

## 3. The game on the renderer: 18-23 FPS, overclocked

The renderer then replaced the SDK's null GPU backend in the game itself. Menus ran at 20-28 frames a second, and the
first free-roam play logs showed **18-23 FPS**. Those logs turned out to be taken overclocked (CPU 2397, GPU 1152,
memory 1600 MHz): not the real starting point. Even so they showed the limit: the ring thread ("GPU Commands", which
walks the game's GPU command list and records deko3d commands) used 84.5 % of a core at 2.4 GHz, and the GPU idled
20-50 ms a frame.

## 4. The first measurement at stock clocks

Free roam at stock clocks:

- **19-28 FPS** at first;
- **4-9 FPS for about 170 seconds** while the console compiled about 67 shader variants (2.5 s each, on a core the game
  needs; the draws that needed them were skipped meanwhile: invisible cars, stray blur);
- **about 10 FPS** in a heavier area, with the three cores full: the ring thread 82 % of a core, the game's threads
  about 1.8 cores, audio decoding 16 %.

The game's busiest thread alone needed about 45 ms a frame at 1 GHz, which caps the game near 22 FPS by itself. So 30
FPS needs the translated game code faster too, not only the renderer.

## 5. Shaders compiled on the PC

`tools/dksh_precompile` compiles every shader in the variants the renderer asks for on the PC, with the same compiler
(uam) the console runs, into `shadercache_dksh.bin` next to the NRO. 7,401 variants in 2 minutes. With it, no draw
waited for a compile in a whole session, apart from the vertex shader variants step 9 deals with.

## 6. The renderer's CPU cost: the ring thread

The first stack-sampled console profile of the ring thread: register writes about 38 % (shader constants went one
register at a time through two virtual calls), pushing changed constants 9 %, the draw itself 7 %, hashing 6 %.

- **Round 1:** shader constant runs stored in one copy instead of register by register.
- **Round 2:** constants pushed by change marks instead of comparing every register the shaders read; a reloaded
  shader compared with its last bytes instead of hashed (hashing was about 15 % of the ring thread); NEON copies.
  **The ring thread went from 57.9 to 41.5 ms a frame** (free roam, stock clocks).
- **Round 3:** a cheaper hash (CRC32C + CRC32, the CPU's own instructions) for short keys and the geometry cache (XXH3
  had been 11.7 % of the ring thread), and small direct-mapped caches in front of the hottest map lookups (about 7 %).

## 7. Guest memory without `volatile`

The translated code reads and writes game memory through `volatile` pointers, which stops the compiler keeping values
in registers. masseffect-nx measured +15-20 % FPS from removing it, with compiler barriers at loop headers so that a
loop polling memory is not turned into an infinite loop. On FH1 the game threads took about half their earlier time,
and the ring thread 14-17 ms a frame.
But the picture broke: exploded vertices, broken textures and text. Bisected over four console builds: the loop
barriers alone broke FH1's picture, even with every access still `volatile`. Without `volatile` they are required, so
the change was shelved until step 13 found the cause.

## 8. Function ordering, specialised hot functions, LTO

- **Function ordering:** the 1,500 hottest functions of the console profiles first in the program (nfsmw-nx's step 6),
  so they share cache lines and pages.
- **Specialised hot functions:** the 55 hottest translated functions keep every register in C++ locals, read the
  fixed float mode once a call and use single-precision fused multiply-adds (Pinyon Shift's per-function options).
- **LTO** over the game and the app.

The profile of the function-ordering build: **12-14 FPS in free roam at stock clocks**, the three cores at 310 %. FMOD's
mixer thread took about 42 ms of CPU a frame, half a core (step 11 is about that). The GPU took 36.5-38 ms a frame
with 30-42 ms of it idle between works: the CPU sets the pace. The LTO build played with no picture or audio problem
and no frame rate change anyone could see.

## 9. Every vertex shader on the PC

The game's Direct3D patches each vertex shader's input fetches for the mesh it draws (byte order, colour channel
order, packed normals). The renderer used to bake that into the shader's text: one variant per shader and mesh
layout, which only the console could discover, so new cars or areas still compiled shaders while driving. Now the
shader reads a small table the draw writes, and every vertex shader has one text that the PC compiles. The console's
list of the variants it had to compile (191) adds none to the PC's cache any more. The installer now ships the
compiled cache with the NRO.

## 10. The GPU at 460.8 MHz, for real

FH1-nx is meant to ask for the console's official 460.8 MHz GPU profile in handheld mode (the one commercial games
use, not an overclock). The logs' clocks line showed every profile but one had run at 307.2 MHz: the request used the
SDK functions' old names and was never linked or called. It now runs at start (`fh1_switch_gpu_mhz`, 460 by default).
The GPU is not the limit at the moment, so this matters more later.

## 11. Hand-written natives of FMOD's mixer

The hottest translated functions of the profile were FMOD's: its mixer thread (half a core) spent its time in an SFX
reverb (19 % of the thread), a two-path IIR, a biquad and the mixes. Each got a hand-written native version that does
exactly what the translated one does, bit for bit, checked against it on 20,000 random cases in a host test and, on
the console, by a check mode (`fh1_nativo_reverb = 2`, `fh1_nativo_mezcla = 2`) that runs both and compares. On the
PC:

| Function | Translated | Native |
|---|---|---|
| SFX reverb (`sub_8300D580`) | 443 ns a frame | 136 ns (3.3x) |
| two-path IIR (`sub_82F496F8`) | 10.2 ns a sample | 3.0 ns (3.4x) |
| biquad (`sub_82FCD580`) | 26.8 ns a frame | 11.7 ns (2.3x) |
| gain mixes (`sub_83000278`, `sub_83000350`) | 1.7 ns a frame | 1.2 ns (1.4x) |

Looked at and left translated: FMOD's DSP graph walk, its MPEG decoder (already one vector loop), the physics
threads' wheel maths (straight-line code with virtual calls, already specialised).

On the console the reverb's native at first never ran: FMOD keeps two of the reverb's small arrays inside its own
state block, which the native's overlap check treated as a conflict, and it fell back to the translated code on every
call. With the check narrowed to the bytes the function really uses, the reverb went from 3.9 % to 1.8 % of all the
console's CPU samples, about half its cost. The mixing natives ran from the start (millions of calls, none
declined).

## 12. PGO

GCC profile-guided optimisation (sa2-nx gained about 15 % from it): an instrumented NRO played on the console wrote
its branch counts, and the release build used them. That build drew exploded vertices. Bisected on the console: the
builds before it (09:54 with LTO, 11:02 instrumented) drew right, and every build with the profile applied did not,
with every other change of the day ruled out. A frame dumped from it, replayed on the PC with Pinyon Shift's own
renderer, explodes the same way: the game's data in memory was already wrong, so the cause is in the translated game
code, as for step 7. PGO is to be tried again with step 13's fix.

## 13. The game's bulk copy: found by bisection, replaced

Steps 7 and 12 broke the picture the same way, and frame dumps from both replayed wrong on the PC too: the vertices,
text and textures the game's code wrote were already wrong in memory. Build C (every access `volatile`, the loop
barriers on) narrowed it down: those barriers only change how GCC compiles the code, not what it means, so some
translated function was compiled into something different.

The barriers were then turned on in half of the 247 translated files at a time, starting from the working build,
and the player said "fine" or "broken" after each launch: eight rounds to one file, five more to one function inside
it. It was `sub_82A7B3C4`, the game's bulk copy from an unaligned source: its `memcpy` copies whole 128-byte blocks
with it. Its translated form is about 22,000 arm64 instructions of 128-bit byte shuffles; compiled with the barriers,
without `volatile` or with PGO's inlining, it copied wrong bytes, and everything copied through it (vertices, text,
textures) came out wrong.

Its only effect a caller can see is the copied bytes, so a native replaces it (`app/src/fh1_copia_nativa.cpp`, a plain
copy, the translated version kept for any unusual input). With it, the no-`volatile` build draws right. Measured
against the renderer's command thread, whose code did not change, the game's threads cost about 30 % less: the main
game thread 0.85 -> 0.62 of that thread's time, the physics workers 0.76 -> 0.54, FMOD 0.80 -> 0.49. The frame rate
did not move, because the three cores stay full and the renderer's command thread alone needs about 61 ms a frame.

## 14. One release build, and the list compiler

The no-`volatile` sources, LTO and PGO (the earlier profile) went into one build (`out/nx-lto-novol`): 14.7 FPS at
stock clocks, the command thread 55.9 ms a frame, all threads 225 ms of CPU a frame (-10 % against step 13).

The Pinyon Shift research's list compiler (FH1 draws 64-77 % of its geometry from Direct3D display lists, run every
frame) turns a list into host operations once and replays them. In verify mode it matched the decoded lists over about
2.2 million runs. With its page watch on (it notices when the game rewrites a list) the game crashed: the watch
corrupted guest memory, an open bug. Without the watch it ran: 475,000 lists replayed in 600 frames, and the command
thread went from 55.9 to 54.8 ms, within noise. The packets were never the expensive part: the renderer's work per
draw and the register writes are.

SA2's direct state records (the porting guide's section 10.1) were looked at for the same reason and not built: its
own notes name two cases they do not handle, command buffers run several times and predicated tiling, and FH1 does
both for most of its draws.

## 15. The command thread's leftovers: 55.9 to 37.3 ms

The profile's stack samples split the command thread's frame into the renderer's work for each draw (about 28 ms,
10 us a draw) and the packets, register writes and shader loads around it. Three things in it were not work at all:

- **A settings file kept a switched-off feature on.** The later-tile buffer skip had been made off by default after
  it proved a net loss, but the player's `fh1nx.toml` still said `true`: in the last session it captured 22,599
  buffers to replace 95. The same trap nfsmw-nx's history warns about.
- **An allocation for every shader load,** about 6,300 loads a frame: the SDK wrapped each in a `std::function`
  whose captures did not fit its inline storage. Called directly now (the fix existed but missed the previous build
  by 20 minutes).
- **Waiting for memory in the geometry check.** Each frame the renderer re-checks the vertex and index data it keeps
  on the GPU (about 2 MB hashed a frame). Half of that function's samples sat on the first load of each 64-byte line:
  the data was written frames ago and is not in the cache, and the lines were read one miss at a time. They are now
  asked for ahead (prefetched), so the misses overlap.

Result (82 windows at stock clocks): the command thread 55.9 -> 37.3 ms a frame (-33 %), all threads 225 -> 199 ms
of CPU a frame (-11 %), 14.7 -> 15.8 FPS on average. The frame rate moved less than the thread, because the three
cores stay full: the other threads take the time it freed. The same session's overclocked windows (CPU 2397 MHz,
memory 1600 MHz) ran about 24 FPS, but the command thread only went from 37.3 to 31.3 ms a frame: much of its time is
waiting for memory, which the CPU clock does not speed up.

## 16. FMOD mixing at 24 kHz

FMOD mixes the game's sound in software at 48 kHz: its DSP graph, reverb, filters and mixes run 48,000 times a
second per channel, a fixed cost a second that takes a bigger share of each frame the higher the frame rate. Its
constructor stores that rate in one field, read by about 38 of its functions (the output format, the DSP timing,
every effect's coefficients): FMOD is built to run at other rates. `fh1_audio_mezcla_hz = 24000` sets that field
after the constructor, and the native audio output plays the 24 kHz result by doubling each frame (halfway from the
one before it, then itself). The sound loses what is above 12 kHz; the player heard no difference.

Result (37 windows at stock clocks, another part of the map than step 15's): FMOD's thread 26.0 -> 14.5 ms a frame
(-44 %), all threads 199 -> 178 ms of CPU a frame, 17.6 FPS on average. It is the default from then on.

## 17. The command thread, rounds 6-8

Three more rounds on the renderer's command thread, from its stack samples: fewer register writes per draw, the
command stream asked for ahead of each packet (it was written frames ago on another core, and its first load was the
decoder's largest stall), and a geometry check that samples its stable ranges instead of hashing them all every frame
(0.6-1.1 MB hashed a frame instead of 1.9-2.5).

Result (stock clocks, three sessions on different routes): the command thread 42.9 -> 38.3 ms a frame, 21.3 -> 20.2 us
a draw; 16.6-18.3 FPS on average, depending on how heavy the route was.

## 18. Native vehicle physics

The physics workers were the third-largest cost (20-28 ms a frame). Their hottest functions, the tyre forces, the
moving averages, the contact load, the frame separation and the box planes, were written by hand in C++, each checked
against the translated original on the console (0 differences in 10.4 million calls for the box planes).

Result (rough, the routes differ): the tyres' own time 36 -> 5.9 ms of CPU a second, the averages 15 -> 1.8, the
contact load 17.5 -> 12.8; physics as a whole about 520-580 -> 432 ms a second.

## 19. The movies through FFmpeg

The game's own WMV3 decoder, translated, took 35-40 ms a frame in the longer movies: 22-26 FPS where they need 30.
`fh1_video_nativo` hands them to FFmpeg instead (the game's decoder stays for anything FFmpeg refuses).

Result: 13-16 ms a frame, a locked 30 FPS, the picture right, at stock clocks with no CPU boost.

## 20. Four cores, and 157 more register locals: no gain

A forwarder NRO gets all four CPU cores (renut-nx's), and FMOD's threads went to the fourth. Against the same build
with core 3 left to the system (50 windows against 103): 6 % lower FPS with them there. Why is not known (core 3
reported 4-8 % idle; the system services the GPU and the display wait on are one guess). The default leaves core 3
to the system.

The same build kept 157 of 300 hot functions as register-local bodies (21 % shorter fast paths by static count): no
visible FPS gain. The cost of the same code per call did not change either.

## 21. Later-tile skip, a 128 MB geometry store, thread priorities

- **Later tiles.** FH1 draws most of its scene in two tiles, and the second replays the first's command stream, which
  the renderer throws away (it does not tile). Measured: 9.7-12.9 ms of the command thread a frame went into those
  replays. The draw packets, ALU constants and most register packets of a later tile are now skipped (its events, waits,
  memory writes and copies still run): 2.2-5.9 ms left.
- **Geometry store 128 MB** (64): it was 57-63 MB full with thousands of evictions every 10 s; at 128, 0 evictions in
  most intervals, and 27 minutes without a crash.
- **Priorities.** Horizon time-slices only priority 0x3B, where every guest thread ran, so the main and render threads
  could wait a whole 10 ms slice behind another game thread. They run at 0x3A now, with FMOD's mixer (its sound broke
  up without it). Raising FMOD's stream decoder as well made it worse: it spins, and 0x3A is not time-sliced.

Result (27 minutes at stock clocks, against step 20's build): FPS at 1,500 / 1,800 / 2,100 draws 17.7 / 16.5 / 15.5 ->
20.6 / 18.3 / 16.4 (+16 / +11 / +6 %); frames over 50 ms 43.5 -> 31.8 %.

## 22. Shader passes from banjo-nx

22 of banjo-nx's GLSL passes on FH1's 3,867 shaders (pixel shaders 26 % less code in total, vertex shaders 6 %), plus
a position-only vertex variant for draws without a pixel shader. The new shaders need a fresh PC cache: in the first
session 423 of 1,048 were still compiled on the console.

Result: the GPU 2.7 / 3.5 / 4.3 ms less a frame at 1,500 / 1,800 / 2,100 draws (7-10 %). No FPS at stock: the command
thread (19 us of CPU a draw) was the limit, not the GPU.

## 23. Two generator options and a fresh PGO profile

From renut-nx: `rotate_word_shifts` (a PowerPC rotate-and-mask as one ARM shift, checked on 6.76 million cases) and
`non_argument_as_local` (six scratch registers as C++ locals instead of fields of the CPU context:
`ctx.r11` uses 1,075,758 -> 14,151), with the list of functions that do pass values in them.

The first build with them was slower in every draw bucket (main thread +26 %): it was built with the old profile on
freshly generated code, so GCC dropped the profile for nearly every function. With a fresh profile (6.7 minutes of
play on an instrumented NRO) the same code gave in scenes with 1,500+ draws 16.3 -> 19.2 FPS (+18 %), 62.1 -> 52.9
ms a frame; the main thread 27.9 -> 24.3 ms, the render thread 23.1 -> 20.0.

A profile belongs to the generated code it was made on: every fresh codegen needs a new one.

## 24. renut-nx's CPU passes and a new profile

renut-nx's post-codegen steps on the generated C++ (`tools/codegen_post.sh`, 21 steps): guest loads and stores
without `volatile`; locals for loops and for functions that call nothing (with a per-function check that the locals
are cheaper); dead register writes dropped; flush-mode switches proven redundant removed; constants folded from
read-only memory; byte swaps, vector selects and permutes as NEON; small memcpy / memset inline. Also from the
generator: float-to-integer conversions and divisions inline, and the physical-memory offset as the constant 0
(832,356 compares and branches gone). On the PC the proofs were checked as the game ran: 178.6 million flush-mode
checks and 18.3 million folded constants, 0 wrong. Then a new instrumented build, a 16-minute profile session, and
the final LTO + PGO build: the game's code 125.1 -> 85.6 MB.

Result (13.5 minutes at stock clocks, against step 23's build): faster in every draw bucket (for example 2,000-2,400
draws 18.7 -> 19.5 FPS, 2,400-2,800 15.6 -> 17.2). With the same mix of scenes (1,500-2,800 draws) 53.6 -> 49.2 ms a
frame (-8 %, about +9 % FPS). The main thread 23.8 -> 22.0 ms a frame, the render thread 19.8 -> 17.4, the command
thread 18.6 -> 16.2 us a draw.

## 25. The command split back on, the audio on core 3, dynamic resolution (2026-11-16 to 2026-11-20)

What the logs showed and what was changed, in the order it happened (the reasoning is in
[performance-round-2026-11-16.md](performance-round-2026-11-16.md) and [progress.md](progress.md)):

- **The two-thread command split had been left off** in the staged toml since the black-lines hunt: with it on, heavy scenes
  gave 20.8 / 18.3 / 16.8 / 15.3 FPS at 2,000 / 2,500 / 3,000 / 3,500 draws against 18.8 / 16.3 / 14.4 / 13.9 without it.
  It is the built-in default again.
- **The audio**: FMOD at 32 kHz with its own native output path (the first 32 kHz build made 1.8 % of the audio blocks
  empty until the path existed), the mixer's priority kept on core 3, the XMA decoder on core 3 and only the kicked
  contexts visited. Audio underruns stayed at 0.
- **Dynamic resolution**, with blur-nx's rule (down at once when the GPU's time a frame is over the budget, up after it
  fits again) and a menu row (OFF, 50-90 %). At the fixed 75 % scale the race average went from 24.1 to 27.6 FPS. Its
  visual faults were each found in the logs: new render targets and resolved textures made again at every step (the
  smear, a black flash for half a second, then a white flash of the world's geometry that could harm people with
  photosensitive epilepsy: the last picture now stays on the screen for 15 Swaps after each step), 7,000 textures made and
  freed in two minutes because textures that take turns at one address were no longer kept (the shake), a first GPU time
  that covered the whole time DR had been off (the scale fell to the floor), and the image heap running out (deko3d ends
  the process when it cannot make a block: a 704 MB cap, chunks kept 60 s, a soft failure when the heap has no room).
- **The governor's budget** subtracts the GPU's idle gap between works (5.8 ms a frame in a 2,000-draw race window:
  31.7 ms busy + 5.8 idle = 37.7 ms) when frames miss 30 FPS, and the menu's lowest scale goes down to 60 % (default 70 %).
- **What was measured and left alone**: partial GPU submits (the idle gap 3.7 -> 2.0 ms but more CPU a draw: not worth
  it), the render thread at the decoder's priority and a decoder lag limit of 48 (see step 26: both together tripled
  the game's fence waits), and the register cap of renut-nx's GPU round (slower on its console).

Race windows of the veinte31 log (dynamic resolution on, lowest scale 75 %, SMAA, 18.7 minutes of races and free roam):
24.4 FPS on average at 2,140 draws; 24.9 FPS at 1,500-2,000 draws, 24.7 at 2,000-2,500, 22.1 above 2,500; the GPU busy
32-39 ms a frame. The CPU was 335 % of 400 %, no thread saturated: the main thread 56 %, the render thread 53 %, the
decoder 53 %, the recorder 50 %, the mixer 31 %, three worker threads 17 % each. The game's render thread waits on the
recorder, not the GPU (a fence word the recorder writes), about 5 ms a frame.

## 26. Release 0.2.0 against the current build: the same event (2026-11-20)

Both runs from a new save, the same event: **Mustang vs Mustang**, on the console in handheld mode at stock clocks, the
same two races back to back (the first about 3 minutes, the second about 5). Logs in `.local/sessions/2026-11-20-release-0.2.0`
and `.local/sessions/2026-11-20-veinte32`. FPS is the average of the 10-second windows of the two races; the draw counts
are the game's, so the two builds see slightly different content (the current one culls more).

| | Release 0.2.0 | Current (fh1nx-veinte32), run 2 |
|---|---|---|
| Windows measured | 47 (7.8 minutes) | 48 (8.1 minutes) |
| Average FPS (median) | 20.4 (21.5) | 22.2 (21.1) |
| Windows under 20 FPS | 12 | 4 |
| Lowest window | 11.9 FPS | 19.2 FPS |
| Draws a frame (average) | 2,104 | 1,976 |
| GPU busy a frame | 40.8 ms | 43.8 ms |

By draws a frame:

| Draws | 0.2.0 FPS (GPU ms) | Current FPS (GPU ms) |
|---|---|---|
| 1,000-1,499 | 24.1 (36.2) | 26.5 (36.2) |
| 1,500-1,999 | 21.7 (40.9) | 21.6 (45.7) |
| 2,000-2,499 | 21.1 (40.5) | 21.4 (43.9) |
| 2,500-2,999 | 18.7 (40.6), one window | none |
| 3,000+ | 14.2 (46.0) | 19.9 (46.8) |

Read it with these in mind:

- **The settings were not the same.** 0.2.0 ran FXAA; the current build ran SMAA (its default: 2.7 ms of GPU a frame),
  which is why its GPU time is higher at the same draws. In the current run the first race had dynamic resolution on
  (lowest scale 70 %) and the second had it OFF (the menu was cycled before it); with it off the two builds are level up
  to 2,500 draws and the current one is far ahead above 3,000 (19.9 against 14.2 FPS: the CPU-bound scenes).
- **The current run used a bad toml.** It had the render thread at the decoder's priority and a decoder lag limit of 48
  (two A/B ideas from the log of the run before): the game's fence waits went from 5.3 ms a frame (veinte31) to 13-16 ms,
  and the recorder lagged up to 98 batches behind the decoder against a limit of 48. That limit is also unsafe: the game was told "reached" before the recorder had read the guest memory of the draws before it, 23,314 draws were rejected for reading vertices outside memory (none at the limit 16), the picture showed artifacts and the first run ended silently. The staged toml is back to the base one; the other run
  below shows what the build does without that handicap.
- **With dynamic resolution on** (the first run of the same session: 7.3 minutes of a race in the same event, not
  finished, SMAA, the same bad toml; it ended when the game stopped after the menu was cycled): 25.0 FPS on average, 28.6 at 1,000-1,499 draws, 26.0 at 1,500-1,999 (GPU 32.0 ms), 23.2 at
  2,000-2,499 and 20.5 above 2,500. Against 0.2.0 that is +20 % at 1,500-2,000 draws and +44 % above 2,500.
- Neither build reaches the 30 FPS goal of light scenes under 2,500 draws yet; the heavy-scene goal (20 FPS at 3,000+
  draws) is met by the current build and was not by 0.2.0 (14.2 FPS).

## 27. The GPU found as the limit: the governor's floor, the draw count, the copies at the fill limit (2026-11-21 to 2026-11-22)

Four console runs (veinte34 to veinte37), and the round's value is mostly in what it closed.

- **The limiter line is closed (veinte34).** The frame cap's "woke X ms late" reads 0.00 average, 0.25 worst, over 165
  seconds. Low-draw scenes now hold 30.0 FPS with p50 33.3 and p99 33.8 (before: 28.3-28.6), and what is left in a
  27-draw window at 29.1 is one 140 ms streaming hitch, not the limiter.
- **The heavy scene is the GPU, not the CPU.** Threshold from veinte34: 1,362 draws -> GPU 29.53 ms, frame 33.5, 29.9
  FPS; 1,771 -> 32.91 / 33.6 / 29.8; 2,123 -> 34.03 / 38.3 / 26.1; 2,543 -> 38.82 / 39.6 / 25.2; 3,079 -> 43.29 / 45.8 /
  21.8. The frame tracks GPU time plus 0.7-0.8 ms, and at 4,042 draws the GPU owns 46.08 of a 54.6 ms frame while the
  decoder (32.5 ms) fits underneath. So CPU work stopped buying frames at that size, which retires the
  "CPU-queue-limited" reading above 1,800 draws.
- **The governor was not allowed to step down, and it would not have helped much if it had.** It sat at 0.85 in those
  windows for two reasons: the menu floor had been raised to 85 %, and `fh1::dr::Decidir` refused any step down when the
  frame had an 8 ms+ CPU gap, exactly the shape of a GPU-heavy race. The rule now also requires the GPU to be doing at
  most half the frame, so a 4,000-draw race steps down while a menu run still stays (host test updated).
- **veinte35 measured what the floor buys, and it is almost nothing.** With the fix the scale went 1.0000 -> 0.7000 (896x504)
  and held there, 18 changes: 3,000+ windows 20.7 FPS, GPU 39.4 ms, against veinte34's 19.8 FPS / 43.6 ms. 4.2 ms of GPU and
  0.9 FPS for 49 % of the pixels, because **the scene pass is geometry-bound, not pixel-bound** (4,096 draws at 0.70: 26.34 ms
  of scene against 28.40 at 0.85, with pass 14 drawing 1,219 depth-only draws for 2.32 ms). `dr::Prevision`'s `0.30 + 0.70 r²`
  over-predicts the saving about threefold here. The run also showed the picture is wrong below 0.85 (cause not in the log),
  so the staged floor is 0.85: the last scale verified good, at a measured cost of 0.9 FPS.
- **The draw count is the lever, and the decoder is at the wall.** Decoder time fits `9.04 us x draws` (+0.4 ms) across 84
  windows, and 23 % of the draws are depth-only (821 of 3,637): ~15 ms of command-thread time a frame for 2.3 ms of GPU. That
  pass feeds the shadow mask, so it cannot simply be dropped.
- **The decoder's last idea, measured and closed (veinte36).** The register-run path's double byte swap was fused into one
  pass (the decoder swaps once, the recorder `memcpy`s host-order words). Result: 9.2 us a draw against 9.04, no saving. The
  runs are guest-memory-load bound (51,765 register packets a frame at 0.41-0.42 us each), so no micro-optimisation lifts
  3,000+ draws while the GPU owns 42-47 ms. Light scenes stayed fine: 1,799 draws locked at 30.0 FPS.
- **The 10.1 ms of "fixed" GPU cost, measured (veinte37).** Copies 4.72-5.63 ms plus clears 0.96 and SMAA 2.25 were audited
  copy by copy: 4 full-frame colour resolves (1.91 ms), 8 shadow depth resolves (1.75), 31 small ones at ~34 us (1.06), 39.5
  clears at 24 us. **Every bucket lands on 1.5-1.9 Gpix/s**, this GPU's render-target write rate: the copies are fill-bound,
  not overhead-bound. Two beliefs died with that: `dkCmdBufCopyImage` cannot beat the shader path (4 bytes in + 4 out at
  ~11.5 GB/s is 1.44 Gpix/s, and it pays a full barrier each way, which is what the November 6th A/B measured as a wash),
  and the 2026-11-21 claim that these resolves "stay at full size at any DR scale" is wrong, since the profile prints guest
  pixels and `fh1::dr::EscalaDelDestino` scales them with their target. The one lever left is copying fewer pixels, and the
  guest asks for one of them twice: image 872417 gets the same 1280x720 resolve from 1832900 twice a frame, one draw apart
  (0.44 + 0.43 ms). `fh1_nativo_omitir_resueltas_repetidas` now skips a copy the destination already holds, keyed on
  per-image write stamps (source and destination serie + stamp, rectangle, offset, scale), and the frame line reports
  "resolves skipped as repeats" so one run says whether the pair is real or differs by an offset. Worth ~0.43 ms of the
  4.72, pending the console.

## What's next

By expected gain:
- **The draw count (2026-11-22).** It is now the dominant term in both costs: 9.04 us of decoder (and the same of recorder) a
  draw, and the scene pass is geometry-bound while the GPU's fill rate has room at low scales. 23 % of the draws are
  depth-only for 2.3 ms of GPU. The mild lever is the geometric slider (`fh1_area_pantalla_profundidad`, reflections); the
  real one is per-draw decoder work (constant-run reuse with a write guard), which is a project.
- **The copies and clears at the fill limit (2026-11-22).** Not implementation-limited: the only honest levers are fewer
  pixels (the repeat-resolve skip above, and whatever else the guest duplicates) and the small-resolve family (~1.06 ms)
  that cannot scale with DR.
- **SMAA, 2.0-2.25 ms a frame,** ROP-bound like the copies; no cheap win found, and the only free A/B is turning it off.
- **The Direct3D layer** replaced at its interface (much of the game's render thread and of the command thread).
- **The render thread's waits.** The game's D3D fence words are written by the recorder, so the render thread waits for the
  decoder and the recorder (5-16 ms a frame) with one frame in flight, and the GPU idles 4-9 ms between works. The decoder
  and recorder are two serially dependent threads that Blur does not have; porting the geometry store's store cards
  (`banjo_renut_store_cards`, the SDK API is present but no `REX_CARD` instrumentation is generated) is the one CPU lever
  left with a known size, about 2.4 ms of the recorder at 30 FPS.
