# FH1-nx `veinte76` — the delay hook actually fires; XMA off core 3; copy-engine copies on by default

From the 2026-12-17 19:59 console run (`logs/logs`, ~5.5 min, stack sampling off):
`82BAF5C8` now correctly shows mask `0xF` / preferred core 3 (the vinte75 pref fix landed), yet
audio still degraded (`stale_blocks` 1910 tail, `max_stall_ms` 104) and heavy FPS was unchanged
(p99 52–61 ms, GPU work ~34 ms + ~1.5 ms idle). Two numbers explain both:

- **`mix_delay_skips` stayed 0.** The vinte75 delay hook never fired: its only call site (mixer
  loop, recomp.130) goes through the `__imp__` import thunk, which does not preserve the guest
  `lr` the hook matches on (the wait hook works because its sites were edited to direct calls in
  vinte72). Fix: the recomp.130 delay call site is now a direct `sub_82F97908(ctx, base)` call,
  same pattern as the wait hook. (If `[this+292]` is 0 in native mode the delay is never called
  and the hook stays inert — the counter will say so: `mix_delay_skips` climbing = delay exists
  and is being skipped; stuck at 0 with audio fixed = pacing was never the limiter.)
- **Production is mixer-duty-bound, and XMA (0x2B) is the tax.** 58,713 prod calls in ~332 s =
  177 mixes/s vs the host's 187.5/s. At ~1.54 ms of CPU per mix that is a 27 % core-3 duty; the
  mixer needs 29 % and XMA — also on core 3, at higher priority 0x2B — takes 17.5 % by preempting
  it. `switch_system_core_xma = false` in the staged toml moves XMA decode to cores 0–2 (bursty
  packet work; the frame threads there all have wait slack: recorder waits ~10 ms/frame on the
  decoder, decoder ~20 ms on the game). Mixer duty should rise to ≥29 % and production should
  reach realtime; rollback is the toml line.

## FPS: copy-engine copies now on by default

The vinte75 copy-engine route was behind `fh1_dk_copias_copyengine` (default off), so the 19:59
run never exercised it (copies still 4.05–4.26 ms/frame). The cvar now defaults to **true**:
plain 1:1 same-format `Copiar3D` copies (the 1280×720 pair, depth 1024²/520²/512² splits, ~58–85
copies/frame) go through `dkCmdBufCopyImage` with the same barrier/progress bookkeeping the
resolve fallback already trusts. Set `fh1_dk_copias_copyengine = false` in `fh1nx.toml` to roll
back. Watch the `copies` category and the per-copy profile lines, and the picture (any hazard bug
would show as stale/garbled resolves).

Early-Z was re-checked this round: ~500 draws/frame take it, and the gate conditions
(`descarta_glsl`, alpha-test function, `gl_FragDepth` writes, depth-test state) reject the rest
legitimately. No change.

## Staged artifacts (2026-12-17)

- `fh1nx.nro` sha256 `e380e7106dca82d6397c5b4810f76b4d6397c5b4810f76b4d629a1a8f3145375fd1aefcf66ba20e7b`
  (vinte75 kept as `fh1nx.nro.bak-vinte75`).
- `fh1nx.toml`: `switch_system_core_xma = false` (rollback comment inline).
- Host tests: `run_copia_test.sh`, `run_fmod_nativo_test.sh` PASS.

## Verify on the next run

1. Audio: `mix_delay_skips` > 0 in heavy windows; `prod_calls`/s ≥ 187; `stale_blocks` flattening;
   `max_stall_ms` down; mixer CPU % up toward ~30 %; XMA no longer on core 3 (`rex_profile.log`).
2. FPS: `copies` category vs 4.1 ms baseline; p99 in heavy windows vs 52–61 ms.
3. If audio still laps with the mixer at ≥29 % duty, the limiter is the producer thread's own
   pacing (its event loop), and the next step is tracing its wait cadence — not more kicks.
