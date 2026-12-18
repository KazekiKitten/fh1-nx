# vinte69 (Dec 16, 2026): fh1nx_001.log critical path — lead 3, DR off for native 720p, diagnostic off

Baseline build: vinte68 staged NRO (`dc3bffd3b35c338a435ec2ddeec49159a7729c6ffe9d93d4bdd9c16ccb5b7499`,
99,341,937 B). Hardware log: `logs/logs/fh1nx_001.log` (Switch handheld, CPU 1020 / GPU 460.8 / RAM 1600,
native 1280x720, SMAA, FULL env-map rate, DR manually off from 15:29:14 onward; thus the judged
15:30-15:35 heavy run is native 720p). Visual rules: native 720p, SMAA, current draw distances — no
resolution/DR lowering, no draw-distance cuts, no env-rate throttling.

## Critical path (measured, not modeled)

At 15:31:31 (heavy route, native 720p, `lead=2`):

| item | measured |
|---|---|
| frame | **40.9 ms / 24.4 fps**, p99 53.0, p50 40.5, 86.9 % frames > 35 ms |
| simulation step gate | `lead 2`, step_to_swap 81.7 ms, period 40.9 ms, held 8222.8 ms |
| decoder CPU | 21.2 ms/frame (longest 33.5) |
| recorder CPU | 23.2 ms/frame (longest 33.0) |
| GPU work | **35.86 ms/frame** (245 works) + 5.08 ms GPU idle between works = 40.94 ms |
| GPU breakdown | scene 18.54, scene-no-depth 6.57, copies 4.05, SMAA 2.51, smaller 1.96, reflection 1.28, 320 0.60, clears 0.34 |
| draws | 4119/frame (2986 scene incl. 974 depth-only, 346 no-depth, 497 reflection) |
| later-tile decode | 4.25 ms/frame in 14 buffers (388,675 dwords) |
| decoder packet timing (1 s sample) | type-0 registers 4.46 ms (24,523 pkts), other type-3 0.84, bins 0.46, draws 0.45, type-1/2 0.43, constants 0.38, shaders 0.28; 7.3 ms timed of 21.2 |

At 15:35:51 (lighter straight at the 30 fps cap, 2237 draws/frame):

| item | measured |
|---|---|
| frame | 33.3 ms / 30.0 fps, p99 33.5, 1 frame > 35 ms |
| GPU work | **30.35 ms** + 2.96 ms idle = 33.31 |
| GPU breakdown | scene 15.38, no-depth 6.33, **copies 5.41**, SMAA 2.57, clears 0.25, reflection 0.33 |
| copies | 24.7 on 3D engine; copies by shape: **color 1280x720 from 1280x720 x4.8**, depth 1280x720 x1.0, depth 1024x1024 x1.0, depth 520x520 x2.0 |
| barriers / tiled passes | 49.8 fragment barriers, 29.2 tiled-cache passes |

Two walls, in order:
1. **CPU pipeline latency / step-gate starvation.** `period = (step+swap latency)/lead`; at lead 2 the
   ~89 ms serial CPU work yields 40.9 ms period. Lead 3 drops the modeled CPU period to ~27-30 ms
   (89/3), i.e. it lets the pipeline overlap 3-deep.
2. **GPU work is then the wall.** Even the light 2237-draw segment already has 30.35 ms GPU work, and
   heavy 15:31 has 35.86 ms. A locked 30 at native 720p needs GPU work under ~31-32 ms including the
   present/gap margin, so heavy needs a **~4-5 ms identity-preserving GPU cut**. Config alone cannot
   create that; the current log has `fh1_dk_perfil_gpu_s = 0`, so per-pass/per-copy pricing must come
   from a short diagnostic GPU-profile run on this build (the only GPU profile log available is the
   old 2026-11-23 veinte41 build: DR 0.85, different shader hashes).

## Ranked fixes and before/after

| # | change | measured before | after / modeled | status |
|---|---|---|---|---|
| 1 | staged toml: `pinyon_shift_step_backpressure_lead = 3` (was 2) | step period 40.9 ms, held 8222.8 ms at 15:31:31; 24.4 fps heavy | **Measured 2026-12-16 19:37-19:41: no gain** — heavy 24.9-27.4 fps (median 26.25), frame 36.4-40.2 ms (median 38.15), p99 50.2-55.3 (median 53.8), GPU work 33.8-35.8 (median 34.75); `step_to_swap` rose 81.7 -> ~110-120 ms = 3 × period, proving GPU swap wall. Reverted to lead 2 (same fps, less input latency). |
| 2 | staged toml: remove `fh1_dk_medir_decodificador = true` | 1 s sample every 10 s disabled the linear IB fast path; decoder timing 7.3 ms sample and inflated decoder windows (p99 53.0, longest decoder 33.5) | **Measured 2026-12-16: diagnostic absent** from new log; heavy decoder median 17.75 ms (was 21.2), recorder 20.75 ms (was 23.2), decoder longest ~27 ms (was 33.5) — but GPU wall kept frame unchanged. Keep removed. |
| 3 | staged toml: `fh1_dk_dr = false` (was true) | DR auto-scaled 1.000→0.9375→0.9000 at 15:25-15:29 (resolution lowering); user turned it off at 15:29:14 and the judged heavy run was native 720p | guarantees native 1280x720 on next launch (matches visual requirement); no fps claim (removes the low-res crutch, makes A/B honest) | toml edited, tests pass |

No visual levelers were enabled: SMAA stays on, draw distances untouched, env-map rate stays 1.0,
color/depth compression stays on, all audio lines and `fh1_audio_mezcla_hz = 48000` untouched.

## What was NOT changed and why

- `pinyon_shift_d3d_slice` stays 0: docs/progress.md records visual breakage from slice descriptions
  built from device shadows; only `d3d_draw = 2 / scope = 1` stays (289-340 draws/frame from
  descriptions, 900-1700 PM4 packets skipped/frame in the log).
- `fh1_saltar_buffers_mosaico` stays false: replaced by D3dListCompiler O(1) `skip3_pure_skippable`
  (log: 424 skip3-fast runs/frame, 0 guard fallbacks, 0 bails). Old capture cache refused most buffers.
- `fh1_dk_copias_sin_barrera`, `barreras_por_imagen`, compression, tiled cache, geometry store,
  texture sampling, skip3/tape are already on and working (0 hazard overflows, 0 repeats skipped,
  972 MB/frame geometry not copied, 24-29 % texture reuse). No new code micro-edit was made without
  hardware validation; CPU decoder/recorder are already at 4.46 ms type-0 + 8.4 ms Dibujar stage
  breakdown and inspect clean.
- Ports 755-773 from `renut_nx_ultimate_base` are game-code/LLVM codegen batches requiring regenerating
  ~341 MB generated code; port 768/769 need fresh codegen, not a quick config/NRO change. Considered
  too large/risky for this bundle.

## Next GPU step (needed for locked 30)

Run one short diagnostic with `.local/old-builds/fh1nx.toml.perfil-gpu` (`fh1_dk_perfil_gpu_s = 5`,
otherwise identical to the staged toml; profiling adds repeat-test draws/copies so do NOT judge p99 from
it): drive the heavy route ~10-15 s at native 720p and capture the log. That gives per-pass and
per-draw/copy GPU ms for the current build. Prime suspects from measured category costs:
- full-res `color 1280x720 from 1280x720` copies x3-4.8/frame + depth 1280x720 x1 (copies 4.05-5.41 ms);
  need to identify which guest resolves cannot use the existing zero-copy swap and why;
- scene 15.38-18.54 ms (2986 draws, 974 depth-only, 657 early-Z);
- scene-no-depth 6.33-6.57 ms (346 draws);
- SMAA 2.51-2.57 ms (3 passes);
- 49.8-166 fragment barriers / 29-50 tiled-cache passes.

Hardware protocol for this bundle:
1. Copy `.local/sd/switch/fh1-nx/fh1nx.toml` (staged) and the unchanged staged `fh1nx.nro`
   (`dc3bffd3...`) to the console; back up the console's current toml first.
2. Heavy route >= 2 min at native 720p (DR now off in toml), FULL env rate, normal `log_level=info`.
   Success check: command-threads frame down from 40.9 ms toward ~33-36 ms, p99 down from 53 ms;
   if fps improves but plateaus around 27-29, GPU work 35.86 ms is confirmed as the next wall.
3. Optional: swap to `fh1nx.toml.perfil-gpu` for one 10-15 s heavy run to price GPU passes, then back.
4. Rollback: restore `.local/old-builds/fh1nx.toml.bak-veinte69` (lead 2, DR true, diagnostic true);
   NRO unchanged at `.local/old-builds/fh1nx-veinte69prev.nro`.

## Checks run

- `bash tools/tests/run_host_config_fh1nx_test.sh` — passed (host_config fh1nx: all passed).
- `bash tools/tests/run_dr_test.sh` — passed (dr_test: all passed).
- `bash tools/tests/run_peligros_test.sh` — passed (peligros_test: OK).
- No C++ TU changed, so no syntax_check / LTO rebuild was required; staged NRO remains
  `dc3bffd3b35c338a435ec2ddeec49159a7729c6ffe9d93d4bdd9c16ccb5b7499` (99,341,937 B).
- No hardware measurement is possible in this environment; all "after" numbers above are modeled from
  measured log values and must be confirmed on the console.

## Hardware retest (measured, 2026-12-16 19:37-19:41)

New console log: `/home/kaze/Port/logs/logs/fh1nx_001.log`. Session is 1280x720 native, SMAA, FULL env
rate (`pinyon_shift_fh1_env_map_rate=1.000000`), `fh1_dk_perfil_gpu_s=0`, audio 48000 Hz intact.
Lead 3 and diagnostic-off and DR-off toml active (`lead":"3"` in every step-gate event; no decoder
timing/diagnostic lines). GPU profile breakdown was present in the normal log (per frame: GPU ...).

### Heavy route (12 samples, 19:38:51-19:40:41, 3230-4120 draws/frame)

| metric | baseline 15:30-15:35 | new run median (min-max) | delta |
|---|---|---|---|
| frame | 37.5 ms median; worst 40.15 at >3800 draws | **38.15 ms** (36.4-40.2); 40.1 at 4120 draws | flat / within noise |
| fps | 26.7 median; 24.9 worst | **26.25** (24.9-27.4) | flat |
| p99 | 52.4 median; 54.4 worst | **53.8** (50.2-55.3) | flat |
| GPU work | 34.4 median; 35.86 at 15:31:31 | **34.75** (33.79-35.84) | flat |
| scene | 18.54 | **17.73** (17.21-18.66) | ~-0.8 ms |
| scene no-depth | 6.57 | **6.26** (5.93-6.65) | ~-0.3 ms |
| copies | 4.05 | **4.02** (3.93-4.11) | flat |
| SMAA | 2.51 | **2.52** (2.49-2.60) | flat |
| GPU idle between works | 5.08 | **3.53** (2.21-5.00) | ~-1.5 ms |
| decoder CPU | 21.2 ms (longest 33.5) | **17.75** (16.2-20.7; longest ~27) | ~-3.4 ms |
| recorder CPU | 23.2 ms (longest 33.0) | **20.75** (19.0-23.7; longest ~31) | ~-2.4 ms |
| step gate | lead 2, step_to_swap 81.7, period 40.9 | lead 3, **step_to_swap ~110-120, period ~36-40** | no throughput gain |

Representative sample 19:40:11 (3708 draws): 38.8 ms / 25.8 fps, p99 54.6, GPU 34.72; scene 17.55,
no-depth 6.65, copies 4.09, SMAA 2.49, idle 4.07; step gate `lead 3`, step_to_swap 116.0, period 38.4.
Representative worst sample 19:38:51 (4120 draws): 40.1 ms / 24.9 fps, p99 53.8, GPU 35.84; scene
18.66, no-depth 6.50, copies 4.04, SMAA 2.50, idle 4.20; step_to_swap 120.9, period 40.2.

Light segment at the 30 fps cap: 19:41:01 and 19:41:11 are **33.3 ms / 30.0 fps, p99 33.5**, GPU work
29.63-29.86 ms (scene ~15-15.5, no-depth ~6.1-6.2, copies 5.05-5.26, SMAA 2.56-2.58, idle ~3.5-3.7),
2079-2273 draws. So the cap is reachable as soon as GPU work drops under ~30 ms + gap.

### Findings

1. **Lead 3 did not help.** With the GPU swap as wall, `step_to_swap` simply scaled from 2×period to
   3×period (81.7 -> ~110-120 ms) and period stayed equal to the GPU frame time (36.4-40.2 ms). Fps and
   p99 are flat vs baseline. It only adds one simulation step of input latency, so the staged toml was
   reverted to `pinyon_shift_step_backpressure_lead = 2` (comment records the measurement).
2. **Diagnostic removal is safe and lowers CPU slightly** (decoder ~-3.4 ms, recorder ~-2.4 ms, shorter
   worst decoder window), but does not move the frame because the bottleneck is GPU work (34-35 ms).
3. **Critical path is now confirmed as GPU work** in the heavy route: at 19:38:51 GPU work 35.84 ms +
   idle 4.20 = 40.04 ms vs frame 40.1 ms. To reach locked 30 on heavy, need ~4-6 ms GPU reduction:
   scene ~17.7 (was ~18.5), no-depth ~6.3, copies ~4.0, SMAA ~2.5, smaller ~1.9, reflection ~1.2.
   Prime suspects remain the full-res 1280x720 colour/depth copies and scene/no-depth pass cost; run
   `.local/old-builds/fh1nx.toml.perfil-gpu` (`fh1_dk_perfil_gpu_s = 5`) for per-pass pricing on this build.
