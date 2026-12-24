#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/host_config_fh1nx_test.cpp on the host (no SDK needed), against the player's
# template and a copy of the staged fh1nx.toml (never the staged file itself).
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_host_config_test"
mkdir -p "$salida"
g++ -std=c++20 -O1 -Wall -I "$raiz/app/pinyon/src" -I "$raiz/app/src" \
    "$raiz/tools/tests/host_config_fh1nx_test.cpp" "$raiz/app/pinyon/src/config/host_config.cpp" \
    "$raiz/app/pinyon/src/platform/host_platform.cpp" \
    -o "$salida/test"
archivos=("$raiz/app/fh1_switch.toml")
if [ -f "$raiz/.local/sd/switch/fh1-nx/fh1nx.toml" ]; then
  cp "$raiz/.local/sd/switch/fh1-nx/fh1nx.toml" "$salida/fh1nx.toml"
  archivos+=("$salida/fh1nx.toml")
fi
FH1NX_TEST_DIR="$salida" "$salida/test" "${archivos[@]}"
# The Switch 2's menu rows against its own template.
g++ -std=c++20 -O1 -Wall -D__SWITCH2__ -I "$raiz/app/pinyon/src" -I "$raiz/app/src" \
    "$raiz/tools/tests/host_config_fh1nx_test.cpp" "$raiz/app/pinyon/src/config/host_config.cpp" \
    "$raiz/app/pinyon/src/platform/host_platform.cpp" \
    -o "$salida/test_sw2"
FH1NX_TEST_DIR="$salida" "$salida/test_sw2" "$raiz/app/fh1_switch2.toml"
