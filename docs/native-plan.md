# Plan: large parts of the game as native code

Written 2026-10-28, from the console session of build `fh1nx-prefetch` (82 ten-second windows at stock clocks,
15.8 FPS on average in free roam). Every number below comes from that session's `rex_profile.log` unless it says
otherwise; the estimates are marked as such.

## Why

At stock clocks the three cores are full and every thread is CPU-bound. The whole program uses about 199 ms of CPU a
frame; 30 FPS on three cores leaves about 90-100 ms. No single thread is far over 33 ms a frame: the work as a whole
is about twice what the cores can do, and most of it (about 150 of the 199 ms) is the game's own code, translated from
PowerPC. The translation is exact but slow: every guest register lives in memory, every guest memory access is a
byte-swapped load or store, and the code was shaped for a 3.2 GHz in-order CPU with six hardware threads.

Overclocking the CPU 2.35x gave about 24 FPS, not 2.35 times the frame rate: much of the time waits for memory, which
the CPU clock does not speed up. Native code helps both ways: fewer instructions, and far fewer memory accesses.

## Where the game's own time goes

Self samples of the translated code (`sub_XXXXXXXX`), grouped by guest address range. Per-frame times are each thread's
CPU time a frame times the range's share of that thread's samples.

| Area | Guest range | Threads | CPU a frame | Share of all guest samples | Functions for 50 / 80 / 95 % of the area |
|---|---|---|---|---|---|
| Vehicle physics (tyres, suspension, collisions) | 0x82D00000-0x82D4FFFF (also 0x82CB) | physics workers `82C0C8C8` (77 % of them), main thread `8255AE10` (32 %) | about 29 ms | 22 % | 12 / 45 / 111 |
| Render front end and Direct3D | 0x823E0000-0x8247FFFF | render thread `825A6320` (about 78 % of it) | about 21 ms | 28.5 % | 45 / 180 / 463 |
| FMOD (mixer, effects, decoders) | 0x82F40000-0x8302FFFF | `82FB4AF8` and the stream threads | about 26 ms (before 24 kHz mixing) | 17 % | 6 / 38 / 143 |
| Game logic (the rest of the main thread) | spread: 0x823F, 0x82F2, 0x82E5, 0x82CD, 0x824A, 0x824E... | main thread | about 19 ms | about 15 % | hundreds |

Plus our own renderer's command thread (37 ms a frame), whose packet decoding exists only because the game's
Direct3D writes PM4 packets.

What this says:

- **Physics is small in code and large in time:** 12 functions are half of it. The best first target.
- **FMOD is the same shape:** 6 functions are half of it. 24 kHz mixing (built, being tested) halves the mixing part.
- **The render front end is large and flat:** 180 functions for 80 %. Rewriting it function by function would take
  months; replacing it at the Direct3D interface (the way UnleashedRecomp-NX and SA2's API renderer do) removes it and
  most of the command thread's decoding at once.
- **The rest of the game logic is spread thin:** no rewrite target; only the generic speedups help there.

Checked and not a target on the Switch: FPU mode switches. Pinyon Shift measured them as about 70 % of the physics
routine's cycles on its ARM device; on the Switch only about 0.4 % of any thread's samples sit right after an FPCR
write.

## How a function becomes native

Three ways, cheapest first (porting guide section 9.3, `~/Port/docs/optimising-functions.md`):

1. **Localized copies:** the function's translated code regenerated with its guest registers as C++ locals for the
   whole body, syncing only the registers a callee can reach. Exact by construction. On SA2 about 50 of them paid off.
   Pinyon Shift's per-function generator lists did the same for 19 physics functions: 28 % fewer instructions, the
   job worker 22 % cheaper.
2. **Hand-written natives:** the function rewritten in C++ (with NEON where the guest used VMX) from its listing, as
   the reverb, mixes and bulk copy already are (`app/src/fh1_*_nativo.cpp`). Pinyon measured its native twins 1.8-2.2x
   faster than the translation.
3. **Replacing a whole layer at its interface:** the Direct3D layer, where the work is not in a few hot functions.

Every native follows the rules the existing ones do:

- **A guard:** the first calls (and then 1 in N) run both versions on copies of the state and compare every register
  a caller can read and every byte written; a difference logs both sides and turns that native off for the session. A
  verify setting checks every call.
- **The guest code must match:** each native records a hash of the guest code it was written from and stays off for
  any other code (another title update).
- **Declining is always allowed:** an input the native does not handle runs the translated version.
- **Physics is checked with a tolerance, not bit for bit,** only where the native reorders float operations (NEON
  instead of scalar). Exact where possible: a physics difference changes the race, not only the picture.

## Phases

### Phase 0: the tools (a few days)

- **A guard framework for FH1-nx:** one place for the run-both-and-compare logic, written once instead of per native
  (the reverb has its own mode 2 today). Writes are tracked by the native's declared output ranges.
- **Inclusive profiles by function:** the stack samples already exist (`switch_profile_stacks`); a tool that turns
  them into call-tree costs per guest function, so the hot set includes callers whose time is in small callees.
- **A function sheet:** for each target, its listing, callers, callees, the registers its callers read after it
  (call-site liveness), the memory it writes, and how often it runs.
- **Physics determinism check:** a scripted drive replayed with the native on and off, comparing the car's position
  and speed over time (the game's own state, read from memory each frame).

### Phase 1: vehicle physics (1-2 weeks; estimate: 8-12 ms a frame saved)

The 12 functions that are half of the area first (`sub_82D21DB0`, `sub_82D2F348`, `sub_82D2D730`, `sub_82D36DF8`,
`sub_82D2B168`, `sub_82D2B540`, `sub_82D2EC70`, `sub_82D210F8`, `sub_82D2DE58`, `sub_82D123D0`, `sub_82D145B8`,
`sub_823E6F88` and their neighbours, ordered by the next profile), then up to the 45 that make 80 %.

- Localized copies first for all of them (exact, cheap, measured on Pinyon at -22 % for the workers). FH1-nx has
  no generator for them yet: sa2-nx's `tools/localize_native.py` and `tools/call_site_liveness.py` are the starting
  point, adapted to FH1's generated code.
- Hand-written natives for the ones that stay hot: straight-line wheel maths with virtual calls (docs/progress.md
  describes them); the vector parts in NEON.
- On the console: the physics workers' and the main thread's ms a frame, before and after, at the same place.

### Phase 2: FMOD after 24 kHz mixing (1 week; estimate: 4-6 ms a frame)

After the 24 kHz test, the 6 functions that are half of FMOD: the DSP graph walk `sub_82FB76C0`, the MPEG synthesis
`sub_8302A1B8`, its bitstream decoder `sub_8301CC08`, `sub_82FCEAB0`, `sub_82FC9120` and `sub_82FAE0B8`, with the
guard and the existing reverb test bench (`tools/reverb_test`).

### Phase 3: the Direct3D layer (several weeks; estimate: 20-30 ms a frame across two threads)

The largest gain, and the largest job. The game's Direct3D (and the part of its renderer that calls it) builds PM4
packets on the render thread, and our command thread decodes them back: about 21 + 37 ms a frame of encoding,
decoding and bookkeeping for state the renderer could receive directly.

Following SA2's API renderer (`~/Port/docs/api-renderer.md`, porting guide section 10.3), adapted to FH1:

1. **Census:** which Direct3D functions FH1 calls, how often, which write PM4 per frame (the Pinyon Shift
   research's `D3D_RENDERER_RESEARCH.md` has part of the map).
2. **Device layout** for FH1's XDK: dirty masks, shadows, command buffer fields, bound shaders.
3. **Display lists first:** FH1 draws most of its geometry from command buffers recorded once and run every frame.
   Their recording becomes native: a list records host operations instead of PM4, and running it replays them
   (the list compiler's replay, without the page watch: the list is ours, so we know when it changes).
4. **Then the draw path** (the state flush, constants, shaders, draws), each entry point verified against the
   original on a copy of the device, as SA2 did (2.1 million records, 0 differences before turning it on).
5. **Then resolves, clears, present.**

It needs the page watch question settled first (Phase 0 or a side task): the crash with the list compiler's watch
showed that something in guest memory is not what the game expects when the replay runs.

### Phase 4: the main thread's game logic (open-ended)

Spread over hundreds of functions with no single hot spot. Only after the phases above, and only where the next
profiles show a function or a family that stands out. The generic speedups (code generator options, LTO, PGO with a
fresh profile) are what help here.

## What to expect

Estimates, before any of it is measured:

| After | CPU a frame | FPS at stock (CPU only) |
|---|---|---|
| Today | about 199 ms | about 16 |
| 24 kHz audio | about 189 | about 16-17 |
| Phase 1 | about 179 | about 17-18 |
| Phase 2 | about 174 | about 18 |
| Phase 3 | about 150 | about 20-21 |

The GPU must come down too: it is busy about 44 ms a frame (copies and clears with full barriers around them are much
of it) and limits the frame near 20-22 FPS until that work is done. 30 FPS at stock clocks needs all of the above,
the GPU work, and a large part of Phase 4: months, not weeks. With the CPU overclocked, the same work moves the
ceiling well past 30.

## Risks

- **Physics differences change the race.** The guard and the determinism check are not optional; a native with any
  unexplained difference stays off.
- **Title updates:** the natives are tied to the base game's code (the guest code hash keeps them off otherwise).
- **Console-only measurement:** every phase is measured on the console at stock clocks, one change at a time, with a
  setting to switch it off.
- **Effort concentration:** Phase 3 alone is weeks. It should not start before Phases 1 and 2 have shown that the
  native rewrites pay off on this console as estimated.

## First steps

1. The 24 kHz audio test on the console (built; in the staged `fh1nx.toml`).
2. Phase 0's inclusive profile tool, then the function sheets for the 12 physics functions.
3. Localized copies of those 12, one build, one console session.
