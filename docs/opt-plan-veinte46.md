# FH1-nx Optimization Plan — `veinte46` (2026-11-24)

## Goal & Hard Constraints

- **Target:** Exceed **locked 30.0 FPS** (`<= 33.3 ms/frame`) with real-hardware headroom across normal free-roam/racing (`800-2,500` draws) and push heavy `2,500-3,900` draw races to `25-30 FPS` with zero periodic or DR-induced stutters.
- **Zero Picture Quality Compromise:** DR floor remains `>= 0.85` (`fh1_dk_dr_min = 0.85`), SMAA stays on, no LOD/draw-distance/shadow/foliage/math cuts.
- **Zero Game/Logic/Sync Compromise:** Exact PM4 register/memory/interrupt/fence/query semantics, strict thread safety under `gpu_record_thread = true`, zero audio underruns.
- **Audit-First Workflow:** Implement and audit in two verified batches (host unit tests + Switch AArch64 `-fsyntax-only` + `git diff` review) before full LTO build, ELF self-loop check, NRO magic check, TOML validation, and staging.

## Why `Latest 45` (`veinte45`) Fell Short of 30 FPS

In `Latest 45`, true GPU busy time is **already below 33.3 ms across >90 % of gameplay** (`26.0 ms` at 800-1,499 draws, `26.6 ms` at 1,500-1,999, `29.0 ms` at 2,000-2,499, `33.5 ms` at 2,500-3,499, `35.9 ms` at 3,500-3,879), and the 60-second `204-1,205 ms` freezes are 100 % gone. Yet FPS stayed at `26.6 / 25.5 / 24.0 / 21.4 / 18.8` with **`GPU idle = 11.9-17.4 ms/frame`** due to four exact, log-and-stack-proven CPU/scheduling bottlenecks:

1. **Depth-0 `CacheMosaico` Hijack (CRITICAL BUG in `veinte45`):** Allowing `0x0F01` + `PM4_INTERRUPT` made Depth-0 rotating primary-ring segments pass `EscanearBufferMosaico` and set `capturando_ = true`, which disabled `CacheMosaico` for all ~640 nested Depth-1+ static display lists (`replaced`: `3,389,463 -> 36`; `later-tile time`: `11.35-14.80 ms/frame`; `GPU Commands` peaked at `102.4 %` decoding `91,856` Type-0 packets = `20.8 ms/frame` 3x over).
2. **Priority Inversion & Core-1 Contention:** Setting `Guest 825A6320` to `0x2C` (equal to `GPU Commands` and `GPU Recorder`) exploded `the game's fence waits` from `0.00 -> 7.80 ms/frame` (`p95 39.8 -> 56.0 ms`), reproducing Section 26's FIFO inversion. Simultaneously, `GPU Commands` (`0x2C`, `mask 0x7`) could schedule onto Core 1 and FIFO-block `GPU Recorder` (`0x2C`, pinned exclusively to Core 1 `mask 0x2`).
3. **DR Gap-Budget Step-Up Oscillation:** `Decidir` stepped `0.85 -> 0.875` whenever `Prevision <= 30.5` and `cuadro_ms <= 34.5` even with `hueco_ms = 8-13 ms`, immediately violating `PresupuestoEfectivo` (`33.0 - hueco_ms = 20-24 ms`) and oscillating back down 2-4 s later (5 times, including a `114 ms` hitch at `12:11:13`).
4. **Symbolized `GPU Commands` + `GPU Recorder` Hotspots:**
   - `GPU Commands` wait stacks: `record_mutex_` contention in `PublishRecordBatch` (`183.9`), `EVENT_WRITE_SHD` (`80.9`), and `RecordLagGuard` (`36.7`, locking `record_mutex_` 29x/frame with `0` waits), plus `std::function` heap allocations (`> 16 B` captures) on `EVENT_WRITE_SHD` and `XE_SWAP`.
   - `GPU Recorder` CPU stacks (`33.9 ms` at 3,800 draws): `RecordThreadMain` calling `steady_clock::now()` twice per batch (~400 syscalls/frame), `AlmacenGeometria::Buscar` out-of-line `Consultar` + `NuevoTrabajo` `lote` allocation + `BarrerIncremental` `_M_erase`, 4-slot `ShaderDe` cache thrashing, 512-slot `cache_fetch_` conflict misses into `PrepararTextura::VistaDe`, and unconditional `EmpujarCompartidas` scans.

---

## Batch 1 — Decoder Later-Tile Recovery, Linear Fast Path, Scheduling & DR Stability

### 1A. Restrict `CacheMosaico` to Nested Depth-1+ Display Lists
- **Files:**
  - `sdk-fh1nx/include/rex/graphics/command_processor.h`: expose protected `uint32_t trace_ib_depth() const { return trace_ib_depth_; }`.
  - `FH1-nx/app/src/fh1_dk_graphics.cpp`: in `Deko3dCommandProcessor::ExecuteIndirectBuffer`, gate `CacheMosaico` lookup/capture on `trace_ib_depth() >= 1` (nested display lists only; Depth-0 segments call `CommandProcessor::ExecuteIndirectBuffer` directly without setting `capturando_ = true`, running `EscanearBufferMosaico`, or evicting static display lists).
- **Correctness:** Depth-0 segments are rotating per-frame ring slices that contain resolves and nested `INDIRECT_BUFFER` dispatches. Leaving `capturando_ == false` for Depth-0 restores 100 % of Depth-1+ static display-list hits while retaining `veinte45`'s 4-way set-associative `(bin_select_, bin_mask_)` separation, `0x0F01`/`PM4_INTERRUPT`/`PM4_EVENT_WRITE_ZPD` support, and zero `clear()` stalls.
- **Expected Gain:** `-8 to -13 ms/frame` on `GPU Commands` (`later-tile time` drops from `11.4-14.8 ms` to `< 2.5 ms`).

### 1B. Tight Linear Pointer Later-Tile Fast Path for Depth-0 Segments
- **Files:** `sdk-fh1nx/src/graphics/command_processor.cpp` (`ExecuteIndirectBuffer`).
- **Design:** When `trace_ib_depth_ == 1` (Depth-0 outer segment) and `later_tile_skip_ >= 3` with no debug/capture/timing/census hooks active, execute a tight linear pointer loop (`const uint32_t* p` to `end`) whenever `SkipModeFast() == 3`:
  - Inline-skip `0` / Type-2 NOPs, skippable Type-0 runs (`D3dCensusSkippableRange(..., 3)`), coalesced non-writeback `SCRATCH_REG0..7` single writes, predicated-out Type-3 packets, `SET_BIN_MASK_LO/HI`, skippable `SET_CONSTANT*`/`LOAD_ALU_CONSTANT`/`SET_SHADER_CONSTANTS`, and non-copy `DRAW_INDX`/`DRAW_INDX_2` (`++untile_skipped_draws_`; `++ib_stats.decoded_draws`).
  - Inline-dispatch `INDIRECT_BUFFER`/`INDIRECT_BUFFER_PFD` directly to virtual `ExecuteIndirectBuffer` (hitting `CacheMosaico` for Depth 1+!).
  - Inline-defer `IM_LOAD`/`IM_LOAD_IMMEDIATE` into `d3d_skipped_load_` (exact match to `ExecutePacketType3_IM_LOAD` when `SkipModeFast() >= 2`).
  - Sync `reader` and fall back to `ExecutePacketType0`/`Type1`/`Type3` for any kept/control/resolve/wait/event/interrupt packet, then re-sync `p` and re-check `SkipModeFast() == 3`.
- **Correctness:** Every handled packet performs the exact same state and counter updates as `ExecutePacketInline`, and any packet capable of changing `window_y`, `bin_select_`, `RB_MODECONTROL`, `SCRATCH_UMSK`, or producing CPU-visible side effects executes through the full standard handler.
- **Expected Gain:** `-2 to -4 ms/frame` on Depth-0 later-tile overhead.

### 1C. Fix Thread Priority Inversion & Core-1 Decoder/Recorder Separation
- **Files:**
  - `FH1-nx/app/fh1_switch_defaults.toml` & staged `.local/sd/switch/fh1-nx/fh1nx.toml`: change `switch_guest_priority_entries` from `"8255AE10:2B,825A6320:2C,82FB4AF8"` to **`"8255AE10:2B,825A6320:2D,82FB4AF8"`**.
  - `FH1-nx/app/src/fh1_dk_graphics.cpp`: in `SetupContext()`, when `gpu_record_thread` is active and `fh1_hilo_decodificador_nucleo < 0`, restrict `GPU Commands` to `RexSwitchAppCoreMask() & ~(1u << fh1_hilo_comandos_nucleo)` (Cores 0 & 2, `mask 0x5`) via `RexSwitchSetCurrentThreadMask(__builtin_ctz(mascara), mascara)` so `GPU Commands` (`0x2C`) can NEVER schedule onto Core 1 and FIFO-block `GPU Recorder` (`0x2C`, pinned exclusively to Core 1 `mask 0x2`).
- **Correctness:** Strict priority order `Main (0x2B) > Decoder (0x2C, Cores 0/2) & Recorder (0x2C, Core 1) > Render (0x2D, Cores 0/1/2) > Background Workers (0x3B, Cores 0-3)`, while audio stays isolated on Core 3 (`XMA 0x2B`, `Mixer 0x2D`). Zero starvation, zero FIFO blocking between Decoder & Recorder, eliminates the `5.2-10.4 ms` fence-wait explosion.

### 1D. Gap-Aware DR Step-Up Guard & Longer Post-Change Settle Window
- **Files:**
  - `FH1-nx/src/renderer/fh1_dk_dr.h`: in `Decidir()`, require `e.hueco_ms <= 0.0 || (e.cuadro_ms <= 34.0 && prev_subida + std::min(e.hueco_ms, 15.0) <= 33.0)` before starting/completing a step-up.
  - `FH1-nx/src/renderer/fh1_dk_destinos.cpp`: increase post-change EMA settle skip `dr_cuadros_tras_cambio_` from `3` to `8` frames so target-recreation spikes never corrupt `dr_cuadro_ms_` or `dr_hueco_ms_`.
  - `FH1-nx/tools/tests/dr_test.cpp`: add unit tests covering the exact `Latest 45` `0.85 -> 0.875 -> 0.85` trace and verifying legitimate step-ups still occur when headroom exists.
- **Expected Gain:** Zero `0.85 <-> 0.875` oscillation hitches.

### Batch 1 Audit Gate
- Run host unit tests (`run_dr_test.sh`, `run_cache_mosaico_test.sh` if present, all `tools/tests/run_*.sh`).
- Switch AArch64 `-fsyntax-only` compile check on every modified `.cpp` in both `sdk-fh1nx` and `FH1-nx`.
- Full `git diff` review of Batch 1 before starting Batch 2.

---

## Batch 2 — Lock-Free Record Sync, Zero-Alloc Fences/Swaps & `GPU Recorder` Hotspots

### 2A. Lock-Free `RecordLagGuard`, Zero-Alloc `kRecordEventWriteShd`/`kRecordXeSwap`, Fast Batch Timing
- **Files:** `sdk-fh1nx/include/rex/graphics/command_processor.h`, `sdk-fh1nx/src/graphics/command_processor.cpp`, `sdk-fh1nx/src/graphics/d3d_draw_path.cpp`.
- **Changes:**
  1. Make `record_completed_` an `std::atomic<uint64_t>` (`fetch_add(1, release)` under `record_mutex_` in `RecordThreadMain`); in `RecordLagGuard()`, fast-check `record_published_ - record_completed_.load(acquire) <= decode_time_max_lag_` lock-free before ever acquiring `record_mutex_` (eliminates 29 mutex locks/frame in the 100 % common non-waiting path).
  2. Add inline plain-data record entries `kRecordEventWriteShd` (5 words: tag, address, data_value, number lo/hi) and `kRecordXeSwap` (4 words: tag, ptr, width, height) in `RecordBatch::words`, eliminating `std::function` heap allocations (`_malloc_r`/`_free_r`) on every fence and swap.
  3. Replace `steady_clock::now()` around `ExecuteRecordBatch` in `RecordThreadMain` with `DecodeTimingTick()` (`mrs cntpct_el0` on AArch64, converted via cached tick-to-ns multiplier), eliminating ~300-400 clock syscalls/frame in `RecordThreadMain`.
  4. Align `D3dDrawIssue` batch flush threshold (`d3d_draw_path.cpp:456`) from `32` to `64` draws to match `ExecutePacketType3Draw`, halving `PublishRecordBatch` lock traffic during D3D-described draw bursts.

### 2B. `AlmacenGeometria` Inline Hit Fast Path & Zero-Alloc Maintenance
- **Files:** `FH1-nx/src/renderer/fh1_dk_geometria.h`, `FH1-nx/src/renderer/fh1_dk_geometria.cpp`.
- **Changes:**
  1. Inline the `rapida_` direct-mapped lookup + in-epoch (`e.epoca == epoca_`) / trusted-interval (`e.tam && fotograma_ <= e.confiar_hasta`) hit check directly in `AlmacenGeometria::Buscar()`, eliminating out-of-line `Consultar()` calls for >90 % of the ~2,443 geometry lookups/frame (`fh1_dk_geometria.h:115-116` was the #1 inner hotspot in `RenderDk::Dibujar`).
  2. Replace local `std::vector<std::pair<uint32_t, uint32_t>> lote;` in `NuevoTrabajo()` and `BarrerIncremental()` with reusable member `lote_trabajo_` (zero per-work heap alloc/free).
  3. Avoid unnecessary `tabla_.erase(clave)` heap frees during `BarrerIncremental()` when `tabla_.size() < 40000` (only reap expired empty entries when the table grows large, eliminating `_M_erase` / `_free_r` spikes on `IssueSwap`).

### 2C. `RenderDk` Cache Sizing & `EmpujarCompartidas` Fast Skip
- **Files:** `FH1-nx/src/renderer/fh1_dk_render.h`, `FH1-nx/src/renderer/fh1_dk_dibujos.cpp`.
- **Changes:**
  1. Expand `ultima_busqueda_` in `RenderDk` from `4` slots (`>> 62`) to **`64` slots (`>> 58`)** per kind (`ShaderDe` conflict misses were ~60 weight in `GPU Recorder`).
  2. Expand `cache_fetch_` from `512` to **`2048` slots** (reduces conflict misses re-entering `PrepararTextura::VistaDe`, ~83 weight in `GPU Recorder`).
  3. Add a fast `memcmp` guard in `EmpujarCompartidas` over the small fixed header ranges (`kRangosCompartidas`) before invoking word-by-word `EmpujarDiferencias` (skips per-word loop and branch overhead when shared header state is unchanged between draws).

### Batch 2 Audit Gate
- Run ALL host unit test suites in `FH1-nx/tools/tests/` (including `run_dr_test.sh`, `run_geometria_test.sh`, etc.).
- Switch AArch64 `-fsyntax-only` compile check on every modified `.cpp` across both repos.
- Complete `git diff` audit across both `sdk-fh1nx` and `FH1-nx`.

---

## Build, Verification & Staging Gate (ONLY after Batch 1 & Batch 2 audits pass)

1. Build `ninja -C /home/kaze/Port/FH1-nx/out/nx-lto-novol fh1nx` (reusing existing build dir; track PID cleanly if link exceeds 600 s).
2. Run `python3 tools/find_self_loops.py` on `out/nx-lto-novol/fh1nx.stripped.elf` (must confirm 0 self-loops in recompiled functions).
3. Verify `NRO0` magic header of `out/nx-lto-novol/fh1nx.nro` and parse both `app/fh1_switch_defaults.toml` and `.local/sd/switch/fh1-nx/fh1nx.toml` with Python `tomllib`.
4. Stage `fh1nx.nro` and updated `fh1nx.toml` to `/home/kaze/Port/FH1-nx/.local/sd/switch/fh1-nx/` and verify SHA-256 checksums.
