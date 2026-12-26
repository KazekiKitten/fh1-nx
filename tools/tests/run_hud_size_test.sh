#!/bin/sh
set -eu
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -Werror -I"$ROOT/app/pinyon/src" \
    "$ROOT/tools/tests/hud_size_test.cpp" -o "$TMP/hud_size_test"
"$TMP/hud_size_test"
