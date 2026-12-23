#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$ROOT/out/vupkd3d_neon_test"
mkdir -p "$OUT"
g++ -std=gnu++23 -O2 -fno-strict-aliasing -ffp-contract=off \
    "$ROOT/tools/tests/vupkd3d_neon_test.cpp" -o "$OUT/vupkd3d_neon_test"
"$OUT/vupkd3d_neon_test"
