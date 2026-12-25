// FH1-nx: Deko3d on-demand readback wait range implementation.
#include "readback_wait.h"

#include <mutex>

namespace forza::readback_wait {

std::atomic<uint64_t> g_active_color_range{0};
std::atomic<uint64_t> g_active_livery_range{0};
std::atomic<uint64_t> g_active_depth_range{0};

namespace {
std::mutex g_mutex;
Ranges g_ranges;
}  // namespace

bool Request(Owner owner, uint64_t range) {
  std::lock_guard lock(g_mutex);
  g_ranges.Set(owner, range);
  g_active_color_range.store(g_ranges.CoverColor(), std::memory_order_release);
  g_active_livery_range.store(g_ranges.LiveryRange(), std::memory_order_release);
  g_active_depth_range.store(g_ranges.DepthRange(), std::memory_order_release);
  return true;
}

void ClearAll() {
  std::lock_guard lock(g_mutex);
  for (size_t i = 0; i < size_t(Owner::kCount); ++i) {
    g_ranges.Set(static_cast<Owner>(i), 0);
  }
  g_active_color_range.store(0, std::memory_order_release);
  g_active_livery_range.store(0, std::memory_order_release);
  g_active_depth_range.store(0, std::memory_order_release);
}

}  // namespace forza::readback_wait
