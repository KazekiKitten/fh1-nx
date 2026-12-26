#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/radio_test.cpp on the host (fast radio switching logic).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_radio_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -I "$raiz/app/src" "$raiz/tools/tests/radio_test.cpp" -o "$salida/test"
"$salida/test"
