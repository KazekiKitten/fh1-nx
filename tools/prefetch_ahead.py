#!/usr/bin/env python3
"""renut-ultimate (2026-12-13, game-code ideas 174 to 177): the cache lines a guest pointer's target is about to miss, asked
for when the pointer is loaded, and the next list node's or the next array entry's with them.

More than half of the hottest threads' samples on the Switch are loads waiting for memory. The A57 starts another miss
while one is open only for instructions within its 128-entry window, and its stride prefetcher does not follow pointers: a
walk over objects waits for each object's lines one after another. Which loads fetch such pointers, which lines behind them
miss and how far apart is measured (a PC build with RENUT_MISS_CENSUS, tools/miss_report.py --rules), so the rules are the
game's own: app/src/cpu/hot/prefetch_ahead.txt, a line a rule, by the address of the guest load:

    <address> lines <offset> ...                  the loaded pointer's lines at these offsets
    <address> ahead <offset> ...                  the lines so far behind the load's own address (a walk through an array)
    <address> list <link> <offset> ...            and the next node's (its pointer lies <link> bytes into this node)
    <address> array <step> <offset> ...           and the next entry's, <step> bytes further on in the array
    <address> rel <step> <offset> ...             the same for an array of words that are no pointers until the game adds a base
                                                  (offsets into a block, places in a table; relative() finds the base)
    <address> via <step> <field> <offset> ...     and what the next entry's pointer at <field> points to
    <address> log <visits> <bits> <offset> ...    the object that came <visits> (1 to 16) visits later the last time: the pointers
                                                  are written down in the order of the visits (2^<bits> of them, more than a
                                                  frame's) and read back a round later
    <address> logat <visits> <bits> <offset> ...  the same for any plain load, of the addresses it reads: a table's places that
                                                  come in the same order frame after frame
    <address> path2 <step> <f1> <f2> <offset> ... and so on from there: the pointer at <f2> behind the one at <f1>; path3 too

An offset with an f behind it (2032f) goes into the L2 cache only. The A57 has six line fill buffers for its L1 cache, and
a prefetch that finds them full waits: of ten lines asked for at once, the last ones stood there for 3 % of Beautiful
Katamari's main thread, a third of that when they went to the L2. So the lines an object needs first go into the L1, as
many as the buffers take, the others into the L2, 20 cycles away when they are needed (idea 203).

The statements go into the raw generated code right after the load (an array's right in front of it: the load may
overwrite its own index, and it reads the page of the next entry either way), so the machine copies (tools/localize_native.py) have
them too. A prefetch is a hint: it changes no guest state and cannot fault. The look-ahead itself reads guest memory once
more than the game does, through an address that is a guess: an array's entry behind its last one is anything. (Build B7,
2026-12-13: such an entry held 0xFFE2C3A2, its field was read, and the game ended there.) So a guess is followed only where
a guest object can lie (aligned, 0xA0000000 to 0xFFCFFFFF, what the physical views can hold), and on the Switch its read is
one the exception handler knows (rex_pf_peek_, the table rex_spec_load; sdk/src/core/exception_handler_switch.cpp): if
it faults, it gets 0 and the program goes on, with no page committed for it. Elsewhere `list` and `via` read nothing. A value
the look-ahead gets is used as a prefetch's address and for nothing else.

What a load's last round had there (2026-12-13): seven to nine of ten pointers come again in the same order. Three forms of
that lost on the console: a table by node (32 KB) missed the cache as often as the nodes did, a record of the order,
edited as the list changes, cost 12 % of a core on a draw list that reorders, and the order alone saved less than its upkeep.
`log` is a fourth: it only ever writes on at its end, so nothing moves, and it goes to the loads no fixed distance
reaches. It predicts well and loses nothing, but two runs of each build showed no gain (main thread -0.6 %, two runs of one build
are 1 to 2 % apart), so the search tries it only with --logs. docs/memory-predictor.md has the whole story.

A hand native runs in its function's place, and a rule inside that function never would: each rule is there as a macro too,
REX_PF_SITE_<address>(pointer), for the native to ask for (banjo_hand_natives.h's box test does).

A game without the file gets nothing. CMake RENUT_PREFETCH_AHEAD=OFF compiles the statements out. Runs first in
tools/post_codegen.py, on the generated functions; idempotent (--restore).

  python tools/prefetch_ahead.py --gen app/generated [--rules FILE] [--restore] [--check] [--retune]
"""
import argparse
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RULES = os.path.join(ROOT, 'app', 'src', 'cpu', 'hot', 'prefetch_ahead.txt')
FUNC = re.compile(r'^DEFINE_REX_FUNC\w*\(sub_([0-9A-F]{8})\) \{')
NOTE = re.compile(r'^\t// [a-z][\w.]*(?: |$)')
LOAD = re.compile(r'^\t((?:ctx\.|l_|ll_)?r\d+)\.u64 = REX_LOAD(?P<d>_D)?_U32\((?P<args>.+)\);\s*$')
# Any plain load, for the rules that need its address only.
FROM = re.compile(r'^\t[^/]*\bREX_LOAD(?P<d>_D)?_[UF](?:8|16|32|64)(?:_R)?\((?P<args>[^()]+(?:\([^()]*\)[^()]*)*)\)')
OURS = re.compile(r'^\tREX_PF_(?:LINES|AHEAD|LIST|LOG|LOGAT|ARRAY|REL|VIA|PATH2|PATH3)\(.*\);\s*$')
MARKER = '// renut-ultimate: the lines a guest pointer\'s target is about to miss (tools/prefetch_ahead.py, game-code ideas 174-177)\n'
END = '// (end of tools/prefetch_ahead.py)\n'
BLOCK = MARKER + '''#if defined(RENUT_PREFETCH_AHEAD)
// Into the L1 (pldl1keep), or with RENUT_PREFETCH_AHEAD_L2 the L2 only (pldl2keep: the A57's 32 KB two-way L1 keeps what it
// has, the loads then hit the L2).
#if defined(RENUT_MISS_CENSUS)      // the census's model of the caches (app/src/cpu/miss_census.h)
void RexMissPrefetch(uint32_t ea);
void RexMissPrefetchFar(uint32_t ea);
#define REX_PF_ONE_(p) RexMissPrefetch((u32)(p))
#define REX_PF_TWO_(p) RexMissPrefetchFar((u32)(p))
#elif defined(RENUT_PREFETCH_AHEAD_L2)
#define REX_PF_ONE_(h) __builtin_prefetch((h), 0, 2)
#else
#define REX_PF_ONE_(h) __builtin_prefetch((h), 0, 3)
#endif
#if !defined(REX_PF_TWO_)
#define REX_PF_TWO_(h) __builtin_prefetch((h), 0, 2)
#endif
// An offset, or REX_PF_FAR + an offset: the L2 only. Constants: one prefetch each is left.
#define REX_PF_FAR 0x1000000
// All lines of one target with one look at which view it is in (an offset across a view's end: a prefetch of nothing, no more).
[[gnu::always_inline]] static inline void rex_pf_one_(const uint8_t* base, u32 p, const uint8_t* host, int off) {
  (void)base, (void)p, (void)host;
#if defined(RENUT_MISS_CENSUS)
  off >= REX_PF_FAR / 2 ? REX_PF_TWO_(p + (u32)(off - REX_PF_FAR)) : REX_PF_ONE_(p + (u32)off);
#else
  if (off >= REX_PF_FAR / 2)
    REX_PF_TWO_(host + (off - REX_PF_FAR));
  else
    REX_PF_ONE_(host + off);
#endif
}
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_lines_(const uint8_t* base, u32 p, O... off) {
  const uint8_t* const host = (const uint8_t*)REX_RAW_ADDR(p);
  (rex_pf_one_(base, p, host, off), ...);
}
// Where a guest object can lie: the physical views (the last one ends at 0xFFD00000).
[[gnu::always_inline]] static inline bool rex_pf_object_(u32 p) { return p - 0xA0000000u < 0x5FD00000u && (p & 3u) == 0; }
// A word read through a guess: 0 where it cannot be read (the exception handler finds the load in the table).
[[gnu::always_inline]] static inline u32 rex_pf_peek_(const uint8_t* base, u32 ea) {
#if defined(__SWITCH__) && defined(__aarch64__) && !defined(RENUT_MISS_CENSUS)
  u32 v;
  __asm__("1:\\tldr %w0, %1\\n\\t.pushsection rex_spec_load, \\"a\\", %%progbits\\n\\t.balign 4\\n\\t.word 1b - .\\n\\t.popsection"
          : "=r"(v)
          : "m"(*(const u32*)REX_RAW_ADDR(ea)));
  return __builtin_bswap32(v);
#elif defined(REX_PF_PEEK_PLAIN)  // the test's
  return __builtin_bswap32(*(const volatile u32*)REX_RAW_ADDR(ea));
#else
  (void)base, (void)ea;
  return 0;
#endif
}
// A list: the next node's lines.
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_list_(const uint8_t* base, u32 p, u32 link, O... off) {
  if (rex_pf_object_(p)) [[likely]] {
    const u32 q = rex_pf_peek_(base, p + link);
    rex_pf_lines_(base, q, off...);
  }
}
// An array of pointers: the entry `step` bytes after the one at ea, when it is on the same 4 KB page (the game reads there too).
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_array_(const uint8_t* base, u32 ea, u32 step, O... off) {
  if (((ea ^ (ea + step)) >> 12) == 0) [[likely]] {
#if defined(__SWITCH__) && defined(__aarch64__)
    const u32 q = rex_pf_peek_(base, ea + step);
#else
    const u32 q = __builtin_bswap32(*(const volatile u32*)REX_RAW_ADDR(ea + step));
#endif
    rex_pf_lines_(base, q, off...);
  }
}
// pgr4-nx (2026-12-13): the same for an array of words that are no pointers until a base is added (offsets into a block, places in
// a table): the base is in a register when the game loads such a word.
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_rel_(const uint8_t* base, u32 ea, u32 from, int shift, u32 step, O... off) {
  if (((ea ^ (ea + step)) >> 12) == 0) [[likely]] {
#if defined(__SWITCH__) && defined(__aarch64__)
    const u32 q = rex_pf_peek_(base, ea + step);
#else
    const u32 q = __builtin_bswap32(*(const volatile u32*)REX_RAW_ADDR(ea + step));
#endif
    rex_pf_lines_(base, from + (q << shift), off...);
  }
}
// The same entry's pointer at `field` followed too: an earlier visit's array rule asked for the line the field lies in.
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_via_(const uint8_t* base, u32 ea, u32 step, u32 field, O... off) {
  if (((ea ^ (ea + step)) >> 12) == 0) [[likely]] {
    rex_pf_list_(base, rex_pf_peek_(base, ea + step), field, off...);
  }
}
// And further along: each pointer's line was asked for a visit earlier by a rule one step shorter.
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_path2_(const uint8_t* base, u32 ea, u32 step, u32 f1, u32 f2, O... off) {
  if (((ea ^ (ea + step)) >> 12) == 0) [[likely]] {
    const u32 q = rex_pf_peek_(base, ea + step);
    if (rex_pf_object_(q)) [[likely]] rex_pf_list_(base, rex_pf_peek_(base, q + f1), f2, off...);
  }
}
template <class... O>
[[gnu::always_inline]] static inline void rex_pf_path3_(const uint8_t* base, u32 ea, u32 step, u32 f1, u32 f2, u32 f3, O... off) {
  if (((ea ^ (ea + step)) >> 12) == 0) [[likely]] {
    const u32 q = rex_pf_peek_(base, ea + step);
    if (!rex_pf_object_(q)) [[unlikely]] return;
    const u32 p = rex_pf_peek_(base, q + f1);
    if (rex_pf_object_(p)) [[likely]] rex_pf_list_(base, rex_pf_peek_(base, p + f2), f3, off...);
  }
}
// No fixed step leads to the next object, but a game does nearly the same from frame to frame (game-code idea 228): the
// pointers are written down in the order of the visits, and what stands a few visits further on where the same pointers came the
// last time is the one to ask for. (A table by the pointer says the same, but each of its words is used once a frame and
// has left the caches by then; a log's sixteen next words come with one line.) What it says is only ever asked for, never
// used: a wrong or old word costs a prefetch. One log a rule, for all copies of the code; threads may mix in it: whole words, and every
// place masked each time it is used.
template <int BITS>
struct alignas(64) RexPfLog {
  u32 w = 0, r = 0;             // where the next pointer goes, and where in the last round this one is
  u32 missed = 0xFFFFFFF0u;     // the last visit whose pointer was not found there
  alignas(64) u32 at[size_t(1) << BITS]{};
  u32 found[size_t(1) << (BITS - 3)]{};  // by a pointer's hash: where it stands, of every eighth
};
// Not the pointer that came here the last time (one left out: look a few further; one new: stay; lost twice running: where the
// index has it), or every eighth visit, for the index. The place behind the pointer, or where it was.
template <int BITS>
[[gnu::noinline]] inline u32 rex_pf_seek_(RexPfLog<BITS>& t, u32 p, u32 w, u32 r, bool same) {
  constexpr u32 M = (1u << BITS) - 1;
  const u32 h = (p * 0x9E3779B1u) >> (35 - BITS);
  if (same) {
    ++r;
  } else {
    u32 d = 1;
    while (d < 8 && !(w - r > d && t.at[(r + d) & M] == p)) ++d;
    if (d < 8) {
      r += d + 1;
    } else {
      const u32 c = t.found[h];
      if (w - t.missed == 1 && w - c - 1 < M - 8 && t.at[c & M] == p) r = c + 1;
      t.missed = w;
    }
    if (w - r > M - 8) r = w - M / 2;   // overwritten by now
  }
  if (!(w & 7)) t.found[h] = w;
  return r;
}
template <int VISITS, int BITS, class... O>
[[gnu::always_inline]] static inline void rex_pf_log_(const uint8_t* base, RexPfLog<BITS>& t, u32 p, O... off) {
  static_assert(VISITS >= 1 && VISITS <= 16 && BITS >= 6 && BITS <= 16);
  constexpr u32 M = (1u << BITS) - 1;
  const u32 w = t.w;
  u32 r = t.r;
  const bool same = t.at[r & M] == p;
  if (same && (w & 7)) [[likely]]
    ++r;
  else
    r = rex_pf_seek_<BITS>(t, p, w, r, same);
  t.at[w & M] = p;
  t.w = w + 1;
  t.r = r;
  const u32 q = t.at[(r + VISITS - 1) & M];
  rex_pf_lines_(base, q, off...);
}
// The second argument, the rule's address, is for tools/prefetch_ahead.py --retune only.
#define REX_PF_LINES(p, site, ...) rex_pf_lines_(base, (p), __VA_ARGS__)
#define REX_PF_AHEAD(ea, site, ...) rex_pf_lines_(base, (u32)(ea), __VA_ARGS__)
#define REX_PF_LIST(p, site, link, ...) rex_pf_list_(base, (p), (link), __VA_ARGS__)
#define REX_PF_LOG(p, site, visits, bits, ...) rex_pf_log_<visits, bits>(base, rex_pf_log_##site, (p), __VA_ARGS__)
#define REX_PF_LOGAT(ea, site, visits, bits, ...) rex_pf_log_<visits, bits>(base, rex_pf_log_##site, (u32)(ea), __VA_ARGS__)
#define REX_PF_ARRAY(ea, site, step, ...) rex_pf_array_(base, (u32)(ea), (u32)(step), __VA_ARGS__)
#define REX_PF_REL(ea, from, shift, site, step, ...) rex_pf_rel_(base, (u32)(ea), (u32)(from), (shift), (u32)(step), __VA_ARGS__)
#define REX_PF_VIA(ea, site, step, field, ...) rex_pf_via_(base, (u32)(ea), (u32)(step), (field), __VA_ARGS__)
#define REX_PF_PATH2(ea, site, step, f1, f2, ...) rex_pf_path2_(base, (u32)(ea), (u32)(step), (f1), (f2), __VA_ARGS__)
#define REX_PF_PATH3(ea, site, step, f1, f2, f3, ...) rex_pf_path3_(base, (u32)(ea), (u32)(step), (f1), (f2), (f3), __VA_ARGS__)
#else
#define REX_PF_PATH2(ea, site, step, f1, f2, ...) ((void)0)
#define REX_PF_PATH3(ea, site, step, f1, f2, f3, ...) ((void)0)
#define REX_PF_LINES(p, site, ...) ((void)0)
#define REX_PF_AHEAD(ea, site, ...) ((void)0)
#define REX_PF_LIST(p, site, link, ...) ((void)0)
#define REX_PF_LOG(p, site, visits, bits, ...) ((void)0)
#define REX_PF_LOGAT(ea, site, visits, bits, ...) ((void)0)
#define REX_PF_ARRAY(ea, site, step, ...) ((void)0)
#define REX_PF_REL(ea, from, shift, site, step, ...) ((void)0)
#define REX_PF_VIA(ea, site, step, field, ...) ((void)0)
#endif
''' + END


def spell(x):
    """A rule's number in the generated code: an offset as it is, one into the L2 (a tuple) with REX_PF_FAR."""
    return 'REX_PF_FAR %s %d' % ('-' if x[0] < 0 else '+', abs(x[0])) if isinstance(x, tuple) else str(x)


def plain(x):
    """The same as the rules file has it."""
    return '%df' % x[0] if isinstance(x, tuple) else str(x)


def number(x, far):
    if x.endswith('f') and not x.startswith('0x'):
        assert far
        return (int(x[:-1], 0),)
    return int(x, 0)


def block(rules):
    """The pch's text: the macros, and each rule's own for the hand natives (the first rule of an address that takes the
    loaded pointer; an array's needs the address it was loaded from)."""
    sites = []
    for at in sorted(rules):
        for kind, num in rules[at]:
            if kind.startswith('log'):
                sites.append('inline constinit RexPfLog<%d> rex_pf_log_0x%08Xu;\n' % (num[1], at))
    if sites:
        sites = ['#if defined(RENUT_PREFETCH_AHEAD)\n'] + sites + ['#endif\n']
    for at in sorted(rules):
        for kind, num in rules[at]:
            if kind not in ('ahead', 'logat', 'array', 'rel', 'via', 'path2', 'path3'):
                sites.append('#define REX_PF_SITE_%08X(p) REX_PF_%s((p), 0x%08Xu, %s)\n' % (at, kind.upper(), at, ', '.join(map(spell, num))))
                break
    return BLOCK[:-len(END)] + ''.join(sites) + END


def write_pch(gen, text, check=False):
    """The block of the pch replaced by text ('' takes it out)."""
    pch = glob.glob(os.path.join(gen, '*_pch.h'))[0]
    old = new = open(pch, encoding='utf-8', newline='').read()
    if MARKER in new:
        i = new.index(MARKER)
        tail = new[new.index(END, i) + len(END):]
        new = new[:i] + text + tail     # in its place: what later steps added stays behind it
    elif text:
        new = new.rstrip('\n') + '\n' + text
    if new != old and not check:
        open(pch, 'w', encoding='utf-8', newline='').write(new)


def load_rules(path):
    rules = {}
    for n, raw in enumerate(open(path, encoding='utf-8'), 1):
        q = raw.split('#')[0].split()
        if not q:
            continue
        try:
            at, kind = int(q[0], 16), q[1]
            own = {'lines': 0, 'ahead': 0, 'list': 1, 'log': 2, 'logat': 2, 'array': 1, 'rel': 1, 'via': 2, 'path2': 3, 'path3': 4}[kind]      # the numbers in front of the offsets
            num = [number(x, k >= own) for k, x in enumerate(q[2:])]
            assert len(num) > own
            assert not kind.startswith('log') or 1 <= num[0] <= 16 and 6 <= num[1] <= 16
            assert not kind.startswith('log') or not any(q.startswith('log') for q, _ in rules.get(at, ()))     # one log an address
            assert all(-65536 < (x[0] if isinstance(x, tuple) else x) < 65536 for x in num)
        except (ValueError, IndexError, KeyError, AssertionError):
            sys.exit(f'prefetch_ahead: {os.path.basename(path)}:{n}: not a rule: {raw.strip()}')
        rules.setdefault(at, []).append((kind, num))
    return rules


INSN = re.compile(r'^\t// ([a-z][\w.]*)(?: (.*))?$')
THROUGH = re.compile(r'[rfv]\d+,(-?\d+)\((r\d+)\)$')
SUM = re.compile(r'\.[us]64 = (\S+)\.[us]64 \+ (\S+)\.[us]64;')
MOVES = re.compile(r'(?:l|st)\w*ux?$')     # an access that writes its base register back (lwzu, stwu, lbzux)


def written(op, args):
    """The registers an instruction writes."""
    out, w = [], args.split(',')
    if not op.startswith(('st', 'cmp', 'mt')):
        out.append(w[0])
    if MOVES.match(op):
        m = re.search(r'\((r\d+)\)$', args)
        out.append(m.group(1) if m else w[1] if len(w) > 1 else '')
    return out


def after(func, label):
    """The count at a label: a jump table in the middle of a function has no comments, so the labels say where the code is."""
    return (int(label[4:12], 16) - func) // 4


def relative(lines):
    """pgr4-nx (2026-12-13): the 32-bit words that become an address when a register is added to them, in the same straight stretch:
    lwz rI,..; (rlwinm rI,rI,s,0,31-s;) add rX,rB,rI; an access d(rX). {the word's address: (the access's address, d, s, rB as
    the C++ spells it)}. rB is not written from the word's load to the sum, by an instruction or under that name in the C++ (a pass may have
    renamed it), so its value at the load is the one added."""
    out, func, k, seen = {}, None, 0, []
    for n, l in enumerate(lines):
        m = FUNC.match(l)
        if m:
            func, k, seen = int(m.group(1), 16), 0, []
            continue
        if l.startswith('loc_'):
            seen = []
            if func is not None:
                k = after(func, l)
            continue
        m = INSN.match(l) if func is not None else None
        if not m:
            continue
        seen = seen[-13:] + [(func + 4 * k, m.group(1), m.group(2) or '', n)]
        k += 1
        use, op, args, _ = seen[-1]
        if op[0] == 'b':
            seen = []
            continue
        m = THROUGH.match(args) if re.match(r'l(?:wz|bz|hz|ha|fs|fd|d)$|st(?:w|b|h|fs|fd|d)$', op) else None
        if not m:
            continue
        made = [j for j in range(len(seen) - 1) if m.group(2) in written(seen[j][1], seen[j][2])]
        if not made or seen[made[-1]][1] != 'add':
            continue
        j = made[-1]
        pair = seen[j][2].split(',')[1:]
        spelled = SUM.search(lines[seen[j][3] + 1]) if seen[j][3] + 1 < len(lines) else None
        if not spelled:
            continue
        for word, plus in ((0, 1), (1, 0)):
            r, shift = pair[word], 0
            for at, op, args, line in reversed(seen[:j]):
                to = written(op, args)
                if pair[plus] in to:
                    break
                if r not in to:
                    continue
                q = re.match(r'r\d+,(r\d+),(\d+),0,(\d+)$', args) if op == 'rlwinm' else None
                if q and not shift and int(q.group(2)) + int(q.group(3)) == 31:
                    r, shift = q.group(1), int(q.group(2))
                    continue
                own = re.compile(r'(?<![\w.])' + re.escape(spelled.group(plus + 1)) + r'\.\w+ = ')
                if op == 'lwz' and not any(own.search(x) for x in lines[line:seen[j][3] + 1]):
                    out.setdefault(at, (use, int(m.group(1)), shift, spelled.group(plus + 1)))
                break
    return out


def relative_file(raw, number, path):
    """The words of the raw code that a base is added to, for the replay's --rel (tools/miss_replay.cpp); number: a recording's site of
    a guest address. Their addresses; no file without any."""
    words = {}
    for f in sorted(glob.glob(os.path.join(raw, '*_recomp.*.cpp'))):
        words.update(relative(open(f, encoding='utf-8').read().split('\n')))
    words = {x: v for x, v in words.items() if x in number and v[0] in number}
    if words:
        with open(path, 'w') as f:
            f.writelines('%d %d %d %d\n' % (number[x], number[v[0]], v[1], v[2]) for x, v in sorted(words.items()))
    return set(words)


def statement(kind, num, reg, ea, at, plus=None):
    n = ', '.join(spell(x) for x in num)
    if kind == 'rel':
        return f'\tREX_PF_REL({ea}, {plus[3]}.u32, {plus[2]}, 0x{at:08X}u, {n});'
    if kind == 'lines':
        return f'\tREX_PF_LINES({reg}.u32, 0x{at:08X}u, {n});'
    if kind in ('list', 'log'):
        return f'\tREX_PF_{kind.upper()}({reg}.u32, 0x{at:08X}u, {n});'
    return f'\tREX_PF_{kind.upper()}({ea}, 0x{at:08X}u, {n});'


def one(text, rules, done, off):
    out, func, k, pending = [], None, 0, None
    sums = {} if off or not any(kind == 'rel' for l in rules.values() for kind, _ in l) else relative([l for l in text.split('\n') if not OURS.match(l)])
    for l in text.split('\n'):
        if OURS.match(l):
            continue
        m = FUNC.match(l)
        if m:
            func, k = int(m.group(1), 16), 0
        elif l == '}':
            func = None     # else the count runs on into a function FUNC does not know (ieee_sub_...)
        elif func is not None and l.startswith('loc_'):
            k = after(func, l)
        elif func is not None and NOTE.match(l):
            k += 1
        out.append(l)
        if func is None or off:
            continue
        at = func + 4 * (k - 1)
        if at in rules and at not in done:
            if all(kind in ('ahead', 'logat') for kind, _ in rules[at]):
                m, reg = FROM.match(l), ''
            else:
                m = LOAD.match(l)
                reg = m.group(1) if m else ''
            if not m:
                continue
            args = m.group('args')
            ea = args
            if m.group('d'):
                a, _, d = args.rpartition(', ')
                ea = f'{a} + {d}'
            if any(kind == 'rel' for kind, _ in rules[at]) and at not in sums:
                continue        # no sum there in this code: named at the end, as a rule without a plain load is
            for kind, num in rules[at]:
                new = statement(kind, num, reg, ea, at, sums.get(at))
                if kind in ('ahead', 'logat', 'array', 'rel', 'via', 'path2', 'path3'):     # in front of the load, which may overwrite its own index (lwzx r9,r9,r11)
                    out.insert(len(out) - 1, new)
                else:
                    out.append(new)
            done.add(at)
    return '\n'.join(out)


TUNE = re.compile(r'^(\t*REX_PF_(LINES|AHEAD|LIST|LOG|LOGAT|ARRAY|REL|VIA|PATH2|PATH3)\(.*?, 0x([0-9A-F]{8})u, )[^()]*\);\s*$')


def retune(gen, rules):
    """The numbers of the rules changed in code that is already processed (the copies too): a rule's statements get the
    rule's new offsets, or go when the rule is gone. A new address needs the whole of tools/post_codegen.py."""
    seen, changed = set(), 0
    for path in sorted(glob.glob(os.path.join(gen, '*_recomp.*.cpp'))) + sorted(glob.glob(os.path.join(gen, 'hot', 'n_*.h'))):
        old = open(path, encoding='utf-8', newline='').read()
        if 'REX_PF_' not in old:
            continue
        out = []
        for l in old.split('\n'):
            m = TUNE.match(l)
            if m:
                at = int(m.group(3), 16)
                seen.add(at)
                num = [n for k, n in rules.get(at, ()) if k.upper() == m.group(2)]
                if not num:
                    continue
                l = m.group(1) + ', '.join(map(spell, num[0])) + ');'
            out.append(l)
        new = '\n'.join(out)
        if new != old:
            open(path, 'w', encoding='utf-8', newline='').write(new)
            changed += 1
    write_pch(gen, block(rules))
    more = sorted(set(rules) - seen)
    print('prefetch_ahead: %d rules\' statements set in %d files%s' % (
        len(set(rules) & seen), changed, '; not there yet (run post_codegen.py): ' + ', '.join('%08X' % x for x in more) if more else ''))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gen', required=True)
    ap.add_argument('--rules', default=RULES)
    ap.add_argument('--restore', action='store_true')
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--retune', action='store_true', help="change the rules' numbers in processed code")
    a = ap.parse_args()
    if a.retune:
        return retune(a.gen, load_rules(a.rules))
    off = a.restore or os.environ.get('RENUT_PREFETCH_AHEAD', '1') == '0' or not os.path.isfile(a.rules)
    rules, done = {} if off else load_rules(a.rules), set()
    for path in sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp'))):
        old = open(path, encoding='utf-8', newline='').read()
        if off and 'REX_PF_' not in old:
            continue
        new = one(old, rules, done, off)
        if new != old and not a.check:
            open(path, 'w', encoding='utf-8', newline='').write(new)
    write_pch(a.gen, '' if a.restore else block(rules), a.check)
    gone = sorted(set(rules) - done)
    if gone:
        print('prefetch_ahead: no plain load (a 32-bit one, but for ahead) at ' + ', '.join('%08X' % x for x in gone))
    print('prefetch_ahead: %s' % ('restored' if a.restore else 'no rules' if off else '%d rules in' % len(done)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
