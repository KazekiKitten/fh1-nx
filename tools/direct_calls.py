#!/usr/bin/env python3
# Direct calls to game functions that have no hook (post-codegen step, run after every codegen).
#
# (From masseffect-nx via sa2-nx; banjo-nx: Banjo's hook sources and its flat app/generated tree.)
# With GCC every recompiled function sub_X is a weak alias of __imp__sub_X (DEFINE_REX_FUNC, <project>_pch.h),
# so that one of our REX_HOOK_RAW(sub_X) replaces it at link time. The codegen always calls sub_X, and the
# compiler cannot inline a weak function into another (a hook could replace it): not within the same file
# and not with LTO. This step changes `sub_X(ctx, base);` into `__imp__sub_X(ctx, base);` when sub_X has no
# hook, which is exactly the same function, but can now be inlined.
#
# Any 82xxxxxx address that appears in the app or SDK sources or in the hook tomls (banjo-nx: not
# config/renut_funcs.toml, the list of every function boundary) counts as hooked (the
# D3D trace builds its hooks with sub_##addr). That is slightly more than needed and safe.
#
# It does not touch masseffect_init.cpp or masseffect_register.cpp: the dispatch table for indirect calls still
# points to sub_X and sees the hooks. It has to be run again after every codegen (tools/codegen.sh does).
#
# Usage: python3 tools/direct_calls.py [--undo] [--dry-run] [--check] [--gen <generated folder>] [--hooked-list <file>]
#   --dry-run: count only, write nothing. --check: exit 1 if unhooked sub_X calls are still not direct, or if the
#   tree has no direct calls at all (a codegen that lost the step). Exit 1 also if no recomp files are found.
#   --undo: turn every __imp__sub_X call back into sub_X.
#   --redo: undo + convert in one pass, writing only files whose text really changes (post_codegen.py uses it).
#   --toml: the generator settings whose host_overridden_functions count as hooked (default: the base game's; Title
#   Update 4 has its own: its replacements are PINYON_GUEST_NATIVE's second address, which the source scan misses).
#   --hooked-list: a file with the sub_X names to treat as hooked, instead of scanning the sources.
#   Environment: REXSDK_DIR = SDK folder to scan for hooks (default <repo>/sdk).
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # repository root
APP = os.path.join(ROOT, 'app')
GEN = os.path.join(ROOT, 'generated', 'default')
_default_sdk = os.path.join(ROOT, '..', 'sdk-fh1nx')
SDK = os.environ.get('REXSDK_DIR') or (_default_sdk if os.path.isdir(_default_sdk) else os.path.join(ROOT, 'sdk'))
SOURCES = [os.path.join(APP, 'src'), os.path.join(APP, 'pinyon', 'src'),
           os.path.join(SDK, 'src'), os.path.join(SDK, 'include'),
           os.path.join(APP, 'CMakeLists.txt')]


# In C/C++ files only the code counts (from peggle2-nx, 2026-10-15; futari-nx found it first). Comments name addresses
# for the reader, and a native calls the original through __imp__sub_X: neither defines a hook.
CODE_SUFFIXES = ('.cpp', '.cc', '.c', '.h', '.hpp', '.inc')


def CodeOnly(text):
    text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
    text = re.sub(r'//[^\n]*', ' ', text)
    return re.sub(r'__imp__sub_[0-9A-Fa-f]{8}', ' ', text)


_HOOK_DEF_PATS = (
    re.compile(r'\b(?:REX_FUNC|REX_HOOK_RAW|REX_HOOK_STUB|REX_HOOK)\s*\(\s*(sub_[0-9A-Fa-f]{8})\s*\)(?!\s*;)'),
    re.compile(r'\bPINYON_GUEST_NATIVE\s*\(\s*([0-9A-Fa-f]{8})\b'),
    re.compile(r'\bPPC_FUNC\s*\(\s*(sub_[0-9A-Fa-f]{8})\s*\)(?!\s*;)'),
)


def hooked(gen=None, main_toml=None):
    names = set()
    # Respect rexglue's reference-copy list and host_overridden_functions so --redo never strips them.
    if gen:
        ref_h = os.path.join(gen, 'pinyon_shift_reference.h')
        if os.path.isfile(ref_h):
            for m in re.findall(r'REX_REFERENCE_FUNCTION\([^,]+,\s*(sub_[0-9A-Fa-f]{8})\)',
                                open(ref_h, encoding='utf-8', errors='ignore').read()):
                names.add('sub_' + m[4:].upper())
    main_toml = main_toml or os.path.join(ROOT, 'config', 'rexglue', 'analysis', 'main-xex.toml')
    if os.path.isfile(main_toml):
        mt = re.sub(r'(?m)(^|[ \t])#[^\n]*', ' ', open(main_toml, encoding='utf-8', errors='ignore').read())
        for block in re.findall(r'host_overridden_functions\s*=\s*\[(.*?)\]', mt, flags=re.S):
            for m in re.findall(r'(?<![0-9A-Fa-f])(8[238][0-9A-Fa-f]{6})(?![0-9A-Fa-f])', block):
                names.add('sub_' + m.upper())
    for root in SOURCES:
        if os.path.isfile(root):
            paths = [root]
        else:
            paths = [os.path.join(d, f) for d, _, fs in os.walk(root) for f in fs
                     if f.endswith(CODE_SUFFIXES)]
        for path in paths:
            try:
                text = open(path, encoding='utf-8', errors='ignore').read()
            except OSError:
                continue
            text = CodeOnly(text)
            for pat in _HOOK_DEF_PATS:
                for m in pat.finditer(text):
                    g = m.group(1).upper()
                    names.add('sub_' + g[-8:])
    return names


def main():
    undo = '--undo' in sys.argv
    # --redo: --undo and then the conversion, in memory, writing only the files whose final text differs. A new hook
    # then rewrites only the files that call it (the build recompiles those, not all ~138: mtime-based).
    redo = '--redo' in sys.argv
    dry = '--dry-run' in sys.argv or '--check' in sys.argv
    check = '--check' in sys.argv
    gen = sys.argv[sys.argv.index('--gen') + 1] if '--gen' in sys.argv else GEN
    if '--hooked-list' in sys.argv:
        with_hook = set(open(sys.argv[sys.argv.index('--hooked-list') + 1], encoding='utf-8').read().split())
    else:
        with_hook = hooked(gen, sys.argv[sys.argv.index('--toml') + 1] if '--toml' in sys.argv else None)
    call = re.compile(r'(?<![\w])sub_([0-9A-F]{8})\(ctx, base\);')
    direct = re.compile(r'__imp__sub_([0-9A-F]{8})\(ctx, base\);')
    changed = 0
    files = 0
    seen = 0
    already_direct = 0
    for f in sorted(os.listdir(gen)):
        if not re.match(r'\w+_recomp\.\d+\.cpp$', f):  # sa2-nx: <project>_recomp.N.cpp
            continue
        path = os.path.join(gen, f)
        text = open(path, encoding='utf-8').read()
        seen += 1
        already_direct += len(direct.findall(text))
        if undo:
            new_value, n = direct.subn(lambda m: 'sub_%s(ctx, base);' % m.group(1), text)
        else:
            def change(m):
                return m.group(0) if 'sub_' + m.group(1) in with_hook else '__imp__sub_%s(ctx, base);' % m.group(1)
            source = direct.sub(lambda m: 'sub_%s(ctx, base);' % m.group(1), text) if redo else text
            new_value = call.sub(change, source)
            n = len(call.findall(source)) - len(call.findall(new_value))
        if new_value != text:
            files += 1
            if not dry:
                open(path, 'w', encoding='utf-8', newline='\n').write(new_value)
        changed += n
    if seen == 0:
        sys.exit('ERROR (post-codegen patch): direct_calls: no *_recomp.N.cpp in %s' % gen)
    if not undo and changed == 0 and already_direct == 0:
        sys.exit('ERROR (post-codegen patch): direct_calls: neither sub_X calls to convert nor __imp__ direct '
                 'calls in %s; the generated call shape changed' % gen)
    if check and not undo:
        print('direct_calls --check: %d direct calls present, %d still convertible' % (already_direct, changed))
        if changed or already_direct == 0:
            sys.exit(1)
        return
    print('%s: %d calls in %d files; %d hooked addresses respected' %
          ('undone' if undo else 'direct' + (' (dry-run)' if dry else ''), changed, files, len(with_hook)))


if __name__ == '__main__':
    main()
