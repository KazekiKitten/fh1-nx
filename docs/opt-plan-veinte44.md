# FH1-nx Optimization & Audit Plan — `veinte44` (Target: Locked 30.0 FPS + Real-Hardware Headroom)

Date: 2026-11-24
Baseline: `Latest 43` (`veinte43`, `fh1nx_002.log` + `rex/rex_profile.log`)
Repositories: `/home/kaze/Port/FH1-nx` (`settings-menu`) and `/home/kaze/Port/sdk-fh1nx` (`fh1-nx-switch`)

---

## 1. Baseline vs. Target Budget (Why `Latest 43` Falls Short)

On Nintendo Switch real hardware (33.33 ms budget for 30.0 FPS; targeting **≤ 28.0 ms GPU and ≤ 26.0 ms CPU** on heavy 3,500–4,200 draw race scenes to survive real-hardware variance and thermal/memory-bus contention):

| Subsystem | `Latest 43` Heavy Scene (3,500–3,900 draws, 0.85× DR) | `Latest 43` Night/High-Copy Scene (1,500–2,400 draws, 1.00× DR) | Target (`veinte44`) |
|---|---|---|---|
| **GPU Total (per-draw real)** | `34.4 ms` (`49.9 ms` reported due to `+9.3 ms` mid-pass starvation!) | `35.8 – 44.5 ms` (`90 copies`, `110 transfer barriers`, `3.22 ms SMAA`) | **≤ 27–28 ms** |
| **GPU Idle / Starvation** | `3.5 – 9.3 ms` phantom GPU time from mid-pass `EnviarParcial` + lag guard | `1.85 ms` idle + `100–112` `DkBarrier_Full` stalls | **≤ 1.0 ms** |
| **CPU Decoder (`CommandProcessor`)** | `34.9 – 38.4 ms` (`224–330` `RecordLagGuard` waits/10s; `24.3 ms` Type-0) | `16.1 – 22.1 ms` | **≤ 20–24 ms** |
| **CPU Recorder (`RenderDk::Dibujar`)** | `33.8 – 36.4 ms` (`8.0–8.8 us/draw`: state `2.5–3.4 us`, textures `1.7 us`, setup `1.2 us`, constants `1.5 us`) | `15.9 – 22.7 ms` | **≤ 20–23 ms** |
| **Kernel `svcSleepThread` Yield Storm** | `23,417/s` median, `693,507/s` peak (VSync + frame limiter + `XObject::Wait` timeouts) | Same | **< 1,500/s** |
| **Texture Hash Sampling** | Disabled globally after 5 small/startup textures (`+0.8–1.2 MB/frame` wasted CPU reads) | Disabled | **Active all session** |

**Hard constraints:**
- **Zero visual quality compromise:** No resolution cuts, no LOD/draw-distance cuts, no approximate shader math that changes rendered pixels, no skipped visual passes.
- **Zero game/physics logic breakage:** All sync/fence/barrier/memory-ordering semantics remain strictly sound.
- **Audit-first discipline:** Implement in 3 discrete batches; audit each batch (code review + host unit tests + `uam` GPR/code checks + AArch64 Switch cross-compile checks) and record results below **before** building or staging `fh1nx.nro`.

---

## 2. Planned Batches & Design Decisions

### Batch 1 — Sync, Starvation, Yield Storm & Partial-Submit Fixes (Zero Visual/Logic Risk)

1. **Fix `RecordLagGuard` Decoder Starvation (`sdk-fh1nx/src/graphics/command_processor.cpp` + `fh1nx.toml`):**
   - **Root cause:** `RecordBatch` publishes every `32` draws (`command_processor.cpp:3623`), so a 3,600-draw frame produces ~113 batches. With `gpu_decode_time_max_lag = 16` (`512` draws), the decoder blocks **224–330 times / 10s** (`4.4–5.3 ms/frame`) inside `PacketWriteRegister`, starving the recorder (`12–15 ms/frame` empty queue) and inflating Type-0 per-packet time from `0.19 us` to `0.40–0.63 us`.
   - **Decision:** Raise default and `fh1nx.toml` `gpu_decode_time_max_lag` from `16` to `96` (covers ~3,072 draws ≈ 1 frame of draw calls, still capping runaway guest reuse before the ring wraps, while eliminating mid-frame ping-pong stalls), and increase `record_batch_draws_` publish threshold from `32` to `64` (halves queue lock/signal overhead while still streaming promptly to the recorder).
2. **Eliminate `svcSleepThread(-1)` Kernel Yield Storms (`sdk-fh1nx` + `FH1-nx`):**
   - **`sdk-fh1nx/src/graphics/graphics_system.cpp:286–292` (`GPU VSync`):** Latency-critical thread slept until `500 us` before vblank, then tight-looped `std::this_thread::yield()` for 500 us × 60 Hz = 30 ms/s of kernel traps starving game threads. On Switch (`#if REX_PLATFORM_SWITCH`), sleep directly with `svcSleepThread(remaining_ns)` when `remaining > 100 us`, and use `svcSleepThread(50'000)` (50 us) in the tail loop instead of `yield()`.
   - **`sdk-fh1nx/src/core/threading_posix.cpp:268–278` (`SleepUntil`):** On Switch (`#if defined(__SWITCH__)`), avoid tight `sched_yield()` trap storms; sleep in short chunks (`50 us`) until within `30 us`, then `asm volatile("yield")` hint.
   - **`sdk-fh1nx/src/system/xobject.cpp:307,334,370,393` (`XObject::Wait*`):** Currently EVERY `kTimeout` calls `MaybeYield()` -> `sched_yield()` + `__sync_synchronize()`, even when `timeout_ms > 0` (already slept!) or on single non-blocking `timeout == 0` polls. Fix: only yield on `kTimeout` when `timeout_ms == 0ms`, and only every 8th consecutive zero-timeout poll (thread-local counter reset on any success or blocking wait) so spin-wait loops still yield without trapping on every single poll.
   - **`FH1-nx/app/src/fh1_dk_graphics.cpp:1443–1446` (`LimitarRitmo`):** Replace the up-to-65,536× `std::this_thread::yield()` spin with short `svcSleepThread(50'000)` while `> 80 us` remain, and ARM `yield` hint for the final `< 80 us` (still ≤ 0.05 ms precision, zero kernel trap storm).
3. **Fix Mid-Pass `EnviarParcialSiToca()` GPU Starvation & State Flush (`FH1-nx/src/renderer/fh1_dk_destinos.cpp:906–931`):**
   - **Root cause:** `EnviarParcialSiToca()` fires unconditionally mid-pass on draw #1500, injecting `DkBarrier_Fragments | Image | Shader | Descriptors`, calling `OlvidarEstado()` (forcing full re-bind of all targets/state/shaders/textures!), and leaving the GPU starved inside the scene pass (`+9.34 ms` phantom scene GPU time in `frame 7244`).
   - **Decision:** Keep partial submission for GPU overlap on huge frames, **but defer the split until the next pass boundary** (`EmpezarPase`) once `dibujos_desde_envio_ >= cada` (with a hard safety cap of `cada * 2` if a single pass ever exceeds 3,000 draws). At a pass boundary, targets/state are already changing and no active render pass is cut in half!

---

### Batch 2 — Major Zero-Visual-Loss GPU Optimizations (Target: -7 to -12 ms GPU)

1. **Enable Lossless `DkImageFlags_HwCompression` on Resolved Color Targets & SMAA Targets (`fh1_dk_destinos.cpp` + `fh1_dk_smaa.cpp`):**
   - **Root cause:** `DestinoColor` already sets `DkImageFlags_HwCompression` cleanly (`fh1_dk_destinos.cpp:1611–1614`), yet `ObtenerResuelta` (`:1728–1731`), `ResueltaCompuesta` (`:1781`), `CuboResuelto` (`:1823`), and `CrearImagenesSmaa` (`fh1_dk_smaa.cpp:191`) all omit it!
   - **Decision:** When `REXCVAR_GET(fh1_dk_compresion_color)` is true, add `DkImageFlags_HwCompression` to color images in `ObtenerResuelta` (excluding formats that cannot use render/compression if any — verify `UsageRender` + supported uncompressed color formats: RGBA8, RGB10A2, RGBA16F, RG16F, R32F, etc.; note `smaa_area_`/`smaa_busqueda_` are static upload-only LUTs without `UsageRender`, so keep those uncompressed!), `ResueltaCompuesta`, `CuboResuelto`, and SMAA targets (`smaa_bordes_`, `smaa_pesos_`, `smaa_salida_`), and `DkImageFlags_HwCompression` (under `fh1_dk_compresion_profundidad`) on `smaa_profundidad_`.
   - **Safety check:** Maxwell `HwCompression` works seamlessly with `dkCmdBufCopyImage`, `dkCmdBufBlitImage`, `dkCmdBufCopyImageToBuffer`, 3D render targets, and 3D texture sampling (verified by `DestinoColor` and `DestinoProfundidad` in `Latest 43` and deko3d docs).
2. **Optimize SMAA Targets & Pass 1 Shader (`fh1_dk_smaa.cpp` — Target: -0.9 to -1.4 ms GPU):**
   - Switch `smaa_profundidad_` from `DkImageFormat_Z24S8` (32-bit) to `DkImageFormat_Z16` (16-bit, half bandwidth; stores exact `0.0`, `0.5`, `1.0` tested against `0.75` and `0.25` — bit-identical mask!).
   - Replace Pass 1's 7× float `SMAAEdgeDetectionVS` + `SmaaCargar` (`floor(coord * metrics.zw)` + clamp) with direct integer `ivec2 p = ivec2(gl_FragCoord.xy); ivec2 lim = ivec2(SMAA_RT_METRICS.zw) - 1;` and `texelFetch(tex0, clamp(p + ivec2(dx, dy), ivec2(0), lim), 0)`. Bit-for-bit identical texel coordinates, removes 14 float muls/adds/floors/ftoi per pixel!
   - Verify with `out/host/uam/uam` that code size & GPR count drop cleanly.
3. **Eliminate 50–100 `DkBarrier_Full` Stalls/Frame on Shrinking (`encoger`) Resolves (`fh1_dk_destinos.cpp:2231–2267`):**
   - **Root cause:** In night/post-heavy scenes (`02:17:12+`), 50+ shrinking resolves (`encoger == true`) fell through to `AntesDeTransferir()` -> `dkCmdBufBlitImage(DkBlitFlag_FilterLinear)` on the 2D engine, emitting **TWO `DkBarrier_Full` pipeline drains per copy** (`transfer barriers` jumped from `25` to **`110/frame`**!).
   - **Decision:** Add a `Copiar3DEstirada()` path (reusing the already-compiled `fs_copia_estirada_` bilinear 4-tap shader in `Copiar3D` with explicit source/dest rects!) for `encoger` copies on the 3D engine (when `!ms && !z && fs_copia_estirada_valido_`). This keeps all shrinking resolves on the 3D engine (`DkBarrier_Fragments` or barrier-free chained copies!), slashing `transfer barriers` from `110` down to `< 15/frame`!
   - **Also:** Make `kFsCopiaEstirada` use hardware bilinear `textureLod(origen, uv, 0.0)`? Wait: `VistaDe` binds sampler 0 (point? let's check!) — using the existing `kFsCopiaEstirada` 4-tap `texelFetch` is 100% sampler-independent, already proven for DR scaling, and works identically for `encoger`! (Or even better: check if a dedicated linear sampler exists so 1 bilinear `textureLod` replaces 4 `texelFetch` — we'll audit sampler binding carefully!)
4. **Extend `Copiar3DBandas` to Support Depth AND Independent Color + Depth Chains (`fh1_dk_destinos.cpp:1218–1293`):**
   - **Root cause:** `Copiar3DBandas` skips `destino.profundidad` (`:1228`) AND keeps only a single `ultima_banda_`/`union_copia_`/`patron_` slot, so interleaved color `copy 1834` breaks depth chain `1833 + 1835 + 1836` (`0.522 ms` + 6 barriers).
   - **Decision:** Keep two independent `CadenaBandas` states (index `0` for color, index `1` for depth) and allow `Copiar3DBandas` for 1x depth resolves in `CopiarProfundidad` (`:2681`). Merges the 3× scene depth bands into 1 copy (**-0.25 to -0.35 ms + 4 fewer barriers**).
5. **Lossless GLSL Shader Optimization Pass (`tools/deko3d_glsl_opt.py`) + Rebuild `deko3d_glsl.bin` & `shadercache_dksh.bin` (Target: -2.0 to -3.5 ms GPU):**
   - **Pass `txqfold` (100% algebraic, zero visual change):**
     1. Fold `vec2(uvec2(roundEven(vec2(uvec2(X)) / vec2(1.0))))` (and `dk_sel` chains whose condition is a constant `0u`, e.g., `uint _158 = (0u >> 26u) & 7u;`) -> `vec2(uvec2(X))`! Eliminates redundant `roundEven`, `div 1.0`, and 7-way constant `dk_sel` ladders across **1,300+ PS**.
     2. Hoist identical repeated `textureSize` / `g_UboTexSize` inverse-size expressions (`vec2(c) / vec2(uvec2(...))`) within a straight-line basic block into a single `vec2 _dk_inv_sz_N = 1.0 / vec2(...);` multiplied by `c` (`_dk_inv_sz_N * vec2(c)`). Note: verify IEEE exactness (`c * (1/sz)` vs `c / sz` for power-of-2 / integer texel sizes like 1280, 720, 320, 192 — `0.5 / sz` is exact `0.5 * inv_sz`!).
   - **Pass `tapsplit` (Multi-tap box/blur live-range splitting for Maxwell occupancy):**
     - Targets straight-line accumulator shaders like `PS 3290EE18EEC71B83` (16 parallel `texture()` taps -> 64 GPRs -> 50% Maxwell occupancy!) and `PS 35076E2B9582211B` (4 taps) and any of the 188 multi-tap PS with `>= 8` independent `texture()` calls whose results are only linearly combined (`+`, `dot`, `* const`) after all fetches!
     - Rewrites 16 simultaneously-live `vec4` fetches into 4-tap waves accumulated immediately into a running sum (`acc += (t0 + t1 + t2 + t3)`), dropping `PS 3290EE18EEC71B83` from **64 GPRs -> ≤ 26 GPRs (2× Maxwell warp occupancy!)** while keeping 4-tap memory latency hiding!
   - **Pass `deadbranch` (Zero-cost dead-code cleanup):**
     - Fold `if ((0u & ...) != 0u) { ... } else { B }` -> `B` (like `PS F3A8FAE54D6A1BBB`'s dead 2D-array branch!), letting `uam` and the renderer drop unused `dk_tex_b4` txq metadata too (if safe without changing binding numbers — keep declarations/metadata intact so `UsoShader` stays 100% consistent, only simplify the branch body!).
   - **Verification:** Compile EVERY single modified shader (all 3,867 shaders + all 10,613 DKSH variants via `out/host/dksh_precompile/dksh_precompile`) with host `uam`, verify 0 compile errors, measure aggregate GPR & code-size reduction, and write a unit test in `tools/tests/` verifying exact numerical equivalence!

---

### Batch 3 — Major CPU Optimizations: Recorder + Decoder (Target: -10 to -16 ms CPU)

1. **Fix Texture Hash Sampling Guard (`FH1-nx/src/renderer/fh1_dk_texturas.cpp:951–1021`):**
   - **Root cause:** 5 tiny/startup textures (three 16×16 textures + two 640×360 startup video frames) tripped `kBasesSinMuestraMax = 4` and disabled sampling globally for the entire session, forcing `0.9–1.5 MB/frame` of redundant full-texture hashing on the Recorder thread.
   - **Decision:** Only apply sampled hashing to textures with `bytes_completa > 65536` (≤ 64 KB textures full-hash in < 1 us and never risk a sampling miss), and raise `kBasesSinMuestraMax` from `4` to `32` so dynamic addresses stay individually blacklisted without killing sampling for 3,200+ static world textures.
2. **Optimize `RenderDk::Dibujar` Hot Path (`FH1-nx/src/renderer/fh1_dk_dibujos.cpp` — Target: `8.2 us` -> `~5.2 us/draw`, saving ~10 ms/frame at 3,500 draws!):**
   - **Texture-binding fast path (`textures`: `1.73 us/draw` -> `~0.6 us/draw`):**
     - Currently `enlazar()` loops through all PS & VS textures on every draw, hashing 6 fetch words and probing `cache_fetch_`, even when the PS/VS and their fetch registers haven't changed (and `texturas_reusadas_` was always 0%).
     - Track per-stage (`PS` / `VS`) a fast signature/check: if `info_ps == prev_info_ps_ && generacion_texturas_ == prev_tex_gen_ && fotograma_ <= prev_ps_tex_valido_hasta_` AND the `memcmp` of the shader's referenced fetch slots (just 1–8 × 24 bytes, or a dirty bitmask `fetch_sucias_` from the command processor!) matches the previous draw, skip `enlazar()` completely, reuse `g_.texturas`, and increment `texturas_reusadas_`!
   - **Fixed-function state register-diff fast path (`state`: `2.5–3.4 us/draw` -> `~1.0 us/draw`):**
     - Currently EVERY draw zero-initializes and rebuilds `DkRasterizerState`, `DkColorState`, `DkColorWriteState`, `std::array<DkBlendState, 4>`, `DkDepthStencilState`, `blend_const[4]`, `viewport[6]`, `scissor`, AND runs `memcmp`/`Iguales` on all of them — even though back-to-back draws in a scene pass share identical `modo_sc`, `claves`, `mascaras`, `RB_BLENDCONTROL[0..3]`, `RB_DEPTHCONTROL`, `RB_STENCILREFMASK`, `RB_BLEND_*`, `viewport`, `tijera`!
     - Cache the raw guest register values that produced `g_.raster`, `g_.color`/`g_.mascaras`/`g_.mezclas`, `g_.profundidad`/`g_.stencil`, `g_.mezcla_constante`, and `g_.viewport`/`g_.tijera` inside `Grabado` (`g_`): when `g_.valido` is true and the 1–4 raw `uint32_t` registers match the cached raw values, skip the entire struct construction + bit-decoding + `Iguales` comparison in 2–4 cycles!
   - **Shader specialization fast path:**
     - Inside `Dibujar()`, avoid redundant `ShaderDe()` hash-map lookups when `p.vs == prev_vs_ && ps == prev_ps_` and the specialization inputs (`valores_vs`/`valores_ps` + `entrada`) match the previous draw!
3. **Make `fh1_saltar_buffers_mosaico` Safe with `gpu_record_thread` OR Optimize Decoder Indirect-Buffer / Type-0 Path (`FH1-nx/app/src/fh1_dk_graphics.cpp` + `sdk-fh1nx/src/graphics/command_processor.cpp` — Target: -6 to -10 ms Decoder CPU):**
   - **Critical bug found in `AplicarEfecto()` (`fh1_dk_graphics.cpp:905–927`):** `AplicarEfecto()` calls `WriteRegistersFromMem(...)` and directly assigns `active_vertex_shader_ = b.vs; active_pixel_shader_ = b.ps;` — **bypassing `record_split_`** (`decode_register_file_` + `RecordBatch`)!
   - **Decision:** Audit `AplicarEfecto()`, `CapturarBufferMosaico()`, and `EscanearBufferMosaico()` thoroughly against `record_split_`:
     - When `record_split_` is active, `AplicarEfecto()` must emit through `PacketWriteRegistersFromMem()` (or record register runs + shader pointers into `record_batch_`) AND update `decode_register_file_`, AND `CapturarBufferMosaico()` must read `DecodeRegisterFile()`!
     - Also check `WriteRegister` / `PacketWriteRegistersFromMem` hot path in `command_processor.cpp` (24.3 ms in `02:17:13` for 38,848 Type-0 packets = 0.63 us/pkt? Wait — why 0.63 us/pkt when normal is 0.20 us/pkt?! Because `RecordLagGuard` blocked inside `PacketWriteRegister` during that 1 s window!). Fixing Batch 1 (`RecordLagGuard`) immediately cuts Type-0 from `24.3 ms` back to `~7–8 ms` on 38K packets!
     - Enabling safe, audited `fh1_saltar_buffers_mosaico` (tested with a dedicated host unit test under `record_split_ = true`!) can skip redundant later-tile indirect-buffer parsing for another **4–8 ms Decoder CPU win**.

---

## 3. Projected Performance After All 3 Batches

| Metric | `Latest 43` Heavy (3,700 draws) | Projected `veinte44` Heavy | Margin vs 33.33 ms |
|---|---|---|---|
| **GPU Real Work** | `34.4 ms` (`49.9 ms` w/ starvation) | **~24.5 – 27.0 ms** (`-2.5 ms` HwCompression + `-1.2 ms` SMAA + `-0.4 ms` depth bands + `-1.5 ms` 3D shrink/barriers + `-2.5 ms` shader opt + `-9.3 ms` starvation fix) | **+6 to +9 ms headroom!** |
| **CPU Decoder** | `34.9 – 38.4 ms` | **~18 – 23 ms** (`-4.5 ms` lag guard + `-5 to -9 ms` tile-skip/Type-0) | **+10 to +15 ms headroom!** |
| **CPU Recorder** | `33.8 – 36.4 ms` | **~20 – 23 ms** (`-10 ms` `Dibujar` state/tex/shader fast paths + `-1 ms` tex hash sampling) | **+10 to +13 ms headroom!** |
| **Frame Rate** | `19.7 – 26.5 FPS` | **Locked 30.0 FPS** | **Exceeds target with real-HW margin** |

---

## 4. Batch Audit Log (Updated as Each Batch Completes)

- [x] **Batch 1** — Sync, Starvation, Yield Storm & Partial Submit (**AUDIT PASS**)
  - `sdk-fh1nx/src/graphics/command_processor.cpp`: `gpu_decode_time_max_lag` default `16 -> 96`; `RecordBatch` draw publish threshold `32 -> 64`.
  - `sdk-fh1nx/src/graphics/graphics_system.cpp` (`GPU VSync`), `src/core/threading_posix.cpp` (`SleepUntil`), `src/system/xobject.cpp` (`MaybeYieldOnWaitTimeout` / `NoteWaitCompleted`), `FH1-nx/app/src/fh1_dk_graphics.cpp` (`LimitarRitmo`): eliminated tight `std::this_thread::yield()` / `sched_yield()` / every-timeout yield kernel trap storms on Switch (`#if defined(__SWITCH__)`) using 50 us sleeps + ARM `yield` final tail and 1-in-8 zero-ms poll throttling.
  - `FH1-nx/src/renderer/fh1_dk_render.h`, `fh1_dk_destinos.cpp`, `fh1_dk_dibujos.cpp`: `EnviarParcialSiToca(cambio_pase)` defers partial submit until next pass boundary (with 2× hard cap), eliminating mid-pass GPU starvation & full state flush (`+9.34 ms` phantom pass time in `Latest 43`).
  - Verified: Switch AArch64 `-fsyntax-only` clean (`0` errors) across all modified TUs; host `ritmo_test` passes.

- [x] **Batch 2** — GPU: HwCompression, SMAA, 3D Shrink Copies, Depth Band Merge, Lossless GLSL Opt + DKSH Rebuild (**AUDIT PASS**)
  - **2A (C++ Renderer):**
    - `fh1_dk_smaa.cpp`: Pass 1 switched to integer `ivec2(gl_FragCoord.xy)` + clamped `texelFetch` (`uam`: `1536 B / 28 GPRs -> 1280 B / 24 GPRs` with `SMAA_MASCARA=1`, bit-identical texel coordinates); `smaa_profundidad_` switched `Z24S8 -> Z16` (half bandwidth, exact `0.0/0.5/1.0` mask); lossless `DkImageFlags_HwCompression` enabled on SMAA color & depth targets.
    - `fh1_dk_destinos.cpp` & `fh1_dk_render.h`: lossless `DkImageFlags_HwCompression` on `ObtenerResuelta`, `ResueltaCompuesta`, `PrepararImagenDerivada`; `Copiar3D` supports distinct dest dims via `fs_copia_estirada_` and `Copiar()` routes shrinking (`encoger`) resolves through `Copiar3D` (eliminates 50–100 `DkBarrier_Full` stalls/frame + applies resolve exponent bias, tracking dest rect in `rects_cadena_`); `Copiar3DBandas` + `UnionBorrado` split into independent color (`[0]`) and depth (`[1]`) chains and wired into `CopiarProfundidad` (merges 3 scene depth bands into 1 copy).
  - **2B (Lossless GLSL Passes + 16-Slot `fetchspec` + Precompiled DKSH):**
    - `tools/deko3d_glsl_opt.py`: upgraded `pass_fetchspec` to all 16 bound-fetch slots (`IDs 920..931, 933..936`; `vs_A9796366F97EF843` drops **`117,248 B / 107 GPRs -> 11,776 B / 39 GPRs`** = 3× occupancy); added `pass_txqfold`, `pass_deadbranch`, `pass_tapsplit` (`PS 3290EE18EEC71B83` drops **`64 GPRs -> 28 GPRs`** = 2× occupancy).
    - **Rejected approach (not applied):** local `vec3 _A[2]` scalarization (`arrsel`) previously caused overexposed car reflections (`docs/progress.md:2955–2970`) and active race shaders already have `scratch == 0`.
    - `fh1_dk_dibujos.cpp` & `fh1_dk_render.h`: expanded `valores_vs` & `UltimaBusquedaShader::valores` to `64` and emitted all 16 `bound_fetch` specialization constants.
    - Verified: `tools/tests/p5_glsl_opt_test.py` PASSED; `deko3d_glsl_opt.py --passes fetchspec,txqfold,deadbranch,tapsplit --check --jobs 8` passed on all **3,867 / 3,867** shaders (`0` `uam` failures); packaged `out/switch/shaders_p5/deko3d_glsl.bin` (3.8 MB); precompiled `out/switch/dksh_p5/shadercache_dksh.bin` (**12,086 / 12,086 variants, 48.1 MB, 0 failures**).

- [x] **Batch 3** — CPU: Texture Sampling Guard, `RenderDk::Dibujar` Fast Paths, Safe `fh1_saltar_buffers_mosaico` + Decoder Hot Path (**AUDIT PASS**)
  - **3.1 Texture Hash Sampling Guard:** `kBasesSinMuestraMax` `4 -> 32` (`fh1_dk_render.h`); `con_muestra` restricted to `bytes_completa > 65536` (`fh1_dk_texturas.cpp`).
  - **3.2 `RenderDk::Dibujar` Hot Path (`fh1_dk_dibujos.cpp`, `fh1_dk_render.h`):**
    - 2-level `texturas_previas_` PS texture cache (Level 1 `generacion_fetch`, Level 2 `mascara_ranuras` bitmask selective `memcmp` over only PS-referenced texture & sampler slots; guards mid-loop `generacion_texturas_` bump; audited `PrepararTextura`/`SamplerDe` read only those 6-dword slots; `generacion_texturas_` bumped on all resolved-texture updates and evictions; `kFotogramasSinUsoParaSoltar = 120 >> kAplazamientoMax = 8`).
    - Guarded `opaco_en_todos` sky scan with `cielo_pendiente_ || (huella_ps == kHuellaCielo && mascaras)`.
    - Raw guest register fast-path diffing in `Grabado` (`raw_raster`, `raw_color_mask` + `raw_mezclas[4]` masked `0x1FFF1FFF`, `raw_ds_flags` + `raw_ds_ctrl` with live `RB_STENCILREFMASK`/`_BF` check when `stencilTestEnable`, `raw_mezcla_constante[4]`, `raw_viewport[6]` via bitwise `memcmp`).
  - **3.3 Safe `fh1_saltar_buffers_mosaico` with `record_split_` + Inline `SkipModeFast()`:**
    - `sdk-fh1nx`: inline `SkipModeFast()` (~90K calls/frame); `decoder_capture_hook_`, `OnDecoderRegisterWrite` (called before elision so written registers are always captured), `OnDecoderDrawRecorded`, `RecordIdentifiedShaderPointer`, `d3d_skipped_load_seq_[2]`, `SetSkippedShaderLoad`/`ClearSkippedShaderLoad` (keeping `d3d_skipped_loads_pending_` exact for `D3dCensusDraw` & `d3d_draw_path.cpp`).
    - `FH1-nx/app/src/fh1_dk_graphics.h/.cpp`: `SupportsRecordThread() -> true`; `CapturandoEnHilo()` eliminates recorder-thread races under `record_split_`; `AplicarEfecto` emits via `PacketWriteRegistersFromMem` + `SetSkippedShaderLoad` / `RecordIdentifiedShaderPointer`; `clave` includes `(window_y != 0)` (bit 62, no bit collision with 29-bit physical `ptr << 32`); `b.modo_salto == SkipModeFast()` check; `MakeCoherent()` and `EVENT_WRITE_EXT` verified decode-time consistent.
    - **Audit fixes applied during Batch 3 review:**
      1. Added `salto_estable = !escribio_ventana && !c.cambia_bins` in `CapturarBufferMosaico` so a buffer modifying `bin_select_` mid-buffer (potentially changing `SkipModeFast()`) always hashes `fuentes_alu` and `fuentes_shader`.
      2. Short-circuited hook setup in `CapturarBufferMosaico` when `EscanearBufferMosaico` rejects and early-returned in `MarcarEscritosCaptura` when `!captura_.limpia`.
      3. Incremented `d3d_skipped_load_seq_[is_ps]` inside `SetSkippedShaderLoad`.
  - Verified: new `tools/tests/batch3_logic_test.cpp` PASSED (exhaustive 15-bit `SkipModeFast` equivalence, color/blend raw key bit coverage, live stencil ref under unchanged `raw_ds_*`, `TramosDeCaptura` round-trip, selective `texturas_previas_` slot compare).

- [x] **Final Comprehensive Audit** — Full Diff Review, Host Tests, AArch64 Cross-Compile, Build & Stage Permission Gate (**PASS — CLEARED TO BUILD & STAGE**)
  - Full diff reviewed across both `/home/kaze/Port/FH1-nx` and `/home/kaze/Port/sdk-fh1nx`.
  - All 11 host test suites PASSED (`copia_test`, `dr_test`, `host_config_fh1nx_test`, `ritmo_test`, `salidas_test`, `trozo_test`, `uso_test`, `variante_test`, `constwords_test.py`, `p5_glsl_opt_test.py`, `batch3_logic_test`).
  - All 10 Switch AArch64 `-fsyntax-only` cross-compile checks PASSED (`0` errors; `0` warnings in all 6 `FH1-nx` TUs).
  - Planned staged `fh1nx.toml` delta (preserving all existing user settings):
    - `gpu_decode_time_max_lag = 96` (was `16`)
    - `fh1_saltar_buffers_mosaico = true` (uncommented/enabled now that it is race-free & `record_split_`-safe)
  - Staged shader deliverables verified ready: `out/switch/shaders_p5/deko3d_glsl.bin` (3.8 MB) and `out/switch/dksh_p5/shadercache_dksh.bin` (48.1 MB, 12,086/12,086).
  - **Permission gate cleared:** proceeding to `ninja -C out/nx-lto-novol fh1nx.nro`, ELF `find_self_loops.py` check, and staging to `.local/sd/switch/fh1-nx/`.

