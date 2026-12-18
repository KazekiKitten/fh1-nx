// renut-ultimate (2026-12-13, game-code batch 3, ideas 204 and 206): the Switch's data caches and how long a thread waits for
// them, one thread's accesses after another. Used by the live census (miss_census.cpp, in a PC census build) and by the
// replay of a trace (tools/miss_replay.cpp), so both say the same.
//
// The Cortex-A57: L1D 32 KB, 2 ways, 64-byte lines; L2 2 MB, 16 ways, shared by the four cores. The numbers that no manual gives
// are fitted to the console (Beautiful Katamari, the title and the demos, the main thread with five sets of prefetch rules: 30.5,
// 27.0, 27.2, 25.9 and 25.2 % of a core; the model says 30.5, 26.9, 27.3, 26.0 and 25.1): the game's data gets 6 of the
// L2's 16 ways (the renderer, the driver, the kernel and the code use the rest); a trip to the memory takes about 160 cycles at
// 1,963 MHz (80 ns), an L2 hit 21 (measured there: 12 ns); about 10 lines can be on their way into the L1 and 8 into the L2 for prefetches.
// An access and the instructions around it take two or three cycles where nothing is late; the window is about 16
// accesses (the load queue, more than the 128 instructions): a late load holds the thread up only once it is the oldest of those, and an access through a pointer that is
// late itself starts when the pointer is there.
#pragma once

#include <atomic>
#include <cstdint>

namespace renut::miss {

constexpr uint32_t kL1Sets = 256, kL2Sets = 2048, kL2MostWays = 16, kMostFills = 32;
// What the replay can be given other numbers for (tools/miss_replay.cpp: --l2, --memory, --window).
inline uint64_t kL2Cycles = 21, kMemoryCycles = 160;
inline uint32_t kWindow = 16;
inline uint32_t kFills = 10;      // lines on their way into the L1
inline uint32_t kFarFills = 8;    // and into the L2, for one core's prefetches

// The shared L2, without a lock: two threads in one set at once may lose an update, which a count can stand.
struct L2 {
  std::atomic<uint32_t> line[kL2Sets][kL2MostWays]{};  // line + 1, the most recent first
  int ways = 6;
  bool Touch(uint32_t n) {
    std::atomic<uint32_t>* s = line[n & (kL2Sets - 1)];
    const uint32_t t = n + 1;
    uint32_t carry = t;
    for (int i = 0; i < ways; ++i) {
      const uint32_t old = s[i].load(std::memory_order_relaxed);
      s[i].store(carry, std::memory_order_relaxed);
      if (old == t) return true;
      carry = old;
    }
    return false;
  }
};

// A line's regular steps: what the processor's own prefetcher follows.
struct Stride {
  uint32_t last = 0, conf = 0;
  int32_t step = 0;
  bool Miss(uint32_t line) {
    const int32_t d = int32_t(line - last);
    conf = d == step && d != 0 && d > -32 && d < 32 ? conf + 1 : 0;
    step = d;
    last = line;
    return conf >= 2;
  }
};

// One thread. Tag: what the caller wants to know again when the thread waits for an access.
template <class Tag>
struct Thread {
  struct Late {
    uint64_t ready = 0;
    uint32_t when = 0, value = 0;
    bool pointer = false, prefetch = false;  // prefetch: one that waits for a free buffer
    Tag tag{};
  };
  uint32_t now = 0;  // accesses so far
  uint64_t cycles = 0, waited = 0, prefetch_waited = 0, prefetches = 0;
  uint64_t fetched = 0;  // lines from the memory, asked for by the program or a prefetch: what the other threads pay for

  // The next access: the clock goes on, and wait(tag, cycles) says what the thread stood still for.
  template <class Wait>
  void Next(Wait&& wait) {
    ++now;
    cycles += 2 + (now & 1);
    while (tail_ != head_) {
      Late& l = late_[tail_ & 63];
      if (l.ready > cycles) {
        if (now - l.when < kWindow && head_ - tail_ < 60) return;
        const uint64_t stood = l.ready - cycles;
        cycles = l.ready;
        if (l.prefetch) {
          prefetch_waited += stood;
        } else {
          waited += stood;
          wait(l.tag, stood);
        }
      }
      ++tail_;
    }
  }
  struct Result {
    uint64_t ready;
    bool l1_miss, l2_miss;
  };
  // When the line of ea is there for this access, whose address is known from cycle `from` on.
  Result Access(L2& l2, Stride& stride, uint32_t ea, uint64_t from = 0) {
    const uint32_t line = ea >> 6;
    uint64_t at = from > cycles ? from : cycles;
    for (uint32_t k = tail_; k != head_; ++k) {
      const Late& l = late_[k & 63];
      if (l.pointer && ea - l.value < 4096u && l.ready > at) at = l.ready;
    }
    if (L1Touch(line)) {
      const Coming& c = coming_[line & 511];
      return {c.line == line && c.ready > at ? c.ready : at, false, false};
    }
    const bool regular = stride.Miss(line), in_l2 = l2.Touch(line) || regular;  // on a stride: its own prefetcher had it there
    return {Fetch(line, at, in_l2, false), true, !in_l2};
  }
  // Another thread wrote the line: this one's copy is gone.
  void Lose(uint32_t line) {
    uint32_t* s = l1_[line & (kL1Sets - 1)];
    if (s[0] == line + 1) s[0] = s[1], s[1] = 0;
    else if (s[1] == line + 1) s[1] = 0;
  }
  bool IsLate(uint64_t ready) const { return ready > cycles + 4; }
  void Wait(uint64_t ready, const Tag& tag) { late_[head_++ & 63] = {ready, now, 0, false, false, tag}; }
  // The access just made loaded this pointer: what goes through it waits for it.
  void Pointer(uint32_t value) {
    if (head_ == tail_) return;
    Late& l = late_[(head_ - 1) & 63];
    if (l.when == now) {
      l.pointer = true;
      l.value = value;
    }
  }
  void Prefetch(L2& l2, uint32_t ea, uint64_t at = 0) {
    ++prefetches;
    cycles += 2;  // the instruction and its address
    const uint32_t line = ea >> 6;
    if (!L1Touch(line)) Fetch(line, at > cycles ? at : cycles, l2.Touch(line), true);
  }
  void PrefetchFar(L2& l2, uint32_t ea, uint64_t at = 0) {  // into the L2 only: none of the L1's line fill buffers
    ++prefetches;
    cycles += 2;  // the instruction and its address
    const uint32_t line = ea >> 6;
    const uint32_t* s = l1_[line & (kL1Sets - 1)];
    if (s[0] == line + 1 || s[1] == line + 1) return;
    if (l2.Touch(line)) return;
    ++fetched;
    if (at < cycles) at = cycles;
    uint64_t* b = &far_[0];
    for (uint32_t k = 1; k < kFarFills; ++k)
      if (far_[k] < *b) b = &far_[k];
    if (*b > at) Queue(at = *b);
    *b = at + kMemoryCycles;
    coming_[line & 511] = {line, *b};
  }

 private:
  struct Coming {
    uint32_t line = 0xFFFFFFFFu;
    uint64_t ready = 0;
  };
  uint32_t l1_[kL1Sets][2]{};
  Late late_[64];  // late_[tail_..head_), the oldest at the tail
  uint32_t head_ = 0, tail_ = 0;
  Coming coming_[512];
  uint64_t fill_[kMostFills]{}, far_[kMostFills]{};

  bool L1Touch(uint32_t line) {
    uint32_t* s = l1_[line & (kL1Sets - 1)];
    const uint32_t t = line + 1;
    if (s[0] == t) return true;
    const bool hit = s[1] == t;
    s[1] = s[0];
    s[0] = t;
    return hit;
  }
  // A prefetch that finds no free buffer stands in the window until there is one, as a late load does.
  void Queue(uint64_t ready) {
    if (head_ - tail_ < 62) late_[head_++ & 63] = {ready, now, 0, false, true, {}};
  }
  // A line from the L2 or the memory, asked for at `at`: when it is there.
  uint64_t Fetch(uint32_t line, uint64_t at, bool in_l2, bool prefetch) {
    uint64_t* b = &fill_[0];
    for (uint32_t k = 1; k < kFills; ++k)
      if (fill_[k] < *b) b = &fill_[k];
    if (*b > at) {
      at = *b;
      if (prefetch) Queue(at);
    }
    const Coming& c = coming_[line & 511];
    fetched += !in_l2;
    *b = in_l2 ? (c.line == line && c.ready > at ? c.ready : at) + kL2Cycles : at + kMemoryCycles;  // or still on its way to the L2
    coming_[line & 511] = {line, *b};
    return *b;
  }
};

// The last pointers a thread loaded: which of them an address goes through (0 to 4,095 bytes behind it, the latest first).
template <class Site>
struct Pointers {
  static constexpr uint32_t kMost = 256;
  struct Entry {
    uint32_t value = 0, when = 0;
    Site site{};
  } at[kMost];
  uint32_t head = 0;
  struct Source {
    Site site{};
    uint32_t off = 0, lead = 0;
  };
  Source Find(uint32_t ea, uint32_t now) const {
    for (uint32_t k = 1; k <= kMost; ++k) {
      const Entry& l = at[(head - k) & (kMost - 1)];
      if (!l.site) break;
      const uint32_t off = ea - l.value;
      if (off < 4096) return {l.site, off, now - l.when};
    }
    return {};
  }
  // One entry a value: the first load of a pointer in a while is the one a prefetch can look ahead from.
  void Add(uint32_t value, uint32_t now, Site site) {
    for (uint32_t k = 1; k <= 24; ++k)
      if (at[(head - k) & (kMost - 1)].value == value) return;
    at[head++ & (kMost - 1)] = {value, now, site};
  }
};

}  // namespace renut::miss
