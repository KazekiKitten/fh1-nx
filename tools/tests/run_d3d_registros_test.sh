#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/d3d_registros_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/d3d_registros.inc" \
    sub_82413240 \
    sub_82415EA8 sub_82415D50 sub_82450160 sub_82C09C08 \
    sub_82435E78 sub_8243EB10 sub_82D65608 sub_8243FF70 sub_8243FEE0 \
    sub_825265B0 ieee_sub_825265B0 sub_82CD08C8 \
    sub_824415F0 sub_8243FA20 sub_82441048 \
    sub_824416C8 sub_8245BFE0 ieee_sub_8245BFE0
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/d3d_registros_test.cpp" -x c++ "$OUT/d3d_registros.inc" -o "$OUT/d3d_registros_test"
"$OUT/d3d_registros_test"
