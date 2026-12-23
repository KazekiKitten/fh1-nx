#!/usr/bin/env python3
"""uam patches 20 to 26 on small shaders: OLD_UAM and NEW_UAM give the same outputs, the new code has the shorter form and
waits for every result. Needs numpy: python3 tools/tests/uam_exact_forms_test.py OLD_UAM NEW_UAM"""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import uam_hazards
import uam_ir_equiv

HEAD = '''#version 460
layout(location = 0) in vec4 v;
layout(location = 0) out vec4 o;
layout(binding = 0) uniform sampler2D s;
layout(binding = 0, std140) uniform U { vec4 c[8]; uvec4 k[4]; };
'''
KEPT = 'the same IR'
# (patch, body, an IR text the old code has and the new has not)
CASES = [
    (20, 'vec4 r = v; uint n = k[0].x; switch (n) { case 0u: r.x = 1.0; case 1u: r.y += c[0].x; break; '
         'case 2u: r.z = 2.0; break; default: r = c[2]; } o = r;', 'prebreak'),
    # a break under a float compare stays: Mesa would invert it, wrong for a NaN
    (20, 'vec4 r = v; do { if (v.x > c[0].x) { r = c[1]; break; } r.y = 4.0; } while (false); o = r;', KEPT),
    (21, 'o = vec4(mix(c[1].y, c[0].x, v.x > 0.0), mix(v.w, c[0].z, !(v.y > 0.0)), mix(v.y, v.x, k[1].x == k[2].y), '
         'mix(c[3].x, v.z, (floatBitsToUint(v.x) >> 16u) == (floatBitsToUint(v.y) >> 16u)));', 'set '),
    (22, 'float a = clamp(1.0 / v.x, -3.4028234663852886e+38, 3.4028234663852886e+38); '
         'o = vec4(a * v.y, a * v.z, max(a, v.w), a);', ' 0x7f7fffff'),
    (23, 'float a = clamp(1.0 / v.x, -3.4028234663852886e+38, 3.4028234663852886e+38); '
         'o = vec4(clamp((v.y - c[0].x) * a, 0.0, 1.0));', 'min ftz'),
    (24, 'vec2 t = vec2(textureSize(s, 0)); ivec2 i = ivec2(t) - 1; o = texelFetch(s, min(ivec2(k[0].xy), i), 0);',
     'cvt ftz s32 rz %r'),
    (25, 'o = mix(v, c[0], greaterThan(-abs(c[1]), vec4(0.0)));', 'neg abs'),
]


def main():
    old, new = sys.argv[1:3]
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for n, (patch, body, gone) in enumerate(CASES):
            text = HEAD + 'void main() { ' + body + ' }\n'
            a, b = (uam_ir_equiv.ir_of(u, text) for u in (old, new))
            same, detail = uam_ir_equiv.compare_irs(a, b)
            src, out = os.path.join(tmp, 'x.glsl'), os.path.join(tmp, 'x.dksh')
            open(src, 'w').write(text)
            subprocess.run([new, '-s', 'frag', '-o', out, src], check=True,
                           env=dict(os.environ, UAM_BANJO_FLAGS=str(uam_ir_equiv.FLAGS)))
            hazards = uam_hazards.check(open(out, 'rb').read())[0]
            form = gone in a and gone not in b or gone == KEPT and a == b
            print('patch', patch, 'case', n, detail, '' if form else 'FORM KEPT', hazards or '')
            bad += not same or not form or bool(hazards)
    print('FAILED' if bad else 'PASSED')
    return bad


if __name__ == '__main__':
    sys.exit(main())
