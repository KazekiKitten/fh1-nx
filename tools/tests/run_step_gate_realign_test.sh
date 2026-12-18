#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/step_gate_realign_test.cpp on the host (P0 step_gate phantom-lead fix).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_step_gate_realign_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$raiz/app/pinyon/src" "$raiz/tools/tests/step_gate_realign_test.cpp" -o "$salida/test"
"$salida/test"
