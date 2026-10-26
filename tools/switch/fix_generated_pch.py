#!/usr/bin/env python3
"""Brings the generated trees' pinyon_shift_pch.h up to the merged SDK's template (sdk-fh1nx, commit "The merged SDK
builds for the Switch"): devkitA64's GCC needs its own DEFINE_REX_FUNC (attributes after the declarator, or the weak
aliases are dropped and every sub_ is undefined at the link). REX_TAIL_CALL stays a plain call there: GCC refuses
[[gnu::musttail]] in a function that calls setjmp (ppc_setjmp, 9 generated units), and -O3 makes the others sibling
calls by itself.

FH1-nx/generated was produced by ShiftGlue's generator, whose code is the merged SDK's exactly; only this macro of
the template changed, so editing them in place equals regenerating. Idempotent; app/CMakeLists.txt runs it at
configure time on the three trees.

    fix_generated_pch.py <generated/default/pinyon_shift_pch.h> ...
"""
import sys

GCC_DEFINE = '''#elif defined(__GNUC__) && !defined(__clang__)
// sa2-nx (the Switch, devkitA64's GCC): GCC rejects attributes ahead of extern "C"
// ("attributes are not permitted in this position") and drops them silently: the
// weak alias is never emitted and the link fails much later with thousands of
// undefined sub_ symbols. After the declarator it emits both, __imp__ as the
// entry and the bare name as its weak alias.
#define DEFINE_REX_FUNC(name)                                       \\
  extern "C" REX_FUNC(name)                                         \\
      __attribute__((alias("__imp__" #name), weak, noinline));      \\
  REX_EXTERN(__imp__##name)
#else
#define DEFINE_REX_FUNC(name)                                       \\
  __attribute__((alias("__imp__" #name)))'''


for path in sys.argv[1:]:
    with open(path, encoding='utf-8') as f:
        text = f.read()
    if '#elif defined(__GNUC__) && !defined(__clang__)\n// sa2-nx' in text:
        continue
    old_define = '#else\n#define DEFINE_REX_FUNC(name)                                       \\\n  __attribute__((alias("__imp__" #name)))'
    if text.count(old_define) != 1:
        sys.exit(f'{path}: the DEFINE_REX_FUNC block is not the expected one')
    text = text.replace(old_define, GCC_DEFINE)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)
    print(f'patched {path}')
