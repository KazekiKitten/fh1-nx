// FH1-nx: when frame generation may be tried again after a failure. Host test: tools/tests/lsfg_reintento_test.cpp.
#pragma once

#include <algorithm>
#include <cstdint>

namespace fh1::deko::lsfg {

// A shortage (memory, the thread) is tried again by itself after 5, 10, 20, 40 and then every 60 s; a permanent failure
// (the shader cache) only with other settings. Turning frame generation off forgets either (Olvidar).
class Reintento {
 public:
  // Returns the seconds until the next try, 0 for none.
  uint32_t Fallo(uint32_t ajustes, bool permanente, uint64_t ahora_ns) {
    veces_ = ajustes == ajustes_ ? veces_ + 1 : 1;
    ajustes_ = ajustes;
    const uint32_t espera = permanente ? 0 : std::min(60u, 5u << std::min(veces_ - 1, 4u));
    hasta_ns_ = permanente ? UINT64_MAX : ahora_ns + espera * 1'000'000'000ull;
    return espera;
  }
  bool Espera(uint32_t ajustes, uint64_t ahora_ns) const {
    return veces_ && ajustes == ajustes_ && ahora_ns < hasta_ns_;
  }
  void Olvidar() { *this = {}; }

 private:
  uint32_t ajustes_ = 0, veces_ = 0;
  uint64_t hasta_ns_ = 0;
};

}  // namespace fh1::deko::lsfg
