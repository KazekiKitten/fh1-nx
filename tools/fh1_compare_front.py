#!/usr/bin/env python3
"""Compare the console replay's front buffer with the PC replay's (step 1.4's image check).

    tools/fh1_compare_front.py --pc <dump>.fh1frame.replay.bin --console front.bin --out <folder>

The PC side is what Pinyon Shift's `--fh1_frame_replay` writes next to the dump (`<dump>.replay.bin`, with
`<dump>.replay.json` saying its size, format and tiling): guest memory, the front buffer as the resolve wrote it, 2D
tiled (32x32 blocks, `DesplazamientoMosaico2D`), 32-bit words little-endian as the PC replay leaves them (checked:
big-endian decodes to noise), k_2_10_10_10 (red in bits 0-9, green 10-19, blue 20-29, alpha 30-31), with red and blue
swapped: FH1's front buffer resolve sets copy_dest_swap (RB_COPY_DEST_INFO bit 24), checked by eye (the yellow Viper
comes out blue without the swap). The console's resolved texture keeps them in place (`intercambio_rb` swaps only
when it is sampled), so only the PC side is swapped back (--no-swap-pc to see it raw).
The console side is `replay/front.bin` from the replay NRO: u32 width, height, DkImageFormat,
then rows of width * 4 bytes as the GPU holds the texture (RGB10A2: the same bit layout, little-endian; RGBA8: bytes
R, G, B, A).

Writes pc.png, console.png and diff.png (the absolute difference, times 4) to --out, and prints how far apart they
are. Standard library only (no numpy): about ten seconds a run.
"""

import argparse
import json
import struct
import zlib
from pathlib import Path

# deko3d.h's DkImageFormat values (counted from DkImageFormat_None = 0).
DK_R32_FLOAT, DK_RG16_FLOAT, DK_RGBA8_UNORM, DK_RGBA16_FLOAT, DK_Z24S8, DK_RGB10A2_UNORM = 10, 17, 28, 32, 44, 52


def tiled_offset(x: int, y: int, pitch: int, log2_bytes: int) -> int:
    """nfsmw_nativo_xenos.h DesplazamientoMosaico2D (xenia's GetTiledOffset2D); pitch in blocks."""
    pitch = (pitch + 31) & ~31
    macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (log2_bytes + 7)
    micro = ((x & 7) + ((y & 0xE) << 2)) << log2_bytes
    offset = macro + ((micro & ~0xF) << 1) + (micro & 0xF) + ((y & 1) << 4)
    return (((offset & ~0x1FF) << 3) + ((y & 16) << 7) + ((offset & 0x1C0) << 2) +
            (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 0x3F))


def rgb10(word: int) -> tuple[int, int, int]:
    """10-bit red, green, blue to 8 bits."""
    return ((word & 0x3FF) * 255 + 511) // 1023, (((word >> 10) & 0x3FF) * 255 + 511) // 1023, \
        (((word >> 20) & 0x3FF) * 255 + 511) // 1023


def read_pc(path: Path, width: int, height: int, tiled: bool, big_endian: bool) -> list[tuple[int, int, int]]:
    data = path.read_bytes()
    fmt = '>I' if big_endian else '<I'
    pixels = []
    for y in range(height):
        for x in range(width):
            o = tiled_offset(x, y, width, 2) if tiled else (y * width + x) * 4
            pixels.append(rgb10(struct.unpack_from(fmt, data, o)[0]))
    return pixels


def read_console(path: Path) -> tuple[int, int, list[tuple[int, int, int]]]:
    data = path.read_bytes()
    width, height, fmt = struct.unpack_from('<3I', data, 0)
    body = memoryview(data)[12:]
    pixels = []
    for i in range(width * height):
        if fmt == DK_RGB10A2_UNORM:
            pixels.append(rgb10(struct.unpack_from('<I', body, i * 4)[0]))
        elif fmt == DK_RGBA8_UNORM:
            pixels.append(tuple(body[i * 4:i * 4 + 3]))
        elif fmt == DK_RGBA16_FLOAT:
            # the scene's HDR target: each channel clamped to 0..1 (no tone mapping: a stage view, not the picture)
            r, g, b, _ = struct.unpack_from('<4e', body, i * 8)
            pixels.append(tuple(0 if v != v else max(0, min(255, int(v * 255))) for v in (r, g, b)))
        elif fmt == DK_Z24S8:
            # a depth snapshot: red the high 24 bits as depth, green the low 24 bits, blue the low byte (which half
            # is the stencil is the hardware's; whichever is not flat is the depth)
            u = struct.unpack_from('<I', body, i * 4)[0]
            pixels.append(((u >> 8) * 255 >> 24, (u & 0xFFFFFF) * 255 >> 24, u & 0xFF))
        elif fmt == DK_RG16_FLOAT:
            r, g = struct.unpack_from('<2e', body, i * 4)
            pixels.append(tuple(0 if v != v else max(0, min(255, int(v * 255))) for v in (r, g, 0.0)))
        elif fmt == DK_R32_FLOAT:
            v = struct.unpack_from('<f', body, i * 4)[0]
            g = 0 if v != v else max(0, min(255, int(v * 255)))  # 0..1 as gray (NaN black)
            pixels.append((g, g, g))
        else:
            raise SystemExit(f'front.bin: DkImageFormat {fmt} not handled')
    return width, height, pixels


def write_png(path: Path, width: int, height: int, pixels: list[tuple[int, int, int]]) -> None:
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        for r, g, b in pixels[y * width:(y + 1) * width]:
            raw += bytes((r, g, b))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))

    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 2, 0, 0, 0)) +
                     chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--pc', type=Path, help='<dump>.fh1frame.replay.bin')
    ap.add_argument('--decode', type=Path,
                    help="a folder of the replay's dumps (replay/resolved/*.bin): each to a PNG in --out, nothing else")
    ap.add_argument('--console', type=Path, help="the replay NRO's front.bin (without it, only pc.png is written)")
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--big-endian', action='store_true', help='the PC words are big-endian (a check)')
    ap.add_argument('--no-swap-pc', action='store_true', help='leave the PC side as the resolve wrote it')
    a = ap.parse_args()
    if a.decode:
        a.out.mkdir(parents=True, exist_ok=True)
        for f in sorted(a.decode.glob('*.bin')):
            if f.stem.endswith('_ramp'):
                continue
            data = f.read_bytes()
            if struct.unpack_from('<3I', data, 0)[2] == DK_R32_FLOAT:
                # a luminance or exposure level: its values, which the gray PNG cannot show
                vals = [v for v in struct.unpack_from(f'<{(len(data) - 12) // 4}f', data, 12) if v == v]
                if vals:
                    print(f'{f.stem}: R32 float min {min(vals):.6g} max {max(vals):.6g} '
                          f'mean {sum(vals) / len(vals):.6g}')
            w, h, px = read_console(f)
            write_png(a.out / (f.stem + '.png'), w, h, px)
            black = sum(1 for p in px if max(p) < 4) * 100 // max(1, len(px))
            print(f'{f.stem}: {w}x{h}, {black} % black -> {a.out / (f.stem + ".png")}')
            # The game's captures (app fh1_capture_every) have the gamma ramp in force beside them: 256 x RGB u16, 10
            # bits. <name>_screen.png is the picture as the console shows it (the output pass indexes the ramp with
            # each channel's 8-bit value).
            ramp_file = f.with_name(f.stem + '_ramp.bin')
            if ramp_file.exists():
                ramp = struct.unpack('<768H', ramp_file.read_bytes()[:1536])
                screen = [tuple((ramp[v * 3 + c] & 0x3FF) * 255 // 1023 for c, v in enumerate(p)) for p in px]
                write_png(a.out / (f.stem + '_screen.png'), w, h, screen)
                print(f'  ramp: red at 0/64/128/192/255 = {[ramp[i * 3] for i in (0, 64, 128, 192, 255)]} '
                      f'-> {a.out / (f.stem + "_screen.png")}')
        return
    if not a.pc:
        raise SystemExit('--pc is needed (or --decode)')
    meta = json.loads(Path(str(a.pc).removesuffix('.bin') + '.json').read_text())
    width, height = meta['width'], meta['height']
    a.out.mkdir(parents=True, exist_ok=True)
    pc = read_pc(a.pc, width, height, bool(meta['tiled']), a.big_endian)
    if not a.no_swap_pc:
        pc = [(b, g, r) for r, g, b in pc]
    write_png(a.out / 'pc.png', width, height, pc)
    print(f'pc: {width}x{height}, format {meta["format"]}, tiled {meta["tiled"]} -> {a.out / "pc.png"}')
    if not a.console:
        return
    cw, ch, con = read_console(a.console)
    write_png(a.out / 'console.png', cw, ch, con)
    print(f'console: {cw}x{ch} -> {a.out / "console.png"}')
    w, h = min(width, cw), min(height, ch)
    diff, total, big = [], 0, 0
    for y in range(h):
        for x in range(w):
            p, c = pc[y * width + x], con[y * cw + x]
            d = tuple(abs(p[k] - c[k]) for k in range(3))
            total += sum(d)
            big += max(d) > 16
            diff.append(tuple(min(255, v * 4) for v in d))
    write_png(a.out / 'diff.png', w, h, diff)
    n = w * h
    print(f'compared {w}x{h}: mean absolute difference {total / (3 * n):.2f} of 255 per channel; '
          f'{100 * big / n:.1f} % of pixels differ by more than 16 in some channel -> {a.out / "diff.png"}')


if __name__ == '__main__':
    main()
