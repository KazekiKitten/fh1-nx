#!/usr/bin/env bash
# FH1-nx installer page: the WebAssembly modules (docs/installer.md). Run with emsdk's environment loaded
# (source emsdk_env.sh). DXC is built separately and linked by link_dxc_wasm.sh.
#
#   SDK=../sdk-fh1nx  OUT=out/installer_wasm  tools/installer_wasm/build_wasm.sh [hlsl|lzx|spirv-cross|zstd ...]
#
#   hlsl         XenosRecomp's translation step (fh1_hlsl.cpp), the vendored translator with FH1-nx's patches
#   lzx          libmspack's LZX decoder (fh1_lzx.cpp), from the SDK's thirdparty tree
#   spirv-cross  SPIRV-Cross's command line at vulkan-sdk-1.4.363.0 (.local/tools/spirv-cross-src, building.md 3)
#   zstd         zstd 1.5.7's command line (XenosRecomp's thirdparty copy): --train and -19 -D as the package uses
#   dksh         tools/dksh_precompile with uam (thirdparty/uam): the renderer's DKSH cache (shadercache_dksh.bin),
#                one --shard per worker and --merge; cmake and ninja on PATH for uam
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${SDK:-$ROOT/../sdk-fh1nx}"
OUT="${OUT:-$ROOT/out/installer_wasm}"
X="$ROOT/thirdparty/reblue-XenosRecomp"
HERE="$ROOT/tools/installer_wasm"
mkdir -p "$OUT"
COMMON=(-sEXPORT_ES6=1 -sMODULARIZE=1 -sINVOKE_RUN=0 -sEXIT_RUNTIME=0 -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=4MB
        -sENVIRONMENT=web,worker,node -sMAXIMUM_MEMORY=4GB)
TARGETS=("$@")
[ ${#TARGETS[@]} -eq 0 ] && TARGETS=(hlsl lzx spirv-cross zstd)

for target in "${TARGETS[@]}"; do
  echo "=== $target"
  case "$target" in
  hlsl)
    em++ -std=c++20 -O2 -fexceptions -DRENUT_RECOMP -DFMT_HEADER_ONLY -DXXH_INLINE_ALL -Wno-switch \
      -Wno-unused-variable -Wno-null-arithmetic -I"$X/XenosRecomp" -I"$X/thirdparty/fmt/include" \
      -I"$X/thirdparty/xxHash" -include "$HERE/pch_web.h" "$HERE/fh1_hlsl.cpp" "$X/XenosRecomp/shader_recompiler.cpp" \
      -o "$OUT/hlsl.mjs" -sEXPORT_NAME=createHlslModule "${COMMON[@]}" \
      -sEXPORTED_RUNTIME_METHODS=FS,callMain,ccall,HEAPU8 -sEXPORTED_FUNCTIONS=_main,_fh1_xxh3_hex,_malloc,_free
    ;;
  lzx)
    MS="$SDK/thirdparty/libmspack/libmspack/mspack"
    emcc -O2 -I"$MS" -c "$MS/lzxd.c" -o "$OUT/lzxd.o"
    em++ -std=c++20 -O2 -I"$MS" "$HERE/fh1_lzx.cpp" "$OUT/lzxd.o" -o "$OUT/lzx.mjs" -sEXPORT_NAME=createLzxModule \
      "${COMMON[@]}" -sEXPORTED_RUNTIME_METHODS=HEAPU8 -sEXPORTED_FUNCTIONS=_fh1_lzx,_malloc,_free
    rm "$OUT/lzxd.o"
    ;;
  spirv-cross)
    S="$ROOT/.local/tools/spirv-cross-src"
    em++ -std=c++17 -O2 -fexceptions -I"$S" "$S"/main.cpp "$S"/spirv_cross.cpp "$S"/spirv_parser.cpp \
      "$S"/spirv_cross_parsed_ir.cpp "$S"/spirv_cfg.cpp "$S"/spirv_glsl.cpp "$S"/spirv_hlsl.cpp "$S"/spirv_msl.cpp \
      "$S"/spirv_cpp.cpp "$S"/spirv_reflect.cpp "$S"/spirv_cross_util.cpp \
      -o "$OUT/spirv_cross.mjs" -sEXPORT_NAME=createSpirvCrossModule "${COMMON[@]}" \
      -sEXPORTED_RUNTIME_METHODS=FS,callMain
    ;;
  zstd)
    Z="$X/thirdparty/zstd"
    emcc -O2 -DZSTD_NOBENCH -DZSTD_LEGACY_SUPPORT=0 -DZSTD_NOTRACE -DZSTD_DISABLE_ASM \
      -DBACKTRACE_ENABLE=0 -I"$Z/lib" -I"$Z/lib/common" \
      "$Z"/lib/common/*.c "$Z"/lib/compress/*.c "$Z"/lib/decompress/*.c "$Z"/lib/dictBuilder/*.c \
      "$Z"/programs/zstdcli.c "$Z"/programs/fileio.c "$Z"/programs/fileio_asyncio.c "$Z"/programs/util.c \
      "$Z"/programs/timefn.c "$Z"/programs/dibio.c "$Z"/programs/zstdcli_trace.c \
      -o "$OUT/zstd.mjs" -sEXPORT_NAME=createZstdModule "${COMMON[@]}" -sEXPORTED_RUNTIME_METHODS=FS,callMain
    ;;
  dksh)
    # uam with Emscripten: mesa's platform header knows no WebAssembly, so its endianness comes from the flags.
    emcmake cmake -G Ninja -S "$ROOT/thirdparty/uam" -B "$OUT/uam" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_FLAGS=-DPIPE_ARCH_LITTLE_ENDIAN -DCMAKE_CXX_FLAGS=-DPIPE_ARCH_LITTLE_ENDIAN >/dev/null
    ninja -C "$OUT/uam" uamlib
    Z="$X/thirdparty/zstd"
    em++ -std=c++20 -O2 -DZSTD_DISABLE_ASM -I"$ROOT/src/renderer" -I"$ROOT/thirdparty/uam" -I"$SDK/thirdparty/xxHash" \
      -I"$Z/lib" "$ROOT/tools/dksh_precompile/main.cpp" "$ROOT/src/renderer/fh1_dk_shaders.cpp" \
      "$ROOT/src/renderer/fh1_dk_cache_dksh.cpp" -x c "$Z"/lib/common/*.c "$Z"/lib/decompress/*.c -x none \
      "$OUT/uam/libuamlib.a" -o "$OUT/dksh.mjs" -sEXPORT_NAME=createDkshModule "${COMMON[@]}" \
      -sEXPORTED_RUNTIME_METHODS=FS,callMain
    ;;
  *)
    echo "unknown module $target" >&2
    exit 1
    ;;
  esac
done
ls -la "$OUT"
