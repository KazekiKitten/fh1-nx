#!/usr/bin/env python3
"""The renderer's shader library: the FH1 containers the GLSL package has, for nfsmw-nx's shader identification.

    python3 tools/fh1_shader_library.py [--containers .local/shaders/containers] \
        [--glsl .local/shaders/deko3d2/out/glsl ...] [--out out/switch/shaders/fh1_shaders.nfsspv]

The ring only carries microcode. src/renderer/nfsmw_nativo_shaders.cpp finds each loaded program's container by its
microcode (vertex fetches masked), and the container gives the vertex elements, samplers and outputs the draw needs.
The container's hash, XXH3-64 of its virtual and physical parts, is also the GLSL package's key
(tools/deko3d_shader_package.py), since XenosRecomp hashes the same bytes.

Containers are found as XenosRecomp's scan finds them (main.cpp: flags 0x102A11xx, words 0x1C and 0x20 zero, a
match skips its size, anything else four bytes). Only the ones with GLSL are kept: one per hash.

Output, nfsmw-nx's NFSSPV layout (src/renderer/nfsmw_shader_library.cpp), version 2 (containers only), little endian:
  "NFSSPV\\0\\0", u32 2, u32 count, u64 XXH3-64 of the rest
  entries sorted by (hash, bytes): u32 container size, u32 0 (no SPIR-V), u64 hash, the container
The library is game data: the build tree and the SD card only.
"""

from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path

import xxhash

ROOT = Path(__file__).resolve().parent.parent
CONTAINER = struct.Struct(">9I")


def scan(data: bytes):
    i = 0
    while len(data) > CONTAINER.size and i < len(data) - CONTAINER.size - 1:
        flags, virtual_size, physical_size, _, _, _, _, f1c, f20 = CONTAINER.unpack_from(data, i)
        size = virtual_size + physical_size
        if (flags & 0xFFFFFF00) == 0x102A1100 and size <= len(data) - i and f1c == 0 and f20 == 0:
            yield data[i:i + size]
            i += size
        else:
            i += 4


def main() -> int:
    ap = argparse.ArgumentParser()
    # FH1-nx: the game's containers and Direct3D's own, wrapped (tools/fh1_wrap_d3d_shaders.py), and their GLSL.
    ap.add_argument("--containers", type=Path, nargs="+",
                    default=[ROOT / ".local" / "shaders" / "containers", ROOT / ".local" / "shaders" / "wrapped"])
    ap.add_argument("--glsl", type=Path, nargs="+",
                    default=[ROOT / ".local" / "shaders" / "deko3d2" / "out" / "glsl",
                             ROOT / ".local" / "shaders" / "wrapped_out" / "out" / "glsl"])
    ap.add_argument("--out", type=Path, default=ROOT / "out" / "switch" / "shaders" / "fh1_shaders.nfsspv")
    a = ap.parse_args()
    wanted = {int(m.group(2), 16): m.group(1) == "vs"
              for folder in a.glsl if folder.is_dir() for f in folder.iterdir()
              if (m := re.fullmatch(r"(vs|ps)_([0-9A-F]{16})\.glsl", f.name))}
    found: dict[int, bytes] = {}
    for path in sorted(p for folder in a.containers if folder.is_dir() for p in folder.iterdir()):
        for container in scan(path.read_bytes()):
            h = xxhash.xxh3_64_intdigest(container)
            if h in wanted and h not in found:
                if bool(container[3] & 1) != wanted[h]:
                    raise SystemExit(f"fh1_shader_library: {h:016X}: the container's stage is not the GLSL's")
                found[h] = container
    missing = sorted(set(wanted) - set(found))
    if missing:
        raise SystemExit(f"fh1_shader_library: {len(missing)} shaders of the package have no container, "
                         f"e.g. {missing[0]:016X}")
    body = bytearray()
    for h, container in sorted(found.items(), key=lambda e: (e[0], e[1])):
        body += struct.pack("<IIQ", len(container), 0, h) + container
    out = b"NFSSPV\0\0" + struct.pack("<IIQ", 2, len(found), xxhash.xxh3_64_intdigest(bytes(body))) + body
    a.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.out.with_suffix(a.out.suffix + ".tmp")
    tmp.write_bytes(out)
    tmp.replace(a.out)
    vertex = sum(wanted[h] for h in found)
    print(f"fh1_shader_library: {len(found)} containers ({vertex} vertex, {len(found) - vertex} pixel), "
          f"{len(out) >> 10} KB at {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
