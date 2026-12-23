// Workload B: Heavy-race 4,801-draw 3-tile + DL-2.1 3-level PM4 ring generator anchored to fh1nx_002.log.
// Seeds real FH1 shader microcode, render target state, textures, vertices, and indices from a real .fh1frame capture.
#pragma once

#include <cstdint>
#include <vector>

namespace fh1::replay {
struct Volcado;
}

namespace fh1::bench {

struct SyntheticRaceStats {
  uint32_t total_draws_emitted = 0;
  uint32_t tile0_draws = 0;
  uint32_t untiled_draws = 0;
  uint32_t later_tile_draws = 0;
  uint32_t dl_calls_per_frame = 0;
  uint32_t distinct_static_lists = 0;
  uint32_t multicall_static_lists = 0;
  uint32_t volatile_lists = 0;
  uint32_t depth1_direct_draws = 0;
  uint32_t copy_resolve_ops = 0;
  uint32_t clear_ops = 0;
  uint32_t scratch_writebacks = 0;
  uint32_t interrupts = 0;
  uint32_t mem_writes = 0;
  uint32_t primary_start_word = 0;
  uint32_t primary_end_word = 0;
  uint32_t primary_ring_addr = 0;
  uint32_t primary_ring_bytes = 0;
};

class SyntheticRaceArena {
 public:
  // Build the 3-level PM4 ring in `guest_mem` (512 MB), harvesting real shader microcode & draw state from `seed`.
  bool Build(uint8_t* guest_mem, uint32_t guest_mem_bytes, const fh1::replay::Volcado& seed);

  // Mutate the ~20 volatile display lists + float constant buffer for frame `frame_idx`.
  void PrepareFrame(uint8_t* guest_mem, uint32_t frame_idx);

  const SyntheticRaceStats& stats() const { return stats_; }
  const std::vector<uint32_t>& initial_regs() const { return initial_regs_; }

 private:
  struct VolatilePatch {
    uint32_t guest_addr = 0;
    uint32_t base_val = 0;
  };
  std::vector<VolatilePatch> volatile_patches_;
  std::vector<uint32_t> alu_const_addrs_;
  std::vector<uint32_t> initial_regs_;
  SyntheticRaceStats stats_;
};

}  // namespace fh1::bench
