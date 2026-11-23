#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/uso_test.cpp on the host (the varying masks LeerUso reads from the GLSL).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_uso_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -DXXH_INLINE_ALL -I "$raiz/src" -I "$raiz/src/renderer" "$raiz/tools/tests/uso_test.cpp" \
  "$raiz/src/renderer/fh1_dk_shaders.cpp" -o "$salida/test" -lzstd
"$salida/test"
