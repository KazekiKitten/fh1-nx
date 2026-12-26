#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/weather_sound_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_weather_sound_test"
mkdir -p "$salida"
g++ -std=c++20 -O2 -Wall -Wextra -I "$raiz/app/src" "$raiz/tools/tests/weather_sound_test.cpp" -o "$salida/test"
"$salida/test" "$@"
