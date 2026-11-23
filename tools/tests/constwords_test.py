#!/usr/bin/env python3
"""The constwords pass (tools/deko3d_glsl_opt.py) folds the shared block's words that RenderDk::Dibujar never writes, so its
byte ranges must stay outside every range the renderer writes (kRangosCompartidas, kRangosVentana in
src/renderer/fh1_dk_dibujos.cpp), and the two words it folds by value must still be written with those values.

    python3 tools/tests/constwords_test.py
"""
import importlib.util
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.argv = ['x']
spec = importlib.util.spec_from_file_location('opt', os.path.join(ROOT, 'tools', 'deko3d_glsl_opt.py'))
opt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(opt)
src = open(os.path.join(ROOT, 'src', 'renderer', 'fh1_dk_dibujos.cpp'), encoding='utf-8').read()


def ranges(name):
    m = re.search(r'constexpr uint32_t %s\[\]\[2\] = \{(.*?)\};' % name, src, re.S)
    assert m, name
    return [(int(a), int(b)) for a, b in re.findall(r'\{(\d+),\s*(\d+)\}', m.group(1))]


written = ranges('kRangosCompartidas') + ranges('kRangosVentana')
fallos = 0
for a, b in opt.CONSTWORDS_ZERO:
    for c, d in written:
        if a < d and c < b:
            print('FAIL: constwords range', (a, b), 'overlaps the written range', (c, d))
            fallos += 1
# v[35].x and .y (bytes 560-567): the fetch data's address, assigned 0 by Dibujar; v[83].w (byte 1340): FLT_MAX.
for needle in ('compartidas[kPalabraDatosFetch] = 0;', 'compartidas[kPalabraDatosFetch + 1] = 0;',
               'std::numeric_limits<float>::max()'):
    if needle not in src:
        print('FAIL: Dibujar no longer has', needle)
        fallos += 1
# v[65].xyz (bytes 1040-1051): only kPalabraTeselado + 3 (vmin) is ever assigned; v[60].xy (960-967): nothing is.
usos = re.findall(r'kPalabraTeselado[^;\n]*', src)
for u in usos:
    if not re.match(r'kPalabraTeselado( \+ 3\b| = 1040 / 4)', u) and 'EnRangos' not in u:
        print('FAIL: Dibujar uses', u)
        fallos += 1
if re.search(r'kPalabra\w+ = (960|964) / 4', src):
    print('FAIL: a word at byte 960 or 964 is named')
    fallos += 1
assert re.search(r'kPalabraDatosFetch = 560 / 4', src) and re.search(r'kPalabraFltMax = 1340 / 4', src)

# What the pass does.
t = ('uint a = g_UboShared.v[3u].y & 67108863u;\nuint b = g_UboShared.v[33u].x;\nuint c = g_UboShared.v[35u].x + 4u;\n'
     'uint e = g_UboShared.v[35u].z;\nfloat f = uintBitsToFloat(g_UboShared.v[83u].w);\nuvec2 g = g_UboShared.v[84u].xy;\n'
     'uint h = g_UboShared.v[_12].x;\nuint i = g_UboShared.v[65u].x + g_UboShared.v[65u].w;\nuint j = g_UboShared.v[60u].z;\n')
o = opt.pass_constwords(t)
want = ('uint a = 0u & 67108863u;\nuint b = g_UboShared.v[33u].x;\nuint c = 0u + 4u;\nuint e = g_UboShared.v[35u].z;\n'
        'float f = 3.4028234663852886e+38;\nuvec2 g = uvec2(0u);\nuint h = g_UboShared.v[_12].x;\nuint i = 0u + g_UboShared.v[65u].w;\n'
        'uint j = g_UboShared.v[60u].z;\n')
if o != want:
    print('FAIL: the pass gave\n' + o)
    fallos += 1
print('%d failures' % fallos if fallos else 'constwords_test: all passed')
sys.exit(1 if fallos else 0)
