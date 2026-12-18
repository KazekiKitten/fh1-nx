# CPU Optimization & Regression Fix Audit Log — `veinte53`

Baseline: `veinte52` Switch handheld console run (`25.7 → 24.84 FPS` regression in heavy driving, diagnosed from `veinte52` `rex_profile.log` + `fh1nx` ELF).
Constraints: zero visual/gameplay compromises, fresh PGO `.gcda` recapture deferred (`FH1_PGO=use` with existing `pgo/`), every fix audited with host unit tests + ARM64 ELF/disassembly verification.

---

## Summary Table

| # | Bottleneck / Regression Targeted | Root Cause / Change | Audit Findings & Verification |
|---|---|---|---|
| **1** | **Built-in Switch defaults (`fh1_saltar_buffers_mosaico`)** (`app/fh1_switch_defaults.toml`) | Added `fh1_saltar_buffers_mosaico = false` to built-in Switch defaults (matching `.local/sd/switch/fh1-nx/fh1nx.toml`), preventing duplicate `CacheMosaico` hashing from blocking `D3dListExecute` + `linear_unified_eligible` if a user runs without a custom `fh1nx.toml`. | Confirmed `.local/sd/switch/fh1-nx/fh1nx.toml` also carries `fh1_saltar_buffers_mosaico = false`, `switch_guest_priority_entries = "8255AE10:2B,825A6320:2E:all,82FB4AF8"`, and `switch_system_core_entries = "82BAF5C8:2F"`. |
| **2A** | **`veinte52` Regression: `PackedRecordStream` float-constant flood & hybrid `kFallbackOp` churn** (`sdk-fh1nx/src/graphics/d3d_list_compiler.{h,cpp}`) | `veinte52` packed lists containing float-constant `kOpHost` runs (`0x4000..0x47FF`) and hybrid `kFallbackOp`s, bypassing `PacketWriteRegistersHost`'s 8-wide NEON shadow elision and violating `veinte51` Item 3's precondition in `Deko3dCommandProcessor::ExecuteRecordRegisterRun` (`app/src/fh1_dk_graphics.cpp:564`), flooding `GPU Recorder` with `456–761 KB/frame` of unelided float constants and falsely dirtying `generacion_constantes_*` / `constantes_sucias_`. Fixed by aborting `PackedRecordStream` packing (`pack_aborted = true`) on ANY float-constant `kOpHost` run or ANY op that would emit `kFallbackOp`. | Verified in `TestVeinte53ShadowElisionAndPreDecodedDraws()` (`tools/tests/packed_record_stream_test.cpp`): lists with float constants or fallback ops keep `pack_aborted == true` and execute via `PacketWriteRegistersHost` shadow elision. |
| **2B** | **`D3dListExecute` per-draw decode & inline shader lookup overhead** (`sdk-fh1nx/src/graphics/d3d_list_compiler.{h,cpp}`) | Added `Op::aux = UINT32_MAX`, `List::plan_draws`, `List::plan_inline_shaders`, `List::plan_aux_built`, `DecodePlanDrawRecord()` (handling both unpredicated and predicated `op.packet & 1` draws), and `Stats::{plan_fast_draws, plan_cached_inline_shaders}`. Lazily builds pre-decoded `DrawRecord` entries and caches inline `Shader*` once per valid plan under `record_split_`. Replay emits `kRecordDraw` directly after predicate check, untile-skip check, `FlushSkippedShaderLoads()`, live `tiling_pass` stamp, and `shadow[VGT_DRAW_INITIATOR/DMA_BASE/DMA_SIZE]` updates; `kOpShaderInline` calls `RecordIdentifiedShaderPointer` directly when cached. | Audited invalidation across `BuildPlan()`, all 4 `plan_valid = false` sites, and `D3dListResetPacked()` (resetting `op.aux = UINT32_MAX` to prevent dangling `Shader*` across shader cache resets). Added `PERF_counter_inc`/`PERF_counter_add(kGpuDecodedDraws)` parity and updated `D3dListSwap` telemetry log. Covered by `packed_record_stream_test.cpp`. |
| **2C** | **Out-of-line `replay_op` lambda (9 MB I-cache jump)** (`sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`) | Removed the `replay_op` lambda (which GCC outlined ~9 MB away to `0x8c2e20` in `veinte52`) and flattened the replay `for (const Op& op : ops)` + `switch` directly inside `CommandProcessor::D3dListExecute`. | Verified via `aarch64-none-elf-readelf -sW` on `out/nx-lto-novol/fh1nx`: `replay_op` symbol is completely gone; `D3dListExecute` sits at `0x0002e180` (23,204 B). |
| **2D** | **`HashWordsCrc32c` 4-way ILP ARM64 CRC32C** (`sdk-fh1nx/src/graphics/d3d_list_compiler.cpp`) | Upgraded `HashWordsCrc32c` from 2-way to 4-way interleaved accumulators (`a, b, c, d`) using `__crc32cd` + `__crc32cw` fold to hide Cortex-A57's 3-cycle CRC32C latency and saturate its 1/cycle pipe. | Verified ARM64 `objdump` of `D3dListExecute` (`0x2ee70..0x2ef6c`): 4 independent `crc32cx` chains interleaved back-to-back with clean `crc32cw` fold. Verified bit sensitivity in `TestFourWayCrc32cBitSensitivity()`. |
| **3** | **`ExecuteIndirectBuffer` linear IB redundant `prfm` traffic** (`sdk-fh1nx/src/graphics/command_processor.cpp`) | Throttled L1 (`p + 48`) and L2 (`p + prefetch_l2_words`) prefetches to once per 64-byte cache line (`if (p >= next_prefetch) { ... next_prefetch = p + 16; }`, resetting `next_prefetch = p` in `sync_from_reader()`) in both `linear_unified_eligible` (`L2657–L2680`) and `linear_later_tile_eligible` (`L2965–L2996`). | Audited both fast-path loops and `sync_from_reader()` reset path so ring/IB skips never leave a stale `next_prefetch` pointer. |
| **4** | **Critical `tools/hot_order.py` bugs & regenerated `app/hot_functions.ld`** (`tools/hot_order.py`, `app/hot_functions.ld`) | **Bug #1:** `hot_order.py` only emitted `*(.text.<sym>)`. Under `FH1_PGO=use`, GCC places PGO-hot functions in `.text.hot.<sym>` and clones in `.constprop.*` / `.isra.*` / `.part.*` / `.lto_priv.*`, causing EVERY PGO-hot GPU/renderer function to miss `hot_functions.ld` and scatter 8.5–63 MB away! Fixed by normalizing clone suffixes and matching `.text.hot.<base>`, `.text.hot.<base>.*`, `.text.<base>`, `.text.<base>.{constprop,isra,part,lto_priv}.*` (never matching `.text.unlikely.*` or `*.cold`). **Bug #2:** `symbols(elf)` used `nm` with `tTwW`, accidentally matching `TLS WEAK` symbols (`spdlog` TLS at `0x9b30`) which hijacked every PC sample inside `RenderDk::Dibujar` (`0x9ad0..0x158e0`), knocking `Dibujar` to rank 1500! Fixed by switching to `aarch64-none-elf-readelf -sW` filtered strictly to `Type == 'FUNC'` and `Ndx != 'UND'`. Regenerated `app/hot_functions.ld` (1,500 functions, `KEEP (*(.crt0))` first). | Verified linker script syntax with `aarch64-none-elf-ld` and audited final `out/nx-lto-novol/fh1nx` ELF: every key GPU/renderer function now sits in the **first 1.0 MB** (`0x0000aaf0..0x00105c5c`) instead of scattered across 63 MB (`0x00009ad0..0x03c0e190`). Because `Dibujar::enlazar` is now colocated in hot `.text` (`0x0008bc40`), intentionally left non-force-inlined to avoid bloating the 48.6 KB `Dibujar` body. |
| **5** | **Host Unit Test Coverage** (`tools/tests/packed_record_stream_test.cpp`) | Added `TestVeinte53ShadowElisionAndPreDecodedDraws()` and `TestFourWayCrc32cBitSensitivity()`. | All **23/23** host test scripts (`tools/tests/run_*.sh`) **PASSED** (`0` failures). |
| **6** | **Parallel LTO LTRANS build scaling** (`app/CMakeLists.txt`) | Added configurable `FH1_LTO_JOBS` cache variable (default `"2"`) driving `-flto=${FH1_LTO_JOBS}` so `-DFH1_LTO_JOBS=$(nproc)` utilizes all 8 host CPU cores during LTO link. | Full Switch LTO+PGO build (`-DFH1_LTO_JOBS=8` + `ninja -j8`) succeeded cleanly in ~9 minutes. |

---

## ELF Hot-Section Audit (`out/nx-lto-novol/fh1nx`)

| Symbol | `veinte52` Address | `veinte53` Address | Size (B) | Delta |
|---|---|---|---|---|
| `_start` | `0x00000000` | `0x00000000` | — | Bootable NRO entry verified (`__nx_mod0` at `0x000000f0`) |
| `RenderDk::Dibujar` | `0x00009ad0` | `0x0000aaf0` | `48,656` | Fixed TLS shadowing bug; rank #1 hot renderer |
| `CommandProcessor::ExecuteIndirectBuffer` | low hot | `0x00018880` | `18,056` | Colocated in first 128 KB |
| `CommandProcessor::ExecuteIndirectBuffer [.constprop.0]` | `~0x008cxxxx` | `0x0001cf10` | `17,880` | **~9.0 MB → 116 KB** |
| `Deko3dCommandProcessor::IssueDraw` | low hot | `0x000255c0` | `7,132` | Colocated in first 160 KB |
| `Deko3dCommandProcessor::ExecuteIndirectBuffer` | `~0x0085xxxx` | `0x00028850` | `10,740` | **~8.5 MB → 162 KB** |
| `CommandProcessor::D3dListExecute` | low hot (+ `replay_op` at `0x008c2e20`) | `0x0002e180` | `23,204` | `replay_op` lambda **eliminated** (inlined) |
| `CommandProcessor::PacketWriteRegistersFromMemFast` | low hot | `0x00083880` | `6,268` | Colocated in first 540 KB |
| `RenderDk::Dibujar::enlazar [.constprop.0]` | `~0x0085xxxx` | `0x0008bc40` | `1,380` | **~8.5 MB → 559 KB** |
| `EmpujarSucias [.constprop.0]` | `~0x0085xxxx` | `0x0008eb60` | `944` | **~8.5 MB → 571 KB** |
| `Deko3dCommandProcessor::ExecuteRecordRegisterRun` | `~0x0085xxxx` | `0x000a88d0` | `5,196` | **~8.5 MB → 674 KB** |
| `AlmacenGeometria::Consultar [.constprop.0]` | `0x03c0e190` | `0x000e1b20` | `9,144` | **63.0 MB → 903 KB** |
| `CommandProcessor::PacketWriteRegistersHost [.part.0]` | `~0x008cxxxx` | `0x001036a0` | `9,660` | **~9.0 MB → 1.01 MB** |

- **Build output:** `out/nx-lto-novol/fh1nx.nro`
  - Size: `99,121,349` bytes (`94.53 MiB`)
  - SHA-256: `43d0f1618928c63861a30de8714f2bfd0b86e43b99bf015c95cc28b6342288af`
  - `find_self_loops.py`: `0` host/override self-loops (only the `22` original game trap loops).

---

## Deferred Items

1. **Fresh PGO `.gcda` recapture (`FH1_PGO=generate` → Switch capture → `FH1_PGO=use`):** Deferred per user instruction until after benchmarking `veinte53` on console.

---

## Modified Files

### `FH1-nx`
- `app/fh1_switch_defaults.toml` (Fix 1)
- `app/CMakeLists.txt` (Fix 6: `FH1_LTO_JOBS`)
- `tools/hot_order.py` (Fix 4: `.text.hot.*`/LTO clones + `readelf` FUNC filter)
- `app/hot_functions.ld` (Fix 4: regenerated 1,500 hot functions)
- `tools/tests/packed_record_stream_test.cpp` (Fix 5)
- `docs/opt-veinte53.md` (this document)

### `sdk-fh1nx`
- `src/graphics/d3d_list_compiler.h`, `src/graphics/d3d_list_compiler.cpp` (Fixes 2A–2D)
- `src/graphics/command_processor.cpp` (Fix 3)
