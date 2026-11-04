# The big build (plan, 2026-11-02)

Order agreed with the player: test the FMV build (fh1nx-fmv.nro) first, then all of this in one build. Ask before building. Each change gets a toml switch.

## A. Performance, CPU
1. Four-core mode (renut-nx docs/four-core-mode.md, NetherSX2_nx layout): FMOD's mixer and the audio output on core 3, then check its idle share. Needs a forwarder; installer text changes. Ask Chansey about the code first.
2. AI car detail from renderscenarios: CarNonFocusLODMinMax, CarLODThresholds, CarLODTransDist, CarDrawDriver, as toml options.
3. FMVs: DONE (fh1nx-ffmpeg2): FFmpeg WMV3, a locked 30 by the player, 13-16 ms a frame.
4. XMA frame cache (renut-nx SDK).
5. Bind only what changed: one shader stage, the changed texture handles (fh1_dk_dibujos.cpp:1859, 2043).
6. Natives: sub_82D145B8, sub_82D2F348, sub_82D36DF8, sub_82D2D730, sub_82D2B540, sub_82D210F8; FMOD sub_82FB76C0, sub_8301CC08, sub_8302A1B8; XmaContext::Work.
8. Fast loading screens (CPU boost mode, Stuff.md). The boost's code is in, off (`fh1_video_cpu_boost`); movies no longer need it.

8a. Pin the threads (renut-nx `banjo_ring_core`): the command thread now floats over cores 0-2 (preferred core -1) and loses its cache on each move. Settings only; measure with an in-run A/B.
8b. Bulk register locals: extend fh1-nx-hot.toml from 55 functions to a few hundred, ranked from the console profiles (renut-nx tools/switch_hot_bulk.py, the method took Bejeweled 3's heaviest frames from 25 to 15 ms). Regenerates the main game, so it goes before the fresh PGO. Keep only those tools/compare_functions.py finds shorter.
8c. Dead guest-register writes (renut-nx tools/dead_ctx_defs.py: 34,000 writes in 13,846 functions there) and the generator options FH1 lacks, if ShiftGlue has them: `non_volatile_as_local`, `non_argument_as_local`, `dcbt_prefetch`, `rotate_word_shifts`, `elide_lr_stores`, `fp_mode_lookahead`. Needs the audit each comes with; check ShiftGlue first.
8d. Later-tile draws: about 1,230 a frame are decoded and then dropped, a third of the decode. `fh1_saltar_buffers_mosaico` exists and is off because it hardly ever fired (8-15 buffers replaced in thousands of swaps, for 4-5 % of the ring): it refuses most buffers and its key rarely repeats. A new try must leave the same registers, constants, shaders and waits behind (renut-nx edram-removal-plan.md step 4, 2.3-3.5 ms a frame there).
8e. PMULL fingerprint for geometry hashing (renut-nx `banjo_ring_pmull_fingerprint`; about twice the bytes a cycle of the CRC pair; `AlmacenGeometria::Consultar` is 60 ms/s).
8f. Upload ring: CPU-uncached now; try writing vertices in cached memory (renut-nx `masseffect_native_upload_memory`, `banjo_repack_cached`). `memmove` is about 42 ms/s.
8g. Second-thread decode (renut-nx `banjo_ring_decoder`): PM4 decode on one thread, recording on another. Only after four-core mode frees room.
8h. Check `-mearly-ra=none`: renut-nx found devkitA64 GCC 16.1 dropping table lookups in vperm code. FH1-nx does not set it; rule out before more natives and codegen.
8i. An in-run A/B system with a do-nothing control, 30 s halves (renut-nx: several wins on the PC measured slower on the console).

8j. A possible mirror pass on demand (nfsmw-nx's nfsmw_reflejo_demanda.h idea): the bumper-camera dump (16843) has a 400-wide pass of 294 draws resolved to 13B1D000 (384x128), which nothing read that frame; the chase-camera dump (9654) has no such pass. Only that camera, and what it is and who reads it are not confirmed.
8k. Native `sub_824400B0` (44 ms/s, thread 82DBB740), and FH1's counterpart of nfsmw-nx's register dump native (nfsmw_d3d_registros_nativo.cpp, sub_825A2AA0 there, every draw's PM4 register packets): find it in the Direct3D range by its callers.
8l. Audio server priority (nfsmw_hilos_switch.cpp), with four-core mode.
8m. A toml test, no build: `fh1_resolucion_interna = "escena_960x540"` (inherited from nfsmw-nx; 35.2 FPS against 28.8-30.9 at 720p there, deko3d). Only helps while the GPU limits, so test it after the CPU items. Whether FH1's post chain is right at that size is not checked.
Ruled out for now: nfsmw-nx's busy-wait replacements (espera_anillo, espera_fotograma). All sync and wait functions are about 68 ms/s of 3,090 here; a deferred sky (FH1's depth pre-pass already rejects it).

## B. Performance, GPU
9. Depth-only vertex shaders (renut-nx shader doc 2.7) and more of its GLSL passes and uam patches. New shader package and DKSH cache.
10. Fix the GPU report's split by category.
11. Dynamic resolution, opt-in.

## C. Visual bugs (Stuff.md)
12. Night lighting: DONE (`fh1_dk_alias_mascara`), the player reports it working.
13. Motion blur squares and lines: fix written, not built (`fh1_dk_profundidad_como_bytes`). MotionBlur as a toml option still to do.
14. Black lines on the road.
15. CPU cars' headlights.
16. Confirm the black world fix in a session past 8,192 textures.

## D. Features (Stuff.md), the player to confirm
17. Watermark and first-run language and name prompt.
18. Optional MSAA (docs/msaa-plan.md).
19. Docked 1080p, or FSR1 upscaling.

## After the big build
20. Fresh PGO: an instrumented build, one session, a final build. Last, because any code change after it loses its profile.

Status, 2026-11-02, batch 1 written, syntax-checked, not built (each with its switch, default on unless it says):
- Motion blur fix (`fh1_dk_profundidad_como_bytes`) and toggle (`fh1_motion_blur`, 13).
- Car options, default the game's values (2): `fh1_coches_ia_lod_min`, `fh1_coches_lod1`, `fh1_coches_lod2`, `fh1_coches_lod_cuenta`, `fh1_coches_lod_cerca`, `fh1_coches_lod_lejos`, `fh1_coches_lod_muy_lejos`, `fh1_coches_conductor`. The log prints each scenario's values once, to check the offsets.
- Command thread pinned to core 1 (8a, `fh1_hilo_comandos_nucleo`).
- Bind only what changed (5, `fh1_dk_enlace_parcial`).
- XMA frame cache (4): built, then removed (2026-11-03). The console answered only 2-5 % of frames.
- Four-core mode (1, 8l, `switch_system_core`): audio output, Audio Worker and FMOD's mixer on core 3. Only under a forwarder that grants it; a Sphaira forwarder of this NRO writes its NPDM by itself (`switch_forwarder_npdm`) and has four cores from its next launch. The log gives core 3's idle share.
- Upload ring in cached memory (8f, `fh1_dk_subida_con_cache`).
- `-mearly-ra=none` (8h): fh1nx-ffmpeg2 has 24 self-indexed table lookups in 4 translated functions.

Dropped from the list:
- PMULL (8e): its gain is on long ranges. Here the hash is per 64-byte line, where folding, Barrett reduction and the mix cost about what the CRC pair does.
- Periodic stalls (7): mallinfo is only in the failure path.

Left for after batch 1's console test:
- Natives (6, 8k), about 1 % of the CPU each. Batch 2's register locals speed up the same functions, so what remains is ranked after it. Latest session, ms/s: 82FB76C0 44, XmaContext::Work 44, 82D2F348 42, 82D36DF8 38, 82D2D730 37, 824400B0 32, 8301CC08 28, 82D210F8 24, 8302A1B8 21, 82D2B540 19, 82D145B8 17.
- Loading-screen boost (8): held off by the player.
- A/B system (8i): every item has its own switch.
- Batch 2 (8b, 8c), then the fresh PGO (20).

## Next build (2026-11-03, written or prepared, not built)
- Bulk register locals: the 300 hottest listed-nowhere game functions, 45.6 ms of the 176.9 ms of CPU a frame. Build once with all of them, keep those `tools/compare_functions.py` finds shorter with no more memory accesses, build again. Candidate list ranked from the last three sessions.
- Not global `non_volatile_as_local`: docs/cpu-optimization.md measured 20-27 % more cycles on FH1.

## Cheaper draw setup: the Direct3D layer (2026-11-03)
Pinyon Shift built this for FH1 (pinyon-shift/docs/D3D_RENDERER_RESEARCH.md): a list compiler for the display lists (64-78 % of the drawn draws) plus replaced immediate draw calls. It failed its process-CPU gate on the Odin, the Deck and the desktop (DL-2.1 +0.01 +- 0.32 ms, DL-3 -0.86 and -0.91 ms against -3 ms): the decoder is stall-bound, checking a list costs what decoding it did, and building a draw description costs the guest more than writing its own packets. Its ceiling test (DL-1.1, `gpu_d3d_census_skip_visible`, wrong image) gave -6.3 ms of process CPU on the Odin, about 3 ms net of a native draw's cost.
All of it is in this tree (app/pinyon d3d_census.cpp and d3d_draw.cpp, sdk-fh1nx d3d_list_compiler.cpp and the skip in command_processor.cpp), so the ceiling can be measured on the Switch with settings alone before any work: census lean on in both runs, skip 3 in one, the same spot, 2 minutes each. Our ring thread is ~38 ms a frame against the Odin's 8-10, so the ceiling here may be several times larger; go only if it is at least ~10 ms a frame of process CPU. If it is, the order is DL-2.1's slice (lists compiled, page watch, shader cache) measured here, then the whole frame (DL-3), with the page-watch crash (fh1nx-lists-on, 2026-10-28) found first.
Measured 2026-11-03 (fh1nx-fisica-ia, handheld, stock clocks, census lean in both runs; logs .local/sessions/2026-11-03-ceilA and -ceilB). The census works on the Switch: drawn draws from display lists 69-70 %, immediate calls 8-12 %, fallback 16-23 % (the Odin's 9.5-16 %). Run A (skip 0): 16.6 FPS, ring thread 733 ms/s = 39 ms a frame. Run B (skip 3): ~300 draws left, but those took 50-156 ms of GPU a frame (scene 47-60 ms; the ring waited for the GPU 33-41 ms), so B is GPU-bound and its FPS (5.7-13) says nothing. Ring thread 401 ms/s = 30 ms a frame at 13.3 FPS: about 9 ms a frame less for skipping all the work of ~1,300 drawn draws, the draws' own deko3d recording included, which a Direct3D layer keeps (Dibujar and the pushes are ~6-7 ms a frame). Net ceiling about 2-4 ms a frame, under the 10 ms bar: the Direct3D layer is not worth its weeks here either. Not started.
