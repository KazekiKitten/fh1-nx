#!/bin/sh
# Builds the FH1-nx Title Update 4 NRO: out/nx-title-v4/fh1nx_v4.nro (app/CMakeLists.txt with
# -DFH1_TITLE_UPDATE_V4=ON). Needs /opt/devkitpro and the TU4 generated trees in generated-v4/
# (produced by tools/switch/setup_tu4_codegen.py).
#
#   tools/switch/build_title_v4.sh [jobs]     (default 6: GCC on the generated units takes 1-2 GB each)
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
jobs=${1:-6}
tools="$HOME/Port/pinyon-shift/.local/toolchain"
if [ -d "$tools" ]; then
    PATH="$(ls -d "$tools"/cmake-*/bin 2>/dev/null | head -1):$(ls -d "$tools"/ninja-* 2>/dev/null | head -1):$PATH"
fi
export PATH DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
if [ ! -f "$root/generated-v4/default/sources.cmake" ]; then
    echo "ERROR: $root/generated-v4/default/sources.cmake not found." >&2
    echo "Run tools/switch/setup_tu4_codegen.py first to generate TU4 sources." >&2
    exit 1
fi
build="$root/out/nx-title-v4"
if [ ! -f "$build/CMakeCache.txt" ]; then
    cmake -G Ninja -S "$root/app" -B "$build" -DCMAKE_BUILD_TYPE=Release \
        -DFH1_TITLE_UPDATE_V4=ON \
        -DFH1_GENERATED_ROOT="$root/generated-v4" \
        -DREXGLUE_OUTPUT_DIRECTORY="$build/sdk-out" \
        -DCMAKE_TOOLCHAIN_FILE="$root/tools/switch/cmake/switch-devkitA64.cmake"
fi
cmake --build "$build" -j "$jobs"
