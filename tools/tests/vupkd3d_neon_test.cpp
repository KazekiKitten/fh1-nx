// Wave 6-C1 Host Verification:
// Exhaustive bit-exact test of REX_VUPKD3D_FLOAT16_4 (all 65,536 uint16_t values)
// and REX_VPKD3D_FLOAT16_4 (all boundary exponents/mantissas + NaN/Inf/±65504/subnormals + 200k random u32).

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

struct Reg32 {
  union {
    uint32_t u32;
    uint16_t u16;
    float f32;
  };
};

struct Vec128 {
  union {
    uint32_t u32[4];
    uint16_t u16[8];
    uint8_t u8[16];
  };
};

// Reference scalar expressions matching ReXGlue codegen output verbatim.
static uint32_t RefUnpackF16(uint16_t h, Reg32& tmp, Vec128& vtmp) {
  tmp.u32 = h;
  vtmp.u32[0] = ((tmp.u32 & 0x8000u) << 16) | (((tmp.u32 & 0x7C00u) + 0x1C000u) << 13) |
                ((tmp.u32 & 0x03FFu) << 13);
  if ((tmp.u32 & 0x7C00u) == 0u) vtmp.u32[0] = (tmp.u32 & 0x8000u) << 16;
  return vtmp.u32[0];
}

// Exact lane-wise equivalent of the AArch64 NEON REX_VUPKD3D_FLOAT16_4 macro.
static uint32_t NeonAlgoUnpackF16(uint16_t h) {
  const uint32_t hx = h;
  const uint32_t sign = (hx & 0x8000u) << 16;
  const uint32_t exp = hx & 0x7C00u;
  const uint32_t norm = sign | (((hx & 0x7FFFu) + 0x1C000u) << 13);
  return (exp == 0u) ? sign : norm;
}

static uint16_t RefPackF16(uint32_t u, Reg32& tmp, Vec128& vtmp) {
  tmp.u32 = u & 0x7FFFFFFFu;
  vtmp.u8[0] = (tmp.f32 != tmp.f32) || (tmp.f32 > 65504.0f) ? 0xFF : uint8_t((u & 0x7F800000u) >> 23);
  tmp.u16 = vtmp.u8[0] != 0xFF ? uint16_t((u & 0x007FE000u) >> 13) : 0x0;
  uint16_t out = vtmp.u8[0] != 0xFF
                     ? (vtmp.u8[0] > 0x70
                            ? uint16_t((((vtmp.u8[0] - 0x70) << 10) + tmp.u16))
                            : (0x71 - vtmp.u8[0] > 31
                                   ? uint16_t(0x0)
                                   : uint16_t((0x400 + tmp.u16) >> (0x71 - vtmp.u8[0]))))
                     : uint16_t(0x7FFF);
  out |= uint16_t((u & 0x80000000u) >> 16);
  return out;
}

// Exact lane-wise equivalent of the AArch64 NEON REX_VPKD3D_FLOAT16_4 macro.
static uint16_t NeonAlgoPackF16(uint32_t u, Reg32& tmp, Vec128& vtmp) {
  const uint32_t absu = u & 0x7FFFFFFFu;
  const uint32_t sat = absu > 0x477FE000u ? 0xFFFFFFFFu : 0u;
  const uint32_t exp = (u & 0x7F800000u) >> 23;
  const uint32_t mant = (u & 0x007FE000u) >> 13;
  const uint32_t norm = ((exp - 0x70u) << 10) + mant;
  const uint32_t sh = 0x71u - exp;
  const uint32_t sub = (sh <= 31u) ? ((0x400u + mant) >> sh) : 0u;
  const uint32_t body = (exp > 0x70u) ? norm : sub;
  const uint32_t sign = (u & 0x80000000u) >> 16;
  const uint32_t res = (sat ? 0x7FFFu : body) | sign;
  tmp.u32 = absu;
  vtmp.u8[0] = uint8_t(sat ? 0xFFu : exp);
  tmp.u16 = uint16_t(sat ? 0u : mant);
  return uint16_t(res);
}

int main() {
  // 1. Exhaustive FP16 -> FP32 across ALL 65,536 uint16_t values.
  uint64_t unpack_diffs = 0;
  for (uint32_t h = 0; h < 65536u; ++h) {
    Reg32 rt{}, nt{};
    Vec128 rv{}, nv{};
    const uint32_t r = RefUnpackF16(uint16_t(h), rt, rv);
    const uint32_t n = NeonAlgoUnpackF16(uint16_t(h));
    if (r != n) {
      if (unpack_diffs < 8) {
        std::fprintf(stderr, "UNPACK DIFF h=0x%04X ref=0x%08X neon=0x%08X\n", h, r, n);
      }
      ++unpack_diffs;
    }
    (void)nt;
    (void)nv;
  }
  if (unpack_diffs != 0) {
    std::fprintf(stderr, "[FAIL] REX_VUPKD3D_FLOAT16_4: %llu diffs\n", (unsigned long long)unpack_diffs);
    return 1;
  }
  std::printf("[PASS] REX_VUPKD3D_FLOAT16_4: all 65,536 uint16_t values bit-exact (0 diffs)\n");

  // 2. FP32 -> FP16 across all 256 exponents x boundary mantissas + specials + 200,000 random u32.
  std::vector<uint32_t> vals;
  vals.reserve(256 * 16 + 200100);
  const uint32_t mants[] = {
      0x000000u, 0x000001u, 0x001FFFu, 0x002000u, 0x002001u,
      0x3FE000u, 0x3FFFFFu, 0x400000u, 0x7FC000u, 0x7FDFFFu,
      0x7FE000u, 0x7FE001u, 0x7FFFFEu, 0x7FFFFFu,
  };
  for (uint32_t sign = 0; sign <= 1; ++sign) {
    for (uint32_t exp = 0; exp < 256; ++exp) {
      for (uint32_t m : mants) {
        vals.push_back((sign << 31) | (exp << 23) | m);
      }
    }
  }
  // Explicit ±65504.0f ± 1 ULP, ±Inf, NaNs, ±0.0f
  for (uint32_t u : {0x477FDFFFu, 0x477FE000u, 0x477FE001u, 0xC77FDFFFu, 0xC77FE000u, 0xC77FE001u,
                     0x7F800000u, 0xFF800000u, 0x7F800001u, 0x7FC00000u, 0xFFC00000u, 0xFFFFFFFFu,
                     0x00000000u, 0x80000000u, 0x38800000u, 0x387FE000u, 0x33800000u, 0x337FFFFFu}) {
    vals.push_back(u);
  }
  std::mt19937 rng(0xF16F3201u);
  for (int i = 0; i < 200000; ++i) {
    vals.push_back(rng());
  }

  uint64_t pack_diffs = 0;
  for (uint32_t u : vals) {
    Reg32 rt{}, nt{};
    Vec128 rv{}, nv{};
    rt.u32 = nt.u32 = 0xDEADBEEFu;
    rv.u32[0] = nv.u32[0] = 0xCAFEBABEu;
    const uint16_t r = RefPackF16(u, rt, rv);
    const uint16_t n = NeonAlgoPackF16(u, nt, nv);
    if (r != n || rt.u32 != nt.u32 || rv.u8[0] != nv.u8[0]) {
      if (pack_diffs < 8) {
        std::fprintf(stderr, "PACK DIFF u=0x%08X ref=0x%04X neon=0x%04X tmp=0x%08X/0x%08X vtmp=0x%02X/0x%02X\n",
                     u, r, n, rt.u32, nt.u32, rv.u8[0], nv.u8[0]);
      }
      ++pack_diffs;
    }
  }
  if (pack_diffs != 0) {
    std::fprintf(stderr, "[FAIL] REX_VPKD3D_FLOAT16_4: %llu diffs across %zu inputs\n",
                 (unsigned long long)pack_diffs, vals.size());
    return 1;
  }
  std::printf("[PASS] REX_VPKD3D_FLOAT16_4: %zu inputs (all 256 exps x boundaries + specials + 200k random) "
              "bit-exact including tmp/vtmp (0 diffs)\n",
              vals.size());
  return 0;
}
