#!/usr/bin/env python3
"""Bit-exact differential run of two versions of a shader: uam compiles both, its final IR (UAM_IR_DEBUG=1) is run over
random and edge inputs (attributes, constants, memory, textures) and the outputs are compared bit by bit.

usage: glsl_ir_diff.py OLD_DIR NEW_DIR VARIANT_LIST [--runs N]   (FH1NX_UAM: the host uam)
Compares every shader of the list (fh1_variants.txt) whose GLSL differs between the two directories.

A mad is run fused, denormals flush, 0 * x is 0 where the instruction says dnz: a pass that changes which operations
uam fuses shows up as a difference. shortcut: rcp, rsq, sqrt, ex2, lg2, sin, cos and texture fetches are a fixed function
of their operands, not the hardware's own rounding, enough for old against new (same operands, same result)."""
import argparse
import math
import os
import random
import re
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_cache as cache  # noqa: E402

UAM = os.environ.get('FH1NX_UAM', os.path.join(ROOT, 'out', 'host', 'uam', 'uam'))
# uam's optimisation flags of the game's build (dksh_precompile)
FLAGS = 1471 | 2048 | 8192 | 65536 | 1048576 | 4194304 | 8388608
M = 0xffffffff
NAN = float('nan')


def f(u):
    """bits -> float, denormals flushed"""
    return struct.unpack('<f', struct.pack('<I', u))[0] if u & 0x7f800000 else (-0.0 if u >> 31 else 0.0)


def b(x):
    """float -> bits, rounded to nearest even, denormals flushed, one NaN"""
    if x != x:
        return 0x7fc00000
    try:
        u = struct.unpack('<I', struct.pack('<f', x))[0]
    except OverflowError:
        u = 0xff800000 if x < 0 else 0x7f800000
    return u if u & 0x7f800000 else u & 0x80000000


def mul(x, y, dnz):
    if dnz and (x == 0 or y == 0):
        return 0.0
    return NAN if (math.isinf(x) and y == 0) or (math.isinf(y) and x == 0) else x * y


def fma(x, y, z, dnz):
    """fused: the product is exact in a double, the sum is rounded to odd there so that b() rounds once"""
    p = mul(x, y, dnz)
    s = p + z
    if s != s or math.isinf(s):
        return s
    t = s - p
    err = (p - (s - t)) + (z - t)
    if err:
        u = struct.unpack('<q', struct.pack('<d', s))[0]
        if not u & 1:
            u += 1 if (err > 0) == (s > 0) else -1
            s = struct.unpack('<d', struct.pack('<q', u))[0]
    return s


def sat(x):
    return 0.0 if x != x or x <= 0 else 1.0 if x > 1 else x


def fmin(x, y):
    return y if x != x else x if y != y else (x if math.copysign(1, x) < 0 else y) if x == y else min(x, y)


def fmax(x, y):
    return y if x != x else x if y != y else (y if math.copysign(1, x) < 0 else x) if x == y else max(x, y)


def unary(name, x):
    try:
        if x != x:
            return NAN
        if name == 'rcp':
            return math.copysign(math.inf, x) if x == 0 else 1 / x
        if name == 'sqrt':
            return math.sqrt(x) if x >= 0 else NAN
        if name == 'rsq':
            return math.inf if x == 0 else 1 / math.sqrt(x) if x > 0 else NAN
        if name == 'lg2':
            return -math.inf if x == 0 else math.log2(x) if x > 0 else NAN
        if name == 'ex2':
            return 0.0 if x < -200 else 2.0 ** x
        if name in ('presin', 'preex2'):
            return x
        if math.isinf(x):
            return x if name in ('floor', 'trunc') else NAN
        return {'sin': math.sin, 'cos': math.cos, 'trunc': lambda v: math.copysign(math.trunc(v), v),
                'floor': lambda v: math.copysign(math.floor(v), v) if math.floor(v) == 0 else float(math.floor(v))}[name](x)
    except OverflowError:
        return math.inf


CC = {'lt': lambda x, y: x < y, 'le': lambda x, y: x <= y, 'gt': lambda x, y: x > y, 'ge': lambda x, y: x >= y,
      'eq': lambda x, y: x == y, 'equ': lambda x, y: x == y or x != x or y != y,
      'ne': lambda x, y: x != y and x == x and y == y, 'neu': lambda x, y: x != y or x != x or y != y,
      '': lambda x, y: x == x and y == y}


def signed(u, bits=32):
    u &= (1 << bits) - 1
    return u - (1 << bits) if u >> (bits - 1) else u


def half(u):
    return struct.unpack('<e', struct.pack('<H', u & 0xffff))[0]


def f2i(x, ty, rm):
    if x != x:
        return 0
    lo, hi = (-(1 << 31), (1 << 31) - 1) if ty == 's32' else (0, M)
    if math.isinf(x):
        return (hi if x > 0 else lo) & M
    return min(max(math.floor(x) if rm == 'rm' else math.trunc(x), lo), hi) & M


def extbf(v, spec, ty):
    off, n = spec & 0xff, spec >> 8 & 0xff
    v = (v & M) >> off & ((1 << n) - 1)
    return signed(v, n) & M if ty == 's32' and n else v


def permt(lo, sel, hi):
    d = (lo & M).to_bytes(4, 'little') + (hi & M).to_bytes(4, 'little')
    return sum(d[sel >> 4 * k & 7] << 8 * k for k in range(4))


def xmad(mods, x, y, z):
    hs = [int(m[1]) for m in mods if m in ('h0', 'h1')]
    p = (x >> 16 * hs[0] & 0xffff) * (y >> 16 * hs[1] & 0xffff)
    if 'psl' in mods:
        p <<= 16
    if 'cbcc' in mods:
        z = (z & M) + (y << 16)
    r = p + z
    return (r & 0xffff | y << 16) & M if 'mrg' in mods else r & M


class Memory:
    """The same word for the same address: random floats, small ones and the edge values."""
    def __init__(self, seed):
        self.seed = seed
        # the shared block's FLT_MAX (v[83].w), which the renderer always writes
        self.words = {('c3', 1340): 0x7f7fffff}

    def __call__(self, *key):
        v = self.words.get(key)
        if v is None:
            r = random.Random(zlib.crc32(repr((self.seed, key)).encode()))
            k = r.random()
            if key[0] == 'c3' or key[0] == 'c17':
                v = r.getrandbits(8) * 4
            elif k < 0.06:
                v = r.choice([0, 0x80000000, 0x3f800000, 0xbf800000, 0x3f000000, 0x7f7fffff, 0x7f800000, 0x7fc00000, 1])
            elif key[0] == 'g' and k < 0.5:
                v = r.getrandbits(32)
            else:
                v = b(r.uniform(-1, 1) * 2 ** r.uniform(-6, 6))
            self.words[key] = v
        return v


OPERAND = re.compile(r'((?:(?:neg|abs|not) )*)(?:([%$][rp]\d+)([dqt]?)|([cgao])(\d*)\[(?:(%r\d+)d?([+-]))?(-?0x[0-9a-f]+|-?\d+)\]'
                     r'|(-?0x[0-9a-f]+)|(-?\d+\.\d+|-?inf|-?nan)|(-?\d+))(?= |$)')
SIZE = {'b128': 4, 'b96': 3, 'u64': 2}


def fetch(mem, regs, kind, index, reg, sign, off):
    off = int(off, 0)
    addr = off
    if reg:
        base = regs.get(reg, 0)
        addr = base + (off if sign == '+' else -off)
    # an attribute above 0x2e0 is the vertex id
    if kind == 'a' and addr in (0x2fc, 0x2f8):
        return mem('a', addr) & 0xffff
    return mem(kind + index, addr)


def parse(ir):
    """[(serial, words before the operands, operands, dst count)] by block, successors and phi predecessors"""
    blocks, order, cur = {}, [], None
    for line in ir.split('\n'):
        m = re.match(r'BB:(\d+) ', line)
        if m:
            cur = int(m[1])
            up = re.search(r'idom = BB:(\d+)', line)
            blocks[cur] = {'code': [], 'succ': [], 'idom': int(up[1]) if up else None}
            order.append(cur)
            continue
        m = re.match(r'\s*-> BB:(\d+)', line)
        if m:
            blocks[cur]['succ'].append(int(m[1]))
            continue
        m = re.match(r'\s*\d+: (.*) \(\d+\)$', line)
        if m and cur is not None:
            blocks[cur]['code'].append(m[1])
    preds = {n: [p for p in order for s in blocks[p]['succ'] if s == n] for n in order}
    return blocks, order, preds


def compile_line(text):
    m = re.match(r'((?:not )?%p\d+) (bra|break|cont|discard|exit)\b(.*)', text)
    if m:
        t = re.search(r'BB:(\d+)', m[3])
        return ('jump', m[2], m[1], int(t[1]) if t else None)
    m = re.match(r'(bra|break|cont|discard|exit)\b(.*)', text)
    if m:
        t = re.search(r'BB:(\d+)', m[2])
        return ('jump', m[1], None, int(t[1]) if t else None)
    if re.match(r'(prebreak|precont|joinat|join|preret)\b', text):
        return None
    head, ops, pos = [], [], 0
    text = text.replace('{ ', '{').replace(' }', '}')
    grp = re.search(r'\{([^}]*)\}', text)
    dsts = None
    if grp:
        dsts = grp[1].split()
        text = text[:grp.start()] + text[grp.end():]
    items = []
    while pos < len(text):
        if text[pos] == ' ':
            pos += 1
            continue
        m = OPERAND.match(text, pos)
        if m:
            items.append(m)
            pos = m.end()
            continue
        e = text.find(' ', pos)
        e = len(text) if e < 0 else e
        items.append(text[pos:e])
        pos = e
    # `sat op mods type dst [cc] [type] sources`
    first = next((i for i, x in enumerate(items) if not isinstance(x, str)), len(items))
    head = items[:first]
    rest = items[first:]
    if dsts is None and head[0] != 'export':
        # a fetch names its unit and sampler first
        k = next(i for i, x in enumerate(rest) if not isinstance(x, str) and not (head[0][:3] == 'tex' and x[2][0] == '$'))
        dsts = [rest.pop(k)[2]]
    mid = [x for x in rest if isinstance(x, str)]
    return ('op', head, dsts or [], mid, [x for x in rest if not isinstance(x, str)])


def value(o, regs, mem, isf):
    mods = o[1].split()
    if o[2]:
        v = regs.get(o[2], 0)
    elif o[4]:
        v = fetch(mem, regs, o[4], o[5], o[6], o[7], o[8])
    elif o[9]:
        v = int(o[9], 0)
    elif o[10]:
        v = struct.unpack('<I', struct.pack('<f', float(o[10])))[0]
    else:
        v = int(o[11])
    if isf:
        v = f(v & M)
        for m in reversed(mods):
            v = -v if m == 'neg' else abs(v)
        return v
    for m in reversed(mods):
        v = ~v & M if m == 'not' else -v & M if m == 'neg' else abs(signed(v)) & M
    return v


def run(program, mem, limit=200000):
    """{output offset: bits}; a discard ends it"""
    blocks, order, preds = program
    regs, out = {}, {}
    cur, prev, steps = order[0], None, 0
    while True:
        blk = blocks[cur]
        jump = None
        phis = {}
        for ins in blk['ops']:
            steps += 1
            if ins[0] == 'jump':
                _, kind, cond, target = ins
                if cond:
                    v = regs.get(cond.split()[-1], 0)
                    if bool(v) == cond.startswith('not'):
                        continue
                if kind in ('exit', 'discard'):
                    if kind == 'discard':
                        return {'discard': 1}
                    # a pixel shader's outputs are the registers from $r0 on
                    return out or {k: b(f(v)) if v & 0x7f800000 == 0x7f800000 else v
                                   for k, v in regs.items() if re.fullmatch(r'\$r[0-7]', k)}
                jump = target
                break
            _, head, dsts, mid, src = ins
            name = head[0]
            if name == 'phi':
                phis[dsts[0]] = regs.get(src[preds[cur].index(prev)][2], 0)
                continue
            if phis:
                regs.update(phis)
                phis = {}
            execute(name, head, dsts, mid, src, regs, mem, out)
        regs.update(phis)
        if steps > limit:
            raise RuntimeError('loop')
        if jump is None:
            taken = {i[3] for i in blk['ops'] if i[0] == 'jump'}
            nxt = [s for s in blk['succ'] if s not in taken] or blk['succ']
            if not nxt:
                return out
            jump = nxt[0]
        prev, cur = cur, jump


def execute(name, head, dsts, mid, src, regs, mem, out):
    clamp = name == 'sat'
    if clamp:
        head = head[1:]
        name = head[0]
    ty = next((h for h in reversed(head) if re.fullmatch(r'[fusb]\d+', h)), 'u32')
    isf = ty == 'f32'
    dnz = 'dnz' in head

    def fl(i):
        return value(src[i], regs, mem, True)

    def u(i):
        return value(src[i], regs, mem, False)

    if name in ('mov', 'nop', 'not', 'neg', 'abs') or (name in ('ftz', 'dnz')):
        if name == 'nop':
            r = 0
        elif isf and ('ftz' in head or dnz or clamp or name in ('neg', 'abs')):
            x = fl(0)
            r = b(sat(x) if clamp else -x if name == 'neg' else abs(x) if name == 'abs' else x)
        else:
            r = u(0)
            r = ~r & M if name == 'not' else -r & M if name == 'neg' else r
    elif name in ('vfetch', 'ld', 'linterp', 'pinterp'):
        m = src[0]
        for k, d in enumerate(dsts):
            regs[d] = fetch(mem, regs, m[4], m[5], m[6], m[7], hex(int(m[8], 0) + 4 * k))
        if 'interp' not in name:
            return
        x = f(regs[dsts[0]])
        if name == 'pinterp':
            x = mul(x, fl(1), False)
        r = b(sat(x) if clamp else x) if 'flat' not in head else regs[dsts[0]]
    elif name == 'export':
        off = int(src[0][8], 0)
        for k in range(1, len(src)):
            v = u(k)
            out[off + 4 * (k - 1)] = b(f(v)) if (v & 0x7fffffff) > 0x7f800000 or not v & 0x7f800000 else v
        return
    elif name.startswith('tex'):
        # a fetch is a function of its unit and coordinates; unused components are not in the group
        unit = next(o[5] or o[2] for o in src) if src else ''
        mask = next(h for h in head + mid if re.fullmatch(r'[rgba_]{4}', h))
        coords = tuple(u(i) for i, o in enumerate(src) if o[2] is None or o[2][0] == '%')
        comps = [k for k, c in enumerate(mask) if c != '_']
        for d, k in zip(dsts, comps):
            regs[d] = mem(name, ' '.join(head[:2]), unit, coords, k)
        return
    elif name == 'cvt':
        k = next((int(h[7]) for h in head if h.startswith('(SUBOP')), 0)
        sty = (mid or ['f32'])[0]
        if ty != 'f32':
            r = f2i(fl(0), ty, 'rm' if 'rm' in head else 'rz')
        else:
            v = u(0) if sty != 'f32' else 0
            bits = int(sty[1:])
            if sty == 'f32':
                x = fl(0)
            else:
                v = v >> 8 * k & ((1 << bits) - 1)
                x = half(v) if sty == 'f16' else float(signed(v, bits) if sty[0] == 's' else v)
            r = b(sat(x) if clamp else x)
    elif name == 'set':
        cc = next((w for w in mid if w in CC), '')
        sty = next((w for w in mid if re.fullmatch(r'[fus]\d+', w)), None) or ty
        n = [value(o, regs, mem, sty == 'f32') for o in src]
        if sty == 's32':
            n[:2] = [signed(x) for x in n[:2]]
        r = bool(CC[cc](n[0], n[1]))
        if len(src) > 2:
            p = bool(value(src[2], regs, mem, False) & M)
            r = r and p if 'and' in head else r or p if 'or' in head else r != p
        r = (0x3f800000 if r else 0) if isf else M if r else 0
    elif name == 'slct':
        cc = next(w for w in mid if w in CC)
        r = u(0) if CC[cc](signed(u(2)), 0) else u(1)
    elif isf:
        x = [fl(i) for i in range(len(src))]
        if name == 'mul':
            scale = next((2.0 ** int(h[3:]) for h in head if h.startswith('x2^')), 1.0)
            y = mul(x[0], x[1], dnz) * scale
        elif name == 'mad':
            y = fma(x[0], x[1], x[2], dnz)
        elif name in ('add', 'sub'):
            y = x[0] + (x[1] if name == 'add' else -x[1])
        elif name in ('min', 'max'):
            y = (fmin if name == 'min' else fmax)(x[0], x[1])
        else:
            y = unary(name, x[0])
        r = b(sat(y) if clamp else y)
    else:
        x = [u(i) for i in range(len(src))]
        if name == 'extbf':
            r = extbf(x[0], x[1], ty)
        elif name == 'permt':
            r = permt(*x)
        elif name == 'xmad':
            r = xmad(head, *x)
        elif name == 'shladd':
            r = (x[0] << x[1]) + x[2] & M
        elif name in ('min', 'max'):
            r = (min if name == 'min' else max)(*[signed(v) for v in x] if ty == 's32' else x) & M
        elif name == 'add':
            r = x[0] + x[1] & (M if ty != 'u64' else (1 << 64) - 1)
        elif re.fullmatch(r'h\d', name):
            r = ((x[0] & 0xffff) | x[1] << 16) & M
        else:
            r = {'and': lambda: x[0] & x[1], 'or': lambda: x[0] | x[1], 'xor': lambda: x[0] ^ x[1],
                 'sub': lambda: x[0] - x[1] & M, 'shl': lambda: x[0] << (x[1] & 31) & M,
                 'shr': lambda: (x[0] if ty == 'u32' else signed(x[0])) >> (x[1] & 31) & M}[name]()
    regs[dsts[0]] = r


def uam_ir(text, stage):
    env = dict(os.environ, UAM_BANJO_FLAGS=str(FLAGS), UAM_IR_DEBUG='1')
    with tempfile.TemporaryDirectory() as t:
        with open(t + '/s.glsl', 'w', encoding='utf-8') as fp:
            fp.write(text)
        r = subprocess.run([UAM, '-s', stage, '-o', t + '/o', t + '/s.glsl'], capture_output=True, text=True, env=env)
        if r.returncode or not os.path.isfile(t + '/o'):
            raise RuntimeError('uam: ' + (r.stdout + r.stderr)[-300:])
    return re.sub(r'\x1b\[\d*m', '', r.stderr).split('MAIN:-1')[-1]


def program(ir):
    blocks, order, preds = parse(ir)
    home = {}
    for n, blk in blocks.items():
        blk['ops'] = [c for c in map(compile_line, blk['code']) if c]
        home.update((d, n) for c in blk['ops'] if c[0] == 'op' for d in c[2])

    def reaches(reg, n):
        while n is not None and n != home.get(reg):
            n = blocks[n]['idom']
        return n is not None

    # the order of a phi's sources is not printed: the one in which every source's block dominates its predecessor
    for n, blk in blocks.items():
        phis = [c for c in blk['ops'] if c[0] == 'op' and c[1][0] == 'phi']
        if phis:
            assert all(len(c[4]) == len(preds[n]) for c in phis), 'phi'
            left, way = preds[n][::-1], []
            fits = [[q for q in left if all(reaches(c[4][i][2], q) for c in phis)] for i in range(len(left))]

            def place(i):
                if i == len(fits):
                    return True
                for q in fits[i]:
                    if q not in way:
                        way.append(q)
                        if place(i + 1):
                            return True
                        way.pop()
                return False

            if not place(0):
                raise RuntimeError(f'phi order of BB:{n}')
            preds[n] = way
    return blocks, order, preds


def differences(old, new, stage, runs=40):
    """[(seed, output, old bits, new bits)] of two GLSL texts, and how many output words were finite"""
    a, c = program(uam_ir(old, stage)), program(uam_ir(new, stage))
    bad, finite = [], 0
    for seed in range(runs):
        mem = Memory(seed)
        x, y = run(a, mem), run(c, mem)
        finite += sum(v & 0x7f800000 != 0x7f800000 and v & M != 0 for v in x.values())
        for k in x.keys() | y.keys():
            if x.get(k) != y.get(k):
                bad.append((seed, k, x.get(k), y.get(k)))
    return bad, finite


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('old')
    ap.add_argument('new')
    ap.add_argument('list')
    ap.add_argument('--runs', type=int, default=40)
    a = ap.parse_args()
    done = failed = 0
    for line in sorted({' '.join(ln.split()[:3]) for ln in open(a.list) if ln[:2] in ('P ', 'V ')}):
        kind, h, spec = (line.split() + [''])[:3]
        name = f"{'ps' if kind == 'P' else 'vs'}_{h}.glsl"
        paths = [os.path.join(d, name) for d in (a.old, a.new)]
        if not all(map(os.path.isfile, paths)):
            continue
        old, new = (open(p, encoding='utf-8').read() for p in paths)
        if old == new:
            continue
        ids = {int(k): int(v, 0) for k, v in (p.split('=') for p in spec.split(',') if '=' in p)}
        texts = [cache.variant_text(t, cache.variant_defines(cache.spec_defaults(t), ids)) for t in (old, new)]
        bad, finite = differences(*texts, 'frag' if kind == 'P' else 'vert', a.runs)
        done += 1
        if bad:
            failed += 1
            print(f'{name} {spec}: {len(bad)} differences, first {bad[:2]}')
        elif not finite:
            print(f'{name} {spec}: every output 0 or not finite, says little: more --runs')
    print(f'glsl_ir_diff: {done} variants, {failed} differ')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
