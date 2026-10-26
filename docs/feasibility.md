# Feasibility

Written at step 0, from measurements the sibling ports and Pinyon Shift published, before any FH1 code has run on the
console. Every number here is an estimate to be replaced by a console measurement; the point of the page is to know
which measurement decides the targets, and to take it first.

The targets: deko3d, no glitches, a stable 30 FPS at 1280x720, CPU 1020 MHz, GPU 460.8 MHz, memory 1331.2 MHz. A
30 FPS frame is 33.3 ms, and with three cores for the game, the render thread has to fit in one of them.

## In short

**The targets are not proven reachable, and the evidence so far says they are hard.** FH1 is a late Xbox 360 game
that uses all six of its hardware threads and the Xenos GPU fully at 30 FPS. The two budgets that decide it:

| Budget | Estimate from the sibling ports | Target | Status |
|---|---|---|---|
| GPU per frame, race, 1280x720 | Unknown. nfsmw-nx (a 2005 game) needs 26-36 ms on deko3d at 460.8 MHz; FH1 draws 3-4x as many draws with heavier shaders | 33.3 ms | **First thing to measure** (step 1) |
| Render thread per frame, race | 4,500 draws × 8.3-10 µs (nfsmw-nx's PM4 path on deko3d) = 37-45 ms; with a list compiler, and WWHD's 4.3 µs a draw, about 19 ms | 33.3 ms on one core | Needs the list compiler |
| Game threads | Unknown on the A57. Pinyon Shift's "2 cores, 4 threads" desktop run holds 60 FPS; an A57 at 1020 MHz is several times slower per thread than a desktop core | 33.3 ms on the two other cores | Measured at step 2 |

The plan therefore starts with the GPU (step 1, as the rough test suggested), and keeps every quality reduction a
separate, named setting, so that the "no glitches" target and the frame rate target can be traded explicitly if the
measurements say they cannot both hold.

## The GPU

What the console has to draw (Pinyon Shift's frame contract): a race is 4,508 draws a frame on average, the busy start
about 6,200; the main scene is a 1280x720 4x MSAA `2_10_10_10_FLOAT` surface drawn in three predicated tiles; a sun
shadow map (1024x1024 D24S8, plus 1280- and 1040-pitch depth phases), a reflection cube redrawn every frame, a 320-pitch
2x pass, and an HDR post chain with 20 resolve kinds.

Raw throughput is close to the Xbox 360's: the Xenos has about 240 GFLOPS and 22.4 GB/s of main memory (plus the EDRAM's
internal bandwidth for MSAA and blending); the Tegra X1 at 460.8 MHz has about 236 GFLOPS and 21.3 GB/s at 1331.2 MHz,
with Maxwell's colour compression but no EDRAM. FH1 used the 360's GPU fully at 30 FPS, so parity leaves no margin, and
translated shaders are rarely as fast as the originals.

What the Switch does not have to pay for, with the same image:

- the predicated tiling: the scene is drawn once instead of three times (Pinyon Shift's `fh1_untile_predicated_tiling`
  does this on every platform);
- the MSAA resolve chain, if the 4x MSAA surfaces become single-sample (an image change: no anti-aliasing);
- copies for resolves whose source the next pass already holds (nfsmw-nx and sa2-nx: several ms a frame).

What Pinyon Shift turns down on Android, each an image change: the sun's shadows (about 6 ms a frame on the Odin), the
reflection cube at a quarter of the game's rate. These are recorded as options, not defaults, because of the "no
glitches" target.

**Measurement that decides it** (step 1.3): one race frame, dumped on the PC by Pinyon Shift's frame dump, replayed on
deko3d in a probe NRO at 460.8 MHz, timed per pass with `dkCmdBufReportCounter`. Nothing else in the plan is built
before that number exists.

## The render thread

Each draw costs CPU to turn into deko3d commands. Measured on the A57 at 1020 MHz:

| Renderer | CPU per draw |
|---|---|
| nfsmw-nx, PM4 ring reader on deko3d | 8.3-10 µs |
| sa2-nx 1.0.3, Renut on deko3d, after its render-thread work | about 7.9 µs (11.1 ms for about 1,400 draws) |
| SwitchWakerHD (WWHD), deko3d after its performance phase | 4.3 µs |

At FH1's race draw count, only the last fits in one core with room to spare. The list compiler
([architecture.md](architecture.md)) is how FH1-nx plans to get there: 83-100 % of list runs repeat byte for byte, so
most draws can be replayed from a translation instead of decoded and derived again.

## The game's CPU

FH1 on the 360 spreads its work over six hardware threads on three 3.2 GHz cores. The Switch gives a game three
1020 MHz cores, and one of them is the render thread's. The sibling ports' experience: NFS Most Wanted's game thread
needed native replacements of its hottest functions, LTO, PGO and direct calls to reach 30-35 FPS; SA2 needed the same
to reach 60. FH1's game thread is heavier than either. This is measured at step 2 with the SDK's profiler, at stock
clocks, and the work order of the porting guide's section 9 follows from what it shows.

## The build machine

The generated C++ for FH1 is large (measured at step 0, see [progress.md](progress.md)). An LTO link of it with GCC
needs far more memory than a 16 GB machine has; the plan keeps LTO for the console builds where it fits (per-partition
LTO, `-flto-partition=balanced` with a job count the memory allows) and measures whether it pays off before relying on
it.

## Decision points

| After | If | Then |
|---|---|---|
| Step 1.3 (replayed race frame) | GPU ≤ 33 ms | Go on with every target |
| | GPU 33-50 ms | Go on; list the image options (untiled scene, single-sample scene, shadow resolution, cube rate) with their measured cost, and decide with the user which ones the "no glitches" target allows |
| | GPU > 50 ms | Stop and report: 30 FPS at stock clocks would need reductions the user has to choose |
| Step 2 (game on the console, null renderer) | Main game thread > 33 ms | CPU work (step 4) comes before the renderer's performance work |
