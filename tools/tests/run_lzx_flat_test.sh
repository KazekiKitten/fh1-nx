#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/lzx_flat_test"
mkdir -p "$OUT"
g++ -std=gnu++23 -O3 -fno-strict-aliasing \
    -DFMT_HEADER_ONLY -I"$ROOT/app/pinyon/src" -I"$ROOT/app/src" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    "$ROOT/tools/tests/lzx_flat_test.cpp" -o "$OUT/lzx_flat_test"
"$OUT/lzx_flat_test"
