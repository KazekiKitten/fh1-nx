#!/usr/bin/env python3
# FH1-nx: copied from sa2-nx tools/ (2026-10-27).
"""Writes app/hot_functions.ld: the functions that ran most on the console grouped at the start of .text (passed to
the Switch link with -Wl,--section-ordering-file when SA2_SWITCH_HOT_ORDER is on; from nfsmw-nx's orden_funciones.ld
and tools/calientes.py).

Why: the NRO has ~55 MB of code and the Cortex-A57 has a 48 KB instruction cache and a small TLB. Hot functions
scattered across the whole image cost instruction-cache and TLB misses on every far call; grouped, the hot set spans
a few hundred KB. Only placement changes (every function already has its own section, -ffunction-sections).

Input: one or more console profiles (logs/rex/rex_profile.log, switch_profile_stacks = true) and the ELF of the build
that recorded each (out/nx/elf/...). Every sampled address (pc, lr and the stack frames) adds the share of samples it
appeared in to its function, over every thread and interval.

  python tools/hot_order.py --profile <rex_profile.log> <elf> [--profile <log2> <elf2> ...] [--count 1500]

The samples miss most of what runs: some 13,000 functions run in a race, 17 MB of the 77 MB of code, and the ones not
listed lie one by one over all of it, each on its own TLB page. The second mode adds them after the sampled ones, by
their PGO counts, so that the whole running set is one range (fh1_code_blocks.cpp moves that range to 2 MB blocks):

  python tools/hot_order.py --add-pgo pgo <elf> [--min-arcs 300]

THE TRAP (nfsmw-nx): the linker places what this file lists BEFORE everything in its own script, including libnx's
start-up code. The first line inside .text must be KEEP (*(.crt0)), and every build is checked for _start at 0
(tools/check_switch_build.py).
"""
import argparse
import bisect
import collections
import glob
import os
import re
import subprocess

import pgo_activity

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEVKITA64 = next((d + '/devkitA64/bin/' for d in (os.environ.get('DEVKITPRO', ''), 'C:/devkitPro', '/opt/devkitpro')
                  if d and os.path.isdir(d + '/devkitA64/bin')), 'C:/devkitPro/devkitA64/bin/')
EXE = '.exe' if os.name == 'nt' else ''

# Assembly routines of newlib with no per-function section: named by archive member (nfsmw-nx's list).
LIBC_OBJECTS = ['memcpy', 'memmove', 'memset', 'memcmp', 'strcmp', 'strlen']
WAITING = re.compile(r'__syscall_|^svc|nanosleep|cond_wait|cond_timedwait|condvarWait|WaitProcessWideKey|'
                     r'WaitSynchronization|SleepThread|poll$|eventWait|PosixCondition.*Wait|'
                     r'XObject.*Wait|NtWaitFor|KeWaitFor|WaitForSingleObject|WaitForMultipleObjects|'
                     r'RunMainMessageLoop|AsyncPresentMain')
COLD_BOILERPLATE = {'_start', '__libnx_init', '__libnx_exception_entry', '??',
                    '_EntryWrap', '__thread_entry', 'execute_native_thread_routine',
                    'main', 'exit', '__libc_start_main',
                    '_ZZN3rex6system7XThread6CreateEvENKUlvE_clEv',
                    '_ZN3rex6thread14PosixConditionINS0_6ThreadEE18ThreadStartRoutineEPv'}


def symbols(elf):
    # Use readelf -sW and keep only defined FUNC symbols: `nm` prints `W` for weak TLS/data
    # symbols (e.g. spdlog TLS at offset 0x9b30), which would otherwise shadow .text functions!
    out = subprocess.run([DEVKITA64 + 'aarch64-none-elf-readelf' + EXE, '-sW', elf],
                         capture_output=True, text=True, check=True).stdout
    entries = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 8 and parts[3] == 'FUNC' and parts[6] != 'UND':
            try:
                addr = int(parts[1], 16)
            except ValueError:
                continue
            entries.append((addr, parts[7]))
    entries.sort(key=lambda item: item[0])
    return [a for a, _ in entries], [n for _, n in entries]


def weigh(log, elf, weight):
    addrs, names = symbols(elf)
    samples = 0
    for line in open(log, encoding='utf-8', errors='replace'):
        m = re.match(r'\s+(\d+) samples, ', line)
        if m:
            samples = int(m.group(1))
            continue
        m = re.match(r'\s+([\d.]+)%\s+(pc|lr|stack|wait) (.*)$', line)
        if not m or m.group(2) == 'wait':
            continue
        if m.group(2) == 'pc' and re.search(r' x\d+\s*$', line):
            share = float(re.search(r' x(\d+)\s*$', line).group(1))
        else:
            share = float(m.group(1)) * samples / 100.0
        frames = []
        for a in re.findall(r'image\+0x([0-9a-f]+)', m.group(3)):
            i = bisect.bisect_right(addrs, int(a, 16)) - 1
            frames.append(names[i] if i >= 0 else '??')
        # A stack whose innermost frame is a kernel wait/poll is a sleeping thread: not hot code.
        if m.group(2) == 'stack' and frames and WAITING.search(frames[0]):
            continue
        if m.group(2) == 'pc' and frames and WAITING.search(frames[0]):
            continue
        mult = 8.0 if m.group(2) == 'pc' else (3.0 if m.group(2) == 'lr' else 1.0)
        for idx, name in enumerate(frames):
            if name in COLD_BOILERPLATE or WAITING.search(name):
                continue
            # Prefer leaf/near-leaf frames on stack traces over thread-entry roots.
            decay = 1.0 if m.group(2) != 'stack' else (1.0 / (1.0 + 0.5 * idx))
            weight[name] += share * mult * decay


CLONE_SUFFIX = re.compile(r'(?:\.(?:constprop|isra|part|lto_priv)\.\d+|\.cold)+$')


def base_symbol(name):
    return CLONE_SUFFIX.sub('', name)


def section_patterns(sym):
    return (
        f'.text.hot.{sym} .text.hot.{sym}.* '
        f'.text.{sym} .text.{sym}.constprop.* .text.{sym}.isra.* '
        f'.text.{sym}.part.* .text.{sym}.lto_priv.*'
    )


# Where the ran-by-PGO part of the file starts, and the marker that ends the range (fh1_code_blocks.cpp).
PGO_PART = '  /* The rest of what runs, by its PGO counts (--add-pgo) */'
END_MARKER = '  *(.text.fh1_hot_text_end)'
GUEST = re.compile(r'(?:__imp__)?(sub_[0-9A-F]{8})$')


def add_pgo(path, pgo_dir, elf, min_arcs):
    """Rewrites the part of `path` after the sampled functions; the sampled ones stay as they are."""
    arcs = collections.Counter()
    for gcda in glob.glob(os.path.join(pgo_dir, '*.gcda')):
        for ident, counts in pgo_activity.read_gcda(gcda):
            arcs[ident] += sum(counts)
    count = collections.Counter()
    # Only public names have a profile_id that is a function of the name: a static host function is not found.
    for name in sorted({base_symbol(n) for n in symbols(elf)[1]} - COLD_BOILERPLATE):
        ran = arcs[pgo_activity.profile_id(name)]
        guest = GUEST.match(name)
        count[guest.group(1) if guest else name] += ran
    lines = []
    for line in open(path, encoding='utf-8').read().splitlines():
        if line in (PGO_PART, END_MARKER, '}'):
            break
        lines.append(line)
    listed = set(re.findall(r'\*\(\.text\.hot\.(?:__imp__)?(\S+) ', '\n'.join(lines)))
    new = [n for n, c in sorted(count.items(), key=lambda kv: (-kv[1], kv[0])) if c >= min_arcs and n not in listed]
    lines.append(PGO_PART)
    for n in new:
        if GUEST.match(n):  # eight digits: the wildcard only adds the clones
            lines.append(f'  *(.text.hot.__imp__{n}* .text.__imp__{n}* .text.hot.{n}* .text.{n}*)')
        else:
            lines.append(f'  *({section_patterns(n)})')
    lines += [END_MARKER, '}']
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print(f'{path}: {len(listed)} sampled functions, {len(new)} more by their counts '
          f'({sum(1 for n in new if GUEST.match(n))} recompiled game functions)')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--profile', nargs=2, action='append', metavar=('LOG', 'ELF'))
    ap.add_argument('--add-pgo', nargs=2, metavar=('PGO_DIR', 'ELF'))
    ap.add_argument('--min-arcs', type=int, default=300, help='counts of the whole PGO session (~10,000 frames)')
    ap.add_argument('--count', type=int, default=1500)
    ap.add_argument('--out', default=os.path.join(ROOT, 'app', 'hot_functions.ld'))
    a = ap.parse_args()
    if a.add_pgo:
        return add_pgo(a.out, *a.add_pgo, a.min_arcs)
    if not a.profile:
        ap.error('--profile or --add-pgo')
    raw_weight = collections.Counter()
    for log, elf in a.profile:
        weigh(log, elf, raw_weight)
    weight = collections.Counter()
    for name, w in raw_weight.items():
        if name.endswith('.cold'):
            continue
        base = base_symbol(name)
        if base.startswith('__imp__sub_8'):
            base = base[len('__imp__'):]
        weight[base] += w
    libc = [n for n in LIBC_OBJECTS if weight.pop(n, 0) or True]
    # Functions without their own section or that must not move: the start-up code is placed first explicitly.
    for skip in COLD_BOILERPLATE:
        weight.pop(skip, None)
    hot = [n for n, _ in weight.most_common(a.count)]
    lines = ['/*',
             f' * Hot functions grouped at the start of .text ({len(hot)} of them, hottest first), from console stack',
             ' * sampling. Generated by tools/hot_order.py from ' + ', '.join(os.path.basename(p[0]) for p in a.profile) + '.',
             ' * Matches both .text.hot.<sym> (PGO) and .text.<sym> plus IPA/LTO clones (.constprop/.isra/.part/.lto_priv).',
             ' * The start-up code must stay first (nfsmw-nx: memcpy at address 0 made the NRO unbootable).',
             ' */',
             '.text : {',
             '  KEEP (*(.crt0))',
             '  KEEP (*(.text.__libnx_exception_entry))',
             '  /* newlib assembly routines without their own section: by archive member */']
    lines += [f'  *libc.a:libc_a-{n}.o(.text .text.*)' for n in libc]
    # FH1-nx: a recompiled function's code is __imp__sub_X (sub_X is its weak alias), in .text[.hot].__imp__sub_X.
    for n in hot:
        if n.startswith('sub_8'):
            lines.append(f'  *({section_patterns("__imp__" + n)})')
        lines.append(f'  *({section_patterns(n)})')
    lines += [END_MARKER, '}']
    with open(a.out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    guest = sum(1 for n in hot if 'sub_8' in n)
    print(f'{a.out}: {len(hot)} functions ({guest} recompiled game functions); hottest: {hot[:8]}')


if __name__ == '__main__':
    main()
