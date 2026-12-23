#!/usr/bin/env python3
"""Fails when a call of an inlined leaf (REX_INL, tools/inline_leaves.py) lost an argument to dead_ctx_defs.

A pass that analyses a tree which still has REX_INL calls does not see them as calls and drops their arguments as dead
(2026-12-21: 10,486 calls, the game crashed at boot in sub_824ECF48). Looks back from each REX_INL call to the previous
label or call for a REX_DEAD_DEF of a register the leaf reads before it writes it.

usage: check_inlined_args.py <generated/default>
"""
import glob
import re
import sys

FUNC = re.compile(r'^DEFINE_REX_FUNC\((\w+)\)')
WRITE = re.compile(r'^\s*ctx\.([rf]\d+)\.\w+ = (.*)')
USE = re.compile(r'ctx\.([rf]\d+)\b')
DEAD = re.compile(r'REX_DEAD_DEF\((\w+),')
CALL = re.compile(r'REX_INL\((\w+)\)\(ctx')


def inputs(body):
    """Registers read before the first write, in text order."""
    written, read = set(), set()
    for line in body:
        line = line.split('//')[0]
        if 'REX_DEAD_DEF' in line:
            continue
        m = WRITE.match(line)
        read |= set(USE.findall(m[2] if m else line)) - written
        if m:
            written.add(m[1])
    return read


def check(files):
    """files: name -> lines. Returns [(file, line number, leaf, register)]."""
    leaves = {}
    for lines in files.values():
        name = None
        for i, line in enumerate(lines):
            m = FUNC.match(line)
            if m:
                name, start = m[1], i + 1
            elif line == '}' and name:
                leaves[name] = (lines, start, i)
                name = None
    bad, needs = [], {}
    for path, lines in files.items():
        for i, line in enumerate(lines):
            m = CALL.search(line)
            if not m:
                continue
            leaf = m[1]
            if leaf not in needs:
                src, a, b = leaves[leaf]
                needs[leaf] = inputs(src[a:b])
            open_regs = set(needs[leaf])
            for j in range(i - 1, -1, -1):
                prev = lines[j]
                if prev.startswith(('loc_', '}', 'DEFINE_')) or '(ctx, base)' in prev or 'REX_CALL_INDIRECT' in prev:
                    break
                d, w = DEAD.search(prev), WRITE.match(prev)
                if d and d[1] in open_regs:
                    bad.append((path, i + 1, leaf, d[1]))
                    break
                if w:
                    open_regs.discard(w[1])
    return bad


def self_test():
    leaf = ['DEFINE_REX_FUNC(sub_1) {', '\tREX_STORE_U32(ctx.r3.u32 + 0, ctx.r4.u32);', '\tctx.r5.u64 = 0;', '}']
    def caller(*body):
        return {'a': leaf, 'b': ['DEFINE_REX_FUNC(sub_2) {', *body, '\tREX_INL(sub_1)(ctx, base);', '}']}
    dead3 = '\tREX_DEAD_DEF(r3, ctx.r3.u64 = 1);'
    assert len(check(caller(dead3))) == 1
    assert not check(caller(dead3, '\tctx.r3.u64 = 2;'))
    assert not check(caller('\tREX_DEAD_DEF(r5, ctx.r5.u64 = 1);'))
    assert not check(caller(dead3, 'loc_1:'))


if __name__ == '__main__':
    self_test()
    found = check({p: open(p, encoding='utf-8').read().split('\n') for p in glob.glob(sys.argv[1] + '/*_recomp.*.cpp')})
    for path, line, leaf, reg in found[:10]:
        print(f'{path}:{line}: {leaf} reads {reg}, whose write was dropped')
    print(f'check_inlined_args: {len(found)} calls of inlined leaves with a dropped argument')
    sys.exit(1 if found else 0)
