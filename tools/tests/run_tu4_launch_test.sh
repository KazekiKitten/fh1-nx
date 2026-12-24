#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/tu4_launch_test.cpp on the host. Needs libzstd and the SDK's sha256.
#   FH1_TU4_FILES=DIR   also tests the whole choice with a real update's four files (never part of the repository)
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
sdk="${REXSDK_DIR:-$HOME/Port/sdk-fh1nx}"
bin="$(mktemp "${TMPDIR:-/tmp}/fh1_tu4_launch_test.XXXXXX")"
trap 'rm -f "$bin"' EXIT
g++ -std=c++20 -O2 -fsanitize=address,undefined -Wall -Wextra -Werror -I "$sdk" -I "$sdk/thirdparty/crypto" \
    "$raiz/tools/tests/tu4_launch_test.cpp" -x c++ "$sdk/thirdparty/crypto/sha256.cpp" -lzstd -o "$bin"
"$bin"
