// FH1-nx: a guest address as a host pointer, for the hand-written code that adds it to the guest base itself.
//
// On the first Switch the Xbox 360's mirrors of physical memory (0xC0000000, 0xE0000000) are mapped where the guest
// expects them and host = base + address. The Switch 2 has one copy, at 0xA0000000, and the address is moved onto it
// (rex::memory::detail::PhysicalHostOffset, the constant the generated code adds too).
#pragma once

#include <cstdint>

#include <rex/platform.h>
#include <rex/system/xmemory.h>

namespace fh1 {

// Below it, host = base + address on every platform.
#if REX_PLATFORM_SWITCH2
inline constexpr uint32_t kFinLlano = 0xC0000000u;
#else
inline constexpr uint32_t kFinLlano = 0xE0000000u;
#endif

[[gnu::always_inline]] inline uint8_t* Host(uint8_t* base, uint32_t a) {
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
}
[[gnu::always_inline]] inline const uint8_t* Host(const uint8_t* base, uint32_t a) {
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
}

}  // namespace fh1
