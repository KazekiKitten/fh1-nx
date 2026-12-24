// FH1-nx: where the car physics natives (fh1_fisica_nativo.h, fh1_fisica_nativo2.h) find the wheel's and the car's
// fields in each version. They write the base game's offsets; for the base game these functions change nothing.
//
// The car holds its four wheel records from +6704 on. Title Update 4 put a counter and padding into the record (read
// operand by operand from both versions' code): +796 moved 4 bytes, everything from +800 on 16, so a record takes
// 1040 bytes instead of 1024 and what follows the four wheels moved 64. The other fields the natives use are the same.
#pragma once

#include <cstdint>

#include "fh1_tu4_natives.h"

namespace fh1::fisica {

constexpr uint32_t kRuedas = 6704, kPasoRuedaBase = 1024;

// A field of a wheel record.
constexpr uint32_t Rueda(uint32_t campo) {
#if FH1_IS_TITLE_UPDATE_V4
  return campo < 796 ? campo : campo < 800 ? campo + 4 : campo + 16;
#else
  return campo;
#endif
}

constexpr uint32_t kPasoRueda = Rueda(kPasoRuedaBase);

// A field of the car, in or outside its wheels.
constexpr uint32_t Coche(uint32_t campo) {
  if (campo < kRuedas) return campo;
  const uint32_t d = campo - kRuedas, k = d / kPasoRuedaBase;
  return k < 4 ? kRuedas + k * kPasoRueda + Rueda(d % kPasoRuedaBase) : campo + 4 * (kPasoRueda - kPasoRuedaBase);
}

}  // namespace fh1::fisica
