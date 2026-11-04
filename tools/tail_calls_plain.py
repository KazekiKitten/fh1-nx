#!/usr/bin/env python3
"""FH1-nx: writes the generator's tail calls, REX_TAIL_CALL(f);, as the plain call and return the renut-nx post-codegen
tools parse: `f(ctx, base);` then `return;` (their generator's form). Run before them (tools/codegen_post.sh).

Why: those tools find calls by `name(ctx, base)`. A REX_TAIL_CALL was invisible to them, so a function that only
tail-calls looked like it reads no register: on 2026-11-04 dead_ctx_defs.py dropped `lwz r4,8(r3)` (the stack size)
ahead of sub_82A72890, a tail call to the CreateThread wrapper, and every guest thread failed to start on the PC. The
same blind spot makes a function with a tail call look call-free to leaf_locals.py and loop_locals.py.
On the Switch the macro is already this call and return (devkitA64's GCC: no musttail; -O3 makes sibling calls), so
the Switch code does not change; off the Switch [[clang::musttail]] is lost, which only costs stack depth.

    tail_calls_plain.py <generated module folder> ...       idempotent
"""
import glob
import os
import re
import sys

# A whole statement on its own line: the return goes on the next line, as the generator writes a call and return.
STATEMENT = re.compile(r'^(\t+)REX_TAIL_CALL\((\w+)\);$', re.M)
# Inside a one-line block (`if (...) [[unlikely]] { REX_TAIL_CALL(f); }`): call and return stay on that line.
INLINE = re.compile(r'REX_TAIL_CALL\((\w+)\);')


def rewrite(text):
    text, a = STATEMENT.subn(lambda m: f'{m[1]}{m[2]}(ctx, base);\n{m[1]}return;', text)
    text, b = INLINE.subn(r'\1(ctx, base); return;', text)
    return text, a, b


def main(folders):
    total_a = total_b = files = 0
    for folder in folders:
        for path in sorted(glob.glob(os.path.join(folder, '*_recomp.*.cpp'))):
            with open(path, encoding='utf-8') as f:
                text = f.read()
            new, a, b = rewrite(text)
            if new != text:
                with open(path, 'w', encoding='utf-8') as f:
                    f.write(new)
                files += 1
            total_a += a
            total_b += b
    print(f'tail_calls_plain: {total_a} tail calls as a call and return line, {total_b} inside one-line blocks; '
          f'{files} files written')


def self_test():
    src = ('\tREX_TAIL_CALL(__imp__sub_82A7CEF0);\n'
           '\tif (!PPCFPSCRRegister::FixedMode()) [[unlikely]] { REX_TAIL_CALL(ieee_sub_82000000); }\n')
    out, a, b = rewrite(src)
    assert out == ('\t__imp__sub_82A7CEF0(ctx, base);\n\treturn;\n'
                   '\tif (!PPCFPSCRRegister::FixedMode()) [[unlikely]] { ieee_sub_82000000(ctx, base); return; }\n'), out
    assert (a, b) == (1, 1)
    assert rewrite(out)[0] == out  # idempotent


if __name__ == '__main__':
    self_test()
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
