# opt-veinte65 — locked 30 fps at stock clocks (2026-12-15, Dec 15 hardware logs)

Build: `out/nx-lto-novol/fh1nx.nro` staged to `.local/sd/switch/fh1-nx/` (backup of the
previous NRO+toml in `.local/old-builds/fh1nx-veinte65prev.*`). No overclock: stock
1020 MHz CPU / 460.8 MHz GPU handheld profile, as in the analysed log.

## What the Dec 15 logs (fh1nx_002.log, 221 ten-second windows) actually showed

- Median window: 30.0 fps, but windows with >3000 draws/frame (n=39) median 23.1 fps,
  >4000 draws median 22.9 fps. Draws <1500: 30.0 fps, GPU 21.0 ms. Correlation fps↔draws −0.65.
- Heavy windows are triply saturated, not just draw-bound: GPU ~29.8 ms/frame
  (scene 16.1, scene-without-depth 4.0, copies 3.24, SMAA 2.12, reflection 1.22, 320-pass 1.06,
  smaller 1.94, clears 0.29), GPU idle between works 12.86 ms (waiting on submission),
  recorder ~23.7–30 ms at ~6.8 µs/draw (setup 1.0, textures 1.0, state 1.3, vertices 2.4–2.8,
  indices 0.1, constants/draw 1.0), decoder ~13.5–20 ms, guest render/main ~50–63 % of a core.
- Dynamic resolution was stuck at 0.85× (170 of 222 samples): at 0.85 the governor's
  extrapolation blocked step-down (`cpu_limita`), so the floor acted as a wall while
  GPU time sat at ~29.8 ms and fps at 23. The run also had env-map rate 1.0
  (reflection draws median 498 heavy frames) and geometry interval 1
  (0 confiadas, ~1600 sampled checks/frame, 4.4 MB hashed/frame).

## The bundle (all cvar/toml-reversible, no visual regime change)

1. **DR on, floor 0.75, budget 28.5 ms** (`fh1_dk_dr=true`, `fh1_dk_dr_min=0.75`,
   `fh1_dk_dr_ms=28.5` in code defaults + both Switch defaults tomls + staged fh1nx.toml).
   960×540 is the lowest render size; 0.85→0.75 cuts scene pixel work ~22 % when it engages.
   Rollback: menu DYNAMIC RESOLUTION → OFF, or `fh1_dk_dr = false`.
2. **Env-map rate 0.25** (`pinyon_shift_fh1_env_map_rate` code default 0.25 on all platforms;
   both defaults tomls and staged toml set 0.25). Historically ~2–2.3 ms GPU and half the
   reflection copies/clears, same look. Rollback: set 1.0.
3. **Geometry interval 8** (`fh1_dk_geometria_intervalo_max` default 1→8). With the
   phase-rotation sampling fix (part of the visual-fix build), a stable range is rechecked
   at most every 8 frames instead of every frame; changed ranges return to per-frame checks
   (cap 4) immediately, and mutated ranges never exceed interval 4. Rollback: set 1
   (init-only; needs restart).
4. **Draw-pressure cull earlier/stronger** (`fh1_cull_presion_umbral` 2200→2000,
   `fh1_cull_presion_max` 2.0→2.5). Only affects micro-props >50 m away, radius <3 m, under
   draw pressure. Rollback: `fh1_cull_presion = false` or restore 2200/2.0.

Kept as-is (A/B knobs, not assumed wins): `fh1_dk_envio_parcial=800` in the staged toml
(historically mixed), textures 384 MB, SMAA on.

## Expected effect (model, not measured)

Heavy frame GPU 29.8 ms: DR step 0.85→0.75 ≈ −2 to −3 ms scene+post; env-map 0.25 ≈ −1 to −2 ms
time + copies; recorder vertices stage drops as interval-8 ranges skip sampled checks
(fewer µs/draw, less of the 12.9 ms idle gap); cull drops some hundred-draws in the heaviest
windows. Together these target GPU ≤28.5 ms sustained and recorder fast enough to keep the
GPU fed — the precondition for a locked 33.3 ms frame. Budgets: windows <1500 draws already
locked 30; the gain must show in >3000-draw windows.

## Hardware test (how to verify)

1. Copy the staged `.local/sd/switch/fh1-nx/` (nro + fh1nx.toml) to the SD card.
2. Play the same heavy race route as the Dec 15 log; run ≥2 minutes in the demanding area.
3. Compare in the new 10 s `[deko3d] last 10 s` lines, >3000-draw windows vs the log above:
   fps (target 30.0 sustained), GPU ms (target ≤28.5), DR scale line (should reach 0.75 in
   heavy frames, back to 1.0 in light ones), GPU idle between works (target well under 12.9 ms),
   recorder µs/draw and sampled checks/frame (should fall vs ~1600), reflection draws/copy count.
4. Watch for regressions: vertex explosions / stale geometry (interval 8) — if seen, set
   `fh1_dk_geometria_intervalo_max = 1`; missing distant micro-props (cull) — set
   `fh1_cull_presion = false`; blurry reflections are the intended trade (rate 1.0 restores).

## Checks run here (no Switch hardware available)

- `python3 tools/syntax_check_nx.py` on the 3 touched TUs: rc 0.
- `tools/tests/run_host_config_fh1nx_test.sh`: passed. `tools/tests/run_dr_test.sh`: passed.
- `ninja -C out/nx-lto-novol -j8`: see staged NRO sha256 in the handover message.
  fps/visual cannot be confirmed without hardware.

## Addendum vinte66: env maps back to full rate (user direction)

Supersedes the env-throttle choice above. `pinyon_shift_fh1_env_map_rate` returns to `1.0`
(code default in `app/pinyon/src/native_renderer/graphics_hooks.cpp`, both compiled-in Switch
default tomls, template prose in `app/fh1_switch.toml`, and the staged toml). The other
vinte65 choices (DR floor 0.75 / 28.5 ms budget, geometry interval 8, cull 2000/2.5) stand.

Why full rate is acceptable: the Dec 15 log prices the reflection pass's own GPU at a median
1.22 ms in heavy frames, while GPU idle between works is 12.86 ms and the recorder thread runs
~30-33 ms/frame. The pass costs ~498 draws/frame of recorder CPU and copies — that is the lever
to optimize, not the rate. Throttling only saved recorder/copy work indirectly.

**Honest status: instrumentation only, no optimization claimed yet.** The reflection draws take
the same optimized texture/geometry fast paths as scene draws (texture reuse ~72%, vertex
same-range fast path), and no identity-preserving cut was found by inspection. So vinte66 adds
per-pass recorder timing to the existing 1-in-8 stage timers: `ns_cat_`/`dibujos_medidos_cat_`
in `src/renderer/fh1_dk_render.h`, accumulated in `CortarEtapaLento`
(`src/renderer/fh1_dk_dibujos.cpp`), snapshotted in `tomar()` and reported as
`[deko3d] recorder CPU per frame by pass (estimated, ring thread)` in
`src/renderer/fh1_dk_destinos.cpp`. Caveats: estimates scale sampled ns by (category draws /
sampled draws reaching the final cut); stage-0 prep is attributed to the previous draw's pass
(~1 µs/draw, minor). The next hardware log prices the reflection recorder cost directly; any
follow-up optimization must be identity-preserving (same deko3d commands) or explicitly
gated/logged, and must not weaken the visual-fix invariants (`ultimo_uso` eviction,
`fase_muestra` rotation, interval cap 16, mutated-range ceiling 4).

Hardware protocol: copy the staged nro+toml (back up the console's own toml first — the Dec 15
log showed a diverged console config with limite_fps=60 and env rate already 1.0; an explicit
stale `= 0.25` line would silently void the A/B). Run the same heavy route ≥2 min; compare the
new recorder-by-pass line plus fps/GPU/idle in >3000-draw windows. Rollbacks unchanged from
vinte65; env 0.25 is now a manual diagnostic only, never the default. fps/visual unverified
without hardware; no commit until confirmed on hardware.

---

## vinte67 addendum (2026-12-16): full-rate env-map barrier overflow priced and fixed

Hardware A/B from `fh1nx_002.log` (one session, menu REFLECTION RATE flipped live):
race 1 at 1/8 (02:03:36-02:06:32), race 2 at FULL (02:06:32+). 10 s windows with
>3000 draws/frame, medians:

| heavy window (>3000 draws) | race 1, 1/8 (n=11) | race 2, FULL (n=13) |
|---|---|---|
| fps | 28.9 (73% >= 28) | 26.1 (0% >= 28) |
| GPU ms/frame | 24.2 | 27.0 |
| fragment barriers / frame | 72 | 161 |
| 3D-engine copies / frame | 32.4 | 57.0 |
| cubes from resolved faces / frame | 1.0 | 1.0 |
| reflection draws / frame | 398 | 375 |
| reflection GPU ms | 1.11 | 1.12 |
| reflection recorder ms | 1.53 | 1.48 |
| "smaller" pass draws / frame | 13 | 50 |
| copies GPU ms | 2.47 | 3.03 |
| recorder total ms | 19.6 | 21.9 |
| recorder waiting ms | 9.3 | 15.9 |

Reading: the full-rate cost is NOT the reflection draws (same count, same GPU
1.1 ms, same recorder 1.5 ms at both rates - the vinte66 per-pass recorder
timing earned its keep ruling this out). It is the cubemap convolution refresh
pipeline: +89 fragment barriers/frame, +25 3D copies/frame, and the "smaller"
pass (targets < 320 px) jumping 13 -> 50 draws/frame (the mip-chain slice
resolves landing as small-target work). Neither race locked 30 fps: even at
1/8 the heavy windows sat at 28.9 fps, so the base scene cost (scene GPU
~14.8 ms, recorder 21.9 ms, decoder 18.3 ms at FULL) still needs work beyond
this fix.

### Root cause (code-confirmed): hazard-tracker capacity overflow

`RastreadorPeligros` (`src/renderer/fh1_dk_peligros.h`) tracked at most 16 copy
rects and 32 series per barrier epoch. One full-rate refresh registers up to
54 slice copies (9 mips x 6 faces via `CopiarCarasCubo3D` in
`fh1_dk_texturas.cpp`, or 54 single-slice calls through `Copiar` in
`fh1_dk_destinos.cpp`), overflowing the tracker every refresh; overflow forces
a conservative `DkBarrier_Fragments` on the next hazard check. That is the
+89 barriers/frame and part of the +0.56 ms copies-GPU delta.

### Change (identity-preserving, no visual change)

- `kMaxImagenes` 32 -> 64, `kMaxCopias` 16 -> 64 in `fh1_dk_peligros.h`.
  Overflow beyond the enlarged capacity still forces a barrier (conservative
  fallback unchanged, just rarer). Cost ~2 KB per tracker; `Contiene` stays
  behind the bloom pre-filter.
- New cumulative `Desbordes()` counter on the tracker, surfaced in the 10 s
  report as "hazard overflows, vinte67" in the fragment-barriers line
  (`fh1_dk_destinos.cpp` report + snapshot in `tomar()`), so the next log
  proves whether overflow still occurs.
- `tools/tests/peligros_test.cpp`: capacity checks now use the constants
  (were literals 32/16 via the constants, one stale disjoint-rect expectation
  fixed), plus a vinte67 regression: 54 slice copies into one destination
  must not overflow, disjoint follow-up copy needs no barrier, overlapping
  rect / RAW / WAR still hazard.

Verified: `run_peligros_test.sh` OK; syntax check rc 0 on
`fh1_dk_destinos.cpp`, `fh1_dk_texturas.cpp`, `fh1_dk_dibujos.cpp`;
`run_dr_test.sh` and `run_host_config_fh1nx_test.sh` pass. Build staged:
`.local/sd/switch/fh1-nx/fh1nx.nro` SHA256 d779ee97... (99,346,033 B);
vinte66 build backed up at `.local/old-builds/fh1nx-veinte67prev.nro`
(15d8287c...). Staged toml unchanged (env rate 1.0, DR, audio lines intact).
No fps claim until hardware confirms.

### Expected log signature on the next FULL-rate race

- fragment barriers/frame down from ~161 toward the 1/8 level (~72-90);
- "hazard overflows" ~0.00;
- copies GPU back toward ~2.5 ms; heavy fps up from 26.1 toward 28-30.
If barriers drop but fps does not move, the remaining cost is the +25 copies
and +37 smaller-pass draws themselves, and the next target is recorder/decoder
per-draw cost (scene recorder 12.1 ms + decoder 18.3 ms) - not more barriers.

### Hardware protocol

Copy the staged `fh1nx.nro` to the console (toml already at env 1.0 - no
change needed). Run the same heavy FULL-rate route >= 2 min, then drop the new
`fh1nx_003.log` in. Rollback: restore `.local/old-builds/fh1nx-veinte67prev.nro`.

## vinte68 addendum (Dec 16): identical copy binds restated cheaply; decoder priced

Log verdict (fh1nx_001.log, vinte67 build, 80 windows): hazard overflows 0.00
everywhere - vinte67 worked as designed. The remaining ~166 fragment barriers/
frame at FULL are real, interleaved render->copy RAW hazards (74 at 1/8), not
overflow artifacts, and do not by themselves explain the flat fps: at DR-min
50% the GPU idles 14 ms yet fps stays ~27.7 with recorder ~20.4 ms + decoder
~16.7 ms of serial CPU. The wall is CPU work + pipeline starvation, not GPU
busy time. DR/res/barrier cuts alone cannot lock 30; ~4-6 ms must come out of
decoder+recorder CPU.

Change (identity-preserving, no barbed throttling, no cull widening):
both 3D copy paths (Copiar3D, CopiarCarasCubo3D) rebuilt the same fixed
rasterizer/color/color-write/depth-stencil state structs and rebound the same
shaders/state on every call (~137 calls/frame, 54 of them single cubemap
slices). vinte68 builds those structs once (EstadoCopiaFijo static) and, when
the immediately preceding recorded work already left exactly that state bound
(same fragment shader, not MSAA, not a custom fs), skips restating the binds:
side effects are identical, only fewer recorder words. Token: copia_epoca_
bumped by OlvidarEstado (end of every copy/clear/pass, work start), by every
Dibujar entry, and by EmitirCieloPendiente (binds at many entry points outside
both); each copy records its token after its own closing OlvidarEstado.
MSAA and custom-fs copies never skip. Occlusion helpers bind no state
(counters only), checked. Expected gain is small (well under 1 ms) - this is
not by itself the 4 ms; fg1_dk_medir_decodificador is now enabled in the
staged toml for one diagnostic FULL run to price the decoder packet classes
(it disables the linear IB fast path during its 1 s sample windows, so fps in
those windows is not play fps; remove the line for normal play).

Built/staged: fh1nx.nro SHA256 dc3bffd3b35c338a435ec2ddeec49159a7729c6ffe9d93d4bdd9c16ccb5b7499,
99,341,937 B. Backups: .local/old-builds/fh1nx-veinte68prev.nro (vinte67),
fh1nx.toml.bak-veinte68. env stays 1.0; audio lines untouched.
Syntax rc 0 both TUs; host-config + DR + peligros tests pass.
Rollback: restore fh1nx-veinte68prev.nro; drop the medir line from the toml.

### Hardware protocol (unchanged target)

Copy the staged NRO + toml (backup theirs first; a stale env 0.25 line voids
the A/B). FULL reflection rate, DR off (their judged config), same heavy route
>= 2 min. Success signature: heavy windows wall <= 33.3 ms (fps >= 30),
recorder+decoder serial down. Frag barriers may stay ~160 (real hazards) -
do not treat that as failure. The decoder-timing lines price the next cut.
