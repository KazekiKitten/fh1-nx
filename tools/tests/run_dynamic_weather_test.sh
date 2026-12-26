#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/dynamic_weather_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_dynamic_weather_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -Werror -I "$raiz/src/renderer" -I "$raiz/app/src" "$raiz/tools/tests/dynamic_weather_test.cpp" -o "$salida/test"
"$salida/test"
