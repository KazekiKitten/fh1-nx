#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/posproceso_test.cpp on the host (the colour grade and the LIGHTING rows).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_posproceso_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/src" -I "$raiz/app/src" "$raiz/tools/tests/posproceso_test.cpp" -o "$salida/test"
"$salida/test" "$raiz/src/renderer/fh1_ajustes_graficos.cpp"
