#!/usr/bin/env python3
"""Every function the host code replaces must still be reached through its weak name.

A generated call `__imp__sub_X(ctx, base)` goes straight to the recompiled function: a host `sub_X` for it links
without a word and never runs. The replaced functions are the strong `sub_` symbols of the app's own objects, so this
needs a build folder whose app objects are built (2026-12-24: 21 of Title Update 4's 87 replacements were in no list).

    check_overrides.py <build folder>/CMakeFiles/<target>.dir <generated tree>     exit 1 and the names if any
"""
import os
import pathlib
import re
import subprocess
import sys

CALL = re.compile(r'\b__imp__(sub_[0-9A-F]{8})\b(?=\(ctx, base\)|\))|\bREX_INL\((sub_[0-9A-F]{8})\)')


def bypassed(text, replaced):
    return {m.group(1) or m.group(2) for m in CALL.finditer(text)} & replaced


def main():
    assert bypassed('\t__imp__sub_82000000(ctx, base);\n\tREX_TAIL_CALL(__imp__sub_82000004);\n'
                    '\tREX_INL(sub_82000008)(ctx, base);\n\tsub_8200000C(ctx, base);\n',
                    {'sub_82000000', 'sub_82000004', 'sub_82000008', 'sub_8200000C'}) == {
                        'sub_82000000', 'sub_82000004', 'sub_82000008'}
    objects = [str(p) for p in pathlib.Path(sys.argv[1]).rglob('*') if p.suffix in ('.o', '.obj')]
    nm = os.path.join(os.environ.get('DEVKITPRO', '/opt/devkitpro'), 'devkitA64', 'bin', 'aarch64-none-elf-nm')
    symbols = subprocess.run([nm, '--defined-only', *objects], capture_output=True, text=True, check=True).stdout
    replaced = set(re.findall(r' T (sub_[0-9A-F]{8})$', symbols, re.M))
    if not replaced:
        sys.exit(f'check_overrides: no replaced function in the {len(objects)} objects of {sys.argv[1]} '
                 '(LTO objects have no symbols nm reads: use a build without LTO)')
    found = {}
    for path in sorted(pathlib.Path(sys.argv[2]).glob('*_recomp.*.cpp')):
        for name in bypassed(path.read_text(), replaced):
            found.setdefault(name, []).append(path.name)
    for name, files in sorted(found.items()):
        print(f'check_overrides: {name} is replaced but called directly in {", ".join(files[:3])}')
    print(f'check_overrides: {len(replaced)} replaced functions, {len(found)} bypassed')
    sys.exit(bool(found))


if __name__ == '__main__':
    main()
