# FH1 handheld GPU and HUD plan · 17 December 2026

## Decision and acceptance

Restore the 3D resolve path as the default, measure engine transitions accurately and fix the HUD texture freshness bypass. Trace missing HUD submissions separately. These are the first changes to test. The scene is the biggest remaining GPU cost. Even deleting every copy in the 40.0 ms window would leave about 33.6 ms on average if other costs held steady.

The pass condition is p99 ≤ 33.5 ms over a continuous 600 s drive at confirmed handheld CPU 1020, GPU 460.8 and memory 1600 MHz. Use native 1280×720, DR off, SMAA, current draw distances, same effects, traffic, physics and collisions. Keep audio settings and game pacing intact. The heavy route is still unspecified. Record a repeatable route, car, start point, time of day, camera and traffic before comparing runs.

## Critical path in the supplied capture

`../logs/logs/fh1nx_001.log` ends at startup. `fh1nx_002.log` runs from 21:27:54 through 21:38:32 including startup and clock changes. The 59 clock samples in `rex/rex_profile.log` comprise 34 at 1020/460.8, 3 at 1785/460.8 and 22 at 1785/614.4. All have 1331.2 MHz memory and stack sampling is active at 10 ms. Alignment uses elapsed intervals and FPS, so avoid transition windows for clock attribution. The reported 768 MHz result needs a separate capture.

| 10 s ending | FPS | mean | p50 | p95 | p99 | GPU work | GPU idle | copies | scene with + without depth |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 21:33:32 | 25.5 | 39.3 | 38.7 | 49.3 | 55.3 | 38.14 | 0.95 | 6.32 | 17.62 + 6.73 |
| 21:33:52 | 25.0 | 40.0 | 38.9 | 49.6 | 59.9 | 38.40 | 1.39 | 6.38 | 17.65 + 6.89 |
| 21:34:42 | 24.0 | 41.6 | 41.6 | 43.6 | 44.2 | 41.09 | 0.52 | 6.28 | 19.86 + 7.02 |
| 21:35:02 | 29.9 | 33.4 | 33.3 | 35.1 | 37.2 | 32.78 | 0.55 | 5.43 | 15.31 + 5.63 |
| 21:37:42 | 30.0 | 33.3 | 33.3 | 33.5 | 36.3 | 32.47 | 0.78 | 6.32 | 14.27 + 5.60 |

Times are ms per frame. Pass buckets are part of GPU work. The 21:33:52 report (lines 2410–2429) gives 233/250 frames above 35 ms. GPU work alone exceeds 33.5 by 4.90 ms. Mean frame time exceeds it by 6.5 ms and p99 by 26.4 ms. Decoder 16.6 and recorder 22.1 overlap GPU execution. The ring waits 9.92 for GPU completion and the limiter waits 0.0. Avoid adding these waits or the game's 5.65 ms fence time to GPU work. The rest of the GPU budget includes SMAA 2.63, smaller passes 2.08, reflection 1.31, 320 passes 1.07, clears 0.39 and other 0.01. No live shader compiles or upload-ring overflows were reported there. Diagnose outliers separately from steady GPU throughput.

Across the 12 successive reports ending 21:32:02 through 21:33:52, 2,543 of 3,003 frames exceeded 35 ms (84.7%) and 170 exceeded 50 ms (5.7%). That establishes a pooled p99 above 50 ms. The exact p99 cannot be recovered from these summaries. Frame-weighted means are 40.03 ms elapsed, 38.45 GPU work, 1.53 idle, 18.00 scene, 6.56 scene without depth, 6.32 copies, 2.71 SMAA and 92.11 transfer barriers/frame. These diagnostic windows include periodic profiling.

## Resolve and transfer evidence

* `src/renderer/fh1_dk_destinos.cpp` routes plain copies through `Copiar3D`, including an experimental `dkCmdBufCopyImage` branch. `AntesDeTransferir` flushes tiled caching and serializes outstanding draws. The next dependent 3D use drains pending transfers with a full barrier. Individual 3D resolves can instead use fragment ordering and per-image hazard checks. The experiment counts transfers as 3D copies, including in the shape census and profile.
* The 21:33:52 window has 83.9 logical copies, 92.4 transfer barriers and 79.5 fragment barriers per frame. Two image swaps, four merged bands and one direct front presentation are already saving work. Repeated resolves skipped average 0.00. A pre-experiment 19:59 session had 4.26 ms copies in one heavy window and 1.6 transfer barriers in another. The new 6.38 ms bucket is 2.12 ms higher across unmatched windows. Different workload, memory and profiling prevent interpreting this as a saving. The previous engine comparison in `docs/progress.md` around line 3732 also overlaps at 5.49–6.02 vs 5.83–6.00 ms.
* Frame 9073 (log lines 2299 onward) times 64 copies individually at 4.94 ms including diagnostic barriers. Five depth operations cost 1.80, including 1024² at 0.651 and 720p at 0.603. The 59 color operations cost 3.14. Three 720p colors consume 0.575, 0.574 and 0.546. The first pair shares image IDs 460 → 43343 but a draw intervenes. The same pattern appears at 640×360. Image IDs alone cannot prove redundancy. Never add this profile to the interval totals.

* In frames 7552, 8310 and 9073, the two full-size color copies surround PS n799 (0.62/0.59/0.61 ms, respectively). This draw reads two textures and writes color. Trace its source and target bindings before attempting any removal. In the last six reports of the run 21 of 1,803 intervals exceed 35 ms, which rules out a 33.5 ms pooled p99 even in that minute at 30 FPS.

## Implementation order

1. **Remove experimental transitions by default.** Set `fh1_dk_copias_copyengine` false in the renderer and staged `.local/sd/switch/fh1-nx/fh1nx.toml`, correcting misleading comments. Preserve the opt-in test only for supported uncompressed, non-aliasing, same-format 1:1 color with matching nonzero physical extents inside both allocations. Never expand the source rectangle to mask rounding. Require single samples, no bias, custom shader, stretch or active occlusion. Keep depth/stencil on the proven path and respect compressed depth rules on fallbacks. Retain pending reads, image generations, Zcull, barriers and write tracking. Check the reNut Plume bounds checks near `plume_deko3d_commands.cpp:1964`. Do not transplant other engine synchronization assumptions.
2. **Make the A/B observable.** Split actual experimental transfers from 3D draws in interval counts, shape/profile labels and route reporting. Report full barriers and pixels without new per-copy stalls or allocations. Disable `switch_profile_stacks` and `fh1_dk_perfil_gpu_s` in the staged benchmark config. Separate timed diagnostic captures from acceptance. Include a low-overhead way to aggregate the exact 600 s p99 from consecutive frame durations, retaining long frames. Existing `Presentar` resets percentiles every report. Distinguish swap intervals from successful paints and failed or held frames.
3. **Fix stale HUD bindings.** In `fh1_dk_dibujos.cpp`, format 10 sets `exigir_frescas_` but `EntradaTexturasPs`, `CacheRanuraFetch` and the four-way `CacheFetch` can bypass `PrepararTextura`. `fh1_dk_texturas.cpp` can also treat a same-frame sampled check as complete. Make the first HUD use require a whole current-frame validation for guest-backed textures, including after ordinary use in the same frame. Permit repeated HUD hits only with proof of that validation and valid generations. Preserve resolved-image identity, fetch invalidations, sampler state and unchanged non-HUD behavior. Do not mark deferred, failed or sample-only checks as fresh. Test both cache reuse orders and a mutation outside the sampled bytes.
4. **Locate missing UI submissions.** The final six windows report 2, 1, 1, 1, 2, 1 single-frame gaps, eight across 1,803 intervals. The FFCB worker wake total rose from 83 to 93 across the late cluster. Wakes and gaps are reported on different boundaries and there is no proven causal link. `AnotarDibujoHud` runs at draw entry. Count attempts, actually issued format-10 draws, no-attempt and all-rejected frames, front source and successful paints per swap. Bound anomaly logs and report frame numbers. A missing attempt cannot be repaired by texture changes. Compare `pinyon_shift_d3d_draw` 2 against 0 separately if gaps persist, then trace the title's HUD worker and list validation. Idle realignments also occur in gap-free windows. `PinyonShiftWaitForRenderSync` returns at the 30 FPS cap even when enabled. Avoid timing changes without frame-level evidence. Never replay an old HUD or suppress a valid frame.
5. **Check late front-buffer reads.** `TexturaResuelta` starts a 120-frame cooldown on a stale address but cannot recover already overwritten pixels. The log reports this at 21:28:09, 21:28:27 and 21:29:27, outside the late gap cluster. Validate lazy off vs on for menu blur and transitions. If retaining direct presentation, only recover an image with proven identity and write epoch. Use eager materialization where lifetime cannot be guaranteed. Do not return a recycled target or assume cooldown repairs the first read.
6. **Rank subsequent changes by measured total ms saved.** First compare restored 3D vs experimental routing with diagnostic settings matched. For the large repeated pairs capture source/destination write generations, rectangles, clear actions and intervening consumers. Eliminate movement only with a proven identical result or complete overwrite before any consumer, including readbacks. Preserve guest resolves, clears, feedback and deferred bands. For the larger scene budget profile frame 9073's n715 (2.36 ms/2 draws), n1479 (1.98/48), n597 (1.75/3), n764 (1.53/2) and n1194 (1.18/1). Validate lossless shader specializations against captured output before enabling. Costs are upper bounds, not predicted savings. Re-rank after each matched A/B.

## Verification and results ledger

Run hazard and texture regression tests, compile changed Switch objects and build the NRO when feasible. Keep each comparison isolated. Warm shader and asset caches, log the actual clocks, run the same route in alternating order and retain all intervals from the defined start through 600 s. Compute nearest-rank p99 at ceil(0.99 × N) using unrounded durations. Never average window percentiles. Check success counts, video of speedometer/minimap, pause, messages, restart, night headlights, shadow depth, reflections and alternating front buffers. Flag any visible difference or missed output. A 30.0 FPS average alone fails to certify the run.

| Change to isolate | Existing evidence | Matched before | Matched after | Δ ms |
|---|---|---|---|---|
| Diagnostic overhead | 10 ms sampling, 30 s GPU profiles | pending | pending | pending |
| Resolve route | 6.38 ms copies, 92.4 transfer barriers/frame | pending | pending | pending |
| HUD freshness | 8 late entry gaps, emitted count unknown | pending | pending | pending |
| Late front read protection | 3 cooldown starts | pending | pending | pending |
| Combined 600 s | no qualifying run | pending | pending | pending |

For each row record build/config, workload, frame count, mean, p50/p95/p99, GPU work/idle, copy time, barriers by type, HUD gaps and failed paints. Report elapsed-time reductions as before minus after. Leave unavailable values pending until console data exists.

## Audit corrections (18 December 2026)

Implemented after auditing the first implementation round:

1. **Rejected resolves never publish stale pixels.** Color fallback refusals (MSAA, compressed source/destination, copy-engine rectangle bounds) no longer call `Escribio`, mark `resuelta->escrita`, bump the version, update the shadow minimum, count a copy or read back the old texture; they invalidate the resolved texture instead. Depth refusals invalidate the resolved texture before returning. Direct cube-slice paths are taken only for an uncompressed cubemap with matching format, and `MaterializarCaraCubo2D` refuses compressed, format/coverage-mismatched or oversized copies without leaving the 2D resolved texture marked current.
2. **Texture fingerprint/freshness commit after upload.** `huella_cruda` is committed only after the read and upload complete, so a failed read or full upload ring cannot make the next frame's hash match the stale texture and publish it as fresh.
3. **Bounded, warmup-excluded 600 s p99.** `fh1_dk_corrida.h` keeps unrounded swap intervals from the last 600 s after a 30 s warmup (capped at 65,536 entries) and reports nearest-rank p99 at `ceil(0.99*N)`; the since-boot unbounded counter is gone. Host test: `tools/tests/corrida_test.cpp`.
4. **Lazy front by default.** `fh1_dk_frontal_directo_estricto` defaults to false: reusing, releasing or recycling a directly presented front target drops its direct record and invalidates the resolved texture without an eager full-screen copy (a late sample still starts the 120-frame eager cooldown). Set it true for the strict eager-preserve A/B.

Host checks: `run_frescura_test.sh` OK, `corrida_test` OK; changed Switch objects compile. Console 600 s p99 at 460.8/1600 MHz and per-change A/B rows remain pending. The staged `.local/sd/switch/fh1-nx/fh1nx.toml` keeps `fh1_dk_copias_copyengine = false` and diagnostic profiling off for acceptance runs.

## 2026-12-18 run analysis (DR 85%, reflections 1/8, stock 1020/460.8/1331.2)

17 min session, 101 reports, 97 gameplay windows (≥500 draws), 27,224 frames. Bounded run window: mean 35.03 ms, **p99 53.05 ms** (fail vs 33.5), longest 2092 ms. Frame-weighted: mean 35.70, over-35 ms 30.5%, over-50 2.6%. By draws: 1500-2000 mean 34.05 (GPU 27.97, idle 5.98); 3500+ mean 41.65 (GPU 31.01, idle 10.66, decoder 19.8, recorder 27.5).

**Bottleneck: pipeline latency, not GPU throughput.** GPU busy is only 27.25 ms/frame (scene 15.17, scene-no-depth 4.11, copies 3.15, SMAA 2.62, reflection 1.21) but GPU idle between works is **8.24 ms/frame**, and 27.25 + 8.24 ≈ the 35.7 ms mean. Partial submits were off (`fh1_dk_envio_parcial = 0`, 0.0 in all 101 windows), so the GPU received each frame only after the recorder finished it (~18.6 ms serial stage after ~13.2 ms decoder), then drained early and waited. Supporting measurements: decoder waits with ring empty 20.7 ms/frame, recorder 18.6, game fence-blocked median 5.8 (max 33.2), step gate healthy (lead 2, step_to_swap ~65 ms), CPU total only 253-294% of 4 cores, audio clean (0 requests without data). Contrast 2026-12-16 native-720p/FULL-reflection run: GPU work 34.75 ms saturated the queue (idle ~3.5-5), so the wall was GPU; cutting GPU work (DR 0.85, reflections 1/8) exposed the submit latency instead.

Fix applied: `fh1_dk_envio_parcial` default 0 → **800** (kicks only at pass boundaries, first at 350 draws; rollback = 0 in toml). Expected, to verify on console: GPU idle 8.2 → ~2-3 ms, mean 35.7 → ~29-31 ms in moderate scenes; heavy 3500+ stays GPU-bound (~31 ms busy), so p99 there needs the idle cut too. A/B on the same route: `fh1_dk_envio_parcial = 800` vs `0`; watch `GPU idle between works`, `partial submits`, bounded-run p99.

Secondary findings:
- **DR plunge at race start** (16:27:19): 1.0000 → 0.5000 in one step when the gap-aware budget fell below the fixed-cost floor, recreating targets for a 255 ms frame, then climbing; SMAA DR shaders compiled 192.6 ms. Fix: when no step is predicted to fit, step down at most 2 rungs per decision (predicted-fitting jumps unchanged). Steady DR afterwards was 0.85 in 74/76 samples.
- **Hitches (35, all >100 ms):** periodic synchronous save flushes (27 content flushes in 17 min; clusters 16:27:51-52 and 16:39:34-35 with 1.2-2.1 s frames, 0 textures/shaders involved) and race-start texture streaming. These are ~0.13% of frames; they do not set p99 once steady state is fixed, but they are visible stutters. No fix attempted (game-side synchronous IO).
- **HUD anomalies persist:** 83 lines (32 no-attempt, 32 none-issued) through 16:39:22. Submissions are missing upstream of the freshness fix; still untraced.
- Copies 3.15 ms/frame (38.8/frame, full-res 1280×720 color ×~3) and 50-66 fragment barriers remain secondary GPU costs; copy-engine stays off (previously measured slower).

## 2026-12-18 second run (partial submits 800, DR 85% menu, FXAA set live, reflections 1/8)

29 min, 47,597 gameplay frames. Gameplay mean 35.70 → **34.52 ms**, over-35 ms 30.5% → **14.8%**, bounded p99 53.05 → **49.19 ms**: partial submits work (median 2.0/frame, GPU idle 8.24 → 5.11). But GPU work rose 27.25 → 29.18 (scene-no-depth 4.11 → 6.55; route/config differ: user set FXAA live at 17:23 and cycled frame generation 30x2 for 26 s) and fence-blocked doubled (median 5.77 → 10.82 ms, checks 16.2 → 31.6/frame) with more submitted lists. Steady bands now: 1500-2000 draws mean 33.72 (GPU 29.73 + idle 3.94); 2000-2500 mean 34.39 (30.49 + 3.87); 3500+ mean 40.46 (34.02 + 6.37, recorder 25.4). Remaining excess in mid bands is ~1-2 ms of GPU+idle; heavy bands are GPU-bound again.

Fixes in this build: (a) partial cadence 800 → **500** (hard cap 1600 → 1000 draws: the ~1500-1800-draw scene pass meant the first kick landed at scene end; 500 kicks mid-scene ~4 ms earlier); (b) HUD skip-reason counters at every post-attempt early exit in `Dibujar`; (c) **full-coverage band chains are promoted to swap patterns immediately** (`p.y_ini == 0 && p.y_fin >= origen.alto`, not only `p.n >= 3`): a single- or two-band full-frame resolve never reached three bands, so it was never learned and copied every frame (4.7 full-frame 1280×720 colour copies/frame in the steady bands); pattern cache 4 → 8 slots per lane against thrash; (d) **`fh1_nativo_reintentar_swap_fotogramas = 600`**: `no_intercambiar_mascara` is a one-way heuristic learned per (resolved texture, resolve slot) — a menu/load slot that once needed a restore blocked the non-clearing zero-copy swap for good; the mask is now cleared every 600 frames so the swap is retried (a truly bad slot pays at most one restore copy per retry); (e) full-frame colour resolve census in the per-frame copies line (swapped / read-non-swap / format-scale / mask / no-clear / other) to confirm the blocking cause on the next run. Recorder lag guard (96 batches, hit 108 at load bursts) left unchanged: it bounds guest-memory reuse by the game ahead of the recorder (correctness, SDK `RecordLagGuard`).

Note: final steady config of the 2026-12-18 run was native 1280×720, SMAA, DR **OFF** (from 17:28), refl 1/8, partial 800 — the 30.5 ms GPU busy is native-res work, not a DR artifact. DR was cycled to OFF at 17:28 and ANTI-ALIASING back to SMAA at 17:29.

## 2026-12-18 third run (19:09 log): full-rate reflections, CPU-saturated heavy scenes

Build: NRO staged 18:19 (envio 500, pattern promotion, mask retry 600, HUD skip counters, resolve census). Config: staged `fh1nx.toml` still had `pinyon_shift_fh1_env_map_rate = 1.0`, so **the cube chain ran every frame** (the 17:22 run's 1/8 was a menu choice and is not persisted). Bounded 600 s: mean **37.30 ms (26.8 FPS)**, p50 34.17, p95 50.59, **p99 60.94** (16,086 swap intervals); hitches remain (longest 1211.82 ms). Regression vs the 17:22 run (mean 34.3, p99 49.2): 320 pass 256 draws/frame (vs ~44 at 1/8), smaller pass 55 draws (54 tiny 6-face copy draws ×6 mip chain), GPU 320 0.87 + smaller 1.90 ms, ~108 extra fragment barriers, ~2.5-3 ms extra CPU per frame in decode+record.

The earlier build changes did work in this run: partial submits median ~4/frame, full-frame colour resolves 2.02/frame with 1.99 mask-blocked, 2 restore-cancelled; HUD skip counters all 0 (flicker still unexplained).

**Heavy windows are CPU-saturated at 21-25 FPS, not GPU-bound.** `rex_profile`: CPU total **323-328 % of 400 %** (~3.2 cores). Per-thread: GPU Recorder 59 %, GPU Commands (decoder) 36 %, Guest 8255AE10 ~52 %, Guest 825A6320 ~49 %, plus physics/anim/audio/FMOD workers (~25 % each). Decoder 18.5 ms/frame waits 26.4 ms for the game; recorder 28.5 ms/frame waits 18.6 ms for the decoder; guest host thread blocked ~20.4 ms/frame in 22.9 fence waits × ~0.89 ms (fences written at record time). Per-draw CPU: recorder 7.3-8.1 µs, decoder 4.8-5.5 µs at ~3576 draws/frame (scene ~2073 incl. 608 depth-only, reflection ~529, 320 256, smaller 55). GPU work in CPU-saturated heavy windows only 21.5 ms (idle 13.2); GPU-bound windows (3000-3900 draws) GPU 34-38 ms (scene 19.8, copies 4.7, SMAA 2.5, smaller 1.9, reflection 1.4, 320 0.8, clears 0.37). Locked 30 in these scenes needs cutting ~20-30 % of per-frame CPU work.

Applied: `.local/sd/switch/fh1-nx/fh1nx.toml` `pinyon_shift_fh1_env_map_rate = 0.125` (was 1.0 from template; the 17:22 menu 1/8 is not persisted). Expected on next console run: 320 pass back to ~44 draws/frame, smaller ~0.24 ms, copies ~30/frame, ~2.5-3 ms GPU + ~3 ms CPU saved; bounded mean ~34.3 ms (as 17:22), heavy scenes still ~24-28 FPS and CPU-saturated. Further heavy-scene tradeoffs (DR re-enable, lower area cull, resolution/density cuts) pending user decision.

## 2026-12-19 critical-path audit & ranked lossless plan (1020 / 460.8 / 1331.2 MHz)

Target: locked 30 FPS (`p99 <= 33.5 ms` over a continuous 600 s drive on `<heavy route>`) at handheld CPU 1020 / GPU 460.8 / mem 1331.2 MHz, preserving native 1280x720, SMAA, and current draw distances with zero visual regressions.

### Critical-path breakdown (`logs/logs/fh1nx_001.log` + `rex_profile.log`, 64 gameplay windows)

- **Bounded 600 s window (15,959 swaps):** mean **37.60 ms (26.6 FPS)**, p50 34.40 ms, p95 51.54 ms, **p99 62.27 ms**, longest 1211.82 ms.
- **Frame-weighted gameplay mean:** 37.61 ms elapsed = **31.99 ms GPU work** (`scene` 14.94, `scene without depth` 6.24, `copies` 4.52, `SMAA` 2.51, `smaller` 1.65, `reflection` 1.16, `320` 0.62, `clears` 0.34) + **5.40 ms GPU idle**.
- **Worst heavy 10 s window (19:09:08, 3,452–3,576 draws/frame, 21.0 FPS, mean 47.58 ms, p99 74.82 ms):**
  - **Dual bottleneck:** GPU work is **34.50 ms** (already 1.0 ms over 33.5 ms) AND GPU idle between works is **13.16 ms** (34.50 + 13.16 = 47.66 ms ≈ 47.58 ms frame time).
  - **CPU saturation (323–328% of 400%):** `GPU Recorder` 59% (28.5 ms/frame, waiting 18.6 ms for decoder), `GPU Commands` decoder 36% (18.5 ms/frame, waiting 26.4 ms for game), `Guest 8255AE10` 52%, `Guest 825A6320` 49%.
  - **Recorder per-draw breakdown (6.37 µs/draw × 3,452 = 22.0 ms; 70-window mean 8.02 µs/draw):** `state` 1.81 µs (mean 2.18, ~6.25 ms/frame), `textures` 1.43 µs (mean 2.32, ~4.94–8.0 ms/frame; only 16–17% reuse previous draw's textures), `constants+draw` 1.25 µs (mean 1.35, ~4.32 ms/frame), `vertices` 0.91 µs (mean 1.07, ~3.14 ms/frame), `setup` 0.86 µs (mean 1.00, ~2.97 ms/frame), `indices` 0.10 µs.
  - **Decoder/ring overhead:** `later-tile time` **2.88–3.97 ms/frame** on the ring thread (10 indirect buffers, 262,164 dwords).
  - **Resolves & barriers:** **88.6 copy draws/frame** (7.16 Mpx), **172.9 fragment barriers/frame** (only 3.9 avoided), 7.9 full barriers, 49.4 tiled-cache passes; **2.01 full-frame colour resolves/frame** with **1.99 mask-blocked** (`no_intercambiar_mascara`), plus 54 tiny 6-face cubemap slice copies/frame at `env_map_rate = 1.0`.

### Ranked lossless implementation order (by estimated critical-path ms saved)

1. **P0 — Fix staged `fh1_dk_cubo_copyengine` regression & telemetry (`src/renderer/fh1_dk_destinos.cpp`) [Prevents +2–4 ms GPU stall regression]:**
   - Staged `fh1_dk_cubo_copyengine = true` routes single-slice `CopiarCarasCubo3D(..., n_caras=1)` calls from `Resolver` (`caras_cubo_directo_`, line 3570) through `AntesDeTransferir()` (`DkBarrier_Full`) -> `dkCmdBufCopyImage` -> next `AntesDe3D()` (`DkBarrier_Full`), causing up to **108 `DkBarrier_Full` stalls/frame** at full env-map rate and omitting `copias_motor_` / `MarcarTransferencia` counters.
   - Fix: default `fh1_dk_cubo_copyengine = false`, restrict `por_motor` to batched multi-slice calls (`n_caras >= 4`) when opted in, and record `copias_motor_` and `MarcarTransferencia` when active. Keep `fh1_dk_copias_copyengine = false`.
2. **P1 — Build & activate unstaged `uam` patches 16–19 (`thirdparty/uam/`) and rebuild `shadercache_dksh.bin` [Est. -1.5 to -2.5 ms GPU work]:**
   - Working tree already contains patches 16–19 from `pgr3-nx`/`renut-ultimate` (`GlobalOffsetFold::stripConstant`, `ConversionFold`, `dFdy`, `PostRASchedule` list scheduler, `TEXS.F16`/`TLDS.F16`). PGR3 measured -3.6% to -4.0% on heavy pixel shaders from `PostRASchedule` alone, plus 20–30% VS instruction reduction.
   - Verify `uam_tool` builds cleanly with `UAM_SCHED_CHECK=1` and rebuild `shadercache_dksh.bin` before console benchmarking.
3. **P2 — Trim CPU Recorder per-draw hot path (`src/renderer/fh1_dk_dibujos.cpp`, `src/renderer/fh1_dk_render.h`) [Est. -2.5 to -4.5 ms recorder CPU / -3 to -5 ms GPU idle on 3,500-draw frames]:**
   - **2a. `cache_texturas_ps_` associativity (2-way or 4-way per PS bucket):** Currently direct-mapped (256 slots indexed solely by `ps` pointer), so consecutive draws with the same PS and different materials thrash the single slot (only 16–17% hit rate). Adding a small 2-way/4-way associative set per bucket (or keying by `(ps, first_fetch_word)`) with strict freshness/generation guards cuts `EnlazarTexturas` calls without changing any texture binding or HUD freshness invariant.
   - **2b. `state` fast-path (`Dibujar` lines 3480–3720):** Avoid rebuilding `DkColorState`/`DkColorWriteState`/`DkBlendState[4]` and `DkDepthStencilState` on every blend/DS register toggle by caching translated structs per raw register tuple (small inline LRU/direct-mapped cache) and ensuring `estado_sucio_pendiente_` clears cleanly at the end of `Dibujar` so `estado_fijo_igual` hits on consecutive matching draws.
   - **2c. Keep staged `kHuecoMax = 2` constant push gap-merging** and verify 64-bit shadow diffing has zero regressions.
4. **P3 — Reduce fragment barriers (172.9/frame, 3.9 avoided) & audit mask-blocked full-frame colour resolves (1.99/frame) (`src/renderer/fh1_dk_destinos.cpp`, `src/renderer/fh1_dk_peligros.h`) [Est. -1.0 to -2.0 ms GPU copies/barriers]:**
   - Audit why `barreras_evitadas_` is only 3.9 vs 172.9 `barreras_fragmentos_` (check `RastreadorPeligros` false positives on cubemap slices and `AntesDe3D` / `Copiar3D` interactions).
   - Add bounded diagnostic reporting (once per 600 frames) for which `(base_resuelta, idx_res_color)` sets `no_intercambiar_mascara`, so we can see whether the 1.99/frame mask-blocked 1280x720 resolves are genuine mid-pass reads or slot-index aliasing across passes.
5. **P4 — Decoder/ring `later-tile` trim (`sdk-fh1nx/src/graphics/command_processor.cpp`, `d3d_list_compiler.cpp`) [Est. -1.5 to -2.5 ms CPU decoder/ring]:**
   - Profile which 10 indirect buffers/frame account for the 2.88–3.97 ms `later-tile time` (262k dwords) and why they bypass `skip3_pure_skippable`.
6. **P5 — Lossless GPU scene shader wins (`renut_early_depth_shaders` Port 751 + `deko3d_glsl_opt.py`) [Est. -1.0 to -2.0 ms GPU scene]:**
   - Port `renut_early_depth_shaders` (Project G.E.C.K. / `renut_nx_ultimate_base` port 751) for opaque world pixel shaders whose only discard is a conditional material alpha constant, and audit `deko3d_glsl_opt.py` against FH1's heaviest scene shaders (`n715`, `n1479`, `n597`, `n764`, `n1194`).

### Wave 1 + P1 console result (`fh1nx_005.log` vs baseline `fh1nx_001.log`, 1020 / 460.8 / 1331.2 MHz, native 720p, SMAA, `env_map_rate = 1.0`)

Build deployed and SHA-256 verified on `--console switch` (`nx-autodev` 0.9.0, Mariko, HOS 22.5.0 / AMS 1.11.2): `fh1nx.nro` (`132f429d…`, Wave 1 P0/P2/P3 + `cache_texturas_ps_` A/B reuse fix) + `shadercache_dksh.bin` (`8c44ece3…`, 13,204/13,204 variants, `uam` patches 16–19, `UAM_SCHED_CHECK=1` 0 wrong).

| Metric | Baseline (`fh1nx_001.log`) | Wave 1 + P1 (`fh1nx_005.log`) | Delta |
|---|---:|---:|---:|
| Bounded 600 s mean | 37.60 ms (26.6 FPS) | **37.15 ms (26.9 FPS)** | −0.45 ms |
| Bounded 600 s p50 | 34.40 ms | **33.37 ms** | −1.03 ms |
| Bounded 600 s p95 | 51.54 ms | **51.03 ms** | −0.51 ms |
| Bounded 600 s p99 | 62.27 ms | **60.70 ms** | −1.57 ms |
| Gameplay mean draws | 2,530 | 2,708 (+7%) | +178 |
| Gameplay mean GPU work | 33.04 ms | **32.89 ms** | −0.15 ms (at +7% draws) |
| Gameplay mean GPU idle | 4.93 ms | 5.73 ms | +0.80 ms |
| `cache_texturas_ps_` reuse | 27.1% (16% heavy) | **47.8% (43–52% heavy)** | +20.7 pp |
| Ring per-draw cost | 6.62 µs (6.37 heavy) | **6.54 µs (5.77–6.12 heavy)** | −0.08 to −0.60 µs |

### Wave 2 root-cause findings (why heavy 4,300–4,900 draw scenes still run 20.6–22.0 FPS)

1. **GPU wall (38.49–40.10 ms alone, 5.0–6.6 ms over 33.5 ms budget):**
   - `scene` **20.20–21.82 ms** (3,387 draws, 1,079 depth-only, 1,125 early-Z), `scene without depth` **5.83 ms** (309 draws), `copies` **4.58 ms** (83.5 copy draws, 6.92 Mpx, 165.6 fragment barriers), `SMAA` **2.76–2.85 ms**, `smaller` **1.89 ms**, `reflection` **1.78 ms**, `320` **1.06 ms**, `clears` **0.38 ms**.
   - **Ruled out (measured against `out/host/uam`):**
     - `renut_nx_ultimate_base` pure-GLSL passes (`negabs`, `selconst`, `dowhile2`, `switchif`, `selarm`) yield only **−0.23% DKSH bytes** on PS (1/40 smaller) and **0.00%** on VS — Mesa NIR + `uam` already folds them.
     - `pass_preshader` (with `1406=1, 1407=1`) yields **+5.95% DKSH bytes** (0/25 smaller on top 30 largest PS).
     - `early_fragment_tests` (`fh1_dk_z_temprana_opacos`) is already active (only 35/2,039 PS have intrinsic `discard;`, only 1 writes `gl_FragDepth`, so Port 751 `renut_early_depth_shaders` does not unlock additional opaque shaders).
   - **Copies & barriers:**
     - `caras_cubo_directo_` already handles the 54 cubemap slices (54 single-slice `CopiarCarasCubo3D` draws instead of 108 copies), but rendering all 54 faces sequentially into the same EDRAM target (`320×720` / `160×720`) forces **108 true RAW+WAR fragment barriers/frame** (of 165.6 total).
     - P3 `mask restore` diagnostic proved only 2 targets ever set `no_intercambiar_mascara`: `1CE2D000` (`1280×720` color, slot 0/1, `mask 0x3`) and `1D295000` (`1024×1024` depth, slot 0, `mask 0x1`) — genuine non-clearing mid-pass reads where 1 copy beats swap + full restore.
2. **CPU wall (`GPU Recorder` 36.0 ms / 80% Core 1 + `GPU Commands` 25.9 ms / 58% Core 0/2 -> 7.08–8.41 ms GPU idle):**
   - `cache_texturas_ps_` doubled reuse (27% → 48%), but `ClaveFetchPs` + `FetchPsIgual` runs on every draw before checking if `ps` and active `fetch_slot_gen_` are unchanged — adding a 1-entry MRU fast-path (`ultimo_tp_ps_`) avoids hashing/comparing 24-byte fetch words on consecutive matching draws.
3. **Diagnostic capture results (`fh1nx_006.log` + `rex_profile.log`, 1020 / 460.8 / 1331.2 MHz, SMAA, DR off):**
   - Heavy 10 s gameplay window (3,290 draws/frame): **GPU active 34.44 ms/frame** (`scene` 15.97, `scene without depth` 6.27, `copies` 4.86, `SMAA` 2.43, `smaller` 1.91, `reflection` 1.69, `320` 0.93, `clears` 0.38) + **GPU idle between works 4.87–5.62 ms** = 40.07 ms (24.9 FPS). Eliminating the 5+ ms CPU-induced GPU idle brings medium-heavy scenes (32.15 ms GPU) under 33.5 ms and cuts heavy-race p99 sharply before the next GPU pass.
   - **Ruled out by diagnostic:**
     - `PS n764` precomputed clamps (`1792B / 28 gprs` unchanged) and `PS n715` direct-bool `mix`/clean `rcp` (`2304B` unchanged, `34 -> 33 gprs`): `out/host/uam` already folds them.
     - Duplicate-looking `29374->29378` (draw 626 & 628, 0.224 ms each) and `134->8517` (draw 1631 & 1633, 0.057/0.061 ms): source targets are genuinely written by draw 627 (`PS n799`) and draw 1632 in between.
     - `C5a: shadow minimum` logs 0 `SHADOWMAP_SAMPLER` hits; `dkCmdBufCopyImage` cannot read compressed depth (`DkImageFlags_HwCompression`).
   - **Ranked Wave 2b lossless targets (to combine with uncommitted Wave 2a `ultimo_tp_ps_` MRU):**
     - **W2b-1 (`GPU Commands` #1 hotspot — `app/src/fh1_dk_graphics.cpp`):** `IdentificarShader` returns at line 1285 on `cache_shaders_contenido_` hits **without promoting `!es_inline` addresses into `ultimos_cargados_` / `cache_cargados_`** (after the 1st sighting populated `contenido_set` and returned at `vistos_shader_`). Result: **36,680,570 / 37,430,789 (98.0%)** shader loads pay `cache_cargados_.Buscar` miss (`69.4` PC) + `ultimos_cargados_.find` miss + full-body `HuellaCrc128Shader` (`67.4` PC) + `cache_shaders_contenido_` (`71.1` PC) instead of O(1) direct-mapped hit + 16-dword sampled compare. Fix: fall through from `cache_shaders_contenido_` hit to `ultimos_cargados_` promotion/version update for `!es_inline`.
     - **W2b-2 (`GPU Commands` #2 hotspot — `sdk-fh1nx/src/graphics/{command_processor.h,command_processor.cpp,d3d_list_compiler.cpp}`):** `D3dListExecute:1978` (`Chunk::kFloatConst -> PacketWriteRegistersHost`) is the #2 LR (`307.8`). Add a dedicated `PacketWriteFloatConstantsHost` fast path for `Chunk::kFloatConst` (handling the common 4-dword vec4 unchanged/changed + `kConstantRunMergeGap` merge and `> 4` fused ARM64 path without redundant side-effect/hook checks or out-of-line `RecordRegisterRun` calls).
     - **W2b-3 (`GPU Recorder` #1 CPU hotspot — `src/renderer/fh1_dk_destinos.cpp`):** `AlmacenGeometria` hashing (`__crc32cd` 109.1 + 35.7, `__crc32d` 41.2, `Plegar` 33.3 = `219.3` PCs) hashes 0.72–0.94 MB/frame with `0 disagreements in total`. Raise default `fh1_dk_geometria_intervalo_max` from `8` to `32` (non-HUD static geometry only; HUD/UI draws remain `exacto = true` every frame and mutated ranges immediately reset to `intervalo = 1, sin_muestra = true`).

### Wave 2a + Wave 2b console A/B (`fh1nx_wave2ab.log` vs `fh1nx_005.log`, 63/63 clocks `1020.0 / 460.8 / 1331.2 MHz`, native 720p, SMAA, DR off, `env_map_rate = 1.0`)

All three Wave 2b mechanisms verified on hardware (0 crashes, 0 geometry disagreements):
- **W2b-1 (`IdentificarShader` promotion fix):** `by their bytes` fell from **96.6%** (`78.26M / 80.99M`) to **7.6%** (`4.19M / 54.88M`); `PS/VS by sample` rose from **3.4%** to **92.4%** (`50.69M / 54.88M`).
- **Wave 2a (`ultimo_tp_ps_` MRU) + W2b-3 (`fh1_dk_geometria_intervalo_max = 32`):** Ring per-draw cost dropped **6.47 → 5.57 µs** (−14%: textures `1.54 → 1.22 µs`, vertices `0.85 → 0.62 µs`); geometry hashed dropped **1.12 → 0.66 MB/frame** (−41%) in `3500–4500`-draw scenes with `0 disagreements`.
- **Bounded 600 s window** (Wave 2a+2b route was +27% heavier on average — 3,549 vs 2,793 draws/frame): `p95` **51.03 → 49.92 ms** (−1.11 ms), `p99` **60.70 → 59.07 ms** (−1.63 ms), longest **2351.27 → 2060.34 ms**.

| Draw bucket | Wave 1+P1 mean (FPS) | Wave 2a+2b mean (FPS) | Δ mean | Wave 1+P1 p99 | Wave 2a+2b p99 | Δ p99 | GPU idle (before → after) | Rec CPU (before → after) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 1500–2500 (`n=51` vs `1`) | 36.07 ms (27.7) | **33.33 ms (30.0)** | **−2.74 ms** | 65.73 ms | **33.50 ms** | −32.23 ms | 3.85 → **2.67 ms** | 13.54 → **9.99 ms** |
| 2500–3500 (`n=21` vs `24`) | 39.80 ms (25.1) | **37.38 ms (26.8)** | **−2.42 ms** | 60.14 ms | **55.87 ms** | **−4.27 ms** | 5.81 → **2.75 ms** | 18.57 → **17.88 ms** |
| 3500–4500 (`n=26` vs `22`) | 44.67 ms (22.4) | **40.40 ms (24.8)** | **−4.27 ms** | 65.44 ms | **59.46 ms** | **−5.98 ms** | 8.29 → **4.10 ms** | 24.55 → **21.56 ms** |
| 4500+ (`n=3` vs `3`) | 45.57 ms (21.9) | **42.93 ms (23.3)** | **−2.64 ms** | 65.48 ms | **60.66 ms** | **−4.82 ms** | 7.20 → **4.51 ms** | 26.95 → **25.57 ms** |

**Remaining wall in ≥ 3,500-draw scenes (`n=25`, avg 3,928 draws, 40.70 ms mean / 59.61 ms p99):**
- **GPU active: 36.54 ms** (3.04 ms over the 33.5 ms budget): `scene` **18.28**, `scene without depth` **6.01**, `copies` **4.67**, `SMAA` **2.65**, `smaller` **1.87**, `reflection` **1.73**, `320` **0.96**, `clears` **0.38**.
- **GPU idle between works: 4.15 ms** (down ~50% from 8.29 ms, still ~4 ms of CPU/pipeline latency left on heavy frames).

### Wave 3 lossless candidates (ranked by estimated ms saved & effort)

Ruled out in Wave 3 pre-audit:
- `renut_nx_ultimate_base` Port 44/51 (`plain_fetches` / `fetch_conversion_spec`): verified against `ps_2F8EB954DA5B553C_spec.glsl` (`PS n715`) — FH1's `reblue-XenosRecomp` GLSL emits direct `texture(dk_tex_bN, ...)` calls with no runtime per-fetch sign/gamma/exponent conversion branches.

Ranked lossless Wave 3 targets (all 100% visual-baseline preserving: native 720p, SMAA, DR off, `env_map_rate = 1.0`):

1. **W3-0 — Zero-code-change TOML A/Bs on Switch (`fh1_dk_tiled_cache`, `fh1_dk_tiled_cache_sombras`, `fh1_dk_envio_parcial_primero`) [Est. −0.5 to −2.0 ms]:**
   - `fh1_dk_tiled_cache = true` currently activates and flushes **44.9 tiled-cache passes/frame** (`ActivarTiledCacheSiToca` in `src/renderer/fh1_dk_destinos.cpp:1513`), including 1–8 draw fullscreen/post-process passes with depth bound (e.g. frame 11731 passes 18, 20, 21, 92, 97) that pay `DkTiledCacheOp_Enable` + `DkTiledCacheOp_Flush` with minimal tile reuse.
   - `fh1_dk_envio_parcial_primero = 350` holds the first GPU submit of each frame until 350 draws are recorded (~2+ ms into the frame), contributing directly to the `4.15 ms` GPU idle bubble.
   - Test `fh1_dk_tiled_cache = false` vs `true` and `fh1_dk_envio_parcial_primero = 120` vs `350` on the Switch first to establish hard baselines before writing code.
2. **W3-1 — Defer Maxwell tiled cache to multi-draw passes (`fh1_dk_tiled_cache_min_dibujos`) (`src/renderer/fh1_dk_destinos.cpp`, `src/renderer/fh1_dk_dibujos.cpp`) [Est. −0.5 to −1.5 ms GPU if tiled cache helps large passes]:**
   - If the W3-0 A/B shows tiled caching helps large passes (`scene` 379–754 draws, `shadows` 199–330 draws), defer `ActivarTiledCache()` until `dibujos_en_pase_ >= fh1_dk_tiled_cache_min_dibujos` (e.g., 8) so 1–7 draw passes with depth bound avoid binning + `DkTiledCacheOp_Flush` overhead.
3. **W3-2 — SMAA 1:1 no-copy Pass 1 + 8-bit gamma ramp LUT (`src/renderer/fh1_dk_smaa.cpp`, `src/renderer/fh1_dk_destinos.cpp`) [Est. −0.5 to −1.0 ms GPU SMAA]:**
   - Frame 11731 SMAA breakdown: Pass 1 (`edges and colour copy`) **1.50 ms**, Pass 2 (`weights`) **0.52 ms**, Pass 3 (`blend`) **0.32 ms** (heavy-window total **2.65 ms**).
   - At native 1:1 720p with gamma ramp active, Pass 1 (`SMAA_COPIA 1, SMAA_RAMPA 1`) writes MRT `smaa_bordes_` (RG8) + `salida_final` (uncompressed swapchain RGBA8) + `smaa_profundidad_` (Z16) and runs 3× `texelFetch(rampa_tabla_)` per pixel (2.76M fetches), and Pass 3 then overwrites edge+neighbour pixels (~35–45% of screen) and runs the gamma ramp a second time.
   - Add a CVar-gated `SMAA_COPIA 0` 1:1 path (`fh1_smaa_copia_en_bordes`, mirroring `usar_fusion_dr`: Pass 1 writes only `smaa_bordes_` RG8 + Z16 mask; Pass 2 stays Z16-masked; Pass 3 runs unmasked with `dot(a, 1) < 1e-5` early-out and writes `salida_final` + ramp once), and change `rampa_tabla_` (`fh1_dk_destinos.cpp:5959`) from `DkImageFormat_RGBA16_Float` to `DkImageFormat_RGBA8_Unorm` for 8-bit swapchain output (half the L1 texture footprint, `renut_nx_ultimate_base` Port `k10`).
4. **W3-3 — Recorder CPU `state` trim: narrow `BorrarFilas` invalidation (`src/renderer/fh1_dk_dibujos.cpp:1333`) + skip `DkFace_FrontAndBack` culled draws [Est. −0.5 to −1.2 ms recorder CPU / GPU idle]:**
   - `EmpezarPase` currently sets `g_.valido = false; g_.vtx_mascara = 0;` whenever a pass has a pending clear (`BorrarFilas`), even though `BorrarFilas` only modifies the scissor rect. Replacing this with scissor-only invalidation avoids re-emitting shaders, rasterizer, blend, depth-stencil, viewports, vertex attribs/buffers, and PS/VS textures on the first draw of every cleared pass.
   - Add Port 82 (`sasrt_gpu_skip_cull_both`) early skip for non-rectangle, non-occlusion draws with `modo_sc & 3 == 3` (`DkFace_FrontAndBack`).
5. **W3-4 — Cubemap 54-slice resolve barrier/copy reduction (`src/renderer/fh1_dk_destinos.cpp`) [Est. −0.8 to −1.5 ms GPU copies/barriers]:**
   - At `env_map_rate = 1.0`, the 54 cubemap face/mip draws reuse a single EDRAM scratch target (`320×720` / `160×720`), forcing 54 `CopiarCarasCubo3D` draws and ~108 RAW+WAR fragment barriers per frame (out of 83.1 copies / 165.0 barriers total).
   - Investigate either direct-to-cubemap-slice rendering (when no EDRAM aliasing occurs) or 2-buffer ping-ponging of the cubemap scratch target to eliminate WAR barriers between consecutive face draws and copies.

---

## Wave D+R — Decoder & Recorder 5×–10× Structural Acceleration Plan (2026-12-20)

### Heavy-Race Baseline (`logs/logs/fh1nx_002.log`, `1020 / 460.8 / 1331.2 MHz`, 4,801 draws/frame, 24.9 FPS)
- **Decoder (`GPU Commands`):** **25.7 ms CPU/frame** (longest 36.6 ms).
  - `DL-2.1` already intercepts **99.90%** of nested lists (`912,776 / 913,668` runs in 600 swaps = 1,521 runs/frame, 3,027 issued draws/frame, only 504 compiles in 600 swaps), yet Decoder still pays:
    1. Multi-call static list phase-hash wipe bug (`d3d_list_compiler.cpp:916-977`) forcing full-buffer CRC32C every call when a static list runs ≥2×/frame at `skip_mode == 0`, plus global `mem_write_epoch_` forcing 30.4M `skip3` check-word scans.
    2. `Chunk::kFloatConst` (`0x4000..0x47FF`) split out of `kWords`, fragmenting zero-copy `kRecordRef` into `<16`-word `memcpy`s and running decoder-side `PacketWriteFloatConstantsHost` diff+copy.
    3. `packed_end_regs` scattering hundreds of shadow register writes per list even though the decoder only reads ~5 registers (`0x2000`, `0x2080`, `0x2208`, `RB_SAMPLE_COUNT_ADDR`, `< 0x2000`).
    4. `Chunk::kShaderGuest` (`IM_LOAD`) breaking `kWords` and re-identifying guest microcode every run.
    5. ~1,970 non-packed Depth-1 draws/frame falling out of `linear_unified_eligible` (`command_processor.cpp:4654-4665`) into `RingBuffer` sync + `ExecutePacketType3_DRAW_INDX`, plus no-op `RecordCall` closures at every `ExecutePrimaryBuffer` end.
- **Recorder (`GPU Recorder` / `RenderDk`):** **36.3 ms CPU/frame** (longest 41.9 ms):
  - **28.1 ms inside `RenderDk::Dibujar`** (`4,681 draws × 6.02 µs/draw`): `setup 0.86`, `textures 1.33`, `state 1.70`, `vertices 0.90`, `indices 0.08`, `constants+draw 1.13 µs/draw`.
  - **~8.2 ms outside `Dibujar`:** `ExecuteRecordWordSlice` / `ExecuteRecordRegisterRun` / `ExecuteDrawRecord` (4,801 atomic RMWs `skip_shaders_changed.exchange(false)` + `REXCVAR_GET` per draw), ~165 `OlvidarEstado()` calls/frame across 78.6 copies + 85.9 clears, 5.4 partial submits (`kTrozoComandos = 64 KiB`), plus ~1.2–1.5 ms irreducible libnx/nvhost kernel floor (`kickoff`, `window queue`, `dequeue`).
- **Explicitly Rejected (Prior Regression):** Do **NOT** re-introduce whole-list `dkCmdBufBeginCaptureCmds` + `bloques_fijos_` (`fh1_dk_listas_gpu`, regressed 19–24 → 9–13 FPS in `docs/structural-opt-veinte49.md` due to 4.5 KB context hashing + GPU regression from fixed UBOs). Use zero-overhead `kRecordRef`-keyed CPU `CompiledChunk` bundles instead.

### Milestone 0 — Switch-Calibrated Linux Benchmark + Semantic Digest Verifier
- Build `tools/bench/gpu_pipeline_bench` linking the **real** `sdk-fh1nx` `CommandProcessor`/`D3dListCompiler` + **real** `Deko3dCommandProcessor` + **real** `RenderDk` against real `/opt/devkitpro/libnx/include/deko3d.h` + `mock_deko3d.cpp` (real `DkMemBlock` RAM, realistic Maxwell method word counts & `cbAddMem` chunking, canonical per-frame semantic digest verifier).
- **Workload A:** 12 consecutive real gameplay captures (`anillo1_frame_1558..1569.fh1frame` + `fh1_shaders.nfsspv`).
- **Workload B:** Heavy-race 4,801-draw 3-tile + DL-2.1 hierarchical PM4 stream calibrated to `fh1nx_002.log`.
- Reports: raw Linux wall time (core-pinned), `--cold-llc` (8 MiB L3-flush mode exposing Cortex-A57 2 MiB L2/DRAM costs), per-stage `Dibujar` µs/draw, architecture-invariant counters (dkCmdBuf calls, cmdbuf KB, guest MB hashed, words copied vs ref'd, shadow reg writes, atomic RMWs, `OlvidarEstado` calls), and A57-calibrated projected Switch ms/frame.

### Milestone 1 — Decoder Structural Overhaul (Target: `25.7 ms → ~3–5 ms`, 5×–8×)
- **D1:** Fix `!once_per_swap` phase-hash wipe (`d3d_list_compiler.cpp:916-977`); add page-bucket `mem_write_page_epochs_[64]` + same-swap 2-word fast clean for proven-immutable static lists (`dirty==0 && changes==0 && stable_runs>=16`); set `last_clean_swap` on compile & `skip3`.
- **D2:** Pack `Chunk::kFloatConst` directly into `kWords` (collapsing lists into single zero-copy `kRecordRef`s with coarse float-shadow dirty tracking).
- **D3:** Eliminate non-decoder `packed_end_regs` scatter writes (keep only the ~5 decoder-read regs + coarse 64-reg shadow-dirty bitmap for uncompiled elision).
- **D4:** Cache proven-immutable `Chunk::kShaderGuest` (`IM_LOAD`) into `kRecordLoadShader(kIdentifiedLoad)` inside `kWords`, guarded by `mem_write_page_epochs_`.
- **D5:** Inline non-skipped `PM4_DRAW_INDX`/`PM4_DRAW_INDX_2` in `linear_unified_eligible`; skip no-op `ExecutePrimaryBuffer` `RecordCall` via `NeedsPrimaryBufferEndCall()`; decouple `0x21F9`/`0x5000..0x5002` dead-reg stripping from `decode_time_callbacks()`.

### Milestone 2 — Recorder Per-Draw & Non-List Structural Cleanup (Target: `36.3 ms → ~14–18 ms`, 2×–2.5×)
- **R1:** Collapse `ExecuteDrawRecord` per-draw `REXCVAR_GET` + `skip_shaders_changed.exchange(false)` + `skip_ranges` into one `debug_draw_hooks_active_` bool; relax `RecordThreadMain` `seq_cst` barrier.
- **R2:** Fix `estado_fijo_igual` broken on all shadow draws (`&& !con_sesgo`); fix `SharedConstants` `vmin` churn (4-bit `compartidas_rangos_sucios_` + `info_vs.lee_base_vertex`); tighten `ultimo_dps_rapido_valido_`; pre-cache masked `DkVtxAttribState` per `(EntradaVerticesDk*, vs_inputs)`.
- **R3:** Split `OlvidarEstado()` into `OlvidarTrasBorrado()` and `OlvidarTrasCopia3D()`; batch `dkCmdBufBindVtxBuffers` within existing 256 B `kHolguraComandos` slack; raise `kTrozoComandos` `64 KiB → 256 KiB`.
- **R4:** Compact `EntradaTexturasPs` (240 KiB → ~128 KiB, 4× more ways); avoid global `generacion_texturas_` bump on idle eviction; enable guarded texture hash sampling (`fh1_nativo_huellas_muestreo = 16`); raise immutable `fh1_dk_geometria_intervalo_max` to `64`.
- **R5:** Eliminate float-constant double-copy (`ExecuteRecordRegisterRun` → `register_file_->values` → `EmpujarSucias`) via single-pass dirty-block diff/copy.

### Milestone 3 — Recorder `CompiledChunk` (`kRecordRef`) Fast-Path Replay (Target: `14–18 ms → ~4.5–7.5 ms`, 5×–8× total / 10×+ on DL-2.1 draws)
- **R6 (`fh1_dk_compiled_chunks`, default `true`):** Key pre-resolved `CompiledChunk` bundles by immutable `kRecordRef` `(addr, word_count)` + `(tiling_override, pass_claves, pase_escala_, msaa, generacion_shaders_)`. Each `CompiledDraw` holds pre-resolved shaders, masked vertex attribs, fixed state, `DkResHandle` textures, persistent `AlmacenGeometria::Entrada*` pointers, and compact constant deltas; replay does O(1) validity + single chunk `AntesDe3D` hazard check + tight draw emit + compact `end_regs`/`end_g_` exit sync, with clean fallback for dynamic ring vertices, HUD `exigir_frescas_`, occlusion queries, sky, headlights, pass changes, or compiling shaders.
- **R7 (Stretch, CVar-gated):** Pre-encode stateless Maxwell state-diff words via `dkCmdBufReplayCmds` (matching `gtav-nx`/`renut` `plume_deko3d_commands.cpp`, never using `bloques_fijos_`) if Milestone 3 still leaves >2 ms in `dkCmdBufBind*` calls.

### Non-Negotiable Quality & Verification Gates
- Every milestone gated behind CVars for instant rollback/A-B on console.
- **0 semantic digest diffs** across all 12 consecutive `.fh1frame` captures (Workload A) and Workload B before moving to the next milestone, plus `gpu_d3d_list_compile=1` verify and `run_packed_record_stream_test.sh`.
- Full audit + Switch AArch64 NRO build after each milestone, followed by on-console matched `1020 / 460.8 / 1331.2 MHz` native 720p + SMAA verification.
