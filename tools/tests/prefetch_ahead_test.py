#!/usr/bin/env python3
"""tools/prefetch_ahead.py (game-code ideas 174 to 177): where the statements go, what is refused, that --restore gives the
text back; and the pch's macros compiled and run on this PC: no guest byte is written, the look-ahead stays on mapped
memory.
  python tools/tests/prefetch_ahead_test.py"""
import os
import shutil
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import prefetch_ahead as pa  # noqa: E402

CLANG = 'C:/devkitPro/msys2/clang64/bin/clang++.exe' if os.name == 'nt' else (shutil.which('clang++') or shutil.which('g++') or 'g++')
TEXT = '''DEFINE_REX_FUNC(sub_82000000) {
\tPPCRegister r31{};
\t// mr r31,r3
\tr31.u64 = ctx.r3.u64;
loc_82000004:
\t// lwz r11,16(r31)
\tr11.u64 = REX_LOAD_D_U32(r31.u32, 16);
\t// lwzx r9,r10,r11
\tr9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);
\t// lfs f0,0(r9)
\tf0.f64 = double(REX_LOAD_D_F32(r9.u32, 0));
\t// lwz r31,1500(r31)
\tr31.u64 = REX_LOAD_D_U32(r31.u32, 1500);
\t// bne cr6,0x82000004
\tif (!cr6.eq) goto loc_82000004;
}
'''
bad = []


def check(name, ok):
    print('%-66s %s' % (name, 'ok' if ok else 'WRONG'))
    if not ok:
        bad.append(name)


def rules(text):
    with tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False) as f:
        f.write(text)
    try:
        return pa.load_rules(f.name)
    finally:
        os.unlink(f.name)


done = set()
out = pa.one(TEXT, rules('82000004 lines 64 128\n82000008 array 8 0 64  # an entry two on\n82000010 lines 1840 -1840\n'
                         '8200000C lines 0\n82000010 list 1500 64\n'), done, False)
L = out.split('\n')
check('after its own load, in order', L[L.index('\tr11.u64 = REX_LOAD_D_U32(r31.u32, 16);') + 1] == '\tREX_PF_LINES(r11.u32, 0x82000004u, 64, 128);' and
      L[L.index('\tr9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);') - 1] == '\tREX_PF_ARRAY(r10.u32 + r11.u32, 0x82000008u, 8, 0, 64);' and
      L[L.index('\tr31.u64 = REX_LOAD_D_U32(r31.u32, 1500);') + 1:][:2] == ['\tREX_PF_LINES(r31.u32, 0x82000010u, 1840, -1840);',
                                                                         '\tREX_PF_LIST(r31.u32, 0x82000010u, 1500, 64);'])
L2 = pa.one(TEXT.replace('r9.', 'll_r9.'), rules('82000008 lines 64\n'), set(), False)
check('a load into a loop local', 'REX_PF_LINES(ll_r9.u32, 0x82000008u, 64);' in L2)
check('a rule at anything but a 32-bit integer load is left out', 0x8200000C not in done and len(done) == 3)
check('restored to the byte', pa.one(out, {}, set(), True) == TEXT)
# a jump table (four words without comments) before the label, and a function under another name after the end
TABLE = '''DEFINE_REX_FUNC(sub_82000000) {
\t// bctr 
\tswitch (r11.u32) {
\t}
loc_82000014:
\t// lwz r11,16(r31)
\tr11.u64 = REX_LOAD_D_U32(r31.u32, 16);
}

DEFINE_REX_FUNC(ieee_sub_82000100) {
\t// lwz r9,0(r3)
\tr9.u64 = REX_LOAD_D_U32(r3.u32, 0);
}
'''
done = set()
L = pa.one(TABLE, rules('82000004 lines 0\n82000014 lines 0\n82000018 lines 0\n'), done, False).split('\n')
check('the count: right after a jump table, over at the end', done == {0x82000014} and L[7] == '\tREX_PF_LINES(r11.u32, 0x82000014u, 0);')
L = pa.one(TEXT, rules('82000010 array 4 0\n'), set(), False).split('\n')
check('an array whose load overwrites its own address: in front of it',
      L[L.index('\tr31.u64 = REX_LOAD_D_U32(r31.u32, 1500);') - 1] == '\tREX_PF_ARRAY(r31.u32 + 1500, 0x82000010u, 4, 0);')
with tempfile.TemporaryDirectory() as d:
    open(os.path.join(d, 'a_recomp.0.cpp'), 'w', newline='\n').write(out)
    os.mkdir(os.path.join(d, 'hot'))
    open(os.path.join(d, 'hot', 'n_82000000.h'), 'w', newline='\n').write('\tREX_PF_LINES(l_r31.u32, 0x82000010u, 1840, -1840);\n\tREX_PF_ARRAY(ll_r10.u32 + r11.u32, 0x82000008u, 8, 0, 64);\n')
    open(os.path.join(d, 'a_pch.h'), 'w', newline='\n').write('before\n' + pa.block(rules('82000004 lines 64\n')) + 'after\n')
    pa.retune(d, rules('82000010 lines 5 6 7\n82000004 lines 1\n82000010 list 1500 9\n'))
    t = open(os.path.join(d, 'a_recomp.0.cpp')).read() + open(os.path.join(d, 'hot', 'n_82000000.h')).read()
    check('retuned in processed code, the copies too; a rule gone takes its statements along',
          t.count('0x82000010u, 5, 6, 7);') == 2 and '0x82000004u, 1);' in t and '0x82000010u, 1500, 9);' in t and 'ARRAY' not in t)
    p = open(os.path.join(d, 'a_pch.h')).read()
    check('the rules for the hand natives, in their place in the pch', p.startswith('before\n') and p.endswith('after\n') and
          '#define REX_PF_SITE_82000004(p) REX_PF_LINES((p), 0x82000004u, 1)\n' in p and p.count(pa.MARKER) == 1 and
          '#define REX_PF_SITE_82000010(p) REX_PF_LINES((p), 0x82000010u, 5, 6, 7)\n' in p)
L = pa.one(TEXT, rules('82000008 array 8 36\n82000008 via 4 36 0 64\n'), set(), False).split('\n')
i = L.index('\tr9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);')
check('an array and what its entry points to, both in front', L[i - 2:i] == ['\tREX_PF_ARRAY(r10.u32 + r11.u32, 0x82000008u, 8, 36);',
                                                                             '\tREX_PF_VIA(r10.u32 + r11.u32, 0x82000008u, 4, 36, 0, 64);'])
check('restored to the byte, the via too', pa.one('\n'.join(L), {}, set(), True) == TEXT)
L = pa.one(TEXT, rules('82000008 ahead 128\n8200000C ahead 64 -64f\n'), set(), False).split('\n')
check('a walk: in front of any plain load, with its address', '\tREX_PF_AHEAD(r10.u32 + r11.u32, 0x82000008u, 128);' == L[L.index('\tr9.u64 = REX_LOAD_U32(r10.u32 + r11.u32);') - 1] and
      '\tREX_PF_AHEAD(r9.u32 + 0, 0x8200000Cu, 64, REX_PF_FAR - 64);' == L[L.index('\tf0.f64 = double(REX_LOAD_D_F32(r9.u32, 0));') - 1])
check('restored to the byte, the walk too', pa.one('\n'.join(L), {}, set(), True) == TEXT)
L = pa.one(TEXT, rules('82000010 lines 64 1840f -128f\n'), set(), False)
check('lines into the L2 only', 'REX_PF_LINES(r31.u32, 0x82000010u, 64, REX_PF_FAR + 1840, REX_PF_FAR - 128);' in L and pa.one(L, {}, set(), True) == TEXT)
L = pa.one(TEXT, rules('82000008 path2 4 12 20 0 64f\n82000008 path3 4 12 20 4 16\n'), set(), False)
check('paths, in front of the load', 'REX_PF_PATH2(r10.u32 + r11.u32, 0x82000008u, 4, 12, 20, 0, REX_PF_FAR + 64);' in L and 'REX_PF_PATH3(r10.u32 + r11.u32, 0x82000008u, 4, 12, 20, 4, 16);' in L and
      pa.one(L, {}, set(), True) == TEXT)
L = pa.one(TEXT, rules('82000004 log 2 11 0 64\n82000008 log 16 10 0f\n'), set(), False)
M = L.split('\n')
check('a log, behind its load', M[M.index('\tr11.u64 = REX_LOAD_D_U32(r31.u32, 16);') + 1] == '\tREX_PF_LOG(r11.u32, 0x82000004u, 2, 11, 0, 64);' and
      'REX_PF_LOG(r9.u32, 0x82000008u, 16, 10, REX_PF_FAR + 0);' in L and pa.one(L, {}, set(), True) == TEXT)
L = pa.one(TEXT, rules('82000004 logat 2 11 0\n8200000C logat 4 9 0f\n'), set(), False)
M = L.split('\n')
check('a log of addresses, in front of any plain load', M[M.index('\tr11.u64 = REX_LOAD_D_U32(r31.u32, 16);') - 1] == '\tREX_PF_LOGAT(r31.u32 + 16, 0x82000004u, 2, 11, 0);' and
      M[M.index('\tf0.f64 = double(REX_LOAD_D_F32(r9.u32, 0));') - 1] == '\tREX_PF_LOGAT(r9.u32 + 0, 0x8200000Cu, 4, 9, REX_PF_FAR + 0);' and pa.one(L, {}, set(), True) == TEXT)
t = pa.block(rules('82000004 log 2 11 0\n82000004 lines 64\n'))
check('it is in the pch, only where rules are on', '#if defined(RENUT_PREFETCH_AHEAD)\ninline constinit RexPfLog<11> rex_pf_log_0x82000004u;\n#endif\n' in t)
# pgr4-nx: a word that a base is added to before it is an address
SUMS = '''DEFINE_REX_FUNC(sub_82001000) {
loc_82001000:
\t// lwz r11,20(r29)
\tr11.u64 = REX_LOAD_D_U32(r29.u32, 20);
\t// lwz r10,0(r28)
\tctx.r10.u64 = REX_LOAD_D_U32(r28.u32, 0);
\t// add r3,r11,r10
\tctx.r3.u64 = r11.u64 + ctx.r10.u64;
\t// lwz r11,4(r3)
\tr11.u64 = REX_LOAD_D_U32(ctx.r3.u32, 4);
\t// lwz r9,8(r28)
\tctx.r9.u64 = REX_LOAD_D_U32(r28.u32, 8);
\t// rlwinm r9,r9,4,0,27
\tctx.r9.u64 = __builtin_rotateleft64(ctx.r9.u32 | (ctx.r9.u64 << 32), 4) & 0xFFFFFFF0;
\t// add r8,r9,r30
\tctx.r8.u64 = ctx.r9.u64 + r30.u64;
\t// stfs f0,12(r8)
\tREX_STORE_D_F32(ctx.r8.u32, 12, f0.f64);
\t// lwz r7,0(r28)
\tctx.r7.u64 = REX_LOAD_D_U32(r28.u32, 0);
\t// lwz r6,4(r28)
\tctx.r6.u64 = REX_LOAD_D_U32(r28.u32, 4);
\t// mr r6,r5
\tctx.r6.u64 = ctx.r5.u64;
\t// add r4,r6,r7
\tctx.r4.u64 = ctx.r6.u64 + ctx.r7.u64;
\t// lwz r4,0(r4)
\tctx.r4.u64 = REX_LOAD_D_U32(ctx.r4.u32, 0);
\t// lwz r7,0(r28)
\tctx.r7.u64 = REX_LOAD_D_U32(r28.u32, 0);
\t// bl 0x82002000
\tsub_82002000(ctx, base);
\t// add r4,r6,r7
\tctx.r4.u64 = ctx.r6.u64 + ctx.r7.u64;
\t// lwz r4,0(r4)
\tctx.r4.u64 = REX_LOAD_D_U32(ctx.r4.u32, 0);
}
'''
found = pa.relative(SUMS.split('\n'))
check('sums: the word, where its address is used, the shift, the base', found == {0x82001004: (0x8200100C, 4, 0, 'r11'), 0x82001010: (0x8200101C, 12, 4, 'r30')})
check('sums: none whose base changes on the way, none over a call', 0x82001020 not in found and 0x82001024 not in found and 0x82001034 not in found)
KEEP = SUMS.split('\tbl')[0].split('\t// lwz r9,8(r28)')[0]
for name, more in (('an access that moves the base', '\t// lwzu r6,4(r11)\n\tr6.u64 = 0;\n'), ('a store that moves the base', '\t// stwux r6,r11,r5\n\tr6.u64 = 0;\n'),
                   ('the base written under its C++ name', '\tr11.u64 = ctx.r11.u64;\n')):
    T = KEEP.replace('\t// add r3,r11,r10\n', more + '\t// add r3,r11,r10\n')
    check('sums: none over ' + name, T != KEEP and pa.relative(KEEP.split('\n')) != {} and pa.relative(T.split('\n')) == {})
T = KEEP.replace('\t// lwz r11,4(r3)\n', '\t// lwzu r6,4(r3)\n\tr6.u64 = 0;\n\t// lwz r11,4(r3)\n')
check('sums: not the second access, after the sum has moved', pa.relative(T.split('\n')) == {})
done = set()
check('a word without a sum gets nothing and is named', pa.one(SUMS, rules('82001020 rel 8 0\n'), done, False) == SUMS and not done)
done = set()
L = pa.one(SUMS, rules('82001004 rel 8 16f 64\n82001010 rel -4 0\n82001020 rel 8 0\n'), done, False)
M = L.split('\n')
check('a sum: in front of the load, with its base', M[M.index('\tctx.r10.u64 = REX_LOAD_D_U32(r28.u32, 0);') - 1] == '\tREX_PF_REL(r28.u32 + 0, r11.u32, 0, 0x82001004u, 8, REX_PF_FAR + 16, 64);' and
      M[M.index('\tctx.r9.u64 = REX_LOAD_D_U32(r28.u32, 8);') - 1] == '\tREX_PF_REL(r28.u32 + 8, r30.u32, 4, 0x82001010u, -4, 0);' and
      done == {0x82001004, 0x82001010} and L.count('REX_PF_REL(') == 2 and pa.one(L, {}, set(), True) == SUMS)
M = pa.TUNE.match('\tREX_PF_REL(r28.u32 + 0, r11.u32, 0, 0x82001004u, 8, REX_PF_FAR + 16, 64);')
check('a sum can be retuned', M and M.group(2) == 'REL' and M.group(3) == '82001004')
for wrong in ('82000004 log 17 10 0', '82000004 log 0 10 0', '82000004 log 2 17 0', '82000004 log 2 5 0', '82000004 log 2 10', '82000004 log 2f 10 0', '82000004 log 2 10 0\n82000004 log 1 10 0', '82000004 log 2 10 0\n82000004 logat 1 10 0', '82000004 path2 4 12 20', '82000004 array 8f 64', '82000004 lines 64g', '82000004 via 4 36', '82000004 line 64', '82000004 lines', 'zz lines 4', '82000004 jump 2 12 0', '82000004 list 1500', '82000004 lines 70000'):
    try:
        rules(wrong)
        check('refused: ' + wrong, False)
    except SystemExit:
        check('refused: ' + wrong.replace('\n', ' and '), True)

TEST = '''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <sys/mman.h>
typedef uint64_t u64; typedef uint32_t u32; typedef uint8_t u8;
static long g_pf = 0; static std::vector<uint64_t> g_at; static std::vector<int> g_to;
static const uint8_t* g_base;
#define __builtin_prefetch(p, w, to) (++g_pf, g_at.push_back((const uint8_t*)(p) - g_base), g_to.push_back(to))
#define REX_RAW_ADDR(x) (base + (u32)(x))
#define REX_LOAD_U32(ea) __builtin_bswap32(*(const volatile u32*)REX_RAW_ADDR(ea))
#define RENUT_PREFETCH_AHEAD 1
#define REX_PF_PEEK_PLAIN 1
%s
int main() { return Main(); }
'''
CODE = pa.block(rules('82000004 lines 64 128\n82000010 log 2 8 0 64\n82000014 log 1 6 0\n')) + '''
static void Put(uint8_t* base, u32 a, u32 v) { v = __builtin_bswap32(v); std::memcpy(base + a, &v, 4); }
static int Main() {
  int bad = 0;
  auto expect = [&](const char* what, bool ok) { std::printf("%-66s %s\\\\n", what, ok ? "ok" : "WRONG"); bad += !ok; };
  uint8_t* base = GuestSpace();      // 4 GB of addresses, two pages of them there: 0xA0000000 and 0x40000000
  g_base = base;
  const u32 P = 0xA0000000u;
  REX_PF_LINES(P, 1u, 64, 1840, -128);
  expect("lines: three prefetches where asked", g_at == std::vector<uint64_t>({P + 64ull, P + 1840ull, P - 128ull}));
  g_at.clear();
  g_to.clear();
  REX_PF_LINES(P, 1u, 64, REX_PF_FAR + 1840, REX_PF_FAR - 128);
  expect("lines: the L1, the L2, the L2", g_at == std::vector<uint64_t>({P + 64ull, P + 1840ull, P - 128ull}) && g_to == std::vector<int>({3, 2, 2}));
  g_at.clear();
  {                                          // what came after: written down in one round, told in the next ones
    std::vector<u32> way(97);
    for (u32 k = 0; k < 97; ++k) way[k] = 0x40000000u + 64 * ((k * k * 7 + 3 * k) % 89);     // many come twice
    long right = 0, told = 0;
    const auto round = [&](const std::vector<u32>& now, bool count) {
      for (size_t k = 0; k < now.size(); ++k) {
        g_at.clear();
        REX_PF_LOG(now[k], 0x82000010u, 2, 8, 0, 64);
        if (count && k + 2 < now.size()) ++told, right += g_at.size() == 2 && g_at[0] == now[k + 2] && g_at[1] == g_at[0] + 64;
      }
    };
    round(way, false);
    round(way, true);
    expect("log: the second round told, two visits ahead", told == 95 && right >= 85);       // its place is found within eight visits
    for (int k = 0; k < 20; ++k) round(way, false);
    right = told = 0;
    round(way, true);
    expect("log: and round after round, across its end", right == 95);
    std::vector<u32> less = way;
    less.erase(less.begin() + 40, less.begin() + 43);              // three objects gone, one new, then half a round left out
    less.insert(less.begin() + 60, 0x40008000u);
    right = told = 0;
    round(less, true);
    expect("log: three gone and a new one: most of the rest told", right >= 85);
    round(way, false);
    round(std::vector<u32>(way.begin() + 48, way.end()), false);
    right = told = 0;
    round(way, true);
    std::printf("  (%ld of 95 right)\\n", right);
    expect("log: found again after half a round was left out", right >= 70);
    for (u32 i = 0, x = 1; i < 400000; ++i) {                      // whatever comes: no place outside the log (the sanitizer looks)
      x = x * 1664525u + 1013904223u;
      REX_PF_LOG(i & 1 ? x : x >> 28, 0x82000014u, 1, 6, 0);
    }
    rex_pf_log_0x82000014u.w = 5, rex_pf_log_0x82000014u.r = 0xFFFFFFF0u;      // as two threads at once could leave it
    for (u32 i = 0; i < 200; ++i) REX_PF_LOG(way[i % 97], 0x82000014u, 1, 6, 0);
    expect("log: any pointers, any state", rex_pf_log_0x82000014u.w == 205);
    g_at.clear();
  }
  Put(base, P + 16, 0x40001000u);
  REX_PF_SITE_82000004(P);
  expect("a rule's own macro", g_at == std::vector<uint64_t>({P + 64ull, P + 128ull}));
  g_at.clear();
  REX_PF_LIST(P, 1u, 16, 0, 64);
  expect("list: the next node's lines", g_at == std::vector<uint64_t>({0x40001000ull, 0x40001040ull}));
  g_at.clear();
  REX_PF_LIST(0x50000000u, 1u, 16, 0);       // not there: reading its link would fault
  REX_PF_LIST(0u, 1u, 16, 0);
  REX_PF_LIST(0xFFE2C3A0u, 1u, 16, 0);       // behind the last physical view's end: never there
  REX_PF_LIST(0xFFD00000u, 1u, 16, 0);
  REX_PF_LIST(P + 2, 1u, 16, 0);             // no object lies there
  expect("list: no link read outside the physical ranges, or off a word", g_at.empty());
  Put(base, P + 8, 0x40002000u);
  REX_PF_ARRAY(P, 1u, 8, 0);
  expect("array: the entry further on", g_at == std::vector<uint64_t>({0x40002000ull}));
  g_at.clear();
  REX_PF_ARRAY(P + 0xFFC, 1u, 8, 0);         // the entry lies on the next page, which is not there
  REX_PF_ARRAY(P, 1u, (u32)-4, 0);
  expect("array: nothing read off the page", g_at.empty());
  Put(base, P + 8, 0x120u);                  // pgr4-nx: a word that is none before its base is added
  REX_PF_REL(P, 0x40002000u, 0, 1u, 8, 0, 64);
  REX_PF_REL(P, 0x40002000u, 4, 1u, 8, 4);
  REX_PF_REL(P + 0xFFC, 0x40002000u, 0, 1u, 8, 0);
  expect("rel: base and word, shifted; nothing read off the page", g_at == std::vector<uint64_t>({0x40002120ull, 0x40002160ull, 0x40003204ull}));
  g_at.clear();
  Put(base, P + 8, P + 0x100);
  Put(base, P + 0x124, 0x40003000u);
  REX_PF_VIA(P, 1u, 8, 0x24, 0, 64);
  expect("via: what the next entry's field points to", g_at == std::vector<uint64_t>({0x40003000ull, 0x40003040ull}));
  g_at.clear();
  Put(base, P + 8, 0x50000000u);              // an entry that is not there, and one past the page
  REX_PF_VIA(P, 1u, 8, 0x24, 0);
  Put(base, P + 8, 0xFFE2C3A2u);              // what build B7 met (2026-12-13)
  REX_PF_VIA(P, 1u, 8, 28, 12);
  REX_PF_VIA(P + 0xFFC, 1u, 8, 0x24, 0);
  expect("via: nothing read that may not be there", g_at.empty());
  Put(base, P + 8, P + 0x100);                // the entry, its pointer at 12, that one's at 20, that one's at 4
  Put(base, P + 0x10C, P + 0x200);
  Put(base, P + 0x214, P + 0x300);
  Put(base, P + 0x304, 0x40004000u);
  REX_PF_PATH2(P, 1u, 8, 12, 20, 0, REX_PF_FAR + 64);
  expect("path2: two pointers along", g_at == std::vector<uint64_t>({P + 0x300ull, P + 0x340ull}));
  g_at.clear();
  REX_PF_PATH3(P, 1u, 8, 12, 20, 4, 16);
  expect("path3: three", g_at == std::vector<uint64_t>({0x40004010ull}));
  g_at.clear();
  Put(base, P + 0x10C, 0xFFE2C3A0u);          // a guess on the way that is none
  REX_PF_PATH2(P, 1u, 8, 12, 20, 0);
  REX_PF_PATH3(P, 1u, 8, 12, 20, 4, 0);
  expect("paths: they end where a pointer is none", g_at.empty());
  return bad;
}
'''
GUEST = '''
#undef __builtin_prefetch
static uint8_t* GuestSpace();
'''
import shutil
with tempfile.TemporaryDirectory() as d:
    if os.name == 'nt':
        src = (TEST % '').replace('#include <sys/mman.h>\n', '#define WIN32_LEAN_AND_MEAN\n#define NOMINMAX\n#include <windows.h>\n')
        guest = '''static uint8_t* GuestSpace() {
  uint8_t* b = (uint8_t*)VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS);
  if (!b || !VirtualAlloc(b + 0xA0000000ull, 0x1000, MEM_COMMIT, PAGE_READWRITE) || !VirtualAlloc(b + 0x40000000ull, 0x1000, MEM_COMMIT, PAGE_READWRITE)) std::exit(9);
  return b;
}
'''
    else:
        src = TEST % ''
        guest = '''static uint8_t* GuestSpace() {
  uint8_t* b = (uint8_t*)mmap(nullptr, 0x100000000ull, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (b == MAP_FAILED || mprotect(b + 0xA0000000ull, 0x1000, PROT_READ | PROT_WRITE) != 0 || mprotect(b + 0x40000000ull, 0x1000, PROT_READ | PROT_WRITE) != 0) std::exit(9);
  return b;
}
'''
    head, tail = src.split('int main()')
    exe = os.path.join(d, 't.exe' if os.name == 'nt' else 't')
    open(os.path.join(d, 't.cpp'), 'w').write('#include <cstdlib>\n' + head + guest + CODE.replace('\\\\n', '\\n') + 'int main()' + tail)
    r = subprocess.run([CLANG, '-std=c++23', '-O2', '-Wno-builtin-macro-redefined', os.path.join(d, 't.cpp'), '-o', exe], capture_output=True, text=True)
    if r.returncode:
        print(r.stderr[:3000])
    check('the macros compile', r.returncode == 0)
    if r.returncode == 0:
        env = dict(os.environ, PATH=os.path.dirname(CLANG) + os.pathsep + os.environ['PATH'])
        r = subprocess.run([exe], capture_output=True, text=True, env=env)
        print(r.stdout, end='')
        check('no fault, every case as expected', r.returncode == 0)
print('FAIL: ' + ', '.join(bad) if bad else 'PASS')
sys.exit(bool(bad))
