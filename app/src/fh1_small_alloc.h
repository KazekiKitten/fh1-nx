// FH1-nx: per-thread small-block allocator for host C++ allocations + thread-safe _sbrk_r (Switch only).
// Ported from blur-nx (#220 / ae5e607a) via sleeping-dogs-nx / renut_nx_ultimate_base (port 151).

#pragma once

#include <cstdint>

namespace fh1::small_alloc {

// Allocates the small-block arena once (sized by fh1_small_alloc_mb, default 16 MB; 0 disables)
// and activates the per-thread lock-free fast path in global operator new/delete.
void Enable();

// Number of times a thread-local refill fell back to the system allocator because the arena was full.
uint64_t Exhausted();

}  // namespace fh1::small_alloc
