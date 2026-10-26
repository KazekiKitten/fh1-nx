#!/usr/bin/env python3
"""Routes the generated direct calls of the functions FH1-nx overrides (app/src/fh1_guest_fixes.cpp) through their
weak names, as ShiftGlue's generator does for the addresses in its host_overridden_functions list: it calls the
strong `__imp__sub_X` directly otherwise (directCallsBypassThunk), and a host `sub_X` is never reached from guest
code. Rewriting the call sites equals regenerating with those addresses in the list. Idempotent; app/CMakeLists.txt
runs it at configure time.

    route_host_overrides.py <generated tree> <hex address> ...
"""
import pathlib
import re
import sys


def main():
    tree = pathlib.Path(sys.argv[1])
    names = ['sub_' + a.upper() for a in sys.argv[2:]]
    patron = re.compile(r'\b__imp__(' + '|'.join(names) + r')\b(?=\(ctx, base\)|\))')
    for fuente in sorted(tree.glob('*_recomp.*.cpp')):
        texto = fuente.read_text()
        # Leaves the strong definitions alone: only calls ("(ctx, base)") and tail calls ("REX_TAIL_CALL(...)").
        nuevo = patron.sub(r'\1', texto)
        if nuevo != texto:
            fuente.write_text(nuevo)
            print(f'route_host_overrides: {fuente.name}')


if __name__ == '__main__':
    main()
