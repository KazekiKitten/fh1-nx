// The PM4 decoder with its list compiler against the plain decoder, on the packets of a real frame.
//
//   decoder_lists_test FRAME.fh1frame [frames]            later tiles decoded in full: the two have to be equal
//   decoder_lists_test FRAME.fh1frame frames DIGESTS      later tiles skipped, as the game runs: what each skip leaves in
//                                                         the constants differs by design, so the compiled run is written
//                                                         to a file, to compare two versions of the SDK with cmp
//
// A dump holds the frame's packets flat. They are cut back into what the game sends: a primary ring that sets each
// tile's bin select and calls one buffer per pass, which calls display lists (cut before the window registers D3D
// sets around an object, at places the contents decide, so the tiles share lists). The frame is decoded `frames`
// times, with some lists patched between frames as the game's fixups do, by two command processors: gpu_d3d_list_compile
// 0 and 2. Only the decoder runs; a thread stands in for the recorder and keeps what it would have seen: at each draw
// every register from 0x2000, both shaders and the draw record, at each other record its words. Both have to agree, and
// in each the decoder's shadow registers have to hold what was recorded.
//
// Built with the GPU pipeline bench's objects (run_decoder_lists_test.sh), without access control.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <linux/perf_event.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/pipeline/shader/shader.h>
#include <rex/memory.h>

#include "bench_inspector.h"
#include "d3d_list_compiler.h"
#include "fh1_dk_graphics.h"
#include "volcado.h"
#include "xxhash.h"

namespace {

using CP = rex::graphics::CommandProcessor;
namespace gr = rex::graphics;
using namespace gr::xenos;

constexpr uint32_t kRegisters = gr::RegisterFile::kRegisterCount;
constexpr uint32_t kArena = 40u << 20;  // bytes for the rebuilt buffers

uint32_t PacketWords(uint32_t header) {
  return (header >> 30) == 2 ? 1 : (header >> 30) == 1 ? 3 : 2 + ((header >> 16) & 0x3FFF);
}
uint32_t Opcode(uint32_t header) { return (header >> 30) == 3 ? (header >> 8) & 0x7F : ~0u; }

// User instructions of this thread; 0 where the kernel doesn't count them.
struct Instructions {
  int fd;
  Instructions() {
    perf_event_attr attr{};
    attr.type = PERF_TYPE_HARDWARE;
    attr.size = sizeof(attr);
    attr.config = PERF_COUNT_HW_INSTRUCTIONS;
    attr.exclude_kernel = attr.exclude_hv = 1;
    fd = int(syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0));
  }
  ~Instructions() { if (fd >= 0) close(fd); }
  uint64_t Read() const {
    uint64_t value = 0;
    return fd >= 0 && read(fd, &value, 8) == 8 ? value : 0;
  }
};

struct Rng {
  uint64_t state;
  uint32_t Next() {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return uint32_t(state >> 33);
  }
};

// The rebuilt buffers.
struct Stream {
  uint8_t* memory;
  uint32_t base = 0, used = 0;                   // the arena, physical
  uint32_t ring_words = 0;                       // the ring is at `base`
  std::unordered_map<uint64_t, uint32_t> placed;  // contents -> address
  struct List { uint32_t address, words; };
  std::vector<List> lists;
  uint32_t calls = 0;

  uint32_t* At(uint32_t address) { return reinterpret_cast<uint32_t*>(memory + address); }
  uint32_t Place(const std::vector<uint32_t>& words, bool list) {
    const uint64_t key = XXH3_64bits(words.data(), words.size() * 4) ^ words.size();
    auto [it, fresh] = placed.try_emplace(key, 0);
    if (!fresh) return it->second;
    used = (used + 31) & ~31u;
    it->second = base + used;
    for (uint32_t word : words) {
      *At(base + used) = __builtin_bswap32(word);
      used += 4;
    }
    if (used > kArena) { std::fprintf(stderr, "arena full\n"); std::exit(2); }
    if (list) lists.push_back({it->second, uint32_t(words.size())});
    return it->second;
  }
};

void Call(std::vector<uint32_t>& out, uint32_t address, size_t words) {
  out.push_back(0xC0013F00u);  // PM4_INDIRECT_BUFFER
  out.push_back(address);
  out.push_back(uint32_t(words));
}

void Build(Stream& stream, const std::vector<uint32_t>& packets) {
  constexpr uint32_t kRingBytes = 1u << 20;
  stream.used = kRingBytes;
  std::vector<uint32_t> ring, pass, list;
  uint32_t pieces = 0;
  bool sub_tile = false;  // the list has draws for part of a tile: the game has those in the pass's buffer
  auto close_list = [&] {
    if (list.empty()) return;
    // A quarter stays in the pass's buffer: decoded there, and by the tape in the later tiles.
    const uint64_t pick = XXH3_64bits(list.data(), list.size() * 4) % 8;
    if ((sub_tile ? pick != 0 : pick < 2) || list.size() < 24) {
      pass.insert(pass.end(), list.begin(), list.end());
    } else {
      Call(pass, stream.Place(list, true), list.size());
      ++stream.calls;
    }
    list.clear();
    sub_tile = false;
    // A pass is several buffers, so what a few lists leave behind is looked at (Decode).
    if (++pieces % 6 == 0) {
      Call(ring, stream.Place(pass, false), pass.size());
      pass.clear();
    }
  };
  auto close_pass = [&] {
    close_list();
    if (!pass.empty()) Call(ring, stream.Place(pass, false), pass.size());
    pass.clear();
  };
  uint32_t draws = 0;
  for (size_t i = 0; i < packets.size();) {
    const uint32_t header = packets[i], opcode = Opcode(header);
    const uint32_t size = (header >> 30) == 2 ? 1 : PacketWords(header);
    std::vector<uint32_t> packet(packets.begin() + i, packets.begin() + std::min(packets.size(), i + size));
    i += size;
    switch (opcode) {
      case PM4_WAIT_REG_MEM:
        if (packet[1] & 0x10) packet[1] |= 7;  // memory another processor writes: always
        break;
      case PM4_INTERRUPT:
        continue;
      case PM4_SET_BIN_SELECT:
      case PM4_SET_BIN_SELECT_LO:
      case PM4_SET_BIN_SELECT_HI:
      case PM4_XE_SWAP:
        close_pass();
        ring.insert(ring.end(), packet.begin(), packet.end());
        continue;
      case PM4_EVENT_WRITE_SHD:
      case PM4_EVENT_WRITE_EXT:
      case PM4_EVENT_WRITE_ZPD:
      case PM4_COND_WRITE:
      case PM4_MEM_WRITE:
      case PM4_REG_TO_MEM:
        close_list();
        pass.insert(pass.end(), packet.begin(), packet.end());
        continue;
      case PM4_SET_BIN_MASK_HI:
        // The start of a window block: where D3D's lists begin (2.9 draws each in a race).
        if (sub_tile || draws > list.size() % 3) {
          close_list();
          draws = 0;
        }
        break;
      case PM4_SET_BIN_MASK_LO:
        if (packet[1] != 3 && packet[1] != 0xC && packet[1] != 0x30 && packet[1] != ~0u && !sub_tile) {
          if (list.size() % 8) close_list();
          sub_tile = true;
        }
        break;
      case PM4_DRAW_INDX:
      case PM4_DRAW_INDX_2:
        ++draws;
        break;
      default:
        break;
    }
    list.insert(list.end(), packet.begin(), packet.end());
  }
  close_pass();
  if (ring.size() * 4 >= kRingBytes) { std::fprintf(stderr, "ring full\n"); std::exit(2); }
  for (size_t i = 0; i < ring.size(); ++i) stream.At(stream.base)[i] = __builtin_bswap32(ring[i]);
  stream.ring_words = uint32_t(ring.size());
}

struct Seen {
  uint64_t hash;
  uint32_t kind;
  uint32_t detail;
};

// Stands in for the recorder.
struct Recorder {
  CP* cp;
  std::vector<uint32_t> regs, state;
  uint64_t shaders[2] = {};
  std::vector<Seen> seen;
  uint64_t words = 0, refs = 0, copied = 0;
  uint32_t keep = ~0u;           // the entry whose registers `kept` holds
  std::vector<uint32_t> kept;
  std::thread thread;
  std::atomic<bool> stop{false};

  static bool PerDraw(uint32_t reg) { return reg >= gr::XE_GPU_REG_VGT_EVENT_INITIATOR && reg <= gr::XE_GPU_REG_VGT_DRAW_INITIATOR; }
  void Write(uint32_t reg, uint32_t value) {
    if (reg < kRegisters) regs[reg] = value;
    // Written for what the write does, not for the value (RegisterWriteAlwaysMatters).
    if (reg == gr::XE_GPU_REG_COHER_STATUS_HOST || (reg >= gr::XE_GPU_REG_DC_LUT_RW_INDEX && reg <= gr::XE_GPU_REG_DC_LUT_30_COLOR)) {
      Add(1, reg, value);
    }
  }
  void Add(uint32_t kind, uint32_t detail, uint64_t hash) { seen.push_back({hash, kind, detail}); }
  // What a draw can read, without the registers its record carries and the scratch registers (recorded late).
  uint64_t State() {
    state = regs;
    for (uint32_t reg = gr::XE_GPU_REG_SCRATCH_REG0; reg <= gr::XE_GPU_REG_SCRATCH_REG7; ++reg) state[reg] = 0;
    for (uint32_t reg = gr::XE_GPU_REG_VGT_EVENT_INITIATOR; reg <= gr::XE_GPU_REG_VGT_DRAW_INITIATOR; ++reg) state[reg] = 0;
    if (seen.size() == keep) kept = state;
    return XXH3_64bits_withSeed(state.data(), 0x5000 * 4, shaders[0] * 31 + shaders[1]);
  }
  void Slice(const uint32_t* w, size_t count, int32_t tiling) {
    for (size_t i = 0; i < count;) {
      switch (w[i]) {
        case CP::kRecordRun:
          for (uint32_t k = 0; k < w[i + 2]; ++k) Write(w[i + 1] + k, w[i + 3 + k]);
          i += 3 + w[i + 2];
          break;
        case CP::kRecordOne:
          Write(w[i + 1], w[i + 2]);
          i += 3;
          break;
        case CP::kRecordDraw: {
          CP::DrawRecord record;
          std::memcpy(&record, w + i + 1, sizeof(record));
          const uint32_t fields[] = {record.packet & ~1u, record.initiator, record.is_indexed() ? record.dma_base : 0,
                                     record.is_indexed() ? record.dma_size : 0, record.index_guest_base, record.index_count,
                                     record.index_length, record.flags & ~6u,
                                     uint32_t(tiling == CP::kTilingPassNoOverride ? record.tiling_pass : tiling)};
          Add(3, record.initiator, XXH3_64bits_withSeed(fields, sizeof(fields), State()));
          i += 1 + CP::kDrawRecordWords;
        } break;
        case CP::kRecordLoadShader: {
          uint64_t pointer, hash;
          std::memcpy(&pointer, w + i + 4, 8);
          std::memcpy(&hash, w + i + 6, 8);
          if (w[i + 3] == CP::kIdentifiedLoad) hash = reinterpret_cast<const gr::Shader*>(pointer)->ucode_data_hash();
          shaders[w[i + 1] & 1] = hash;
          i += 1 + CP::kLoadShaderRecordWords;
        } break;
        case CP::kRecordCall:
          Add(2, 0, XXH3_64bits(&regs[gr::XE_GPU_REG_SCRATCH_REG0], 32));
          i += 2;
          break;
        case CP::kRecordEventWriteShd:
          Add(5, w[i + 1], w[i + 2]);
          i += 1 + CP::kEventWriteShdRecordWords;
          break;
        case CP::kRecordXeSwap:
          Add(6, w[i + 1], State() ^ XXH3_64bits(&regs[gr::XE_GPU_REG_SCRATCH_REG0], 32));
          i += 1 + CP::kXeSwapRecordWords;
          break;
        case CP::kRecordEventWriteZpd:
          Add(7, w[i + 1], w[i + 2]);
          i += 1 + CP::kEventWriteZpdRecordWords;
          break;
        case CP::kRecordRef: {
          const uint64_t address = uint64_t(w[i + 1]) | (uint64_t(w[i + 2]) << 32);
          ++refs;
          Slice(reinterpret_cast<const uint32_t*>(address), w[i + 3] & ~CP::kRecordRefHasDraws, int32_t(w[i + 4]));
          i += 1 + CP::kRecordRefWords;
        } break;
        default:
          std::fprintf(stderr, "bad record %u\n", w[i]);
          std::exit(1);
      }
      ++words;
    }
  }
  void Main() {
    while (true) {
      const uint32_t tail = cp->record_ring_tail_.load(std::memory_order_relaxed);
      if (tail == cp->record_ring_head_.load(std::memory_order_acquire)) {
        if (stop.load(std::memory_order_acquire)) return;
        std::this_thread::yield();
        continue;
      }
      CP::RecordBatch* batch = cp->record_ring_[tail & CP::kRecordRingMask];
      copied += batch->words.size();
      Slice(batch->words.data(), batch->words.size(), CP::kTilingPassNoOverride);
      cp->record_ring_tail_.store(tail + 1, std::memory_order_release);
      batch->words.clear();
      batch->fns.clear();
      const uint32_t head = cp->record_return_head_.load(std::memory_order_relaxed);
      cp->record_return_ring_[head & CP::kRecordRingMask] = batch;
      cp->record_return_head_.store(head + 1, std::memory_order_release);
      {
        std::lock_guard<std::mutex> lock(cp->record_mutex_);
        cp->record_completed_.fetch_add(1, std::memory_order_seq_cst);
      }
      cp->record_done_.notify_all();
    }
  }
};

struct Result {
  std::vector<Seen> seen;
  std::vector<size_t> frame_ends;
  std::vector<uint32_t> kept;
  std::vector<uint64_t> tails;  // per frame: the bin mask and select left behind
};

Result Decode(uint8_t* memory, const std::vector<uint8_t>& start, const Stream& stream, const fh1::replay::Volcado& dump,
              uint32_t frames, int mode, uint32_t keep, bool print) {
  Result result;
  rex::cvar::SetFlagByName("gpu_d3d_list_compile", std::to_string(mode));
  rex::cvar::SetFlagByName("gpu_depth1_tile_tape", mode ? "true" : "false");
  std::memcpy(memory + stream.base, start.data(), start.size());
  auto mem = fh1::bench::CreateBenchMemory(memory);
  fh1nx::Deko3dGraphicsSystem system;
  fh1::bench::AttachBenchProvider(&system);
  auto cp = std::make_unique<fh1nx::Deko3dCommandProcessor>(&system, nullptr);
  if (!fh1::bench::InitBenchCommandProcessor(cp.get(), mem.get(), stream.base, 1u << 20, false, dump.registros.data(),
                                             dump.registros.size())) {
    std::fprintf(stderr, "no command processor\n");
    std::exit(1);
  }
  Recorder recorder;
  recorder.cp = cp.get();
  recorder.keep = keep;
  recorder.regs.assign(cp->register_file_->values, cp->register_file_->values + kRegisters);
  recorder.thread = std::thread([&] { recorder.Main(); });
  Rng rng{12345};
  const Instructions counter;
  uint64_t instructions = 0;  // of the second half's frames
  for (uint32_t f = 0; f < frames; ++f) {
    // The game's fixups: a few lists get other contents, always at a packet's payload. Only while every run still
    // hashes the whole list: later a change is found some frames late by design (gpu_d3d_list_trust_interval).
    if (f >= 1 && f <= 4) {
      for (uint32_t n = 0; n < 24; ++n) {
        const Stream::List& list = stream.lists[rng.Next() % stream.lists.size()];
        uint32_t* const words = reinterpret_cast<uint32_t*>(memory + list.address);
        std::vector<uint32_t> sites;
        for (uint32_t i = 0; i < list.words;) {
          const uint32_t header = __builtin_bswap32(words[i]);
          const uint32_t opcode = Opcode(header);
          const bool state = (header >> 30) == 0 && (header & 0x7FFF) >= 0x2100;
          if (state || opcode == PM4_SET_BIN_MASK_LO) sites.push_back(i + 1);
          if (opcode == PM4_SET_CONSTANT || opcode == PM4_SET_CONSTANT2) sites.push_back(i + PacketWords(header) - 1);
          i += (header >> 30) == 2 ? 1 : PacketWords(header);
        }
        if (sites.empty()) continue;
        uint32_t& word = words[sites[rng.Next() % sites.size()]];
        word ^= __builtin_bswap32(1u << (rng.Next() % 8));
      }
    }
    cp->read_ptr_index_ = 0;
    cp->write_ptr_index_.store(stream.ring_words, std::memory_order_release);
    if (dump.registros[gr::XE_GPU_REG_SCRATCH_UMSK] == 0xFF) {
      cp->PacketWriteRegister(gr::XE_GPU_REG_SCRATCH_UMSK, f % 3 ? 0x37 : 0xFF);
    }
    // A pass at a time: a skipped one draws nothing, so what it leaves in the registers is looked at here.
    for (uint32_t at = 0; at < stream.ring_words;) {
      const uint32_t next = at + PacketWords(__builtin_bswap32(reinterpret_cast<uint32_t*>(memory + stream.base)[at]));
      const uint64_t before = counter.Read();
      cp->ExecutePrimaryBuffer(at, next);
      if (f >= frames / 2) instructions += counter.Read() - before;
      cp->RecordSync();
      at = next;
      recorder.Add(8, at, recorder.State() ^ XXH3_64bits(&recorder.regs[gr::XE_GPU_REG_SCRATCH_REG0], 32));
    }
    result.frame_ends.push_back(recorder.seen.size());
    result.tails.push_back(cp->bin_mask_);
    result.tails.push_back(cp->bin_select_);
    result.tails.push_back(cp->untile_skipped_draws_);
    result.tails.push_back(cp->decode_time_writebacks_);
    // The elision rests on this.
    const uint32_t* const shadow = cp->decode_register_file_->values;
    for (uint32_t r = 0x2000; r < 0x5000; ++r) {
      if (cp->RegShadowDirty(r) || Recorder::PerDraw(r)) continue;
      if (shadow[r] != recorder.regs[r]) {
        std::printf("frame %u mode %d: register %04X: shadow %08X, recorded %08X\n", f, mode, r, shadow[r], recorder.regs[r]);
        std::exit(1);
      }
    }
    if (std::memcmp(shadow + gr::XE_GPU_REG_SCRATCH_REG0, &recorder.regs[gr::XE_GPU_REG_SCRATCH_REG0], 32)) {
      std::printf("frame %u mode %d: scratch registers differ\n", f, mode);
      std::exit(1);
    }
  }
  recorder.stop.store(true);
  recorder.thread.join();
  if (print && cp->d3d_lists_) {
    const auto& s = cp->d3d_lists_->stats;
    const double n = frames;
    std::printf("mode %d, a frame: %.0f list runs, %.0f ops, %.0f packed (%.0f draws, %.0f words, %.0f fallback ops), %.0f skip3, "
                "%.0f guard fallbacks, %.1f compiles, %.1f written; records %.0f, refs %.0f, words copied %.0f\n",
                mode, s.runs / n, s.ops / n, s.packed_runs / n, s.packed_draws / n, s.packed_words_copied / n, s.packed_fallback_ops / n,
                s.skip3_fast_runs / n, s.skip3_guard_fallbacks / n, s.compiles / n, s.dirty / n, recorder.words / n,
                recorder.refs / n, recorder.copied / n);
    uint64_t kinds[16] = {}, steps = 0, held = 0;
    for (const auto& [key, list] : cp->d3d_lists_->lists) {
      for (const auto& chunk : list.packed_chunks) kinds[chunk.kind & 15] += list.packed_valid;
      held += list.packed_valid;
      steps += list.skip3_steps.size();
    }
    std::printf("held: %zu lists, %llu packed; chunks by kind:", cp->d3d_lists_->lists.size(), (unsigned long long)held);
    for (uint32_t k = 0; k < 16; ++k) {
      if (kinds[k]) std::printf(" %u:%llu", k, (unsigned long long)kinds[k]);
    }
    std::printf("; later tiles' steps %llu\n", (unsigned long long)steps);
    std::printf("decoder: %.0f instructions a frame\n", double(instructions) / (frames - frames / 2));
    std::printf("tape: %llu draws dropped for the untiled pass\n", (unsigned long long)(cp->untile_skipped_draws_ / frames));
  }
  result.seen = std::move(recorder.seen);
  result.kept = std::move(recorder.kept);
  fh1::bench::ShutdownBenchCommandProcessor(cp.get());
  return result;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: %s FRAME.fh1frame [frames]\n", argv[0]); return 2; }
  const uint32_t frames = argc > 2 ? uint32_t(std::atoi(argv[2])) : 40;
  const char* const digests = argc > 3 ? argv[3] : nullptr;
  fh1::replay::Volcado dump;
  std::string reason;
  if (!dump.Cargar(argv[1], reason)) { std::fprintf(stderr, "%s\n", reason.c_str()); return 2; }
  for (const auto& [name, value] : std::initializer_list<std::pair<const char*, const char*>>{
           {"gpu_record_thread", "true"}, {"gpu_d3d_list_watch", "2"}, {"gpu_d3d_list_pack", "true"},
           {"gpu_skip_later_tiles", digests ? "3" : "0"}, {"gpu_decode_time_callbacks", "true"}, {"fh1_untile_height", "720"},
           {"fh1_limite_fps", "0"}, {"fh1_dk_cuelgue_s", "0"}, {"fh1_dk_compilar_en_fondo", "false"}}) {
    rex::cvar::SetFlagByName(name, value);
  }
  constexpr uint32_t kMemory = fh1::bench::kGuestMemoryBytes;
  uint8_t* const memory = static_cast<uint8_t*>(
      mmap(nullptr, kMemory, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (memory == MAP_FAILED) return 2;
  // The arena: a hole between the frame's own blocks.
  std::vector<bool> taken(kMemory >> 20);
  for (const auto& block : dump.bloques) {
    const uint32_t at = block.direccion & 0x1FFFFFFF;
    if (uint64_t(at) + block.bytes > kMemory) continue;
    std::memcpy(memory + at, dump.datos.data() + block.desplazamiento, block.bytes);
    for (uint32_t mb = at >> 20; mb <= (at + block.bytes - 1) >> 20; ++mb) taken[mb] = true;
  }
  Stream stream{memory};
  for (uint32_t mb = 1, run = 0; mb < taken.size() && !stream.base; ++mb) {
    run = taken[mb] ? 0 : run + 1;
    if (run == kArena >> 20) stream.base = (mb + 1 - run) << 20;
  }
  if (!stream.base) { std::fprintf(stderr, "no room\n"); return 2; }
  Build(stream, dump.paquetes);
  std::printf("%zu words: ring %u, %zu lists, %u calls a frame, %u KB\n", dump.paquetes.size(), stream.ring_words,
              stream.lists.size(), stream.calls, stream.used >> 10);
  const std::vector<uint8_t> start(memory + stream.base, memory + stream.base + stream.used);
  if (digests) {
    const Result r = Decode(memory, start, stream, dump, frames, 2, argc > 4 ? uint32_t(std::atoi(argv[4])) : ~0u, true);
    std::FILE* const out = std::fopen(digests, "wb");
    if (!out) return 2;
    std::fwrite(r.seen.data(), sizeof(Seen), r.seen.size(), out);
    std::fwrite(r.tails.data(), 8, r.tails.size(), out);
    std::fwrite(r.kept.data(), 4, r.kept.size(), out);
    return std::fclose(out) ? 2 : 0;
  }
  // Again with all scratch registers written back to memory in some frames: then every write counts.
  for (const uint32_t mask : {dump.registros[gr::XE_GPU_REG_SCRATCH_UMSK], 0xFFu}) {
    dump.registros[gr::XE_GPU_REG_SCRATCH_UMSK] = mask;
    dump.registros[gr::XE_GPU_REG_SCRATCH_ADDR] = stream.base + kArena - 64;
    std::printf("scratch registers %s\n", mask == 0xFF ? "written back at times" : "as dumped");
    const Result plain = Decode(memory, start, stream, dump, frames, 0, ~0u, true);
    const Result compiled = Decode(memory, start, stream, dump, frames, 2, ~0u, true);
    size_t draws = 0;
    for (const Seen& s : plain.seen) draws += s.kind == 3;
    const size_t n = std::min(plain.seen.size(), compiled.seen.size());
    for (size_t i = 0; i < n; ++i) {
      const Seen &a = plain.seen[i], &b = compiled.seen[i];
      if (a.hash == b.hash && a.kind == b.kind && a.detail == b.detail) continue;
      uint32_t frame = 0;
      while (plain.frame_ends[frame] <= i) ++frame;
      std::printf("entry %zu (frame %u): plain kind %u %08X, compiled kind %u %08X\n", i, frame, a.kind, a.detail, b.kind, b.detail);
      const Result x = Decode(memory, start, stream, dump, frame + 1, 0, uint32_t(i), false);
      const Result y = Decode(memory, start, stream, dump, frame + 1, 2, uint32_t(i), false);
      for (uint32_t r = 0, shown = 0; !x.kept.empty() && !y.kept.empty() && r < 0x5000 && shown < 20; ++r) {
        if (x.kept[r] != y.kept[r]) { std::printf("  %04X plain %08X compiled %08X\n", r, x.kept[r], y.kept[r]); ++shown; }
      }
      return 1;
    }
    if (plain.seen.size() != compiled.seen.size() || plain.tails != compiled.tails) {
      std::printf("plain %zu entries, compiled %zu; bin state %s\n", plain.seen.size(), compiled.seen.size(),
                  plain.tails == compiled.tails ? "equal" : "differs");
      return 1;
    }
    std::printf("equal: %u frames, %zu entries, %zu draws\n", frames, n, draws);
  }
  return 0;
}
