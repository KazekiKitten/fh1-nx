#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/faros_test.cpp on the host (the headlight pools' rectangle and depth bounds).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_faros_test"
mkdir -p "$salida"
sed -n '/^enum class MotivoRecorteFaro/,/^}$/p' "$raiz/src/renderer/fh1_dk_dibujos.cpp" > "$salida/rectangulo_faro.inc"
g++ -std=c++20 -O2 -Wall -I "$salida" "$raiz/tools/tests/faros_test.cpp" -o "$salida/test"
"$salida/test" "$@"
