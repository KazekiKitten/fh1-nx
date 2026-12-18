// FH1-nx: Pure Xenon 32x32 tiled guest memory writers for Deko3d color and depth readbacks.
// Header-only with zero Deko3d/SDK dependencies so host unit tests can verify every format
// (RGBA8, RGB10A2, D24S8, D24FS8), R/B swap, Endian128 byte swap, and 32x32 tiling math.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fh1::readback {

// Matches xenos::Endian (0 = kNone, 1 = k8in16, 2 = k8in32, 3 = k16in32).
inline uint32_t SwapWordEndian(uint32_t v, uint32_t endian) {
  switch (endian & 0x3u) {
    case 1:  // k8in16
      return ((v & 0x00FF00FFu) << 8) | ((v & 0xFF00FF00u) >> 8);
    case 2:  // k8in32
      return std::byteswap(v);
    case 3:  // k16in32
      return (v << 16) | (v >> 16);
    default:
      return v;
  }
}

// Xbox 360 2D tile address offset within a 32x32 tile (4 bytes/texel, 4096 bytes/tile).
// Matches DesplazamientoMosaico2D(x, y, 32, 2) in src/renderer/fh1_nativo_xenos.h bit-for-bit.
inline uint16_t LocalTileOffset2D4Bpp(uint32_t x, uint32_t y) {
  const uint32_t x_in = x & 31u;
  const uint32_t y_in = y & 31u;
  const uint32_t micro = ((x_in & 7u) + ((y_in & 0xEu) << 2)) << 2;
  const uint32_t offset = ((micro & ~0xFu) << 1) + (micro & 0xFu) + ((y_in & 1u) << 4);
  return uint16_t(((offset & ~0x1FFu) << 3) + ((y_in & 16u) << 7) + ((offset & 0x1C0u) << 2) +
                  (((((y_in & 8u) >> 2) + (x_in >> 3)) & 3u) << 6) + (offset & 0x3Fu));
}

inline const std::array<uint16_t, 32 * 32>& TileTable2D4Bpp() {
  static const auto table = [] {
    std::array<uint16_t, 32 * 32> t{};
    for (uint32_t y = 0; y < 32; ++y) {
      for (uint32_t x = 0; x < 32; ++x) {
        t[size_t(y) * 32 + x] = LocalTileOffset2D4Bpp(x, y);
      }
    }
    return t;
  }();
  return table;
}

// Convert IEEE-754 float in [0.0, 1.0] to Xbox 360 20e4 floating-point depth (D24F, 24 bits).
// Matches Xenia FloatToD24F (depth_float24_convert.h):
//   - exponent 0..14 (bias 15 for [0,1]): denormalized or normalized with 20-bit mantissa.
inline uint32_t FloatToD24F(float v) {
  if (!(v > 0.0f)) return 0;
  if (v >= 1.0f) return 0xFFFFFFu;
  uint32_t bits = 0;
  std::memcpy(&bits, &v, 4);
  const int32_t exp = int32_t((bits >> 23) & 0xFFu) - 127;  // negative for (0, 1)
  const uint32_t mant23 = bits & 0x7FFFFFu;
  // In Xenos 20e4 (bias 15, values in [0, 1) have exp_20e4 = 15 + exp in [0..14]):
  // Wait: IEEE [0.5, 1.0) has exp = -1 -> 20e4 exp = 14 (0xE), mant20 = mant23 >> 3.
  // [2^-15, 2^-14) has exp = -15 -> 20e4 exp = 0 (denormal): (0x800000 | mant23) >> (4 + (-15 - exp)).
  const int32_t exp24 = exp + 15;
  if (exp24 >= 15) return 0xFFFFFFu;
  if (exp24 > 0) {
    return (uint32_t(exp24) << 20) | (mant23 >> 3);
  }
  const int32_t shift = 4 - exp24;  // >= 4
  if (shift >= 24) return 0;
  return ((0x800000u | mant23) >> shift) & 0xFFFFFu;
}

// Writes linear 32-bit RGBA8 pixels (from Deko3d GPU readback) into Xenon 32x32 tiled guest
// physical memory, applying copy_dest_swap (bit 24) and Endian128 (bits 0..2).
// `tile_table` must have 1024 entries (32x32) matching TablaMosaico2DTexel4().
inline void WriteTiledRGBA8ToGuest(const uint8_t* linear_src, uint32_t src_stride_bytes,
                                   uint8_t* guest_phys, uint32_t guest_phys_limit,
                                   uint32_t base_phys, uint32_t dst_x, uint32_t dst_y,
                                   uint32_t width, uint32_t height, uint32_t pitch,
                                   uint32_t dst_height, uint32_t rb_copy_dest_info,
                                   const uint16_t* tile_table) {
  const bool swap_rb = ((rb_copy_dest_info >> 24) & 0x1u) != 0;
  const uint32_t endian_raw = rb_copy_dest_info & 0x7u;
  const uint32_t endian = endian_raw <= 3u ? endian_raw : 2u;  // default k8in32
  const uint32_t perm = SwapWordEndian(swap_rb ? 0x03000102u : 0x03020100u, endian);
  const uint8_t b0 = uint8_t(perm);
  const uint8_t b1 = uint8_t(perm >> 8);
  const uint8_t b2 = uint8_t(perm >> 16);
  const uint8_t b3 = uint8_t(perm >> 24);

  const uint64_t base = uint64_t(base_phys & 0x1FFFFFFFu);
  const uint64_t tiles_per_row = ((pitch + 31u) & ~31u) >> 5;
  const uint32_t eff_w = dst_x < pitch ? std::min(width, pitch - dst_x) : 0;
  if (!eff_w || !height) return;

  auto write_all = [&](auto&& transform) {
    const uint32_t tx_end = dst_x + eff_w - 1;
    for (uint32_t j = 0; j < height; ++j) {
      const uint32_t ty = dst_y + j;
      if (dst_height && ty >= dst_height) break;
      const uint64_t row_base = base + ((uint64_t(ty >> 5) * tiles_per_row) << 12);
      const uint16_t* const local = tile_table + size_t(ty & 31u) * 32;
      const uint8_t* s = linear_src + size_t(j) * src_stride_bytes;
      if (row_base + (uint64_t(tx_end >> 5) << 12) + 4096ull <= uint64_t(guest_phys_limit)) {
        for (uint32_t i = 0; i < eff_w; ++i, s += 4) {
          const uint32_t tx = dst_x + i;
          const uint64_t addr = row_base + (uint64_t(tx >> 5) << 12) + local[tx & 31u];
          const uint32_t out = transform(s);
          std::memcpy(guest_phys + addr, &out, 4);
        }
      } else {
        for (uint32_t i = 0; i < eff_w; ++i, s += 4) {
          const uint32_t tx = dst_x + i;
          const uint64_t addr = row_base + (uint64_t(tx >> 5) << 12) + local[tx & 31u];
          if (addr + 4ull > uint64_t(guest_phys_limit)) continue;
          const uint32_t out = transform(s);
          std::memcpy(guest_phys + addr, &out, 4);
        }
      }
    }
  };

  if (perm == 0x03020100u) {
    write_all([](const uint8_t* s) {
      uint32_t w;
      std::memcpy(&w, s, 4);
      return w;
    });
  } else if (perm == 0x00010203u) {
    write_all([](const uint8_t* s) {
      uint32_t w;
      std::memcpy(&w, s, 4);
      return std::byteswap(w);
    });
  } else if (perm == 0x02010003u) {
    write_all([](const uint8_t* s) {
      uint32_t w;
      std::memcpy(&w, s, 4);
      return (w << 8) | (w >> 24);
    });
  } else if (perm == 0x03000102u) {
    write_all([](const uint8_t* s) {
      uint32_t w;
      std::memcpy(&w, s, 4);
      return (w & 0xFF00FF00u) | ((w & 0x00FF0000u) >> 16) | ((w & 0x000000FFu) << 16);
    });
  } else {
    write_all([b0, b1, b2, b3](const uint8_t* s) {
      return uint32_t(s[b0]) | (uint32_t(s[b1]) << 8) | (uint32_t(s[b2]) << 16) |
             (uint32_t(s[b3]) << 24);
    });
  }
}

// Writes linear 32-bit RGB10A2 pixels (Deko3d DkImageFormat_RGB10A2_Unorm) into Xenon 32x32 tiled
// guest physical memory, applying optional 10-bit R/B swap and Endian128 byte swap.
inline void WriteTiledRGB10A2ToGuest(const uint8_t* linear_src, uint32_t src_stride_bytes,
                                     uint8_t* guest_phys, uint32_t guest_phys_limit,
                                     uint32_t base_phys, uint32_t dst_x, uint32_t dst_y,
                                     uint32_t width, uint32_t height, uint32_t pitch,
                                     uint32_t dst_height, uint32_t rb_copy_dest_info,
                                     const uint16_t* tile_table) {
  const bool swap_rb = ((rb_copy_dest_info >> 24) & 0x1u) != 0;
  const uint32_t endian_raw = rb_copy_dest_info & 0x7u;
  const uint32_t endian = endian_raw <= 3u ? endian_raw : 2u;

  const uint64_t base = uint64_t(base_phys & 0x1FFFFFFFu);
  const uint64_t tiles_per_row = ((pitch + 31u) & ~31u) >> 5;
  const uint32_t eff_w = dst_x < pitch ? std::min(width, pitch - dst_x) : 0;
  if (!eff_w || !height) return;

  for (uint32_t j = 0; j < height; ++j) {
    const uint32_t ty = dst_y + j;
    if (dst_height && ty >= dst_height) break;
    const uint64_t row_base = base + ((uint64_t(ty >> 5) * tiles_per_row) << 12);
    const uint16_t* const local = tile_table + size_t(ty & 31u) * 32;
    const uint8_t* s = linear_src + size_t(j) * src_stride_bytes;
    for (uint32_t i = 0; i < eff_w; ++i, s += 4) {
      const uint32_t tx = dst_x + i;
      const uint64_t addr = row_base + (uint64_t(tx >> 5) << 12) + local[tx & 31u];
      if (addr + 4ull > uint64_t(guest_phys_limit)) continue;
      uint32_t w;
      std::memcpy(&w, s, 4);
      if (swap_rb) {
        w = (w & 0xC00FFC00u) | ((w & 0x000003FFu) << 20) | ((w & 0x3FF00000u) >> 20);
      }
      w = SwapWordEndian(w, endian);
      std::memcpy(guest_phys + addr, &w, 4);
    }
  }
}

// Writes linear Deko3d Z24S8 depth (bits 0..23 = 24-bit unorm depth, bits 24..31 = stencil) into
// Xenon 32x32 tiled guest physical memory as k_24_8 or k_24_8_FLOAT (D24FS8), supporting dynamic
// resolution scaling via nearest sample (src_w x src_h -> dst_w x dst_h).
inline void WriteTiledDepth24S8ToGuest(const uint8_t* linear_src, uint32_t src_w, uint32_t src_h,
                                       uint32_t src_stride_bytes, uint8_t* guest_phys,
                                       uint32_t guest_phys_limit, uint32_t base_phys,
                                       uint32_t dst_x, uint32_t dst_y, uint32_t dst_w,
                                       uint32_t dst_h, uint32_t pitch, uint32_t dst_height,
                                       uint32_t rb_copy_dest_info, bool float_depth,
                                       const uint16_t* tile_table) {
  if (!src_w || !src_h || !dst_w || !dst_h) return;
  const uint32_t endian_raw = rb_copy_dest_info & 0x7u;
  const uint32_t endian = endian_raw <= 3u ? endian_raw : 2u;
  const uint64_t base = uint64_t(base_phys & 0x1FFFFFFFu);
  const uint64_t tiles_per_row = ((pitch + 31u) & ~31u) >> 5;
  const uint32_t eff_w = dst_x < pitch ? std::min(dst_w, pitch - dst_x) : 0;
  if (!eff_w) return;

  constexpr float kInv24 = 1.0f / 16777215.0f;
  for (uint32_t j = 0; j < dst_h; ++j) {
    const uint32_t ty = dst_y + j;
    if (dst_height && ty >= dst_height) break;
    const uint32_t sy = (src_h == dst_h) ? j : std::min(src_h - 1, uint32_t((uint64_t(j) * src_h) / dst_h));
    const uint8_t* const src_row = linear_src + size_t(sy) * src_stride_bytes;
    const uint64_t row_base = base + ((uint64_t(ty >> 5) * tiles_per_row) << 12);
    const uint16_t* const local = tile_table + size_t(ty & 31u) * 32;
    for (uint32_t i = 0; i < eff_w; ++i) {
      const uint32_t tx = dst_x + i;
      const uint64_t addr = row_base + (uint64_t(tx >> 5) << 12) + local[tx & 31u];
      if (addr + 4ull > uint64_t(guest_phys_limit)) continue;
      const uint32_t sx = (src_w == dst_w) ? i : std::min(src_w - 1, uint32_t((uint64_t(i) * src_w) / dst_w));
      uint32_t raw;
      std::memcpy(&raw, src_row + size_t(sx) * 4, 4);
      const uint32_t d24 = raw & 0xFFFFFFu;
      const uint32_t s8 = (raw >> 24) & 0xFFu;
      const uint32_t guest_d24 = float_depth ? FloatToD24F(float(d24) * kInv24) : d24;
      const uint32_t word = SwapWordEndian((guest_d24 << 8) | s8, endian);
      std::memcpy(guest_phys + addr, &word, 4);
    }
  }
}

}  // namespace fh1::readback
