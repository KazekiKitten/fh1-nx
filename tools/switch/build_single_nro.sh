#!/bin/sh
# Builds the released fh1nx.nro: the base game, with the Title Update 4 program packed in its RomFS
# (docs/single-nro-tu4.md). Without generated-v4/ it is the base game alone.
#
#   tools/switch/build_single_nro.sh [--base DIR] [--tu4 DIR] [--out FILE] [--pack-only] [jobs]
#
#   --base DIR    a configured base build folder (default out/nx-title, configured by build_title.sh)
#   --tu4 DIR     a configured Title Update 4 build folder (default out/nx-title-v4, configured by build_title_v4.sh)
#   --out FILE    default out/single/fh1nx.nro
#   --pack-only   packs what the two folders hold, without building
#   jobs          default 6: GCC on the generated units takes 1-2 GB each
#
# The two programs are built one after the other. The NRO holds generated code: it is never committed.
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
base="" tu4="" out="$root/out/single/fh1nx.nro" pack_only="" jobs=6
while [ $# -gt 0 ]; do
    case "$1" in
        --base) base=$2; shift 2 ;;
        --tu4) tu4=$2; shift 2 ;;
        --out) out=$2; shift 2 ;;
        --pack-only) pack_only=1; shift ;;
        -*) echo "unknown option $1" >&2; exit 2 ;;
        *) jobs=$1; shift ;;
    esac
done
elf2nro=${ELF2NRO:-${DEVKITPRO:-/opt/devkitpro}/tools/bin/elf2nro}

if [ -z "$pack_only" ]; then
    if [ -n "$base" ]; then cmake --build "$base" -j "$jobs"; else "$root/tools/switch/build_title.sh" "$jobs"; fi
    if [ -n "$tu4" ]; then
        cmake --build "$tu4" -j "$jobs"
    elif [ -f "$root/generated-v4/default/sources.cmake" ]; then
        "$root/tools/switch/build_title_v4.sh" "$jobs"
    fi
fi
base=${base:-$root/out/nx-title}
mkdir -p "$(dirname "$out")"
if [ -z "$tu4" ] && [ ! -f "$root/generated-v4/default/sources.cmake" ]; then
    cp "$base/fh1nx.nro" "$out"
    echo "$out: the base game alone (no generated-v4/: tools/switch/setup_tu4_codegen.py makes it)"
    exit 0
fi
tu4=${tu4:-$root/out/nx-title-v4}

stage=$(mktemp -d "$(dirname "$out")/romfs.XXXXXX")
trap 'rm -rf "$stage"' EXIT
mkdir "$stage/tu4"
program="$tu4/fh1nx_v4.nro"
# app/src/fh1_tu4_launch_core.h reads these two files.
echo "$(stat -c %s "$program") $(sha256sum "$program" | cut -d' ' -f1)" > "$stage/tu4/manifest.txt"
zstd -q -19 -T0 "$program" -o "$stage/tu4/fh1nx.nro.zst"
if [ "$(zstd -q -dc "$stage/tu4/fh1nx.nro.zst" | sha256sum | cut -d' ' -f1)" != "$(cut -d' ' -f2 "$stage/tu4/manifest.txt")" ]; then
    echo "the packed Title Update 4 program does not unpack to $program" >&2
    exit 1
fi
"$elf2nro" "$base/fh1nx.stripped.elf" "$out.part" --nacp="$base/fh1nx.nacp" --icon="$root/app/icon.jpg" \
    --romfsdir="$stage" > /dev/null
# The program is the build's own: up to the size in the NRO header (at 0x18) the two files are the same.
if ! cmp -s -n "$(od -A n -t u4 -j 24 -N 4 "$base/fh1nx.nro" | tr -d ' ')" "$base/fh1nx.nro" "$out.part"; then
    echo "$out.part: not the program of $base/fh1nx.nro (rebuild it)" >&2
    exit 1
fi
mv "$out.part" "$out"
echo "$out: $(stat -c %s "$out") bytes, $(stat -c %s "$stage/tu4/fh1nx.nro.zst") of them Title Update 4"
echo "keep both ELFs for crash reports: $base/fh1nx and $tu4/fh1nx_v4"
