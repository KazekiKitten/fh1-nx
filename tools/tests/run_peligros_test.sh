#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/peligros_test.cpp on the host (per-image hazard tracking and tiled-cache sizing).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_peligros_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$raiz/src" "$raiz/tools/tests/peligros_test.cpp" -o "$salida/test"
"$salida/test"
