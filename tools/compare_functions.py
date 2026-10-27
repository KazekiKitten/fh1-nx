#!/usr/bin/env python3
"""Compares recompiled functions between two Switch builds: instructions, memory accesses and FPCR writes per function.

Used to choose config/rexglue/analysis/fh1-nx-hot.toml's list: a function is worth specialising when its arm64 code
gets shorter without more memory accesses (Pinyon Shift's NN-5.1 rule).

  python3 tools/compare_functions.py OLD.elf NEW.elf sub_8300D580 sub_82FB76C0 ...
  python3 tools/compare_functions.py OLD.elf NEW.elf --toml config/rexglue/analysis/fh1-nx-hot.toml

Counts are static (the whole body, not the hot loop), so a function whose hot path is a small part of it can mislead.
"""

import argparse
import re
import subprocess
import sys

OBJDUMP = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-objdump"
NM = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm"
MEMORY = re.compile(r"^(ld|st)[a-z0-9]*$")


def symbols(elf):
    table = {}
    out = subprocess.run([NM, "-S", elf], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[3].startswith("__imp__sub_"):
            table[parts[3][len("__imp__"):]] = (int(parts[0], 16), int(parts[1], 16))
    return table


def counts(elf, start, size):
    out = subprocess.run([OBJDUMP, "-d", "--no-show-raw-insn", f"--start-address={start:#x}",
                          f"--stop-address={start + size:#x}", elf], capture_output=True, text=True, check=True).stdout
    total = memory = fpcr = calls = 0
    for line in out.splitlines():
        m = re.match(r"\s+[0-9a-f]+:\s+(\S+)\s*(.*)", line)
        if not m:
            continue
        op, args = m.group(1), m.group(2)
        total += 1
        if MEMORY.match(op):
            memory += 1
        if op == "msr" and "fpcr" in args:
            fpcr += 1
        if op in ("bl", "blr"):
            calls += 1
    return total, memory, fpcr, calls


def main():
    p = argparse.ArgumentParser()
    p.add_argument("old")
    p.add_argument("new")
    p.add_argument("functions", nargs="*")
    p.add_argument("--toml", help="take the register_locals_functions list of this file")
    a = p.parse_args()
    names = list(a.functions)
    if a.toml:
        text = open(a.toml).read()
        block = re.search(r"register_locals_functions\s*=\s*\[(.*?)\]", text, re.S).group(1)
        names += ["sub_" + h.upper() for h in re.findall(r"0x([0-9A-Fa-f]{8})", block)]
    old, new = symbols(a.old), symbols(a.new)
    print(f"{'function':14} {'insns old':>9} {'new':>6} {'%':>6} {'mem old':>8} {'new':>6} {'fpcr':>9} {'calls':>5}  verdict")
    for name in names:
        if name not in old or name not in new:
            print(f"{name:14} missing")
            continue
        o = counts(a.old, *old[name])
        n = counts(a.new, *new[name])
        change = 100.0 * (n[0] - o[0]) / o[0]
        keep = n[0] <= o[0] * 0.97 and n[1] <= o[1]
        print(f"{name:14} {o[0]:9} {n[0]:6} {change:+6.1f} {o[1]:8} {n[1]:6} {o[2]:4}->{n[2]:<4} {n[3]:5}  "
              f"{'keep' if keep else 'drop'}")


if __name__ == "__main__":
    sys.exit(main())
