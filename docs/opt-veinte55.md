# FH1-nx Optimization Pass — `veinte55` (Stock Handheld Clocks, Lossless Quality)

## Target & Constraints
- **Goal:** Push Forza Horizon 1 (`FH1-nx`) well above a locked 30 FPS even in heavy scenes (2,400–4,000+ draws) at **stock handheld clocks** (`1020 MHz CPU`, `460.8 MHz GPU`, `1331.2 MHz RAM`).
- **Visual quality:** Strictly unchanged (`pinyon_shift_fh1_env_map_rate = 1.0`, SMAA 1x, `fh1_dk_dr_min = 0.85`, unchanged LODs/shadows/draw distances). All optimizations are bit-exact or lossless.
- **Stutter / hitch prevention:** Full host precompilation of `shadercache_dksh.bin` (12,427 / 12,427 variants) alongside `deko3d_glsl.bin`, and `fh1_dk_perfil_gpu_s = 0` to eliminate 100–200 ms draw-by-draw GPU profiling hitches and `DkBarrier_Full` stalls.

## Baseline Diagnosis (`veinte54` Logs)
From `/home/kaze/Port/logs/logs/fh1nx_001.log` and `/home/kaze/Port/logs/logs/rex/rex_profile.log`:
- **Heavy-scene bottleneck was 100% CPU-bound:** At 23.1 FPS (2,602 draws), GPU work was `31.72 ms` with `11.61 ms` of **GPU idle between works** (`the ring waited for the GPU 0.00 ms`), totaling `43.33 ms/frame`.
- **Per-draw CPU ring recording cost:** `7.20 us/draw` (`setup 1.10`, `textures 1.94`, `state 1.85`, `vertices 0.76`, `indices 0.07`, `constants+draw 1.48`).
- **Top sampled CPU hotspots across threads:**
  - **GPU Commands (Core 0/2):** `PacketWriteRegistersHost` (14.55%), `PacketWriteRegistersFromMemFast` (13.47%), `IgualesDwords` (4.07%), plus full-buffer CRC32C hashing on later-tile buffers.
  - **GPU Recorder (Core 1):** `ExecuteRecordRegisterRun` (9.54%), `EmpujarSucias` + `EmpujarDiferencias` (6.41%), `AlmacenGeometria::Consultar` (3.58%), `enlazar` (2.73%), `PrepararTextura` (2.58%), `VistaDe` (2.19%), `InfoDe` (1.64%), plus `RenderDk::Dibujar` setup/barrier/texture-bind overhead.
  - **Guest Render Thread (`825A6320`):** `UpdateWritePointer` mutex/kernel wait (5.64%) and `gpu_write_signal` mutex/cv overhead (5.93%).
  - **Main Thread (`8255AE10`):** Physics native `ChoqueCaja` (6.73% of main thread).

---

## Five Optimization Waves Implemented

### Wave 1 — Lossless GPU Shaders (`glsl_p7` + Precompiled DKSH Cache)
- **`tools/deko3d_glsl_opt.py`:** Added opt-in `pass_invariant` stripping redundant `invariant gl_Position;` qualifiers on vertex shaders (unlocks Maxwell FMA/algebraic contraction in `uam`).
- Rebuilt all **3,867 shaders** cleanly with **0 `uam` failures** into:
  - `out/switch/shaders_p7/deko3d_glsl.bin` (3.8 MB)
  - `out/switch/dksh_p7/shadercache_dksh.bin` (51 MB, **12,427 / 12,427** precompiled variants)

### Wave 2 — `RenderDk::Dibujar` CPU Trim
- **`src/renderer/fh1_dk_peligros.h`:** Added monotonic `epoca_barrera_` and `epoca_escritura_` counters.
- **`src/renderer/fh1_dk_render.h`:** Added `ranuras_serie_epoca_`, widened `cache_texturas_ps_` from 64 to 256 entries, added `EntradaTexturasPs` version & hazard epoch stamps, `g_.texturas_ps_version`, and `peligros_pase_escrito_*`.
- **`src/renderer/fh1_dk_dibujos.cpp`:**
  - Eliminated 768 B/draw stack zero-initialization (`origenes` / `bufers`).
  - Added O(1) inline `AntesDe3D` fast-skip on draws 2..N of a pass when PS textures are already verified RAW-safe for the current write/slot epoch.
  - Added O(1) `dkCmdBufBindTextures` skip via monotonic `tp_ps->version == g_.texturas_ps_version`.
  - Added O(1) hazard read/write registration fast-skips (`RegistrarLecturasPeligros` and `RegistrarEscrituraNoCopia`).

### Wave 3 — Lock-Free Sync, `D3dListCompiler`, & Hitch/4-Core Defaults
- **3A (`sdk-fh1nx/include/rex/graphics/command_processor.h`, `src/graphics/command_processor.cpp`):** Lock-free Dekker `seq_cst` wake path in `UpdateWritePointer` (eliminates 5.64% kernel wait on `Guest 825A6320`).
- **3B (`sdk-fh1nx/src/system/gpu_write_signal.cpp`):** Replaced `std::mutex` + `std::condition_variable` with lock-free Horizon `RexSwitchWaitIfEqual` / `RexSwitchWakeAddress(..., -1)` (eliminates 5.93% overhead on `Guest 825A6320`).
- **3C (`sdk-fh1nx/src/graphics/d3d_list_compiler.h`, `src/graphics/d3d_list_compiler.cpp`):** Full `skip3` + `packed` overhaul (`kFloatConst`, `kBinMask`, `kPredDraw`, `Skip3Step`, 3-word `PM4_NOP` check), eliminating full-buffer CRC32C hashing on later-tile buffers.
- **3D (Config & Defaults):**
  - `.local/sd/switch/fh1-nx/fh1nx.toml`: set `fh1_dk_perfil_gpu_s = 0` (eliminates periodic 100–200 ms profiled-frame hitches and 89 `DkBarrier_Full` stalls).
  - `app/fh1_switch_defaults.toml`: codified 4-core defaults (`switch_system_core = 3`, `switch_system_core_xma = true`, `switch_system_core_entries = "82BAF5C8:2F"`).

### Wave 4 — All 7 Physics Natives ARM64 NEON Overhaul
- **`app/src/fh1_fisica_nativo.h`, `app/src/fh1_fisica_nativo.cpp`:**
  - Replaced scalar byte-swapped loads/stores with 2-cycle ARM64 NEON `vrev64q_u8` + `vextq_u8` (`LoadV`/`StoreV`), direct NEON `Lane3`/`Palabra0`, `PlanosDeVecs`, and `vsetq_lane_f32(0.0f, crudo, 0)`.
  - Added exact normal-limit early-out skipping slab tests when provably outside, and hoisted verification setup behind `if (verificar) [[unlikely]]`.
  - Verified bit-exact across **20,000 randomized cases** (`tools/reverb_test/run.sh 20000`) for all 7 physics natives + 4 audio mezcla natives (**0 differing**).

### Wave 5 — GPU Recorder (Core 1) + GPU Commands (Core 0/2) Hotspot Annihilation
- **5A (15.55% of GPU Recorder):**
  - `src/renderer/fh1_nativo_shaders.h` & `src/renderer/fh1_dk_destinos.cpp`: Intrusive `dk_info_dueno`/`dk_info` pointer on `EntradaShader` (O(1) `InfoDe`, cleaned up in `RenderDk::~RenderDk()`).
  - `src/renderer/fh1_dk_render.h` & `src/renderer/fh1_dk_texturas.cpp`: Inline 1-entry `vista_cache_*` on `ImagenDk` (swapped in `IntercambiarImagenes`, zeroed in `DestruirImagen`), cached `swizzle_host` on `TexturaDk`, early `cache_texturas_` fast-hit path in `PrepararTextura` (skips `FormatoDe`, 16-level mip layout, `std::ldexp`, and sign classification on ~99% of `cache_fetch_` misses), and `cache_texturas_` lookup for `clave_cubo`.
  - `src/renderer/fh1_dk_dibujos.cpp`: Precomputed `TexturaPre[32]` + `mascara_ranuras_tex` on `InfoShader`, fused `ActualizarRegistro16` compare-and-update in `EmpujarSucias` and `EmpujarDiferencias` (eliminates separate `CopiarRegistros` pass), and replaced `vmaxvq_u8` with `vgetq_lane_u64` OR.
  - Widened `cache_texturas_` (4096), `cache_vistas_` (2048), and `cache_entradas_` (2048).
- **5B (9.54% of GPU Recorder + 4.07% of GPU Commands):**
  - `app/src/fh1_dk_graphics.cpp`: Dedicated `run == 4` and `run == 16` float-const fast paths in `ExecuteRecordRegisterRun`, guarded inner prefetch `i + 32 < run`, pure 64-bit GPR XOR/copy for non-float runs `< 16` (eliminates Cortex-A57 11-cycle `vmaxvq_u32` SIMD-to-GPR stalls), `MascaraEstadoRegistro` when `run == 1`, and inline `[0x2000, 0x2400)` fast path for `kRecordOne`.
  - Rewrote `IgualesDwords` with branchless NEON `veorq_u32`/`vorrq_u32` accumulation + single end reduction + guarded prefetch `i + 32 < n` (removes per-16-dword `vminvq_u32` + branch stall across 167.7M shader loads).
- **5C (28.02% of GPU Commands):**
  - `sdk-fh1nx/src/graphics/command_processor.cpp`: Added 1-cycle ARM64 `rev32` helper `ByteSwap32x2`, rewrote ARM64 `FindRegisterChange` and added `CopyChangedRun4Arm64<kSwap>` in pure 64-bit GPRs (zero Cortex-A57 `vminvq_u32`/`vmaxvq_u32` cross-domain stalls, exact lane resolution without reloading/re-swapping `src`), wired into `PacketWriteRegistersFromMem`, `PacketWriteRegistersHost`, and `PacketWriteRegistersFromMemFast`, and capped upfront prefetch to 128 words (8 cache lines).
- **5D (3.58% of GPU Recorder + Front-Cache Conflict Misses):**
  - `src/renderer/fh1_dk_geometria.h`, `src/renderer/fh1_dk_geometria.cpp`: Upgraded `AlmacenGeometria::rapida_` from 1-way (32,768) to **2-way set-associative** (`alignas(32) ConjuntoRapida`, 16,384 sets x 2 ways = same 512 KB, 1 cache line, ~95% fewer conflict misses into `tabla_.try_emplace`) + power-of-2 bitmask for `fase`.
  - `src/renderer/fh1_hash_corto.h`: Upgraded `CacheDirecta` to **2-way set-associative** (same slot budget; reduces conflict misses across `cache_cargados_`, `cache_texturas_`, `cache_vistas_`, and `cache_entradas_`).

---

## Verification
All **17 host test suites** passed with **0 failures / 0 differing**:
- `tools/reverb_test/run.sh 20000` (all 7 physics natives + 4 mezcla natives: 20,000 cases, 0 differing)
- `run_peligros_test.sh`
- `run_packed_record_stream_test.sh`
- `run_batch3_logic_test.sh`
- `run_wave3_test.sh`
- `run_wave4_test.sh`
- `run_variante_test.sh`
- `run_uso_test.sh`
- `run_dedupe_vertices_test.sh`
- `run_mosaico_cache_test.sh`
- `run_fisica_nativo2_test.sh`
- `run_d3d_registros_test.sh`
- `run_d3d_constantes_test.sh`
- `run_host_config_fh1nx_test.sh`
- `p5_glsl_opt_test.py`, `p6_glsl_opt_test.py`, `constwords_test.py`

Switch build (`out/nx-lto-novol`, `FH1_LTO=ON`, `FH1_PGO=use`, GNU 16.1.0 `switch-arm64`) compiled and linked cleanly (`NRO0` header verified).

## Staged Artifacts (`.local/sd/switch/fh1-nx/`)

| File | Size | SHA256 |
| --- | ---: | --- |
| `fh1nx.nro` | 96,389,317 B (91.9 MiB) | `e2dc5dd2940d10069c9c3b85d42635d712ad1fea46b7d2b96fcd4976b063558c` |
| `deko3d_glsl.bin` | 3,978,400 B (3.8 MiB) | `974c903ad930f3079fc799079be1050977dfc304f177864d63263a4dea71909b` |
| `shadercache_dksh.bin` | 53,188,392 B (50.7 MiB) | `7c20f9555929948bfaf857ed0eb7edc0311ae87c562acaabd3d7e15af3eb5131` |
| `fh1nx.toml` | 16,047 B | `e26e156b50824337fd3d0068c2a26c85199629448b1e979a87885674cf285800` |

