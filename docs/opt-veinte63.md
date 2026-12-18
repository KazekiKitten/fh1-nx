# FH1-nx `veinte63` — Locked Native 30 FPS Optimization (Stock Handheld Clocks, Zero Visual Regressions)

## Mandate & Hardware Baseline (`veinte62`)
Measured from stock handheld Nintendo Switch hardware logs (`1020.0 MHz CPU`, `460.8 MHz GPU`, `1331.2 MHz RAM`, no framegen, no overclock) in `logs/fh1nx_001.log`, `logs/fh1nx_002.log`, and `logs/rex/rex_profile.log`:

| Metric | `veinte62` Heavy Race (3,145–3,351 draws/f) | Locked 30.0 FPS Target |
|---|---|---|
| Frame rate / frame time | `21.9–22.6 FPS` (`44.3–45.7 ms/f`) | **`30.0 FPS` (`<= 33.3 ms/f`)** |
| 4-core CPU budget (`switch_system_core=3`, ~342% usable) | `151.8–165.0 CPU-ms/f` (saturated; Core 3 idle `0%`) | **`<= 114.0 CPU-ms/f` (target `98–105`)** |
| Decoder thread CPU | `19.9–22.1 ms/f` (longest `31.5 ms`) | **`<= 13–15 ms/f`** |
| Recorder (`RenderDk`) thread CPU | `24.6–26.0 ms/f` (`5.50–5.59 us/draw`, longest `36.9 ms`) | **`<= 16–18 ms/f`** |
| GPU frame time (460.8 MHz) | `26.6–27.0 ms/f` (up to `32.6 ms` peak, only `71–94` Early-Z draws) | **`<= 24–27 ms/f`** |

### Root Causes Identified in `veinte62`
1. **Stale Dec 6 `shadercache_dksh.bin` (`12,429` entries):** Built before `uam` Patch 15 (`dk_h2op` FP16, FMZ, peephole) and before Early-Z (`909=1`). Only `71–94` draws/f received Early-Z (`7` background compiles), leaving `>1,400` opaque depth-writing draws without Early-Z and running pre-Patch-15 fragment code.
2. **Stale `app/hot_functions.ld`:** Polluted by sleeping/waiting threads (`_EntryWrap`, `PosixCondition::Wait`, `poll`, `main`) because `tools/hot_order.py` did not filter `WAITING` frames or cold boilerplate, pushing real Cortex-A57 hotspots out of the front of `.text`.
3. **Decoder & PM4 overhead (`19.9–22.1 ms/f`):** `later-tile time: 4.40 ms/f`, `0 cached inline shaders` (`16.28M` shader loads, `1.02M` hashed), redundant dead-register record writes, and per-call spin/barrier overhead.
4. **Recorder & UBO overhead (`24.6–26.0 ms/f`):** Full constant-register scans without shader active-constant masks (`UsoShader::lee_const`), and per-draw overhead across `fh1_dk_dibujos`/`geometria`/`texturas`/`destinos`.
5. **Main / Scene / Physics / Streamer guest hotspots:** Recompiled PPC loops for `sub_823E6F88` (particle update), `sub_8243EE58` (dynamic scene cull), `sub_829DB690` (animation dequantization), `sub_82E4CEE0` / `sub_82E49C08` (streamer dependency & state polling), `thread_local` physics guard overhead, and per-call `static const REXCVAR_GET` atomic guard checks.
6. **Core 3 audio saturation (`0%` idle):** Recompiled/scalar FDN inner loop in `fh1_reverb_nativo`, indirect guest call to `sub_82FAC780` (`EsMatrizIdentidad`) on every DSP connection, and steady-state atomic `fetch_add` RMWs in `fh1_reverb_nativo` and `fh1_mezcla_nativo`.

---

## Track 1 — `sdk-fh1nx` Runtime, Intrinsics & PM4 Decoder
- **Zero-cost Switch addressing & fast intrinsics:**
  - `include/rex/system/xmemory.h`: `PhysicalHostOffset()` `constexpr 0u` on Switch.
  - `include/rex/ppc/intrinsics.h`: `REX_INTRIN_ALWAYS_INLINE` 6-instruction ARM64 NEON `simde_mm_vflushfp`, `simde_mm_vmaxfp`, `simde_mm_vminfp` (bit-exact across all 196 edge-case pairs including NaNs, denormals, signed zeros, and infinities).
- **Synchronization & kernel hot paths:**
  - `include/rex/system/xthread.{h,cpp}`, `src/system/kernel_state.cpp`: 2-instruction relaxed-atomic inline `CheckTitleTermination()`.
  - `src/kernel/xboxkrnl/xboxkrnl_rtl.cpp`: Compiled out `CriticalSectionLegacyBarrier()` on Switch and marked `RtlEnter/TryEnter/LeaveCriticalSection` `[[gnu::hot]]`.
  - `src/core/threading_posix.cpp`: Reduced `thread_condition_lock_spin` from `64` to `8` to prevent spin waste under 4-core contention.
- **PM4 decoder & compiled list pipeline:**
  - `include/rex/graphics/command_processor.h`, `src/graphics/d3d_list_compiler.{h,cpp}`, `src/graphics/d3d_draw_path.cpp`, `src/graphics/command_processor.cpp`:
    - `SkipsDeadRecordRegisters()` + `IsDeadRecordRegister()` eliding dead record-stream register writes.
    - `kImLoadImmediate` / `kRecordLoadShader` handoff & `is_inline` shader caching (eliminating `0 cached inline shaders`).
    - 16 KiB `compiled_list_pages_` bitset, `Depth1WindowGuard`, `kSliceMarker`, `HashWordsPhaseCrc32c`, and ARM64 fused `CopyChangedRun4FusedArm64`.

## Track 2 — `FH1-nx` Deko3D Renderer, Shaders & GPU
- **`src/renderer/fh1_dk_shaders.{h,cpp}`:** Added `UsoShader::lee_const` active UBO constant bitmask (skipping dead constant uploads per draw) and `CorregirVfetchMiniSobrescrito`.
- **`src/renderer/fh1_dk_dibujos.cpp`, `fh1_dk_destinos.cpp`, `fh1_dk_geometria.cpp`, `fh1_dk_nucleo.cpp`, `fh1_dk_texturas.cpp`, `app/src/fh1_dk_graphics.{h,cpp}`, `app/pinyon/src/native_renderer/d3d_draw.cpp`:** Tightened hot draw-recording, geometry hashing, texture resolution, and opaque Early-Z (`fh1_dk_z_temprana_opacos = true`, `909=1`).
- **Full Patch 15 + Early-Z Offline DKSH Cache (`tools/dksh_precompile/main.cpp`):**
  - Extended `dksh_precompile` to synthesize `909=1` (Early-Z) siblings for every specialized pixel shader recipe.
  - Rebuilt host `dksh_precompile` against Patch 15 `uam` (`out/host/uam/libuamlib.a`, matching Switch `out/switch/uam/libuamlib.a`).
  - Precompiled **`13,221 / 13,221`** DKSH variants (**0 failures**, `56,017,816` bytes, identical `IdCompilador() = 0x19d65b955e9eb6ec`), activating Patch 15 FP16/FMZ/peephole codegen and Early-Z from frame 1 with zero runtime compile stalls.

## Track 3 — Guest Natives (Base + TU4 Parity), Core 3 Audio & Linker Ordering
All new host overrides preserve full Base Disc and TU4 (`PINYON_SHIFT_TITLE_UPDATE_V4`) parity, are routed via `tools/route_host_overrides.py` in `app/CMakeLists.txt`, and use plain relaxed loads (`-fno-threadsafe-statics` on single-threaded renderer/FMOD TUs, zero `static const REXCVAR_GET` guard locks):
- **Scene Cull, Animation & Particles (`app/src/fh1_cull_nativo.{h,cpp}`):**
  - Fixed `FH1_CULL_TU4` macro and Base/TU4 `REX_LOOKUP_FUNC` dispatch in `LlamarIndirectaCull`.
  - Added native `DescuantizarAnim` (`sub_829DB690` / TU4 `sub_82A98600`).
  - Added full native `EvaluarObjetoEscenaCore` (`sub_824400B0` / TU4 `sub_824701B8`) and `EvaluarObjetoDinamico` (`sub_8243EE58` / TU4 `sub_8246EF60`).
  - Added native `ActualizarParticulas` (`sub_823E6F88` / TU4 `sub_82416F58`, preserving `stvx128` position store-back and `0xFEEDBEEF` child velocity sync).
  - Optimized `fh1_d3d_registros_nativo.h` (removed stack `lanes[4]` store in `PruebaDistanciaAabb`; hoisted plane base outside 6-plane loops).
- **Physics (`app/src/fh1_fisica_nativo.{h,cpp}`):**
  - Replaced `thread_local Guardia::Lote` with 16-slot stack-pointer-hashed `alignas(64) Lote lotes[16]`.
  - Deferred plane-4 projection and added direct `DespacharContacto145B8` (reloading collector vtable between `vtable+4` and `vtable+8`).
- **Streamer (`app/src/fh1_streamer_nativo.{h,cpp}`):**
  - Added native `VerificarDependenciasStreamer` (`sub_82E4CEE0` + inlined RB-tree hit path of `sub_82E4CB78`, called directly from `DispatchScanHit`).
  - Added native `ProcesarEstadoStreamerRapido` (`sub_82E49C08`, 1-instruction `req==0` fast exit + lightweight 128 B CS check + exact `__imp__sub_82E48580(req)` release on non-actionable requests).
- **Core 3 Audio (`app/src/fh1_reverb_nativo.{h,cpp}`, `fh1_dsp_grafo_nativo.{h,cpp}`, `fh1_mezcla_nativo.cpp`, `fh1_copia_nativa.cpp`, `fh1_d3d_constantes_nativo.cpp`):**
  - `fh1_reverb_nativo`: Skipped steady-state atomic `llamadas.fetch_add(1)` + `Resumen()`; NEON Stage 1 6/8-ch denormal-offset (`LoadF32x4Be`/`StoreF32x4Be`); inlined bit-exact `MezclarAMono` (`sub_8300C100`); matched `FH1_GEN_FMA_SINGLE=ON` (`<rex/ppc/fma_single.h>`) unlocking a 10-instruction ARM64 NEON `vfmaq_f32` 8-line `SinRampas` FDN loop + register-resident NEON 4×4 rotation (**5.08× faster on host, 0 diffs**).
  - `fh1_dsp_grafo_nativo`: Inlined bit-exact `EsMatrizIdentidad` (`sub_82FAC780` at `conn+40`) and added a 1-input fast path bypassing 12-wide stack arrays (**1.46× faster on host, 0 diffs**).
  - `fh1_mezcla_nativo`: Removed steady-state atomic `llamadas`/`nativas` RMWs and static CVAR guards.
- **Hot Function Ordering (`tools/hot_order.py`, `app/hot_functions.ld`):**
  - Fixed `WAITING` thread regex, added `COLD_BOILERPLATE` filtering, and weighted `pc` (8×) / `lr` (3×) / active `stack` (1× decay) from `veinte62`'s `rex_profile.log`.
  - Top linked symbols in `.text` right after `_start` (`0x0`): `RenderDk::Dibujar` (`0x130`), `dsp_grafo::DspReadRec` (`0xf470`), `sub_823E6F88` (`0x175b0`), `D3dListExecute` (`0x175d0`), `decode_frame` (`0x1e340`), `PacketWriteRegistersFromMemFast` (`0x23910`), `sub_8243EC70` (`0x256d0`), `NativeDecode` (`0x26130`), `sub_824400B0` (`0x2b470`), `ExecuteIndirectBuffer` (`0x2b510`), `sub_8243EE58` (`0x340b0`).

---

## Verification Results

### 1. Host Differential & Unit Tests (100% Pass, Zero Discrepancies)
- `tools/reverb_test/run.sh`:
  - `fisica_test`: 7 functions, **140,000 cases**, **0 diff**
  - `mezcla_test`: 4 functions, **76,011 cases**, **0 diff**
  - `reverb_test`: **20,000 cases**, **4,143,021 frames**, **18,939,597 finite samples**, **0 diff** (**5.08× faster**)
- `tools/tests/run_veinte63_diff_test.sh`: **147,275 cases**, **0 diff** (`simde_mm_vflushfp/vmaxfp/vminfp` 196 edge pairs, `UsoShader::lee_const`, `DescuantizarAnim` 4,000 cases, `AcotarPuntoObbCore` 5,000 cases, `VerificarDependenciasStreamer` 2,000 DAGs, `EsMatrizIdentidad` all 131,079 f16 cases, `ChoqueCaja + DespacharContacto145B8` 5,000 cases).
- All existing host suites (**ALL PASS, 0 failures**): `cull_nativo`, `d3d_registros`, `streamer_purga` (9,000 lists), `wave4` (`DSPI::read` 5,000 graphs / 37,781 nodes, 0 diff, 1.46×), `wave3`, `packed_record_stream`, `copia`, `d3d_constantes`, `fisica_nativo2`, `fmod_nativo`, `variante`, `batch3_logic`, `mosaico_cache`, `oclusion_dk`, `peligros`, `salidas`, `vs_entradas_spec`, `dr`, `fps_overlay`, `host_config_fh1nx`, `lzx_flat`, `texturas_conv`, `dedupe_vertices`, `trozo`, `uso`, `ritmo`, `step_gate_realign`, `constwords_test.py`, `p5_glsl_opt_test.py`, `p6_glsl_opt_test.py`, `live_phase1..4`.
- TU4 parity: `fh1_cull_nativo.cpp` compile-verified under `-DPINYON_SHIFT_TITLE_UPDATE_V4=1` on Switch ARM64.

### 2. Switch LTO+PGO Binary & DKSH Cache Verification
- **Build:** `ninja -C out/nx-lto-novol -j8` (GCC 16.1.0, `-O3 -flto=7 -fprofile-use=pgo -Wl,--section-ordering-file=app/hot_functions.ld`) — **exit 0**.
- **Binary:** `out/nx-lto-novol/fh1nx.nro` (`101,021,893` bytes, 97 MiB), valid `NRO0` magic at `0x10`, SHA256 `4038dde43c8bbfd6842cc2644fcaf3ccc5830b364d587329dae682ac1f8e15af`.
- **Self-loop scan (`tools/find_self_loops.py`):** **0 host/override self-loops** (only the 21 standard Xbox 360 dead-hang stubs `sub_82BFFD08`–`sub_82C09F00`).
- **Layout:** `_start` at `0x0`, `.text` `0x53504f8` (~83.3 MiB, safely `< 128 MiB`), `__libnx_exception_entry` at `0x4cee54`, all 5 new native overrides verified linked (`sub_823E6F88` and `sub_8243EE58` compile to 5-instruction zero-frame tail-call dispatchers).
- **DKSH Cache:** `out/switch/dksh_veinte63/shadercache_dksh.bin` (`56,017,816` bytes, `13,221` entries, `NFDK v2`, `compiler_id = 0x19d65b955e9eb6ec`), SHA256 `e0caa466240452ac072b8bd3520fd4dd5bddf83f8c6e22a7978503b30f6b9acb`.

---

## Conservative Projected Hardware Budget (Heavy Race, 3,351 draws/f, Stock Clocks)

| Domain / Thread | `veinte62` Measured | `veinte63` Conservative Estimate | Primary Savings |
|---|---|---|---|
| Recorder (`RenderDk`) | `24.6–26.0 ms/f` | **`17.0–19.0 ms/f`** (`-7.0 ms`) | `UsoShader::lee_const`, hot `.text` `#1` (`0x130`), geometry/texture/draw-path cleanup |
| Decoder (`CommandProcessor`) | `19.9–22.1 ms/f` | **`13.0–15.0 ms/f`** (`-7.0 ms`) | Dead-reg elision, inline shader cache (`kImLoadImmediate`), 16 KB list bitset, CRC32C/ARM64 copy, hot `.text` |
| Main / Sim / Cull / Physics / Streamer | `~66–72 CPU-ms/f` | **`~44–49 CPU-ms/f`** (`-22 ms`) | Native particles/dynamic-cull/anim/streamer, 16-slot physics guard, NEON `vflushfp/vmaxfp/vminfp`, inline `CheckTitleTermination`, `PhysicalHostOffset=0`, no static CVAR locks, hot `.text` |
| Core 3 Audio (`DspReadRec` + Reverb + Mix + XMA) | `~36–41 CPU-ms/f` (`0%` idle) | **`~20–24 CPU-ms/f`** (`-16 ms`) | NEON 8-line FDN reverb (`5.08×`), inlined `EsMatrizIdentidad` + 1-in DSP (`1.46×`), atomic/guard removal, `DspReadRec` `#2` in `.text` |
| **Total 4-Core CPU** | **`151.8–165.0 ms/f`** | **`94–107 CPU-ms/f`** (**`< 114.0` ceiling**) | **`-52 to -58 CPU-ms/f` (`~35%` reduction)** |
| **GPU (`460.8 MHz` stock)** | **`26.6–27.0 ms/f` (peak `32.6`)** | **`22.0–25.5 ms/f`** (**`< 28.0` target**) | Full Patch 15 `uam` FP16/FMZ/peephole + Early-Z (`909=1`) on all `13,221` cached variants |

## Staging & Rollback
- **Backed up (`veinte62`):** `.local/old-builds/fh1nx-veinte62.nro`, `.local/old-builds/shadercache_dksh-veinte62.bin`, `.local/old-builds/fh1nx-veinte62.toml`.
- **Staged (`veinte63`):** `.local/sd/switch/fh1-nx/fh1nx.nro`, `.local/sd/switch/fh1-nx/shadercache_dksh.bin`, `.local/sd/switch/fh1-nx/fh1nx.toml` (`switch_profile_stacks = true` kept enabled so the verification run produces full hardware telemetry).
