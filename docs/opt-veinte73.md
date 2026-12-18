# FH1-nx `veinte73` — SMAA vertical derivative (UAM dFdy fix) + guarded texture-hash sampling

Continues the locked-30 work from the `logs 2` run (06:35–06:44, heavy window 23.7 fps /
42.2 ms frame, GPU work 36.9 ms + 5.3 ms idle). This round takes two measured, lossless items.
No console run yet: every number below marked *model* must be confirmed on hardware.

## 1. UAM: `dFdy` no longer multiplied by the all-zero state-var constant

`thirdparty/uam/mesa-imported/state_tracker/st_glsl_to_tgsi.cpp` (`ir_unop_dFdy*`) emitted
`DDY(transform_y.x * v)` where `transform_y` is `STATE_FB_WPOS_Y_TRANSFORM` — in this embedded
fork that constant buffer is all zeros (verified in the compiled DKSH: 16 zero bytes, FMUL by CB
word 0), so every `dFdy` silently returned 0. That is why SMAA pass 1 never used it.

The fork never flips Y (the WPOS adjustment is disabled there; every framebuffer is FBO-like and
`gl_FragCoord.y` is the raster row), so the multiply is simply dropped and DDY/DDY_FINE emit on
the operand directly. The GM107 lowering (SHFL BFLY xid 2 + `QUADOP(SUB,SUB,SUBR,SUBR)`) yields
`f(bottom) − f(top)` per quad column — `dFdy` in these window coords. Verified on the host UAM:
`/tmp/df_dy.glsl` now compiles with no FMUL and no CB (code 768 → 256 B, same shape as `dFdx`).

No shipped game shader uses `dFdy` (0 hits in the `glsl_p7` package), so the staged
`deko3d_glsl.bin` / `shadercache_dksh.bin` are bit-identical and unchanged. The Switch `uamlib`
(`out/switch/uam`) was rebuilt so runtime compiles (SMAA) use the fix.

## 2. SMAA pass 1: vertical neighbour from `dFdyFine` — one fetch per pixel saved

`src/renderer/fh1_dk_smaa.cpp`, `kSmaaBordes`, masked+copy variant (the shipped config):
mirrors the existing horizontal port-519 trick on the Y axis.

- Before: fetches centre, up, one horizontal neighbour, down = **4 texelFetches/px** on the main
  path (+2 in the edge branch).
- After: fetches centre, one horizontal neighbour, **one** vertical neighbour (up for even rows,
  down for odd rows) = **3 texelFetches/px**; the far side's delta comes from `|dFdyFine(L)|`,
  the near side's from the fetch. The edge branch reconstructs the up neighbour as
  `impar_y ? (L − paso_y) : Ly`, exactly like the horizontal `Lizq` reconstruction.

All four define variants compiled with the host UAM; masked no-ramp: static TEX ops 6 → 5,
instructions 126 → 108 (vs the committed GLSL), GPRs 28 → 21, SHFL 0 → 2 (the two fine
derivatives). *Model:* pass 1 (edges + colour copy) measured 1.26–1.56 ms in logs 2; removing
1 of 4 fetches + its dot product, adding one SHFL+QUADOP pair, should save ~0.15–0.30 ms/frame
of GPU work. Confirm in the next GPU profile (`GPU profile of SMAA of frame N: edges and colour
copy …`) and visually (SMAA edges unchanged; the reconstruction is the same float arithmetic the
horizontal axis already shipped).

## 3. Texture rechecks: guarded sampling ON (`fh1_nativo_huellas_muestreo = 8`, staged toml)

Logs 2 read `sampling OFF`: 1.5–1.8 MB/frame hashed whole (9.97 MB/frame in the 06:37:06
transition window) on the recorder thread. With `= 8`, a proven-stable texture (interval ≥ 8,
≥ 64 KB, never changed, sample ≤ half the bytes) is rechecked by its dense 128 B-per-1 KB sample
in 7 of 8 rechecks; 1 in 8 stays whole, and the first 3000 guarded rechecks compute both hashes —
one proven miss marks that texture (and its guest base) dynamic/whole-hash-forever. HUD format-10
textures go through the `forzar` path and are exempt. *Model:* `bytes_huella` ≈ 1.5 MB → ~0.4 MB
per frame, ~0.3–0.8 ms/frame of recorder CPU typical (more in spike windows). Watch the
`texture checks` line (`MB saved by sampling`, `rechecks with the sample only`) and expect zero
`SAMPLE … missed a change` warnings beyond the guard isolating an address.

## Still open (needs the `veinte73` console run, stacks now on at 10 ms)

- Heavy-window gap remains: cores 0–2 need ~17–20 % and GPU work ~4–6 ms in the 42.2 ms window.
  This round is worth ~0.5 ms CPU + ~0.2 ms GPU by model — directionally right, not sufficient.
  The next run's stack samples name the recorder/decoder/guest hot functions to cut next.
- HUD flicker (~0.5 s disappear/reappear): the format-10 gap telemetry from `veinte72` is in
  this build; read the `[deko3d] HUD format-10 passes:` line and the FFCB wake lines together.
- Audio: `veinte72` mixer-kick + `82BAF5C8:2E:all:pref3` are in this build; check
  `audio.native_output_stale` (`stale_blocks`, `max_stall_ms`, `mix_kicks_immediate`) and the
  `82BAF5C8 … preferred core 3` line.

## Staged artifacts (2026-12-17)

- `fh1nx.nro` sha256 `6ab9960f81ca2096381d6cd0d972b4aac909c27f3a2d29792c5661cc8fc8f023`
  (previous `veinte72` build kept as `fh1nx.nro.bak-vinte72`).
- `fh1nx.toml`: + `fh1_nativo_huellas_muestreo = 8`.
- `deko3d_glsl.bin` / `shadercache_dksh.bin`: unchanged (no game shader uses `dFdy`).
- Host tests: `run_copia_test.sh`, `run_host_config_fh1nx_test.sh` PASS; SMAA pass 1 all four
  variants + `dFdy` test compiled with host UAM (stats above).
