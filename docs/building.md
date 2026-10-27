# Building

Only the code generation exists so far. This page grows with each step.

## What you need

- Linux (x86-64) or Windows with the tools below. These steps were written on Linux.
- CMake 3.25 or newer, Ninja, clang 18 or newer (ShiftGlue refuses older), Python 3, Git.
- [devkitPro](https://devkitpro.org) with devkitA64, libnx and deko3d (`dkp-pacman -S switch-dev deko3d uam`), for the
  console build (from step 2).
- Your own extracted disc of *Forza Horizon* (USA, `MS-2505`): `default.xex`, `SpeechFacade_default.xex`,
  `XMediaFacade_default.xex` and `media/`. The layout this repository expects is `../game_root/` next to it.
  `default.xex` must have SHA-256 `db40df605ade49a612b35a7a24c38f6004bcb17a88ed6b48288de16df9e3987c`.

## 1. The code generator

FH1-nx uses ShiftGlue, Pinyon Shift's ReXGlue fork, at the revision Pinyon Shift pins
(`79d3e6fae4b79e00def48a595c80f0eaa47fd2b6`):

```sh
git clone https://github.com/arcanite24/shiftglue-sdk sdk-pinyon
cd sdk-pinyon
git checkout 79d3e6fae4b79e00def48a595c80f0eaa47fd2b6
git submodule update --init --depth 1 --jobs 8
cmake --preset linux-amd64 -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DSDL_HIDAPI_LIBUSB=OFF
cmake --build out/build/linux-amd64 --config Release --target rexglue
```

The generator lands in `out/linux-amd64/Release/rexglue`.

## 2. Translating the game

```sh
cd FH1-nx
../sdk-pinyon/out/linux-amd64/Release/rexglue --log-level info --log-file out/codegen.log \
    codegen config/rexglue/fh1_manifest.toml
```

It takes about 5 minutes and writes 335 MB of C++ (655 files) to `generated/default`, `generated/speech` and
`generated/xmedia`. That code is made from the game, so it
stays on your machine (`.gitignore` keeps it out).

The manifest's analysis (`config/rexglue/analysis/`) is Pinyon Shift's: every function boundary, jump table, mid-function
hook and code generator option there carries its evidence in Pinyon Shift's documents. Warnings the generator prints
are checked against `config/rexglue/accepted-codegen-warnings.json`, Pinyon Shift's list of the ones it accepted:

```sh
python3 ../pinyon-shift/tools/verify-codegen-log.py out/codegen.log \
    --allowlist config/rexglue/accepted-codegen-warnings.json
```

Then the post-codegen steps (porting guide 9.1): guest loads and stores without `volatile`, and compiler barriers at
the loop headers that need one, so that a guest loop polling memory is not turned into an infinite loop:

```sh
tools/codegen_post.sh
python3 tools/find_self_loops.py out/nx-title/fh1nx   # after a build: compare with the previous ELF's list
```

The CMake option `FH1_GUEST_VOLATILE=ON` builds the generated `volatile` accesses back, for an A/B.

## 3. Host tools for the deko3d shader chain

```sh
# uam (patched, vendored)
cmake -S thirdparty/uam -B out/host/uam -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
ninja -C out/host/uam uam_tool
# SPIRV-Cross
git clone --depth 1 --branch vulkan-sdk-1.4.363.0 https://github.com/KhronosGroup/SPIRV-Cross .local/tools/spirv-cross-src
cmake -S .local/tools/spirv-cross-src -B .local/tools/spirv-cross-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF
ninja -C .local/tools/spirv-cross-build spirv-cross
# DXC: the Linux release v1.9.2607, unpacked into .local/tools/dxc
```

## 4. Optimised Switch builds: LTO and PGO

Each build in its own folder, configured like `out/nx-title` (`-DCMAKE_TOOLCHAIN_FILE=tools/switch/cmake/switch-devkitA64.cmake
-DCMAKE_BUILD_TYPE=Release -DPINYON_SHIFT_DIR=... -DREXSDK_DIR=...`) plus:

| Folder | Options | What it is |
|---|---|---|
| `out/nx-title` | (none) | the plain build |
| `out/nx-lto` | `-DFH1_LTO=ON` | LTO over the game and the app (about 45 minutes from clean, fits in 16 GB with `-j 6`) |
| `out/nx-pgo-gen` | `-DFH1_PGO=generate` | the instrumented NRO: slower, it counts every branch |
| `out/nx-lto` | `-DFH1_LTO=ON -DFH1_PGO=use` | the release build with the profile |

Profile-guided optimisation (porting guide 9.2, sa2-nx's scheme):

1. Build `out/nx-pgo-gen` and play its NRO on the console at stock clocks: free roam, races, menus, the places that
   matter. It writes `pgo/fh1_pgo_<N>.stream` next to the NRO every 2 minutes, on the HOME button and at exit (one
   file per session; several sessions add up).
2. Copy that `pgo` folder to the PC and merge it: `tools/pgo_merge.sh <that folder>` writes the `.gcda` files into
   `pgo/` at the root of this repository.
3. Reconfigure `out/nx-lto` with `-DFH1_PGO=use` and build.

Change no game or app code between steps 1 and 3: a changed function loses its profile (a new codegen loses all of
it). `pgo/` is the profile of the build it was made for.
