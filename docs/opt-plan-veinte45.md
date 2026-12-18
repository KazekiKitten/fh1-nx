# FH1-nx Optimization Plan — `veinte45` (2026-11-24)

## Goal & Invariants
Eliminate **all** periodic/DR frame hitches (`204–1,205 ms`) and lift normal & heavy gameplay past a **locked 30.0 FPS** (`<= 33.3 ms` frame time with real-hardware headroom) while obeying:
1. **Zero picture quality compromise:** No DR floor reduction (stays `>= 0.85`), no LOD/draw-distance/shadow/foliage cuts, no approximate math changing pixels.
2. **Zero game/physics/sync breakage:** Exact PM4 register/memory/interrupt/query semantics, strict thread safety under `gpu_record_thread`, and zero starvation of `GPU Recorder` (Core 1) or audio (Core 3).
3. **Audit-first batching:** Every batch is verified with host unit tests, Switch AArch64 `-fsyntax-only`, and full diff inspection before building and staging.

---

## Baseline (`Latest 44`, 312 gameplay windows)
- Normal gameplay (`800–2,499` draws, 95 % of windows): **26.4–26.9 FPS** (`p50 36.0–37.5 ms`), GPU **26.3–29.1 ms**, GPU idle **8.3–10.8 ms**, Decoder **15.6–23.3 ms**, Recorder **13.4–20.0 ms** (`8.08–8.76 us/draw`).
- Heavy scenes (`2,500–4,146` draws, 5 % of windows): **13.6–21.1 FPS**, Decoder **34.1–51.4 ms**, Recorder **30.4–36.8 ms**.
- Freezes: 33/58 gameplay hitches (`204–1,205 ms` every ~60–70 s) matched 1-to-1 with `buffers_mosaico_.clear()` at 8,192 entries; 7+ paired `273–373 ms` hitches came from 2-second DR `0.85 -> 0.875 -> 0.85` oscillation.

---

## Batch 1 — Zero-Freeze Later-Tile Cache, 99.6 % Refusal Elimination, DR Stability, Partial-Submit Timer Fix

### 1A. Fixed-Size 4-Way Set-Associative `CacheMosaico` (`FH1-nx/app/src/fh1_mosaico_cache.h`, `fh1_dk_graphics.h/.cpp`)
- **Problem:**
  1. `std::unordered_map<uint64_t, BufferMosaico>` grows unboundedly from rotating-ring IBs and hits `> 8192` every ~60 s, calling `.clear()` and synchronously freeing 8,192 nodes + >30,000 nested `std::vector`s on Switch's newlib allocator (`204–1,205 ms` freeze) while wiping all hot static entries.
  2. `clave` omitted `(bin_select_, bin_mask_)`, causing **1,508,367 of 1,598,272 captures (94.4 %)** to ping-pong overwrite between Tile 1 and Tile 2 on every 3-tile frame.
- **Design:**
  - `1024` sets × `4` ways = `4096` preallocated fixed slots (`std::vector<Slot>` allocated once at startup, never resized or cleared).
  - Set index from `mix64(clave_base)`.
  - Lookup within the 4 ways:
    - Exact hit: `ocupado && clave_base == key && (!valido || !predicado || (bin_select == cur_select && bin_mask == cur_mask))`.
    - Wait: for refused entries (`!valido && rechazos > 0`), match `clave_base == key` so a consistently refused IB is remembered across tiles without taking 2 ways.
    - On miss: reuse an empty way, or evict the LRU way (`ultimo_uso` smallest) **in place** by resetting scalar fields and calling `.clear()` on its member vectors (reusing heap capacities — zero `malloc`/`free` in steady state!).
  - Replace `std::vector<std::pair<uint32_t, std::vector<uint8_t>>> escrituras` with flat inline `EscrituraMosaico { uint32_t direccion; uint8_t longitud; uint8_t bytes[16]; }` (zero nested heap allocations; `EVENT_WRITE_EXT` is 12 bytes).
- **Correctness proof:** Same content-hash (`XXH3_64bits`), predication (`bin_select`, `bin_mask`), `modo_salto`, `rasgunos`, and `esperas` validation as before; predicated buffers now keep separate Tile-1 and Tile-2 entries cleanly without overwriting each other.

### 1B. Support `0x0F01`, `PM4_INTERRUPT` (`0x54`), and `PM4_EVENT_WRITE_ZPD` (`0x5B`) in Later-Tile Capture/Replay
- **Files:** `FH1-nx/app/src/fh1_dk_graphics.h/.cpp`, `sdk-fh1nx/include/rex/graphics/command_processor.h`, `sdk-fh1nx/src/graphics/command_processor.cpp`.
- **Register `0x0F01` (`XE_GPU_REG_RB_BC_CONTROL`, 90k–114k refusals):**
  - Verified in `RegisterRangeHasWriteSideEffects` (`command_processor.cpp:1739`): zero side effects, pure register store. Add `i == gr::XE_GPU_REG_RB_BC_CONTROL` to `MarcarEscritosCaptura`.
- **Packet `0x54` (`PM4_INTERRUPT`, 85k–107k refusals):**
  - Allow `PM4_INTERRUPT` (`n >= 1`) in `EscanearBufferMosaico`.
  - Capture ONLY executed interrupts via `OnDecoderInterrupt(uint32_t cpu_mask)` called from `ExecutePacketType3_INTERRUPT` (so predicated-out interrupts are NOT falsely captured!).
  - On replay in `AplicarEfecto(b)`: after applying registers (`b.tramos`), shaders, bins, memory writes (`b.escrituras`), and ZPD queries (`b.zpds`), replay each `cpu_mask` via `ReplayInterrupt(cpu_mask)` (which executes the exact same `ExecutePacketType3_INTERRUPT` body, including `RecordLagGuard()` / `DispatchInterruptCallback`).
  - Ordering safety: any buffer with active scratch writebacks (`SCRATCH_UMSK`) is already refused by `MarcarEscritosCaptura` and guarded by `EfectoAplicable`. All register/memory/ZPD writes complete before `ReplayInterrupt` notifies the CPU.
- **Packet `0x5B` (`PM4_EVENT_WRITE_ZPD`, 1.5k–1.6k refusals):**
  - Allow `PM4_EVENT_WRITE_ZPD` (`n == 1`) in `EscanearBufferMosaico`.
  - Capture ONLY executed ZPDs via `OnDecoderEventWriteZpd(uint32_t addr)` called from `ExecutePacketType3_EVENT_WRITE_ZPD`.
  - Record `{ uint32_t addr; bool desde_entrada; }` where `desde_entrada = (captura_.generaciones[XE_GPU_REG_RB_SAMPLE_COUNT_ADDR] != captura_.generacion)` — i.e. whether `RB_SAMPLE_COUNT_ADDR` came from outside the IB or was written inside it before this `ZPD`.
  - On replay in `AplicarEfecto(b)`: capture `const uint32_t addr_entrada = decode_regs().values[XE_GPU_REG_RB_SAMPLE_COUNT_ADDR]` BEFORE applying `b.tramos`, then replay each `ZpdMosaico` with `ReplayEventWriteZpd(z.desde_entrada ? addr_entrada : z.addr)` running the exact live `0xFFFFFEED` sentinel check and `query_occlusion_fake_sample_count` writeback!
- **Expected Decoder CPU gain:** **-8 to -20 ms/frame** (collapsing `later-tile time` from `6.6–22.3 ms` down to `< 0.5 ms`!).

### 1C. Fix Dynamic Resolution 2-Second Oscillation (`FH1-nx/src/renderer/fh1_dk_dr.h`, `fh1_dk_destinos.cpp`)
- In `RenderDk::GobernarResolucion`: do not fold transition frames (`dr_cuadros_tras_cambio_ > 0`) or stall frames (`cuadro > 120.0 ms`) into `dr_cuadro_ms_` EMA.
- In `fh1::dr::PresupuestoEfectivo`: smooth the transition from `presupuesto_ms` to `33.0 - min(hueco_ms, 15.0)` linearly across `cuadro_ms` in `[34.5, 37.0]` (preserving exact `33.3 -> 32.0` and `37.7 -> 27.2` behavior while removing the 10 ms cliff at `34.51 ms`).
- Increase default post-change minimum wait before stepping up from `4.0 s` to `8.0 s` in `GobernarResolucion` when `dr_ultimo_fue_bajada_` is false.

### 1D. Fix Partial-Submit GPU Category Accounting (`FH1-nx/src/renderer/fh1_dk_destinos.cpp`)
- In `EnviarParcialSiToca`: emit `MarcarGpu(kGpuHuecoEntreTrabajos)` right before `nucleo_.EnviarParcial()` so GPU idle starvation between partial submits is billed to `GPU idle between works`, not to `kGpuCopias` (fixing the `4.1 -> 15.1 ms` phantom `copies` inflation on 4,100-draw scenes).
- In `LeerMarcasGpu`: accumulate `gpu_ns_` only over non-idle intervals (excluding `kGpuHuecoEntreTrabajos` intervals inside `m`) so `dr_gpu_ms_` and total `GPU` reflect true GPU busy time.

---

## Batch 2 — Unlock Locked 30.0 FPS (`step_to_swap_ms < 66.6 ms`) + Decoder & Recorder Hot-Path Optimizations

### 2A. Fix `Guest 825A6320` Priority (`FH1-nx/.local/sd/switch/fh1-nx/fh1nx.toml`, `FH1-nx/app/fh1_switch_defaults.toml`)
- Change `switch_guest_priority_entries = "8255AE10:2B,825A6320,82FB4AF8"` to `"8255AE10:2B,825A6320:2C,82FB4AF8"`.
- Verified from `rex_profile.log`: `825A6320` is 47–51 % CPU, 41–69 % waiting in kernel, `yield = 0/s`. At `0x2C`, it runs above all `0x3B` workers (eliminating preemption stalls on the game's render thread that inflated `step_to_swap_ms` from `< 60 ms` to `75–88 ms`) while NEVER preempting `GPU Recorder` (`0x2C`, pinned Core 1) or `Main` (`0x2B`).

### 2B. Decoder Hot-Path Optimizations (`sdk-fh1nx/src/graphics/command_processor.cpp`, `include/rex/graphics/command_processor.h`, `include/rex/memory/ring_buffer.h`)
1. **Zero-fill elimination on `RecordBatch::words`:**
   - Replace `std::vector<uint32_t>` zero-initializing `resize(offset + N)` in `RecordBatch::words` with a flat `RecordWords` buffer (`kInitialCapacity = 16384` words = 64 KB/batch, inline `Alloc(n)`, noinline `Grow()`) so `PacketWriteRegister`, `PacketWriteRegistersFromMem`, and `RecordRegisterRun` never zero-fill before overwriting.
2. **Inline `>= 0x2200` fast path & `RingBuffer` branch hints:**
   - Added `static_assert` proving all scratch/side-effect/always-matters registers (`SCRATCH_*`, `COHER_STATUS_HOST`, `DC_LUT_*`, `VGT_EVENT/DRAW_INITIATOR`) are `< 0x2200`, and added `>= 0x2200` fast paths in `PacketWriteRegister` and `PacketWriteRegistersFromMem` bypassing scratch flush/callback/always-matters checks.
   - Added `[[likely]]`/`[[unlikely]]` hints to `RingBuffer::AdvanceRead`/`BeginRead`/`EndRead` while keeping `< capacity_` intact (preserving the circular wrap invariant on the primary ring buffer where `EndRead` only wraps when `read_range.second != nullptr`).

### 2C. Recorder Per-Draw Hot-Path Optimizations (`FH1-nx/src/renderer/fh1_dk_dibujos.cpp`, `fh1_dk_render.h`, `fh1_dk_graphics.cpp`)
1. **4-entry direct-mapped `ShaderDe` fast cache** (`ultima_busqueda_` expanded from 1 slot per stage to 4 slots per stage indexed by `(uintptr_t(&entrada) >> 5) & 3`): catches alternating shaders within a pass without falling into `ShaderDeLento` + `memo_variantes_.Variante` (~1,000 misses/frame saved).
2. **Inline 24-byte fetch compare (`FetchIgual24`)** in `fh1_dk_dibujos.cpp` replacing `std::memcmp(..., 24)` in both `enlazar` and `texturas_previas_` loops.
3. **Eliminate redundant `std::memcmp(g_.pase, claves, sizeof(claves))`** at `fh1_dk_dibujos.cpp:2079` (`if (!g_.pase_valido || cambio_pase)` so `OlvidarEstado()` invalidations are always respected).
4. **Dirty-gated shared constant scans (`bucles` + `tabla_entradas`):**
   - Track `generacion_bucles_` in `Deko3dCommandProcessor` (bumped when any register in `0x4908..0x4927` is written; passed in `PeticionDibujo`).
   - Only copy `r[LOOP_00..31]` into `compartidas_` when `p.generacion_bucles != compartidas_bucles_gen_`, and in `EmpujarCompartidas` split `{1360, 1520}` into `{1360, 1488}` (gated on `bucles_sucios`) and `{1488, 1520}` (gated on `entrada != sombra_entrada_previa_`), cutting 160 of 288 bytes (56 %) from every draw's shared-UBO diff scan!

---

## Audit Results (Batch 1 & Batch 2 — All Passed)
- **Host Unit Tests (10/10 PASSED):**
  - New `tools/tests/run_mosaico_cache_test.sh` (`mosaico_cache_test.cpp`): verified 4-way set-associative lookup, Tile-1/Tile-2 predicated coexistence (zero bin-thrash), non-predicated sharing across tiles, LRU in-place eviction preserving vector capacity, `EscrituraMosaico` inline bytes, and `ZPD` `desde_entrada` vs internal-write semantics.
  - Updated `tools/tests/run_dr_test.sh` (`dr_test.cpp`): verified linear `PresupuestoEfectivo` ramp across `[34.5, 37.0] ms` and zero 2-second oscillation after step-up.
  - All existing host suites (`batch3_logic`, `host_config_fh1nx`, `copia`, `ritmo`, `salidas`, `trozo`, `uso`, `variante`) passed.
- **Switch AArch64 `-fsyntax-only` (5/5 PASSED):**
  - `fh1_dk_graphics.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_dibujos.cpp`, `command_processor.cpp`, `ring_buffer.cpp`.
- **TOML Validation:** Both `app/fh1_switch_defaults.toml` and `.local/sd/switch/fh1-nx/fh1nx.toml` parsed cleanly via Python `tomllib`.
- **Critical Audit Catches Resolved Before Build:**
  1. Preserved `!g_.pase_valido` guard alongside `cambio_pase` in `fh1_dk_dibujos.cpp` so `OlvidarEstado()` after `CambiarDeRanura`/`CortarTrabajoSiToca`/`EnviarParcialSiToca` always re-applies render targets.
  2. Preserved `< capacity_` in `RingBuffer::BeginRead` so circular wrap invariants in `EndRead` remain exact.
  3. Verified deferred sky draws never prematurely mark `sombra_bucles_generacion_` / `sombra_entrada_previa_` clean (updates stay inside `if (por_diferencias && !es_cielo)`).
  4. Reserved `reserva = 7` slots for `MarcarGpu(kGpuHuecoEntreTrabajos)` so `EmpezarPase`'s closing mark always fits after a partial-submit gap mark.

## Build & Stage Checklist
1. Build `/home/kaze/Port/FH1-nx/out/nx-lto-novol/fh1nx.nro`.
2. Run `tools/find_self_loops.py` on `fh1nx.stripped.elf`, verify `NRO0` magic, validate staged `fh1nx.toml` with Python `tomllib`.
3. Stage `fh1nx.nro` (and verified `fh1nx.toml`) to `/home/kaze/Port/FH1-nx/.local/sd/switch/fh1-nx/`.

