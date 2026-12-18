#!/usr/bin/env bash
# FH1-nx: the steps after a codegen run (docs/building.md, step 2). Idempotent.
#
# Base (porting guide 9.1):
#   - guest loads and stores without volatile (pch_no_volatile.py; masseffect-nx measured +15-20 % FPS), restored with
#     the CMake option FH1_GUEST_VOLATILE=ON;
#   - a compiler barrier at the loop headers that need one (loop_barriers.py), REQUIRED with the first: without it GCC
#     turns a guest loop that polls memory into a branch to itself (find_self_loops.py checks an ELF). Since
#     2026-11-04 it clobbers the guest window only (renut-nx; -DREX_LOOP_BARRIER_FULL for the old form).
#
# renut-nx's post-codegen steps (docs/codegen-enhancements.md there; 2026-11-04), in its order. Each one has a compile
# switch in app/CMakeLists.txt (FH1_GEN_*). The image dumps come from the generator run with
# REXGLUE_DUMP_IMAGE=out/images/default_image.bin (docs/building.md).
#
#   tools/codegen_post.sh [--gen <generated folder>] [--images <folder>]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
G="$ROOT/generated"
IMG="$ROOT/out/images"
while [ $# -gt 0 ]; do
  case "$1" in
    --gen) G="$2"; shift 2 ;;
    --images) IMG="$2"; shift 2 ;;
    *) echo "usage: $0 [--gen DIR] [--images DIR]" >&2; exit 2 ;;
  esac
done
T="$ROOT/tools"
PY="python3"
XEX="$ROOT/../game_root"
SOURCES=("$ROOT/app" "$ROOT/src" "$ROOT/../sdk-fh1nx/src" "$ROOT/../sdk-fh1nx/include")
declare -A IMAGE=([default]="$IMG/default_image.bin" [speech]="$IMG/default_image.SpeechFacade_default.bin"
                  [xmedia]="$IMG/default_image.XMediaFacade_default.bin")
declare -A MODULE=([default]="default.xex" [speech]="SpeechFacade_default.xex" [xmedia]="XMediaFacade_default.xex")
for d in default speech xmedia; do
  [ -f "${IMAGE[$d]}" ] || { echo "codegen_post: ${IMAGE[$d]} missing (run the generator with REXGLUE_DUMP_IMAGE)" >&2; exit 1; }
done

$PY "$T/pch_no_volatile.py" "$G/default/pinyon_shift_pch.h" "$G/speech/pinyon_shift_pch.h" "$G/xmedia/pinyon_shift_pch.h"
$PY "$T/loop_barriers.py" "$G/default" "$G/speech" "$G/xmedia"
$PY "$T/pch_cold_traps.py" "$G/default/pinyon_shift_pch.h" "$G/speech/pinyon_shift_pch.h" "$G/xmedia/pinyon_shift_pch.h"
# Before every step that looks for calls: they only see `f(ctx, base);` (see the script).
$PY "$T/tail_calls_plain.py" "$G/default" "$G/speech" "$G/xmedia"
for d in default speech xmedia; do
  echo "== $d"
  $PY "$T/flush_mode_flow.py" --gen "$G/$d" --image "${IMAGE[$d]}" --sources "${SOURCES[@]}" \
      --tomls "$ROOT/config/rexglue" "$ROOT/app"
  $PY "$T/vec_byteswap.py" --gen "$G/$d"
  $PY "$T/pch_neon_shuffles.py" "$G/$d/pinyon_shift_pch.h"
  $PY "$T/ro_constants.py" --gen "$G/$d" --image "${IMAGE[$d]}" --xex "$XEX/${MODULE[$d]}"
  $PY "$T/float_loads.py" --gen "$G/$d"
  $PY "$T/loop_locals.py" --gen "$G/$d"
  $PY "$T/leaf_locals.py" --gen "$G/$d"
  $PY "$T/fp_sign_ops.py" --gen "$G/$d"
  $PY "$T/leaf_dead_stores.py" --gen "$G/$d" --image "${IMAGE[$d]}"
  $PY "$T/single_floats.py" --gen "$G/$d"
  $PY "$T/vperm_one_source.py" --gen "$G/$d"
  $PY "$T/inline_memcalls.py" --gen "$G/$d"
  $PY "$T/vec_unaligned_stores.py" --gen "$G/$d"
  $PY "$T/vec_lane_index.py" --gen "$G/$d"
  $PY "$T/vec_cvt_fixed.py" --gen "$G/$d"
  $PY "$T/vec_prefetch_line.py" --gen "$G/$d"
  $PY "$T/vec_lvlx_splat.py" --gen "$G/$d"
  $PY "$T/vec_shift_whole.py" --gen "$G/$d"
  $PY "$T/ro_constants_cfg.py" --gen "$G/$d" --image "${IMAGE[$d]}" --xex "$XEX/${MODULE[$d]}"
  $PY "$T/dead_ctx_defs.py" --gen "$G/$d" --image "${IMAGE[$d]}"
  $PY "$T/flush_hoist.py" --gen "$G/$d"
  $PY "$T/vupkd3d_neon.py" --gen "$G/$d"
  $PY "$T/vmx_float_macros.py" --gen "$G/$d"
  $PY "$T/fma_single.py" --gen "$G/$d"
  # Re-run single_floats (M-24 REX_FMADDS_KNOWN) and float_loads --doubles (#231 lfd in NEON) after fma_single + ro_constants_cfg.
  $PY "$T/single_floats.py" --gen "$G/$d"
  $PY "$T/float_loads.py" --gen "$G/$d" --doubles
  $PY "$T/vsel_neon.py" --gen "$G/$d"
done
# Route direct calls after tail_calls_plain so strong native hooks are always called and unhooked tail calls inline.
$PY "$T/direct_calls.py" --redo --gen "$G/default"
# Selective r1 local mirror on AArch64-verified winning hot functions (zero extra stores, zero PGO mismatch).
if [ -f "$ROOT/config/rexglue/r1_local_choice.json" ]; then
  $PY "$T/r1_local.py" --gen "$G/default" --restore
  $PY "$T/r1_preserve.py" --gen "$G/default" --out "$ROOT/out/r1_proofs/strict"
  $PY "$T/r1_preserve.py" --gen "$G/default" --out "$ROOT/out/r1_proofs/assumed" --indirect-preserve
  $PY "$T/r1_local.py" --gen "$G/default" \
      --proof-strict "$ROOT/out/r1_proofs/strict/r1_preserve.json" \
      --proof-assumed "$ROOT/out/r1_proofs/assumed/r1_preserve.json" \
      --only-file "$ROOT/config/rexglue/r1_local_choice.json"
fi
# Memory predictor (renut-ultimate Port 756): inject REX_PF_* look-aheads from app/src/cpu/hot/prefetch_ahead.txt.
if [ -f "$ROOT/app/src/cpu/hot/prefetch_ahead.txt" ]; then
  $PY "$T/prefetch_ahead.py" --gen "$G/default" --restore
  $PY "$T/prefetch_ahead.py" --gen "$G/default"
fi
$PY "$T/miss_census.py" --gen "$G/default"
# Last: loops the steps above made call-free (an inline memcpy) get the barrier they now need.
$PY "$T/loop_barriers.py" "$G/default" "$G/speech" "$G/xmedia"
