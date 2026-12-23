#!/usr/bin/env python3
"""Game-code batch 4 (renut-ultimate, 2026-12-14): late exact forms.

Ported to FH1-nx (Wave 7-2): exact `shifts` (slw/srw/sraw as 64-bit shifts) and `zeros` (cntlzw as __builtin_clzg / CLZ
and REX_CNTLZW_ZERO when only bit 5 is read). Skips renut-specific `cold` (RexCallTarget) and `stack` (REX_STACK_STORE_U32
already separate from REX_STORE_D_U32 in FH1-nx).

  python tools/late_forms.py --gen generated/default [--restore] [--check]
"""
import argparse
import collections
import glob
import os
import re
import sys

ALL = ('shifts', 'zeros')
MARKER = '// rexglue ports: the late forms of the generated code (tools/late_forms.py, game-code ideas 235, 236)\n'
END = '// (end of tools/late_forms.py)\n'
BLOCK = MARKER + '''#ifndef REX_CNTLZW
#if defined(__has_builtin) && defined(__aarch64__)
#if __has_builtin(__builtin_clzg)
#define REX_CNTLZW(x) ((uint32_t)__builtin_clzg((uint32_t)(x), 32))
#endif
#endif
#ifndef REX_CNTLZW
#define REX_CNTLZW(x) ((uint32_t)(x) == 0 ? 32u : (uint32_t)__builtin_clz((uint32_t)(x)))
#endif
#define REX_CNTLZW_ZERO(x) ((uint64_t)((uint32_t)(x) == 0) << 5)  // only bit 5 of it is read
#endif
''' + END
X = r'((?:ctx\.|l_|ll_)?r\d+l?)'
BIT5 = r'(?:>> 5\) & 0x1u?\)|>> 4\) & 0x2u?\)|>> 3\) & 0x4u?\)|>> 2\) & 0x8u?\)|>> 1\) & 0x10u?\)|>> 5\);|, 27\) & 0x1|, 28\) & 0x2|, 29\) & 0x4|, 30\) & 0x8|, 31\) & 0x10)'

LINES = {
    'shifts': [
        (re.compile(r'\.u64 = ' + X + r'\.u8 & 0x20 \? 0 : \(' + X + r'\.u32 << \(\1\.u8 & 0x3F\)\);$'),
         r'.u64 = uint32_t(uint64_t(\2.u32) << (\1.u8 & 0x3F));',
         re.compile(r'\.u64 = uint32_t\(uint64_t\(' + X + r'\.u32\) << \(' + X + r'\.u8 & 0x3F\)\);$'),
         r'.u64 = \2.u8 & 0x20 ? 0 : (\1.u32 << (\2.u8 & 0x3F));'),
        (re.compile(r'\.u64 = ' + X + r'\.u8 & 0x20 \? 0 : \(' + X + r'\.u32 >> \(\1\.u8 & 0x3F\)\);$'),
         r'.u64 = uint64_t(\2.u32) >> (\1.u8 & 0x3F);',
         re.compile(r'\.u64 = uint64_t\(' + X + r'\.u32\) >> \(' + X + r'\.u8 & 0x3F\);$'),
         r'.u64 = \2.u8 & 0x20 ? 0 : (\1.u32 >> (\2.u8 & 0x3F));'),
    ],
    'zeros': [
        (re.compile(r'\.u64 = ' + X + r'\.u32 == 0 \? 32 : __builtin_clz\(\1\.u32\);$'),
         r'.u64 = REX_CNTLZW(\1.u32);',
         re.compile(r'\.u64 = REX_CNTLZW(?:_ZERO)?\(' + X + r'\.u32\);$'),
         r'.u64 = \1.u32 == 0 ? 32 : __builtin_clz(\1.u32);'),
    ],
}
SRAW_N = re.compile(r'^\ttemp\.u32 = ' + X + r'\.u32 & 0x3F;$')
SRAW = re.compile(r'^(\t' + X + r'\.s64 = )' + X + r'\.s32 >> temp\.u32;$')
SRAW_BACK = re.compile(r'^(\t' + X + r'\.s64 = )int64_t\(' + X + r'\.s32\) >> \(' + X + r'\.u32 & 0x3F\);  // sraw$')
CLZ = re.compile(r'^(\t' + X + r'\.u64 = )REX_CNTLZW\(' + X + r'\.u32\);$')


def restore(lines):
    out = []
    for l in lines:
        if '// sraw' in l:
            m = SRAW_BACK.match(l)
            if m:
                l = '%s%s.s32 >> temp.u32;' % (m.group(1), m.group(3))
        if 'uint64_t(' in l or 'REX_CNTLZW' in l:
            for form in LINES.values():
                for _, _, back, text in form:
                    l = back.sub(text, l)
        out.append(l)
    return out


def write(lines, forms, n):
    out, amount = [], None
    want_shifts = 'shifts' in forms
    want_zeros = 'zeros' in forms
    for l in lines:
        if want_shifts and 'temp.u32 = ' in l:
            m = SRAW_N.match(l)
            if m:
                amount = m.group(1)
        elif amount is not None and not l.startswith('\t//'):
            if ' >> temp.u32;' in l:
                s = SRAW.match(l)
                if s:
                    l = '%sint64_t(%s.s32) >> (%s.u32 & 0x3F);  // sraw' % (s.group(1), s.group(3), amount)
                    n['shifts'] += 1
            amount = None
        if want_shifts and '0x20 ? 0 :' in l:
            for pat, text, _, _ in LINES['shifts']:
                l, k = pat.subn(text, l)
                n['shifts'] += k
        if want_zeros and '__builtin_clz(' in l:
            for pat, text, _, _ in LINES['zeros']:
                l, k = pat.subn(text, l)
                n['zeros'] += k
        out.append(l)
    if want_zeros:
        for i in range(len(out) - 1):
            if 'REX_CNTLZW(' not in out[i]:
                continue
            m = CLZ.match(out[i])
            if not m:
                continue
            dst = m.group(2)
            j = i + 1
            while j < len(out) and out[j].lstrip().startswith('//'):
                j += 1
            if j < len(out) and re.search(r'(?<![\w.])' + re.escape(dst) + r'\.u(?:32|64)(?: ' + BIT5 + '|' + BIT5 + ')', out[j]):
                if re.match(r'^\t' + re.escape(dst) + r'\.\w+ =', out[j]):
                    out[i] = out[i].replace('REX_CNTLZW(', 'REX_CNTLZW_ZERO(')
                    n['zeros_bit5'] += 1
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    env = os.environ.get('REX_LATE_FORMS', os.environ.get('RENUT_LATE_FORMS', ''))
    if a.restore or env == '0':
        forms = set()
    elif env:
        forms = {s.strip() for s in env.split(',') if s.strip() in ALL}
    else:
        forms = set(ALL)
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))
    if not files:
        sys.exit('ERROR (post-codegen patch): late_forms: no *_recomp.*.cpp in %s' % a.gen)
    n = collections.Counter()
    changed = 0
    for path in files:
        old = open(path, encoding='utf-8', newline='').read()
        if not any(k in old for k in ('0x20 ? 0 :', '__builtin_clz(', 'temp.u32 =', 'REX_CNTLZW', '// sraw')):
            continue
        lines = restore(old.split('\n'))
        if forms:
            lines = write(lines, forms, n)
        new = '\n'.join(lines)
        if new != old:
            changed += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(new)
    pchs = glob.glob(os.path.join(a.gen, '*_pch.h'))
    if len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): late_forms: no single *_pch.h in %s' % a.gen)
    pch = pchs[0]
    text = new = open(pch, encoding='utf-8', newline='').read()
    if MARKER in new:
        s = new.index(MARKER)
        new = new[:s] + new[new.index(END, s) + len(END):]
    if forms:
        new = new.rstrip('\n') + '\n' + BLOCK
    if new != text and not a.check:
        open(pch, 'w', encoding='utf-8', newline='\n').write(new)
    if a.restore:
        print('late_forms --restore: done (%d files)' % changed)
    else:
        print('late_forms%s: %s (%d files)' % (
            ' (check only)' if a.check else '',
            ', '.join('%s %d' % kv for kv in sorted(n.items())) or 'none', changed))


if __name__ == '__main__':
    main()
