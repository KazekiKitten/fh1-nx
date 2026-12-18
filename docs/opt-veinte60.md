# `veinte60` — Hardware Bug Fixes & Frame-Pacing Pass (2026-12-07)

Built from `veinte59` hardware telemetry (`fh1nx_001.log`, `rex/rex_profile.log`, and 5 Switch screenshots at stock handheld clocks `1020.0 MHz CPU / 460.8 MHz GPU / 1331.2 MHz RAM`).

## Root Causes & Fixes

### 1. Multi-second stutters / lag spikes even at low draw counts (~1,000–1,300 draws)
- **Root cause (proven via `rex_profile.log` symbolization + `fh1nx_001.log`):** `Guest 8255AE10` (main thread) spent **18.8%–31.2% of wall time** blocked inside `libnx recv()` (`forza::sock::Recv` ← `NetDll_recv` ← `sub_82AA6520`) and **6.2%** inside `libnx send()` (`forza::tcp::Send` ← `NetDll_send` ← `sub_82AA6270`) whenever the Forza Live relay (`forza-reimagined.playit.plus:56677`) dropped or spiked latency. Every 10-frame 100–200 ms stutter storm (`the ring waited for the GPU 0.0 ms`) occurred right after `FORZA_LIVE: lost server ...; reconnecting`.
- **Fix ([live_tcp.cpp](../app/src/live/live_tcp.cpp)):** On `#if defined(__SWITCH__)`, moved **all** `bsd:u` TCP syscalls (`connect`, `poll`, `send`, `recv`, `getsockopt(SO_ERROR)`, `shutdown`, `close`) onto the low-priority (`0x33`) background `PollerLoop` thread with 256 KiB per-socket in-memory RX/TX buffers, in-memory `LspTitleStream` signing (`AsyncBufSend`), and deferred fd closes (`pending_close_fds`). Guest `Select`/`Recv`/`Send`/`Connect`/`Ioctl`/`GetSockOpt` execute in ~50 ns purely in memory with zero `bsd:u` IPC on `Guest 8255AE10`, and strict lock ordering (`mutex` → `io_mutex`) with clean thread join on shutdown.

### 2. Random HUD flicker
- **Root cause #1 ([d3d_list_compiler.cpp](../../sdk-fh1nx/src/graphics/d3d_list_compiler.cpp)):** The same-swap 2-word `fast_clean` CRC32C bypass (`list.last_clean_swap == c.swaps`) ran even when `entry_skip_mode < 3`. Because FH1's Scaleform HUD re-records dynamic Depth-2 command lists outside tiling every frame, reusing a buffer slot within a swap could falsely validate stale middle packets. Now strictly gated to `entry_skip_mode >= 3`.
- **Root cause #2:** Eliminating the 100–3,000 ms main-thread `bsd:u` stalls above also eliminates `simulation.step_gate` `idle_realigns` bursts that drop single HUD frames.

### 3. Pause menu / Messages / Restart stretched right & bottom edges under Dynamic Resolution
- **Root cause (proven across all 3,863 shaders in `glsl_p7`):** Exactly **24 pixel shaders** (including all 6 pause-menu 7-tap Gaussian blur shaders such as `ps_22DED295BDB66A1A`) scale `TEXCOORD0` by guest dimensions (`1280.0 × 720.0`) and divide by `textureSize(dk_tex_bK, 0)` when `SPIRV_CROSS_CONSTANT_ID_908 == 0`. Under DR (`0.85` / `0.90`), `textureSize()` returned physical `(1088, 612)` / `(1152, 648)` instead of guest `(1280, 720)`, squeezing the blurred background into `[0..escala]` and clamping the right/bottom margins.
- **Fix ([fh1_dk_render.h](../src/renderer/fh1_dk_render.h), [fh1_dk_dibujos.cpp](../src/renderer/fh1_dk_dibujos.cpp)):** `InfoDe()` flags `txq_sin_normalizar` on those exact 24 PS shaders (leaving the other 99.4% of cached `908 = 0` shaders untouched). Under DR (`escala_dr_ != 1.0f`), `Dibujar()` compiles/binds their `908 = 1` variant and uploads guest dimensions into Fragment UBO 3 (`g_UboTexSize`, 1024 bytes).

### 4. Tree shadows cut off despite `TREE SHADOWS = ON`
- **Root cause:** `fh1_sombras_lejanas_sin_vegetacion` defaulted to `true` in `veinte59`, stripping alpha-tested foliage shadows from the far `512×512` cascades even when `TREE SHADOWS = ON`.
- **Fix ([fh1_dk_destinos.cpp](../src/renderer/fh1_dk_destinos.cpp)):** Changed default to `false` so `TREE SHADOWS = ON` renders tree shadows across all cascades (still opt-in via `fh1nx.toml` for players who want extra GPU savings).

### 5. Live MSAA + DR image-heap OOM (`cause 8`, 123 rejections) & DR `CompletarBanda` mismatch
- **Fixes ([fh1_dk_destinos.cpp](../src/renderer/fh1_dk_destinos.cpp), [fh1_dk_dibujos.cpp](../src/renderer/fh1_dk_dibujos.cpp)):**
  - `AplicarMsaaPedido()` now frees all parked DR resolves (`resueltas_aparcadas_`) on live MSAA switches (~80–120 MiB reclaimed), and `CrearImagen()` reclaims `resueltas_aparcadas_` and retries once before failing.
  - `Dibujar()` converts host-scaled `tijera.y + tijera.height` back to guest rows before calling `CompletarBanda()`.

### 6. Town & heavy-race frame pacing
- **Fixes ([fh1_dk_destinos.cpp](../src/renderer/fh1_dk_destinos.cpp), [fh1_cull_nativo.cpp](../app/src/fh1_cull_nativo.cpp), [fh1nx.toml](../.local/sd/switch/fh1-nx/fh1nx.toml)):**
  - Lowered `fh1_dk_envio_parcial_primero` default `500 -> 350` and `fh1_dk_envio_parcial` `1500 -> 800` so shadow/depth passes kick to Maxwell earlier at clean pass boundaries without mid-pass barrier splits (`800 * 2 = 1600`).
  - Lowered `fh1_dk_dr_ms` `32.0 -> 29.5` so DR steps down before breaching the 33.3 ms 30 FPS frame budget instead of reacting after drops.
  - Slightly tightened `fh1_cull_presion` (`umbral 2600 -> 2200`, `max 1.75 -> 2.0`, ramp `+1600 -> +1200`), strictly keeping `dist > 50 m` and `radius < 3.0 m` (zero cars, trees, signs, or buildings touched; Base + TU4 parity).

## Open Diagnostic Note: Horizontal White/Gray Line (`y = 208..215`)
- Pixel inspection of Screenshots 2 (`veinte57`, 648P 1x MSAA Day), 4 (`veinte59`, 720P 4x MSAA Night), and 5 (`veinte59`, 720P 4x MSAA Night, 000 mph) proved the bar is always at guest rows `y = 208..215` (8 guest rows tall, full 1280 width, solid flat color horizontally, over cockpit/mirror, under HUD/overlay, in HDR scene space before bloom, independent of DR, SMAA, MSAA, `Copiar3DBandas`, and `veinte58`/`veinte59`).
- If this intermittent bar still appears on `veinte60`, capturing one frame dump (`fh1_volcado_disparo` / Capture button with `gpu_record_thread = false`, or `fh1_capture_every`) will pinpoint the exact draw/resolve index immediately.

## Verification & Staged Artifacts
- **Host tests:** 31/31 test suites in `tools/tests/run_*_test.sh` passed.
- **Shader scanner:** Verified `txq_sin_normalizar` matches the exact 24 unnormalized-UV PS shaders in `glsl_p7`.
- **Switch ARM64 Base + TU4 parity:** Zero warnings/errors across all modified TUs (`nx-lto-novol` + `nx-title-v4` `-DFH1_IS_TITLE_UPDATE_V4` syntax check).
- **Binary checks:** `NRO0` magic verified; `tools/find_self_loops.py` confirmed 0 host/override self-loops.
- **Staged SHA256:**
  - `fh1nx.nro`: `9acf9726d4bb944927b79b628fe4377676bacc293af033d84ed6887848b8ffc3` (96 MiB)
  - `fh1nx.toml`: `0ac18c2327083f22dc7c5e79283e9aeac31821839984e1591f8559821770dc2c` (17 KiB)
  - `fh1nx-ltopgo-novol.elf`: `ae53024bede0c89b74a698b0b518668132e36aac2edceecd84aad783ec68c7dc` (230 MiB)
