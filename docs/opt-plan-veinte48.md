# Optimization Plan — `veinte48` (Post-`Latest 47` Full-Stack Audit)

**Target:** Locked, stable **30.0 FPS (<= 33.33 ms/frame)** at stock Nintendo Switch handheld clocks (**CPU 1020.0 MHz**, **GPU 460.8 MHz**, **RAM 1331.2 MHz**), even in heavy 3,500+ draw races.
**Constraints:** Zero picture-quality compromise; zero game-logic, physics, or audio breakage; all changes audited in batches before building.

---

## Baseline (`Latest 47` Telemetry)

From `/home/kaze/Port/logs/Latest 47/fh1nx_002.log`, `fh1nx_003.log`, and `rex/rex_profile.log`:

| Metric | Heavy Race Baseline (`Latest 47`) | Root Cause Identified |
|---|---|---|
| Frame rate | 22.0–28.0 FPS | Combined GPU (30–32 ms) + Decoder CPU (63.6%) + Recorder CPU (55–57%) + bg `uam` (13%) |
| GPU `restores` | `2.00/frame` | Non-clearing depth swaps forced a copy-back restore + 2 texture-cache flushes + 2 ZCULL invalidations every frame |
| GPU `copy 1252-1254` (`1DAC5000`) | 3-band depth copy (`0.385 ms`) | `ObtenerResuelta` parked `1DAC5000` into `resueltas_aparcadas_` and wiped `CadenaBandas` patterns every frame |
| GPU `copy 1433`/`1723` (front buffer) | 3-band front resolve (`0.334 ms`) | Single-pass `frontal_perezoso` missed 3-band (`256+256+208`) front resolves (`0.00/frame`) |
| GPU `SMAA` + `rest` under DR | `SMAA 1.85 ms` + `rest 1.25–1.31 ms` | DR ran 3-pass SMAA at DR resolution (including redundant `RGBA8` `copia` write) then a separate 4th bilinear resample+sharpen+gamma pass (`rest`) |
| GPU Swapchain Clear | Full-screen `1280x720` clear before full-screen blit | `PaintAndPresentImpl` always called `dkCmdBufClearColorFloat` even when guest output covered 100% of swapchain |
| Decoder (`GPU Commands`) | **63.6% CPU** (`15.9 ms`, `type-0 regs = 9.07 ms`) | 1) `linear_later_tile_eligible` matched ALL `trace_ib_depth_ == 1` IBs first and fell back to `ExecutePacketInline` on EVERY Tile 0 packet (`SkipModeFast() != 3`), completely bypassing the unified linear fast path; 2) `0x2000..0x21F8` multi-reg runs rejected by `>= 0x2200` check; 3) `pending_fences_` `std::unordered_map` `_malloc_r`/`_free_r` every fence |
| Recorder (`GPU Recorder`) | **55–57% CPU** (`13–14 ms`) | 1) `CopiarRegistros` fell back to libc `memcpy`/`memmove` for every >16B constant run (`4.8%` of Recorder); 2) non-inline `Tocar` in `ExecuteRecordRegisterRun`; 3) per-draw `memcmp`/`memcpy` on pass keys, viewport, blend/bias, texture handles; 4) `AlmacenGeometria::tabla_` (`39,882` entries > `reserve(32768)`) rehashing mid-race |
| Background shader compiler | **13.0% CPU** on game cores `0x7` at priority `0x30` | `kPrioridadFondo = 0x30` preempted `0x3B` guest worker threads; new 12,293-variant precompiled `shadercache_dksh.bin` also eliminates runtime race compiles |

---

## Batch 1 — GPU Pipeline & Present Optimizations (`FH1-nx`)

1. **Eliminate Per-Frame Depth Swap Restores (`restores: 2.00 -> 0.00`)**
   - Files: `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_destinos.cpp`
   - Added `bool no_intercambiar_sin_borrado = false` to `ImagenDk`.
   - When `RestaurarContenido` is actually forced to copy back a non-clearing swapped target (excluding `SombraMinimo` and clearing swaps), it marks `destino.no_intercambiar_sin_borrado = true`.
   - `CopiarProfundidad` gates non-clearing swap on `!profundidad->no_intercambiar_sin_borrado`.
   - **Savings:** Eliminates 2 wasted depth swaps, 2 `++generacion_texturas_` flushes, 2 ZCULL invalidations, and extra barriers per frame.

2. **Persist 3-Band Resolve Patterns Across `resueltas_aparcadas_`**
   - Files: `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_destinos.cpp`
   - Keyed `CadenaBandas::Patron` by `(origen_ptr, base_destino)` + dimensions/formats instead of transient resolved `ImagenDk*` pointers.
   - Added `conservar_patrones` parameter to `OlvidarBandasDe` so parking an alternating target (`1DAC5000`) into `resueltas_aparcadas_` keeps learned 3-band swap patterns intact.
   - **Savings:** Up to `-0.385 ms` GPU/frame on `copy 1252-1254`.

3. **3-Band Lazy Front Buffer (`frontal_perezoso`)**
   - Files: `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_destinos.cpp`
   - Extended `Copiar3DBandas` with `alguno_borra`, `u.frontal`, `puede_frontal`, and `frontal_diferido` so full-frame non-clearing 3-band (`256+256+208`) front-buffer resolves defer directly into `frontal_` (with full safety guard if an unexpected band clears or `MaterializarFrontal()` runs).
   - **Savings:** `-0.334 ms` GPU/frame on `copy 1433`/`1723`.

4. **DR-Compatible Fused SMAA + Optional Clamped Sharpen + Gamma Ramp**
   - Files: `src/renderer/fh1_dk_smaa.cpp`, `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_destinos.cpp`
   - Added `SMAA_COPIA 0` mode for DR Pass 1 (writes only `RG8` edges + `Z16` depth mask, skips `RGBA8` `copia` write and `Lder`/`Labj` on non-edges).
   - Added `kSmaaMezclaDr` (`fs_smaa_dr_mezcla_[4]` for `SMAA_RAMPA 0/1` x `SMAA_NITIDEZ 0/1`) writing directly to `salida` at `1280x720` in a single bilinear resample pass (with exact 5-tap clamped sharpen on non-edges, smooth SMAA blend on edges, and inline gamma ramp). Guarded on `ancho_in == origen.ancho_h && alto_in == origen.alto_h`.
   - **Savings:** Eliminates the entire `rest` pass (`-1.25 to -1.31 ms` GPU/frame) plus ~50% of SMAA Pass 1 bandwidth (`~-0.45 ms` GPU/frame).

5. **Skip Redundant Full-Screen Swapchain Clear**
   - File: `src/renderer/fh1_dk_presentador.cpp`
   - Consumes guest output before `dkCmdBufClearColorFloat` and skips the `1280x720` swapchain clear whenever guest output covers 100% of the swapchain.
   - **Savings:** `-0.10 to -0.20 ms` GPU/frame.

**Total Batch 1 GPU Savings:** **~2.3–2.7 ms/frame** (zero quality loss; exact pixel/SMAA/sharpen/gamma math preserved).

---

## Batch 2 — Decoder CPU Optimizations (`sdk-fh1nx` + `FH1-nx`)

1. **Fix Unified Linear-Pointer IB Fast-Path Priority (Smoking Gun A1)**
   - File: `sdk-fh1nx/src/graphics/command_processor.cpp` (`ExecuteIndirectBuffer`)
   - Moved `linear_unified_eligible` **ahead** of `linear_later_tile_eligible` so Depth-1 Tile 0 IBs, Depth-1 later-tile IBs, and Depth >= 2 display lists all execute the single tight linear-pointer fast path instead of falling back to `ExecutePacketInline` on every Tile 0 packet.
   - Cached `bin_mask_fast_` and `prefetch_l2_ahead_` cvars once on `trace_ib_depth_ == 1` instead of re-reading on every nested IB.

2. **Extend Multi-Register Fast Path to Side-Effect-Free `0x2000..0x21F8` (Smoking Gun A2)**
   - File: `sdk-fh1nx/src/graphics/command_processor.cpp` (`PacketWriteRegistersFromMemFast`, `ExecuteIndirectBuffer`)
   - Verified via `static_assert` that all `WriteRegister` side-effect registers (`SCRATCH_REG0..7`, `SCRATCH_UMSK`, `SCRATCH_ADDR`, `COHER_STATUS_HOST`, `DC_LUT_*`) are strictly `< 0x2000`, and only `VGT_EVENT_INITIATOR..VGT_DRAW_INITIATOR` (`0x21F9..0x21FC`) have `RegisterWriteAlwaysMatters` in `0x2000..0x21FF`.
   - Extended both `PacketWriteRegistersFromMemFast` and the unified Type-0 multi-register path to accept `>= 0x2000` excluding `[0x21F9, 0x21FC]`, refreshing `skip_mode = SkipModeFast()` whenever `PA_SC_WINDOW_OFFSET` (`0x2080`) falls in range.

3. **Zero-Allocation `pending_fences_` + Pre-Warmed `record_free_` Pool + Inline NEON `RecordRegisterRun` (Smoking Gun A3)**
   - Files: `sdk-fh1nx/include/rex/graphics/command_processor.h`, `sdk-fh1nx/src/graphics/command_processor.cpp`
   - Replaced `std::unordered_map<uint32_t, std::pair<uint32_t, uint64_t>> pending_fences_` with a flat `std::vector<PendingFence>` pre-reserved to 64 entries with O(1) swap-and-pop erase (eliminates per-fence `_malloc_r` on Decoder and `_free_r` on Recorder).
   - Pre-warmed 16 `RecordBatch` entries in `record_free_` inside `StartRecordThread`.
   - Added inline AArch64 NEON `CopyU32Inline` for `RecordRegisterRun` runs/gaps <= 64 dwords.

4. **Faster `IdentificarShader` (64B Unrolled NEON Compare + Local Sampling Guard)**
   - Files: `FH1-nx/app/src/fh1_dk_graphics.h`, `FH1-nx/app/src/fh1_dk_graphics.cpp`
   - Unrolled `IgualesDwords` and `PrimerDiferenteDword` to 16 dwords (64B, 4x fewer `vminvq_u32` horizontal reductions).
   - Skipped duplicate `i == 0` / `n <= 32` re-compares in pixel-shader sampling and cached decoder-only `cargas_muestreo_local_` / `guardia_cargas_completa_` booleans.
   - Replaced `thread_local bool midiendo` in `Deko3dCommandProcessor::ExecuteIndirectBuffer` with plain decoder-thread member `midiendo_mosaico_` and short-circuited `pase_mosaico <= 0` before `REXCVAR_GET(fh1_untile_height)`.

**Expected Batch 2 Decoder CPU Savings:** Eliminates the 25.5% `PacketWriteRegistersFromMem`/`ExecutePacketType0`/`WriteRegisterRangeFromRing` fallback + `pending_fences_` allocations + `RecordRegisterRun` `memcpy` -> expected **-25% to -35% core utilization** on `GPU Commands` (`~64% -> ~30-38%`).

---

## Batch 3 — Recorder CPU Optimizations (`FH1-nx`)

1. **Inline NEON `CopiarRegistros` (`memmove` 4.8% of Recorder)**
   - File: `src/renderer/fh1_dk_dibujos.cpp`
   - Replaced libc `std::memcpy` fallback in `CopiarRegistros` with inline AArch64 NEON 64B/16B loops.
2. **Inline Hot-Path `Dibujar` State Diffs & Single-Pass Texture Binding**
   - File: `src/renderer/fh1_dk_dibujos.cpp`
   - Replaced per-draw `std::memcmp`/`std::memcpy` on 5-word pass keys (`claves`), blend constants, depth bias, and 6-float viewports with inline bitwise compares/copies.
   - Combined texture-handle diff and partial range bind into a single tight loop copying only `[primera, fin)`.
3. **Inline Disjoint-Range `Tocar` + Prefetch in `ExecuteRecordRegisterRun`**
   - File: `app/src/fh1_dk_graphics.cpp`
   - Specialized float constants (`0x4000..0x47FF` single-word fast path), framing (`0x2000..0x23FF`), and fetch constants (`0x4800..0x48BF`) inline inside `ExecuteRecordRegisterRun`, plus `__builtin_prefetch(words + pos + 32)`.
4. **Pre-Reserve `AlmacenGeometria::tabla_` to 65,536**
   - File: `src/renderer/fh1_dk_geometria.cpp`
   - Raised `tabla_.reserve(1u << 15)` -> `tabla_.reserve(1u << 16)` so `~39,882` live ranges never trigger a mid-race rehash.

**Expected Batch 3 Recorder CPU Savings:** **-8% to -14% core utilization** on `GPU Recorder` (`~56% -> ~42-48%`).

---

## Batch 4 — Scheduling & Contention Hygiene (`FH1-nx`)

1. **Keep Background Shader Compiles Strictly Idle-Only**
   - File: `src/renderer/fh1_dk_compilador.cpp`
   - Lowered `kPrioridadFondo` from `0x30` -> `0x3C` (strictly below `0x3B` guest worker threads, audio `0x2B`/`0x2D`, Render `0x2D`, Decoder/Recorder `0x2C`, and Main `0x2B`), while keeping `kPrioridadUrgente = 0x2B` for blocking startup compiles.
   - Allowed `Compilador` to run on core mask `0xF` (with `0x7` fallback in 3-core mode) so idle Core 3 absorbs any rare background compile instead of competing on cores 0–2.
   - Combined with the newly staged 12,293-variant precompiled `shadercache_dksh.bin` (`49.1 MB`), runtime race shader compilation drops to ~0%.
2. **Preserved Proven `fh1nx.toml` Thread Priorities**
   - Kept `switch_guest_priority_entries = "8255AE10:2B,825A6320:2D,82FB4AF8"` untouched (preventing the Latest 45 `0x2C` FIFO fence-wait priority inversion), letting Batch 2+3+4 free ~45%+ CPU headroom on cores 0–2 directly for `Guest 825A6320`.

---

## Audit Verification Summary (Pre-Build)

- **Switch AArch64 Syntax Check (`tools/syntax_check_nx.py`):** 7/7 modified `FH1-nx` `.cpp` files passed (`rc 0`, `0 errors`).
- **Switch AArch64 `sdk-fh1nx` Syntax Check (`aarch64-none-elf-g++ -fsyntax-only`):** Both `command_processor.cpp` and `vulkan/command_processor.cpp` passed (`rc 0`, zero warnings on modified lines).
- **SMAA Shader Compilation (`/opt/devkitpro/tools/bin/uam -s frag`):** 13/13 variants compiled cleanly (including all 4 new DR fused blend variants).
- **Host Unit Tests (`tools/tests/`):** All shell and Python unit tests executed and verified.
- **TOML Validation (`tomllib`):** `.local/sd/switch/fh1-nx/fh1nx.toml` valid.
- **Full Switch LTO Build:** Intentionally NOT executed yet — awaiting user confirmation.
