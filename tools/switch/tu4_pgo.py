#!/usr/bin/env python3
"""A PGO profile for the Title Update 4 build, made from the base game's (no instrumented drive of TU4).

    python3 tools/switch/tu4_pgo.py [--tree generated-v4] [--out pgo-v4]
    python3 tools/switch/tu4_pgo.py --check OBJECT ...    compile single TU4 files and count what GCC takes (see below)
    python3 tools/switch/tu4_pgo.py --self-test

then tools/switch/build_title_v4.sh, which uses pgo-v4/ when it exists. Run this again after every change of pgo/, of the
generated trees or of the function map. --tree is where the TU4 tree is now; --tree-path is where the build will read it
(default generated-v4), because GCC's names contain that path.

Method (GCC 16.1, coverage.cc). With -fprofile-use GCC finds a function's counters by two numbers of its record:
  ident         an extern "C" or C++ global function: crc32 (polynomial 04c11db7, high bit first, start 0, the final NUL
                included) of the assembler name, & 0x7fffffff, 1 for 0. A file-private one: the same crc run over the source
                file's path, the assembler name and the object's path in the build folder (without .obj).
  cfg_checksum  the shape of the function's control flow. Another shape: the record is dropped (-Wcoverage-mismatch).
The third, lineno_checksum, only warns when it differs, and the header's stamp and checksum are read and not compared. So a base
record under another ident serves the same function of the other program, and a function that is not the same drops out:
  guest code   every function defined in a TU4 file gets the record of its base function (tools/switch/tu4_map.py, exact and
               changed pairs), under its TU4 name, in the file named as the TU4 build looks for it. File-private inline copies
               (inl_sub_X) likewise. Records of header functions come from the base file that shares most functions.
  host code    the same sources and SDK: the base file under the TU4 object's name. A record does not say whether its
               function is file-private, so it is written under each ident it can have in the TU4 build: its own, the one
               with the TU4 object's path, and the TU4 address' when it is a guest function's replacement. GCC ignores the
               ones it does not look for.
  speech, xmedia  nothing: app/CMakeLists.txt compiles the two facades without PGO, and pgo/ has no records of them.
A guest function whose native replacement did the base's work (it ran RARE times as much) loses its record: the counts are
the rare calls the replacement passed on, and a TU4 build without that replacement would take the function for a cold one.
The counters and the object summary (runs, sum_max) are the base's, so GCC's hot and cold limits stay the base build's.

--check takes pinyon_shift_recomp.N.cpp or the end of a host object's name, compiles it as TU4 with the profile (the compile
command of the base's PGO build with TU4's names, sources and define) into out/tmp/tu4_pgo/check, and counts the functions
with a used, a mismatched and no record, and their executions. --base does the same for the base with its own profile.
"""
import argparse
import collections
import glob
import os
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path[:0] = [os.path.join(ROOT, 'tools'), os.path.dirname(os.path.abspath(__file__))]
from pgo_summary import TAG_ARCS, TAG_SUMMARY, records  # noqa: E402

TAG_FUNCTION = 0x01000000
END = bytes(4)             # GCC stops reading at this word: it must stay behind the last function
RARE = 100
REPORT = 'tu4_pgo.txt'      # in the output folder: the numbers, and the mark that this tool wrote the folder
GUEST_OBJECT = 'CMakeFiles/fh1nx_recomp.dir'
PUBLIC = re.compile(r'^DEFINE_REX_FUNC\((\w+)\)', re.M)
PRIVATE = re.compile(r'^static [^\n(]*?(\w+)\(PPCContext& __restrict ctx, uint8_t\* base\) \{', re.M)
ADDRESS = re.compile(r'sub_([0-9A-F]{8})')

TABLE = []
for _i in range(256):
    _c = _i << 24
    for _ in range(8):
        _c = (_c << 1 ^ (0x04C11DB7 if _c & 0x80000000 else 0)) & 0xFFFFFFFF
    TABLE.append(_c)
BY_LOW = {t & 255: i for i, t in enumerate(TABLE)}


def crc(text, c=0):
    for b in text.encode() + b'\0':
        c = (c << 8 & 0xFFFFFFFF) ^ TABLE[c >> 24 ^ b]
    return c


def uncrc(text, c):
    """The state before crc(text, state) gave c."""
    for b in reversed(text.encode() + b'\0'):
        i = BY_LOW[c & 255]
        c = (c ^ TABLE[i]) >> 8 | (i ^ b) << 24
    return c


def public(name):
    return crc(name) & 0x7FFFFFFF or 1


def private(name, source, aux):
    """A file-private guest function's (void name(PPCContext&, uint8_t*), C++ linkage)."""
    return crc(aux, crc('_ZL%d%sR10PPCContextPh' % (len(name), name), crc(source))) & 0x7FFFFFFF or 1


def moved(ident, aux, new_aux):
    """The two idents a file-private function can have in another object: the stored one lost its top bit."""
    return [crc(new_aux, uncrc(aux, ident | top)) & 0x7FFFFFFF or 1 for top in (0, 0x80000000)]


class Profile:
    """One .gcda: 'head' (header and summary) and each function's ident, record without it, and executions."""

    def __init__(self, path):
        data = open(path, 'rb').read()
        at, end = [], 16      # each function's data, end of its records and executions
        for tag, start, length in records(data):
            if tag == TAG_FUNCTION:
                at.append([start, start + length, 0])
            elif tag == TAG_ARCS and at:
                at[-1][1] = start + length
                at[-1][2] += sum(struct.unpack_from('<%dQ' % (length // 8), data, start))
            elif tag != TAG_SUMMARY:
                sys.exit('tu4_pgo: %s: record %08X is not expected (value profiling?)' % (path, tag))
            end = start + length
        if data[end:] != END:
            sys.exit('tu4_pgo: %s does not end as a .gcda file' % path)
        self.head = data[:at[0][0] - 8 if at else end]
        self.functions = [(struct.unpack_from('<I', data, s)[0], data[s + 4:e], runs) for s, e, runs in at]


def write(path, head, functions):
    """functions: {ident: record}."""
    with open(path, 'wb') as f:
        f.write(head)
        for ident, rest in functions.items():
            f.write(struct.pack('<IiI', TAG_FUNCTION, 12, ident) + rest)
        f.write(END)


def tree_names(tree):
    """{file: (global functions' names, file-private ones')} of a generated tree's default module."""
    out = {}
    for path in sorted(glob.glob(os.path.join(tree, 'default', '*.cpp'))):
        text = open(path, encoding='utf-8', errors='replace').read()
        out[os.path.basename(path)] = (['__imp__' + n for n in PUBLIC.findall(text)], PRIVATE.findall(text))
    return out


def renamed(name, table):
    """The name with its guest address translated, None when the address has no counterpart."""
    m = ADDRESS.search(name)
    if not m:
        return name
    to = table.get(int(m[1], 16))
    return None if to is None else name[:m.start(1)] + '%08X' % to + name[m.end(1):]


def objects(build):
    """The objects of a configured build folder, without .obj."""
    text = open(os.path.join(build, 'build.ninja'), encoding='utf-8').read()
    return set(re.findall(r'^build (\S+)\.obj: ', text, re.M))


def convert(a):
    from tu4_map import map_function, the_map
    base_of, to_tu4 = {}, {}
    for module in the_map().values():
        for b in module['kinds']:
            pair = map_function(b)
            if pair:
                to_tu4[b] = pair[0]
                base_of[pair[0]] = b
    if os.path.realpath(a.out) == os.path.realpath(a.profile):
        sys.exit('tu4_pgo: --out is the base profile')
    old = glob.glob(os.path.join(a.out, '*.gcda'))
    if old and not os.path.isfile(os.path.join(a.out, REPORT)):
        sys.exit('tu4_pgo: %s has .gcda files this tool did not write' % a.out)
    profiles = {os.path.basename(p)[:-5].replace('#', '/'): Profile(p) for p in glob.glob(os.path.join(a.profile, '*.gcda'))}
    if not profiles:
        sys.exit('tu4_pgo: no .gcda in ' + a.profile)
    guest_in = GUEST_OBJECT + os.path.abspath(a.base_tree) + '/default/'
    guest_out = GUEST_OBJECT + os.path.abspath(a.tree_path) + '/default/'
    guest = {n[len(guest_in):]: p for n, p in profiles.items() if n.startswith(guest_in)}
    host = {n: p for n, p in profiles.items() if not n.startswith(GUEST_OBJECT)}
    if len(guest) + len(host) != len(profiles) or not guest:
        sys.exit('tu4_pgo: the profile was made with another generated tree than ' + a.base_tree)
    files, count, runs = {}, collections.Counter(), collections.Counter()

    # Host code.
    replacements = {public(f % b): f % t for b, t in to_tu4.items() for f in ('sub_%08X', '__imp__sub_%08X')}
    hooks = {public('sub_%08X' % b): b for b in to_tu4}
    replaced = collections.Counter()     # base guest function: executions of its replacement
    for name, p in host.items():
        new = name.replace('CMakeFiles/fh1nx.dir/', 'CMakeFiles/fh1nx_v4.dir/')
        for ident, _, ran in p.functions:
            runs['host'] += ran
            if ident in hooks:
                replaced[hooks[ident]] += ran
        out = {ident: rest for ident, rest, _ in p.functions}
        for ident, rest, _ in p.functions:
            for other in (moved(ident, name, new) if new != name else []) + (
                    [public(replacements[ident])] if ident in replacements else []):
                out.setdefault(other, rest)
        files[new] = p.head, out
        count['host files'] += 1

    # Guest code. 'where': the base's functions, by ident for the global ones (each is defined once).
    base_names, tu4_names = tree_names(a.base_tree), tree_names(a.tree)
    if not tu4_names:
        sys.exit('tu4_pgo: no generated files in ' + a.tree)
    where = {f[0]: (n, f) for n, p in guest.items() for f in p.functions}
    known, copies = {}, collections.defaultdict(dict)
    for n, (globals_, privates) in base_names.items():
        known.update((public(x), x) for x in globals_)
        have = {f[0]: f for f in guest[n].functions} if n in guest else {}
        for x in privates:
            i = private(x, os.path.abspath(a.base_tree) + '/default/' + n, guest_in + n)
            if i in have:
                copies[x][n] = have[i]
                known[i] = x
    used = set()
    for n, (globals_, privates) in tu4_names.items():
        out, partners = {}, collections.Counter()
        for x in globals_:
            base = renamed(x, base_of)
            hit = where.get(public(base)) if base else None
            m = ADDRESS.search(base or '')
            count['guest functions'] += 1
            if hit is None:
                count['without a record'] += 1
            elif m and hit[1][2] * RARE < replaced[int(m[1], 16)]:
                count['replaced by native code in the base'] += 1
                runs['replaced by native code in the base'] += hit[1][2]
                used.add(hit[1][0])
            else:
                partners[hit[0]] += 1
                out[public(x)] = hit[1][1]
                used.add(hit[1][0])
                runs['guest kept'] += hit[1][2]
                count['records'] += 1
        if not partners:
            continue
        partner = partners.most_common(1)[0][0]
        for x in privates:
            c = copies.get(renamed(x, base_of) or '', {})
            if c:
                f = c.get(partner) or max(c.values(), key=lambda f: f[2])
                out.setdefault(private(x, os.path.abspath(a.tree_path) + '/default/' + n, guest_out + n), f[1])
                count['private records'] += 1
        for ident, rest, _ in guest[partner].functions:
            if ident not in known:
                for other in [ident] + moved(ident, guest_in + partner, guest_out + n):
                    out.setdefault(other, rest)
        files[guest_out + n] = guest[partner].head, out
        count['guest files'] += 1
    gone = collections.Counter()
    for n, p in guest.items():
        for ident, _, r in p.functions:
            x = known.get(ident)
            runs['guest'] += r
            if x is None or not x.startswith('__imp__'):
                runs['guest, header and private functions'] += r
            elif ident not in used:
                gone[x] += r
    runs['guest lost'] = sum(gone.values())

    os.makedirs(a.out, exist_ok=True)
    for path in old:
        os.remove(path)
    for name, (head, functions) in files.items():
        write(os.path.join(a.out, name.replace('/', '#') + '.gcda'), head, functions)
    lines = ['%s from %s, tree %s' % (a.out, a.profile, a.tree)]
    lines += ['%-45s %d' % kv for kv in count.items()]
    lines += ['executions: %-40s %14d' % kv + ('' if kv[0] == 'host' else '  %.2f %%' % (100 * kv[1] / runs['guest']))
              for kv in runs.items()]
    lines += ['no TU4 function gets: %s (%d executions)' % kv for kv in gone.most_common(40) if kv[1]]
    with open(os.path.join(a.out, REPORT), 'w') as f:
        f.write('\n'.join(lines) + '\n')
    print('\n'.join(lines))


def check(a):
    """The base PGO build's command for each object, turned into the TU4 build's. Three compilers at a time."""
    with ThreadPoolExecutor(3) as pool:
        done = list(pool.map(lambda want: check_one(a, want), a.check))
    total = sum(done, collections.Counter())
    print('all: ' + shares(total))
    return int(any(c['no file'] for c in done))


def shares(c):
    runs = c['used runs'] + c['shape runs']
    return '%d functions: %d use their record, %d have none, %d have another control flow; of the executions in the ' \
           'records found %.2f %% used' % (c['functions'], c['functions'] - c['none'] - c['shape'], c['none'], c['shape'],
                                       100 * c['used runs'] / max(runs, 1))


def check_one(a, want):
    base_root, tu4_root = os.path.abspath(a.base_tree), os.path.abspath(a.tree_path)
    work = os.path.join(ROOT, 'out', 'tmp', 'tu4_pgo', 'check')
    build = os.path.abspath(a.base_build)
    names = objects(build)
    # A guest file's command is any base guest file's: the two trees are not split into the same files.
    guest = GUEST_OBJECT in want or want.startswith('pinyon_shift_recomp.')
    name = GUEST_OBJECT + tu4_root + '/default/' + os.path.basename(want)
    if guest:
        like = GUEST_OBJECT + base_root + '/default/pinyon_shift_recomp.0.cpp'
    else:
        found = [n for n in names if n.endswith(want) and '.dir/' in n]
        if len(found) != 1:
            sys.exit('tu4_pgo: %d objects end with %s' % (len(found), want))
        like = found[0]
        name = like if a.base else like.replace('CMakeFiles/fh1nx.dir/', 'CMakeFiles/fh1nx_v4.dir/')
    if a.base and guest:
        name = GUEST_OBJECT + base_root + '/default/' + os.path.basename(want)
    r = subprocess.run(['ninja', '-C', build, '-t', 'commands', '-s', like + '.obj'], capture_output=True, text=True)
    command = r.stdout.strip().split('\n')[-1]
    if '-fprofile-use' not in command:
        sys.exit('tu4_pgo: %s is no FH1_PGO=use build' % build)
    command = command.replace(like, name)
    if guest:
        source = os.path.join(os.path.abspath(a.base_tree if a.base else a.tree), 'default', os.path.basename(want))
        command = re.sub(r' -c \S+$', ' -c ' + source, command)
    if not a.base:
        tree = os.path.abspath(a.tree)
        command = re.sub(r'-I\S*/generated/default', '-I' + tree + '/default', command)
        if guest:   # the base's precompiled header is another tree's
            command = re.sub(r'-include \S+cmake_pch.hxx', '-include %s/default/pinyon_shift_pch.h' % tree, command)
        elif name != like:
            command = command.replace(' -D', ' -DPINYON_SHIFT_TITLE_UPDATE_V4=1 -D', 1)
    folder = os.path.abspath(a.profile if a.base else a.out)
    command = re.sub(r'-fprofile-use=\S+', '-fprofile-use=' + folder, command)
    command = re.sub(r'-fprofile-prefix-path=\S+', '-fprofile-prefix-path=' + work, command)
    command = command.replace(' -Wno-missing-profile', '').replace(' -Wno-coverage-mismatch', '')
    command = command.replace(' -o ', ' -Wmissing-profile -Wcoverage-mismatch -Wno-error=coverage-mismatch'
                                      ' -fno-diagnostics-show-caret -fdump-ipa-profile -o ', 1)
    os.makedirs(os.path.join(work, os.path.dirname(name)), exist_ok=True)
    r = subprocess.run(command, shell=True, cwd=work, capture_output=True, text=True)
    if r.returncode:
        sys.exit('tu4_pgo: %s does not compile\n%s' % (want, r.stderr[-3000:]))
    path = os.path.join(folder, name.replace('/', '#') + '.gcda')
    runs = {f[0]: f[2] for f in Profile(path).functions} if os.path.isfile(path) else {}
    dump = open(glob.glob(os.path.join(work, name) + '.*i.profile')[0], encoding='utf-8', errors='replace').read()
    symbols = dict(re.findall(r'^;; Function (.*) \((\S+?), funcdef_no', dump, re.M))
    source = command.rsplit(' ', 1)[1]
    dropped = collections.Counter()
    c = collections.Counter({'functions': len(symbols), 'no file': not runs})
    for what, pattern in (('shape', r"(?:control flow of|data for) function '([^\n]*?)' does not match"),
                          ('none', r"profile for function '([^\n]*?)' not found")):
        for function in set(re.findall(pattern, r.stderr)):
            c[what] += 1
            symbol = symbols.pop(function, None)
            if what == 'shape' and symbol:
                dropped[symbol] = executions(symbol, source, name, runs)
    c['shape runs'] = sum(dropped.values())
    c['used runs'] = sum(executions(x, source, name, runs) for x in symbols.values())
    print('%s%s\n  %s%s' % (name, '' if runs else '  NO PROFILE FILE', shares(c), ''.join(
        '\n    dropped: %s (%d executions)' % x for x in dropped.most_common(3) if x[1])))
    return c


def executions(symbol, source, aux, runs):
    """Of a global or a file-private function's record."""
    return runs.get(public(symbol)) or runs.get(crc(aux, crc(symbol, crc(source))) & 0x7FFFFFFF, 0)


def self_test():
    assert crc('') == 0 and public('__imp__sub_82438EA8') == crc('__imp__sub_82438EA8') & 0x7FFFFFFF
    # GCC's: zlib's crc with every byte and the result bit-reversed, start 0 and no final inversion.
    import zlib
    turn = lambda v, n: int(format(v, '0%db' % n)[::-1], 2)   # noqa: E731
    text = b'__imp__sub_823E0040\0'
    other = zlib.crc32(bytes(turn(b, 8) for b in text), 0xFFFFFFFF) ^ 0xFFFFFFFF
    assert crc('__imp__sub_823E0040') == turn(other, 32)
    assert uncrc('CMakeFiles/a.dir/x.cpp', crc('CMakeFiles/a.dir/x.cpp', 0x12345678)) == 0x12345678
    old, new = private('inl_sub_82000000', '/s.cpp', 'a.dir/s.cpp'), private('inl_sub_82000000', '/s.cpp', 'a_v4.dir/s.cpp')
    assert new in moved(old, 'a.dir/s.cpp', 'a_v4.dir/s.cpp')
    table = {0x82000000: 0x83000010}
    assert renamed('__imp__ref_sub_82000000', table) == '__imp__ref_sub_83000010'
    assert renamed('__imp____savegprlr_26', table) == '__imp____savegprlr_26' and renamed('sub_82000004', table) is None
    assert PUBLIC.findall('\nDEFINE_REX_FUNC(sub_82000000) {\n') == ['sub_82000000']
    assert PRIVATE.findall('static inline void inl_sub_82000000(PPCContext& __restrict ctx, uint8_t* base) {') == [
        'inl_sub_82000000']
    # A file with a zero (negative length) and a counted function comes back byte for byte.
    import tempfile
    head = b'adcg' + struct.pack('<III', 0x42363120, 7, 9) + struct.pack('<IiII', TAG_SUMMARY, 8, 1, 77)
    body = struct.pack('<IiIII', TAG_FUNCTION, 12, 5, 6, 7) + struct.pack('<Ii', TAG_ARCS, -16)
    body += struct.pack('<IiIII', TAG_FUNCTION, 12, 8, 6, 7) + struct.pack('<IiQQ', TAG_ARCS, 16, 3, 1 << 33)
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, 'x.gcda')
        open(path, 'wb').write(head + body + END)
        p = Profile(path)
        assert [(f[0], f[2]) for f in p.functions] == [(5, 0), (8, 3 + (1 << 33))]
        write(path, p.head, {f[0]: f[1] for f in p.functions})
        assert open(path, 'rb').read() == head + body + END
        assert not p.functions[-1][1].endswith(END)
    print('self-test ok')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    at = lambda *x: os.path.join(ROOT, *x)   # noqa: E731
    p.add_argument('--tree', default=at('generated-v4'), help="TU4's generated tree, after the passes")
    p.add_argument('--tree-path', default=at('generated-v4'), help='where the TU4 build reads that tree')
    p.add_argument('--base-tree', default=at('generated'), help='the tree the profile was made with')
    p.add_argument('--profile', default=at('pgo'), help="the base's .gcda files")
    p.add_argument('--out', default=at('pgo-v4'))
    p.add_argument('--check', nargs='+', metavar='OBJECT', help='pinyon_shift_recomp.N.cpp or the end of a host object')
    p.add_argument('--base', action='store_true', help='with --check: the base file with the base profile, to compare')
    p.add_argument('--base-build', default=at('out', 'nx-wave3'), help='with --check: a configured FH1_PGO=use build')
    p.add_argument('--self-test', action='store_true')
    a = p.parse_args()
    return self_test() if a.self_test else check(a) if a.check else convert(a)


if __name__ == '__main__':
    sys.exit(main())
