#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/frescura_test.cpp on the host (HUD/UI texture freshness rule and cache reuse orders).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_frescura_test"
mkdir -p "$salida"
gcc -O2 -c "$raiz/../sdk-fh1nx/thirdparty/xxHash/xxhash.c" -o "$salida/xxhash.o"
g++ -std=c++23 -O2 -Wall -Wextra -Werror -I "$raiz/src" -isystem "$raiz/../sdk-fh1nx/include" -isystem "$raiz/../sdk-fh1nx/thirdparty/xxHash" "$raiz/tools/tests/frescura_test.cpp" "$salida/xxhash.o" -o "$salida/test"
"$salida/test"
