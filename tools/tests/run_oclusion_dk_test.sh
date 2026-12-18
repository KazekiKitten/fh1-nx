#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${TMPDIR:-/tmp}/oclusion_dk_test"
g++ -std=c++20 -O2 -Wall -Wextra -Werror \
  -I"$ROOT/src/renderer" \
  "$ROOT/tools/tests/oclusion_dk_test.cpp" \
  -o "$OUT"
"$OUT"
