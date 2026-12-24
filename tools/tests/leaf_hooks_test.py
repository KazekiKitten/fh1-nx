#!/usr/bin/env python3
"""tools/leaf_dead_stores.py: a mid-asm hook that takes the whole ctx reads every register and does not end the function."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import leaf_dead_stores as lds  # noqa: E402

lds.MID_ASM_HOOKS = {'Hook'}
BODY = """\
\t// cmplwi cr6,r5,0
%s
\t\treturn;
\t}
\tcr6.compare<uint32_t>(ctx.r5.u32, 0, xer);
\t// mr r3,r4
\tctx.r3.u64 = ctx.r4.u64;
\t// blr
\treturn;
""".split('\n')


def first(test):
    lines = [line % test if '%s' in line else line for line in BODY]
    return lds.parse_function(lines)[0]


ctx = first('\tif ([&] { const bool rex_hook_result = (Hook(ctx, base, ctx.r4));\tcr6 = ctx.cr6;  return rex_hook_result; }()) {')
assert ctx.use == lds.ALL and ctx.exit and ctx.succ == [1], (ctx.use, ctx.exit, ctx.succ)
ref = first('\tif (Hook(ctx.r7)) {')
assert ref.use != lds.ALL and ref.use & lds.R(7) and ref.exit and ref.succ == [1], (ref.use, ref.exit, ref.succ)
print('leaf_hooks: ok')
