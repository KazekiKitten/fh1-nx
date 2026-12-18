// FH1-nx host unit tests for dense texture hash sampling (fh1_nativo_xenos.h) and CPU texture conversions
// (fh1_dk_texturas_conv.h: k_DXT3A -> R8, Float16, Xenos PWL gamma, per-channel sign decoding, exp_adjust).

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include "fh1_dk_texturas_conv.h"
#include "fh1_nativo_xenos.h"

namespace {

int g_failures = 0;

void Expect(bool cond, const char* msg, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
    ++g_failures;
  }
}

#define EXPECT(c) Expect((c), #c, __LINE__)

void ExpectNear(float a, float b, float tol, const char* msg, int line) {
  if (!(std::fabs(a - b) <= tol)) {
    std::fprintf(stderr, "FAIL line %d: %s (got %.6f, expected %.6f, tol %.6f)\n", line, msg, a, b, tol);
    ++g_failures;
  }
}

#define EXPECT_NEAR(a, b, tol) ExpectNear((a), (b), (tol), #a " ~= " #b, __LINE__)

void TestBytesAndHuellaMuestra() {
  using fh1::nativo::BytesMuestra;
  using fh1::nativo::HuellaMuestra;
  using fh1::nativo::HuellaBytesRapida;

  // Verify BytesMuestra matches the exact byte count hashed and satisfies <= 12.5% + 128 B on large buffers.
  const size_t sizes[] = {0, 1, 63, 127, 128, 129, 1023, 1024, 1025, 1151, 1152, 2048, 4096, 65536, 131072, 262144,
                          300000};
  for (size_t n : sizes) {
    const size_t bm = BytesMuestra(n);
    if (n == 0) {
      EXPECT(bm == 0);
    } else if (n <= 128) {
      EXPECT(bm == n);
    } else {
      EXPECT(bm <= n);
      if (n >= 65536) {
        EXPECT(bm * 2 <= n);
        EXPECT(bm <= n / 8 + 256);
      }
    }
  }

  // Deterministic mutation detection: every 1 KB probe window [k*1024, k*1024+128) and the final 128 B tail
  // must detect any single-byte flip in a 256 KB texture.
  constexpr size_t kTexSize = 256 * 1024;
  std::vector<uint8_t> buf(kTexSize);
  for (size_t i = 0; i < kTexSize; ++i) {
    buf[i] = uint8_t((i * 37u + 13u) & 0xFFu);
  }
  const uint64_t h0 = HuellaMuestra(buf.data(), buf.size(), 0);
  EXPECT(h0 == HuellaMuestra(buf.data(), buf.size(), 0));

  for (size_t pos = 0; pos < kTexSize; pos += 1024) {
    // Flip first byte and last byte of each 128 B window.
    buf[pos] ^= 0x5Au;
    EXPECT(HuellaMuestra(buf.data(), buf.size(), 0) != h0);
    buf[pos] ^= 0x5Au;

    const size_t end_in_win = pos + 127;
    buf[end_in_win] ^= 0xA5u;
    EXPECT(HuellaMuestra(buf.data(), buf.size(), 0) != h0);
    buf[end_in_win] ^= 0xA5u;
  }

  // Tail window [kTexSize - 128, kTexSize): flip both start and last byte of buffer.
  buf[kTexSize - 128] ^= 0x01u;
  EXPECT(HuellaMuestra(buf.data(), buf.size(), 0) != h0);
  buf[kTexSize - 128] ^= 0x01u;

  buf[kTexSize - 1] ^= 0x80u;
  EXPECT(HuellaMuestra(buf.data(), buf.size(), 0) != h0);
  buf[kTexSize - 1] ^= 0x80u;

  // Non-multiple-of-1024 length (e.g. 65537): tail window still catches last byte.
  std::vector<uint8_t> odd(65537, 0x33);
  const uint64_t h_odd = HuellaMuestra(odd.data(), odd.size(), 0);
  odd.back() ^= 0x01u;
  EXPECT(HuellaMuestra(odd.data(), odd.size(), 0) != h_odd);

  // Small buffer (<= 128 B) hashes identically to HuellaBytesRapida.
  std::vector<uint8_t> small(96, 0x77);
  EXPECT(HuellaMuestra(small.data(), small.size(), 0x1234) == HuellaBytesRapida(small.data(), small.size(), 0x1234));
}

void TestFloat16Conversion() {
  using fh1::nativo::FloatAHalf;
  using fh1::nativo::HalfAFloat;

  const float exact_vals[] = {0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 2.0f, 4.0f, 16.0f, 256.0f, 65504.0f, -65504.0f};
  for (float v : exact_vals) {
    const uint16_t h = FloatAHalf(v);
    EXPECT_NEAR(HalfAFloat(h), v, 0.0f);
  }
  // Signed zero preserves sign bit.
  EXPECT(FloatAHalf(-0.0f) == 0x8000u);
  EXPECT(FloatAHalf(0.0f) == 0x0000u);
  // Overflow clamps to max finite half (+/-65504), never Inf.
  EXPECT(FloatAHalf(100000.0f) == 0x7BFFu);
  EXPECT(FloatAHalf(-100000.0f) == 0xFBFFu);
  EXPECT(FloatAHalf(std::numeric_limits<float>::infinity()) == 0x7BFFu);
  EXPECT(FloatAHalf(-std::numeric_limits<float>::infinity()) == 0xFBFFu);
  // NaN maps to +0.
  EXPECT(FloatAHalf(std::numeric_limits<float>::quiet_NaN()) == 0x0000u);
  // Subnormal round-trip (smallest positive subnormal 2^-24).
  const float min_sub = std::ldexp(1.0f, -24);
  EXPECT(FloatAHalf(min_sub) == 0x0001u);
  EXPECT_NEAR(HalfAFloat(0x0001u), min_sub, 1e-10f);
  // Underflow below 2^-25 rounds to 0.
  EXPECT(FloatAHalf(std::ldexp(1.0f, -26)) == 0x0000u);
}

void TestXenosGammaAndChannelDecode() {
  using fh1::nativo::DecodificarCanalXenos;
  using fh1::nativo::XenosGammaALineal;

  // Endpoints and monotonicity over all 256 8-bit codes.
  EXPECT_NEAR(XenosGammaALineal(0.0f), 0.0f, 1e-6f);
  EXPECT_NEAR(XenosGammaALineal(1.0f), 1.0f, 1e-4f);
  float prev = -1.0f;
  for (uint32_t i = 0; i <= 255; ++i) {
    const float lin = XenosGammaALineal(float(i) / 255.0f);
    EXPECT(lin >= prev);
    EXPECT(lin >= 0.0f && lin <= 1.0f + 1e-5f);
    prev = lin;
  }
  // Mid-gray (128/255 ~= 0.502) in Xenos PWL gamma should be ~0.25 linear (darker than linear 0.5).
  const float mid = XenosGammaALineal(128.0f / 255.0f);
  EXPECT(mid > 0.20f && mid < 0.30f);

  // DecodificarCanalXenos: 8-bit unsigned/signed/biased/gamma.
  EXPECT_NEAR(DecodificarCanalXenos(0, 8, 0), 0.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(255, 8, 0), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(0, 8, 1), 0.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(127, 8, 1), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(128, 8, 1), -1.0f, 1e-6f);   // -128 clamped to -1.0
  EXPECT_NEAR(DecodificarCanalXenos(129, 8, 1), -1.0f, 1e-6f);   // -127 / 127 == -1.0
  EXPECT_NEAR(DecodificarCanalXenos(0, 8, 2), -1.0f, 1e-6f);     // biased 0 -> -1.0
  EXPECT_NEAR(DecodificarCanalXenos(255, 8, 2), 1.0f, 1e-6f);    // biased 255 -> +1.0
  EXPECT_NEAR(DecodificarCanalXenos(255, 8, 3), 1.0f, 1e-4f);

  // 10-bit & 2-bit channels (RGB10A2).
  EXPECT_NEAR(DecodificarCanalXenos(1023, 10, 0), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(511, 10, 1), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(512, 10, 1), -1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(3, 2, 0), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(1, 2, 1), 1.0f, 1e-6f);
  EXPECT_NEAR(DecodificarCanalXenos(2, 2, 1), -1.0f, 1e-6f);
}

void TestDxt3a() {
  using fh1::nativo::ConvertirDxt3aAR8;

  // Single 4x4 block: row r has nibbles (c = 0..3) equal to (r*4 + c) & 0xF.
  uint8_t blk[8]{};
  for (uint32_t r = 0; r < 4; ++r) {
    uint16_t w = 0;
    for (uint32_t c = 0; c < 4; ++c) {
      uint16_t nib = uint16_t((r * 4u + c) & 0xFu);
      w |= uint16_t(nib << (c * 4u));
    }
    blk[r * 2 + 0] = uint8_t(w & 0xFFu);
    blk[r * 2 + 1] = uint8_t(w >> 8);
  }
  uint8_t out4x4[16]{};
  ConvertirDxt3aAR8(blk, 1, 1, 4, 4, out4x4);
  for (uint32_t r = 0; r < 4; ++r) {
    for (uint32_t c = 0; c < 4; ++c) {
      const uint8_t nib = uint8_t((r * 4u + c) & 0xFu);
      EXPECT(out4x4[r * 4 + c] == uint8_t((nib << 4) | nib));
    }
  }

  // Sub-block mip 2x2 with guard bytes after destination.
  uint8_t out2x2[8];
  std::memset(out2x2, 0xCC, sizeof(out2x2));
  ConvertirDxt3aAR8(blk, 1, 1, 2, 2, out2x2);
  EXPECT(out2x2[0] == 0x00u);
  EXPECT(out2x2[1] == 0x11u);
  EXPECT(out2x2[2] == 0x44u);
  EXPECT(out2x2[3] == 0x55u);
  EXPECT(out2x2[4] == 0xCCu);
  EXPECT(out2x2[7] == 0xCCu);

  // Sub-block mip 1x1.
  uint8_t out1x1[4] = {0xDD, 0xDD, 0xDD, 0xDD};
  ConvertirDxt3aAR8(blk, 1, 1, 1, 1, out1x1);
  EXPECT(out1x1[0] == 0x00u);
  EXPECT(out1x1[1] == 0xDDu);

  // Multi-block 128x128 (matches FH1 format 58 textures in fh1nx_001.log).
  std::vector<uint8_t> src128(32 * 32 * 8, 0);
  for (size_t b = 0; b < 32 * 32; ++b) {
    const uint8_t n = uint8_t(b & 0xFu);
    const uint8_t byte = uint8_t((n << 4) | n);
    std::memset(src128.data() + b * 8, byte, 8);
  }
  std::vector<uint8_t> dst128(128 * 128, 0);
  ConvertirDxt3aAR8(src128.data(), 32, 32, 128, 128, dst128.data());
  for (uint32_t y = 0; y < 128; ++y) {
    for (uint32_t x = 0; x < 128; ++x) {
      const size_t b = size_t(y / 4) * 32 + (x / 4);
      const uint8_t n = uint8_t(b & 0xFu);
      EXPECT(dst128[y * 128 + x] == uint8_t((n << 4) | n));
    }
  }
}

void TestUncompAHalfAndFloatScale() {
  using fh1::nativo::ConvertirUncompAHalf;
  using fh1::nativo::EscalarFloat32EnSitio;
  using fh1::nativo::EscalarHalfEnSitio;
  using fh1::nativo::FloatAHalf;
  using fh1::nativo::HalfAFloat;

  // Format 54 (k_2_10_10_10_AS_16_16_16_16) with exp_adjust = 2 (scale 4.0) — exact FH1 1DE5D000 case!
  const uint32_t pixel54 = (1023u) | (512u << 10) | (0u << 20) | (3u << 30);
  uint8_t src54[4];
  std::memcpy(src54, &pixel54, 4);
  const uint8_t signos_unorm[4] = {0, 0, 0, 0};
  uint16_t dst54[4]{};
  EXPECT(ConvertirUncompAHalf(54, src54, 1, signos_unorm, 4.0f, dst54));
  EXPECT_NEAR(HalfAFloat(dst54[0]), 4.0f, 1e-2f);
  EXPECT_NEAR(HalfAFloat(dst54[1]), (512.0f / 1023.0f) * 4.0f, 1e-2f);
  EXPECT_NEAR(HalfAFloat(dst54[2]), 0.0f, 1e-6f);
  EXPECT_NEAR(HalfAFloat(dst54[3]), 4.0f, 1e-2f);

  // Format 6 (k_8_8_8_8) with mixed signs: biased R/G (sign 2), unsigned B/A (sign 0) — fixes cause 40!
  const uint8_t src6[4] = {0, 255, 128, 255};
  const uint8_t signos_mixed[4] = {2, 2, 0, 0};
  uint16_t dst6[4]{};
  EXPECT(ConvertirUncompAHalf(6, src6, 1, signos_mixed, 1.0f, dst6));
  EXPECT_NEAR(HalfAFloat(dst6[0]), -1.0f, 1e-3f);
  EXPECT_NEAR(HalfAFloat(dst6[1]), 1.0f, 1e-3f);
  EXPECT_NEAR(HalfAFloat(dst6[2]), 128.0f / 255.0f, 2e-3f);
  EXPECT_NEAR(HalfAFloat(dst6[3]), 1.0f, 1e-3f);

  // Format 2 (k_8) with Xenos PWL gamma (sign 3) — fixes cause 36!
  const uint8_t src2[2] = {0, 255};
  const uint8_t signos_gamma[4] = {3, 3, 3, 0};
  uint16_t dst2[2]{};
  EXPECT(ConvertirUncompAHalf(2, src2, 2, signos_gamma, 1.0f, dst2));
  EXPECT_NEAR(HalfAFloat(dst2[0]), 0.0f, 1e-6f);
  EXPECT_NEAR(HalfAFloat(dst2[1]), 1.0f, 2e-3f);

  // In-place float16 scaling (exp_adjust = +4 -> x16, with overflow clamped to 65504).
  uint16_t half_buf[3] = {FloatAHalf(1.0f), FloatAHalf(-2.0f), FloatAHalf(8000.0f)};
  EscalarHalfEnSitio(reinterpret_cast<uint8_t*>(half_buf), sizeof(half_buf), 16.0f);
  EXPECT_NEAR(HalfAFloat(half_buf[0]), 16.0f, 1e-3f);
  EXPECT_NEAR(HalfAFloat(half_buf[1]), -32.0f, 1e-3f);
  EXPECT_NEAR(HalfAFloat(half_buf[2]), 65504.0f, 1e-3f);

  // In-place float32 scaling (exp_adjust = -2 -> x0.25).
  float f32_buf[2] = {8.0f, -4.0f};
  EscalarFloat32EnSitio(reinterpret_cast<uint8_t*>(f32_buf), sizeof(f32_buf), 0.25f);
  EXPECT_NEAR(f32_buf[0], 2.0f, 1e-6f);
  EXPECT_NEAR(f32_buf[1], -1.0f, 1e-6f);
}

}  // namespace

int main() {
  TestBytesAndHuellaMuestra();
  TestFloat16Conversion();
  TestXenosGammaAndChannelDecode();
  TestDxt3a();
  TestUncompAHalfAndFloatScale();
  if (g_failures == 0) {
    std::printf("texturas_conv_test: ALL PASSED\n");
    return 0;
  }
  std::fprintf(stderr, "texturas_conv_test: %d FAILURES\n", g_failures);
  return 1;
}
