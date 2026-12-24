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


# FH1-nx: the Switch 2 has one copy of guest physical memory and moves the mirrored windows onto it by the address
# (the SDK's detail::PhysicalHostOffset); the same block is in the SDK's template.
OLD_OFFSET = '#if REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && !REX_ARCH_ARM64) ||'
SWITCH2_OFFSET = '''#if REX_PLATFORM_SWITCH2
#define REX_PHYS_HOST_OFFSET(addr)                                      \\
  ((u32)(addr) >= 0xE0000000u   ? 0ull - 0x40000000ull + 0x1000ull      \\
   : (u32)(addr) >= 0xC0000000u ? 0ull - 0x20000000ull                  \\
                                : 0ull)
#elif REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && !REX_ARCH_ARM64) ||'''


for path in sys.argv[1:]:
    with open(path, encoding='utf-8') as f:
        text = f.read()
    if 'REX_PLATFORM_SWITCH2' not in text:
        if text.count(OLD_OFFSET) != 1:
            sys.exit(f'{path}: the REX_PHYS_HOST_OFFSET block is not the expected one')
        text = text.replace(OLD_OFFSET, SWITCH2_OFFSET)
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)
        print(f'patched {path} (Switch 2)')
    if '#elif defined(__GNUC__) && !defined(__clang__)\n// sa2-nx' in text:
        continue
    old_define = '#else\n#define DEFINE_REX_FUNC(name)                                       \\\n  __attribute__((alias("__imp__" #name)))'
    if text.count(old_define) != 1:
        sys.exit(f'{path}: the DEFINE_REX_FUNC block is not the expected one')
    text = text.replace(old_define, GCC_DEFINE)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)
    print(f'patched {path}')
