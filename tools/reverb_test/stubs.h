// FH1-nx: what the host tests of the hand-written natives need from the runtime: fixed FP mode on, the physical
// offset, memmove, and empty counters and logger (only the copies' trap paths and census hooks reach them). The
// copies' IEEE variants are never reached in fixed FP mode.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>

REX_RUNTIME_DATA std::atomic<bool> rex::ppc::g_fixed_fp_mode{true};
REX_RUNTIME_DATA std::atomic<int> rex::ppc::g_db16cyc_hint{0};
extern "C" {
uint32_t rex_physical_host_offset_e0 = 0;
volatile unsigned long long g_rex_ro_checked = 0;
void RexRoMismatch(unsigned) noexcept {}
}

// The runtime's counters and logger, which only the copy's trap path and census hooks reach.
void rex::syscount::Census(unsigned, uint64_t) {}
void rex::syscount::CensusSite(unsigned) {}
rex::LogCategoryId rex::RegisterLogCategory(const char*) { return rex::LogCategoryId(0); }
spdlog::logger* rex::GetLoggerRaw(rex::LogCategoryId) { return nullptr; }

#define FH1_IEEE_STUB(n) FH1_IEEE_STUB_(n)  // the name may be a macro (fh1_tu4_natives.h)
#define FH1_IEEE_STUB_(n)                                                     \
  extern "C" REX_FUNC(ieee_##n) {                                              \
    std::fprintf(stderr, "ieee_" #n " reached: fixed FP mode is off\n");        \
    std::abort();                                                              \
  }

extern "C" REX_FUNC(rexcrt_memmove) { std::memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }

