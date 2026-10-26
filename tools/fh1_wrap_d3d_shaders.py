#!/usr/bin/env python3
"""Direct3D's own shaders, which have no container anywhere, wrapped into containers for the translator.

    python3 tools/fh1_wrap_d3d_shaders.py .local/dumps/*.fh1frame [--library out/switch/shaders/fh1_shaders.nfsspv] \
        [--out .local/shaders/wrapped]

Direct3D loads its clear and copy shaders as immediate microcode (IM_LOAD_IMMEDIATE); no FH1 file holds them, so the
library cannot identify them and their draws are dropped (the opening frame: 1 pixel and 2 vertex programs). Each is
wrapped as sa2-nx's shaders/tools/wrap_raw_shader.py does (GPL-3.0): a 2008 container with the microcode as its
physical part, no constant or definition table, and the stages linked by register (vertex exports and pixel
interpolators by hardware register number), which Renut's XenosRecomp translates as it does N&B's table-less
shaders. Its constants come from the registers, as the renderer passes them.

Only Direct3D's own: a program the game merely had Direct3D rewrite has a real container, and wrapped
register-linked it would pass its interpolators to a semantic-linked pixel shader by the wrong location (sa2-nx's
black screens, tools/wrap_discovered.py). So a program is wrapped only if it was loaded immediate and no library
program of its length is within one instruction of it (vertex fetch fields masked, as identification does): the
opening frame's 27-word immediate vertex program, one clamp bit from a real container, stays out. Pixel programs
are never patched: one that matches no library program exactly is wrapped.

Output: <out>/d3d_<vs|ps>_<XXH3 of the microcode>.bin, one container each. Game data (made from the game's
executable at run time): the build tree only.
"""

from __future__ import annotations

import argparse
import importlib.util
import struct
from pathlib import Path

import xxhash

ROOT = Path(__file__).resolve().parent.parent
FETCH_KEEP = (0x0007FFFF, 0x80000000, 0x80000000)  # nfsmw_nativo_shaders.cpp, kFetchConservaFh1


def load_frame_stats():
    spec = importlib.util.spec_from_file_location("fh1_frame_stats", ROOT / "tools" / "fh1_frame_stats.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def immediate_programs(dump) -> dict[tuple[int, tuple[int, ...]], None]:
    """(stage, words) of every IM_LOAD_IMMEDIATE in the dump's packets (0 vertex, 1 pixel)."""
    found = {}
    p, i = dump.packets, 0
    while i < len(p):
        h = p[i]
        kind = h >> 30
        if kind == 0:
            i += 2 + ((h >> 16) & 0x3FFF)
        elif kind == 1:
            i += 3
        elif kind == 2:
            i += 1
        else:
            count = ((h >> 16) & 0x3FFF) + 1
            if (h >> 8) & 0x7F == 0x2B and count >= 2:
                body = p[i + 1:i + 1 + count]
                size = min(body[1] & 0xFFFF, count - 2)
                found[(body[0] & 3, tuple(body[2:2 + size]))] = None
            i += 1 + count
    return found


def library_programs(path: Path) -> dict[tuple[int, int], list[tuple[list[int], list[int]]]]:
    """(stage, words) -> [(microcode, fetch instruction indices)] of the library (tools/fh1_shader_library.py)."""
    data = path.read_bytes()
    count = struct.unpack_from("<I", data, 12)[0]
    o = 24
    out: dict[tuple[int, int], list] = {}
    for _ in range(count):
        size, _, _ = struct.unpack_from("<IIQ", data, o)
        o += 16
        c = data[o:o + size]
        o += size
        flags, virtual = struct.unpack_from(">II", c, 0)
        header = struct.unpack_from(">I", c, 24)[0]
        offset, length = struct.unpack_from(">II", c, header)
        words = list(struct.unpack_from(f">{length // 4}I", c, virtual + offset))
        elements = []
        if flags & 1:
            previous, n = struct.unpack_from(">II", c, header + 24)
            start = header + 36 + previous * 4
            elements = [struct.unpack_from(">I", c, start + 4 * k)[0] & 0xFFF for k in range(n)]
        out.setdefault((0 if flags & 1 else 1, len(words)), []).append((words, elements))
    return out


ALU_NOP = [0xC8000000, 0x00000000, 0x02000000]


def renumbered_export(a: list[int], b: list[int]) -> bool:
    """nfsmw_nativo_shaders.cpp's ExportacionRenumerada: an interpolator export with only its register changed."""
    if a[1] != b[1] or a[2] != b[2] or (a[0] ^ b[0]) & ~0x3F3F or not (a[0] >> 15) & 1:
        return False
    return all(not (x & 0x30) and not ((x >> 8) & 0x30) for x in (a[0], b[0]))


def differing(a: tuple[int, ...], b: list[int], elements: list[int], stage: int) -> int:
    """Instructions that differ as identification compares them (nfsmw_nativo_shaders.cpp, Identificar): vertex
    fetch fields masked, and for vertex shaders the pruned (ALU no-op) and renumbered exports allowed."""
    a, b = list(a), list(b)
    for e in elements:
        for j in range(3):
            if e * 3 + j < len(a):
                a[e * 3 + j] &= FETCH_KEEP[j]
                b[e * 3 + j] &= FETCH_KEEP[j]
    n = 0
    for i in range(0, len(a), 3):
        x, y = a[i:i + 3], b[i:i + 3]
        if x == y or (stage == 0 and len(x) == 3 and (x == ALU_NOP or renumbered_export(x, y))):
            continue
        n += 1
    return n


def only_clamp_bits(a: tuple[int, ...], b: list[int], elements: list[int]) -> bool:
    """Equal as identification compares them (fetch fields masked) except for ALU clamp bits, and not equal."""
    a, b = list(a), list(b)
    for e in elements:
        for j in range(3):
            if e * 3 + j < len(a):
                a[e * 3 + j] &= FETCH_KEEP[j]
                b[e * 3 + j] &= FETCH_KEEP[j]
    if a == b:
        return False
    return all(x == y or (j % 3 == 0 and (x ^ y) & ~0x03000000 == 0) for j, (x, y) in enumerate(zip(a, b)))


def wrap(words: tuple[int, ...], stage: int) -> bytes:
    """sa2-nx's wrap_raw_shader.py, with its header built here instead of copied from a template container."""
    raw = struct.pack(f">{len(words)}I", *words)
    shader = 0x24  # the shader header right after the container header
    virtual = shader + (36 if stage == 0 else 32) + 16 * 4
    c = bytearray(virtual + len(raw))
    put = lambda offset, value: struct.pack_into(">I", c, offset, value)
    put(0, 0x102A1100 | (1 if stage == 0 else 0))  # flags: a 2008 container, bit 0 the vertex stage
    put(4, virtual)
    put(8, len(raw))
    put(16, 0)  # no constant table: constants from the registers
    put(20, 0)  # no definition table: no literals baked into a shader they do not belong to
    put(24, shader)
    put(shader, 0)  # the microcode at the start of the physical part
    put(shader + 4, len(raw))
    # No semantic table: XenosRecomp's empty-CTAB path links the stages by register: 16 interpolators each way.
    put(shader + 20, 16 << 5)
    if stage == 0:
        put(shader + 24, 0)  # field18
        put(shader + 28, 0)  # no vertex elements
        put(shader + 32, 0)
        # Export r is TEXCOORDr (XenosRecomp looks every export register up in this list: without it, a program
        # that exports an interpolator crashed it).
        for register in range(16):
            put(shader + 36 + register * 4, (register << 8) | (5 << 4) | register)
    else:
        put(shader + 24, 0)
        put(shader + 28, 0x01)  # outputs: color 0
        # Interpolator r is TEXCOORDr read into register r (XenosRecomp's Interpolator: usage index in bits 0-3,
        # usage in 4-7, register in 8-11), the names the register-linked inputs have. sa2-nx writes register << 8,
        # which this XenosRecomp reads as POSITION0 (an undeclared input).
        for register in range(16):
            put(shader + 32 + register * 4, (register << 8) | (5 << 4) | register)
    c[virtual:] = raw
    return bytes(c)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dumps", nargs="+", type=Path)
    ap.add_argument("--library", type=Path, default=ROOT / "out" / "switch" / "shaders" / "fh1_shaders.nfsspv")
    ap.add_argument("--out", type=Path, default=ROOT / ".local" / "shaders" / "wrapped")
    a = ap.parse_args()
    stats = load_frame_stats()
    programs: dict = {}
    for path in a.dumps:
        programs.update(immediate_programs(stats.Dump(path)))
    library = library_programs(a.library)
    a.out.mkdir(parents=True, exist_ok=True)
    for old in a.out.glob("d3d_*.bin"):
        old.unlink()  # made again from scratch: a program no longer chosen does not linger
    wrapped = 0
    for (stage, words) in sorted(programs, key=lambda k: (k[0], len(k[1]), k[1])):
        name = f"{'vs' if stage == 0 else 'ps'} {len(words)} words"
        closest = min((differing(words, w, e, stage) for w, e in library.get((stage, len(words)), [])), default=None)
        # Pixel programs arrive as they are: any difference is another program. A vertex program one instruction from
        # a real one is the game's, rewritten in a way identification does not take yet (a clamp bit).
        # 2026-10-26: one whose only difference from the nearest library program is ALU clamp bits (bits 24-25 of word
        # 0) is Direct3D's own rewrite of it: the title screen's clear quad (27 words, interpolator 0's saturate cleared)
        # draws with the wrapped pass-through pixel shader, which reads its colour by register. Identified as the
        # semantic-linked library program it painted 0 over the top tile (the white title screen). Wrapped, it links
        # by register like its pixel shader.
        if closest is not None and closest <= (1 if stage == 0 else 0):
            if not (stage == 0 and any(only_clamp_bits(words, w, e) for w, e in library.get((stage, len(words)), []))):
                print(f"{name}: {closest} instruction(s) from a library program: the game's, not wrapped")
                continue
        digest = xxhash.xxh3_64_intdigest(struct.pack(f">{len(words)}I", *words))
        target = a.out / f"d3d_{'vs' if stage == 0 else 'ps'}_{digest:016X}.bin"
        target.write_bytes(wrap(words, stage))
        print(f"{name}: wrapped ({'no library program of its length' if closest is None else f'{closest} instructions from the closest'}) -> {target.name}")
        wrapped += 1
    print(f"fh1_wrap_d3d_shaders: {wrapped} of {len(programs)} immediate programs wrapped in {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
