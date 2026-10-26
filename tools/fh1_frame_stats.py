#!/usr/bin/env python3
"""Read an FH1 frame dump (Pinyon Shift's FH1FRM01, sdk-pinyon src/graphics/fh1_frame_dump.cpp) and report what the
frame asks of a renderer: packets by opcode, draws by primitive and source, resolves, shader loads, and how many of the
loaded shaders the translated library has.

The dump's packet stream is flat (indirect buffers are recorded as the packets they contain), in guest byte order.
Its memory blocks are the guest physical pages the frame read the first time it read them.

  python3 tools/fh1_frame_stats.py .local/dumps/opening-5700.fh1frame --containers .local/shaders/containers
"""

from __future__ import annotations

import argparse
import collections
import hashlib
import struct
from bisect import bisect_right
from pathlib import Path

PM4 = {
    0x10: "NOP", 0x22: "DRAW_INDX", 0x36: "DRAW_INDX_2", 0x34: "DRAW_INDX_BIN", 0x35: "DRAW_INDX_2_BIN",
    0x27: "IM_LOAD", 0x2B: "IM_LOAD_IMMEDIATE", 0x2D: "SET_CONSTANT", 0x55: "SET_CONSTANT2",
    0x56: "SET_SHADER_CONSTANTS", 0x2F: "LOAD_ALU_CONSTANT", 0x2E: "LOAD_CONSTANT_CONTEXT", 0x3B: "INVALIDATE_STATE",
    0x46: "EVENT_WRITE", 0x58: "EVENT_WRITE_SHD", 0x59: "EVENT_WRITE_CFL", 0x5A: "EVENT_WRITE_EXT",
    0x5B: "EVENT_WRITE_ZPD", 0x3C: "WAIT_REG_MEM", 0x3D: "MEM_WRITE", 0x3E: "REG_TO_MEM", 0x21: "REG_RMW",
    0x26: "WAIT_FOR_IDLE", 0x44: "COND_EXEC", 0x45: "COND_WRITE", 0x4A: "SET_SHADER_BASES", 0x50: "SET_BIN_MASK",
    0x51: "SET_BIN_SELECT", 0x60: "SET_BIN_MASK_LO", 0x61: "SET_BIN_MASK_HI", 0x62: "SET_BIN_SELECT_LO",
    0x63: "SET_BIN_SELECT_HI", 0x5E: "CONTEXT_UPDATE", 0x54: "INTERRUPT", 0x23: "VIZ_QUERY", 0x64: "XE_SWAP",
}
PRIMITIVES = {1: "point list", 2: "line list", 3: "line strip", 4: "triangle list", 5: "triangle fan",
              6: "triangle strip", 8: "rectangle list", 13: "quad list"}
REG_RB_MODECONTROL = 0x2208  # EDRAM mode: 4 = color+depth, 5 = depth only, 6 = copy (resolve)
CONTAINER = struct.Struct(">9I")
SHADER = struct.Struct(">6I")


class Dump:
    def __init__(self, path: Path):
        data = path.read_bytes()
        if data[:8] != b"FH1FRM01":
            raise SystemExit(f"{path}: not an FH1FRM01 dump")
        o = 8
        (self.frame,) = struct.unpack_from("<Q", data, o); o += 8
        (count,) = struct.unpack_from("<I", data, o); o += 4
        self.registers = list(struct.unpack_from(f"<{count}I", data, o)); o += count * 4
        (count,) = struct.unpack_from("<I", data, o); o += 4
        self.shaders = []
        for _ in range(count):
            stage, size = struct.unpack_from("<II", data, o); o += 8
            self.shaders.append((stage, data[o:o + size * 4])); o += size * 4
        (count,) = struct.unpack_from("<I", data, o); o += 4
        # Guest dwords are big-endian; the dump wrote them as they were in memory.
        self.packets = struct.unpack_from(f">{count}I", data, o); o += count * 4
        (count,) = struct.unpack_from("<I", data, o); o += 4
        self.blocks = []
        for _ in range(count):
            address, length = struct.unpack_from("<II", data, o); o += 8
            self.blocks.append((address, data[o:o + length])); o += length
        self.blocks.sort()
        self.block_starts = [b[0] for b in self.blocks]
        self.front = struct.unpack_from("<6I", data, o)

    def read(self, address: int, length: int) -> bytes | None:
        """Guest physical bytes, joining adjacent blocks (the dump records page runs as they were first read)."""
        address &= 0x1FFFFFFF
        out = bytearray()
        while length:
            i = bisect_right(self.block_starts, address) - 1
            if i < 0:
                return None
            start, data = self.blocks[i]
            if address >= start + len(data):
                return None
            piece = min(length, start + len(data) - address)
            out += data[address - start:address - start + piece]
            address += piece
            length -= piece
        return bytes(out)


def library_microcode(containers: Path) -> dict[str, set[bytes]]:
    """Microcode of every container the translator saw, by stage, as XenosRecomp's scan finds them."""
    found = {"vertex": set(), "pixel": set()}
    for path in containers.iterdir():
        data = path.read_bytes()
        offset = 0
        while offset + CONTAINER.size < len(data):
            flags, virtual_size, physical_size, _, _, _, shader_offset, f1c, f20 = CONTAINER.unpack_from(data, offset)
            size = virtual_size + physical_size
            if (flags & 0xFFFFFF00) == 0x102A1100 and size <= len(data) - offset and f1c == 0 and f20 == 0:
                if shader_offset + SHADER.size <= virtual_size:
                    physical_offset, code_size = SHADER.unpack_from(data, offset + shader_offset)[:2]
                    if code_size and physical_offset + code_size <= physical_size:
                        start = offset + virtual_size + physical_offset
                        found["vertex" if flags & 1 else "pixel"].add(data[start:start + code_size])
                offset += max(size, 4)
            else:
                offset += 4
    return found


def fetch_masked(code: bytes) -> bytes:
    """Microcode with every vertex fetch's per-declaration fields cleared (Direct3D patches the fetch constant
    index, offset, stride and format of vertex fetches for each vertex declaration), so a patched load can be
    matched to the library shader it came from. Crude: the control-flow program is left as is and every 3-dword
    instruction whose opcode reads as a vertex fetch is masked."""
    # xenia's VertexFetchInstruction: dword 0 opcode (bits 0-4, 0 = vertex fetch), const_index (20-24),
    # const_index_sel (25-26), prefetch_count (27-29); dword 1 the destination swizzle, format, signedness and exponent; dword 2 stride
    # and offset. Everything but the opcode, the registers and the predicate is per declaration.
    words = list(struct.unpack(f">{len(code) // 4}I", code))
    for i in range(0, len(words) - 2, 3):
        if (words[i] & 0x1F) == 0 and (words[i] >> 19) & 1:  # vertex fetch, must_be_one set
            words[i] &= ~(0x3FF << 20)
            words[i + 1] = 0
            words[i + 2] = 0
    return struct.pack(f">{len(words)}I", *words)


ALU_NOP = (0xC8000000, 0x00000000, 0x02000000)


def matches_pruned(loaded: bytes, by_length: dict[int, list[tuple[int, ...]]]) -> bool:
    """A vertex load is a library program whose unread interpolator exports were pruned at run time: after the
    fetch masking, every instruction equals the library's except some ALU instructions turned into the Xenos ALU
    no-op (Pinyon Shift's extract-fh1-shader-corpus.py describes the same pruning for car-selection materials).
    The library program then draws the same picture: the pixel shader reads none of the pruned exports."""
    words = struct.unpack(f">{len(loaded) // 4}I", fetch_masked(loaded))
    for candidate in by_length.get(len(words), ()):
        if all(words[i:i + 3] == candidate[i:i + 3] or words[i:i + 3] == ALU_NOP
               for i in range(0, len(words) - 2, 3)) and words[len(words) // 3 * 3:] == candidate[len(words) // 3 * 3:]:
            return True
    return False


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("dump", type=Path)
    ap.add_argument("--containers", type=Path, help="tools/fh1_dump_containers.py output, for shader coverage")
    ap.add_argument("--export-loads", type=Path,
                    help="write the distinct loaded programs (tools/switch/replay/test/fh1_identify_test.cpp): u32 "
                         "count, then u32 stage (0 vertex, 1 pixel), u32 words, the words as host values (LE)")
    a = ap.parse_args()
    d = Dump(a.dump)
    print(f"frame {d.frame}: {len(d.packets)} packet dwords, {len(d.blocks)} memory blocks "
          f"({sum(len(b[1]) for b in d.blocks) >> 20} MB), front buffer {d.front[2]}x{d.front[3]} format {d.front[4]}")

    regs = list(d.registers)
    opcodes = collections.Counter()
    draws = collections.Counter()
    mode_draws = collections.Counter()
    loads = collections.Counter()
    loaded = {"vertex": [], "pixel": []}
    missing_loads = 0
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
            opcodes["type0 register writes"] += 1
            i += 1 + count
        elif kind == 1:
            opcodes["type1"] += 1
            i += 3
        elif kind == 2:
            i += 1
        else:
            count = ((h >> 16) & 0x3FFF) + 1
            op = (h >> 8) & 0x7F
            body = d.packets[i + 1:i + 1 + count]
            opcodes[PM4.get(op, f"0x{op:02X}")] += 1
            if op in (0x22, 0x36):
                initiator = body[1] if op == 0x22 else body[0]
                prim = initiator & 0x3F
                source = "index buffer" if op == 0x22 and ((initiator >> 6) & 3) == 0 else (
                    "auto index" if ((initiator >> 6) & 3) == 2 else "immediate indices")
                mode = regs[REG_RB_MODECONTROL] & 7
                if mode == 6:
                    mode_draws["resolve (copy mode)"] += 1
                else:
                    draws[(PRIMITIVES.get(prim, f"primitive {prim}"), source)] += 1
                    mode_draws[{4: "color + depth", 5: "depth only"}.get(mode, f"mode {mode}")] += 1
            elif op == 0x27 and len(body) >= 2:
                stage = "vertex" if (body[0] & 3) == 0 else "pixel"
                size = (body[1] & 0xFFFF) * 4
                code = d.read(body[0] & ~3, size)
                loads[stage] += 1
                if code is None:
                    missing_loads += 1
                else:
                    loaded[stage].append(code)
            elif op == 0x2B and len(body) >= 2:
                stage = "vertex" if (body[0] & 3) == 0 else "pixel"
                size = (body[1] & 0xFFFF) * 4
                loads[stage + " (immediate)"] += 1
                loaded[stage].append(struct.pack(f">{size // 4}I", *body[2:2 + size // 4]))
            i += 1 + count

    print("\npackets:")
    for name, c in opcodes.most_common():
        print(f"  {c:8d}  {name}")
    print(f"\ndraws: {sum(draws.values())} (+ {mode_draws['resolve (copy mode)']} resolve rectangles)")
    for k, c in mode_draws.most_common():
        print(f"  {c:8d}  {k}")
    for (prim, source), c in draws.most_common():
        print(f"  {c:8d}  {prim}, {source}")
    print(f"\nshader loads: {dict(loads)}, {missing_loads} whose code is not in the dump")
    for stage in ("vertex", "pixel"):
        unique = set(loaded[stage])
        print(f"  {stage}: {len(loaded[stage])} loads, {len(unique)} distinct programs")

    if a.export_loads:
        out = bytearray()
        programs = [(0, c) for c in sorted(set(loaded["vertex"]))] + [(1, c) for c in sorted(set(loaded["pixel"]))]
        out += struct.pack("<I", len(programs))
        for stage, code in programs:
            words = struct.unpack(f">{len(code) // 4}I", code)
            out += struct.pack(f"<II{len(words)}I", stage, len(words), *words)
        a.export_loads.write_bytes(out)
        print(f"\n{len(programs)} distinct programs written to {a.export_loads}")

    if a.containers:
        library = library_microcode(a.containers)
        for stage in ("vertex", "pixel"):
            unique = set(loaded[stage])
            exact = sum(1 for c in unique if c in library[stage])
            line = f"  {stage}: {exact}/{len(unique)} exactly in the library"
            if stage == "vertex":
                masked = {fetch_masked(c) for c in library[stage]}
                fetch = sum(1 for c in unique if c not in library[stage] and fetch_masked(c) in masked)
                line += f", {fetch} more once vertex fetch fields are ignored"
                by_length = collections.defaultdict(list)
                for c in library[stage]:
                    m = fetch_masked(c)
                    by_length[len(m) // 4].append(struct.unpack(f">{len(m) // 4}I", m))
                pruned = sum(1 for c in unique if c not in library[stage] and fetch_masked(c) not in masked
                             and matches_pruned(c, by_length))
                line += f", {pruned} more with pruned exports"
            print(line)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
