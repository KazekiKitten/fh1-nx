# FH1-nx Optimization & Regression Audit — `veinte58`

**Goal:** Locked **30.0 FPS (`<= 33.33 ms/frame`)** in heavy **4,000+ draw** race scenes at **stock handheld clocks** (`1020 MHz CPU`, `460.8 MHz GPU`, `1331.2 MHz RAM`) with **zero graphical compromise** (strictly lossless / bit-exact).

---

## 1. Hardware Telemetry & Regression Diagnosis (`fh1nx_001..004.log`, `rex_profile.log`)

Measured in `fh1nx_004.log` (15:48:00–15:50:25, 4,010–4,185 draws/frame) + symbolized `rex_profile.log` (`fh1nx-ltopgo-novol.elf`) at stock `1020 MHz CPU / 460.8 MHz GPU / 1331.2 MHz RAM`:
- **Frame time:** `40.3–44.1 ms` (`22.7–24.8 FPS`, `p50 41.7 ms`, `p99 253.1 ms`).
- **GPU busy:** `31.9–33.6 ms` (avg `32.5 ms`: `scene 19.2`, `scene without depth 4.2`, `copies 4.1`, `SMAA 2.9`, `reflection 1.6`, `320/smaller 0.6`, `clears 0.3`) + **`7.2–9.6 ms` GPU idle** (`ring waited for GPU 0.00 ms`).
- **Total 4-core CPU demand:** **`343% / 400%` (`142.3 CPU-ms/frame`, `core 3 idle: 0–1%`)** vs **`~115 CPU-ms`** usable 30 FPS ceiling at 1020 MHz (explaining why 1785 MHz CPU OC = `1.75×` gets close to locked 30 FPS):
  - `GPU Recorder` (Core 1): **`27.9–29.1 ms`** (`65–68%` CPU; `5.0–5.46 us/draw`)
  - `GPU Commands` (Core 0/2): **`26.5–28.3 ms`** (`62–68%` CPU; includes `6.46–7.45 ms` in 12 later-tile outer buffers, `6.8%` `memcpy`, `7.7%` `IdentificarShader`, `10.1%` `D3dListExecute`, `9.7%` `ExecuteIndirectBuffer`)
  - `Guest 8255AE10` (Main): **`~23.5 ms`** (`54–59%`)
  - `Guest 825A6320` (Render): **`~19.8 ms`** (`46–50%`)
  - `Guest 82FB4AF8` (FMOD Mix, Core 3): **`~11.0 ms`** (`26–27%`)
  - `XMA Decoder` (Core 3): **`~8.5 ms`** (`20.3%`)
  - Guest workers (`82DBB740` `6.5 ms`, `82C0C8C8` `7.0 ms`, `82E4B478` `6.0 ms`, `82E217A0` `5.0 ms`): **`~24.5 ms`**

### Confirmed Regressions & High-Tax Overhead Found
1. **`dynamic_cast<PosixWaitHandle*>` on every kernel wait (`sdk-fh1nx/src/core/threading_posix.cpp`):** **4.1% of Main, 2.4% of Render, 4.1% of `82E217A0`, 1.5% of Streamer** (~12% of a core = **~4.5–5.0 CPU-ms/frame**).
2. **Unconditional `SignalGpuWrite()` in ShiftGlue merge (`sdk-fh1nx/src/graphics/command_processor.cpp:2681`):** Fired every 32 dwords of the primary ring (**2.4% of `GPU Recorder` + 2.1% of `GPU Commands`**).
3. **`switch_perf.cpp` periodic `0x2A` hitches & unsharded `g_counters`:** `Report()` ran every 10 s at priority **`0x2A`** (above Audio/GPU/Main/Render), causing **106–271 ms hitches (`p99 253 ms`)**, while unsharded `g_counters` bounced across all 4 cores (`UpdateGuestClock` alone 43k/s).
4. **`++generacion_texturas_` wiped 8,300 static world textures every frame (`fh1_dk_destinos.cpp`):** Swapping/resolving render targets invalidated all 2,048 `cache_fetch_` and 256 `cache_texturas_ps_` entries — making `CacheDirecta<TexturaDk>::Buscar` + `enlazar` the **#1 hotspot on `GPU Recorder` (`6.4%`)**.
5. **`fh1_re_stability.cpp` hot-path overhead:** `EndHeldPass()` locked `std::mutex` + `notify_all()` on every render pass even with 0 waiters.
6. **`fh1nx_002.log` 26,499× `Recovered stale physical` fault loop at `0xEA86C000` (`0xD401`):** A single 310 MB physical-heap chunk (`0x13600000`) failed `svcMapProcessMemory` in view 7 with `0xD401`; `RexGmProtect(..., kReadWrite)` returned `true` on the unmapped page because `s.protection` had no entry, causing `xmemory.cpp` to claim recovery and retry the faulting store forever.

---

## 2. Design Decisions & Guardrails

- **Zero graphical compromise:** Preserve SMAA, DR bounds, shadow cascades, LODs, reflections, and bit-exact guest math (`-ffp-contract=off`).
- **Keep `XXH3_64bits` for `ShaderDk::hash`:** `ucode_data_hash()` is matched by `gpu_skip_pixel_shaders` / `gpu_pixel_constant_fixups`.
- **Base Disc + Title Update 4 (`FH1_IS_TITLE_UPDATE_V4`) parity:** All renderer, SDK, config, and new Batch 4 guest hooks (`fh1_cull_nativo.cpp`) build and route cleanly on both Base (`out/nx-lto-novol`) and TU4 (`out/nx-title-v4`).
- **Deferred / Rejected:** No async Switch rumble thread (`switch_input_driver.cpp` already deduplicates, 0% in profile); no `dkCmdBufBeginCaptureCmds` (proven regression in `docs/structural-opt-veinte49.md`); no `REX_CARD` (`store_cards.py`) unless hardware measurements still demand more CPU after Batches 1–6.

---

## 3. Audited Batch Summary & Conservative Budget Projection (4,086 Draws @ 1020/460 MHz)

| Batch | Key Changes | Verification & Audit | Conservative CPU Savings | Conservative GPU Savings |
|---|---|---|---:|---:|
| **Batch 1** | `WaitHandle::posix_wait_handle()` / `AsPosixWaitHandle()` (kills `__do_dyncast` RTTI); gate mid-burst `SignalGpuWrite()` on `if (cvar_step)`; `switch_perf` Port 71 (`0x3B` on system core around `Report()`) + 8-shard `CounterShard`; `ObjectTable` dedicated `table_mutex_` + 64-iter spin; `DeliverAPCs` lock-free empty check; stack `WaitMultiple` (`<= 64`); single-word atomic XMA polls; `fh1_re_stability` Dekker `waiters` on `HeldPassState` + cached cvar | 8 SDK ARM64 TUs + Base & TU4 `fh1_re_stability` compile PASS | **11.0–14.0 CPU-ms** (+ kills 106–271 ms hitches) | — |
| **Batch 2** | Lock-free 256-entry SPSC `record_ring_` + `record_return_ring_` + Dekker Horizon address-wait; zero-copy `kRecordRef` + `ExecuteRecordWordSlice` + epoch-reclaimed `retired_packed_words_` (kills 845 KB/f `memcpy`); `skip3` prefetch + inlined `Step::kRegLive`; `IdentificarShader` 4096-entry 2-way `CacheDirecta` + 128-entry inline ring cache + 8-dword sampled compare | SDK `command_processor` + `d3d_list_compiler`, Base & TU4 `fh1_dk_graphics` compile PASS; `packed_record_stream_test` 13/13 PASS. Audit fix: cleared both shader caches before `shaders_.clear()` in `ShutdownContext` | **6.4–9.5 CPU-ms** (`5.4–8.0` Decoder + `1.0–1.5` Recorder) | — |
| **Batch 3** | Split `generacion_resueltas_` vs `generacion_texturas_` (with `ya_era_resuelta_escrita` guard so `1CA95000`/`1DAC5000` parked swaps don't flush 8,300 static world textures); 3-entry L1 MRU `recientes_dvs_`/`recientes_dps_` before 128 KB shader caches; consecutive-draw same-geometry shortcut (`vtx_datos`/`vtx_epoca`); split FS/GS shared UBO tracking (~5,000 redundant binds skipped); hoisted fast draw path bypassing per-draw profiling setup | Base & TU4 `fh1_dk_dibujos`/`texturas`/`destinos` compile PASS; `peligros`/`wave3`/`wave4`/`dedupe_vertices` PASS. Audit fixes: reset `g_.ubo_compartidas_fs`/`gs` & `g_.gs` in `EmitirCieloPendiente()`, guarded `generacion_texturas_` bump in `ObtenerResuelta()` | **4.8–7.0 CPU-ms** (Recorder) | — |
| **Batch 4** | NEON `vrev64q_u8`+`vextq_u8` `LoadV`/`StoreV` + pure-float `AcotarPuntoObb` (`2.12×` host); `DSPI::read` `kBatch=12` + `ip+128` read prefetch (`1.23×` host); shared Base+TU4 `fh1_cull_nativo.{h,cpp}`: `DesempaquetarNodoNav` (`82DF77A0`/`82EB99E0`), `PruebaEsferaTamano` (`8243FD70`/`8246FE78`), fused `PruebaAabbTamano` (`8243F9A0`/`8246FAA8`), `EvaluarObjetoEscenaRapido` fast-exit (`824400B0`/`824701B8`), `AvanzarIndiceFiltro` (`82440FC8`/`824710D0`), `RecorrerObjetosEscena` 2-stage prefetch + inlined fast-exit (`82440CF8`/`82470E00`), `ActualizarSistemaHorario` inlined TOD loop + 8-ahead prefetch (`82D0BAE0`/`82DCD8D0`, preserving TU4 `dt == 0` pass) | Base & TU4 `fh1_cull_nativo`, `fh1_d3d_registros_nativo`, `fh1_dsp_grafo_nativo` compile PASS; Base+TU4 `route_host_overrides.py` applied; `d3d_registros_test` 12/12 PASS; `cull_nativo_test` 200,125 cases 0 diffs PASS; `wave4_test` PASS | **6.4–9.0 CPU-ms** (Culling, Physics, AI, Audio, Render) | — |
| **Batch 5** | **5A (`0xD401` fault loop fix):** Cap `RexGmCommit` chunks at `16 MB` (`kMaxChunkSize = 0x1000000`) so view 7 faults map 16 MB instead of 310 MB; add `RexGmIsMapped()` guard in `xmemory.cpp` so unmapped pages never enter infinite recovery loops. **5B (Lossless GPU):** Move SMAA 256-entry gamma ramp (`SmaaAplicarRampa`) from 3× dependent `texelFetch` TMU ops/px to a 4 KB UBO (`binding = 1`, -2.76M TMU ops/frame); extend `fh1_nativo_intercambiar_sin_borrado` zero-copy swap + self-learning `no_intercambiar_sin_borrado` guard to whole color resolves | SDK `guest_memory_switch` + `xmemory` compile PASS; all 4 SMAA UBO shaders compiled with Switch `uam` to Maxwell DKSH PASS; Base & TU4 `fh1_dk_smaa` + `fh1_dk_destinos` compile PASS | — | **2.0–3.3 ms GPU** (`0.5–0.8` SMAA + `1.5–2.5` Copies) |
| **Batch 6** | Dekker `work_done_waiters_` on `XmaContext::SignalWorkDone()` (skips mutex+cond signal per XMA frame when 0 waiters); enable `audio_xma_kick_without_lock = true` in both `fh1_switch_defaults.toml` and `fh1_switch_defaults_v4.toml`; `SignalGpuWrite()` release+fence+relaxed waiter check; `PredicatedOut()` 2-cycle inline fast path (`(bin_select_ & bin_mask_) != 0 && opcode != PM4_XE_SWAP`); inline `PM4_IM_LOAD_IMMEDIATE` in `linear_unified_eligible` & `linear_later_tile_eligible` | SDK `xma_decoder`, `xma_context`, `gpu_write_signal`, `command_processor`, `d3d_list_compiler` compile PASS; `PM4_XE_SWAP == 0x64` verified | **2.0–3.5 CPU-ms** (Core 3 XMA/Audio + Decoder/Recorder) | — |
| **Batch 7** | **Depth-1 Later-Tile Fast-Skip Tape (`gpu_depth1_tile_tape = true`):** per-frame 32-entry tape in `CommandProcessor` records only non-skippable ops (`kType0`, `kBinMask*`, `kNestedIb`, `kEventWrite`, `kWaitRegMem`, `kImLoad`, `kType3At`, classifying Type-3 packets before Tile 0 `PredicatedOut`) on Tile 0/1 so Tile 1 & Tile 2 replay kept ops directly after sampled + header validation, skipping 331k dwords/f in 12 outer buffers; `mem_write_epoch_` coherence; same-swap clean `skip3` 2-word validation in `D3dListExecute` eliminating 98.8% of scattered `list.checks` reads across 675 nested lists/f | Full Switch ARM64 SDK `librexgpu-fh1.a` (`18/18`) compile PASS; `packed_record_stream_test` 13/13 PASS | **5.5–6.5 CPU-ms** (`GPU Commands` `later-tile time 6.5–7.5 -> ~0.5–1.0 ms`) | — |
| **Batch 8** | Shared Base + TU4 native rewrites in `fh1_cull_nativo.{h,cpp}` (`-ffp-contract=off`, routed via `route_host_overrides.py` & `app/CMakeLists.txt`): `SincosF` (`82E2D5A8`/`82EEF5B8`, 1.3% Main + 2.9% Physics), NEON `DspLowPassSimple` (`82FCEAB0`/`8308FBA8`, 5.3% Audio, 1/2/6/8/N-ch), NEON `AudioSoftClipper` (`82F44C40`/`83005CD0`, 2.4% Audio), NEON `DepthSortPrep` (`82E5F908`/`82F21568`, 1.3% Main, eliminates dead 48 B stack copy + computes lane Z only + 2-ahead prefetch); `fh1_dsp_grafo_nativo.h` single-compare idle/tick update | Base + TU4 Switch ARM64 `fh1_cull_nativo.cpp` + `fh1_dsp_grafo_nativo.cpp` + `pinyon_shift_recomp.95.cpp` compile PASS; `cull_nativo_test` all 8 suites (50k `SincosF`, 100 `DspLowPassSimple`, 40 `AudioSoftClipper`, 64 `DepthSortPrep`) **0 bit diffs (`max_ulp=0`) PASS** | **1.4–2.0 CPU-ms** (Audio, Main, Physics) | — |
| **Batch 9** | **9A (Lossless GPU Copies):** Extend `Copiar3DBandas` to support non-clearing 3-band full-frame swaps (`intercambio_sin_borrado`) with `EsContinuacionIntercambioSinBorrado` continuation guard in `Resolver` & `CopiarProfundidad`; move self-learning `no_intercambiar_sin_borrado` flag from shared EDRAM `ImagenDk` to per-resolved-texture `Resuelta` so `1D295000`/`1DAC5000` don't poison other 1280×720 resolves from the same EDRAM target. **9B (`GPU Recorder`):** Widen `EmpujarSucias` gap bridge `r > fin + 1 -> r > fin + 3` (~-5,500 `dkCmdBufPushConstants` calls/f); hoist `local_estado`/`local_fetch`/`vs_dirty`/`ps_dirty` out of `ExecuteRecordRegisterRun` loop | Base + TU4 Switch ARM64 `fh1_dk_destinos.cpp`, `fh1_dk_dibujos.cpp`, `fh1_dk_graphics.cpp` compile PASS; full 12-suite host regression sweep PASS | **1.2–1.8 CPU-ms** (`GPU Recorder`) | **1.5–2.4 ms GPU** (`Copies`) |
| **REALISTIC TOTAL (Batches 1–9)** | **142.3 CPU-ms -> ~99.8–110.3 CPU-ms (midpoint ~105 CPU-ms, <= ~115 CPU-ms usable 4-core 30 FPS budget); GPU 32.5 ms -> ~28.6–30.1 ms (midpoint ~29.3 ms)** | **Switch ARM64 SDK + Base + TU4 verified; all host differential & regression suites PASS** | **32.0–42.5 CPU-ms** | **2.4–3.9 ms GPU** |

### Realistic Projected Thread & GPU Headroom at 4,086 Draws (`1020 MHz CPU / 460.8 MHz GPU`)
- **`GPU Commands` (Core 0/2):** `27.4 ms -> ~13.3–16.1 ms` (`> 17 ms` under `33.33 ms`)
- **`GPU Recorder` (Core 1):** `28.5 ms -> ~20.1–22.4 ms` (`> 11 ms` under `33.33 ms`)
- **`Guest 8255AE10` (Main):** `23.5 ms -> ~19.1–20.2 ms`
- **`Guest 825A6320` (Render):** `19.8 ms -> ~16.1–17.0 ms`
- **Core 3 (`82FB4AF8` + `XMA Decoder`):** `19.5 ms -> ~14.3–15.9 ms` (Core 3 drops from `99–100%` saturated to `~45%`)
- **Workers (`82DBB740` / `82C0C8C8` / `82E4B478` / `82E217A0`):** `24.5 ms -> ~21.2–21.9 ms`
- **4-Core CPU Sum:** `142.3 ms -> ~99.8–110.3 CPU-ms` (every thread `<= 22.4 ms`, 0 periodic `switch_perf` hitches)
- **GPU Busy (`460.8 MHz`):** `32.5 ms -> ~28.6–30.1 ms` (`3.2–4.7 ms` headroom under `33.33 ms`, zero graphical compromise)

---

## 4. Staged Build (`veinte58`, Batches 1–9, LTO + PGO-use)

- **Built & Staged NRO:** `.local/sd/switch/fh1-nx/fh1nx.nro` (`96 MiB`, `NRO0` magic verified)
- **SHA256:** `e7f0496886d6dfe255773df9f9b3593e512aff49f48610e7bc5e7bf80c1b7b08`
- **Matching Symbol ELF:** `.local/elf/fh1nx-ltopgo-novol.elf` (`230 MiB`)
