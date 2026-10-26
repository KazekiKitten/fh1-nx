#!/usr/bin/env python3
"""Pack the DKSH of the pixel shaders an FH1 frame dump loads, for the GPU budget probe NRO (tools/switch/probe).

For every pixel program the frame loads (IM_LOAD and IM_LOAD_IMMEDIATE), finds its container in the translator's input
by microcode, takes the DKSH tools/deko3d_shaders.py compiled for it (ps_<XXH3 of the container>.dksh) and the kind of
texture bound at each sampler slot (from the GLSL's `layout(binding = N) uniform samplerXX`), and writes one file:

  "FH1P0001", u32 count, count x {u64 hash, u32 dksh offset, u32 dksh size, u32 2D mask, u32 cube mask, u32 3D mask,
  u32 loads in the frame}, then the DKSH, each at a 256-byte boundary.

The output is game data (the shaders are translated from the game): keep it out of the repository.

  python3 tools/fh1_probe_pack.py .local/dumps/opening-5700.fh1frame --containers .local/shaders/containers \
      --compiled .local/shaders/deko3d/out --out .local/probe/fh1probe.bin
"""

from __future__ import annotations

import argparse
import collections
import importlib.util
import re
import struct
from pathlib import Path

import xxhash

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("fh1_frame_stats", HERE / "fh1_frame_stats.py")
stats = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stats)

SAMPLER_RE = re.compile(r"layout\(binding = (\d+)\) uniform sampler(2D|Cube|3D)\b")


def containers_by_microcode(root: Path) -> dict[bytes, int]:
    """Pixel microcode -> XenosRecomp's shader hash (XXH3-64 of the whole container)."""
    found = {}
    for path in root.iterdir():
        data = path.read_bytes()
        offset = 0
        while offset + stats.CONTAINER.size < len(data):
            flags, vsize, psize, _, _, _, shader_offset, f1c, f20 = stats.CONTAINER.unpack_from(data, offset)
            size = vsize + psize
            if (flags & 0xFFFFFF00) == 0x102A1100 and size <= len(data) - offset and f1c == 0 and f20 == 0:
                if not flags & 1 and shader_offset + stats.SHADER.size <= vsize:
                    poff, csize = stats.SHADER.unpack_from(data, offset + shader_offset)[:2]
                    if csize and poff + csize <= psize:
                        code = data[offset + vsize + poff:offset + vsize + poff + csize]
                        found.setdefault(code, xxhash.xxh3_64_intdigest(data[offset:offset + size]))
                offset += max(size, 4)
            else:
                offset += 4
    return found


def pixel_loads(dump: stats.Dump) -> collections.Counter:
    loads = collections.Counter()
    packets, i = dump.packets, 0
    while i < len(packets):
        h = packets[i]
        kind = h >> 30
        if kind == 0:
            i += 2 + ((h >> 16) & 0x3FFF)
            continue
        if kind == 1:
            i += 3
            continue
        if kind == 2:
            i += 1
            continue
        count = ((h >> 16) & 0x3FFF) + 1
        op, body = (h >> 8) & 0x7F, packets[i + 1:i + 1 + count]
        if op == 0x27 and body[0] & 1:
            code = dump.read(body[0] & ~3, (body[1] & 0xFFFF) * 4)
            if code:
                loads[code] += 1
        elif op == 0x2B and body[0] & 1:
            n = body[1] & 0xFFFF
            loads[struct.pack(f">{n}I", *body[2:2 + n])] += 1
        i += 1 + count
    return loads


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dump", type=Path)
    ap.add_argument("--containers", type=Path, required=True)
    ap.add_argument("--compiled", type=Path, required=True, help="tools/deko3d_shaders.py --out directory")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args()

    dump = stats.Dump(a.dump)
    library = containers_by_microcode(a.containers)
    entries, blob, missing = [], bytearray(), 0
    for code, uses in sorted(pixel_loads(dump).items(), key=lambda kv: -kv[1]):
        shader_hash = library.get(code)
        dksh = glsl = None
        if shader_hash is not None:
            stem = f"ps_{shader_hash:016X}"
            dksh = a.compiled / "dksh" / f"{stem}.dksh"
            glsl = a.compiled / "glsl" / f"{stem}.glsl"
        if dksh is None or not dksh.is_file() or not glsl.is_file():
            missing += 1
            continue
        masks = {"2D": 0, "Cube": 0, "3D": 0}
        for binding, kind in SAMPLER_RE.findall(glsl.read_text()):
            masks[kind] |= 1 << int(binding)
        data = dksh.read_bytes()
        blob += b"\0" * (-len(blob) % 256)
        entries.append((shader_hash, len(blob), len(data), masks["2D"], masks["Cube"], masks["3D"], uses))
        blob += data

    header = struct.pack("<8sI", b"FH1P0001", len(entries))
    table = b"".join(struct.pack("<QIIIIII", *e) for e in entries)
    base = len(header) + len(table)
    base += -base % 256
    table = b"".join(struct.pack("<QIIIIII", e[0], e[1] + base, *e[2:]) for e in entries)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(header + table + b"\0" * (base - len(header) - len(table)) + bytes(blob))
    print(f"{len(entries)} pixel shaders packed ({len(blob) >> 10} KB of DKSH), {missing} without a DKSH -> {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
