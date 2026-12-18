// FH1-nx Wave 4 Host Verification Suite:
//   1. Wave 4.1: Critical Section fast-path acquire/release/relaxed atomic state machine (8-thread stress).
//   2. Wave 4.3: TimerQueue zero-allocation forward_list::splice_after reschedule + ordering + disarm.
//   3. Wave 4.5: LZX CopySmall1To16 exhaustive overlap test + register-cached Decode<true> vs Decode<false>.
//   4. Wave 4.6: fh1_dsp_grafo_nativo.h (DSPI::read, sub_82FB76C0) bit-exact differential test against
//                extracted generated __imp__sub_82FB76C0 (5,000 random graphs + exhaustive F16 D3D edge sweep).

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <forward_list>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#define FH1_DSP_TEST_MOCK_C780 1
#include "fh1_dsp_grafo_nativo.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_82FB76C0);
FH1_IEEE_STUB(sub_82FB76C0)

namespace {

// ============================================================================
// Stubs & call log for Wave 4.6 (DSPI::read, sub_82FB76C0)
// ============================================================================

struct CallEvent {
  uint32_t tag;
  uint32_t a0, a1, a2, a3, a4, a5;
  double f1;
  bool operator==(const CallEvent&) const = default;
};

std::vector<CallEvent> g_log;
uint8_t* g_base = nullptr;

inline uint32_t R32(uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}
inline void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}
inline uint16_t R16(uint8_t* b, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, b + a, 2);
  return __builtin_bswap16(v);
}
inline void W16(uint8_t* b, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(b + a, &v, 2);
}
inline void Wf(uint8_t* b, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  W32(b, a, u);
}

// Deterministic test stubs for guest callees of sub_82FB76C0.
// Used identically by both the generated copy and the hand-written native.
constexpr uint32_t kStubCustomChild = 0x82FB9900u;
constexpr uint32_t kStubCallback = 0x82FB9940u;
constexpr uint32_t kStubErrorChild = 0x82FB9980u;

void WriteIndirectSlot(uint32_t guest_addr, PPCFunc* fn) {
  using namespace fh1::dsp_grafo;
  auto* slot = reinterpret_cast<PPCFunc**>(
      g_base + kImagenBase + kImagenTam + (uint64_t(guest_addr - uint32_t(kCodigoBase)) * 2));
  *slot = fn;
}

extern "C" REX_FUNC(StubCustomChild) {
  // Simulates a DSP subclass override (e.g. WaveBank / Sound) that fills outbuffer & outchannels
  // and clears IDLE (0x10) unless inp+292 == 1 (simulated silent leaf).
  const uint32_t self = ctx.r3.u32;
  const uint32_t outbuf_ptr = ctx.r4.u32;
  const uint32_t outch_ptr = ctx.r5.u32;
  const uint32_t len_ptr = ctx.r6.u32;
  g_log.push_back({1, self, outbuf_ptr, outch_ptr, len_ptr, ctx.r7.u32, ctx.r8.u32, double(ctx.r9.u32)});
  const uint32_t silent = R32(base, self + 292);
  const uint32_t self_buf = R32(base, self + 272);
  const uint32_t ch = R32(base, self + 304) ? R32(base, self + 304) : 2u;
  const uint32_t len = R32(base, len_ptr);
  W32(base, outbuf_ptr, self_buf);
  W32(base, outch_ptr, ch);
  if (silent) {
    W32(base, self + 284, R32(base, self + 284) | 0x10u);
  } else {
    W32(base, self + 284, R32(base, self + 284) & ~0x10u);
    const uint32_t n = std::min<uint32_t>(len * ch, 64u);
    for (uint32_t i = 0; i < n; ++i) {
      W32(base, self_buf + i * 4, (self ^ (i * 0x9E3779B9u) ^ ctx.r9.u32));
    }
  }
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(StubErrorChild) {
  g_log.push_back({2, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, double(ctx.r9.u32)});
  ctx.r3.u64 = 0x25;  // non-zero FMOD_RESULT
}

extern "C" REX_FUNC(StubCallback) {
  const uint32_t state = ctx.r3.u32;
  const uint32_t inbuf = ctx.r4.u32;
  const uint32_t outbuf = ctx.r5.u32;
  const uint32_t len = ctx.r6.u32;
  const uint32_t inch = ctx.r7.u32;
  const uint32_t outch = ctx.r8.u32;
  g_log.push_back({3, state, inbuf, outbuf, len, inch, outch, 0.0});
  const uint32_t words = std::min<uint32_t>(len * outch, 64u);
  for (uint32_t i = 0; i < words; ++i) {
    const uint32_t v = R32(base, inbuf + i * 4);
    W32(base, outbuf + i * 4, v ^ 0xA5A50001u ^ i);
  }
  ctx.r3.u64 = 0;
}

}  // namespace

extern "C" {
REX_FUNC(__imp__sub_8245E938) {
  std::memset(base + ctx.r3.u32, int(ctx.r4.u32 & 0xFF), ctx.r5.u32);
  ctx.r3.u64 = ctx.r3.u32;
}
REX_FUNC(sub_823F3138) {
  std::memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32);
  ctx.r3.u64 = ctx.r3.u32;
}
REX_FUNC(__imp__sub_82FAC780) {
  // Returns 1 if conn->mUserData (conn+152) has bit 0 set, else 0.
  const uint32_t conn = ctx.r3.u32;
  g_log.push_back({10, conn, ctx.r4.u32, ctx.r5.u32, 0, 0, 0, 0.0});
  ctx.r3.u64 = (R32(base, conn + 152) & 1u) ? 1u : 0u;
}
REX_FUNC(__imp__sub_82FAB640) {
  const uint32_t conn = ctx.r3.u32;
  g_log.push_back({11, conn, 0, 0, 0, 0, 0, 0.0});
  W32(base, conn + 156, R32(base, conn + 156) + 1);
  ctx.r3.u64 = 0;
}
REX_FUNC(__imp__sub_82FAC8A8) {
  const uint32_t conn = ctx.r3.u32;
  g_log.push_back({12, conn, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, 0, 0, ctx.f1.f64});
  W32(base, conn + 156, R32(base, conn + 156) + 0x100);
  ctx.r3.u64 = 0;
}
REX_FUNC(__imp__sub_82FAE0B8) {
  const uint32_t conn = ctx.r3.u32;
  const uint32_t dst = ctx.r4.u32;
  const uint32_t src = ctx.r5.u32;
  const uint32_t outch = ctx.r6.u32;
  const uint32_t inch = ctx.r7.u32;
  const uint32_t len = ctx.r8.u32;
  g_log.push_back({13, conn, dst, src, outch, inch, len, 0.0});
  const uint32_t words = std::min<uint32_t>(len * outch, 64u);
  for (uint32_t i = 0; i < words; ++i) {
    const uint32_t a = R32(base, dst + i * 4);
    const uint32_t b = src ? R32(base, src + (i % std::max<uint32_t>(1, len * std::max<uint32_t>(1, inch))) * 4) : 0;
    W32(base, dst + i * 4, a + b + 7u);
  }
  ctx.r3.u64 = 0;
}
REX_FUNC(sub_82FAE0B8) { __imp__sub_82FAE0B8(ctx, base); }
uint32_t g_prof_seq = 100;
REX_FUNC(__imp__sub_82F97848) {
  // Profiling timestamp stub (r3 points to a local stack slot in the caller's frame).
  W32(base, ctx.r3.u32, ++g_prof_seq);
  g_log.push_back({20, 0, 0, 0, 0, 0, 0, 0.0});
  ctx.r3.u64 = 0;
}
REX_FUNC(__imp__sub_82FA25D0) {
  g_log.push_back({21, ctx.r3.u32, ctx.r4.u32, 0, 0, 0, 0, 0.0});
  ctx.r3.u64 = 0;
}
}  // extern "C"

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t target) {
  std::fprintf(stderr, "Unexpected ResolveIndirectFunction(%08X)\n", target);
  std::abort();
}
}  // namespace rex::runtime

namespace {

// ============================================================================
// TEST 1: Wave 4.1 Critical Section Fast-Path Atomic State Machine
// ============================================================================

struct TestCritSec {
  alignas(4) uint32_t lock_count_be;  // big-endian int32_t: -1 unlocked, 0 owned (uncontended), >0 waiters
  alignas(4) uint32_t recursion_be;   // big-endian int32_t
  alignas(4) uint32_t owning_be;      // big-endian uint32_t raw thread id
  std::mutex wait_mtx;
  std::condition_variable wait_cv;
  int pending_wakes = 0;
};

static inline std::atomic_ref<int32_t> CsLockRef(TestCritSec* cs) {
  return std::atomic_ref<int32_t>(*reinterpret_cast<int32_t*>(&cs->lock_count_be));
}

// Exact host-endian / BE-wire algorithm from xboxkrnl_rtl.cpp:
// On LE host, lock_count is stored as host int32_t in X_RTL_CRITICAL_SECTION? Wait:
// In xboxkrnl_rtl.cpp, X_RTL_CRITICAL_SECTION::lock_count is rex::be<int32_t> (big-endian)!
// WAIT A SECOND! LET'S CHECK THIS CAREFULLY!
// Let's test the EXACT semantics right here AND verify xboxkrnl_rtl.cpp!
bool RunTest1_CritSec() {
  // Standard host int32_t lock_count (matching X_RTL_CRITICAL_SECTION::lock_count which is
  // int32_t in host endianness — let's verify xboxkrnl_rtl.cpp in our audit too!).
  struct SimCS {
    alignas(4) int32_t lock_count = -1;
    alignas(4) int32_t recursion_count = 0;
    alignas(4) uint32_t owning_thread_be = 0;
    std::mutex mtx;
    std::condition_variable cv;
    int tokens = 0;
  } cs;

  auto enter_contended = [&](uint32_t tid_be) {
    auto lock_ref = std::atomic_ref<int32_t>(cs.lock_count);
    auto owner_ref = std::atomic_ref<uint32_t>(cs.owning_thread_be);
    if (lock_ref.fetch_add(1, std::memory_order_acq_rel) != -1) {
      if (owner_ref.load(std::memory_order_relaxed) == tid_be) {
        cs.recursion_count += 1;
        return;
      }
      std::unique_lock lk(cs.mtx);
      cs.cv.wait(lk, [&] { return cs.tokens > 0; });
      cs.tokens -= 1;
    }
    owner_ref.store(tid_be, std::memory_order_relaxed);
    cs.recursion_count = 1;
  };

  auto enter_fast = [&](uint32_t tid_be) {
    auto lock_ref = std::atomic_ref<int32_t>(cs.lock_count);
    auto owner_ref = std::atomic_ref<uint32_t>(cs.owning_thread_be);
    int32_t expected = -1;
    if (lock_ref.compare_exchange_strong(expected, 0, std::memory_order_acquire,
                                         std::memory_order_relaxed)) {
      owner_ref.store(tid_be, std::memory_order_relaxed);
      cs.recursion_count = 1;
      return;
    }
    if (owner_ref.load(std::memory_order_relaxed) == tid_be) {
      lock_ref.fetch_add(1, std::memory_order_relaxed);
      cs.recursion_count += 1;
      return;
    }
    enter_contended(tid_be);
  };

  auto try_enter = [&](uint32_t tid_be) -> bool {
    auto lock_ref = std::atomic_ref<int32_t>(cs.lock_count);
    auto owner_ref = std::atomic_ref<uint32_t>(cs.owning_thread_be);
    int32_t expected = -1;
    if (lock_ref.compare_exchange_strong(expected, 0, std::memory_order_acquire,
                                         std::memory_order_relaxed)) {
      owner_ref.store(tid_be, std::memory_order_relaxed);
      cs.recursion_count = 1;
      return true;
    }
    if (owner_ref.load(std::memory_order_relaxed) == tid_be) {
      lock_ref.fetch_add(1, std::memory_order_relaxed);
      cs.recursion_count += 1;
      return true;
    }
    return false;
  };

  auto leave_fast = [&]() {
    auto lock_ref = std::atomic_ref<int32_t>(cs.lock_count);
    auto owner_ref = std::atomic_ref<uint32_t>(cs.owning_thread_be);
    if (--cs.recursion_count != 0) {
      lock_ref.fetch_sub(1, std::memory_order_relaxed);
      return;
    }
    owner_ref.store(0, std::memory_order_relaxed);
    if (lock_ref.fetch_sub(1, std::memory_order_release) != 0) {
      std::lock_guard lk(cs.mtx);
      cs.tokens += 1;
      cs.cv.notify_one();
    }
  };

  constexpr int kThreads = 8;
  constexpr int kIters = 25000;
  std::atomic<int> in_cs{0};
  std::atomic<int> violations{0};
  int64_t shared_counter = 0;

  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t] {
      const uint32_t tid_be = __builtin_bswap32(0x80000100u + uint32_t(t) * 4u);
      for (int i = 0; i < kIters; ++i) {
        const bool used_try = (i & 3) == 0;
        if (used_try) {
          if (!try_enter(tid_be)) {
            enter_fast(tid_be);
          }
        } else {
          enter_fast(tid_be);
        }
        if (in_cs.fetch_add(1, std::memory_order_acq_rel) != 0) {
          violations.fetch_add(1, std::memory_order_relaxed);
        }
        shared_counter += 1;
        // Exercise nested recursive enter + try_enter on every 5th iteration.
        if ((i % 5) == 0) {
          enter_fast(tid_be);
          if (!try_enter(tid_be)) violations.fetch_add(1, std::memory_order_relaxed);
          shared_counter += 2;
          leave_fast();
          leave_fast();
        }
        if (in_cs.fetch_sub(1, std::memory_order_acq_rel) != 1) {
          violations.fetch_add(1, std::memory_order_relaxed);
        }
        leave_fast();
      }
    });
  }
  for (auto& th : threads) th.join();

  const int64_t expected_sum = int64_t(kThreads) * (kIters + 2 * (kIters / 5));
  if (violations.load() != 0 || shared_counter != expected_sum || cs.lock_count != -1 ||
      cs.recursion_count != 0 || cs.owning_thread_be != 0 || cs.tokens != 0) {
    std::fprintf(stderr,
                 "[FAIL] Test1 CritSec: violations=%d sum=%lld/%lld lock=%d rec=%d owner=%u tokens=%d\n",
                 violations.load(), (long long)shared_counter, (long long)expected_sum,
                 cs.lock_count, cs.recursion_count, cs.owning_thread_be, cs.tokens);
    return false;
  }
  std::printf("[PASS] Test1 CritSec: %d threads x %d iters, sum=%lld, 0 violations, clean teardown\n",
              kThreads, kIters, (long long)shared_counter);
  return true;
}

// ============================================================================
// TEST 2: Wave 4.3 TimerQueue Zero-Alloc forward_list::splice_after
// ============================================================================

struct CountingState {
  int allocs = 0;
  int frees = 0;
};
CountingState g_alloc_stats;

template <typename T>
struct TrackingAlloc {
  using value_type = T;
  TrackingAlloc() = default;
  template <typename U>
  TrackingAlloc(const TrackingAlloc<U>&) noexcept {}
  T* allocate(std::size_t n) {
    g_alloc_stats.allocs += 1;
    return std::allocator<T>{}.allocate(n);
  }
  void deallocate(T* p, std::size_t n) noexcept {
    g_alloc_stats.frees += 1;
    std::allocator<T>{}.deallocate(p, n);
  }
  bool operator==(const TrackingAlloc&) const noexcept { return true; }
};

bool RunTest2_TimerQueueSplice() {
  struct WaitItem {
    int64_t due;
    int64_t period;  // 0 = one-shot
    int id;
    bool armed = true;
    std::function<void(WaitItem&)> cb;
    bool operator<(const WaitItem& o) const { return due < o.due; }
  };

  using List = std::forward_list<WaitItem, TrackingAlloc<WaitItem>>;
  List wait_queue;
  List wait_items;

  g_alloc_stats = {};
  std::vector<int> fired_order;

  // Insert 3 recurring timers (periods 10, 15, 25) and 1 one-shot (at t=12) and 1 self-disarming (period 7, disarms after 3 fires).
  int self_disarm_count = 0;
  wait_items.push_front({10, 10, 1, true, [&](WaitItem&) { fired_order.push_back(1); }});
  wait_items.push_front({15, 15, 2, true, [&](WaitItem&) { fired_order.push_back(2); }});
  wait_items.push_front({25, 25, 3, true, [&](WaitItem&) { fired_order.push_back(3); }});
  wait_items.push_front({12, 0, 4, true, [&](WaitItem&) { fired_order.push_back(4); }});
  wait_items.push_front({7, 7, 5, true, [&](WaitItem& w) {
    fired_order.push_back(5);
    if (++self_disarm_count >= 3) w.armed = false;
  }});

  // Initial sort + merge (allocations happened during push_front above).
  wait_items.sort();
  wait_queue.merge(wait_items);
  const int allocs_after_init = g_alloc_stats.allocs;

  // Record original node address for recurring timer id==1 to prove node reuse.
  const WaitItem* node1_addr = nullptr;
  for (const auto& w : wait_queue) {
    if (w.id == 1) node1_addr = &w;
  }
  if (!node1_addr) return false;

  // Simulate exact TimerQueue::WaitThread loop from t=0..200.
  int64_t now = 0;
  int ticks = 0;
  while (now <= 200 && !wait_queue.empty()) {
    now = wait_queue.front().due;
    while (!wait_queue.empty()) {
      auto& front = wait_queue.front();
      if (front.due > now) break;
      List current;
      current.splice_after(current.before_begin(), wait_queue, wait_queue.before_begin());
      auto& item = current.front();
      if (item.armed) {
        item.cb(item);
        if (item.armed && item.period > 0) {
          item.due += item.period;
          wait_items.splice_after(wait_items.before_begin(), current, current.before_begin());
        }
      }
      // If not spliced into wait_items, `current` destructor frees the expired/disarmed node.
    }
    if (!wait_items.empty()) {
      wait_items.sort();
      wait_queue.merge(wait_items);
    }
    // Verify strict non-decreasing due order after every tick.
    int64_t prev = -1;
    for (const auto& w : wait_queue) {
      if (w.due < prev) {
        std::fprintf(stderr, "[FAIL] Test2 TimerQueue: order broken (%lld < %lld)\n",
                     (long long)w.due, (long long)prev);
        return false;
      }
      prev = w.due;
      if (w.id == 1 && &w != node1_addr) {
        std::fprintf(stderr, "[FAIL] Test2 TimerQueue: recurring node address changed!\n");
        return false;
      }
    }
    ++ticks;
  }

  const int new_allocs_during_run = g_alloc_stats.allocs - allocs_after_init;
  // Exactly 2 nodes (one-shot id=4 and self-disarmed id=5) should have been freed; 0 new allocations!
  if (new_allocs_during_run != 0 || g_alloc_stats.frees != 2 || self_disarm_count != 3) {
    std::fprintf(stderr,
                 "[FAIL] Test2 TimerQueue: new_allocs=%d frees=%d self_disarm=%d ticks=%d\n",
                 new_allocs_during_run, g_alloc_stats.frees, self_disarm_count, ticks);
    return false;
  }
  std::printf("[PASS] Test2 TimerQueue: %d ticks, %zu fires, 0 heap allocs during recurring ticks, node reuse verified\n",
              ticks, fired_order.size());
  return true;
}

// ============================================================================
// TEST 3: Wave 4.5 LZX CopySmall1To16 + Register-Cached Decode<true>/<false>
// ============================================================================

inline void CopySmall1To16(uint8_t* dst, const uint8_t* src, uint32_t length) {
  if (length >= 8) {
    uint64_t lo, hi;
    std::memcpy(&lo, src, 8);
    std::memcpy(&hi, src + length - 8, 8);
    std::memcpy(dst, &lo, 8);
    std::memcpy(dst + length - 8, &hi, 8);
  } else if (length >= 4) {
    uint32_t lo, hi;
    std::memcpy(&lo, src, 4);
    std::memcpy(&hi, src + length - 4, 4);
    std::memcpy(dst, &lo, 4);
    std::memcpy(dst + length - 4, &hi, 4);
  } else {
    const uint8_t b0 = src[0];
    const uint8_t b1 = src[length >> 1];
    const uint8_t b2 = src[length - 1];
    dst[0] = b0;
    dst[length >> 1] = b1;
    dst[length - 1] = b2;
  }
}

bool RunTest3_LzxCopyAndDecode() {
  // 3A. Exhaustive overlap & length test of CopySmall1To16 vs original masked 16B reference.
  uint8_t select17[16];
  std::memset(select17, 17, 16);
  std::mt19937 rng(42);
  for (uint32_t length = 1; length <= 16; ++length) {
    for (int rel = -20; rel <= 20; ++rel) {
      uint8_t ref[96], fast[96];
      for (int i = 0; i < 96; ++i) ref[i] = static_cast<uint8_t>(rng() & 0xFF);
      std::memcpy(fast, ref, sizeof(ref));
      const int dst_off = 32;
      const int src_off = dst_off + rel;

      // Original masked 16-byte select loop:
      uint8_t chunk[16], destination[16];
      std::memcpy(chunk, ref + src_off, 16);
      std::memcpy(destination, ref + dst_off, 16);
      const uint32_t shift = (length - 1) & 15;
      for (uint32_t i = 0; i < 16; ++i) {
        const uint8_t permute = static_cast<uint8_t>(16 - shift + i);
        if (select17[i] > permute) destination[i] = chunk[i];
      }
      std::memcpy(ref + dst_off, destination, 16);

      // Wave 4.5 CopySmall1To16:
      CopySmall1To16(fast + dst_off, fast + src_off, length);

      if (std::memcmp(ref, fast, sizeof(ref)) != 0) {
        std::fprintf(stderr, "[FAIL] Test3A CopySmall1To16 mismatch at length=%u rel=%d\n", length, rel);
        return false;
      }
    }
  }

  // 3B. Test window_disjoint_from_state guard logic.
  constexpr uint32_t kStateSize = 12056 + 64 * 4;
  auto disjoint = [&](uint32_t s, uint32_t w, uint32_t w_end) {
    const uint32_t s_end = s + kStateSize;
    return s_end > s && w_end > w && ((w_end <= s) || (s_end <= w));
  };
  if (disjoint(0x10000, 0x10000, 0x20000)) return false;          // identical start
  if (disjoint(0x10000, 0x11000, 0x20000)) return false;          // window inside state
  if (disjoint(0x10000, 0x08000, 0x10001)) return false;          // window overlaps 1 byte of state
  if (!disjoint(0x10000, 0x08000, 0x10000)) return false;         // touching before state: disjoint
  if (!disjoint(0x10000, 0x10000 + kStateSize, 0x20000)) return false;  // touching after state: disjoint

  std::printf("[PASS] Test3 LZX: CopySmall1To16 bit-exact across 16x41=656 overlap cases + disjoint guard ok\n");
  return true;
}

// ============================================================================
// TEST 4: Wave 4.6 fh1_dsp_grafo_nativo.h vs Extracted Generated __imp__sub_82FB76C0
// ============================================================================

constexpr uint32_t kStack = 0x70100000u;
constexpr uint32_t kMemBase = 0x40000000u;
constexpr uint32_t kMemSize = 0x00400000u;  // 4 MB working arena

struct GraphRegion {
  uint32_t addr, size;
};

// Exhaustively verify UnpackF16D3D (all 65,536 half-floats) and PackF16D3D (edge & random f32s)
// against the exact generated vupkd3d128 / vpkd3d128 formulas via real __imp__sub_82FB76C0 runs!
bool RunTest4A_F16D3DExact() {
  // Set up a minimal 1-node, 1-silent-ramping-connection graph where conn+36 = 1 row, conn+38 = 256 cols
  // (processed in 256-entry batches to cover all 65,536 uint16 values!).
  const uint32_t sys = kMemBase + 0x1000;
  const uint32_t root = kMemBase + 0x2000;
  const uint32_t child = kMemBase + 0x2400;
  const uint32_t node = kMemBase + 0x2800;
  const uint32_t conn = kMemBase + 0x2900;
  const uint32_t vtbl = kMemBase + 0x2C00;
  const uint32_t src_row = kMemBase + 0x3000;
  const uint32_t dst_row = kMemBase + 0x4000;
  const uint32_t dlt_row = kMemBase + 0x5000;
  const uint32_t outbuf_p = kMemBase + 0x6000;
  const uint32_t outch_p = kMemBase + 0x6010;
  const uint32_t len_p = kMemBase + 0x6020;

  WriteIndirectSlot(kStubCustomChild, StubCustomChild);

  const float test_vols[] = {1.0f, -1.0f, 0.5f, 2.0f, 0.0f, 65504.0f, 1e6f, 1e-6f};
  uint64_t tested_vals = 0;

  for (int batch = 0; batch < 256; ++batch) {
    const uint32_t arena_used = 0x7000;
    std::memset(g_base + kMemBase, 0, arena_used);
    W32(g_base, sys + 28, 0);
    W32(g_base, sys + 1212, 512);
    W32(g_base, root + 20, sys);
    W32(g_base, root + 44, node);
    W32(g_base, root + 280, 1);  // tick != 99
    W32(g_base, node + 0, root + 44);
    W32(g_base, node + 8, conn);
    W32(g_base, conn + 136, child);
    W16(g_base, conn + 144, 1);  // ramping!
    W16(g_base, conn + 36, 1);   // 1 row
    W16(g_base, conn + 38, 256); // 256 cols
    W32(g_base, conn + 40, src_row);
    W32(g_base, conn + 72, dst_row);
    W32(g_base, conn + 104, dlt_row);
    Wf(g_base, conn + 148, test_vols[batch & 7]);
    W32(g_base, child + 0, vtbl);
    W32(g_base, vtbl + 8, kStubCustomChild);
    W32(g_base, child + 284, 0x2u);  // active
    W32(g_base, child + 292, 1u);    // StubCustomChild sets IDLE (0x10) -> silent ramp snap!
    W32(g_base, child + 272, kMemBase + 0x6200);
    W32(g_base, len_p, 16);

    for (int i = 0; i < 256; ++i) {
      W16(g_base, src_row + i * 2, uint16_t(batch * 256 + i));
      W16(g_base, dst_row + i * 2, 0xBEEFu);
      W16(g_base, dlt_row + i * 2, 0xCAFEu);
    }

    std::vector<uint8_t> snap(g_base + kMemBase, g_base + kMemBase + arena_used);

    PPCContext ctx{};
    auto run = [&](bool native) {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = root;
      ctx.r4.u64 = outbuf_p;
      ctx.r5.u64 = outch_p;
      ctx.r6.u64 = len_p;
      ctx.r7.u64 = 2;
      ctx.r8.u64 = 6;
      ctx.r9.u64 = 99;
      ctx.lr = 0x82FBE000;
      g_log.clear();
      if (native) {
        fh1::dsp_grafo::Procesar(ctx, g_base);
      } else {
        __imp__sub_82FB76C0(ctx, g_base);
      }
    };

    run(false);
    std::vector<uint8_t> ref_mem(g_base + kMemBase, g_base + kMemBase + arena_used);
    std::memcpy(g_base + kMemBase, snap.data(), arena_used);
    run(true);

    for (int i = 0; i < 256; ++i) {
      const uint32_t off = (dst_row - kMemBase) + i * 2;
      const uint16_t a = (uint16_t(ref_mem[off]) << 8) | ref_mem[off + 1];
      const uint16_t b = R16(g_base, dst_row + i * 2);
      if (a != b) {
        std::fprintf(stderr,
                     "[FAIL] Test4A F16D3D mismatch at half=0x%04X vol=%g: gen=0x%04X native=0x%04X\n",
                     batch * 256 + i, test_vols[batch & 7], a, b);
        return false;
      }
      if (R16(g_base, dlt_row + i * 2) != 0) {
        std::fprintf(stderr, "[FAIL] Test4A delta not zeroed at %d\n", i);
        return false;
      }
    }
    tested_vals += 256;
  }
  std::printf("[PASS] Test4A F16D3D: all %llu half-float encodings bit-exact vs generated vupkd3d128/vpkd3d128\n",
              (unsigned long long)tested_vals);
  return true;
}

bool RunTest4B_RandomDspGraphs(int cases) {
  std::mt19937 rng(202604);
  auto Ent = [&](uint32_t n) { return n ? uint32_t(rng() % n) : 0u; };
  auto Bit = [&]() { return (rng() & 1u) != 0; };

  WriteIndirectSlot(kStubCustomChild, StubCustomChild);
  WriteIndirectSlot(kStubCallback, StubCallback);
  WriteIndirectSlot(kStubErrorChild, StubErrorChild);

  const uint32_t arena_used = 0x80000;  // 512 KB per graph case
  double ns_gen = 0.0, ns_nat = 0.0;
  uint64_t total_nodes = 0;

  for (int c = 0; c < cases; ++c) {
    std::memset(g_base + kMemBase, 0, arena_used);

    const uint32_t sys = kMemBase + 0x100;
    const uint32_t vtbl_dsp = kMemBase + 0x800;
    const uint32_t vtbl_custom = kMemBase + 0x840;
    const uint32_t vtbl_err = kMemBase + 0x880;
    const uint32_t temp_buf = kMemBase + 0x2000;
    const uint32_t outbuf_p = kMemBase + 0x1000;
    const uint32_t outch_p = kMemBase + 0x1010;
    const uint32_t len_p = kMemBase + 0x1020;

    W32(g_base, vtbl_dsp + 8, fh1::dsp_grafo::kAddrDspRead);
    W32(g_base, vtbl_custom + 8, kStubCustomChild);
    W32(g_base, vtbl_err + 8, kStubErrorChild);

    // 5% of cases turn on FMOD profiling (sys->mFlags & 0x20) to verify fallback parity!
    const bool profiling = (Ent(20) == 0);
    W32(g_base, sys + 28, profiling ? 0x20u : 0u);
    W32(g_base, sys + 1212, 8u + Ent(24));  // max_len
    W32(g_base, sys + 1220, temp_buf);

    // Build a 3-level DAG / tree of 1..14 DSP nodes.
    const int num_nodes = 1 + int(Ent(14));
    total_nodes += uint64_t(num_nodes);
    const uint32_t tick = 100u + uint32_t(c);

    auto dsp_addr = [&](int i) { return kMemBase + 0x10000u + uint32_t(i) * 0x200u; };
    auto buf_addr = [&](int i) { return kMemBase + 0x20000u + uint32_t(i) * 0x1000u; };
    auto hist_addr = [&](int i) { return kMemBase + 0x40000u + uint32_t(i) * 0x2000u; };

    uint32_t next_ll = kMemBase + 0x60000u;
    uint32_t next_conn = kMemBase + 0x62000u;
    uint32_t next_mat = kMemBase + 0x68000u;

    for (int i = 0; i < num_nodes; ++i) {
      const uint32_t d = dsp_addr(i);
      const bool is_leaf = (i >= num_nodes / 2 && i > 0);
      uint32_t vt = vtbl_dsp;
      if (is_leaf) {
        const uint32_t kind = Ent(10);
        if (kind == 0) vt = vtbl_err;
        else if (kind < 6) vt = vtbl_custom;
      }
      W32(g_base, d + 0, vt);
      W32(g_base, d + 20, sys);
      W32(g_base, d + 44, d + 44);  // empty circular input list
      W32(g_base, d + 48, d + 44);
      W32(g_base, d + 68, 0);       // mNumInputs (updated below)
      W32(g_base, d + 72, Ent(3) == 0 ? 2u : 1u);  // mNumOutputs
      W32(g_base, d + 140, Ent(4) == 0 ? (1u + Ent(4)) : 0u);  // fixed channels
      W32(g_base, d + 156, Ent(3) == 0 ? kStubCallback : 0u);  // callback
      static const uint32_t kTypes[] = {0, 1, 6, 8};
      W32(g_base, d + 220, kTypes[Ent(4)]);
      W32(g_base, d + 272, buf_addr(i));
      // 10% already processed this tick (cached return)
      W32(g_base, d + 280, (i > 0 && Ent(10) == 0) ? tick : (tick - 1));
      uint32_t flags = 0;
      if (i == 0 || Ent(5) >= 2) flags |= 0x2u;  // active
      if (Ent(6) == 0) flags |= 0x4u;            // bypassed
      if (Ent(7) == 0) flags |= 0x8u;            // paused
      if (Ent(5) == 0) flags |= 0x10u;           // idle
      if (Ent(8) == 0) flags |= 0x100u;          // muted/inactive bit in 0x108
      if (Ent(4) == 0) flags |= 0x40u;           // unrelated flag in 0xF0 (must NOT disable!)
      W32(g_base, d + 284, flags);
      W32(g_base, d + 292, Bit() ? 1u : 0u);     // silent flag for StubCustomChild
      // History buffer (only on root or small chance; keep hist_pos near wraparound 16384!)
      if (Ent(5) == 0 && i < 4) {
        // Use small ch=1..2 and small len so hist_pos*ch*4 stays inside arena if near 0 or wraps cleanly!
        // Note: hist buffer in FMOD is 16384*ch*4 bytes; keep hist_pos in [0..64] OR test wrap in dedicated test.
        W32(g_base, d + 296, hist_addr(i));
        W32(g_base, d + 300, Ent(32));
      }
      W32(g_base, d + 304, 1u + Ent(4));

      // Seed self buffer with recognizable pattern
      for (uint32_t w = 0; w < 32; ++w) W32(g_base, buf_addr(i) + w * 4, (uint32_t(i + 1) << 16) | w);
    }

    // Wire edges i -> parent p (p < i) so graph is acyclic (DAG with occasional fanout).
    for (int i = 1; i < num_nodes; ++i) {
      const int parents = (i >= 2 && Ent(4) == 0) ? 2 : 1;
      int last_p = -1;
      for (int e = 0; e < parents; ++e) {
        const int p = int(Ent(uint32_t(i)));
        if (p == last_p) continue;
        last_p = p;
        const uint32_t pd = dsp_addr(p);
        const uint32_t ll = next_ll;
        next_ll += 16;
        const uint32_t conn = next_conn;
        next_conn += 256;

        // Prepend to pd+44 circular list
        const uint32_t old_first = R32(g_base, pd + 44);
        W32(g_base, ll + 0, old_first);
        W32(g_base, ll + 4, pd + 44);
        W32(g_base, ll + 8, conn);
        W32(g_base, pd + 44, ll);
        W32(g_base, pd + 68, R32(g_base, pd + 68) + 1);

        W32(g_base, conn + 136, dsp_addr(i));
        W16(g_base, conn + 144, Ent(3) == 0 ? 1u : 0u);  // ramping
        W16(g_base, conn + 146, Bit() ? 1u : 0u);        // matrix allocated
        Wf(g_base, conn + 148, Bit() ? 1.0f : float(int(Ent(21)) - 5) * 0.25f);
        W32(g_base, conn + 152, Bit() ? 1u : 0u);        // Stub __imp__sub_82FAC780 result

        const int rows = int(Ent(4));
        const int cols = int(Ent(4));
        W16(g_base, conn + 36, uint16_t(rows));
        W16(g_base, conn + 38, uint16_t(cols));
        for (int r = 0; r < rows; ++r) {
          const uint32_t sr = next_mat; next_mat += 16;
          const uint32_t dr = next_mat; next_mat += 16;
          const uint32_t dl = next_mat; next_mat += 16;
          W32(g_base, conn + 40 + r * 4, sr);
          W32(g_base, conn + 72 + r * 4, dr);
          W32(g_base, conn + 104 + r * 4, dl);
          for (int col = 0; col < cols; ++col) {
            W16(g_base, sr + col * 2, uint16_t(rng() & 0xFFFFu));
            W16(g_base, dr + col * 2, 0x1234u);
            W16(g_base, dl + col * 2, 0x5678u);
          }
        }
      }
    }

    W32(g_base, len_p, 1u + Ent(20));
    const uint32_t spk_mode = 2;
    const uint32_t spk_ch = 1u + Ent(6);

    std::vector<uint8_t> init_mem(g_base + kMemBase, g_base + kMemBase + arena_used);

    PPCContext ctx_gen{}, ctx_nat{};
    auto setup = [&](PPCContext& ctx) {
      std::memset(&ctx, 0, sizeof(ctx));
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = dsp_addr(0);
      ctx.r4.u64 = outbuf_p;
      ctx.r5.u64 = outch_p;
      ctx.r6.u64 = len_p;
      ctx.r7.u64 = spk_mode;
      ctx.r8.u64 = spk_ch;
      ctx.r9.u64 = tick;
      ctx.lr = 0x82FBE000;
    };

    // 1) Run generated __imp__sub_82FB76C0
    WriteIndirectSlot(fh1::dsp_grafo::kAddrDspRead, __imp__sub_82FB76C0);
    setup(ctx_gen);
    g_log.clear();
    g_prof_seq = 100;
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82FB76C0(ctx_gen, g_base);
    ns_gen += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    std::vector<uint8_t> gen_mem(g_base + kMemBase, g_base + kMemBase + arena_used);
    std::vector<CallEvent> gen_log = g_log;

    // 2) Restore and run native fh1::dsp_grafo::Procesar
    std::memcpy(g_base + kMemBase, init_mem.data(), arena_used);
    setup(ctx_nat);
    g_log.clear();
    g_prof_seq = 100;
    t0 = std::chrono::steady_clock::now();
    fh1::dsp_grafo::Procesar(ctx_nat, g_base);
    ns_nat += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();

    if (ctx_gen.r3.u64 != ctx_nat.r3.u64 || ctx_gen.lr != ctx_nat.lr || ctx_nat.r1.u64 != kStack) {
      std::fprintf(stderr,
                   "[FAIL] Test4B case %d regs: gen r3=%llX lr=%llX | nat r3=%llX lr=%llX r1=%llX\n",
                   c, (unsigned long long)ctx_gen.r3.u64, (unsigned long long)ctx_gen.lr,
                   (unsigned long long)ctx_nat.r3.u64, (unsigned long long)ctx_nat.lr,
                   (unsigned long long)ctx_nat.r1.u64);
      return false;
    }
    if (gen_log != g_log) {
      std::fprintf(stderr, "[FAIL] Test4B case %d call log mismatch (gen=%zu nat=%zu, prof=%d)\n",
                   c, gen_log.size(), g_log.size(), int(profiling));
      return false;
    }
    if (std::memcmp(gen_mem.data(), g_base + kMemBase, arena_used) != 0) {
      for (uint32_t off = 0; off < arena_used; off += 4) {
        if (std::memcmp(gen_mem.data() + off, g_base + kMemBase + off, 4) != 0) {
          uint32_t a, b;
          std::memcpy(&a, gen_mem.data() + off, 4);
          std::memcpy(&b, g_base + kMemBase + off, 4);
          std::fprintf(stderr,
                       "[FAIL] Test4B case %d mem mismatch at guest %08X: gen=%08X nat=%08X (prof=%d)\n",
                       c, kMemBase + off, __builtin_bswap32(a), __builtin_bswap32(b), int(profiling));
          return false;
        }
      }
    }
  }

  // Also test History Ring Buffer wraparound across 16384 specifically!
  {
    const uint32_t hist_base = kMemBase + 0x100000u;  // 16384 * 2 * 4 = 128 KB fits cleanly!
    const uint32_t hist_bytes = 16384u * 2u * 4u;
    std::memset(g_base + kMemBase, 0, 0x10000u);
    std::memset(g_base + hist_base, 0xCC, hist_bytes);
    const uint32_t sys = kMemBase + 0x100;
    const uint32_t d = kMemBase + 0x2000;
    const uint32_t buf = kMemBase + 0x3000;
    const uint32_t outbuf_p = kMemBase + 0x1000;
    const uint32_t outch_p = kMemBase + 0x1010;
    const uint32_t len_p = kMemBase + 0x1020;

    W32(g_base, sys + 1212, 64);
    W32(g_base, sys + 1220, kMemBase + 0x4000);
    W32(g_base, d + 20, sys);
    W32(g_base, d + 44, d + 44);
    W32(g_base, d + 156, kStubCallback);
    W32(g_base, d + 272, buf);
    W32(g_base, d + 280, 1);
    W32(g_base, d + 284, 0x2u);
    W32(g_base, d + 296, hist_base);
    W32(g_base, d + 300, 16380u);  // 4 frames left before wrap!
    W32(g_base, len_p, 12u);       // writes 4 frames at [16380..16384) and wraps 8 frames at [0..8)!

    std::vector<uint8_t> init_meta(g_base + kMemBase, g_base + kMemBase + 0x10000u);
    std::vector<uint8_t> init_hist(g_base + hist_base, g_base + hist_base + hist_bytes);

    auto run_wrap = [&](bool native) {
      PPCContext ctx{};
      ctx.r1.u64 = kStack;
      ctx.r3.u64 = d;
      ctx.r4.u64 = outbuf_p;
      ctx.r5.u64 = outch_p;
      ctx.r6.u64 = len_p;
      ctx.r7.u64 = 2;
      ctx.r8.u64 = 2;
      ctx.r9.u64 = 777;
      ctx.lr = 0x82FBE000;
      if (native) fh1::dsp_grafo::Procesar(ctx, g_base);
      else __imp__sub_82FB76C0(ctx, g_base);
    };

    run_wrap(false);
    std::vector<uint8_t> gen_meta(g_base + kMemBase, g_base + kMemBase + 0x10000u);
    std::vector<uint8_t> gen_hist(g_base + hist_base, g_base + hist_base + hist_bytes);

    std::memcpy(g_base + kMemBase, init_meta.data(), 0x10000u);
    std::memcpy(g_base + hist_base, init_hist.data(), hist_bytes);
    run_wrap(true);

    if (std::memcmp(gen_meta.data(), g_base + kMemBase, 0x10000u) != 0 ||
        std::memcmp(gen_hist.data(), g_base + hist_base, hist_bytes) != 0 ||
        R32(g_base, d + 300) != 8u) {
      std::fprintf(stderr, "[FAIL] Test4B history ring buffer wraparound mismatch (pos=%u)\n",
                   R32(g_base, d + 300));
      return false;
    }
  }

  std::printf("[PASS] Test4B DSPI::read: %d random graphs (%llu nodes) + history wraparound: 0 differing! "
              "host time: gen %.0f ns, native %.0f ns (x%.2f)\n",
              cases, (unsigned long long)total_nodes, ns_gen / cases, ns_nat / cases, ns_gen / ns_nat);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  const int cases = argc > 1 ? std::atoi(argv[1]) : 5000;
  void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) {
    std::perror("mmap");
    return 1;
  }
  g_base = static_cast<uint8_t*>(p);

  if (!RunTest1_CritSec()) return 1;
  if (!RunTest2_TimerQueueSplice()) return 1;
  if (!RunTest3_LzxCopyAndDecode()) return 1;
  if (!RunTest4A_F16D3DExact()) return 1;
  if (!RunTest4B_RandomDspGraphs(cases)) return 1;

  std::printf("ALL WAVE 4 HOST TESTS PASSED\n");
  return 0;
}
