#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/veinte63_diff_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/veinte63.inc" \
    sub_829DB690 sub_8243FF70 sub_8243FEE0 sub_82E4CEE0 sub_82E4CB78 sub_82FAC780 sub_82D145B8 sub_82D123D0
sed -i '1i extern "C" REX_FUNC(__savegprlr_25); extern "C" REX_FUNC(__restgprlr_25);' "$OUT/veinte63.inc"
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY -DREX_VMX_FAST_ESTIMATES \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/veinte63_diff_test.cpp" "$ROOT/src/renderer/fh1_dk_shaders.cpp" \
    -x c++ "$OUT/veinte63.inc" -lzstd -o "$OUT/veinte63_diff_test"
"$OUT/veinte63_diff_test"
