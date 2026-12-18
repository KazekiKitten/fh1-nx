#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${TMPDIR:-/tmp}/fh1nx_live_phase1_test"
g++ -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter \
  -I"${ROOT}/app/src/live" \
  "${ROOT}/tools/tests/live_phase1_test.cpp" \
  "${ROOT}/app/src/live/platform_socket.cpp" \
  "${ROOT}/app/src/live/switch_keyboard.cpp" \
  -o "${OUT}"
"${OUT}"
