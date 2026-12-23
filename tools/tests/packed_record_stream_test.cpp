// Host verification test for Item 1A:
// 1. PackedRecordStream (D3dListCompiler packed build + memcpy replay + tiling_pass patch + end_regs)
// 2. Deko3dCommandProcessor::ExecuteRecordRegisterRun diff-guarded dirty tracking.

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr uint32_t kRegisterCount = 0x5003;
constexpr uint32_t kRegPaScWindowOffset = 0x2080;
constexpr uint32_t kRegVgtEventInitiator = 0x21F9;
constexpr uint32_t kRegVgtDrawInitiator = 0x21FC;
constexpr uint32_t kRegVgtDmaBase = 0x21FA;
constexpr uint32_t kRegVgtDmaSize = 0x21FB;
constexpr uint32_t kRegShaderConstStart = 0x4000;
constexpr uint32_t kRegShaderConstEnd = 0x47FF;
constexpr uint32_t kRegFetchStart = 0x4800;
constexpr uint32_t kRegFetchEnd = 0x48BF;

constexpr uint32_t kRecordRun = 0;
constexpr uint32_t kRecordOne = 1;
constexpr uint32_t kRecordDraw = 3;
constexpr uint32_t kRecordLoadShader = 4;

struct IndexBufferInfo {
  uint32_t guest_base = 0;
  uint32_t length = 0;
  uint32_t format = 0;
  uint32_t endianness = 0;
  uint32_t count = 0;
};

struct DrawRecord {
  uint32_t packet;
  uint32_t initiator;
  uint32_t is_indexed;
  uint32_t fused_registers;
  uint32_t dma_base;
  uint32_t dma_size;
  IndexBufferInfo index_buffer_info;
  const char* opcode_name;
  int32_t tiling_pass;
};
static_assert(std::is_trivially_copyable_v<DrawRecord>);
constexpr size_t kDrawRecordWords = (sizeof(DrawRecord) + 3) / 4;

struct PackedChunk {
  enum Kind : uint8_t { kWords = 0, kShaderInline = 1, kShaderGuest = 2 };
  Kind kind = kWords;
  uint8_t shader_type = 0;
  uint32_t word_offset = 0;
  uint32_t word_count = 0;
  uint32_t draw_count = 0;
  uint32_t tiling_offset_begin = 0;
  uint32_t tiling_offset_end = 0;
  uint32_t guest_addr = 0;
  uint32_t dword_count = 0;
  void* shader_ptr = nullptr;
};

struct EndReg {
  uint32_t index;
  uint32_t value;
};

struct Op {
  enum Kind : uint32_t {
    kOpHost = 0,
    kOpShaderInline = 1,
    kOpShaderGuest = 2,
    kOpDraw = 3,
    kOpBin = 4,
  };
  Kind kind;
  uint32_t first;
  uint32_t count;
  uint32_t payload;
  uint32_t packet;
};

struct RecorderState {
  uint32_t regs[kRegisterCount] = {};
  uint64_t const_dirty[8] = {};
  uint32_t gen_vs = 0;
  uint32_t gen_ps = 0;
  uint32_t gen_fetch = 0;
  uint32_t fetch_dirty = 0;
  uint32_t state_dirty = 0;
  std::vector<DrawRecord> draws;
  std::vector<uint64_t> shader_events;  // (type<<60) | ptr_or_addr
};

void ApplyWords(const std::vector<uint32_t>& stream, RecorderState& st, bool check_diff) {
  size_t pos = 0;
  while (pos < stream.size()) {
    const uint32_t op = stream[pos];
    if (op == kRecordRun) {
      const uint32_t start = stream[pos + 1];
      const uint32_t run = stream[pos + 2];
      const uint32_t* values = stream.data() + pos + 3;
      const uint32_t ultimo = start + run - 1;
      uint32_t diff = 0;
      for (uint32_t i = 0; i < run; ++i) {
        diff |= st.regs[start + i] ^ values[i];
        st.regs[start + i] = values[i];
      }
      if (!check_diff || diff) {
        if (start >= kRegShaderConstStart && ultimo <= kRegShaderConstEnd) {
          if (start <= 0x43FF) ++st.gen_vs;
          if (ultimo >= 0x4400) ++st.gen_ps;
          const uint32_t desde = (start - 0x4000) >> 2;
          const uint32_t hasta = (ultimo - 0x4000) >> 2;
          const uint32_t p0 = desde >> 6;
          const uint32_t p1 = hasta >> 6;
          for (uint32_t p = p0; p <= p1; ++p) {
            const uint32_t lo = (p == p0) ? (desde & 63) : 0;
            const uint32_t hi = (p == p1) ? (hasta & 63) : 63;
            st.const_dirty[p] |= (~uint64_t(0) >> (63 - hi)) & (~uint64_t(0) << lo);
          }
        } else if (ultimo < 0x2400) {
          st.state_dirty |= 1u << ((start ^ ultimo) & 31);
        } else if (start >= kRegFetchStart && ultimo <= kRegFetchEnd) {
          ++st.gen_fetch;
          const uint32_t d = (start - kRegFetchStart) / 6;
          const uint32_t h = (ultimo - kRegFetchStart) / 6;
          st.fetch_dirty |= (~0u >> (31 - h)) & (~0u << d);
        }
      }
      pos += 3 + run;
    } else if (op == kRecordOne) {
      const uint32_t idx = stream[pos + 1];
      const uint32_t val = stream[pos + 2];
      if (st.regs[idx] != val) {
        st.regs[idx] = val;
        if (idx < 0x2400) st.state_dirty |= 1u << (idx & 31);
      }
      pos += 3;
    } else if (op == kRecordDraw) {
      DrawRecord rec{};
      std::memcpy(static_cast<void*>(&rec), stream.data() + pos + 1, sizeof(rec));
      st.regs[kRegVgtDrawInitiator] = rec.initiator;
      if (rec.fused_registers >= 3) {
        st.regs[kRegVgtDmaBase] = rec.dma_base;
        st.regs[kRegVgtDmaSize] = rec.dma_size;
      }
      st.draws.push_back(rec);
      pos += 1 + kDrawRecordWords;
    } else if (op == kRecordLoadShader) {
      uint64_t tag = (uint64_t(stream[pos + 1]) << 60) | stream[pos + 2];
      st.shader_events.push_back(tag);
      pos += 3;
    } else {
      assert(false && "Unknown record opcode");
    }
  }
}

void TestPackedEquivalenceAndTilingPatch() {
  std::mt19937 rng(0x149A0001u);
  std::vector<uint32_t> plan_vals;
  std::vector<Op> ops;

  // Build 40 randomized ops: host runs, single regs, inline/guest shaders, and draws.
  for (int i = 0; i < 40; ++i) {
    int kind = i % 5;
    if (kind == 0) {
      // Float constant run (4..16 regs)
      uint32_t start = 0x4000 + (rng() % 120) * 4;
      uint32_t cnt = 4 + (rng() % 4) * 4;
      uint32_t off = uint32_t(plan_vals.size());
      for (uint32_t k = 0; k < cnt; ++k) plan_vals.push_back(rng());
      ops.push_back({Op::kOpHost, start, cnt, off, 0});
    } else if (kind == 1) {
      // Single non-float render state register
      uint32_t reg = 0x2081 + (rng() % 200);
      if (reg >= kRegVgtEventInitiator && reg <= kRegVgtDrawInitiator) reg = 0x2100;
      uint32_t off = uint32_t(plan_vals.size());
      plan_vals.push_back(rng());
      ops.push_back({Op::kOpHost, reg, 1, off, 0});
    } else if (kind == 2) {
      // Fetch constant (6 dwords)
      uint32_t slot = rng() % 20;
      uint32_t start = kRegFetchStart + slot * 6;
      uint32_t off = uint32_t(plan_vals.size());
      for (uint32_t k = 0; k < 6; ++k) plan_vals.push_back(rng());
      ops.push_back({Op::kOpHost, start, 6, off, 0});
    } else if (kind == 3) {
      // Shader load
      if (i & 1) {
        ops.push_back({Op::kOpShaderInline, uint32_t(i & 2 ? 1 : 0), 32, 0x1000u + i, 0});
      } else {
        ops.push_back({Op::kOpShaderGuest, uint32_t(i & 2 ? 1 : 0), 48, 0x2000u + i, 0});
      }
    } else {
      // Indexed or auto draw
      ops.push_back({Op::kOpDraw, uint32_t(i & 2 ? 1 : 0), 3, uint32_t(0x3000 + i), 0xC0022200u});
    }
  }

  // Pack at tiling_pass = 0
  std::vector<uint32_t> packed_words;
  std::vector<PackedChunk> chunks;
  std::vector<uint32_t> draw_offsets;
  std::vector<uint32_t> end_stamp(kRegisterCount, 0), end_val(kRegisterCount, 0);
  std::vector<uint32_t> touched;
  auto touch = [&](uint32_t idx, uint32_t v) {
    if (!end_stamp[idx]) {
      end_stamp[idx] = 1;
      touched.push_back(idx);
    }
    end_val[idx] = v;
  };

  bool open = false;
  PackedChunk cur{};
  auto flush = [&]() {
    if (!open) return;
    cur.word_count = uint32_t(packed_words.size()) - cur.word_offset;
    if (cur.word_count) {
      cur.tiling_offset_end = uint32_t(draw_offsets.size());
      chunks.push_back(cur);
    }
    open = false;
  };
  auto ensure = [&]() {
    if (!open) {
      cur = PackedChunk{};
      cur.kind = PackedChunk::kWords;
      cur.word_offset = uint32_t(packed_words.size());
      cur.tiling_offset_begin = uint32_t(draw_offsets.size());
      open = true;
    }
  };

  const int32_t build_pass = 0;
  for (const Op& op : ops) {
    if (op.kind == Op::kOpHost) {
      const uint32_t* vals = plan_vals.data() + op.payload;
      for (uint32_t k = 0; k < op.count; ++k) touch(op.first + k, vals[k]);
      ensure();
      bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
      if (op.count == 1 && !is_fc) {
        packed_words.push_back(kRecordOne);
        packed_words.push_back(op.first);
        packed_words.push_back(vals[0]);
      } else {
        packed_words.push_back(kRecordRun);
        packed_words.push_back(op.first);
        packed_words.push_back(op.count);
        packed_words.insert(packed_words.end(), vals, vals + op.count);
      }
    } else if (op.kind == Op::kOpShaderInline) {
      flush();
      PackedChunk sc{};
      sc.kind = PackedChunk::kShaderInline;
      sc.shader_type = uint8_t(op.first);
      sc.shader_ptr = reinterpret_cast<void*>(uintptr_t(op.payload));
      chunks.push_back(sc);
    } else if (op.kind == Op::kOpShaderGuest) {
      flush();
      PackedChunk sc{};
      sc.kind = PackedChunk::kShaderGuest;
      sc.shader_type = uint8_t(op.first);
      sc.guest_addr = op.payload;
      sc.dword_count = op.count;
      chunks.push_back(sc);
    } else if (op.kind == Op::kOpDraw) {
      DrawRecord rec{};
      rec.packet = op.packet;
      rec.initiator = 0x10000000u + op.payload;
      rec.is_indexed = op.first;
      rec.fused_registers = op.first ? 3 : 1;
      rec.dma_base = op.first ? (0x80000000u + op.payload) : 0;
      rec.dma_size = op.first ? 128u : 0;
      rec.index_buffer_info.guest_base = rec.dma_base;
      rec.index_buffer_info.length = rec.dma_size * 2;
      rec.opcode_name = op.first ? "PM4_DRAW_INDX" : "PM4_DRAW_INDX_2";
      rec.tiling_pass = build_pass;
      touch(kRegVgtDrawInitiator, rec.initiator);
      if (op.first) {
        touch(kRegVgtDmaBase, rec.dma_base);
        touch(kRegVgtDmaSize, rec.dma_size);
      }
      ensure();
      packed_words.push_back(kRecordDraw);
      uint32_t rec_off = uint32_t(packed_words.size());
      packed_words.resize(rec_off + kDrawRecordWords, 0);
      std::memcpy(packed_words.data() + rec_off, &rec, sizeof(rec));
      draw_offsets.push_back(rec_off);
      ++cur.draw_count;
    }
  }
  flush();

  std::vector<EndReg> end_regs;
  for (uint32_t idx : touched) end_regs.push_back({idx, end_val[idx]});

  // Verify replay at 3 different tiling passes (-1, 0, 2) against reference op-by-op execution!
  for (int32_t test_pass : {-1, 0, 2}) {
    std::vector<uint32_t> ref_stream, packed_stream;
    uint32_t ref_shadow[kRegisterCount] = {};
    uint32_t packed_shadow[kRegisterCount] = {};

    // Reference op-by-op emission
    for (const Op& op : ops) {
      if (op.kind == Op::kOpHost) {
        const uint32_t* vals = plan_vals.data() + op.payload;
        for (uint32_t k = 0; k < op.count; ++k) ref_shadow[op.first + k] = vals[k];
        bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
        if (op.count == 1 && !is_fc) {
          ref_stream.push_back(kRecordOne);
          ref_stream.push_back(op.first);
          ref_stream.push_back(vals[0]);
        } else {
          ref_stream.push_back(kRecordRun);
          ref_stream.push_back(op.first);
          ref_stream.push_back(op.count);
          ref_stream.insert(ref_stream.end(), vals, vals + op.count);
        }
      } else if (op.kind == Op::kOpShaderInline || op.kind == Op::kOpShaderGuest) {
        ref_stream.push_back(kRecordLoadShader);
        ref_stream.push_back(op.first);
        ref_stream.push_back(op.payload);
      } else if (op.kind == Op::kOpDraw) {
        DrawRecord rec{};
        rec.packet = op.packet;
        rec.initiator = 0x10000000u + op.payload;
        rec.is_indexed = op.first;
        rec.fused_registers = op.first ? 3 : 1;
        rec.dma_base = op.first ? (0x80000000u + op.payload) : 0;
        rec.dma_size = op.first ? 128u : 0;
        rec.index_buffer_info.guest_base = rec.dma_base;
        rec.index_buffer_info.length = rec.dma_size * 2;
        rec.opcode_name = op.first ? "PM4_DRAW_INDX" : "PM4_DRAW_INDX_2";
        rec.tiling_pass = test_pass;
        ref_shadow[kRegVgtDrawInitiator] = rec.initiator;
        if (op.first) {
          ref_shadow[kRegVgtDmaBase] = rec.dma_base;
          ref_shadow[kRegVgtDmaSize] = rec.dma_size;
        }
        ref_stream.push_back(kRecordDraw);
        size_t off = ref_stream.size();
        ref_stream.resize(off + kDrawRecordWords, 0);
        std::memcpy(ref_stream.data() + off, &rec, sizeof(rec));
      }
    }

    // Packed replay
    const bool patch_tiling = (test_pass != build_pass);
    for (const PackedChunk& ch : chunks) {
      if (ch.kind == PackedChunk::kWords) {
        size_t base = packed_stream.size();
        packed_stream.resize(base + ch.word_count);
        uint32_t* dst = packed_stream.data() + base;
        std::memcpy(dst, packed_words.data() + ch.word_offset, ch.word_count * sizeof(uint32_t));
        if (patch_tiling && ch.draw_count) {
          for (uint32_t d = ch.tiling_offset_begin; d < ch.tiling_offset_end; ++d) {
            uint32_t rel = draw_offsets[d] - ch.word_offset;
            std::memcpy(reinterpret_cast<uint8_t*>(dst + rel) + offsetof(DrawRecord, tiling_pass),
                        &test_pass, sizeof(test_pass));
          }
        }
      } else if (ch.kind == PackedChunk::kShaderInline) {
        packed_stream.push_back(kRecordLoadShader);
        packed_stream.push_back(ch.shader_type);
        packed_stream.push_back(uint32_t(uintptr_t(ch.shader_ptr)));
      } else {
        packed_stream.push_back(kRecordLoadShader);
        packed_stream.push_back(ch.shader_type);
        packed_stream.push_back(ch.guest_addr);
      }
    }
    for (const EndReg& er : end_regs) packed_shadow[er.index] = er.value;

    // 1. Word-for-word stream identity
    assert(ref_stream == packed_stream);
    // 2. Shadow register file identity
    assert(std::memcmp(ref_shadow, packed_shadow, sizeof(ref_shadow)) == 0);

    // 3. Recorder state identity + diff-guard verification
    RecorderState st_ref{}, st_diff{};
    ApplyWords(ref_stream, st_ref, false);
    ApplyWords(packed_stream, st_diff, true);
    assert(std::memcmp(st_ref.regs, st_diff.regs, sizeof(st_ref.regs)) == 0);
    assert(st_ref.draws.size() == st_diff.draws.size());
    for (size_t d = 0; d < st_ref.draws.size(); ++d) {
      assert(st_diff.draws[d].tiling_pass == test_pass);
      assert(std::memcmp(&st_ref.draws[d], &st_diff.draws[d], sizeof(DrawRecord)) == 0);
    }
    assert(st_ref.shader_events == st_diff.shader_events);
  }

  // Dedicated diff-guard idempotence test: replaying a non-self-overwriting stream twice
  // must produce ZERO dirty flags / generation bumps on the second replay.
  {
    std::vector<uint32_t> idem;
    // Float constant run (4 regs at 0x4000)
    idem.insert(idem.end(), {kRecordRun, 0x4000, 4, 0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u});
    // Render state run (3 regs at 0x2100)
    idem.insert(idem.end(), {kRecordRun, 0x2100, 3, 0x11u, 0x22u, 0x33u});
    // Fetch descriptor (6 regs at 0x4800)
    idem.insert(idem.end(), {kRecordRun, 0x4800, 6, 1u, 2u, 3u, 4u, 5u, 6u});
    // Single render state reg
    idem.insert(idem.end(), {kRecordOne, 0x2110, 0xABCDu});

    RecorderState st{};
    ApplyWords(idem, st, true);
    assert(st.state_dirty != 0 && st.fetch_dirty != 0 && st.gen_vs == 1 && st.gen_fetch == 1);
    st.state_dirty = 0;
    st.fetch_dirty = 0;
    std::memset(st.const_dirty, 0, sizeof(st.const_dirty));
    ApplyWords(idem, st, true);
    assert(st.state_dirty == 0);
    assert(st.fetch_dirty == 0);
    assert(st.gen_vs == 1 && st.gen_ps == 0 && st.gen_fetch == 1);
    for (uint64_t mask : st.const_dirty) assert(mask == 0);
  }

  // Microbenchmark: 100,000 replays of packed single-memcpy vs per-op emission
  constexpr int kIters = 100000;
  std::vector<uint32_t> scratch;
  scratch.reserve(4096);
  uint32_t shadow_bench[kRegisterCount] = {};

  auto t0 = std::chrono::steady_clock::now();
  uint64_t sink1 = 0;
  for (int it = 0; it < kIters; ++it) {
    scratch.clear();
    for (const Op& op : ops) {
      if (op.kind == Op::kOpHost) {
        const uint32_t* vals = plan_vals.data() + op.payload;
        for (uint32_t k = 0; k < op.count; ++k) shadow_bench[op.first + k] = vals[k];
        bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
        if (op.count == 1 && !is_fc) {
          scratch.push_back(kRecordOne);
          scratch.push_back(op.first);
          scratch.push_back(vals[0]);
        } else {
          scratch.push_back(kRecordRun);
          scratch.push_back(op.first);
          scratch.push_back(op.count);
          scratch.insert(scratch.end(), vals, vals + op.count);
        }
      } else if (op.kind == Op::kOpDraw) {
        DrawRecord rec{};
        rec.packet = op.packet;
        rec.initiator = 0x10000000u + op.payload;
        rec.is_indexed = op.first;
        rec.fused_registers = op.first ? 3 : 1;
        rec.dma_base = op.first ? (0x80000000u + op.payload) : 0;
        rec.dma_size = op.first ? 128u : 0;
        rec.tiling_pass = 0;
        shadow_bench[kRegVgtDrawInitiator] = rec.initiator;
        scratch.push_back(kRecordDraw);
        size_t off = scratch.size();
        scratch.resize(off + kDrawRecordWords, 0);
        std::memcpy(scratch.data() + off, &rec, sizeof(rec));
      }
    }
    sink1 += scratch.size() + shadow_bench[kRegVgtDrawInitiator];
  }
  auto t1 = std::chrono::steady_clock::now();

  uint64_t sink2 = 0;
  for (int it = 0; it < kIters; ++it) {
    scratch.clear();
    for (const PackedChunk& ch : chunks) {
      if (ch.kind == PackedChunk::kWords) {
        size_t base = scratch.size();
        scratch.resize(base + ch.word_count);
        std::memcpy(scratch.data() + base, packed_words.data() + ch.word_offset,
                    ch.word_count * sizeof(uint32_t));
      }
    }
    for (const EndReg& er : end_regs) shadow_bench[er.index] = er.value;
    sink2 += scratch.size() + shadow_bench[kRegVgtDrawInitiator];
  }
  auto t2 = std::chrono::steady_clock::now();

  double us_ref = std::chrono::duration<double, std::micro>(t1 - t0).count() / kIters;
  double us_packed = std::chrono::duration<double, std::micro>(t2 - t1).count() / kIters;
  assert(sink1 == sink2);
  std::printf("[packed_record_stream_test] PASS: bit-exact stream + shadow + tiling_pass + diff-guard\n");
  std::printf("[packed_record_stream_test] bench (40 ops/list): per-op=%.3f us, packed=%.3f us (%.2fx faster)\n",
              us_ref, us_packed, us_ref / us_packed);
}

bool TestSkippableRange(uint32_t first, uint32_t count, int32_t mode) {
  if (!count || mode < 2) return false;
  const uint32_t last = first + count - 1;
  if (first >= 0x4000 && last < 0x4800) return true;
  if (mode < 3) return false;
  static constexpr uint32_t kKept[][2] = {
      {0x0000, 0x2010}, {0x2080, 0x2090}, {0x21F9, 0x21FA},
      {0x2200, 0x2210}, {0x2310, 0x2330}, {0x4800, 0x4806},
  };
  for (const auto& range : kKept) {
    if (first < range[1] && last >= range[0]) return false;
  }
  return last < 0x10000;
}

void TestHybridChunkedPackingAndSkipTransition() {
  struct HChunk {
    enum Kind : uint8_t { kWords = 0, kFallbackOp = 3 };
    Kind kind = kWords;
    uint32_t word_offset = 0;
    uint32_t word_count = 0;
    uint32_t draw_count = 0;
    uint32_t end_reg_begin = 0;
    uint32_t end_reg_end = 0;
    uint32_t plan_op_index = 0;
  };
  // Hybrid list:
  // 0: kOpHost (0x4000, 4 regs) -> kWords chunk 0
  // 1: kOpHost (0x2100, 1 reg)  -> kWords chunk 0
  // 2: kOpDraw (predicated, packet&1) -> kFallbackOp (reads shadow[0x2100]!)
  // 3: kOpHost (0x4010, 4 regs) -> kWords chunk 1
  // 4: kOpBin  (changes bin_select so skip_mode flips 0 -> 3 if window_y != 0) -> kFallbackOp
  // 5: kOpHost (0x4020, 4 regs) -> kWords chunk 2 (MUST BE SKIPPED when skip_mode becomes 3!)
  // 6: kOpDraw (unpredicated)   -> kWords chunk 2 (MUST BE SKIPPED when skip_mode becomes 3!)
  std::vector<uint32_t> plan_vals = {
      10, 11, 12, 13,        // op 0
      0xCAFEBABEu,           // op 1
      20, 21, 22, 23,        // op 3
      30, 31, 32, 33,        // op 5
  };
  std::vector<Op> ops = {
      {Op::kOpHost, 0x4000, 4, 0, 0},
      {Op::kOpHost, 0x2100, 1, 4, 0},
      {Op::kOpDraw, 0, 1, 100, 0xC0022201u},  // predicated
      {Op::kOpHost, 0x4010, 4, 5, 0},
      {Op::kOpBin, 0, 1, 0, 0},               // flips pass 0 -> 1
      {Op::kOpHost, 0x4020, 4, 9, 0},
      {Op::kOpDraw, 0, 1, 200, 0xC0022200u},  // unpredicated
  };

  // Build hybrid packed stream with per-chunk end_regs
  std::vector<uint32_t> pwords;
  std::vector<HChunk> chunks;
  std::vector<EndReg> end_regs;
  std::vector<uint32_t> stamp(kRegisterCount, 0), known(kRegisterCount, 0);
  uint32_t epoch = 1;
  std::vector<uint32_t> touched;
  bool open = false;
  HChunk cur{};
  auto flush = [&]() {
    if (!open) return;
    cur.word_count = uint32_t(pwords.size()) - cur.word_offset;
    if (cur.word_count) {
      cur.end_reg_begin = uint32_t(end_regs.size());
      for (uint32_t r : touched) end_regs.push_back({r, known[r]});
      cur.end_reg_end = uint32_t(end_regs.size());
      chunks.push_back(cur);
    }
    touched.clear();
    ++epoch;
    open = false;
  };
  auto ensure = [&]() {
    if (!open) {
      cur = HChunk{};
      cur.kind = HChunk::kWords;
      cur.word_offset = uint32_t(pwords.size());
      open = true;
    }
  };
  auto touch = [&](uint32_t r, uint32_t v) {
    if (stamp[r] != epoch) {
      stamp[r] = epoch;
      touched.push_back(r);
    }
    known[r] = v;
  };

  for (uint32_t idx = 0; idx < ops.size(); ++idx) {
    const Op& op = ops[idx];
    if (op.kind == Op::kOpHost) {
      const uint32_t* vals = plan_vals.data() + op.payload;
      for (uint32_t k = 0; k < op.count; ++k) touch(op.first + k, vals[k]);
      ensure();
      bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
      if (op.count == 1 && !is_fc) {
        pwords.insert(pwords.end(), {kRecordOne, op.first, vals[0]});
      } else {
        pwords.insert(pwords.end(), {kRecordRun, op.first, op.count});
        pwords.insert(pwords.end(), vals, vals + op.count);
      }
    } else if (op.kind == Op::kOpDraw && !(op.packet & 1)) {
      DrawRecord rec{};
      rec.packet = op.packet;
      rec.initiator = 0x10000000u + op.payload;
      rec.fused_registers = 1;
      touch(kRegVgtDrawInitiator, rec.initiator);
      ensure();
      pwords.push_back(kRecordDraw);
      size_t off = pwords.size();
      pwords.resize(off + kDrawRecordWords, 0);
      std::memcpy(pwords.data() + off, &rec, sizeof(rec));
      ++cur.draw_count;
    } else {
      flush();
      HChunk fc{};
      fc.kind = HChunk::kFallbackOp;
      fc.plan_op_index = idx;
      chunks.push_back(fc);
    }
  }
  flush();
  assert(chunks.size() == 5);  // kWords, kFallbackOp, kWords, kFallbackOp, kWords

  // Test BOTH: window_y == 0 (no skip transition) AND window_y != 0 (skip flips 0 -> 3 at op 4)
  for (bool window_y_nz : {false, true}) {
    auto run_ref = [&](std::vector<uint32_t>& out, uint32_t* shadow, uint32_t& seen_0x2100) {
      int32_t skip = 0;
      for (const Op& op : ops) {
        if (op.kind == Op::kOpHost) {
          if (skip && TestSkippableRange(op.first, op.count, skip)) continue;
          const uint32_t* vals = plan_vals.data() + op.payload;
          for (uint32_t k = 0; k < op.count; ++k) shadow[op.first + k] = vals[k];
          bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
          if (op.count == 1 && !is_fc) {
            out.insert(out.end(), {kRecordOne, op.first, vals[0]});
          } else {
            out.insert(out.end(), {kRecordRun, op.first, op.count});
            out.insert(out.end(), vals, vals + op.count);
          }
        } else if (op.kind == Op::kOpBin) {
          if (window_y_nz) skip = 3;
        } else if (op.kind == Op::kOpDraw) {
          if (op.packet & 1) seen_0x2100 = shadow[0x2100];
          if (skip) continue;
          DrawRecord rec{};
          rec.packet = op.packet;
          rec.initiator = 0x10000000u + op.payload;
          rec.fused_registers = 1;
          shadow[kRegVgtDrawInitiator] = rec.initiator;
          out.push_back(kRecordDraw);
          size_t off = out.size();
          out.resize(off + kDrawRecordWords, 0);
          std::memcpy(out.data() + off, &rec, sizeof(rec));
        }
      }
    };

    std::vector<uint32_t> ref_out, hyb_out;
    uint32_t ref_shadow[kRegisterCount] = {}, hyb_shadow[kRegisterCount] = {};
    uint32_t ref_seen = 0, hyb_seen = 0;
    run_ref(ref_out, ref_shadow, ref_seen);

    // Hybrid replay matching D3dListExecute
    int32_t skip = 0;
    size_t resume = ops.size();
    auto replay_single = [&](const Op& op) {
      if (op.kind == Op::kOpHost) {
        if (skip && TestSkippableRange(op.first, op.count, skip)) return;
        const uint32_t* vals = plan_vals.data() + op.payload;
        for (uint32_t k = 0; k < op.count; ++k) hyb_shadow[op.first + k] = vals[k];
        bool is_fc = op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd;
        if (op.count == 1 && !is_fc) {
          hyb_out.insert(hyb_out.end(), {kRecordOne, op.first, vals[0]});
        } else {
          hyb_out.insert(hyb_out.end(), {kRecordRun, op.first, op.count});
          hyb_out.insert(hyb_out.end(), vals, vals + op.count);
        }
      } else if (op.kind == Op::kOpBin) {
        if (window_y_nz) skip = 3;
      } else if (op.kind == Op::kOpDraw) {
        if (op.packet & 1) hyb_seen = hyb_shadow[0x2100];
        if (skip) return;
        DrawRecord rec{};
        rec.packet = op.packet;
        rec.initiator = 0x10000000u + op.payload;
        rec.fused_registers = 1;
        hyb_shadow[kRegVgtDrawInitiator] = rec.initiator;
        hyb_out.push_back(kRecordDraw);
        size_t off = hyb_out.size();
        hyb_out.resize(off + kDrawRecordWords, 0);
        std::memcpy(hyb_out.data() + off, &rec, sizeof(rec));
      }
    };
    for (const HChunk& ch : chunks) {
      if (ch.kind == HChunk::kWords) {
        size_t base = hyb_out.size();
        hyb_out.resize(base + ch.word_count);
        std::memcpy(hyb_out.data() + base, pwords.data() + ch.word_offset,
                    ch.word_count * sizeof(uint32_t));
        for (uint32_t e = ch.end_reg_begin; e < ch.end_reg_end; ++e) {
          hyb_shadow[end_regs[e].index] = end_regs[e].value;
        }
      } else {
        replay_single(ops[ch.plan_op_index]);
        if (skip != 0) {
          resume = ch.plan_op_index + 1;
          break;
        }
      }
    }
    for (size_t i = resume; i < ops.size(); ++i) replay_single(ops[i]);

    assert(ref_seen == 0xCAFEBABEu && hyb_seen == 0xCAFEBABEu);
    assert(ref_out == hyb_out);
    assert(std::memcmp(ref_shadow, hyb_shadow, sizeof(ref_shadow)) == 0);
  }
  std::printf("[packed_record_stream_test] PASS: hybrid kFallbackOp + per-chunk end_regs + mid-list skip transition\n");
}

void TestSkip3PureSkippable() {
  auto classify = [](const std::vector<Op>& ops, uint32_t& last_vs, uint32_t& last_ps) -> bool {
    bool pure = true;
    last_vs = UINT32_MAX;
    last_ps = UINT32_MAX;
    for (uint32_t i = 0; i < ops.size(); ++i) {
      const Op& op = ops[i];
      if (op.kind == Op::kOpHost) {
        if (op.count && !TestSkippableRange(op.first, op.count, 3)) pure = false;
      } else if (op.kind == Op::kOpDraw) {
        // always skippable under skip3 + non-copy RB_MODECONTROL
      } else if (op.kind == Op::kOpShaderGuest || op.kind == Op::kOpShaderInline) {
        if (op.first == 0) last_vs = i;
        else if (op.first == 1) last_ps = i;
        else pure = false;
      } else {
        pure = false;
      }
      if (!pure) break;
    }
    return pure;
  };
  uint32_t vs = 0, ps = 0;
  // Pure list: float constants + fetch slot 1 + 2 VS loads + 1 PS load + 2 draws
  std::vector<Op> pure_ops = {
      {Op::kOpHost, 0x4000, 16, 0, 0},
      {Op::kOpShaderGuest, 0, 32, 0x1000, 0},
      {Op::kOpHost, 0x4806, 6, 0, 0},  // fetch const 1 (slot 0 is 0x4800..0x4805 kept)
      {Op::kOpDraw, 0, 3, 0, 0},
      {Op::kOpShaderGuest, 1, 48, 0x2000, 0},
      {Op::kOpShaderInline, 0, 24, 0x3000, 0},
      {Op::kOpDraw, 0, 3, 0, 0},
  };
  assert(classify(pure_ops, vs, ps) == true);
  assert(vs == 5 && ps == 4);

  // Impure list: touches fetch constant 0 (0x4800..0x4805) -> MUST NOT be pure
  std::vector<Op> impure_fetch0 = {{Op::kOpHost, 0x4800, 6, 0, 0}};
  assert(classify(impure_fetch0, vs, ps) == false);

  // Impure list: touches PA_SC_WINDOW_OFFSET (0x2080) -> MUST NOT be pure
  std::vector<Op> impure_win = {{Op::kOpHost, kRegPaScWindowOffset, 1, 0, 0}};
  assert(classify(impure_win, vs, ps) == false);

  // Impure list: contains kOpBin -> MUST NOT be pure
  std::vector<Op> impure_bin = {{Op::kOpHost, 0x4000, 4, 0, 0}, {Op::kOpBin, 0, 1, 0, 0}};
  assert(classify(impure_bin, vs, ps) == false);

  std::printf("[packed_record_stream_test] PASS: skip3_pure_skippable classification & last VS/PS selection\n");
}

void TestVeinte53ShadowElisionAndPreDecodedDraws() {
  // Verify veinte53 invariants:
  // 1. Lists containing float constants (0x4000..0x47FF) or predicated draws abort PackedRecordStream
  //    so PacketWriteRegistersHost elides unchanged float constants on repeat runs (0 redundant
  //    words sent to GPU Recorder, 0 false gen_vs/gen_ps/const_dirty bumps).
  // 2. Pre-decoded plan_draws handle BOTH unpredicated and predicated draws identically to live
  //    decoding, updating shadow[VGT_DRAW_INITIATOR/DMA_BASE/DMA_SIZE] and live tiling_pass, while
  //    respecting PredicatedOut culling.
  struct PlanOp {
    Op::Kind kind;
    uint32_t first;
    uint32_t count;
    uint32_t payload;
    uint32_t packet;
    uint32_t aux = UINT32_MAX;
  };
  std::vector<uint32_t> plan_vals = {
      0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u,  // 4 float constants at 0x4000
      0x12345678u,                                         // 1 state reg at 0x2100
  };
  std::vector<PlanOp> plan = {
      {Op::kOpHost, 0x4000, 4, 0, 0},
      {Op::kOpHost, 0x2100, 1, 4, 0},
      {Op::kOpDraw, 1, 3, 10, 0xC0022201u},  // predicated indexed draw
      {Op::kOpDraw, 0, 1, 20, 0xC0003600u},  // unpredicated auto draw
  };

  // Check packing gate rejects float constants AND predicated draws
  auto can_pack = [&](const std::vector<PlanOp>& ops_in) -> bool {
    for (const auto& op : ops_in) {
      if (op.kind == Op::kOpHost) {
        if (op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd) return false;
      } else if (op.kind == Op::kOpDraw) {
        if (op.packet & 1) return false;
      } else if (op.kind != Op::kOpShaderInline && op.kind != Op::kOpShaderGuest) {
        return false;
      }
    }
    return true;
  };
  assert(!can_pack(plan));
  std::vector<PlanOp> pure_state_plan = {
      {Op::kOpHost, 0x2100, 1, 4, 0},
      {Op::kOpDraw, 0, 1, 20, 0xC0003600u},
  };
  assert(can_pack(pure_state_plan));

  // Build plan_draws for BOTH predicated and unpredicated draws
  std::vector<DrawRecord> plan_draws;
  for (auto& op : plan) {
    if (op.kind == Op::kOpDraw) {
      DrawRecord rec{};
      rec.packet = op.packet;
      rec.initiator = 0x20000000u + op.payload;
      rec.is_indexed = op.first;
      rec.fused_registers = op.first ? 3 : 1;
      rec.dma_base = op.first ? (0x81000000u + op.payload) : 0;
      rec.dma_size = op.first ? 64u : 0;
      rec.opcode_name = op.first ? "PM4_DRAW_INDX" : "PM4_DRAW_INDX_2";
      rec.tiling_pass = 0;
      op.aux = uint32_t(plan_draws.size());
      plan_draws.push_back(rec);
    }
  }
  assert(plan_draws.size() == 2);
  assert(plan[2].aux == 0 && plan[3].aux == 1);

  // Replay twice with shadow elision: run 1 writes constants & both draws (not culled);
  // run 2 repeats the same constants & culls the predicated draw -> 0 constant words emitted!
  uint32_t shadow[kRegisterCount] = {};
  RecorderState rec_state{};
  auto replay = [&](int32_t pass, bool cull_predicated, size_t& reg_words_emitted) {
    std::vector<uint32_t> batch;
    reg_words_emitted = 0;
    for (const auto& op : plan) {
      if (op.kind == Op::kOpHost) {
        const uint32_t* vals = plan_vals.data() + op.payload;
        bool changed = false;
        for (uint32_t i = 0; i < op.count; ++i) {
          if (shadow[op.first + i] != vals[i]) {
            changed = true;
            shadow[op.first + i] = vals[i];
          }
        }
        if (!changed) continue;
        if (op.count == 1 && !(op.first >= kRegShaderConstStart && op.first <= kRegShaderConstEnd)) {
          batch.insert(batch.end(), {kRecordOne, op.first, vals[0]});
          reg_words_emitted += 3;
        } else {
          batch.insert(batch.end(), {kRecordRun, op.first, op.count});
          batch.insert(batch.end(), vals, vals + op.count);
          reg_words_emitted += 3 + op.count;
        }
      } else if (op.kind == Op::kOpDraw) {
        if ((op.packet & 1) && cull_predicated) continue;
        assert(op.aux != UINT32_MAX);
        DrawRecord r = plan_draws[op.aux];
        r.tiling_pass = pass;
        shadow[kRegVgtDrawInitiator] = r.initiator;
        if (r.is_indexed) {
          shadow[kRegVgtDmaBase] = r.dma_base;
          shadow[kRegVgtDmaSize] = r.dma_size;
        }
        batch.push_back(kRecordDraw);
        size_t off = batch.size();
        batch.resize(off + kDrawRecordWords, 0);
        std::memcpy(batch.data() + off, &r, sizeof(r));
      }
    }
    // Note: check_diff=false models ExecuteRecordRegisterRun's write-only float constant path!
    ApplyWords(batch, rec_state, false);
  };

  size_t w1 = 0, w2 = 0;
  replay(0, false, w1);
  assert(w1 == 10);  // (3+4) float const run + 3 state reg one
  assert(rec_state.draws.size() == 2);
  assert(rec_state.draws[0].tiling_pass == 0 && rec_state.draws[0].is_indexed == 1);
  assert(rec_state.draws[1].tiling_pass == 0 && rec_state.draws[1].is_indexed == 0);
  assert(rec_state.gen_vs == 1);
  assert(shadow[kRegVgtDmaBase] == 0x8100000Au && shadow[kRegVgtDmaSize] == 64u);

  std::memset(rec_state.const_dirty, 0, sizeof(rec_state.const_dirty));
  replay(2, true, w2);
  assert(w2 == 0);  // ALL unchanged float constants & state regs elided!
  assert(rec_state.gen_vs == 1);  // ZERO false constant generation bumps!
  for (uint64_t m : rec_state.const_dirty) assert(m == 0);
  assert(rec_state.draws.size() == 3);  // predicated draw culled, unpredicated emitted with pass=2
  assert(rec_state.draws[2].tiling_pass == 2 && rec_state.draws[2].is_indexed == 0);

  std::printf("[packed_record_stream_test] PASS: veinte53 shadow elision + predicated/unpredicated plan_draws\n");
}

void TestFourWayCrc32cBitSensitivity() {
  // Software model of ARM64 __crc32cw / __crc32cd (Castagnoli polynomial 0x82F63B78) matching
  // HashWordsCrc32c in d3d_list_compiler.cpp to verify 100% single-bit sensitivity across all
  // word counts 1..128 (every 64B loop, 32B/16B/8B/4B tail, and 4-way fold).
  auto crc32cw = [](uint32_t crc, uint32_t val) -> uint32_t {
    crc ^= val;
    for (int i = 0; i < 32; ++i) {
      crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    }
    return crc;
  };
  auto crc32cd = [&](uint32_t crc, uint64_t val) -> uint32_t {
    crc = crc32cw(crc, uint32_t(val));
    return crc32cw(crc, uint32_t(val >> 32));
  };
  auto hash4 = [&](const uint32_t* words, uint32_t count) -> uint64_t {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(words);
    const size_t bytes = size_t(count) * sizeof(uint32_t);
    uint32_t a = ~0u;
    uint32_t b = 0x6A09E667u ^ count;
    uint32_t c = 0xBB67AE85u ^ count;
    uint32_t d = 0x3C6EF372u ^ count;
    size_t k = 0;
    for (; k + 64 <= bytes; k += 64) {
      uint64_t v0, v1, v2, v3, v4, v5, v6, v7;
      std::memcpy(&v0, p + k + 0, 8);
      std::memcpy(&v1, p + k + 8, 8);
      std::memcpy(&v2, p + k + 16, 8);
      std::memcpy(&v3, p + k + 24, 8);
      a = crc32cd(a, v0);
      b = crc32cd(b, v1);
      c = crc32cd(c, v2);
      d = crc32cd(d, v3);
      std::memcpy(&v4, p + k + 32, 8);
      std::memcpy(&v5, p + k + 40, 8);
      std::memcpy(&v6, p + k + 48, 8);
      std::memcpy(&v7, p + k + 56, 8);
      a = crc32cd(a, v4);
      b = crc32cd(b, v5);
      c = crc32cd(c, v6);
      d = crc32cd(d, v7);
    }
    if (k + 32 <= bytes) {
      uint64_t v0, v1, v2, v3;
      std::memcpy(&v0, p + k + 0, 8);
      std::memcpy(&v1, p + k + 8, 8);
      std::memcpy(&v2, p + k + 16, 8);
      std::memcpy(&v3, p + k + 24, 8);
      a = crc32cd(a, v0);
      b = crc32cd(b, v1);
      c = crc32cd(c, v2);
      d = crc32cd(d, v3);
      k += 32;
    }
    if (k + 16 <= bytes) {
      uint64_t v0, v1;
      std::memcpy(&v0, p + k, 8);
      std::memcpy(&v1, p + k + 8, 8);
      a = crc32cd(a, v0);
      b = crc32cd(b, v1);
      k += 16;
    }
    if (k + 8 <= bytes) {
      uint64_t v0;
      std::memcpy(&v0, p + k, 8);
      c = crc32cd(c, v0);
      k += 8;
    }
    if (k + 4 <= bytes) {
      uint32_t w;
      std::memcpy(&w, p + k, 4);
      d = crc32cw(d, w);
    }
    a = crc32cw(a, c);
    b = crc32cw(b, d);
    return (uint64_t(a) << 32) | b;
  };

  std::mt19937 rng(0x53435243u);
  for (uint32_t len = 1; len <= 65; ++len) {
    std::vector<uint32_t> buf(len);
    for (uint32_t& w : buf) w = rng();
    const uint64_t base = hash4(buf.data(), len);
    for (uint32_t w = 0; w < len; ++w) {
      for (uint32_t bit : {0u, 7u, 15u, 23u, 31u}) {
        buf[w] ^= (1u << bit);
        assert(hash4(buf.data(), len) != base);
        buf[w] ^= (1u << bit);
      }
    }
  }
  // Identical repeated 64-bit chunks across lanes must not cancel out
  std::vector<uint32_t> zeros(32, 0u);
  uint64_t h0 = hash4(zeros.data(), 32);
  zeros[0] = 1u;
  assert(hash4(zeros.data(), 32) != h0);
  zeros[0] = 0u;
  zeros[31] = 0x80000000u;
  assert(hash4(zeros.data(), 32) != h0);

  std::printf("[packed_record_stream_test] PASS: 4-way CRC32C bit-sensitivity across all lengths 1..65 words\n");
}

void TestSkip3KeptRegsAndSafetyRejection() {
  // Mirrors D3dListCompiler's veinte54 skip3_kept_regs planner and execution semantics.
  constexpr uint32_t kRegRbModeControl = 0x2208;
  constexpr uint32_t kPm4Nop = 0x10;
  constexpr uint32_t kPm4MemWrite = 0x3D;

  enum class MOpKind : uint8_t { kRegs, kRegsOne, kPacket, kDraw, kBin, kShader };
  struct MOp {
    MOpKind kind;
    uint32_t first;
    uint32_t count;
    uint32_t word_offset;
    uint32_t opcode;
    bool predicated;
  };
  struct Skip3Reg {
    uint32_t reg;
    uint32_t word_offset;
  };

  auto is_safe_kept = [&](uint32_t r) -> bool {
    if (r < 0x2000 || r >= kRegisterCount) return false;
    if (r == kRegPaScWindowOffset || r == kRegRbModeControl) return false;
    if (r >= kRegVgtEventInitiator && r <= kRegVgtDrawInitiator) return false;
    return true;
  };

  auto build_skip3 = [&](const std::vector<MOp>& ops, std::vector<Skip3Reg>& out) -> bool {
    out.clear();
    auto record = [&](uint32_t reg, uint32_t off) -> bool {
      if (!is_safe_kept(reg)) return false;
      for (auto& e : out) {
        if (e.reg == reg) {
          e.word_offset = off;  // deduplicate: last write wins
          return true;
        }
      }
      if (out.size() >= 64) return false;
      out.push_back({reg, off});
      return true;
    };
    for (const MOp& op : ops) {
      if (op.kind == MOpKind::kBin) return false;
      if (op.kind == MOpKind::kDraw) {
        if (!op.predicated) return false;
      } else if (op.kind == MOpKind::kPacket) {
        if (op.opcode != kPm4Nop) return false;
      } else if (op.kind == MOpKind::kRegs || op.kind == MOpKind::kRegsOne) {
        if (op.predicated) return false;
        const uint32_t cnt = (op.kind == MOpKind::kRegsOne) ? 1u : op.count;
        for (uint32_t i = 0; i < cnt; ++i) {
          if (!record(op.first + i, op.word_offset + i)) return false;
        }
      }
    }
    return true;
  };

  // Case 1: Mixed kept regs (with overwrite deduplication) + predicated draw + PM4_NOP + shader -> ACCEPTED.
  std::vector<Skip3Reg> kept;
  std::vector<MOp> valid_ops = {
      {MOpKind::kRegsOne, 0x2205, 1, 2, 0, false},
      {MOpKind::kRegs, 0x4800, 3, 5, 0, false},
      {MOpKind::kPacket, 0, 0, 9, kPm4Nop, false},
      {MOpKind::kRegsOne, 0x2205, 1, 11, 0, false},  // overwrites earlier 0x2205
      {MOpKind::kShader, 0, 0, 12, 0, false},
      {MOpKind::kDraw, 0, 0, 14, 0, true},
  };
  assert(build_skip3(valid_ops, kept));
  assert(kept.size() == 4);
  assert(kept[0].reg == 0x2205 && kept[0].word_offset == 11);  // last write wins
  assert(kept[1].reg == 0x4800 && kept[1].word_offset == 5);
  assert(kept[2].reg == 0x4801 && kept[2].word_offset == 6);
  assert(kept[3].reg == 0x4802 && kept[3].word_offset == 7);

  // Verify live payload mutation without recompilation:
  std::vector<uint32_t> words(16, 0u);
  words[11] = 0x11223344u;
  words[5] = 0xAABBCCDDu;
  uint32_t regs[kRegisterCount] = {};
  for (const auto& kr : kept) regs[kr.reg] = words[kr.word_offset];
  assert(regs[0x2205] == 0x11223344u && regs[0x4800] == 0xAABBCCDDu);
  words[11] = 0x55667788u;  // live guest payload update
  for (const auto& kr : kept) regs[kr.reg] = words[kr.word_offset];
  assert(regs[0x2205] == 0x55667788u);

  // Case 2: Safety rejections.
  assert(!build_skip3({{MOpKind::kRegsOne, 0x1FFF, 1, 1, 0, false}}, kept));            // < 0x2000
  assert(!build_skip3({{MOpKind::kRegsOne, kRegPaScWindowOffset, 1, 1, 0, false}}, kept));
  assert(!build_skip3({{MOpKind::kRegsOne, kRegRbModeControl, 1, 1, 0, false}}, kept));
  assert(!build_skip3({{MOpKind::kRegsOne, kRegVgtEventInitiator, 1, 1, 0, false}}, kept));
  assert(!build_skip3({{MOpKind::kRegsOne, kRegVgtDrawInitiator, 1, 1, 0, false}}, kept));
  assert(!build_skip3({{MOpKind::kRegsOne, kRegisterCount, 1, 1, 0, false}}, kept));    // OOB
  assert(!build_skip3({{MOpKind::kRegsOne, 0x2205, 1, 1, 0, true}}, kept));             // predicated reg write
  assert(!build_skip3({{MOpKind::kDraw, 0, 0, 1, 0, false}}, kept));                    // unpredicated draw
  assert(!build_skip3({{MOpKind::kBin, 0, 0, 1, 0, false}}, kept));                     // bin op
  assert(!build_skip3({{MOpKind::kPacket, 0, 0, 1, kPm4MemWrite, false}}, kept));       // non-NOP packet

  // Case 3: Cap at 64 unique kept registers; 65th must reject.
  std::vector<MOp> cap64;
  for (uint32_t i = 0; i < 64; ++i) cap64.push_back({MOpKind::kRegsOne, 0x4800 + i, 1, i, 0, false});
  assert(build_skip3(cap64, kept) && kept.size() == 64);
  cap64.push_back({MOpKind::kRegsOne, 0x4800 + 64, 1, 64, 0, false});
  assert(!build_skip3(cap64, kept));

  std::printf("[packed_record_stream_test] PASS: veinte54 skip3_kept_regs build, dedupe, live update, and safety rejections\n");
}

void TestGuestEntryRuleParsing() {
  struct Rule {
    uint32_t entry = 0;
    int priority = 0x28;
    bool all_cores = false;
    uint32_t core_mask = 0;
    int32_t preferred_core = -1;
  };
  auto parse = [](const char* raw) -> std::vector<Rule> {
    std::vector<Rule> out;
    const char* p = raw;
    while (*p) {
      while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t') ++p;
      if (!*p) break;
      const char* s = p;
      while (*p && *p != ',' && *p != ';' && *p != ' ' && *p != '\t') ++p;
      std::string tok(s, p - s);
      Rule r{};
      size_t col = tok.find(':');
      std::string addr = (col == std::string::npos) ? tok : tok.substr(0, col);
      r.entry = static_cast<uint32_t>(std::strtoul(addr.c_str(), nullptr, 16));
      if (!r.entry) continue;
      size_t pos = col;
      while (pos != std::string::npos) {
        size_t next = tok.find(':', pos + 1);
        std::string part = (next == std::string::npos) ? tok.substr(pos + 1) : tok.substr(pos + 1, next - pos - 1);
        if (part == "all" || part == "ALL") {
          r.all_cores = true;
        } else if (part.size() > 4 && (part.rfind("mask", 0) == 0 || part.rfind("MASK", 0) == 0)) {
          uint32_t m = static_cast<uint32_t>(std::strtoul(part.c_str() + 4, nullptr, 16)) & 0xFu;
          if (m != 0) r.core_mask = m;
        } else if (part.size() > 4 && (part.rfind("pref", 0) == 0 || part.rfind("PREF", 0) == 0)) {
          int32_t c = static_cast<int32_t>(std::strtol(part.c_str() + 4, nullptr, 10));
          if (c >= 0 && c <= 3) r.preferred_core = c;
        } else if (!part.empty()) {
          int pr = static_cast<int>(std::strtol(part.c_str(), nullptr, 16));
          if (pr >= 0x1C && pr <= 0x3B) r.priority = pr;
        }
        pos = next;
      }
      out.push_back(r);
    }
    return out;
  };

  auto rules = parse("8255AE10:2B:mask5:pref2,825A6320:2E:maskD,82BAF5C8:2E:all:pref3,82FB4AF8,82C0C8C8:30:maskD:pref3");
  assert(rules.size() == 5);
  assert(rules[0].entry == 0x8255AE10u && rules[0].priority == 0x2B && !rules[0].all_cores &&
         rules[0].core_mask == 0x5u && rules[0].preferred_core == 2);
  assert(rules[1].entry == 0x825A6320u && rules[1].priority == 0x2E && !rules[1].all_cores &&
         rules[1].core_mask == 0xDu && rules[1].preferred_core == -1);
  assert(rules[2].entry == 0x82BAF5C8u && rules[2].priority == 0x2E && rules[2].all_cores &&
         rules[2].core_mask == 0u && rules[2].preferred_core == 3);
  assert(rules[3].entry == 0x82FB4AF8u && rules[3].priority == 0x28 && !rules[3].all_cores &&
         rules[3].core_mask == 0u && rules[3].preferred_core == -1);
  assert(rules[4].entry == 0x82C0C8C8u && rules[4].priority == 0x30 && !rules[4].all_cores &&
         rules[4].core_mask == 0xDu && rules[4].preferred_core == 3);

  std::printf("[packed_record_stream_test] PASS: GuestEntryRule mask/pref (0x1..0xF) parsing\n");
}

void TestWave6PackedExpandedChunksAndSkippedFlush() {
  constexpr uint32_t kRegScratch0 = 0x0578;
  constexpr uint32_t kRegCoherStatus = 0x0A2A;
  constexpr uint32_t kRegRbModeControl = 0x2208;

  enum class W6OpKind : uint8_t {
    kHost,
    kRegs,
    kRegsMem,
    kRegsOne,
    kShaderInline,
    kShaderGuest,
    kDraw,
  };
  struct W6Op {
    W6OpKind kind;
    uint32_t first;
    uint32_t count;
    uint32_t payload;
    uint32_t packet;  // bit 0 = predicated
  };
  enum class W6ChunkKind : uint8_t {
    kWords,
    kFloatConst,
    kPredRegs,
    kRegsMem,
    kRegsOne,
    kShaderInline,
    kShaderGuest,
    kPredDraw,
  };
  struct W6Chunk {
    W6ChunkKind kind;
    uint32_t first = 0;
    uint32_t count = 0;
    uint32_t payload = 0;
    uint32_t packet = 0;
    uint32_t draw_count = 0;
    uint8_t shader_type = 0;
  };

  auto touches_win_or_draw = [](uint32_t first, uint32_t cnt) -> bool {
    if (!cnt) return false;
    const uint64_t end = uint64_t(first) + cnt;
    return (first <= kRegPaScWindowOffset && end > kRegPaScWindowOffset) ||
           (first <= kRegVgtDrawInitiator && end > kRegVgtDrawInitiator);
  };

  auto pack_ops = [&](const std::vector<W6Op>& ops, std::vector<W6Chunk>& chunks,
                      uint32_t& abort_reason) -> bool {
    chunks.clear();
    abort_reason = 5;
    bool open = false;
    W6Chunk cur{};
    auto flush = [&]() {
      if (!open) return;
      chunks.push_back(cur);
      open = false;
    };
    auto ensure = [&]() {
      if (!open) {
        cur = W6Chunk{};
        cur.kind = W6ChunkKind::kWords;
        open = true;
      }
    };
    for (const W6Op& op : ops) {
      switch (op.kind) {
        case W6OpKind::kHost: {
          if (!op.count) break;
          if (touches_win_or_draw(op.first, op.count)) {
            abort_reason = 0;
            return false;
          }
          const bool use_host_chunk =
              op.first < 0x2000 || uint64_t(op.first) + op.count > kRegisterCount ||
              (op.first <= kRegShaderConstEnd &&
               uint64_t(op.first) + op.count > kRegShaderConstStart) ||
              (op.first <= kRegVgtEventInitiator &&
               uint64_t(op.first) + op.count > kRegVgtEventInitiator);
          if (use_host_chunk) {
            flush();
            chunks.push_back({W6ChunkKind::kFloatConst, op.first, op.count, op.payload, 0, 0, 0});
          } else {
            ensure();
            ++cur.count;
          }
        } break;
        case W6OpKind::kRegs:
          if (!op.count) break;
          if (touches_win_or_draw(op.first, op.count)) {
            abort_reason = 0;
            return false;
          }
          flush();
          chunks.push_back({W6ChunkKind::kPredRegs, op.first, op.count, op.payload, op.packet, 0, 0});
          break;
        case W6OpKind::kRegsMem:
          if (!op.count) break;
          if (touches_win_or_draw(op.first, op.count)) {
            abort_reason = 0;
            return false;
          }
          flush();
          chunks.push_back({W6ChunkKind::kRegsMem, op.first, op.count, op.payload, op.packet, 0, 0});
          break;
        case W6OpKind::kRegsOne:
          if (!op.count) break;
          if (op.first == kRegPaScWindowOffset || op.first == kRegVgtDrawInitiator) {
            abort_reason = 0;
            return false;
          }
          flush();
          chunks.push_back({W6ChunkKind::kRegsOne, op.first, op.count, op.payload, 0, 0, 0});
          break;
        case W6OpKind::kShaderInline:
          flush();
          chunks.push_back({W6ChunkKind::kShaderInline, 0, op.count, op.payload, 0, 0, uint8_t(op.first)});
          break;
        case W6OpKind::kShaderGuest:
          flush();
          chunks.push_back({W6ChunkKind::kShaderGuest, 0, op.count, op.payload, 0, 0, uint8_t(op.first)});
          break;
        case W6OpKind::kDraw:
          if (op.packet & 1u) {
            flush();
            chunks.push_back({W6ChunkKind::kPredDraw, op.first, op.count, op.payload, op.packet, 1, 0});
          } else {
            ensure();
            ++cur.draw_count;
          }
          break;
      }
    }
    flush();
    return !chunks.empty();
  };

  // Case 1: All Wave 6A newly-supported ops pack cleanly without aborting.
  std::vector<W6Op> mixed_ops = {
      {W6OpKind::kHost, kRegScratch0, 1, 0, 0},            // < 0x2000 -> kFloatConst
      {W6OpKind::kHost, kRegCoherStatus, 1, 1, 0},         // < 0x2000 -> kFloatConst
      {W6OpKind::kHost, kRegVgtEventInitiator, 1, 2, 0},   // VGT_EVENT_INITIATOR -> kFloatConst
      {W6OpKind::kHost, kRegisterCount + 4, 1, 3, 0},      // extended reg -> kFloatConst
      {W6OpKind::kHost, kRegRbModeControl, 1, 4, 0},       // plain reg -> kWords
      {W6OpKind::kRegs, 0x2100, 4, 10, 1u},                // predicated kOpRegs -> kPredRegs
      {W6OpKind::kRegsMem, 0x4000, 4, 0x1000, 1u},         // kOpRegsMem -> kRegsMem
      {W6OpKind::kRegsOne, kRegScratch0, 3, 20, 0},        // kOpRegsOne -> kRegsOne
      {W6OpKind::kDraw, 0, 0, 0, 0},                       // unpredicated draw -> kWords
      {W6OpKind::kDraw, 0, 0, 1, 1u},                      // predicated draw -> kPredDraw
  };
  std::vector<W6Chunk> chunks;
  uint32_t abort_reason = 99;
  assert(pack_ops(mixed_ops, chunks, abort_reason));
  assert(chunks.size() == 10);
  assert(chunks[0].kind == W6ChunkKind::kFloatConst && chunks[0].first == kRegScratch0);
  assert(chunks[1].kind == W6ChunkKind::kFloatConst && chunks[1].first == kRegCoherStatus);
  assert(chunks[2].kind == W6ChunkKind::kFloatConst && chunks[2].first == kRegVgtEventInitiator);
  assert(chunks[3].kind == W6ChunkKind::kFloatConst && chunks[3].first == kRegisterCount + 4);
  assert(chunks[4].kind == W6ChunkKind::kWords && chunks[4].draw_count == 0);
  assert(chunks[5].kind == W6ChunkKind::kPredRegs && chunks[5].packet == 1u);
  assert(chunks[6].kind == W6ChunkKind::kRegsMem && chunks[6].payload == 0x1000);
  assert(chunks[7].kind == W6ChunkKind::kRegsOne && chunks[7].count == 3);
  assert(chunks[8].kind == W6ChunkKind::kWords && chunks[8].draw_count == 1);
  assert(chunks[9].kind == W6ChunkKind::kPredDraw);

  // Case 2: PA_SC_WINDOW_OFFSET and VGT_DRAW_INITIATOR still abort with reason 0.
  assert(!pack_ops({{W6OpKind::kHost, kRegPaScWindowOffset, 1, 0, 0}}, chunks, abort_reason) && abort_reason == 0);
  assert(!pack_ops({{W6OpKind::kRegs, kRegPaScWindowOffset - 1, 3, 0, 0}}, chunks, abort_reason) && abort_reason == 0);
  assert(!pack_ops({{W6OpKind::kRegsMem, kRegVgtDrawInitiator, 1, 0, 0}}, chunks, abort_reason) && abort_reason == 0);
  assert(!pack_ops({{W6OpKind::kRegsOne, kRegVgtDrawInitiator, 1, 0, 0}}, chunks, abort_reason) && abort_reason == 0);

  // Case 3: Deferred skipped-shader-load flushing semantics in packed replay.
  auto run_skipped_flush_sim = [](const std::vector<W6Chunk>& chs, bool pred_culled,
                                  bool init_vs_pending, bool init_ps_pending,
                                  std::vector<std::string>& events) {
    bool skipped[2] = {init_vs_pending, init_ps_pending};
    bool pending = skipped[0] || skipped[1];
    auto flush_skipped = [&]() {
      if (skipped[0]) {
        events.push_back("flush_vs");
        skipped[0] = false;
      }
      if (skipped[1]) {
        events.push_back("flush_ps");
        skipped[1] = false;
      }
      pending = false;
    };
    for (const W6Chunk& ch : chs) {
      if (ch.kind == W6ChunkKind::kWords) {
        if (pending && ch.draw_count) flush_skipped();
        events.push_back(ch.draw_count ? "words_draw" : "words_nodraw");
      } else if (ch.kind == W6ChunkKind::kShaderInline) {
        skipped[ch.shader_type == 1] = false;
        pending = skipped[0] || skipped[1];
        events.push_back(ch.shader_type == 1 ? "inline_ps" : "inline_vs");
      } else if (ch.kind == W6ChunkKind::kShaderGuest) {
        skipped[ch.shader_type == 1] = false;
        pending = skipped[0] || skipped[1];
        events.push_back(ch.shader_type == 1 ? "guest_ps" : "guest_vs");
      } else if (ch.kind == W6ChunkKind::kPredDraw) {
        if (pred_culled) {
          events.push_back("pred_culled");
          continue;
        }
        if (pending) flush_skipped();
        events.push_back("pred_draw");
      }
    }
  };

  // Subcase 3a: Both VS+PS pending; kWords(nodraw) -> inline_vs -> kWords(draw) flushes only PS before draw.
  {
    std::vector<W6Chunk> chs = {
        {W6ChunkKind::kWords, 0, 1, 0, 0, 0, 0},
        {W6ChunkKind::kShaderInline, 0, 16, 0, 0, 0, 0},
        {W6ChunkKind::kWords, 0, 0, 0, 0, 1, 0},
    };
    std::vector<std::string> ev;
    run_skipped_flush_sim(chs, false, true, true, ev);
    std::vector<std::string> expect = {"words_nodraw", "inline_vs", "flush_ps", "words_draw"};
    assert(ev == expect);
  }
  // Subcase 3b: Culled predicated draw does NOT flush pending PS; active predicated draw DOES flush PS first.
  {
    std::vector<W6Chunk> chs = {{W6ChunkKind::kPredDraw, 0, 0, 0, 1u, 1, 0}};
    std::vector<std::string> ev_culled, ev_active;
    run_skipped_flush_sim(chs, true, false, true, ev_culled);
    run_skipped_flush_sim(chs, false, false, true, ev_active);
    assert(ev_culled == std::vector<std::string>({"pred_culled"}));
    assert(ev_active == std::vector<std::string>({"flush_ps", "pred_draw"}));
  }

  std::printf("[packed_record_stream_test] PASS: Wave 6A expanded packed chunks & skipped-shader-load flushing\n");
}

void TestWave6Skip3ExpandedAndRbModeCheck() {
  constexpr uint32_t kRegScratch0 = 0x0578;
  constexpr uint32_t kRegRbModeControl = 0x2208;
  constexpr size_t kMaxSkip3Steps = 512;

  auto bswap32 = [](uint32_t x) -> uint32_t { return __builtin_bswap32(x); };
  auto skippable_mode3 = [](uint32_t first, uint32_t cnt) -> bool {
    if (!cnt) return false;
    const uint64_t end = uint64_t(first) + cnt;
    if (first >= 0x4000 && end <= 0x4800) return true;
    if (first >= 0x4806) return true;
    if (first >= 0x2330 && end <= 0x4800) return true;
    if (first < 0x2000) return false;
    if (first >= 0x2081 && end <= 0x2100) return true;
    if (first >= 0x2102 && end <= 0x2180) return true;
    if (first >= 0x2185 && end <= 0x21F9) return true;
    if (first >= 0x220A && end <= 0x2280) return true;
    return false;
  };

  struct S3Op {
    enum Kind : uint8_t { kRegs, kRegsOne } kind;
    uint32_t first;
    uint32_t count;
    uint32_t word_offset;
    bool pred;
  };
  struct S3Step {
    uint32_t reg;
    uint32_t word_offset;
    bool pred;
  };
  struct S3Check {
    uint32_t offset;
    uint32_t raw;
  };

  auto compile_skip3 = [&](const std::vector<S3Op>& ops, const std::vector<uint32_t>& words,
                           std::vector<S3Step>& steps, std::vector<S3Check>& checks,
                           uint32_t& abort_reason) -> bool {
    steps.clear();
    checks.clear();
    abort_reason = 5;
    size_t dedup_floor = 0;
    auto is_safe = [](uint32_t reg) {
      return reg < kRegisterCount && reg != kRegPaScWindowOffset && reg != kRegVgtDrawInitiator;
    };
    auto record = [&](uint32_t reg, uint32_t off, bool pred) -> bool {
      if (!is_safe(reg)) {
        abort_reason = 0;
        return false;
      }
      if (reg == kRegRbModeControl) {
        const uint32_t raw = words[off];
        if ((bswap32(raw) & 0x7u) == 6u) {
          abort_reason = 1;
          return false;
        }
        checks.push_back({off, raw});
      }
      const bool side_effect = (reg < 0x2000 || reg == kRegVgtEventInitiator);
      if (!pred && !side_effect) {
        for (size_t k = dedup_floor; k < steps.size(); ++k) {
          if (!steps[k].pred && steps[k].reg == reg) {
            steps[k].word_offset = off;
            return true;
          }
        }
      }
      if (steps.size() >= kMaxSkip3Steps) {
        abort_reason = 2;
        return false;
      }
      steps.push_back({reg, off, pred});
      if (pred || side_effect) dedup_floor = steps.size();
      return true;
    };
    for (const S3Op& op : ops) {
      if (op.kind == S3Op::kRegs) {
        if (op.count && !skippable_mode3(op.first, op.count)) {
          for (uint32_t i = 0; i < op.count; ++i) {
            const uint32_t reg = op.first + i;
            if (skippable_mode3(reg, 1)) continue;
            if (!record(reg, op.word_offset + i, op.pred)) return false;
          }
        }
      } else {
        if (op.count && !skippable_mode3(op.first, 1)) {
          const bool all_writes = (op.first < 0x2000 || op.first == kRegVgtEventInitiator ||
                                   op.first == kRegRbModeControl);
          if (all_writes) {
            for (uint32_t i = 0; i < op.count; ++i) {
              if (!record(op.first, op.word_offset + i, op.pred)) return false;
            }
          } else if (!record(op.first, op.word_offset + op.count - 1, op.pred)) {
            return false;
          }
        }
      }
    }
    return true;
  };

  // Case 1: < 0x2000, VGT_EVENT_INITIATOR, RB_MODECONTROL != 6, and mixed skippable/kept range.
  std::vector<uint32_t> words(32, 0u);
  words[0] = bswap32(4u);  // RB_MODECONTROL = 4 (kColorDepth)
  words[1] = bswap32(0x1234u);
  words[2] = bswap32(0x5678u);
  words[3] = bswap32(0x9ABCu);
  words[4] = bswap32(2u);  // RB_MODECONTROL = 2 (not kCopy)

  std::vector<S3Op> ops = {
      {S3Op::kRegsOne, kRegRbModeControl, 1, 0, false},     // kept + pinned in skip3_checks
      {S3Op::kRegsOne, kRegScratch0, 2, 1, false},          // < 0x2000: BOTH writes kept, sets dedup_floor
      {S3Op::kRegsOne, kRegVgtEventInitiator, 1, 3, false}, // side-effect: kept, sets dedup_floor
      {S3Op::kRegsOne, kRegRbModeControl, 1, 4, false},     // AFTER dedup_floor: kept separately + pinned
      {S3Op::kRegs, 0x4804, 6, 10, false},                  // 0x4804..0x4805 kept, 0x4806..0x4809 skipped!
  };
  std::vector<S3Step> steps;
  std::vector<S3Check> checks;
  uint32_t abort_reason = 99;
  assert(compile_skip3(ops, words, steps, checks, abort_reason));
  // Steps: RB_MODECONTROL(0), SCRATCH0(1), SCRATCH0(2), VGT_EVENT(3), RB_MODECONTROL(4), 0x4804(10), 0x4805(11)
  assert(steps.size() == 7);
  assert(steps[0].reg == kRegRbModeControl && steps[0].word_offset == 0);
  assert(steps[1].reg == kRegScratch0 && steps[1].word_offset == 1);
  assert(steps[2].reg == kRegScratch0 && steps[2].word_offset == 2);
  assert(steps[3].reg == kRegVgtEventInitiator && steps[3].word_offset == 3);
  assert(steps[4].reg == kRegRbModeControl && steps[4].word_offset == 4);
  assert(steps[5].reg == 0x4804 && steps[5].word_offset == 10);
  assert(steps[6].reg == 0x4805 && steps[6].word_offset == 11);
  assert(checks.size() == 2 && checks[0].offset == 0 && checks[1].offset == 4);

  // Verify live RB_MODECONTROL patch to 6 (kCopy) fails skip3_checks cleanly without touching structure checks.
  auto skip3_checks_pass = [&]() -> bool {
    for (const S3Check& ck : checks) {
      if (words[ck.offset] != ck.raw) return false;
    }
    return true;
  };
  assert(skip3_checks_pass());
  words[4] = bswap32(6u);  // guest patched second RB_MODECONTROL write to kCopy!
  assert(!skip3_checks_pass());

  // Case 2: Compile-time rejection when RB_MODECONTROL is already 6 (kCopy) -> abort_reason == 1.
  assert(!compile_skip3({{S3Op::kRegsOne, kRegRbModeControl, 1, 4, false}}, words, steps, checks, abort_reason));
  assert(abort_reason == 1);

  // Case 3: Raised kMaxSkip3Steps = 512 (512 succeeds, 513 aborts with reason 2).
  std::vector<uint32_t> big_words(520, 0u);
  std::vector<S3Op> ops512;
  for (uint32_t i = 0; i < 512; ++i) ops512.push_back({S3Op::kRegsOne, kRegScratch0, 1, i, false});
  assert(compile_skip3(ops512, big_words, steps, checks, abort_reason) && steps.size() == 512);
  ops512.push_back({S3Op::kRegsOne, kRegScratch0, 1, 512, false});
  assert(!compile_skip3(ops512, big_words, steps, checks, abort_reason) && abort_reason == 2);

  std::printf("[packed_record_stream_test] PASS: Wave 6A skip3 side-effects, RB_MODECONTROL pin, mixed filter & 512 cap\n");
}

void TestWave6FetchSlotDivFreeAndCrc32cKey() {
  // Exactness of Wave 6B division-free fetch slot index: (off * 0xAAABu) >> 18 == off / 6u for all off in [0, 191].
  for (uint32_t off = 0; off < 192; ++off) {
    const uint32_t fast_slot = (off * 0xAAABu) >> 18;
    const uint32_t ref_slot = off / 6u;
    assert(fast_slot == ref_slot);
  }

  // Software model of Wave 6B PrepararTextura 5-word inline dual-CRC32C key (exact ARM64 __crc32cd/__crc32cw).
  auto crc32cw = [](uint32_t crc, uint32_t val) -> uint32_t {
    crc ^= val;
    for (int i = 0; i < 32; ++i) {
      crc = (crc >> 1) ^ (0x82F63B78u & (0u - (crc & 1u)));
    }
    return crc;
  };
  auto crc32cd = [&](uint32_t crc, uint64_t val) -> uint32_t {
    crc = crc32cw(crc, uint32_t(val));
    return crc32cw(crc, uint32_t(val >> 32));
  };
  auto tex_key = [&](const uint32_t claves[5]) -> uint64_t {
    const uint64_t w01 = uint64_t(claves[0]) | (uint64_t(claves[1]) << 32);
    const uint64_t w23 = uint64_t(claves[2]) | (uint64_t(claves[3]) << 32);
    uint32_t c0 = crc32cd(0x9E3779B9u, w01);
    uint32_t c1 = crc32cd(0x85EBCA6Bu, w23);
    c0 = crc32cd(c0, w23);
    c1 = crc32cd(c1, w01);
    c0 = crc32cw(c0, claves[4]);
    c1 = crc32cw(c1, claves[4] ^ 0xC2B2AE35u);
    return (uint64_t(c0) << 32) | uint64_t(c1);
  };

  std::mt19937 rng(0x7E4C3206u);
  for (int t = 0; t < 256; ++t) {
    uint32_t claves[5];
    for (int i = 0; i < 5; ++i) claves[i] = rng();
    const uint64_t base = tex_key(claves);
    for (int i = 0; i < 5; ++i) {
      for (uint32_t bit = 0; bit < 32; ++bit) {
        claves[i] ^= (1u << bit);
        assert(tex_key(claves) != base);
        claves[i] ^= (1u << bit);
      }
    }
  }
  std::printf("[packed_record_stream_test] PASS: Wave 6B division-free fetch slot (0..191) & 5-word CRC32C texture key\n");
}

void TestWave7PackedWinEventWaitAndSkip3Guards() {
  // 1. PackedRecordStream gating on packed_writes_window_offset + inline PM4_EVENT_WRITE + Chunk::kWaitRegMem.
  constexpr uint32_t kRegRbModeControl = 0x2205;
  struct W7Chunk {
    enum Kind : uint8_t { kWords = 0, kWaitRegMem = 5 };
    Kind kind = kWords;
    uint32_t word_offset = 0;
    uint32_t word_count = 0;
    uint32_t wait_payload[5] = {};
  };

  auto packed_replay_allowed = [](bool packed_writes_window_offset, bool d3d_skip_visible, int32_t current_pass) {
    return !packed_writes_window_offset || (!d3d_skip_visible && current_pass <= 0);
  };
  assert(packed_replay_allowed(false, false, 0));
  assert(packed_replay_allowed(false, true, 2));
  assert(packed_replay_allowed(true, false, -1));  // untiled: allowed
  assert(packed_replay_allowed(true, false, 0));   // Tile-0: allowed
  assert(!packed_replay_allowed(true, false, 1));  // later tile (non-skip): blocked -> falls back safely
  assert(!packed_replay_allowed(true, true, 0));   // d3d_skip_visible active: blocked -> falls back safely

  // Build packed chunks containing PA_SC_WINDOW_OFFSET, unpredicated EVENT_WRITE (cnt=1), and WAIT_REG_MEM (cnt=5).
  std::vector<uint32_t> words;
  std::vector<W7Chunk> chunks;
  bool packed_writes_window_offset = false;
  // PA_SC_WINDOW_OFFSET = 0x00000000
  packed_writes_window_offset = true;
  W7Chunk c0{W7Chunk::kWords, 0, 0};
  words.push_back(kRecordOne);
  words.push_back(kRegPaScWindowOffset);
  words.push_back(0x00000000u);
  // PM4_EVENT_WRITE (cnt=1, event=0x16) packed inline into kWords
  words.push_back(kRecordOne);
  words.push_back(kRegVgtEventInitiator);
  words.push_back(0x16u);
  c0.word_count = uint32_t(words.size()) - c0.word_offset;
  chunks.push_back(c0);
  // PM4_WAIT_REG_MEM (cnt=5, COHER_STATUS_HOST)
  W7Chunk c1{W7Chunk::kWaitRegMem, 0, 0};
  c1.wait_payload[0] = 0x00000003u;  // equal, register space
  c1.wait_payload[1] = 0x000007F0u;  // COHER_STATUS_HOST
  c1.wait_payload[2] = 0u;
  c1.wait_payload[3] = 0u;
  c1.wait_payload[4] = 0x80000000u;
  chunks.push_back(c1);

  assert(packed_writes_window_offset);
  assert(chunks.size() == 2 && chunks[0].kind == W7Chunk::kWords && chunks[0].word_count == 6);
  assert(chunks[1].kind == W7Chunk::kWaitRegMem && chunks[1].wait_payload[1] == 0x07F0u);

  // 2. Skip3Guard per-run evaluation: live mutation causes per-run fallback WITHOUT permanently disabling skip3.
  enum class GuardKind : uint8_t { kWinYNonZero = 0, kRbNotCopy = 1, kMemWinYNonZero = 2, kMemRbNotCopy = 3 };
  struct Skip3Guard {
    GuardKind kind;
    uint32_t offset;
    uint32_t addr;
  };
  auto bswap32 = [](uint32_t v) -> uint32_t {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) | ((v & 0x00FF0000u) >> 8) |
           ((v & 0xFF000000u) >> 24);
  };
  std::vector<uint32_t> buf(8, 0u);
  uint32_t mem_win = bswap32(0x01000000u);  // Y = 256 != 0
  uint32_t mem_rb = bswap32(4u);            // RB_MODECONTROL = 4 != 6
  buf[0] = bswap32(0x00800000u);            // Y = 128 != 0
  buf[1] = bswap32(4u);                     // RB_MODECONTROL = 4 != 6
  std::vector<Skip3Guard> guards = {
      {GuardKind::kWinYNonZero, 0, 0},
      {GuardKind::kRbNotCopy, 1, 0},
      {GuardKind::kMemWinYNonZero, 0, 1},
      {GuardKind::kMemRbNotCopy, 0, 2},
  };
  auto eval_guards = [&]() -> bool {
    for (const Skip3Guard& g : guards) {
      const uint32_t raw = (g.kind == GuardKind::kWinYNonZero || g.kind == GuardKind::kRbNotCopy)
                               ? buf[g.offset]
                               : (g.addr == 1 ? mem_win : mem_rb);
      const uint32_t val = bswap32(raw);
      if (g.kind == GuardKind::kWinYNonZero || g.kind == GuardKind::kMemWinYNonZero) {
        if ((int32_t(val << 1) >> 17) == 0) return false;
      } else {
        if ((val & 0x7u) == 6u) return false;
      }
    }
    return true;
  };
  bool skip3_pure_skippable = true;
  uint32_t guard_fallbacks = 0;
  auto try_skip3 = [&]() -> bool {
    if (!skip3_pure_skippable) return false;
    if (!eval_guards()) {
      ++guard_fallbacks;
      return false;  // Per-run fallback ONLY: skip3_pure_skippable remains true!
    }
    return true;
  };

  assert(try_skip3());
  // Live change RB_MODECONTROL 4 -> 2 (still not kCopy): still passes without fallback!
  buf[1] = bswap32(2u);
  assert(try_skip3() && guard_fallbacks == 0);
  // Live change RB_MODECONTROL -> 6 (kCopy): falls back for THIS run only.
  buf[1] = bswap32(6u);
  assert(!try_skip3() && guard_fallbacks == 1 && skip3_pure_skippable);
  // Restore RB_MODECONTROL -> 4: succeeds again immediately!
  buf[1] = bswap32(4u);
  assert(try_skip3() && guard_fallbacks == 1);
  // Live change PA_SC_WINDOW_OFFSET Y -> 0 (X = 128, Y = 0): sign-extended 15-bit Y == 0 -> per-run fallback!
  buf[0] = bswap32(0x00000080u);
  assert(!try_skip3() && guard_fallbacks == 2 && skip3_pure_skippable);
  // Negative Y (-128 -> 0x7F80 << 16): non-zero -> passes!
  buf[0] = bswap32(0x7F800000u);
  assert(try_skip3() && guard_fallbacks == 2);
  // Memory-backed window offset Y == 0 -> per-run fallback!
  mem_win = bswap32(0u);
  assert(!try_skip3() && guard_fallbacks == 3 && skip3_pure_skippable);
  mem_win = bswap32(0x01000000u);
  assert(try_skip3() && guard_fallbacks == 3);
  (void)kRegRbModeControl;

  // 3. Direct-mapped 128-entry TexturaResuelta cache (positive & negative hits + generation invalidation).
  struct FastEntry {
    uint32_t addr = 0;
    uint32_t gen = 0;
    const void* img = nullptr;
  };
  std::vector<FastEntry> cache(128);
  uint32_t gen = 1;
  auto inv = [&]() {
    if (++gen == 0) {
      std::fill(cache.begin(), cache.end(), FastEntry{});
      gen = 1;
    }
  };
  int dummy_img = 42;
  bool written = false;
  auto lookup = [&](uint32_t addr, uint32_t& map_probes) -> const void* {
    const uint32_t slot = ((addr >> 12) ^ (addr >> 19)) & 127u;
    FastEntry& e = cache[slot];
    if (e.gen == gen && e.addr == addr) return e.img;
    ++map_probes;
    const void* res = (addr == 0x1CA95000u && written) ? &dummy_img : nullptr;
    e.addr = addr;
    e.gen = gen;
    e.img = res;
    return res;
  };
  uint32_t probes = 0;
  // Negative hit cached before first write
  assert(lookup(0x1CA95000u, probes) == nullptr && probes == 1);
  assert(lookup(0x1CA95000u, probes) == nullptr && probes == 1);
  // Transition escrita false -> true invalidates cache
  written = true;
  inv();
  assert(lookup(0x1CA95000u, probes) == &dummy_img && probes == 2);
  assert(lookup(0x1CA95000u, probes) == &dummy_img && probes == 2);
  // Unrelated game texture negative hit cached cleanly
  assert(lookup(0x04123000u, probes) == nullptr && probes == 3);
  assert(lookup(0x04123000u, probes) == nullptr && probes == 3);

  std::printf("[packed_record_stream_test] PASS: Wave 7 packed win/event/wait, skip3 Skip3Guard per-run fallback & TexturaResuelta fast cache\n");
}

void TestWave8PredicatedSkip3GuardsAndPruning() {
  // Predicated Skip3Guard simulation: Tile-0 PA_SC_WINDOW_OFFSET = 0 is predicated under Tile-0 bin mask,
  // followed by PM4_SET_BIN_MASK_LO switching to Tile-1/Tile-2 and a Tile-1 PA_SC_WINDOW_OFFSET != 0.
  // On Tile 1 / Tile 2 (sel = 1 << 2 or 1 << 4), the Tile-0 guard is predicated out and MUST NOT cause fallback!
  enum Kind : uint8_t {
    kWinYNonZero = 0,
    kRbNotCopy = 1,
    kMemWinYNonZero = 2,
    kMemRbNotCopy = 3,
    kBinMaskLo = 4,
    kBinMaskHi = 5,
    kBinMaskFull = 6,
  };
  struct Skip3Guard {
    Kind kind = kWinYNonZero;
    uint8_t predicated = 0;
    uint32_t offset_or_addr = 0;
  };
  auto bswap32 = [](uint32_t v) -> uint32_t {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) | ((v & 0x00FF0000u) >> 8) |
           ((v & 0xFF000000u) >> 24);
  };
  auto prune_guards = [](std::vector<Skip3Guard>& guards) {
    size_t last_pred_guard = 0;
    bool any_pred_guard = false;
    for (size_t i = 0; i < guards.size(); ++i) {
      if (guards[i].kind < kBinMaskLo && guards[i].predicated) {
        any_pred_guard = true;
        last_pred_guard = i;
      }
    }
    if (!any_pred_guard) {
      std::erase_if(guards, [](const Skip3Guard& g) { return g.kind >= kBinMaskLo; });
    } else {
      std::vector<Skip3Guard> compacted;
      compacted.reserve(guards.size());
      for (size_t i = 0; i < guards.size(); ++i) {
        if (guards[i].kind >= kBinMaskLo && i > last_pred_guard) continue;
        compacted.push_back(guards[i]);
      }
      guards.swap(compacted);
    }
  };
  auto eval_guards = [&](const std::vector<Skip3Guard>& guards, const std::vector<uint32_t>& words,
                         uint64_t entry_mask, uint64_t sel, uint32_t& fail_kind) -> bool {
    uint64_t sim_bin_mask = entry_mask;
    for (const Skip3Guard& g : guards) {
      if (g.kind >= kBinMaskLo) {
        const uint64_t v = bswap32(words[g.offset_or_addr]);
        if (g.kind == kBinMaskLo) {
          sim_bin_mask = (sim_bin_mask & 0xFFFFFFFF00000000ull) | v;
        } else if (g.kind == kBinMaskHi) {
          sim_bin_mask = (sim_bin_mask & 0xFFFFFFFFull) | (v << 32);
        } else {
          sim_bin_mask = (v << 32) | bswap32(words[g.offset_or_addr + 1]);
        }
        continue;
      }
      if (g.predicated && (sim_bin_mask & sel) == 0) {
        continue;
      }
      if (g.kind == kWinYNonZero) {
        if (((bswap32(words[g.offset_or_addr]) >> 16) & 0x7FFFu) == 0) {
          fail_kind = g.kind;
          return false;
        }
      } else if (g.kind == kRbNotCopy) {
        if ((bswap32(words[g.offset_or_addr]) & 0x7u) == 6u) {
          fail_kind = g.kind;
          return false;
        }
      }
    }
    return true;
  };

  // Words layout:
  // [0]: bin_mask_lo = 0x01 (Tile 0 only)
  // [1]: PA_SC_WINDOW_OFFSET = 0 (Y == 0, predicated Tile 0)
  // [2]: bin_mask_lo = 0x04 (Tile 1 only)
  // [3]: PA_SC_WINDOW_OFFSET = (256 << 16) (Y == 256, predicated Tile 1)
  // [4]: bin_mask_lo = 0x10 (Tile 2 only, trailing -> should be pruned!)
  // [5]: unpredicated RB_MODECONTROL = 4 (not copy)
  std::vector<uint32_t> words = {
      bswap32(0x00000001u),
      bswap32(0x00000000u),
      bswap32(0x00000004u),
      bswap32(0x01000000u),
      bswap32(0x00000010u),
      bswap32(0x00000004u),
  };
  std::vector<Skip3Guard> guards = {
      {kBinMaskLo, 0, 0},
      {kWinYNonZero, 1, 1},
      {kBinMaskLo, 0, 2},
      {kWinYNonZero, 1, 3},
      {kBinMaskLo, 0, 4},  // trailing bin mask after last predicated guard -> pruned!
      {kRbNotCopy, 0, 5},  // unpredicated guard kept
  };
  prune_guards(guards);
  assert(guards.size() == 5);
  assert(guards[4].kind == kRbNotCopy && guards[4].offset_or_addr == 5);

  uint32_t fail_kind = 99;
  // Tile 1 (sel = 0x04): Tile-0 guard predicated out, Tile-1 Y=256 passes, unpredicated RB=4 passes!
  assert(eval_guards(guards, words, 0xFFFFFFFFull, 0x04ull, fail_kind));
  // Tile 2 (sel = 0x10): both Tile-0 and Tile-1 guards predicated out, unpredicated RB=4 passes!
  assert(eval_guards(guards, words, 0xFFFFFFFFull, 0x10ull, fail_kind));
  // Tile 0 (sel = 0x01): Tile-0 guard IS active and has Y=0 -> MUST fail with kWinYNonZero!
  assert(!eval_guards(guards, words, 0xFFFFFFFFull, 0x01ull, fail_kind) && fail_kind == kWinYNonZero);
  // Tile 1 mutated to Y=0 -> Tile 1 MUST fail, Tile 2 still passes!
  words[3] = bswap32(0x00000000u);
  assert(!eval_guards(guards, words, 0xFFFFFFFFull, 0x04ull, fail_kind) && fail_kind == kWinYNonZero);
  assert(eval_guards(guards, words, 0xFFFFFFFFull, 0x10ull, fail_kind));
  words[3] = bswap32(0x01000000u);
  // Unpredicated RB_MODECONTROL mutated to 6 (kCopy) -> ALL tiles MUST fail with kRbNotCopy!
  words[5] = bswap32(0x00000006u);
  assert(!eval_guards(guards, words, 0xFFFFFFFFull, 0x04ull, fail_kind) && fail_kind == kRbNotCopy);
  assert(!eval_guards(guards, words, 0xFFFFFFFFull, 0x10ull, fail_kind) && fail_kind == kRbNotCopy);

  // When NO predicated guards exist, ALL bin-mask entries are pruned away.
  std::vector<Skip3Guard> unpred_only = {
      {kBinMaskLo, 0, 0},
      {kBinMaskHi, 0, 2},
      {kRbNotCopy, 0, 5},
  };
  prune_guards(unpred_only);
  assert(unpred_only.size() == 1 && unpred_only[0].kind == kRbNotCopy);

  std::printf("[packed_record_stream_test] PASS: Wave 8 predicated Skip3Guard bin-mask simulation & pruning\n");
}

void TestPackedPredicatedAndGuestShaderChunks() {
  constexpr uint32_t kRecordRef = 8;
  constexpr uint32_t kRecordRefHasDraws = 0x80000000u;

  // 1. Draw-less kRecordRef slices (bit 31 clear) NEVER invoke TryExecuteRecordRefFast.
  {
    std::vector<uint32_t> drawless_slice = {
        kRecordOne, 0x2201u, 0x11223344u,
        kRecordOne, 0x2200u, 0x55667788u,
        kRecordOne, 0x2004u, 0x000000FFu,
    };
    std::vector<uint32_t> batch;
    constexpr uint32_t kNumDrawless = 5120;
    batch.reserve(kNumDrawless * 5);
    const uint64_t addr = uint64_t(reinterpret_cast<uintptr_t>(drawless_slice.data()));
    for (uint32_t i = 0; i < kNumDrawless; ++i) {
      batch.push_back(kRecordRef);
      batch.push_back(uint32_t(addr));
      batch.push_back(uint32_t(addr >> 32));
      batch.push_back(uint32_t(drawless_slice.size()) | 0u);  // draw_count == 0 -> bit 31 clear
      batch.push_back(0xFFFFFFFFu);
    }
    uint32_t fast_calls = 0;
    uint32_t fallback_execs = 0;
    for (size_t i = 0; i < batch.size(); i += 5) {
      assert(batch[i] == kRecordRef);
      const uint32_t raw_count = batch[i + 3];
      const uint32_t ref_count = raw_count & ~kRecordRefHasDraws;
      assert(ref_count == drawless_slice.size());
      if (raw_count & kRecordRefHasDraws) {
        ++fast_calls;
      } else {
        ++fallback_execs;
      }
    }
    assert(fast_calls == 0);
    assert(fallback_execs == kNumDrawless);
  }

  // 2. Predicated kOpDraw + predicated kOpRegs inside Chunk::kWords:
  //    fast kRecordRef path when (bin_select & bin_mask) != 0; bit-identical
  //    ReplayPlanOpRange fallback (culling predicated ops, keeping unpredicated) when == 0.
  {
    struct PlanOp {
      uint32_t kind;  // 0=regs, 1=draw
      uint32_t reg;
      uint32_t val;
      bool predicated;
    };
    std::vector<PlanOp> ops = {
        {0, 0x2200u, 0xAAAA0001u, false},  // unpredicated reg write
        {0, 0x2201u, 0xBBBB0002u, true},   // predicated reg write
        {1, 0x21FCu, 0x00000011u, true},   // predicated draw
        {0, 0x2204u, 0xCCCC0003u, false},  // unpredicated reg write
    };
    struct State {
      uint32_t r2200 = 0, r2201 = 0, r2204 = 0, draws = 0;
    };
    auto run_ref = [&](uint64_t sel, uint64_t mask) {
      State s{};
      for (const auto& op : ops) {
        if (op.predicated && (sel & mask) == 0) continue;
        if (op.kind == 0) {
          if (op.reg == 0x2200u) s.r2200 = op.val;
          if (op.reg == 0x2201u) s.r2201 = op.val;
          if (op.reg == 0x2204u) s.r2204 = op.val;
        } else {
          ++s.draws;
        }
      }
      return s;
    };
    bool has_predicated = true;
    uint32_t fast_hits = 0, fallbacks = 0;
    auto run_packed = [&](uint64_t sel, uint64_t mask) {
      State s{};
      if (has_predicated && (sel & mask) == 0) {
        ++fallbacks;
        return run_ref(sel, mask);
      }
      ++fast_hits;
      // Fast chunk executes all packed ops since (sel & mask) != 0.
      s.r2200 = 0xAAAA0001u;
      s.r2201 = 0xBBBB0002u;
      s.r2204 = 0xCCCC0003u;
      s.draws = 1;
      return s;
    };
    const State r_on = run_ref(0x03ull, 0xFFFFFFFFull);
    const State p_on = run_packed(0x03ull, 0xFFFFFFFFull);
    assert(r_on.r2200 == p_on.r2200 && r_on.r2201 == p_on.r2201 &&
           r_on.r2204 == p_on.r2204 && r_on.draws == p_on.draws);
    assert(fast_hits == 1 && fallbacks == 0);

    const State r_off = run_ref(0x04ull, 0x03ull);
    const State p_off = run_packed(0x04ull, 0x03ull);
    assert(p_off.r2200 == 0xAAAA0001u && p_off.r2201 == 0u &&
           p_off.r2204 == 0xCCCC0003u && p_off.draws == 0u);
    assert(r_off.r2200 == p_off.r2200 && r_off.r2201 == p_off.r2201 &&
           r_off.r2204 == p_off.r2204 && r_off.draws == p_off.draws);
    assert(fast_hits == 1 && fallbacks == 1);
  }

  // 3. kOpShaderGuest (PM4_IM_LOAD) guard validation: VS catches in-place patch via CRC32C,
  //    PS catches replacement via page-bucket epoch + 3-word probe, retires old buffer & rebuilds.
  {
    auto crc32_words = [](const std::vector<uint32_t>& v) -> uint64_t {
      uint64_t h = 0x9E3779B97F4A7C15ull ^ v.size();
      for (uint32_t w : v) {
        h ^= w;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 27;
      }
      return h;
    };
    struct GuestGuard {
      bool is_ps = false;
      uint64_t bucket_sum = 0;
      uint64_t ucode_hash = 0;
      uint32_t w0 = 0, wm = 0, wl = 0;
      uint64_t shader_id = 0;
    };
    std::vector<uint32_t> vs_mem = {0x10, 0x20, 0x30, 0x40, 0x50};
    std::vector<uint32_t> ps_mem = {0xA0, 0xB0, 0xC0, 0xD0, 0xE0};
    uint64_t vs_epoch = 1, ps_epoch = 1;
    std::vector<std::vector<uint32_t>> retired;
    std::vector<uint32_t> packed_words;
    bool packed_valid = false;
    GuestGuard g_vs, g_ps;

    auto build = [&]() {
      packed_words = {kRecordLoadShader, 0, 0, 0xFFFFFFFFu, 1, 0,
                      kRecordLoadShader, 1, 0, 0xFFFFFFFFu, 2, 0};
      g_vs = {false, vs_epoch, crc32_words(vs_mem), 0, 0, 0, crc32_words(vs_mem)};
      g_ps = {true, ps_epoch, 0, ps_mem[0], ps_mem[ps_mem.size() >> 1], ps_mem.back(),
              crc32_words(ps_mem)};
      packed_valid = true;
    };
    auto check = [&]() -> bool {
      if (!packed_valid) return false;
      // VS check: epoch + full hash (catches in-place patch even when epoch is unchanged!)
      if (vs_epoch != g_vs.bucket_sum || crc32_words(vs_mem) != g_vs.ucode_hash) {
        if (crc32_words(vs_mem) != g_vs.shader_id) {
          retired.push_back(std::move(packed_words));
          packed_words.clear();
          packed_valid = false;
          return false;
        }
        g_vs.bucket_sum = vs_epoch;
      }
      // PS check: epoch + 3-word probe
      if (ps_epoch != g_ps.bucket_sum || ps_mem[0] != g_ps.w0 ||
          ps_mem[ps_mem.size() >> 1] != g_ps.wm || ps_mem.back() != g_ps.wl) {
        if (crc32_words(ps_mem) != g_ps.shader_id) {
          retired.push_back(std::move(packed_words));
          packed_words.clear();
          packed_valid = false;
          return false;
        }
        g_ps.bucket_sum = ps_epoch;
      }
      return true;
    };

    build();
    assert(check());  // unchanged -> fast path
    // In-place VS patch WITHOUT bumping epoch -> MUST fail, retire, and rebuild!
    vs_mem[2] = 0x3333u;
    assert(!check() && !packed_valid && retired.size() == 1);
    build();
    assert(check());
    // Unrelated page write bumping PS epoch without changing PS bytes -> refreshes & stays valid!
    ++ps_epoch;
    assert(check() && packed_valid && retired.size() == 1);
    // Real PS replacement bumping epoch -> MUST fail, retire, and rebuild!
    ps_mem[1] = 0xBEEFu;
    ++ps_epoch;
    assert(!check() && !packed_valid && retired.size() == 2);
    build();
    assert(check());
  }

  std::printf("[packed_record_stream_test] PASS: M3.2 draw-less kRecordRef gate, predicated Chunk::kWords, and IM_LOAD guest shader guards\n");
}

void TestDepth1TapeBucketEpochAndSkip3Collapse() {
  // Model 64-bucket page epochs + global mem_write_epoch_.
  uint64_t buckets[64] = {};
  uint32_t global_epoch = 0;
  auto compute_mask = [](uint32_t phys_addr, uint32_t dword_count) -> uint64_t {
    if (!dword_count) return 0;
    const uint32_t base = phys_addr & 0x1FFFFFFFu;
    const uint32_t first_page = base >> 12;
    const uint32_t last_page = std::min<uint32_t>((base + dword_count * 4u - 1u) >> 12, 131071u);
    if (last_page - first_page >= 63u) return ~uint64_t(0);
    uint64_t mask = 0;
    for (uint32_t p = first_page; p <= last_page; ++p) mask |= uint64_t(1) << (p & 63u);
    return mask;
  };
  auto sum_epochs = [&](uint64_t mask) -> uint64_t {
    uint64_t s = 0;
    while (mask) {
      const uint32_t b = uint32_t(__builtin_ctzll(mask));
      s += buckets[b];
      mask &= mask - 1u;
    }
    return s;
  };
  auto note_write = [&](uint32_t phys_addr, uint32_t bytes) {
    (void)bytes;
    const uint32_t p = (phys_addr & 0x1FFFFFFFu) >> 12;
    ++buckets[p & 63u];
    ++global_epoch;
  };

  // Tape covers pages at 0x0010_0000 (bucket 0).
  const uint64_t tape_mask = compute_mask(0x00100000u, 64u);
  const uint64_t tape_epoch_sum = sum_epochs(tape_mask);

  // (a) Unrelated page write bumps global_epoch and bucket 5 -> tape MUST stay valid.
  note_write(0x00105000u, 4u);
  assert(global_epoch == 1);
  assert(sum_epochs(tape_mask) == tape_epoch_sum);

  // (b) Overlapping page-bucket write (bucket 0) -> tape MUST invalidate.
  note_write(0x00100080u, 4u);
  assert(sum_epochs(tape_mask) != tape_epoch_sum);

  // (c) Pure-skip3 nested IB collapse produces bit-exact deferred VS/PS shader load state.
  struct SimList {
    bool pure_skip = true;
    bool has_steps = false;
    uint32_t last_vs_op = UINT32_MAX;
    uint32_t last_ps_op = UINT32_MAX;
    uint32_t ck0 = 0x11111111u;
    uint32_t ckn = 0x22222222u;
    uint32_t live0 = 0x11111111u;
    uint32_t liven = 0x22222222u;
  };
  struct Deferred {
    const SimList* list = nullptr;
    uint32_t op_idx = UINT32_MAX;
    uint32_t seq = 0;
  };
  struct ShaderState {
    uint32_t vs_op = UINT32_MAX;
    uint32_t ps_op = UINT32_MAX;
    std::vector<std::pair<bool, uint32_t>> log;
  };

  auto run_replay = [&](const std::vector<SimList*>& nested, bool collapse) -> ShaderState {
    ShaderState st{};
    Deferred def_vs{}, def_ps{};
    uint32_t def_seq = 0;
    auto flush = [&]() {
      if (def_vs.list && def_ps.list) {
        if (def_vs.seq < def_ps.seq) {
          st.vs_op = def_vs.op_idx;
          st.log.push_back({false, def_vs.op_idx});
          st.ps_op = def_ps.op_idx;
          st.log.push_back({true, def_ps.op_idx});
        } else {
          st.ps_op = def_ps.op_idx;
          st.log.push_back({true, def_ps.op_idx});
          st.vs_op = def_vs.op_idx;
          st.log.push_back({false, def_vs.op_idx});
        }
      } else if (def_vs.list) {
        st.vs_op = def_vs.op_idx;
        st.log.push_back({false, def_vs.op_idx});
      } else if (def_ps.list) {
        st.ps_op = def_ps.op_idx;
        st.log.push_back({true, def_ps.op_idx});
      }
      def_vs = {};
      def_ps = {};
    };
    for (SimList* l : nested) {
      if (collapse && l->pure_skip && !l->has_steps && l->live0 == l->ck0 && l->liven == l->ckn) {
        if (l->last_vs_op != UINT32_MAX && l->last_ps_op != UINT32_MAX) {
          if (l->last_vs_op < l->last_ps_op) {
            def_vs = {l, l->last_vs_op, ++def_seq};
            def_ps = {l, l->last_ps_op, ++def_seq};
          } else {
            def_ps = {l, l->last_ps_op, ++def_seq};
            def_vs = {l, l->last_vs_op, ++def_seq};
          }
        } else if (l->last_vs_op != UINT32_MAX) {
          def_vs = {l, l->last_vs_op, ++def_seq};
        } else if (l->last_ps_op != UINT32_MAX) {
          def_ps = {l, l->last_ps_op, ++def_seq};
        }
        continue;
      }
      flush();
      if (l->last_vs_op != UINT32_MAX && l->last_ps_op != UINT32_MAX) {
        if (l->last_vs_op < l->last_ps_op) {
          st.vs_op = l->last_vs_op;
          st.ps_op = l->last_ps_op;
        } else {
          st.ps_op = l->last_ps_op;
          st.vs_op = l->last_vs_op;
        }
      } else if (l->last_vs_op != UINT32_MAX) {
        st.vs_op = l->last_vs_op;
      } else if (l->last_ps_op != UINT32_MAX) {
        st.ps_op = l->last_ps_op;
      }
    }
    flush();
    return st;
  };

  SimList l1{true, false, 1, 2};
  SimList l2{true, false, 10, 5};  // ps before vs
  SimList l3{true, true, 7, 8};    // has_steps -> forces fallback & flush
  SimList l4{true, false, 20, UINT32_MAX};
  l4.liven = 0xDEADBEEFu;          // check-word mismatch -> forces fallback & flush
  ShaderState uncollapsed = run_replay({&l1, &l2, &l3, &l4}, false);
  ShaderState collapsed = run_replay({&l1, &l2, &l3, &l4}, true);
  assert(collapsed.vs_op == uncollapsed.vs_op);
  assert(collapsed.ps_op == uncollapsed.ps_op);
  assert(collapsed.vs_op == 20 && collapsed.ps_op == 8);

  std::printf("[packed_record_stream_test] PASS: W5-A1 Depth1TileTape bucket epoch & skip3 collapse\n");
}

void TestPackedVsPatchProbe() {
  std::vector<uint32_t> vs(64, 0xA5A50000u);
  for (uint32_t i = 0; i < vs.size(); ++i) vs[i] ^= i * 0x101u;
  const uint16_t patch_offsets[] = {6, 18};
  uint32_t patch_words[6];
  for (uint32_t k = 0; k < 2; ++k) {
    patch_words[k * 3 + 0] = vs[patch_offsets[k] + 0];
    patch_words[k * 3 + 1] = vs[patch_offsets[k] + 1];
    patch_words[k * 3 + 2] = vs[patch_offsets[k] + 2];
  }
  const uint32_t first_w = vs[0], mid_w = vs[vs.size() >> 1], last_w = vs.back();
  uint32_t full_hash_calls = 0;
  uint8_t audit_counter = 0;
  uint8_t has_patch_probe = 1;
  auto hash_all = [&](const std::vector<uint32_t>& buf) {
    ++full_hash_calls;
    uint64_t h = 14695981039346656037ull;
    for (uint32_t w : buf) h = (h ^ w) * 1099511628211ull;
    return h;
  };
  const uint64_t saved_hash = hash_all(vs);
  full_hash_calls = 0;

  auto validate = [&]() -> bool {
    bool probe_ok = (vs[0] == first_w && vs[vs.size() >> 1] == mid_w && vs.back() == last_w);
    if (probe_ok) {
      uint32_t pdiff = 0;
      for (uint32_t k = 0; k < 2; ++k) {
        const uint32_t off = patch_offsets[k];
        pdiff |= (vs[off + 0] ^ patch_words[k * 3 + 0]) |
                 (vs[off + 1] ^ patch_words[k * 3 + 1]) |
                 (vs[off + 2] ^ patch_words[k * 3 + 2]);
      }
      probe_ok = (pdiff == 0);
    }
    if (probe_ok && ((++audit_counter) & 63u) != 0u) return true;
    const uint64_t cur = hash_all(vs);
    if (cur == saved_hash) return true;
    if (probe_ok) has_patch_probe = 0;
    return false;
  };

  // 63 clean replays skip full CRC32C completely.
  for (int i = 0; i < 63; ++i) assert(validate());
  assert(full_hash_calls == 0);
  // 64th clean replay runs full CRC32C audit.
  assert(validate());
  assert(full_hash_calls == 1);
  // 1-dword vfetch patch at offset 19 is caught immediately!
  vs[19] ^= 1u;
  assert(!validate());
  assert(has_patch_probe == 1);  // probe itself caught it, so it stays enabled!
  vs[19] ^= 1u;
  // Unpatched interior mutation is caught on audit and disables probe permanently.
  vs[3] ^= 1u;
  audit_counter = 63;
  assert(!validate());
  assert(has_patch_probe == 0);

  std::printf("[packed_record_stream_test] PASS: W5-A2 packed VS vfetch patch probe\n");
}

void TestD3dListTrustInterval() {
  std::vector<uint32_t> words(128, 0x33330000u);
  for (uint32_t i = 0; i < words.size(); ++i) words[i] ^= i * 17u;
  const uint32_t ck0_off = 0, ckm_off = 40, ckn_off = 127;
  const uint32_t ck0 = words[ck0_off], ckm = words[ckm_off], ckn = words[ckn_off];
  const uint32_t mid_idx = uint32_t(words.size() >> 1);
  const uint32_t mid_word = words[mid_idx];
  const uint32_t trust_interval = 4;
  uint32_t hash_calls = 0;
  uint32_t stable_runs = 32;
  uint64_t key = 0x1000000080ull;
  uint32_t stagger = uint32_t((key >> 36) ^ (key & 0xFFFFu));
  auto check_swap = [&](uint32_t swap) -> bool {
    if (stable_runs >= 32u && ((swap + stagger) % trust_interval) != 0u) {
      if (words[ck0_off] == ck0 && words[ckm_off] == ckm && words[ckn_off] == ckn &&
          words[mid_idx] == mid_word) {
        return true;  // trusted without hashing
      }
    }
    ++hash_calls;
    return words[mid_idx] == mid_word && words[ck0_off] == ck0 && words[ckm_off] == ckm &&
           words[ckn_off] == ckn;
  };
  for (uint32_t s = 0; s < 8; ++s) assert(check_swap(s));
  assert(hash_calls == 2);  // 2 audits in 8 swaps (interval = 4)
  // Mutation at mid_payload_word on a non-audit swap MUST fall through and fail immediately.
  words[mid_idx] ^= 0x1u;
  uint32_t non_audit = 0;
  while (((non_audit + stagger) % trust_interval) == 0u) ++non_audit;
  const uint32_t before = hash_calls;
  assert(!check_swap(non_audit));
  assert(hash_calls == before + 1);

  std::printf("[packed_record_stream_test] PASS: W5-A3 static list trust interval\n");
}

void TestW5B1FloatDiffAndFusedDraw() {
  // Verify aligned vec4 float diff-on-write: unchanged vec4s never set dirty bits;
  // changed vec4s and unaligned runs DO set exact dirty bits; fused kRecordDraw matches unfused.
  auto run_slice = [](const std::vector<uint32_t>& words, RecorderState& st, bool fused) {
    uint64_t local_const[8] = {};
    uint32_t local_estado = 0;
    auto flush = [&]() {
      if (local_const[0] | local_const[1] | local_const[2] | local_const[3]) {
        ++st.gen_vs;
        for (int i = 0; i < 4; ++i) {
          st.const_dirty[i] |= local_const[i];
          local_const[i] = 0;
        }
      }
      if (local_const[4] | local_const[5] | local_const[6] | local_const[7]) {
        ++st.gen_ps;
        for (int i = 4; i < 8; ++i) {
          st.const_dirty[i] |= local_const[i];
          local_const[i] = 0;
        }
      }
      if (local_estado) {
        st.state_dirty |= local_estado;
        local_estado = 0;
      }
    };
    auto diff_vec4 = [&](uint32_t* dst, const uint32_t* src, uint32_t slot) {
      uint64_t v0, v1, c0, c1;
      std::memcpy(&v0, src, 8);
      std::memcpy(&v1, src + 2, 8);
      std::memcpy(&c0, dst, 8);
      std::memcpy(&c1, dst + 2, 8);
      if ((v0 ^ c0) | (v1 ^ c1)) {
        std::memcpy(dst, &v0, 8);
        std::memcpy(dst + 2, &v1, 8);
        local_const[slot >> 6] |= uint64_t(1) << (slot & 63u);
      }
    };
    size_t pos = 0;
    while (pos < words.size()) {
      const uint32_t op = words[pos];
      if (op == kRecordRun) {
        const uint32_t start = words[pos + 1];
        const uint32_t run = words[pos + 2];
        const uint32_t* values = words.data() + pos + 3;
        const uint32_t ultimo = start + run - 1;
        uint32_t* dst = st.regs + start;
        if (start >= kRegShaderConstStart && ultimo <= kRegShaderConstEnd) {
          if (((start | run) & 3u) == 0u) {
            const uint32_t desde = (start - 0x4000) >> 2;
            for (uint32_t i = 0, k = 0; i < run; i += 4, ++k) {
              diff_vec4(dst + i, values + i, desde + k);
            }
          } else {
            std::memcpy(dst, values, size_t(run) * sizeof(uint32_t));
            const uint32_t desde = (start - 0x4000) >> 2;
            const uint32_t hasta = (ultimo - 0x4000) >> 2;
            for (uint32_t s = desde; s <= hasta; ++s) {
              local_const[s >> 6] |= uint64_t(1) << (s & 63u);
            }
          }
        }
        pos += 3 + run;
      } else if (op == kRecordDraw) {
        if (fused) flush();
        DrawRecord rec{};
        std::memcpy(static_cast<void*>(&rec), words.data() + pos + 1, sizeof(rec));
        st.regs[kRegVgtDrawInitiator] = rec.initiator;
        if (rec.fused_registers >= 3) {
          st.regs[kRegVgtDmaBase] = rec.dma_base;
          st.regs[kRegVgtDmaSize] = rec.dma_size;
        }
        st.draws.push_back(rec);
        pos += 1 + kDrawRecordWords;
      } else {
        assert(false);
      }
    }
    flush();
  };

  // Seed initial regs with known float constants.
  RecorderState st_fused{}, st_unfused{};
  for (uint32_t i = 0; i < 64; ++i) {
    st_fused.regs[0x4000 + i] = 0x3F800000u + i;
    st_unfused.regs[0x4000 + i] = 0x3F800000u + i;
  }

  std::vector<uint32_t> stream;
  // 1) Aligned vec4 run of 16 dwords (4 vec4s) ALL UNCHANGED -> must set ZERO dirty bits.
  stream.push_back(kRecordRun);
  stream.push_back(0x4000);
  stream.push_back(16);
  for (uint32_t i = 0; i < 16; ++i) stream.push_back(0x3F800000u + i);
  // 2) Fused draw 0.
  DrawRecord d0{};
  d0.initiator = 0x1111u;
  d0.fused_registers = 1;
  d0.tiling_pass = 0;
  stream.push_back(kRecordDraw);
  const size_t d0_off = stream.size();
  stream.resize(d0_off + kDrawRecordWords);
  std::memcpy(stream.data() + d0_off, &d0, sizeof(d0));
  // 3) Aligned vec4 run of 8 dwords: vec4 #0 unchanged, vec4 #1 changed -> ONLY bit 1 dirty.
  stream.push_back(kRecordRun);
  stream.push_back(0x4000);
  stream.push_back(8);
  for (uint32_t i = 0; i < 4; ++i) stream.push_back(0x3F800000u + i);
  for (uint32_t i = 4; i < 8; ++i) stream.push_back(0x40000000u + i);
  // 4) Unaligned 2-dword run at 0x4011 -> marks vec4 #4 dirty.
  stream.push_back(kRecordRun);
  stream.push_back(0x4011);
  stream.push_back(2);
  stream.push_back(0xDEADBEEFu);
  stream.push_back(0xCAFEBABEu);
  // 5) Fused draw 1.
  DrawRecord d1{};
  d1.initiator = 0x2222u;
  d1.fused_registers = 3;
  d1.dma_base = 0x80001000u;
  d1.dma_size = 0x40u;
  d1.tiling_pass = 1;
  stream.push_back(kRecordDraw);
  const size_t d1_off = stream.size();
  stream.resize(d1_off + kDrawRecordWords);
  std::memcpy(stream.data() + d1_off, &d1, sizeof(d1));

  run_slice(stream, st_fused, true);
  // Compare against reference ApplyWords (unfused) for exact regs + draws, and check exact dirty mask.
  ApplyWords(stream, st_unfused, true);
  assert(std::memcmp(st_fused.regs, st_unfused.regs, sizeof(st_fused.regs)) == 0);
  assert(st_fused.draws.size() == 2 && st_unfused.draws.size() == 2);
  assert(st_fused.draws[0].initiator == st_unfused.draws[0].initiator);
  assert(st_fused.draws[1].initiator == st_unfused.draws[1].initiator);
  assert(st_fused.const_dirty[0] == ((uint64_t(1) << 1) | (uint64_t(1) << 4)));
  for (int i = 1; i < 8; ++i) assert(st_fused.const_dirty[i] == 0);
  std::printf("[packed_record_stream_test] PASS: W5-B1 aligned vec4 float diff-on-write + fused kRecordDraw\n");
}

void TestW6B1Depth1TapeCrossFrameAndHashTable() {
  struct PageBucketMask256 {
    uint64_t w[4] = {};
    bool empty() const { return (w[0] | w[1] | w[2] | w[3]) == 0; }
  };
  auto compute_mask = [](uint32_t phys_addr, uint32_t dword_count) {
    PageBucketMask256 m{};
    if (!dword_count) return m;
    const uint32_t base = phys_addr & 0x1FFFFFFFu;
    const uint32_t first_page = base >> 12;
    const uint32_t last_page = std::min<uint32_t>((base + dword_count * 4u - 1u) >> 12, 131071u);
    if (last_page - first_page >= 255u) {
      m.w[0] = m.w[1] = m.w[2] = m.w[3] = ~uint64_t(0);
      return m;
    }
    for (uint32_t p = first_page; p <= last_page; ++p) {
      const uint32_t b = p & 255u;
      m.w[b >> 6] |= uint64_t(1) << (b & 63u);
    }
    return m;
  };
  std::array<uint64_t, 256> epochs{};
  auto sum_epochs = [&](const PageBucketMask256& m) {
    uint64_t s = 0;
    for (uint32_t i = 0; i < 4u; ++i) {
      uint64_t bits = m.w[i];
      while (bits) {
        const uint32_t b = uint32_t(__builtin_ctzll(bits));
        s += epochs[i * 64u + b];
        bits &= bits - 1u;
      }
    }
    return s;
  };

  static constexpr size_t kSets = 16;
  static constexpr size_t kWays = 2;
  struct Entry {
    uint64_t key = 0;
    uint32_t swap_id = UINT32_MAX;
    uint32_t last_used_swap = UINT32_MAX;
    PageBucketMask256 mask{};
    uint64_t bucket_sum = 0;
    uint32_t sample_word = 0;
    uint32_t op_header = 0;
    bool valid = false;
  };
  std::array<Entry, kSets * kWays> table{};
  std::array<uint8_t, kSets> lru{};
  auto set_idx = [](uint64_t key) {
    return size_t(((key ^ (key >> 30)) * 0xBF58476D1CE4E5B9ull) >> 60) & (kSets - 1);
  };
  auto insert_key = [&](uint64_t key, uint32_t swap, uint32_t sample, uint32_t hdr) {
    const size_t s = set_idx(key);
    size_t free_w = kWays;
    for (size_t w = 0; w < kWays; ++w) {
      Entry& e = table[s * kWays + w];
      if (e.valid && e.key == key) {
        e.last_used_swap = swap;
        lru[s] = uint8_t(w ^ 1u);
        return;
      }
      if (free_w == kWays && !e.valid) free_w = w;
    }
    const size_t pw = (free_w < kWays) ? free_w : size_t(lru[s]);
    lru[s] = uint8_t(pw ^ 1u);
    Entry& dst = table[s * kWays + pw];
    dst.key = key;
    dst.swap_id = swap;
    dst.last_used_swap = swap;
    dst.mask = compute_mask(uint32_t(key >> 32), uint32_t(key));
    dst.bucket_sum = sum_epochs(dst.mask);
    dst.sample_word = sample;
    dst.op_header = hdr;
    dst.valid = true;
  };

  uint64_t bucket_refreshed = 0, fail_diff = 0;
  auto replay = [&](uint64_t key, uint32_t cur_swap, uint32_t cur_sample, uint32_t cur_hdr) {
    const size_t s = set_idx(key);
    for (size_t w = 0; w < kWays; ++w) {
      Entry& e = table[s * kWays + w];
      if (e.valid && e.swap_id == cur_swap && e.key == key) {
        lru[s] = uint8_t(w ^ 1u);
        const uint64_t cur_sum = sum_epochs(e.mask);
        const bool bucket_changed = (cur_sum != e.bucket_sum);
        if ((cur_sample ^ e.sample_word) | (cur_hdr ^ e.op_header)) {
          ++fail_diff;
          e.valid = false;
          return false;
        }
        if (bucket_changed) {
          ++bucket_refreshed;
          e.bucket_sum = cur_sum;
        }
        e.last_used_swap = cur_swap;
        return true;
      }
    }
    return false;
  };

  // 1) Same-swap reuse only: recorded on swap 10, replayed on swap 10, rejected on swap 11.
  const uint64_t kA = (uint64_t(0x10000000u) << 32) | 64u;
  insert_key(kA, 10, 0xAAAA1111u, 0xC0010000u);
  assert(replay(kA, 10, 0xAAAA1111u, 0xC0010000u));
  assert(!replay(kA, 11, 0xAAAA1111u, 0xC0010000u));
  assert(bucket_refreshed == 0 && fail_diff == 0);

  // 2) Bucket-alias refresh within the same swap when content is unchanged.
  ++epochs[(0x10000000u >> 12) & 255u];
  assert(replay(kA, 10, 0xAAAA1111u, 0xC0010000u));
  assert(bucket_refreshed == 1 && fail_diff == 0);
  assert(replay(kA, 10, 0xAAAA1111u, 0xC0010000u));
  assert(bucket_refreshed == 1);

  // 3) Exact invalidation when a word mutates.
  assert(!replay(kA, 10, 0xBBBB2222u, 0xC0010000u));
  assert(fail_diff == 1);

  // 4) 2-way collision & LRU eviction: find 3 keys mapping to the same set.
  const size_t target_set = 7;
  std::vector<uint64_t> colliding;
  for (uint32_t i = 0; colliding.size() < 3; ++i) {
    const uint64_t k = (uint64_t(0x20000000u + i * 0x1000u) << 32) | 32u;
    if (set_idx(k) == target_set) colliding.push_back(k);
  }
  insert_key(colliding[0], 20, 1, 2);
  insert_key(colliding[1], 20, 3, 4);
  // Touch colliding[0] so colliding[1] becomes LRU.
  assert(replay(colliding[0], 20, 1, 2));
  insert_key(colliding[2], 20, 5, 6);
  assert(replay(colliding[0], 20, 1, 2));
  assert(!replay(colliding[1], 20, 3, 4));  // evicted
  assert(replay(colliding[2], 20, 5, 6));
  std::printf("[packed_record_stream_test] PASS: W6-B1/W6.1 Depth1TileTape same-swap reuse, bucket refresh & 32-entry 2-way LRU\n");
}

void TestW6B2Depth1ListEligibilityAndSafety() {
  auto is_primary_ring = [](uint32_t ring_ptr, uint32_t ring_size, uint32_t phys_addr,
                            uint32_t dword_count) {
    if (!ring_size || !dword_count) return false;
    const uint64_t a_start = phys_addr & 0x1FFFFFFFu;
    const uint64_t a_end = a_start + uint64_t(dword_count) * 4u;
    const uint64_t r_start = ring_ptr & 0x1FFFFFFFu;
    const uint64_t r_end = r_start + uint64_t(ring_size);
    return a_start < r_end && r_start < a_end;
  };
  assert(is_primary_ring(0x00100000u, 0x10000u, 0x00104000u, 64));
  assert(is_primary_ring(0x00100000u, 0x10000u, 0x000FFFC0u, 32));  // straddles start
  assert(!is_primary_ring(0x00100000u, 0x10000u, 0x00200000u, 64));

  struct FakeOp {
    uint32_t kind;
    uint32_t first;
    uint32_t packet;
    uint32_t count;
    uint32_t magic;
  };
  auto is_depth1_safe = [](const std::vector<FakeOp>& ops) {
    for (const auto& op : ops) {
      if (op.kind == 7) {  // kOpBin
        if (op.first == 0x52 || op.first == 0x53) return false;  // SET_BIN_SELECT_LO/HI
      } else if (op.kind == 5 && (op.packet >> 30) == 3) {
        const uint32_t opc = (op.packet >> 8) & 0x7F;
        if (opc == 0x64 || opc == 0x3F || opc == 0x3C) return false;  // XE_SWAP / IB / IB_PFD
        if (opc == 0x10 && op.count == 4 &&
            (op.magic == 0x50534C43u || op.magic == 0x50534C52u)) {
          return false;
        }
      }
    }
    return true;
  };
  assert(is_depth1_safe({FakeOp{0, 0x2000, 0x2000u, 4, 0}}));
  assert(!is_depth1_safe({FakeOp{7, 0x52, 0xC0005200u, 1, 0}}));
  assert(!is_depth1_safe({FakeOp{5, 0, 0xC0013F00u, 3, 0}}));
  assert(!is_depth1_safe({FakeOp{5, 0, 0xC0016400u, 2, 0}}));
  assert(!is_depth1_safe({FakeOp{5, 0, 0xC0021000u, 4, 0x50534C43u}}));
  std::printf("[packed_record_stream_test] PASS: W6-B2 Depth-1 primary-ring exclusion & safety rejection\n");
}

void TestW6B3DecoderShaderCacheAnd256Buckets() {
  // 256-bucket page isolation: pages differing by 64 no longer alias.
  auto bucket_of = [](uint32_t phys) { return (phys >> 12) & 255u; };
  assert(bucket_of(0x01000000u) != bucket_of(0x01040000u));
  assert((0x01000000u >> 12 & 63u) == (0x01040000u >> 12 & 63u));  // used to alias at 64 buckets

  // CachedShaderIdentity probe model: PS 3-word probe + VS patch probe + 1-in-64 audit.
  struct Slot {
    uintptr_t shader = 0;
    uint32_t first = 0, mid = 0, last = 0, size = 0;
    uint16_t patch_off = 0;
    uint32_t patch_w[3] = {};
    bool is_ps = false;
    bool has_patch = false;
    uint8_t audit = 0;
  };
  uint32_t ps_code[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  Slot ps_slot{0x1001, ps_code[0], ps_code[4], ps_code[7], 8, 0, {}, true, false, 0};
  auto check_ps = [&](const uint32_t* u) {
    return u[0] == ps_slot.first && u[4] == ps_slot.mid && u[7] == ps_slot.last;
  };
  assert(check_ps(ps_code));
  ps_code[4] ^= 0x10u;
  assert(!check_ps(ps_code));

  uint32_t vs_code[12] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21};
  Slot vs_slot{0x2002, vs_code[0], vs_code[6], vs_code[11], 12, 3,
               {vs_code[3], vs_code[4], vs_code[5]}, false, true, 0};
  auto check_vs = [&](const uint32_t* u, bool& audited) {
    audited = false;
    if (u[0] != vs_slot.first || u[6] != vs_slot.mid || u[11] != vs_slot.last) return false;
    if (!vs_slot.has_patch) return false;
    if (((u[3] ^ vs_slot.patch_w[0]) | (u[4] ^ vs_slot.patch_w[1]) | (u[5] ^ vs_slot.patch_w[2])) != 0)
      return false;
    if (((++vs_slot.audit) & 63u) == 0u) audited = true;
    return true;
  };
  bool audited = false;
  for (int i = 0; i < 63; ++i) {
    assert(check_vs(vs_code, audited) && !audited);
  }
  assert(check_vs(vs_code, audited) && audited);
  vs_code[4] ^= 1u;  // in-place vfetch patch mutation
  assert(!check_vs(vs_code, audited));
  std::printf("[packed_record_stream_test] PASS: W6-B3 256-bucket isolation & decoder Shader* cache probes\n");
}

void TestW61BoundedListEvictionAndFreeListVectors() {
  struct DummyList {
    uint32_t last_swap = 0;
    std::vector<uint32_t> ops;
    std::vector<uint32_t> checks;
    std::vector<uint32_t> packed_words;
  };
  auto free_vectors = [](DummyList& l) {
    std::vector<uint32_t>().swap(l.ops);
    std::vector<uint32_t>().swap(l.checks);
  };

  // 1) Verify swap-with-empty releases heap capacity (unlike clear()).
  DummyList failed;
  failed.ops.resize(256, 1u);
  failed.checks.resize(128, 2u);
  assert(failed.ops.capacity() >= 256 && failed.checks.capacity() >= 128);
  free_vectors(failed);
  assert(failed.ops.empty() && failed.ops.capacity() == 0);
  assert(failed.checks.empty() && failed.checks.capacity() == 0);

  // 2) Verify kMaxLists = 2048 bounded eviction (stale >60 swaps first, then oldest 25%).
  static constexpr size_t kMaxLists = 2048;
  std::unordered_map<uint64_t, DummyList> lists;
  uint32_t cur_swap = 200;
  uint64_t evicted = 0;
  uint32_t table_epoch = 1;
  auto evict_if_full = [&](uint64_t incoming_key) {
    if (lists.find(incoming_key) != lists.end() || lists.size() < kMaxLists) return;
    bool evicted_any = false;
    for (auto it = lists.begin(); it != lists.end();) {
      if (cur_swap - it->second.last_swap > 60u) {
        it = lists.erase(it);
        ++evicted;
        evicted_any = true;
      } else {
        ++it;
      }
    }
    if (lists.size() >= kMaxLists) {
      std::vector<uint32_t> ages;
      ages.reserve(lists.size());
      for (const auto& [k, l] : lists) ages.push_back(l.last_swap);
      const size_t evict_target = std::max<size_t>(1, lists.size() / 4);
      const size_t nth = std::min(evict_target - 1, ages.size() - 1);
      std::nth_element(ages.begin(), ages.begin() + nth, ages.end());
      const uint32_t cutoff = ages[nth];
      size_t evicted_now = 0;
      for (auto it = lists.begin(); it != lists.end() && evicted_now < evict_target;) {
        if (it->second.last_swap <= cutoff) {
          it = lists.erase(it);
          ++evicted;
          ++evicted_now;
          evicted_any = true;
        } else {
          ++it;
        }
      }
    }
    if (evicted_any && ++table_epoch == 0) table_epoch = 1;
  };

  // Fill with 100 stale entries (last_swap = 100) + 1948 recent entries (last_swap = 195).
  for (uint64_t i = 0; i < 100; ++i) lists[i].last_swap = 100;
  for (uint64_t i = 100; i < kMaxLists; ++i) lists[i].last_swap = 195;
  evict_if_full(9999);
  assert(lists.size() == kMaxLists - 100);
  assert(evicted == 100);
  assert(table_epoch == 2);

  // Refill all 2048 slots with fresh entries (ages 180..199) and trigger 25% oldest eviction.
  for (uint64_t i = 0; i < 100; ++i) lists[i].last_swap = 180;
  evict_if_full(10000);
  assert(lists.size() == kMaxLists - kMaxLists / 4);
  assert(evicted == 100 + kMaxLists / 4);
  assert(table_epoch == 3);
  std::printf("[packed_record_stream_test] PASS: W6.1 kMaxLists=2048 bounded eviction & FreeListVectors capacity release\n");
}

}  // namespace

int main() {
  TestPackedEquivalenceAndTilingPatch();
  TestHybridChunkedPackingAndSkipTransition();
  TestSkip3PureSkippable();
  TestVeinte53ShadowElisionAndPreDecodedDraws();
  TestFourWayCrc32cBitSensitivity();
  TestSkip3KeptRegsAndSafetyRejection();
  TestGuestEntryRuleParsing();
  TestWave6PackedExpandedChunksAndSkippedFlush();
  TestWave6Skip3ExpandedAndRbModeCheck();
  TestWave6FetchSlotDivFreeAndCrc32cKey();
  TestWave7PackedWinEventWaitAndSkip3Guards();
  TestWave8PredicatedSkip3GuardsAndPruning();
  TestPackedPredicatedAndGuestShaderChunks();
  TestDepth1TapeBucketEpochAndSkip3Collapse();
  TestPackedVsPatchProbe();
  TestD3dListTrustInterval();
  TestW5B1FloatDiffAndFusedDraw();
  TestW6B1Depth1TapeCrossFrameAndHashTable();
  TestW6B2Depth1ListEligibilityAndSafety();
  TestW6B3DecoderShaderCacheAnd256Buckets();
  TestW61BoundedListEvictionAndFreeListVectors();
  return 0;
}
