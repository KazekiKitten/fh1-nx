#!/usr/bin/env bash
# REXSDK_DIR: the SDK source tree. Its generated headers come from the console build (REXSDK_GEN).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDK="${REXSDK_DIR:-$ROOT/../sdk-fh1nx}"
GEN="${REXSDK_GEN:-$ROOT/out/nx-wave3/rexglue-sdk/include}"
TP="${REXSDK_THIRDPARTY:-$SDK/thirdparty}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
g++ -O1 -g -std=c++23 -fsanitize=address -fno-access-control -DNDEBUG -DSPDLOG_FMT_EXTERNAL -DFMT_HEADER_ONLY \
  -I"$SDK/include" -I"$SDK/src/graphics" -I"$GEN" -I"$TP/fmt/include" -I"$TP/spdlog/include" -I"$TP/simde" \
  -I"$TP/xxHash" -I"$TP/tomlplusplus/include" -I"$TP/renderdoc" \
  "$ROOT/tools/tests/d3d_list_next_test.cpp" -o "$TMP/d3d_list_next_test"
"$TMP/d3d_list_next_test"
