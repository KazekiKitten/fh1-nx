// FH1-nx - deko3d renderer: how fast speculative shader variants (the specialised ones: booleans, output masks, colour trims)
// may be made (RenderDk::ShaderDe). A draw that cannot have its variant now draws with the generic shader, the same pixels.
// A host test is in tools/tests/ritmo_test.cpp.
#pragma once

#include <cstdint>

namespace fh1::nativo {

inline constexpr uint32_t kTextosPorCuadro = 2;            // GLSL texts built a frame (tens of KB each)
inline constexpr uint32_t kCompilacionesEnVuelo = 6;       // queued and not finished
inline constexpr uint64_t kEntreCompilacionesNs = 500'000'000ull;  // between two that start
inline constexpr uint32_t kCodigoLlenoPorMil = 800;        // code block use past which only generic shaders load
inline constexpr uint32_t kCuadrosDeEspera = 16;           // a variant turned away is not asked for again for this long

// May another speculative compile start now?
inline bool PuedeCompilar(uint64_t encoladas, uint64_t terminadas, uint64_t ahora_ns, uint64_t ultima_ns) {
  return encoladas - terminadas < kCompilacionesEnVuelo && ahora_ns - ultima_ns >= kEntreCompilacionesNs;
}

}  // namespace fh1::nativo
