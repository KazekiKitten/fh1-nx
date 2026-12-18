#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
OUT="/tmp/fh1_live_phase2_readback_test"

g++ -std=c++23 -O2 -Wall -Wextra -Werror \
  "${SCRIPT_DIR}/live_phase2_readback_test.cpp" \
  "${ROOT}/app/src/live/readback_wait.cpp" \
  -o "${OUT}"

"${OUT}"
