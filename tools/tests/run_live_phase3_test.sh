#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
OUT="/tmp/fh1_live_phase3_test"

g++ -std=c++23 -O2 -Wall -Wextra -Werror \
  -I"${ROOT}/app/src/live" \
  "${SCRIPT_DIR}/live_phase3_test.cpp" \
  "${ROOT}/app/src/live/live_hud_state.cpp" \
  -pthread \
  -o "${OUT}"

"${OUT}"
