#!/usr/bin/env python3
"""localarr2: a running index wraps in a shader with a loop, and nothing changes in one without."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import deko3d_glsl_opt as opt

TEXTO = '''#version 460
void main()
{
    vec3 _9[2] = vec3[](vec3(0.0), vec3(0.0));
%s        _9[_7] = _8.xyz;
        _5 = texture(t, _9[uint(_6)]);
%s}
'''
sin_bucle = opt.optimise(TEXTO % ('', ''), 'localarr2', 'frag')
assert '_9[' not in sin_bucle and '& 1u' not in sin_bucle, sin_bucle
bucle = opt.optimise(TEXTO % ('    for (int i = 0; i < 64; i++)\n    {\n', '    }\n'), 'localarr2', 'frag')
assert 'if (uint((_7) & 1u) == 0u) { _9_0 = _8.xyz; } else if (uint((_7) & 1u) == 1u) { _9_1 = _8.xyz; }' in bucle, bucle
assert '((uint((uint(_6)) & 1u) == 0u) ? _9_0 : _9_1)' in bucle, bucle
print('localarr2_loop_test: PASS')
