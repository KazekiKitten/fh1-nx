#!/usr/bin/env python3
"""Map from the base disc's guest code (0.0.0.10) to Title Update 4's, function by function and instruction by
instruction, and the base game's tuning lists translated with it.

    python3 tools/switch/tu4_map.py map            out/tu4_map/functions.tsv (and a cache for the other commands)
    python3 tools/switch/tu4_map.py lists          the *_v4 tuning lists (LISTS below)
    python3 tools/switch/tu4_map.py natives        out/tu4_map/natives.tsv: app/CMakeLists.txt's route_host_overrides lists
    python3 tools/switch/tu4_map.py check          every known pair of the sources against the map, shares by hotness
    python3 tools/switch/tu4_map.py compare        out/tu4_map/disagreements.tsv: against pinyon-shift's mapper
    python3 tools/switch/tu4_map.py show ADDRESS   one function's pair and why it has its kind
    python3 tools/switch/tu4_map.py --self-test

    from tu4_map import map_function, map_instruction      (tools/switch on sys.path; both read the cache)

Input: the loaded images out/images*/ (code, .pdata, constants) and the function starts of generated*/<module>. The
generated C++ is read for nothing else: the base tree has been rewritten by the post-codegen steps.

Method
  1. Every function is reduced to its instruction words with the relocated fields masked: b / bl / bc targets outside the
     function, and `lis` with the D-form immediates that complete it, when hi + lo lies in the image. Which `lis` a D-form
     instruction completes is followed through the control flow (calls and joins forget), not guessed from the distance.
     Any other immediate stays: a struct offset that moved makes another function.
  2. Functions whose masked words occur once in each image are paired, imports and register save helpers by name. The rest is
     decided by evidence only: calls and function pointers at the same place of paired functions, equal vtables, own
     callees and data that rule out all candidates but one, or a stretch between two paired neighbours that is the same function
     for function. Tiny functions paired by their words alone give way when all their callers say something else.
  3. Leftovers called from the same place, or alone between the same two neighbours, and similar are paired as "changed". Then the pairs of pinyon-shift's mapper that are
     still open here are tried by the same rules (see pinyon()).
  4. A pair with equal words is "exact" only if each callee is the callee's own pair, each data address goes where the
     other functions that use it say it goes, and the constants read from .rdata (floats, vectors, strings, jump tables)
     are the same bytes. Otherwise it is "changed". A pair out of the link order is dropped as "ambiguous" when a function
     like it stands, unpaired, where it should (rivals()). The initial values of writable data are not compared.

Kinds: exact, changed, ambiguous (candidates with the same words, nothing decides: tu4_start is "-"), none (no counterpart
found: "-"). map_function gives None for the last two. In changed functions map_instruction follows runs of at least RUN
masked instructions that occur once in both functions. The prefetch rules also take map_hint's looser answer.
"""
import argparse
import bisect
import collections
import functools
import gc
import glob
import hashlib
import importlib.util
import json
import multiprocessing
import os
import pickle
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'out', 'tu4_map')
CACHE = os.path.join(OUT, 'map.pickle')
MODULES = {'default': '', 'speech': '.SpeechFacade_default', 'xmedia': '.XMediaFacade_default'}
RUN = 8             # instructions: the shortest run that carries an address in a changed function
TINY = 12           # words: below this a function's words alone are weak evidence
SIMILAR = 0.5       # share of a changed pair's instructions that must line up

# ---------------------------------------------------------------- one function's words

ARITH = {266, 10, 138, 202, 234, 40, 8, 136, 200, 232, 235, 75, 11, 233, 73, 9, 491, 459, 489, 457, 104}   # OE bit masked
TO_RD = {23, 87, 279, 343, 21, 341, 339, 19, 371, 83, 20, 84, 534, 790, 532}
TO_RA = {28, 60, 444, 412, 316, 476, 124, 284, 24, 536, 792, 824, 27, 539, 794, 826, 827, 26, 58, 922, 954, 986,
         183, 247, 439, 181, 695, 759, 567, 631}
TO_NONE = {0, 32, 4, 68, 151, 215, 407, 149, 663, 727, 983, 231, 487, 199, 135, 167, 103, 359, 7, 39, 71, 519, 551, 647, 679,
           775, 807, 903, 935, 535, 599, 467, 144, 146, 178, 278, 246, 54, 86, 470, 982, 1014, 598, 854, 150, 214, 662, 918, 660, 6, 38}
LOADS = {32: 4, 34: 1, 40: 2, 42: 2, 48: 4, 50: 8, 58: 8}      # D-form loads without update: bytes read
VLOADS = {103, 359, 519, 551, 775, 807}                         # lvx, lvxl, lvlx, lvrx, lvlxl, lvrxl
DFORM = frozenset([14] + list(range(32, 46)) + list(range(46, 56)) + [58, 62])
UPDATE = frozenset([33, 35, 37, 39, 41, 43, 45, 49, 51, 53, 55])


def simm(w):
    v = w & 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def branch(w, pc):
    """The target of a direct branch, or None."""
    op = w >> 26
    if op == 18:
        d = w & 0x03FFFFFC
        return (d - 0x04000000 if d & 0x02000000 else d) + (0 if w & 2 else pc)
    if op == 16:
        d = w & 0xFFFC
        return (d - 0x10000 if d & 0x8000 else d) + (0 if w & 2 else pc)
    return None


def kills(w, op):
    """The general registers an instruction writes (too many rather than too few)."""
    d, a = w >> 21 & 31, w >> 16 & 31
    if op == 31:
        xo = w >> 1 & 0x3FF
        if xo in TO_NONE:
            return ()
        if xo in TO_RD or xo & 0x1FF in ARITH:
            return (d,)
        if xo in TO_RA:
            return (a,)
        return (d, a)
    if op in (7, 8, 12, 13, 14, 15, 32, 34, 40, 42):
        return (d,)
    if 20 <= op <= 30:
        return (a,)
    if op in (33, 35, 41, 43):
        return (d, a)
    if op in UPDATE:
        return (a,)
    if op == 46:
        return tuple(range(d, 32))
    if op == 58:
        return (d, a) if w & 3 == 1 else (d,)
    if op == 62:
        return (a,) if w & 3 == 1 else ()
    return ()


VOLATILE = (0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12)


def analyse(words, start, lo, hi, helpers=frozenset()):
    """(masked words, [(index, callee)], [(index, address, kind)], [(address index in refs, offset, bytes)], [table])
    of the function `words` at `start`, in an image whose addresses are lo..hi. helpers: callees that keep the volatile
    registers (the register save and restore code)."""
    n = len(words)
    end = start + 4 * n
    # A jump table behind its bctr holds addresses inside the function: kept as distances from its start (no instruction has opcode 1).
    words = list(words)
    for i in range(1, n):
        if start <= words[i] < end and not words[i] & 3 and (words[i - 1] == 0x4E800420 or words[i - 1] >> 26 == 1):
            words[i] = 1 << 26 | words[i] - start
    # A register's state: ('h', index of its lis, indexed?) or ('f', index of the instruction that made the address).
    into, calls, targets = {}, [], set()
    for i, w in enumerate(words):
        t = branch(w, start + 4 * i)
        if t is None:
            continue
        if start <= t < end and not w & 1:
            targets.add((t - start) // 4)
        elif not start <= t < end or t == start:
            calls.append((i, t))
    while True:
        refs, used, reads, tables, state, live, stable = {}, {}, set(), [], {}, True, True
        limit, jump, dead = None, None, None
        for i, w in enumerate(words):
            if i in targets or i in into:
                old = into.get(i)
                if live:
                    old = dict(state) if old is None else {r: s for r, s in old.items() if state.get(r) == s}
                    into[i] = old
                state, live = dict(old or {}), old is not None
            if not live:
                if dead is None and w >> 26 > 1:
                    dead = i
                continue
            op = w >> 26
            if op == 15:                                                    # lis, or addis: an array's high half
                d, a = w >> 21 & 31, w >> 16 & 31
                state[d] = ('h', i, a != 0)
                continue
            if op in (16, 18) or op == 19:
                t = branch(w, start + 4 * i)
                if w & 1:
                    for r in (0, 12) if t in helpers else VOLATILE:
                        state.pop(r, None)
                    continue
                if t is not None and start <= t < end:
                    k = (t - start) // 4
                    old = into.get(k)
                    new = dict(state) if old is None else {r: s for r, s in old.items() if state.get(r) == s}
                    if new != old:
                        into[k] = new
                        stable = stable and k > i
                if w == 0x4E800420:
                    jump = dict(state) if jump is None else {r: s for r, s in jump.items() if state.get(r) == s}
                if op == 18 or op == 19 and w >> 21 & 0x14 == 0x14 and w >> 1 & 0x3FF in (16, 528):
                    state, live = {}, False
                continue
            if op == 10:
                limit = w & 0xFFFF
            if not state:
                continue
            a = w >> 16 & 31
            s = state.get(a) if op in DFORM and a else None
            made = None
            if s:
                if s[0] == 'h':
                    low = simm(w & ~3 if op in (58, 62) else w)
                    v = ((words[s[1]] & 0xFFFF) << 16) + low & 0xFFFFFFFF
                    if lo <= v < hi:
                        refs[i] = (v, op)
                        used.setdefault(s[1], []).append(i)
                        if op == 14 and not s[2]:
                            made = ('f', i, False)
                        elif op in LOADS and not s[2]:
                            reads.add((i, 0, LOADS[op]))
                elif op in LOADS:
                    reads.add((s[1], simm(w & ~3 if op == 58 else w), LOADS[op]))
            elif op == 24:                                                  # ori: a number, not masked; its lis neither
                s = state.get(w >> 21 & 31)
                if s and s[0] == 'h':
                    used.setdefault(s[1], []).append(None)
            elif op == 31:
                xo, d, b = w >> 1 & 0x3FF, w >> 21 & 31, w >> 11 & 31
                if xo == 444 and d == b:                                    # mr
                    made = state.get(d)
                elif xo == 266:
                    p, q = state.get(a), state.get(b)
                    one = p if q is None else q if p is None else None
                    if one and one[0] == 'h':
                        made = ('h', one[1], True)
                elif xo in VLOADS and (a == 0 or a not in state):
                    p = state.get(b)
                    if p and p[0] == 'f' and a == 0:
                        reads.add((p[1], 0, 16))
                elif xo in (87, 279, 23):
                    p = state.get(a) or state.get(b)
                    if p and p[0] == 'f' and limit is not None and any(x == 0x4E800420 for x in words[i:i + 12]):
                        tables.append((p[1], (limit + 1) * {87: 1, 279: 2, 23: 4}[xo]))
            elif op == 4 and w & 0x7F3 in (0xC3, 0x2C3) and a == 0:         # lvx128, lvxl128
                p = state.get(w >> 11 & 31)
                if p and p[0] == 'f':
                    reads.add((p[1], 0, 16))
            for r in kills(w, op):
                state.pop(r, None)
            if made:
                state[w >> 21 & 31 if op == 14 or op == 31 and w >> 1 & 0x3FF == 266 else a] = made
        if stable and dead is None:
            break
        if stable:                      # code that only a jump table (or nothing) leads to: what every bctr knows
            into[dead] = jump or {}
    masked = list(words)
    for i, t in calls:
        if t != start:
            masked[i] = words[i] & (0xFC000003 if words[i] >> 26 == 18 else 0xFFFF0003)
    good = {}
    for j, ks in used.items():
        if None not in ks:
            masked[j] = words[j] & 0xFFFF0000
            for k in ks:
                masked[k] = words[k] & (0xFFFF0003 if words[k] >> 26 in (58, 62) else 0xFFFF0000)
                good[k] = refs[k]
    return (masked, calls, sorted((k, v, op) for k, (v, op) in good.items()),
            sorted(x for x in reads if x[0] in good), sorted(set(t for t in tables if t[0] in good)))


# ---------------------------------------------------------------- one image

class Image:
    def __init__(self, data, starts):
        """starts: {address: name}"""
        self.data = data
        pe = struct.unpack_from('<I', data, 0x3C)[0]
        if data[:2] != b'MZ' or data[pe:pe + 4] != b'PE\0\0':
            sys.exit('tu4_map: the image dump is not a PE image')
        self.base = struct.unpack_from('<I', data, pe + 24 + 28)[0]
        self.end = self.base + len(data)
        count, opt = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
        self.sections = {}
        for i in range(count):
            name, size, va = struct.unpack_from('<8sII', data, pe + 24 + opt + 40 * i)
            self.sections.setdefault(name.rstrip(b'\0').decode('latin-1'), (self.base + va, self.base + va + size))
        self.words = struct.unpack('>%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
        self.names = starts
        self.starts = sorted(starts)
        self.at = {a: i for i, a in enumerate(self.starts)}
        a, b = self.sections['.pdata']
        table = {}
        for begin, info in struct.iter_unpack('>II', data[a - self.base:a - self.base + (b - a) // 8 * 8]):
            table[begin] = info >> 8 & 0x3FFFFF
        self.size = {}
        for i, a in enumerate(self.starts):
            following = self.starts[i + 1] if i + 1 < len(self.starts) else a + 4
            self.size[a] = table.get(a) or self.extent(a, following)
        self.info = {}
        self.helpers = frozenset(a for a, n in starts.items() if n.startswith(('__save', '__rest')))

    def extent(self, start, following):
        """The words of a function without unwind record: up to the first end no branch jumps over, at most to `following`."""
        far = start
        for pc in range(start, following, 4):
            w = self.words[(pc - self.base) // 4]
            t = branch(w, pc)
            if t is not None and not w & 1 and start <= t < following:
                far = max(far, t)
            if pc >= far and (w == 0x4E800020 or w >> 26 == 18 and not w & 1):
                return (pc - start) // 4 + 1
        while following > start + 4 and self.words[(following - self.base) // 4 - 1] in (0, 0x60000000):
            following -= 4
        return (following - start) // 4

    def code(self, a):
        i = (a - self.base) // 4
        return self.words[i:i + self.size[a]]

    def word(self, a):
        return self.words[(a - self.base) // 4]

    def bytes(self, a, n):
        return self.data[a - self.base:a - self.base + n]

    def constant(self, a):
        return self.sections['.rdata'][0] <= a < self.sections['.rdata'][1]

    def containing(self, pc):
        i = bisect.bisect_right(self.starts, pc) - 1
        if i >= 0 and pc < self.starts[i] + 4 * self.size[self.starts[i]]:
            return self.starts[i]
        return None


_image = None


def _work(chunk):
    out = []
    for a in chunk:
        m, calls, refs, reads, tables = analyse(_image.code(a), a, _image.base, _image.end, _image.helpers)
        m = struct.pack('>%dI' % len(m), *m)
        out.append((a, (hashlib.blake2b(m, digest_size=16).digest(), m, calls, refs, reads, tables)))
    return out


def fill(image):
    global _image
    _image = image
    chunks = [image.starts[i:i + 500] for i in range(0, len(image.starts), 500)]
    with multiprocessing.get_context('fork').Pool(min(8, os.cpu_count() or 1)) as pool:
        for part in pool.imap_unordered(_work, chunks):
            image.info.update(part)


KEY, MASKED, CALLS, REFS, READS, TABLES = range(6)


# ---------------------------------------------------------------- the pairing

def loose(masked):
    """Masked words as a tuple, with the displacements of the branches inside masked too: for lining up changed functions."""
    w = struct.unpack('>%dI' % (len(masked) // 4), masked)
    return tuple(x & 0xFC000003 if x >> 26 == 18 else x & 0xFFFF0003 if x >> 26 == 16 else x for x in w)


def shape(w):
    """Without any D-form immediate: how alike two functions are."""
    return tuple(x & 0xFFFF0000 if x >> 26 in DFORM or x >> 26 in (7, 10, 11, 15) else x for x in w)


def runs(a, b, n):
    """{index in a: index in b} of the instructions that a run of n words, found once in a and once in b, covers."""
    def once(w):
        seen = {}
        for i in range(len(w) - n + 1):
            g = w[i:i + n]
            seen[g] = -1 if g in seen else i
        return seen
    there, out, clash = once(b), {}, set()
    for g, i in once(a).items():
        j = there.get(g, -1)
        if i < 0 or j < 0:
            continue
        for k in range(n):
            if out.setdefault(i + k, j + k) != j + k:
                clash.add(i + k)
    back = collections.Counter(j for i, j in out.items() if i not in clash)
    return {i: j for i, j in out.items() if i not in clash and back[j] == 1}


def similar(a, b):
    """The share of the longer function that lines up, by runs of 4 (3 in tiny functions) without immediates."""
    a, b = shape(a), shape(b)
    n = min(4, len(a), len(b))
    if len(a) == len(b):
        same = sum(x == y for x, y in zip(a, b)) / len(a)
        if same > SIMILAR:
            return same
    return len(runs(a, b, n)) / max(len(a), len(b)) if n >= 3 else 0.0


def in_order(values):
    """The indices of a longest increasing subsequence."""
    tails, ends, before = [], [], []
    for i, v in enumerate(values):
        j = bisect.bisect_left(tails, v)
        tails[j:j + 1], ends[j:j + 1] = [v], [i]
        before.append(ends[j - 1] if j else None)
    out, i = [], ends[-1] if ends else None
    while i is not None:
        out.append(i)
        i = before[i]
    return out[::-1]


class Pairing:
    def __init__(self, a, b):
        self.a, self.b = a, b
        self.to, self.back, self.how = {}, {}, {}
        self.lines, self.new = {}, []
        self.code, self.data = collections.defaultdict(collections.Counter), collections.defaultdict(collections.Counter)
        self.vtables, self.never, self.like = set(), set(), {}
        self.group_a, self.group_b = collections.defaultdict(list), collections.defaultdict(list)
        for image, group in ((a, self.group_a), (b, self.group_b)):
            for s in image.starts:
                group[image.info[s][KEY]].append(s)

    def same(self, x, y):
        return self.a.info[x][KEY] == self.b.info[y][KEY]

    def pair(self, x, y, how):
        if x in self.to or y in self.back:
            return False
        self.to[x], self.back[y], self.how[x] = y, x, how
        self.new.append(x)
        return True

    def drop(self, x):
        self.count(x, -1)
        del self.back[self.to.pop(x)]
        del self.how[x]

    def aligned(self, x):
        """{word index in base: word index in TU4} for the pair of x."""
        y = self.to[x]
        if self.same(x, y):
            return None
        if x not in self.lines:
            self.lines[x] = runs(self.loose(self.a, x), self.loose(self.b, y), RUN)
        return self.lines[x]

    def places(self, x):
        """(base target, TU4 target) of the calls and addresses at the same places of a pair."""
        p, q, line = self.a.info[x], self.b.info[self.to[x]], self.aligned(x)
        for part in (CALLS, REFS):
            there = {r[0]: r[1] for r in q[part]}
            for r in p[part]:
                k = r[0] if line is None else line.get(r[0])
                if k in there:
                    yield part, r[1], there[k]

    def count(self, x, sign):
        for part, s, t in set(self.places(x)):
            votes = self.code if s in self.a.at and t in self.b.at else (
                self.data if part == REFS and s not in self.a.at and t not in self.b.at else None)
            if votes is not None:
                votes[s][t] += sign
                if not votes[s][t]:
                    del votes[s][t]

    def votes(self):
        """What the paired functions say: {base function: Counter(TU4 function)}, {base data: Counter(TU4 data)}"""
        for x in self.new:
            self.count(x, 1)
        self.new, code, data = [], self.code, self.data
        # Vtables: tables of function pointers at paired data addresses, equally long.
        for s, c in list(data.items()):
            if len(c) != 1:
                continue
            t = next(iter(c))
            if (s, t) in self.vtables or s % 4 or t % 4 or not (self.a.constant(s) and self.b.constant(t)):
                continue
            p, q = self.table(self.a, s, data), self.table(self.b, t, ())
            if p and len(p) <= len(q) and (len(p) == len(q) or s + 4 * len(p) in data):
                self.vtables.add((s, t))
                for f, g in zip(p, q):
                    code[f][g] += 1
        return code, data

    @staticmethod
    def table(image, at, stop):
        out = []
        while at < image.sections['.rdata'][1] and image.word(at) in image.at and len(out) < 400:
            out.append(image.word(at))
            at += 4
            if at in stop:
                break
        return out

    def possible(self, x, y, data):
        """Nothing already paired contradicts x -> y (equal masked words)."""
        p, q = self.a.info[x], self.b.info[y]
        for (_, s), (_, t) in zip(p[CALLS], q[CALLS]):
            if (self.to.get(s, t) != t or self.back.get(t, s) != s) and not self.copies(s, t):
                return False
        for (_, s, _), (_, t, _) in zip(p[REFS], q[REFS]):
            if s in self.a.at or t in self.b.at:
                if self.to.get(s, t) != t or self.back.get(t, s) != s:
                    return False
            elif s in data and t not in data[s]:
                return False
        return self.constants(x, y) is None

    def constants(self, x, y):
        """The first difference in the read-only data that a pair with equal words reads, or None."""
        p, q = self.a.info[x], self.b.info[y]
        ra, rb = {r[0]: r for r in p[REFS]}, {r[0]: r for r in q[REFS]}
        a, b = self.a, self.b
        for k, off, n in p[READS]:
            s, t = ra[k][1] + off, rb[k][1] + off
            if a.constant(s) != b.constant(t):
                return 'section', s, t
            if a.constant(s) and a.bytes(s, n) != b.bytes(t, n) and not self.pointers(s, t):
                return 'constant', s, t
        sized = {k for k, _, _ in p[READS]}
        for k, n in p[TABLES]:
            sized.add(k)
            s, t = ra[k][1], rb[k][1]
            if a.constant(s) and a.bytes(s, n) != b.bytes(t, n):
                if any(u - x != v - y for u, v in zip(struct.unpack('>%dI' % (n // 4), a.bytes(s, n // 4 * 4)),
                                                      struct.unpack('>%dI' % (n // 4), b.bytes(t, n // 4 * 4)))):
                    return 'table', s, t
        for k, s, op in p[REFS]:
            t = rb[k][1]
            if op != 14 or k in sized or s in a.at:
                continue
            inside = x <= s < x + 4 * a.size[x]
            if inside or y <= t < y + 4 * b.size[y]:
                if s - x != t - y:
                    return 'label', s, t
                continue
            if a.constant(s) != b.constant(t):
                return 'section', s, t
            if not a.constant(s):
                continue
            u, v = a.bytes(s, 256), b.bytes(t, 256)
            text = u.split(b'\0')[0]
            if len(text) > 3 and all(31 < c < 127 or c in (9, 10, 13) for c in text):
                if v[:len(text) + 1] != u[:len(text) + 1]:
                    return 'string', s, t
            elif s % 4 == 0 and u[:4] != v[:4] and not self.pointers(s, t):
                return 'data', s, t
        return None

    def copies(self, s, t):
        """Two functions of the same words that call and address nothing do the same: the compiler leaves many copies."""
        p = self.a.info.get(s)
        return p and t in self.b.at and self.same(s, t) and not p[CALLS] and not p[REFS]

    def pointers(self, s, t):
        """Both words are addresses in the image (relocated), and not known to be of different functions."""
        if s % 4 or t % 4:
            return False
        s, t = self.a.word(s), self.b.word(t)
        return (self.a.base + 0x400 <= s < self.a.end and self.b.base + 0x400 <= t < self.b.end
                and (s in self.a.at) == (t in self.b.at))

    def run(self, log=lambda *_: None, others=lambda: {}):
        """others(): {base: TU4} pairs of another mapper, tried by the same rules when nothing here is left to say."""
        a, b = self.a, self.b
        names = {n: s for s, n in b.names.items()}
        for s, n in a.names.items():
            if not n.startswith('sub_') and n in names:
                self.pair(s, names[n], 'name')
        for key, xs in self.group_a.items():
            ys = self.group_b.get(key, ())
            if len(xs) == 1 and len(ys) == 1:
                self.pair(xs[0], ys[0], 'words')
        log('unique words', len(self.to))
        for turn in range(60):
            before = len(self.to)
            code, data = self.votes()
            if turn == 1:
                # Tiny functions: all callers say another one than the equal words do.
                for x in [x for x, h in self.how.items() if h == 'words' and a.size[x] < TINY]:
                    if code[x] and self.to[x] not in code[x]:
                        self.drop(x)
                code, data = self.votes()
            self.by_votes(code, True)
            self.by_elimination(data)
            self.by_neighbours(data)
            equal = len(self.to)
            if equal - before < 20:                 # changed ones only when equal words have nothing more to say
                self.by_votes(code, False)
                self.alone()
                if len(self.to) - equal < 20:
                    for x, y in others().items():
                        if x in a.at and y in b.at and x not in self.to and y not in self.back and (
                                self.possible(x, y, data) if self.same(x, y) else self.alike(x, y) >= SIMILAR):
                            self.pair(x, y, 'pinyon-shift')
            log('turn %d' % turn, len(self.to), 'changed +%d' % (len(self.to) - equal))
            if len(self.to) == before and turn > 1:
                break
        self.kinds = self.judge(log)

    def by_votes(self, code, equal):
        wanted = collections.defaultdict(set)
        for x, c in code.items():
            for y in c:
                wanted[y].add(x)
        for x, c in code.items():
            if x in self.to or len(c) != 1:
                continue
            y = next(iter(c))
            if y in self.back or len(wanted[y]) != 1:
                continue
            if self.same(x, y):
                if equal:
                    self.pair(x, y, 'called')
            elif not equal and self.alike(x, y) >= SIMILAR:
                self.pair(x, y, 'called')

    def by_elimination(self, data):
        for key, xs in self.group_a.items():
            ys = [y for y in self.group_b.get(key, ()) if y not in self.back]
            xs = [x for x in xs if x not in self.to]
            if not xs or not ys or len(xs) * len(ys) > 40000:
                continue
            p = self.a.info[xs[0]]
            if not p[CALLS] and not p[REFS]:
                continue
            can = {}
            for x in xs:
                can[x] = [y for y in ys if (x, y) not in self.never and self.possible(x, y, data)]
                if len(can[x]) < len(ys):
                    self.never.update((x, y) for y in set(ys).difference(can[x]))
            times = collections.Counter(y for c in can.values() for y in c)
            for x, c in can.items():
                # Something known must speak for it, not only nothing against it.
                if len(c) == 1 and times[c[0]] == 1 and self.support(x, c[0], data):
                    self.pair(x, c[0], 'references')

    def support(self, x, y, data):
        p, q = self.a.info[x], self.b.info[y]
        return (any(self.to.get(s) == t and self.a.names[s][:2] != '__' for (_, s), (_, t) in zip(p[CALLS], q[CALLS])) or
                any(self.to.get(s) == t if s in self.to else data.get(s, {}).get(t) for (_, s, _), (_, t, _) in zip(p[REFS], q[REFS])))

    def gaps(self):
        """The unpaired functions between two neighbours that are paired, in both images."""
        a, b, last = self.a.starts, self.b.starts, None
        for i, x in enumerate(a):
            if x not in self.to:
                continue
            j = self.b.at[self.to[x]]
            if last and i - last[0] > 1 and 1 < j - last[1] < 400:
                ys = [y for y in b[last[1] + 1:j] if y not in self.back]
                if ys:
                    yield a[last[0] + 1:i], ys
            last = i, j

    def by_neighbours(self, data):
        for xs, ys in list(self.gaps()):
            if len(xs) == len(ys) and all(self.same(x, y) and self.possible(x, y, data) for x, y in zip(xs, ys)):
                for x, y in zip(xs, ys):
                    self.pair(x, y, 'neighbours')

    def alike(self, x, y):
        if (x, y) not in self.like:
            self.like[x, y] = similar(self.loose(self.a, x), self.loose(self.b, y))
        return self.like[x, y]

    def alone(self):
        """Changed functions by their place: the only two between the same neighbours that are alike."""
        for xs, ys in list(self.gaps()):
            if len(xs) * len(ys) > 2500:
                continue
            like = {(x, y): self.alike(x, y) for x in xs for y in ys}
            for x in xs:
                y = max(ys, key=lambda y: like[x, y])
                rest = [v for (p, q), v in like.items() if (p == x) != (q == y)]
                if like[x, y] >= SIMILAR and not self.same(x, y) and max(rest, default=0) < like[x, y] / 2:
                    self.pair(x, y, 'neighbours')

    @staticmethod
    @functools.lru_cache(None)
    def loose(image, x):
        return loose(image.info[x][MASKED])

    def judge(self, log):
        """{base start: (TU4 start or None, kind, reason)}"""
        code, data = self.votes()
        goes = {}
        for s, c in data.items():
            (t, n), *more = c.most_common(2)
            if not more or n > 2 * more[0][1]:
                goes[s] = t
        # A writable address only one function names has no second witness but its place: between those of its neighbours.
        sure = {s: goes[s] for s in goes if sum(data[s].values()) > 1}
        order = sorted(sure)
        for s in [s for s in goes if s not in sure and not self.a.constant(s)]:
            i = bisect.bisect_left(order, s)
            if i and sure[order[i - 1]] > goes[s] or i < len(order) and sure[order[i]] < goes[s]:
                del goes[s]
        out, rivals = {}, self.rivals()
        for x in self.a.starts:
            y = self.to.get(x)
            if y is None:
                free = [y for y in self.group_b.get(self.a.info[x][KEY], ()) if y not in self.back]
                out[x] = (None, 'ambiguous' if free else 'none', '%d candidates' % len(free))
            elif x in rivals:
                out[x] = (None, 'ambiguous', '%08X has its words or callers, %08X its place' % (y, rivals[x]))
            else:
                why = self.differs(x, y, goes)
                out[x] = (y, 'changed' if why else 'exact', why or self.how[x])
        self.goes = goes
        return out

    def rivals(self):
        """{base function: a free TU4 function} for the pairs that leave the link order although something like the function
        stands where it should: TU4 has an old and a new copy of some libraries (825xxxxx and 82C8xxxx)."""
        pairs = [(x, self.to[x]) for x in self.a.starts if x in self.to]
        kept = in_order([y for _, y in pairs])
        out = {}
        for i in sorted(set(range(len(pairs))).difference(kept)):
            j = bisect.bisect_left(kept, i)
            if 0 < j < len(kept):
                x, first, last = pairs[i][0], *(self.b.at[pairs[kept[q]][1]] for q in (j - 1, j))
                like = max(((self.alike(x, y), y) for y in self.b.starts[first + 1:last][:400] if y not in self.back), default=(0, 0))
                if like[0] >= SIMILAR:
                    out[x] = like[1]
        return out

    def differs(self, x, y, goes):
        if not self.same(x, y):
            return 'words'
        p, q = self.a.info[x], self.b.info[y]
        for (i, s), (_, t) in zip(p[CALLS], q[CALLS]):
            if self.to.get(s) != t and not self.copies(s, t):
                return 'callee %08X/%08X at +%X' % (s, t, 4 * i)
        for (i, s, _), (_, t, _) in zip(p[REFS], q[REFS]):
            if s in self.a.at or t in self.b.at:
                if self.to.get(s) != t:
                    return 'function address %08X/%08X at +%X' % (s, t, 4 * i)
            elif x <= s < x + 4 * self.a.size[x]:
                if s - x != t - y:
                    return 'label %08X/%08X at +%X' % (s, t, 4 * i)
            elif goes.get(s) != t:
                return 'data %08X/%08X at +%X' % (s, t, 4 * i)
        why = self.constants(x, y)
        return '%s %08X/%08X' % why if why else None


# ---------------------------------------------------------------- pinyon-shift's mapper

PINYON = [os.path.join(ROOT, '..', 'pinyon-shift', 'tools', 'map-fh1-v4-addresses.py'),
          os.path.join(ROOT, 'out', 'census', 'pinyon', 'tools', 'map-fh1-v4-addresses.py')]


def pinyon():
    """{base: (TU4, 'exact' or 'anchored')} by pinyon-shift's tools/map-fh1-v4-addresses.py (Pinyon Shift contributors,
    BSD 3-Clause), the mapper the port's first TU4 addresses came from: functions with an unwind record only. Its "exact"
    says less than here: relocated words within 8 instructions of a `lis` are masked, and where they lead is not compared."""
    path = next((p for p in PINYON if os.path.exists(p)), None)
    if path is None:
        print('tu4_map: no pinyon-shift checkout beside FH1-nx: mapped without its proposals', file=sys.stderr)
        return {}
    spec = importlib.util.spec_from_file_location('map_fh1_v4_addresses', path)
    m = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = m
    spec.loader.exec_module(m)
    q = m.Mapper(*(m.Image(open(image_path('default', v), 'rb').read(), m.LOAD) for v in (False, True)))
    return {**{s: (t, 'anchored') for s, t in q.anchored.items()}, **{s: (t, 'exact') for s, t in q.exact.items()}}


# ---------------------------------------------------------------- the whole map

def sources(tree, module):
    """{address: name} of a generated tree's functions: the table of the init file, for the facades only what is defined."""
    folder = os.path.join(ROOT, tree, module)
    found = {}
    for path in glob.glob(os.path.join(folder, '*_init.cpp')):
        for at, name in re.findall(r'\{ 0x([0-9A-F]{8}), (\w+) \}', open(path, encoding='utf-8').read()):
            found[int(at, 16)] = name
    defined = set()
    for path in glob.glob(os.path.join(folder, '*.cpp')):
        defined.update(re.findall(r'^(?:DEFINE_REX_FUNC|REX_FUNC)\w*\((\w+)\)', open(path, encoding='utf-8').read(), re.M))
    if not found or not defined:
        sys.exit('tu4_map: no functions in %s' % folder)
    # The table also has addresses inside functions, under the function's name: no starts.
    return {a: n for a, n in found.items() if not n.startswith('sub_') or int(n[4:], 16) == a and n in defined}, defined


def image_path(module, tu4):
    return os.path.join(ROOT, 'out', 'images-v4' if tu4 else 'images', 'default_image%s.bin' % MODULES[module])


def build(log):
    """Everything the other commands need: {module: {...}}"""
    out = {}
    pool = multiprocessing.get_context('fork').Pool(1)
    theirs = pool.apply_async(pinyon)
    for module in MODULES:
        a, b = (open(image_path(module, v), 'rb').read() for v in (False, True))
        (sa, _), (sb, defined) = sources('generated', module), sources('generated-v4', module)
        a, b = Image(a, sa), Image(b, sb)
        lines = {}
        if module != 'default':
            # The title update relinks the facades and changes nothing: time stamps, a build id, an import library's version.
            different = [a.base + 4 * i for i, (x, y) in enumerate(zip(a.words, b.words)) if x != y]
            if len(different) > 12 or a.sections != b.sections:
                sys.exit('tu4_map: %s: the images differ, this facade needs the full matching now' % module)
            kinds = {}
            for s in a.starts:
                touched = any(s <= x < s + 4 * a.size[s] for x in different)
                kinds[s] = ((s, 'changed' if touched or a.size[s] != b.size[s] else 'exact', 'same image') if s in sb
                            else (None, 'none', 'not a function start in TU4'))
                if kinds[s][1] == 'changed':
                    lines[s] = {}
        else:
            fill(a)
            fill(b)
            log('analysed', len(a.starts), len(b.starts))
            p = Pairing(a, b)
            p.run(log, lambda: {s: t for s, (t, _) in theirs.get().items()})
            kinds = p.kinds
            for s, (t, kind, why) in kinds.items():
                if kind == 'changed' and not p.same(s, t):
                    lines[s] = p.aligned(s)
        out[module] = {'kinds': kinds, 'lines': lines, 'starts': a.starts, 'defined': defined,
                       'size': a.size, 'size_v4': b.size}
    out['default']['pinyon'] = theirs.get()
    pool.terminate()
    return out


def stamp():
    """What the cache was made from."""
    files = [os.path.abspath(__file__)] + [image_path(m, v) for m in MODULES for v in (False, True)] + [
        p for t in ('generated', 'generated-v4') for m in MODULES for p in glob.glob(os.path.join(ROOT, t, m, '*_init.cpp'))]
    return [(p, os.path.getsize(p), os.path.getmtime(p)) for p in files]


@functools.lru_cache(None)
def the_map(fresh=False):
    now = stamp()
    if not fresh and os.path.exists(CACHE):
        with open(CACHE, 'rb') as f:
            old, data = pickle.load(f)
        if old == now:
            return data
    data = build(lambda *x: print('tu4_map:', *x, file=sys.stderr, flush=True))
    os.makedirs(OUT, exist_ok=True)
    with open(CACHE, 'wb') as f:
        pickle.dump((now, data), f)
    return data


def module_of(address):
    return 'speech' if address >= 0x89000000 else 'xmedia' if address >= 0x88000000 else 'default'


def map_function(base):
    """(TU4 start, 'exact' or 'changed') of the function that starts at `base`, or None."""
    t, kind, _ = the_map()[module_of(base)]['kinds'].get(base, (None, None, None))
    return None if t is None else (t, kind)


def map_instruction(base_pc):
    """The TU4 address of an instruction, or None: in an exact function its place, in a changed one only inside a run of RUN
    or more equal masked instructions that occurs once in both."""
    m = the_map()[module_of(base_pc)]
    i = bisect.bisect_right(m['starts'], base_pc) - 1
    if i < 0 or base_pc % 4:
        return None
    s = m['starts'][i]
    k = (base_pc - s) // 4
    t, kind, _ = m['kinds'][s]
    if t is None or k >= m['size'][s]:
        return None
    if s in m['lines']:
        k = m['lines'][s].get(k)
    return None if k is None else t + 4 * k


def between(lines, k):
    """The TU4 index of an instruction between two equal runs that are as far apart in both functions, or None."""
    lo, hi = max((i for i in lines if i < k), default=None), min((i for i in lines if i > k), default=None)
    return None if lo is None or hi is None or lines[hi] - lines[lo] != hi - lo else lines[lo] + k - lo


def map_hint(base_pc):
    """map_instruction for what cannot change a result (a prefetch): in a changed function also an instruction in a gap
    between two runs, when it is the same operation on the same result register there (its operands may be swapped)."""
    t = map_instruction(base_pc)
    m = the_map()['default']
    s = m['starts'][bisect.bisect_right(m['starts'], base_pc) - 1]
    if t is not None or s not in m['lines']:
        return t
    k = between(m['lines'][s], (base_pc - s) // 4)
    if k is None:
        return None
    t = m['kinds'][s][0] + 4 * k
    a, b = (struct.unpack_from('>I', open(image_path('default', v), 'rb').read(), x - 0x82000000)[0] for v, x in ((False, base_pc), (True, t)))
    return None if (a ^ b) & 0xFFE007FF else t


# ---------------------------------------------------------------- the commands

def read(path):
    return open(os.path.join(ROOT, path), encoding='utf-8').read()


def write(path, text):
    path = os.path.join(ROOT, path)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('wrote', os.path.relpath(path, ROOT))


def cmd_map():
    data = the_map(True)
    rows = ['module\tbase_start\ttu4_start\tkind\tsize_words_base\tsize_words_tu4']
    for module, m in data.items():
        for s in m['starts']:
            t, kind, _ = m['kinds'][s]
            rows.append('%s\t%08X\t%s\t%s\t%d\t%s' % (module, s, '-' if t is None else '%08X' % t, kind, m['size'][s],
                                                      '-' if t is None else m['size_v4'][t]))
    write('out/tu4_map/functions.tsv', '\n'.join(rows) + '\n')
    for module, m in data.items():
        c, words = collections.Counter(), collections.Counter()
        for s in m['starts']:
            c[m['kinds'][s][1]] += 1
            words[m['kinds'][s][1]] += m['size'][s]
        for kind in ('exact', 'changed', 'ambiguous', 'none'):
            print('%-8s %-10s %6d functions %5.1f %%   %8d words %5.1f %%' % (
                module, kind, c[kind], 100 * c[kind] / sum(c.values()), words[kind], 100 * words[kind] / sum(words.values())))


MADE = 'Made by tools/switch/tu4_map.py lists from %s; do not edit.'


def tu4_name(name, kinds=('exact',)):
    """A guest function's name with its TU4 address, as the TU4 tree defines it, or None. A ref_ copy (the verifier's) exists in
    the base tree only and says nothing about the plain function; without an ieee_ form the TU4 tree has the plain name."""
    m = re.fullmatch(r'((?:__imp__)?)((?:ref_|ieee_)?)sub_([0-9A-F]{8})', name)
    if not m:
        return None
    at = int(m.group(3), 16)
    pair = map_function(at)
    if not pair or pair[1] not in kinds:
        return None
    defined = the_map()[module_of(at)]['defined']
    for form in (m.group(2), ''):
        if '%ssub_%08X' % (form, pair[0]) in defined:
            return '%s%ssub_%08X' % (m.group(1), form, pair[0])
        if form == 'ref_':
            return None
    return None


def list_prefetch():
    source = 'app/src/cpu/hot/prefetch_ahead.txt'
    out, dropped, kept = [], [], 0
    for line in read(source).splitlines():
        rule, _, note = line.partition('#')
        if not rule.strip():
            continue
        at = int(rule.split()[0], 16)
        m = the_map()['default']
        s = m['starts'][bisect.bisect_right(m['starts'], at) - 1]
        t = map_hint(at)
        if t is None:
            dropped.append('# dropped (sub_%08X is %s): %s' % (s, m['kinds'][s][1], rule.strip()))
            continue
        kept += 1
        # The rule's note names the load that waits: an instruction of another function sometimes, translated on its own.
        note = re.sub(r'sub_[0-9A-F]{8}', lambda q: tu4_name(q.group(0)) or '%s (changed in TU4: check the offsets)' % (
            tu4_name(q.group(0), ('changed',)) or 'base ' + q.group(0)), note)
        out.append('%-52s # base %08X;%s' % (rule.rstrip().replace('%08X' % at, '%08X' % t, 1), at, note))
    write('app/src/cpu/hot/prefetch_ahead_v4.txt', '\n'.join(
        ['# ' + MADE % source, '# The base game\'s memory predictor rules at Title Update 4\'s addresses, also loads in changed functions (map_hint: a hint changes no result).',
         '# %d rules carried over, %d dropped. The gains in the notes were measured on the base game, and so were the offsets behind the' % (kept, len(dropped)),
         '# loaded pointer: other functions use them, whose objects may have grown.']
        + dropped + [''] + out) + '\n')
    return kept, len(dropped)


def list_r1():
    source = 'config/rexglue/r1_local_choice.json'
    names = json.loads(read(source))
    out = sorted(filter(None, map(tu4_name, names)))
    # tools/r1_local.py takes the names from a plain JSON list and ignores those it does not find: the first is the header.
    header = '%s %d carried over, %d dropped (only exactly equal functions).' % (MADE % source, len(out), len(names) - len(out))
    write('config/rexglue/r1_local_choice_v4.json', json.dumps([header] + out, indent=2) + '\n')
    return len(out), len(names) - len(out)


def list_optout():
    source = 'config/rexglue/locals_optout.txt'
    out, lost = [], []
    for line in read(source).splitlines():
        q = line.split('#')[0].split()
        if not q:
            continue
        name = tu4_name(q[1])
        if name:
            out.append('%s %s' % (q[0], name))
        else:
            lost.append(line)
    out = sorted(set(out))
    write('config/rexglue/locals_optout_v4.txt', '\n'.join(
        ['# ' + MADE % source, '# Guest functions whose A57 code is cheaper without the loop / leaf locals, "<loop|leaf> <name>" a line, measured on',
         '# the base game (see there). %d carried over, %d dropped (only exactly equal functions).' % (len(out), len(lost))] + out) + '\n')
    return len(out), len(lost)


def list_hot():
    source = 'app/hot_functions.ld'
    kept, lost, other, out, guest = 0, 0, 0, [], re.compile(r'(?:__imp__)?(?:ref_|ieee_)?sub_[0-9A-F]{8}')
    for line in read(source).splitlines():
        names = set(guest.findall(line)) if line.lstrip().startswith('*(') else ()
        if not names:
            other += line.lstrip().startswith('*(')
            out.append(line)
            continue
        new = {n: tu4_name(n, ('exact', 'changed')) for n in names}
        if None in new.values():
            lost += 1
            continue
        kept += 1
        out.append(guest.sub(lambda m: new[m.group(0)], line))
    i = next(i for i, l in enumerate(out) if '*/' in l)
    out[i:i] = [' *', ' * ' + MADE % source, ' * Guest entries: %d carried over (an order only, so changed functions too), %d dropped; %d others as they are.'
                % (kept, lost, other)]
    write('app/hot_functions_v4.ld', '\n'.join(out) + '\n')
    return kept, lost


def cmd_lists():
    for name, make in (('prefetch_ahead', list_prefetch), ('r1_local_choice', list_r1), ('locals_optout', list_optout),
                       ('hot_functions', list_hot)):
        print('%-16s %d carried over, %d dropped' % ((name,) + make()))


def routed():
    """app/CMakeLists.txt's route_host_overrides.py calls: [(module, [address])], TU4's first."""
    text = re.sub(r'#.*', '', read('app/CMakeLists.txt'))
    return [(m, [int(x, 16) for x in re.findall(r'\b[0-9A-F]{8}\b', body)]) for m, body in
            re.findall(r'route_host_overrides\.py"\s+"\$\{FH1_GENERATED_ROOT\}/(\w+)"([^)]*?)RESULT_VARIABLE', text)]


def cmd_natives():
    calls = routed()
    if [m for m, _ in calls] != ['default', 'default', 'xmedia']:
        sys.exit('tu4_map: app/CMakeLists.txt: not the three route_host_overrides.py calls that were expected')
    there, rows, count = set(calls[0][1]), ['module\tbase_start\ttu4_start\tkind\trouted_in_tu4'], collections.Counter()
    for module, addresses in calls[1:]:
        for at in addresses:
            t, kind, _ = the_map()[module]['kinds'].get(at, (None, 'not a function start', ''))
            rows.append('%s\t%08X\t%s\t%s\t%s' % (module, at, '-' if t is None else '%08X' % t, kind,
                                                  '-' if t is None else 'yes' if t in there else 'no'))
            count[module, kind, t in there] += 1
    write('out/tu4_map/natives.tsv', '\n'.join(rows) + '\n')
    for (module, kind, yes), n in sorted(count.items()):
        print('%-8s %-20s %-10s %d' % (module, kind, 'routed' if yes else 'not routed', n))


def cmd_compare():
    m = the_map()['default']
    rows, count = ['base_start\ttu4_start\tkind\twhy\tpinyon_tu4\tpinyon_kind\tverdict'], collections.Counter()
    for s, (t, how) in sorted(m['pinyon'].items()):
        got, kind, why = m['kinds'].get(s, (None, 'not a start', ''))
        verdict = ('same' if got == t else 'missing here' if got is None else 'OTHER ADDRESS')
        count[verdict, 'pinyon ' + how, kind] += 1
        if verdict != 'same' or how == 'exact' and kind != 'exact':
            rows.append('%08X\t%s\t%s\t%s\t%08X\t%s\t%s' % (s, '-' if got is None else '%08X' % got, kind, why, t, how,
                                                          verdict if verdict != 'same' else 'same address, not exact here'))
    write('out/tu4_map/disagreements.tsv', '\n'.join(rows) + '\n')
    for k, n in sorted(count.items()):
        print('%-14s %-16s %-10s %d' % (k + (n,)))
    print('only here: %d pairs' % sum(t is not None and s not in m['pinyon'] for s, (t, _, _) in m['kinds'].items()))


def known_pairs():
    """{(base, TU4): where} from the sources' own tables and comments."""
    out = {}
    number = r'(?:sub_|0x)?(8[0-9A-F]{7})u?'
    for path, pattern in (('app/src/fh1_tu4_addresses.h', r'#define sub_([0-9A-F]{8}) sub_([0-9A-F]{8})'),
                          ('app/src/fh1_tu4_addresses.h', r'case 0x([0-9A-F]{8})u: return 0x([0-9A-F]{8})u'),
                          ('app/pinyon/src/fh1_v4_addresses.inc', r'\{0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u\}'),
                          ('config/rexglue/analysis-v4/overrides.toml', r'"([0-9A-F]{8})" = "([0-9A-F]{8})"')):
        for p in re.findall(pattern, read(path)):
            out.setdefault((int(p[0], 16), int(p[1], 16)), path)
    comment = re.compile(r'[Bb]ase(?:-disc)?:? ' + number + r'(?: \+ \w+)?\s*[|/,]\s*TU4:? ' + number)
    slash = re.compile(r'`(?:sub_)?(8[0-9A-F]{7})`\s*/\s*(?:TU4 )?`(?:sub_)?(8[0-9A-F]{7})`')
    starts, starts_v4 = the_map()['default']['size'], the_map()['default']['size_v4']
    files = [p for g in ('app/src/**/*.h', 'app/src/**/*.cpp') for p in glob.glob(os.path.join(ROOT, g), recursive=True)]
    for path in files + glob.glob(os.path.join(ROOT, 'docs', 'opt-*.md')):
        text = open(path, encoding='utf-8', errors='replace').read()
        for p in (slash if path.endswith('.md') else comment).findall(text):
            # The documents also list two functions of one version this way.
            if path.endswith('.md') and (int(p[0], 16) not in starts or int(p[1], 16) in starts or int(p[1], 16) not in starts_v4):
                continue
            out.setdefault((int(p[0], 16), int(p[1], 16)), os.path.relpath(path, ROOT))
    return out


def cmd_check():
    m = the_map()['default']
    result = collections.Counter()
    for (s, t), where in sorted(known_pairs().items()):
        if s in m['kinds']:
            got, kind, why = m['kinds'][s]
        elif 0x823E0000 <= s < 0x831F0000:
            got, kind, why = map_instruction(s), 'instruction', ''
        else:
            result['data address, not in this map'] += 1
            continue
        verdict = 'confirmed' if got == t else 'no answer' if got is None else 'CONTRADICTED'
        result[verdict, kind] += 1
        if got != t:
            print('%-12s %08X known %08X, map %s %s (%s) %s' % (verdict, s, t, '-' if got is None else '%08X' % got, kind, why, where))
    for k, n in sorted(result.items(), key=str):
        print('known pairs:', *(k if isinstance(k, tuple) else (k,)), n)
    hits = collections.Counter(t for t, k, _ in m['kinds'].values() if t)
    routes = [t for t in routed()[0][1]]
    print('TU4 routes: %d of %d are the pair of a base function' % (sum(t in hits for t in routes), len(routes)))
    order = []
    for x in re.findall(r'\*\(\.text\.hot\.(?:__imp__)?(?:ref_|ieee_)?sub_([0-9A-F]{8}) ', read('app/hot_functions.ld')):
        if int(x, 16) not in order:
            order.append(int(x, 16))
    for n in (50, 100, 250, 500, len(order)):
        c = collections.Counter(m['kinds'].get(s, (0, 'not a start'))[1] for s in order[:n])
        w = collections.Counter()
        for i, s in enumerate(order[:n]):
            w[m['kinds'].get(s, (0, 'not a start'))[1]] += 1 / (i + 1)
        print('hottest %4d: %s | weighted 1/rank: %s' % (n, ', '.join('%s %d (%.1f %%)' % (k, v, 100 * v / n) for k, v in c.most_common()),
              ', '.join('%s %.1f %%' % (k, 100 * v / sum(w.values())) for k, v in w.most_common())))


def cmd_show(at):
    m = the_map()[module_of(at)]
    s = m['starts'][bisect.bisect_right(m['starts'], at) - 1]
    t, kind, why = m['kinds'][s]
    print('sub_%08X (%d words) -> %s, %s: %s' % (s, m['size'][s], '-' if t is None else 'sub_%08X (%d words)' % (t, m['size_v4'][t]), kind, why))
    if at != s:
        q = map_instruction(at)
        print('%08X -> %s' % (at, '-' if q is None else '%08X' % q))


def self_test():
    lis = lambda r, v: 15 << 26 | r << 21 | v & 0xFFFF
    d = lambda op, r, a, v: op << 26 | r << 21 | a << 16 | v & 0xFFFF
    blr, lo, hi = 0x4E800020, 0x82000000, 0x83000000
    look = lambda *w: analyse(w, 0x82400000, lo, hi)
    bl = lambda at, to: 18 << 26 | to - at & 0x3FFFFFC | 1
    # An address: masked, and named; the struct offset behind it is not.
    m, _, refs, reads, _ = look(lis(11, 0x8210), d(14, 11, 11, -16), d(32, 3, 11, 8), blr)
    assert m == [lis(11, 0), d(14, 11, 11, 0), d(32, 3, 11, 8), blr] and refs == [(1, 0x820FFFF0, 14)] and reads == [(1, 8, 4)]
    # A number that is no address, and lis + ori, stay.
    for w in ((lis(11, 0x7FEA), d(32, 3, 11, 8), blr), (lis(11, 0x8210), 24 << 26 | 11 << 21 | 11 << 16 | 5, blr)):
        assert look(*w)[0] == list(w)
    # A call forgets r11 and keeps r31; its target is masked.
    w = (lis(11, 0x8210), lis(31, 0x8210), bl(0x82400008, 0x82500000), d(32, 3, 11, 8), d(32, 4, 31, 8), blr)
    m, calls, refs, _, _ = look(*w)
    assert calls == [(2, 0x82500000)] and m[2] == 18 << 26 | 1 and [r[0] for r in refs] == [4] and m[3] == w[3] and m[0] == w[0]
    # A loop that overwrites the register: its header does not know the address, although it does on the first way in.
    w = (lis(11, 0x8210), d(32, 3, 11, 8), d(32, 11, 3, 0), 16 << 26 | 4 << 21 | 0xFFF8, blr)
    assert look(*w)[2] == [] and look(*w)[0] == list(w)
    # The same loop with another register written: still known.
    assert [r[0] for r in look(w[0], w[1], d(32, 10, 3, 0), w[3], blr)[2]] == [1]
    # lis, add an index, load: an array.
    assert [r[1] for r in look(lis(10, 0x8210), 31 << 26 | 9 << 21 | 11 << 16 | 10 << 11 | 266 << 1, d(32, 3, 9, 4), blr)[2]] == [0x82100004]
    # Runs: an inserted word moves what follows, a repeated run carries nothing.
    a = tuple(range(20))
    assert runs(a, a[:10] + (99,) + a[10:], 4) == {i: i + (i >= 10) for i in a} and runs((1, 2) * 8, (1, 2) * 8, 4) == {}
    assert similar((d(32, 3, 3, 8), blr, 1), (d(32, 3, 3, 12), blr, 1)) == 1 and similar(a, tuple(range(50, 70))) == 0
    assert in_order([1, 9, 2, 3, 0, 4]) == [0, 2, 3, 5] and in_order([]) == []
    assert between({1: 5, 4: 8}, 2) == 6 and between({1: 5, 4: 9}, 2) is None and between({1: 5}, 2) is None
    # A jump table in the code: distances, not addresses. Its cases know what the bctr knows.
    m, _, refs, _, _ = look(lis(31, 0x8210), 0x4E800420, 0x8240000C, d(32, 3, 31, 8), blr)
    assert m[2] == 1 << 26 | 12 and [r[0] for r in refs] == [3]
    assert branch(bl(0x82400000, 0x823FFF00), 0x82400000) == 0x823FFF00
    print('tu4_map: self-test ok')


def main():
    gc.disable()        # millions of tuples, no cycles
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('command', nargs='?', choices=('map', 'lists', 'natives', 'check', 'compare', 'show'))
    p.add_argument('address', nargs='?', type=lambda x: int(x, 16))
    p.add_argument('--self-test', action='store_true')
    a = p.parse_args()
    if a.self_test:
        return self_test()
    if not a.command or (a.command == 'show') != (a.address is not None):
        p.error('a command, and an address for show only')
    if a.command == 'show':
        return cmd_show(a.address)
    {'map': cmd_map, 'lists': cmd_lists, 'natives': cmd_natives, 'check': cmd_check, 'compare': cmd_compare}[a.command]()


if __name__ == '__main__':
    main()
