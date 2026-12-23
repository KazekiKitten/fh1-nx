#!/usr/bin/env python3
"""D-form guest accesses with the register and the displacement apart (renut_nx_ultimate_base: masseffect-nx's
dform_disp_split, ports 891 and 904, game-code idea 310), as a text step because FH1's generator has no such option.

    REX_LOAD_U32(ctx.r31.u32 + 52)            ->  REX_LOAD_U32_AT(ctx.r31.u32, 52)
    REX_STACK_STORE_U64(ctx.r1.u32 + -16, v)  ->  REX_STACK_STORE_U64_AT(ctx.r1.u32, -16, v)

base + (u32)(r + d) is an address GCC knows nothing about: each access adds d in 32 bits and may alias the next one.
base + zext(r) + d shares one add, puts d in the instruction (ldp / stp too) and lets GCC see that two fields of one
object do not overlap, so a store no longer drops the fields already loaded.

Exact: the two differ only where r + d leaves 32 bits.
  - d >= 0: the access would be to the first 32 KB of the guest's memory, which the console does not map: the game would
    have crashed there.
  - d < 0 off a pointer near null reads the top of the 0xE0000000 view (NCAA 14 does it, port 891): left as it is.
  - r1 points into a guest stack (0x70000000 up): any 16-bit d stays inside, so r1 takes both signs.

One line stays one line, no branch is added: a PGO profile of the tree stays valid. Last step of tools/codegen_post.sh:
the other steps know only the old form (--restore before them).

  tools/dform.py --gen <generated folder> [--restore]      tools/dform.py --self-test
"""
import argparse
import glob
import os
import re
import sys

KINDS = 'U8|U16|U32|U64|F32|F64|F64ANY|F32ANY|F32BE|F64BE'
SITE = re.compile(r'\bREX_(STACK_)?(LOAD|STORE)_(%s)\(((?:ctx\.)?\w+\.u32) \+ (-?\d+)(?=[,)])' % KINDS)
BACK = re.compile(r'\bREX_((?:STACK_)?(?:LOAD|STORE)_(?:%s))_AT\(((?:ctx\.)?\w+\.u32), (-?\d+)(?=[,)])' % KINDS)
R1 = re.compile(r'(?:ctx\.r1|r1l|l_r1)\.u32$')
BEGIN = '// FH1-nx: D-form accesses, register and displacement apart (tools/dform.py)\n'
END = '// (end of tools/dform.py)\n'


def macros():
    out = [BEGIN, '#if REX_PLATFORM_SWITCH && !defined(REX_DFORM_OFF)  // REX_PHYS_HOST_OFFSET is 0 there\n',
           '#define REX_ADDR_AT(r, d) (base + (u64)(u32)(r) + (int64_t)(d))\n']
    off = ['#else\n']
    for bits in ('8', '16', '32', '64'):
        for stack, qual in (('', 'REX_GUEST_VOLATILE'), ('STACK_', 'REX_STACK_QUAL')):
            swap = '(' if bits == '8' else '__builtin_bswap%s(' % bits
            mem = '*(%s u%s*)REX_ADDR_AT(r, d)' % (qual, bits)
            out.append('#define REX_%sLOAD_U%s_AT(r, d) %s%s)\n' % (stack, bits, swap, mem))
            out.append('#define REX_%sSTORE_U%s_AT(r, d, y) (%s = %sy))\n' % (stack, bits, mem, swap))
    out += ['#define REX_LOAD_F32_AT(r, d) RexFloatFromBigEndian(REX_ADDR_AT(r, d))\n',
            '#define REX_LOAD_F64_AT(r, d) rex::ppc::DoubleFromBigEndian(REX_ADDR_AT(r, d))\n',
            '#define REX_LOAD_F64ANY_AT(r, d) double(REX_LOAD_F32_AT(r, d))\n',
            '#define REX_STORE_F32ANY_AT(r, d, v) rex::ppc::FloatToBigEndian(REX_ADDR_AT(r, d), float(v))\n']
    for stack in ('', 'STACK_'):
        out.append('#define REX_%sSTORE_F32BE_AT(r, d, v) rex::ppc::FloatToBigEndian(REX_ADDR_AT(r, d), float(v))\n' % stack)
        out.append('#define REX_%sSTORE_F64BE_AT(r, d, v) rex::ppc::DoubleToBigEndian(REX_ADDR_AT(r, d), (v))\n' % stack)
    for m in out[3:]:
        name, args = re.match(r'#define (\w+)_AT\(r, d(.*?)\)', m).groups()
        off.append('#define %s_AT(r, d%s) %s((r) + (d)%s)\n' % (name, args, name, args))
    return ''.join(out + off + ['#endif\n', END])


def split(m):
    stack, op, kind, reg, d = m.groups()
    if int(d) < 0 and not R1.search(reg):
        return m.group(0)
    return 'REX_%s%s_%s_AT(%s, %s' % (stack or '', op, kind, reg, d)


def self_test():
    text = ('a = REX_LOAD_U32(ctx.r31.u32 + 52); b = REX_LOAD_U32(r11.u32 + -4);\n'
            'REX_STACK_STORE_U64(ctx.r1.u32 + -16, REX_LOAD_U8(l_r3.u32 + 0));\n'
            'c = REX_LOAD_U32(ctx.r3.u32 + ctx.r4.u32); d = REX_LOAD_U32(ea); e = REX_LOAD_U32(r9.u32 + 8 + 4);\n')
    want = ('a = REX_LOAD_U32_AT(ctx.r31.u32, 52); b = REX_LOAD_U32(r11.u32 + -4);\n'
            'REX_STACK_STORE_U64_AT(ctx.r1.u32, -16, REX_LOAD_U8_AT(l_r3.u32, 0));\n'
            'c = REX_LOAD_U32(ctx.r3.u32 + ctx.r4.u32); d = REX_LOAD_U32(ea); e = REX_LOAD_U32(r9.u32 + 8 + 4);\n')
    assert SITE.sub(split, text) == want, SITE.sub(split, text)
    assert BACK.sub(r'REX_\1(\2 + \3', want) == text
    print('dform --self-test: OK')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen')
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--self-test', action='store_true')
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    pchs = glob.glob(os.path.join(a.gen, '*_pch.h'))
    if len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): dform: no single *_pch.h in %s' % a.gen)
    sites = changed = 0
    for path in sorted(glob.glob(os.path.join(a.gen, '*.cpp')) + glob.glob(os.path.join(a.gen, '*.h'))):
        old = open(path, encoding='utf-8', newline='').read()
        if path == pchs[0]:
            new = re.sub(re.escape(BEGIN) + '.*?' + re.escape(END), '', old, flags=re.S)
            if not a.restore:
                new += macros()
        elif a.restore:
            new, n = BACK.subn(r'REX_\1(\2 + \3', old)
            sites += n
        else:
            new = SITE.sub(split, old)
            sites += new.count('_AT(') - old.count('_AT(')
        if new != old:
            changed += 1
            open(path, 'w', encoding='utf-8', newline='').write(new)
    print('dform%s: %d accesses, %d files changed' % (' --restore' if a.restore else '', sites, changed))


if __name__ == '__main__':
    main()
