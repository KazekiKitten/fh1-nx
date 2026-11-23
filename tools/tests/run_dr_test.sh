#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/dr_test.cpp on the host (the dynamic resolution's rounding and governor rule).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_dr_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/src" "$raiz/tools/tests/dr_test.cpp" -o "$salida/test"
"$salida/test"
