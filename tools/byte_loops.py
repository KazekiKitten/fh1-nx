#!/usr/bin/env python3
"""renut-ultimate (2026-12-13, game-code ideas 181 to 185): the 360 compiler's inlined strcmp, strlen, memcmp, memcpy and
strcpy loops eight bytes at a time.

Ported to FH1-nx (Wave 7-2): supports both flat REX_LOAD_U8(r.u32 + 0) / REX_STORE_U8(r.u32 + 0, v.u8) (FH1-nx's
generated form) and D-form REX_LOAD_D_U8(r.u32, 0) / REX_STORE_D_U8(r.u32, 0, v.u8).

  python tools/byte_loops.py --gen generated/default [--restore] [--check]
"""
import argparse
import collections
import glob
import os
import re
import sys

G = r'(?:(?:ctx\.|l_|ll_|m_)?r\d+)'
LOADB = re.compile(r'^(%s)\.u64 = REX_LOAD_(?:D_)?U8\((%s)\.u32(?: \+ |, )0\);$' % (G, G))
STEP = re.compile(r'^(%s)\.s64 = (%s)\.s64 \+ (-?1);$' % (G, G))
CMP = re.compile(r'^((?:ctx\.)?cr\d)\.compare<(u?int32_t)>\((%s)\.[su]32, (?:(0)|(%s)\.[su]32), xer\);$' % (G, G))
SUB = re.compile(r'^(%s)\.u64 = (%s)\.u64 - (%s)\.u64;$' % (G, G, G))
IF = re.compile(r'^if \((!?)((?:ctx\.)?cr\d)\.eq\) goto (\w+);$')
CTR = re.compile(r'^--((?:ctx\.)?ctr)\.u64;$')
IFCTR = re.compile(r'^if \(((?:ctx\.)?ctr)\.u32 != 0\) goto (\w+);$')
# Matches both D-form REX_STORE_D_U8[_C](ptr.u32, 0, val.u8) and flat REX_STORE_U8(ptr.u32 + 0, val.u8).
STOREB = re.compile(
    r'^(?:(?P<dfam>REX_STORE_D_)U8(?P<card>_C)?\((?P<dptr>%s)\.u32, 0, (?P<dval>%s)\.u8\)'
    r'|(?P<ffam>REX_(?:STACK_)?STORE_)U8\((?P<fptr>%s)\.u32 \+ 0, (?P<fval>%s)\.u8\));$' % (G, G, G, G)
)
LABEL = re.compile(r'^(loc_[0-9A-F]{8}):')
IGNORE = re.compile(r'^(?://.*|s\.Hit\(\d+\);|REX_LOOP_BARRIER(?:_W)?\(\);|if \(s\.Stopped\(\)\) return;|)$')
OURS = re.compile(r'^\tREX_SKIP_(?:STRCMP|STRLEN|MEMCMP|COPY|STRCPY)(?:_FLAT)?\(.*\);\s*$')
MARKER = '// renut-ultimate: the compiler\'s inlined byte loops eight at a time (tools/byte_loops.py, game-code ideas 181-185)\n'
END = '// (end of tools/byte_loops.py)\n'
MACROS = MARKER + '#include <rex/ppc/byte_loops.h>\n' + END


def recognise(label, body):
    """The line to put in front of a loop with these statements (its label to its backward goto), or None."""
    ops = []
    for t in body:
        t = re.sub(r'\s*//.*$', '', t).strip()
        if IGNORE.match(t):
            continue
        m = LOADB.match(t)
        if m:
            ops.append(('load',) + m.groups())
            continue
        m = STEP.match(t)
        if m:
            ops.append(('step',) + m.groups())
            continue
        m = CMP.match(t)
        if m:
            ops.append(('cmp',) + m.groups())
            continue
        m = SUB.match(t)
        if m:
            ops.append(('sub',) + m.groups())
            continue
        m = IF.match(t)
        if m:
            ops.append(('if',) + m.groups())
            continue
        m = CTR.match(t)
        if m:
            ops.append(('ctr',) + m.groups())
            continue
        m = IFCTR.match(t)
        if m:
            ops.append(('ifctr',) + m.groups())
            continue
        m = STOREB.match(t)
        if m:
            if m.group('dfam'):
                ops.append(('store', True, m.group('dfam'), '1' if m.group('card') else '0', m.group('dptr'), m.group('dval')))
            else:
                ops.append(('store', False, m.group('ffam'), '0', m.group('fptr'), m.group('fval')))
            continue
        return None
    kinds = [o[0] for o in ops]
    n = collections.Counter(kinds)
    steps = {o[1]: (int(o[3]), k) for k, o in enumerate(ops) if o[0] == 'step' and o[1] == o[2]}
    if len(steps) != n['step'] or not ops or kinds[-1] not in ('if', 'ifctr') or ops[-1][-1] != label:
        return None
    loads = [(o[1], o[2], k) for k, o in enumerate(ops) if o[0] == 'load']
    written = [o[1] for o in ops if o[0] in ('load', 'step', 'sub')]
    if len(written) != len(set(written)):
        twice = [r for r, c in collections.Counter(written).items() if c > 1]
        subs = [o for o in ops if o[0] == 'sub']
        if not (len(subs) == 1 and twice == [subs[0][1]] and written.count(subs[0][1]) == 2 and subs[0][1] in subs[0][2:]):
            return None
    pointers = {p for _, p, _ in loads}
    values = {v for v, _, _ in loads}
    if pointers & values or any(steps.get(p, (0, 0))[0] != 1 for p in pointers):
        return None
    if any(k > steps[p][1] for _, p, k in loads):
        return None
    at = {}
    for k, o in enumerate(ops):
        at.setdefault(o[0], []).append(k)
    last = len(ops) - 1
    if len(loads) == 2 and n['sub'] == 1 and not n['store'] and kinds[last] == 'if':
        (a, pa, _), (b, pb, _) = loads
        sub = ops[at['sub'][0]]
        if pa == pb or set(sub[2:4]) != {a, b} or at['sub'][0] < max(k for _, _, k in loads) or len(steps) != 2 or len(at['if']) != 2:
            return None
        diff, out = sub[1], ops[at['if'][0]]
        if out[3] == label or at['sub'][0] > at['if'][0] or min(steps[pa][1], steps[pb][1]) < at['if'][0]:
            return None
        cmps = [(k, ops[k]) for k in at.get('cmp', ())]
        if len(cmps) != 2 or cmps[0][0] > at['if'][0] or cmps[1][0] < at['if'][0]:
            return None
        (k1, c1), (k2, c2) = cmps
        back = ops[last]
        if c1[1] != out[2] or c2[1] != back[2]:
            return None
        if c1[4] == '0' and out[1] == '' and c1[3] in (a, b) and c2[4] == '0' and c2[3] == diff and back[1] == '':
            if c1[3] == diff and k1 > at['sub'][0]:
                return None
            if c1[3] != a:
                pa, pb = pb, pa
            return 'strcmp', '\tREX_SKIP_STRCMP(%s, %s, %s);' % (pa, pb, c2[1])
        if c1[4] == '0' and out[1] == '!' and c1[3] == diff and k1 > at['sub'][0] and back[1] == '!' and c2[4] is None:
            x, y = c2[3], c2[5]
            if x in (pa, pb) and y not in written and k2 > steps[x][1]:
                return 'memcmp', '\tREX_SKIP_MEMCMP(%s, %s, %s, %s, %s, %s);' % (pa, pb, x, y, c2[1], c2[2])
            if y in (pa, pb) and x not in written and k2 > steps[y][1]:
                return None
        return None
    if len(loads) != 1 or n['sub']:
        return None
    v, p, k0 = loads[0]
    if not n['store']:
        if len(steps) == 1 and n['cmp'] == 1 and n['if'] == 1 and len(ops) == 4:
            c = ops[at['cmp'][0]]
            if c[3] == v and c[4] == '0' and c[1] == ops[last][2] and ops[last][1] == '!' and at['cmp'][0] > k0:
                return 'strlen', '\tREX_SKIP_STRLEN(%s);' % p
        return None
    if n['store'] != 1:
        return None
    ks = at['store'][0]
    _, is_dform, fam, card, d, sval = ops[ks]
    if sval != v or d == p or d in values or steps.get(d, (0, 0))[0] != 1 or ks > steps[d][1] or ks < k0:
        return None
    if kinds[last] == 'ifctr':
        if len(steps) == 2 and n['ctr'] == 1 and len(ops) == 6 and ops[at['ctr'][0]][1] == ops[last][1]:
            if is_dform:
                return 'copy', '\tREX_SKIP_COPY(%s, %s, %s, %s, %s, (void)0);' % (d, p, ops[last][1], fam, card)
            return 'copy', '\tREX_SKIP_COPY_FLAT(%s, %s, %s, %s, (void)0);' % (d, p, ops[last][1], fam)
        return None
    if n['cmp'] != 1 or n['if'] != 1 or n['ctr']:
        return None
    c = ops[at['cmp'][0]]
    if c[4] != '0' or c[1] != ops[last][2] or ops[last][1] != '!':
        return None
    if c[3] == v and len(steps) == 2 and len(ops) == 6 and at['cmp'][0] > k0:
        if is_dform:
            return 'strcpy', '\tREX_SKIP_STRCPY(%s, %s, %s, %s, (void)0);' % (d, p, fam, card)
        return 'strcpy', '\tREX_SKIP_STRCPY_FLAT(%s, %s, %s, (void)0);' % (d, p, fam)
    left = c[3]
    if len(steps) == 3 and len(ops) == 7 and steps.get(left, (0, 0))[0] == -1 and at['cmp'][0] > steps[left][1] and left not in (v, d, p):
        if is_dform:
            return 'copy', '\tREX_SKIP_COPY(%s, %s, %s, %s, %s, (void)0);' % (d, p, left, fam, card)
        return 'copy', '\tREX_SKIP_COPY_FLAT(%s, %s, %s, %s, (void)0);' % (d, p, left, fam)
    return None


def one(text, st):
    lines, out, skip = text.split('\n'), [], False
    for x, l in enumerate(lines):
        if l and not l[0].isspace() and l.rstrip().endswith('{'):
            skip = bool(re.search(r'\bo_sub_', l))
        m = LABEL.match(l)
        if m and not skip:
            for y in range(x + 1, min(x + 45, len(lines))):
                if LABEL.match(lines[y]) or lines[y].startswith('}'):
                    break
                if 'goto %s;' % m.group(1) in lines[y]:
                    hit = recognise(m.group(1), lines[x + 1:y + 1])
                    if hit:
                        kind, line = hit
                        out.append(line)
                        st[kind] += 1
                    break
        out.append(l)
    return '\n'.join(out)


def restore(text):
    return '\n'.join(l for l in text.split('\n') if not OURS.match(l))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    on = os.environ.get('REX_BYTE_LOOPS', os.environ.get('RENUT_BYTE_LOOPS', '1')) != '0' and not a.restore
    st = collections.Counter()
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    if not files:
        sys.exit('ERROR (post-codegen patch): byte_loops: no *_recomp.*.cpp in %s' % a.gen)
    changed = 0
    for path in files:
        old = open(path, encoding='utf-8', newline='').read()
        if 'U8(' not in old and 'REX_SKIP_' not in old:
            continue
        new = restore(old)
        if on:
            new = one(new, st)
        if new != old:
            changed += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(new)
    pchs = glob.glob(os.path.join(a.gen, '*_pch.h'))
    if len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): byte_loops: no single *_pch.h in %s' % a.gen)
    pch = pchs[0]
    text = new = open(pch, encoding='utf-8', newline='').read()
    if MARKER in new:
        i = new.index(MARKER)
        new = new[:i] + new[new.index(END, i) + len(END):]
    if on:
        new = new.rstrip('\n') + '\n' + MACROS
    if new != text and not a.check:
        open(pch, 'w', encoding='utf-8', newline='\n').write(new)
    if a.restore:
        print('byte_loops --restore: done (%d files)' % changed)
    else:
        print('byte_loops%s: %d loops (%s; %d files)' % (
            ' (check only)' if a.check else '', sum(st.values()),
            ', '.join('%s %d' % kv for kv in sorted(st.items())) or 'none', changed))


if __name__ == '__main__':
    main()
