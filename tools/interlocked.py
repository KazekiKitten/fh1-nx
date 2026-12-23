#!/usr/bin/env python3
"""renut-ultimate (2026-12-13, game-code idea 207): the 360 compiler's interlocked loops as one pair of exclusives.

Ported to FH1-nx (Wave 7-2): matches FH1-nx's std::atomic<uint32_t>*->compare_exchange_strong(...) form inside
REX_ENTER_GLOBAL_LOCK_RESERVATION() / REX_LEAVE_GLOBAL_LOCK(), keeping the global lock discipline intact and replacing
the lwarx..compare_exchange_strong body with REX_INTERLOCKED_ADD / REX_INTERLOCKED_SET (ldaxr + stlxr loop on AArch64,
exact acquire-release semantics matching memory_order_acq_rel).

  python tools/interlocked.py --gen generated/default [--restore] [--check]
"""
import argparse
import collections
import glob
import os
import re
import sys

G = r'(?:(?:ctx\.|l_|ll_|m_)?r\d+)'
LABEL = re.compile(r'^(loc_[0-9A-F]{8}):\s*$')
SKIP = re.compile(r'^(?:s\.Hit\(\d+\);|REX_LOOP_BARRIER(?:_W)?\(\);|//.*|)$')
LOCK_ENTER = re.compile(r'^REX_ENTER_GLOBAL_LOCK_RESERVATION\(\);$')
LOCK_LEAVE = re.compile(r'^REX_LEAVE_GLOBAL_LOCK\(\);$')
MSR_WRITE = re.compile(r'^ctx\.msr = ')
EA_DEF = re.compile(r'^((?:ctx\.)?ea) = (%s)\.u32;$' % G)
LOAD_RES = re.compile(r'^(\w+(?:\.\w+)?)\.u32 = \*\(uint32_t\*\)REX_RAW_ADDR\((?:ctx\.)?ea\);$')
BSWAP_LOAD = re.compile(r'^(%s)\.u64 = __builtin_bswap32\((\w+(?:\.\w+)?)\.u32\);$' % G)
ADDI = re.compile(r'^(%s)\.s64 = (%s)\.s64 \+ (-?\d+);$' % (G, G))
ADD = re.compile(r'^(%s)\.u64 = (%s)\.u64 \+ (%s)\.u64;$' % (G, G, G))
FLAG = re.compile(r'^((?:ctx\.)?cr0)\.(lt|gt) = 0;$')
CAS_ATOMIC = re.compile(
    r'^\{ uint32_t expected = uint32_t\((\w+(?:\.\w+)?)\.s32\); '
    r'((?:ctx\.)?cr0)\.eq = reinterpret_cast<std::atomic<uint32_t>\*>\(REX_RAW_ADDR\((?:ctx\.)?ea\)\)'
    r'->compare_exchange_strong\(expected, uint32_t\(__builtin_bswap32\((%s)\.s32\)\), '
    r'std::memory_order_acq_rel, std::memory_order_acquire\); \}$' % G
)
BACK = re.compile(r'^if \(!((?:ctx\.)?cr0)\.eq\) goto (loc_[0-9A-F]{8});$')
NEW, OLD, DONE = '#if defined(REX_INTERLOCKED)', '#else  // (tools/interlocked.py)', '#endif  // (tools/interlocked.py)'
SOON = re.compile(r'^\tREX_INTERLOCKED_SOON\(.*\);\s*$')
MARKER = '// renut-ultimate: the interlocked loops as one pair of exclusives (tools/interlocked.py, game-code idea 207)\n'
TAIL = '// (end of tools/interlocked.py)\n'
MACROS = MARKER + '#include <rex/ppc/interlocked.h>\n' + TAIL


def recognise(label, lines):
    """Returns (first_idx, last_idx, replacement_lines) for the lwarx..CAS slice inside the loop, or None."""
    body = [(k, re.sub(r'\s*//.*$', '', l).strip()) for k, l in enumerate(lines)]
    body = [(k, t) for k, t in body if not SKIP.match(t)]
    if len(body) < 8:
        return None
    if not any(CAS_ATOMIC.match(t) for _, t in body):
        return None
    # Locate the lwarx start (ea = ptr.u32) inside the body.
    start = None
    for idx, (_, t) in enumerate(body):
        if EA_DEF.match(t) and idx + 2 < len(body) and LOAD_RES.match(body[idx + 1][1]) and BSWAP_LOAD.match(body[idx + 2][1]):
            start = idx
            break
    if start is None:
        return None
    a = EA_DEF.match(body[start][1])
    b = LOAD_RES.match(body[start + 1][1])
    c = BSWAP_LOAD.match(body[start + 2][1])
    ea, ptr, res = a.group(1), a.group(2), b.group(1)
    if c.group(2) != res:
        return None
    t_reg = c.group(1)
    at = start + 3
    plus, total = None, None
    m = ADDI.match(body[at][1])
    if m and m.group(2) == t_reg:
        total, plus, at = m.group(1), m.group(3), at + 1
    else:
        m = ADD.match(body[at][1])
        if m and t_reg in m.groups()[1:]:
            other = m.group(3) if m.group(2) == t_reg else m.group(2)
            if other in (t_reg, m.group(1)):
                return None
            total, plus, at = m.group(1), other + '.s64', at + 1
    if at + 3 >= len(body):
        return None
    again = EA_DEF.match(body[at][1])
    lt = FLAG.match(body[at + 1][1])
    gt = FLAG.match(body[at + 2][1])
    cas = CAS_ATOMIC.match(body[at + 3][1])
    if not (again and lt and gt and cas):
        return None
    if again.group(2) != ptr or {lt.group(2), gt.group(2)} != {'lt', 'gt'}:
        return None
    cr = cas.group(2)
    if {lt.group(1), gt.group(1)} != {cr} or cas.group(1) != res:
        return None
    # Verify the back-edge matches our label and uses the same cr field.
    back = BACK.match(body[-1][1])
    if not back or back.group(1) != cr or back.group(2) != label:
        return None
    # Verify nothing unexpected sits between CAS and back-edge (only mtmsrd / REX_LEAVE_GLOBAL_LOCK).
    for _, mid in body[at + 4:-1]:
        if not (MSR_WRITE.match(mid) or LOCK_LEAVE.match(mid)):
            return None
    v = cas.group(3)
    if (v != total if plus is not None else v == t_reg) or t_reg == ptr or total == ptr:
        return None
    if plus is not None:
        op = 'REX_INTERLOCKED_ADD(%s, %s, %s, %s, %s, (void));' % (t_reg, total, res, ea, plus)
    else:
        op = 'REX_INTERLOCKED_SET(%s, %s, %s, %s.u32, (void));' % (t_reg, res, ea, v)
    first_k = body[start][0]
    last_k = body[at + 3][0]
    repl = ['\t' + x for x in ('%s = %s.u32;' % (ea, ptr), op, '%s.lt = 0;' % cr, '%s.gt = 0;' % cr, '%s.eq = 1;' % cr)]
    return first_k, last_k, repl


def one(text, st):
    lines, out, skip, x = text.split('\n'), [], False, 0
    while x < len(lines):
        l = lines[x]
        if l and not l[0].isspace() and l.rstrip().endswith('{'):
            skip = bool(re.search(r'\bo_sub_', l))
        out.append(l)
        m = LABEL.match(l)
        x += 1
        if not m or skip:
            continue
        for y in range(x, min(x + 35, len(lines))):
            if lines[y].startswith(('loc_', '}')):
                break
            s = lines[y].strip()
            if s == 'if (!cr0.eq) goto %s;' % m.group(1) or s == 'if (!ctx.cr0.eq) goto %s;' % m.group(1):
                hit = recognise(m.group(1), lines[x:y + 1])
                if hit is not None:
                    first, last, new = hit
                    old = lines[x + first:x + last + 1]
                    out += lines[x:x + first] + [NEW] + new + [OLD] + old + [DONE] + lines[x + last + 1:y + 1]
                    st['set' if '_SET(' in new[1] else 'add'] += 1
                    x = y + 1
                break
    return '\n'.join(out)


def restore(text):
    out, state = [], 0
    for l in text.split('\n'):
        if l == NEW:
            state = 1
        elif l == OLD and state == 1:
            state = 0
        elif l == DONE or SOON.match(l):
            continue
        elif state == 0:
            out.append(l)
    return '\n'.join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--check', action='store_true', help='count only')
    a = ap.parse_args()
    on = os.environ.get('REX_INTERLOCKED', os.environ.get('RENUT_INTERLOCKED', '1')) != '0' and not a.restore
    st = collections.Counter()
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    if not files:
        sys.exit('ERROR (post-codegen patch): interlocked: no *_recomp.*.cpp in %s' % a.gen)
    changed = 0
    for path in files:
        old = open(path, encoding='utf-8', newline='').read()
        if 'compare_exchange_strong' not in old and 'REX_INTERLOCKED' not in old:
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
        sys.exit('ERROR (post-codegen patch): interlocked: no single *_pch.h in %s' % a.gen)
    pch = pchs[0]
    text = new = open(pch, encoding='utf-8', newline='').read()
    if MARKER in new:
        i = new.index(MARKER)
        new = new[:i] + new[new.index(TAIL, i) + len(TAIL):]
    if on:
        new = new.rstrip('\n') + '\n' + MACROS
    if new != text and not a.check:
        open(pch, 'w', encoding='utf-8', newline='\n').write(new)
    if a.restore:
        print('interlocked --restore: done (%d files)' % changed)
    else:
        print('interlocked%s: %d loops (%s; %d files)' % (
            ' (check only)' if a.check else '', sum(st.values()),
            ', '.join('%s %d' % kv for kv in sorted(st.items())) or 'none', changed))


if __name__ == '__main__':
    main()
