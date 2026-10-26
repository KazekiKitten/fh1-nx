// FH1-nx replay NRO: ReXGlue's guest memory (rex/memory.h, rex/system/xmemory.h) as the renderer uses it: one block
// standing for the 512 MB of guest physical memory, which the replay fills from the frame dump's blocks.
//
// TranslatePhysical has ReXGlue's shape (an inline template over the physical base), so the renderer's code is the
// same in the replay and in the game build.

#pragma once

#include <cstddef>
#include <cstdint>

#include <rex/memory/utils.h>

namespace rex::memory {

inline constexpr uint32_t kMemoriaFisica = 512u << 20;

class Memory {
 public:
  explicit Memory(uint8_t* base) : physical_membase_(base) {}

  template <typename T = uint8_t*>
  inline T TranslatePhysical(uint32_t guest_address) const {
    return reinterpret_cast<T>(physical_membase_ + (guest_address & 0x1FFFFFFF));
  }

  uint8_t* physical_membase() const { return physical_membase_; }

 private:
  uint8_t* physical_membase_ = nullptr;
};

}  // namespace rex::memory
