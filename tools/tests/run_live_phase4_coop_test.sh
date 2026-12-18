#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="/tmp/fh1_live_phase4_coop_test"
g++ -std=c++23 -O2 -Wall -Wextra -Werror \
    -I"$ROOT/app/src/live" \
    "$ROOT/tools/tests/live_phase4_coop_test.cpp" \
    -o "$OUT"
"$OUT"
rm -f "$OUT"
