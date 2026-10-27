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

Where it stands: the CPU sets the pace. The GPU sits idle 30-50 ms a frame waiting for work, and all three cores are
full (about 310 % of 300 %). Free roam runs at roughly 10-16 FPS at stock clocks. With step 13 the game's own code is
about 30 % cheaper, but the renderer's command thread now needs about 61 ms of every frame by itself and the cores
stay full, so the frame rate has not moved yet: that thread is the next target.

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

## What's next

By expected gain: the renderer's command thread (about 61 ms a frame, the largest single consumer, and the serial part of
every frame); the no-`volatile` build with LTO as the release build; PGO tried again with step 13's fix; more
hand-written natives from the next console profile (physics and FMOD's DSP graph are the largest left); then the GPU's
copies and clears (26-37 ms of GPU work a frame), which will matter once the CPU stops being the limit.
