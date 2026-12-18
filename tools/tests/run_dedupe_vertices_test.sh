#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="/tmp/fh1_dedupe_vertices_test"
g++ -std=c++20 -O2 -Wall -Wextra -Werror \
  -I"$ROOT/src/renderer" \
  "$ROOT/tools/tests/dedupe_vertices_test.cpp" \
  -o "$OUT"
"$OUT"
rm -f "$OUT"
