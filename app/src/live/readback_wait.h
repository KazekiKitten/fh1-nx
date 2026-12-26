// FH1-nx: Lock-free on-demand GPU readback range registry for Deko3d (Phase 2).
//
// During normal driving (zero active owners), MatchesColor() and MatchesDepth() execute a single
// relaxed atomic load of 0 and return false immediately (zero FPS / frame-pacing overhead).
// When Photo Mode (SAVE, FOCUS, Big Shot, Online Photo), Storefront Car/Livery Thumbnails, or
// Livery Bake runs, the corresponding owner registers its physical address range here and Deko3d
// synchronously resolves at native 1.0x scale and copies back into tiled guest physical memory.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace forza::readback_wait {

enum class Owner : size_t {
  kBigShot = 0,
  kOnlinePhoto,
  kPhotoSave,
  kPhotoFocus,
  kThumbnail,
  kLiveryBake,
  kReplayMovie,
  kCount,
};

// Packed physical range: (start_phys << 32) | length_bytes; 0 means inactive.
constexpr uint64_t Pack(uint32_t address, uint32_t length) {
  return length ? (uint64_t(address & 0x1FFFFFFFu) << 32) | uint64_t(length) : 0;
}

constexpr uint64_t kAllPhysical = Pack(0, 0x20000000u);  // full 512 MB physical space

inline bool RangeOverlaps(uint64_t packed, uint32_t phys_base, uint32_t approx_bytes) {
  const uint32_t len = uint32_t(packed);
  if (!len) return false;
  const uint64_t r_start = packed >> 32;
  const uint64_t r_end = r_start + uint64_t(len);
  const uint64_t q_start = uint64_t(phys_base & 0x1FFFFFFFu);
  const uint64_t q_end = q_start + uint64_t(approx_bytes ? approx_bytes : 4u);
  return q_start < r_end && r_start < q_end;
}

class Ranges {
 public:
  uint64_t Set(Owner owner, uint64_t range) {
    ranges_[size_t(owner)] = range;
    return Cover();
  }

  uint64_t Cover() const {
    uint64_t start = UINT64_MAX;
    uint64_t end = 0;
    for (const uint64_t r : ranges_) {
      if (!uint32_t(r)) continue;
      start = std::min(start, r >> 32);
      end = std::max(end, (r >> 32) + uint64_t(uint32_t(r)));
    }
    if (!end) return 0;
    return Pack(uint32_t(start), uint32_t(std::min<uint64_t>(end - start, UINT32_MAX)));
  }

  uint64_t CoverColor() const {
    uint64_t start = UINT64_MAX;
    uint64_t end = 0;
    for (size_t i = 0; i < size_t(Owner::kCount); ++i) {
      if (i == size_t(Owner::kPhotoFocus) || i == size_t(Owner::kLiveryBake)) continue;
      const uint64_t r = ranges_[i];
      if (!uint32_t(r)) continue;
      start = std::min(start, r >> 32);
      end = std::max(end, (r >> 32) + uint64_t(uint32_t(r)));
    }
    if (!end) return 0;
    return Pack(uint32_t(start), uint32_t(std::min<uint64_t>(end - start, UINT32_MAX)));
  }

  uint64_t LiveryRange() const { return ranges_[size_t(Owner::kLiveryBake)]; }

  uint64_t DepthRange() const { return ranges_[size_t(Owner::kPhotoFocus)]; }

 private:
  std::array<uint64_t, size_t(Owner::kCount)> ranges_{};
};

// Atomics updated by Request() and polled lock-free on the Deko3d GPU command thread.
extern std::atomic<uint64_t> g_active_color_range;
extern std::atomic<uint64_t> g_active_livery_range;
extern std::atomic<uint64_t> g_active_depth_range;

inline bool HasColorRequest() {
  return g_active_color_range.load(std::memory_order_relaxed) != 0;
}

inline bool HasLiveryRequest() {
  return g_active_livery_range.load(std::memory_order_relaxed) != 0;
}

inline bool HasDepthRequest() {
  return g_active_depth_range.load(std::memory_order_relaxed) != 0;
}

inline bool MatchesColor(uint32_t phys_base, uint32_t approx_bytes) {
  const uint64_t r = g_active_color_range.load(std::memory_order_relaxed);
  if (!r) return false;
  return RangeOverlaps(r, phys_base, approx_bytes);
}

inline bool MatchesLivery(uint32_t phys_base, uint32_t approx_bytes) {
  const uint64_t r = g_active_livery_range.load(std::memory_order_relaxed);
  if (!r) return false;
  return RangeOverlaps(r, phys_base, approx_bytes);
}

inline bool MatchesDepth(uint32_t phys_base, uint32_t approx_bytes) {
  const uint64_t r = g_active_depth_range.load(std::memory_order_relaxed);
  if (!r) return false;
  return RangeOverlaps(r, phys_base, approx_bytes);
}

// Registers (or clears when range == 0) an owner's physical readback range. Thread-safe.
bool Request(Owner owner, uint64_t range);

// Clears all owners (used on shutdown or tests).
void ClearAll();

}  // namespace forza::readback_wait
