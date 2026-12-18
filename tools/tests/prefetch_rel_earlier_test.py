#!/usr/bin/env python3
"""pgr4-nx (2026-12-13): the two things tools/prefetch_tune.py learned on Project Gotham Racing 4, on a made-up trace: an array of
words that are no pointers until a base is added ("rel"; tools/prefetch_ahead.py, relative()), and a wait whose address an
earlier access in another function tells at a fixed distance (--earlier; tools/miss_replay.cpp, "mine").
  python tools/tests/prefetch_rel_earlier_test.py      (devkitPro's clang++)"""
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import prefetch_ahead as pa  # noqa: E402

import shutil
CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe' if os.name == 'nt' else (shutil.which('clang++') or shutil.which('g++') or 'g++')
CODE = r'''DEFINE_REX_FUNC(sub_82001000) {
	// lwz r11,20(r29)
	r11.u64 = REX_LOAD_D_U32(r29.u32, 20);
	// lwz r10,0(r28)
	ctx.r10.u64 = REX_LOAD_D_U32(r28.u32, 0);
	// add r3,r11,r10
	ctx.r3.u64 = r11.u64 + ctx.r10.u64;
	// lwz r11,4(r3)
	r11.u64 = REX_LOAD_D_U32(ctx.r3.u32, 4);
	// stw r11,0(r1)
	REX_STORE_D_U32(r1.u32, 0, r11.u32);
}
DEFINE_REX_FUNC(sub_82002000) {
	// lbz r5,0(r4)
	r5.u64 = REX_LOAD_D_U8(r4.u32, 0);
}
DEFINE_REX_FUNC(sub_82003000) {
	// lbz r6,5000(r4)
	r6.u64 = REX_LOAD_D_U8(r4.u32, 5000);
}
'''
LINES = CODE.split('\n')
SITES = ['REX_LOAD_D_U32(r29.u32, 20)', 'REX_LOAD_D_U32(r28.u32, 0)', 'REX_LOAD_D_U32(ctx.r3.u32, 4)', 'REX_STORE_D_U32(', 'REX_LOAD_D_U8(r4.u32, 0)', 'REX_LOAD_D_U8(r4.u32, 5000)']
NAMES = ''.join('%d C:/x/app/generated/a_recomp.0.cpp %d\n' % (k + 1, 1 + next(n for n, l in enumerate(LINES) if s in l)) for k, s in enumerate(SITES))
N = 4000
bad = []


def check(name, ok, seen=''):
    print('%-86s %s' % (name, 'ok' if ok else 'WRONG %s' % (seen,)))
    if not ok:
        bad.append(name)


def trace(path, seed):
    rnd, out = random.Random(seed), []

    def rec(ea, value, site, th=1):
        out.append(struct.pack('<III', ea & 0xFFFFFFFF, value & 0xFFFFFFFF, site | th << 24))

    def work(n, th=1):
        for k in range(n):
            rec(0x7000 + 4 * (k & 15), 0, 4, th)
    block = 0xB0000000
    off = [64 * rnd.randrange(1 << 20) for _ in range(N)]
    for i in range(N):      # a node's inputs: offsets into a block, eight bytes apart
        rec(0xA0700014, block, 1)
        rec(0xA0800000 + 8 * i, off[i], 2)
        rec(block + off[i] + 4, 7, 3)
        work(100)
    for i in range(N):      # an object looked at by one function, and 5,000 bytes on by another one later: no pointer loaded
        p = 0xC0000000 + 64 * rnd.randrange(1 << 20)
        rec(p, 0, 5, 2)
        work(60, 2)
        rec(p + 5000, 0, 6, 2)
        work(60, 2)
    open(path, 'wb').write(b''.join(out))


with tempfile.TemporaryDirectory() as d:
    env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
    exe = os.path.join(d, 'miss_replay.exe' if os.name == 'nt' else 'miss_replay')
    flags = ['-std=c++23', '-O2'] + (['-static'] if os.name == 'nt' else [])
    r = subprocess.run([CLANG] + flags + ['-I' + os.path.join(ROOT, 'app', 'src'), os.path.join(ROOT, 'tools', 'miss_replay.cpp'), '-o', exe],
                       capture_output=True, text=True, env=env)
    if r.returncode:
        print(r.stderr[:3000])
        sys.exit('miss_replay does not compile')
    check('the word, where its sum is used, the base', pa.relative(LINES) == {0x82001004: (0x8200100C, 4, 0, 'r11')}, pa.relative(LINES))
    a, b = os.path.join(d, 'a.bin'), os.path.join(d, 'b.bin')
    trace(a, 1)
    trace(b, 2)
    for sub in ('gen', 'raw'):
        os.mkdir(os.path.join(d, sub))
        open(os.path.join(d, sub, 'a_recomp.0.cpp'), 'w', newline='\n').write(CODE)
    open(os.path.join(d, 'sites.txt'), 'w').write(NAMES)

    def tune(*more):
        out = os.path.join(d, 'rules.txt')
        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'prefetch_tune.py'), a, b, '--sites', os.path.join(d, 'sites.txt'), '--gen', os.path.join(d, 'gen'),
                            '--raw', os.path.join(d, 'raw'), '--replay', exe, '--out', out] + list(more), capture_output=True, text=True)
        check('the tuner runs' + (' with ' + ' '.join(more) if more else ''), r.returncode == 0, r.stderr[-600:])
        return pa.load_rules(out) if r.returncode == 0 else {}
    plain, more = tune(), tune('--earlier', '20')
    rel = [n for k, n in plain.get(0x82001004, []) if k == 'rel']
    check('the offsets followed, some entries ahead, to the field read there', len(rel) == 1 and rel[0][0] % 8 == 0 and rel[0][0] > 0 and
          any((x[0] if isinstance(x, tuple) else x) // 64 == 0 for x in rel[0][1:]), plain)
    check('without --earlier nothing at the object', 0x82002000 not in plain and 0x82003000 not in plain, plain)
    far = [n for k, n in more.get(0x82002000, []) if k == 'ahead']
    check('--earlier: asked for where the object is first looked at', len(far) == 1 and (far[0][0][0] if isinstance(far[0][0], tuple) else far[0][0]) == 5000, more)
    # tools/miss_left.py knows the new kind: its rules count, and a word without one is named
    def left(*more):
        r = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'miss_left.py'), a, '--sites', os.path.join(d, 'sites.txt'), '--gen', os.path.join(d, 'gen'),
                            '--raw', os.path.join(d, 'raw'), '--replay', exe] + list(more), capture_output=True, text=True)
        return r.stdout + r.stderr[-600:]
    open(os.path.join(d, 'one.txt'), 'w').write('82001004 rel 64 0\n')
    with_it = re.search(r'thread 1: .*with the rules \S+ \(-([\d.]+) %\)', left('--rules', os.path.join(d, 'one.txt')))
    check('miss_left: a rel rule counts', with_it and float(with_it.group(1)) > 20, with_it and with_it.group(0))
    check('miss_left: the word is named', '82001004 lwz r10,0(r28) base+word' in left(), left()[-900:])
    # a file of words the replay cannot use is refused, not read past its tables
    for wrong in ('0 3 4 0', '2 0 4 0', '2 3 4 32', '2 3 4 -1', '4000000000 3 4 0', '2 4000000000 4 0'):
        open(os.path.join(d, 'wrong.txt'), 'w').write(wrong + '\n')
        open(os.path.join(d, 'sets.txt'), 'w').write('set none\n')
        r = subprocess.run([exe, a, '--sets', os.path.join(d, 'sets.txt'), '--rel', os.path.join(d, 'wrong.txt')], capture_output=True, text=True)
        check('--rel refuses "%s"' % wrong, r.returncode == 1 and 'not a relative word' in r.stderr, (r.returncode, r.stderr[-200:]))
print('FAIL: ' + ', '.join(bad) if bad else 'PASS')
sys.exit(bool(bad))
