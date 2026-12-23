// fh1_dk_copias_z_r32f: a depth copy into Z24S8 (D24 -> float -> gl_FragDepth -> D24 -> float in the reader) must give
// the reader the float that the copy into R32F stores (D24 -> float), for the 2^24 depths there are. Holds with the
// texture unit's division rounded to nearest or up. Rounded down, the Z24S8 copy itself would lose one step of the
// upper half (n -> n - 1) and the R32F one would not: then R32F equals the zero-copy swap, not the old copy.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

int main() {
  constexpr double kMax = 16777215.0;
  uint32_t fallos = 0, fallos_abajo = 0;
  for (uint32_t n = 0; n <= 0xFFFFFF; ++n) {
    const double exacto = n / kMax;
    const float cerca = float(exacto);
    // However the texture unit rounds the division: to nearest, down or up one step.
    const float abajo = double(cerca) > exacto ? std::nextafter(cerca, 0.0f) : cerca;
    const float arriba = double(cerca) < exacto ? std::nextafter(cerca, 2.0f) : cerca;
    fallos_abajo += uint32_t(std::floor(double(abajo) * kMax + 0.5)) != n;
    for (const float f : {cerca, arriba}) {
      const uint32_t d24 = uint32_t(std::floor(double(f) * kMax + 0.5));
      // n back means the same read again; and the value must survive the float target bit by bit (no denormal, no -0).
      const bool normal = n == 0 ? std::bit_cast<uint32_t>(f) == 0 : std::isnormal(f);
      if (d24 != n || !normal) {
        if (fallos++ < 5) std::printf("depth %u: %a -> %u\n", n, double(f), d24);
      }
    }
  }
  std::printf("%s: %u failures in 2^24 depths (nearest, up); rounding down the old copy would change %u\n",
              fallos ? "FAILED" : "ok", fallos, fallos_abajo);
  return fallos != 0;
}
