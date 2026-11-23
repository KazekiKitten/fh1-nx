#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/variante_test.cpp on the host (the variant memo).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_variante_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -DXXH_INLINE_ALL -I "$raiz/src" -I "$raiz/src/renderer" -I /usr/include "$raiz/tools/tests/variante_test.cpp" -o "$salida/test"
"$salida/test"
