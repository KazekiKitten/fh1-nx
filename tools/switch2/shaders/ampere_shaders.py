#!/usr/bin/env python3
"""Compiles FH1's shader variants for the Switch 2's GPU on the PC, with the console's own compiler.

    python tools/switch2/shaders/ampere_shaders.py <tasks.bin> <out shadercache_dksh_sw2.bin> --elf <uam2emu.elf>
        [--jobs N] [--limit N] [--resume <folder>]

drako3d's compiler (uam2rt: Mesa's GLSL front end and NAK) comes as an AArch64 library only. emu/uam2emu.c makes a bare
program of it, and this runs that program in Unicorn (QEMU's CPU emulator as a library, `pip install unicorn xxhash`),
one emulator per job. The result is what the console would compile, in the renderer's cache format
(src/renderer/fh1_dk_cache_dksh.h). Each job also keeps its finished shaders in the --resume folder, so an interrupted
run goes on where it stopped.
"""
import argparse
import hashlib
import multiprocessing
import os
import re
import struct
import sys
import time

import xxhash
from unicorn import UC_ARCH_ARM64, UC_HOOK_INTR, UC_HOOK_MEM_WRITE, UC_MODE_ARM, UC_PROT_ALL, Uc, UcError
from unicorn.arm64_const import (UC_ARM64_REG_CPACR_EL1, UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                                 UC_ARM64_REG_X0, UC_ARM64_REG_X29, UC_CPU_ARM64_MAX)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
NAK_DEBUG = 'nougpr'  # as the renderer sets it (src/renderer/fh1_dk_uam2.cpp)
STACK, STACK_SIZE = 0x80000000, 64 << 20
INPUT, INPUT_SIZE = 0x90000000, 16 << 20
STOP = 0xA0000000


class Elf:
    def __init__(self, path):
        d = self.data = open(path, 'rb').read()
        shoff, = struct.unpack_from('<Q', d, 40)
        phoff, = struct.unpack_from('<Q', d, 32)
        phentsize, phnum, shentsize, shnum = struct.unpack_from('<HHHH', d, 54)
        self.segments = []
        for i in range(phnum):
            kind, _, offset, vaddr, _, filesz, memsz, _ = struct.unpack_from('<IIQQQQQQ', d, phoff + i * phentsize)
            if kind == 1:
                self.segments.append((vaddr, d[offset:offset + filesz], memsz))
        self.symbols = {}
        sections = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + i * shentsize) for i in range(shnum)]
        for s in sections:
            if s[1] == 2:
                strings = sections[s[6]][4]
                for o in range(s[4], s[4] + s[5], 24):
                    name, _, _, _, value, _ = struct.unpack_from('<IBBHQQ', d, o)
                    end = d.index(b'\0', strings + name)
                    self.symbols[d[strings + name:end].decode()] = value


class Compiler:
    def __init__(self, elf_path):
        self.elf = Elf(elf_path)
        s = self.elf.symbols
        uc = self.uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        uc.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
        low = min(v for v, _, _ in self.elf.segments) & ~0xFFFF
        high = (max(v + m for v, _, m in self.elf.segments) + 0xFFFF) & ~0xFFFF
        uc.mem_map(low, high - low, UC_PROT_ALL)
        for vaddr, data, _ in self.elf.segments:
            uc.mem_write(vaddr, data)
        uc.mem_map(STACK, STACK_SIZE)
        uc.mem_map(INPUT, INPUT_SIZE)
        uc.mem_map(STOP, 0x1000, UC_PROT_ALL)
        uc.reg_write(UC_ARM64_REG_CPACR_EL1, 3 << 20)  # FP and SIMD on
        self.messages = []
        self.trap = None
        console = s['emu_console']
        uc.hook_add(UC_HOOK_MEM_WRITE, self.on_console, None, console, console + 7)
        uc.hook_add(UC_HOOK_INTR, self.on_interrupt)
        uc.mem_write(s['emu_nak_debug'], NAK_DEBUG.encode() + b'\0')
        self.call('emu_start')
        self.call('emu_version')
        self.version = self.text(uc.reg_read(UC_ARM64_REG_X0))

    def on_console(self, uc, access, address, size, value, data):
        n, = struct.unpack('<Q', uc.mem_read(self.elf.symbols['emu_console_size'], 8))
        self.messages.append(bytes(uc.mem_read(value, min(n, 4096))).decode(errors='replace'))

    def on_interrupt(self, uc, number, data):
        self.trap = number
        uc.emu_stop()

    def text(self, address):
        out = b''
        while address and b'\0' not in out:
            out += bytes(self.uc.mem_read(address + len(out), 64))
        return out.split(b'\0')[0].decode(errors='replace')

    def call(self, name):
        uc = self.uc
        uc.reg_write(UC_ARM64_REG_SP, STACK + STACK_SIZE - 0x100)
        uc.reg_write(UC_ARM64_REG_X29, 0)
        uc.reg_write(UC_ARM64_REG_LR, STOP)
        self.trap = None
        try:
            uc.emu_start(self.elf.symbols[name], STOP)
        except UcError as e:
            raise RuntimeError(f'{name}: {e} at pc {uc.reg_read(UC_ARM64_REG_PC):#x}, lr {uc.reg_read(UC_ARM64_REG_LR):#x}; '
                               + ' '.join(self.messages[-5:]))
        if self.trap is not None or uc.reg_read(UC_ARM64_REG_PC) != STOP:
            raise RuntimeError(f'{name}: trap {self.trap} at pc {uc.reg_read(UC_ARM64_REG_PC):#x}, '
                               f'lr {uc.reg_read(UC_ARM64_REG_LR):#x}; ' + ' '.join(self.messages[-5:]))

    def heap(self):
        self.call('emu_heap_used')
        return self.uc.reg_read(UC_ARM64_REG_X0)

    def compile(self, glsl, stage):
        """(DKSH or None, log)"""
        request = self.elf.symbols['emu_request']
        self.uc.mem_write(INPUT, glsl + b'\0')
        self.uc.mem_write(request, struct.pack('<Qq', INPUT, stage))
        self.call('emu_compile')
        image, size, log = struct.unpack('<QQQ', self.uc.mem_read(request + 16, 24))
        return (bytes(self.uc.mem_read(image, size)) if image and size else None), (self.text(log) if log else '')


def read_tasks(path):
    d = open(path, 'rb').read()
    magic, version, count, _ = struct.unpack_from('<4I', d, 0)
    if magic != 0x54314846 or version != 1:
        sys.exit(f'{path}: not a task file of fh1_variants')
    at = 16
    for _ in range(count):
        key, stage, size = struct.unpack_from('<QII', d, at)
        yield key, stage, d[at + 16:at + 16 + size]
        at += 16 + size + 1


def adapt(text):
    """The changes fh1_dk_uam2.cpp makes to the GLSL (Adaptar)."""
    text = text.replace(b'#extension GL_ARB_bindless_texture : require\n', b'', 1)
    if b'dk_h2op' in text:
        source = open(os.path.join(ROOT, 'src/renderer/fh1_dk_uam2_glsl.h'), encoding='utf-8').read()
        body = re.search(r'kGlslH2op\[\] = R"\((.*?)\)";', source, re.S).group(1).encode()
        at = text.index(b'\n', text.index(b'#version')) + 1
        text = text[:at] + body + text[at:]
    return text


def worker(elf, tasks_path, part, queue, results, limit):
    tasks = list(read_tasks(tasks_path))[:limit]
    done = {}
    if os.path.exists(part):  # {u64 key, u32 size, u32 0, bytes}; size 0: it did not compile
        d = open(part, 'rb').read()
        at = 0
        while at + 16 <= len(d):
            key, size, _ = struct.unpack_from('<QII', d, at)
            if at + 16 + size > len(d):
                break
            done[key] = True
            at += 16 + size
        with open(part, 'r+b') as f:
            f.truncate(at)
    compiler = Compiler(elf)
    with open(part, 'ab') as out:
        while True:
            first = queue.get()
            if first is None:
                break
            for key, stage, text in tasks[first:first + 8]:
                if key in done:
                    results.put((key, None, 0, ''))
                    continue
                start = time.time()
                try:
                    dksh, log = compiler.compile(adapt(text), stage)
                except RuntimeError as e:
                    dksh, log = None, str(e)
                    compiler = Compiler(elf)  # its state is unknown now
                if dksh is not None:
                    out.write(struct.pack('<QII', key, len(dksh), 0) + dksh)
                    out.flush()
                results.put((key, len(dksh) if dksh else -1, time.time() - start, log))
            if compiler.heap() > 600 << 20:
                compiler = Compiler(elf)
    results.put(None)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('tasks')
    p.add_argument('out')
    p.add_argument('--elf', required=True)
    p.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) - 2))
    p.add_argument('--limit', type=int)
    p.add_argument('--resume')
    a = p.parse_args()
    revision = re.search(r'kRevisionGlsl\s*=\s*(\d+)',
                         open(os.path.join(ROOT, 'src/renderer/fh1_dk_glsl.h'), encoding='utf-8').read()).group(1)
    version = Compiler(a.elf).version
    identity = f'{version}; NAK_DEBUG={NAK_DEBUG}; GLSL revision {revision}'
    # The parts belong to one compiler and one task list.
    folder = a.resume or os.path.join(os.path.dirname(os.path.abspath(a.out)), 'parts')
    folder = os.path.join(folder, hashlib.sha256(identity.encode()).hexdigest()[:12])
    os.makedirs(folder, exist_ok=True)
    tasks = list(read_tasks(a.tasks))[:a.limit]
    print(f'{identity}\n{len(tasks)} shaders, {a.jobs} jobs, parts in {folder}', flush=True)
    have = {}

    def load():
        for name in sorted(os.listdir(folder)):
            d = open(os.path.join(folder, name), 'rb').read()
            at = 0
            while at + 16 <= len(d):
                key, size, _ = struct.unpack_from('<QII', d, at)
                if at + 16 + size > len(d):
                    break
                have[key] = d[at + 16:at + 16 + size]
                at += 16 + size

    load()
    pending = [i for i in range(0, len(tasks), 8) if any(t[0] not in have for t in tasks[i:i + 8])]
    print(f'{len(have)} already compiled', flush=True)
    start, count, failed = time.time(), 0, []
    if pending:
        queue, results = multiprocessing.Queue(), multiprocessing.Queue()
        for i in pending:
            queue.put(i)
        # The parts already there are read by every job, so nothing is compiled twice.
        merged = os.path.join(folder, 'merged.bin')
        with open(merged + '.tmp', 'wb') as f:
            for key, dksh in have.items():
                f.write(struct.pack('<QII', key, len(dksh), 0) + dksh)
        jobs = []
        for name in os.listdir(folder):
            if name.startswith('job'):
                os.remove(os.path.join(folder, name))
        os.replace(merged + '.tmp', merged)
        for j in range(a.jobs):
            queue.put(None)
            jobs.append(multiprocessing.Process(target=worker, args=(
                a.elf, a.tasks, os.path.join(folder, f'job{j}.bin'), queue, results, a.limit)))
            jobs[-1].start()
        running, shown = len(jobs), time.time()
        while running:
            try:
                r = results.get(timeout=5)
            except Exception:
                if not any(j.is_alive() for j in jobs):
                    break
                continue
            if r is None:
                running -= 1
                continue
            key, size, _, log = r
            count += 1
            if size == -1 and key not in have:
                failed.append((key, log))
                if len(failed) <= 5:
                    print(f'{key:016X} does not compile: {log[:600]}', flush=True)
            if time.time() - shown > 30:
                shown = time.time()
                print(f'{count} of {8 * len(pending)} in {shown - start:.0f} s, {len(failed)} failed', flush=True)
        for j in jobs:
            j.join()
        load()
    entries = sorted((key, have[key]) for key in {t[0] for t in tasks} if key in have)
    table, data = b'', bytearray()
    for key, dksh in entries:
        table += struct.pack('<QIIII', key, 0, 0, len(dksh), 0)
        data += dksh + b'\0' * (-len(dksh) % 4)
    body = table + bytes(data)
    header = struct.pack('<4sIQIIQ', b'NFDK', 2, xxhash.xxh3_64_intdigest(identity.encode()), len(entries), 0,
                         xxhash.xxh3_64_intdigest(body))
    with open(a.out, 'wb') as f:
        f.write(header + body)
    print(f'{a.out}: {len(entries)} of {len(tasks)} shaders, {len(body) / 1048576:.1f} MB, {time.time() - start:.0f} s; '
          f'{len(failed)} failed')
    return 1 if len(entries) != len({t[0] for t in tasks}) else 0


if __name__ == '__main__':
    sys.exit(main())
