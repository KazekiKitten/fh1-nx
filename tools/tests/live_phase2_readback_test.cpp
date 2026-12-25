// FH1-nx Phase 2 Host Unit Test Suite:
//   - forza::readback_wait (lock-free color/depth separation, overlap, multi-owner union/release)
//   - fh1::readback::LocalTileOffset2D4Bpp (bijective 1024-entry match against DesplazamientoMosaico2D)
//   - fh1::readback::WriteTiledRGBA8ToGuest (all Endian128 modes x swap_rb, cross-tile offsets, bounds)
//   - fh1::readback::WriteTiledRGB10A2ToGuest (10-bit R/B swap + Endian128)
//   - fh1::readback::FloatToD24F & WriteTiledDepth24S8ToGuest (D24S8, D24FS8, DR nearest scaling)
//   - forza::online_photo (IsOnlineType, RowPosition, Shutter state machine)

#include "../../app/src/live/online_photo.h"
#include "../../app/src/live/readback_wait.h"
#include "../../src/renderer/fh1_dk_readback_tile.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                                   \
  do {                                                                                     \
    if (!(cond)) {                                                                         \
      std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg);                 \
      ++g_failures;                                                                        \
    }                                                                                      \
  } while (0)

// Exact reference copy of DesplazamientoMosaico2D from src/renderer/fh1_nativo_xenos.h:268-275.
uint32_t RefDesplazamientoMosaico2D(int32_t x, int32_t y, uint32_t pitch, uint32_t log2_bytes) {
  pitch = (pitch + 31u) & ~uint32_t(31);
  const int32_t macro = ((x >> 5) + (y >> 5) * int32_t(pitch >> 5)) << (log2_bytes + 7);
  const int32_t micro = ((x & 7) + ((y & 0xE) << 2)) << log2_bytes;
  const int32_t offset = macro + ((micro & ~0xF) << 1) + (micro & 0xF) + ((y & 1) << 4);
  return uint32_t(((offset & ~0x1FF) << 3) + ((y & 16) << 7) + ((offset & 0x1C0) << 2) +
                  (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 0x3F));
}

void TestReadbackWait() {
  using namespace forza::readback_wait;

  // Idle check: zero active owners.
  for (size_t i = 0; i < size_t(Owner::kCount); ++i) {
    Request(static_cast<Owner>(i), 0);
  }
  CHECK(!HasColorRequest(), "idle: HasColorRequest must be false");
  CHECK(!HasDepthRequest(), "idle: HasDepthRequest must be false");
  CHECK(!MatchesColor(0x1C4E1000u, 0x384000u), "idle: MatchesColor must be false");
  CHECK(!MatchesDepth(0x1D000000u, 0x384000u), "idle: MatchesDepth must be false");

  // Depth owner only activates depth, never color.
  Request(Owner::kPhotoFocus, Pack(0x1D000000u, 0x400000u));
  CHECK(!HasColorRequest(), "depth-only: HasColorRequest must remain false");
  CHECK(HasDepthRequest(), "depth-only: HasDepthRequest must be true");
  CHECK(MatchesDepth(0x1D100000u, 0x10000u), "depth-only: inside range matches");
  CHECK(!MatchesDepth(0x1D400000u, 0x10000u), "depth-only: touching end must not match");
  CHECK(MatchesDepth(0x9D000000u, 0x100u), "depth-only: upper bits masked to 29-bit physical");
  CHECK(!MatchesColor(0x1D000000u, 0x10000u), "depth-only: MatchesColor must stay false");

  // Multi-owner color union & partial release.
  Request(Owner::kBigShot, Pack(0x10000000u, 0x400000u));
  Request(Owner::kPhotoSave, Pack(0x12000000u, 0x400000u));
  CHECK(HasColorRequest(), "multi-color: active");
  CHECK(MatchesColor(0x10000000u, 0x1000u), "multi-color: matches BigShot start");
  CHECK(MatchesColor(0x123FF000u, 0x1000u), "multi-color: matches PhotoSave end");
  CHECK(!MatchesColor(0x12400000u, 0x1000u), "multi-color: past union end");

  Request(Owner::kPhotoSave, 0);
  CHECK(MatchesColor(0x10100000u, 0x1000u), "after PhotoSave release: BigShot still active");
  CHECK(!MatchesColor(0x12000000u, 0x1000u), "after PhotoSave release: PhotoSave gone");

  // Wildcard kAllPhysical.
  Request(Owner::kThumbnail, kAllPhysical);
  CHECK(MatchesColor(0x00001000u, 4), "wildcard matches low phys");
  CHECK(MatchesColor(0x1FFFF000u, 4), "wildcard matches high phys");

  // Livery bake owner stays isolated from general color readbacks so front buffers & scene targets are untouched.
  Request(Owner::kBigShot, 0);
  Request(Owner::kThumbnail, 0);
  Request(Owner::kLiveryBake, kAllPhysical);
  CHECK(!HasColorRequest(), "livery-only: HasColorRequest must remain false");
  CHECK(!MatchesColor(0x1BDB1000u, 0x384000u), "livery-only: front buffer must not match MatchesColor");
  CHECK(HasLiveryRequest(), "livery-only: HasLiveryRequest must be true");
  CHECK(MatchesLivery(0x1F1A0000u, 0x400000u), "livery-only: livery atlas matches MatchesLivery");

  // Clean release restores zero-overhead idle.
  Request(Owner::kLiveryBake, 0);
  Request(Owner::kPhotoFocus, 0);
  CHECK(!HasColorRequest() && !HasLiveryRequest() && !HasDepthRequest(), "all released: idle restored");
}

void TestTileTableBijection() {
  std::array<bool, 1024> seen{};
  const auto& table = fh1::readback::TileTable2D4Bpp();
  for (uint32_t y = 0; y < 32; ++y) {
    for (uint32_t x = 0; x < 32; ++x) {
      const uint16_t off = table[size_t(y) * 32 + x];
      const uint32_t ref = RefDesplazamientoMosaico2D(int32_t(x), int32_t(y), 32, 2);
      CHECK(off == ref, "LocalTileOffset2D4Bpp must match DesplazamientoMosaico2D bit-for-bit");
      CHECK((off & 3u) == 0 && off < 4096u, "tile offset must be 4-byte aligned within 4096 bytes");
      CHECK(!seen[off >> 2], "tile offset must be bijective within 32x32 tile");
      seen[off >> 2] = true;
    }
  }
}

void TestRGBA8TilingAndSwaps() {
  const auto& table = fh1::readback::TileTable2D4Bpp();
  const uint32_t pitch = 96;
  const uint32_t dst_h = 64;
  const uint32_t dst_x = 17, dst_y = 29;
  const uint32_t w = 48, h = 35;

  std::vector<uint8_t> src(w * h * 4);
  for (uint32_t j = 0; j < h; ++j) {
    for (uint32_t i = 0; i < w; ++i) {
      uint8_t* p = src.data() + (size_t(j) * w + i) * 4;
      p[0] = uint8_t((i * 5 + 11) & 0xFF);
      p[1] = uint8_t((j * 7 + 23) & 0xFF);
      p[2] = uint8_t(((i + j) * 3 + 37) & 0xFF);
      p[3] = uint8_t(0xC0 | ((i ^ j) & 0x3F));
    }
  }

  for (uint32_t swap_rb = 0; swap_rb < 2; ++swap_rb) {
    for (uint32_t endian = 0; endian < 4; ++endian) {
      std::vector<uint8_t> guest(0x40000, 0xA5);
      const uint32_t base_phys = 0x10000u;
      const uint32_t info = (swap_rb << 24) | endian;
      fh1::readback::WriteTiledRGBA8ToGuest(src.data(), w * 4, guest.data(), uint32_t(guest.size()),
                                            base_phys, dst_x, dst_y, w, h, pitch, dst_h, info,
                                            table.data());
      for (uint32_t j = 0; j < h; ++j) {
        const uint32_t ty = dst_y + j;
        if (ty >= dst_h) break;
        for (uint32_t i = 0; i < w; ++i) {
          const uint32_t tx = dst_x + i;
          const uint32_t addr = base_phys + RefDesplazamientoMosaico2D(int32_t(tx), int32_t(ty), pitch, 2);
          uint32_t got = 0;
          std::memcpy(&got, guest.data() + addr, 4);
          const uint8_t* s = src.data() + (size_t(j) * w + i) * 4;
          const uint32_t raw = swap_rb
                                   ? (uint32_t(s[2]) | (uint32_t(s[1]) << 8) |
                                      (uint32_t(s[0]) << 16) | (uint32_t(s[3]) << 24))
                                   : (uint32_t(s[0]) | (uint32_t(s[1]) << 8) |
                                      (uint32_t(s[2]) << 16) | (uint32_t(s[3]) << 24));
          const uint32_t expected = fh1::readback::SwapWordEndian(raw, endian);
          CHECK(got == expected, "RGBA8 tiled pixel mismatch");
        }
      }
    }
  }
}

void TestRGB10A2Tiling() {
  const auto& table = fh1::readback::TileTable2D4Bpp();
  const uint32_t r = 0x3ABu, g = 0x155u, b = 0x2CDu, a = 0x3u;
  const uint32_t pixel = r | (g << 10) | (b << 20) | (a << 30);
  uint8_t src[4];
  std::memcpy(src, &pixel, 4);

  std::vector<uint8_t> guest(0x10000, 0);
  const uint32_t info = (1u << 24) | 2u;  // swap_rb=1, endian=k8in32
  fh1::readback::WriteTiledRGB10A2ToGuest(src, 4, guest.data(), uint32_t(guest.size()), 0x2000u,
                                          5, 9, 1, 1, 64, 32, info, table.data());
  const uint32_t addr = 0x2000u + RefDesplazamientoMosaico2D(5, 9, 64, 2);
  uint32_t got = 0;
  std::memcpy(&got, guest.data() + addr, 4);
  const uint32_t swapped = b | (g << 10) | (r << 20) | (a << 30);
  const uint32_t expected = std::byteswap(swapped);
  CHECK(got == expected, "RGB10A2 R/B swap + k8in32 mismatch");
}

void TestDepthD24AndDRScale() {
  using namespace fh1::readback;
  CHECK(FloatToD24F(0.0f) == 0u, "FloatToD24F(0) == 0");
  CHECK(FloatToD24F(-0.1f) == 0u, "FloatToD24F(<0) == 0");
  CHECK(FloatToD24F(1.0f) == 0xFFFFFFu, "FloatToD24F(1) == 0xFFFFFF");
  CHECK(FloatToD24F(0.5f) == 0xE00000u, "FloatToD24F(0.5) == 0xE00000");
  CHECK(FloatToD24F(0.75f) == 0xE80000u, "FloatToD24F(0.75) == 0xE80000");
  CHECK(FloatToD24F(0.25f) == 0xD00000u, "FloatToD24F(0.25) == 0xD00000");

  // Monotonicity across [0, 1].
  uint32_t prev = 0;
  for (int i = 1; i <= 1000; ++i) {
    const float v = float(i) / 1000.0f;
    const uint32_t cur = FloatToD24F(v);
    CHECK(cur >= prev && cur <= 0xFFFFFFu, "FloatToD24F must be monotonic in [0, 0xFFFFFF]");
    prev = cur;
  }

  // Dynamic resolution 64x36 -> 128x72 depth readback (D24S8 & D24FS8).
  const uint32_t src_w = 64, src_h = 36;
  const uint32_t dst_w = 128, dst_h = 72;
  std::vector<uint32_t> src_z(src_w * src_h);
  for (uint32_t j = 0; j < src_h; ++j) {
    for (uint32_t i = 0; i < src_w; ++i) {
      const uint32_t d24 = uint32_t(((uint64_t(j * src_w + i) * 0xFFFFFFull) / (src_w * src_h)));
      const uint32_t s8 = (i + j) & 0xFFu;
      src_z[size_t(j) * src_w + i] = d24 | (s8 << 24);
    }
  }

  const auto& table = TileTable2D4Bpp();
  std::vector<uint8_t> guest(0x40000, 0);
  WriteTiledDepth24S8ToGuest(reinterpret_cast<const uint8_t*>(src_z.data()), src_w, src_h, src_w * 4,
                             guest.data(), uint32_t(guest.size()), 0x4000u, 0, 0, dst_w, dst_h,
                             dst_w, dst_h, 2u /* k8in32 */, true /* float_depth */, table.data());
  // Spot check center pixel (64, 36) -> maps to src (32, 18).
  const uint32_t addr = 0x4000u + RefDesplazamientoMosaico2D(64, 36, dst_w, 2);
  uint32_t got = 0;
  std::memcpy(&got, guest.data() + addr, 4);
  const uint32_t raw_center = src_z[size_t(18) * src_w + 32];
  const uint32_t expected_d24 = FloatToD24F(float(raw_center & 0xFFFFFFu) / 16777215.0f);
  const uint32_t expected_word = std::byteswap((expected_d24 << 8) | ((raw_center >> 24) & 0xFFu));
  CHECK(got == expected_word, "D24FS8 DR nearest-scaled pixel mismatch");
}

void TestOnlinePhotoLogic() {
  using namespace forza::online_photo;

  CHECK(IsOnlineType(6) && IsOnlineType(13) && IsOnlineType(18), "online session types recognized");
  CHECK(!IsOnlineType(0) && !IsOnlineType(1) && !IsOnlineType(10), "offline types not online");

  const std::array<uint32_t, 5> base_ids = {0, 1, 2, 5, 7};
  CHECK(RowPosition(base_ids) == 3, "RowPosition inserts before action 5");
  const std::array<uint32_t, 3> no_tail = {0, 1, 2};
  CHECK(RowPosition(no_tail) == 3, "RowPosition appends when no tail action present");

  Shutter s;
  CHECK(!s.Held(), "Shutter starts released");
  auto a = s.Request(8, 0, true);
  CHECK(a.send && a.samples == 1 && !s.Held(), "Preview clamps samples to 1 without holding");
  auto b = s.Request(16, 1, false);
  CHECK(b.send && b.samples == 1 && s.Held(), "Shutter press holds and clamps to 1 frame");
  auto c = s.Request(8, 0, true);
  CHECK(!c.send && s.Held(), "Held shutter suppresses camera updates");
  auto d = s.Request(4, 0, false);
  CHECK(d.send && d.samples == 1 && !s.Held(), "Returning to Photo Mode preview releases hold");
}

}  // namespace

int main() {
  TestReadbackWait();
  TestTileTableBijection();
  TestRGBA8TilingAndSwaps();
  TestRGB10A2Tiling();
  TestDepthD24AndDRScale();
  TestOnlinePhotoLogic();

  if (g_failures == 0) {
    std::printf("PASS: live_phase2_readback_test (6/6 test groups passed)\n");
    return 0;
  }
  std::fprintf(stderr, "FAIL: live_phase2_readback_test (%d failures)\n", g_failures);
  return 1;
}
