// FH1-nx: Guest memory pointer helper and static-link SDK export chaining for Switch NRO.
#pragma once

#include <cstdint>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

namespace forza {

using GuestFunc = void (*)(PPCContext&, uint8_t*);

inline uint8_t* GuestPtr(uint8_t* base, uint32_t address) {
  return rex::memory::GuestPtr<uint8_t*>(base, address);
}

inline const uint8_t* GuestPtr(const uint8_t* base, uint32_t address) {
  return rex::memory::GuestPtr<const uint8_t*>(const_cast<uint8_t*>(base), address);
}

}  // namespace forza

// Direct compile-time / link-time reference to the SDK's strong __sdk___imp__<Name> implementation
// (defined by REX_EXPORT_OVERRIDABLE / REX_EXPORT_STUB_OVERRIDABLE in sdk-fh1nx/include/rex/hook.h).
#define FORZA_SDK_ORIG(name)                                                               \
  ([]() -> ::forza::GuestFunc {                                                            \
    extern void __forza_sdk_orig_##name(PPCContext&, uint8_t*) asm("__sdk___imp__" #name); \
    return &__forza_sdk_orig_##name;                                                       \
  }())
