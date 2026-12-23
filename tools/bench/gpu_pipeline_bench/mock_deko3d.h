// Mock deko3d 0.5.0 public inspection, architecture-invariant counters, and canonical semantic digest API.
// Uses the real /opt/devkitpro/libnx/include/deko3d.h header directly (100% ABI parity).
#pragma once

#include <deko3d.h>

#include <cstdint>
#include <string>
#include <vector>

namespace fh1::bench {

enum class CmdCat : uint32_t {
  kDraw = 0,
  kBarrier,
  kBindShader,
  kBindTexture,
  kBindVtxBuf,
  kBindVtxState,
  kBindState,
  kPushConst,
  kBindUbo,
  kBindRt,
  kSetVpSc,
  kClearCopy,
  kOther,
  kCount
};

const char* CmdCatName(CmdCat c);

struct FrameCounters {
  uint64_t cmd_calls[static_cast<size_t>(CmdCat::kCount)] = {};
  uint64_t draws = 0;
  uint64_t draws_indexed = 0;
  uint64_t clears = 0;
  uint64_t copies = 0;
  uint64_t barriers = 0;
  uint64_t cmdbuf_bytes = 0;
  uint64_t add_mem_calls = 0;
  uint64_t flush_cache_calls = 0;
  uint64_t flush_cache_bytes = 0;
  uint64_t push_const_bytes = 0;
  uint64_t queue_submits = 0;
  uint64_t queue_flushes = 0;
  uint64_t descriptor_binds = 0;
  uint64_t semantic_ops = 0;

  uint64_t TotalCmdCalls() const {
    uint64_t sum = 0;
    for (uint64_t v : cmd_calls) sum += v;
    return sum;
  }

  FrameCounters& operator+=(const FrameCounters& o) {
    for (size_t i = 0; i < static_cast<size_t>(CmdCat::kCount); ++i) cmd_calls[i] += o.cmd_calls[i];
    draws += o.draws;
    draws_indexed += o.draws_indexed;
    clears += o.clears;
    copies += o.copies;
    barriers += o.barriers;
    cmdbuf_bytes += o.cmdbuf_bytes;
    add_mem_calls += o.add_mem_calls;
    flush_cache_calls += o.flush_cache_calls;
    flush_cache_bytes += o.flush_cache_bytes;
    push_const_bytes += o.push_const_bytes;
    queue_submits += o.queue_submits;
    queue_flushes += o.queue_flushes;
    descriptor_binds += o.descriptor_binds;
    semantic_ops += o.semantic_ops;
    return *this;
  }
};

struct SemanticOpDigest {
  uint32_t op_index = 0;
  uint8_t op_kind = 0;  // 1=Draw, 2=DrawIndexed, 3=ClearColor, 4=ClearDS, 5=Copy, 6=Blit, 7=Barrier
  uint64_t digest = 0;
};

struct FrameDigest {
  uint64_t frame_hash = 0;
  uint64_t op_count = 0;
  uint64_t draw_count = 0;
  std::vector<SemanticOpDigest> ops;  // populated when detailed trace requested
};

// Self-test perturbation modes injected inside mock_deko3d.cpp at a target draw index.
enum class PerturbationKind : uint32_t {
  kNone = 0,
  kFloatConstLsb,
  kBlendStateBit,
  kTextureHandleSwap,
};

struct MockDeko3dState {
  // Reset counters & running semantic digest at start of a frame.
  static void BeginFrame(bool capture_op_trace = false);
  // Finalize & retrieve counters and digest for the current frame.
  static FrameCounters GetFrameCounters();
  static FrameDigest GetFrameDigest();
  // Enable/disable semantic digest computation (on during verification/golden, optional during pure timing).
  static void SetDigestEnabled(bool enabled);
  static bool DigestEnabled();
  // Inject a perturbation for --self-test-verifier.
  static void SetPerturbation(PerturbationKind kind, uint32_t target_draw_index = 0);
  static uint64_t PerturbationHits();
  // Global reset for clean runs.
  static void ResetAll();
};

}  // namespace fh1::bench
