#!/usr/bin/env python3
"""blur-nx / renut-ultimate: the guest's sync, lwsync and eieio fences with the PowerPC's own orderings.

Ported to FH1-nx (Wave 7-2): adapts to FH1-nx's REX_PPC_SYNC() / REX_PPC_LWSYNC() / REX_PPC_EIEIO() macros
(which previously all lowered to full `dmb ish` via __atomic_thread_fence on AArch64):
  - sync:   dmb ish
  - lwsync: dmb ishld + dmb ishst  (load-load, load-store, store-store; no store-load drain!)
  - eieio:  dmb ishst              (store-store on cacheable memory)

  python tools/guest_fences.py --gen generated/default [--check] [--undo]
Idempotent.
"""
import argparse
import os
import re
import sys

FENCES = {
    'sync': ('REX_PPC_SYNC();', 'REX_GUEST_SYNC();'),
    'lwsync': ('REX_PPC_LWSYNC();', 'REX_GUEST_LWSYNC();'),
    'eieio': ('REX_PPC_EIEIO();', 'REX_GUEST_EIEIO();'),
}
COMMENT = re.compile(r'^\s*// (sync|lwsync|eieio)\s*$')
MARKER = '// rexglue ports: guest fences with the PowerPC orderings (tools/guest_fences.py)'
END = '// (end of tools/guest_fences.py)\n'
MACROS = MARKER + '''
#ifndef REX_GUEST_LWSYNC
#if defined(REX_GUEST_FENCES_LEGACY) || !defined(__aarch64__)
#define REX_GUEST_SYNC() REX_PPC_SYNC()
#define REX_GUEST_LWSYNC() REX_PPC_LWSYNC()
#define REX_GUEST_EIEIO() REX_PPC_EIEIO()
#else
#define REX_GUEST_SYNC() __asm__ __volatile__("dmb ish" ::: "memory")
#define REX_GUEST_LWSYNC() __asm__ __volatile__("dmb ishld\\n\\tdmb ishst" ::: "memory")
#define REX_GUEST_EIEIO() __asm__ __volatile__("dmb ishst" ::: "memory")
#endif
#endif
''' + END


def rewrite(text, undo):
    lines = text.split('\n')
    counts = {'sync': 0, 'lwsync': 0, 'eieio': 0}
    for i in range(1, len(lines)):
        m = COMMENT.match(lines[i - 1])
        if not m:
            continue
        kind = m.group(1)
        old, new = FENCES[kind]
        if undo:
            old, new = new, old
        stripped = lines[i].strip()
        if stripped == old:
            lines[i] = lines[i][:len(lines[i]) - len(lines[i].lstrip())] + new
            counts[kind] += 1
    return '\n'.join(lines), counts


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True, help='generated folder (*_recomp.N.cpp and *_pch.h)')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--undo', action='store_true')
    a = ap.parse_args()
    files = sorted(f for f in os.listdir(a.gen) if re.match(r'\w+_recomp\.\d+\.cpp$', f))
    pchs = [f for f in os.listdir(a.gen) if f.endswith('_pch.h')]
    if not files or len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): guest_fences: no *_recomp.N.cpp or no single *_pch.h in %s' % a.gen)
    total = {'sync': 0, 'lwsync': 0, 'eieio': 0}
    changed = 0
    for f in files:
        path = os.path.join(a.gen, f)
        text = open(path, encoding='utf-8').read()
        if 'REX_PPC_' not in text and 'REX_GUEST_' not in text:
            continue
        new, counts = rewrite(text, a.undo)
        if new != text:
            changed += 1
            if not a.check:
                open(path, 'w', encoding='utf-8', newline='\n').write(new)
        for k in total:
            total[k] += counts[k]
    pch = os.path.join(a.gen, pchs[0])
    text = new = open(pch, encoding='utf-8').read()
    if MARKER in new:
        s = new.index(MARKER)
        new = new[:s] + new[new.index(END, s) + len(END):]
    if not a.undo:
        new = new.rstrip('\n') + '\n' + MACROS
    if new != text and not a.check:
        open(pch, 'w', encoding='utf-8', newline='\n').write(new)
    print('guest_fences%s: sync %d, lwsync %d, eieio %d (%d files)' % (
        ' (check only)' if a.check else (' (undo)' if a.undo else ''),
        total['sync'], total['lwsync'], total['eieio'], changed))


if __name__ == '__main__':
    main()
