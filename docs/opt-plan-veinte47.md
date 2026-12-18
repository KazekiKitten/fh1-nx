# FH1-nx `veinte47` Optimization Plan — Locked 30.0 FPS Under Heavy Races (3,500–4,145+ Draws)

## 1. Objective & Hard Constraints
- **Target:** Locked, stable **30.0 FPS (≤ 33.33 ms/frame)** across **all** scenes, including heavy races (**3,500–4,145+ draws**), on stock Nintendo Switch handheld clocks (**CPU 1020.0 MHz, GPU 460.8 MHz, RAM 1331.2 MHz**).
- **Hard constraints:**
  - **ZERO picture quality compromise** (no resolution drop beyond existing DR 0.85x, no visual simplification, no culling of visible objects, no lossy shader approximations).
  - **ZERO game-logic / physics / audio breakage.**
  - **Audited batches:** every batch must pass code audit, host unit tests, and Switch AArch64 `-fsyntax-only` verification before moving to the next batch.

---

## 2. Measured `Latest 46` Baseline (`veinte46`, 2026-11-24, 13:42–14:04)

| Regime | FPS | Frame | GPU ms | Decoder ms (CPU%) | Recorder ms (CPU%) | Main/Render/Audio CPU% | Total CPU% |
|---|---|---|---|---|---|---|---|
| Normal (`1,500–2,999` draws) | `22.5–25.9` | `38.6–44.4 ms` | `23.5–30.9 ms` | `13.8–25.2 ms` (`48–62%`) | `15.9–25.9 ms` (`50–67%`) | `55% / 45% / 50%` | `~330–365%` |
| Heavy race (`3,500–4,145` draws, 13:53:07–17) | `19.1–20.5` | `48.7–52.3 ms` (`p95 65.8`) | **`34.5–35.0 ms`** | **`34.3–37.0 ms`** (`78.7–86.8%`) | **`36.1–37.5 ms`** (`82.9–90.0%`) | `64% / 51% / 55%` + `65%` workers | **`384–427%`** (4 cores saturated!) |
| Heavy race during shader compile (13:52:16–36) | **`11.7–14.2`** | `70–85 ms` | `~34 ms` | starved | starved | Compiler **`51–94%`** @ prio `0x2B`! | `>400%` |

### Exact Breakdown of Bottlenecks in Heavy Races (`~3,900–4,145` draws)
1. **Shader Compiler Starvation (`11.7–14.2 FPS` collapse):**
   - `fh1_dk_compilador.cpp:25` sets `kPrioridad = 0x2B` (higher than Decoder `0x2C`, Recorder `0x2C`, Render `0x2D`, equal to Main `0x2B`).
   - `fh1_dk_dibujos.cpp:1484` passes `urgente = !especulativa` (= `true` for generic shaders!) to `Compilador::Encolar`, which **disables the duty-cycle rest** in `fh1_dk_compilador.cpp:89` even though the draw is NOT blocked waiting (`fh1_dk_compilar_en_fondo = true`).
2. **Decoder (`34.3–37.0 ms` @ 3,900 draws, Core 0/2):**
   - `type-0 registers`: **`16.44–16.75 ms`** (`60k–66k` packets @ `0.25–0.26 µs/pkt`)
   - `later-tile time`: **`4.77–9.33 ms`** (`13` buffers, `355k` dwords — `10.79M` hits vs `3.87k` changes; almost all spent in `XXH3_64bits` inside `HuellaBufferMosaico` + big-endian double-swapping in `TramosDeCaptura` / `AplicarEfecto`)
   - `shader loads`: **`2.90–3.46 ms`** (`3,467–4,064` packets @ `0.81–0.89 µs/pkt` — full `std::memcmp` of VS microcode + atomic counters)
   - `constants`: `2.11–2.53 ms` (`12.4k–14.1k` packets)
   - `bin masks`: `1.17–1.35 ms` (`21.4k–24.2k` packets)
   - `draws`: `1.09–1.33 ms` (`4,387–4,892` packets)
   - `type-1/2`: `0.93–1.03 ms` (`62.9k–66.3k` packets)
   - `unaccounted IB loop overhead`: **`~8–10 ms`** (`ExecuteIndirectBuffer` on Tile 0 & Depth ≥ 2 still constructs `memory::RingBuffer` and loops via `ExecutePacketInline` per packet!)
3. **Recorder (`36.1–37.5 ms` @ 3,900 draws, Core 1):**
   - `state`: **`2.12–2.16 µs/draw` (`8.4 ms`)** — rebuilds `valores_vs[64]`/`valores_ps[48]` and runs `ShaderDe` `std::memcmp` on every draw; depth-only draws (39% of draws!) still run color/blend/PS setup.
   - `vertices`: **`1.89–2.38 µs/draw` (`7.4–9.3 ms`)** — `6,576` lookups/frame, **`1.75 MB` hashed/frame** because `AlmacenGeometria::Huellas` falls back to `XXH3_64bits` (bypassing ARM64 CRC32C) whenever `lineas <= fases_` (i.e. all buffers ≤ 512 B!), and `fh1_dk_geometria_intervalo_max` is only `4`.
   - `constants and draw`: **`1.37–1.44 µs/draw` (`5.5 ms`)** — rewrites & NEON-diffs 128 B `compartidas` on every draw; emits ~15,500 `dkCmdBufPushConstants` calls/frame.
   - `textures`: **`1.26–1.46 µs/draw` (`5.4 ms`)** — `texturas_previas_` only caches the single previous PS (~15% hit rate); `fh1_dk_texturas.cpp` hashes `1.44–2.06 MB/frame` with `XXH3_64bits` instead of hardware CRC32C.
   - `setup`: **`1.16–1.22 µs/draw` (`4.6 ms`)** — plus `~45,000` virtual `WriteRegistersHost` calls/frame inside `ExecuteRecordBatch`.
4. **GPU (`34.5–35.0 ms` @ 3,766–4,145 draws — exceeds 33.33 ms budget by ~1.7 ms!):**
   - `scene 20.73 ms` + `scene without Z 4.16 ms` + `copies 4.79 ms` + `SMAA 1.61 ms` + `rest 1.45 ms` + `reflection 1.27 ms` + `smaller 0.41 ms` + `320 0.29 ms` + `clears 0.26 ms`.
   - `copies = 4.79 ms` with `71.0 fragment barriers/frame`, `0.00 swaps instead of copies`, redundant consecutive copies (`copy 686` + `copy 688`, `copy 1824` + `copy 1826`), and full 1280x720 resolves when `Copiar3D` can be streamlined.
   - `skies deferred = 0.00 (guard watching)` — investigate why `kHuellaCielo` didn't qualify (if deferred sky is safe, saves `1–2 ms` GPU with zero visual change!).
   - Heavy post/lighting/scene shaders (`PS 5268B55350E075DB` 43 regs, `PS DB78882D0876F3A1` 36 regs, `PS AF8B980D6D282C6B` 33 regs, `PS 3290EE18EEC71B83` 28 regs, `PS F3A8FAE54D6A1BBB` 18 regs, `VS 6D19C7EF7FACE5AD` 39 regs) + `SMAA 1.61 ms` (`texelFetch` + `floor` + `clamp`).
5. **System / Pacing Overhead:**
   - `svcSleepThread: yield` = **`2,070–3,389/s`** (`xthread.cpp:1521` + `xobject.cpp:57`).
   - `simulation.step_gate` holds main sim 8.5s/10s (`lead = 2`, `GPU idle = 14–18 ms` even when every stage < 31 ms in <3.5k draw scenes).
   - `XmaContext` warning spam (311 warnings on Core 3).

---

## 3. Target `veinte47` Millisecond Budgets (Heavy Race, 4,000 Draws, 30.0 FPS = 33.33 ms)

| Stage / Core | `Latest 46` (4,000 draws) | `veinte47` Target | Margin under 33.33 ms |
|---|---|---|---|
| **GPU (460.8 MHz)** | `34.5–35.0 ms` | **`≤ 28.0–29.5 ms`** | **+4–5 ms** |
| **Decoder (`GPU Commands`)** | `34.3–37.0 ms` (`87%`) | **`≤ 16.0–18.0 ms`** (`~50%`) | **+15 ms** |
| **Recorder (`GPU Recorder`)** | `36.1–37.5 ms` (`90%`) | **`≤ 18.0–20.0 ms`** (`~55%`) | **+13 ms** |
| **Main + Render + Audio + Workers** | `~230%` CPU | **`~195–210%` CPU** | **Total CPU ≤ 315% / 400%** |

Cutting Decoder + Recorder by ~35–40 ms combined ALSO frees **~110% of a CPU core** across Cores 0/1/2, eliminating Core 0–2 scheduler contention that was inflating Main Sim (`64%`), Render Thread (`51%`), and `GPU idle between works` (`17.1 ms`)!

---

## 4. Audited Implementation Batches

### Batch 1 — Compiler Starvation Fix, `CacheMosaico` Turbo, Yield Storm & Pacing Fix
1. **Shader Compiler (`fh1_dk_compilador.cpp`, `fh1_dk_dibujos.cpp`):**
   - Lower steady-state priority from `0x2B` → **`0x30`** (below Main `0x2B`, Dec/Rec `0x2C`, Render `0x2D`; above `0x3B` guest workers).
   - Temporarily boost to `0x2B` ONLY inside synchronous blocking `Compilar()` / `CompilarGeometria()`, and restore `0x30` immediately when finished.
   - Pass `urgente = false` on ALL non-blocking `Compilador::Encolar(...)` calls (`fh1_dk_dibujos.cpp:1484`), so background compilation ALWAYS respects the duty-cycle rest and NEVER collapses FPS to 11–14 FPS.
2. **`CacheMosaico` Turbo (`fh1_dk_graphics.cpp`, `fh1_mosaico_cache.h`, `command_processor.h/.cpp`):**
   - Replace `XXH3_64bits` in `HuellaBufferMosaico` with **ARM64 hardware CRC32C (`__crc32cd`)** + **guarded sampled/interval verification** (mirrors `AlmacenGeometria`: stride sampling of 64-byte cache lines rotating each check + full-hash guard over first 2,000 checks that auto-disables sampling on any mismatch; exponential check interval up to 4 frames for proven-static tiles, still checking first/last dword + rotating line every tile!).
   - Cache translated host pointers (`host_ptr`) in `BufferMosaico` entries (invalidated on address/size change) to eliminate repeated `TranslatePhysical` calls.
   - Store `BufferMosaico::tramos` in **host byte order** (pre-swapped once at capture time!) and add `CommandProcessor::PacketWriteRegistersHost(uint32_t base_reg, const uint32_t* host_values, uint32_t count)` so `AplicarEfecto` eliminates the pointless double byte-swap (`be -> le -> be -> le`)!
   - Expected win: `later-tile time` **`9.33 ms → < 1.0 ms`** (`-8.3 ms` Decoder!).
3. **Yield Storm (`sdk-fh1nx/src/system/xthread.cpp`):**
   - Check `DelayExecution` (`timeout_ms == 0` at `xthread.cpp:1517`): throttle `MaybeYield()` on normal/high priority 0-timeout spin yields (or use short adaptive backoff / yield-every-N counter) so `svcSleepThread: yield` drops from `3,389/s` to `< 300/s` without adding latency to guest synchronization.
   - Also check `XmaContext` warning spam (`sdk-fh1nx/src/audio/xma_context.cpp`) so logging mutex/I/O isn't hit on Core 3 during races.
4. **Audit 1:** Review diffs, run `run_mosaico_cache_test.sh` + updated host tests + `syntax_check_nx.py`.

### Batch 2 — Extreme Decoder Acceleration (`37 ms → ≤ 17 ms` at 4,000 Draws)
1. **Unified Linear-Pointer Indirect Buffer Fast Loop (`sdk-fh1nx/src/graphics/command_processor.cpp`):**
   - Currently `ExecuteIndirectBuffer` on Tile 0 and Depth ≥ 2 creates a `memory::RingBuffer` and invokes `ExecutePacketInline(&reader)` for every packet (~200,000 packets/frame!).
   - Replace with a **direct linear pointer loop (`const uint32_t* p .. end`)** for ALL non-wrapping physical IBs (checked via single range check; fallback to `RingBuffer` only if an IB crosses a non-contiguous boundary):
     - **Type-2 NOP** (`packet >> 30 == 2`): 1-cycle skip (`++p; continue;`).
     - **Type-0 Register Write** (`packet >> 30 == 0`): inline single-word (`count == 1`) AND small-run (`count <= 8`) path directly! Inline shadow-register check + direct `RecordOne` / `RecordRun` into `record_batch_->words` without function-call overhead, `record_cost_enabled_` branching inside inner loop, or per-word bounds checks!
     - **Type-3 Hot Opcodes** directly dispatched in the linear loop: `PM4_SET_BIN_MASK_LO/HI`, `PM4_SET_BIN_SELECT_LO/HI`, `PM4_SET_CONSTANT`, `PM4_LOAD_ALU_CONSTANT`, `PM4_IM_LOAD`, `PM4_INDIRECT_BUFFER`, `PM4_DRAW_INDX`, `PM4_DRAW_INDX_2`, `PM4_COND_WRITE`, `PM4_WAIT_REG_MEM`.
   - Expected win: **`-10 to -14 ms` Decoder** (`type-0` `16.7 ms → ~7 ms`, `loop/IB/NOP/bin-mask` `-5 ms`).
2. **`IdentificarShader` Turbo (`fh1_dk_graphics.cpp`):**
   - Eliminate per-load atomic `fetch_add` in `Sumar()` (decoder is single-threaded — use plain `uint64_t`, publish periodically or read relaxed).
   - Accelerate VS microcode comparison using **ARM64 CRC32C** fast pre-check / direct 64-bit word scan (most VS loads hit `ultimo.versiones[0]` on first word or patched fetch offset!).
   - Skip emitting `kRecordLoadShader` when the exact same VS/PS identity AND same microcode version is already active on the decoder (`ultimo_vs_emitido_` / `ultimo_ps_emitido_`) — zero semantic change, eliminates redundant recorder shader lookups & `generacion_vs_` invalidations!
   - Expected win: `shader loads` **`3.46 ms → < 1.2 ms`** (`-2.2 ms` Decoder).
3. **Audit 2:** Review diffs carefully for exact packet-semantics equivalence (including `bin_select`/`bin_mask` predication, `record_split_`, `Capture` tile recording, `TRACE` / `WAIT_REG_MEM`), run host tests + `syntax_check_nx.py`.

### Batch 3 — Extreme Recorder Acceleration (`37.5 ms → ≤ 18 ms` at 4,000 Draws)
1. **Inline `ExecuteRecordBatch` Hot Path (`sdk-fh1nx/src/graphics/command_processor.cpp`):**
   - Inside `ExecuteRecordBatch`, handle `kRecordOne` and `kRecordRun` for register ranges `>= 0x2000` (all draw state, ALU constants, fetch constants, bool constants) directly via inline `WriteRegisterHostFast` + single `Tocar` / dirty-mask update instead of indirect virtual `WriteRegistersHost` calls (~45,000 calls/frame!).
2. **`AlmacenGeometria` & Texture Hash Turbo (`fh1_dk_geometria.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_texturas.cpp`):**
   - Fix `AlmacenGeometria::Huellas` (`fh1_dk_geometria.cpp:79`) so buffers with `lineas <= fases_` (≤ 512 B — the vast majority of dynamic/small VBs/IBs!) use **ARM64 hardware CRC32C (`__crc32cd`)** instead of falling back to `XXH3_64bits`!
   - Raise default `fh1_dk_geometria_intervalo_max` from `4 → 8` (protected by the existing full-hash guard) and keep `epoca_` per-frame (do NOT force re-probe on mid-frame partial submits when guest ring sync hasn't fired!).
   - Accelerate `fh1_dk_texturas.cpp` sampled & full re-check hashing with ARM64 hardware CRC32C (keeping exact same guard & 3,000-check mismatch detector!).
   - Expected win: `vertices` **`8.5 ms → ~3.0 ms`** (`-5.5 ms`), `textures` hash checks `-1.5 ms`.
3. **Recorder Draw Hot Path (`fh1_dk_dibujos.cpp`):**
   - **Depth-only (`!ps`) ultra-fast path** (39% of heavy-race draws): skip all 4 color-target loops, blend/color-mask register reads, `compartidas` alpha/color/blend setup, `texturas_local` setup, and PS constant pushes!
   - **Direct-mapped `DrawShaderCache` (512 entries):** hash `(p.vs, ps, entrada_id, bool_words_masked, alpha_fn, temprana, recorte, modo_mezcla, pantalla, endian, solo_posicion)` → cached `(DkShader* vs, DkShader* fs)` directly! Skips rebuilding `valores_vs[64]`, `valores_ps[48]`, `AnadirBooleanos`, `RecorteDeSalidas`, `SaltoDeMezcla`, and `ShaderDe` `memcmp` on >95% of draws!
   - **Per-PS texture fetch-slot dirty tracking (`fetch_sucias_mask_`):** track which of the 32 texture fetch slots (`0..31`) were written since the last draw. Pair with a small 64-entry direct-mapped cache by `ps` holding its resolved `DkResHandle[n]` and `generacion_texturas_` — if none of the PS's used fetch slots were written AND `generacion_texturas_` unchanged AND `fotograma_` unchanged, reuse `handles[0..n]` in O(1) without touching `cache_fetch_` or `ClaveFetch`!
   - **Dirty-tracked `compartidas` + gap-merged `EmpujarSucias`:** avoid rewriting/diffing unchanged `compartidas` fields per draw; merge 1-vec4 gaps in `EmpujarSucias` (`const bool hueco_1`) to slash `dkCmdBufPushConstants` calls by ~35–45% while pushing at most 16 extra bytes.
   - Expected win: `state` `-4.5 ms`, `textures` `-2.5 ms`, `constants & draw` `-2.0 ms`, `setup` `-1.5 ms` → **Total Recorder `37.5 ms → ~18 ms`!**
4. **Audit 3:** Review every cache invalidation condition (frame advance, texture generation, shader generation, `OlvidarEstado`, `g_sincronizaciones_anillo`, `fetch_sucias_mask_`), run all host tests + `syntax_check_nx.py`.

### Batch 4 — Extreme GPU & System Optimizations (`GPU 35.0 ms → ≤ 28.0 ms`, Zero Visual Loss)
1. **Exact-Height Render Targets & Zero-Copy Whole-Target / 3-Band Clearing Swaps (`fh1_dk_destinos.cpp`, `fh1_dk_render.h`):**
   - Verified in `Latest 46` that only ONE `pitch == 1040` target exists (`depth base 2D0`, format 0 — the 1024×1024 shadow cascade rounded to 80-px Xenos EDRAM tiles) and all `pitch == 1280` color/depth targets resolve `≤ 720` rows.
   - `DestinoColor` allocates exact `1280×720` for `pitch == 1280`; `DestinoProfundidad` allocates exact `1280×720` for `pitch == 1280` and `1024×1024` for `pitch == 1040` (keyed by `pitch`, saving **~36 MB VRAM**), with one-shot overflow warning guards in `Copiar` & `CopiarProfundidad`.
   - Implemented `IntercambiarImagenes` (zero-copy `DkImage` swap between render target and resolved texture with proper `AntesDeCambiarDestino`, `copia3d_pendiente_`, `trabajo_3d_sin_barrera_`, `rop_sin_barrera_`, and `n_copias_cadena_` updates), mid-chain `RestaurarContenido` guard, and `OlvidarBandasDe` cache cleanup.
   - Expanded `CadenaBandas` to a 4-slot pattern tracker (`patron_[2][4]`) so both depth targets (`base 400` and `base 2D0`) resolving to `1DAC5000` stay learned simultaneously, turning whole-target clearing color/depth resolves (`1D295000` `0.578 ms` 1024×1024 shadow, 1280×720 depth/HDR targets) and 3-band clearing resolves into **zero-copy swaps** (0.00 ms GPU!).
2. **Hardware Bilinear `kFsCopiaEstirada` (`fh1_dk_destinos.cpp`):**
   - Replaced manual 4-tap software bilinear filtering in `kFsCopiaEstirada` with hardware `texture()` + `uv_xform` / `uv_clamp` clamped to sub-rect texel centers using sampler 0 (`DkFilter_Linear | ClampToEdge`).
3. **Fused Direct-to-Swapchain SMAA + Inline Gamma Ramp & 2-Slot Lazy Front Buffer (`fh1_dk_smaa.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_render.h`):**
   - Packed the 256-entry 10-bit Xbox 360 gamma ramp with bit-exact IEEE-754 `float_a_f16` into a 2 KB `DkImageFormat_RGBA16_Float` LUT (`rampa_f16_`) with `rampa_identidad_` bypass detection, expanded `rampas_` to 32 (`kRampaTabla = 16`), and added `paso_origen` to `kFsRampa` (`kBytesUboRampa = 80`).
   - Added `#if SMAA_RAMPA` inline gamma-ramp shader variants (`CrearShadersSmaaRampa()`, `fs_smaa_rampa_[3]`) to SMAA Pass 1 (`kSmaaBordes`) and Pass 3 (`kSmaaMezcla`) with forced `alpha = 1.0` on direct swapchain outputs, fusing SMAA + gamma ramp directly into the swapchain at 1.0x (eliminating the separate full-screen `PintarSalida` pass, redundant Pass 0/trailing barriers, and redundant `Zcull` invalidate on Pass 2).
   - Expanded lazy front-buffer tracking to 2 slots (`ultimos_frontales_[2]`, `frontales_obsoletas_[2]`) matching FH1's double-buffered front targets (`1D728000` / `1C149000`) and enabled `desde_destino` even with SMAA/FXAA/DR active whenever `origen->ancho == w && origen->alto == h` and `!intercambio_rb`.
4. **System Hygiene (`sdk-fh1nx/src/system/xthread.cpp`, `sdk-fh1nx/src/audio/xma_context.cpp`):**
   - Raised `DelayExecution(0)` below-normal sleep backoff from `100 us → 250 us` to calm yield storms without adding normal/high-priority wait latency.
   - Rate-limited `XmaContext::WarnPacketResolution` to the first 8 session warnings (`REXAPU_TRACE` thereafter) to eliminate 311 warning log/mutex hits on Core 3.

---

## 5. Audit & Verification Log (All 4 Batches)

- **Batch 1 Audit:** PASS — `fh1_dk_compilador.cpp`, `fh1_dk_dibujos.cpp`, `fh1_dk_graphics.cpp`, `fh1_mosaico_cache.h`, `command_processor.h/.cpp` verified via Switch AArch64 `syntax_check_nx.py` + `run_mosaico_cache_test.sh`.
- **Batch 2 Audit:** PASS — `command_processor.h/.cpp`, `fh1_dk_graphics.h/.cpp` verified for exact PM4/predication/capture/split-record equivalence via `syntax_check_nx.py` + host tests.
- **Batch 3 Audit:** PASS — `fh1_dk_geometria.cpp`, `fh1_dk_destinos.cpp`, `fh1_nativo_xenos.h`, `fh1_dk_texturas.cpp`, `fh1_dk_render.h`, `fh1_dk_dibujos.cpp`, `command_processor.h/.cpp`, `fh1_dk_graphics.h/.cpp` verified for all cache invalidations + `syntax_check_nx.py` + `run_batch3_logic_test.sh`.
- **Batch 4 Audit:** PASS —
  - All 5 Switch AArch64 `syntax_check_nx.py` targets (`fh1_dk_destinos.cpp`, `fh1_dk_smaa.cpp`, `fh1_dk_dibujos.cpp`, `fh1_dk_texturas.cpp`, `fh1_dk_graphics.cpp`): `rc 0, 0 errors`.
  - Both SDK Switch objects (`xma_context.cpp.obj`, `xthread.cpp.obj`) built cleanly with `ninja`.
  - All **12/12 host unit tests** (`run_*.sh`, `constwords_test.py`, `p5_glsl_opt_test.py`) PASSED.
  - All **21 modified GLSL shader variants** (`kFsCopiaEstirada`, 8 `kFsRampa` variants, 12 `SMAA` variants) compiled with 0 errors via `/opt/devkitpro/tools/bin/uam -s frag`.
  - `float_a_f16` verified **bit-exact** against IEEE-754 `struct.pack('<e')` across all 1,037 test values (all 10-bit ramp values + edge cases).
- **Full Switch LTO Build & Staging Verification:** **PASS** —
  - Built `/home/kaze/Port/FH1-nx/out/nx-lto-novol/fh1nx` (220 MiB unstripped ELF) and `fh1nx.nro` (98,928,837 bytes, `NRO0` magic at `0x10`, SHA-256 `6a89ec856450e70fb10ddc9bfdb84c588d0966a6f1ba7565327f4601d1bdd6d3`).
  - Verified Batch 1–4 symbols present in LTO-linked ELF (`IntercambiarImagenes`, `CrearShadersSmaaRampa`, `OlvidarBandasDe`, `RecalcularRampa`, `PacketWriteRegistersHost`).
  - `tools/find_self_loops.py` diff vs `veinte42` baseline: **0 new self-branches** (exact 1:1 parity: 60 total / 22 in pre-existing recompiled functions).
  - Unstripped symbols archived to `/home/kaze/Port/FH1-nx/.local/elf/fh1nx-veinte47-symbols.elf.zst` (71.4 MiB).
  - All 12/12 host unit tests (`run_*.sh`, `constwords_test.py`, `p5_glsl_opt_test.py`) PASSED.
  - Staged `fh1nx.nro` to `/home/kaze/Port/FH1-nx/.local/sd/switch/fh1-nx/fh1nx.nro` (SHA-256 verified) alongside valid `fh1nx.toml` (39 keys, `tomllib` OK).

