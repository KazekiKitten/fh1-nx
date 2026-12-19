#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
g++ -O3 -std=c++20 -Wall -Wextra -Werror \
  "$ROOT/tools/tests/wave2b_test.cpp" \
  -o "$TMP/wave2b_test"
"$TMP/wave2b_test"
