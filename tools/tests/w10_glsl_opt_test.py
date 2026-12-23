#!/usr/bin/env python3
"""Host test for the w10 GLSL passes: each one on a positive and a negative case, uam's code of the old and the new text
run on the same random inputs (glsl_ir_diff.py). Needs the host uam (FH1NX_UAM or out/host/uam/uam)."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import glsl_ir_diff as diff  # noqa: E402
import deko3d_glsl_opt as opt  # noqa: E402


def same(old, new, stage):
    bad, finite = diff.differences(old, new, stage)
    assert not bad and finite, (bad[:3], finite)


def blocks(text, stage):
    return len(diff.program(diff.uam_ir(text, stage))[1])


VS = '''#version 460
#define DK_FETCH_TYPE0 %su
layout(location = 0) in vec4 a0;
layout(location = 0) out vec4 o0;
void main()
{
    uint v = floatBitsToUint(a0.x);
    vec4 r;
    switch (DK_FETCH_TYPE0 & 63u)
    {
        case 6u:
        {
            float x;
            do
            {
                if ((DK_FETCH_TYPE0 & 64u) != 0u)
                {
                    int s = int(v << 24u) >> 24;
                    if ((DK_FETCH_TYPE0 & 128u) != 0u)
                    {
                        x = float(s);
                        break;
                    }
                    x = max(float(s) * 0.5, -1.0);
                    break;
                }
                x = float(v & 255u);
                break;
            } while(false);
            r = vec4(x);
            break;
        }
        case 7u:
        case 9u:
        {
            r = unpackHalf2x16(v).xyxy;
            %s
        }
        default:
        {
            r = a0 * a0.y;
            break;
        }
    }
    gl_Position = r;
    o0 = r * a0.z + a0.w;
}
'''


def test_switchif():
    for kind in (6, 6 | 64, 6 | 64 | 128, 7, 9, 5):
        old = VS % (kind, 'break;')
        new = opt.optimise(old, 'switchif,dowhile', 'vert')
        assert 'switch' not in new and 'while' not in new
        same(old, new, 'vert')
        assert blocks(new, 'vert') <= blocks(old, 'vert')
    assert blocks(new, 'vert') < blocks(old, 'vert')
    # fall-through: stays a switch
    old = VS % (7, '')
    assert 'switch' in opt.optimise(old, 'switchif,dowhile', 'vert')
    # a break the nesting cannot place (an if with an else): the do stays
    old = 'void main()\n{\n    do\n    {\n        if (a)\n        {\n            if (b)\n            {\n                break;\n' \
          '            }\n            else\n            {\n                c = 1;\n            }\n            break;\n        }\n' \
          '        c = 2;\n    } while(false);\n}\n'
    assert opt.pass_dowhile(old) == old


PS = '''#version 460
layout(binding = 1, std140) uniform P { vec4 v[256]; } g_UboPixel;
layout(binding = 2, std140) uniform S { uvec4 v[85]; } g_UboShared;
layout(location = 0) in vec4 a0;
layout(location = 0) out vec4 o0;
float dk_sel(bool c, float a, float b) { return c ? a : b; }
void main()
{
    float _65 = 3.4028234663852886e+38;
    float _66 = -_65;
%s
}
'''


def test_faceabs():
    e = '(gl_FragCoord.xy - vec2(0.5)) * vec2(dk_sel(gl_FrontFacing, 1.0, (-1.0)), 1.0)'
    old = PS % f'    o0 = abs(vec4({e}, _65, _66).xy).xyxy * a0;'
    new = opt.pass_faceabs(old)
    assert 'gl_FrontFacing' not in new
    same(old, new, 'frag')
    # the sign is used
    old = PS % f'    o0 = vec4({e}, _65, _66).xyxy;'
    assert opt.pass_faceabs(old) == old


def test_diff_sees_a_change():
    old = '#version 460\nlayout(location = 0) in vec4 a;\nlayout(location = 0) out vec4 o;\n' \
          'void main()\n{\n    gl_Position = a;\n    precise vec4 t = a * a.x;\n    o = t + a.y;\n}\n'
    assert diff.differences(old, old.replace('precise ', ''), 'vert')[0], 'a new fused multiply-add must show'


if __name__ == '__main__':
    for name, fn in sorted(globals().items()):
        if name.startswith('test_'):
            fn()
            print('ok', name)
