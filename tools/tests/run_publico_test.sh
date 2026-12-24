#!/usr/bin/env bash
# Host test of fh1_publico_nativo.h against the generated code; needs generated/default and the decoded base image.
#   tools/tests/run_publico_test.sh [cases]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
GEN="${GEN_DIR:-$ROOT/generated/default}"
IMAGE="${IMAGE:-$ROOT/out/images/default_image.bin}"
OUT="$ROOT/out/publico_test"
mkdir -p "$OUT"
python3 "$ROOT/tools/reverb_test/extract.py" "$GEN" "$OUT/publico.inc" \
    sub_82E08A00 sub_82DF77A0 sub_82DF5BB8 sub_823FEC10 sub_823F0E78 sub_82441048 \
    __savegprlr_15 __savefpr_24 __savevmx_124 __restgprlr_15 __restfpr_24 __restvmx_124
# What extract.py does not declare: the register save helpers and the app's crowd hooks.
{
  printf 'extern "C" REX_FUNC(%s);\n' __{save,rest}{gprlr_15,fpr_24,vmx_124}
  printf 'extern void PinyonShiftCrowdStep%s(PPCRegister&);\n' Begin Random Looping
  cat "$OUT/publico.inc"
} > "$OUT/publico_test.inc"
# The native reads these registers at the call before the loop: they have to live in ctx there, not in locals.
grep -q 'ctx.lr = 0x82E08BB0;' "$OUT/publico.inc"
for r in r1 r16 r25 r27 r29 f27 f28 v124; do grep -q "ctx\.$r\." "$OUT/publico.inc"; done
g++ -std=gnu++23 -O3 -march=native -ffp-contract=off -fno-strict-aliasing \
    -DREX_GUEST_VOLATILE=volatile -DFMT_HEADER_ONLY \
    -I"$GEN" -I"$ROOT/app/src" -I"$ROOT/src/renderer" -I"$ROOT/tools/reverb_test" \
    -I"$SDK/include" -I"$SDK/thirdparty/simde" -I"$SDK/thirdparty/fmt/include" -I"$SDK/thirdparty/spdlog/include" \
    -include "$GEN/pinyon_shift_pch.h" \
    "$ROOT/tools/tests/publico_test.cpp" -x c++ "$OUT/publico_test.inc" -o "$OUT/publico_test"
"$OUT/publico_test" "$IMAGE" "${1:-20000}"
