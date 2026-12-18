#!/usr/bin/env python3
"""Host test for the p6 GLSL optimization passes (localarr, fltclamp, boundslot)."""
import os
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


def test_localarr_safety():
    # Happy path: literal 0u/1u writes, dynamic read
    src = ('#version 460\nvoid main()\n{\n'
           '    vec3 _184[2] = vec3[](vec3(0.0), vec3(0.0));\n'
           '    _184[0u] = vec3(1.0);\n'
           '    _184[1u].xy = vec2(2.0);\n'
           '    vec3 _r = _184[uint(1.0)];\n'
           '}\n')
    out = opt.pass_localarr(src)
    assert 'vec3 _184_0 = vec3(0.0);' in out
    assert 'vec3 _184_1 = vec3(0.0);' in out
    assert '_184_0 = vec3(1.0);' in out
    assert '_184_1.xy = vec2(2.0);' in out
    assert '((uint(uint(1.0)) == 0u) ? _184_0 : _184_1)' in out
    assert opt.pass_localarr(out) == out  # idempotent

    # Dynamic write must be rejected
    dyn_wr = src.replace('_184[0u] = vec3(1.0);', '_184[k] = vec3(1.0);')
    assert opt.pass_localarr(dyn_wr) == dyn_wr

    # Postfix/prefix ++ on dynamic index must be rejected
    inc_wr = ('#version 460\nvoid main()\n{\n'
              '    float _10[2] = float[](0.0, 1.0);\n'
              '    _10[k]++;\n'
              '    float x = _10[k];\n'
              '}\n')
    assert opt.pass_localarr(inc_wr) == inc_wr
    pre_wr = inc_wr.replace('_10[k]++;', '++_10[k];')
    assert opt.pass_localarr(pre_wr) == pre_wr

    # Whole-array use (passed to function or copied) must be rejected
    whole = ('#version 460\nvoid main()\n{\n'
             '    vec3 _10[2] = vec3[](vec3(0.0), vec3(1.0));\n'
             '    foo(_10);\n'
             '}\n')
    assert opt.pass_localarr(whole) == whole

    # Existing _10_0 name collision must be rejected
    collide = ('#version 460\nvoid main()\n{\n'
               '    vec3 _10_0 = vec3(9.0);\n'
               '    vec3 _10[2] = vec3[](vec3(0.0), vec3(1.0));\n'
               '    vec3 r = _10[k];\n'
               '}\n')
    assert opt.pass_localarr(collide) == collide


def test_fltclamp_safety():
    src = ('#version 460\nvoid main()\n{\n'
           '    float _10 = 3.4028234663852886e+38;\n'
           '    float _11 = -_10;\n'
           '    float a = clamp(inversesqrt(abs(x)), _11, _10);\n'
           '    float b = clamp(log2(clamp(y, 0.0, 1.0)), _11, _10);\n'
           '    float c = clamp(log2(clamp(y, 0.0, 2.0)), _11, _10);\n'
           '    float d = clamp(log2(clamp(y, 0.0, 1.0) + clamp(z, 0.0, 1.0)), _11, _10);\n'
           '    float e = clamp(inversesqrt(abs(x) - 1.0), _11, _10);\n'
           '}\n')
    out = opt.pass_fltclamp(src)
    assert 'float a = min(inversesqrt(abs(x)), _10);' in out
    assert 'float b = max(log2(clamp(y, 0.0, 1.0)), _11);' in out
    # Unsafe cases must stay clamped on both sides
    assert 'float c = clamp(log2(clamp(y, 0.0, 2.0)), _11, _10);' in out
    assert 'float d = clamp(log2(clamp(y, 0.0, 1.0) + clamp(z, 0.0, 1.0)), _11, _10);' in out
    assert 'float e = clamp(inversesqrt(abs(x) - 1.0), _11, _10);' in out
    assert opt.pass_fltclamp(out) == out  # idempotent

    # Reassigned constant must bail out
    mut = src.replace('float a =', '_10 = 1.0;\n    float a =')
    assert opt.pass_fltclamp(mut) == mut


def test_boundslot_cpp_parity_and_safety():
    hdr = open(os.path.join(ROOT, 'src', 'renderer', 'fh1_dk_shaders.h'), encoding='utf-8').read()
    assert 'kConstanteRanurasAtadas = 958' in hdr
    assert 'kConstanteEntradas = 940' in hdr
    src = ('#version 460\n'
           'layout(binding=15, std430) readonly buffer B { uint _m0[]; } g_DkAddressWindow;\n'
           'uvec4 dk_pick_uvec4(uvec4 v, uint i) { return v; }\n'
           'void main()\n{\n'
           '    uint _100 = 576u + (g_UboShared.v[67u].x * 4u);\n'
           '    uint _101 = _100 >> 4u;\n'
           '    uint _102 = (_100 >> 2u) & 3u;\n'
           '    uint _103 = dk_pick_uvec4(g_UboShared.v[_101], uint(_102)) & 3u;\n'
           '}\n')
    out = opt.pass_boundslot(src)
    assert 'SPIRV_CROSS_CONSTANT_ID_958' in out
    assert 'SPIRV_CROSS_CONSTANT_ID_937' in out
    assert 'dk_bound_slot(1u, g_UboShared.v[67u].x)' in out
    assert 'dk_bound_endian(1u, dk_pick_uvec4(g_UboShared.v[_101], uint(_102)) & 3u)' in out
    assert opt.pass_boundslot(out) == out  # idempotent


def test_real_p6_shaders_with_uam():
    p5_dir = os.path.join(ROOT, '.local', 'shaders', 'deko3d2', 'glsl_p5')
    if not os.path.isdir(p5_dir) or not os.path.isfile(UAM):
        print('p6_glsl_opt_test: skipping uam checks (missing glsl_p5 or uam)')
        return
    # 1. localarr eliminates 1,024 B/warp scratch spill
    ps_arr = open(os.path.join(p5_dir, 'ps_5268B55350E075DB.glsl'), encoding='utf-8').read()
    ps_arr_opt = opt.optimise(ps_arr, 'localarr,fltclamp', 'frag')
    c0, g0, s0 = uam_stats(ps_arr, 'frag', '#define SPIRV_CROSS_CONSTANT_ID_903 7u\n')
    c1, g1, s1 = uam_stats(ps_arr_opt, 'frag', '#define SPIRV_CROSS_CONSTANT_ID_903 7u\n')
    print(f'  ps_5268B55350E075DB: {c0}B/{g0}g/scr={s0} -> {c1}B/{g1}g/scr={s1}')
    assert s0 >= 1024 and s1 == 0

    # 2. fltclamp drops PS AF97284F588B1A91 from 33 -> 32 GPRs (100% Maxwell occupancy)
    ps_fc = open(os.path.join(p5_dir, 'ps_AF97284F588B1A91.glsl'), encoding='utf-8').read()
    ps_fc_opt = opt.optimise(ps_fc, 'localarr,fltclamp', 'frag')
    c0, g0, s0 = uam_stats(ps_fc, 'frag', '#define SPIRV_CROSS_CONSTANT_ID_903 7u\n')
    c1, g1, s1 = uam_stats(ps_fc_opt, 'frag', '#define SPIRV_CROSS_CONSTANT_ID_903 7u\n')
    print(f'  ps_AF97284F588B1A91: {c0}B/{g0}g/scr={s0} -> {c1}B/{g1}g/scr={s1}')
    assert g0 == 33 and g1 <= 32 and s1 == 0

    # 3. boundslot: zero overhead at defaults, large shrink when specialized with 958..961 + 937..939
    vs_bs = open(os.path.join(p5_dir, 'vs_E793A9827BEEFBA3.glsl'), encoding='utf-8').read()
    vs_bs_opt = opt.optimise(vs_bs, 'localarr,fltclamp,boundslot', 'vert')
    base_defs = ('#define SPIRV_CROSS_CONSTANT_ID_932 5u\n' +
                 ''.join(f'#define SPIRV_CROSS_CONSTANT_ID_{opt._fetchspec_id(k)} 27u\n' for k in range(8)))
    c0, g0, _ = uam_stats(vs_bs, 'vert', base_defs)
    c_def, g_def, _ = uam_stats(vs_bs_opt, 'vert', base_defs)
    slot_word = 90 | (90 << 8) | (90 << 16) | (90 << 24)
    spec_defs = (base_defs +
                 '#define SPIRV_CROSS_CONSTANT_ID_937 4294967295u\n'
                 '#define SPIRV_CROSS_CONSTANT_ID_938 1431655765u\n'
                 '#define SPIRV_CROSS_CONSTANT_ID_939 1431655765u\n'
                 f'#define SPIRV_CROSS_CONSTANT_ID_958 {slot_word}u\n'
                 f'#define SPIRV_CROSS_CONSTANT_ID_959 {slot_word}u\n')
    c_sp, g_sp, s_sp = uam_stats(vs_bs_opt, 'vert', spec_defs)
    print(f'  vs_E793A9827BEEFBA3: p5={c0}B/{g0}g, p6_default={c_def}B/{g_def}g, p6_spec={c_sp}B/{g_sp}g')
    assert c_def == c0 and g_def == g0, 'boundslot added overhead at default constants'
    assert c_sp < c0 * 0.80 and s_sp == 0


if __name__ == '__main__':
    test_localarr_safety()
    test_fltclamp_safety()
    test_boundslot_cpp_parity_and_safety()
    test_real_p6_shaders_with_uam()
    print('p6_glsl_opt_test: PASS')
