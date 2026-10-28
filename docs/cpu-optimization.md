# CPU optimization

This page is the CPU side of the 30 FPS target at stock clocks (CPU 1020 MHz, three cores for the game): where the
time goes, everything done so far and what it gave, what comes next, and the ideas taken from the other ports and
`~/Port/docs` with their status. [progress.md](progress.md) keeps the day-by-day record and
[performance-history.md](performance-history.md) the timeline; this page is the working list. Keep it current: when
an item is done, move it to "Done" with its measured effect.

## Where it stands (2026-10-28)

Free roam at stock clocks runs at about 10-17 FPS. The GPU waits for work 30-50 ms a frame; the CPU sets the pace.
All three cores are full (about 310 % of 300 %).

CPU per frame by thread (novol-fix build: guest memory without `volatile`, the native bulk copy, no LTO; free roam
at 10-14 FPS, `logs/rex/rex_profile.log`):

| Thread | What it is | ms of CPU a frame | Share of a core |
|---|---|---|---|
| GPU Commands | our renderer: walks the game's PM4, records deko3d | 61 | 55-100 % |
| Guest 8255AE10 | the game's main thread | 38 | 37-69 % |
| Guest 82C0C8C8 (11 threads) | physics workers | 33 | 33-50 % |
| Guest 82FB4AF8 | FMOD's mixer | 30 | 25-50 % |
| Guest 825A6320 | the game's render thread (its Direct3D layer, 0x8241-0x8245) | 29 | 32-54 % |
| Guest 82E4B478 | NativeDecode | 13 | 11-46 % |
| XMA Decoder | audio decoding | 10 | 10-22 % |
| **All threads** | | **about 249** | **three cores full** |

The latest test build (with the FMOD natives) shows no FPS change at stock clocks. That is expected: FMOD's mixer
is not on the frame's critical path, and the cores stay full either way.

### The budget

At 30 FPS three cores give 100 ms of CPU a frame, and no single thread gets more than 33 ms.

- **The ring thread alone needs 61 ms a frame**, which caps the game near 16 FPS whatever else changes.
- **Rough split (an estimate, not measured):** audio, XMA, NativeDecode and physics probably cost the same per
  second at any frame rate. That is about one core.
- That leaves about 66 ms a frame for the per-frame work of the ring thread, 8255AE10 and 825A6320, which need
  about 128 ms today.
- **So stable 30 at stock clocks needs about half the CPU time cut from the ring thread and from the game's two
  main threads.** No single small item shows in FPS until the ring thread is under 33 ms.

### The ring thread by function

From the novol-fix profile: 1,343 samples over 16 intervals, matched to functions with
`.local/elf/fh1nx-novol-fix.elf`. In the busiest interval a third of its samples were waits in the kernel.

| Group | Share | Main functions |
|---|---|---|
| PM4 packet decode and register writes | about 24 % | ExecutePacket, ExecutePacketType3/Type0, WriteRegistersFromMem, WriteRegister, ExecuteIndirectBuffer |
| Geometry cache hashing and lookup | about 20 % | HuellaLinea 9.3 %, AlmacenGeometria::Consultar, HuellaFase, memcmp, vld1q loads |
| deko3d draw recording | about 16 % | RenderDk::Dibujar 6.8 %, EmpujarSucias, EmpujarDiferencias, CalcularEncuadre, ShaderDe |
| Write tracking | about 10 % | MarcarEscritosCaptura, Tocar, EscanearBufferMosaico, MarcarEscritos |
| Allocation, locks, strings | about 5 % | malloc/free, mutexLock/Unlock, memset, string append |

It is flat: no single function is worth more than about 9 %. Only structural changes, which remove whole groups,
will halve it.

## Done, and what each gave

### The translated game code

| Change | Effect (console, stock clocks unless noted) |
|---|---|
| Direct calls between translated functions | on since the first builds; no separate measurement |
| The game's Direct3D busy-waits replaced by real waits | game threads show no spin in host waits (a few % of their samples) |
| Function ordering: the 1,500 hottest functions first (`app/hot_functions.ld`, `FH1_HOT_ORDER`) | no visible FPS change on its own |
| 55 hottest functions specialised: registers as C++ locals, fixed float mode, single-precision fma (`config/rexglue/analysis/fh1-nx-hot.toml`) | FPCR writes down to one per call; no visible FPS change on its own |
| LTO (`FH1_LTO`, out/nx-lto) | played clean; no visible FPS change |
| Guest memory without `volatile` + loop barriers (porting guide 9.1) | game threads about 30 % cheaper (main thread 0.85 -> 0.62 of the ring thread's time, physics 0.76 -> 0.54, FMOD 0.80 -> 0.49); FPS unchanged, because the cores stay full and the ring thread is the cap |
| Native bulk copy `sub_82A7B3C4` (`app/src/fh1_copia_nativa.cpp`, `fh1_nativo_copia`) | fixes the broken picture of the no-volatile and PGO builds (the translated copy was miscompiled under them); a copy instead of 22,000 instructions of byte shuffles |
| Hand-written FMOD natives: reverb `sub_8300D580` (`fh1_nativo_reverb`); IIR `sub_82F496F8`, biquad `sub_82FCD580`, mixes `sub_83000278`/`sub_83000350` (`fh1_nativo_mezcla`) | bit-exact (20,000 host cases each, plus check mode 2 on the console); PC speed-ups 3.3x / 3.4x / 2.3x / 1.4x; the reverb went from 3.9 % to 1.8 % of all console CPU samples; no visible FPS change |

### The renderer's ring thread

| Change | Effect |
|---|---|
| Round 1: shader constant runs stored in one copy, not register by register through two virtual calls | part of 57.9 -> 41.5 ms a frame (rounds 1-2) |
| Round 2: constants pushed by change marks; a reloaded shader compared with its last bytes instead of hashed; NEON byte swaps; constants marked a word at a time | ring thread **57.9 -> 41.5 ms a frame**; EmpujarDiferencias 12 % -> about 5 % |
| Round 3: CRC32C + CRC32 (`HuellaCorta`) instead of XXH3 for short keys and the 64-byte geometry lines; `CacheDirecta` in front of the hottest `unordered_map` lookups | XXH3 had been 11.7 % of the thread, the map lookups about 7 % |
| Watchdog phase stamp from the system tick instead of `steady_clock::now` | 1.1 % of the thread |
| Later-tile buffers replaced by their captured effect (`fh1_saltar_buffers_mosaico`) | fewer dwords decoded in tiled passes (the Odin measured decoder 9.26 -> 7.50 ms for the idea) |
| Shaders compiled on the PC (`shadercache_dksh.bin`), every vertex shader one text (input table) | no shader compiles on the console: removed the 4-9 FPS stretches of 2.5 s compiles |

### Measured and not kept

| Change | Why not |
|---|---|
| `non_volatile_as_local` on every function (Pinyon Shift NL-1.4) | correct but 20-27 % more cycles on FH1's render and simulation threads; `.text` 55.6 -> 92.3 MB |
| Clang PGO, ThinLTO (Pinyon Shift, PC and Odin) | no consistent gain there |
| GCC PGO (`FH1_PGO=use`) | broke the picture (it miscompiled `sub_82A7B3C4`, now native); shelved, to be tried again |
| FMOD's DSP graph walk, MPEG decoder, physics wheel maths, small moving averages as natives | control flow, virtual calls or already one vector loop: an exact rewrite would gain little |

## What we will do next, in order

1. **The ring thread's own costs (started 2026-10-28, the player's choice after the Direct3D finding below).**
   - Per draw today: 12.8-13 µs in RenderDk (vertices 3.7-4.1, state 2.7, constants and draw 2.3, textures 1.9-2.1,
     setup 1.9) for 2,500-2,960 draws a frame, about 35 ms.
   - **Build ring1 (staged, to test):**
     - the later-tile skip, which replaced 8 buffers in 1,800 frames while costing about 5.6 % of the ring: its
       captures now accept WAIT_UNTIL and unwritten-back scratch registers (`fh1_mosaico_registros_sin_efecto`);
     - geometry sampling as a setting (`fh1_dk_geometria_fases`, 8 = as before; 16 halves the bytes hashed, about
       3.3 MB a frame now).
   - Next: the geometry store's remaining per-draw cost, then state and constants.
   - Development builds are out/nx-novol (no LTO, `-O2`): an app-only change rebuilds in under a minute instead of
     about 39 with LTO.
2. **Replacing Direct3D's command stream (demoted: see the Pinyon Shift finding)** (porting guide §10; sa2-nx `docs/direct-renderer.md` and
   `docs/api-renderer.md`). The only item on the order of the gap.
   - **Why both threads gain:** 825A6320 spends its time packing draws into PM4, and the ring thread spends about a
     quarter of its time decoding them again.
   - **SA2's result:** the ring went 19.5 -> 11.4 µs a draw on the console.
   - **FH1's numbers:** 2,000-2,900 draws a frame at about 12.8 µs each. MarathonRecomp's API-level cost (7.5 µs a
     draw) would put the ring under 33 ms.
   - **Steps:**
     1. A census of the game's Direct3D functions that write PM4 every frame, and the device layout. Pinyon Shift's
        `site/findings` already maps the command buffers, the device class and the draw entry points.
     2. Step 1: direct state records. The Draw* hooks turn the packets before each draw into a host record the ring
        applies.
     3. Step 2: Direct3D's flush writes the record.
     4. Step 3: the native Direct3D layer.
   - Each step has its own setting and a verify mode that compares it with the path it replaces.
   - **Time:** sa2-nx went from the assessment to step 2 working in about two days (2026-10-06 to 10-07). For FH1,
     steps 1-2 should take a few days. The writing is the quick part; the limit is console round trips: about 45 min
     per LTO build, plus a play session for each check. The full native layer is longer, with more of the game's
     Direct3D to transliterate and verify.
   - **Gain is not certain:** Futari and Banjo saw no PC gain from step 1. SA2 saw 38 % less per draw on the console.
   - **Pinyon Shift already tried this on FH1 (`pinyon-shift/docs/D3D_RENDERER_RESEARCH.md`, closed 2026-10-15).**
     It does not fit FH1 the way it fits SA2:
     - **Most draws aren't draw calls.** About 65-80 % of FH1's drawn draws come from prebuilt display lists
       (command buffers loaded from assets, cloned or recorded by the track), run through `RunCommandBuffer`
       (`82416A00`, 542 a frame), and 83-100 % of runs are byte-identical to the list's previous run. Only about
       540 draw calls a frame go through D3D's draw entry points (`82416380`, `82415F68`).
     - **Their attempts and results** (Odin, in-run A/B):
       - a list compiler plus replaced draw calls: decoder -0.3 to -0.8 ms of about 8-10 ms; process CPU flat
         (gate -3 ms);
       - the whole frame (DL-3): process CPU -0.9 ms.
     - **Why:** checking a list is still valid cost about as much as decoding it. The backend draw path, which
       stays either way, is the bulk. Building a draw description cost the game's render thread more than writing
       its own packets.
     - **Their ceiling:** removing every non-backend cost would give at most about 35 % of the decoder.
     - **What landed from it:** only the shader cache keyed on unwritten microcode, which FH1-nx already has in its
       own form (reload compared with last bytes).
   - **Our console profile (novol-fix):**
     - 825A6320 has 62 % of its samples in 0x8240-0x8247. That band holds D3D, but also engine render code
       (CProceduralModels' list caller `82417BC0`, the list owner `824365B0`). On the Odin, the guest D3D code was
       about 0.8 of the render thread's 4.3-4.9 ms.
     - 8255AE10 is 5 % D3D.
     - So the game-thread gain is bounded too. On the ring thread, PM4 decode and register writes are about 24 %.
   - **Decided (2026-10-28):** the ring thread's own costs first (item 1).
3. **Thread roles and priorities** (Mass Effect's `cpu-cost-analysis.md` §3.1; porting guide 9.5).
   - XMA Decoder and Audio Worker run at 0x2B, above the ring thread's 0x2C, so they preempt the frame's critical
     path.
   - Put the ring thread and the game's main and render threads first, with audio, XMA, NativeDecode and the
     physics workers below them.
   - Waits that yield must sleep instead: on Horizon a yield only gives the core to threads of the same priority.
   - Watch the profiler's "audio:" line for underruns.
   - One setting, A/B on the console. Mass Effect got +1 to +3 FPS from similar moves.
4. **Relaxed vsync** (porting guide 9.5, sa2-nx's `sa2_vsync_relaxed`).
   - With a fixed vblank, a frame that is 2 ms late waits for the next one and is held for 50 ms (20 FPS).
   - Relaxed vsync gives the game its vblank as soon as the flip waits, never sooner than the frame interval.
   - It doesn't matter at 15 FPS, but it is what makes 30 stable once we get close.
5. **Geometry cache freshness from the game's writes instead of hashing** (direct-renderer.md step 3; Mass Effect's
   `zero-copy-vertices.md` vertex arena and `frame-coherence.md`).
   - Hashing is about 20 % of the ring thread.
   - Lock/Unlock and the game's fences say when vertex data changes. Easier once item 2 exists.
6. **More natives and specialised functions for 8255AE10, 825A6320 and the physics workers.** Chosen from the next
   console profile (pc self time, 10+ samples), as in `~/Port/docs/optimising-functions.md`. Each has its own
   setting and check mode, like the FMOD natives.
7. **The no-volatile build with LTO as the release build** (out/nx-lto-novol, built 2026-10-28), then **PGO again**
   with the bulk copy native. sa2-nx gained about 15 % from GCC PGO.
8. **Splitting the ring thread over two threads** (Mass Effect's `multithread-translation.md`).
   - The front thread keeps PM4, register state and every read of guest memory. The back thread records deko3d.
   - It pays only when a core has idle time, so it comes after items 1-6. Mass Effect expected +1 to +2 FPS.
   - Their hard rule: every guest-visible effect (fences, memory writes) waits for the draws before it.

## Potential fixes and ideas, by source

| Idea | Source | Status for FH1 |
|---|---|---|
| CRC32 fingerprints instead of XXH3 | sa2-nx (`sa2_native_fingerprint_mode = 2`) | done (round 3) |
| Constant uploads compared with what was uploaded | porting guide 9.4 | done (round 2: change marks) |
| Shader identity remembered by content | porting guide 9.4 | partly: reload compared with last bytes |
| Render target state memo (EDRAM memo, about 9 % of SA2's ring) | porting guide 9.4 | not checked: FH1's renderer has no EDRAM emulation; check RenderDk's per-draw target setup |
| Deferred recording on a worker thread | porting guide 5.3, 9.4 | not done; only worth it with idle CPU (see item 7) |
| Direct state records / native Direct3D | porting guide §10 | demoted (item 2): Pinyon Shift measured it on FH1 |
| Identity memo: same shader objects reuse the previous draw's pairing (86 % of SA2's draws) | direct-renderer.md round 6 | after item 2 |
| Base-zero vertex binding (no bind per draw) | direct-renderer.md round 6 | to check in RenderDk::Dibujar |
| `fp_moves_modeless`: float moves without FPCR switches | direct-renderer.md round 7 | partly: specialised functions take one FPCR write a call; count `msr fpcr` samples in the next profile |
| Codegen diet (`non_volatile_as_local`, `elide_lr_stores`) | direct-renderer.md round 7 | per-function only (measured worse globally) |
| Thread roles and priorities | masseffect-nx `cpu-cost-analysis.md` §3.1, `kernel-waits.md` | planned (item 3) |
| Notify only when someone waits; no allocation per wait | masseffect-nx `kernel-waits.md` | check the SDK's threading_posix in sdk-fh1nx |
| Logging is a cross-thread stall | masseffect-nx `cpu-cost-analysis.md` (Feros profile) | check: FH1 logs M5_TRACE save lines and periodic reports; turn them off in release |
| Guest physical allocations on the render thread | masseffect-nx `cpu-cost-analysis.md` (Feros) | check in the next profile |
| Indirect call dispatch table | masseffect-nx `cpu-cost-analysis.md` | not looked at |
| Relaxed vsync | sa2-nx `sa2_vsync_relaxed` | planned (item 4) |
| The game's GPU wait sleeps instead of spinning | porting guide 9.5 | done |
| Ring thread split in two | masseffect-nx `multithread-translation.md` | later (item 8) |
| Lower FMOD mix rate | own idea | needs a resampler in the native output (it refuses rates other than 48 kHz); not done |

## How to measure

- **Console only, stock clocks**, handheld. Check the log's clocks line: CPU 1020, GPU 460.8, memory 1331.2 MHz.
  The PC hides what the console shows.
- **`switch_profile_stacks = true`**, free roam, a few minutes. `logs/rex/rex_profile.log` gives each thread's CPU
  and its hottest PCs.
  - Archive the build's ELF in `.local/elf/` to name the PCs. The scratch script
    `/tmp/claude-1000/-home-kaze-Port/9bb05e95-571f-466a-acf4-6e7cf1ecc412/scratchpad/ring.py` groups one thread's
    samples by function; move it into `tools/` if it keeps being useful.
- **Judge by the budget, not the mean FPS:** ms of CPU a frame per thread, the ring thread against 33 ms, the share
  of frames over 33.3 and 50 ms.
- **Every change has its own setting, so it can be compared on and off in the same build.** Natives and replaced
  paths have a check mode that runs both and compares.
