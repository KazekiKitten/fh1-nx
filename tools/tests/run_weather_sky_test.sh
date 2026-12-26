#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/weather_sky_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_weather_sky_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -Wextra -I "$raiz/src/renderer" -I "$raiz/app/src" "$raiz/tools/tests/weather_sky_test.cpp" -o "$salida/test"
"$salida/test"
