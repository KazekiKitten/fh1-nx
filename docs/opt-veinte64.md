# FH1-nx `veinte64` — Locked 30 FPS Bottleneck Root-Cause Fix (Stock 1020 MHz CPU / 460.8 MHz GPU)

## Forensic Diagnosis of `veinte63` Hardware Logs

Analysis of the `veinte63` Switch hardware logs (`logs/logs/fh1nx_001.log`, `fh1nx_003.log`, `rex/rex_profile.log` across all 52 active gameplay intervals, `rex/rex_stderr.log`, and decompressed `deko3d_glsl.bin`) identified why **low-draw open-road scenes still dipped to 18–20 FPS** while **heavy 3,200–4,300-draw races hovered around 23–25 FPS**:

1. **Priority Inversion + 3-Core Overload (`Cores 0–2` at `285–295%` while `Core 3` sat `56%` IDLE):**
   - After `veinte63`'s Core 3 audio optimizations, Core 3 used only **`43.7%`** (`FMOD Mixer 20.9% + FMOD2 12.1% + XMA 9.8% + Audio Worker 0.9%`), and Core 1 (`GPU Recorder`) used only **`53.5%`**.
   - Meanwhile, Cores 0 & 2 + `mask 0xF` workers were saturated (`285–295%`):
     - `Guest 82E4B478` (Asset Streamer / LZX, `0x3B`) averaged `19.1%` and **burst to `30–42%`** while driving down low-draw open roads.
     - Frame-critical event-driven job workers (`Guest 82C0C8C8` physics x11 at `16.2%`, peak `34%`; `Guest 82DBB740` scene cull x2 at `8.5%`, peak `17%`; `Guest 82589AE8` anim/render at `6.6%`) shared the exact same lowest `0x3B` bucket as the background asset streamer, causing `Guest 8255AE10` (Main, `41.5%` blocked waiting on physics) and `Guest 825A6320` (Render, `9.4%` blocked waiting on scene cull) to stall behind streaming bursts even at `1,914 draws` (`p95 = 53.2 ms` / `18.8 FPS` at `23:16:46`).
2. **Opaque Early-Z Blocked on ~99% of Scene Draws by Stencil Gate (`GPU 30–33 ms`):**
   - Decompressing `deko3d_glsl.bin` (`BDKG v1`, `2,039` PS) confirmed **`2,004 / 2,039` (`98.3%`)** have zero intrinsic `discard`, zero `gl_FragDepth`, zero SSBO/image writes, and declare `SPIRV_CROSS_CONSTANT_ID_909` (with all `909=1` variants already precompiled in `veinte63`'s 13,221-entry `shadercache_dksh.bin`).
   - Yet `fh1nx_003.log` showed only **`1`–`15` Early-Z draws/frame** out of `3,219` because `(!(control_profundidad & 0x1) || stencil_inerte)` sat on the outer `if` in `RenderDk::Dibujar`, blocking Early-Z on FH1's entire main opaque pass (which has active stencil).
3. **`AlmacenGeometria::DevolverLote` Full-Vector `std::sort` (`1.14%` of a Core on `GPU Recorder`):**
   - Called `std::sort` over the entire already-sorted `libres_` free-run vector every frame from `BarrerIncremental()` (even for 1 block) and ~2.5×/frame from `NuevoTrabajo()`.
4. **`sub_82D145B8` (`4.23%` of a Core, 167K calls/s) Live Re-Verification & 1.2s Main-Thread SD-Card Log Flush:**
   - Despite **0 differences across 46.4M hardware calls**, `fh1_fisica_nativo.cpp` still ran `LotePara`, `ComenzarRapida`, 1-in-4096 live re-verification (`40×/s`), and `REXLOG_INFO` SD-card flushes every 200,000 calls (**every 1.2s on Main**).
5. **`D3dListExecute` (`11.18%`) & `IdentificarShader` (`3.18%`, 44.89M by-bytes calls):**
   - `kOpShaderInline` broke `Chunk::kWords` zero-copy slices; `end_regs` flushed across every `kFloatConst`/`kShaderGuest`/`kBinMask` boundary; `skip3` and `ReplayDepth1TileTape` re-hashed inline shaders repeatedly.
6. **Double Critical Section Lock in `ProcesarEstadoStreamerRapido` (`sub_82E49C08`, `1.54%` on `82E4B478`):**
   - Actionable `(b40 == 0, b41 == 4)` requests unlocked `req+4` CS and fell through to `__imp__sub_82E49C08`, immediately re-locking the exact same CS.
7. **Switch Clock Atomic Counter Contention & Cold `.text` Layout:**
   - `REX_SYS_COUNT(kClockCall, 1)` executed cross-core `RexSwitchPerfAdd` atomics on every `UpdateGuestClock`/`QueryGuestSystemTimeOffset` call (tied #1 PC on `82E4B478`).
   - Refactored helpers `ResolverRanuraFetchLento` (`0x3bcfb60`, 60 MiB cold), `EnlazarTexturas` (`0x3bd6dd0`, 60 MiB cold), `EmpujarSucias` (`0x7a5a70`, 7.6 MiB cold), and `sub_82C0D070` (`0x3444d54`, 52 MiB cold) were missing from `app/hot_functions.ld`.

---

## Implemented Changes (`veinte64`)

| Area | Files | Change |
|---|---|---|
| **Scheduler & Core 3 Offload (Base + TU4)** | `app/fh1_switch_defaults.toml`, `app/fh1_switch_defaults_v4.toml`, `.local/sd/switch/fh1-nx/fh1nx.toml` | Offloaded `82E4B478` (Asset Streamer) + `82E4B3A0` (Streamer IO) to Core 3 at `0x3B` (`switch_system_core_entries = "82BAF5C8:2F,82E4B478:3B,82E4B3A0:3B"`, TU4: `"82C6DD70:2F,82F0CF00:3B,82F0CE28:3B"`). Promoted verified 100% event-driven job workers (`82C0C8C8:30:all`, `82DBB740:30:all`, `82589AE8:31:all`; TU4: `82CCC368:30:all`, `82E7D408:30:all`, `826000A0:31:all`) strictly below `Main (0x2B)`, `Decoder/Recorder (0x2C)`, `FMOD (0x2D)`, `Render (0x2E)`, and `FMOD2 (0x2F)`, and above `0x3B` background work. |
| **Opaque + Stencil Early-Z Unlock** | `src/renderer/fh1_dk_dibujos.cpp` | Lifted the outer stencil gate strictly for zero-discard, zero-`gl_FragDepth`, zero-alpha-test/A2C (`compartidas[kPalabraFuncionAlfa] == 7u`), zero-blend-skip (`escribe_z_dibujo \|\| (control_profundidad & 0x1)` guarantees `SaltoDeMezcla == 0`) shaders under hot-reloadable `fh1_dk_z_temprana_opacos`. Added `[[gnu::hot]]` to `ResolverRanuraFetchLento` and `EnlazarTexturas`. |
| **Geometry Free-List Merge** | `src/renderer/fh1_dk_geometria.{h,cpp}` | Replaced `DevolverLote`'s full-vector `std::sort(libres_)` with direct `Devolver()` for `<= 8` items and `O(k log k + N)` sort-batch + two-pointer merge/coalesce into reusable `libres_tmp_`/`lote_ordenado_` buffers (zero heap alloc/free in steady state; also reused `lote_trabajo_` in `Desalojar`). |
| **Decoder / PM4 / Clock Hot Paths** | `sdk-fh1nx/src/core/clock.cpp`, `include/rex/graphics/command_processor.h`, `src/graphics/command_processor.cpp`, `src/graphics/d3d_list_compiler.{h,cpp}`, `app/src/fh1_dk_graphics.cpp` | Compiled out `REX_SYS_COUNT(kClockCall, 1)` on `#if !defined(__SWITCH__)`; packed `kOpShaderInline` (`kRecordLoadShader(kIdentifiedLoad)`) directly into `Chunk::kWords` with per-chunk dedupe; coalesced `end_regs` across disjoint `kFloatConst`/`kShaderGuest`/`kBinMask`/chunk splits; skipped dead `PM4_EVENT_WRITE` in packed stream; added swap+epoch-guarded `Shader*` caching in `skip3` and `ReplayDepth1TileTape` (`FlushSkippedShaderLoads` fast-emits `pre_identified`); unrolled `HuellaCrc128Shader` to 16 dwords with prefetch. |
| **Zero-Overhead Physics Fast Path** | `app/src/fh1_fisica_nativo.cpp` | After 512/512 verified warmup calls pass with 0 differences in `modo == 1`, logs once and enters a zero-bookkeeping fast path (no per-call counters, no 1-in-4096 live re-verification, no 1.2s Main-thread SD-card `REXLOG_INFO` flush). `modo == 2` full verification and 512-call warmup guard remain 100% intact. |
| **Single-CS Streamer Dispatch** | `app/src/fh1_streamer_nativo.h` | Implemented actionable `(b40 == 0, b41 == 4)` dispatch directly under the same `RtlEnterCriticalSection(req+4)` acquisition in `ProcesarEstadoStreamerRapido` (matches `pinyon_shift_recomp.204.cpp:27238-27287` bit-for-bit, zero double lock). |
| **Hot `.text` Layout** | `app/hot_functions.ld` | Regenerated from `veinte63`'s `rex_profile.log` (`1,500` functions). Verified in linked ELF: `sub_82C0D070` `0x3444d54 -> 0x00871a0`, `EnlazarTexturas` `0x3bd6dd0 -> 0x008b200`, `EmpujarSucias` `0x7a5a70 -> 0x008d380`, `ResolverRanuraFetchLento` `0x3bcfb60 -> 0x00a2290`. |

---

## Audit & Verification

- **Code Audit Catches Fixed Before Build:**
  1. `d3d_list_compiler.cpp`: guarded `skip3_last_vs_shader`/`ps_shader` with `skip3_shader_swap == c.swaps && skip3_shader_mem_epoch == mem_write_epoch_` and cleared on every invalidation path so cross-swap inline shader rewrites can never return a stale `Shader*`.
  2. `d3d_list_compiler.cpp`: tracked `shader_load_mask` bit in `kOpShaderInline` dedupe so a first-in-chunk null shader is never elided, and reset `last_words_chunk_idx = SIZE_MAX` after `flush_deferred_shadow()`.
  3. `clock.cpp`: switched gate to `#if !defined(__SWITCH__)` (matching `sys_counters.h`).
- **Host Tests (35/35 Suites PASS, 0 Differing):**
  - `run_veinte63_diff_test.sh`: all 10 suites pass including new `ProcesarEstadoStreamerRapido` (all 5 paths + single-CS verification), `AlmacenGeometria::DevolverLote` (500 randomized trials bit-exact vs reference), and opaque/stencil Early-Z truth table.
  - `run_packed_record_stream_test.sh`, `run_streamer_purga_test.sh`, `tools/reverb_test/run.sh`, `run_cull_nativo_test.sh`, `run_d3d_constantes_test.sh`, `run_d3d_registros_test.sh`, `run_dedupe_vertices_test.sh`, `run_dr_test.sh`, `run_fisica_nativo2_test.sh`, `run_fmod_nativo_test.sh`, `run_lzx_flat_test.sh`, `run_mosaico_cache_test.sh`, `run_oclusion_dk_test.sh`, `run_peligros_test.sh`, `run_salidas_test.sh`, `run_step_gate_realign_test.sh`, `run_texturas_conv_test.sh`, `run_uso_test.sh`, `run_variante_test.sh`, `run_vs_entradas_spec_test.sh`, `run_wave3_test.sh`, `run_wave4_test.sh`, `run_batch3_logic_test.sh`, `run_copia_test.sh`, `run_fps_overlay_test.sh`, `run_host_config_fh1nx_test.sh`, `run_ritmo_test.sh`, `run_trozo_test.sh`, and `run_live_phase1..4_test.sh` — **ALL PASS**.
- **Cross-Compile & Binary Verification:**
  - All 8 modified Switch TUs + 5 TU4 (`-DPINYON_SHIFT_TITLE_UPDATE_V4=1`) TUs syntax-checked clean (`rc=0`).
  - Full Switch LTO+PGO build (`out/nx-lto-novol/fh1nx.nro`): `97 MiB` (`100,999,168 B`), valid `NRO0`, `_start = 0x0`, `.text = 83.3 MiB` (`< 128 MiB`), **0 host/override self-loops** via `find_self_loops.py`.
  - Backup: `.local/old-builds/fh1nx-veinte63.nro`; staged to `.local/sd/switch/fh1-nx/fh1nx.nro` + `fh1nx.toml` (keeping `veinte63`'s 13,221-variant `shadercache_dksh.bin`).
