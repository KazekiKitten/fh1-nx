#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/wave3_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_wave3_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -pthread -Wall -Wextra -Werror -I "$raiz/src" "$raiz/tools/tests/wave3_test.cpp" -o "$salida/test"
"$salida/test"
