#!/usr/bin/env python3
"""Name the shaders of an FH1 frame dump's draws and show what each draw is given.

    python3 tools/fh1_frame_draws.py <dump>.fh1frame --containers .local/shaders/containers [--grep NAME] [--summary]

FH1's shader containers carry Direct3D constant tables: the name, register set and register of every constant and
sampler a shader reads (`PaintColor`, `shHemisphericalLightR`, `trackLightmapSampler`...). This tool reads them for
every container `tools/fh1_dump_containers.py` wrote, matches each pixel shader a dump loads to its container by
microcode (pixel shaders load unpatched), and walks the dump's draws with the register state at each one.

  --summary   the pixel shaders the frame draws with, by container, with draw counts
  --grep N    every draw whose pixel shader has a constant or sampler named N (substring): its container, its
              textures (sampler name, fetch constant: format, size, address, and whether the dump holds the bytes
              and whether they are all zero) and its float constants by name

Containers: the 2008 layout of XenosRecomp's shader.h (flags 0x102A11xx): constant table offset at +16, the shader
header at +24 placing the microcode in the physical part. The table (Direct3D's CTAB) starts 4 bytes in: constants
count at +12, their 20-byte entries at +16 (name offset, register set: 2 float4 / 3 sampler, register, count, type).
Standard library only.
"""

from __future__ import annotations

import argparse
import collections
import struct
from pathlib import Path

from fh1_frame_stats import Dump

REG_RB_MODECONTROL = 0x2208
REG_FETCH = 0x4800  # texture fetch constants: 6 dwords each
REG_CONST = 0x4000  # float constants: vertex 0-255, pixel 256-511, 4 dwords each

# Xenos texture formats (xenos.h TextureFormat), the common ones.
FORMATS = {2: "8", 3: "1_5_5_5", 4: "5_6_5", 6: "8_8_8_8", 7: "2_10_10_10", 10: "8_8", 18: "DXT1", 19: "DXT2_3",
           20: "DXT4_5", 25: "16_16", 26: "16_16_16_16", 31: "16_16_FLOAT", 32: "16_16_16_16_FLOAT", 36: "32_FLOAT",
           37: "32_32_FLOAT", 38: "32_32_32_32_FLOAT", 49: "DXN", 50: "8_8_8_8_AS_16_16_16_16", 51: "DXT1_AS_16_16_16_16",
           52: "DXT2_3_AS_16_16_16_16", 53: "DXT4_5_AS_16_16_16_16", 54: "2_10_10_10_AS_16_16_16_16", 58: "DXT3A",
           59: "DXT5A", 60: "CTX1"}


class Shader:
    def __init__(self, source: str, stage: str, code: bytes, constants: list[tuple[str, int, int, int]]):
        self.source = source
        self.stage = stage
        self.code = code
        self.constants = constants  # (name, register set, register, count)


def _cstr(data: bytes, offset: int) -> str:
    end = data.find(b"\0", offset)
    return data[offset:end if end >= 0 else offset + 64].decode("latin-1")


def read_containers(folder: Path) -> list[Shader]:
    out = []
    for path in sorted(folder.iterdir()):
        data = path.read_bytes()
        o = 0
        while o + 36 <= len(data):
            flags, virt, phys = struct.unpack_from(">3I", data, o)
            f1c, f20 = struct.unpack_from(">2I", data, o + 28)
            size = virt + phys
            if (flags & 0xFFFFFF00) != 0x102A1100 or size > len(data) - o or f1c or f20:
                o += 4
                continue
            c = data[o:o + size]
            table, header = struct.unpack_from(">I", c, 16)[0], struct.unpack_from(">I", c, 24)[0]
            code = b""
            if header + 8 <= virt:
                off, length = struct.unpack_from(">2I", c, header)
                if length and off + length <= phys:
                    code = c[virt + off:virt + off + length]
            constants = []
            if table and table + 32 <= virt:
                base = table + 4
                count, info = struct.unpack_from(">2I", c, base + 12)
                if count <= 1024 and base + info + count * 20 <= virt:
                    for i in range(count):
                        p = base + info + i * 20
                        name_off, = struct.unpack_from(">I", c, p)
                        regset, reg, n = struct.unpack_from(">3H", c, p + 4)
                        constants.append((_cstr(c, base + name_off), regset, reg, n))
            if code:
                out.append(Shader(path.name, "vertex" if flags & 1 else "pixel", code, constants))
            o += max(size, 4)
    return out


def texture(regs: list[int], slot: int) -> dict:
    w = regs[REG_FETCH + slot * 6:REG_FETCH + slot * 6 + 6]
    fmt = w[1] & 0x3F
    dim = (w[5] >> 9) & 3
    return {"type": w[0] & 3, "format": FORMATS.get(fmt, f"format {fmt}"), "address": (w[1] >> 12) << 12,
            "width": (w[2] & 0x1FFF) + 1, "height": ((w[2] >> 13) & 0x1FFF) + 1, "tiled": (w[0] >> 31) & 1,
            "dimension": ("1D", "2D", "3D", "cube")[dim], "words": w}


def as_float(word: int) -> float:
    return struct.unpack(">f", struct.pack(">I", word))[0]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dump", type=Path)
    ap.add_argument("--containers", type=Path, required=True)
    ap.add_argument("--grep", action="append", default=[])
    ap.add_argument("--summary", action="store_true")
    ap.add_argument("--limit", type=int, default=40, help="draws printed per --grep (default 40)")
    a = ap.parse_args()

    library: dict[bytes, list[Shader]] = collections.defaultdict(list)
    for s in read_containers(a.containers):
        if s.stage == "pixel":
            library[s.code].append(s)
    d = Dump(a.dump)
    print(f"frame {d.frame}: {sum(len(v) for v in library.values())} pixel shaders in the library")

    regs = list(d.registers)
    ps = None
    per_shader = collections.Counter()
    printed = collections.Counter()
    draw_index = 0
    i, n = 0, len(d.packets)
    while i < n:
        h = d.packets[i]
        kind = h >> 30
        if kind == 0:
            count = ((h >> 16) & 0x3FFF) + 1
            base, one = h & 0x7FFF, (h >> 15) & 1
            for k in range(count):
                reg = base if one else base + k
                if reg < len(regs):
                    regs[reg] = d.packets[i + 1 + k]
            i += 1 + count
            continue
        if kind == 1:
            r0, r1 = d.packets[i] & 0x7FF, (d.packets[i] >> 11) & 0x7FF
            regs[r0], regs[r1] = d.packets[i + 1], d.packets[i + 2]
            i += 3
            continue
        if kind == 2:
            i += 1
            continue
        count = ((h >> 16) & 0x3FFF) + 1
        op = (h >> 8) & 0x7F
        body = d.packets[i + 1:i + 1 + count]
        if op in (0x27, 0x2B) and len(body) >= 2 and (body[0] & 3) == 1:
            size = (body[1] & 0xFFFF) * 4
            code = d.read(body[0] & ~3, size) if op == 0x27 else struct.pack(f">{size // 4}I", *body[2:2 + size // 4])
            ps = library.get(code) if code else None
        elif op == 0x2D and len(body) >= 1:  # SET_CONSTANT: offset and type in body[0]
            index, typ = body[0] & 0x7FF, (body[0] >> 16) & 0xFF
            start = {0: 0x4000, 1: 0x4800, 2: 0x4900, 3: 0x4908, 4: 0x2000}.get(typ)
            if start is not None:
                for k, v in enumerate(body[1:]):
                    if start + index + k < len(regs):
                        regs[start + index + k] = v
        elif op in (0x22, 0x36) and (regs[REG_RB_MODECONTROL] & 7) in (4, 5):
            draw_index += 1
            name = ps[0].source if ps else "(not in the library)"
            per_shader[name] += 1
            for pattern in a.grep:
                if not ps or not any(pattern.lower() in c[0].lower() for c in ps[0].constants):
                    continue
                printed[pattern] += 1
                if printed[pattern] > a.limit:
                    continue
                print(f"\ndraw {draw_index} [{pattern}]: {name}")
                for cname, regset, reg, cnt in ps[0].constants:
                    if regset == 3:
                        t = texture(regs, reg)
                        data = d.read(t["address"], 4096) if t["address"] else None
                        state = "not in the dump" if data is None else ("ALL ZERO (first 4 KB)" if not any(data)
                                                                           else "has data")
                        print(f"   sampler {cname} (s{reg}): {t['dimension']} {t['format']} {t['width']}x{t['height']} "
                              f"at {t['address']:08X}{' tiled' if t['tiled'] else ''}, type {t['type']}: {state}")
                    elif regset == 2:
                        vals = []
                        for r in range(reg, reg + min(cnt, 2)):
                            w = regs[REG_CONST + (256 + r) * 4:REG_CONST + (256 + r) * 4 + 4]
                            vals.append("(" + ", ".join(f"{as_float(x):.4g}" for x in w) + ")")
                        more = f" +{cnt - 2} more" if cnt > 2 else ""
                        print(f"   c{reg} {cname}: {' '.join(vals)}{more}")
        i += 1 + count

    print(f"\n{draw_index} draws")
    for pattern in a.grep:
        print(f"--grep {pattern}: {printed[pattern]} draws")
    if a.summary:
        print("\npixel shaders by draws:")
        for name, c in per_shader.most_common(60):
            print(f"  {c:6d}  {name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
