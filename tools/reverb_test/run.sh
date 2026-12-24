#!/usr/bin/env bash
# Builds and runs the host tests of the hand-written natives with the system g++: the generated copies are
# extracted from generated/default (extract.py) and compiled with the pch next to the natives' headers.
#   tools/reverb_test/run.sh [cases]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/reverb_test"
mkdir -p "$OUT"
FLAGS=(-std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing -DREX_GUEST_VOLATILE=volatile
       -DFMT_HEADER_ONLY -I"$ROOT/generated/default" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test"
       -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include"
       -include "$ROOT/generated/default/pinyon_shift_pch.h")
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/reverb.inc" sub_8300D580 sub_8300C100
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/fisica.inc" sub_82D21DB0 sub_82D2B168 sub_82D2F070 sub_82D1D4E8 sub_82D2EC70 sub_82D123D0 sub_82D145B8
python3 "$ROOT/tools/reverb_test/extract.py" "$ROOT/generated/default" "$OUT/mezcla.inc" \
    sub_82F496F8 sub_83000278 sub_83000350 sub_82FCD580
g++ "${FLAGS[@]}" "$ROOT/tools/reverb_test/reverb_test.cpp" -x c++ "$OUT/reverb.inc" -o "$OUT/reverb_test" &
g++ "${FLAGS[@]}" "$ROOT/tools/reverb_test/mezcla_test.cpp" -x c++ "$OUT/mezcla.inc" -o "$OUT/mezcla_test" &
# -mno-fma: x86 GCC fuses fnmsubs differently in the two versions (+0 against -0); the console's code is the same in both.
g++ "${FLAGS[@]}" -mno-fma "$ROOT/tools/reverb_test/fisica_test.cpp" -x c++ "$OUT/fisica.inc" -o "$OUT/fisica_test" &
wait
"$OUT/fisica_test" "${1:-20000}"
"$OUT/mezcla_test" "${1:-20000}"
"$OUT/reverb_test" "${1:-20000}"
