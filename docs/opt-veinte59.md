# FH1-nx Optimization Round `veinte59` (Phases 1–3, Audited)

## Goal
Eliminate every performance and stability regression identified in the `veinte58` Switch hardware logs (`fh1nx_001.log`, `rex_profile.log`, `rex_crash.log`) and push native 720p (`1280×720`) handheld stock clocks (`1020.0 MHz CPU`, `460.8 MHz GPU`, `1331.2 MHz RAM`) toward locked **30.0 FPS** (`<= 33.33 ms/frame`) without breaking graphics, UI, or gameplay, maintaining **Base Disc + Title Update 4 (`FH1_IS_TITLE_UPDATE_V4`) parity**.

---

## Phase 1 — Regression & Crash Fixes (Audited)

| # | Item | Files | Root Cause & Fix |
|---|---|---|---|
| **1A** | **Fix 3-band swap-restore oscillation (`0.50 swaps / 0.50 restores`)** | `src/renderer/fh1_dk_destinos.cpp` | `BorradoDeBanda` unconditionally called `RestaurarContenido(destino, false)` right after `Copiar3DBandas` swapped Band 0 of a clearing 3-band chain, copying `1280×480` back and deleting `patron_` every alternate frame. Guarded `RestaurarContenido` when clearing already-served rows `[0..u.desde)` of an active clearing swapped chain (`intercambio && !intercambio_sin_borrado`). Mid-chain draws still restore remaining rows. |
| **1B** | **Fix `e.descarta = true` for `2,039/2,039` PS on Switch** | `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_dibujos.cpp` | `ShadersNativos::ContarKills` returned `2` when SPIR-V is absent (always true with `deko3d_glsl.bin`), disabling `fh1_nativo_sin_ps_sin_color`. Verified against `deko3d_glsl.bin`: `2,005/2,039` PS have exactly 2 `discard;` statements (spec constants `903` alpha-test + `900` blend-skip, 0 intrinsic kills) and only `1` writes `gl_FragDepth`. `InfoDe` now computes `descarta_glsl` and `escribe_z_glsl` once per PS, enabling `fs_vacio_` AND `solo_posicion_ahora` (`912=1`) on depth-only / shadow passes. |
| **1C** | **Fix SMAA UBO gamma-ramp Maxwell LDC serialization** | `src/renderer/fh1_dk_smaa.cpp` | Batch 5B moved the 256-entry gamma ramp into a UBO (`smaa_rampa.t[i.r].r`), causing 32-way divergent constant-bank serialization on GM20B. Reverted to `texelFetch(tex3, ...)` reading the already-uploaded 256×1 `RGBA16F` `rampa_tabla_` texture (eliminating the per-frame 4 KB UBO upload too) while preserving the `rampa_identidad_` zero-op fast path. All 8 SMAA shader variants verified with Switch `uam`. |
| **1D** | **Fix Batch 7 Depth-1 later-tile tape 51.5% abort rate** | `sdk-fh1nx/include/rex/graphics/command_processor.h`, `sdk-fh1nx/src/graphics/command_processor.cpp` | `PM4_INTERRUPT`, `PM4_MEM_WRITE`, `PM4_COND_WRITE`, and `PM4_REG_TO_MEM` aborted tape recording, and self-emitted memory writes bumped `mem_write_epoch_` mid-IB. Now taped as `kType3At` (preserving exact callbacks/writes), tracking `self_mem_writes` so only unexpected/external memory writes invalidate the tape, raising ops cap `4096 -> 8192`, and logging granular abort-reason counters. |
| **1E** | **Fix command-buffer overflow hitches (`143–181 ms`)** | `src/renderer/fh1_dk_destinos.cpp` | Raised `config.kb_comandos` from `2048` to `4096` KiB (peak observed `3072` KiB). |
| **1F** | **Fix `switch_perf.cpp` `Report()` Core-3 starvation** | `sdk-fh1nx/src/ui/switch_perf.cpp` | Dropping `Report()` to priority `0x3B` pinned exclusively to saturated Core 3 starved it for 60–98 s, skewing wall-clock vs counter deltas (`2010% CPU / 151.2 fps`). Moved `snap_now` inside `Report()`, lowered priority modestly to `0x34`, and kept all cores eligible (`report_mask | (1ull << system_core)`). |
| **1G** | **Fix `NetDll_select_entry` `far=0x60` crash & `nifm` IPC spam** | `sdk-fh1nx/src/kernel/xam/xam_net.cpp`, `app/src/live/net.cpp`, `app/src/live/platform_socket.cpp` | Guarded null `LookupObject<XSocket>` (returning `WSAENOTSOCK` instead of NULL+0x60 deref in Release builds) + bounds-checked `fd_count` & `FD_SETSIZE`; included `exceptfds` in `FORZA_NET_FUNC(NetDll_select)`; cached `HasInternetConnection()` for 2 s on Switch to avoid repeated synchronous `nifm` IPC. |
| **1H** | **Restore `pinyon_shift_fh1_env_map_rate = 0.25`** | `.local/sd/switch/fh1-nx/fh1nx.toml` | `1.0` forced 6 cubemap faces + 54 convolution passes + 66 copies every frame (`+5.5 ms` GPU, `+247` draws). Restored default `0.25`. |

**Phase 1 Audit Gate:** All 8 SMAA shader variants compiled cleanly with `/opt/devkitpro/tools/bin/uam`; `sdk-fh1nx` + all Phase 1 `FH1-nx` ARM64 objects compiled with 0 errors; `packed_record_stream_test`, `wave3_test`, `copia_test`, `peligros_test`, and `live_phase1..4_test` passed 100%; audited `fs_vacio_` null-PS path in `fh1_dk_dibujos.cpp`.

---

## Phase 2 — Draw-Halving Optimizations (Base + TU4 Parity, Audited)

| # | Item | Files | Details & Rollback CVar |
|---|---|---|---|
| **2A** | **Clamp `TrackSettings.depthPassRadius` (`+1252`)** | `app/pinyon/src/native_renderer/graphics_hooks.cpp` | Verified `+1252` (`depthPassRadius`, `100,000 m` in Colorado) and `+372..+384` (`ShadowEnds[0..3]`) on BOTH Base (`sub_82D505C0`) and TU4 (`sub_82E128B8`) XEX binaries. Clamped to `max(fh1_profundidad_radio_max, ShadowEnds[3] * 1.15)` (default `220.0 m`; `-1` disables). Keeps 100% of real-time shadow range and cutscene/car/NPC depth intact while dropping far-horizon `z000` depth draws. |
| **2B** | **Far-cascade-only alpha-foliage shadow skip** | `src/renderer/fh1_dk_destinos.cpp`, `src/renderer/fh1_dk_dibujos.cpp` | New cvar `fh1_sombras_lejanas_sin_vegetacion` (default `true`). Skips alpha-tested foliage ONLY in the 4 far `512×512` sun shadow cascades (`pitch == 1040`, `|VPORT_SCALE| <= 260`), keeping near `1024×1024` tree/bush/fence shadows (`|VPORT_SCALE| == 512`) and scene depth pre-pass (`pitch == 1280`) 100% intact. |
| **2C** | **Smooth dynamic draw-pressure micro-prop culler** | `app/src/fh1_cull_nativo.h`, `app/src/fh1_cull_nativo.cpp`, `src/renderer/fh1_dk_destinos.cpp`, `src/renderer/fh1_dk_render.h` | Publishes per-frame draw count at swap (`Fh1NotificarDibujosFotograma`) with EMA smoothing (`fh1_cull_presion = true`, `fh1_cull_presion_umbral = 2600`, `fh1_cull_presion_max = 1.75`). Strictly active ONLY when `draws > 2600`, `dist > 50 m` (`dist_sq > 2500`), and `radius < 3 m` (`radius_sq < 9`). Zero impact on menus, cutscenes, showrooms, player/nearby AI cars, roads, buildings, bridges, or landmarks; 100% bit-exact below threshold. |

**Phase 2 Audit Gate:** `cull_nativo_test` passed 250,000+ differential tests with 0 bit diffs; Base (`out/nx-lto-novol`) and TU4 (`out/nx-title-v4`) ARM64 compile checks passed 100%.

---

## Phase 3 — Deep Native 720p GPU & CPU Optimizations (Audited)

| # | Item | Files | Details |
|---|---|---|---|
| **3A** | **O(1) `!tp_ps->tiene_resuelta` hazard fast-skip** | `src/renderer/fh1_dk_dibujos.cpp` | Verified only `UsageRender` resolved textures set `SerieDeRanura != 0`. Skips both `AntesDe3D` PS texture checks and `RegistrarLecturasPeligros` on ~90% of scene draws sampling only static memory textures. |
| **3B** | **256-entry L1 direct-mapped `SamplerDe` fast cache** | `src/renderer/fh1_dk_render.h`, `src/renderer/fh1_dk_texturas.cpp` | Direct-mapped 2 KB L1 cache (`sampler_rapido_`) in front of `samplers_` eliminates `std::unordered_map` lookups on texture cache misses. |
| **3C** | **Same-swap `D3dListExecute` validation fast path** | `sdk-fh1nx/src/graphics/d3d_list_compiler.cpp` | Skips full `HashWordsCrc32c` re-hash when `last_clean_swap == c.swaps && last_clean_mem_epoch == mem_write_epoch_ && dirty == 0 && changes == 0` with first/last check-word verification (matching `skip3`'s proven guard). |
| **3D** | **Live `MOTION BLUR` toggle in PERFORMANCE menu** | `app/src/fh1_menu_filas.h`, `app/pinyon/src/ui/settings_menu.cpp`, `app/fh1_switch.toml`, `tools/tests/host_config_fh1nx_test.cpp` | Exposes live `fh1_motion_blur` (`~1.65 ms` GPU at native 720p when off) directly in Settings > PERFORMANCE. |
| **3E** | **Audited & verified no-regression skips** | `src/renderer/fh1_dk_smaa.cpp`, `deko3d_glsl.bin` | Benchmarked `textureLodOffset` vs `texelFetch` in SMAA Pass 0 with `uam`: `texelFetch` kept lower GPR pressure (`24` vs `26` GPRs), so kept `texelFetch`. Inspected 13-fetch blur PS shaders (`0xd00909d3172d34c0`, `0xc0c6f0e41373a2eb`) with `uam`: both already compile to `47` GPRs / `0 B` scratch spill (`deko3d_glsl.bin` & `shadercache_dksh.bin` unchanged). |

**Phase 3 Audit Gate:** Full host test sweep (`tools/tests/run_*.sh`, including `host_config_fh1nx_test`, `cull_nativo_test`, `packed_record_stream_test`, `live_phase1..4_test`), TU4 ARM64 parity syntax checks, and final Switch LTO+PGO build + `find_self_loops.py` check.
