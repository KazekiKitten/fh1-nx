#!/usr/bin/env bash
# Builds and runs the host tests of the hand-written natives with the system g++: the generated copies are
# extracted from generated/default (extract.py) and compiled with the pch next to the natives' headers.
#   tools/reverb_test/run.sh [cases]
#   tools/reverb_test/run.sh --tu4 [cases]   the vehicle physics against Title Update 4's copies (generated-v4)
#   tools/reverb_test/run.sh --mal [cases]   the same with the wheel's offsets wrong on purpose: must fail
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/reverb_test"
GEN="$ROOT/generated/default"
FISICA="sub_82D21DB0 sub_82D2B168 sub_82D2F070 sub_82D1D4E8 sub_82D2EC70 sub_82D123D0 sub_82D145B8"
TU4=0 MAL=0
case "${1:-}" in
  --tu4) TU4=1; shift ;;
  --mal) TU4=1; MAL=1; shift ;;
esac
FUENTES="$ROOT/app/src"
if ((TU4)); then
  OUT+="_v4"
  GEN="$ROOT/generated-v4/default"
  FISICA="sub_82DE3D10 sub_82DED298 sub_82DF11A0 sub_82DDF430 sub_82DF0DA0 sub_82DD4248 sub_82DD63E8"
fi
mkdir -p "$OUT"
if ((MAL)); then
  # The natives' headers look for the offsets next to themselves: a copy of them with +20 for +16.
  FUENTES="$OUT/mal"
  mkdir -p "$FUENTES"
  cp "$ROOT"/app/src/fh1_fisica_nativo{,_campos}.h "$FUENTES/"
  sed -i 's/campo + 16;/campo + 20;/' "$FUENTES/fh1_fisica_nativo_campos.h"
  grep -q 'campo + 20;' "$FUENTES/fh1_fisica_nativo_campos.h"
fi
FLAGS=(-std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing -DREX_GUEST_VOLATILE=volatile
       -DFMT_HEADER_ONLY -I"$GEN" -I"$FUENTES" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test"
       -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include"
       -include "$GEN/pinyon_shift_pch.h")
if ((TU4)); then FLAGS+=(-DPINYON_SHIFT_TITLE_UPDATE_V4=1); fi
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/fisica.inc" $FISICA
if ((TU4)); then
  g++ "${FLAGS[@]}" "$ROOT/tools/reverb_test/fisica_test.cpp" -x c++ "$OUT/fisica.inc" -o "$OUT/fisica_test$MAL"
  if ((MAL)); then
    if "$OUT/fisica_test1" "${1:-20000}"; then echo "the wrong offsets went unnoticed"; exit 1; fi
    echo "wrong offsets: caught, as they must be"
    exit 0
  fi
  exec "$OUT/fisica_test0" "${1:-20000}"
fi
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/reverb.inc" sub_8300D580 sub_8300C100
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/mezcla.inc" \
    sub_82F496F8 sub_83000278 sub_83000350 sub_82FCD580
# -mno-fma: with it x86 GCC gives -0 or +0 for an fnmsubs that is exact, one in the copies and the other in the natives.
g++ "${FLAGS[@]}" "$ROOT/tools/reverb_test/reverb_test.cpp" -x c++ "$OUT/reverb.inc" -o "$OUT/reverb_test" &
g++ "${FLAGS[@]}" "$ROOT/tools/reverb_test/mezcla_test.cpp" -x c++ "$OUT/mezcla.inc" -o "$OUT/mezcla_test" &
g++ "${FLAGS[@]}" -mno-fma "$ROOT/tools/reverb_test/fisica_test.cpp" -x c++ "$OUT/fisica.inc" -o "$OUT/fisica_test" &
wait
"$OUT/fisica_test" "${1:-20000}"
"$OUT/mezcla_test" "${1:-20000}"
"$OUT/reverb_test" "${1:-20000}"
