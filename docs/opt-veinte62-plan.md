# FH1-nx `veinte62` Master Plan: `renut_nx_ultimate_base` (Ports 570–754) + FSR 1 / FXAA / LSFG

**Goal:** Reach **native locked 30 FPS** at 720p (including heavy towns & race starts) using all portable optimizations from `renut_nx_ultimate_base` (Ports 570–754), then layer upgraded FXAA, FSR 1 Lite/Full, and LSFG 30→60 / 25→50 / 20→40 frame generation cleanly on top without regressing Base or TU4 parity.

## Wave 1a — `sdk-fh1nx` Host, Core 3 & Safety Optimizations (~30% host-code target)
- **Port 674** (`threading_posix.cpp`): Bounded `thread_condition_lock_spin` (default 64, ARM64 `yield`) before blocking `pthread_mutex_lock` in Event/Semaphore/Mutant.
- **Port 672** (`include/rex/ppc/intrinsics.h`): Bit-exact NEON `simde_mm_shuffle_epi8` (`vqtbl1q_u8`) for `simde_mm_vslo`/`simde_mm_vsro` (removes stack+`memcpy`).
- **Port 615** (`xboxkrnl_threading.cpp`, `xthread.h`): Raw fast-path `KeTlsGetValue` reading TLS slot directly from guest base.
- **Ports 588 + 589 + 638** (`object_table.{h,cpp}`): `FindFreeSlot` scan-from hint + `RemoveHandleLocked` releasing `XObject::Release()` **after** dropping `global_critical_region_` (eliminates up to 30 ms SD close stalls).
- **Port 616 (+474)** (`xmemory.{h,cpp}`): 64-page-per-word `used_bits_` bitmap with `FirstFree`/`LastFree` run skipping in `BaseHeap::AllocRange`.
- **Ports 662 + 710 + 713** (`command_processor.{h,cpp}`): `alignas(64)` separation of `record_published_`, `record_completed_`, `record_sync_waiters_atomic_`, `record_stop_atomic_`; replace `seq_cst` with `acquire`/`release`; prefetch next `RecordBatch` / record-ring words `+384B/+768B` ahead in `RecordThreadMain`.
- **Critical Safety & Stability Fixes:**
  - **Port 738** (`exception_handler_switch.cpp`): Place `__libnx_exception_entry` / `RexExceptionReturnEntry` in `.text.unlikely.rex_exception_entry` + inline `svc 0x28` (prevents `x16`-clobbering long-branch veneers in >128 MiB binaries).
  - **Port 577 + 613** (`xma/context.h`, `xma_context.cpp`): Grow `xma_frame_` to `1 + 4097 + AV_INPUT_BUFFER_PADDING_SIZE`, immediate `av_frame_unref`, preserve concurrent guest `loop_count`.
  - **Port 724** (`xmemory.cpp`): Single-lock `PhysicalHeap::Decommit/Release/Protect` (callbacks first, then parent+base under one lock).
  - **Port 727** (`threading_posix.cpp`): `thread_suspend_tokens` (`token_owed_` / `svc_paused_`).
  - **Ports 575, 579, 580, 581, 721, 725, 726, 633, 734**: ReXGlue v0.13/v0.14 kernel exactness, STFS EOF zeroing, longest-match VFS, SaltyNX `"inf"` FPS fix, `SetHookAfterFrame` + `SetGuestWaitObserver`.

## Wave 1b — `FH1-nx` Render-Thread & Native-Wrapper CPU Optimizations (40%+ render-thread target)
- **Ports 654 / 658 / 712** (`fh1_dk_dibujos.cpp`, `fh1_dk_graphics.cpp`, `fh1_d3d_registros_nativo.cpp`, `fh1_fmod_nativo.cpp`): Pack all ~35 scattered `static const bool` + live per-draw/per-call `REXCVAR_GET` reads into `alignas(64)` hot switch structs refreshed once per Swap / at boot.
- **Ports 658 / 706 / 707** (`fh1_dk_dibujos.cpp`, `fh1_dk_destinos.cpp`, `fh1_nativo_xenos.h`):
  - Cold-path splitting (`[[gnu::cold, gnu::noinline]]`) & hot-helper inlining in `RenderDk::Dibujar()`.
  - `RenderDk::OlvidarEstado()` in-place flag clear (eliminates 1.1 KB `Grabado{}` copy per pass/resolve).
  - NEON `vrev16q_u8`/`vrev32q_u16` in `CopiarVertices` for `k8in16` and `k16in32`.
  - Gate `censo_copias_` `std::unordered_map` in `Copiar3D` behind census flag.
- **Ports 645 / 661 / 706** (`fh1_dk_render.h`, `fh1_dk_dibujos.cpp`): Upgrade `cache_fetch_` from 1-way 2K to 4-way 16K match-first set-associative memo.
- **Ports 571 / 641** (`fh1_dk_dibujos.cpp`, `fh1_dk_shaders.h`): Adaptive constant compare-skip (`ConstCompareRate`) + 64-byte group / per-shader constant-read mask in `EmpujarSucias`.
- **Ports 570 / 646 / 648** (`fh1_nativo_vertices_dedupe.h`, `fh1_dk_dibujos.cpp`): Contained/suffix range reuse in `DedupeVertices` + unchanged `ventana` fetch-same skip.
- **Port 743** (`fh1_dk_dibujos.cpp`): 250 ms provisional generic-shader cache keep while speculative variants compile + avoid global `++generacion_shaders_` wipe on single variant completion.
- **Port 717** (`fh1_dk_presentador.cpp`): Pause Deko3D presentation while `forza::kbd::IsKeyboardActive()`.
- **Port 701** (`fh1_pgo.cpp`): Use libnx `Thread` instead of `std::thread` for PGO dump thread.

## Wave 2 — GPU, `uam` Patches 9–15, FXAA 3.11 Console & FSR 1 (Lite & Full)
- **uam Patches 9–15** (`thirdparty/uam/`): Port bugfixes (9–10), exact nv50_ir peepholes (11), 32 vertex attribs (12), `PostRADualIssue` skip (13), hardware Maxwell FMZ `mul_zero_wins` (14), and **packed FP16 `dk_h2op` (`HADD2`/`HMUL2`/`HFMA2`/`HSET2` + `TLD4S.F16`) (15)**. Rebuild `libuamlib.a` and bump compiler ID/tag where appropriate.
- **Port 730** (`fh1_dk_destinos.cpp`, `fh1_dk_texturas.cpp`): Direct-to-face cubemap resolve (`layerOffset = cara, layerCount = 1`) eliminating both `DkBarrier_Full` stalls and 6× intermediate 2D copies.
- **Port 751** (`fh1_dk_dibujos.cpp`): Early-depth allowlist (`HASH` / `HASH:cN.x`) for depth-writing opaque shaders wired into existing spec constant `909`.
- **Port 593** (`fh1_dk_destinos.cpp`): Dynamic Resolution target-set retention (cache up to 4 DR scale sets instead of `SoltarDestinosEscalados()` on every DR transition).
- **Port 728** (`fh1_dk_destinos.cpp`, `fh1_ajustes_graficos.{h,cpp}`):
  - Upgrade `Fxaa` to **green-as-luma 2-`textureGather` console FXAA 3.11** (fixing DR texel step `paso_origen.xy`).
  - Implement **FSR 1 Lite (EASU)** and **FSR 1 Full (EASU + RCAS)** with `dk_h2op` FP16 + flat-pixel early exit, fused with gamma ramp + color grading (`fh1_upscale`: `bilinear` / `sharpen` / `fsr_lite` / `fsr_full` / `nearest`).

## Wave 3 — LSFG Frame Generation (`lsfg-deko3d`, 30→60 / 25→50 / 20→40)
- Vendor `thirdparty/lsfg-deko3d` (13 `.cpp` files, C++20 static lib).
- **Port 750 mandatory hardware-hang protections:**
  - Drop `DkImageFlags_HwCompression` from swapchain images in `Presentacion::Crear` (`fh1_dk_nucleo.cpp`), add `DkImageFlags_Usage2DEngine`.
  - Dedicated LSFG queue (`DkQueueFlags_Graphics | DkQueueFlags_Compute`, **`maxConcurrentComputeJobs = 512`**, **`perWarpScratchMemorySize = 64 << 10`**).
  - Dedicated libnx `PresentWorker` thread (`threadCreate`/`threadStart`, 64 KiB stack, zero `std::thread::detach()`), restoring `dkSwapchainSetSwapInterval(cadena, 0)` on `Drain()`.
- **Ports 731–733** (`src/renderer/fh1_dk_lsfg.{h,cpp}`, `fh1_dk_presentador.cpp`, `fh1_dk_graphics.cpp`, `fh1_menu_filas.h`):
  - Shared cache at `sdmc:/config/lsfg/Cache/Deko3D/{Performance,Quality}` with fallback `<exe>/lsfg/Cache/...` and safe soft-fail on missing cache or low RAM headroom.
  - `LimitarRitmo` pacing (`g_fh1_lsfg_hold_fps`, allowing `30 x2` with FH1's default `30` FPS cap) + DR GPU budget awareness when `lsfg::Active()`.
  - Performance menu rows (`UPSCALING`, `FRAME GENERATION`, `LSFG QUALITY`).

## Wave 4 — Guest Codegen Passes & Ready-Made `natives/` (5%+ Guest Code Target, Base + TU4)
- **Ready-made exact-match `natives/`** (Base + TU4 parity):
  - CRT `sin()` (`823F0E78` / `82420E30`), CRT `exp()` (`823E9348` / `824193F8`), D3D9 `SetPixelShaderConstantF` (`82435D18` / `82465CC8`), CRT small unaligned `memcpy` (`82A7DBB8` / `82B3AC68`), plus TU4 `fh1_d3d_registros_nativo` (`82445E58` / `82465E28`).
- **Guest codegen & post-codegen passes** (~170k+ sites in Base + TU4; excluding the 4 regressed Batch-1 switches reverted in Port 709):
  - Ideas 87+88 (`float_be.h` + `single_stores.py`), Idea 86 (`double_stores.py`), Idea 41 (`r1_full_writes.py`), Ideas 5+56 (base-relative `REX_LOOKUP_FUNC` + 4 KB-rounded `DispatchCheckSize`), Idea 64 (256B `memcalls`), Ideas 93+134 (`lr_preserve.py` + `import_reads.py`), Port 753 (`pgo_profile_check.py`).
