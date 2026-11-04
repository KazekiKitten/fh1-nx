#!/usr/bin/env python3
"""Sets named symbols of an ELF64 object to default visibility, so that a later `objcopy --localize-hidden` (which
wins over --globalize-symbol) leaves them global.

    elf_unhide.py <object> <symbol> ...
"""
import struct
import sys


def main():
    path = sys.argv[1]
    names = {n.encode() for n in sys.argv[2:]}
    data = bytearray(open(path, 'rb').read())
    assert data[:6] == b'\x7fELF\x02\x01', 'not a little-endian ELF64'
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum = struct.unpack_from('<HH', data, 0x3A)
    found = set()
    for i in range(shnum):
        sh = shoff + i * shentsize
        kind, = struct.unpack_from('<I', data, sh + 4)
        if kind != 2:  # SHT_SYMTAB
            continue
        offset, size, link = struct.unpack_from('<QQI', data, sh + 0x18)
        strtab, = struct.unpack_from('<Q', data, shoff + link * shentsize + 0x18)
        for s in range(offset, offset + size, 24):
            name, = struct.unpack_from('<I', data, s)
            end = data.index(0, strtab + name)
            symbol = bytes(data[strtab + name:end])
            if symbol in names:
                data[s + 5] &= ~3  # st_other: STV_DEFAULT
                found.add(symbol)
    missing = names - found
    if missing:
        sys.exit(f'elf_unhide: not found in {path}: {sorted(missing)}')
    open(path, 'wb').write(data)


if __name__ == '__main__':
    main()
