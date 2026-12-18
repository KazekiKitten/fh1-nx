#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/texturas_conv_test.cpp on the host.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_texturas_conv_test"
mkdir -p "$salida"
gcc -O2 -c "$raiz/../sdk-fh1nx/thirdparty/xxHash/xxhash.c" -o "$salida/xxhash.o"
g++ -std=c++23 -O2 -Wall -Wextra -I "$raiz/src/renderer" -I "$raiz/../sdk-fh1nx/include" -I "$raiz/../sdk-fh1nx/thirdparty/xxHash" "$raiz/tools/tests/texturas_conv_test.cpp" "$salida/xxhash.o" -o "$salida/test"
"$salida/test"
