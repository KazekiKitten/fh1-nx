// Forza Horizon 1 (FH1-nx, from sa2-nx): profile collection for profile-guided optimisation (PGO).
//
// The instrumented Switch build (cmake -DFH1_PGO=generate) counts every branch of the game code and the app. GCC's
// usual way to save the counts (libgcov writing a .gcda file per object at exit, at the build machine's paths) does
// not fit the Switch: the process is often closed from the HOME menu without exiting, and those paths do not exist
// there. So the build registers each object's counts in a section (-fprofile-info-section=gcov_info) instead, and
// this file streams them all into one file, pgo/fh1_pgo_<N>.stream next to the NRO (N = this session):
//   - every 2 minutes, when the game loses focus (HOME menu) and at exit;
//   - the whole session each time (the counts only grow), replacing the previous dump through a .tmp file, so a dump
//     cut short (console switched off) leaves the previous one.
// On the PC, tools/pgo_merge.sh turns every session's stream into .gcda files next to the build's objects
// (gcov-tool merge-stream, which adds sessions together), and the next build with -DFH1_PGO=use reads them.

#include "fh1_pgo.h"

#if defined(FH1_PGO_GENERATE)

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

extern "C" {  // GCC's gcov.h has no C++ guard of its own
#include <gcov.h>
}

#include <rex/filesystem.h>
#if defined(__SWITCH__)
#include <switch.h>
#endif

// One pointer per instrumented object, in the section GNU ld brackets with these two symbols.
extern "C" const struct gcov_info* const __start_gcov_info[];
extern "C" const struct gcov_info* const __stop_gcov_info[];

namespace fh1nx::pgo {
namespace {

constexpr auto kPeriod = std::chrono::minutes(2);

std::mutex g_dump_mutex;  // one dump at a time (the thread, focus loss, exit)
std::filesystem::path g_file;
std::filesystem::path g_indirect_file;
std::mutex g_thread_mutex;
std::condition_variable g_wake;
bool g_stop = false;

// Wave 6-C2: lock-free indirect-call census table (~4 MB static BSS, zero heap allocs).
constexpr uint32_t kIndirectSlots = 65536u;
constexpr uint32_t kIndirectMask = kIndirectSlots - 1u;
constexpr uint32_t kMaxProbe = 16u;
struct IndirectSite {
  std::atomic<uint64_t> key{0};
  std::atomic<uint64_t> total{0};
  std::atomic<uint32_t> targets[3]{};
  std::atomic<uint64_t> counts[3]{};
};
IndirectSite g_indirect_table[kIndirectSlots];

inline uint32_t HashIndirectKey(uint64_t key) noexcept {
  uint64_t h = key;
  h ^= h >> 30;
  h *= 0xBF58476D1CE4E5B9ull;
  h ^= h >> 27;
  h *= 0x94D049BB133111EBull;
  h ^= h >> 31;
  return static_cast<uint32_t>(h) & kIndirectMask;
}

void DumpIndirectLocked() {
  if (g_indirect_file.empty()) return;
  std::filesystem::path temporary = g_indirect_file;
  temporary += ".tmp";
  std::FILE* fp = std::fopen(temporary.string().c_str(), "wb");
  if (!fp) return;
  for (uint32_t i = 0; i < kIndirectSlots; ++i) {
    const uint64_t key = g_indirect_table[i].key.load(std::memory_order_acquire);
    if (!key) continue;
    const uint64_t total = g_indirect_table[i].total.load(std::memory_order_relaxed);
    if (!total) continue;
    const uint32_t fn = static_cast<uint32_t>((key & ~(1ull << 63)) >> 20);
    const uint32_t site = static_cast<uint32_t>(key & 0xFFFFFu);
    std::fprintf(fp, "%08X %u %llu", fn, site, static_cast<unsigned long long>(total));
    for (int k = 0; k < 3; ++k) {
      const uint32_t t = g_indirect_table[i].targets[k].load(std::memory_order_relaxed);
      const uint64_t c = g_indirect_table[i].counts[k].load(std::memory_order_relaxed);
      if (t && c) {
        std::fprintf(fp, " %08X:%llu", t, static_cast<unsigned long long>(c));
      }
    }
    std::fputc('\n', fp);
  }
  const bool closed = std::fclose(fp) == 0;
  if (!closed) return;
  std::error_code ec;
  std::filesystem::rename(temporary, g_indirect_file, ec);
  if (ec) {
    std::filesystem::remove(g_indirect_file, ec);
    std::filesystem::rename(temporary, g_indirect_file, ec);
  }
}
#if defined(__SWITCH__)
Thread g_switch_thread{};
bool g_switch_thread_started = false;
void SwitchPgoLoop(void*) {
  std::unique_lock<std::mutex> lock(g_thread_mutex);
  while (!g_wake.wait_for(lock, kPeriod, [] { return g_stop; })) {
    lock.unlock();
    DumpNow();
    lock.lock();
  }
}
#else
std::thread g_thread;
#endif

struct Stream {
  std::FILE* file = nullptr;
  bool ok = true;
  std::vector<std::unique_ptr<unsigned char[]>> allocations;  // libgcov's scratch buffers for one dump
};

void Write(const void* data, unsigned length, void* arg) {
  auto* s = static_cast<Stream*>(arg);
  if (s->ok && length && std::fwrite(data, 1, length, s->file) != length) s->ok = false;
}

void Filename(const char* name, void* arg) {
  __gcov_filename_to_gcfn(name, Write, arg);
}

void* Allocate(unsigned length, void* arg) {
  auto* s = static_cast<Stream*>(arg);
  s->allocations.push_back(std::make_unique<unsigned char[]>(length ? length : 1));
  return s->allocations.back().get();
}

}  // namespace

void DumpNow() {
  std::lock_guard<std::mutex> lock(g_dump_mutex);
  if (g_file.empty()) return;
  std::filesystem::path temporary = g_file;
  temporary += ".tmp";
  Stream stream;
  stream.file = std::fopen(temporary.string().c_str(), "wb");
  if (!stream.file) return;
  static std::vector<char> buffer(1 << 20);  // one SD write per MB instead of per record
  std::setvbuf(stream.file, buffer.data(), _IOFBF, buffer.size());
  const gcov_info* const* info = __start_gcov_info;
  const gcov_info* const* const end = __stop_gcov_info;
  __asm__("" : "+r"(info));  // as in GCC's manual: the compiler must not reason about the linker's symbols
  for (; info != end && stream.ok; ++info) {
    if (*info) __gcov_info_to_gcda(*info, Filename, Write, Allocate, &stream);
  }
  const bool closed = std::fclose(stream.file) == 0;
  if (!stream.ok || !closed) return;  // the previous complete dump stays
  std::error_code ec;
  std::filesystem::rename(temporary, g_file, ec);
  if (ec) {  // a file system that does not replace on rename
    std::filesystem::remove(g_file, ec);
    std::filesystem::rename(temporary, g_file, ec);
  }
  DumpIndirectLocked();
}

void Start() {
  const std::filesystem::path folder = rex::filesystem::GetExecutableFolder() / "pgo";
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  for (int n = 1; n < 100000; ++n) {
    const std::filesystem::path candidate = folder / ("fh1_pgo_" + std::to_string(n) + ".stream");
    std::filesystem::path temporary = candidate;
    temporary += ".tmp";
    if (!std::filesystem::exists(candidate, ec) && !std::filesystem::exists(temporary, ec)) {
      g_file = candidate;
      g_indirect_file = folder / ("fh1_indirect_" + std::to_string(n) + ".txt");
      break;
    }
  }
  if (g_file.empty()) return;
#if defined(__SWITCH__)
  // Port 701: use libnx Thread instead of std::thread on Switch.
  if (R_SUCCEEDED(threadCreate(&g_switch_thread, SwitchPgoLoop, nullptr, nullptr, 128 * 1024, 0x3B, 3))) {
    if (R_SUCCEEDED(threadStart(&g_switch_thread))) {
      g_switch_thread_started = true;
    } else {
      threadClose(&g_switch_thread);
    }
  }
#else
  g_thread = std::thread([] {
    std::unique_lock<std::mutex> lock(g_thread_mutex);
    while (!g_wake.wait_for(lock, kPeriod, [] { return g_stop; })) {
      lock.unlock();
      DumpNow();
      lock.lock();
    }
  });
#endif
}

void Stop() {
  {
    std::lock_guard<std::mutex> lock(g_thread_mutex);
    g_stop = true;
  }
  g_wake.notify_all();
#if defined(__SWITCH__)
  if (g_switch_thread_started) {
    threadWaitForExit(&g_switch_thread);
    threadClose(&g_switch_thread);
    g_switch_thread_started = false;
  }
#else
  if (g_thread.joinable()) g_thread.join();
#endif
  DumpNow();
}

}  // namespace fh1nx::pgo

extern "C" void RexIndirectCensus(unsigned function, unsigned site, unsigned target) noexcept {
  using namespace fh1nx::pgo;
  const uint64_t key = (uint64_t(function) << 20) | (uint64_t(site & 0xFFFFFu)) | (1ull << 63);
  const uint32_t base_idx = HashIndirectKey(key);
  IndirectSite* slot = nullptr;
  for (uint32_t p = 0; p < kMaxProbe; ++p) {
    IndirectSite& s = g_indirect_table[(base_idx + p) & kIndirectMask];
    uint64_t cur = s.key.load(std::memory_order_acquire);
    if (cur == key) {
      slot = &s;
      break;
    }
    if (cur == 0) {
      if (s.key.compare_exchange_strong(cur, key, std::memory_order_acq_rel, std::memory_order_acquire) ||
          cur == key) {
        slot = &s;
        break;
      }
    }
  }
  if (!slot) return;
  slot->total.fetch_add(1, std::memory_order_relaxed);
  if (!target) return;
  for (int k = 0; k < 3; ++k) {
    uint32_t cur = slot->targets[k].load(std::memory_order_relaxed);
    if (cur == target) {
      slot->counts[k].fetch_add(1, std::memory_order_relaxed);
      return;
    }
    if (cur == 0) {
      if (slot->targets[k].compare_exchange_strong(cur, target, std::memory_order_relaxed,
                                                   std::memory_order_relaxed) ||
          cur == target) {
        slot->counts[k].fetch_add(1, std::memory_order_relaxed);
        return;
      }
    }
  }
}

#else  // not the instrumented build

namespace fh1nx::pgo {
void Start() {}
void DumpNow() {}
void Stop() {}
}  // namespace fh1nx::pgo

// FH1_PGO=use keeps the call so the profile still matches the control flow (app/CMakeLists.txt); LTO removes it.
extern "C" void RexIndirectCensus(unsigned, unsigned, unsigned) noexcept {}

#endif
