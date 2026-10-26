#!/usr/bin/env bash
# FH1-nx: the steps after a codegen run (docs/building.md, step 2), porting guide 9.1:
#   - guest loads and stores without volatile (pch_no_volatile.py; masseffect-nx measured +15-20 % FPS), restored with
#     the CMake option FH1_GUEST_VOLATILE=ON;
#   - a compiler barrier at the loop headers that need one (loop_barriers.py), REQUIRED with the first: without it GCC
#     turns a guest loop that polls memory into a branch to itself (find_self_loops.py checks an ELF).
# Idempotent.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
G="$ROOT/generated"
python3 "$ROOT/tools/pch_no_volatile.py" "$G/default/pinyon_shift_pch.h" "$G/speech/pinyon_shift_pch.h" \
    "$G/xmedia/pinyon_shift_pch.h"
python3 "$ROOT/tools/loop_barriers.py" "$G/default" "$G/speech" "$G/xmedia"
