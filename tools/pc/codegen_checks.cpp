// FH1-nx: the PC side of two post-codegen steps (renut-nx app/src/cpu/banjo_codegen_checks.cpp, cut to what FH1's
// generated pch declares). Off the Switch, tools/flush_mode_flow.py's proven checks and tools/ro_constants.py's folded
// loads keep the old operation next to the new one and call these when the proof was wrong; the Switch build has the
// bare operation and needs none of this. Linked into the PC test executable (out/pc-fh1sdk) through its linker flags,
// so Pinyon Shift's tree stays unchanged (docs/building.md). Every difference goes to stderr; the totals at exit.
// FH1_VERIFY_LOG=<file> appends them there instead (the render-test runner drops the game's stderr on a pass).
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <unistd.h>

extern "C" {
volatile unsigned long long g_rex_flush_flow_checked = 0;  // lossy counts: "at least this many"
volatile unsigned long long g_rex_ro_checked = 0;
}

namespace {
std::atomic<unsigned long long> g_flush_wrong{0}, g_ro_wrong{0};

std::FILE* Out() {
  static std::FILE* out = [] {
    const char* path = std::getenv("FH1_VERIFY_LOG");
    std::FILE* f = path ? std::fopen(path, "a") : nullptr;
    if (f) std::setvbuf(f, nullptr, _IONBF, 0);  // the game may end without running static destructors
    return f ? f : stderr;
  }();
  return out;
}

void PrintTotals() {
  std::fprintf(Out(), "[verify] pid %d codegen checks: flush-mode flow %llu executed, %llu wrong; read-only constants "
                      "%llu executed, %llu wrong\n",
               static_cast<int>(getpid()), g_rex_flush_flow_checked, g_flush_wrong.load(), g_rex_ro_checked,
               g_ro_wrong.load());
}

struct Totals {
  Totals() {
    // Every 30 s as well: the game can end without running static destructors.
    std::thread([] {
      for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        PrintTotals();
      }
    }).detach();
  }
  ~Totals() { PrintTotals(); }
} g_totals;
}  // namespace

extern "C" void RexFlushFlowMismatch(int on) noexcept {
  if (g_flush_wrong.fetch_add(1, std::memory_order_relaxed) < 16) {
    std::fprintf(Out(), "[verify] DIFFERENCE: flush-mode flow: a check proven redundant had to switch the mode %s "
                         "(return address %p)\n",
                 on ? "on" : "off", __builtin_return_address(0));
  }
}

extern "C" void RexRoMismatch(unsigned address) noexcept {
  if (g_ro_wrong.fetch_add(1, std::memory_order_relaxed) < 16) {
    std::fprintf(Out(), "[verify] DIFFERENCE: read-only constants: guest memory at %08X does not hold the folded "
                         "constant\n",
                 address);
  }
}
