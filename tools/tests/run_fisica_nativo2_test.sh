#!/usr/bin/env bash
#   tools/tests/run_fisica_nativo2_test.sh         the natives of fh1_fisica_nativo2.h against the base game's copies
#   tools/tests/run_fisica_nativo2_test.sh --tu4   against Title Update 4's (generated-v4)
#   tools/tests/run_fisica_nativo2_test.sh --mal   the same with the wheel's offsets wrong on purpose: must fail
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
OUT="$ROOT/out/fisica_nativo2_test"
GEN="$ROOT/generated/default"
FUENTES="$ROOT/app/src"
FUNCS="sub_823F3DF0 sub_82D2F348 sub_82D49550 sub_82CFD280 sub_82CFDB38 sub_82D04C00 sub_82D2D730 sub_82D36DF8"
DEFS=(-mno-fma)  # the base game's natives give +0 where the copies give -0 (Fnmsubs in fh1_fisica_nativo2.h)
if [[ "${1:-}" == --tu4 || "${1:-}" == --mal ]]; then
  OUT+="_v4"
  GEN="$ROOT/generated-v4/default"
  FUNCS="sub_82423E40 sub_82DF1478 sub_82E0B648 sub_82DBEFF8 sub_82DBF8B0 sub_82DC6750 sub_82DEF860 sub_82DF8E78"
  DEFS=(-DPINYON_SHIFT_TITLE_UPDATE_V4=1)
fi
mkdir -p "$OUT"
if [[ "${1:-}" == --mal ]]; then
  # The natives' headers look for the offsets next to themselves: a copy of them with +20 for +16.
  FUENTES="$OUT/mal"
  mkdir -p "$FUENTES"
  cp "$ROOT"/app/src/fh1_fisica_nativo{2,_campos}.h "$FUENTES/"
  sed -i 's/campo + 16;/campo + 20;/' "$FUENTES/fh1_fisica_nativo_campos.h"
  grep -q 'campo + 20;' "$FUENTES/fh1_fisica_nativo_campos.h"
fi
FLAGS=(-std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing
       -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY "${DEFS[@]}"
       -I"$GEN" -I"$FUENTES" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test"
       -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include"
       -include "$GEN/pinyon_shift_pch.h")
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/nuevo.inc" $FUNCS
echo "// ${FLAGS[*]}" >> "$OUT/nuevo.inc"  # other options: compile again
if [[ ! -f "$OUT/fisica_nativo2.o" ]] || ! cmp -s "$OUT/nuevo.inc" "$OUT/fisica_nativo2.inc"; then
  cp "$OUT/nuevo.inc" "$OUT/fisica_nativo2.inc"
  rm -f "$OUT/fisica_nativo2.o"
  g++ "${FLAGS[@]}" -c -x c++ "$OUT/fisica_nativo2.inc" -o "$OUT/fisica_nativo2.o"
fi
g++ "${FLAGS[@]}" "$ROOT/tools/tests/fisica_nativo2_test.cpp" "$OUT/fisica_nativo2.o" -o "$OUT/fisica_nativo2_test"
if [[ "${1:-}" == --mal ]]; then
  if "$OUT/fisica_nativo2_test"; then echo "the wrong offsets went unnoticed"; exit 1; fi
  echo "wrong offsets: caught, as they must be"
  exit 0
fi
"$OUT/fisica_nativo2_test"
