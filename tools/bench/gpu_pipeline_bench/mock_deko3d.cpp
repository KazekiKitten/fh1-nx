// Faithful mock deko3d 0.5.0 runtime for offline Linux benchmarking & canonical semantic digest verification.
// - Includes /opt/devkitpro/libnx/include/deko3d.h directly (100% ABI parity).
// - Real aligned_alloc(4096, size) backing memory with synthetic 40-bit DkGpuAddr table.
// - Real command buffer cursor writing realistic Maxwell method word counts and invoking cbAddMem.
// - Canonical per-frame semantic digest folding effective pipeline state, shaders, resolved texture/sampler
//   descriptors, vertex/index buffers, and live mirrored UBO bytes on every Draw/DrawIndexed/Clear/Copy/Blit/Barrier.

#include "mock_deko3d.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace fh1::bench {

const char* CmdCatName(CmdCat c) {
  switch (c) {
    case CmdCat::kDraw: return "draw";
    case CmdCat::kBarrier: return "barrier";
    case CmdCat::kBindShader: return "bind_shader";
    case CmdCat::kBindTexture: return "bind_texture";
    case CmdCat::kBindVtxBuf: return "bind_vtx_buf";
    case CmdCat::kBindVtxState: return "bind_vtx_state";
    case CmdCat::kBindState: return "bind_state";
    case CmdCat::kPushConst: return "push_const";
    case CmdCat::kBindUbo: return "bind_ubo";
    case CmdCat::kBindRt: return "bind_rt";
    case CmdCat::kSetVpSc: return "set_vp_sc";
    case CmdCat::kClearCopy: return "clear_copy";
    case CmdCat::kOther: return "other";
    default: return "?";
  }
}

}  // namespace fh1::bench

namespace {

using fh1::bench::CmdCat;
using fh1::bench::FrameCounters;
using fh1::bench::FrameDigest;
using fh1::bench::PerturbationKind;

constexpr uint64_t kGpuBaseStart = 0x0000'0010'0000'0000ULL;
constexpr uint32_t kMaxStages = 6;
constexpr uint32_t kMaxUbosPerStage = 16;
constexpr uint32_t kMaxTexPerStage = 32;
constexpr uint32_t kMaxColorTargets = 8;
constexpr uint32_t kMaxVtxBuffers = 16;
constexpr uint32_t kMaxVtxAttribs = 16;
constexpr uint32_t kMaxViewports = 16;
constexpr uint32_t kMaxScissors = 16;
constexpr uint32_t kMaxBlendStates = 8;

struct MemBlockImpl {
  void* cpu_addr = nullptr;
  DkGpuAddr gpu_addr = 0;
  uint32_t size = 0;
  uint32_t flags = 0;
  bool prestada = false;  // the caller's storage (DkMemBlockMaker::storage): not freed here
};

struct DeviceImpl {
  uint32_t flags = 0;
  uint64_t next_gpu_addr = kGpuBaseStart;
  std::mutex mem_mu;
  // Ordered map by gpu_addr for O(log N) GPU->CPU translation.
  std::map<DkGpuAddr, MemBlockImpl*> blocks;
};

struct QueueImpl {
  DeviceImpl* device = nullptr;
  uint32_t flags = 0;
  bool error = false;
};

struct SwapchainImpl {
  DeviceImpl* device = nullptr;
  uint32_t num_images = 0;
  int next_slot = 0;
  uint32_t interval = 1;
};

struct ImageMeta {
  DkImageFormat format = DkImageFormat_None;
  DkImageType type = DkImageType_2D;
  uint32_t flags = 0;
  uint32_t dims[3] = {0, 0, 0};
  uint32_t mip_levels = 1;
  DkMsMode ms_mode = DkMsMode_1x;
  DkGpuAddr gpu_addr = 0;
  uint64_t byte_size = 0;
  uint32_t alignment = 256;
};

struct ShaderMeta {
  DkStage stage = DkStage_Vertex;
  DkGpuAddr code_addr = 0;
  const void* control = nullptr;
  uint32_t program_id = 0;
  uint32_t control_hash = 0;
  bool valid = false;
};

struct BoundShader {
  bool valid = false;
  DkGpuAddr code_addr = 0;
  uint32_t program_id = 0;
  uint32_t control_hash = 0;
};

struct BoundTarget {
  bool bound = false;
  DkImageFormat format = DkImageFormat_None;
  DkImageType type = DkImageType_2D;
  uint32_t dims[3] = {0, 0, 0};
  uint32_t mip_base = 0, mip_count = 0;
  uint32_t layer_base = 0, layer_count = 0;
  DkGpuAddr gpu_addr = 0;
};

struct PipelineState {
  BoundTarget color[kMaxColorTargets];
  uint32_t num_color = 0;
  BoundTarget depth;
  DkViewport viewports[kMaxViewports];
  uint32_t num_viewports = 0;
  DkScissor scissors[kMaxScissors];
  uint32_t num_scissors = 0;
  DkRasterizerState rast{};
  bool has_rast = false;
  DkMultisampleState ms{};
  bool has_ms = false;
  DkColorState color_state{};
  bool has_color_state = false;
  DkColorWriteState color_write{};
  bool has_color_write = false;
  DkBlendState blend[kMaxBlendStates]{};
  uint32_t blend_mask = 0;
  DkDepthStencilState ds{};
  bool has_ds = false;
  float depth_bias_const = 0.0f, depth_bias_clamp = 0.0f, depth_bias_slope = 0.0f;
  float blend_const[4] = {};
  uint8_t stencil_mask[2] = {0xFF, 0xFF};
  uint8_t stencil_ref[2] = {0, 0};
  uint8_t stencil_func_mask[2] = {0xFF, 0xFF};
  bool prim_restart_en = false;
  uint32_t prim_restart_idx = 0;
  uint32_t sample_mask = 0xFFFFFFFFu;
  float alpha_ref = 0.0f;
  BoundShader shaders[kMaxStages];
  DkResHandle textures[kMaxStages][kMaxTexPerStage]{};
  uint32_t tex_bound_mask[kMaxStages]{};
  DkBufExtents ubos[kMaxStages][kMaxUbosPerStage]{};
  uint32_t ubo_bound_mask[kMaxStages]{};
  DkBufExtents vtx_bufs[kMaxVtxBuffers]{};
  uint32_t vtx_buf_mask = 0;
  DkVtxAttribState vtx_attribs[kMaxVtxAttribs]{};
  uint32_t num_vtx_attribs = 0;
  DkVtxBufferState vtx_buf_states[kMaxVtxBuffers]{};
  uint32_t num_vtx_buf_states = 0;
  DkIdxFormat idx_format = DkIdxFormat_Uint16;
  DkGpuAddr idx_addr = 0;
  DkGpuAddr img_desc_set = 0;
  uint32_t img_desc_count = 0;
  DkGpuAddr samp_desc_set = 0;
  uint32_t samp_desc_count = 0;
  uint32_t tile_w = 0, tile_h = 0;
};

struct CmdBufImpl {
  DeviceImpl* device = nullptr;
  void* user_data = nullptr;
  DkCmdBufAddMemFunc cb_add_mem = nullptr;

  // Current attached pushbuffer chunk
  DkMemBlock cur_mem = nullptr;
  uint8_t* cur_base = nullptr;
  uint32_t cur_offset = 0;
  uint32_t cur_size = 0;
  uint32_t cur_pos = 0;  // bytes written from cur_base + cur_offset

  // Capture mode
  uint32_t* cap_storage = nullptr;
  uint32_t cap_max_words = 0;
  uint32_t cap_pos_words = 0;

  // Canonical state for semantic digest
  PipelineState state;
};

// Global tracking state (recorder runs single-threaded per frame).
DeviceImpl* g_last_device = nullptr;
std::mutex g_global_mu;
FrameCounters g_counters;
uint64_t g_frame_hash = 0x9E3779B97F4A7C15ULL;
uint64_t g_op_count = 0;
uint64_t g_draw_count = 0;
bool g_digest_enabled = true;
bool g_capture_op_trace = false;
std::vector<fh1::bench::SemanticOpDigest> g_op_trace;
PerturbationKind g_perturb = PerturbationKind::kNone;
uint32_t g_perturb_target_draw = 0;
uint64_t g_perturb_hits = 0;

// Mirror of dkCmdBufPushConstants writes keyed by uboAddr (only used when digest is enabled).
std::unordered_map<DkGpuAddr, std::vector<uint8_t>> g_ubo_mirrors;

inline uint64_t Mix64(uint64_t h, uint64_t v) {
  h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
  h *= 0xBF58476D1CE4E5B9ULL;
  h ^= h >> 30;
  return h;
}

inline uint64_t HashBytes(const void* data, size_t len, uint64_t seed = 0) {
  return XXH3_64bits_withSeed(data, len, seed);
}

inline void* TranslateGpuAddr(DeviceImpl* dev, DkGpuAddr addr, uint32_t size) {
  if (!dev || !addr) return nullptr;
  std::lock_guard<std::mutex> lock(dev->mem_mu);
  auto it = dev->blocks.upper_bound(addr);
  if (it == dev->blocks.begin()) return nullptr;
  --it;
  const MemBlockImpl* blk = it->second;
  const uint64_t off = addr - blk->gpu_addr;
  if (off + size > blk->size) return nullptr;
  return static_cast<uint8_t*>(blk->cpu_addr) + off;
}

inline void EmitWords(CmdBufImpl* cmd, uint32_t num_words, const void* payload = nullptr, uint32_t payload_bytes = 0) {
  const uint32_t bytes = num_words * 4u;
  g_counters.cmdbuf_bytes += bytes;

  if (cmd->cap_storage) {
    const uint32_t copy_w = std::min(num_words, cmd->cap_max_words - std::min(cmd->cap_pos_words, cmd->cap_max_words));
    if (copy_w > 0 && payload && payload_bytes > 0) {
      std::memcpy(cmd->cap_storage + cmd->cap_pos_words, payload, std::min(copy_w * 4u, payload_bytes));
    }
    cmd->cap_pos_words += copy_w;
    return;
  }

  if (cmd->cur_pos + bytes > cmd->cur_size) {
    if (cmd->cb_add_mem) {
      g_counters.add_mem_calls++;
      const uint32_t min_size = std::max<uint32_t>(bytes, 4096u);
      cmd->cb_add_mem(cmd->user_data, reinterpret_cast<DkCmdBuf>(cmd), min_size);
    }
  }
  if (cmd->cur_base && cmd->cur_pos + bytes <= cmd->cur_size) {
    uint8_t* dst = cmd->cur_base + cmd->cur_offset + cmd->cur_pos;
    if (payload && payload_bytes > 0) {
      const uint32_t n = std::min(payload_bytes, bytes);
      std::memcpy(dst, payload, n);
      if (n < bytes) std::memset(dst + n, 0, bytes - n);
    } else {
      // Touch a command word header like Maxwell hardware pushbuffer does.
      uint32_t hdr = (0x2000u << 16) | (num_words & 0xFFFFu);
      std::memcpy(dst, &hdr, 4);
    }
    cmd->cur_pos += bytes;
  }
}

inline void RecordCat(CmdCat cat) {
  g_counters.cmd_calls[static_cast<size_t>(cat)]++;
}

inline uint32_t CalcBytesPerPixel(DkImageFormat fmt) {
  switch (fmt) {
    case DkImageFormat_R8_Unorm: case DkImageFormat_R8_Snorm:
    case DkImageFormat_R8_Uint: case DkImageFormat_R8_Sint:
    case DkImageFormat_S8:
      return 1;
    case DkImageFormat_R16_Float: case DkImageFormat_R16_Unorm: case DkImageFormat_R16_Snorm:
    case DkImageFormat_R16_Uint: case DkImageFormat_R16_Sint:
    case DkImageFormat_RG8_Unorm: case DkImageFormat_RG8_Snorm:
    case DkImageFormat_RG8_Uint: case DkImageFormat_RG8_Sint:
    case DkImageFormat_BGR565_Unorm: case DkImageFormat_BGR5A1_Unorm:
    case DkImageFormat_Z16:
      return 2;
    case DkImageFormat_R32_Float: case DkImageFormat_R32_Uint: case DkImageFormat_R32_Sint:
    case DkImageFormat_RG16_Float: case DkImageFormat_RG16_Unorm: case DkImageFormat_RG16_Snorm:
    case DkImageFormat_RG16_Uint: case DkImageFormat_RG16_Sint:
    case DkImageFormat_RGBA8_Unorm: case DkImageFormat_RGBA8_Snorm:
    case DkImageFormat_RGBA8_Uint: case DkImageFormat_RGBA8_Sint:
    case DkImageFormat_RGBA8_Unorm_sRGB: case DkImageFormat_RGBX8_Unorm: case DkImageFormat_RGBX8_Unorm_sRGB:
    case DkImageFormat_BGRA8_Unorm: case DkImageFormat_BGRA8_Unorm_sRGB:
    case DkImageFormat_BGRX8_Unorm: case DkImageFormat_BGRX8_Unorm_sRGB:
    case DkImageFormat_RGBA4_Unorm: case DkImageFormat_RGB10A2_Unorm: case DkImageFormat_RGB10A2_Uint:
    case DkImageFormat_RG11B10_Float:
    case DkImageFormat_Z24S8: case DkImageFormat_ZF32:
      return 4;
    case DkImageFormat_RG32_Float: case DkImageFormat_RG32_Uint: case DkImageFormat_RG32_Sint:
    case DkImageFormat_RGBA16_Float: case DkImageFormat_RGBA16_Unorm: case DkImageFormat_RGBA16_Snorm:
    case DkImageFormat_RGBA16_Uint: case DkImageFormat_RGBA16_Sint:
    case DkImageFormat_ZF32_X24S8:
      return 8;
    case DkImageFormat_RGBA32_Float: case DkImageFormat_RGBA32_Uint: case DkImageFormat_RGBA32_Sint:
      return 16;
    case DkImageFormat_RGBA_BC1: case DkImageFormat_RGBA_BC1_sRGB:
    case DkImageFormat_RGB_BC1: case DkImageFormat_RGB_BC1_sRGB:
    case DkImageFormat_R_BC4_Unorm: case DkImageFormat_R_BC4_Snorm:
      return 8;  // per 4x4 block
    case DkImageFormat_RGBA_BC2: case DkImageFormat_RGBA_BC2_sRGB:
    case DkImageFormat_RGBA_BC3: case DkImageFormat_RGBA_BC3_sRGB:
    case DkImageFormat_RG_BC5_Unorm: case DkImageFormat_RG_BC5_Snorm:
    case DkImageFormat_RGBA_BC6H_UF16_Float: case DkImageFormat_RGBA_BC6H_SF16_Float:
    case DkImageFormat_RGBA_BC7_Unorm: case DkImageFormat_RGBA_BC7_Unorm_sRGB:
      return 16;  // per 4x4 block
    default:
      return 4;
  }
}

inline bool IsBlockCompressed(DkImageFormat fmt) {
  switch (fmt) {
    case DkImageFormat_RGB_BC1: case DkImageFormat_RGBA_BC1:
    case DkImageFormat_RGB_BC1_sRGB: case DkImageFormat_RGBA_BC1_sRGB:
    case DkImageFormat_RGBA_BC2: case DkImageFormat_RGBA_BC2_sRGB:
    case DkImageFormat_RGBA_BC3: case DkImageFormat_RGBA_BC3_sRGB:
    case DkImageFormat_R_BC4_Unorm: case DkImageFormat_R_BC4_Snorm:
    case DkImageFormat_RG_BC5_Unorm: case DkImageFormat_RG_BC5_Snorm:
    case DkImageFormat_RGBA_BC6H_UF16_Float: case DkImageFormat_RGBA_BC6H_SF16_Float:
    case DkImageFormat_RGBA_BC7_Unorm: case DkImageFormat_RGBA_BC7_Unorm_sRGB:
      return true;
    default:
      return false;
  }
}

inline uint64_t AlignUp(uint64_t v, uint64_t a) {
  return (v + a - 1) & ~(a - 1);
}

inline void FoldTarget(uint64_t& h, const BoundTarget& t) {
  h = Mix64(h, t.bound ? 1 : 0);
  if (!t.bound) return;
  h = Mix64(h, static_cast<uint64_t>(t.format) | (static_cast<uint64_t>(t.type) << 16) |
                   (static_cast<uint64_t>(t.mip_base) << 24) | (static_cast<uint64_t>(t.mip_count) << 32) |
                   (static_cast<uint64_t>(t.layer_base) << 40) | (static_cast<uint64_t>(t.layer_count) << 48));
  h = Mix64(h, (static_cast<uint64_t>(t.dims[0]) << 32) | t.dims[1]);
  h = Mix64(h, t.dims[2]);
}

inline void FoldTextureHandle(uint64_t& h, const CmdBufImpl* cmd, DkResHandle handle) {
  const uint32_t img_id = handle & 0xFFFFFu;
  const uint32_t samp_id = (handle >> 20) & 0xFFFu;
  h = Mix64(h, img_id | (uint64_t(samp_id) << 32));
  if (cmd->state.img_desc_set && img_id < cmd->state.img_desc_count) {
    if (const void* p = TranslateGpuAddr(cmd->device, cmd->state.img_desc_set + uint64_t(img_id) * sizeof(DkImageDescriptor),
                                         sizeof(DkImageDescriptor))) {
      // Skip words 0..1 (raw GPU address) so descriptor digest is allocator/slot-invariant.
      const uint8_t* bytes = static_cast<const uint8_t*>(p);
      h = Mix64(h, HashBytes(bytes + 8, sizeof(DkImageDescriptor) - 8, 0x1234));
    }
  }
  if (cmd->state.samp_desc_set && samp_id < cmd->state.samp_desc_count) {
    if (const void* p = TranslateGpuAddr(cmd->device, cmd->state.samp_desc_set + uint64_t(samp_id) * sizeof(DkSamplerDescriptor),
                                         sizeof(DkSamplerDescriptor))) {
      h = Mix64(h, HashBytes(p, sizeof(DkSamplerDescriptor), 0x5678));
    }
  }
}

inline uint64_t FoldPipelineState(const CmdBufImpl* cmd, bool is_draw, bool perturb_this_draw) {
  const PipelineState& s = cmd->state;
  uint64_t h = 0xD6E8FEB86659FD93ULL;
  if (is_draw) {
    h = Mix64(h, s.num_color);
    for (uint32_t i = 0; i < s.num_color; ++i) FoldTarget(h, s.color[i]);
    FoldTarget(h, s.depth);

    h = Mix64(h, s.num_viewports);
    if (s.num_viewports) h = Mix64(h, HashBytes(s.viewports, s.num_viewports * sizeof(DkViewport)));
    h = Mix64(h, s.num_scissors);
    if (s.num_scissors) h = Mix64(h, HashBytes(s.scissors, s.num_scissors * sizeof(DkScissor)));

    if (s.has_rast) h = Mix64(h, HashBytes(&s.rast, sizeof(s.rast)));
    if (s.has_ms) h = Mix64(h, HashBytes(&s.ms, sizeof(s.ms)));
    if (s.has_color_state) h = Mix64(h, HashBytes(&s.color_state, sizeof(s.color_state)));
    if (s.has_color_write) h = Mix64(h, HashBytes(&s.color_write, sizeof(s.color_write)));
    for (uint32_t i = 0; i < kMaxBlendStates; ++i) {
      if (s.blend_mask & (1u << i)) {
        DkBlendState bs = s.blend[i];
        if (perturb_this_draw && g_perturb == PerturbationKind::kBlendStateBit && i == 0) {
          bs.colorBlendOp = static_cast<DkBlendOp>(static_cast<uint32_t>(bs.colorBlendOp) ^ 1u);
          ++g_perturb_hits;
        }
        h = Mix64(h, HashBytes(&bs, sizeof(bs), i));
      }
    }
    if (perturb_this_draw && g_perturb == PerturbationKind::kBlendStateBit && !(s.blend_mask & 1u)) {
      DkBlendState bs{};
      bs.colorBlendOp = static_cast<DkBlendOp>(static_cast<uint32_t>(bs.colorBlendOp) ^ 1u);
      ++g_perturb_hits;
      h = Mix64(h, HashBytes(&bs, sizeof(bs), 0));
    }
    if (s.has_ds) h = Mix64(h, HashBytes(&s.ds, sizeof(s.ds)));
    h = Mix64(h, HashBytes(&s.depth_bias_const, sizeof(float) * 3));
    h = Mix64(h, HashBytes(s.blend_const, sizeof(s.blend_const)));
    h = Mix64(h, HashBytes(s.stencil_mask, 6));
    h = Mix64(h, (uint64_t(s.prim_restart_en) << 32) | s.prim_restart_idx);
    h = Mix64(h, s.sample_mask);
    h = Mix64(h, HashBytes(&s.alpha_ref, sizeof(float)));

    for (uint32_t st = 0; st < kMaxStages; ++st) {
      if (!s.shaders[st].valid) continue;
      h = Mix64(h, st);
      h = Mix64(h, s.shaders[st].program_id);
      h = Mix64(h, s.shaders[st].control_hash);
    }

    bool swapped_tex = false;
    for (uint32_t st = 0; st < kMaxStages; ++st) {
      uint32_t mask = s.tex_bound_mask[st];
      while (mask) {
        uint32_t slot = uint32_t(__builtin_ctz(mask));
        mask &= mask - 1;
        DkResHandle handle = s.textures[st][slot];
        if (perturb_this_draw && g_perturb == PerturbationKind::kTextureHandleSwap && !swapped_tex) {
          handle ^= 0x1u;
          swapped_tex = true;
          ++g_perturb_hits;
        }
        h = Mix64(h, (uint64_t(st) << 16) | slot);
        FoldTextureHandle(h, cmd, handle);
      }
    }
    if (perturb_this_draw && g_perturb == PerturbationKind::kTextureHandleSwap && !swapped_tex) {
      ++g_perturb_hits;
      h = Mix64(h, 0xBAD7E001u);
    }

    // Vertex inputs
    h = Mix64(h, s.num_vtx_attribs);
    if (s.num_vtx_attribs) h = Mix64(h, HashBytes(s.vtx_attribs, s.num_vtx_attribs * sizeof(DkVtxAttribState)));
    h = Mix64(h, s.num_vtx_buf_states);
    if (s.num_vtx_buf_states) h = Mix64(h, HashBytes(s.vtx_buf_states, s.num_vtx_buf_states * sizeof(DkVtxBufferState)));
    uint32_t vm = s.vtx_buf_mask;
    while (vm) {
      uint32_t slot = uint32_t(__builtin_ctz(vm));
      vm &= vm - 1;
      h = Mix64(h, slot);
      h = Mix64(h, s.vtx_bufs[slot].size);
      const uint32_t vlen = std::min<uint32_t>(s.vtx_bufs[slot].size, 4096u);
      if (vlen > 0) {
        if (const void* vp = TranslateGpuAddr(cmd->device, s.vtx_bufs[slot].addr, vlen)) {
          h = Mix64(h, HashBytes(vp, vlen, 0x7654 + slot));
        }
      }
    }

    // Referenced UBOs + live contents (content hash + size, invariant to upload-ring slot address!)
    bool perturbed_ubo = false;
    for (uint32_t st = 0; st < kMaxStages; ++st) {
      uint32_t um = s.ubo_bound_mask[st];
      while (um) {
        uint32_t slot = uint32_t(__builtin_ctz(um));
        um &= um - 1;
        const DkBufExtents ext = s.ubos[st][slot];
        h = Mix64(h, (uint64_t(st) << 16) | slot);
        h = Mix64(h, ext.size);
        if (ext.size > 0) {
          uint64_t ubo_hash = 0;
          // Exclude uninitialized 16-byte alignment tail past kUboBytesCompartidas (1520 B) on SharedConstants (slot 2).
          const uint32_t valid_len = (slot == 2 && ext.size == 1536u) ? 1520u : ext.size;
          const uint32_t hash_len = std::min<uint32_t>(valid_len, 16384u);
          // Read directly from backing CPU RAM (PushConstants already updates CPU RAM too).
          const uint8_t* ptr = static_cast<const uint8_t*>(TranslateGpuAddr(cmd->device, ext.addr, hash_len));
          if (!ptr) {
            auto mit = g_ubo_mirrors.find(ext.addr);
            if (mit != g_ubo_mirrors.end() && mit->second.size() >= hash_len) ptr = mit->second.data();
          }
          if (ptr) {
            if (perturb_this_draw && g_perturb == PerturbationKind::kFloatConstLsb && !perturbed_ubo) {
              std::vector<uint8_t> tmp(ptr, ptr + hash_len);
              tmp[0] ^= 0x01u;
              ubo_hash = HashBytes(tmp.data(), hash_len, 0xABCD);
              perturbed_ubo = true;
              ++g_perturb_hits;
            } else {
              ubo_hash = HashBytes(ptr, hash_len, 0xABCD);
            }
            h = Mix64(h, ubo_hash);
          }
        }
      }
    }
    if (perturb_this_draw && g_perturb == PerturbationKind::kFloatConstLsb && !perturbed_ubo) {
      ++g_perturb_hits;
      h = Mix64(h, 0xBADF10A7u);
    }
  }
  return h;
}

inline void RecordSemanticOp(uint8_t op_kind, uint64_t op_hash) {
  g_counters.semantic_ops++;
  if (!g_digest_enabled) return;
  const uint64_t idx = g_op_count++;
  g_frame_hash = Mix64(g_frame_hash, (uint64_t(op_kind) << 56) | (idx & 0x00FFFFFFFFFFFFFFULL));
  g_frame_hash = Mix64(g_frame_hash, op_hash);
  if (g_capture_op_trace) {
    g_op_trace.push_back({static_cast<uint32_t>(idx), op_kind, op_hash});
  }
}

inline void FillTargetFromView(BoundTarget& t, const DkImageView* view) {
  t = {};
  if (!view || !view->pImage) return;
  const auto* meta = reinterpret_cast<const ImageMeta*>(view->pImage);
  t.bound = true;
  t.format = view->format != DkImageFormat_None ? view->format : meta->format;
  t.type = view->type != DkImageType_None ? view->type : meta->type;
  t.dims[0] = meta->dims[0];
  t.dims[1] = meta->dims[1];
  t.dims[2] = meta->dims[2];
  t.mip_base = view->mipLevelOffset;
  t.mip_count = view->mipLevelCount;
  t.layer_base = view->layerOffset;
  t.layer_count = view->layerCount;
  t.gpu_addr = meta->gpu_addr;
}


// FH1_BENCH_TRACE=<file>: one line per target bind, clear, barrier, tiled-cache operation, copy, submit and draw of the
// digested frames, to explain an intended change of the golden hash command by command (diff two traces).
inline FILE* Traza() {
  static FILE* f = [] {
    const char* ruta = std::getenv("FH1_BENCH_TRACE");
    return ruta ? std::fopen(ruta, "w") : nullptr;
  }();
  return g_digest_enabled ? f : nullptr;
}
inline void TrazaDestino(FILE* f, const char* que, const BoundTarget& t) {
  if (t.bound) std::fprintf(f, " %s@%llx %ux%u f%u", que, (unsigned long long)(t.gpu_addr & 0xFFFFFFFFFull), t.dims[0], t.dims[1], uint32_t(t.format));
}
inline void TrazaPase(FILE* f, const char* que, const PipelineState& s) {
  std::fprintf(f, "%s", que);
  for (uint32_t i = 0; i < s.num_color; ++i) TrazaDestino(f, "C", s.color[i]);
  TrazaDestino(f, "Z", s.depth);
}
inline void TrazaDibujo(const CmdBufImpl* cmd, const char* que, uint32_t prim, uint32_t n) {
  FILE* f = Traza();
  if (!f) return;
  const PipelineState& s = cmd->state;
  std::fprintf(f, "  %s p%u n%u vs%x fs%x:%llx sc %u,%u+%ux%u vp %.0f,%.0f+%.0fx%.0f z%d%d op%u s%d/%u/%u%u%u ref%u/%02x/%02x cw%x bl%x tex", que, prim, n, s.shaders[0].control_hash,
               s.shaders[4].control_hash, (unsigned long long)(s.shaders[4].valid ? s.shaders[4].code_addr & 0xFFFFFFF : 0), s.scissors[0].x, s.scissors[0].y, s.scissors[0].width, s.scissors[0].height, s.viewports[0].x, s.viewports[0].y,
               s.viewports[0].width, s.viewports[0].height, s.ds.depthTestEnable, s.ds.depthWriteEnable, uint32_t(s.ds.depthCompareOp), s.ds.stencilTestEnable, uint32_t(s.ds.stencilFrontCompareOp),
               uint32_t(s.ds.stencilFrontFailOp), uint32_t(s.ds.stencilFrontDepthFailOp), uint32_t(s.ds.stencilFrontPassOp), s.stencil_ref[0], s.stencil_func_mask[0], s.stencil_mask[0], s.color_write.masks, s.color_state.blendEnableMask);
  for (uint32_t m = s.tex_bound_mask[4], k = 0; m && k < 6; m &= m - 1, ++k) {
    const uint32_t id = s.textures[4][__builtin_ctz(m)] & 0xFFFFFu;
    const uint32_t* w = id < s.img_desc_count ? static_cast<const uint32_t*>(TranslateGpuAddr(cmd->device, s.img_desc_set + uint64_t(id) * sizeof(DkImageDescriptor), 32)) : nullptr;
    if (w) std::fprintf(f, " %x%08x:%ux%u.f%u.s%u", w[1] & 0xF, w[0], w[3] & 0xFFFF, w[3] >> 16, w[2] & 0xFFFF, s.textures[4][__builtin_ctz(m)] >> 20);
  }
  std::fprintf(f, "\n");
}

}  // namespace

namespace fh1::bench {

void MockDeko3dState::BeginFrame(bool capture_op_trace) {
  g_counters = {};
  g_frame_hash = 0x9E3779B97F4A7C15ULL;
  g_op_count = 0;
  g_draw_count = 0;
  g_capture_op_trace = capture_op_trace;
  g_op_trace.clear();
  if (FILE* f = Traza()) std::fprintf(f, "FRAME\n");
}

FrameCounters MockDeko3dState::GetFrameCounters() { return g_counters; }

FrameDigest MockDeko3dState::GetFrameDigest() {
  FrameDigest d;
  d.frame_hash = g_frame_hash;
  d.op_count = g_op_count;
  d.draw_count = g_draw_count;
  if (g_capture_op_trace) d.ops = g_op_trace;
  return d;
}

void MockDeko3dState::SetDigestEnabled(bool enabled) { g_digest_enabled = enabled; }
bool MockDeko3dState::DigestEnabled() { return g_digest_enabled; }

void MockDeko3dState::SetPerturbation(PerturbationKind kind, uint32_t target_draw_index) {
  g_perturb = kind;
  g_perturb_target_draw = target_draw_index;
  g_perturb_hits = 0;
}

uint64_t MockDeko3dState::PerturbationHits() { return g_perturb_hits; }

void MockDeko3dState::ResetAll() {
  BeginFrame(false);
  g_ubo_mirrors.clear();
  g_perturb = PerturbationKind::kNone;
  g_perturb_target_draw = 0;
  g_perturb_hits = 0;
}

}  // namespace fh1::bench

extern "C" {

DkDevice dkDeviceCreate(DkDeviceMaker const* maker) {
  auto* dev = new DeviceImpl();
  dev->flags = maker ? maker->flags : 0;
  g_last_device = dev;
  return reinterpret_cast<DkDevice>(dev);
}

void dkDeviceDestroy(DkDevice obj) {
  auto* dev = reinterpret_cast<DeviceImpl*>(obj);
  if (dev == g_last_device) g_last_device = nullptr;
  delete dev;
}

uint64_t dkDeviceGetCurrentTimestamp(DkDevice) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  const uint64_t ns = uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
  return dkNsToTimestamp(ns);
}

uint64_t dkDeviceGetCurrentTimestampInNs(DkDevice) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
}

DkMemBlock dkMemBlockCreate(DkMemBlockMaker const* maker) {
  if (!maker || !maker->device || maker->size == 0) return nullptr;
  auto* dev = reinterpret_cast<DeviceImpl*>(maker->device);
  const uint32_t aligned_sz = uint32_t(AlignUp(maker->size, 4096));
  void* ptr = maker->storage ? maker->storage : std::aligned_alloc(4096, aligned_sz);
  if (!ptr) return nullptr;
  if (!maker->storage) std::memset(ptr, 0, aligned_sz);
  auto* blk = new MemBlockImpl();
  blk->cpu_addr = ptr;
  blk->prestada = maker->storage != nullptr;
  blk->size = maker->size;
  blk->flags = maker->flags;
  {
    std::lock_guard<std::mutex> lock(dev->mem_mu);
    dev->next_gpu_addr = AlignUp(dev->next_gpu_addr, 4096);
    blk->gpu_addr = dev->next_gpu_addr;
    dev->next_gpu_addr += aligned_sz;
    dev->blocks[blk->gpu_addr] = blk;
  }
  return reinterpret_cast<DkMemBlock>(blk);
}

void dkMemBlockDestroy(DkMemBlock obj) {
  auto* blk = reinterpret_cast<MemBlockImpl*>(obj);
  if (!blk) return;
  if (g_last_device) {
    std::lock_guard<std::mutex> lock(g_last_device->mem_mu);
    g_last_device->blocks.erase(blk->gpu_addr);
  }
  if (blk->cpu_addr && !blk->prestada) std::free(blk->cpu_addr);
  delete blk;
}

void* dkMemBlockGetCpuAddr(DkMemBlock obj) {
  auto* blk = reinterpret_cast<MemBlockImpl*>(obj);
  return blk ? blk->cpu_addr : nullptr;
}

DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock obj) {
  auto* blk = reinterpret_cast<MemBlockImpl*>(obj);
  return blk ? blk->gpu_addr : 0;
}

uint32_t dkMemBlockGetSize(DkMemBlock obj) {
  auto* blk = reinterpret_cast<MemBlockImpl*>(obj);
  return blk ? blk->size : 0;
}

DkResult dkMemBlockFlushCpuCache(DkMemBlock /*obj*/, uint32_t /*offset*/, uint32_t size) {
  g_counters.flush_cache_calls++;
  g_counters.flush_cache_bytes += size;
  return DkResult_Success;
}

DkResult dkFenceWait(DkFence*, int64_t) { return DkResult_Success; }

DkCmdBuf dkCmdBufCreate(DkCmdBufMaker const* maker) {
  auto* cmd = new CmdBufImpl();
  if (maker) {
    cmd->device = reinterpret_cast<DeviceImpl*>(maker->device);
    cmd->user_data = maker->userData;
    cmd->cb_add_mem = maker->cbAddMem;
  }
  return reinterpret_cast<DkCmdBuf>(cmd);
}

void dkCmdBufDestroy(DkCmdBuf obj) { delete reinterpret_cast<CmdBufImpl*>(obj); }

void dkCmdBufAddMemory(DkCmdBuf obj, DkMemBlock mem, uint32_t offset, uint32_t size) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return;
  cmd->cur_mem = mem;
  cmd->cur_base = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(mem));
  cmd->cur_offset = offset;
  cmd->cur_size = size;
  cmd->cur_pos = 0;
}

DkCmdList dkCmdBufFinishList(DkCmdBuf obj) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return 0;
  RecordCat(CmdCat::kOther);
  const uint64_t list = (uint64_t(reinterpret_cast<uintptr_t>(cmd->cur_base) + cmd->cur_offset) & 0xFFFFFFFFFFFFULL);
  return DkCmdList(list ? list : 1);
}

void dkCmdBufClear(DkCmdBuf obj) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return;
  cmd->cur_pos = 0;
  cmd->state = {};
}

void dkCmdBufBeginCaptureCmds(DkCmdBuf obj, uint32_t* storage, uint32_t max_words) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return;
  cmd->cap_storage = storage;
  cmd->cap_max_words = max_words;
  cmd->cap_pos_words = 0;
}

uint32_t dkCmdBufEndCaptureCmds(DkCmdBuf obj) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return 0;
  const uint32_t n = cmd->cap_pos_words;
  cmd->cap_storage = nullptr;
  cmd->cap_max_words = 0;
  cmd->cap_pos_words = 0;
  return n;
}

void dkCmdBufReplayCmds(DkCmdBuf obj, const uint32_t* words, uint32_t num_words) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return;
  RecordCat(CmdCat::kOther);
  EmitWords(cmd, num_words, words, num_words * 4u);
}

void dkCmdBufCallList(DkCmdBuf obj, DkCmdList) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  if (!cmd) return;
  RecordCat(CmdCat::kOther);
  EmitWords(cmd, 4);
}

void dkCmdBufWaitFence(DkCmdBuf obj, DkFence*) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 4);
}

void dkCmdBufSignalFence(DkCmdBuf obj, DkFence*, bool) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 4);
}

void dkCmdBufWaitVariable(DkCmdBuf obj, DkVariable const*, DkVarCompareOp, uint32_t) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 6);
}

void dkCmdBufSignalVariable(DkCmdBuf obj, DkVariable const*, DkVarOp, uint32_t, DkPipelinePos) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 6);
}

void dkCmdBufBarrier(DkCmdBuf obj, DkBarrier mode, uint32_t invalidateFlags) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBarrier);
  g_counters.barriers++;
  EmitWords(cmd, 4);
  if (g_digest_enabled && mode != DkBarrier_None) {
    uint64_t h = Mix64(uint64_t(mode), uint64_t(invalidateFlags));
    RecordSemanticOp(7, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "BARRIER mode %u inval %x\n", uint32_t(mode), invalidateFlags);
}

void dkCmdBufBindShaders(DkCmdBuf obj, uint32_t stageMask, DkShader const* const shaders[], uint32_t numShaders) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindShader);
  const uint32_t n = std::max(1u, numShaders);
  EmitWords(cmd, 8u * n);
  uint32_t idx = 0;
  for (uint32_t st = 0; st < kMaxStages; ++st) {
    if (stageMask & (1u << st)) {
      if (idx < numShaders && shaders && shaders[idx]) {
        const auto* meta = reinterpret_cast<const ShaderMeta*>(shaders[idx]);
        cmd->state.shaders[st] = {meta->valid, meta->code_addr, meta->program_id, meta->control_hash};
      } else {
        cmd->state.shaders[st] = {};
      }
      ++idx;
    }
  }
}

void dkCmdBufBindUniformBuffers(DkCmdBuf obj, DkStage stage, uint32_t firstId, DkBufExtents const buffers[],
                                uint32_t numBuffers) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindUbo);
  EmitWords(cmd, 4u * numBuffers);
  const uint32_t st = uint32_t(stage);
  if (st < kMaxStages && buffers) {
    for (uint32_t i = 0; i < numBuffers; ++i) {
      const uint32_t slot = firstId + i;
      if (slot < kMaxUbosPerStage) {
        cmd->state.ubos[st][slot] = buffers[i];
        if (buffers[i].size)
          cmd->state.ubo_bound_mask[st] |= (1u << slot);
        else
          cmd->state.ubo_bound_mask[st] &= ~(1u << slot);
      }
    }
  }
}

void dkCmdBufBindStorageBuffers(DkCmdBuf obj, DkStage, uint32_t, DkBufExtents const*, uint32_t numBuffers) {
  RecordCat(CmdCat::kBindUbo);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 4u * numBuffers);
}

void dkCmdBufBindTextures(DkCmdBuf obj, DkStage stage, uint32_t firstId, DkResHandle const handles[],
                          uint32_t numHandles) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindTexture);
  EmitWords(cmd, 2u + numHandles);
  const uint32_t st = uint32_t(stage);
  if (st < kMaxStages && handles) {
    for (uint32_t i = 0; i < numHandles; ++i) {
      const uint32_t slot = firstId + i;
      if (slot < kMaxTexPerStage) {
        cmd->state.textures[st][slot] = handles[i];
        cmd->state.tex_bound_mask[st] |= (1u << slot);
      }
    }
  }
}

void dkCmdBufBindImages(DkCmdBuf obj, DkStage, uint32_t, DkResHandle const*, uint32_t numHandles) {
  RecordCat(CmdCat::kBindTexture);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2u + numHandles);
}

void dkCmdBufBindImageDescriptorSet(DkCmdBuf obj, DkGpuAddr setAddr, uint32_t numDescriptors) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  g_counters.descriptor_binds++;
  EmitWords(cmd, 4);
  cmd->state.img_desc_set = setAddr;
  cmd->state.img_desc_count = numDescriptors;
}

void dkCmdBufBindSamplerDescriptorSet(DkCmdBuf obj, DkGpuAddr setAddr, uint32_t numDescriptors) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  g_counters.descriptor_binds++;
  EmitWords(cmd, 4);
  cmd->state.samp_desc_set = setAddr;
  cmd->state.samp_desc_count = numDescriptors;
}

void dkCmdBufBindRenderTargets(DkCmdBuf obj, DkImageView const* const colorTargets[], uint32_t numColorTargets,
                               DkImageView const* depthTarget) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindRt);
  EmitWords(cmd, 8);
  cmd->state.num_color = std::min(numColorTargets, kMaxColorTargets);
  for (uint32_t i = 0; i < cmd->state.num_color; ++i) {
    FillTargetFromView(cmd->state.color[i], colorTargets ? colorTargets[i] : nullptr);
  }
  for (uint32_t i = cmd->state.num_color; i < kMaxColorTargets; ++i) {
    cmd->state.color[i] = {};
  }
  FillTargetFromView(cmd->state.depth, depthTarget);
  if (FILE* f = Traza()) {
    TrazaPase(f, "PASS", cmd->state);
    std::fprintf(f, "\n");
  }
}

void dkCmdBufBindRasterizerState(DkCmdBuf obj, DkRasterizerState const* state) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 6);
  if (state) {
    cmd->state.rast = *state;
    cmd->state.has_rast = true;
  }
}

void dkCmdBufBindMultisampleState(DkCmdBuf obj, DkMultisampleState const* state) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 4);
  if (state) {
    cmd->state.ms = *state;
    cmd->state.has_ms = true;
  }
}

void dkCmdBufBindColorState(DkCmdBuf obj, DkColorState const* state) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 4);
  if (state) {
    cmd->state.color_state = *state;
    cmd->state.has_color_state = true;
  }
}

void dkCmdBufBindColorWriteState(DkCmdBuf obj, DkColorWriteState const* state) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 4);
  if (state) {
    cmd->state.color_write = *state;
    cmd->state.has_color_write = true;
  }
}

void dkCmdBufBindBlendStates(DkCmdBuf obj, uint32_t firstId, DkBlendState const states[], uint32_t numStates) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 6u * std::max(1u, numStates));
  if (states) {
    for (uint32_t i = 0; i < numStates; ++i) {
      const uint32_t slot = firstId + i;
      if (slot < kMaxBlendStates) {
        cmd->state.blend[slot] = states[i];
        cmd->state.blend_mask |= (1u << slot);
      }
    }
  }
}

void dkCmdBufBindDepthStencilState(DkCmdBuf obj, DkDepthStencilState const* state) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 8);
  if (state) {
    cmd->state.ds = *state;
    cmd->state.has_ds = true;
  }
}

void dkCmdBufBindVtxAttribState(DkCmdBuf obj, DkVtxAttribState const attribs[], uint32_t numAttribs) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindVtxState);
  EmitWords(cmd, 2u * numAttribs);
  cmd->state.num_vtx_attribs = std::min(numAttribs, kMaxVtxAttribs);
  if (attribs && cmd->state.num_vtx_attribs) {
    std::memcpy(cmd->state.vtx_attribs, attribs, cmd->state.num_vtx_attribs * sizeof(DkVtxAttribState));
  }
}

void dkCmdBufBindVtxBufferState(DkCmdBuf obj, DkVtxBufferState const buffers[], uint32_t numBuffers) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindVtxState);
  EmitWords(cmd, 2u * numBuffers);
  cmd->state.num_vtx_buf_states = std::min(numBuffers, kMaxVtxBuffers);
  if (buffers && cmd->state.num_vtx_buf_states) {
    std::memcpy(cmd->state.vtx_buf_states, buffers, cmd->state.num_vtx_buf_states * sizeof(DkVtxBufferState));
  }
}

void dkCmdBufBindVtxBuffers(DkCmdBuf obj, uint32_t firstId, DkBufExtents const buffers[], uint32_t numBuffers) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindVtxBuf);
  EmitWords(cmd, 6u * numBuffers);
  if (buffers) {
    for (uint32_t i = 0; i < numBuffers; ++i) {
      const uint32_t slot = firstId + i;
      if (slot < kMaxVtxBuffers) {
        cmd->state.vtx_bufs[slot] = buffers[i];
        if (buffers[i].size)
          cmd->state.vtx_buf_mask |= (1u << slot);
        else
          cmd->state.vtx_buf_mask &= ~(1u << slot);
      }
    }
  }
}

void dkCmdBufBindIdxBuffer(DkCmdBuf obj, DkIdxFormat format, DkGpuAddr address) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindVtxBuf);
  EmitWords(cmd, 4);
  cmd->state.idx_format = format;
  cmd->state.idx_addr = address;
}

void dkCmdBufSetViewports(DkCmdBuf obj, uint32_t firstId, DkViewport const viewports[], uint32_t numViewports) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kSetVpSc);
  EmitWords(cmd, 10u * numViewports);
  if (viewports) {
    const uint32_t end = std::min(firstId + numViewports, kMaxViewports);
    for (uint32_t i = firstId; i < end; ++i) cmd->state.viewports[i] = viewports[i - firstId];
    cmd->state.num_viewports = std::max(cmd->state.num_viewports, end);
  }
}

void dkCmdBufSetViewportSwizzles(DkCmdBuf obj, uint32_t, DkViewportSwizzle const*, uint32_t numSwizzles) {
  RecordCat(CmdCat::kSetVpSc);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2u * numSwizzles);
}

void dkCmdBufSetSubpixelPrecisionBias(DkCmdBuf obj, uint32_t, uint32_t) {
  RecordCat(CmdCat::kBindState);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2);
}

void dkCmdBufSetScissors(DkCmdBuf obj, uint32_t firstId, DkScissor const scissors[], uint32_t numScissors) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kSetVpSc);
  EmitWords(cmd, 4u * numScissors);
  if (scissors) {
    const uint32_t end = std::min(firstId + numScissors, kMaxScissors);
    for (uint32_t i = firstId; i < end; ++i) cmd->state.scissors[i] = scissors[i - firstId];
    cmd->state.num_scissors = std::max(cmd->state.num_scissors, end);
  }
}

void dkCmdBufSetDepthBias(DkCmdBuf obj, float constantFactor, float clamp, float slopeFactor) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 4);
  cmd->state.depth_bias_const = constantFactor;
  cmd->state.depth_bias_clamp = clamp;
  cmd->state.depth_bias_slope = slopeFactor;
}

void dkCmdBufSetPointSize(DkCmdBuf obj, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetLineWidth(DkCmdBuf obj, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetLineStipple(DkCmdBuf obj, bool, uint32_t, uint16_t) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetPolygonStipple(DkCmdBuf obj, uint32_t const[32]) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 34); }
void dkCmdBufSetConservativeRasterEnable(DkCmdBuf obj, bool) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetConservativeRasterDilate(DkCmdBuf obj, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetSampleMask(DkCmdBuf obj, uint32_t mask) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 2);
  cmd->state.sample_mask = mask;
}
void dkCmdBufSetCoverageModulationTable(DkCmdBuf obj, float const[16]) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 18); }
void dkCmdBufSetDepthBounds(DkCmdBuf obj, bool, float, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 4); }
void dkCmdBufSetAlphaRef(DkCmdBuf obj, float ref) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 2);
  cmd->state.alpha_ref = ref;
}

void dkCmdBufSetBlendConst(DkCmdBuf obj, float r, float g, float b, float a) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 5);
  cmd->state.blend_const[0] = r;
  cmd->state.blend_const[1] = g;
  cmd->state.blend_const[2] = b;
  cmd->state.blend_const[3] = a;
}

void dkCmdBufSetStencil(DkCmdBuf obj, DkFace face, uint8_t mask, uint8_t funcRef, uint8_t funcMask) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 4);
  if (face == DkFace_Front || face == DkFace_FrontAndBack) {
    cmd->state.stencil_mask[0] = mask;
    cmd->state.stencil_ref[0] = funcRef;
    cmd->state.stencil_func_mask[0] = funcMask;
  }
  if (face == DkFace_Back || face == DkFace_FrontAndBack) {
    cmd->state.stencil_mask[1] = mask;
    cmd->state.stencil_ref[1] = funcRef;
    cmd->state.stencil_func_mask[1] = funcMask;
  }
}

void dkCmdBufSetPrimitiveRestart(DkCmdBuf obj, bool enable, uint32_t index) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 3);
  cmd->state.prim_restart_en = enable;
  cmd->state.prim_restart_idx = index;
}

void dkCmdBufSetPatchSize(DkCmdBuf obj, uint32_t) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufSetTessOuterLevels(DkCmdBuf obj, float, float, float, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 5); }
void dkCmdBufSetTessInnerLevels(DkCmdBuf obj, float, float) { RecordCat(CmdCat::kBindState); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 3); }

void dkCmdBufSetTileSize(DkCmdBuf obj, uint32_t w, uint32_t h) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kBindState);
  EmitWords(cmd, 3);
  cmd->state.tile_w = w;
  cmd->state.tile_h = h;
}

void dkCmdBufTiledCacheOp(DkCmdBuf obj, DkTiledCacheOp op) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2);
  if (FILE* f = Traza()) std::fprintf(f, "TILED op %u tile %ux%u\n", uint32_t(op), reinterpret_cast<CmdBufImpl*>(obj)->state.tile_w, reinterpret_cast<CmdBufImpl*>(obj)->state.tile_h);
}

void dkCmdBufClearColor(DkCmdBuf obj, uint32_t targetId, uint32_t clearMask, const void* clearData) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kClearCopy);
  g_counters.clears++;
  EmitWords(cmd, 8, clearData, 16);
  if (g_digest_enabled) {
    uint64_t h = Mix64(targetId, clearMask);
    if (clearData) h = Mix64(h, HashBytes(clearData, 16));
    if (targetId < cmd->state.num_color) FoldTarget(h, cmd->state.color[targetId]);
    RecordSemanticOp(3, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "%s sc %u,%u+%ux%u\n", "  CLEARC", cmd->state.scissors[0].x, cmd->state.scissors[0].y, cmd->state.scissors[0].width, cmd->state.scissors[0].height);
}

void dkCmdBufClearDepthStencil(DkCmdBuf obj, bool clearDepth, float depthValue, uint8_t stencilMask,
                               uint8_t stencilValue) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kClearCopy);
  g_counters.clears++;
  EmitWords(cmd, 6);
  if (g_digest_enabled) {
    uint64_t h = Mix64(clearDepth ? 1 : 0, (uint64_t(stencilMask) << 8) | stencilValue);
    uint32_t db = 0;
    std::memcpy(&db, &depthValue, 4);
    h = Mix64(h, db);
    FoldTarget(h, cmd->state.depth);
    RecordSemanticOp(4, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "%s sc %u,%u+%ux%u\n", "  CLEARZ", cmd->state.scissors[0].x, cmd->state.scissors[0].y, cmd->state.scissors[0].width, cmd->state.scissors[0].height);
}

void dkCmdBufDiscardColor(DkCmdBuf obj, uint32_t) { RecordCat(CmdCat::kClearCopy); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufDiscardDepthStencil(DkCmdBuf obj) { RecordCat(CmdCat::kClearCopy); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }
void dkCmdBufResolveDepthValues(DkCmdBuf obj) { RecordCat(CmdCat::kClearCopy); EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 2); }

void dkCmdBufDraw(DkCmdBuf obj, DkPrimitive prim, uint32_t vertexCount, uint32_t instanceCount,
                  uint32_t firstVertex, uint32_t firstInstance) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kDraw);
  g_counters.draws++;
  EmitWords(cmd, 8);
  const uint64_t draw_idx = g_draw_count++;
  if (g_digest_enabled) {
    const bool perturb = (g_perturb != PerturbationKind::kNone && draw_idx == g_perturb_target_draw);
    uint64_t h = FoldPipelineState(cmd, true, perturb);
    h = Mix64(h, static_cast<uint64_t>(prim));
    h = Mix64(h, (uint64_t(vertexCount) << 32) | instanceCount);
    h = Mix64(h, (uint64_t(firstVertex) << 32) | firstInstance);
    RecordSemanticOp(1, h);
  }
  TrazaDibujo(cmd, "draw", prim, vertexCount);
}

void dkCmdBufDrawIndirect(DkCmdBuf obj, DkPrimitive prim, DkGpuAddr indirect) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kDraw);
  g_counters.draws++;
  EmitWords(cmd, 8);
  const uint64_t draw_idx = g_draw_count++;
  if (g_digest_enabled) {
    const bool perturb = (g_perturb != PerturbationKind::kNone && draw_idx == g_perturb_target_draw);
    uint64_t h = FoldPipelineState(cmd, true, perturb);
    h = Mix64(h, static_cast<uint64_t>(prim));
    h = Mix64(h, indirect);
    RecordSemanticOp(1, h);
  }
}

void dkCmdBufDrawIndexed(DkCmdBuf obj, DkPrimitive prim, uint32_t indexCount, uint32_t instanceCount,
                         uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kDraw);
  g_counters.draws_indexed++;
  EmitWords(cmd, 8);
  const uint64_t draw_idx = g_draw_count++;
  if (g_digest_enabled) {
    const bool perturb = (g_perturb != PerturbationKind::kNone && draw_idx == g_perturb_target_draw);
    uint64_t h = FoldPipelineState(cmd, true, perturb);
    h = Mix64(h, static_cast<uint64_t>(prim) | (uint64_t(cmd->state.idx_format) << 16));
    h = Mix64(h, (uint64_t(indexCount) << 32) | instanceCount);
    h = Mix64(h, (uint64_t(firstIndex) << 32) | uint32_t(vertexOffset));
    h = Mix64(h, firstInstance);
    RecordSemanticOp(2, h);
  }
  TrazaDibujo(cmd, "drawi", prim, indexCount);
}

void dkCmdBufDrawIndexedIndirect(DkCmdBuf obj, DkPrimitive prim, DkGpuAddr indirect) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kDraw);
  g_counters.draws_indexed++;
  EmitWords(cmd, 8);
  const uint64_t draw_idx = g_draw_count++;
  if (g_digest_enabled) {
    const bool perturb = (g_perturb != PerturbationKind::kNone && draw_idx == g_perturb_target_draw);
    uint64_t h = FoldPipelineState(cmd, true, perturb);
    h = Mix64(h, static_cast<uint64_t>(prim));
    h = Mix64(h, indirect);
    RecordSemanticOp(2, h);
  }
}

void dkCmdBufDispatchCompute(DkCmdBuf obj, uint32_t, uint32_t, uint32_t) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 8);
}

void dkCmdBufDispatchComputeIndirect(DkCmdBuf obj, DkGpuAddr) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 8);
}

void dkCmdBufPushConstants(DkCmdBuf obj, DkGpuAddr uboAddr, uint32_t uboSize, uint32_t offset, uint32_t size,
                           const void* data) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kPushConst);
  g_counters.push_const_bytes += size;
  const uint32_t words = 6u + ((size + 3u) >> 2);
  EmitWords(cmd, words, data, size);
  if (data && size > 0) {
    if (void* cpu = TranslateGpuAddr(cmd->device, uboAddr + offset, size)) {
      std::memcpy(cpu, data, size);
    }
    if (g_digest_enabled) {
      auto& mir = g_ubo_mirrors[uboAddr];
      const uint32_t need = std::max<uint32_t>(uboSize, offset + size);
      if (mir.size() < need) mir.resize(need, 0);
      std::memcpy(mir.data() + offset, data, size);
    }
  }
}

void dkCmdBufPushData(DkCmdBuf obj, DkGpuAddr addr, const void* data, uint32_t size) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kPushConst);
  g_counters.push_const_bytes += size;
  EmitWords(cmd, 6u + ((size + 3u) >> 2), data, size);
  if (data && size > 0) {
    if (void* cpu = TranslateGpuAddr(cmd->device, addr, size)) {
      std::memcpy(cpu, data, size);
    }
  }
}

void dkCmdBufCopyBuffer(DkCmdBuf obj, DkGpuAddr, DkGpuAddr, uint32_t) {
  RecordCat(CmdCat::kClearCopy);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 8);
}

void dkCmdBufCopyImage(DkCmdBuf obj, DkImageView const* srcView, DkImageRect const* srcRect,
                       DkImageView const* dstView, DkImageRect const* dstRect, uint32_t flags) {
  RecordCat(CmdCat::kClearCopy);
  g_counters.copies++;
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 12);
  if (g_digest_enabled) {
    uint64_t h = flags;
    BoundTarget s, d;
    FillTargetFromView(s, srcView);
    FillTargetFromView(d, dstView);
    FoldTarget(h, s);
    FoldTarget(h, d);
    if (srcRect) h = Mix64(h, HashBytes(srcRect, sizeof(*srcRect)));
    if (dstRect) h = Mix64(h, HashBytes(dstRect, sizeof(*dstRect)));
    RecordSemanticOp(5, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "COPYIMAGE %ux%u\n", srcRect->width, srcRect->height);
}

void dkCmdBufBlitImage(DkCmdBuf obj, DkImageView const* srcView, DkImageRect const* srcRect,
                       DkImageView const* dstView, DkImageRect const* dstRect, uint32_t flags, uint32_t factor) {
  RecordCat(CmdCat::kClearCopy);
  g_counters.copies++;
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 14);
  if (g_digest_enabled) {
    uint64_t h = (uint64_t(flags) << 32) | factor;
    BoundTarget s, d;
    FillTargetFromView(s, srcView);
    FillTargetFromView(d, dstView);
    FoldTarget(h, s);
    FoldTarget(h, d);
    if (srcRect) h = Mix64(h, HashBytes(srcRect, sizeof(*srcRect)));
    if (dstRect) h = Mix64(h, HashBytes(dstRect, sizeof(*dstRect)));
    RecordSemanticOp(6, h);
  }
}

void dkCmdBufResolveImage(DkCmdBuf obj, DkImageView const*, DkImageView const*) {
  RecordCat(CmdCat::kClearCopy);
  g_counters.copies++;
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 10);
}

void dkCmdBufCopyBufferToImage(DkCmdBuf obj, DkCopyBuf const*, DkImageView const* dstView,
                               DkImageRect const* dstRect, uint32_t flags) {
  RecordCat(CmdCat::kClearCopy);
  g_counters.copies++;
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 10);
  if (g_digest_enabled) {
    uint64_t h = flags;
    BoundTarget d;
    FillTargetFromView(d, dstView);
    FoldTarget(h, d);
    if (dstRect) h = Mix64(h, HashBytes(dstRect, sizeof(*dstRect)));
    RecordSemanticOp(5, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "UPLOAD %ux%u\n", dstRect->width, dstRect->height);
}

void dkCmdBufCopyImageToBuffer(DkCmdBuf obj, DkImageView const* srcView, DkImageRect const* srcRect,
                               DkCopyBuf const*, uint32_t flags) {
  RecordCat(CmdCat::kClearCopy);
  g_counters.copies++;
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 10);
  if (g_digest_enabled) {
    uint64_t h = flags;
    BoundTarget s;
    FillTargetFromView(s, srcView);
    FoldTarget(h, s);
    if (srcRect) h = Mix64(h, HashBytes(srcRect, sizeof(*srcRect)));
    RecordSemanticOp(5, h);
  }
  if (FILE* f = Traza()) std::fprintf(f, "READBACK %ux%u\n", srcRect->width, srcRect->height);
}

void dkCmdBufReportCounter(DkCmdBuf obj, DkCounter, DkGpuAddr addr) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kOther);
  EmitWords(cmd, 6);
  // Write a deterministic non-zero sample counter value if backed by CPU memory (for occlusion queries).
  if (uint64_t* ptr = static_cast<uint64_t*>(TranslateGpuAddr(cmd->device, addr, 16))) {
    ptr[0] = 100;
    ptr[1] = 1;
  }
}

void dkCmdBufReportValue(DkCmdBuf obj, uint32_t value, DkGpuAddr addr) {
  auto* cmd = reinterpret_cast<CmdBufImpl*>(obj);
  RecordCat(CmdCat::kOther);
  EmitWords(cmd, 4);
  if (uint32_t* ptr = static_cast<uint32_t*>(TranslateGpuAddr(cmd->device, addr, 4))) {
    *ptr = value;
  }
}

void dkCmdBufResetCounter(DkCmdBuf obj, DkCounter) {
  RecordCat(CmdCat::kOther);
  EmitWords(reinterpret_cast<CmdBufImpl*>(obj), 3);
}

DkQueue dkQueueCreate(DkQueueMaker const* maker) {
  auto* q = new QueueImpl();
  if (maker) {
    q->device = reinterpret_cast<DeviceImpl*>(maker->device);
    q->flags = maker->flags;
  }
  return reinterpret_cast<DkQueue>(q);
}

void dkQueueDestroy(DkQueue obj) { delete reinterpret_cast<QueueImpl*>(obj); }
bool dkQueueIsInErrorState(DkQueue obj) { return obj ? reinterpret_cast<QueueImpl*>(obj)->error : false; }
void dkQueueWaitFence(DkQueue, DkFence*) {}
void dkQueueSignalFence(DkQueue, DkFence*, bool) {}

void dkQueueSubmitCommands(DkQueue, DkCmdList) {
  g_counters.queue_submits++;
  if (FILE* f = Traza()) std::fprintf(f, "SUBMIT\n");
}

void dkQueueFlush(DkQueue) {
  g_counters.queue_flushes++;
}

void dkQueueWaitIdle(DkQueue) {}

int dkQueueAcquireImage(DkQueue, DkSwapchain swapchain) {
  auto* sc = reinterpret_cast<SwapchainImpl*>(swapchain);
  if (!sc || !sc->num_images) return 0;
  const int slot = sc->next_slot;
  sc->next_slot = (sc->next_slot + 1) % int(sc->num_images);
  return slot;
}

void dkQueuePresentImage(DkQueue, DkSwapchain, int) {}

void dkShaderInitialize(DkShader* obj, DkShaderMaker const* maker) {
  static_assert(sizeof(ShaderMeta) <= sizeof(DkShader), "ShaderMeta must fit in DkShader");
  std::memset(obj, 0, sizeof(*obj));
  if (!obj || !maker) return;
  auto* meta = reinterpret_cast<ShaderMeta*>(obj);
  meta->code_addr = dkMemBlockGetGpuAddr(maker->codeMem) + maker->codeOffset;
  meta->control = maker->control;
  meta->program_id = maker->programId;
  meta->stage = DkStage_Vertex;
  meta->valid = (maker->control != nullptr && maker->codeMem != nullptr);
  if (maker->control) {
    uint32_t hdr[6] = {};
    std::memcpy(hdr, maker->control, sizeof(hdr));
    if (hdr[0] == 0x48534B44u && hdr[2] >= 24 && hdr[2] <= 65536) {
      meta->control_hash = uint32_t(HashBytes(maker->control, hdr[2], 0x514AD));
    } else {
      meta->control_hash = uint32_t(HashBytes(maker->control, 24, 0x514AD));
    }
    if (hdr[4] >= 24 && hdr[4] + 4 <= hdr[2]) {
      uint32_t st = 0;
      std::memcpy(&st, static_cast<const uint8_t*>(maker->control) + hdr[4], 4);
      meta->stage = static_cast<DkStage>(st <= 5 ? st : 0);
    }
  }
}

bool dkShaderIsValid(DkShader const* obj) {
  if (!obj) return false;
  return reinterpret_cast<const ShaderMeta*>(obj)->valid;
}

DkStage dkShaderGetStage(DkShader const* obj) {
  if (!obj) return DkStage_Vertex;
  return reinterpret_cast<const ShaderMeta*>(obj)->stage;
}

void dkImageLayoutInitialize(DkImageLayout* obj, DkImageLayoutMaker const* maker) {
  static_assert(sizeof(ImageMeta) <= sizeof(DkImageLayout), "ImageMeta must fit in DkImageLayout");
  std::memset(obj, 0, sizeof(*obj));
  if (!obj || !maker) return;
  auto* meta = reinterpret_cast<ImageMeta*>(obj);
  meta->format = maker->format;
  meta->type = maker->type;
  meta->flags = maker->flags;
  meta->dims[0] = std::max(1u, maker->dimensions[0]);
  meta->dims[1] = std::max(1u, maker->dimensions[1]);
  meta->dims[2] = std::max(1u, maker->dimensions[2]);
  meta->mip_levels = std::max(1u, maker->mipLevels);
  meta->ms_mode = maker->msMode;
  const uint32_t bpp = CalcBytesPerPixel(maker->format);
  uint64_t total = 0;
  uint32_t w = meta->dims[0], h = meta->dims[1], d = meta->dims[2];
  const uint32_t layers = (maker->type == DkImageType_Cubemap || maker->type == DkImageType_CubemapArray)
                              ? std::max(6u, d)
                              : (maker->type == DkImageType_2DArray ? d : 1u);
  const uint32_t depth = (maker->type == DkImageType_3D) ? d : 1u;
  for (uint32_t m = 0; m < meta->mip_levels; ++m) {
    uint64_t lvl = 0;
    if (IsBlockCompressed(maker->format)) {
      lvl = uint64_t((w + 3) / 4) * uint64_t((h + 3) / 4) * bpp * depth;
    } else {
      lvl = uint64_t(w) * uint64_t(h) * bpp * depth;
    }
    total += AlignUp(lvl, 256);
    w = std::max(1u, w >> 1);
    h = std::max(1u, h >> 1);
  }
  total *= layers;
  meta->alignment = 512;
  meta->byte_size = AlignUp(std::max<uint64_t>(total, 512), meta->alignment);
}

uint64_t dkImageLayoutGetSize(DkImageLayout const* obj) {
  return obj ? reinterpret_cast<const ImageMeta*>(obj)->byte_size : 0;
}

uint32_t dkImageLayoutGetAlignment(DkImageLayout const* obj) {
  return obj ? reinterpret_cast<const ImageMeta*>(obj)->alignment : 512;
}

void dkImageInitialize(DkImage* obj, DkImageLayout const* layout, DkMemBlock memBlock, uint32_t offset) {
  static_assert(sizeof(ImageMeta) <= sizeof(DkImage), "ImageMeta must fit in DkImage");
  if (!obj) return;
  if (layout) {
    std::memcpy(obj, layout, sizeof(ImageMeta));
  } else {
    std::memset(obj, 0, sizeof(*obj));
  }
  auto* meta = reinterpret_cast<ImageMeta*>(obj);
  meta->gpu_addr = memBlock ? (dkMemBlockGetGpuAddr(memBlock) + offset) : 0;
}

DkGpuAddr dkImageGetGpuAddr(DkImage const* obj) {
  return obj ? reinterpret_cast<const ImageMeta*>(obj)->gpu_addr : 0;
}

void dkImageDescriptorInitialize(DkImageDescriptor* obj, DkImageView const* view, bool usesLoadOrStore, bool decayMS) {
  if (!obj) return;
  std::memset(obj, 0, sizeof(*obj));
  uint32_t words[8] = {};
  if (view && view->pImage) {
    const auto* meta = reinterpret_cast<const ImageMeta*>(view->pImage);
    words[0] = uint32_t(meta->gpu_addr & 0xFFFFFFFFu);
    words[1] = uint32_t(meta->gpu_addr >> 32);
    words[2] = uint32_t(view->format != DkImageFormat_None ? view->format : meta->format) |
               (uint32_t(view->type != DkImageType_None ? view->type : meta->type) << 16);
    words[3] = (meta->dims[0] & 0xFFFFu) | ((meta->dims[1] & 0xFFFFu) << 16);
    words[4] = (meta->dims[2] & 0xFFFFu) | ((view->mipLevelOffset & 0xFFu) << 16) | ((view->mipLevelCount & 0xFFu) << 24);
    words[5] = (view->layerOffset & 0xFFFFu) | ((view->layerCount & 0xFFFFu) << 16);
    words[6] = uint32_t(view->swizzle[0]) | (uint32_t(view->swizzle[1]) << 4) | (uint32_t(view->swizzle[2]) << 8) |
               (uint32_t(view->swizzle[3]) << 12) | (usesLoadOrStore ? (1u << 16) : 0) | (decayMS ? (1u << 17) : 0);
  }
  std::memcpy(obj, words, std::min(sizeof(words), sizeof(*obj)));
}

void dkSamplerDescriptorInitialize(DkSamplerDescriptor* obj, DkSampler const* sampler) {
  if (!obj) return;
  std::memset(obj, 0, sizeof(*obj));
  if (sampler) {
    std::memcpy(obj, sampler, std::min(sizeof(*sampler), sizeof(*obj)));
  }
}

void dkMultisampleStateSetLocations(DkMultisampleState*, DkSampleLocation const*, uint32_t) {}

DkSwapchain dkSwapchainCreate(DkSwapchainMaker const* maker) {
  auto* sc = new SwapchainImpl();
  if (maker) {
    sc->device = reinterpret_cast<DeviceImpl*>(maker->device);
    sc->num_images = maker->numImages;
  }
  return reinterpret_cast<DkSwapchain>(sc);
}

void dkSwapchainDestroy(DkSwapchain obj) { delete reinterpret_cast<SwapchainImpl*>(obj); }

void dkSwapchainAcquireImage(DkSwapchain obj, int* imageSlot, DkFence*) {
  auto* sc = reinterpret_cast<SwapchainImpl*>(obj);
  if (imageSlot && sc && sc->num_images) {
    *imageSlot = sc->next_slot;
    sc->next_slot = (sc->next_slot + 1) % int(sc->num_images);
  }
}

void dkSwapchainSetCrop(DkSwapchain, int32_t, int32_t, int32_t, int32_t) {}

void dkSwapchainSetSwapInterval(DkSwapchain obj, uint32_t interval) {
  if (obj) reinterpret_cast<SwapchainImpl*>(obj)->interval = interval;
}

}  // extern "C"
