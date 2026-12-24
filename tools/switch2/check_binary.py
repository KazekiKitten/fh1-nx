#!/usr/bin/env python3
"""Checks a Switch 2 NRO and its ELF for what the console would refuse.

    python tools/switch2/check_binary.py <fh1nx.elf> <fh1nx.nro>

- the NRO's header, sections, icon, NACP (name, author, version) and that its code is the ELF's;
- system calls that homebrew on the Switch 2 may not make, and reads of CNTVCT_EL0 (they fault; CNTPCT_EL0 does not);
- undefined symbols, and relocations other than the RELR ones the program applies to itself.
"""
import argparse
import collections
import struct
import sys

ALLOWED = set(range(0x01, 0x2A)) | {0x2C, 0x2D} | set(range(0x32, 0x37)) | {0x80}

p = argparse.ArgumentParser()
p.add_argument('elf')
p.add_argument('nro')
a = p.parse_args()
problems = []

elf = open(a.elf, 'rb').read()
phoff, shoff = struct.unpack_from('<QQ', elf, 32)
phnum, _, shnum, shstr = struct.unpack_from('<4H', elf, 56)
sections = [struct.unpack_from('<IIQQQQIIQQ', elf, shoff + i * 64) for i in range(shnum)]
names = sections[shstr][4]
name_of = lambda s: elf[names + s[0]:elf.index(b'\0', names + s[0])].decode()
symbols = []
for s in sections:
    if s[1] == 2:  # SHT_SYMTAB
        strings = sections[s[6]][4]
        for i in range(s[5] // 24):
            n, info, _, shndx, value, size = struct.unpack_from('<IBBHQQ', elf, s[4] + i * 24)
            if info & 15 == 2:
                symbols.append((value, size, elf[strings + n:elf.index(b'\0', strings + n)].decode()))
            elif shndx == 0 and n and info >> 4 == 1:
                problems.append('undefined symbol ' + elf[strings + n:elf.index(b'\0', strings + n)].decode())
symbols.sort()
functions = {name for _, _, name in symbols}


def function_at(address):
    low, high = 0, len(symbols)
    while low < high:
        middle = (low + high) // 2
        low, high = (middle + 1, high) if symbols[middle][0] <= address else (low, middle)
    return symbols[low - 1][2] if low else '?'


calls = collections.defaultdict(set)
for s in sections:
    if s[1] == 1 and s[2] & 4:  # code
        data = elf[s[4]:s[4] + s[5]]
        for offset, word in enumerate(memoryview(data[:len(data) & ~3]).cast('I')):
            if word & 0xFFE0001F == 0xD4000001:
                calls[word >> 5 & 0xFFFF].add(function_at(s[3] + offset * 4))
            elif word & 0xFFFFFFE0 == 0xD53BE040:
                problems.append(f'reads CNTVCT_EL0 at {s[3] + offset * 4:#x} ({function_at(s[3] + offset * 4)})')
for number, where in sorted(calls.items()):
    if number == 0x52 and where == {'svcUnmapTransferMemory'} and 'tmemMap' not in functions:
        continue  # tmemClose's, for memory of another process that tmemMap mapped: never made
    if number not in ALLOWED:
        problems.append(f'system call {number:#04x} in {", ".join(sorted(where)[:4])}')
print(f'{len(calls)} system calls: ' + ' '.join(f'{n:#04x}' for n in sorted(calls)))

nro = open(a.nro, 'rb').read()
if nro[16:20] != b'NRO0':
    problems.append('not an NRO')
size, _, *segments = struct.unpack_from('<8I', nro, 24)
bss = struct.unpack_from('<I', nro, 56)[0]
text, rodata, data = zip(segments[::2], segments[1::2])
print(f'NRO {len(nro):,} bytes: text {text[1]:,}, rodata {rodata[1]:,}, data {data[1]:,}, bss {bss:,}')
for start, length in (text, rodata, data):
    if start & 0xFFF or length & 0xFFF or start + length > size:
        problems.append(f'NRO segment {start:#x}+{length:#x}')
loads = [struct.unpack_from('<IIQQQQQQ', elf, phoff + i * 56) for i in range(phnum)]
code = next(h for h in loads if h[0] == 1 and h[1] & 1)
if nro[text[0] + 0x80:text[0] + code[5]] != elf[code[2] + 0x80:code[2] + code[5]]:
    problems.append('the NRO\'s code is not the ELF\'s')
if nro[size:size + 4] != b'ASET':
    problems.append('no assets (icon, NACP)')
else:
    icon, icon_size, nacp, nacp_size = struct.unpack_from('<4Q', nro, size + 8)
    n = nro[size + nacp:size + nacp + nacp_size]
    text_of = lambda at, length: n[at:at + length].split(b'\0')[0].decode()
    print(f'"{text_of(0, 0x200)}", "{text_of(0x200, 0x100)}", {text_of(0x3060, 16)}; icon {icon_size:,} bytes')
    if nro[size + icon:size + icon + 2] != b'\xff\xd8':
        problems.append('the icon is not a JPEG')

relr = 0
for s in sections:
    if s[1] == 19:  # SHT_RELR: an address, or a bitmap of the 63 words after the last one
        words = struct.unpack_from(f'<{s[5] // 8}Q', elf, s[4])
        relr += sum(1 if not w & 1 else (w >> 1).bit_count() for w in words)
    elif s[1] in (4, 9) and s[2] & 2 and s[5]:
        problems.append(f'relocations in {name_of(s)}')
print(f'{relr:,} relative relocations')
for problem in problems:
    print('PROBLEM: ' + problem)
sys.exit(1 if problems else 0)
