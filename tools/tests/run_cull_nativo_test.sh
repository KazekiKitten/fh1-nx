#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/cull_nativo_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/cull_nativo.inc" \
    sub_82DF77A0 sub_8243FD70 sub_8243F9A0 \
    sub_82440FC8 sub_824400B0 \
    sub_82E2D5A8 sub_82FCEAB0 sub_82F44C40 sub_82E5F908
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/cull_nativo_test.cpp" -x c++ "$OUT/cull_nativo.inc" -o "$OUT/cull_nativo_test"
"$OUT/cull_nativo_test"
