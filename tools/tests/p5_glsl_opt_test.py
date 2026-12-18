#!/usr/bin/env python3
"""Host test for the p5 GLSL optimization passes (fetchspec 16-slot, txqfold, deadbranch, tapsplit)."""
import os
import re
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_glsl_opt as opt  # noqa: E402

UAM = os.path.join(ROOT, 'out', 'host', 'uam', 'uam')


def uam_stats(src, stage, defs=''):
    nl = src.find('\n') + 1
    full = src[:nl] + defs + src[nl:]
    with tempfile.NamedTemporaryFile(suffix='.glsl', mode='w', delete=False) as tf:
        tf.write(full)
        p = tf.name
    outp = p + '.dksh'
    try:
        r = subprocess.run([UAM, '-s', stage, '-o', outp, p], capture_output=True, text=True)
        assert r.returncode == 0, f'uam failed ({stage}):\n{r.stderr}'
        data = open(outp, 'rb').read()
        _, _, _, code_sz, progs_off, _ = struct.unpack_from('<4sIIIII', data, 0)
        _, _, gprs, _, _, scratch = struct.unpack_from('<IIIIII', data, progs_off)
        return code_sz, gprs, scratch
    finally:
        if os.path.exists(p):
            os.unlink(p)
        if os.path.exists(outp):
            os.unlink(outp)


def test_fetchspec_ids_match_cpp():
    cpp = open(os.path.join(ROOT, 'src', 'renderer', 'fh1_dk_dibujos.cpp'), encoding='utf-8').read()
    assert 'k < 12 ? (920u + k) : (933u + (k - 12u))' in cpp, 'fh1_dk_dibujos.cpp ID mapping drifted'
    for k in range(16):
        expected = (920 + k) if k < 12 else (933 + (k - 12))
        assert opt._fetchspec_id(k) == expected
    # Synthetic VS using only bound_fetch[4] and bound_fetch[13] (no slot 0!)
    src = ('#version 460\n'
           'layout(binding=15, std430) readonly buffer B { uint _m0[]; } g_DkAddressWindow;\n'
           'void main()\n{\n'
           '    uint a = g_UboShared.v[70u].w & 63u;\n'
           '    uint b = g_UboShared.v[79u].w & 63u;\n'
           '}\n')
    out1 = opt.pass_fetchspec(src)
    assert 'SPIRV_CROSS_CONSTANT_ID_924' in out1
    assert 'SPIRV_CROSS_CONSTANT_ID_934' in out1
    assert 'SPIRV_CROSS_CONSTANT_ID_920' not in out1
    assert 'DK_FETCH_TYPE4 & 63u' in out1
    assert 'DK_FETCH_TYPE13 & 63u' in out1
    # Must be idempotent
    out2 = opt.pass_fetchspec(out1)
    assert out2 == out1, 'pass_fetchspec is not idempotent'


def test_txqfold_safety():
    # Non-zero runtime variable must NOT be folded
    rt = ('#version 460\nvoid main()\n{\n'
          '    uint _10 = (g_UboShared.v[0u].x >> 26u) & 7u;\n'
          '    vec2 _11 = vec2(dk_sel((_10 == 1u), 0.666666686534881591796875, (dk_sel((_10 == 2u), 1.5, '
          '(dk_sel((_10 == 3u), 2.0, (dk_sel((_10 == 4u), 3.0, (dk_sel((_10 == 5u), 4.0, (dk_sel((_10 == 6u), 6.0, '
          '(dk_sel((_10 == 7u), 1.33333337306976318359375, 1.0))))))))))))));\n'
          '}\n')
    assert opt.pass_txqfold(rt) == rt
    # Constant 0u must fold
    ct = rt.replace('g_UboShared.v[0u].x', '0u')
    out = opt.pass_txqfold(ct)
    assert 'vec2 _11 = vec2(1.0);' in out


def test_deadbranch_safety():
    src = ('#version 460\nvoid main()\n{\n'
           '    vec4 _x;\n'
           '    if ((0u & 2147483648u) != 0u)\n'
           '    {\n'
           '        _x = vec4(1.0);\n'
           '    }\n'
           '    else\n'
           '    {\n'
           '        _x = vec4(2.0);\n'
           '    }\n'
           '    if ((g_UboShared.v[1u].x & 2147483648u) != 0u)\n'
           '    {\n'
           '        _x = vec4(3.0);\n'
           '    }\n'
           '}\n')
    out = opt.pass_deadbranch(src)
    assert 'vec4(1.0)' not in out
    assert 'vec4(2.0)' in out
    assert 'vec4(3.0)' in out


def test_tapsplit_parity_guard():
    # Wrong parity (.xzy on _a without matching outer .xzy) must be rejected
    aliases = {'_1': ('_t1', 'xzy'), '_2': ('_t2', 'xyz')}
    assert not opt._verify_xzy_sum_of_squares('(_1 * _1) + (_2 * _2)', aliases)
    # Matching parity must pass
    aliases_ok = {'_1': ('_t1', 'xzy'), '_2': ('_t2', 'xyz')}
    assert opt._verify_xzy_sum_of_squares('((_1 * _1) + (_2 * _2).xzy).xzy', aliases_ok)


def test_real_shaders_with_uam():
    p4_dir = os.path.join(ROOT, '.local', 'shaders', 'deko3d2', 'glsl_p4')
    if not os.path.isdir(p4_dir) or not os.path.isfile(UAM):
        print('p5_glsl_opt_test: skipping uam checks (missing glsl_p4 or uam)')
        return
    # 1. Monster 117KB skinned VS
    vs_src = open(os.path.join(p4_dir, 'vs_A9796366F97EF843.glsl'), encoding='utf-8').read()
    vs_opt = opt.optimise(vs_src, 'fetchspec', 'vert')
    assert 'SPIRV_CROSS_CONSTANT_ID_924' in vs_opt
    c0, g0, _ = uam_stats(vs_src, 'vert')
    defs = ''.join(f'#define SPIRV_CROSS_CONSTANT_ID_{opt._fetchspec_id(k)} 27u\n' for k in range(16))
    c1, g1, s1 = uam_stats(vs_opt, 'vert', defs)
    print(f'  vs_A9796366F97EF843: {c0}B/{g0}g -> {c1}B/{g1}g (scratch={s1})')
    assert c1 <= c0 // 5 and g1 <= 44 and s1 == 0

    # 2. 16-tap blur PS
    ps_src = open(os.path.join(p4_dir, 'ps_3290EE18EEC71B83.glsl'), encoding='utf-8').read()
    ps_opt = opt.optimise(ps_src, 'txqfold,deadbranch,tapsplit', 'frag')
    assert '_dk_tap_rgb' in ps_opt
    defs_ps = '#define SPIRV_CROSS_CONSTANT_ID_903 8u\n#define SPIRV_CROSS_CONSTANT_ID_908 1u\n'
    c0, g0, _ = uam_stats(ps_src, 'frag', defs_ps)
    c1, g1, s1 = uam_stats(ps_opt, 'frag', defs_ps)
    print(f'  ps_3290EE18EEC71B83: {c0}B/{g0}g -> {c1}B/{g1}g (scratch={s1})')
    assert g0 >= 60 and g1 <= 30 and s1 == 0

    # 3. Dead-branch PS
    ps_db = open(os.path.join(p4_dir, 'ps_F3A8FAE54D6A1BBB.glsl'), encoding='utf-8').read()
    ps_db_opt = opt.optimise(ps_db, 'txqfold,deadbranch,tapsplit', 'frag')
    assert '(0u & 2147483648u)' not in ps_db_opt
    assert 'texture(dk_tex_b3, _214.xyz)' in ps_db_opt
    uam_stats(ps_db_opt, 'frag', defs_ps)


if __name__ == '__main__':
    test_fetchspec_ids_match_cpp()
    test_txqfold_safety()
    test_deadbranch_safety()
    test_tapsplit_parity_guard()
    test_real_shaders_with_uam()
    print('p5_glsl_opt_test: PASS')
