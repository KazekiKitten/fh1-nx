#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/huella_test.cpp on the host (the texture checksums, in the console's ARM branch).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_huella_test"
mkdir -p "$salida"
g++ -std=c++23 -O2 -Wall -Wextra -Werror -D__ARM_FEATURE_CRC32=1 -isystem "$raiz/tools/tests/arm_crc" -I "$raiz/src" -isystem "$raiz/../sdk-fh1nx/include" -isystem "$raiz/../sdk-fh1nx/thirdparty/xxHash" "$raiz/tools/tests/huella_test.cpp" -o "$salida/test"
"$salida/test"
