#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/wave4_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/dsp_grafo.inc" sub_82FB76C0
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing -pthread \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/wave4_test.cpp" -x c++ "$OUT/dsp_grafo.inc" -o "$OUT/wave4_test"
"$OUT/wave4_test" "${1:-5000}"
