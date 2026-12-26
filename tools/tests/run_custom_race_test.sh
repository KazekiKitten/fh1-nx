#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/custom_race_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_custom_race_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$raiz/app/src" "$raiz/tools/tests/custom_race_test.cpp" -o "$salida/test"
"$salida/test"
