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

## What's next

By expected gain:
- **The GPU.** At 460.8 MHz it is busy 36-42 ms a frame in heavy scenes and nearly never idle in some: its copies and
  clears (about half its time in a replayed frame) are the next limit near 25 FPS.
- **The command thread,** still the largest CPU thread (35 ms a frame, 16 us a draw): the renderer's work per draw and
  the register writes.
- **The Direct3D layer** replaced at its interface (much of the game's render thread and of the command thread).
- **The page watch's memory corruption,** which blocks the SDK's shader-load cache and the list compiler's replay.
