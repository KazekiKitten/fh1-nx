// FH1-nx - pure CPU texture format conversions for the deko3d renderer (no deko3d/libnx dependencies so they can be
// host-unit-tested directly):
//   - k_DXT3A (guest format 58): 4-bit explicit alpha 4x4 blocks -> R8_Unorm
//   - Xenos PWL gamma-to-linear and per-channel sign decoding (unsigned / signed / biased / gamma)
//   - Uncompressed memory textures with exp_adjust, gamma without hardware sRGB, or mixed per-channel signs -> 16F
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fh1::nativo {

// IEEE-754 binary32 -> binary16 (round to nearest even, finite-clamped so scaled HDR textures never emit Inf/NaN).
inline uint16_t FloatAHalf(float v) {
  if (!(v == v)) {
    return 0;  // NaN -> +0
  }
  constexpr float kMaxHalf = 65504.0f;
  if (v > kMaxHalf) v = kMaxHalf;
  if (v < -kMaxHalf) v = -kMaxHalf;
#if defined(__aarch64__) && defined(__FLT16_MAX__)
  return std::bit_cast<uint16_t>(static_cast<__fp16>(v));
#else
  const uint32_t bits = std::bit_cast<uint32_t>(v);
  const uint16_t sign = uint16_t((bits >> 16) & 0x8000u);
  const int32_t exp = int32_t((bits >> 23) & 0xFFu) - 127;
  uint32_t mant = bits & 0x7FFFFFu;
  if (exp < -24) {
    return sign;  // underflows to signed zero
  }
  if (exp < -14) {
    // Subnormal half: implicit leading 1 shifted right by (-14 - exp) + 13 bits.
    mant |= 0x800000u;
    const uint32_t shift = uint32_t(-14 - exp + 13);
    const uint32_t half_mant = mant >> shift;
    const uint32_t rem = mant & ((1u << shift) - 1u);
    const uint32_t halfway = 1u << (shift - 1u);
    uint32_t rounded = half_mant + ((rem > halfway || (rem == halfway && (half_mant & 1u))) ? 1u : 0u);
    return uint16_t(sign | rounded);
  }
  // Normal half: round mantissa from 23 bits to 10 bits (shift 13) with round-to-nearest-even.
  const uint32_t round_bit = 1u << 12;
  const uint32_t rem = mant & 0x1FFFu;
  uint32_t half_mant = mant >> 13;
  if (rem > round_bit || (rem == round_bit && (half_mant & 1u))) {
    ++half_mant;
  }
  int32_t half_exp = exp + 15;
  if (half_mant >= 0x400u) {
    half_mant = 0;
    ++half_exp;
  }
  if (half_exp >= 31) {
    return uint16_t(sign | 0x7BFFu);  // max finite
  }
  return uint16_t(sign | (uint32_t(half_exp) << 10) | half_mant);
#endif
}

// IEEE-754 binary16 -> binary32.
inline float HalfAFloat(uint16_t h) {
#if defined(__aarch64__) && defined(__FLT16_MAX__)
  return static_cast<float>(std::bit_cast<__fp16>(h));
#else
  const uint32_t sign = uint32_t(h & 0x8000u) << 16;
  const uint32_t exp = (h >> 10) & 0x1Fu;
  const uint32_t mant = h & 0x3FFu;
  if (exp == 0) {
    if (mant == 0) {
      return std::bit_cast<float>(sign);
    }
    // Subnormal half.
    float val = std::ldexp(float(mant), -24);
    return sign ? -val : val;
  }
  if (exp == 31) {
    const uint32_t fbits = sign | 0x7F800000u | (mant << 13);
    return std::bit_cast<float>(fbits);
  }
  const uint32_t fbits = sign | ((exp + 112u) << 23) | (mant << 13);
  return std::bit_cast<float>(fbits);
#endif
}

// Exact Xenos piecewise-linear gamma-to-linear curve (DxbcShaderTranslator::PWLGammaToLinear).
inline float XenosGammaALineal(float g) {
  if (!(g > 0.0f)) {
    return 0.0f;
  }
  if (g > 1.0f) {
    g = 1.0f;
  }
  float escala, despl;
  if (g >= 96.0f / 255.0f) {
    if (g >= 192.0f / 255.0f) {
      escala = 8.0f / 1024.0f;
      despl = -1024.0f;
    } else {
      escala = 4.0f / 1024.0f;
      despl = -256.0f;
    }
  } else if (g >= 64.0f / 255.0f) {
    escala = 2.0f / 1024.0f;
    despl = -64.0f;
  } else {
    escala = 1.0f / 1024.0f;
    despl = 0.0f;
  }
  float lin = g * (255.0f * 1024.0f) * escala + despl;
  lin += std::trunc(lin * escala);
  return lin * (1.0f / 1023.0f);
}

// Decodes an N-bit integer texture channel according to Xenos TextureSign (0=unsigned, 1=signed, 2=biased, 3=gamma).
inline float DecodificarCanalXenos(uint32_t crudo, uint32_t bits, uint32_t signo) {
  const uint32_t mascara = (1u << bits) - 1u;
  const uint32_t u = crudo & mascara;
  switch (signo & 0x3u) {
    case 1: {  // kSigned (two's complement SNORM)
      const int32_t s = int32_t(u << (32u - bits)) >> (32u - bits);
      const float max_pos = float((1u << (bits - 1u)) - 1u);
      return std::max(-1.0f, float(s) / max_pos);
    }
    case 2:  // kBiased (2 * unorm - 1)
      return 2.0f * (float(u) / float(mascara)) - 1.0f;
    case 3:  // kGamma (Xenos PWL gamma -> linear)
      return XenosGammaALineal(float(u) / float(mascara));
    default:  // kUnsigned
      return float(u) / float(mascara);
  }
}

// Unpacks untiled, endian-swapped Xenos k_DXT3A (format 58, 8 bytes per 4x4 block: 4 rows of 4x4-bit alpha nibbles)
// into a tightly packed R8_Unorm image of size ancho_out x alto_out (matching texture_load_dxt3a_cs.h).
inline void ConvertirDxt3aAR8(const uint8_t* origen, uint32_t bx_host, uint32_t by_host, uint32_t ancho_out,
                              uint32_t alto_out, uint8_t* destino) {
  for (uint32_t by = 0; by < by_host; ++by) {
    const uint32_t y_base = by * 4u;
    if (y_base >= alto_out) {
      break;
    }
    const uint32_t r_max = std::min<uint32_t>(4u, alto_out - y_base);
    for (uint32_t bx = 0; bx < bx_host; ++bx) {
      const uint32_t x_base = bx * 4u;
      if (x_base >= ancho_out) {
        break;
      }
      const uint32_t c_max = std::min<uint32_t>(4u, ancho_out - x_base);
      const uint8_t* blk = origen + (size_t(by) * bx_host + bx) * 8u;
      for (uint32_t r = 0; r < r_max; ++r) {
        const uint16_t w = uint16_t(blk[r * 2u]) | (uint16_t(blk[r * 2u + 1u]) << 8);
        uint8_t* dst = destino + size_t(y_base + r) * ancho_out + x_base;
        for (uint32_t c = 0; c < c_max; ++c) {
          const uint8_t n = uint8_t((w >> (c * 4u)) & 0xFu);
          dst[c] = uint8_t((n << 4) | n);
        }
      }
    }
  }
}

// Converts n_texels of an uncompressed integer guest texture (already untiled and byte-swapped into host order) into
// tightly packed IEEE-754 half-float texels (1, 2, or 4 channels matching the source format), applying per-channel
// Xenos signs and the fetch exp_adjust scale factor (2^exp_adjust on all channels).
inline bool ConvertirUncompAHalf(uint32_t formato_guest, const uint8_t* origen, size_t n_texels,
                                 const uint8_t signos[4], float escala, uint16_t* destino) {
  switch (formato_guest) {
    case 2:   // k_8
    case 8:   // k_8_A
      for (size_t i = 0; i < n_texels; ++i) {
        destino[i] = FloatAHalf(DecodificarCanalXenos(origen[i], 8, signos[0]) * escala);
      }
      return true;
    case 10:  // k_8_8
      for (size_t i = 0; i < n_texels; ++i) {
        destino[i * 2 + 0] = FloatAHalf(DecodificarCanalXenos(origen[i * 2 + 0], 8, signos[0]) * escala);
        destino[i * 2 + 1] = FloatAHalf(DecodificarCanalXenos(origen[i * 2 + 1], 8, signos[1]) * escala);
      }
      return true;
    case 6:   // k_8_8_8_8
    case 50:  // k_8_8_8_8_AS_16_16_16_16
      for (size_t i = 0; i < n_texels; ++i) {
        const uint8_t* p = origen + i * 4;
        uint16_t* d = destino + i * 4;
        d[0] = FloatAHalf(DecodificarCanalXenos(p[0], 8, signos[0]) * escala);
        d[1] = FloatAHalf(DecodificarCanalXenos(p[1], 8, signos[1]) * escala);
        d[2] = FloatAHalf(DecodificarCanalXenos(p[2], 8, signos[2]) * escala);
        d[3] = FloatAHalf(DecodificarCanalXenos(p[3], 8, signos[3]) * escala);
      }
      return true;
    case 7:   // k_2_10_10_10
    case 54:  // k_2_10_10_10_AS_16_16_16_16
      for (size_t i = 0; i < n_texels; ++i) {
        uint32_t w;
        std::memcpy(&w, origen + i * 4, 4);
        uint16_t* d = destino + i * 4;
        d[0] = FloatAHalf(DecodificarCanalXenos(w & 0x3FFu, 10, signos[0]) * escala);
        d[1] = FloatAHalf(DecodificarCanalXenos((w >> 10) & 0x3FFu, 10, signos[1]) * escala);
        d[2] = FloatAHalf(DecodificarCanalXenos((w >> 20) & 0x3FFu, 10, signos[2]) * escala);
        d[3] = FloatAHalf(DecodificarCanalXenos((w >> 30) & 0x3u, 2, signos[3]) * escala);
      }
      return true;
    case 24:  // k_16
      for (size_t i = 0; i < n_texels; ++i) {
        uint16_t v;
        std::memcpy(&v, origen + i * 2, 2);
        destino[i] = FloatAHalf(DecodificarCanalXenos(v, 16, signos[0]) * escala);
      }
      return true;
    case 25:  // k_16_16
      for (size_t i = 0; i < n_texels; ++i) {
        uint16_t v[2];
        std::memcpy(v, origen + i * 4, 4);
        destino[i * 2 + 0] = FloatAHalf(DecodificarCanalXenos(v[0], 16, signos[0]) * escala);
        destino[i * 2 + 1] = FloatAHalf(DecodificarCanalXenos(v[1], 16, signos[1]) * escala);
      }
      return true;
    case 26:  // k_16_16_16_16
      for (size_t i = 0; i < n_texels; ++i) {
        uint16_t v[4];
        std::memcpy(v, origen + i * 8, 8);
        uint16_t* d = destino + i * 4;
        d[0] = FloatAHalf(DecodificarCanalXenos(v[0], 16, signos[0]) * escala);
        d[1] = FloatAHalf(DecodificarCanalXenos(v[1], 16, signos[1]) * escala);
        d[2] = FloatAHalf(DecodificarCanalXenos(v[2], 16, signos[2]) * escala);
        d[3] = FloatAHalf(DecodificarCanalXenos(v[3], 16, signos[3]) * escala);
      }
      return true;
    default:
      return false;
  }
}

// Scales IEEE-754 float16 buffer in-place by `escala` (for k_16_FLOAT / k_16_16_FLOAT / k_16_16_16_16_FLOAT exp_adjust).
inline void EscalarHalfEnSitio(uint8_t* datos, size_t bytes, float escala) {
  for (size_t i = 0; i + 2 <= bytes; i += 2) {
    uint16_t h;
    std::memcpy(&h, datos + i, 2);
    h = FloatAHalf(HalfAFloat(h) * escala);
    std::memcpy(datos + i, &h, 2);
  }
}

// Scales IEEE-754 float32 buffer in-place by `escala` (for k_32_FLOAT / k_32_32_FLOAT / k_32_32_32_32_FLOAT exp_adjust).
inline void EscalarFloat32EnSitio(uint8_t* datos, size_t bytes, float escala) {
  for (size_t i = 0; i + 4 <= bytes; i += 4) {
    float f;
    std::memcpy(&f, datos + i, 4);
    f *= escala;
    std::memcpy(datos + i, &f, 4);
  }
}

}  // namespace fh1::nativo
