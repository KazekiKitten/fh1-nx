#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/wave4a_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_wave4a_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -pthread -Wall -Wextra -Werror "$raiz/tools/tests/wave4a_test.cpp" -o "$salida/test"
"$salida/test"
