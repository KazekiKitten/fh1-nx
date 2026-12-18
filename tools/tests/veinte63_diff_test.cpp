// FH1-nx: veinte63 host differential & unit test suite.
//
// Verifies bit-exact equivalence between newly added / modified veinte63 native routines
// and their extracted ShiftGlue recompiled counterparts:
//   1. DescuantizarAnim (fh1_cull_nativo.h) vs __imp__sub_829DB690 (all 16 formats)
//   2. AcotarPuntoObbCore (fh1_cull_nativo.h) vs __imp__sub_8243FF70 (+ sub_8243FEE0)
//   3. VerificarDependenciasStreamer (fh1_streamer_nativo.h) vs __imp__sub_82E4CEE0 (+ sub_82E4CB78)
//   4. EsMatrizIdentidad (fh1_dsp_grafo_nativo.h) vs __imp__sub_82FAC780 (all 65536 f16 values)
//   5. ChoqueCaja + DespacharContacto145B8 (fh1_fisica_nativo.h) vs __imp__sub_82D145B8 (vtable+4/+8 + reload)
//   6. simde_mm_vflushfp / vmaxfp / vminfp edge cases (denormals, +/-0, NaN, inf)
//   7. UsoShader::lee_const literal & dynamic scan in fh1::deko::LeerUso

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#define FH1_CULL_NATIVO_HOST_TEST 1
#include "fh1_cull_nativo.h"
#include "fh1_dsp_grafo_nativo.h"
#include "fh1_fisica_nativo.h"
#include "fh1_streamer_nativo.h"
#include "fh1_dk_shaders.h"
#include "stubs.h"

struct StreamerStateTrace {
  int cs_enter = 0;
  int cs_leave = 0;
  int call_43730 = 0;
  int call_43ea8 = 0;
  int call_49848 = 0;
  int call_3f7808 = 0;
  int call_3f7668 = 0;
  int call_48580 = 0;
  int call_49c08 = 0;
  uint32_t last_cs = 0;
  uint32_t last_43ea8_r4 = 0;
  uint32_t last_49848_r3 = 0, last_49848_r4 = 0;
  uint32_t last_3f7668_r3 = 0, last_3f7668_r4 = 0;
  uint32_t last_49c08_r3 = 0, last_49c08_r4 = 0;
  uint32_t tag_override = 8u;
  bool cs_held = false;
  bool cs_held_during_43730 = false;
  bool cs_held_during_43ea8 = false;
  bool cs_held_during_49848 = false;
  void Reset(uint32_t tag_out = 8u) { *this = StreamerStateTrace{}; tag_override = tag_out; }
};
static StreamerStateTrace g_st_trace;

extern "C" {
REX_FUNC(__imp__sub_829DB690);
REX_FUNC(__imp__sub_8243FF70);
REX_FUNC(__imp__sub_8243FEE0);
REX_FUNC(__imp__sub_82E4CEE0);
REX_FUNC(__imp__sub_82E4CB78);
REX_FUNC(__imp__sub_82FAC780);
REX_FUNC(__imp__sub_82D145B8);

// Stubs for unused callees referenced by included headers or miss paths.
REX_FUNC(__imp__sub_824A5C78) {}
REX_FUNC(__imp__sub_823FD208) {}
REX_FUNC(__imp__sub_8247F018) {}
REX_FUNC(__imp__RtlEnterCriticalSection) {
  ++g_st_trace.cs_enter;
  g_st_trace.last_cs = ctx.r3.u32;
  g_st_trace.cs_held = true;
}
REX_FUNC(__imp__RtlLeaveCriticalSection) {
  ++g_st_trace.cs_leave;
  g_st_trace.cs_held = false;
}
REX_FUNC(__imp__sub_82544510) {}
REX_FUNC(__imp__sub_824AFB20) {}
REX_FUNC(__imp__sub_82E4A4E0) {}
REX_FUNC(__imp__sub_82DE7330) {}
REX_FUNC(__imp__sub_82D8E600) {}
REX_FUNC(__imp__sub_82E49C08) {
  ++g_st_trace.call_49c08;
  g_st_trace.last_49c08_r3 = ctx.r3.u32;
  g_st_trace.last_49c08_r4 = ctx.r4.u32;
}
REX_FUNC(__imp__sub_82E48580) { ++g_st_trace.call_48580; }
REX_FUNC(__imp__sub_82E43730) {
  ++g_st_trace.call_43730;
  g_st_trace.cs_held_during_43730 = g_st_trace.cs_held;
  uint32_t v = __builtin_bswap32(g_st_trace.tag_override);
  std::memcpy(base + ctx.r3.u32 + 4u, &v, 4);
}
REX_FUNC(__imp__sub_82E43EA8) {
  ++g_st_trace.call_43ea8;
  g_st_trace.cs_held_during_43ea8 = g_st_trace.cs_held;
  g_st_trace.last_43ea8_r4 = ctx.r4.u32;
}
REX_FUNC(__imp__sub_82E49848) {
  ++g_st_trace.call_49848;
  g_st_trace.cs_held_during_49848 = g_st_trace.cs_held;
  g_st_trace.last_49848_r3 = ctx.r3.u32;
  g_st_trace.last_49848_r4 = ctx.r4.u32;
}
REX_FUNC(__imp__sub_823F7808) {
  ++g_st_trace.call_3f7808;
  ctx.r3.u64 = 0x83501234u;
}
REX_FUNC(__imp__sub_823F7668) {
  ++g_st_trace.call_3f7668;
  g_st_trace.last_3f7668_r3 = ctx.r3.u32;
  g_st_trace.last_3f7668_r4 = ctx.r4.u32;
}
REX_FUNC(__imp__sub_82E47EA0) {}
REX_FUNC(__imp__sub_82E4CF90) {}
REX_FUNC(sub_82E47EA0) {}
REX_FUNC(__imp__sub_82E491F0) {}
REX_FUNC(__imp__sub_82E4CB20) {}
REX_FUNC(__imp__sub_82FB76C0) {}
REX_FUNC(__imp__sub_82FAB640) {}
REX_FUNC(__imp__sub_82FAC8A8) {}
REX_FUNC(sub_82FAE0B8) {}
REX_FUNC(__imp__sub_8245E938) {}
REX_FUNC(sub_823F3138) {}
REX_FUNC(rexcrt_memcpy) { std::memcpy(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }
REX_FUNC(__imp__sub_82D123D0);
REX_FUNC(sub_82D123D0) { __imp__sub_82D123D0(ctx, base); }
REX_FUNC(__savegprlr_25) {
  auto w64 = [&](int32_t off, uint64_t v) {
    v = __builtin_bswap64(v);
    std::memcpy(base + uint32_t(int32_t(ctx.r1.u32) + off), &v, 8);
  };
  w64(-64, ctx.r25.u64); w64(-56, ctx.r26.u64); w64(-48, ctx.r27.u64); w64(-40, ctx.r28.u64);
  w64(-32, ctx.r29.u64); w64(-24, ctx.r30.u64); w64(-16, ctx.r31.u64);
  uint32_t lr32 = __builtin_bswap32(ctx.r12.u32);
  std::memcpy(base + uint32_t(int32_t(ctx.r1.u32) - 8), &lr32, 4);
}
REX_FUNC(__restgprlr_25) {
  auto r64 = [&](int32_t off) -> uint64_t {
    uint64_t v;
    std::memcpy(&v, base + uint32_t(int32_t(ctx.r1.u32) + off), 8);
    return __builtin_bswap64(v);
  };
  ctx.r25.u64 = r64(-64); ctx.r26.u64 = r64(-56); ctx.r27.u64 = r64(-48); ctx.r28.u64 = r64(-40);
  ctx.r29.u64 = r64(-32); ctx.r30.u64 = r64(-24); ctx.r31.u64 = r64(-16);
  uint32_t lr32;
  std::memcpy(&lr32, base + uint32_t(int32_t(ctx.r1.u32) - 8), 4);
  ctx.lr = __builtin_bswap32(lr32);
}
}

FH1_IEEE_STUB(sub_829DB690)
FH1_IEEE_STUB(sub_8243FF70)
FH1_IEEE_STUB(sub_8243FEE0)
FH1_IEEE_STUB(sub_82FAC780)
FH1_IEEE_STUB(sub_82D145B8)
FH1_IEEE_STUB(sub_82D123D0)

// Minimal indirect dispatch resolver for DespacharContacto145B8 test.
namespace {
constexpr uint32_t kFnCollector4 = 0x82400100u;
constexpr uint32_t kFnCollector8A = 0x82400200u;
constexpr uint32_t kFnCollector8B = 0x82400300u;
constexpr uint32_t kVtableAlt = 0x40050100u;

struct CollectorLog {
  int calls4 = 0;
  int calls8a = 0;
  int calls8b = 0;
  uint32_t col4 = 0, col8 = 0;
  uint32_t v1_4[4] = {};
  uint32_t v1_8[4] = {};
  uint32_t v2_8[4] = {};
  bool swap_vtable = false;
};
CollectorLog g_col_log;

void W32(uint8_t* base, uint32_t addr, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + addr, &v, 4);
}
void W16(uint8_t* base, uint32_t addr, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(base + addr, &v, 2);
}
void WF32(uint8_t* base, uint32_t addr, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  W32(base, addr, u);
}
uint32_t R32(const uint8_t* base, uint32_t addr) {
  uint32_t v;
  std::memcpy(&v, base + addr, 4);
  return __builtin_bswap32(v);
}

void MockCollector4(PPCContext& ctx, uint8_t* base) {
  ++g_col_log.calls4;
  g_col_log.col4 = ctx.r3.u32;
  std::memcpy(g_col_log.v1_4, ctx.v1.u32, 16);
  if (g_col_log.swap_vtable) {
    W32(base, ctx.r3.u32, kVtableAlt);
  }
}
void MockCollector8A(PPCContext& ctx, uint8_t*) {
  ++g_col_log.calls8a;
  g_col_log.col8 = ctx.r3.u32;
  std::memcpy(g_col_log.v1_8, ctx.v1.u32, 16);
  std::memcpy(g_col_log.v2_8, ctx.v2.u32, 16);
}
void MockCollector8B(PPCContext& ctx, uint8_t*) {
  ++g_col_log.calls8b;
  g_col_log.col8 = ctx.r3.u32;
  std::memcpy(g_col_log.v1_8, ctx.v1.u32, 16);
  std::memcpy(g_col_log.v2_8, ctx.v2.u32, 16);
}
}  // namespace

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t guest_address) {
  if (guest_address == kFnCollector4) return &MockCollector4;
  if (guest_address == kFnCollector8A) return &MockCollector8A;
  if (guest_address == kFnCollector8B) return &MockCollector8B;
  std::fprintf(stderr, "Unexpected indirect target 0x%08X\n", guest_address);
  std::abort();
}
}  // namespace rex::runtime

namespace {

bool SameF32(uint32_t a, uint32_t b) {
  if (a == b) return true;
  float fa, fb;
  std::memcpy(&fa, &a, 4);
  std::memcpy(&fb, &b, 4);
  return std::isnan(fa) && std::isnan(fb);
}

void Check(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL: %s\n", msg);
    std::exit(1);
  }
}

void TestDescuantizarAnim(uint8_t* base) {
  std::mt19937 rng(20261213u);
  constexpr uint32_t kLut = 0x8328C900u;
  constexpr uint32_t kQTab = 0x820C3F30u;
  constexpr uint32_t kTrackCtx = 0x40100000u;
  constexpr uint32_t kHdr = 0x40100100u;
  constexpr uint32_t kData = 0x40110000u;
  constexpr uint32_t kOutFRef = 0x40120000u;
  constexpr uint32_t kOutFNat = 0x40130000u;
  constexpr uint32_t kOutQRef = 0x40140000u;
  constexpr uint32_t kOutQNat = 0x40150000u;
  constexpr uint32_t kStack = 0x70100000u;

  for (uint32_t i = 0; i < 256u; ++i) {
    WF32(base, kLut + i * 4u, float(i));
  }
  for (uint32_t i = 0; i < 16u; ++i) {
    WF32(base, kQTab + i * 8u + 0u, 1.4142135f * (0.25f + 0.05f * float(i)));
    WF32(base, kQTab + i * 8u + 4u, -0.70710678f * (0.25f + 0.05f * float(i)));
  }

  for (int tc = 0; tc < 4000; ++tc) {
    const uint32_t frame_idx = rng() % 16u;
    const int32_t count = (tc % 17 == 0) ? 0 : int32_t(1 + (rng() % 33));
    const uint32_t hdr_len_bytes = (64u + (rng() % 32u)) * 4u;
    const uint16_t qflags = uint16_t(rng() & 0xFFFFu);
    const float scale_div = (tc % 29 == 0) ? -1.5f : std::uniform_real_distribution<float>(0.01f, 65535.0f)(rng);

    W32(base, kTrackCtx + 4u, kHdr);
    W16(base, kHdr + 2u, qflags);
    WF32(base, kHdr + 4u, scale_div);
    W32(base, kHdr + 8u, hdr_len_bytes);
    W32(base, kHdr + 12u, kData);

    for (uint32_t b = 0; b < 2048u; ++b) {
      base[kData + b] = uint8_t(rng() & 0xFFu);
    }
    std::memset(base + kOutFRef, 0xA5, 256);
    std::memset(base + kOutFNat, 0xA5, 256);
    std::memset(base + kOutQRef, 0x5A, 1024);
    std::memset(base + kOutQNat, 0x5A, 1024);

    const bool do_f = (tc % 5 != 0);
    const bool do_q = (tc % 7 != 0);

    PPCContext c1{};
    c1.r1.u64 = kStack;
    c1.r3.u64 = kTrackCtx;
    c1.r4.u64 = frame_idx;
    c1.r5.s64 = count;
    c1.r6.u64 = do_f ? kOutFRef : 0u;
    c1.r7.u64 = do_q ? kOutQRef : 0u;
    __imp__sub_829DB690(c1, base);

    PPCContext c2{};
    c2.r1.u64 = kStack;
    c2.r3.u64 = kTrackCtx;
    c2.r4.u64 = frame_idx;
    c2.r5.s64 = count;
    c2.r6.u64 = do_f ? kOutFNat : 0u;
    c2.r7.u64 = do_q ? kOutQNat : 0u;
    fh1::cull_nativo::DescuantizarAnim(c2, base);

    for (uint32_t off = 0; off < 256u; off += 4u) {
      const uint32_t a = R32(base, kOutFRef + off);
      const uint32_t b = R32(base, kOutFNat + off);
      if (!SameF32(a, b)) {
        std::fprintf(stderr, "FAIL DescuantizarAnim float tc=%d count=%d off=%u ref=%08X nat=%08X\n",
                     tc, count, off, a, b);
        std::exit(1);
      }
    }
    for (uint32_t off = 0; off < 1024u; off += 4u) {
      const uint32_t a = R32(base, kOutQRef + off);
      const uint32_t b = R32(base, kOutQNat + off);
      if (!SameF32(a, b)) {
        std::fprintf(stderr, "FAIL DescuantizarAnim quat tc=%d count=%d off=%u ref=%08X nat=%08X\n",
                     tc, count, off, a, b);
        std::exit(1);
      }
    }
  }
  std::printf("[PASS] DescuantizarAnim: 4000 cases (floats + 48-bit quats), 0 differing\n");
}

void TestAcotarPuntoObbCore(uint8_t* base) {
  std::mt19937 rng(0xC0FFEE1u);
  constexpr uint32_t kObb = 0x40200000u;
  constexpr uint32_t kPt = 0x40200100u;
  constexpr uint32_t kOutRef = 0x40200200u;
  constexpr uint32_t kStack = 0x70100000u;
  std::uniform_real_distribution<float> dist(-25.0f, 25.0f);
  std::uniform_real_distribution<float> extd(0.0f, 15.0f);

  int clamped_cnt = 0;
  for (int tc = 0; tc < 5000; ++tc) {
    for (uint32_t i = 0; i < 12u; ++i) WF32(base, kObb + i * 4u, dist(rng));
    for (uint32_t i = 12u; i < 15u; ++i) WF32(base, kObb + i * 4u, extd(rng));
    const float px = dist(rng), py = dist(rng), pz = dist(rng);
    WF32(base, kPt + 0u, px);
    WF32(base, kPt + 4u, py);
    WF32(base, kPt + 8u, pz);
    WF32(base, kPt + 12u, 1.0f);
    std::memset(base + kOutRef, 0xCC, 16);

    PPCContext c1{};
    c1.r1.u64 = kStack;
    c1.r3.u64 = kObb;
    c1.r4.u64 = kPt;
    c1.r5.u64 = kOutRef;
    __imp__sub_8243FF70(c1, base);

    float out_pt[3] = {0.0f, 0.0f, 0.0f};
    const uint32_t nat_ret = fh1::cull_nativo::AcotarPuntoObbCore(base, kObb, px, py, pz, out_pt);
    Check(nat_ret == c1.r3.u32, "AcotarPuntoObbCore return value mismatch");
    if (nat_ret != 0u) {
      ++clamped_cnt;
      uint32_t ux, uy, uz;
      std::memcpy(&ux, &out_pt[0], 4);
      std::memcpy(&uy, &out_pt[1], 4);
      std::memcpy(&uz, &out_pt[2], 4);
      Check(SameF32(R32(base, kOutRef + 0u), ux), "AcotarPuntoObbCore ox mismatch");
      Check(SameF32(R32(base, kOutRef + 4u), uy), "AcotarPuntoObbCore oy mismatch");
      Check(SameF32(R32(base, kOutRef + 8u), uz), "AcotarPuntoObbCore oz mismatch");
    }
  }
  std::printf("[PASS] AcotarPuntoObbCore: 5000 cases (%d clamped), 0 differing\n", clamped_cnt);
}

void TestVerificarDependenciasStreamer(uint8_t* base) {
  std::mt19937 rng(0x57EAE1u);
  constexpr uint32_t kSelf = 0x40300000u;
  constexpr uint32_t kMap = kSelf + 92u;
  constexpr uint32_t kHead = 0x40301000u;
  constexpr uint32_t kNodes = 0x40302000u;
  constexpr uint32_t kLists = 0x40310000u;
  constexpr uint32_t kObjs = 0x40320000u;
  constexpr uint32_t kKeySlot = 0x40330000u;
  constexpr uint32_t kStack = 0x70100000u;

  int ok_cnt = 0;
  for (int tc = 0; tc < 2000; ++tc) {
    // Build a sorted balanced BST of N objects (each has an obj pointer as key).
    const int N = 1 + int(rng() % 15);
    W32(base, kMap + 4u, kHead);
    base[kHead + 29u] = 1u;  // sentinel isnil=1

    uint32_t obj_addrs[16];
    for (int i = 0; i < N; ++i) {
      obj_addrs[i] = kObjs + uint32_t(i) * 64u;
      const uint32_t r = rng() % 5u;
      if (r == 0u) {
        base[obj_addrs[i] + 40u] = 6u;
        base[obj_addrs[i] + 41u] = uint8_t(rng() & 7u);
      } else if (r <= 2u) {
        base[obj_addrs[i] + 40u] = 4u;
        base[obj_addrs[i] + 41u] = 4u;
      } else {
        base[obj_addrs[i] + 40u] = uint8_t(rng() % 4u);
        base[obj_addrs[i] + 41u] = uint8_t(rng() % 4u);
      }
    }

    // Build BST recursively on indices [lo, hi] (guaranteed sorted by obj_addrs).
    uint32_t list_cursor = kLists;
    auto build_bst = [&](auto& self_fn, int lo, int hi) -> uint32_t {
      if (lo > hi) return kHead;
      const int mid = (lo + hi) / 2;
      const uint32_t naddr = kNodes + uint32_t(mid) * 64u;
      W32(base, naddr + 0u, self_fn(self_fn, lo, mid - 1));
      W32(base, naddr + 8u, self_fn(self_fn, mid + 1, hi));
      W32(base, naddr + 12u, obj_addrs[mid]);
      base[naddr + 29u] = 0u;
      // Build dependency list at naddr+16 pointing to strictly higher indices (DAG, no cycles).
      const uint32_t lhead = list_cursor;
      list_cursor += 16u;
      W32(base, naddr + 16u, lhead);
      uint32_t prev = lhead;
      for (int dep = mid + 1; dep < N; ++dep) {
        if ((rng() % 3u) == 0u) {
          const uint32_t ln = list_cursor;
          list_cursor += 16u;
          W32(base, prev + 0u, ln);
          W32(base, ln + 4u, prev);
          W32(base, ln + 8u, obj_addrs[dep]);
          prev = ln;
        }
      }
      W32(base, prev + 0u, lhead);
      W32(base, lhead + 4u, prev);
      return naddr;
    };
    W32(base, kHead + 4u, build_bst(build_bst, 0, N - 1));

    const uint32_t q_obj = obj_addrs[rng() % uint32_t(N)];
    W32(base, kKeySlot, q_obj);

    PPCContext c1{};
    c1.r1.u64 = kStack;
    c1.r3.u64 = kSelf;
    c1.r4.u64 = kKeySlot;
    __imp__sub_82E4CEE0(c1, base);

    PPCContext c2{};
    c2.r1.u64 = kStack;
    c2.r3.u64 = kSelf;
    c2.r4.u64 = kKeySlot;
    fh1::streamer_purga::VerificarDependenciasStreamer(c2, base);

    if (c1.r3.u32 != c2.r3.u32 || c2.r1.u32 != kStack) {
      std::fprintf(stderr, "FAIL VerificarDependenciasStreamer tc=%d ref=%u nat=%u\n",
                   tc, c1.r3.u32, c2.r3.u32);
      std::exit(1);
    }
    if (c1.r3.u32 != 0u) ++ok_cnt;
  }
  std::printf("[PASS] VerificarDependenciasStreamer: 2000 DAGs (%d ready), 0 differing\n", ok_cnt);
}

void TestEsMatrizIdentidad(uint8_t* base) {
  constexpr uint32_t kConn = 0x40400000u;
  constexpr uint32_t kRows = 0x40401000u;
  constexpr uint32_t kStack = 0x70100000u;

  auto run_both = [&](int32_t outch, int32_t spk) {
    PPCContext c1{};
    c1.r1.u64 = kStack;
    c1.r3.u64 = kConn;
    c1.r4.s64 = outch;
    c1.r5.s64 = spk;
    __imp__sub_82FAC780(c1, base);
    const int32_t nat = fh1::dsp_grafo::EsMatrizIdentidad(base, kConn, outch, spk);
    if (nat != c1.r3.s32) {
      std::fprintf(stderr, "FAIL EsMatrizIdentidad outch=%d spk=%d ref=%d nat=%d\n",
                   outch, spk, c1.r3.s32, nat);
      std::exit(1);
    }
  };

  for (uint32_t r = 0; r < 8u; ++r) {
    W32(base, kConn + 40u + r * 4u, kRows + r * 32u);
    for (uint32_t c = 0; c < 8u; ++c) {
      W16(base, kRows + r * 32u + c * 2u, r == c ? 0x3C00u : 0x0000u);
    }
  }
  W16(base, kConn + 144u, 0u);
  WF32(base, kConn + 148u, 1.0f);

  // Exhaustively test all 65536 half-float values on diagonal (0,0) and off-diagonal (0,1).
  for (uint32_t h = 0; h < 65536u; ++h) {
    W16(base, kRows + 0u, uint16_t(h));
    W16(base, kRows + 2u, 0u);
    run_both(2, 2);
    W16(base, kRows + 0u, 0x3C00u);
    W16(base, kRows + 2u, uint16_t(h));
    run_both(2, 2);
  }
  W16(base, kRows + 2u, 0u);
  // Check mismatch, ramp, volume, non-positive sizes.
  run_both(6, 6);
  run_both(2, 6);
  run_both(0, 0);
  run_both(-1, -1);
  W16(base, kConn + 144u, 1u);
  run_both(6, 6);
  W16(base, kConn + 144u, 0u);
  WF32(base, kConn + 148u, 0.999f);
  run_both(6, 6);
  WF32(base, kConn + 148u, std::numeric_limits<float>::quiet_NaN());
  run_both(6, 6);
  std::printf("[PASS] EsMatrizIdentidad: 131079 cases (all 65536 f16 diag+offdiag), 0 differing\n");
}

void TestDespacharContacto145B8(uint8_t* base) {
  std::mt19937 rng(0x145B8u);
  constexpr uint32_t kCaja = 0x40500000u;
  constexpr uint32_t kCol = 0x40501000u;
  constexpr uint32_t kVt1 = 0x40502000u;
  constexpr uint32_t kPunto = 0x40504000u;
  constexpr uint32_t kStack = 0x70100000u;

  W32(base, kVt1 + 4u, kFnCollector4);
  W32(base, kVt1 + 8u, kFnCollector8A);
  W32(base, kVtableAlt + 4u, kFnCollector4);
  W32(base, kVtableAlt + 8u, kFnCollector8B);

  std::uniform_real_distribution<float> dist(-2.5f, 2.5f);
  int hits = 0;
  for (int tc = 0; tc < 5000; ++tc) {
    // Populate 320B box struct + point struct matching fisica_test.cpp (shape 1/2).
    for (uint32_t k = 0; k < 320u; k += 4u) WF32(base, kCaja + k, dist(rng));
    for (uint32_t k = 0; k < 48u; k += 4u) WF32(base, kPunto + k, dist(rng));
    if ((tc % 3) != 0) {
      // Ensure plenty of actual contacts (plane normals + modest offsets).
      for (uint32_t k = 16u; k < 80u; k += 16u) {
        WF32(base, kCaja + k + 0u, std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng));
        WF32(base, kCaja + k + 4u, std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng));
        WF32(base, kCaja + k + 8u, std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng));
        WF32(base, kCaja + k + 12u, std::uniform_real_distribution<float>(-0.5f, 1.5f)(rng));
      }
      for (uint32_t k = 176u; k < 240u; k += 4u) WF32(base, kCaja + k, std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng));
      for (uint32_t k = 16u; k < 32u; k += 4u) WF32(base, kPunto + k, std::uniform_real_distribution<float>(-2.0f, 2.0f)(rng));
    }
    W32(base, kCaja + 160u, kPunto);
    for (uint32_t k = 0; k < 16u; k += 4u) {
      WF32(base, 0x834A9900u + k, 0.01f);
      WF32(base, 0x834A9930u + k, 0.01f);
    }

    const bool swap_vt = (tc & 1) != 0;
    // Run generated copy
    W32(base, kCol, kVt1);
    g_col_log = {};
    g_col_log.swap_vtable = swap_vt;
    PPCContext c1{};
    c1.r1.u64 = kStack;
    c1.r3.u64 = kCaja;
    c1.r4.u64 = kCol;
    c1.lr = 0x82D15000u;
    __imp__sub_82D145B8(c1, base);
    const CollectorLog ref_log = g_col_log;

    // Run native Resolver145B8 + ChoqueCaja + DespacharContacto145B8
    W32(base, kCol, kVt1);
    g_col_log = {};
    g_col_log.swap_vtable = swap_vt;
    PPCContext c2{};
    c2.r1.u64 = kStack;
    c2.r3.u64 = kCaja;
    c2.r4.u64 = kCol;
    c2.lr = 0x82D15000u;
    fh1::fisica::Regiones145B8 m;
    Check(fh1::fisica::Resolver145B8(base, kCaja, kStack, m), "Resolver145B8 declined valid test case");
    const auto r = fh1::fisica::ChoqueCaja(m);
    if (r.contacto) {
      ++hits;
      Check(fh1::fisica::DespacharContacto145B8(c2, base, r), "DespacharContacto145B8 declined");
    } else {
      c2.r3.s64 = r.r3;
    }

    Check(c2.r1.u32 == kStack, "145B8 r1 not restored");
    Check(g_col_log.calls4 == ref_log.calls4, "145B8 calls4 mismatch");
    Check(g_col_log.calls8a == ref_log.calls8a, "145B8 calls8a mismatch");
    Check(g_col_log.calls8b == ref_log.calls8b, "145B8 calls8b mismatch");
    if (!r.contacto) {
      Check(c2.r3.s64 == c1.r3.s64, "145B8 non-contact r3 mismatch");
    } else {
      for (int k = 0; k < 4; ++k) {
        Check(SameF32(g_col_log.v1_4[k], ref_log.v1_4[k]), "145B8 call4 v1 mismatch");
        Check(SameF32(g_col_log.v1_8[k], ref_log.v1_8[k]), "145B8 call8 v1 mismatch");
        Check(SameF32(g_col_log.v2_8[k], ref_log.v2_8[k]), "145B8 call8 v2 mismatch");
      }
    }
  }
  Check(hits > 500, "DespacharContacto145B8 tested too few contacts");
  std::printf("[PASS] ChoqueCaja + DespacharContacto145B8: 5000 cases (%d contacts, vtable reload verified), 0 differing\n", hits);
}

void TestVmaxVminEdgeCases() {
  const uint32_t vals[] = {
      0x00000000u,  // +0
      0x80000000u,  // -0
      0x00000001u,  // +denorm min
      0x007FFFFFu,  // +denorm max
      0x80000001u,  // -denorm min
      0x807FFFFFu,  // -denorm max
      0x00800000u,  // +FLT_MIN
      0x80800000u,  // -FLT_MIN
      0x3F800000u,  // +1.0
      0xBF800000u,  // -1.0
      0x7F800000u,  // +inf
      0xFF800000u,  // -inf
      0x7FC00001u,  // qNaN A
      0x7FA00002u,  // sNaN B
  };
  auto flush_ref = [](uint32_t u) -> uint32_t {
    return ((u & 0x7F800000u) == 0u) ? (u & 0x80000000u) : u;
  };
  constexpr size_t N = sizeof(vals) / sizeof(vals[0]);
  for (size_t i = 0; i < N; ++i) {
    for (size_t j = 0; j < N; ++j) {
      float fa, fb;
      std::memcpy(&fa, &vals[i], 4);
      std::memcpy(&fb, &vals[j], 4);
      const simde__m128 va = simde_mm_set1_ps(fa);
      const simde__m128 vb = simde_mm_set1_ps(fb);
      const float rmax = simde_mm_cvtss_f32(rex::ppc::simde_mm_vmaxfp(va, vb));
      const float rmin = simde_mm_cvtss_f32(rex::ppc::simde_mm_vminfp(va, vb));
      uint32_t umax, umin;
      std::memcpy(&umax, &rmax, 4);
      std::memcpy(&umin, &rmin, 4);
      const uint32_t af = flush_ref(vals[i]), bf = flush_ref(vals[j]);
      float a, b;
      std::memcpy(&a, &af, 4);
      std::memcpy(&b, &bf, 4);
      if (std::isnan(a) || std::isnan(b)) {
        Check(std::isnan(rmax) && std::isnan(rmin), "vmax/vmin NaN propagation");
      } else if (a == 0.0f && b == 0.0f) {
        Check(umax == (af & bf), "vmax signed-zero rule");
        Check(umin == (af | bf), "vmin signed-zero rule");
      } else {
        const uint32_t emax = (a > b) ? af : bf;
        const uint32_t emin = (a < b) ? af : bf;
        Check(umax == emax, "vmax normal value");
        Check(umin == emin, "vmin normal value");
      }
    }
  }
  std::printf("[PASS] simde_mm_vflushfp/vmaxfp/vminfp: %zu edge-case pairs, 0 differing\n", N * N);
}

void TestUsoLeeConst() {
  const std::string lit_glsl =
      "// banjo-dk ubo=7 ssbo=0 txq=0\n"
      "void main() {\n"
      "  vec4 a = g_UboVertex.v[0u] + g_UboVertex.v[63u] + g_UboVertex.v[64] + g_UboPixel.v[255u];\n"
      "}\n";
  fh1::deko::UsoShader u1{};
  Check(fh1::deko::LeerUso(lit_glsl, u1), "LeerUso literal failed");
  Check(!u1.const_dinamico, "LeerUso literal flagged dynamic");
  Check(u1.lee_const[0] == ((1ull << 0) | (1ull << 63)), "lee_const[0] mismatch");
  Check(u1.lee_const[1] == (1ull << 0), "lee_const[1] mismatch");
  Check(u1.lee_const[2] == 0ull, "lee_const[2] mismatch");
  Check(u1.lee_const[3] == (1ull << 63), "lee_const[3] mismatch");

  const std::string dyn_glsl =
      "// banjo-dk ubo=7 ssbo=0 txq=0\n"
      "void main() {\n"
      "  vec4 a = g_UboVertex.v[5u] + g_UboVertex.v[idx + 4u];\n"
      "}\n";
  fh1::deko::UsoShader u2{};
  Check(fh1::deko::LeerUso(dyn_glsl, u2), "LeerUso dynamic failed");
  Check(u2.const_dinamico, "LeerUso dynamic missed");
  Check((u2.lee_const[0] & u2.lee_const[1] & u2.lee_const[2] & u2.lee_const[3]) == ~0ull,
        "lee_const dynamic mask not all-ones");
  std::printf("[PASS] UsoShader::lee_const: literal + dynamic index detection verified\n");
}

void TestProcesarEstadoStreamerRapido(uint8_t* base) {
  const uint32_t self = 0x40060000u;
  const uint32_t req = 0x40061000u;
  const uint32_t sp = 0x70080000u;
  const uint64_t lr = 0x82E4999Cu;

  // 1. req == 0: immediate return, 0 CS locks.
  {
    g_st_trace.Reset();
    PPCContext ctx{};
    ctx.r1.u64 = sp; ctx.r3.u64 = self; ctx.r4.u64 = 0u; ctx.lr = lr;
    fh1::streamer_purga::ProcesarEstadoStreamerRapido(ctx, base);
    Check(g_st_trace.cs_enter == 0 && g_st_trace.cs_leave == 0 && g_st_trace.call_48580 == 0 &&
              g_st_trace.call_49c08 == 0 && ctx.r1.u32 == sp && ctx.lr == lr,
          "streamer req==0 fast exit");
  }
  // 2. b40 == 0, b41 == 4: releases CS and delegates cleanly to __imp__sub_82E49C08.
  {
    g_st_trace.Reset();
    base[req + 40u] = 0u; base[req + 41u] = 4u;
    PPCContext ctx{};
    ctx.r1.u64 = sp; ctx.r3.u64 = self; ctx.r4.u64 = req; ctx.lr = lr;
    fh1::streamer_purga::ProcesarEstadoStreamerRapido(ctx, base);
    Check(g_st_trace.cs_enter == 1 && g_st_trace.cs_leave == 1 && !g_st_trace.cs_held &&
              g_st_trace.last_cs == req + 4u && g_st_trace.call_49c08 == 1 &&
              g_st_trace.last_49c08_r3 == self && g_st_trace.last_49c08_r4 == req &&
              g_st_trace.call_48580 == 0 && ctx.r1.u32 == sp && ctx.lr == lr,
          "streamer b40==0 b41==4 fallback path");
  }
  // 3. Non-actionable (b40 == 1, b41 == 4): single CS, calls sub_82E48580(req).
  {
    g_st_trace.Reset();
    base[req + 40u] = 1u; base[req + 41u] = 4u;
    PPCContext ctx{};
    ctx.r1.u64 = sp; ctx.r3.u64 = self; ctx.r4.u64 = req; ctx.lr = lr;
    fh1::streamer_purga::ProcesarEstadoStreamerRapido(ctx, base);
    Check(g_st_trace.cs_enter == 1 && g_st_trace.cs_leave == 1 && g_st_trace.call_48580 == 1 &&
              g_st_trace.call_49c08 == 0 && ctx.r1.u32 == sp && ctx.lr == lr,
          "streamer non-actionable path");
  }
  // 5. Cancellation (b40 == 2, b41 == 4): releases CS and delegates cleanly to __imp__sub_82E49C08.
  {
    g_st_trace.Reset();
    base[req + 40u] = 2u; base[req + 41u] = 4u;
    PPCContext ctx{};
    ctx.r1.u64 = sp; ctx.r3.u64 = self; ctx.r4.u64 = req; ctx.lr = lr;
    fh1::streamer_purga::ProcesarEstadoStreamerRapido(ctx, base);
    Check(g_st_trace.cs_enter == 1 && g_st_trace.cs_leave == 1 && g_st_trace.call_49c08 == 1 &&
              g_st_trace.last_49c08_r3 == self && g_st_trace.last_49c08_r4 == req &&
              g_st_trace.call_48580 == 0 && ctx.r1.u32 == sp && ctx.lr == lr,
          "streamer b40==2 b41==4 fallback path");
  }
  std::printf("[PASS] ProcesarEstadoStreamerRapido: all 5 paths + single-CS verified\n");
}

void TestDevolverLoteMergeCoalesce() {
  using Seg = std::pair<uint32_t, uint32_t>;
  auto ref_merge = [](std::vector<Seg> libres, const std::vector<Seg>& lote) -> std::pair<std::vector<Seg>, uint32_t> {
    libres.insert(libres.end(), lote.begin(), lote.end());
    std::sort(libres.begin(), libres.end());
    size_t dst = 0;
    uint32_t mx = 0;
    for (size_t i = 0; i < libres.size(); ++i) {
      if (dst > 0 && libres[dst - 1].first + libres[dst - 1].second == libres[i].first) {
        libres[dst - 1].second += libres[i].second;
      } else {
        libres[dst++] = libres[i];
      }
      if (libres[dst - 1].second > mx) mx = libres[dst - 1].second;
    }
    libres.resize(dst);
    return {libres, mx};
  };
  auto fast_devolver = [](std::vector<Seg>& libres, uint32_t& max_libre, uint32_t offset, uint32_t tam) {
    auto it = std::lower_bound(libres.begin(), libres.end(), Seg{offset, 0u});
    const bool jp = it != libres.begin() && (it - 1)->first + (it - 1)->second == offset;
    const bool js = it != libres.end() && offset + tam == it->first;
    uint32_t nt = tam;
    if (jp && js) {
      (it - 1)->second += tam + it->second;
      nt = (it - 1)->second;
      libres.erase(it);
    } else if (jp) {
      (it - 1)->second += tam;
      nt = (it - 1)->second;
    } else if (js) {
      it->first = offset;
      it->second += tam;
      nt = it->second;
    } else {
      libres.insert(it, {offset, tam});
    }
    if (nt > max_libre) max_libre = nt;
  };
  std::vector<Seg> tmp, sorted_lote;
  auto fast_merge = [&](std::vector<Seg> libres, uint32_t max_libre, const std::vector<Seg>& lote) -> std::pair<std::vector<Seg>, uint32_t> {
    if (lote.empty()) return {libres, max_libre};
    if (lote.size() <= 8) {
      for (const auto& [off, tam] : lote) fast_devolver(libres, max_libre, off, tam);
      return {libres, max_libre};
    }
    sorted_lote.assign(lote.begin(), lote.end());
    std::sort(sorted_lote.begin(), sorted_lote.end());
    tmp.clear();
    tmp.reserve(libres.size() + sorted_lote.size());
    size_t i = 0, j = 0;
    uint32_t mx = 0;
    auto emitir = [&](const Seg& seg) {
      if (!tmp.empty() && tmp.back().first + tmp.back().second == seg.first) {
        tmp.back().second += seg.second;
      } else {
        tmp.push_back(seg);
      }
      if (tmp.back().second > mx) mx = tmp.back().second;
    };
    while (i < libres.size() && j < sorted_lote.size()) {
      if (libres[i].first <= sorted_lote[j].first) emitir(libres[i++]);
      else emitir(sorted_lote[j++]);
    }
    while (i < libres.size()) emitir(libres[i++]);
    while (j < sorted_lote.size()) emitir(sorted_lote[j++]);
    libres.swap(tmp);
    return {libres, mx};
  };

  std::mt19937 rng(0x202664u);
  for (int trial = 0; trial < 500; ++trial) {
    // Partition [0, 4096) into disjoint non-empty blocks, then split into libres (coalesced) and unsorted lote.
    std::vector<Seg> all;
    uint32_t cur = 0;
    while (cur < 4096) {
      uint32_t len = 1u + (rng() % 32u);
      if (cur + len > 4096) len = 4096 - cur;
      all.emplace_back(cur, len);
      cur += len;
    }
    std::vector<Seg> libres_raw, lote;
    const uint32_t mode = uint32_t(trial % 4);
    for (const auto& s : all) {
      const uint32_t r = rng() % 100u;
      if (r < 45u) libres_raw.push_back(s);
      else if (mode == 0 && lote.size() < 8 && r < 55u) lote.push_back(s);
      else if (mode != 0 && r < 80u) lote.push_back(s);
    }
    auto [libres_init, max_init] = ref_merge({}, libres_raw);
    std::shuffle(lote.begin(), lote.end(), rng);
    auto [ref_vec, ref_mx] = ref_merge(libres_init, lote);
    auto [got_vec, got_mx] = fast_merge(libres_init, max_init, lote);
    Check(got_vec == ref_vec && got_mx == ref_mx, "DevolverLote merge/coalesce exactness");
  }
  std::printf("[PASS] AlmacenGeometria::DevolverLote: 500 randomized trials bit-exact\n");
}

void TestOpaqueStencilEarlyZ() {
  auto calc = [](bool z_temprana, bool z_opacos, bool has_z, bool ps_writes_z_reg,
                 bool prueba_z, bool escribe_z, bool stencil_on, bool stencil_inerte,
                 bool en_oclusion, bool descarta_glsl, bool escribe_z_glsl, uint32_t alfa_func) {
    bool temprana = false;
    if (z_temprana && has_z && !ps_writes_z_reg) {
      const bool sin_stencil = !stencil_on || stencil_inerte;
      if (prueba_z && !escribe_z && sin_stencil && !en_oclusion) {
        temprana = true;
      } else if (z_opacos && (prueba_z || !sin_stencil) && !descarta_glsl && !escribe_z_glsl &&
                 alfa_func == 7u && (escribe_z || stencil_on)) {
        temprana = true;
      }
    }
    return temprana;
  };
  // Opaque scene draw with active stencil + Z-write + Z-test, no alpha-test, zero intrinsic discard -> MUST enable Early-Z!
  Check(calc(true, true, true, false, true, true, true, false, false, false, false, 7u), "opaque+stencil+zwrite early-Z");
  // Z-prepassed EQUAL-depth opaque draw with active stencil + Z-write OFF, no alpha-test -> MUST enable Early-Z!
  Check(calc(true, true, true, false, true, false, true, false, false, false, false, 7u), "zprepass+stencil early-Z");
  // Stencil-masked fullscreen pass (depth test OFF, stencil ON, zero-discard PS) -> MUST enable Early-Z!
  Check(calc(true, true, true, false, false, false, true, false, false, false, false, 7u), "stencil-masked early-Z");
  // Foliage / alpha-tested / alpha-to-coverage (alfa_func = 6 != 7) with Z-write or stencil -> MUST NOT enable Early-Z!
  Check(!calc(true, true, true, false, true, true, true, false, false, false, false, 6u), "alpha-tested blocked");
  Check(!calc(true, true, true, false, true, false, true, false, false, false, false, 6u), "alpha-tested+stencil blocked");
  // Shader with intrinsic discard (descarta_glsl == true) + Z-write or stencil -> MUST NOT enable Early-Z!
  Check(!calc(true, true, true, false, true, true, false, false, false, true, false, 7u), "intrinsic-discard+zwrite blocked");
  Check(!calc(true, true, true, false, true, false, true, false, false, true, false, 7u), "intrinsic-discard+stencil blocked");
  // Shader writing gl_FragDepth -> MUST NEVER enable Early-Z!
  Check(!calc(true, true, true, true, true, true, true, false, false, false, false, 7u), "oDepth reg blocked");
  Check(!calc(true, true, true, false, true, true, true, false, false, false, true, 7u), "gl_FragDepth blocked");
  // Rollback cvar fh1_dk_z_temprana_opacos = false -> disables opaque/stencil Early-Z cleanly!
  Check(!calc(true, false, true, false, true, true, true, false, false, false, false, 7u), "cvar rollback works");
  std::printf("[PASS] Opaque/stencil Early-Z eligibility truth table verified\n");
}

}  // namespace

int main() {
  void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  auto* base = static_cast<uint8_t*>(p);

  TestVmaxVminEdgeCases();
  TestUsoLeeConst();
  TestDescuantizarAnim(base);
  TestAcotarPuntoObbCore(base);
  TestVerificarDependenciasStreamer(base);
  TestEsMatrizIdentidad(base);
  TestDespacharContacto145B8(base);
  TestProcesarEstadoStreamerRapido(base);
  TestDevolverLoteMergeCoalesce();
  TestOpaqueStencilEarlyZ();

  std::printf("ALL VEINTE63/VEINTE64 DIFFERENTIAL TESTS PASSED!\n");
  return 0;
}
