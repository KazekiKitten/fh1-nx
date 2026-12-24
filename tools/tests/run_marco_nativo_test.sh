#!/usr/bin/env bash
# FH1_GENERATED: another checkout's generated/ (a worktree has none).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
GEN="${FH1_GENERATED:-$ROOT/generated}/default"
OUT="$ROOT/out/marco_nativo_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/marco_nativo.inc" \
    sub_824E3B38 sub_82F2DDC8 sub_82F2DEC8 sub_82F2FE00 sub_82F23088 sub_82F231E0 sub_82F24848 \
    sub_823F4FE8 sub_823F4B30 sub_823F4AE8 sub_823F4B20 sub_823F5040 \
    sub_82442528 sub_82D14DD8 sub_8246A598
# On the console simde's fmsub multiplies, rounds and subtracts; on this host it is fused.
sed -i -e "1i void PinyonShiftThrottleRenderJobs(PPCRegister& r1);" \
    -e "1i #define simde_mm_fmsub_ps(a, b, c) simde_mm_sub_ps(simde_mm_mul_ps(a, b), c)" "$OUT/marco_nativo.inc"
g++ -std=gnu++23 -O2 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY -DSIMDE_ENABLE_NATIVE_ALIASES \
    -I"$GEN" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$GEN/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/marco_nativo_test.cpp" -x c++ "$OUT/marco_nativo.inc" -o "$OUT/marco_nativo_test"
"$OUT/marco_nativo_test"
