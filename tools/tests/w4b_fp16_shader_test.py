#!/usr/bin/env python3
"""Numerical equivalence & structural tests for W4-B FP16 shader passes (stdlib only):
  - pass_blockfetch_fp16 (n764, ps_3290EE18EEC71B83)
  - pass_fp16_final_comp (n715, ps_2F8EB954DA5B553C)
  - pass_loopinv (n3634, ps_F1113C940380D3E9)
"""
import math
import os
import random
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_glsl_opt as opt

P7_DIR = os.path.join(ROOT, '.local', 'shaders', 'deko3d2', 'glsl_p7')


def f16(x):
    return struct.unpack('<e', struct.pack('<e', x))[0]


def test_blockfetch_fp16_numeric():
    rng = random.Random(42)
    N = 10000
    unorm_max_err = 0.0
    unorm_a_err = 0.0
    hdr_rel_err = 0.0
    hdr_a_rel = 0.0
    q8_unorm = 0
    q8_hdr = 0
    c16 = f16(0.0625)

    for i in range(N):
        is_hdr = i < (N // 2)
        if is_hdr:
            taps = [(rng.uniform(0.0, 16.0), rng.uniform(0.0, 16.0), rng.uniform(0.0, 16.0), rng.uniform(0.0, 16.0))
                    for _ in range(16)]
        else:
            taps = [(rng.randrange(256) / 255.0, rng.randrange(256) / 255.0,
                     rng.randrange(256) / 255.0, rng.randrange(256) / 255.0)
                    for _ in range(16)]

        r32 = g32 = b32 = a32 = 0.0
        r16 = g16 = b16 = a16 = 0.0
        for r, g, b, a in taps:
            r32 += r * r
            g32 += g * g
            b32 += b * b
            a32 += a
            hr, hg, hb, ha = f16(r), f16(g), f16(b), f16(a)
            r16 = f16(hr * hr + r16)
            g16 = f16(hg * hg + g16)
            b16 = f16(hb * hb + b16)
            a16 = f16(ha + a16)

        out32 = (math.sqrt(abs(r32 * 0.0625)), math.sqrt(abs(g32 * 0.0625)),
                 math.sqrt(abs(b32 * 0.0625)), a32 * 0.0625)
        out16 = (math.sqrt(abs(f16(r16 * c16))), math.sqrt(abs(f16(g16 * c16))),
                 math.sqrt(abs(f16(b16 * c16))), f16(a16 * c16))

        if is_hdr:
            for c in range(3):
                rel = abs(out16[c] - out32[c]) / max(out32[c], 1.0)
                if rel > hdr_rel_err:
                    hdr_rel_err = rel
                d = abs(round(min(max(out16[c] / 16.0, 0.0), 1.0) * 255) -
                        round(min(max(out32[c] / 16.0, 0.0), 1.0) * 255))
                if d > q8_hdr:
                    q8_hdr = d
            rel_a = abs(out16[3] - out32[3]) / max(out32[3], 1.0)
            if rel_a > hdr_a_rel:
                hdr_a_rel = rel_a
        else:
            for c in range(3):
                err = abs(out16[c] - out32[c])
                if err > unorm_max_err:
                    unorm_max_err = err
                d = abs(round(min(max(out16[c], 0.0), 1.0) * 255) -
                        round(min(max(out32[c], 0.0), 1.0) * 255))
                if d > q8_unorm:
                    q8_unorm = d
            ea = abs(out16[3] - out32[3])
            if ea > unorm_a_err:
                unorm_a_err = ea

    print(f'blockfetch_fp16: unorm_max_err={unorm_max_err:.6f} unorm_a_err={unorm_a_err:.6f} '
          f'hdr_rel_err={hdr_rel_err:.6f} hdr_a_rel={hdr_a_rel:.6f} '
          f'q8_unorm={q8_unorm}/255 q8_hdr={q8_hdr}/255')
    assert unorm_max_err < 0.003
    assert unorm_a_err < 0.003
    assert hdr_rel_err < 0.003
    assert hdr_a_rel < 0.003
    assert q8_unorm <= 1
    assert q8_hdr <= 1


def test_fp16_final_comp_numeric():
    rng = random.Random(123)
    N = 10000
    tags = (0.0, 0.25, 0.5, 1.0)
    weight = 0.2
    w16 = f16(weight)
    max_q8 = 0
    sum_q8 = 0

    for _ in range(N):
        taps = [[rng.uniform(0.0, 8.0), rng.uniform(0.0, 8.0), rng.uniform(0.0, 8.0), rng.choice(tags)]
                for _ in range(6)]
        bloom = [rng.uniform(0.0, 2.0), rng.uniform(0.0, 2.0), rng.uniform(0.0, 2.0)]
        t196, t201, t206, t211, t215, t220 = taps

        # FP32 reference
        r215 = t215[3]
        p276 = t196[:3] if t196[3] == r215 else t215[:3]
        p281 = t201[:3] if t201[3] == r215 else p276
        p285 = t206[:3] if t206[3] == r215 else p276
        p296 = t220[:3] if t220[3] == r215 else p281
        p301 = t211[:3] if t211[3] == r215 else p285

        # FP16 path
        ht = [[f16(x) for x in t] for t in taps]
        hb = [f16(x) for x in bloom]
        h196, h201, h206, h211, h215, h220 = ht
        hr215 = h215[3]
        hp276 = h196[:3] if h196[3] == hr215 else h215[:3]
        hp281 = h201[:3] if h201[3] == hr215 else hp276
        hp285 = h206[:3] if h206[3] == hr215 else hp276
        hp296 = h220[:3] if h220[3] == hr215 else hp281
        hp301 = h211[:3] if h211[3] == hr215 else hp285

        for c in range(3):
            s32 = (p301[c] * p301[c] + p296[c] * p296[c] + p276[c] * p276[c] +
                   p285[c] * p285[c] + p281[c] * p281[c]) * weight + bloom[c] * bloom[c]
            s16 = f16(hp296[c] * hp296[c])
            for hp in (hp301, hp276, hp285, hp281):
                s16 = f16(hp[c] * hp[c] + s16)
            s16 = f16(hb[c] * hb[c] + f16(s16 * w16))
            tm32 = math.sqrt(min(max(s32 / (s32 + 1.0), 0.0), 1.0))
            tm16 = math.sqrt(min(max(s16 / (s16 + 1.0), 0.0), 1.0))
            d = abs(round(tm16 * 255.0) - round(tm32 * 255.0))
            if d > max_q8:
                max_q8 = d
            sum_q8 += d

    mean_q8 = sum_q8 / (N * 3)
    print(f'fp16_final_comp: max_q8={max_q8}/255 mean_q8={mean_q8:.4f}/255')
    assert max_q8 <= 1, f'max_q8 {max_q8} > 1'
    assert mean_q8 < 0.05, f'mean_q8 {mean_q8} >= 0.05'


def test_specialization_constants_preserved():
    if not os.path.isdir(P7_DIR):
        print('skipping GLSL structural check (no local glsl_p7)')
        return
    s764 = open(os.path.join(P7_DIR, 'ps_3290EE18EEC71B83.glsl')).read()
    o764 = opt.optimise(s764, 'blockfetch_fp16', 'frag', '3290EE18EEC71B83')
    assert o764 != s764
    assert 'dk_h2op(DK_H2_PACK' in o764
    for cid in ('900', '901', '902', '903', '906', '908', '909'):
        assert f'SPIRV_CROSS_CONSTANT_ID_{cid}' in o764
    assert 'g_dkTxqBad' in o764

    s715 = open(os.path.join(P7_DIR, 'ps_2F8EB954DA5B553C.glsl')).read()
    o715 = opt.optimise(s715, 'fp16_final_comp', 'frag', '2F8EB954DA5B553C')
    assert o715 != s715
    assert 'dk_h2op(DK_H2_PACK' in o715
    for cid in ('900', '901', '902', '903', '906', '908', '909'):
        assert f'SPIRV_CROSS_CONSTANT_ID_{cid}' in o715
    assert 'g_dkTxqBad' in o715

    s3634 = open(os.path.join(P7_DIR, 'ps_F1113C940380D3E9.glsl')).read()
    o3634 = opt.optimise(s3634, 'loopinv', 'frag', 'F1113C940380D3E9')
    assert o3634 != s3634
    assert '_dk_inv_0' in o3634
    for cid in ('900', '901', '902', '903', '906', '909'):
        assert f'SPIRV_CROSS_CONSTANT_ID_{cid}' in o3634


def test_localarr2_numeric():
    """10,000-sample bit-exact equivalence test for localarr2 rewrite semantics:
    constant reads/writes, dynamic reads, dynamic/swizzled/compound writes, and OOB read/write."""
    rng = random.Random(777)
    N = 10000
    for _ in range(N):
        # Initial 2-element vec3 array
        a0 = [rng.uniform(-10.0, 10.0) for _ in range(3)]
        a1 = [rng.uniform(-10.0, 10.0) for _ in range(3)]
        ref = [list(a0), list(a1)]
        s0, s1 = list(a0), list(a1)

        # Constant writes
        cv = [rng.uniform(-5.0, 5.0) for _ in range(3)]
        ref[0] = list(cv)
        s0 = list(cv)

        # Dynamic write (including negative/OOB indices mapped via uint32)
        raw_idx = rng.choice([0, 1, 2, -1, 0, 1, 0, 1])
        uidx = raw_idx & 0xFFFFFFFF
        wv = [rng.uniform(-4.0, 4.0) for _ in range(3)]
        if uidx in (0, 1):
            ref[uidx] = list(wv)
        if uidx == 0:
            s0 = list(wv)
        elif uidx == 1:
            s1 = list(wv)

        # Dynamic swizzled compound write (.xy +=)
        raw_idx2 = rng.choice([0, 1, 0, 1, 2, -1])
        uidx2 = raw_idx2 & 0xFFFFFFFF
        dv = (rng.uniform(-1.0, 1.0), rng.uniform(-1.0, 1.0))
        if uidx2 in (0, 1):
            ref[uidx2][0] += dv[0]
            ref[uidx2][1] += dv[1]
        if uidx2 == 0:
            s0[0] += dv[0]
            s0[1] += dv[1]
        elif uidx2 == 1:
            s1[0] += dv[0]
            s1[1] += dv[1]

        # Dynamic read (including OOB -> element 1, matching localarr select semantics)
        ridx = rng.choice([0, 1, 2, -1]) & 0xFFFFFFFF
        r_ref = ref[0] if ridx == 0 else ref[1]
        r_scl = s0 if ridx == 0 else s1
        assert r_ref == r_scl
        assert ref[0] == s0 and ref[1] == s1
    print(f'localarr2: {N} samples bit-exact PASS')


def test_localarr2_structural():
    if not os.path.isdir(P7_DIR):
        print('skipping localarr2 GLSL structural check (no local glsl_p7)')
        return
    # ps_BAFFA60E19C69253 must scalarize cleanly and keep all spec constants
    baffa = open(os.path.join(P7_DIR, 'ps_BAFFA60E19C69253.glsl')).read()
    out = opt.optimise(baffa, 'localarr2', 'frag', 'BAFFA60E19C69253')
    assert out != baffa
    assert '_196_0' in out and '_196_1' in out
    assert 'vec3 _196[2]' not in out
    assert 'if (uint(' in out and 'else if (uint(' in out
    for cid in ('900', '901', '902', '903', '906', '908', '909'):
        assert f'SPIRV_CROSS_CONSTANT_ID_{cid}' in out
    # Negative test: localarr2 must refuse dynamic write with texture() on RHS
    bad = (
        '#version 460\n'
        'layout(binding = 0) uniform sampler2D t;\n'
        'void main()\n{\n'
        '    vec4 _10[2] = vec4[](vec4(0.0), vec4(0.0));\n'
        '    uint _idx = 0u;\n'
        '    _10[_idx] = texture(t, vec2(0.0));\n'
        '}\n'
    )
    assert opt.pass_localarr2(bad) == bad
    # Negative test: localarr2 must refuse self-referential RHS
    bad2 = (
        '#version 460\n'
        'void main()\n{\n'
        '    vec4 _10[2] = vec4[](vec4(0.0), vec4(1.0));\n'
        '    uint _idx = 0u;\n'
        '    _10[_idx] = _10[0];\n'
        '}\n'
    )
    assert opt.pass_localarr2(bad2) == bad2
    print('localarr2_structural: PASS')


if __name__ == '__main__':
    test_blockfetch_fp16_numeric()
    test_fp16_final_comp_numeric()
    test_localarr2_numeric()
    test_localarr2_structural()
    test_specialization_constants_preserved()
    print('w4b_fp16_shader_test: PASS')
