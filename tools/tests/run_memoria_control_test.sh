#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/memoria_control_test.cpp on the host (the control memory of long command buffers).
# The address sanitizer finds a chunk freed twice or lost.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_memoria_control_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -g -Wall -fsanitize=address -I "$raiz/src" "$raiz/tools/tests/memoria_control_test.cpp" -o "$salida/test"
"$salida/test"
