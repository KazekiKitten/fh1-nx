#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/hud_worker_wake_test.cpp on the host (issue 18, one frame without its HUD).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_hud_worker_wake_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$raiz/app/src" "$raiz/tools/tests/hud_worker_wake_test.cpp" -o "$salida/test"
"$salida/test"
