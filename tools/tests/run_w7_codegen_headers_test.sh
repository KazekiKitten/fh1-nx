#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SDK_INC="$ROOT/../sdk-fh1nx/include"
SIMDE_INC="$ROOT/../sdk-fh1nx/thirdparty/simde"
if [ ! -d "$SIMDE_INC" ]; then
  SIMDE_INC="$(find "$ROOT/.." -maxdepth 4 -type d -name simde 2>/dev/null | head -n 1)"
fi
OUT="${TMPDIR:-/tmp}/w7_codegen_headers_test"

echo "== Host x86_64 build & run =="
g++ -std=c++20 -O2 -Wall -Wextra -Werror -fno-strict-aliasing -ffp-contract=off \
  -I"$SDK_INC" -I"$SIMDE_INC" \
  "$ROOT/tools/tests/w7_codegen_headers_test.cpp" -o "$OUT"
"$OUT"
rm -f "$OUT"

echo "== Switch AArch64 codegen check (devkitA64 -O3 -S) =="
A64_CPP="/opt/devkitpro/devkitA64/bin/aarch64-none-elf-g++"
if [ -x "$A64_CPP" ]; then
  ASM_SRC="${TMPDIR:-/tmp}/w7_a64_probe.cpp"
  ASM_OUT="${TMPDIR:-/tmp}/w7_a64_probe.s"
  cat > "$ASM_SRC" << 'EOF'
#include <rex/ppc/byte_loops.h>
#include <rex/ppc/interlocked.h>
#include <rex/ppc/vec_batch1.h>
#include <rex/ppc/vec_batch2.h>
#include <rex/ppc/vec_matrix.h>
#include <rex/ppc/vec_unaligned_loads.h>

simde__m128 probe_mat(simde__m128 b, simde__m128 r0, simde__m128 r1, simde__m128 r2, simde__m128 r3) {
  return rex::ppc::VecMatRow(b, r0, r1, r2, r3);
}
simde__m128 probe_dp_quad(simde__m128 a0, simde__m128 b0, simde__m128 a1, simde__m128 b1,
                          simde__m128 a2, simde__m128 b2, simde__m128 a3, simde__m128 b3) {
  return rex::ppc::DpQuad(rex::ppc::DpProd<0xFF>(a0, b0), rex::ppc::DpProd<0xFF>(a1, b1),
                          rex::ppc::DpProd<0xFF>(a2, b2), rex::ppc::DpProd<0xFF>(a3, b3));
}
simde__m128i probe_unaligned(const uint8_t* base, uint32_t ea) {
  return rex::ppc::LoadBlockUnaligned(base, ea);
}
simde__m128i probe_splat(const uint8_t* base, uint32_t ea) {
  return rex::ppc::LoadWordSplat(base, ea);
}
void probe_dcbz(void* p) {
  rex::ppc::Dcbz128(p);
}
uint32_t probe_il_add(uint32_t* p) {
  return rex::ppc::InterlockedAdd<true, false, true>(p, 1);
}
rex::ppc::InterlockedPair probe_il_sub_both(uint32_t* p) {
  return rex::ppc::InterlockedAddBoth<true, true, true>(p, 1);
}
uint32_t probe_il_set(uint32_t* p, uint32_t to) {
  return rex::ppc::InterlockedSet<true, true>(p, to);
}
uint32_t probe_strcmp(const uint8_t* base, uint32_t a, uint32_t b) {
  return rex::ppc::SkipEqualText(base, a, b);
}
EOF
  "$A64_CPP" -std=c++20 -O3 -Wall -Wextra -Werror -fno-strict-aliasing -ffp-contract=off \
    -march=armv8-a+crc+crypto -mtune=cortex-a57 -mabi=lp64 -ffunction-sections -fdata-sections \
    -I"$SDK_INC" -I"$SIMDE_INC" -S "$ASM_SRC" -o "$ASM_OUT"
  echo "  ldaxr: $(grep -c '\bldaxr\b' "$ASM_OUT")"
  echo "  stlxr: $(grep -c '\bstlxr\b' "$ASM_OUT")"
  echo "  dc zva: $(grep -c 'dc zva' "$ASM_OUT")"
  echo "  faddp: $(grep -c '\bfaddp\b' "$ASM_OUT")"
  echo "  ld1r/rev32: $(grep -cE '\b(ld1r|rev32)\b' "$ASM_OUT")"
  echo "  fmul (indexed/vec): $(grep -c '\bfmul\b' "$ASM_OUT")"
  echo "PASS: devkitA64 -O3 -S compiled with 0 warnings"
  rm -f "$ASM_SRC" "$ASM_OUT"
else
  echo "SKIP: devkitA64 not found at $A64_CPP"
fi
