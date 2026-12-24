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
#   tools/codegen_post.sh [--tu4] [--gen <generated folder>] [--images <folder>]
#
# --tu4: Title Update 4's trees (generated-v4, out/images-v4). Its import records are at other addresses, so the passes
# get its own program headers (tools/switch/tu4_header.cpp, written by setup_tu4_codegen.py), and the lists that name
# guest addresses are the _v4 ones (tools/switch/tu4_map.py translates them).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TU4=""
for a in "$@"; do if [ "$a" = --tu4 ]; then TU4=_v4; fi; done
G="$ROOT/generated${TU4:+-v4}"
IMG="$ROOT/out/images${TU4:+-v4}"
while [ $# -gt 0 ]; do
  case "$1" in
    --gen) G="$2"; shift 2 ;;
    --images) IMG="$2"; shift 2 ;;
    --tu4) shift ;;
    *) echo "usage: $0 [--tu4] [--gen DIR] [--images DIR]" >&2; exit 2 ;;
  esac
done
T="$ROOT/tools"
# PYTHON, FH1_GAME_ROOT and REXSDK_DIR override the defaults (tools/switch2/build.py sets them).
PY="${PYTHON:-python3}"
XEX="${FH1_GAME_ROOT:-$ROOT/../game_root}"
if [ -n "$TU4" ]; then XEX="$ROOT/.local/game/v4-codegen/patched"; fi
R1_CHOICE="$ROOT/config/rexglue/r1_local_choice$TU4.json"
PREFETCH="$ROOT/app/src/cpu/hot/prefetch_ahead$TU4.txt"
export FH1_LOCALS_OPTOUT="$ROOT/config/rexglue/locals_optout$TU4.txt"
SDK="${REXSDK_DIR:-$ROOT/../sdk-fh1nx}"
SOURCES=("$ROOT/app" "$ROOT/src" "$SDK/src" "$SDK/include")
declare -A IMAGE=([default]="$IMG/default_image.bin" [speech]="$IMG/default_image.SpeechFacade_default.bin"
                  [xmedia]="$IMG/default_image.XMediaFacade_default.bin")
declare -A MODULE=([default]="default.xex" [speech]="SpeechFacade_default.xex" [xmedia]="XMediaFacade_default.xex")
for d in default speech xmedia; do
  [ -f "${IMAGE[$d]}" ] || { echo "codegen_post: ${IMAGE[$d]} missing (run the generator with REXGLUE_DUMP_IMAGE)" >&2; exit 1; }
  [ -z "$TU4" ] || [ -f "$XEX/${MODULE[$d]}" ] || { echo "codegen_post: $XEX/${MODULE[$d]} missing (run tools/switch/setup_tu4_codegen.py)" >&2; exit 1; }
done

# build_title_v4.sh asks for this mark: a run that stopped half way leaves none.
rm -f "$G/codegen_post.done"

# The last rewrite comes out first: every other step reads and writes the form before it.
for d in default speech xmedia; do "$PY" "$T/dform.py" --gen "$G/$d" --restore; done
# Restore the late passes before any analysis pass runs (idempotent re-runs). inline_leaves first of all: the analyses do
# not see REX_INL(sub_X) as a call, so on a second run dead_ctx_defs dropped the arguments of 10,486 calls (the
# 2026-12-21 boot crash).
"$PY" "$T/inline_leaves.py" --gen "$G/default" --restore
for d in default speech xmedia; do
  "$PY" "$T/late_forms.py" --gen "$G/$d" --restore
  "$PY" "$T/interlocked.py" --gen "$G/$d" --restore
  "$PY" "$T/byte_loops.py" --gen "$G/$d" --restore
  "$PY" "$T/r1_full_writes.py" --gen "$G/$d" --restore
  "$PY" "$T/guest_fences.py" --gen "$G/$d" --undo
  "$PY" "$T/vec_unaligned_loads.py" --gen "$G/$d" --restore
  "$PY" "$T/vec_dcbz_zva.py" --gen "$G/$d" --restore
  "$PY" "$T/single_stores.py" --gen "$G/$d" --restore
  "$PY" "$T/double_stores.py" --gen "$G/$d" --restore
done
"$PY" "$T/pch_no_volatile.py" "$G/default/pinyon_shift_pch.h" "$G/speech/pinyon_shift_pch.h" "$G/xmedia/pinyon_shift_pch.h"
"$PY" "$T/loop_barriers.py" "$G/default" "$G/speech" "$G/xmedia"
"$PY" "$T/pch_cold_traps.py" "$G/default/pinyon_shift_pch.h" "$G/speech/pinyon_shift_pch.h" "$G/xmedia/pinyon_shift_pch.h"
# Before every step that looks for calls: they only see `f(ctx, base);` (see the script).
"$PY" "$T/tail_calls_plain.py" "$G/default" "$G/speech" "$G/xmedia"
for d in default speech xmedia; do
  echo "== $d"
  "$PY" "$T/flush_mode_flow.py" --gen "$G/$d" --image "${IMAGE[$d]}" --sources "${SOURCES[@]}" \
      --tomls "$ROOT/config/rexglue" "$ROOT/app"
  "$PY" "$T/vec_byteswap.py" --gen "$G/$d"
  "$PY" "$T/pch_neon_shuffles.py" "$G/$d/pinyon_shift_pch.h"
  "$PY" "$T/ro_constants.py" --gen "$G/$d" --image "${IMAGE[$d]}" --xex "$XEX/${MODULE[$d]}"
  "$PY" "$T/float_loads.py" --gen "$G/$d"
  "$PY" "$T/loop_locals.py" --gen "$G/$d"
  "$PY" "$T/leaf_locals.py" --gen "$G/$d"
  "$PY" "$T/fp_sign_ops.py" --gen "$G/$d"
  "$PY" "$T/leaf_dead_stores.py" --gen "$G/$d" --image "${IMAGE[$d]}"
  "$PY" "$T/single_floats.py" --gen "$G/$d"
  "$PY" "$T/vperm_one_source.py" --gen "$G/$d"
  "$PY" "$T/inline_memcalls.py" --gen "$G/$d"
  "$PY" "$T/vec_unaligned_stores.py" --gen "$G/$d"
  "$PY" "$T/vec_lane_index.py" --gen "$G/$d"
  "$PY" "$T/vec_cvt_fixed.py" --gen "$G/$d"
  "$PY" "$T/vec_prefetch_line.py" --gen "$G/$d"
  "$PY" "$T/vec_lvlx_splat.py" --gen "$G/$d"
  "$PY" "$T/vec_shift_whole.py" --gen "$G/$d"
  "$PY" "$T/ro_constants_cfg.py" --gen "$G/$d" --image "${IMAGE[$d]}" --xex "$XEX/${MODULE[$d]}"
  "$PY" "$T/dead_ctx_defs.py" --gen "$G/$d" --image "${IMAGE[$d]}" --abi-indirect
  "$PY" "$T/flush_hoist.py" --gen "$G/$d"
  "$PY" "$T/vupkd3d_neon.py" --gen "$G/$d"
  "$PY" "$T/vmx_float_macros.py" --gen "$G/$d"
  "$PY" "$T/fma_single.py" --gen "$G/$d"
  # Re-run single_floats (M-24 REX_FMADDS_KNOWN) and float_loads --any-mode --doubles (#231 lfd in NEON) after fma_single + ro_constants_cfg.
  "$PY" "$T/single_floats.py" --gen "$G/$d"
  "$PY" "$T/float_loads.py" --gen "$G/$d" --any-mode --doubles
  "$PY" "$T/vsel_neon.py" --gen "$G/$d"
  # Wave 7-2 exact vector/store/fence passes (safe across default, speech, xmedia).
  "$PY" "$T/double_stores.py" --gen "$G/$d"
  "$PY" "$T/single_stores.py" --gen "$G/$d"
  "$PY" "$T/vec_dcbz_zva.py" --gen "$G/$d"
  "$PY" "$T/vec_unaligned_loads.py" --gen "$G/$d"
  "$PY" "$T/guest_fences.py" --gen "$G/$d"
done
# Indirect call tagging (+ optional promotion list from Switch PGO census).
PROMOTE_ARGS=()
if [ -z "$TU4" ] && [ -f "$ROOT/app/indirect_promotions.txt" ]; then
  PROMOTE_ARGS=(--promote "$ROOT/app/indirect_promotions.txt")
fi
# Restore inline leaves before direct_calls / r1_local / prefetch_ahead so their analyses see __imp__sub_* names.
"$PY" "$T/inline_leaves.py" --gen "$G/default" --restore
"$PY" "$T/indirect_calls.py" --gen "$G/default" "${PROMOTE_ARGS[@]}"
# Route direct calls after tail_calls_plain and indirect_calls so strong native hooks are always called and unhooked tail/promoted calls inline.
"$PY" "$T/direct_calls.py" --redo --gen "$G/default" ${TU4:+--toml "$ROOT/config/rexglue/analysis-v4/fh1-nx-codegen.toml"}
# Selective r1 local mirror on AArch64-verified winning hot functions (zero extra stores, zero PGO mismatch).
if [ -f "$R1_CHOICE" ]; then
  "$PY" "$T/r1_local.py" --gen "$G/default" --restore
  "$PY" "$T/r1_preserve.py" --gen "$G/default" --out "$ROOT/out/r1_proofs$TU4/strict"
  "$PY" "$T/r1_preserve.py" --gen "$G/default" --out "$ROOT/out/r1_proofs$TU4/assumed" --indirect-preserve
  "$PY" "$T/r1_local.py" --gen "$G/default" \
      --proof-strict "$ROOT/out/r1_proofs$TU4/strict/r1_preserve.json" \
      --proof-assumed "$ROOT/out/r1_proofs$TU4/assumed/r1_preserve.json" \
      --only-file "$R1_CHOICE"
fi
# Memory predictor (renut-ultimate Port 756): inject REX_PF_* look-aheads from app/src/cpu/hot/prefetch_ahead*.txt.
if [ -f "$PREFETCH" ]; then
  "$PY" "$T/prefetch_ahead.py" --gen "$G/default" --rules "$PREFETCH" --restore
  "$PY" "$T/prefetch_ahead.py" --gen "$G/default" --rules "$PREFETCH"
fi
"$PY" "$T/miss_census.py" --gen "$G/default"
# Inline tiny cross-file leaf functions after direct_calls / r1_local / prefetch_ahead, before final Wave 7-2 late passes + loop_barriers.
"$PY" "$T/inline_leaves.py" --gen "$G/default"
# Wave 7-2 late exact passes (after inline_leaves so inlined copies get them too; before final loop_barriers).
for d in default speech xmedia; do
  "$PY" "$T/r1_full_writes.py" --gen "$G/$d"
  "$PY" "$T/byte_loops.py" --gen "$G/$d"
  "$PY" "$T/interlocked.py" --gen "$G/$d"
  "$PY" "$T/late_forms.py" --gen "$G/$d"
done
# Last: loops the steps above made call-free (an inline memcpy) get the barrier they now need.
"$PY" "$T/loop_barriers.py" "$G/default" "$G/speech" "$G/xmedia"
# The very last rewrite: no other step knows its form.
for d in default speech xmedia; do "$PY" "$T/dform.py" --gen "$G/$d"; done
# A call whose argument was dropped as dead must not reach a build.
"$PY" "$T/check_inlined_args.py" "$G/default"
touch "$G/codegen_post.done"
