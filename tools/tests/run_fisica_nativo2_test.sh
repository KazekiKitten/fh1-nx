#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/fisica_nativo2_test"
mkdir -p "$OUT"
if [[ ! -f "$OUT/fisica_nativo2.o" ]]; then
  python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/fisica_nativo2.inc" \
      sub_823F3DF0 sub_82D2F348 sub_82D49550 sub_82CFD280 sub_82CFDB38 sub_82D04C00
  g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
      -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
      -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/tools/reverb_test" \
      -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
      -include "$ROOT/generated/default/pinyon_shift_pch.h" \
      -c -x c++ "$OUT/fisica_nativo2.inc" -o "$OUT/fisica_nativo2.o"
fi
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/fisica_nativo2_test.cpp" "$OUT/fisica_nativo2.o" -o "$OUT/fisica_nativo2_test"
"$OUT/fisica_nativo2_test"
