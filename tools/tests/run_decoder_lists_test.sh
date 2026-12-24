#!/usr/bin/env bash
# decoder_lists_test (see the .cpp) on a real frame dump:
#   SDK_DIR=<sdk> tools/tests/run_decoder_lists_test.sh FRAME.fh1frame [frames [DIGESTS]]
# Builds the GPU pipeline bench first (JOBS=2 for two compiles at once).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
export SDK_DIR="$(realpath "${SDK_DIR:-$ROOT/../sdk-fh1nx}")"  # one spelling: it names the object files
BENCH="$ROOT/tools/bench/gpu_pipeline_bench"
OUT="$ROOT/out/bench/gpu_pipeline_bench"
BUILD_ONLY=1 "$BENCH/run_bench.sh" >&2
# The bench's own flags.
BENCH_DIR="$BENCH" FH1_ROOT="$ROOT" PINYON_DIR="$ROOT/app/pinyon" APP_SRC="$ROOT/app/src"
REPLAY_SRC="$ROOT/tools/switch/replay/source" RENDERER_DIR="$ROOT/src/renderer"
source <(sed -n '/^COMMON_FLAGS=(/,/^)/p' "$BENCH/run_bench.sh")
g++ "${COMMON_FLAGS[@]}" -fno-access-control -c "$ROOT/tools/tests/decoder_lists_test.cpp" -o "$OUT/decoder_lists_test.o"
mapfile -t objects < <(find "$OUT/obj" -name '*.o' ! -name '*gpu_pipeline_bench_main.o')
g++ -pthread "$OUT/decoder_lists_test.o" "${objects[@]}" -lzstd -o "$OUT/decoder_lists_test"
"$OUT/decoder_lists_test" "$@"
