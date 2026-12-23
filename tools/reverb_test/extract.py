#!/usr/bin/env python3
"""Copies the generated bodies of the named functions out of the generated tree into one file for the host tests of
the hand-written natives (tools/reverb_test/run.sh), with declarations of everything they call.

    extract.py <generated/default> <output .inc> sub_X ...
"""
import pathlib
import re
import sys


def main():
    arbol, salida = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    nombres = sys.argv[3:]
    cuerpos = {}
    for fuente in sorted(arbol.glob('*_recomp.*.cpp')):
        texto = fuente.read_text()
        for nombre in nombres:
            m = re.search(r'^DEFINE_REX_FUNC\(' + nombre + r'\) \{\n.*?^\}\n', texto, re.S | re.M)
            if m:
                cuerpos[nombre] = re.sub(r'\bREX_INL\((sub_[0-9A-F]{8})\)', r'__imp__\1', m.group(0))
    faltan = [n for n in nombres if n not in cuerpos]
    if faltan:
        sys.exit(f'not found: {faltan}')
    llamadas = set()
    for cuerpo in cuerpos.values():
        llamadas |= set(re.findall(r'\b((?:__imp__|ieee_)?sub_[0-9A-F]{8}|rexcrt_\w+)\(ctx, base\)', cuerpo))
        llamadas |= set(re.findall(r'REX_TAIL_CALL\(((?:__imp__|ieee_)?sub_[0-9A-F]{8}|rexcrt_\w+)\)', cuerpo))
    declaraciones = ''.join(f'extern "C" REX_FUNC({n});\n' for n in sorted(llamadas))
    salida.write_text(declaraciones + ''.join(cuerpos[n] for n in nombres))


if __name__ == '__main__':
    main()
