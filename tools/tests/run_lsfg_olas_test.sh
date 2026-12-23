#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/lsfg_olas_test.cpp on the host. Arguments: prepared cache folders to load
# (lsfg_prepare_host's <out>/Performance and <out>/Quality), optional.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_lsfg_olas_test"
mkdir -p "$salida"
L="$raiz/thirdparty/lsfg-deko3d"
g++ -std=c++20 -O1 -Wall -I "$raiz/src" -I "$L/include" "$raiz/tools/tests/lsfg_olas_test.cpp" "$L"/src/*.cpp -o "$salida/test"
"$salida/test" "$@"
