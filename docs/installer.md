# Installer page

Published at https://kazekikitten.github.io/fh1-nx-installer/ (GitHub Pages from the `main` branch of
github.com/KazekiKitten/fh1-nx-installer).

The installer page (`../fh1-nx-installer`, like nfsmw-nx's) takes the player's own disc (ISO or extracted folder) and
gives back a zip for `sdmc:/switch/`: the NRO, `game_root/`, and the renderer's two shader files made from that disc
in the browser. Nothing game-made is hosted; the NRO only reads the shader files from the SD.

## The shader chain in the browser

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

A new NRO, or a change to the shader chain (translator, passes, package), needs the installer's
`release/manifest.json` updated: the NRO's SHA-256 and size, and the SHA-256 and size of both shader files as the PC
build makes them. The page refuses shader files that do not match, so a chain change must be made in both places.

To publish a new NRO: copy it to the installer's `release/`, `gzip -9 -n -k -f release/fh1nx.nro` (the page fetches
`fh1nx.nro.gz`, under GitHub's 100 MB file limit, and decompresses it in the browser; a release asset cannot be fetched
by a page, its redirect has no CORS header), set `nro_sha256` and `nro_size` to the uncompressed NRO's, commit and push.
The raw `.nro` is not committed.
