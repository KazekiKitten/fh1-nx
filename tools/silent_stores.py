#!/usr/bin/env python3
"""renut-ultimate (2026-12-13, game-code idea 215): a store that changes nothing is not made.

Games write what is already there: a flag cleared in every object each frame, a matrix set to the identity again. On the
Switch such a store is as dear as any other: its line comes from the memory, is marked changed and goes back there. In
Beautiful Katamari's demos 69 % of the stores that miss the L2 are at places like that; one loop clears a byte in each object
of a list, 99 times of 100 already clear, for 8 % of the main thread's samples.

Asked for by a game's own list, app/src/cpu/hot/silent_stores.txt (an address a line), which comes from its cache census
(RENUT_MISS_CENSUS writes logs/miss_silent.txt: how often each store found its value in place; --make below). At those the
word is read and compared first, and the store made only when it differs. Exact: the memory holds the same afterwards, and a
store left out is one that came at the moment its value was read. The line stays clean, and a load is something the
processor overlaps and a prefetch rule can ask for ahead (tools/prefetch_tune.py --silent). Integer stores of 8 to 64 bits,
plain, indexed and with a card; a float store in the form of its bits counts as one. The PC builds make every store (the
self-check compares them): REX_SILENT_* are true there. CMake RENUT_SILENT_STORES=OFF: on the Switch too.

  python tools/silent_stores.py --gen app/generated --mark       early (tools/post_codegen.py): a line in front of each store
  python tools/silent_stores.py --gen app/generated --apply      late, on the generated functions and the copies' running bodies
  python tools/silent_stores.py --gen app/generated --restore
  python tools/silent_stores.py --make logs/miss_silent.txt --minus EARLIER --gen app/generated --raw RAW --rules OUT
"""
import argparse
import collections
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
RULES = os.path.join(ROOT, 'app', 'src', 'cpu', 'hot', 'silent_stores.txt')
FUNC = re.compile(r'^DEFINE_REX_FUNC\w*\(sub_([0-9A-F]{8})\) \{')
NOTE = re.compile(r'^\t// [a-z][\w.]*(?: |$)')
MARK = re.compile(r'^\s*REX_SILENT_STORE\(0x([0-9A-F]{8})u\);\s*$')
STORE = re.compile(r'^(\s*)((?:REX|BANJO_HOT)_STORE_(D_)?U(8|16|32|64)(?:_C)?)\((.*)\);(\s*)$')
OURS = re.compile(r'^(\s*)if \(REX_SILENT_(?:D_)?U\d+\(.*?\)\) (?=(?:REX|BANJO_HOT)_STORE_)')
MARKER = '// renut-ultimate: stores that change nothing are not made (tools/silent_stores.py, game-code idea 215)\n'
END = '// (end of tools/silent_stores.py)\n'
MACROS = MARKER + '''// Whether the memory holds something else than what is about to be stored there.
#if defined(__SWITCH__) && !defined(REX_SILENT_STORES_OFF)
#define REX_SILENT_D_U8(r, d, y) (__builtin_expect(REX_LOAD_D_U8(r, d) != (u8)(y), 0))
#define REX_SILENT_D_U16(r, d, y) (__builtin_expect(REX_LOAD_D_U16(r, d) != (u16)(y), 0))
#define REX_SILENT_D_U32(r, d, y) (__builtin_expect(REX_LOAD_D_U32(r, d) != (u32)(y), 0))
#define REX_SILENT_D_U64(r, d, y) (__builtin_expect(REX_LOAD_D_U64(r, d) != (u64)(y), 0))
#define REX_SILENT_U8(x, y) (__builtin_expect(REX_LOAD_U8(x) != (u8)(y), 0))
#define REX_SILENT_U16(x, y) (__builtin_expect(REX_LOAD_U16(x) != (u16)(y), 0))
#define REX_SILENT_U32(x, y) (__builtin_expect(REX_LOAD_U32(x) != (u32)(y), 0))
#define REX_SILENT_U64(x, y) (__builtin_expect(REX_LOAD_U64(x) != (u64)(y), 0))
#else
#define REX_SILENT_D_U8(r, d, y) true
#define REX_SILENT_D_U16(r, d, y) true
#define REX_SILENT_D_U32(r, d, y) true
#define REX_SILENT_D_U64(r, d, y) true
#define REX_SILENT_U8(x, y) true
#define REX_SILENT_U16(x, y) true
#define REX_SILENT_U32(x, y) true
#define REX_SILENT_U64(x, y) true
#endif
#define REX_SILENT_STORE(at) ((void)0)
''' + END


def load_rules(path):
    out = set()
    for n, l in enumerate(open(path, encoding='utf-8'), 1):
        q = l.split('#')[0].split()
        if q:
            if len(q) != 1 or not re.fullmatch(r'[0-9A-Fa-f]{8}', q[0]):
                sys.exit('silent_stores: %s:%d: not an address: %s' % (os.path.basename(path), n, l.strip()))
            out.add(int(q[0], 16))
    return out


def restore(text):
    return '\n'.join(OURS.sub(r'\1', l) for l in text.split('\n') if not MARK.match(l))


def mark(text, rules, done):
    out, func, k = [], None, 0
    for l in text.split('\n'):
        m = FUNC.match(l)
        if m:
            func, k = int(m.group(1), 16), 0
        elif func is not None and NOTE.match(l):
            at = func + 4 * k
            k += 1
            out.append(l)
            if at in rules and re.match(r'^\t// st(?:[bhw]|d|fs|fd)u?x? ', l):
                out.append('\tREX_SILENT_STORE(0x%08Xu);' % at)
                done.add(at)
            continue
        out.append(l)
    return '\n'.join(out)


def split_args(s):
    out, depth, cur = [], 0, ''
    for c in s:
        if c == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
            continue
        depth += (c in '([{') - (c in ')]}')
        cur += c
    return out + [cur.strip()]


def apply(text, st):
    """The comparison in front of each marked store; the marks go. A mark whose store is not the next one (a pass moved or
    joined it) goes alone."""
    out, pending, left, skip = [], False, 0, False
    for l in text.split('\n'):
        if l and not l[0].isspace() and l.rstrip().endswith('{'):
            skip, pending = bool(re.search(r'\bo_sub_', l)), False
        if MARK.match(l):
            pending, left = not skip, 4
            continue
        if pending and l.strip() and not l.strip().startswith('//'):
            m = STORE.match(l)
            if m:
                args = split_args(m.group(5))
                if len(args) == (3 if m.group(3) else 2) and not re.search(r'\+\+|--|[^=!<>]=[^=]', m.group(5)):
                    l = '%sif (REX_SILENT_%sU%s(%s)) %s' % (m.group(1), m.group(3) or '', m.group(4), ', '.join(args), l.strip())
                    st['tested'] += 1
                else:
                    st['left alone'] += 1
                pending = False
            else:
                left -= 1
                if left == 0 or 'goto ' in l or l.startswith(('loc_', '}')) or '_STORE_' in l:
                    st['left alone'] += 1
                    pending = False
        out.append(l)
    return '\n'.join(out)


def make(a):
    import miss_report as mr

    def read(path):
        d = {}
        for l in open(path, encoding='utf-8'):
            w = l.split()
            if not l.startswith('#'):
                d[' '.join(w[:-5]), int(w[-5])] = [int(x) for x in w[-4:]]
        return d
    now, was = read(a.make), read(a.minus) if a.minus else {}
    d = {k: [max(0, x - y) for x, y in zip(v, was.get(k, [0] * 4))] for k, v in now.items()}
    tmp = a.rules + '.sites'
    with open(tmp, 'w', encoding='utf-8') as f:
        for i, (k, v) in enumerate(d.items(), 1):
            if v[0]:
                f.write('%d %s %d %d %d %d 0\n' % (i, k[0], k[1], v[0], v[1], v[2]))
    site = {(s['path'], s['line']): s for s in mr.sites(tmp, a.gen, a.raw)}
    os.remove(tmp)
    total, out = sum(v[2] for v in d.values()) or 1, []
    # The census names lines of the files it was built from: in any other tree they are other instructions.
    hit = sum(v[2] for k, v in d.items() if k in site and re.match(r'st|dcbz', site[k]['insn'] or ''))
    if hit < 0.8 * total:
        sys.exit("silent_stores: only %.0f %% of the census's stores are stores in %s: not the generated code the census build was made from" % (100 * hit / total, a.gen))
    for k, (n, l1, l2, same) in sorted(d.items(), key=lambda x: -x[1][2]):
        s = site.get(k)
        if s and s['pc'] and '?' not in s['pc'] and l2 >= a.least * total and same >= a.same * n and re.match(r'st(?:[bhw]|d|fs)u?x? ', s['insn'] or ''):
            out.append('%s    # %s %s: %.1f %% of the stores\' L2 misses, %.0f %% of its stores change nothing' % (s['pc'], s['func'], s['insn'], 100 * l2 / total, min(100, 100 * same / n)))
    with open(a.rules, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# Stores that mostly find their value in place (tools/silent_stores.py), from a cache census of this game.\n' + '\n'.join(out) + '\n')
    print('%s: %d stores' % (a.rules, len(out)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--rules', default=RULES)
    for x in ('--mark', '--apply', '--restore'):
        ap.add_argument(x, action='store_true')
    ap.add_argument('--make', default='', help='logs/miss_silent.txt of a census: write the list')
    ap.add_argument('--minus', default='', help='an earlier one of the same run')
    ap.add_argument('--raw', default='')
    ap.add_argument('--least', type=float, default=0.001, help="a store's share of all stores' L2 misses")
    ap.add_argument('--same', type=float, default=0.9, help='the share of its stores that change nothing')
    a = ap.parse_args()
    if a.make:
        return make(a)
    on = os.environ.get('RENUT_SILENT_STORES', '1') != '0' and os.path.isfile(a.rules) and not a.restore
    rules, done, st = load_rules(a.rules) if on and a.mark else set(), set(), collections.Counter()
    for path in sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp'))) + ([] if a.mark else sorted(glob.glob(os.path.join(a.gen, 'hot', 'n_*.h')))):
        old = new = open(path, encoding='utf-8', newline='').read()
        if a.mark or a.restore:
            new = restore(new)
        if rules:
            new = mark(new, rules, done)
        if a.apply:
            new = apply(new, st)
        if new != old:
            open(path, 'w', encoding='utf-8', newline='').write(new)
    if a.mark or a.restore:
        pch = glob.glob(os.path.join(a.gen, '*_pch.h'))[0]
        old = new = open(pch, encoding='utf-8', newline='').read()
        if MARKER in new:
            i = new.index(MARKER)
            new = new[:i] + new[new.index(END, i) + len(END):]
        if on:
            new = new.rstrip('\n') + '\n' + MACROS
        if new != old:
            open(pch, 'w', encoding='utf-8', newline='').write(new)
    gone = sorted(rules - done)
    print('silent_stores: ' + ('taken out' if a.restore else '%d stores marked%s' % (len(done), '; no integer store at ' + ', '.join('%08X' % x for x in gone) if gone else '') if a.mark else
                               '%d stores made only where they change something, %d left alone' % (st['tested'], st['left alone'])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
