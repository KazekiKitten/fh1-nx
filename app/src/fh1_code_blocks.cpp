// FH1-nx: the part of the code that runs, on 2 MB blocks (Switch only).
//
// hbloader reads the NRO to the start of the heap and maps it at an arbitrary address, so virtual and physical addresses
// don't line up modulo 2 MB and the kernel uses 4 KB pages. Some 13,000 functions run in a race, over 17 MB: the A57's
// 48-entry instruction TLB misses all the time, and its 1,024-entry second level is shared with the game's data. Here
// the same bytes are copied to a part of the heap that does line up and mapped at the same address: no pointer moves.
//
// From renut_nx_ultimate_base (sdk/src/ui/switch_code_blocks.cpp, kameo-nx 2026-11-05, on consoles since), whose swap is
// kStub, byte for byte. That one moves all of the text and the read-only data, 95 MB here, more than the heap has left.
// Differences:
//  - Only the start of .text moves, up to the marker at the end of app/hot_functions.ld, rounded up to a block.
//  - The loader's copy of that part becomes the small-block arena (fh1_small_alloc.cpp), so the memory is not lost.
//  - The swap is undone when the program returns to the loader, which would abort on code it did not map (title_relaunch,
//    live/xam_loader_nx.cpp; every other exit ends the process).
//
// Why it is safe: the swap runs from a page of its own and uses only registers and the stack; constructor 101 is the first
// one, no thread of ours exists yet; text has no relocations, so the copy is the original; the kernel compares the pages
// of an unmap with the ones that are mapped, so a wrong guess about the loader changes nothing.

#include "fh1_code_blocks.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(fh1_code_blocks, true, "FH1/Performance",
                    "Switch: moves the code that runs (18 MB) to memory the CPU can map in 2 MB blocks, for fewer "
                    "instruction TLB misses. Only fh1nx.toml can turn it off")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 refuses the system calls of the swap

#include <malloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <switch.h>

#include "fh1_tu4_launch_core.h"  // TomlValue: the cvars are not read yet

extern "C" {
extern char _start;  // the first instruction (__start__ is an absolute symbol, never relocated)
extern int __system_argc;
extern char** __system_argv;

// app/hot_functions.ld puts this after the last function that runs.
__attribute__((section(".text.fh1_hot_text_end"), used, noinline)) void fh1_hot_text_end() { __asm__ volatile(""); }
}

namespace {

constexpr u64 kBlock = 0x200000;
constexpr u64 kPage = 0x1000;
constexpr u64 kMostMoved = 32 * 1024 * 1024;  // more: the program was linked without the ordering file

// The layout kStub reads.
struct Segment {
  u64 va;
  u64 old_src;
  u64 new_src;
  u64 size;
  u64 perm;
};
struct Args {
  u32 process;
  u32 count;
  Segment seg[1];
};
static_assert(sizeof(Segment) == 40 && __builtin_offsetof(Args, seg) == 8, "kStub reads this layout");

/*
 * u32 stub(Args*): for each segment, unmap the old copy, map the new one and set its permission. Returns 0, or the
 * kernel's result. If the new copy is refused the old one goes back, so a segment is always mapped when it returns. If
 * that fails too, nothing can run: brk. Assembled by devkitA64's as (data rather than a function, so that no
 * compiler option can add a call to it). 0x78 svcUnmapProcessCodeMemory, 0x77 svcMapProcessCodeMemory,
 * 0x73 svcSetProcessMemoryPermission.
 */
const u32 kStub[] = {
    // stub
    0xa9bd53f3,  //   0: stp x19, x20, [sp, #-48]!
    0xa9015bf5,  //   4: stp x21, x22, [sp, #16]
    0xf90013f7,  //   8: str x23, [sp, #32]
    0xaa0003f3,  //   c: mov x19, x0
    0xb9400274,  //  10: ldr w20, [x19]
    0xb9400675,  //  14: ldr w21, [x19, #4]
    0x91002276,  //  18: add x22, x19, #0x8
    // next
    0x34000595,  //  1c: cbz w21, cc <ok>
    0x2a1403e0,  //  20: mov w0, w20
    0xf94002c1,  //  24: ldr x1, [x22]
    0xf94006c2,  //  28: ldr x2, [x22, #8]
    0xf9400ec3,  //  2c: ldr x3, [x22, #24]
    0xd4000f01,  //  30: svc #0x78
    0x350004e0,  //  34: cbnz w0, d0 <out>
    0x2a1403e0,  //  38: mov w0, w20
    0xf94002c1,  //  3c: ldr x1, [x22]
    0xf9400ac2,  //  40: ldr x2, [x22, #16]
    0xf9400ec3,  //  44: ldr x3, [x22, #24]
    0xd4000ee1,  //  48: svc #0x77
    0x2a0003f7,  //  4c: mov w23, w0
    0x350001c0,  //  50: cbnz w0, 88 <put_back>
    0x2a1403e0,  //  54: mov w0, w20
    0xf94002c1,  //  58: ldr x1, [x22]
    0xf9400ec2,  //  5c: ldr x2, [x22, #24]
    0xf94012c3,  //  60: ldr x3, [x22, #32]
    0xd4000e61,  //  64: svc #0x73
    0x2a0003f7,  //  68: mov w23, w0
    0x340002a0,  //  6c: cbz w0, c0 <done_one>
    0x2a1403e0,  //  70: mov w0, w20
    0xf94002c1,  //  74: ldr x1, [x22]
    0xf9400ac2,  //  78: ldr x2, [x22, #16]
    0xf9400ec3,  //  7c: ldr x3, [x22, #24]
    0xd4000f01,  //  80: svc #0x78
    0x350002e0,  //  84: cbnz w0, e0 <dead>
    // put_back
    0x2a1403e0,  //  88: mov w0, w20
    0xf94002c1,  //  8c: ldr x1, [x22]
    0xf94006c2,  //  90: ldr x2, [x22, #8]
    0xf9400ec3,  //  94: ldr x3, [x22, #24]
    0xd4000ee1,  //  98: svc #0x77
    0x35000220,  //  9c: cbnz w0, e0 <dead>
    0x2a1403e0,  //  a0: mov w0, w20
    0xf94002c1,  //  a4: ldr x1, [x22]
    0xf9400ec2,  //  a8: ldr x2, [x22, #24]
    0xf94012c3,  //  ac: ldr x3, [x22, #32]
    0xd4000e61,  //  b0: svc #0x73
    0x35000160,  //  b4: cbnz w0, e0 <dead>
    0x2a1703e0,  //  b8: mov w0, w23
    0x14000005,  //  bc: b d0 <out>
    // done_one
    0x9100a2d6,  //  c0: add x22, x22, #0x28
    0x510006b5,  //  c4: sub w21, w21, #0x1
    0x17ffffd5,  //  c8: b 1c <next>
    // ok
    0x52800000,  //  cc: mov w0, #0x0
    // out
    0xf94013f7,  //  d0: ldr x23, [sp, #32]
    0xa9415bf5,  //  d4: ldp x21, x22, [sp, #16]
    0xa8c353f3,  //  d8: ldp x19, x20, [sp], #48
    0xd65f03c0,  //  dc: ret
    // dead
    0xd4200000,  //  e0: brk #0x0
};

char g_note[256] = "[code blocks] did not run";

constinit struct Moved {  // set before the other constructors run: no constructor of its own may clear it
  void* stub_heap = nullptr;  // the swap's page: its heap memory and where it runs
  void* stub = nullptr;
  Segment seg = {};  // as swapped at the start
  bool old_copy_taken = false;
  LoaderReturnFn loader = nullptr;
} g_moved;

u32 Swap(const Segment& seg) {
  Args args = {envGetOwnProcessHandle(), 1, {seg}};
  return reinterpret_cast<u32 (*)(Args*)>(g_moved.stub)(&args);
}

// A page of code from the heap, at a free address of the code region.
bool MapStub(Handle proc) {
  void* page = memalign(kPage, kPage);
  if (!page) return false;
  std::memset(page, 0, kPage);
  std::memcpy(page, kStub, sizeof(kStub));
  armDCacheFlush(page, kPage);
  virtmemLock();
  void* va = virtmemFindCodeMemory(kPage, kPage);
  Result rc = va ? svcMapProcessCodeMemory(proc, reinterpret_cast<u64>(va), reinterpret_cast<u64>(page), kPage) : 1;
  virtmemUnlock();
  if (R_SUCCEEDED(rc)) {
    rc = svcSetProcessMemoryPermission(proc, reinterpret_cast<u64>(va), kPage, Perm_Rx);
    if (R_FAILED(rc)) svcUnmapProcessCodeMemory(proc, reinterpret_cast<u64>(va), reinterpret_cast<u64>(page), kPage);
  }
  if (R_FAILED(rc)) {
    std::free(page);
    return false;
  }
  g_moved.stub_heap = page;
  g_moved.stub = va;
  return true;
}

void UnmapStub() {
  svcUnmapProcessCodeMemory(envGetOwnProcessHandle(), reinterpret_cast<u64>(g_moved.stub),
                            reinterpret_cast<u64>(g_moved.stub_heap), kPage);
}

// The loader's code goes back where it was, with no heap memory left lent, then the loader takes over.
void NX_NORETURN ReturnToLoader(int rc) {
  const Segment& s = g_moved.seg;
  std::memcpy(reinterpret_cast<void*>(s.old_src), reinterpret_cast<const void*>(s.va), s.size);
  armDCacheFlush(reinterpret_cast<void*>(s.old_src), s.size);
  Swap({s.va, s.new_src, s.old_src, s.size, s.perm});
  UnmapStub();
  g_moved.loader(rc);
  __builtin_unreachable();
}

void Apply(Handle proc) {
  const auto skip = [](const char* why, u64 value) {
    std::snprintf(g_note, sizeof(g_note), "[code blocks] left where it is: %s (0x%llX)", why,
                  static_cast<unsigned long long>(value));
  };
  const u64 text_va = reinterpret_cast<u64>(&_start);
  MemoryInfo text = {}, old = {};
  u32 page_info = 0;
  if (R_FAILED(svcQueryMemory(&text, &page_info, text_va)) || text.addr != text_va || (text.perm & Perm_Rx) != Perm_Rx) {
    return skip("the text is not what was expected", text.addr);
  }
  const u32 type = text.type & 0xFF;
  if (type != MemType_ModuleCodeStatic && type != MemType_ModuleCodeMutable) {
    return skip("the text is not mapped by a loader", type);
  }
  const u64 hot_end = reinterpret_cast<u64>(&fh1_hot_text_end);
  const u64 size = std::min((hot_end + kBlock - 1) & ~(kBlock - 1), text_va + text.size) - text_va;
  if (size > kMostMoved) return skip("the hot functions are not together", size);

  // The loader's copy: the start of the heap, lent to the kernel.
  u64 heap = 0;
  if (R_FAILED(svcGetInfo(&heap, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
      R_FAILED(svcQueryMemory(&old, &page_info, heap)) || !(old.attr & MemAttr_IsBorrowed)) {
    return skip("the loader's copy is not at the start of the heap", old.attr);
  }

  // Whole pages are lent to the kernel: the last one stays clear of the next allocation's header. Never freed.
  const u64 lead = text_va & (kBlock - 1);
  void* raw = memalign(kBlock, lead + size + kPage);
  if (!raw) return skip("no memory for the copy", size);
  const u64 copy = reinterpret_cast<u64>(raw) + lead;
  std::memcpy(reinterpret_cast<void*>(copy), reinterpret_cast<const void*>(text_va), size);
  armDCacheFlush(reinterpret_cast<void*>(copy), size);
  if (!MapStub(proc)) {
    std::free(raw);
    return skip("the swap's page could not be mapped", 0);
  }
  const Segment seg = {text_va, heap, copy, size, Perm_Rx};
  if (const u32 rc = Swap(seg)) {
    UnmapStub();
    std::free(g_moved.stub_heap);
    std::free(raw);
    return skip("the kernel refused the swap", rc);
  }
  g_moved.seg = seg;
  g_moved.loader = envGetExitFuncPtr();
  if (g_moved.loader) envSetExitFuncPtr(ReturnToLoader);
  std::snprintf(g_note, sizeof(g_note), "[code blocks] %llu KB of code (%llu KB run) in line with 2 MB blocks at 0x%llX",
                static_cast<unsigned long long>(size >> 10), static_cast<unsigned long long>((hot_end - text_va) >> 10),
                static_cast<unsigned long long>(text_va));
}

__attribute__((constructor(101))) void Start() {
  const Handle proc = envGetOwnProcessHandle();
  if (proc == INVALID_HANDLE) {
    std::snprintf(g_note, sizeof(g_note), "[code blocks] left where it is: no loader (an emulator)");
    return;
  }
  const std::string self = __system_argc > 0 ? __system_argv[0] : "";
  if (fh1nx::tu4::TomlValue(self.substr(0, self.rfind('/') + 1) + "fh1nx.toml", "fh1_code_blocks") == "false") {
    std::snprintf(g_note, sizeof(g_note), "[code blocks] off (fh1_code_blocks = false)");
    return;
  }
  Apply(proc);
}

}  // namespace

namespace fh1::code_blocks {

const char* Note() { return g_note; }

void* TakeOldCopy(size_t bytes) {
  if (g_moved.old_copy_taken || g_moved.seg.size < bytes) return nullptr;
  MemoryInfo now = {};  // the kernel gave it back as plain heap memory
  u32 page_info = 0;
  if (R_FAILED(svcQueryMemory(&now, &page_info, g_moved.seg.old_src)) || (now.perm & Perm_Rw) != Perm_Rw ||
      (now.attr & MemAttr_IsBorrowed) || now.addr + now.size < g_moved.seg.old_src + bytes) {
    return nullptr;
  }
  g_moved.old_copy_taken = true;
  return reinterpret_cast<void*>(g_moved.seg.old_src);
}

}  // namespace fh1::code_blocks

#else

namespace fh1::code_blocks {
const char* Note() { return "[code blocks] Switch 1 only"; }
void* TakeOldCopy(size_t) { return nullptr; }
}  // namespace fh1::code_blocks

#endif
