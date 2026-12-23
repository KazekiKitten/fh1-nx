// Workload B: Heavy-race 4,801-draw 3-tile + DL-2.1 3-level PM4 ring generator anchored to fh1nx_002.log.
#include "synthetic_race.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "volcado.h"

namespace fh1::bench {

namespace {

// Register indices (Xenos).
constexpr uint32_t kRegRbSurfaceInfo = 0x2000;
constexpr uint32_t kRegRbColorInfo = 0x2001;
constexpr uint32_t kRegRbDepthInfo = 0x2002;
constexpr uint32_t kRegPaScWindowOffset = 0x2080;
constexpr uint32_t kRegPaScWindowScissorTl = 0x2081;
constexpr uint32_t kRegPaScWindowScissorBr = 0x2082;
constexpr uint32_t kRegPaSuScModeCntl = 0x2205;
constexpr uint32_t kRegRbModeControl = 0x2208;
constexpr uint32_t kRegRbBlendControl0 = 0x2201;
constexpr uint32_t kRegRbDepthControl = 0x2200;
constexpr uint32_t kRegRbColorMask = 0x2004;
constexpr uint32_t kRegRbCopyControl = 0x2318;
constexpr uint32_t kRegRbCopyDestBase = 0x2319;
constexpr uint32_t kRegRbCopyDestPitch = 0x231A;
constexpr uint32_t kRegRbCopyDestInfo = 0x231B;
constexpr uint32_t kRegRbDepthClear = 0x231D;
constexpr uint32_t kRegRbColorClear = 0x231E;
constexpr uint32_t kRegRbColorClearLo = 0x231F;
constexpr uint32_t kRegScratchReg0 = 0x0578;
constexpr uint32_t kRegScratchUmsk = 0x0576;
constexpr uint32_t kRegScratchAddr = 0x0577;
constexpr uint32_t kRegFetch = 0x4800;

// PM4 type-3 opcodes.
constexpr uint32_t kPm4Nop = 0x10;
constexpr uint32_t kPm4DrawIndx = 0x22;
constexpr uint32_t kPm4ImLoad = 0x27;
constexpr uint32_t kPm4ImLoadImmediate = 0x2B;
constexpr uint32_t kPm4SetConstant = 0x2D;
constexpr uint32_t kPm4LoadAluConstant = 0x2F;
constexpr uint32_t kPm4DrawIndx2 = 0x36;
constexpr uint32_t kPm4MemWrite = 0x3D;
constexpr uint32_t kPm4IndirectBuffer = 0x3F;
constexpr uint32_t kPm4Interrupt = 0x54;
constexpr uint32_t kPm4SetBinMask = 0x50;
constexpr uint32_t kPm4SetBinSelect = 0x51;
constexpr uint32_t kPm4SetBinMaskLo = 0x60;
constexpr uint32_t kPm4SetBinMaskHi = 0x61;
constexpr uint32_t kPm4SetBinSelectLo = 0x62;
constexpr uint32_t kPm4SetBinSelectHi = 0x63;
constexpr uint32_t kPm4XeSwap = 0x64;

inline uint32_t MakeType0(uint32_t base, uint32_t count, bool one_reg = false) {
  return (0u << 30) | ((count - 1u) << 16) | (one_reg ? (1u << 15) : 0u) | (base & 0x7FFFu);
}

inline uint32_t MakeType3(uint32_t opcode, uint32_t payload_count, bool predicated = false) {
  return (3u << 30) | ((payload_count - 1u) << 16) | ((opcode & 0x7Fu) << 8) | (predicated ? 1u : 0u);
}

inline void WriteBe32(uint8_t* mem, uint32_t guest_addr, uint32_t host_val) {
  uint32_t be = __builtin_bswap32(host_val);
  std::memcpy(mem + (guest_addr & 0x1FFFFFFFu), &be, 4);
}

// Harvested real draw snapshot from anillo1_frame_1558.fh1frame.
struct RealDrawSample {
  uint32_t vs_idx = 0;
  uint32_t ps_idx = 0;
  uint32_t draw_opcode = kPm4DrawIndx;
  std::vector<uint32_t> draw_payload;  // host order
  uint32_t mode_control = 0;
  uint32_t depth_control = 0;
  uint32_t blend_control = 0;
  uint32_t color_mask = 0xFFFFFFFFu;
  uint32_t vtx_fetch[6] = {};
  uint32_t tex_fetch[6] = {};
  bool has_tex_fetch = false;
  uint32_t const_vec[4] = {0x3F800000u, 0, 0, 0x3F800000u};
};

struct RealCopySample {
  uint32_t surface_info = 0;
  uint32_t color_info = 0;
  uint32_t depth_info = 0;
  uint32_t window_offset = 0;
  uint32_t scissor_tl = 0;
  uint32_t scissor_br = 0;
  uint32_t copy_control = 0;
  uint32_t dest_base = 0;
  uint32_t dest_pitch = 0;
  uint32_t dest_info = 0;
  uint32_t color_clear = 0;
  uint32_t color_clear_lo = 0;
  uint32_t depth_clear = 0;
  uint32_t fetch0 = 0;
  uint32_t fetch1 = 0;
  uint32_t draw_opcode = kPm4DrawIndx2;
  std::vector<uint32_t> draw_payload;
};

struct ShaderBlob {
  uint32_t type = 0;       // 0=VS, 1=PS
  uint32_t guest_addr = 0; // big-endian ucode in guest arena
  uint32_t dwords = 0;
  std::vector<uint32_t> host_words;
};

class ArenaAlloc {
 public:
  ArenaAlloc(uint8_t* mem, uint32_t start, uint32_t limit) : mem_(mem), cur_(start), limit_(limit) {}
  uint32_t EmitWords(const std::vector<uint32_t>& host_words, uint32_t align = 16) {
    cur_ = (cur_ + align - 1u) & ~(align - 1u);
    const uint32_t bytes = uint32_t(host_words.size()) * 4u;
    if (cur_ + bytes > limit_) return 0;
    const uint32_t addr = cur_;
    for (size_t i = 0; i < host_words.size(); ++i) {
      WriteBe32(mem_, addr + uint32_t(i) * 4u, host_words[i]);
    }
    cur_ += bytes;
    return addr;
  }
  uint32_t Reserve(uint32_t bytes, uint32_t align = 256) {
    cur_ = (cur_ + align - 1u) & ~(align - 1u);
    if (cur_ + bytes > limit_) return 0;
    const uint32_t addr = cur_;
    cur_ += bytes;
    return addr;
  }
 private:
  uint8_t* mem_;
  uint32_t cur_;
  uint32_t limit_;
};

void EmitSetFloatConst(std::vector<uint32_t>& out, uint32_t reg_offset, const uint32_t v[4]) {
  // PM4_SET_CONSTANT type=0 (ALU float constants, base 0x4000)
  out.push_back(MakeType3(kPm4SetConstant, 5));
  out.push_back((0u << 16) | (reg_offset & 0x7FFu));
  out.push_back(v[0]);
  out.push_back(v[1]);
  out.push_back(v[2]);
  out.push_back(v[3]);
}

void EmitLoadShaderGuest(std::vector<uint32_t>& out, const ShaderBlob& s) {
  out.push_back(MakeType3(kPm4ImLoad, 2));
  out.push_back((s.guest_addr & 0x1FFFFFFCu) | (s.type & 0x3u));
  out.push_back(s.dwords & 0xFFFFu);
}

[[maybe_unused]] void EmitLoadShaderInline(std::vector<uint32_t>& out, const ShaderBlob& s) {
  const uint32_t n = std::min<uint32_t>(uint32_t(s.host_words.size()), 64u);
  out.push_back(MakeType3(kPm4ImLoadImmediate, 2 + n));
  out.push_back(s.type & 0x3u);
  out.push_back(n & 0xFFFFu);
  for (uint32_t i = 0; i < n; ++i) out.push_back(s.host_words[i]);
}

void EmitRealDraw(std::vector<uint32_t>& out, const RealDrawSample& d, bool predicated = false) {
  if (d.draw_payload.empty()) return;
  out.push_back(MakeType3(d.draw_opcode, uint32_t(d.draw_payload.size()), predicated));
  for (uint32_t w : d.draw_payload) out.push_back(w);
}

}  // namespace

bool SyntheticRaceArena::Build(uint8_t* guest_mem, uint32_t guest_mem_bytes, const fh1::replay::Volcado& seed) {
  if (!guest_mem || guest_mem_bytes < (512u << 20)) return false;
  stats_ = {};
  volatile_patches_.clear();
  alu_const_addrs_.clear();

  // 1. Copy the real capture's memory blocks into guest RAM so vertices/indices/textures are 100% genuine.
  std::memset(guest_mem, 0, guest_mem_bytes);
  for (const auto& b : seed.bloques) {
    const uint32_t off = b.direccion & 0x1FFFFFFFu;
    if (uint64_t(off) + b.bytes <= guest_mem_bytes) {
      std::memcpy(guest_mem + off, seed.datos.data() + b.desplazamiento, b.bytes);
    }
  }

  initial_regs_ = seed.registros;
  if (initial_regs_.size() < 0x5003) initial_regs_.resize(0x5003, 0);

  // Place our synthetic PM4 ring, shaders, and display lists in an unused high physical window (0x1B000000..0x1F800000).
  // Double-check against seed blocks — find a free 48 MB window if possible, else 0x1B000000.
  constexpr uint32_t kArenaStart = 0x16000000u;
  constexpr uint32_t kArenaLimit = 0x1B000000u;
  // Wait: verify no seed block overlaps [0x16000000, 0x1B000000). Pick highest safe gap.
  uint32_t max_seed_end = 0;
  for (const auto& b : seed.bloques) {
    const uint32_t off = b.direccion & 0x1FFFFFFFu;
    const uint32_t end = off + b.bytes;
    if (off >= kArenaStart && off < kArenaLimit) {
      max_seed_end = std::max(max_seed_end, end);
    }
  }
  uint32_t arena_base = kArenaStart;
  uint32_t arena_end = kArenaLimit;
  if (max_seed_end != 0) {
    // Use 0x18000000..0x1C000000 or check where blocks actually lie.
    arena_base = 0x01000000u;
    arena_end = 0x04000000u;
    bool overlap = true;
    for (uint32_t cand = 0x01000000u; cand + 0x02000000u <= guest_mem_bytes && overlap; cand += 0x01000000u) {
      overlap = false;
      for (const auto& b : seed.bloques) {
        const uint32_t off = b.direccion & 0x1FFFFFFFu;
        const uint32_t end = off + b.bytes;
        if (end > cand && off < cand + 0x02000000u) {
          overlap = true;
          break;
        }
      }
      if (!overlap) {
        arena_base = cand;
        arena_end = cand + 0x02000000u;
      }
    }
  }
  ArenaAlloc alloc(guest_mem, arena_base, arena_end);

  // 2. Harvest real VS/PS shaders, draw packets, and copy/resolve packets from seed.
  std::vector<ShaderBlob> vs_blobs, ps_blobs;
  std::vector<uint32_t> regs = initial_regs_;
  std::vector<RealDrawSample> draw_samples;
  std::vector<RealCopySample> copy_samples;

  auto register_shader = [&](uint32_t type, const uint32_t* words, uint32_t dwords) -> uint32_t {
    if (!words || dwords == 0 || dwords > 4096) return 0;
    const bool is_vs = (type & 3u) == 0;
    auto& vec = is_vs ? vs_blobs : ps_blobs;
    // Dedupe by first 4 words + length.
    for (uint32_t i = 0; i < vec.size(); ++i) {
      if (vec[i].dwords == dwords && vec[i].host_words[0] == words[0] &&
          vec[i].host_words[dwords - 1] == words[dwords - 1]) {
        return i;
      }
    }
    if (vec.size() >= 64) return 0;
    ShaderBlob blob;
    blob.type = is_vs ? 0u : 1u;
    blob.dwords = dwords;
    blob.host_words.assign(words, words + dwords);
    blob.guest_addr = alloc.EmitWords(blob.host_words, 256);
    if (!blob.guest_addr) return 0;
    vec.push_back(std::move(blob));
    return uint32_t(vec.size() - 1);
  };

  // Harvest the FULL register snapshot from a valid mid-scene real draw so targets/viewports/scissors/fetches match FH1.
  bool captured_base_regs = false;
  std::vector<uint32_t> scene_base_regs;
  uint32_t cur_vs = 0, cur_ps = 0;
  for (const auto& s : seed.shaders) {
    uint32_t idx = register_shader(s.tipo, s.microcodigo.data(), uint32_t(s.microcodigo.size()));
    if ((s.tipo & 3u) == 0) cur_vs = idx; else cur_ps = idx;
  }

  const auto& pkts = seed.paquetes;
  for (size_t i = 0; i < pkts.size();) {
    const uint32_t h = pkts[i];
    const uint32_t type = h >> 30;
    if (type == 0) {
      const uint32_t cnt = ((h >> 16) & 0x3FFFu) + 1u;
      const uint32_t base = h & 0x7FFFu;
      const bool one = (h >> 15) & 1u;
      for (uint32_t k = 0; k < cnt && i + 1 + k < pkts.size(); ++k) {
        const uint32_t r = one ? base : base + k;
        if (r < regs.size()) regs[r] = pkts[i + 1 + k];
      }
      i += 1 + cnt;
    } else if (type == 1) {
      if (i + 2 < pkts.size()) {
        uint32_t r0 = h & 0x7FFu, r1 = (h >> 11) & 0x7FFu;
        if (r0 < regs.size()) regs[r0] = pkts[i + 1];
        if (r1 < regs.size()) regs[r1] = pkts[i + 2];
      }
      i += 3;
    } else if (type == 2) {
      i += 1;
    } else {
      const uint32_t cnt = ((h >> 16) & 0x3FFFu) + 1u;
      if (i + 1 + cnt > pkts.size()) break;
      const uint32_t op = (h >> 8) & 0x7Fu;
      const uint32_t* p = pkts.data() + i + 1;
      if (op == kPm4ImLoad && cnt >= 2) {
        const uint32_t addr = p[0] & 0x1FFFFFFCu;
        const uint32_t sz = p[1] & 0xFFFFu;
        if (uint64_t(addr) + sz * 4ull <= guest_mem_bytes && sz > 0 && sz <= 2048) {
          std::vector<uint32_t> ucode(sz);
          for (uint32_t k = 0; k < sz; ++k) {
            uint32_t be = 0;
            std::memcpy(&be, guest_mem + addr + k * 4u, 4);
            ucode[k] = __builtin_bswap32(be);
          }
          uint32_t idx = register_shader(p[0] & 3u, ucode.data(), sz);
          if ((p[0] & 3u) == 0) cur_vs = idx; else cur_ps = idx;
        }
      } else if (op == kPm4ImLoadImmediate && cnt >= 2) {
        const uint32_t sz = std::min<uint32_t>(p[1] & 0xFFFFu, cnt - 2);
        uint32_t idx = register_shader(p[0] & 3u, p + 2, sz);
        if ((p[0] & 3u) == 0) cur_vs = idx; else cur_ps = idx;
      } else if (op == kPm4SetConstant && cnt >= 2) {
        const uint32_t t = (p[0] >> 16) & 0xFFu;
        const uint32_t base = t == 0 ? 0x4000u : t == 1 ? 0x4800u : t == 2 ? 0x4900u : t == 4 ? 0x2000u : 0xFFFFu;
        if (base != 0xFFFFu) {
          for (uint32_t k = 1; k < cnt; ++k) {
            const uint32_t r = base + (p[0] & 0x7FFu) + k - 1;
            if (r < regs.size()) regs[r] = p[k];
          }
        }
      } else if ((op == kPm4DrawIndx || op == kPm4DrawIndx2) && cnt >= 1) {
        if ((regs[kRegRbModeControl] & 7u) == 6u) {
          if (copy_samples.size() < 16) {
            RealCopySample cs;
            cs.surface_info = regs[kRegRbSurfaceInfo];
            cs.color_info = regs[kRegRbColorInfo];
            cs.depth_info = regs[kRegRbDepthInfo];
            cs.window_offset = regs[kRegPaScWindowOffset];
            cs.scissor_tl = regs[kRegPaScWindowScissorTl];
            cs.scissor_br = regs[kRegPaScWindowScissorBr];
            cs.copy_control = regs[kRegRbCopyControl];
            cs.dest_base = regs[kRegRbCopyDestBase];
            cs.dest_pitch = regs[kRegRbCopyDestPitch];
            cs.dest_info = regs[kRegRbCopyDestInfo];
            cs.color_clear = regs[kRegRbColorClear];
            cs.color_clear_lo = regs[kRegRbColorClearLo];
            cs.depth_clear = regs[kRegRbDepthClear];
            cs.fetch0 = regs[kRegFetch];
            cs.fetch1 = regs[kRegFetch + 1];
            cs.draw_opcode = op;
            cs.draw_payload.assign(p, p + cnt);
            copy_samples.push_back(std::move(cs));
          }
        } else if (draw_samples.size() < 256 && !vs_blobs.empty() && !ps_blobs.empty()) {
          const uint32_t skip = (op == kPm4DrawIndx) ? 1u : 0u;
          if (cnt > skip) {
            const uint32_t init = p[skip];
            const uint32_t prim = init & 0x3Fu;
            const uint32_t src = (init >> 6) & 0x3u;
            const uint32_t count = init >> 16;
            // Capture real indexed triangle draws with active color+depth render targets.
            if (prim == 4u && src == 0u && count >= 3u && (regs[kRegRbModeControl] & 7u) == 4u) {
              if (!captured_base_regs) {
                captured_base_regs = true;
                scene_base_regs = regs;
              }
              RealDrawSample ds;
              ds.vs_idx = cur_vs;
              ds.ps_idx = cur_ps;
              ds.draw_opcode = op;
              ds.draw_payload.assign(p, p + cnt);
              ds.mode_control = regs[kRegRbModeControl];
              ds.depth_control = regs[kRegRbDepthControl];
              ds.blend_control = regs[kRegRbBlendControl0];
              ds.color_mask = regs[kRegRbColorMask];
              std::memcpy(ds.vtx_fetch, &regs[kRegFetch], sizeof(ds.vtx_fetch));
              // Real texture fetches live at 0x4800 (tex 0..15, 6 dwords each). Capture slot 0.
              std::memcpy(ds.tex_fetch, &regs[kRegFetch], sizeof(ds.tex_fetch));
              ds.has_tex_fetch = true;
              std::memcpy(ds.const_vec, &regs[0x4000], sizeof(ds.const_vec));
              draw_samples.push_back(std::move(ds));
            }
          }
        }
      }
      i += 1 + cnt;
    }
  }

  if (draw_samples.empty() || vs_blobs.empty() || ps_blobs.empty()) {
    return false;
  }
  if (captured_base_regs) {
    initial_regs_ = scene_base_regs;
  }

  // Reserve a scratch writeback target & MEM_WRITE target.
  const uint32_t scratch_wb_addr = alloc.Reserve(256, 256);
  const uint32_t mem_write_addr = alloc.Reserve(256, 256);
  // Reserve a few ALU constant source buffers for LOAD_ALU_CONSTANT.
  for (uint32_t i = 0; i < 8; ++i) {
    std::vector<uint32_t> cvals(16);
    for (uint32_t k = 0; k < 16; ++k) {
      float f = float((i + 1) * 16 + k) * 0.01f;
      std::memcpy(&cvals[k], &f, 4);
    }
    alu_const_addrs_.push_back(alloc.EmitWords(cvals, 64));
  }

  // 3. Build ~1,020 distinct static nested DL-2.1 display lists (Level 2 IBs),
  //    including ~300 multi-call static lists invoked >=2x/frame and ~20 volatile lists.
  struct DisplayList {
    uint32_t addr = 0;
    uint32_t words = 0;
    uint32_t draws = 0;
  };
  constexpr uint32_t kNumUniqueStatic = 700;
  constexpr uint32_t kNumMultiCall = 300;
  constexpr uint32_t kNumVolatile = 20;

  std::vector<DisplayList> unique_lists;
  std::vector<DisplayList> multicall_lists;
  std::vector<DisplayList> volatile_lists;

  auto build_one_dl = [&](uint32_t idx, uint32_t num_draws, bool with_im_load, bool with_inline_shader,
                          bool with_load_alu, bool with_pred_draw, bool is_volatile) -> DisplayList {
    std::vector<uint32_t> w;
    w.reserve(64);
    const RealDrawSample& s0 = draw_samples[idx % draw_samples.size()];

    // State registers matching real FH1 draw lists.
    w.push_back(MakeType0(kRegRbDepthControl, 2));
    w.push_back(s0.depth_control);
    w.push_back(s0.blend_control);
    w.push_back(MakeType0(kRegRbColorMask, 1));
    w.push_back(s0.color_mask);

    if (with_im_load) {
      EmitLoadShaderGuest(w, vs_blobs[s0.vs_idx % vs_blobs.size()]);
      EmitLoadShaderGuest(w, ps_blobs[s0.ps_idx % ps_blobs.size()]);
    } else if (with_inline_shader) {
      EmitLoadShaderInline(w, vs_blobs[s0.vs_idx % vs_blobs.size()]);
    }

    if (with_load_alu && !alu_const_addrs_.empty()) {
      w.push_back(MakeType3(kPm4LoadAluConstant, 3));
      w.push_back(alu_const_addrs_[idx % alu_const_addrs_.size()] & 0x1FFFFFFFu);
      w.push_back((0u << 16) | ((idx % 16) * 4u));
      w.push_back(16u);
    }

    uint32_t patch_word_idx = UINT32_MAX;
    uint32_t patch_base_val = 0;

    for (uint32_t d = 0; d < num_draws; ++d) {
      const RealDrawSample& ds = draw_samples[(idx * 3 + d) % draw_samples.size()];
      uint32_t cvec[4] = {ds.const_vec[0], ds.const_vec[1], ds.const_vec[2], ds.const_vec[3]};
      // Slight deterministic variation so float constant diff/copy paths actually run!
      float f0 = 0.5f + float((idx + d) & 63) * 0.01f;
      std::memcpy(&cvec[0], &f0, 4);
      if (is_volatile && d == 0) {
        patch_word_idx = uint32_t(w.size()) + 2;  // first float constant word
        patch_base_val = cvec[0];
      }
      EmitSetFloatConst(w, uint32_t((idx + d) & 31) * 4u, cvec);
      if (d == 0) {
        // Real Xenos texture fetch 0 (6 dwords) + vertex fetch variation for realistic tex_reuse/state cost.
        w.push_back(MakeType0(kRegFetch, 6));
        for (int k = 0; k < 6; ++k) w.push_back(ds.tex_fetch[k]);
      }
      // Toggle blend/depth state on ~35% of draws to mirror FH1's real state churn.
      if (((idx + d) % 3) == 0) {
        w.push_back(MakeType0(kRegRbBlendControl0, 1));
        w.push_back(ds.blend_control ^ (((idx + d) & 1) ? 0x00000001u : 0x00000000u));
      }
      // Real Switch FH1 DL-2.1 lists predicate draws (PM4_DRAW_INDX | 1).
      (void)with_pred_draw;
      EmitRealDraw(w, ds, true);
    }

    const uint32_t addr = alloc.EmitWords(w, 64);
    if (is_volatile && patch_word_idx != UINT32_MAX && addr) {
      volatile_patches_.push_back({addr + patch_word_idx * 4u, patch_base_val});
    }
    return {addr, uint32_t(w.size()), num_draws};
  };

  for (uint32_t i = 0; i < kNumUniqueStatic; ++i) {
    const uint32_t nd = (i % 4 == 0) ? 3u : 2u;
    unique_lists.push_back(build_one_dl(i, nd, (i % 5 == 0), (i % 41 == 0), (i % 19 == 0), (i % 23 == 0), false));
  }
  for (uint32_t i = 0; i < kNumMultiCall; ++i) {
    const uint32_t nd = 2u;
    multicall_lists.push_back(build_one_dl(1000 + i, nd, (i % 4 == 0), false, (i % 17 == 0), (i % 29 == 0), false));
  }
  for (uint32_t i = 0; i < kNumVolatile; ++i) {
    volatile_lists.push_back(build_one_dl(2000 + i, 2u, false, false, false, false, true));
  }

  stats_.distinct_static_lists = kNumUniqueStatic + kNumMultiCall;
  stats_.multicall_static_lists = kNumMultiCall;
  stats_.volatile_lists = kNumVolatile;

  // Helper to emit a call to a Level-2 DL-2.1 IB.
  auto emit_ib_call = [](std::vector<uint32_t>& out, const DisplayList& dl) {
    if (!dl.addr || !dl.words) return;
    out.push_back(MakeType3(kPm4IndirectBuffer, 2));
    out.push_back(dl.addr & 0x1FFFFFFCu);
    out.push_back(dl.words);
  };

  // Helper to emit a direct Depth-1 draw with state.
  auto emit_direct_draw = [&](std::vector<uint32_t>& out, uint32_t idx, bool predicated = false) {
    const RealDrawSample& ds = draw_samples[idx % draw_samples.size()];
    if ((idx % 4) == 0) {
      EmitLoadShaderGuest(out, vs_blobs[ds.vs_idx % vs_blobs.size()]);
      EmitLoadShaderGuest(out, ps_blobs[ds.ps_idx % ps_blobs.size()]);
    }
    uint32_t cvec[4] = {ds.const_vec[0], ds.const_vec[1], ds.const_vec[2], ds.const_vec[3]};
    float f = 1.0f + float(idx & 31) * 0.02f;
    std::memcpy(&cvec[1], &f, 4);
    EmitSetFloatConst(out, uint32_t(idx & 15) * 4u, cvec);
    EmitRealDraw(out, ds, predicated);
  };

  auto emit_copy_or_clear = [&](std::vector<uint32_t>& out, uint32_t idx, bool is_clear) {
    if (copy_samples.empty()) return;
    const RealCopySample& cs = copy_samples[idx % copy_samples.size()];
    out.push_back(MakeType0(kRegRbSurfaceInfo, 3));
    out.push_back(cs.surface_info);
    out.push_back(cs.color_info);
    out.push_back(cs.depth_info);
    out.push_back(MakeType0(kRegPaScWindowOffset, 3));
    out.push_back(cs.window_offset);
    out.push_back(cs.scissor_tl);
    out.push_back(cs.scissor_br);
    out.push_back(MakeType0(kRegFetch, 2));
    out.push_back(cs.fetch0);
    out.push_back(cs.fetch1);
    out.push_back(MakeType0(kRegRbModeControl, 1));
    out.push_back(6u);  // copy mode
    out.push_back(MakeType0(kRegRbCopyControl, 4));
    uint32_t cc = cs.copy_control;
    if (is_clear) cc |= (1u << 3) | (1u << 4);  // clear color + depth bits
    out.push_back(cc);
    out.push_back(cs.dest_base);
    out.push_back(cs.dest_pitch);
    out.push_back(cs.dest_info);
    if (is_clear) {
      out.push_back(MakeType0(kRegRbDepthClear, 3));
      out.push_back(cs.depth_clear);
      out.push_back(cs.color_clear);
      out.push_back(cs.color_clear_lo);
    }
    out.push_back(MakeType3(cs.draw_opcode, uint32_t(cs.draw_payload.size())));
    for (uint32_t pw : cs.draw_payload) out.push_back(pw);
    out.push_back(MakeType0(kRegRbModeControl, 1));
    out.push_back(4u);  // restore color+depth draw mode
    if (captured_base_regs) {
      out.push_back(MakeType0(kRegRbSurfaceInfo, 3));
      out.push_back(scene_base_regs[kRegRbSurfaceInfo]);
      out.push_back(scene_base_regs[kRegRbColorInfo]);
      out.push_back(scene_base_regs[kRegRbDepthInfo]);
      out.push_back(MakeType0(kRegPaScWindowOffset, 3));
      out.push_back(scene_base_regs[kRegPaScWindowOffset]);
      out.push_back(scene_base_regs[kRegPaScWindowScissorTl]);
      out.push_back(scene_base_regs[kRegPaScWindowScissorBr]);
    }
  };

  // 4. Build Level-1 Indirect Buffers: Untiled + Tile 0 + Tile 1 + Tile 2.
  auto make_level1 = [&](const char* /*tag*/, int tile_idx) -> DisplayList {
    std::vector<uint32_t> w;
    w.reserve(65536);

    // Initialize render mode, bin select, bin mask, and window offset.
    w.push_back(MakeType0(kRegRbModeControl, 1));
    w.push_back(4u);
    if (tile_idx < 0) {
      // Untiled pass (shadows/reflection/envmap): bin_select = 0xFFFFFFFF
      w.push_back(MakeType3(kPm4SetBinMaskLo, 1));
      w.push_back(0xFFFFFFFFu);
      w.push_back(MakeType3(kPm4SetBinMaskHi, 1));
      w.push_back(0xFFFFFFFFu);
      w.push_back(MakeType3(kPm4SetBinSelectLo, 1));
      w.push_back(0xFFFFFFFFu);
      w.push_back(MakeType3(kPm4SetBinSelectHi, 1));
      w.push_back(0xFFFFFFFFu);
      w.push_back(MakeType0(kRegPaScWindowOffset, 1));
      w.push_back(0u);
    } else {
      // Predicated tile pass (Tile 0: y=0, Tile 1: y=240, Tile 2: y=480)
      const uint32_t sel = 3u << (tile_idx * 2);
      w.push_back(MakeType3(kPm4SetBinSelectLo, 1));
      w.push_back(sel);
      w.push_back(MakeType3(kPm4SetBinSelectHi, 1));
      w.push_back(0u);
      w.push_back(MakeType3(kPm4SetBinMaskLo, 1));
      w.push_back(0xFFFFFFFFu);
      w.push_back(MakeType3(kPm4SetBinMaskHi, 1));
      w.push_back(0u);
      w.push_back(MakeType0(kRegPaScWindowOffset, 1));
      w.push_back((uint32_t(tile_idx * 240) << 16));
    }

    // Load initial real VS & PS
    EmitLoadShaderGuest(w, vs_blobs[0]);
    EmitLoadShaderGuest(w, ps_blobs[0]);

    uint32_t draws_in_ib = 0;
    if (tile_idx < 0) {
      // Untiled passes (reflection + shadow + cube + post): ~1,400 draws
      // Call 300 multi-call static lists once here (shadow/reflection pass at skip_mode == 0).
      for (uint32_t i = 0; i < kNumMultiCall; ++i) {
        emit_ib_call(w, multicall_lists[i]);
        stats_.dl_calls_per_frame++;
        draws_in_ib += multicall_lists[i].draws;
        if (i % 15 == 0) {
          emit_copy_or_clear(w, i, (i % 30 == 0));
          if (i % 30 == 0) stats_.clear_ops++; else stats_.copy_resolve_ops++;
        }
      }
      // ~900 direct Depth-1 draws
      for (uint32_t i = 0; i < 900; ++i) {
        emit_direct_draw(w, i, false);
        draws_in_ib++;
        stats_.depth1_direct_draws++;
        if (i % 25 == 0) {
          emit_copy_or_clear(w, i + 50, (i % 50 == 0));
          if (i % 50 == 0) stats_.clear_ops++; else stats_.copy_resolve_ops++;
        }
      }
      // 29 scratch writebacks + 5 interrupts (matching fh1nx_002.log!)
      w.push_back(MakeType0(kRegScratchUmsk, 2));
      w.push_back(0xFFu);
      w.push_back(scratch_wb_addr);
      for (uint32_t i = 0; i < 29; ++i) {
        w.push_back(MakeType0(kRegScratchReg0 + (i & 7), 1));
        w.push_back(0x1000u + i + (i >> 3) * 0x100u);
        stats_.scratch_writebacks++;
      }
      for (uint32_t i = 0; i < 5; ++i) {
        w.push_back(MakeType3(kPm4Interrupt, 1));
        w.push_back(1u);
        stats_.interrupts++;
      }
      // Periodic NOP padding (0 blocking PM4_MEM_WRITEs, matching fh1nx_002.log "0 memory writes waited")
      for (uint32_t i = 0; i < 4; ++i) {
        w.push_back(MakeType3(kPm4Nop, 2));
        w.push_back(mem_write_addr + i * 4u);
        w.push_back(0xCAFE0000u + i);
      }
      stats_.untiled_draws += draws_in_ib;
    } else if (tile_idx == 0) {
      // Tile 0 (main scene pass, skip_mode == 0):
      // Calls ALL 700 unique static lists + ALL 300 multi-call static lists AGAIN + ALL 20 volatile lists
      // + ~1,100 direct Depth-1 draws = ~3,400 draws!
      for (uint32_t i = 0; i < kNumUniqueStatic; ++i) {
        emit_ib_call(w, unique_lists[i]);
        stats_.dl_calls_per_frame++;
        draws_in_ib += unique_lists[i].draws;
        if (i % 14 == 0) {
          emit_copy_or_clear(w, i + 100, (i % 28 == 0));
          if (i % 28 == 0) stats_.clear_ops++; else stats_.copy_resolve_ops++;
        }
      }
      for (uint32_t i = 0; i < kNumMultiCall; ++i) {
        emit_ib_call(w, multicall_lists[i]);
        stats_.dl_calls_per_frame++;
        draws_in_ib += multicall_lists[i].draws;
      }
      for (uint32_t i = 0; i < kNumVolatile; ++i) {
        emit_ib_call(w, volatile_lists[i]);
        stats_.dl_calls_per_frame++;
        draws_in_ib += volatile_lists[i].draws;
      }
      for (uint32_t i = 0; i < 1086; ++i) {
        emit_direct_draw(w, 900 + i, false);
        draws_in_ib++;
        stats_.depth1_direct_draws++;
        if (i % 35 == 0) {
          emit_copy_or_clear(w, i + 200, (i % 70 == 0));
          if (i % 70 == 0) stats_.clear_ops++; else stats_.copy_resolve_ops++;
        }
      }
      stats_.tile0_draws += draws_in_ib;
    } else {
      // Later tiles (Tile 1 & Tile 2): predicated draws + nested DL-2.1 calls with skip_mode >= 3.
      const uint32_t mask = 3u << (tile_idx * 2);
      w.push_back(MakeType3(kPm4SetBinMaskLo, 1));
      w.push_back(mask);
      for (uint32_t i = 0; i < 100; ++i) {
        emit_ib_call(w, multicall_lists[(tile_idx * 100 + i) % kNumMultiCall]);
        stats_.dl_calls_per_frame++;
        draws_in_ib += multicall_lists[(tile_idx * 100 + i) % kNumMultiCall].draws;
      }
      for (uint32_t i = 0; i < 40; ++i) {
        emit_direct_draw(w, 1900 + tile_idx * 40 + i, true);
        draws_in_ib++;
      }
      stats_.later_tile_draws += draws_in_ib;
    }

    const uint32_t addr = alloc.EmitWords(w, 256);
    return {addr, uint32_t(w.size()), draws_in_ib};
  };

  const DisplayList ib_untiled = make_level1("untiled", -1);
  const DisplayList ib_tile0 = make_level1("tile0", 0);
  const DisplayList ib_tile1 = make_level1("tile1", 1);
  const DisplayList ib_tile2 = make_level1("tile2", 2);

  // 5. Build Primary Ring Buffer calling the 4 Level-1 IBs + XE_SWAP.
  std::vector<uint32_t> primary;
  auto call_l1 = [&](const DisplayList& dl) {
    primary.push_back(MakeType3(kPm4IndirectBuffer, 2));
    primary.push_back(dl.addr & 0x1FFFFFFCu);
    primary.push_back(dl.words);
  };
  call_l1(ib_untiled);
  call_l1(ib_tile0);
  call_l1(ib_tile1);
  call_l1(ib_tile2);

  // Reset bin mask/select & window offset before swap.
  primary.push_back(MakeType0(kRegPaScWindowOffset, 1));
  primary.push_back(0u);
  primary.push_back(MakeType3(kPm4SetBinMaskLo, 1));
  primary.push_back(0xFFFFFFFFu);
  primary.push_back(MakeType3(kPm4SetBinSelectLo, 1));
  primary.push_back(0xFFFFFFFFu);

  // XE_SWAP with real frontbuffer address
  primary.push_back(MakeType3(kPm4XeSwap, 2));
  primary.push_back(0x53574150u);  // "SWAP"
  primary.push_back(seed.frontal_direccion ? seed.frontal_direccion : 0x1D728000u);

  constexpr uint32_t kPrimaryBytes = 65536u;
  const uint32_t primary_addr = alloc.Reserve(kPrimaryBytes, 4096);
  if (!primary_addr || primary.size() * 4u >= kPrimaryBytes) return false;
  for (size_t i = 0; i < primary.size(); ++i) {
    WriteBe32(guest_mem, primary_addr + uint32_t(i) * 4u, primary[i]);
  }

  stats_.primary_ring_addr = primary_addr;
  stats_.primary_ring_bytes = kPrimaryBytes;
  stats_.primary_start_word = 0;
  stats_.primary_end_word = uint32_t(primary.size());
  stats_.total_draws_emitted = stats_.untiled_draws + stats_.tile0_draws;  // issued at skip_mode=0 (later tiles skipped)
  return true;
}

void SyntheticRaceArena::PrepareFrame(uint8_t* guest_mem, uint32_t frame_idx) {
  // Mutate each volatile display list's float constant word so DL-2.1 detects real guest mutations every frame.
  for (size_t i = 0; i < volatile_patches_.size(); ++i) {
    const auto& vp = volatile_patches_[i];
    float f = 0.0f;
    std::memcpy(&f, &vp.base_val, 4);
    f += float(frame_idx & 255) * 0.001f + float(i) * 0.0001f;
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    WriteBe32(guest_mem, vp.guest_addr, bits);
  }
}

}  // namespace fh1::bench
