# FH1-nx `veinte74` — mixer-kick anti-spin, fetch-mask cache, and the vinte72/73 audit

Builds on `veinte73` (UAM dFdy fix + SMAA vertical derivative + texture sampling on).
Still no console run of vinte72–74; all perf numbers below are model/host-derived and
marked as such.

## Code changes

| Change | File | Effect |
|---|---|---|
| Mixer-kick anti-spin: timeout-0 immediate kicks only while production actually advances; +2 stalled kicks → 1 ms timed wait | `app/pinyon/src/guest_native/fmod_output.cpp` (`sub_82F97E98` hook) | Audit fix. `vinte72`'s far-behind timeout-0 could spin the mixer thread on core 3 at full mix speed if a mix ever produced 0 frames (ring full despite counters, or graph waiting on the audio thread). Now bounded: 3 immediate kicks max without progress, then paced at 1 ms. Catch-up behaviour unchanged while mixes land. |
| `EntradaVerticesDk::mascara_fetch` computed once at layout build; `Dibujar` reads it instead of looping `atributos[0..n)` per draw | `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_dibujos.cpp` (builder + Dibujar use site) | ~0.05–0.1 ms/frame of recorder CPU at 3.8k draws (16-iteration bit loop per draw removed). Single builder site (line ~919) sets `isFixed` before the hash computation that now also fills the mask; no other mutation paths exist. |

Considered and rejected, with reasons:

- **n715 (`ps_2F8EB954DA5B553C`, 2.31 ms/2 draws) `_516` reuse**: `_533.x`'s dot could reuse
  `_516 = _508²`, but that reassociates FP multiplies (`(a·k)·a` → `k·(a·a)`) — not bit-exact,
  worth ~0.02 ms. Skipped per the no-quality-compromise rule.
- **LZX `bits_left` int8 unwrap**: the per-`Consume` `Extsb` is provably dead only under
  invariants on refill arithmetic across all call sites; the saving is one `sxtb` per symbol
  against a guest-visible state byte that must be stored back exactly. Risk ≫ gain. Skipped.
- **Fresh PGO**: the active profile (`pgo/`, `FH1_PGO=use`) dates from 2026-12-14; the
  heavy-route branch behaviour has not fundamentally changed since, and a fresh profile needs
  an instrumented console run. Expected delta over the current stale-but-close profile is
  small. Deferred until after the vinte73/74 console run (which also collects stacks).

## Audit of vinte72/73 changes (no critical bug found; two items fixed/flagged above)

| Change | Verdict |
|---|---|
| UAM `dFdy` un-multiply (`st_glsl_to_tgsi.cpp`) | Sound. Sign verified against the GM107 lowering (`QUADOP(SUB,SUB,SUBR,SUBR)` + SHFL xid 2 = `f(bottom)−f(top)` per quad column; lanes TL/TR = smaller `gl_FragCoord.y`). No game shader uses source-level `dFdy` (0 hits in `glsl_p7`); implicit-LOD derivatives for `texture()` are generated in the NV50 backend, not this frontend case, so texture LOD is untouched. Host DKSH diff verified (FMUL + zero CB gone). |
| SMAA pass 1 vertical derivative | Sound for all 4 define variants (compiled with host UAM). Border rows: clamped fetch + in-quad derivative give the same zero delta as the old clamped fetch (y=0 even → up fetch clamped, delta.y=0; y=H−1 odd → down fetch clamped, delta.w=0). Edge-branch reconstruction `L − paso_y` mirrors the shipped horizontal `L − paso_x`. |
| `fh1_nativo_huellas_muestreo = 8` (toml) | Sound with known trade-off: a change outside the dense probes can stay stale for ≤7 sampled rechecks × interval (≤32 frames) until the 1-in-8 whole recheck catches it, then the texture is marked dynamic permanently. Guard (first 3000 both-hash rechecks) and per-base blacklist intact. Expected log signature: `MB saved by sampling > 0`, rechecks-with-sample-only ≈ 7/8 of stable rechecks, no `SAMPLE missed` beyond guard isolations. |
| Mixer kick (`sub_82F97E98` hook, ring/4 margin, timeout-0 far-behind) | **One real defect fixed this round** (spin risk, above). The forced `r3=0` is safe: the generated mixer loop ignores the wait result entirely. `NativeAudioNeedsMix/FarBehind` guards (native_active, prod_calls>0) prevent pre-start kicks. |
| `82BAF5C8:2E:all:pref3` parsing/application (`xthread.cpp`) | Sound. Token order parses priority 0x2E > mixer 0x2D, so the `:all` widen passes its audio-protection check; `RexSwitchSetCurrentThreadCore(3)` sets preference only (mask stays 0xF, core-bit check inside). `widened_explicit` correctly suppresses the later guest-layout reapplication that would strip core 3. |
| Render-sync no-op at `"30"` | Sound. Early return before the wait; the stale `seen` counter on a 30→60 toggle costs at most one skipped wait. Bounded 50 ms wait otherwise. Logs 2 confirm 0 waits at 30. |
| Headlight `RectanguloFaro` near-plane clipping | Sound. 8 frustum corners clipped at z=1e-3 with edge intersections projected; all-behind returns an empty rect the caller turns into a skipped draw; NaN/inf guards (`isfinite` sum check, det and constant gates) present. 2% frustum widening + 2 px margin retained. |
| n764 `pass_blockfetch` (in staged bins since vinte72) | Exact given the draw shape: taps at `uv·size + {−1.5,−0.5,0.5,1.5}` with `uv·size = 4d+2` land on texel centres `4d+0.5…4d+3.5`; `texelFetch` returns the same UNORM texel bilinear would. Edge pixels stay in range (clamp also present). Still needs its first visual/perf console check (veinte72+ unrun). |
| Stack sampling default on (`true`, 10 ms) | Works as intended (app cvar default wins over flag file; explicit `false` in toml turns it off). **Flag for validation:** it suspends every thread per 10 ms tick, so p99 measured with it on is pessimistic — set `switch_profile_stacks = false` for the 10-minute locked-30 validation run after stacks are collected. |
| HUD format-10 telemetry (`AnotarDibujoHud`) | Sound. Recorder-thread only, no atomics needed; gap accounting skips frame 0 correctly. Cosmetic: `hud_min_` prints `4294967295` if HUD never draws in a window. |
| Copy cost discrepancy (0.496 ms vs 0.231 ms, same-size 1280×720) | Not a missing compression flag: every creation path honours `fh1_dk_compresion_color`. Remaining explanations (format pair, tiled-cache residency of the source, chunk locality) need a targeted console experiment; no safe code change identified. The 1468/1470 duplicate pair is legitimate (post quad between them rewrites the source). |

## Staged artifacts (2026-12-17)

- `fh1nx.nro` sha256 `b65a89e9bc21211b61a4a39986bcb65e3d33129de374a55819231e8f31b9cc3a`
  (vinte73 kept as `fh1nx.nro.bak-vinte73`, vinte72 as `.bak-vinte72`).
- `fh1nx.toml`: unchanged this round (`fh1_nativo_huellas_muestreo = 8` from vinte73).
- Host tests: `run_fmod_nativo_test.sh` PASS (incl. `MpegSynthWindow` bit-exact),
  `run_copia_test.sh` / `run_host_config_fh1nx_test.sh` PASS (veinte73 round).

## Next (needs the console run)

1. Run the heavy route; verify SMAA edges-pass time, texture-check savings, audio
   `stale_blocks`/`mix_kicks_immediate`, HUD gap line, stack samples active.
2. With stacks: name the recorder/decoder/guest hot functions and cut with data.
3. Then `switch_profile_stacks = false` + 10-minute heavy-route p99 validation.
