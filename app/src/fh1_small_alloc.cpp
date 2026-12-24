// FH1-nx: per-thread small-block front for host C++ allocations + thread-safe _sbrk_r (Switch only).
//
// Ported from blur-nx (#220 / ae5e607a) via sleeping-dogs-nx / renut_nx_ultimate_base (port 151).
// Eliminates global newlib malloc recursive-mutex contention for host C++ allocations <= 512 bytes
// across 10 size classes (16..512 B) with thread-local free lists carved from a single arena.
// Also replaces libsysbase's weak, lockless _sbrk_r with a strong version serialized by newlib's
// recursive __malloc_lock so concurrent sbrk(0) heap probes cannot corrupt the heap break.
//
// Must be compiled with -fno-lto so the strong _sbrk_r and operator new/delete symbols resolve
// cleanly ahead of libsysbase.a and libstdc++.a under LTO.

#include "fh1_small_alloc.h"

#include "fh1_code_blocks.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <new>

REXCVAR_DEFINE_INT32(fh1_small_alloc_mb, 16, "FH1/Performance",
                     "Switch: arena size in MB for host small C++ allocations (<= 512 B) using per-thread "
                     "lock-free free lists instead of newlib's global malloc lock (0 = disabled)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if defined(__SWITCH__)

#include <malloc.h>
#include <sys/reent.h>

#include <cerrno>

extern "C" {
extern char* fake_heap_start;
extern char* fake_heap_end;
}

namespace {
// Heap break (mirrors libsysbase's heap_start), mutated exclusively under newlib's recursive __malloc_lock.
char* g_break = nullptr;
}  // namespace

extern "C" __attribute__((used)) void* _sbrk_r(struct _reent* r, ptrdiff_t incr) {
  __malloc_lock(r);
  if (!g_break) {
    g_break = fake_heap_start;
  }
  char* const prev = g_break;
  char* const end = fake_heap_end ? fake_heap_end : static_cast<char*>(__builtin_frame_address(0));
  void* result;
  if (!prev) {
    r->_errno = ENOMEM;
    result = reinterpret_cast<void*>(-1);
  } else if (incr > 0 && (prev + incr > end || prev + incr < prev)) {
    r->_errno = ENOMEM;
    result = reinterpret_cast<void*>(-1);
  } else if (incr < 0 && fake_heap_start && prev + incr < fake_heap_start) {
    r->_errno = ENOMEM;
    result = reinterpret_cast<void*>(-1);
  } else {
    g_break = prev + incr;
    result = prev;
  }
  __malloc_unlock(r);
  return result;
}

namespace {

constexpr uint32_t kClasses = 10;
constexpr uint32_t kSize[kClasses] = {16, 32, 48, 64, 96, 128, 192, 256, 384, 512};
constexpr size_t kMaxSmall = 512;
constexpr uint32_t kBatch = 32;       // blocks transferred between thread cache and global list at a time
constexpr uint32_t kKeep = 128;       // above this count per class, a thread returns half to global list
constexpr size_t kPiece = 64 * 1024;  // arena is carved into 64 KB homogeneous pieces
constexpr size_t kMaxArena = size_t(128) << 20;

inline uint32_t ClassOf(size_t n) {  // n in 1..512
  if (n <= 64) return uint32_t((n - 1) >> 4);  // 16, 32, 48, 64
  if (n <= 128) return n <= 96 ? 4u : 5u;
  if (n <= 256) return n <= 192 ? 6u : 7u;
  return n <= 384 ? 8u : 9u;
}

struct Node {
  Node* next;
};

// Arena bounds [g_begin, g_end): initialized once in Enable() (g_end released first, then g_begin).
std::atomic<uint8_t*> g_begin{nullptr};
std::atomic<uint8_t*> g_end{nullptr};
// Piece class map (2 KB BSS for kMaxArena = 128 MB); written under Global::mutex before any block is handed out.
uint8_t g_piece_class[kMaxArena / kPiece];

struct Global {
  std::mutex mutex;
  Node* free[kClasses] = {};
  uint8_t* carve = nullptr;        // next uncarved 64 KB piece
  uint8_t* cursor[kClasses] = {};  // bump pointer inside current piece for class c
  uint8_t* limit[kClasses] = {};   // end of current piece for class c
  std::atomic<uint64_t> exhausted{0};
};

// Immortal singleton: never destroyed at process exit so late thread_local Cache destructors stay safe.
Global& G() {
  alignas(Global) static unsigned char storage[sizeof(Global)];
  static Global* g = new (storage) Global();
  return *g;
}

struct Cache {
  Node* free[kClasses] = {};
  uint32_t count[kClasses] = {};
  ~Cache();
};
thread_local Cache t_cache;

// Refill up to kBatch blocks of class c into tc; caller holds g.mutex.
void Refill(Global& g, Cache& tc, uint32_t c) {
  uint32_t got = 0;
  while (got < kBatch && g.free[c]) {
    Node* n = g.free[c];
    g.free[c] = n->next;
    n->next = tc.free[c];
    tc.free[c] = n;
    ++got;
  }
  const uint32_t size = kSize[c];
  uint8_t* const begin = g_begin.load(std::memory_order_relaxed);
  uint8_t* const end = g_end.load(std::memory_order_relaxed);
  while (got < kBatch) {
    if (!g.cursor[c] || g.cursor[c] + size > g.limit[c]) {
      if (!g.carve || g.carve + kPiece > end) {
        g.exhausted.fetch_add(1, std::memory_order_relaxed);
        break;
      }
      g_piece_class[size_t(g.carve - begin) / kPiece] = uint8_t(c);
      g.cursor[c] = g.carve;
      g.limit[c] = g.carve + kPiece;
      g.carve += kPiece;
    }
    Node* n = reinterpret_cast<Node*>(g.cursor[c]);
    g.cursor[c] += size;
    n->next = tc.free[c];
    tc.free[c] = n;
    ++got;
  }
  tc.count[c] += got;
}

// Return blocks of class c from tc down to 'keep' back to the global list.
void Release(Cache& tc, uint32_t c, uint32_t keep) {
  Global& g = G();
  std::lock_guard lock(g.mutex);
  while (tc.count[c] > keep && tc.free[c]) {
    Node* n = tc.free[c];
    tc.free[c] = n->next;
    --tc.count[c];
    n->next = g.free[c];
    g.free[c] = n;
  }
  if (!tc.free[c]) tc.count[c] = 0;
}

Cache::~Cache() {
  for (uint32_t c = 0; c < kClasses; ++c) {
    if (count[c]) Release(*this, c, 0);
  }
}

[[gnu::always_inline]] inline void* SmallNew(size_t n) {
  if (n - 1 < kMaxSmall && g_begin.load(std::memory_order_acquire)) [[likely]] {
    const uint32_t c = ClassOf(n);
    Cache& tc = t_cache;
    if (!tc.free[c]) [[unlikely]] {
      Global& g = G();
      std::lock_guard lock(g.mutex);
      Refill(g, tc, c);
    }
    if (Node* blk = tc.free[c]) [[likely]] {
      tc.free[c] = blk->next;
      --tc.count[c];
      return blk;
    }
  }
  return nullptr;
}

[[gnu::always_inline]] inline bool SmallDelete(void* p) {
  uint8_t* const b = g_begin.load(std::memory_order_acquire);
  uint8_t* const q = static_cast<uint8_t*>(p);
  if (!b || q < b || q >= g_end.load(std::memory_order_relaxed)) return false;
  const uint32_t c = g_piece_class[size_t(q - b) / kPiece];
  Cache& tc = t_cache;
  Node* n = static_cast<Node*>(p);
  n->next = tc.free[c];
  tc.free[c] = n;
  if (++tc.count[c] > kKeep) [[unlikely]] {
    Release(tc, c, kKeep / 2);
  }
  return true;
}

void* SystemNew(size_t n) {
  for (;;) {
    if (void* p = std::malloc(n ? n : 1)) return p;
    std::new_handler h = std::get_new_handler();
    if (!h) throw std::bad_alloc();
    h();
  }
}

}  // namespace

namespace fh1::small_alloc {

void Enable() {
  const int mb = REXCVAR_GET(fh1_small_alloc_mb);
  if (mb <= 0 || g_begin.load(std::memory_order_acquire)) return;
  const size_t bytes = std::min(size_t(mb) << 20, kMaxArena);
  // The loader's copy of the code that fh1_code_blocks.cpp moved, if it is large enough: memory with no other use.
  void* arena = fh1::code_blocks::TakeOldCopy(bytes);
  if (!arena) arena = memalign(kPiece, bytes);
  if (!arena) {
    REXLOG_WARN("[alloc] fh1_small_alloc_mb: {} MB not available; keeping system allocator", mb);
    return;
  }
  {
    Global& g = G();
    std::lock_guard lock(g.mutex);
    g.carve = static_cast<uint8_t*>(arena);
  }
  g_end.store(static_cast<uint8_t*>(arena) + bytes, std::memory_order_release);
  g_begin.store(static_cast<uint8_t*>(arena), std::memory_order_release);
  REXLOG_INFO("[alloc] small C++ allocator active: <= {} B from {} MB arena (per-thread free lists)",
              kMaxSmall, bytes >> 20);
}

uint64_t Exhausted() { return G().exhausted.load(std::memory_order_relaxed); }

}  // namespace fh1::small_alloc

void* operator new(std::size_t n) {
  if (void* p = SmallNew(n)) return p;
  return SystemNew(n);
}
void* operator new[](std::size_t n) {
  if (void* p = SmallNew(n)) return p;
  return SystemNew(n);
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  if (void* p = SmallNew(n)) return p;
  return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  if (void* p = SmallNew(n)) return p;
  return std::malloc(n ? n : 1);
}
void operator delete(void* p) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}
void operator delete[](void* p) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}
void operator delete(void* p, const std::nothrow_t&) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}
void operator delete[](void* p, const std::nothrow_t&) noexcept {
  if (p && !SmallDelete(p)) std::free(p);
}

#else

namespace fh1::small_alloc {
void Enable() {}
uint64_t Exhausted() { return 0; }
}  // namespace fh1::small_alloc

#endif
