# Installer page

Published at https://kazekikitten.github.io/fh1-nx-installer/ (GitHub Pages from the `main` branch of
github.com/KazekiKitten/fh1-nx-installer).

The installer page (`../fh1-nx-installer`, like nfsmw-nx's) takes the player's own disc (ISO or extracted folder),
checks its `default.xex` against `release/manifest.json`, and gives back a zip of `fh1-nx/game_root/` for
`sdmc:/switch/`. **Only the game files** (since 2026-11-05, the user's decision): the NRO, the shader files and
`fh1nx.toml` come from the GitHub release, never from the page. From 2026-10-27 to 2026-11-05 the page also served the
NRO and the shader files gzipped from its `release/` (`tools/installer_release.py`, removed); before that it compiled
the shaders in the player's browser, which took minutes. That shader chain's modules and scripts remain in
`tools/installer_wasm/` and the installer repository's history.

## The shader chain in the browser (until 2026-10-27)

The same steps as the PC build (docs/shaders.md), each checked byte for byte against it on 2026-10-26:

| Step | PC | Browser | Check |
|---|---|---|---|
| Containers | `fh1_dump_containers.py` + Pinyon Shift's extractor | `lib/archive.js`, `lib/xex.js`, `wasm/lzx` | same 197 archive members |
| Direct3D's own programs | `fh1_wrap_d3d_shaders.py` from frame dumps | read from `default.xex`'s image at the manifest's offsets, same wrapping | same 4 containers |
| HLSL, bound inputs | XenosRecomp | `wasm/hlsl` (`tools/installer_wasm/fh1_hlsl.cpp`) | 3,863 HLSL identical, 69 bound-input lists identical |
| SPIR-V | XenosRecomp's DXC (1.9.2607) | `wasm/dxc` (DXC at 0d3ee6b5, `dxc_web.cpp`) | 3,863 identical, the same 1 failure (memory export) |
| Vulkan GLSL | SPIRV-Cross 1.4.363.0 | `wasm/spirv_cross` | 3,863 identical |
| GLSL passes | `deko3d_glsl.py`, `deko3d_glsl_opt.py` (alpha, earlyz) | the same scripts under Pyodide 314.0.7 (Python 3.14) | 3,863 identical |
| `deko3d_glsl.bin` | `deko3d_shader_package.py` (zstd 1.5.7 `--train`, `-19 -D`) | `lib/package.js` + `wasm/zstd` (zstd's own command line) | SHA-256 identical |
| `fh1_shaders.nfsspv` | `fh1_shader_library.py` | `lib/package.js` | SHA-256 identical |

DXC is about 93 % of the shader time (about 0.1-0.17 s a shader, against 9 ms for SPIRV-Cross and 4 ms for the GLSL
passes). The page runs it in a pool of workers (`dxc_worker.js`, `lib/dxc_pool.js`; up to 6, by the browser's thread
count): from the ISO in Node, the shaders took 445 s on one thread and 132 s with 6 workers, both files byte-identical.
Tried and not kept: DXC built with native WebAssembly exceptions (`-fwasm-exceptions` for all of LLVM and the link),
29.3 s against 29.9 s for 297 shaders with the same SPIR-V: Emscripten's JavaScript exceptions were not the cost.

Two things worth knowing:

- `media/tracks/colorado/bin.zip` has 230,057 entries without ZIP64: the end record's 16-bit count says 33,449. The
  directory has to be read to its end (as Python's zipfile does), or its 173 shaders are missed.
- The default.xex image the PC tools read is the loader's, after imports are bound (41 bytes in the import table
  differ from the decompressed file). No container is there, so the outputs are the same.

## Building the modules

```sh
source ../emsdk/emsdk_env.sh
tools/installer_wasm/build_wasm.sh                   # hlsl, lzx, spirv-cross, zstd -> out/installer_wasm
DXC_SRC=... DXC_BUILD=... tools/installer_wasm/link_dxc_wasm.sh   # dxc (the DXC build itself: the script's header)
```

`tools/installer_wasm/test/*.mjs` compare each module with the PC build's outputs in `.local/shaders`.

## A new release

A release is a GitHub release of this repository: `fh1-nx-<version>.zip` (`fh1-nx/` with the NRO, the three shader
files, `fh1nx.toml` and `game_root/PUT_YOUR_GAME_FILES_HERE.txt`), the same files loose, and `SHA256SUMS.txt`
(staged in `out/release/<version>/` with NOTES.md). The NRO goes out with the shader files it was tested with (since
v0.2.0 the banjo-nx passes package `out/switch/shaders_p2/deko3d_glsl.bin`, its cache
`out/switch/dksh_p2/shadercache_dksh.bin`, and `out/switch/shaders/fh1_shaders.nfsspv`). `fh1nx.toml` is
`cat app/fh1_switch.toml app/fh1_release.toml`: what the game writes on its first start, plus the settings the release
was tested with. The installer page already writes `title-update-v4/`. It needs nothing for a release; only a new supported disc changes its manifest.

**Title Update 4 in the release's NRO** ([single-nro-tu4.md](single-nro-tu4.md)), two things to do:

1. **The default.** Until Title Update 4 has passed a drive on a real console, a public release ships with it off: set
   `kTitleUpdateDefault` to `"off"` in `app/src/fh1_tu4_launch_core.h`. That one line is the only place the default is set
   (the repository has `"auto"`, for the console test). Everything reads it: the start, the setting and the menu.
2. The NRO is `out/single/fh1nx.nro` from `tools/switch/build_single_nro.sh`, not the one in the base build folder. Keep
   **both** ELFs of the build for crash reports (`fh1nx` and `fh1nx_v4`).

NOTES.md says that Title Update 4 players get a 102 MB file on the SD card once per release.
