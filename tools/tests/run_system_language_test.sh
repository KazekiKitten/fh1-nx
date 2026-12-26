#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/system_language_test.cpp on the host (the console's language as the game's).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_system_language_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/app/src" "$raiz/tools/tests/system_language_test.cpp" -o "$salida/test"
"$salida/test" "$raiz/app/pinyon/src/ui/settings_menu.cpp"
