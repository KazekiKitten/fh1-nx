// FH1-nx: bit-exact ready-made native implementations ported from renut_nx_ultimate_base/natives/
// with Base Disc + TU4 parity:
//   - CRT sin()                    (Base sub_823F0E78 / TU4 sub_82420E30; blur_hand_natives_jq012.h)
//   - CRT exp() + 64-slot memo     (Base sub_823E9348 / TU4 sub_824193F8; blur_hand_natives_batch2.h)
//   - CRT small unaligned memcpy   (Base sub_82A7DBB8 / TU4 sub_82B3AC68; blur_hand_natives_crt.h)
//   - D3D9 SetPixelShaderConstantF (Base sub_82435D18 / TU4 sub_82465CC8; banjo_hand_natives.h)
//   - D3D9 SetVertexShaderConstantF (TU4 sub_82465E28; Base already in fh1_d3d_registros_nativo.cpp)
#pragma once

#include <rex/ppc/context.h>
#include <rex/ppc/diet_ops.h>
#include <rex/system/xmemory.h>

#include <cmath>
#include <cstdint>
#include <cstring>

namespace fh1::crt_nativo {

namespace detail {

// The offset the generated code uses: 0 on the Switch, whose map has the 0xE0000000 view at its exact place (a fixed
// 0x1000 here put this file's copies one page away from the game's own loads).
[[gnu::always_inline]] inline uint64_t PhysOff(uint32_t ea) noexcept {
  return rex::memory::detail::PhysicalHostOffset(ea);
}

[[gnu::always_inline]] inline uint8_t* Raw(uint8_t* base, uint32_t ea) noexcept {
  return base + ea + PhysOff(ea);
}

// True when [ea, ea + len) does not wrap 4 GB and stays in one view (one host offset).
[[gnu::always_inline]] inline bool Straight(uint32_t ea, uint32_t len) noexcept {
  if (len == 0) return true;
  const uint32_t end = ea + len - 1u;
  if (end < ea) return false;
  return PhysOff(ea) == PhysOff(end);
}

[[gnu::always_inline]] inline uint32_t Ld32(const uint8_t* p) noexcept {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

[[gnu::always_inline]] inline uint64_t Ld64(const uint8_t* p) noexcept {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}

[[gnu::always_inline]] inline void St64(uint8_t* p, uint64_t v) noexcept {
  v = __builtin_bswap64(v);
  std::memcpy(p, &v, 8);
}

[[gnu::always_inline]] inline double D64(uint64_t b) noexcept {
  double d;
  std::memcpy(&d, &b, 8);
  return d;
}

[[gnu::always_inline]] inline uint64_t U64(double d) noexcept {
  uint64_t b;
  std::memcpy(&b, &d, 8);
  return b;
}

[[gnu::always_inline]] inline float F32(uint32_t b) noexcept {
  float f;
  std::memcpy(&f, &b, 4);
  return f;
}

[[gnu::always_inline]] inline void Fence() noexcept { __asm__ __volatile__("" ::: "memory"); }

template <class T>
[[gnu::always_inline]] inline void Pin(T& x) noexcept {
#if defined(__aarch64__)
  __asm__ __volatile__("" : "+w"(x));
#elif defined(__x86_64__) || defined(_M_X64)
  __asm__ __volatile__("" : "+x"(x));
#endif
}

[[gnu::always_inline]] inline void CopySmall(uint8_t* d, const uint8_t* s, uint32_t n) noexcept {
  if (n >= 16u) {
    if (n > 32u) {
      uint8_t a[16], b[16], c[16], e[16];
      std::memcpy(a, s, 16);
      std::memcpy(b, s + 16, 16);
      std::memcpy(c, s + n - 32, 16);
      std::memcpy(e, s + n - 16, 16);
      std::memcpy(d, a, 16);
      std::memcpy(d + 16, b, 16);
      std::memcpy(d + n - 32, c, 16);
      std::memcpy(d + n - 16, e, 16);
    } else {
      uint8_t a[16], e[16];
      std::memcpy(a, s, 16);
      std::memcpy(e, s + n - 16, 16);
      std::memcpy(d, a, 16);
      std::memcpy(d + n - 16, e, 16);
    }
  } else if (n >= 8u) {
    uint64_t a, e;
    std::memcpy(&a, s, 8);
    std::memcpy(&e, s + n - 8, 8);
    std::memcpy(d, &a, 8);
    std::memcpy(d + n - 8, &e, 8);
  } else if (n >= 4u) {
    uint32_t a, e;
    std::memcpy(&a, s, 4);
    std::memcpy(&e, s + n - 4, 4);
    std::memcpy(d, &a, 4);
    std::memcpy(d + n - 4, &e, 4);
  } else if (n >= 2u) {
    uint16_t a, e;
    std::memcpy(&a, s, 2);
    std::memcpy(&e, s + n - 2, 2);
    std::memcpy(d, &a, 2);
    std::memcpy(d + n - 2, &e, 2);
  } else if (n == 1u) {
    *d = *s;
  }
}

[[gnu::noinline]] inline void MoveLarge(uint8_t* d, const uint8_t* s, uint32_t n) noexcept {
  std::memmove(d, s, n);
}

}  // namespace detail

// 1. CRT sin(f1) -> f1 (Base sub_823F0E78 / TU4 sub_82420E30)
// Constant table layout (relative to table_addr):
//   +8: 1/pi, +16: range limit, +28: fhi (+1.0f), +32: flo (-1.0f), +40/+48: pi reduction hi/lo,
//   +56..+112: degree-17 sin polynomial coefficients; one = 1.0 (0x82000DB8), big = out-of-range fallback.
template <uint32_t kTableAddr, uint32_t kOneAddr, uint32_t kBigAddr>
[[gnu::always_inline]] inline bool SinNative(PPCContext& __restrict ctx, uint8_t* base) noexcept {
  using namespace detail;
  const uint32_t sp = ctx.r1.u32;
  if (!Straight(sp - 32u, 32u) || uint32_t(sp - 0x82000000u) < 0x01800020u) [[unlikely]] {
    return false;
  }
  const double x = ctx.f1.f64;
  ctx.fpscr.disableFlushMode();
  Fence();
  const uint8_t* t = Raw(base, kTableAddr);
  const double c8 = D64(Ld64(t + 8));
  const double c16 = D64(Ld64(t + 16));
  const double c40 = D64(Ld64(t + 40));
  const double c48 = D64(Ld64(t + 48));
  const double c56 = D64(Ld64(t + 56));
  const double c64 = D64(Ld64(t + 64));
  const double c72 = D64(Ld64(t + 72));
  const double c80 = D64(Ld64(t + 80));
  const double c88 = D64(Ld64(t + 88));
  const double c96 = D64(Ld64(t + 96));
  const double c104 = D64(Ld64(t + 104));
  const double c112 = D64(Ld64(t + 112));
  const double flo = double(F32(Ld32(t + 32)));
  const double fhi = double(F32(Ld32(t + 28)));
  const double one = D64(Ld64(Raw(base, kOneAddr)));
  const double big = D64(Ld64(Raw(base, kBigAddr)));

  const uint64_t abs_bits = U64(x) & 0x7FFFFFFFFFFFFFFFull;
  const double f0 = D64(abs_bits);
  const double scaled = c8 * f0;
  const int64_t rounded = ::rex::ppc::fctid(scaled);
  const double f12 = ::rex::ppc::GeZeroAnyMode(x) ? fhi : flo;
  const double n = double(rounded);
  const double r1 = -std::fma(c40, n, -f0);
  const int64_t z = ::rex::ppc::fctidz(n);
  const uint64_t trunc_bits = uint64_t(z);
  const bool odd = (z & 1) != 0;
  const double f9 = -std::fma(c48, n, -r1);
  const double sq = f9 * f9;
  double p = std::fma(c112, sq, c104);
  p = std::fma(p, sq, c96);
  p = std::fma(p, sq, c88);
  p = std::fma(p, sq, c80);
  p = std::fma(p, sq, c72);
  p = std::fma(p, sq, c64);
  p = std::fma(p, sq, c56);
  p = std::fma(p, sq, one);
  double v = p * f9;
  if (odd) v = -v;
  v = v * f12;
  double result;
  if (abs_bits == 0) {
    result = x;
  } else {
    const double diff = f0 - c16;
    result = ::rex::ppc::GeZeroAnyMode(diff) ? big : v;
  }
  Pin(result);
  uint8_t* d = Raw(base, sp - 32u);
  St64(d, trunc_bits);
  St64(d + 8, abs_bits);
  ctx.f1.f64 = result;
  return true;
}

// 2. CRT exp(f1) -> f1 with 64-entry per-thread memo table (Base sub_823E9348 / TU4 sub_824193F8)
struct ExpMemo {
  uint64_t x = 0;
  uint64_t result = 0;
  uint64_t mem = 0;
  bool valid = false;
};

template <uint32_t kTableAddr>
[[gnu::always_inline]] inline bool ExpNative(PPCContext& __restrict ctx, uint8_t* base) noexcept {
  using namespace detail;
  const uint32_t sp = ctx.r1.u32;
  if (!Straight(sp - 16u, 8u) || uint32_t(sp - 0x82000000u) < 0x01800010u) [[unlikely]] {
    return false;
  }
  const double x = ctx.f1.f64;
  thread_local ExpMemo memo[64];
  const uint64_t xb = U64(x);
  ExpMemo* slot = &memo[(xb ^ (xb >> 23) ^ (xb >> 41)) & 63u];
  if (slot->valid && slot->x == xb) {
    St64(Raw(base, sp - 16u), slot->mem);
    ctx.f1.u64 = slot->result;
    ctx.fpscr.disableFlushMode();
    return true;
  }
  ctx.fpscr.disableFlushMode();
  Fence();
  const uint8_t* t = Raw(base, kTableAddr);
  const double c0 = D64(Ld64(t));
  const double c8 = D64(Ld64(t + 8));
  const double c16 = D64(Ld64(t + 16));
  const double c32 = D64(Ld64(t + 32));
  const double c40 = D64(Ld64(t + 40));
  const double c48 = D64(Ld64(t + 48));
  const double c56 = D64(Ld64(t + 56));
  const double c64 = D64(Ld64(t + 64));
  const double c72 = D64(Ld64(t + 72));
  const double c80 = D64(Ld64(t + 80));
  const double c88 = D64(Ld64(t + 88));
  const double c96 = D64(Ld64(t + 96));
  const double f104 = double(F32(Ld32(t + 104)));
  const double f108 = double(F32(Ld32(t + 108)));

  const double scaled = c32 * x;
  const double n = double(::rex::ppc::fctid(scaled));
  double f13 = -std::fma(c40, n, -x);
  const int64_t whole = ::rex::ppc::fctiwz(n);
  const uint32_t r10 = uint32_t(uint64_t(whole)) + 1u;
  f13 = -std::fma(c48, n, -f13);
  double f12 = f13 * f13;
  double f11 = std::fma(c72, f12, c64);
  const double f10 = std::fma(c96, f12, c88);
  f11 = std::fma(f11, f12, c56);
  f12 = std::fma(f10, f12, c80);
  f13 = f11 * f13;
  f12 = f12 - f13;
  f13 = f13 / f12;
  double f0 = f13 + f108;
  uint64_t mem = uint64_t(whole);
  if (r10 != 0) {
    uint64_t b = U64(f0);
    const uint32_t hi = uint32_t(b >> 48);
    const uint32_t keep = hi & 32783u;
    const int32_t e = int32_t((hi >> 4) & 0x7FFu) - 1022;
    uint32_t r = uint32_t(e) + r10;
    r += 1022u;
    r <<= 4;
    r |= keep;
    b = (b & 0x0000FFFFFFFFFFFFull) | (uint64_t(uint16_t(r)) << 48);
    f0 = D64(b);
    mem = b;
  }
  const double f11b = x - c0;
  const double f10b = c8 - x;
  f0 = ::rex::ppc::GeZeroAnyMode(f11b) ? c16 : f0;
  double result = ::rex::ppc::GeZeroAnyMode(f10b) ? f104 : f0;
  Pin(result);
  slot->x = xb;
  slot->result = U64(result);
  slot->mem = mem;
  slot->valid = true;
  St64(Raw(base, sp - 16u), mem);
  ctx.f1.f64 = result;
  return true;
}

// 3. CRT small unaligned memcpy (Base sub_82A7DBB8 / TU4 sub_82B3AC68)
[[gnu::always_inline]] inline bool SmallMemcpyNative(PPCContext& __restrict ctx, uint8_t* base) noexcept {
  using namespace detail;
  const uint64_t d64 = ctx.r3.u64, s64 = ctx.r4.u64, n64 = ctx.r5.u64;
  if (n64 >= 0x80000000ull) [[unlikely]] return false;
  const uint32_t d = uint32_t(d64), src = uint32_t(s64), n = uint32_t(n64);
  if (n != 0) {
    if (!Straight(d, n) || !Straight(src, n)) [[unlikely]] return false;
    if (uint32_t(d - src) - 1u < n - 1u) [[unlikely]] return false;  // src < d < src + n: forward smear
  }
  const uint32_t mis = d & 3u;
  const uint32_t head = mis ? (n < 4u - mis ? n : 4u - mis) : 0u;
  const uint32_t words = (n - head) >> 2;
  uint32_t last = 0;
  if (words != 0) {
    const uint8_t* q = Raw(base, src + head + 4u * (words - 1u));
    last = uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | uint32_t(q[3]);
  }
  if (n != 0) {
    uint8_t* dp = Raw(base, d);
    const uint8_t* sp = Raw(base, src);
    if (n <= 64u) {
      CopySmall(dp, sp, n);
    } else {
      MoveLarge(dp, sp, n);
    }
  }
  ctx.r4.u64 = s64 + n64;
  ctx.r5.u64 = n64 - head;
  ctx.r6.u64 = d64 + n64;
  if (words != 0) {
    ctx.r7.u64 = last;
    if ((src + head) & 3u) {
      ctx.r8.u64 = (last >> 8) & 0xFFu;
      ctx.r9.u64 = (last >> 16) & 0xFFu;
      ctx.r10.u64 = last >> 24;
    }
  }
  return true;
}

// 4. D3D9 SetPixelShaderConstantF (first=376, mask_offset=8) & SetVertexShaderConstantF (first=120, mask_offset=0)
template <uint32_t kFirst, uint32_t kMaskOffset>
[[gnu::always_inline]] inline bool ShaderConstantsUploadNative(PPCContext& __restrict ctx, uint8_t* base) noexcept {
  using namespace detail;
  if (ctx.r6.u64 >> 32) [[unlikely]] return false;
  const uint32_t count = ctx.r6.u32;
  const uint32_t src = ctx.r5.u32;
  const uint32_t mask = ctx.r3.u32 + kMaskOffset;
  const uint32_t dst = (((ctx.r4.u32 + kFirst) << 4) + ctx.r3.u32) & ~15u;
  if (mask > 0xFFFFFFF7u || count > 0x0FFFFFFFu) [[unlikely]] return false;
  const uint32_t bytes = count << 4;
  if (count) {
    if (!Straight(dst, bytes) || !Straight(src, bytes)) [[unlikely]] return false;
    if (uint32_t(src - dst) < bytes || uint32_t(dst - src) < bytes) [[unlikely]] return false;
    uint8_t* d = Raw(base, dst);
    const uint8_t* p = Raw(base, src);
    if (count <= 8u) {
      const uint8_t* const end = p + bytes;
      do {
        uint8_t tmp[16];
        std::memcpy(tmp, p, 16);
        std::memcpy(d, tmp, 16);
        d += 16;
        p += 16;
      } while (p != end);
    } else {
      std::memcpy(d, p, bytes);
    }
  }
  uint64_t m;
  std::memcpy(&m, Raw(base, mask), 8);
  m |= __builtin_bswap64(ctx.r7.u64);
  std::memcpy(Raw(base, mask), &m, 8);
  return true;
}

}  // namespace fh1::crt_nativo
