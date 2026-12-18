# FH1-nx Optimization Pass — `veinte56` (Wave 6: Stock Handheld Clocks, Lossless Quality)

## Target & Constraints
- **Goal:** Push Forza Horizon 1 (`FH1-nx`) well above a locked **30 FPS** even in the heaviest **3,479–4,420 draw** race scenes at **stock handheld clocks** (`1020 MHz CPU`, `460.8 MHz GPU`, `1331.2 MHz RAM`).
- **Visual quality:** Strictly unchanged (`pinyon_shift_fh1_env_map_rate = 1.0`, SMAA 1x with `SMAA_NITIDEZ`, `fh1_dk_dr_min = 0.85`, unchanged LODs/shadows/draw distances). Every optimization is lossless or bit-exact.
- **Zero stutter / hitch:** `fh1_dk_perfil_gpu_s = 0`, unchanged precompiled shader pack (`deko3d_glsl.bin` + `shadercache_dksh.bin`, 12,427/12,427 variants), zero uncached shader changes.

## Baseline Diagnosis (`veinte55` Hardware Logs)
- In heavy 3,479–4,420 draw race scenes (`20.9–25.7 FPS`, `40.3–46.2 ms/frame`), active GPU work was already **`30.34–32.94 ms`** (< 33.3 ms!) at `DR = 0.90`.
- Frame times missed 30 FPS solely due to **`8.82–14.65 ms` GPU idle gaps** caused by CPU saturation on:
  1. **`GPU Commands` (Core 0/2, `28.5–30.2 ms/frame`):**
     - `skip3` fast path had **0 runs** in `veinte55` because display lists contained `< 0x2000` registers, `VGT_EVENT_INITIATOR`, `RB_MODECONTROL` (`!= kCopy`), or mixed skippable/non-skippable register runs, forcing full-buffer CRC32C hashing and per-op replay on later tiles.
     - `packed` replay had only **0.3% hit rate** in `veinte55` because `!d3d_skipped_loads_pending_` blocked packing after any skipped tile, and lists with `< 0x2000` / `VGT_EVENT_INITIATOR` / extended host regs, predicated `kOpRegs`, `kOpRegsMem`, or `kOpRegsOne` aborted packing.
     - `ExecuteIndirectBuffer` byte-swapped zero/NOP words and lacked dual L1/L2 prefetching.
  2. **`GPU Recorder` (Core 1, `26.0–27.7 ms/frame`):**
     - `ExecuteRecordRegisterRun` lacked unrolled `run == 8`/`12` float-constant NEON fast paths and a dedicated `run == 6` texture fetch constant path (also paid integer `/ 6` division).
     - `RenderDk::Dibujar` re-checked `fh1_dk_saltar_vs` every draw, unconditionally scanned `kRangosCompartidas` in `EmpujarCompartidas` even when no base shared constant changed, unconditionally copied boolean constants every draw, hashed 5-word texture keys through out-of-line `HuellaCorta`, looked up `EntradaDe` per draw, and only had 512-entry `cache_draw_vs_`/`cache_draw_ps_` caches.
  3. **`Guest 8255AE10` Main Simulation (`PlanosDeVecs` 7.59%):**
     - `PlanosDeVecs` was not force-inlined and computed plane-4 projection, `Rsq`, and 3 `Dot3`s even when `r10a != 0` (which mathematically forces `lado == 3`, where `ChoqueCaja` never reads `punto` or `normal`).

---

## Wave 6 Optimizations Implemented

### Wave 6A — `GPU Commands` (`sdk-fh1nx`)
- **`include/rex/graphics/command_processor.h`:**
  - Inlined `[[gnu::always_inline]] D3dCensusSkippableRange(...)` with fast paths for `0x4000..0x47FF`, `first >= 0x4806`, and `0x2330..0x47FF`.
  - Cached `d3d_list_pack_` and `d3d_list_fused_draw_` per swap in `D3dListSwap` instead of per-list `REXCVAR_GET(...)`.
- **`src/graphics/d3d_list_compiler.h` & `src/graphics/d3d_list_compiler.cpp`:**
  - **Fixed `skip3` (0 runs -> high coverage):**
    - Accepts `< 0x2000` registers and `XE_GPU_REG_VGT_EVENT_INITIATOR` without deduplicating (advances `dedup_floor = steps.size()`, replayed via `PacketWriteRegister`).
    - Accepts `XE_GPU_REG_RB_MODECONTROL` when `(Swap(raw) & 0x7u) != 6u` and pins `{word_offset, raw}` in a dedicated `list.skip3_checks` vector (if the guest ever patches `RB_MODECONTROL`, `skip3` drops cleanly to normal replay without triggering false `kChanged` recompiles on Tile 0).
    - Filters skippable individual registers inside mixed `kOpRegs` ranges; records all writes of `kOpRegsOne` when `< 0x2000`, `VGT_EVENT_INITIATOR`, or `RB_MODECONTROL`; raised `kMaxSkip3Steps` from `128` -> `512`.
    - Removed hot `REXCVAR_GET(gpu_replay_floor_probe)` call on every list execution.
  - **Fixed `packed` (0.3% -> high coverage):**
    - Removed the `!d3d_skipped_loads_pending_` gate; flushes `FlushSkippedShaderLoads()` before any `Chunk::kWords` with `chunk.draw_count > 0` and inside `Chunk::kPredDraw` (after `!PredicatedOut`), and keeps `d3d_skipped_loads_pending_` synchronized across `Chunk::kShaderInline` and `Chunk::kShaderGuest`.
    - Routes `kOpHost` `< 0x2000`, `VGT_EVENT_INITIATOR`, and extended registers via `Chunk::kFloatConst` (`PacketWriteRegistersHost`) instead of aborting (only `PA_SC_WINDOW_OFFSET` and `VGT_DRAW_INITIATOR` abort packing).
    - Added `Chunk::kPredRegs` (`kOpRegs`), `Chunk::kRegsMem` (`kOpRegsMem`), and `Chunk::kRegsOne` (`kOpRegsOne`) so mixed lists pack instead of aborting.
    - Added `packed_aborts[6]` and `skip3_aborts[6]` breakdown counters to `DL-2.1 list validation` logs.
- **`src/graphics/command_processor.cpp`:**
  - Optimized `ExecuteIndirectBuffer` linear packet loop: checks `raw_packet == 0` before `rex::byte_swap` and issues dual L1 (`p + 64`) + L2 (`p + prefetch_l2_words`) prefetches.

### Wave 6B — `GPU Recorder` (`FH1-nx`)
- **`app/src/fh1_dk_graphics.h` & `app/src/fh1_dk_graphics.cpp`:**
  - Added `generacion_booleanos_` tracking (`0x4900..0x4907`) and intrusive `ShaderDk::entrada_dk_cache` / `entrada_dk_owner` pointers (single-thread recorder-only access; shader microcode is immutable).
  - Replaced integer `/ 6` fetch slot division with exact multiply-shift `((off * 0xAAABu) >> 18)` (verified exact for all `off` in `0..191`).
  - Added unrolled `run == 8` and `run == 12` NEON float-constant fast paths, unrolled `run == 6` texture fetch constant path (3×64-bit XOR/copy + division-free slot index), and dual-distance stream prefetching (`+64`, `+128`, inner `+48`) in `ExecuteRecordRegisterRun`.
- **`src/renderer/fh1_nativo_peticion.h`, `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_dibujos.cpp`:**
  - O(1) `EntradaDe` fast path via `vs_entrada_cache`/`vs_entrada_owner`.
  - Precomputed `InfoShader::saltar_vs` in `InfoDe()`, removing per-draw `fh1_dk_saltar_vs` static-list checks.
  - Guarded boolean constant copies with `generacion_booleanos` and gated `kRangosCompartidas` diff scans in `EmpujarCompartidas` with `compartidas_base_sucia_`.
  - Hoisted `AnticiparEntradaClave(origenes[b].clave)` right after shader binding to hide geometry cache lookup latency behind state setup.
  - Expanded `cache_draw_vs_` and `cache_draw_ps_` from `512` -> `2048` entries (`>> 53`).
- **`src/renderer/fh1_dk_texturas.cpp`:**
  - Replaced out-of-line `HuellaCorta(claves, sizeof(claves))` in `PrepararTextura` with inline ARM64 dual-CRC32C (`__crc32cd`/`__crc32cw`) over all 5 key words (strictly an in-memory cache key; `HuellaCorta` untouched).

### Wave 6C — `Guest 8255AE10` Physics (`FH1-nx`)
- **`app/src/fh1_fisica_nativo.h`:**
  - Marked `PlanosDeVecs` `__attribute__((always_inline))`.
  - Added exact `r10a != 0` shortcut in `PlanosDeVecs` (skips 3× `Dot3`, compares, and bit-packing since `r3 == 3` unconditionally whenever `r10a != 0`).
  - Inlined the exact `r10a != 0` shortcut into `ChoqueCaja`: when `r10a != 0`, `lado == 3` unconditionally and `ChoqueCaja` never reads `punto` or `normal`, skipping plane-4 projection (`Dot3` + `Fma`), `Rsq(Dot3(n, n))`, 3× `Dot3`, and the normal limit check cleanly.

---

## Verification
- **Physics bit-exactness (`tools/reverb_test/fisica_test 100000`):** **100,000 cases** across all 7 physics natives (`tyre forces`, `moving averages`, `impulse`, `separation`, `contact load`, `planes`, `box contact`) — **0 differing** (`box contact` **1.47×** vs generated copy on host).
- **All 26/26 host C++ test suites (`tools/tests/run_*.sh`):** **PASS=26, FAIL=0**, including new Wave 6A/6B unit tests in `packed_record_stream_test.cpp`:
  - Wave 6A expanded `packed` chunks (`kFloatConst`, `kPredRegs`, `kRegsMem`, `kRegsOne`) and deferred `d3d_skipped_loads_pending_` flushing.
  - Wave 6A `skip3` side-effect handling (`< 0x2000`, `VGT_EVENT_INITIATOR`), `RB_MODECONTROL` pinning & live-patch fallback, mixed-range filtering, and 512-step cap.
  - Wave 6B division-free fetch slot index equivalence (`0..191`) and 160-bit single-bit sensitivity of the 5-word dual-CRC32C texture key.
- **All 3/3 Python GLSL optimizer tests (`constwords_test.py`, `p5_glsl_opt_test.py`, `p6_glsl_opt_test.py`):** **PASS**.
- **Switch LTO+PGO build (`out/nx-lto-novol`, `FH1_PGO=use`, `ninja -j8`):** Compiled and linked cleanly (`NRO0` header verified).

## Staged Artifacts (`.local/sd/switch/fh1-nx/`)

| File | Size | SHA256 |
| --- | ---: | --- |
| `fh1nx.nro` | 96,409,797 B (91.9 MiB) | `c6b9faca15c72d4e1b0bf20eb84a29b2bcec42e727f5dc2361a477cf2625bf49` |
| `deko3d_glsl.bin` | 3,978,400 B (3.8 MiB) | `974c903ad930f3079fc799079be1050977dfc304f177864d63263a4dea71909b` |
| `shadercache_dksh.bin` | 53,188,392 B (50.7 MiB) | `7c20f9555929948bfaf857ed0eb7edc0311ae87c562acaabd3d7e15af3eb5131` |
| `fh1nx.toml` | 16,047 B | `e26e156b50824337fd3d0068c2a26c85199629448b1e979a87885674cf285800` |
