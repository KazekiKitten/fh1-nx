// Host verification for Wave 2b-2:
// Models CommandProcessor::PacketWriteFloatConstantsHost (4-register vec4 fast path,
// <4 register sub-runs, >4 scalar/ARM64 fused wide path) and checks it against direct
// register application and a reference delta writer for losslessness, elision, and
// constant-run merging (merge_constant_runs_ on/off, kConstantRunMergeGap = 16).

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace {

constexpr uint32_t kRegisterCount = 0x5003;
constexpr uint32_t kConstFirst = 0x4000;
constexpr uint32_t kConstLast = 0x47FF;
constexpr uint32_t kMaxConstRegisters = kConstLast - kConstFirst + 1;
constexpr uint32_t kRecordRun = 0;
constexpr uint32_t kMergeGap = 16;
constexpr size_t kPublishThreshold = 65536;

struct RegFile {
  uint32_t values[kRegisterCount] = {};
  uint32_t& at(uint32_t i) { return values[i]; }
};

// Mirrors the relevant fields of CommandProcessor's record batch / constant-run state.
struct RecordState {
  std::vector<uint32_t> words;
  const void* last_batch = nullptr;
  size_t last_offset = 0;
  size_t last_end = 0;
  bool merge = true;
  uint64_t published_batches = 0;
  // All words ever emitted, in order (published batches + current batch).
  std::vector<uint32_t> stream;

  void ResetBatch() {
    PublishCurrent();
  }
  void Publish() {
    if (words.empty()) return;
    ++published_batches;
    stream.insert(stream.end(), words.begin(), words.end());
    last_batch = nullptr;
    words.clear();
  }
  void PublishCurrent() {
    Publish();
  }
  void Reserve(size_t n) { words.reserve(n); }
  void AppendWords(const uint32_t* dst, size_t n) {
    words.insert(words.end(), dst, dst + n);
  }
  std::vector<uint32_t> All() const {
    std::vector<uint32_t> out = stream;
    out.insert(out.end(), words.begin(), words.end());
    return out;
  }
  void EnsureBatch() { last_batch = this; }
  // Mirrors CommandProcessor::RecordRegisterRun for float-constant runs.
  void RecordRegisterRun(const RegFile& regs, uint32_t start_index, uint32_t num_registers) {
    if (merge && last_batch == this && last_end == words.size()) {
      const uint32_t previous_end = words[last_offset + 1] + words[last_offset + 2];
      if (start_index >= previous_end && start_index - previous_end <= kMergeGap) {
        const uint32_t gap = start_index - previous_end;
        std::vector<uint32_t> tmp(gap + num_registers);
        for (uint32_t i = 0; i < gap; ++i) tmp[i] = regs.values[previous_end + i];
        for (uint32_t i = 0; i < num_registers; ++i) tmp[gap + i] = regs.values[start_index + i];
        AppendWords(tmp.data(), tmp.size());
        words[last_offset + 2] += gap + num_registers;
        last_end = words.size();
        if (words.size() >= kPublishThreshold) Publish();
        return;
      }
    }
    const size_t offset = words.size();
    std::vector<uint32_t> tmp(3 + num_registers);
    tmp[0] = kRecordRun;
    tmp[1] = start_index;
    tmp[2] = num_registers;
    for (uint32_t i = 0; i < num_registers; ++i) tmp[3 + i] = regs.values[start_index + i];
    AppendWords(tmp.data(), tmp.size());
    last_batch = this;
    last_offset = offset;
    last_end = words.size();
    if (words.size() >= kPublishThreshold) Publish();
  }
};

// Reference: change-only delta writer, emitting contiguous changed sub-runs through the
// exact RecordRegisterRun merge logic; used as the lossless baseline.
void ReferenceWrite(RegFile& shadow, RecordState& rs, uint32_t start_index,
                    const uint32_t* base, uint32_t num_registers) {
  uint32_t i = 0;
  while (i < num_registers) {
    if (shadow.values[start_index + i] == base[i]) {
      ++i;
      continue;
    }
    uint32_t end = i;
    shadow.values[start_index + end] = base[end];
    ++end;
    while (end < num_registers && shadow.values[start_index + end] != base[end]) {
      shadow.values[start_index + end] = base[end];
      ++end;
    }
    rs.RecordRegisterRun(shadow, start_index + i, end - i);
    i = end;
  }
}

// Model of CommandProcessor::PacketWriteFloatConstantsHost.
// arm64_path selects the CopyChangedRun4FusedArm64<false>(..., true) semantics for >4.
void ModelWrite(RegFile& shadow, RecordState& rs, uint32_t start_index,
                const uint32_t* base, uint32_t num_registers, bool arm64_path) {
  if (!num_registers) return;
  uint32_t* const regs = shadow.values;
  uint32_t* const sh = regs + start_index;

  // For the 4/<4 fast paths the constant-only fast path appends straight into words.
  // We route through the same merge logic via a pointer-based helper.
  auto record_run = [&](uint32_t run_start, uint32_t run_len) {
    if (rs.merge && rs.last_batch == &rs && rs.last_end == rs.words.size()) {
      const uint32_t prev_end = rs.words[rs.last_offset + 1] + rs.words[rs.last_offset + 2];
      if (run_start >= prev_end && run_start - prev_end <= kMergeGap) {
        const uint32_t gap = run_start - prev_end;
        std::vector<uint32_t> tmp(gap + run_len);
        for (uint32_t i = 0; i < gap; ++i) tmp[i] = regs[prev_end + i];
        const uint32_t rel = run_start - start_index;
        for (uint32_t i = 0; i < run_len; ++i) tmp[gap + i] = sh[rel + i];
        rs.AppendWords(tmp.data(), tmp.size());
        rs.words[rs.last_offset + 2] += gap + run_len;
        rs.last_end = rs.words.size();
        if (rs.words.size() >= kPublishThreshold) rs.Publish();
        return;
      }
    }
    const size_t offset = rs.words.size();
    std::vector<uint32_t> tmp(3 + run_len);
    tmp[0] = kRecordRun;
    tmp[1] = run_start;
    tmp[2] = run_len;
    const uint32_t rel = run_start - start_index;
    for (uint32_t i = 0; i < run_len; ++i) tmp[3 + i] = sh[rel + i];
    rs.AppendWords(tmp.data(), tmp.size());
    rs.last_batch = &rs;
    rs.last_offset = offset;
    rs.last_end = rs.words.size();
    if (rs.words.size() >= kPublishThreshold) rs.Publish();
  };

  if (num_registers == 4) {
    uint64_t s0, s1, b0, b1;
    std::memcpy(&s0, sh, 8);
    std::memcpy(&s1, sh + 2, 8);
    std::memcpy(&b0, base, 8);
    std::memcpy(&b1, base + 2, 8);
    if (((s0 ^ b0) | (s1 ^ b1)) == 0) return;
    std::memcpy(sh, &b0, 8);
    std::memcpy(sh + 2, &b1, 8);
    record_run(start_index, 4);
    return;
  }
  if (num_registers < 4) {
    uint32_t i = 0;
    while (i < num_registers) {
      if (sh[i] == base[i]) {
        ++i;
        continue;
      }
      uint32_t end = i;
      sh[end] = base[end];
      ++end;
      while (end < num_registers && sh[end] != base[end]) {
        sh[end] = base[end];
        ++end;
      }
      record_run(start_index + i, end - i);
      i = end;
    }
    return;
  }
  auto find_change = [&](uint32_t i) {
    for (; i < num_registers; ++i) {
      if (sh[i] != base[i]) return i;
    }
    return num_registers;
  };
  uint32_t i = find_change(0);
  if (arm64_path) {
    while (i < num_registers) {
      const uint32_t run_reg = start_index + i;
      bool merged = false;
      if (rs.merge && rs.last_batch == &rs && rs.last_end == rs.words.size()) {
        const uint32_t prev_end = rs.words[rs.last_offset + 1] + rs.words[rs.last_offset + 2];
        if (run_reg >= prev_end && run_reg - prev_end <= kMergeGap) {
          const uint32_t gap = run_reg - prev_end;
          std::vector<uint32_t> tmp(gap + (num_registers - i));
          for (uint32_t g = 0; g < gap; ++g) tmp[g] = regs[prev_end + g];
          uint32_t* run = tmp.data() + gap;
          uint32_t end = i;
          for (; end + 4 <= num_registers; end += 4) {
            uint64_t v0, v1, c0, c1;
            std::memcpy(&v0, base + end, 8);
            std::memcpy(&v1, base + end + 2, 8);
            std::memcpy(&c0, sh + end, 8);
            std::memcpy(&c1, sh + end + 2, 8);
            if (((v0 ^ c0) | (v1 ^ c1)) == 0) break;
            std::memcpy(sh + end, &v0, 8);
            std::memcpy(sh + end + 2, &v1, 8);
            std::memcpy(run + (end - i), &v0, 8);
            std::memcpy(run + (end - i) + 2, &v1, 8);
          }
          while (end < num_registers) {
            const uint32_t val = base[end];
            if (sh[end] == val) break;
            sh[end] = val;
            run[end - i] = val;
            ++end;
          }
          const uint32_t run_len = end - i;
          tmp.resize(gap + run_len);
          rs.AppendWords(tmp.data(), tmp.size());
          rs.words[rs.last_offset + 2] += gap + run_len;
          rs.last_end = rs.words.size();
          if (rs.words.size() >= kPublishThreshold) rs.Publish();
          i = find_change(end);
          merged = true;
        }
      }
      if (!merged) {
        const size_t offset = rs.words.size();
        std::vector<uint32_t> tmp(3 + (num_registers - i));
        uint32_t* hdr = tmp.data();
        uint32_t* run = hdr + 3;
        uint32_t end = i;
        for (; end + 4 <= num_registers; end += 4) {
          uint64_t v0, v1, c0, c1;
          std::memcpy(&v0, base + end, 8);
          std::memcpy(&v1, base + end + 2, 8);
          std::memcpy(&c0, sh + end, 8);
          std::memcpy(&c1, sh + end + 2, 8);
          if (((v0 ^ c0) | (v1 ^ c1)) == 0) break;
          std::memcpy(sh + end, &v0, 8);
          std::memcpy(sh + end + 2, &v1, 8);
          std::memcpy(run + (end - i), &v0, 8);
          std::memcpy(run + (end - i) + 2, &v1, 8);
        }
        while (end < num_registers) {
          const uint32_t val = base[end];
          if (sh[end] == val) break;
          sh[end] = val;
          run[end - i] = val;
          ++end;
        }
        const uint32_t run_len = end - i;
        hdr[0] = kRecordRun;
        hdr[1] = run_reg;
        hdr[2] = run_len;
        tmp.resize(3 + run_len);
        rs.AppendWords(tmp.data(), tmp.size());
        rs.last_batch = &rs;
        rs.last_offset = offset;
        rs.last_end = rs.words.size();
        if (rs.words.size() >= kPublishThreshold) rs.Publish();
        i = find_change(end);
      }
    }
  } else {
    while (i < num_registers) {
      uint32_t end = i;
      sh[end] = base[end];
      ++end;
      while (end < num_registers && sh[end] != base[end]) {
        sh[end] = base[end];
        ++end;
      }
      record_run(start_index + i, end - i);
      i = find_change(end);
    }
  }
}

// Replays all emitted kRecordRun entries onto a fresh recorder register file and
// checks the resulting state equals direct application.
size_t ReplayAll(const std::vector<uint32_t>& stream, const RegFile& expected,
                 const RegFile& initial = RegFile{}) {
  RegFile rec = initial;
  size_t runs = 0;
  size_t pos = 0;
  while (pos < stream.size()) {
    if (stream[pos] != kRecordRun) {
      std::fprintf(stderr, "replay: bad tag at pos=%zu size=%zu val=%u\n", pos, stream.size(),
                   stream[pos]);
      for (size_t k = 0; k < stream.size() && k < 40; ++k)
        std::fprintf(stderr, "%u ", stream[k]);
      std::fprintf(stderr, "\n");
      std::abort();
    }
    const uint32_t start = stream[pos + 1];
    const uint32_t count = stream[pos + 2];
    assert(count != 0);
    assert(pos + 3 + count <= stream.size());
    assert(start >= kConstFirst && uint64_t(start) + count - 1 <= kConstLast);
    for (uint32_t i = 0; i < count; ++i) {
      rec.values[start + i] = stream[pos + 3 + i];
    }
    pos += 3 + count;
    ++runs;
  }
  assert(pos == stream.size());
  assert(std::memcmp(rec.values, expected.values, sizeof(rec.values)) == 0);
  return runs;
}

struct WriteDesc {
  uint32_t start;
  std::vector<uint32_t> values;
};

bool RunCase(bool merge, bool arm64_path, bool use_model, const std::vector<WriteDesc>& writes,
             std::vector<uint32_t>& out_stream) {
  RegFile shadow{}, expected{};
  std::mt19937 seed(0x149Au);
  for (uint32_t r = 0; r < 0x800; ++r) {
    const uint32_t v = seed();
    shadow.values[kConstFirst + r] = v;
    expected.values[kConstFirst + r] = v;
  }
  const RegFile initial = shadow;
  RecordState rs;
  rs.merge = merge;
  for (const WriteDesc& w : writes) {
    for (uint32_t i = 0; i < w.values.size(); ++i) {
      expected.values[w.start + i] = w.values[i];
    }
    if (use_model) {
      ModelWrite(shadow, rs, w.start, w.values.data(), uint32_t(w.values.size()), arm64_path);
    } else {
      ReferenceWrite(shadow, rs, w.start, w.values.data(), uint32_t(w.values.size()));
    }
    if (std::memcmp(shadow.values, expected.values, sizeof(expected.values)) != 0) {
      return false;
    }
  }
  out_stream = rs.stream;
  out_stream.insert(out_stream.end(), rs.words.begin(), rs.words.end());
  assert(rs.words.empty() || rs.words.size() < kPublishThreshold);
  // Validate every emitted record structurally and against the final register state.
  ReplayAll(out_stream, expected, initial);
  return true;
}

void TestFixedCases() {
  // 4 unchanged registers: no record output at all.
  for (bool merge : {false, true}) {
    for (bool arm64 : {false, true}) {
      RecordState rs;
      rs.merge = merge;
      RegFile shadow{};
      shadow.values[0x4000] = 1;
      shadow.values[0x4001] = 2;
      shadow.values[0x4002] = 3;
      shadow.values[0x4003] = 4;
      RegFile expected = shadow;
      const uint32_t same[4] = {1, 2, 3, 4};
      ModelWrite(shadow, rs, 0x4000, same, 4, arm64);
      assert(std::memcmp(shadow.values, expected.values, sizeof(expected.values)) == 0);
      assert(rs.stream.empty());
      assert(rs.published_batches == 0);

      // 4 registers with a single changed dword: one whole 4-register run.
      RegFile shadow2{};
      shadow2.values[0x4008] = 10;
      shadow2.values[0x4009] = 20;
      shadow2.values[0x400A] = 30;
      shadow2.values[0x400B] = 40;
      const uint32_t changed[4] = {10, 99, 30, 40};
      RecordState rs2;
      rs2.merge = merge;
      ModelWrite(shadow2, rs2, 0x4008, changed, 4, arm64);
      const std::vector<uint32_t> out2 = rs2.All();
      assert(out2.size() == 3 + 4);
      assert(out2[0] == kRecordRun && out2[1] == 0x4008 && out2[2] == 4);
      assert(out2[3] == 10 && out2[4] == 99 && out2[5] == 30 && out2[6] == 40);

      // <4 registers: two separated changes with merge off -> two runs; merge on -> one run.
      RegFile shadow3{};
      shadow3.values[0x4010] = 1;
      shadow3.values[0x4011] = 2;
      shadow3.values[0x4012] = 3;
      const RegFile initial3 = shadow3;
      const uint32_t small[3] = {9, 2, 8};
      RecordState rs3;
      rs3.merge = merge;
      ModelWrite(shadow3, rs3, 0x4010, small, 3, arm64);
      assert(shadow3.values[0x4010] == 9 && shadow3.values[0x4011] == 2 &&
             shadow3.values[0x4012] == 8);
      const std::vector<uint32_t> out3 = rs3.All();
      ReplayAll(out3, shadow3, initial3);
      if (!merge) {
        // Gap between 0x4010 and 0x4012 is 1 <= 16, so RecordRegisterRun merges only when
        // merge is on. With merge off the fast path emits two separate record_run entries
        // through record_run -> each emits header (merge disabled).
        assert(out3.size() == 2 * (3 + 1));
      } else {
        assert(out3.size() == 3 + 3);
        assert(out3[1] == 0x4010 && out3[2] == 3);
      }
    }
  }
}

void TestMergeGapBoundary() {
  const uint32_t first = 0x4000;
  const uint32_t count = 4;
  // Gap of exactly 16 must merge; gap 17 must not.
  for (uint32_t gap : {0u, 1u, 16u, 17u, 32u}) {
    RegFile shadow{};
    for (uint32_t r = 0; r < 0x800; ++r) shadow.values[0x4000 + r] = r;
    RecordState rs;
    rs.merge = true;
    rs.last_batch = &rs;
    rs.last_offset = 0;
    // Seed batch 1.
    rs.words = {kRecordRun, first, count, 111, 222, 333, 444};
    rs.last_end = rs.words.size();
    rs.stream = rs.words;
    shadow.values[first] = 111;
    shadow.values[first + 1] = 222;
    shadow.values[first + 2] = 333;
    shadow.values[first + 3] = 444;
    const RegFile initial = shadow;
    const uint32_t second_start = first + count + gap;
    const uint32_t second[4] = {555, 666, 777, 888};
    ModelWrite(shadow, rs, second_start, second, 4, true);
    const bool expect_merge = gap <= kMergeGap;
    if (expect_merge) {
      assert(rs.words.size() == 3 + count + gap + 4);
      assert(rs.words[2] == count + gap + 4);
      // Gap dwords must hold the shadow's existing values.
      for (uint32_t g = 0; g < gap; ++g) {
        assert(rs.words[3 + count + g] == shadow.values[first + count + g]);
      }
    } else {
      assert(rs.words.size() == 2 * (3 + 4));
    }
    ReplayAll(rs.All(), shadow, initial);
  }
}

void TestRandomized() {
  std::mt19937 rng(0x2B2B2026u);
  for (int iter = 0; iter < 200; ++iter) {
    const bool merge = (iter & 1) == 0;
    const bool arm64_path = (iter & 2) == 0;
    // Generate a shared write sequence; for each write ~half unchanged values.
    std::vector<WriteDesc> writes;
    RegFile current{};
    for (uint32_t r = 0; r < 0x800; ++r) current.values[kConstFirst + r] = rng();
    for (int step = 0; step < 80; ++step) {
      uint32_t count;
      uint32_t roll = rng() % 10;
      if (roll < 3) count = 1 + (rng() % 3);
      else if (roll < 6) count = 4;
      else count = 5 + (rng() % 44);
      const uint32_t max_start_off = 0x800 - count;
      const uint32_t start = kConstFirst + ((rng() % (max_start_off + 1)) & ~3u);
      WriteDesc w;
      w.start = start;
      w.values.resize(count);
      const bool all_same = (rng() % 5) == 0;
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t p = rng() % 100;
        if (all_same || p < 45) {
          w.values[i] = current.values[start + i];
        } else if (p < 70) {
          w.values[i] = current.values[start + i] ^ 0x80000000u;
        } else {
          w.values[i] = rng();
        }
      }
      for (uint32_t i = 0; i < count; ++i) current.values[start + i] = w.values[i];
      writes.push_back(std::move(w));
    }
    std::vector<uint32_t> model_stream, ref_stream;
    assert(RunCase(merge, arm64_path, true, writes, model_stream));
    assert(RunCase(merge, arm64_path, false, writes, ref_stream));
    // Both must be lossless; ReplayAll above already verified every emitted record
    // structurally and against the final register file.
    if (!model_stream.empty()) {
      assert(model_stream[0] == kRecordRun);
    }
  }
}

}  // namespace

int main() {
  TestFixedCases();
  TestMergeGapBoundary();
  TestRandomized();
  std::printf("wave2b_test: PASS\n");
  return 0;
}
