#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/z_r32f_test.cpp on the host (depth copies as R32F, all 2^24 depths).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_z_r32f_test"
mkdir -p "$salida"
g++ -std=c++20 -O2 -Wall -I "$raiz/src" "$raiz/tools/tests/z_r32f_test.cpp" -o "$salida/test"
"$salida/test"
