#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/world_lighting_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_world_lighting_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/app/src" "$raiz/tools/tests/world_lighting_test.cpp" -o "$salida/test"
"$salida/test"
