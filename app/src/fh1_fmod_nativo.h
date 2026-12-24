// FH1-nx: Native FMOD leaf codecs & connection mixer (Item 3):
//   1. sub_8301CC08 (FMOD_Resampler_Linear, 7.7% of Guest 82FB4AF8 Mixer)
//   2. sub_82FAE0B8 (FMOD::DSPConnectionI::mix, 6.2% of Guest 82FB4AF8 Mixer)
//   3. sub_8302A1B8 (FMOD MPEG Layer-3 polyphase synthesis windowing, 5.4% of Guest 82FB4AF8 Mixer)
//
// Header only: included by both the hook TU (fh1_fmod_nativo.cpp) and the host
// differential test (tools/tests/fmod_nativo_test.cpp).
//
// Built with -ffp-contract=off in app/CMakeLists.txt so scalar/NEON FMA behavior
// stays deterministic across host and Switch AArch64.

#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_8301CC08);
extern "C" REX_FUNC(__imp__sub_82FAE0B8);
extern "C" REX_FUNC(__imp__sub_82FAB740);
extern "C" REX_FUNC(__imp__sub_8302A1B8);

namespace fh1::fmod {

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
  return ultimo <= 0xFFFFFFFFull;
#else
  if (ultimo < fh1::kFinLlano) [[likely]] return true;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) ==
             rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
#endif
}

inline bool Solapan(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) {
  return a0 < b1 && b0 < a1;
}

inline uint16_t L16Raw(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}

inline void E16Raw(uint8_t* p, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(p, &v, 2);
}

inline uint32_t L32Raw(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

inline void E32Raw(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

inline uint64_t L64Raw(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}

inline void E64Raw(uint8_t* p, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(p, &v, 8);
}

inline float LfRaw(const uint8_t* p) {
  const uint32_t v = L32Raw(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

inline void EfRaw(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  E32Raw(p, v);
}

inline uint16_t L16(uint8_t* base, uint32_t a) { return L16Raw(Hp(base, a)); }
inline void E16(uint8_t* base, uint32_t a, uint16_t v) { E16Raw(Hp(base, a), v); }
inline uint32_t L32(uint8_t* base, uint32_t a) { return L32Raw(Hp(base, a)); }
inline void E32(uint8_t* base, uint32_t a, uint32_t v) { E32Raw(Hp(base, a), v); }
inline uint64_t L64(uint8_t* base, uint32_t a) { return L64Raw(Hp(base, a)); }
inline void E64(uint8_t* base, uint32_t a, uint64_t v) { E64Raw(Hp(base, a), v); }
inline float Lf(uint8_t* base, uint32_t a) { return LfRaw(Hp(base, a)); }
inline void Ef(uint8_t* base, uint32_t a, float f) { EfRaw(Hp(base, a), f); }

// Exact bit-for-bit match of generated vupkd3d128(..., 20) on lane 0.
inline float UnpackF16D3D(uint16_t h) {
  const uint32_t t = h;
  uint32_t bits;
  if ((t & 0x7C00u) == 0) {
    bits = (t & 0x8000u) << 16;
  } else {
    bits = ((t & 0x8000u) << 16) | (((t & 0x7C00u) + 0x1C000u) << 13) | ((t & 0x03FFu) << 13);
  }
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

// Exact bit-for-bit match of generated vpkd3d128(..., 5, 2, 0) (both NEON and scalar paths).
inline uint16_t PackF16D3D(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  const uint32_t absu = u & 0x7FFFFFFFu;
  const uint32_t sign = (u & 0x80000000u) >> 16;
  if (absu > 0x477FE000u) {
    return static_cast<uint16_t>(0x7FFFu | sign);
  }
  const uint32_t exp = (u & 0x7F800000u) >> 23;
  const uint32_t mant = (u & 0x007FE000u) >> 13;
  uint32_t body;
  if (exp > 0x70u) {
    body = ((exp - 0x70u) << 10) + mant;
  } else {
    const uint32_t sh = 0x71u - exp;
    body = (sh > 31u) ? 0u : ((0x400u + mant) >> sh);
  }
  return static_cast<uint16_t>(body | sign);
}

#if defined(__aarch64__)
inline float32x4_t Load4fBE(const uint8_t* p) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
}

inline void Store4fBE(uint8_t* p, float32x4_t v) {
  vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v)));
}
#endif

// ---------------------------------------------------------------------------
// 1. FMOD_Resampler_Linear (sub_8301CC08, 7.7% of Guest 82FB4AF8 Mixer)
//    Generated: generated/default/pinyon_shift_recomp.175.cpp:40423-47013
//    sub_8301CC08(outbuffer = r3, length = r4, inbuffer = r5, format = r6,
//                 position = r7, speed = r8, channels = r9) -> void
// ---------------------------------------------------------------------------
inline void ResamplerLinear(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint32_t out_addr = ctx.r3.u32;
  const int32_t len_s = ctx.r4.s32;
  const uint32_t in_addr = ctx.r5.u32;
  const uint32_t fmt = ctx.r6.u32;
  const uint32_t pos_addr = ctx.r7.u32;
  const uint32_t spd_addr = ctx.r8.u32;
  const int32_t ch_s = ctx.r9.s32;

  if (fmt - 1u > 4u) return;
  if (len_s == 0) return;
  if (len_s < 0 || ch_s <= 0 || ch_s > 16) [[unlikely]] {
    __imp__sub_8301CC08(ctx, base);
    return;
  }

  const uint32_t len = static_cast<uint32_t>(len_s);
  const uint32_t ch = static_cast<uint32_t>(ch_s);
  const uint64_t out_bytes = uint64_t(len) * uint64_t(ch) * 4ull;
  if (out_bytes > 0x10000000ull ||
      (out_addr & 0xFu) != 0u ||
      Solapan(out_addr, out_addr + out_bytes, pos_addr, uint64_t(pos_addr) + 8ull) ||
      Solapan(out_addr, out_addr + out_bytes, spd_addr, uint64_t(spd_addr) + 8ull) ||
      out_addr == in_addr) [[unlikely]] {
    __imp__sub_8301CC08(ctx, base);
    return;
  }

  if (!UnaRegion(out_addr, static_cast<uint32_t>(out_bytes)) ||
      !UnaRegion(pos_addr, 8u) || !UnaRegion(spd_addr, 8u)) [[unlikely]] {
    __imp__sub_8301CC08(ctx, base);
    return;
  }

  // On host, ensure the input buffer cannot cross 0xE0000000. On Switch, memory is flat.
#if !defined(__SWITCH__) || defined(__SWITCH2__)
  if ((in_addr >= 0xDF000000u && in_addr < 0xE0000000u) ||
      (in_addr < fh1::kFinLlano &&
       in_addr >= fh1::kFinLlano - 0x1000000u)) [[unlikely]] {
    __imp__sub_8301CC08(ctx, base);
    return;
  }
#endif

  uint8_t* out_p = Hp(base, out_addr);
  const uint8_t* const in_p = Hp(base, in_addr);
  uint64_t pos = L64(base, pos_addr);
  const uint64_t spd = L64(base, spd_addr);

  constexpr float kInv2_7 = 0.0078125f;              // 2^-7
  constexpr float kInv2_15 = 3.0517578125e-5f;       // 2^-15
  constexpr float kInv2_23 = 1.1920928955078125e-7f; // 2^-23
  constexpr float kNegInv2_31 = -4.656612873077392578125e-10f; // -2^-31 (exact FMOD 0xBE00000000000000)
  constexpr float kInv2_32 = 2.3283064365386962890625e-10f;    // 2^-32

  auto lerp_sample = [](float a, float b, float frac) -> float {
    const float inv = 1.0f - frac;
    return std::fma(a, inv, b * frac);
  };

  switch (fmt) {
    case 1: {  // PCM8 (signed int8_t)
      if (ch == 1) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 4 <= len; i += 4) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const uint32_t i2 = uint32_t(pos >> 32), f2 = uint32_t(pos); pos += spd;
          const uint32_t i3 = uint32_t(pos >> 32), f3 = uint32_t(pos); pos += spd;
          const int32_t a[4] = {int8_t(in_p[i0]), int8_t(in_p[i1]), int8_t(in_p[i2]), int8_t(in_p[i3])};
          const int32_t b[4] = {int8_t(in_p[i0 + 1]), int8_t(in_p[i1 + 1]), int8_t(in_p[i2 + 1]), int8_t(in_p[i3 + 1])};
          const uint32_t fv[4] = {f0, f1, f2, f3};
          const float32x4_t fa = vcvtq_n_f32_s32(vld1q_s32(a), 7);
          const float32x4_t fb = vcvtq_n_f32_s32(vld1q_s32(b), 7);
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 4u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const float a = float(int8_t(in_p[idx])) * kInv2_7;
          const float b = float(int8_t(in_p[idx + 1])) * kInv2_7;
          EfRaw(out_p + i * 4u, lerp_sample(a, b, frac));
        }
      } else if (ch == 2) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 2 <= len; i += 2) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const uint8_t* p0 = in_p + i0 * 2u;
          const uint8_t* p1 = in_p + i1 * 2u;
          const int32_t a[4] = {int8_t(p0[0]), int8_t(p0[1]), int8_t(p1[0]), int8_t(p1[1])};
          const int32_t b[4] = {int8_t(p0[2]), int8_t(p0[3]), int8_t(p1[2]), int8_t(p1[3])};
          const uint32_t fv[4] = {f0, f0, f1, f1};
          const float32x4_t fa = vcvtq_n_f32_s32(vld1q_s32(a), 7);
          const float32x4_t fb = vcvtq_n_f32_s32(vld1q_s32(b), 7);
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 8u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + idx * 2u;
          EfRaw(out_p + i * 8u + 0u, lerp_sample(float(int8_t(p[0])) * kInv2_7, float(int8_t(p[2])) * kInv2_7, frac));
          EfRaw(out_p + i * 8u + 4u, lerp_sample(float(int8_t(p[1])) * kInv2_7, float(int8_t(p[3])) * kInv2_7, frac));
        }
      } else {
        for (uint32_t i = 0; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + idx * ch;
          for (uint32_t c = 0; c < ch; ++c) {
            EfRaw(out_p, lerp_sample(float(int8_t(p[c])) * kInv2_7, float(int8_t(p[c + ch])) * kInv2_7, frac));
            out_p += 4;
          }
        }
      }
      break;
    }

    case 2: {  // PCM16 (BE signed int16_t) — hottest FMOD resampler format
      if (ch == 1) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 4 <= len; i += 4) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const uint32_t i2 = uint32_t(pos >> 32), f2 = uint32_t(pos); pos += spd;
          const uint32_t i3 = uint32_t(pos >> 32), f3 = uint32_t(pos); pos += spd;
          const uint32_t w0 = L32Raw(in_p + (i0 << 1));
          const uint32_t w1 = L32Raw(in_p + (i1 << 1));
          const uint32_t w2 = L32Raw(in_p + (i2 << 1));
          const uint32_t w3 = L32Raw(in_p + (i3 << 1));
          const int32_t a[4] = {int16_t(w0 >> 16), int16_t(w1 >> 16), int16_t(w2 >> 16), int16_t(w3 >> 16)};
          const int32_t b[4] = {int16_t(w0), int16_t(w1), int16_t(w2), int16_t(w3)};
          const uint32_t fv[4] = {f0, f1, f2, f3};
          const float32x4_t fa = vcvtq_n_f32_s32(vld1q_s32(a), 15);
          const float32x4_t fb = vcvtq_n_f32_s32(vld1q_s32(b), 15);
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 4u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint32_t w = L32Raw(in_p + (idx << 1));
          const float a = float(int16_t(w >> 16)) * kInv2_15;
          const float b = float(int16_t(w)) * kInv2_15;
          EfRaw(out_p + i * 4u, lerp_sample(a, b, frac));
        }
      } else if (ch == 2) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 2 <= len; i += 2) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const uint64_t q0 = L64Raw(in_p + (i0 << 2));
          const uint64_t q1 = L64Raw(in_p + (i1 << 2));
          const int32_t a[4] = {int16_t(q0 >> 48), int16_t(q0 >> 32), int16_t(q1 >> 48), int16_t(q1 >> 32)};
          const int32_t b[4] = {int16_t(q0 >> 16), int16_t(q0), int16_t(q1 >> 16), int16_t(q1)};
          const uint32_t fv[4] = {f0, f0, f1, f1};
          const float32x4_t fa = vcvtq_n_f32_s32(vld1q_s32(a), 15);
          const float32x4_t fb = vcvtq_n_f32_s32(vld1q_s32(b), 15);
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 8u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint64_t q = L64Raw(in_p + (idx << 2));
          EfRaw(out_p + i * 8u + 0u,
                lerp_sample(float(int16_t(q >> 48)) * kInv2_15, float(int16_t(q >> 16)) * kInv2_15, frac));
          EfRaw(out_p + i * 8u + 4u,
                lerp_sample(float(int16_t(q >> 32)) * kInv2_15, float(int16_t(q)) * kInv2_15, frac));
        }
      } else {
        const uint32_t stride = ch << 1;
        for (uint32_t i = 0; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + idx * stride;
          for (uint32_t c = 0; c < ch; ++c) {
            const float a = float(int16_t(L16Raw(p + (c << 1)))) * kInv2_15;
            const float b = float(int16_t(L16Raw(p + stride + (c << 1)))) * kInv2_15;
            EfRaw(out_p, lerp_sample(a, b, frac));
            out_p += 4;
          }
        }
      }
      break;
    }

    case 3: {  // PCM24 (LE signed 24-bit)
      auto load_s24 = [](const uint8_t* p) -> int32_t {
        const uint32_t u = (uint32_t(p[2]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[0]) << 8);
        return static_cast<int32_t>(u) >> 8;
      };
      const uint32_t stride = ch * 3u;
      for (uint32_t i = 0; i < len; ++i) {
        const uint32_t idx = uint32_t(pos >> 32);
        const float frac = float(double(uint32_t(pos))) * kInv2_32;
        pos += spd;
        const uint8_t* p = in_p + idx * stride;
        for (uint32_t c = 0; c < ch; ++c) {
          const float a = float(load_s24(p + c * 3u)) * kInv2_23;
          const float b = float(load_s24(p + stride + c * 3u)) * kInv2_23;
          EfRaw(out_p, lerp_sample(a, b, frac));
          out_p += 4;
        }
      }
      break;
    }

    case 4: {  // PCM32 (BE signed int32_t, exact FMOD -2^-31 scale)
      const uint32_t stride = ch << 2;
      for (uint32_t i = 0; i < len; ++i) {
        const uint32_t idx = uint32_t(pos >> 32);
        const float frac = float(double(uint32_t(pos))) * kInv2_32;
        pos += spd;
        const uint8_t* p = in_p + idx * stride;
        for (uint32_t c = 0; c < ch; ++c) {
          const float a = float(double(int32_t(L32Raw(p + (c << 2))))) * kNegInv2_31;
          const float b = float(double(int32_t(L32Raw(p + stride + (c << 2))))) * kNegInv2_31;
          EfRaw(out_p, lerp_sample(a, b, frac));
          out_p += 4;
        }
      }
      break;
    }

    case 5: {  // PCMFLOAT (BE IEEE-754 float)
      if (ch == 1) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 4 <= len; i += 4) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const uint32_t i2 = uint32_t(pos >> 32), f2 = uint32_t(pos); pos += spd;
          const uint32_t i3 = uint32_t(pos >> 32), f3 = uint32_t(pos); pos += spd;
          const float a[4] = {LfRaw(in_p + (i0 << 2)), LfRaw(in_p + (i1 << 2)),
                              LfRaw(in_p + (i2 << 2)), LfRaw(in_p + (i3 << 2))};
          const float b[4] = {LfRaw(in_p + (i0 << 2) + 4), LfRaw(in_p + (i1 << 2) + 4),
                              LfRaw(in_p + (i2 << 2) + 4), LfRaw(in_p + (i3 << 2) + 4)};
          const uint32_t fv[4] = {f0, f1, f2, f3};
          const float32x4_t fa = vld1q_f32(a);
          const float32x4_t fb = vld1q_f32(b);
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 4u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + (idx << 2);
          EfRaw(out_p + i * 4u, lerp_sample(LfRaw(p), LfRaw(p + 4), frac));
        }
      } else if (ch == 2) {
        uint32_t i = 0;
#if defined(__aarch64__)
        const float32x4_t v_one = vdupq_n_f32(1.0f);
        for (; i + 2 <= len; i += 2) {
          const uint32_t i0 = uint32_t(pos >> 32), f0 = uint32_t(pos); pos += spd;
          const uint32_t i1 = uint32_t(pos >> 32), f1 = uint32_t(pos); pos += spd;
          const float32x4_t s0 = Load4fBE(in_p + (i0 << 3));  // {aL0, aR0, bL0, bR0}
          const float32x4_t s1 = Load4fBE(in_p + (i1 << 3));  // {aL1, aR1, bL1, bR1}
          const float32x4_t fa = vcombine_f32(vget_low_f32(s0), vget_low_f32(s1));
          const float32x4_t fb = vcombine_f32(vget_high_f32(s0), vget_high_f32(s1));
          const uint32_t fv[4] = {f0, f0, f1, f1};
          const float32x4_t frac = vmulq_n_f32(vcvtq_n_f32_u32(vld1q_u32(fv), 31), 0.5f);
          const float32x4_t inv = vsubq_f32(v_one, frac);
          Store4fBE(out_p + i * 8u, vfmaq_f32(vmulq_f32(fb, frac), fa, inv));
        }
#endif
        for (; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + (idx << 3);
          EfRaw(out_p + i * 8u + 0u, lerp_sample(LfRaw(p + 0), LfRaw(p + 8), frac));
          EfRaw(out_p + i * 8u + 4u, lerp_sample(LfRaw(p + 4), LfRaw(p + 12), frac));
        }
      } else {
        const uint32_t stride = ch << 2;
        for (uint32_t i = 0; i < len; ++i) {
          const uint32_t idx = uint32_t(pos >> 32);
          const float frac = float(double(uint32_t(pos))) * kInv2_32;
          pos += spd;
          const uint8_t* p = in_p + idx * stride;
          for (uint32_t c = 0; c < ch; ++c) {
            EfRaw(out_p, lerp_sample(LfRaw(p + (c << 2)), LfRaw(p + stride + (c << 2)), frac));
            out_p += 4;
          }
        }
      }
      break;
    }
  }

  E64(base, pos_addr, pos);
}

// ---------------------------------------------------------------------------
// 2. FMOD::DSPConnectionI::mix (sub_82FAE0B8, 6.2% of Guest 82FB4AF8 Mixer)
//    Generated: generated/default/pinyon_shift_recomp.165.cpp:35773-39158
//    sub_82FAE0B8(self = r3, outbuf = r4, inbuf = r5, outch = r6, inch = r7,
//                 length = r8) -> r3 (0)
// ---------------------------------------------------------------------------
inline bool MixIsIdentity(uint8_t* base, uint32_t self, int32_t outch, int32_t inch) {
  if (outch != inch) return false;
  if (L16(base, self + 144u) != 0) return false;
  if (double(Lf(base, self + 148u)) != 1.0) return false;
  for (int32_t r = 0; r < outch; ++r) {
    const uint32_t row = L32(base, self + 40u + uint32_t(r) * 4u);
    for (int32_t c = 0; c < inch; ++c) {
      const uint16_t h = L16(base, row + uint32_t(c) * 2u);
      if (r == c) {
        if (double(UnpackF16D3D(h)) != 1.0) return false;
      } else {
        if (h != 0) return false;
      }
    }
  }
  return true;
}

inline bool MixIsCol0Only(uint8_t* base, uint32_t self, int32_t outch, int32_t inch) {
  if (inch == 1) return true;
  for (int32_t r = 0; r < outch; ++r) {
    const uint32_t row = L32(base, self + 40u + uint32_t(r) * 4u);
    for (int32_t c = 1; c < inch; ++c) {
      if (L16(base, row + uint32_t(c) * 2u) != 0) return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// 2b. FMOD::DSPConnectionI::mixRamp (sub_82FAB740)
//     Generated: generated/default/pinyon_shift_recomp.52.cpp:32381-33453
//     4-phase volume-ramp mixer:
//       Phase 1: unpack f16 levels (self+72) & deltas (self+104) to float[8][16]
//       Phase 2: sample loop with exact pair FMA + odd-tail mul + delta step
//       Phase 3: pack updated float levels & deltas back to f16
//       Phase 4: self+144 -= len; if 0, delta[o][i] = pack(vol * level[o][i])
// ---------------------------------------------------------------------------
inline bool RampMixDirect(uint8_t* base, uint32_t self, uint32_t out_addr, uint32_t in_addr,
                          int32_t outch, int32_t inch, uint32_t len) {
  if (outch < 0 || outch > 8 || inch < 0 || inch > 16) [[unlikely]] {
    return false;
  }
  if (self == 0 || !UnaRegion(self, 152u)) [[unlikely]] {
    return false;
  }
  const int16_t max_out = static_cast<int16_t>(L16(base, self + 36u));
  const int16_t max_in = static_cast<int16_t>(L16(base, self + 38u));
  if (max_out < 0 || max_out > 8 || max_in < 0 || max_in > 16) [[unlikely]] {
    return false;
  }

  const uint64_t out_bytes = uint64_t(len) * uint64_t(outch) * 4ull;
  const uint64_t in_bytes = uint64_t(len) * uint64_t(inch) * 4ull;
  if (len != 0 && outch != 0) {
    if (out_bytes > 0x10000000ull || in_bytes > 0x10000000ull ||
        Solapan(out_addr, out_addr + out_bytes, in_addr, in_addr + in_bytes) ||
        !UnaRegion(out_addr, static_cast<uint32_t>(out_bytes)) ||
        !UnaRegion(in_addr, static_cast<uint32_t>(in_bytes))) [[unlikely]] {
      return false;
    }
  }

  // Validate all target/level/delta row pointers touched by Phases 1, 3, and 4.
  const int32_t rows_needed = (outch > max_out) ? outch : max_out;
  const int32_t cols_p4 = max_in;
  const uint16_t old_rem = L16(base, self + 144u);
  const int16_t new_rem = static_cast<int16_t>(old_rem - static_cast<uint16_t>(len));
  const bool run_p4 = (new_rem == 0) && (max_out > 0) && (max_in > 0);
  uint32_t tgt_rows[8]{};
  uint32_t lvl_rows[8]{};
  uint32_t dlt_rows[8]{};
  for (int32_t o = 0; o < rows_needed; ++o) {
    const bool need_p13 = (o < outch) && (inch > 0);
    const bool need_p4 = run_p4 && (o < max_out);
    if (!need_p13 && !need_p4) continue;
    if (need_p13) {
      const uint32_t lr = L32(base, self + 72u + uint32_t(o) * 4u);
      const uint32_t dr = L32(base, self + 104u + uint32_t(o) * 4u);
      const uint32_t row_bytes = uint32_t(inch) * 2u;
      if (lr == 0 || dr == 0 || !UnaRegion(lr, row_bytes) || !UnaRegion(dr, row_bytes)) [[unlikely]] {
        return false;
      }
      if (Solapan(lr, uint64_t(lr) + row_bytes, dr, uint64_t(dr) + row_bytes)) [[unlikely]] {
        return false;
      }
      if (len != 0 && outch != 0) {
        if (Solapan(out_addr, out_addr + out_bytes, lr, uint64_t(lr) + row_bytes) ||
            Solapan(out_addr, out_addr + out_bytes, dr, uint64_t(dr) + row_bytes) ||
            Solapan(in_addr, in_addr + in_bytes, lr, uint64_t(lr) + row_bytes) ||
            Solapan(in_addr, in_addr + in_bytes, dr, uint64_t(dr) + row_bytes)) [[unlikely]] {
          return false;
        }
      }
      lvl_rows[o] = lr;
      dlt_rows[o] = dr;
    }
    if (need_p4) {
      const uint32_t tr = L32(base, self + 40u + uint32_t(o) * 4u);
      const uint32_t lr = L32(base, self + 72u + uint32_t(o) * 4u);
      const uint32_t row_bytes = uint32_t(cols_p4) * 2u;
      if (tr == 0 || lr == 0 || !UnaRegion(tr, row_bytes) || !UnaRegion(lr, row_bytes)) [[unlikely]] {
        return false;
      }
      if (Solapan(tr, uint64_t(tr) + row_bytes, lr, uint64_t(lr) + row_bytes)) [[unlikely]] {
        return false;
      }
      tgt_rows[o] = tr;
      lvl_rows[o] = lr;
    }
  }

  float levels[8][16];
  float deltas[8][16];

  // Phase 1: unpack f16 levels & deltas.
  for (int32_t o = 0; o < outch; ++o) {
    if (inch <= 0) continue;
    const uint8_t* lr = Hp(base, lvl_rows[o]);
    const uint8_t* dr = Hp(base, dlt_rows[o]);
    for (int32_t i = 0; i < inch; ++i) {
      levels[o][i] = UnpackF16D3D(L16Raw(lr + uint32_t(i) * 2u));
      deltas[o][i] = UnpackF16D3D(L16Raw(dr + uint32_t(i) * 2u));
    }
  }

  // Phase 2: sample loop with exact PPC accumulation order.
  if (len != 0 && outch > 0) {
    uint8_t* out_p = Hp(base, out_addr);
    const uint8_t* in_p = Hp(base, in_addr);
    const uint32_t in_stride = uint32_t(inch) * 4u;
    const uint32_t out_stride = uint32_t(outch) * 4u;
    const bool has_odd = (inch & 1) != 0;
    const int32_t pair_end = inch & ~1;

    for (uint32_t n = 0; n < len; ++n) {
      const uint8_t* in_s = in_p + n * in_stride;
      uint8_t* out_s = out_p + n * out_stride;
      for (int32_t o = 0; o < outch; ++o) {
        const float cur = LfRaw(out_s + uint32_t(o) * 4u);
        float acc0 = 0.0f;
        float acc1 = 0.0f;
        float acc_tail = 0.0f;
        float* lv = levels[o];
        const float* dl = deltas[o];

        for (int32_t i = 0; i < pair_end; i += 2) {
          const float x0 = LfRaw(in_s + uint32_t(i) * 4u);
          const float x1 = LfRaw(in_s + uint32_t(i + 1) * 4u);
          const float lv0 = lv[i];
          const float lv1 = lv[i + 1];
          acc0 = std::fma(lv0, x0, acc0);
          acc1 = std::fma(lv1, x1, acc1);
          lv[i] = dl[i] + lv0;
          lv[i + 1] = dl[i + 1] + lv1;
        }
        if (has_odd) {
          const int32_t i = pair_end;
          const float l = lv[i];
          const float d = dl[i];
          const float x = LfRaw(in_s + uint32_t(i) * 4u);
          lv[i] = d + l;
          acc_tail = x * l;
        }
        const float sum = (acc1 + acc0) + acc_tail;
        EfRaw(out_s + uint32_t(o) * 4u, sum + cur);
      }
    }
  }

  // Phase 3: pack updated float levels & deltas back to f16.
  for (int32_t o = 0; o < outch; ++o) {
    if (inch <= 0) continue;
    uint8_t* lr = Hp(base, lvl_rows[o]);
    uint8_t* dr = Hp(base, dlt_rows[o]);
    for (int32_t i = 0; i < inch; ++i) {
      E16Raw(lr + uint32_t(i) * 2u, PackF16D3D(levels[o][i]));
      E16Raw(dr + uint32_t(i) * 2u, PackF16D3D(deltas[o][i]));
    }
  }

  // Phase 4: decrement ramp remaining; when ramp completes, levels = pack(vol * target).
  E16(base, self + 144u, static_cast<uint16_t>(new_rem));
  if (run_p4) {
    const float vol = Lf(base, self + 148u);
    for (int32_t o = 0; o < max_out; ++o) {
      const uint8_t* tr = Hp(base, tgt_rows[o]);
      uint8_t* lr = Hp(base, lvl_rows[o]);
      for (int32_t i = 0; i < max_in; ++i) {
        const float tv = UnpackF16D3D(L16Raw(tr + uint32_t(i) * 2u));
        E16Raw(lr + uint32_t(i) * 2u, PackF16D3D(vol * tv));
      }
    }
  }
  return true;
}

inline void RampMix(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  if (!RampMixDirect(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32,
                     ctx.r6.s32, ctx.r7.s32, ctx.r8.u32)) [[unlikely]] {
    __imp__sub_82FAB740(ctx, base);
    return;
  }
  ctx.r3.u64 = 0;
}

inline void MixConnection(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint32_t self = ctx.r3.u32;
  uint32_t out_addr = ctx.r4.u32;
  uint32_t in_addr = ctx.r5.u32;
  const int32_t outch = ctx.r6.s32;
  const int32_t inch = ctx.r7.s32;
  uint32_t len = ctx.r8.u32;

  if (in_addr == 0) {
    ctx.r3.u64 = 0;
    return;
  }

  const int16_t max_out = static_cast<int16_t>(L16(base, self + 36u));
  const int16_t max_in = static_cast<int16_t>(L16(base, self + 38u));
  if (max_out < 0 || max_out > 8 || max_in < 0 || max_in > 16 ||
      outch <= 0 || outch > 8 || inch <= 0 || inch > 16) [[unlikely]] {
    __imp__sub_82FAE0B8(ctx, base);
    return;
  }

  const uint64_t out_bytes = uint64_t(len) * uint64_t(outch) * 4ull;
  const uint64_t in_bytes = uint64_t(len) * uint64_t(inch) * 4ull;
  if (out_bytes > 0x10000000ull || in_bytes > 0x10000000ull ||
      Solapan(out_addr, out_addr + out_bytes, in_addr, in_addr + in_bytes) ||
      !UnaRegion(out_addr, static_cast<uint32_t>(out_bytes)) ||
      !UnaRegion(in_addr, static_cast<uint32_t>(in_bytes))) [[unlikely]] {
    __imp__sub_82FAE0B8(ctx, base);
    return;
  }

  // Handle active volume/matrix ramp natively (fallback to guest kernel on bounds/overlap edge cases).
  const int16_t ramp_s16 = static_cast<int16_t>(L16(base, self + 144u));
  if (ramp_s16 != 0) [[unlikely]] {
    const uint32_t ramp_n = (uint32_t(int32_t(ramp_s16)) > len) ? len : uint32_t(int32_t(ramp_s16));
    if (!RampMixDirect(base, self, out_addr, in_addr, outch, inch, ramp_n)) [[unlikely]] {
      const uint64_t saved_lr = ctx.lr;
      const uint32_t r1_orig = ctx.r1.u32;
      const uint32_t sp = r1_orig - 128u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      ctx.r3.u64 = self;
      ctx.r4.u64 = out_addr;
      ctx.r5.u64 = in_addr;
      ctx.r6.u64 = static_cast<uint32_t>(outch);
      ctx.r7.u64 = static_cast<uint32_t>(inch);
      ctx.r8.u64 = ramp_n;
      ctx.lr = FH1_ADDR(0x82FAE140);
      __imp__sub_82FAB740(ctx, base);
      ctx.r1.u32 = r1_orig;
      ctx.lr = saved_lr;
    }
    out_addr += (ramp_n * uint32_t(outch)) << 2;
    in_addr += (ramp_n * uint32_t(inch)) << 2;
    len -= ramp_n;
  }

  if (len == 0) {
    ctx.r3.u64 = 0;
    return;
  }

  constexpr float kEps = 1e-5f;
  if (std::fabs(Lf(base, self + 148u)) < kEps) {
    ctx.r3.u64 = 0;
    return;
  }

  uint8_t* out_p = Hp(base, out_addr);
  const uint8_t* in_p = Hp(base, in_addr);

  auto load_level = [&](int32_t r, int32_t c) -> float {
    if (r >= max_out || c >= max_in) return 0.0f;
    const uint32_t row_ptr = L32(base, self + 72u + uint32_t(r) * 4u);
    if (!row_ptr) return 0.0f;
    return UnpackF16D3D(L16(base, row_ptr + uint32_t(c) * 2u));
  };

  if (outch == 2 && inch == 1) {
    const float g0 = load_level(0, 0);
    const float g1 = load_level(1, 0);
    uint32_t i = 0;
#if defined(__aarch64__)
    const float g_arr[4] = {g0, g1, g0, g1};
    const float32x4_t vg = vld1q_f32(g_arr);
    for (; i + 4 <= len; i += 4) {
      const float32x4_t s = Load4fBE(in_p + i * 4u);
      const float32x4_t s_lo = vzip1q_f32(s, s);
      const float32x4_t s_hi = vzip2q_f32(s, s);
      const float32x4_t d0 = Load4fBE(out_p + i * 8u);
      const float32x4_t d1 = Load4fBE(out_p + i * 8u + 16u);
      Store4fBE(out_p + i * 8u, vfmaq_f32(d0, s_lo, vg));
      Store4fBE(out_p + i * 8u + 16u, vfmaq_f32(d1, s_hi, vg));
    }
#endif
    for (; i < len; ++i) {
      const float s = LfRaw(in_p + i * 4u);
      EfRaw(out_p + i * 8u + 0u, std::fma(s, g0, LfRaw(out_p + i * 8u + 0u)));
      EfRaw(out_p + i * 8u + 4u, std::fma(s, g1, LfRaw(out_p + i * 8u + 4u)));
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 2 && inch == 2) {
    float m00 = 0.0f, m01 = 0.0f, m10 = 0.0f, m11 = 0.0f;
    if (max_out > 0 && max_in > 0) {
      if (const uint32_t r0 = L32(base, self + 72u)) {
        const uint8_t* p0 = Hp(base, r0);
        m00 = UnpackF16D3D(L16Raw(p0));
        if (max_in > 1) m01 = UnpackF16D3D(L16Raw(p0 + 2u));
      }
      if (max_out > 1) {
        if (const uint32_t r1 = L32(base, self + 76u)) {
          const uint8_t* p1 = Hp(base, r1);
          m10 = UnpackF16D3D(L16Raw(p1));
          if (max_in > 1) m11 = UnpackF16D3D(L16Raw(p1 + 2u));
        }
      }
    }
    if (std::fabs(m01) < kEps && std::fabs(m10) < kEps) {
      uint32_t i = 0;
#if defined(__aarch64__)
      const float g_arr[4] = {m00, m11, m00, m11};
      const float32x4_t vg = vld1q_f32(g_arr);
      for (; i + 4 <= len; i += 4) {
        const float32x4_t s0 = Load4fBE(in_p + i * 8u);
        const float32x4_t s1 = Load4fBE(in_p + i * 8u + 16u);
        const float32x4_t d0 = Load4fBE(out_p + i * 8u);
        const float32x4_t d1 = Load4fBE(out_p + i * 8u + 16u);
        Store4fBE(out_p + i * 8u, vfmaq_f32(d0, s0, vg));
        Store4fBE(out_p + i * 8u + 16u, vfmaq_f32(d1, s1, vg));
      }
#endif
      for (; i < len; ++i) {
        const float s0 = LfRaw(in_p + i * 8u + 0u);
        const float s1 = LfRaw(in_p + i * 8u + 4u);
        EfRaw(out_p + i * 8u + 0u, std::fma(s0, m00, LfRaw(out_p + i * 8u + 0u)));
        EfRaw(out_p + i * 8u + 4u, std::fma(s1, m11, LfRaw(out_p + i * 8u + 4u)));
      }
    } else {
      uint32_t i = 0;
#if defined(__aarch64__)
      const float32x4_t v00 = vdupq_n_f32(m00), v01 = vdupq_n_f32(m01);
      const float32x4_t v10 = vdupq_n_f32(m10), v11 = vdupq_n_f32(m11);
      for (; i + 4 <= len; i += 4) {
        const float32x4_t s0 = Load4fBE(in_p + i * 8u);
        const float32x4_t s1 = Load4fBE(in_p + i * 8u + 16u);
        const float32x4_t sl = vuzp1q_f32(s0, s1);
        const float32x4_t sr = vuzp2q_f32(s0, s1);
        const float32x4_t d0 = Load4fBE(out_p + i * 8u);
        const float32x4_t d1 = Load4fBE(out_p + i * 8u + 16u);
        const float32x4_t dl = vuzp1q_f32(d0, d1);
        const float32x4_t dr = vuzp2q_f32(d0, d1);
        const float32x4_t rl = vaddq_f32(vfmaq_f32(vmulq_f32(sl, v00), sr, v01), dl);
        const float32x4_t rr = vaddq_f32(vfmaq_f32(vmulq_f32(sl, v10), sr, v11), dr);
        Store4fBE(out_p + i * 8u, vzip1q_f32(rl, rr));
        Store4fBE(out_p + i * 8u + 16u, vzip2q_f32(rl, rr));
      }
#endif
      for (; i < len; ++i) {
        const float sl = LfRaw(in_p + i * 8u + 0u);
        const float sr = LfRaw(in_p + i * 8u + 4u);
        const float o0 = std::fma(sr, m01, sl * m00) + LfRaw(out_p + i * 8u + 0u);
        const float o1 = std::fma(sr, m11, sl * m10) + LfRaw(out_p + i * 8u + 4u);
        EfRaw(out_p + i * 8u + 0u, o0);
        EfRaw(out_p + i * 8u + 4u, o1);
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  // Unpack only the outch x inch slice of half-float mLevels (self+72) — zero unused stack writes.
  float mat[8][16];
  for (int32_t r = 0; r < outch; ++r) {
    const uint32_t row_ptr = (r < max_out) ? L32(base, self + 72u + uint32_t(r) * 4u) : 0u;
    if (!row_ptr) {
      for (int32_t c = 0; c < inch; ++c) mat[r][c] = 0.0f;
      continue;
    }
    const uint8_t* const rp = Hp(base, row_ptr);
    const int32_t lim = (inch < max_in) ? inch : max_in;
    for (int32_t c = 0; c < lim; ++c) {
      mat[r][c] = UnpackF16D3D(L16Raw(rp + uint32_t(c) * 2u));
    }
    for (int32_t c = lim; c < inch; ++c) mat[r][c] = 0.0f;
  }

  if (outch == 6 && inch == 1) {
    const float g[6] = {mat[0][0], mat[1][0], mat[2][0], mat[3][0], mat[4][0], mat[5][0]};
    for (uint32_t i = 0; i < len; ++i) {
      const float s = LfRaw(in_p + i * 4u);
      uint8_t* dp = out_p + i * 24u;
      for (int r = 0; r < 6; ++r) {
        EfRaw(dp + r * 4, std::fma(s, g[r], LfRaw(dp + r * 4)));
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 6 && inch == 2) {
    const bool diag = std::fabs(mat[0][1]) < kEps && std::fabs(mat[1][0]) < kEps &&
                      std::fabs(mat[2][0]) < kEps && std::fabs(mat[2][1]) < kEps &&
                      std::fabs(mat[3][0]) < kEps && std::fabs(mat[3][1]) < kEps &&
                      std::fabs(mat[4][0]) < kEps && std::fabs(mat[4][1]) < kEps &&
                      std::fabs(mat[5][0]) < kEps && std::fabs(mat[5][1]) < kEps;
    if (diag) {
      const float g0 = mat[0][0], g1 = mat[1][1];
      for (uint32_t i = 0; i < len; ++i) {
        const float s0 = LfRaw(in_p + i * 8u + 0u);
        const float s1 = LfRaw(in_p + i * 8u + 4u);
        uint8_t* dp = out_p + i * 24u;
        EfRaw(dp + 0, std::fma(s0, g0, LfRaw(dp + 0)));
        EfRaw(dp + 4, std::fma(s1, g1, LfRaw(dp + 4)));
      }
    } else {
      for (uint32_t i = 0; i < len; ++i) {
        const float s0 = LfRaw(in_p + i * 8u + 0u);
        const float s1 = LfRaw(in_p + i * 8u + 4u);
        uint8_t* dp = out_p + i * 24u;
        for (int r = 0; r < 6; ++r) {
          EfRaw(dp + r * 4, std::fma(s1, mat[r][1], std::fma(s0, mat[r][0], LfRaw(dp + r * 4))));
        }
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 6 && inch == 6) {
    const bool is_id = MixIsIdentity(base, self, 6, 6);
    if (is_id || MixIsCol0Only(base, self, 6, 6)) {
      const float g[6] = {mat[0][0],
                          is_id ? mat[1][1] : mat[1][0],
                          is_id ? mat[2][2] : mat[2][0],
                          is_id ? mat[3][3] : mat[3][0],
                          is_id ? mat[4][4] : mat[4][0],
                          is_id ? mat[5][5] : mat[5][0]};
      for (uint32_t i = 0; i < len; ++i) {
        const uint8_t* sp = in_p + i * 24u;
        uint8_t* dp = out_p + i * 24u;
        for (int r = 0; r < 6; ++r) {
          EfRaw(dp + r * 4, std::fma(LfRaw(sp + r * 4), g[r], LfRaw(dp + r * 4)));
        }
      }
      ctx.r3.u64 = 0;
      return;
    }
    // Full 6x6 matrix
    for (uint32_t i = 0; i < len; ++i) {
      const uint8_t* sp = in_p + i * 24u;
      uint8_t* dp = out_p + i * 24u;
      float s[6];
      for (int c = 0; c < 6; ++c) s[c] = LfRaw(sp + c * 4);
      for (int r = 0; r < 6; ++r) {
        float acc = s[1] * mat[r][1];
        acc = std::fma(s[0], mat[r][0], acc);
        acc = std::fma(s[2], mat[r][2], acc);
        acc = std::fma(s[3], mat[r][3], acc);
        acc = std::fma(s[4], mat[r][4], acc);
        acc = std::fma(s[5], mat[r][5], acc);
        EfRaw(dp + r * 4, acc + LfRaw(dp + r * 4));
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 8 && inch == 1) {
    const float g[8] = {mat[0][0], mat[1][0], mat[2][0], mat[3][0],
                        mat[4][0], mat[5][0], mat[6][0], mat[7][0]};
    for (uint32_t i = 0; i < len; ++i) {
      const float s = LfRaw(in_p + i * 4u);
      uint8_t* dp = out_p + i * 32u;
      for (int r = 0; r < 8; ++r) {
        EfRaw(dp + r * 4, std::fma(s, g[r], LfRaw(dp + r * 4)));
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 8 && inch == 2) {
    const bool diag = std::fabs(mat[0][1]) < kEps && std::fabs(mat[1][0]) < kEps &&
                      std::fabs(mat[2][0]) < kEps && std::fabs(mat[2][1]) < kEps &&
                      std::fabs(mat[3][0]) < kEps && std::fabs(mat[3][1]) < kEps &&
                      std::fabs(mat[4][0]) < kEps && std::fabs(mat[4][1]) < kEps &&
                      std::fabs(mat[5][0]) < kEps && std::fabs(mat[5][1]) < kEps &&
                      std::fabs(mat[6][0]) < kEps && std::fabs(mat[6][1]) < kEps &&
                      std::fabs(mat[7][0]) < kEps && std::fabs(mat[7][1]) < kEps;
    if (diag) {
      const float g0 = mat[0][0], g1 = mat[1][1];
      for (uint32_t i = 0; i < len; ++i) {
        const float s0 = LfRaw(in_p + i * 8u + 0u);
        const float s1 = LfRaw(in_p + i * 8u + 4u);
        uint8_t* dp = out_p + i * 32u;
        EfRaw(dp + 0, std::fma(s0, g0, LfRaw(dp + 0)));
        EfRaw(dp + 4, std::fma(s1, g1, LfRaw(dp + 4)));
      }
    } else {
      if ((len & 1u) != 0u || (in_addr & 0xFu) != 0u) [[unlikely]] {
        ctx.r3.u64 = self;
        ctx.r4.u64 = out_addr;
        ctx.r5.u64 = in_addr;
        ctx.r6.u64 = 8u;
        ctx.r7.u64 = 2u;
        ctx.r8.u64 = len;
        __imp__sub_82FAE0B8(ctx, base);
        return;
      }
      for (uint32_t i = 0; i < len; ++i) {
        const float s0 = LfRaw(in_p + i * 8u + 0u);
        const float s1 = LfRaw(in_p + i * 8u + 4u);
        uint8_t* dp = out_p + i * 32u;
        for (int r = 0; r < 8; ++r) {
          EfRaw(dp + r * 4, std::fma(s1, mat[r][1], std::fma(s0, mat[r][0], LfRaw(dp + r * 4))));
        }
      }
    }
    ctx.r3.u64 = 0;
    return;
  }

  if (outch == 8 && inch == 8) {
    const bool is_id = MixIsIdentity(base, self, 8, 8);
    if (is_id || MixIsCol0Only(base, self, 8, 8)) {
      if ((len & 3u) != 0u) [[unlikely]] {
        ctx.r3.u64 = self;
        ctx.r4.u64 = out_addr;
        ctx.r5.u64 = in_addr;
        ctx.r6.u64 = 8u;
        ctx.r7.u64 = 8u;
        ctx.r8.u64 = len;
        __imp__sub_82FAE0B8(ctx, base);
        return;
      }
      const float g[8] = {mat[0][0],
                          is_id ? mat[1][1] : mat[1][0],
                          is_id ? mat[2][2] : mat[2][0],
                          is_id ? mat[3][3] : mat[3][0],
                          is_id ? mat[4][4] : mat[4][0],
                          is_id ? mat[5][5] : mat[5][0],
                          is_id ? mat[6][6] : mat[6][0],
                          is_id ? mat[7][7] : mat[7][0]};
      for (uint32_t i = 0; i < len; ++i) {
        const uint8_t* sp = in_p + i * 32u;
        uint8_t* dp = out_p + i * 32u;
        for (int r = 0; r < 8; ++r) {
          EfRaw(dp + r * 4, std::fma(LfRaw(sp + r * 4), g[r], LfRaw(dp + r * 4)));
        }
      }
      ctx.r3.u64 = 0;
      return;
    }
  }

  // Generic outch x inch matrix accumulate (matches loc_82FAF16C / 8x8 fallback).
  for (uint32_t i = 0; i < len; ++i) {
    const uint8_t* sp = in_p + i * uint32_t(inch) * 4u;
    uint8_t* dp = out_p + i * uint32_t(outch) * 4u;
    float s[16];
    for (int c = 0; c < inch; ++c) s[c] = LfRaw(sp + c * 4);
    for (int r = 0; r < outch; ++r) {
      float even = 0.0f, odd = 0.0f;
      int c = 0;
      for (; c + 1 < inch; c += 2) {
        even = std::fma(mat[r][c], s[c], even);
        odd = std::fma(mat[r][c + 1], s[c + 1], odd);
      }
      const float rem = (c < inch) ? (mat[r][c] * s[c]) : 0.0f;
      const float sum = ((rem + odd) + even) + LfRaw(dp + r * 4);
      EfRaw(dp + r * 4, sum);
    }
  }
  ctx.r3.u64 = 0;
}

// ---------------------------------------------------------------------------
// 3. FMOD MPEG Layer-3 Polyphase Synthesis Windowing (sub_8302A1B8, 5.4% of Mixer)
//    Generated: generated/default/pinyon_shift_recomp.80.cpp:37668-40326
//    sub_8302A1B8(b0 = r3, bo = r4, stride = r5, out = r6) -> void
// ---------------------------------------------------------------------------
inline int16_t QuantS16(float x) {
  const float s = x * 32768.0f;
  if (!(s == s)) return 0;  // NaN -> 0 (vctsxs)
  if (s >= 32767.0f) return 32767;
  if (s <= -32768.0f) return -32768;
  return static_cast<int16_t>(static_cast<int32_t>(s));
}

inline void MpegSynthWindow(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint32_t b0_addr = ctx.r3.u32;
  const uint32_t bo = ctx.r4.u32;
  const int32_t stride = ctx.r5.s32;
  const uint32_t out_addr = ctx.r6.u32;

  constexpr uint32_t kDecwinPtrAddr = FH1_ADDR(0x834DFAC8u);
  const uint32_t decwin_base = L32(base, kDecwinPtrAddr);
  if ((b0_addr & 0xFu) != 0u || (decwin_base & 3u) != 0u || bo > 16u || stride <= 0) [[unlikely]] {
    __imp__sub_8302A1B8(ctx, base);
    return;
  }

  const uint32_t w0_addr = decwin_base + ((16u - bo) << 2);
  const uint32_t w2_start = w0_addr + 2048u + ((bo - 16u) << 3);
  if (w2_start < 14u * 128u + 64u) [[unlikely]] {
    __imp__sub_8302A1B8(ctx, base);
    return;
  }
  const uint32_t w2_lo = w2_start - 14u * 128u - 64u;
  const uint32_t w_lo = (w0_addr < w2_lo) ? w0_addr : w2_lo;
  const uint32_t w_hi = w0_addr + 2048u + 64u;
  const uint32_t out_base = (stride == 1) ? (out_addr & ~0xFu) : out_addr;
  const uint32_t out_span = (stride == 1) ? 64u : (31u * (uint32_t(stride) << 1) + 2u);

  if (!UnaRegion(b0_addr, 17u * 64u) ||
      w_hi < w_lo || !UnaRegion(w_lo, w_hi - w_lo) ||
      !UnaRegion(out_base, out_span) ||
      Solapan(out_base, uint64_t(out_base) + out_span, b0_addr, uint64_t(b0_addr) + 17u * 64u) ||
      Solapan(out_base, uint64_t(out_base) + out_span, w_lo, w_hi)) [[unlikely]] {
    __imp__sub_8302A1B8(ctx, base);
    return;
  }

  const uint8_t* const b_base = Hp(base, b0_addr);
  const uint8_t* const w_base = Hp(base, w0_addr);
  float samples[32];

  // Samples 0..15: 16-tap dot product with alternating signs {+1, -1, +1, -1}.
#if defined(__aarch64__)
  const float sign_arr[4] = {1.0f, -1.0f, 1.0f, -1.0f};
  const float32x4_t v_alt = vld1q_f32(sign_arr);
  for (uint32_t i = 0; i < 16; ++i) {
    const uint8_t* const wp = w_base + i * 128u;
    const uint8_t* const bp = b_base + i * 64u;
    float32x4_t acc = vmulq_f32(Load4fBE(wp + 0u), Load4fBE(bp + 0u));
    acc = vfmaq_f32(acc, Load4fBE(wp + 16u), Load4fBE(bp + 16u));
    acc = vfmaq_f32(acc, Load4fBE(wp + 32u), Load4fBE(bp + 32u));
    acc = vfmaq_f32(acc, Load4fBE(wp + 48u), Load4fBE(bp + 48u));
    samples[i] = vaddvq_f32(vmulq_f32(acc, v_alt));
  }
#else
  for (uint32_t i = 0; i < 16; ++i) {
    const uint8_t* const wp = w_base + i * 128u;
    const uint8_t* const bp = b_base + i * 64u;
    float t[4];
    for (uint32_t c = 0; c < 4; ++c) {
      const uint32_t off = c * 16u;
      const double p0 = double(LfRaw(wp + off + 0u) * LfRaw(bp + off + 0u));
      const double p1 = -double(LfRaw(wp + off + 4u) * LfRaw(bp + off + 4u));
      const double p2 = double(LfRaw(wp + off + 8u) * LfRaw(bp + off + 8u));
      const double p3 = -double(LfRaw(wp + off + 12u) * LfRaw(bp + off + 12u));
      t[c] = float((p0 + p2) + (p1 + p3));
    }
    samples[i] = ((t[3] + t[2]) + t[1]) + t[0];
  }
#endif

  // Sample 16: 8 even taps at b0+1024, w0+2048.
  {
    const uint8_t* const wp = w_base + 2048u;
    const uint8_t* const bp = b_base + 1024u;
    float s = LfRaw(wp + 0u) * LfRaw(bp + 0u);
    s = std::fma(LfRaw(bp + 8u), LfRaw(wp + 8u), s);
    s = std::fma(LfRaw(bp + 16u), LfRaw(wp + 16u), s);
    s = std::fma(LfRaw(bp + 24u), LfRaw(wp + 24u), s);
    s = std::fma(LfRaw(bp + 32u), LfRaw(wp + 32u), s);
    s = std::fma(LfRaw(bp + 40u), LfRaw(wp + 40u), s);
    s = std::fma(LfRaw(bp + 48u), LfRaw(wp + 48u), s);
    s = std::fma(LfRaw(bp + 56u), LfRaw(wp + 56u), s);
    samples[16] = s;
  }

  // Samples 17..31: backward traversal of B (15..1) and W, negated dot product.
  // Matches default.xex's 0x832C6A80 permute table (including entry 0's {1,2,3,0} rotation
  // when w2_start is 16-byte aligned, vs {3,2,1,0} reversal otherwise).
  const uint8_t* const w2_base = Hp(base, w2_start);
  const bool rem0 = ((w2_start & 0xFu) == 0u);

#if defined(__aarch64__)
  auto load_rev_or_rot = [rem0](const uint8_t* p) -> float32x4_t {
    const float32x4_t v = Load4fBE(p);
    if (!rem0) [[likely]] {
      const float32x4_t r = vrev64q_f32(v);
      return vextq_f32(r, r, 2);
    }
    return vextq_f32(v, v, 1);
  };
  for (uint32_t m = 0; m < 15; ++m) {
    const uint8_t* const wp = w2_base - m * 128u;
    const uint8_t* const bp = b_base + (15u - m) * 64u;
    float32x4_t acc = vmulq_f32(load_rev_or_rot(wp - 16u), Load4fBE(bp + 0u));
    acc = vfmaq_f32(acc, load_rev_or_rot(wp - 32u), Load4fBE(bp + 16u));
    acc = vfmaq_f32(acc, load_rev_or_rot(wp - 48u), Load4fBE(bp + 32u));
    acc = vfmaq_f32(acc, load_rev_or_rot(wp - 64u), Load4fBE(bp + 48u));
    samples[17u + m] = -vaddvq_f32(acc);
  }
#else
  for (uint32_t m = 0; m < 15; ++m) {
    const uint8_t* const wp = w2_base - m * 128u;
    const uint8_t* const bp = b_base + (15u - m) * 64u;
    float t[4];
    for (uint32_t c = 0; c < 4; ++c) {
      const uint8_t* const wc = wp - 16u - c * 16u;
      const uint8_t* const bc = bp + c * 16u;
      const float w0 = LfRaw(wc + 0u), w1 = LfRaw(wc + 4u);
      const float w2 = LfRaw(wc + 8u), w3 = LfRaw(wc + 12u);
      const float b0 = LfRaw(bc + 0u), b1 = LfRaw(bc + 4u);
      const float b2 = LfRaw(bc + 8u), b3 = LfRaw(bc + 12u);
      double p0, p1, p2, p3;
      if (!rem0) {
        p0 = -double(w3 * b0);
        p1 = -double(w2 * b1);
        p2 = -double(w1 * b2);
        p3 = -double(w0 * b3);
      } else {
        p0 = -double(w1 * b0);
        p1 = -double(w2 * b1);
        p2 = -double(w3 * b2);
        p3 = -double(w0 * b3);
      }
      t[c] = float((p0 + p2) + (p1 + p3));
    }
    samples[17u + m] = ((t[3] + t[2]) + t[1]) + t[0];
  }
#endif

  // Quantize to saturated big-endian int16_t and write with stride.
  if (stride == 1) {
    uint8_t* const op = Hp(base, out_addr & ~0xFu);
#if defined(__aarch64__)
    const float32x4_t v_scale = vdupq_n_f32(32768.0f);
    for (uint32_t g = 0; g < 4; ++g) {
      const int32x4_t lo = vcvtq_s32_f32(vmulq_f32(vld1q_f32(samples + g * 8u), v_scale));
      const int32x4_t hi = vcvtq_s32_f32(vmulq_f32(vld1q_f32(samples + g * 8u + 4u), v_scale));
      const int16x8_t packed = vcombine_s16(vqmovn_s32(lo), vqmovn_s32(hi));
      vst1q_u8(op + g * 16u, vrev16q_u8(vreinterpretq_u8_s16(packed)));
    }
#else
    for (uint32_t i = 0; i < 32; ++i) {
      E16Raw(op + i * 2u, static_cast<uint16_t>(QuantS16(samples[i])));
    }
#endif
  } else {
    uint8_t* op = Hp(base, out_addr);
    const uint32_t step = static_cast<uint32_t>(stride) << 1;
#if defined(__aarch64__)
    const float32x4_t v_scale = vdupq_n_f32(32768.0f);
    int16_t q[32];
    for (uint32_t g = 0; g < 4; ++g) {
      const int32x4_t lo = vcvtq_s32_f32(vmulq_f32(vld1q_f32(samples + g * 8u), v_scale));
      const int32x4_t hi = vcvtq_s32_f32(vmulq_f32(vld1q_f32(samples + g * 8u + 4u), v_scale));
      vst1q_s16(q + g * 8u, vcombine_s16(vqmovn_s32(lo), vqmovn_s32(hi)));
    }
    for (uint32_t i = 0; i < 32; ++i) {
      E16Raw(op, static_cast<uint16_t>(q[i]));
      op += step;
    }
#else
    for (uint32_t i = 0; i < 32; ++i) {
      E16Raw(op, static_cast<uint16_t>(QuantS16(samples[i])));
      op += step;
    }
#endif
  }
}

}  // namespace fh1::fmod
