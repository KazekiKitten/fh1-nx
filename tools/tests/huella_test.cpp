// FH1-nx host tests for the texture checksums (src/renderer/fh1_nativo_xenos.h) as the console computes them: the ARM
// branch, with the CRC32 instructions in software (arm_crc/arm_acle.h). The other host tests take the XXH3 branch.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <set>
#include <vector>

#include "renderer/fh1_nativo_xenos.h"

#if !defined(__ARM_FEATURE_CRC32)
#error "this test is for the ARM branch: build it with run_huella_test.sh"
#endif

using fh1::nativo::HuellaBytesRapida;
using fh1::nativo::HuellaMuestra;
using fh1::nativo::kPasoMuestra;
using fh1::nativo::kVentanaMuestra;

namespace {

int g_failures = 0;

void Expect(bool cond, const char* msg, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
    ++g_failures;
  }
}

#define EXPECT(c) Expect((c), #c, __LINE__)

std::mt19937_64 g_random(1);

std::vector<uint8_t> Noise(size_t bytes) {
  std::vector<uint8_t> v(bytes);
  for (uint8_t& b : v) {
    b = uint8_t(g_random());
  }
  return v;
}

uint64_t Whole(const std::vector<uint8_t>& v, uint64_t seed = 0) { return HuellaBytesRapida(v.data(), v.size(), seed); }
uint64_t Sample(const std::vector<uint8_t>& v, uint64_t seed = 0) { return HuellaMuestra(v.data(), v.size(), seed); }

// A car's interior in the memory of the last car's, 512x512 DXT5: every sampled window counts, not only the last one.
void TestEachWindowCounts() {
  const std::vector<uint8_t> before = Noise(256 * 1024);
  for (size_t window = 0; window < before.size(); window += kPasoMuestra) {
    std::vector<uint8_t> after = before;
    after[window + g_random() % kVentanaMuestra] ^= 0x40;
    EXPECT(Sample(after) != Sample(before));
  }
  std::vector<uint8_t> other = Noise(before.size());
  std::memcpy(&other[other.size() - 1024], &before[before.size() - 1024], 1024);
  EXPECT(Sample(other) != Sample(before));
}

// The base level's checksum is the seed of the mips'.
void TestTheSeedCounts() {
  for (const size_t bytes : {64u, 128u, 4096u, 4096u + 24u}) {
    const std::vector<uint8_t> mips = Noise(bytes);
    std::set<uint64_t> seen;
    for (int i = 0; i < 1000; ++i) {
      seen.insert(Whole(mips, g_random()));
    }
    EXPECT(seen.size() == 1000);
  }
}

// Flat areas repeat one 16-byte block: a change that is the same in every block must not cancel out.
void TestRepeatedBlocksCount() {
  std::set<uint64_t> whole, sample;
  for (int i = 0; i < 1000; ++i) {
    const std::vector<uint8_t> block = Noise(16);
    std::vector<uint8_t> flat(64 * 1024);
    for (size_t at = 0; at < flat.size(); at += 16) {
      std::memcpy(&flat[at], block.data(), 16);
    }
    whole.insert(Whole(flat));
    sample.insert(Sample(flat));
  }
  EXPECT(whole.size() == 1000);
  EXPECT(sample.size() == 1000);
}

// Any single bit, at every length's own path (64, 16, 8, 4, 2 and 1 bytes at a time).
void TestEveryBitCounts() {
  for (size_t bytes = 1; bytes <= 160; ++bytes) {
    std::vector<uint8_t> v = Noise(bytes);
    const uint64_t before = Whole(v);
    for (size_t bit = 0; bit < bytes * 8; ++bit) {
      v[bit / 8] ^= uint8_t(1u << (bit % 8));
      EXPECT(Whole(v) != before);
      v[bit / 8] ^= uint8_t(1u << (bit % 8));
    }
    EXPECT(Whole(v) == before);
  }
}

}  // namespace

int main() {
  TestEachWindowCounts();
  TestTheSeedCounts();
  TestRepeatedBlocksCount();
  TestEveryBitCounts();
  if (g_failures) {
    std::fprintf(stderr, "huella_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("huella_test: all passed\n");
  return 0;
}
