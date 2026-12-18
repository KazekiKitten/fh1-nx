# FH1-nx `veinte62` — Full `renut_nx_ultimate_base` (Ports 570–754) Optimization, FSR 1, FXAA 3.11 Console & LSFG 2× Frame Generation

## Summary
Ported all applicable CPU, Core 3, render-thread, GPU/shader-compiler (`uam` Patches 9–15), guest codegen, and ready-made `natives/` optimizations from `renut_nx_ultimate_base` (up to Port 754, HEAD `dd96787a`) into `sdk-fh1nx` + `FH1-nx` (with Base Disc + TU4 parity), targeting **native locked 30 FPS at 720p** without visual/UI/gameplay regressions, plus live-selectable **Console FXAA 3.11**, **FSR 1 Lite / Full**, and **LSFG 2× frame generation** (`30x2`, `25x2`, `20x2`).

## Wave 1a — `sdk-fh1nx` Host, Core 3 & Safety Optimizations
- **Bit-exact NEON `vslo`/`vsro`** (`include/rex/ppc/intrinsics.h`, Port 672): Replaced scalar byte loops with NEON `simde_mm_shuffle_epi8`.
- **Exception entry safety** (`src/core/exception_handler_switch.cpp`, Port 738): `.pushsection .text.unlikely.rex_exception_entry` + inline `svc 0x28` (eliminates `x16`-clobbering long-branch veneers on >128 MiB binaries).
- **Object table scan & lock-free Release** (`include/rex/system/util/object_slot_scan.h`, `object_table.{h,cpp}`, Ports 588/589/638): Hint-based free-slot scanning (`ObjectSlotScanStart`/`HintAfterFree`) and calling `XObject::Release()` after releasing `global_critical_region_`.
- **Condition-mutex spin + suspend tokens** (`src/core/threading_posix.cpp`, Ports 674/727): `thread_condition_lock_spin` (64 ARM64 `yield` spins before `lock()`) and `thread_suspend_tokens`.
- **Fast `KeTlsGetValue` + kernel fixes** (`include/rex/system/xthread.h`, `xboxkrnl_threading.cpp`, `xboxkrnl_io.cpp`, `xboxkrnl_memory.cpp`, Ports 579/580/615): Raw fast-path `REX_HOOK_RAW(__imp__KeTlsGetValue)` (`GetTLSValueFast`), `ExReleaseReadWriteLock` waiting-writer wake fix, `NtReleaseSemaphore` success-only count write, `NtRemoveIoCompletion` null-port guard + 64-bit timeout, `MmQueryAddressProtect` null-heap guard.
- **Split GPU command queue cacheline & lockless publish** (`command_processor.{h,cpp}`, Ports 662/710/713): `alignas(64)` isolation on `record_published_`/`record_completed_`/`record_sync_waiters_atomic_`/`record_stop_atomic_`, `stlr` store via local counter replacing `fetch_add` RMW, and next-batch + `+384B/+768B` record-stream lookahead prefetch.
- **64-page bitmap allocator & single-lock PhysicalHeap** (`include/rex/system/page_bits.h`, `xmemory.{h,cpp}`, Ports 474/616/724): 64-page-per-word `used_bits_` bitmap with `FirstFree`/`LastFree`/`FindFreeRun` in `BaseHeap::AllocRange`, and single-lock `PhysicalHeap::Decommit/Release/Protect`.
- **XMA & VFS/SaltyNX fixes** (`xma_context.cpp`, `xam_enum.cpp`, `stfs_container_file.cpp`, `virtual_file_system.cpp`, `switch_saltynx.cpp`, Ports 575/577/613/633/721/726): `1 + 4097 + 64` `xma_frame_` buffer, `xma_loop_count_guest_kept`, latched `xma_direct_decode`, STFS zero-on-EOF guard, VFS longest-match, SaltyNX `"inf"` FPS fix.

## Wave 1b — `FH1-nx` Render-Thread & Native-Wrapper CPU Optimizations
- **Cache-line `DrawHot` latch** (`src/renderer/fh1_dk_render.h`, `fh1_dk_destinos.cpp`, `fh1_dk_dibujos.cpp`, `app/src/fh1_dk_graphics.{h,cpp}`, Ports 654/658/712): Packed ~35 scattered per-draw CVAR reads into one `alignas(64)` `DrawHot hot_{}` (`<= 64 B`) refreshed once per Swap, plus lock-free relaxed-atomic CVAR latches across all 15 hot guest hooks in `fh1_d3d_registros_nativo.cpp` and `fh1_fmod_nativo.cpp`.
- **4-way 16K fetch-layout cache & in-place `OlvidarEstado`** (`fh1_dk_dibujos.cpp`, Ports 645/661/706): Upgraded `cache_fetch_` from 1-way 2K to 4-way 16K (`kCacheFetchSets = 4096`) match-first probing; replaced ~1.1 KB `g_ = Grabado{}` copy with ~96 B in-place tag reset.
- **Adaptive constant compare-skip** (`fh1_dk_dibujos.cpp`, Port 571): `TasaCompConst` skips redundant shadow compares when constants churn every draw.
- **Provisional generic shader keep** (`fh1_dk_dibujos.cpp`, Port 743): 250 ms `provisional_hasta_ns` before caching generic fallback while worker compiles specialized variant.
- **NEON vertex copy & sub-range dedupe** (`fh1_nativo_xenos.h`, `fh1_nativo_vertices_dedupe.h`, Ports 570/642/648/696): NEON `vrev32q_u8`/`vrev16q_u8`/`vrev32q_u16` in `CopiarVertices` + 32-entry recent-range ring for exact contained/suffix vertex sub-range reuse.
- **Flat copy census, swkbd present pause & libnx PGO thread** (`fh1_dk_destinos.cpp`, `fh1_dk_presentador.cpp`, `fh1_pgo.cpp`, Ports 638b/701/717).

## Wave 2 — GPU, `uam` Patches 9–15, Early-Z, Direct Cube Resolve, Console FXAA 3.11 & FSR 1
- **Rebuilt `uam` Patches 9–15** (`thirdparty/uam/`, `out/switch/uam/libuamlib.a`, `out/host/uam/uam`): Packed FP16 (`dk_h2op`), `TLD4S.F16`, Maxwell FMZ `mul_zero_wins`, peephole passes, 32 vertex attributes, `compileFast`. `IdCompilador()` left unchanged so existing SD-card `shadercache_dksh.bin` remains valid.
- **Direct-to-face cubemap resolve** (`fh1_dk_texturas.cpp`, `fh1_dk_destinos.cpp`, Port 730): `CopiarCarasCubo3D` renders directly into cubemap face views with inline `exp_adjust + sesgo` scale, eliminating `ResueltaEscalada` intermediates and two `DkBarrier_Full` copy-engine stalls per face.
- **Early-Z opaque promotion** (`fh1_dk_dibujos.cpp`, Port 751, `fh1_dk_z_temprana_opacos`): Enables `layout(early_fragment_tests) in;` on depth-writing opaque draws with zero discard sources and no `gl_FragDepth`.
- **DR color & depth target parking** (`fh1_dk_destinos.cpp`, Port 593): Parks scaled color/depth targets across DR step transitions (`destinos_aparcados_`/`profundidades_aparcadas_`) to eliminate mid-race allocation hitches.
- **Console FXAA 3.11 + FSR 1 Lite (EASU) & FSR 1 Full (EASU + RCAS)** (`fh1_dk_destinos.cpp`, `fh1_ajustes_graficos.{h,cpp}`, Port 728): Green-as-luma Console FXAA 3.11 (2 `textureGather` taps, DR texel step), fused EASU + optional RCAS with `#if RAMPA` / `#if GRADUACION` (all 8 DKSH variants verified with host `uam` Patch 15, 0 scratch bytes).

## Wave 3 — LSFG 2× Frame Generation & Performance Menu UI
- **Vendored `lsfg-deko3d`** (`thirdparty/lsfg-deko3d/`, linked as C++20 static library `lsfg_deko3d`).
- **Switch-safe LSFG presenter** (`src/renderer/fh1_dk_lsfg.{h,cpp}`, `fh1_dk_nucleo.{h,cpp}`, `fh1_dk_presentador.cpp`, Ports 731–733/742/750):
  - Dropped `DkImageFlags_HwCompression` and added `DkImageFlags_Usage2DEngine` on swapchain images (Port 750 hardware-hang fix).
  - Dedicated compute queue (`DkQueueFlags_Graphics | DkQueueFlags_Compute`, `maxConcurrentComputeJobs = 512`, `perWarpScratchMemorySize = 64 KiB`) + dedicated present queue + libnx `Thread` `PresentWorker` (64 KiB stack, never `std::thread::detach()`).
  - Searches `sdmc:/config/lsfg/Cache/Deko3D/{Performance,Quality}` then `<exe>/lsfg/Cache/{Performance,Quality}`; soft-fails cleanly back to direct swapchain rendering if cache missing or heap headroom `< 96 MiB`; drains and restores swap interval `0` when menu/keyboard opens or LSFG turns off.
  - Low-latency pacing in `Deko3dCommandProcessor::LimitarRitmo()` (`30x2` / `25x2` / `20x2` work seamlessly with FH1's default `fh1_limite_fps = "30"`) and DR GPU budget coupling in `RenderDk::GobernarResolucion()`.
- **Performance Menu** (`app/src/fh1_menu_filas.h`): Expanded `kRendimiento` from 8 → 11 rows adding `UPSCALING` (`SHARPEN`, `BILINEAR`, `FSR 1 LITE`, `FSR 1 FULL`, `NEAREST`), `FRAME GENERATION` (`OFF`, `30 X2`, `25 X2`, `20 X2`), and `LSFG QUALITY` (`PERFORMANCE`, `QUALITY`).

## Wave 4 — Guest Codegen Passes & Ready-Made `natives/` (Base + TU4 Parity)
- **Vector single & double stores** (`sdk-fh1nx/include/rex/ppc/float_be.h`, `tools/single_stores.py`, `tools/double_stores.py`, Ideas 86/87/88): In-place `rev32 %0.8b, %0.8b; str s` (**56,244 Base / 53,930 TU4** sites) and `rev64 v.8b; str d` (**5,607 Base / 5,228 TU4** sites), skipping `ref_sub_` verifier blocks.
- **Full 64-bit `r1` updates** (`tools/r1_full_writes.py`, Idea 41): **56,412 Base / 60,219 TU4** sites.
- **Inline constant `memcpy`/`memset` up to 256 B** (`sdk-fh1nx/include/rex/ppc/memcalls.h`, `tools/inline_memcalls.py`, Idea 64): **2,396 Base (+767 new) / 2,411 TU4** sites.
- **Base-relative indirect dispatch + 4 KB bounds check** (`sdk-fh1nx/include/rex/system/function_dispatcher.h`, `function_dispatcher.cpp`, `xmemory.cpp`, all 6 Base & TU4 `pinyon_shift_pch.h`, Ideas 5+56).
- **Ready-made verified `natives/`** (`app/src/fh1_crt_nativo.{h,cpp}`, Base + TU4 parity, routed via `tools/direct_calls.py --redo`, gated by `fh1_nativo_crt`):
  - CRT `sin()` (`sub_823F0E78` / TU4 `sub_82420E30`)
  - CRT `exp()` + 64-slot thread-local memo (`sub_823E9348` / TU4 `sub_824193F8`)
  - CRT small unaligned `memcpy` (`sub_82A7DBB8` / TU4 `sub_82B3AC68`)
  - D3D9 `SetPixelShaderConstantF` (`sub_82435D18` / TU4 `sub_82465CC8`) + TU4 `SetVertexShaderConstantF` (`sub_82465E28`).

## Verification & Staging
- **Host tests**: All ~22 `tools/tests/run_*.sh` suites + `veinte62_unit_test` (PageBits, ObjectSlotScan, 1–256 B CopyConst, FloatToBigEndian/DoubleToBigEndian, and 4,000 differential bit-exact cases for `SmallMemcpyNative` & `ShaderConstantsUploadNative`) **ALL PASS**.
- **ARM64 build**: Full 8-core Switch LTO+PGO build (`out/nx-lto-novol/fh1nx.nro`, 97 MiB) **PASSED** (`NRO0` magic valid, `find_self_loops.py` = 0 host/override self-loops, TU4 parity syntax checks passed).
- **Staged**: Backed up `veinte61` to `.local/old-builds/fh1nx-veinte61.nro`; staged `veinte62` to `.local/sd/switch/fh1-nx/fh1nx.nro` + updated `.local/sd/switch/fh1-nx/fh1nx.toml` (also restored `gpu_record_thread = true` from leftover debug capture `false`).
