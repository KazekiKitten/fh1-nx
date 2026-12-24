// FH1-nx: LSFG 2x frame generation at presentation over lsfg-deko3d (GPL-3.0-or-later).
// Ported from renut_nx_ultimate_base/app/src/renut_engine/gpu/backend/lsfg_present.cpp (Ports 731-733, 742, 750, 902, 903)
// and adapted to FH1-nx's deko3d presenter (separate compute queue with maxConcurrentComputeJobs=512 + 64 KiB scratch,
// uncompressed swapchain with Usage2DEngine, libnx Thread PresentWorker, restore swap interval 0 on Drain).

#include "fh1_dk_lsfg.h"

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_lsfg_olas.h"
#include "fh1_dk_lsfg_reintento.h"
#include "fh1_dk_memoria_control.h"
#include "fh1_dk_nucleo.h"
#include "live/switch_keyboard.h"

#include <deko3d.h>
#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/layout.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/common/cache_format.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/dksh.hpp>
#include <lsfg/common/error.hpp>
#include <lsfg/common/image_graph.hpp>
#include <malloc.h>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <switch.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

REXCVAR_DECLARE(std::string, fh1_lsfg_folder);
REXCVAR_DECLARE(int32_t, fh1_lsfg_flow);
REXCVAR_DECLARE(int32_t, fh1_lsfg_max_height);

namespace fh1::deko::lsfg {
namespace {

namespace backend = ::lsfg::backend;
namespace graph = ::lsfg::graph;

constexpr uint32_t kDescriptorSize = sizeof(DkImageDescriptor);
static_assert(sizeof(DkImageDescriptor) == sizeof(DkSamplerDescriptor));
static_assert(backend::uniform_buffer_stride % DK_UNIFORM_BUF_ALIGNMENT == 0);
static_assert(backend::max_texture_slots <= DK_NUM_TEXTURE_BINDINGS);
static_assert(backend::max_storage_slots <= DK_NUM_IMAGE_BINDINGS);

constexpr uint64_t kMemoryBudget = 128ull * 1024 * 1024;
constexpr uint64_t kMinHeapHeadroomBytes = 96ull * 1024 * 1024;
constexpr uint32_t kSlices = 4;
constexpr uint32_t kSliceSize = 256 * 1024;

std::atomic<bool> g_active{false};
std::atomic<int> g_hold_fps{0};
std::atomic<bool> g_quality_active{false};
std::atomic<float> g_shown_fps{0.0f};
Reintento g_reintento;  // only under the presenter's paint lock, as all of State but the jobs

uint64_t NowNs() { return armTicksToNs(armGetSystemTick()); }

// What trying again cannot mend; any other exception is a shortage that may pass.
struct Permanent : std::runtime_error {
  using std::runtime_error::runtime_error;
};
[[noreturn]] void Fail(const std::string& why) { throw Permanent(why); }
[[noreturn]] void FailForNow(const std::string& why) { throw std::runtime_error(why); }
std::string ErrName(::lsfg::ErrorCode code) { return std::string(::lsfg::error_name(code)); }

uint32_t Ajustes() {
  return (fh1::ajustes::LsfgCalidad() ? 2u : 1u) | uint32_t(REXCVAR_GET(fh1_lsfg_flow)) << 2 |
         uint32_t(REXCVAR_GET(fh1_lsfg_max_height)) << 8;
}

// The top of the heap hardly ever grows back (67 MiB after half an hour's play, 2026-11-23), so by itself it refused for
// good what the freed pieces below it have room for. Whether each block fits in one of them, Block finds out.
void CheckHeap() {
  const uint64_t top = fh1::deko::Nucleo::SitioEnElHeapBytes();
  if (top >= kMinHeapHeadroomBytes) {
    return;
  }
#if defined(__SWITCH2__)
  const uint64_t pieces = 0;  // mimalloc: SitioEnElHeapBytes counts them
#else
  const uint64_t pieces = uint64_t(mallinfo().fordblks);  // a few ms under malloc's lock
#endif
  if (top + pieces < kMinHeapHeadroomBytes) {
    FailForNow("low heap headroom (" + std::to_string(top >> 20) + " MiB at the top + " + std::to_string(pieces >> 20) +
               " MiB in pieces < " + std::to_string(kMinHeapHeadroomBytes >> 20) + " MiB)");
  }
}

std::string PortFolder() {
  return rex::filesystem::GetExecutableFolder().generic_string();
}

// Port 732 + 733: check shared sdmc:/config/lsfg/Cache/Deko3D/{Performance,Quality} first, then <exe>/lsfg/Cache/...
std::vector<std::string> CacheDirectories(bool performance) {
  const char* mode = performance ? "/Performance" : "/Quality";
  std::vector<std::string> dirs;
  std::string shared = REXCVAR_GET(fh1_lsfg_folder);
  while (!shared.empty() && (shared.back() == '/' || shared.back() == '\\')) {
    shared.pop_back();
  }
  if (!shared.empty()) {
    dirs.push_back(shared + "/Cache/Deko3D" + mode);
  }
  dirs.push_back(PortFolder() + "/lsfg/Cache" + mode);
  return dirs;
}

struct Block {
  Dispositivo& device;
  void* memory = nullptr;  // taken here: deko3d ends the process when its own memalign finds no room
  DkMemBlock block = nullptr;
  Block(Dispositivo& dev, uint32_t size, uint32_t flags) : device(dev) {
    size = (std::max<uint32_t>(size, 1) + DK_MEMBLOCK_ALIGNMENT - 1) & ~uint32_t(DK_MEMBLOCK_ALIGNMENT - 1);
    memory = memalign(DK_MEMBLOCK_ALIGNMENT, size);
    if (!memory) {
      FailForNow("no " + std::to_string(size >> 10) + " KiB piece in the heap");
    }
    block = dev.CrearBloque(size, flags, "lsfg", memory);
  }
  ~Block() {
    device.DestruirBloque(block);
    std::free(memory);
  }
  Block(const Block&) = delete;
  Block& operator=(const Block&) = delete;
  void* cpu() const { return dkMemBlockGetCpuAddr(block); }
  DkGpuAddr gpu() const { return dkMemBlockGetGpuAddr(block); }
};

DkImageFormat FormatOf(graph::Format format) {
  switch (format) {
    case graph::Format::rgba8:
      return DkImageFormat_RGBA8_Unorm;
    case graph::Format::r8:
      return DkImageFormat_R8_Unorm;
    case graph::Format::rgba16f:
      return DkImageFormat_RGBA16_Float;
  }
  return DkImageFormat_None;
}

void DescribeSampler(uint32_t index, DkSampler* sampler) {
  dkSamplerDefaults(sampler);
  sampler->minFilter = DkFilter_Linear;
  sampler->magFilter = DkFilter_Linear;
  sampler->mipFilter = DkMipFilter_Linear;
  const bool edge = index == uint32_t(graph::Sampler::edge) || index == backend::introduced_sampler;
  for (DkWrapMode& mode : sampler->wrapMode) {
    mode = edge ? DkWrapMode_ClampToEdge : DkWrapMode_ClampToBorder;
  }
  if (index == uint32_t(graph::Sampler::border_white)) {
    for (auto& channel : sampler->borderColor) {
      channel.value_f = 1.0f;
    }
  }
}

struct OwnImage {
  std::unique_ptr<Block> memory;
  DkImageLayout layout{};
  DkImage image{};
  uint32_t w = 0, h = 0;

  OwnImage(Dispositivo& dev, uint32_t width, uint32_t height) : w(width), h(height) {
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev.dispositivo());
    m.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | DkImageFlags_UsageLoadStore;
    m.format = DkImageFormat_RGBA8_Unorm;
    m.dimensions[0] = width;
    m.dimensions[1] = height;
    dkImageLayoutInitialize(&layout, &m);
    memory = std::make_unique<Block>(dev, uint32_t(dkImageLayoutGetSize(&layout)),
                                     DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit);
    dkImageInitialize(&image, &layout, memory->block, 0);
  }
};

class FrameGen {
 public:
  // `fuentes`: the two images the real frames are drawn into by turns, the next frame's first. At the generator's size
  // they are its history images; otherwise it keeps two of its own, blitted into.
  FrameGen(Dispositivo& dev, uint32_t width, uint32_t height, uint32_t flow, bool performance,
           const std::array<const OwnImage*, graph::history_image_count>& fuentes)
      : device_(dev), w_(width), h_(height) {
    config_.performance = performance;
    config_.generated_frames = 1;  // x2 only
    config_.flow_numerator = 1;
    config_.flow_denominator = flow;

    CheckHeap();

    auto code = ::lsfg::ErrorCode{};
    std::string tried;
    bool read = false;
    for (const std::string& dir : CacheDirectories(performance)) {
      code = ::lsfg::cache::read(dir.c_str(), cache_);
      if (::lsfg::succeeded(code)) {
        REXLOG_INFO("[lsfg] shader cache loaded from {}", dir);
        read = true;
        break;
      }
      tried += (tried.empty() ? "" : ", ") + dir;
    }
    if (!read) {
      Fail("shader cache not readable (" + ErrName(code) + "): prepare Cache/Deko3D from Lossless.dll into "
           "sdmc:/config/lsfg/Cache/Deko3D (tried " + tried + ")");
    }
    if (const auto c = graph::build(config_, cache_.graph); !::lsfg::succeeded(c)) {
      Fail("no chain for this configuration (" + ErrName(c) + ")");
    }
    ::lsfg::cache::describe(cache_.header, cache_.graph);
    {
      std::vector<::lsfg::cache::PassEntry> passes;
      std::vector<::lsfg::cache::SlotEntry> slots;
      for (const auto& pass : cache_.passes) {
        auto entry = pass.entry;
        entry.slot_first = uint32_t(slots.size());
        passes.push_back(entry);
        slots.insert(slots.end(), pass.slots.begin(), pass.slots.end());
      }
      if (const auto c = ::lsfg::cache::validate(cache_.header, passes, slots, cache_.graph); !::lsfg::succeeded(c)) {
        Fail("prepared shaders do not fit this configuration (" + ErrName(c) + ")");
      }
    }
    if (const auto c = backend::schedule(cache_.graph, schedule_); !::lsfg::succeeded(c)) {
      Fail("chain cannot be scheduled (" + ErrName(c) + ")");
    }
    if (schedule_.cycle == 0 || schedule_.cycle % graph::history_image_count != 0) {
      Fail("unexpected schedule");
    }
    for (uint32_t phase = 0; phase < schedule_.cycle; ++phase) {
      olas_.push_back(Olas(cache_.graph, phase));
    }

    // Upload all compute shaders into one code block.
    {
      std::vector<uint32_t> offsets;
      backend::Arena arena;
      for (const auto& pass : cache_.passes) {
        ::lsfg::dksh::FileHeader header;
        std::memcpy(&header, pass.dksh.data(), sizeof(header));
        offsets.push_back(arena.place(header.code_size, DK_SHADER_CODE_ALIGNMENT));
      }
      (void)arena.place(DK_SHADER_CODE_UNUSABLE_SIZE, 1);
      if (arena.overflowed()) {
        Fail("shaders do not fit in one code block");
      }
      code_ = std::make_unique<Block>(device_, uint32_t(arena.block_size()),
                                      DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
      auto* bytes = static_cast<uint8_t*>(code_->cpu());
      shaders_.assign(cache_.passes.size(), DkShader{});
      for (size_t i = 0; i < cache_.passes.size(); ++i) {
        const auto& pass = cache_.passes[i];
        ::lsfg::dksh::FileHeader header;
        std::memcpy(&header, pass.dksh.data(), sizeof(header));
        std::memcpy(bytes + offsets[i], pass.dksh.data() + header.control_size, header.code_size);
        DkShaderMaker maker;
        dkShaderMakerDefaults(&maker, code_->block, offsets[i]);
        maker.control = pass.dksh.data();
        dkShaderInitialize(&shaders_[i], &maker);
        ::lsfg::dksh::ComputeProgram program;
        if (::lsfg::succeeded(::lsfg::dksh::validate(
                std::span<const std::uint8_t>(pass.dksh.data(), pass.dksh.size()), program))) {
          max_scratch_ = std::max(max_scratch_, program.per_warp_scratch_bytes);
        }
        if (!dkShaderIsValid(&shaders_[i])) {
          Fail("shader failed to initialize");
        }
      }
    }

    if (max_scratch_ > (64u << 10)) {
      Fail("shaders need " + std::to_string(max_scratch_) + " B/warp scratch, queue has 65536");
    }
    const backend::Request request{
        .config = config_,
        .precision = ::lsfg::cache::Precision::high,
        .output = {width, height},
        .memory_budget_bytes = kMemoryBudget,
    };
    backend::Rejection why;
    if (!backend::accept(cache_, request, plan_, why)) {
      Fail("chain cannot run at " + std::to_string(width) + "x" + std::to_string(height) + " (" +
           std::string(why.reason) + ")");
    }
    if (const auto c = backend::describe(cache_.graph, layout_); !::lsfg::succeeded(c)) {
      Fail("descriptors cannot be laid out (" + ErrName(c) + ")");
    }
    for (uint32_t d = 0; d < cache_.graph.dispatches.size(); ++d) {
      for (uint32_t phase = 0; phase < cache_.graph.dispatches[d].variant_count; ++phase) {
        backend::DispatchBinding binding;
        if (const auto c = backend::bind(cache_, plan_, layout_, d, phase, binding); !::lsfg::succeeded(c)) {
          Fail("dispatch " + std::to_string(d) + " cannot be bound (" + ErrName(c) + ")");
        }
      }
    }

    // Intermediate graph images in one zero-filled block; graph::build puts the history images first, then the generated.
    const size_t count = plan_.images.size();
    std::vector<DkImageLayout> layouts(count);
    std::vector<uint32_t> offsets(count, 0);
    std::vector<bool> owned(count, false);
    images_.assign(count, DkImage{});
    chain_.assign(count, nullptr);
    backend::Arena arena;
    for (uint32_t i = 0; i < count; ++i) {
      const auto& image = plan_.images[i];
      if (image.role == graph::ImageRole::history) {
        if (fuentes[i]->w != width || fuentes[i]->h != height) {
          history_[i] = std::make_unique<OwnImage>(device_, width, height);
        }
        chain_[i] = history_[i] ? &history_[i]->image : &fuentes[i]->image;
        continue;
      }
      if (image.role == graph::ImageRole::generated) {
        for (auto& salida : salidas_) {
          salida = std::make_unique<OwnImage>(device_, width, height);
        }
        chain_[i] = &salidas_[0]->image;
        continue;
      }
      DkImageLayoutMaker maker;
      dkImageLayoutMakerDefaults(&maker, device_.dispositivo());
      maker.flags = DkImageFlags_UsageLoadStore | (image.extent.height <= 8 ? DkImageFlags_CustomTileSize : 0u);
      maker.tileSize = DkTileSize_OneGob;
      maker.format = FormatOf(image.format);
      maker.dimensions[0] = image.extent.width;
      maker.dimensions[1] = image.extent.height;
      dkImageLayoutInitialize(&layouts[i], &maker);
      offsets[i] = arena.place(dkImageLayoutGetSize(&layouts[i]), dkImageLayoutGetAlignment(&layouts[i]));
      owned[i] = true;
    }
    if (arena.overflowed()) {
      Fail("images do not fit in one memory block");
    }
    image_memory_ = std::make_unique<Block>(
        device_, uint32_t(arena.block_size()),
        DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit);
    for (uint32_t i = 0; i < count; ++i) {
      if (owned[i]) {
        dkImageInitialize(&images_[i], &layouts[i], image_memory_->block, offsets[i]);
        chain_[i] = &images_[i];
      }
    }

    image_descriptors_ = layout_.image_descriptors + 1;  // the last one: the second output
    image_set_ = std::make_unique<Block>(device_, image_descriptors_ * kDescriptorSize,
                                         DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    sampler_set_ = std::make_unique<Block>(device_, backend::sampler_descriptor_count * kDescriptorSize,
                                           DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    auto* table = static_cast<uint8_t*>(image_set_->cpu());
    for (uint32_t i = 0; i < layout_.images.size(); ++i) {
      const auto& entry = layout_.images[i];
      if (i >= chain_.size() || !chain_[i]) {
        continue;
      }
      DkImageView view;
      dkImageViewDefaults(&view, chain_[i]);
      if (entry.sampled != backend::no_descriptor) {
        dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(table + entry.sampled * kDescriptorSize),
                                    &view, false, false);
      }
      if (entry.storage != backend::no_descriptor) {
        dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(table + entry.storage * kDescriptorSize),
                                    &view, true, false);
      }
    }
    DkImageView salida1;
    dkImageViewDefaults(&salida1, &salidas_[1]->image);
    dkImageDescriptorInitialize(
        reinterpret_cast<DkImageDescriptor*>(table + (image_descriptors_ - 1) * kDescriptorSize), &salida1, true, false);
    auto* samplers = static_cast<uint8_t*>(sampler_set_->cpu());
    for (uint32_t i = 0; i < backend::sampler_descriptor_count; ++i) {
      DkSampler sampler;
      DescribeSampler(i, &sampler);
      dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(samplers + i * kDescriptorSize), &sampler);
    }
    if (plan_.uniform_buffers) {
      uniforms_ = std::make_unique<Block>(device_, plan_.uniform_buffers * backend::uniform_buffer_stride,
                                          DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
      auto* u = static_cast<uint8_t*>(uniforms_->cpu());
      for (uint32_t i = 0; i < plan_.uniform_buffers; ++i) {
        const graph::ConstantBuffer contents = graph::constant_buffer(i, config_);
        std::memcpy(u + i * backend::uniform_buffer_stride, &contents, sizeof(contents));
      }
    }
    REXLOG_INFO("[lsfg] ready {}x{} {} flow 1/{} x{}: {} passes, {} dispatches, cycle {}, warmup {}, {:.1f} MiB, scratch {}",
                width, height, performance ? "performance" : "quality", config_.flow_denominator,
                2, cache_.passes.size(), cache_.graph.dispatches.size(), schedule_.cycle,
                schedule_.warmup_frames, double(arena.used()) / 1048576.0, max_scratch_);
  }

  const DkImage& Input() const { return *chain_[phase_ % graph::history_image_count]; }
  const OwnImage& Salida(uint32_t i) const { return *salidas_[i]; }
  uint32_t width() const { return w_; }
  uint32_t height() const { return h_; }
  uint32_t flow() const { return config_.flow_denominator; }
  bool performance() const { return config_.performance; }
  void Reset() { frames_since_reset_ = 0; }
  bool Ready() const { return frames_since_reset_ > schedule_.warmup_frames; }

  // The generated frame goes into Salida(salida). True once it is valid.
  bool RecordInput(DkCmdBuf cmd, uint32_t salida) {
    dkCmdBufBindImageDescriptorSet(cmd, image_set_->gpu(), image_descriptors_);
    dkCmdBufBindSamplerDescriptorSet(cmd, sampler_set_->gpu(), backend::sampler_descriptor_count);
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    for (const Paso& paso : olas_[phase_]) {
      if (paso.espera) {
        dkCmdBufBarrier(cmd, DkBarrier_Primitives, paso.invalida ? uint32_t(DkInvalidateFlags_Image) : 0u);
      }
      Record(cmd, paso.dispatch, salida);
    }
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    phase_ = (phase_ + 1) % schedule_.cycle;
    ++frames_since_reset_;
    return Ready();
  }

 private:
  Dispositivo& device_;
  uint32_t w_, h_;
  graph::Config config_;
  ::lsfg::cache::Loaded cache_;
  backend::Schedule schedule_;
  backend::Plan plan_;
  backend::DescriptorLayout layout_;
  std::unique_ptr<Block> code_, image_memory_, image_set_, sampler_set_, uniforms_;
  std::vector<DkShader> shaders_;
  std::vector<DkImage> images_;
  std::vector<const DkImage*> chain_;
  std::array<std::unique_ptr<OwnImage>, 2> history_;  // empty where the sources are the history
  std::array<std::unique_ptr<OwnImage>, 2> salidas_;  // the generated frame, one image per present slot
  std::vector<std::vector<Paso>> olas_;               // by phase
  uint32_t image_descriptors_ = 0, phase_ = 0, frames_since_reset_ = 0;
  uint32_t max_scratch_ = 0;

  void Record(DkCmdBuf cmd, uint32_t dispatch, uint32_t salida) {
    backend::DispatchBinding binding;
    if (const auto c = backend::bind(cache_, plan_, layout_, dispatch, phase_, binding); !::lsfg::succeeded(c)) {
      Fail("dispatch " + std::to_string(dispatch) + " cannot be bound (" + ErrName(c) + ")");
    }
    const DkShader* shader = &shaders_[binding.pass];
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &shader, 1);
    std::array<DkResHandle, backend::max_texture_slots> textures{};
    uint32_t texture_slots = 0;
    for (uint32_t i = 0; i < binding.texture_count; ++i) {
      const auto& t = binding.textures[i];
      textures[t.slot] = dkMakeTextureHandle(t.descriptor, t.sampler);
      texture_slots = std::max(texture_slots, t.slot + 1);
    }
    if (texture_slots) {
      dkCmdBufBindTextures(cmd, DkStage_Compute, 0, textures.data(), texture_slots);
    }
    std::array<DkResHandle, backend::max_storage_slots> storages{};
    uint32_t storage_slots = 0;
    for (uint32_t i = 0; i < binding.storage_count; ++i) {
      const auto& st = binding.storages[i];
      const bool otra = salida == 1 && st.image == graph::history_image_count;  // the generated image
      storages[st.slot] = dkMakeImageHandle(otra ? image_descriptors_ - 1 : st.descriptor);
      storage_slots = std::max(storage_slots, st.slot + 1);
    }
    if (storage_slots) {
      dkCmdBufBindImages(cmd, DkStage_Compute, 0, storages.data(), storage_slots);
    }
    if (binding.uniform_slot != backend::no_slot) {
      dkCmdBufBindUniformBuffer(cmd, DkStage_Compute, binding.uniform_slot,
                                uniforms_->gpu() + binding.uniform_buffer * backend::uniform_buffer_stride,
                                backend::uniform_buffer_stride);
    }
    dkCmdBufDispatchCompute(cmd, binding.groups_x, binding.groups_y, 1);
  }
};

struct Job {
  uint32_t k = 0;
  const OwnImage* generado = nullptr;  // null: not ready yet
  int interval_gen = 1;
  int interval_real = 1;
  double step_ns = 0.0;
};

struct State {
  DkQueue lsfg_queue = nullptr;
  DkCmdBuf cmd = nullptr;          // made anew for every frame, from cmd_control
  MemoriaControl cmd_control;
  std::unique_ptr<Block> commands;
  DkFence fences[kSlices]{};
  bool fence_used[kSlices]{};
  uint32_t slice = 0;

  std::unique_ptr<FrameGen> gen;
  uint64_t last_ns = 0;
  double real_ema_ns = 0.0;
  uint64_t real = 0, shown = 0, report_ns = 0;

  std::array<std::unique_ptr<OwnImage>, 2> fuente;  // the real frames, drawn by turns; shown from here
  DkFence dibujada[2]{};                            // the presenter's queue: the source is drawn
  DkFence ready[2]{};
  DkFence done[2]{};
  bool done_used[2]{};
  uint32_t next_k = 0;

  Presentacion* cadena = nullptr;
  uint32_t restore_interval = 0;
  DkQueue present_queue = nullptr;
  DkCmdBuf present_cmd = nullptr;
  std::unique_ptr<Block> present_commands;
  Thread present_thread{};
  bool thread_started = false;

  std::mutex mutex;
  std::condition_variable cv;
  std::deque<Job> jobs;
  bool busy[2]{};
  bool active = false;
  bool stop = false;
  int interval_now = -1;
};

State g_state;

void Blit(DkCmdBuf cmd, const DkImage& src, uint32_t sw, uint32_t sh, const DkImage& dst, uint32_t dw, uint32_t dh) {
  DkImageView sv, dv;
  dkImageViewDefaults(&sv, &src);
  dkImageViewDefaults(&dv, &dst);
  const DkImageRect sr{0, 0, 0, sw, sh, 1};
  const DkImageRect dr{0, 0, 0, dw, dh, 1};
  dkCmdBufBlitImage(cmd, &sv, &sr, &dv, &dr, (sw == dw && sh == dh) ? 0u : uint32_t(DkBlitFlag_FilterLinear), 0);
}

void Submit(DkQueue queue, DkCmdBuf cmd) {
  const DkCmdList list = dkCmdBufFinishList(cmd);
  dkQueueSubmitCommands(queue, list);
}

void PresentWorkerEntry(void*) {
  State& st = g_state;
  // 500 ms sliding window of presented frame intervals (real + generated) for the FPS/FG overlay.
  constexpr size_t kCap = 64;
  std::array<uint32_t, kCap> dts_us{};
  size_t wr = 0, cnt = 0;
  uint64_t prev_show_ns = 0;

  for (;;) {
    Job job;
    {
      std::unique_lock lock(st.mutex);
      st.cv.wait(lock, [&] { return st.stop || !st.jobs.empty(); });
      if (st.stop && st.jobs.empty()) {
        return;
      }
      job = st.jobs.front();
    }
    Presentacion* cadena = st.cadena;
    const uint32_t k = job.k;
    const uint32_t w = cadena->ancho();
    const uint32_t h = cadena->alto();
    dkCmdBufClear(st.present_cmd);
    dkCmdBufAddMemory(st.present_cmd, st.present_commands->block, k * 64 * 1024, 64 * 1024);
    dkQueueWaitFence(st.present_queue, &st.ready[k]);
    const auto show = [&](const OwnImage& from, int interval, bool generated) {
      const int target = dkQueueAcquireImage(st.present_queue, cadena->cadena());
      dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image);
      Blit(st.present_cmd, from.image, from.w, from.h, cadena->Imagen(target), w, h);
      dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image);
      Submit(st.present_queue, st.present_cmd);
      if (interval != st.interval_now) {
        dkSwapchainSetSwapInterval(cadena->cadena(), uint32_t(interval));
        st.interval_now = interval;
      }
      dkQueuePresentImage(st.present_queue, cadena->cadena(), target);
      static uint64_t last = 0, start = 0;
      static uint32_t gens = 0, reals = 0, over25 = 0;
      static double sum_gen = 0.0, sum_real = 0.0, worst = 0.0;
      const uint64_t t = NowNs();
      if (prev_show_ns && t > prev_show_ns) {
        const uint64_t dt_ns = t - prev_show_ns;
        if (dt_ns >= 100'000ull && dt_ns <= 500'000'000ull) {
          dts_us[wr & (kCap - 1)] = uint32_t((dt_ns + 500ull) / 1000ull);
          ++wr;
          if (cnt < kCap) ++cnt;
          uint64_t sum_us = 0;
          uint32_t n = 0;
          for (size_t i = 0; i < cnt; ++i) {
            sum_us += dts_us[(wr - 1 - i) & (kCap - 1)];
            ++n;
            if (sum_us >= 500'000ull && n >= 2) break;
          }
          if (sum_us > 0) {
            g_shown_fps.store(float(double(n) * 1'000'000.0 / double(sum_us)), std::memory_order_relaxed);
          }
        } else if (dt_ns > 500'000'000ull) {
          cnt = 0;
        }
      }
      prev_show_ns = t;
      if (last) {
        const double ms = double(t - last) / 1e6;
        (generated ? sum_gen : sum_real) += ms;
        worst = std::max(worst, ms);
        over25 += ms > 25.0;
      }
      (generated ? gens : reals) += 1;
      last = t;
      if (!start) start = t;
      if (t - start >= 10'000'000'000ull) {
        const double sec = double(t - start) / 1e9;
        REXLOG_INFO("[lsfg pace] {:.0f} s: presented {:.1f} fps ({} gen, {} real); mean gen {:.1f} ms, real {:.1f} ms; "
                    "worst {:.1f} ms; {} >25 ms",
                    sec, double(gens + reals) / sec, gens, reals, gens ? sum_gen / gens : 0.0,
                    reals ? sum_real / reals : 0.0, worst, over25);
        start = t;
        gens = reals = over25 = 0;
        sum_gen = sum_real = worst = 0.0;
      }
    };
    if (job.generado) {
      show(*job.generado, job.interval_gen, true);
      const uint64_t shown_at = NowNs();
      const uint64_t until = shown_at + uint64_t(std::max(0.0, job.step_ns - 2e6));
      while (NowNs() < until) {
        svcSleepThread(int64_t(std::min<uint64_t>(until - NowNs(), 1'000'000ull)));
      }
    }
    show(*st.fuente[k], job.interval_real, false);
    dkQueueSignalFence(st.present_queue, &st.done[k], false);
    dkQueueFlush(st.present_queue);
    {
      std::lock_guard lock(st.mutex);
      st.jobs.pop_front();
      st.busy[k] = false;
      st.done_used[k] = true;
    }
    st.cv.notify_all();
  }
}

// Throws where it cannot go on; the next call goes on from there.
void EnsureQueuesAndThread(Dispositivo& disp) {
  State& st = g_state;
  if (st.thread_started) {
    return;  // the last step
  }
  const DkDevice dev = disp.dispositivo();
  if (!st.commands) {
    st.commands = std::make_unique<Block>(disp, kSlices * kSliceSize,
                                          DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  }
  if (!st.present_commands) {
    st.present_commands = std::make_unique<Block>(disp, 2 * 64 * 1024,
                                                  DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  }
  if (!st.lsfg_queue) {
    // The queue's memory is deko3d's own (about 17 MiB, mostly the scratch below), and the process ends if it finds none.
    void* const prueba = memalign(DK_MEMBLOCK_ALIGNMENT, 24u << 20);
    const bool cabe = prueba != nullptr;
    asm volatile("" : : "r"(prueba) : "memory");  // GCC removes an allocation that is only freed
    std::free(prueba);
    if (!cabe) {
      FailForNow("no 24 MiB piece in the heap for the compute queue");
    }
    // Port 750: dedicated compute+graphics queue with maxConcurrentComputeJobs=512 (default 128 overflows and hangs
    // Switch) and 64 KiB per-warp scratch for LSFG compute kernels.
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, dev);
    qm.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    qm.commandMemorySize = 256 * 1024;
    qm.flushThreshold = 32 * 1024;
    qm.maxConcurrentComputeJobs = 512;
    qm.perWarpScratchMemorySize = 64u << 10;
    st.lsfg_queue = dkQueueCreate(&qm);
    if (!st.lsfg_queue) {
      FailForNow("no compute queue");
    }
  }
  if (!st.present_queue) {
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, dev);
    qm.flags = DkQueueFlags_Graphics;
    qm.commandMemorySize = DK_QUEUE_MIN_CMDMEM_SIZE;
    qm.flushThreshold = DK_QUEUE_MIN_CMDMEM_SIZE / 8;
    st.present_queue = dkQueueCreate(&qm);
    if (!st.present_queue) {
      FailForNow("no present queue");
    }
  }
  if (!st.present_cmd) {
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, dev);
    st.present_cmd = dkCmdBufCreate(&cm);
    if (!st.present_cmd) {
      FailForNow("no command buffer");
    }
  }
  // Never std::thread::detach() on Switch (crashes with 2345-0104): use libnx Thread directly.
  st.stop = false;
  Result rc = threadCreate(&st.present_thread, PresentWorkerEntry, nullptr, nullptr, 64 * 1024, 0x2C, -2);
  if (R_SUCCEEDED(rc)) {
    rc = threadStart(&st.present_thread);
    if (R_FAILED(rc)) {
      threadClose(&st.present_thread);
    }
  }
  if (R_FAILED(rc)) {
    FailForNow("no present thread, result " + std::to_string(rc));
  }
  st.thread_started = true;
}

void NoteFailure(const std::exception& e, bool permanent) {
  const uint32_t wait = g_reintento.Fallo(Ajustes(), permanent, NowNs());
  REXLOG_WARN("[lsfg] unavailable: {} (falling back to real frames; {})", e.what(),
              permanent ? std::string("not tried again until a setting changes")
                        : "next try in " + std::to_string(wait) + " s");
}

int HoldFpsForMode(fh1::ajustes::ModoLsfg modo) {
  switch (modo) {
    case fh1::ajustes::ModoLsfg::k30x2:
      return 30;
    case fh1::ajustes::ModoLsfg::k25x2:
      return 25;
    case fh1::ajustes::ModoLsfg::k20x2:
      return 20;
    default:
      return 0;
  }
}

}  // namespace

bool Planned(bool ui_open) {
#if defined(__SWITCH2__)
  // The player's shader cache holds the Switch 1 GPU's programs.
  (void)ui_open;
  return false;
#endif
  const auto modo = fh1::ajustes::LsfgModo();
  if (modo == fh1::ajustes::ModoLsfg::kOff) {
    // User explicitly turned LSFG off: forget any failure so re-enabling retries cleanly.
    g_reintento.Olvidar();
    g_hold_fps.store(0, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_relaxed);
    g_shown_fps.store(0.0f, std::memory_order_relaxed);
    return false;
  }
  if (ui_open || forza::kbd::IsKeyboardActive()) {
    g_hold_fps.store(0, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_relaxed);
    g_shown_fps.store(0.0f, std::memory_order_relaxed);
    return false;
  }
  if (g_reintento.Espera(Ajustes(), NowNs())) {
    g_hold_fps.store(0, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_relaxed);
    g_shown_fps.store(0.0f, std::memory_order_relaxed);
    return false;
  }
  return true;
}

bool Active() { return g_active.load(std::memory_order_relaxed); }

float ShownFps() {
  return g_active.load(std::memory_order_relaxed) ? g_shown_fps.load(std::memory_order_relaxed) : 0.0f;
}

int HoldFps() { return g_hold_fps.load(std::memory_order_relaxed); }

double EstimatedGpuOverheadMs() {
  if (!g_active.load(std::memory_order_relaxed)) {
    return 0.0;
  }
  return g_quality_active.load(std::memory_order_relaxed) ? 8.5 : 5.5;
}

void Drain() {
  State& st = g_state;
  g_active.store(false, std::memory_order_relaxed);
  g_hold_fps.store(0, std::memory_order_relaxed);
  g_shown_fps.store(0.0f, std::memory_order_relaxed);
  {
    std::unique_lock lock(st.mutex);
    if (!st.active) {
      return;
    }
    st.cv.wait(lock, [&] { return st.jobs.empty() && !st.busy[0] && !st.busy[1]; });
    st.active = false;
  }
  if (st.present_queue) {
    dkQueueWaitIdle(st.present_queue);
  }
  if (st.lsfg_queue) {
    dkQueueWaitIdle(st.lsfg_queue);
  }
  if (st.cadena && st.cadena->creada() && st.interval_now != int(st.restore_interval)) {
    dkSwapchainSetSwapInterval(st.cadena->cadena(), st.restore_interval);
    st.interval_now = int(st.restore_interval);
  }
  if (st.gen) {
    st.gen->Reset();
  }
  st.last_ns = 0;
}

DkImage* BeginFrame(Dispositivo& disp, const Presentacion& cadena) {
  State& st = g_state;
  const uint32_t ow = cadena.ancho(), oh = cadena.alto();
  try {
    if (st.fuente[0] && (st.fuente[0]->w != ow || st.fuente[0]->h != oh)) {
      Drain();
      st.gen.reset();
      st.fuente = {};
    }
    if (!st.gen) {
      CheckHeap();
    }
    EnsureQueuesAndThread(disp);
    if (!st.fuente[0]) {
      std::array<std::unique_ptr<OwnImage>, 2> nuevas;
      for (auto& f : nuevas) {
        f = std::make_unique<OwnImage>(disp, ow, oh);
      }
      st.fuente = std::move(nuevas);  // both or none
    }
  } catch (const std::exception& e) {
    NoteFailure(e, false);
    return nullptr;
  }
  const uint32_t k = st.next_k;
  std::unique_lock lock(st.mutex);
  st.cv.wait(lock, [&] { return !st.busy[k]; });
  return &st.fuente[k]->image;
}

void BeginDraw(DkCmdBuf cmd) {
  State& st = g_state;
  if (st.done_used[st.next_k]) {
    dkCmdBufWaitFence(cmd, &st.done[st.next_k]);
  }
  // The last chain samples both sources (its history); the chains before it ended first.
  if (st.slice) {
    dkCmdBufWaitFence(cmd, &st.fences[(st.slice - 1) % kSlices]);
  }
}

void EndDraw(DkCmdBuf cmd) {
  dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
  dkCmdBufSignalFence(cmd, &g_state.dibujada[g_state.next_k], true);
}

void SubmitFrame(Dispositivo& disp, Presentacion& cadena) {
  State& st = g_state;
  const uint32_t ow = cadena.ancho();
  const uint32_t oh = cadena.alto();
  const bool quality = fh1::ajustes::LsfgCalidad();
  const bool perf = !quality;
  const uint32_t k = st.next_k;
  st.next_k ^= 1;

  const uint32_t max_h = uint32_t(std::clamp(REXCVAR_GET(fh1_lsfg_max_height), 360, 1080));
  const int32_t detalle = REXCVAR_GET(fh1_lsfg_flow);
  const uint32_t flow = detalle >= 3 ? 4u : uint32_t(std::max(detalle, 1));
  uint32_t gw = ow, gh = oh;
  if (gh > max_h) {
    gw = (ow * max_h / oh) & ~1u;
    gh = max_h;
  }
  if (st.gen && (st.gen->width() != gw || st.gen->height() != gh || st.gen->performance() != perf ||
                 st.gen->flow() != flow)) {
    Drain();  // the present thread shows its generated frames
    st.gen.reset();
  }
  if (!st.gen) {
    try {
      st.gen = std::make_unique<FrameGen>(
          disp, gw, gh, flow, perf,
          std::array<const OwnImage*, 2>{st.fuente[k].get(), st.fuente[k ^ 1].get()});
      g_reintento.Olvidar();
    } catch (const Permanent& e) {
      NoteFailure(e, true);
    } catch (const std::exception& e) {
      NoteFailure(e, false);
    }
  }
  {
    std::lock_guard lock(st.mutex);
    st.cadena = &cadena;
    st.restore_interval = cadena.intervalo();
    if (!st.active) {  // starting: fh1_vsync may have changed it since the last time
      st.interval_now = int(st.restore_interval);
    }
    st.active = true;
  }

  const uint64_t now = NowNs();
  if (st.last_ns) {
    if (now - st.last_ns >= 250'000'000ull && st.gen) {
      st.gen->Reset();  // a gap: nothing to interpolate from
    }
    const double d = std::min(100e6, double(now - st.last_ns));
    st.real_ema_ns = st.real_ema_ns > 0.0 ? st.real_ema_ns * 0.85 + d * 0.15 : d;
  }
  st.last_ns = now;

  const uint32_t i = st.slice++ % kSlices;
  if (st.fence_used[i]) {
    dkFenceWait(&st.fences[i], -1);
  }
  dkQueueWaitFence(st.lsfg_queue, &st.dibujada[k]);
  if (st.done_used[k]) {
    dkQueueWaitFence(st.lsfg_queue, &st.done[k]);
  }
  bool ready = false;
  {
    // Not dkCmdBufClear, which loses this list's control memory (fh1_dk_memoria_control.h).
    MemoriaControl::Uso uso(st.cmd_control);
    if (st.cmd) {
      dkCmdBufDestroy(st.cmd);
    }
    st.cmd_control.Reiniciar();
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, disp.dispositivo());
    st.cmd = dkCmdBufCreate(&cm);
    dkCmdBufAddMemory(st.cmd, st.commands->block, i * kSliceSize, kSliceSize);
    dkCmdBufBarrier(st.cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    if (st.gen) {
      const DkImage& real = st.fuente[k]->image;
      if (&st.gen->Input() != &real) {
        Blit(st.cmd, real, ow, oh, st.gen->Input(), gw, gh);
      }
      ready = st.gen->RecordInput(st.cmd, k);
    }
    dkCmdBufBarrier(st.cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
  }
  Submit(st.lsfg_queue, st.cmd);
  dkQueueSignalFence(st.lsfg_queue, &st.ready[k], true);
  dkQueueSignalFence(st.lsfg_queue, &st.fences[i], false);
  st.fence_used[i] = true;
  dkQueueFlush(st.lsfg_queue);

  constexpr double kRefreshNs = 1e9 / 60.0;
  const auto modo = fh1::ajustes::LsfgModo();
  const int hold_fps = HoldFpsForMode(modo);
  const double hold_ns = hold_fps > 0 ? 1e9 / double(hold_fps) : 0.0;

  const bool running = st.gen != nullptr;
  g_active.store(running, std::memory_order_relaxed);
  g_quality_active.store(running && quality, std::memory_order_relaxed);
  g_hold_fps.store(running ? hold_fps : 0, std::memory_order_relaxed);

  Job job;
  job.k = k;
  job.generado = ready ? &st.gen->Salida(k) : nullptr;
  job.interval_real = running ? 1 : int(st.restore_interval);
  job.step_ns = std::max(st.real_ema_ns, hold_ns) / (ready ? 2.0 : 1.0);
  job.interval_gen = std::clamp(int(job.step_ns / kRefreshNs), 1, 4);
  {
    std::lock_guard lock(st.mutex);
    st.busy[k] = true;
    st.jobs.push_back(job);
  }
  st.cv.notify_all();

  ++st.real;
  st.shown += ready ? 2 : 1;
  if (!st.report_ns) {
    st.report_ns = now;
  }
  if (now - st.report_ns >= 10'000'000'000ull) {
    const double sec = double(now - st.report_ns) / 1e9;
    REXLOG_INFO("[lsfg] last {:.0f} s: {:.1f} real fps, {:.1f} shown (gen interval {})", sec, double(st.real) / sec,
                double(st.shown) / sec, job.interval_gen);
    st.real = st.shown = 0;
    st.report_ns = now;
  }
}

void Shutdown() {
  Drain();
  State& st = g_state;
  if (st.thread_started) {
    {
      std::lock_guard lock(st.mutex);
      st.stop = true;
    }
    st.cv.notify_all();
    threadWaitForExit(&st.present_thread);
    threadClose(&st.present_thread);
    st.thread_started = false;
  }
  if (st.present_queue) {
    dkQueueWaitIdle(st.present_queue);
  }
  if (st.lsfg_queue) {
    dkQueueWaitIdle(st.lsfg_queue);
  }
  st.gen.reset();
  for (uint32_t j = 0; j < 2; ++j) {
    st.fuente[j].reset();
    st.done_used[j] = false;
  }
  if (st.present_cmd) {
    dkCmdBufDestroy(st.present_cmd);
    st.present_cmd = nullptr;
  }
  st.present_commands.reset();
  if (st.present_queue) {
    dkQueueDestroy(st.present_queue);
    st.present_queue = nullptr;
  }
  if (st.cmd) {
    MemoriaControl::Uso uso(st.cmd_control);
    dkCmdBufDestroy(st.cmd);
    st.cmd = nullptr;
  }
  st.commands.reset();
  if (st.lsfg_queue) {
    dkQueueDestroy(st.lsfg_queue);
    st.lsfg_queue = nullptr;
  }
  for (uint32_t i = 0; i < kSlices; ++i) {
    st.fence_used[i] = false;
  }
  st.slice = 0;
  st.cadena = nullptr;
  st.interval_now = -1;
  g_reintento.Olvidar();
  g_active.store(false, std::memory_order_relaxed);
  g_hold_fps.store(0, std::memory_order_relaxed);
  g_shown_fps.store(0.0f, std::memory_order_relaxed);
}

}  // namespace fh1::deko::lsfg
