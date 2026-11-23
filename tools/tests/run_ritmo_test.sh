#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/ritmo_test.cpp on the host (the speculative variant pacing).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_ritmo_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/src" "$raiz/tools/tests/ritmo_test.cpp" -o "$salida/test"
"$salida/test"
