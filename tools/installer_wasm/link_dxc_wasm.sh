#!/usr/bin/env bash
# FH1-nx installer page: links dxc_web.cpp with DXC built for WebAssembly (docs/installer.md).
#
# DXC is microsoft/DirectXShaderCompiler at 0d3ee6b551b8fa768fbf825300ebab81047ef6a8 (the PC build's Linux release
# 1.9.2607, "libdxcompiler.so: 1.9(1-0d3ee6b5)"), unmodified, with its submodules:
#   1. A host build of its table generators:
#        cmake -G Ninja -S $DXC_SRC -B $DXC_HOST -C $DXC_SRC/cmake/caches/PredefinedParams.cmake -DCMAKE_BUILD_TYPE=Release \
#          -DHLSL_DISABLE_SOURCE_GENERATION=ON -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF -DHLSL_INCLUDE_TESTS=OFF \
#          -DSPIRV_BUILD_TESTS=OFF
#        ninja -C $DXC_HOST llvm-tblgen clang-tblgen
#   2. The WebAssembly build, with emsdk's environment loaded:
#        emcmake cmake -G Ninja -S $DXC_SRC -B $DXC_BUILD -C $DXC_SRC/cmake/caches/PredefinedParams.cmake \
#          -DCMAKE_BUILD_TYPE=Release -DHLSL_DISABLE_SOURCE_GENERATION=ON -DENABLE_SPIRV_CODEGEN=ON \
#          -DLLVM_TARGETS_TO_BUILD=None -DLLVM_ENABLE_THREADS=OFF -DLLVM_ENABLE_EH=ON -DLLVM_ENABLE_RTTI=ON \
#          -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF -DHLSL_INCLUDE_TESTS=OFF -DSPIRV_BUILD_TESTS=OFF \
#          -DLLVM_TABLEGEN=$DXC_HOST/bin/llvm-tblgen -DCLANG_TABLEGEN=$DXC_HOST/bin/clang-tblgen -DCMAKE_C_FLAGS=-Wno-error \
#          "-DCMAKE_CXX_FLAGS=-Wno-invalid-specialization -Wno-error -D_LIBCPP_ENABLE_CXX17_REMOVED_UNARY_BINARY_FUNCTION
#            -D_LIBCPP_ENABLE_CXX17_REMOVED_AUTO_PTR -D_LIBCPP_ENABLE_CXX20_REMOVED_TYPE_TRAITS"
#        ninja -C $DXC_BUILD dxcompiler
#   3. DXC_SRC=... DXC_BUILD=... tools/installer_wasm/link_dxc_wasm.sh
# The recipe is nfsmw-nx's (shaders/wasm/link_dxc_wasm.bat), with HLSL_DISABLE_SOURCE_GENERATION added: the generated
# sources are in the tree, and regenerating them only checks them against this system's clang-format.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${OUT:-$ROOT/out/installer_wasm}"
: "${DXC_SRC:?set DXC_SRC to the DirectXShaderCompiler source tree}"
: "${DXC_BUILD:?set DXC_BUILD to its WebAssembly build folder}"
mkdir -p "$OUT"
em++ -O3 -std=gnu++17 -DNDEBUG -D_GNU_SOURCE -D__STDC_CONSTANT_MACROS -D__STDC_FORMAT_MACROS -D__STDC_LIMIT_MACROS \
  -DENABLE_SPIRV_CODEGEN -D_LIBCPP_ENABLE_CXX17_REMOVED_UNARY_BINARY_FUNCTION -D_LIBCPP_ENABLE_CXX17_REMOVED_AUTO_PTR \
  -D_LIBCPP_ENABLE_CXX20_REMOVED_TYPE_TRAITS -Wno-invalid-specialization -fms-extensions \
  -I"$DXC_SRC/include" -I"$DXC_BUILD/include" -I"$DXC_SRC/external/DirectX-Headers/include/directx" \
  -I"$DXC_SRC/external/DirectX-Headers/include/wsl/stubs" "$ROOT/tools/installer_wasm/dxc_web.cpp" \
  "$DXC_BUILD"/tools/clang/tools/dxcompiler/CMakeFiles/dxcompiler.dir/*.o \
  -Wl,--start-group "$DXC_BUILD"/lib/*.a -Wl,--end-group \
  -o "$OUT/dxc.mjs" -sEXPORT_ES6=1 -sMODULARIZE=1 -sEXPORT_NAME=createDxcModule -sALLOW_MEMORY_GROWTH=1 \
  -sINITIAL_MEMORY=128MB -sSTACK_SIZE=8MB -sEXPORTED_FUNCTIONS=_compile -sEXPORTED_RUNTIME_METHODS=FS,ccall \
  -sENVIRONMENT=web,worker,node
ls -la "$OUT/dxc.mjs" "$OUT/dxc.wasm"
