# FH1-nx `veinte75` — audio producer starvation root causes fixed; copy-engine A/B

From the 2026-12-17 19:32 console run (`logs/logs`, ~6.5 min, stack sampling active at 10 ms):
heavy windows still 23.9–26.9 FPS (p99 52–61 ms), GPU work ~37 ms + 4.5 ms idle in the worst
window (frame 41.9 ms). This round fixes the two measured audio root causes and adds one GPU
experiment. It does **not** claim locked 30: the heavy window needs ~4 ms of GPU work and
~20 % of cores 0–2, and the stacks are flat (no function >3.4 % of any thread).

## Audio: two real root causes (stale_blocks 1763 tail still growing ~8/event, max_stall 132 ms)

1. **`82BAF5C8:2E:all:pref3` never actually applied.** The creation log printed "preferred core 3",
   but `rex_profile.log` showed the thread at mask `0x7`, preferred `-1`. Cause:
   `RexSwitchSetCurrentThreadCore(3)` calls the *wrapped* `svcSetThreadCoreMask`, whose strip logic
   removes the system-core bit from any multi-core mask (and the preference with it) — silently
   undoing the `__real_` widen done just before. Fix (`sdk-fh1nx/src/core/threading_switch.cpp`):
   when the requested core is the system core, go through `__real_svcSetThreadCoreMask` like the
   widen path does. The producer thread (18.7 % of a core) should now genuinely prefer core 3 and
   run in the mixer's ~4 ms post-mix sleep gaps.
2. **The post-mix pacing delay capped production below realtime.** The mixer loop is
   wait → mix (~1.5 ms) → `sub_82F97908` delay (~4 ms when `[this+292] != 0`). The vinte72 wait-kick
   alone therefore still ran at ~169 mixes/s vs the host's 187.5/s (61,594 prod calls in the run);
   68k immediate kicks barely dented a 4.4M-frame deficit. New hook (`fmod_output.cpp`,
   `sub_82F97908` at lr `0x82FB4B74` only): when production is behind the host by the kick margin,
   skip the delay so the mixer catches up at mix speed, with the same anti-stall guard as the wait
   hook (stop skipping if mixes stop advancing production). Counted as `mix_delay_skips` in the
   `audio.native_output_stale` JSON.

Expect on the next run: `82BAF5C8` mask `0xF` preferred `3` in `rex_profile.log`, `mix_delay_skips`
climbing in heavy windows, `stale_blocks` flattening, `max_stall_ms` down. The 132 ms stalls align
with hitch frames (one 2377 ms frame in this run, crash/reset territory) where the main thread and
workers saturate everything; the hooks bound how long the ring stays empty there.

## GPU experiment: copy-engine plain copies (`fh1_dk_copias_copyengine`, default off)

Copies measured 4.05–4.16 ms/frame in heavy windows (58–85 copies; the 1280×720 pair at
0.52/0.22 ms, depth 1024² at 0.58 ms, shadow 520²/512² splits). `Copiar3D`'s plain 1:1 same-format
copies now have an opt-in route through `dkCmdBufCopyImage` (the path whole-target resolves already
fall back to), behind `fh1_dk_copias_copyengine` (default false), with identical profile/census/
repeat-skip bookkeeping. A/B it on the console: set `fh1_dk_copias_copyengine = true` in
`fh1nx.toml`, compare the `copies` category and the per-copy profile lines; watch for picture
errors (hazards are handled by `AntesDeTransferir`/`MarcarTransferencia`, and an open occlusion
tramo excludes the route).

## Measured non-results in this run (kept, they cost nothing)

- **SMAA `dFdyFine` (veinte73):** edges pass 1.44–1.51 ms vs 1.26–1.56 ms before — no measurable
  gain; one fetch of four was not the bound (colour copy + depth mask dominate). Kept (no loss;
  weights/blend vary with edge density per frame).
- **n764 blockfetch (veinte72):** still 1.52 ms/2 draws, 28 regs — unchanged. Kept.
- **Texture sampling (veinte73):** on, but saving only 0.14–0.21 MB/frame (2 sample-only rechecks/
  frame): most rechecks are young/dynamic textures that never reach the stable sampled path.
  Harmless; bytes hashed 0.94–1.18 MB/frame vs 1.5–1.8 before.
- **HUD flicker:** telemetry shows HUD draws every frame (196–228/frame, longest gap 0 frames) —
  the recorder side is continuous; if the flicker is still visible it is downstream of draw
  recording (present/target handling), not missing HUD commands.

## Staged artifacts (2026-12-17)

- `fh1nx.nro` sha256 `b205755781bf0e3d4961b2f29f476c5f6c2c75938533ccd62680a4b701e650f1`
  (vinte74 kept as `fh1nx.nro.bak-vinte74`).
- `fh1nx.toml`: unchanged (add `fh1_dk_copias_copyengine = true` there for the A/B).
- Host tests: `run_copia_test.sh`, `run_fmod_nativo_test.sh` PASS. `nm` confirms the strong
  `sub_82F97908` override linked.

## Next, in order

1. Console run: verify audio metrics above + `82BAF5C8` placement; A/B the copy-engine cvar.
2. Validation run with `switch_profile_stacks = false` (sampling pauses threads every 10 ms and
   makes p99 pessimistic).
3. GPU work 37 ms is the wall even with perfect CPU overlap: scene 19.6 + nodepth 6.6 + copies
   4.2 + SMAA 2.5. Next candidates by measured size: copy-engine result, n1194-class single draws
   (vertex/fill bound, no shader fix), SMAA weights+blend at high edge density.
4. CPU chain (render 49 % + decoder 50 % + recorder 69 % of pinned cores): stacks are flat, so
   the remaining lever is structural — fewer draws reaching Dibujar, or moving recorder work off
   its single pinned core (mask `0x2`). Needs a design decision, not a micro-edit.
