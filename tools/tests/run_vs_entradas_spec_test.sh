#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/vs_entradas_spec_test.cpp on the host (940..955 & 958..961 VS specialization).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_vs_entradas_spec_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -DXXH_INLINE_ALL -I "$raiz/src" -I "$raiz/src/renderer" \
  "$raiz/tools/tests/vs_entradas_spec_test.cpp" "$raiz/src/renderer/fh1_dk_shaders.cpp" -o "$salida/test" -lzstd
"$salida/test"
