#!/usr/bin/env bash
# Profile-guided optimisation, step 2 of 3 (sa2-nx's tools/win/pgo_merge.ps1 for Linux). Step 1 is the instrumented
# NRO (out/nx-pgo-gen, -DFH1_PGO=generate) played on the console: it writes pgo/fh1_pgo_<N>.stream next to the NRO,
# one per session (app/src/fh1_pgo.cpp). Copy that pgo folder to the PC and run this: every session's counts are added
# into the .gcda files of the profile folder (gcov-tool merge-stream), then their summary is filled in
# (tools/pgo_summary.py: the stream API writes it as zero). Step 3: the build with -DFH1_PGO=use (out/nx-lto).
#
#   tools/pgo_merge.sh <folder with the .stream files>
#
# The streams name the files they fill: the profile folder of the PC that built the instrumented NRO (FH1_PGO_DIR,
# pgo/ at the root of the repository), one .gcda per object, named by the object's path in the build folder with #
# for each /. merge-stream ADDS to .gcda files already there, so this stops if the folder has some (move them aside).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
STREAMS="${1:?usage: tools/pgo_merge.sh <folder with fh1_pgo_*.stream>}"
OUT="$ROOT/pgo"
TOOL=/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcov-tool
[ -x "$TOOL" ] || { echo "gcov-tool not found: $TOOL" >&2; exit 1; }
shopt -s nullglob
files=("$STREAMS"/fh1_pgo_*.stream)
[ ${#files[@]} -gt 0 ] || { echo "no fh1_pgo_*.stream in $STREAMS" >&2; exit 1; }
mkdir -p "$OUT"
existing=("$OUT"/*.gcda)
[ ${#existing[@]} -eq 0 ] || { echo "$OUT already has .gcda files: move them aside first" >&2; exit 1; }
for f in "${files[@]}"; do
  echo "merging $(basename "$f") ($(( $(stat -c %s "$f") / 1048576 )) MB)"
  "$TOOL" merge-stream "$f"
done
merged=("$OUT"/*.gcda)
[ ${#merged[@]} -gt 0 ] || { echo "no .gcda in $OUT after merging: the streams name another folder" >&2; exit 1; }
python3 "$ROOT/tools/pgo_summary.py" "$OUT" "${#files[@]}"
echo "${#files[@]} session(s) merged into ${#merged[@]} file(s) in $OUT"
