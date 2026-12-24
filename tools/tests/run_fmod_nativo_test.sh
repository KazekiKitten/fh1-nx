#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/fmod_nativo_test"
mkdir -p "$OUT"
if [[ ! -f "$OUT/fmod_nativo.o" ]]; then
  python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/fmod_nativo.inc" \
      sub_8301CC08 \
      sub_82FAE0B8 sub_82FAB740 sub_82FAC780 sub_82FAC840 \
      sub_83000278 sub_83000350 sub_83000428 sub_830005E8 \
      sub_830007F0 sub_830009B8 sub_83000BE0 sub_83000D20 \
      sub_8302A1B8
  g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
      -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
      -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
      -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
      -include "$ROOT/generated/default/pinyon_shift_pch.h" \
      -c -x c++ "$OUT/fmod_nativo.inc" -o "$OUT/fmod_nativo.o"
fi
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$ROOT/generated/default/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/fmod_nativo_test.cpp" "$OUT/fmod_nativo.o" -o "$OUT/fmod_nativo_test"
"$OUT/fmod_nativo_test"
