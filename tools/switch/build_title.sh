#!/bin/sh
# Builds the FH1-nx title NRO: out/nx-title/fh1nx.nro (app/CMakeLists.txt; devkitA64 + libnx, the merged SDK in
# ~/Port/sdk-fh1nx). Needs /opt/devkitpro and the generated trees in generated/.
#
#   tools/switch/build_title.sh [jobs]        (default 6: GCC on the generated units takes 1-2 GB each)
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
jobs=${1:-6}
tools="$HOME/Port/pinyon-shift/.local/toolchain"
PATH="$(ls -d "$tools"/cmake-*/bin | head -1):$(ls -d "$tools"/ninja-* | head -1):$PATH"
export PATH DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
build="$root/out/nx-title"
if [ ! -f "$build/CMakeCache.txt" ]; then
    cmake -G Ninja -S "$root/app" -B "$build" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$root/tools/switch/cmake/switch-devkitA64.cmake"
fi
cmake --build "$build" -j "$jobs"
