#!/usr/bin/env python3
"""Builds ppc_forms_test.cpp for the Switch 2's CPU and runs it on the PC in Unicorn.

    python tools/switch2/tests/run_ppc_forms_test.py --sdk <SDK checkout> [--devkitpro C:/devkitPro]
"""
import argparse
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'switch2', 'shaders'))
from ampere_shaders import STACK, STACK_SIZE, STOP, Elf  # noqa: E402
from unicorn import UC_ARCH_ARM64, UC_MODE_ARM, UC_PROT_ALL, Uc  # noqa: E402
from unicorn.arm64_const import (UC_ARM64_REG_CPACR_EL1, UC_ARM64_REG_LR, UC_ARM64_REG_PC, UC_ARM64_REG_SP,  # noqa: E402
                                 UC_ARM64_REG_X0, UC_CPU_ARM64_MAX)

p = argparse.ArgumentParser()
p.add_argument('--sdk', required=True)
p.add_argument('--devkitpro', default='C:/devkitPro')
a = p.parse_args()
out = os.path.join(ROOT, 'out', 'switch2', 'tests')
os.makedirs(out, exist_ok=True)
elf_path = os.path.join(out, 'ppc_forms_test.elf')
suffix = '.exe' if os.name == 'nt' else ''
include = [f'-I{a.sdk}/include', f'-isystem{a.sdk}/thirdparty/simde', f'-isystem{a.sdk}/thirdparty/fmt/include',
           f'-isystem{a.sdk}/thirdparty/spdlog/include']
subprocess.run([f'{a.devkitpro}/devkitA64/bin/aarch64-none-elf-g++{suffix}', '-std=c++23', '-O3',
                '-mcpu=cortex-a78c+crypto', '-ffp-contract=off', '-fno-strict-aliasing', '-mearly-ra=none', '-fno-exceptions',
                '-D__SWITCH__', '-D__SWITCH2__', '-w', *include, os.path.join(HERE, 'ppc_forms_test.cpp'), '-nostartfiles',
                '-static', '-no-pie', '-Wl,-Ttext=0x10000', '-Wl,-e,run_tests', '-Wl,--gc-sections',
                '-Wl,--unresolved-symbols=ignore-all', '-o', elf_path], check=True)
elf = Elf(elf_path)
uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
uc.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
low = min(v for v, _, _ in elf.segments) & ~0xFFFF
high = (max(v + m for v, _, m in elf.segments) + 0xFFFF) & ~0xFFFF
uc.mem_map(low, high - low, UC_PROT_ALL)
for address, data, _ in elf.segments:
    uc.mem_write(address, data)
uc.mem_map(STACK, STACK_SIZE)
uc.mem_map(STOP, 0x1000, UC_PROT_ALL)
uc.reg_write(UC_ARM64_REG_CPACR_EL1, 3 << 20)
uc.reg_write(UC_ARM64_REG_SP, STACK + STACK_SIZE - 0x100)
uc.reg_write(UC_ARM64_REG_LR, STOP)
uc.emu_start(elf.symbols['run_tests'], STOP)
if uc.reg_read(UC_ARM64_REG_PC) != STOP:
    sys.exit(f'stopped at {uc.reg_read(UC_ARM64_REG_PC):#x}')
bad = uc.reg_read(UC_ARM64_REG_X0)
checks, = struct.unpack('<Q', uc.mem_read(elf.symbols['g_checks'], 8))
print(f'{checks} checks, {bad} differences')
if bad:
    first = struct.unpack('<6Q', uc.mem_read(elf.symbols['g_first'], 48))
    sys.exit('first: test %d, got %#x, want %#x, inputs %#x %#x %#x' % first)
