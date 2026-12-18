# FH1-nx `veinte61` — Visual Bug Fixes & Zero-Quality-Loss GPU/CPU Optimizations

## 1. Visual Bug Fixes (Root-Caused from `veinte60` Hardware Logs & Captures)

### 1.1 White / Gray Horizontal Line (`y_screen = 208..215`)
- **Root Cause:** Out of all 20 registers read by `Deko3dCommandProcessor::IssueCopy()`, `PA_SU_VTX_CNTL` (`0x2302`, carrying the half-pixel resolve offset `kD3DZero` vs `kOpenGL`) was the only register missing from `CommandProcessor::D3dCensusSkippableRange()` mode-3 kept ranges (`gpu_skip_later_tiles = 3`). In Tile 1, a skipped `0x2302 = 0x4` reset left `medio_pixel = 0.0f` during the third `RB_COPY` resolve-and-clear (`rect.y0 = 511.5`, `win_y = -256`), preventing it from clipping empty and instead copying 8 rows (`y_edram = [504, 512)`) of just-cleared `RB_COLOR_CLEAR` (`0xC8521485`, linear gray) over `1C4E1000`. Pressing Capture disabled `DropsLaterTileDraws()` (`!volcado_`), which is why the line always vanished on capture.
- **Fix ([command_processor.h](../../sdk-fh1nx/include/rex/graphics/command_processor.h)):** Added `if (first <= 0x2302 && last >= 0x2302) return false;` to `D3dCensusSkippableRange` (covering `CommandProcessor`, `D3dListCompiler::skip3`, and `Depth1TileTape`).

### 1.2 Showroom Exploded / Half-Missing Tires & Spinning AI Wheels
- **Root Cause:** XenosRecomp `vfetch_mini` codegen bug in 24 tire morph/blur vertex shaders (including 6 showroom `shaders_ui_v16.fxobj` VS and `vs_6E099F7CC5089164`): `vfetch_full` overwrote `r0.x` (`float _416 = _415.x;` = fetched `morph1.z`), and the immediately following `vfetch_mini` read `int(floor(_416))` instead of the latched pre-overwrite vertex index `int(floor(_278.x))`, producing index `0` (half-tire crescent) or `-1` (negative underflow before slot 90 -> horizontal beams).
- **Fix ([fh1_dk_shaders.h](../src/renderer/fh1_dk_shaders.h), [fh1_dk_shaders.cpp](../src/renderer/fh1_dk_shaders.cpp), [fh1_dk_dibujos.cpp](../src/renderer/fh1_dk_dibujos.cpp)):**
  - Added `fh1::deko::CorregirVfetchMiniSobrescrito(std::string& glsl)` called from `PaqueteGlsl::Glsl()` for vertex shaders. Verified on all 3,863 shaders in `glsl_p7/`: patches exactly the 24 affected VS shaders with zero false positives and compiles cleanly with `uam`. Because `Variante()` hashes the patched GLSL with FNV-1a 64, stale DKSH cache entries on SD automatically recompile cleanly.
  - Cleared the `fh1_dk_saltar_vs` default from `"6E099F7CC5089164"` to `""` so blurred spinning tires render cleanly.

### 1.3 Showroom Matte Car Paint / Resolved Cubemap Scaling
- **Root Cause:** Unlike 2D resolved textures (`ResueltaEscalada`), the resolved cubemap path in `RenderDk::PrepararTextura()` ignored fetch `exp_adjust` (`f[3] >> 13`) and resolve `sesgo`.
- **Fix ([fh1_dk_texturas.cpp](../src/renderer/fh1_dk_texturas.cpp)):** Applied `exponente_cubo = caras[0]->sesgo + ajuste_cubo` via `ResueltaEscalada()` on dirty resolved cubemap faces (promoting `RGBA8_Unorm`/`RGB10A2_Unorm` to `RGBA16_Float` when `exponente_cubo > 0`), added a strict format-match guard before `dkCmdBufCopyImage`, and logged cubemap `(bias, exp_adjust, sign, swap)` metadata on creation.

## 2. Zero-Quality-Loss GPU & CPU Optimizations

- **Unblocked `fh1_nativo_frontal_perezoso` & Zero-Copy `IntercambiarImagenes` for `copy_dest_swap = 1` Resolves ([fh1_dk_destinos.cpp](../src/renderer/fh1_dk_destinos.cpp)):**
  - Removed the leftover `!resuelta->imagen.intercambio_rb` block from `frontal`, `puede_intercambiar`, and `puede_frontal_bandas`. `PintarSalida`, `AplicarSmaa`, and `Copiar3D` always sample straight `0x688` RGBA, `IntercambiarImagenes` preserves `intercambio_rb` on each slot without swapping it, and `VistaDe` keys descriptors by `swizzle_host`.
  - Unblocks lazy zero-copy presentation on FH1's `0x1bdb1000` front buffer (`0.00 -> 1.00` front buffers/frame without copy) and zero-copy image swaps on `0x1ce2d000` (`1280x720`) and `0x1ca95000` (`640x360`), eliminating 2–3 full-screen 3D copies + fragment barriers every frame with bit-exact identical output.
- **Fixed `cache_shaders_inline_` Byte-Order Mismatch ([fh1_dk_graphics.h](../app/src/fh1_dk_graphics.h), [fh1_dk_graphics.cpp](../app/src/fh1_dk_graphics.cpp)):**
  - `Shader::ucode_dwords()` stores host little-endian words while `host_address` in `IdentificarShader` is big-endian guest microcode, causing `IgualesDwords` to return `0` hits across 6.5M hashed shader loads (`12.2%` of all loads).
  - Replaced with NEON `vrev32q_u8` `IgualesDwordsSwap`, expanded `cache_shaders_inline_` to 256 entries with Fibonacci indexing, and consulted it before `XXH3_64bits` on all cache misses (both inline ring loads and version-overflow loads).
- **4-Way CRC32C+CRC32 `HuellaBytesRapida` & 16 KB Guarded Texture Sampling ([fh1_nativo_xenos.h](../src/renderer/fh1_nativo_xenos.h), [fh1_dk_texturas.cpp](../src/renderer/fh1_dk_texturas.cpp)):**
  - Unrolled `HuellaBytesRapida` to 64 bytes/iteration (1 `PRFM`/cache line + 4 independent CRC chains hiding Cortex-A57 3-cycle latency) and lowered the guarded `HuellaMuestra` texture-sampling threshold from 64 KB to 16 KB (cutting `HuellaBytesRapida`, previously 25% of Block 5 `GPU Commands`).

## 3. Verification & Staged Artifacts

- **Host Tests:** 31/31 `tools/tests/run_*.sh` PASS; `veinte61_unit` (`D3dCensusSkippableRange` all 20 `IssueCopy` regs + `IgualesDwordsSwap`) PASS; `CorregirVfetchMiniSobrescrito` scanned 3,863 shaders, patched exactly 24, `uam` compiled cleanly.
- **Switch ARM64 Base + TU4 Parity:** 14/14 syntax checks PASS (0 errors across all 7 modified TUs in `out/nx-lto-novol` and `out/nx-title-v4` with `-DFH1_IS_TITLE_UPDATE_V4`).
- **Binary Checks:** `NRO0` magic verified (`99,875,013` bytes); `tools/find_self_loops.py` confirmed 0 host/override self-loops (`58` total, `21` in known recompiled guest functions).
- **Backup:** Previous `veinte60` NRO backed up to `.local/old-builds/fh1nx-veinte60.nro`.
- **Staged SHA256:**
  - `fh1nx.nro`: `31646f03af12cce4d6e2a51b259b1ab90d54b3664e879304046fa6b75705b0c1` (96 MiB)
  - `fh1nx.toml`: `e867f4d80ab730844aca9f99a135b4266e0ddc6e8a4552734da17c8d8b00197c` (17 KiB)
  - `fh1nx-ltopgo-novol.elf`: `3d345267011f638e64259377ac3f7e1dcb20918f404053924f5a7d8cfcf38ef1` (230 MiB)
