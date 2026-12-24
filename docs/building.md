# Building

How to build FH1-nx from source: the code generator, the translated game, the shader tools and the Switch NRO.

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

Since 2026-11-04 FH1-nx uses the generator built from its own SDK fork instead (sdk-fh1nx, the same codegen plus
`rotate_word_shifts`, `non_argument_as_local_keep` and a template fix): `cmake --build out/build/linux-amd64 --config
Release --target rexglue` in sdk-fh1nx, then `../sdk-fh1nx/out/linux-amd64/Release/rexglue` below. The keep list
(`config/rexglue/analysis/fh1-nx-nonarg.toml`) comes from `tools/non_argument_audit.py` on a tree generated with
`non_argument_as_local = false` (`--noreturn=82A84DC0 --keep`); after a codegen with the option,
`--with-option` must report HANDOVER 0 and every ENTRY in a keep function.

## 2. Translating the game

```sh
cd FH1-nx
../sdk-pinyon/out/linux-amd64/Release/rexglue --log-level info --log-file out/codegen.log \
    codegen config/rexglue/fh1_manifest.toml
```

The generator skips a module whose inputs match its stamp (`codegen.stamp`), even though `tools/codegen_post.sh` has
since rewritten its files: add `--ignore-stamp` when only the post-codegen steps' inputs changed (for example
`config/rexglue/locals_optout.txt`).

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

To check the post-processed tree on the PC (Pinyon Shift's executable on `generated/`, folder `out/pc-fh1sdk`), link
`tools/pc/codegen_checks.cpp` in and export its symbols: the PC form of the flush-mode and read-only-constant steps
calls them from the module libraries too, which otherwise fail to load.

```sh
O=$PWD/out/pc-fh1sdk/fh1_codegen_checks.o
clang++ -O2 -std=c++20 -c tools/pc/codegen_checks.cpp -o $O
cmake -S ../pinyon-shift -B out/pc-fh1sdk -DPINYON_SHIFT_GENERATED_DIR=$PWD/generated/default \
    -DPINYON_SHIFT_GENERATED_ROOT=$PWD/generated \
    "-DCMAKE_EXE_LINKER_FLAGS=$O -Wl,--export-dynamic-symbol=Rex*Mismatch -Wl,--export-dynamic-symbol=g_rex_*_checked"
cmake --build out/pc-fh1sdk --target pinyon_shift_stage_rexruntime
```

Run the test with `FH1_VERIFY_LOG=<file>`: the checks append every wrong proof there, and every 30 s the totals
(`flush-mode flow N executed, M wrong`); without it they go to stderr, which the render-test runner drops on a pass.
After changing `codegen_checks.cpp`, `touch out/pc-fh1sdk/CMakeCache.txt`: ninja does not see the object in the
linker flags.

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

## 4. The Switch build

**The SDK.** The console build uses FH1-nx's SDK branch: ShiftGlue merged with sa2-nx 1.0.3.1's Horizon (Switch)
layer, plus FH1-nx's fixes ([sdk-merge.md](sdk-merge.md)). It is published as the `fh1-nx-switch` branch of
https://github.com/KazekiKitten/shiftglue-sdk. Clone it next to this repository as `sdk-fh1nx` (the default
`REXSDK_DIR` is `~/Port/sdk-fh1nx`; pass `-DREXSDK_DIR=<path>` for another place):

```sh
git clone --branch fh1-nx-switch https://github.com/KazekiKitten/shiftglue-sdk ../sdk-fh1nx
git -C ../sdk-fh1nx submodule update --init --depth 1 --jobs 8
```

**uam for the Switch** (the renderer compiles the shaders a precompiled cache lacks with it):

```sh
cmake -S thirdparty/uam -B out/switch/uam -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake
ninja -C out/switch/uam uamlib
```

**The shader files** (all made from your disc, kept out of the repository): the GLSL package
`out/switch/shaders/deko3d_glsl.bin` and the library `out/switch/shaders/fh1_shaders.nfsspv` ([shaders.md](shaders.md)),
then the DKSH cache with the host tools of section 3:

```sh
cmake -S tools/dksh_precompile -B out/host/dksh_precompile -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C out/host/dksh_precompile
out/host/dksh_precompile/dksh_precompile out/switch/shaders/deko3d_glsl.bin out/switch/dksh/shadercache_dksh.bin \
    --jobs 8 --list .local/shaders/fh1_variants.txt
```

**The NRO:** `tools/switch/build_title.sh` (`out/nx-title/fh1nx.nro`). Copy it to `sdmc:/switch/fh1-nx/` with the
three shader files and your `game_root/` ([console-testing.md](console-testing.md)). A release goes out with the
shader files it was tested with ([installer.md](installer.md), "A new release").

**The NRO with Title Update 4** ([single-nro-tu4.md](single-nro-tu4.md)): `generated-v4/` comes from
`tools/switch/setup_tu4_codegen.py` and `tools/codegen_post.sh --tu4`. Then one command builds both programs, one after the
other, and packs the second into the first:

```sh
tools/switch/build_single_nro.sh 6                                       # out/single/fh1nx.nro
tools/switch/build_single_nro.sh --base out/nx-lto 6                     # with an optimised base folder (section 5)
tools/switch/build_single_nro.sh --pack-only --base out/nx-lto           # only packs what is built (20 seconds)
```

Without `generated-v4/` it is the base game alone, the same file as `build_title.sh`'s. Each program keeps its own ELF, and a
crash report belongs to the one the log's `[tu4] program:` line names. The Switch 2 is built as before, without it.

## 5. Optimised Switch builds: LTO and PGO

Each build in its own folder, configured like `out/nx-title` (`-DCMAKE_TOOLCHAIN_FILE=tools/switch/cmake/switch-devkitA64.cmake
-DCMAKE_BUILD_TYPE=Release -DPINYON_SHIFT_DIR=... -DREXSDK_DIR=...`) plus:

| Folder | Options | What it is |
|---|---|---|
| `out/nx-title` | (none) | the plain build |
| `out/nx-lto` | `-DFH1_LTO=ON` | LTO over the game and the app (about 45 minutes from clean, fits in 16 GB with `-j 6`) |
| `out/nx-pgo-gen` | `-DFH1_PGO=generate` | the instrumented NRO: slower, it counts every branch |
| `out/nx-lto` | `-DFH1_LTO=ON -DFH1_PGO=use` | LTO with the profile: shelved, it breaks the picture ([performance-history.md](performance-history.md), step 12) |
| `out/nx-lto-nopgo` | `-DFH1_LTO=ON -DFH1_PGO=` | the release build (v0.1.0) |

Profile-guided optimisation (porting guide 9.2, sa2-nx's scheme):

1. Build `out/nx-pgo-gen` and play its NRO on the console at stock clocks: free roam, races, menus, the places that
   matter. It writes `pgo/fh1_pgo_<N>.stream` next to the NRO every 2 minutes, on the HOME button and at exit (one
   file per session; several sessions add up).
2. Copy that `pgo` folder to the PC and merge it: `tools/pgo_merge.sh <that folder>` writes the `.gcda` files into
   `pgo/` at the root of this repository.
3. Reconfigure `out/nx-lto` with `-DFH1_PGO=use` and build.

Change no game or app code between steps 1 and 3: a changed function loses its profile (a new codegen loses all of
it). `pgo/` is the profile of the build it was made for.
