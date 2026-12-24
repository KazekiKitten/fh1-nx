#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/streamer_purga_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/streamer_purga.inc" sub_82E47EA0 sub_82E4CF90
sed -i '1i extern "C" REX_FUNC(__imp__RtlEnterCriticalSection); extern "C" REX_FUNC(__imp__RtlLeaveCriticalSection);' "$OUT/streamer_purga.inc"
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/streamer_purga_test.cpp" -x c++ "$OUT/streamer_purga.inc" -o "$OUT/streamer_purga_test"
"$OUT/streamer_purga_test"
