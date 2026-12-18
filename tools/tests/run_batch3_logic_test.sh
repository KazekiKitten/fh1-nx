#!/usr/bin/env bash
set -euo pipefail
dir="$(cd "$(dirname "$0")" && pwd)"
bin="/tmp/fh1_batch3_logic_test"
g++ -std=c++20 -O2 -Wall -Wextra -Werror "$dir/batch3_logic_test.cpp" -o "$bin"
"$bin"
rm -f "$bin"
