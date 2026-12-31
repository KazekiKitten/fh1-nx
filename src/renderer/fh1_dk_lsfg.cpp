// FH1-nx: LSFG 2x frame generation at presentation over lsfg-deko3d (GPL-3.0-or-later).
// Ported from renut_nx_ultimate_base/app/src/renut_engine/gpu/backend/lsfg_present.cpp (Ports 731-733, 742, 750, 902, 903)
// and adapted to FH1-nx's deko3d presenter (separate compute queue with maxConcurrentComputeJobs=512 + 64 KiB scratch,
// libnx Thread PresentWorker, restore swap interval 0 on Drain).
//
// Made for the least GPU time a frame, not for the upstream chain's exact output (fh1_dk_lsfg_olas.h, Omitidos): the
// player's shaders only find the motion, 33 dispatches of 100, in lists recorded once and submitted again. The frame between
// is drawn straight into the swapchain image by a fragment shader of our own, which moves both real frames half way.

#include "fh1_dk_lsfg.h"

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_compilador.h"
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
#include <utility>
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
constexpr uint32_t kListas = 256 * 1024;      // command memory of the recorded chains (their dispatches are not in it)
constexpr uint32_t kPresentar = 64 * 1024;    // and of one job of the present thread
// The real frames, drawn by turns. A frame is read by its own job and by the next one, so with three the game's next frame
// waits only for the job before last.
constexpr uint32_t kFuentes = 3;
constexpr uint32_t kSiguiente[kFuentes] = {1, 2, 0}, kAnterior[kFuentes] = {2, 0, 1};

// The timestamps of a job: the motion chain, the generated frame's draw, the real one's.
enum Marca : uint32_t { kMovimiento = 0, kGenerado = 2, kReal = 4, kMarcas = 6 };

constexpr char kVs[] = R"(#version 460
void main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }
)";
constexpr char kFsReal[] = R"(#version 460
layout(binding = 0) uniform sampler2D real;
layout(binding = 0, std140) uniform U { vec4 k; };
layout(location = 0) out vec4 o;
void main() { o = vec4(textureLod(real, gl_FragCoord.xy * k.xy, 0.0).rgb, 1.0); }
)";
// The motion's xy leads to the frame before, its zw to the new one, in the motion image's own unit (k.zw).
constexpr char kFsGenerado[] = R"(#version 460
layout(binding = 0) uniform sampler2D anterior;
layout(binding = 1) uniform sampler2D nueva;
layout(binding = 2) uniform sampler2D movimiento;
layout(binding = 0, std140) uniform U { vec4 k; };
layout(location = 0) out vec4 o;
void main() {
  vec2 p = gl_FragCoord.xy * k.xy;
  vec4 m = textureLod(movimiento, p, 0.0) * k.zwzw + p.xyxy;
  o = vec4((textureLod(anterior, m.xy, 0.0).rgb + textureLod(nueva, m.zw, 0.0).rgb) * 0.5, 1.0);
}
)";

std::atomic<bool> g_active{false};
std::atomic<int> g_hold_fps{0};
std::atomic<bool> g_quality_active{false};
std::atomic<float> g_shown_fps{0.0f};
std::atomic<double> g_measured_gpu_ms{0.0};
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
    // Compressed: it is only drawn into and sampled, never copied (the 2D engine and the copy engine must not touch it).
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev.dispositivo());
    m.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
    m.format = DkImageFormat_RGBA8_Unorm;
    m.dimensions[0] = width;
    m.dimensions[1] = height;
    dkImageLayoutInitialize(&layout, &m);
    memory = std::make_unique<Block>(dev, uint32_t(dkImageLayoutGetSize(&layout)),
                                     DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit);
    dkImageInitialize(&image, &layout, memory->block, 0);
  }
};

// DKSH programs in a code block of their own. The control sections are read here only.
struct Codigo {
  std::unique_ptr<Block> memoria;
  std::vector<DkShader> shaders;

  Codigo(Dispositivo& dev, const std::vector<std::span<const uint8_t>>& dkshs) {
    std::vector<uint32_t> offsets;
    backend::Arena arena;
    ::lsfg::dksh::FileHeader header;
    for (const auto& dksh : dkshs) {
      std::memcpy(&header, dksh.data(), sizeof(header));
      offsets.push_back(arena.place(header.code_size, DK_SHADER_CODE_ALIGNMENT));
    }
    (void)arena.place(DK_SHADER_CODE_UNUSABLE_SIZE, 1);
    if (arena.overflowed()) {
      Fail("shaders do not fit in one code block");
    }
    memoria = std::make_unique<Block>(dev, uint32_t(arena.block_size()),
                                      DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    shaders.assign(dkshs.size(), DkShader{});
    for (size_t i = 0; i < dkshs.size(); ++i) {
      std::memcpy(&header, dkshs[i].data(), sizeof(header));
      std::memcpy(static_cast<uint8_t*>(memoria->cpu()) + offsets[i], dkshs[i].data() + header.control_size, header.code_size);
      DkShaderMaker maker;
      dkShaderMakerDefaults(&maker, memoria->block, offsets[i]);
      maker.control = dkshs[i].data();
      dkShaderInitialize(&shaders[i], &maker);
      if (!dkShaderIsValid(&shaders[i])) {
        Fail("shader failed to initialize");
      }
    }
  }
};

void EscribirDescriptor(const Block& tabla, uint32_t i, const DkImage& image, bool storage = false) {
  DkImageView view;
  dkImageViewDefaults(&view, &image);
  dkImageDescriptorInitialize(static_cast<DkImageDescriptor*>(tabla.cpu()) + i, &view, storage, false);
}

// The draws of our own: the real frames' images and the motion of each, and the three shaders. Bound again at every draw.
struct Pintor {
  enum Sampler : uint32_t { kLineal, kExacto };
  enum Uniforme : uint32_t { kPantalla, kEntrada };  // the target's size: the screen, the chain's input
  static constexpr uint32_t kMovimientos = kFuentes;  // descriptors: the sources, then their motions
  Codigo codigo;
  Block descriptores, uniformes;
  std::array<std::array<float, 4>, 2> medidas_{};

  static Codigo Compilar(Dispositivo& dev, Compilador& compilador) {
    std::array<Compilador::Resultado, 3> r = {compilador.Compilar(true, kVs), compilador.Compilar(false, kFsReal),
                                              compilador.Compilar(false, kFsGenerado)};
    std::vector<std::span<const uint8_t>> dkshs;
    for (const auto& uno : r) {
      if (!uno.ok) {
        Fail("built-in shader does not compile: " + uno.log);
      }
      dkshs.push_back(uno.dksh);
    }
    return Codigo(dev, dkshs);
  }

  Pintor(Dispositivo& dev, Compilador& compilador)
      : codigo(Compilar(dev, compilador)),
        descriptores(dev, (2 * kFuentes + 2) * kDescriptorSize, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached),
        uniformes(dev, 2 * DK_UNIFORM_BUF_ALIGNMENT, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached) {
    for (const uint32_t i : {kLineal, kExacto}) {
      DkSampler sampler;
      dkSamplerDefaults(&sampler);
      sampler.minFilter = sampler.magFilter = i == kLineal ? DkFilter_Linear : DkFilter_Nearest;
      sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
      dkSamplerDescriptorInitialize(static_cast<DkSamplerDescriptor*>(descriptores.cpu()) + 2 * kFuentes + i, &sampler);
    }
  }

  void Medidas(Uniforme cual, uint32_t w, uint32_t h, float mx = 0.0f, float my = 0.0f) {
    medidas_[cual] = {1.0f / float(w), 1.0f / float(h), mx, my};
  }

  void Pintar(DkCmdBuf cmd, const DkImage& destino, uint32_t w, uint32_t h, Uniforme medidas,
              std::initializer_list<DkResHandle> texturas) const {
    DkImageView view;
    dkImageViewDefaults(&view, &destino);
    dkCmdBufBindRenderTarget(cmd, &view, nullptr);
    const DkViewport viewport{0.0f, 0.0f, float(w), float(h), 0.0f, 1.0f};
    const DkScissor scissor{0, 0, w, h};
    dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    dkCmdBufSetScissors(cmd, 0, &scissor, 1);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    DkColorState cs;
    dkColorStateDefaults(&cs);
    DkColorWriteState cws;
    dkColorWriteStateDefaults(&cws);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = ds.depthWriteEnable = false;
    dkCmdBufBindRasterizerState(cmd, &rs);
    dkCmdBufBindColorState(cmd, &cs);
    dkCmdBufBindColorWriteState(cmd, &cws);
    dkCmdBufBindDepthStencilState(cmd, &ds);
    dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
    const DkShader* shaders[] = {&codigo.shaders[0], &codigo.shaders[texturas.size() > 1 ? 2 : 1]};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindImageDescriptorSet(cmd, descriptores.gpu(), 2 * kFuentes);
    dkCmdBufBindSamplerDescriptorSet(cmd, descriptores.gpu() + 2 * kFuentes * kDescriptorSize, 2);
    // Pushed, not written by the CPU: the GPU's constant cache would keep the values of other settings.
    const DkGpuAddr ubo = uniformes.gpu() + medidas * DK_UNIFORM_BUF_ALIGNMENT;
    dkCmdBufPushConstants(cmd, ubo, DK_UNIFORM_BUF_ALIGNMENT, 0, sizeof(medidas_[medidas]), medidas_[medidas].data());
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, ubo, DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, texturas.begin(), uint32_t(texturas.size()));
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
  }
};

class FrameGen {
 public:
  // `fuentes`: the images the real frames are drawn into by turns, the next frame's first. At another size than the
  // generator's, the chain reads a scaled copy. `marcas`: the timestamps of each one's job.
  FrameGen(Dispositivo& dev, Pintor& pintor, uint32_t width, uint32_t height, uint32_t flow, bool performance,
           const std::array<std::unique_ptr<OwnImage>, kFuentes>& fuentes, uint32_t primera, DkGpuAddr marcas)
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
    if (schedule_.cycle == 0 || schedule_.cycle % kFuentes != 0) {
      Fail("unexpected schedule");
    }

    std::vector<std::span<const uint8_t>> dkshs;
    for (const auto& pass : cache_.passes) {
      dkshs.emplace_back(pass.dksh.data(), pass.dksh.size());
      ::lsfg::dksh::ComputeProgram program;
      if (::lsfg::succeeded(::lsfg::dksh::validate(dkshs.back(), program))) {
        max_scratch_ = std::max(max_scratch_, program.per_warp_scratch_bytes);
      }
    }
    codigo_ = std::make_unique<Codigo>(device_, dkshs);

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

    // The graph's own images in one zero-filled block, and the motion once for each source: the present thread reads a
    // frame's while the chain writes the next one's.
    const auto& generar = cache_.graph.dispatches.back();
    movimiento_ = cache_.graph.bindings[cache_.graph.variants[generar.variant_first].binding_first + 2];
    const size_t count = plan_.images.size();
    std::vector<DkImageLayout> layouts(count + kFuentes);
    std::vector<uint32_t> offsets(count + kFuentes, kSinSitio);
    images_.assign(count + kFuentes, DkImage{});
    backend::Arena arena;
    for (uint32_t i = 0; i < count + kFuentes; ++i) {
      const auto& image = plan_.images[i < count ? i : movimiento_];
      if (image.role == graph::ImageRole::history || image.role == graph::ImageRole::generated || i == movimiento_) {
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
    }
    if (arena.overflowed()) {
      Fail("images do not fit in one memory block");
    }
    image_memory_ = std::make_unique<Block>(
        device_, uint32_t(arena.block_size()),
        DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | DkMemBlockFlags_ZeroFillInit);
    for (uint32_t i = 0; i < count + kFuentes; ++i) {
      if (offsets[i] != kSinSitio) {
        dkImageInitialize(&images_[i], &layouts[i], image_memory_->block, offsets[i]);
      }
    }

    // The descriptors: the graph's, the frame each source gives the chain, the motions to write.
    fuentes_desc_ = layout_.image_descriptors;
    movimientos_desc_ = fuentes_desc_ + kFuentes;
    image_descriptors_ = movimientos_desc_ + kFuentes;
    image_set_ = std::make_unique<Block>(device_, image_descriptors_ * kDescriptorSize,
                                         DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    sampler_set_ = std::make_unique<Block>(device_, backend::sampler_descriptor_count * kDescriptorSize,
                                           DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    for (uint32_t i = 0; i < layout_.images.size(); ++i) {
      const auto& entry = layout_.images[i];
      if (offsets[i] == kSinSitio) {
        continue;
      }
      if (entry.sampled != backend::no_descriptor) {
        EscribirDescriptor(*image_set_, entry.sampled, images_[i]);
      }
      if (entry.storage != backend::no_descriptor) {
        EscribirDescriptor(*image_set_, entry.storage, images_[i], true);
      }
    }
    if (fuentes[0]->w != width || fuentes[0]->h != height) {
      entrada_ = std::make_unique<OwnImage>(device_, width, height);
      pintor.Medidas(Pintor::kEntrada, width, height);
    }
    for (uint32_t k = 0; k < kFuentes; ++k) {
      EscribirDescriptor(*image_set_, fuentes_desc_ + k, entrada_ ? entrada_->image : fuentes[k]->image);
      EscribirDescriptor(*image_set_, movimientos_desc_ + k, images_[count + k], true);
      EscribirDescriptor(pintor.descriptores, Pintor::kMovimientos + k, images_[count + k]);
    }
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
    const size_t despachos = Grabar(pintor, primera, marcas);
    REXLOG_INFO("[lsfg] ready {}x{} {} flow 1/{} x{}: {} of {} dispatches, cycle {}, warmup {}, {:.1f} MiB, scratch {}",
                width, height, performance ? "performance" : "quality", config_.flow_denominator, 2, despachos,
                cache_.graph.dispatches.size(), schedule_.cycle, schedule_.warmup_frames,
                double(arena.used()) / 1048576.0, max_scratch_);
  }
  ~FrameGen() {
    MemoriaControl::Uso uso(control_);
    dkCmdBufDestroy(cmd_);
  }

  // The motion's unit to the screen's: what it has to be multiplied by, over the generator's size.
  float Escala() const { return graph::constant_buffer(1, config_).resolution_inverse_scale; }
  uint32_t width() const { return w_; }
  uint32_t height() const { return h_; }
  uint32_t flow() const { return config_.flow_denominator; }
  bool performance() const { return config_.performance; }
  void Reset() { frames_since_reset_ = 0; }
  bool Ready() const { return frames_since_reset_ > schedule_.warmup_frames; }

  // The motion between the frame before and the next source by turns. True once it is valid.
  bool Submit(DkQueue queue) {
    if (!enviado_) {
      dkQueueSubmitCommands(queue, inicio_);
      enviado_ = true;
    }
    dkQueueSubmitCommands(queue, listas_[phase_]);
    phase_ = (phase_ + 1) % schedule_.cycle;
    ++frames_since_reset_;
    return Ready();
  }

 private:
  static constexpr uint32_t kSinSitio = ~0u;
  Dispositivo& device_;
  uint32_t w_, h_;
  graph::Config config_;
  ::lsfg::cache::Loaded cache_;
  backend::Schedule schedule_;
  backend::Plan plan_;
  backend::DescriptorLayout layout_;
  std::unique_ptr<Codigo> codigo_;
  std::unique_ptr<Block> image_memory_, image_set_, sampler_set_, uniforms_, comandos_;
  std::vector<DkImage> images_;        // the graph's, then the motions
  std::unique_ptr<OwnImage> entrada_;  // the real frame at the generator's size; empty where the sources have it
  MemoriaControl control_;
  DkCmdBuf cmd_ = nullptr;
  DkCmdList inicio_{};
  std::vector<DkCmdList> listas_;  // by phase
  bool enviado_ = false;
  uint32_t image_descriptors_ = 0, fuentes_desc_ = 0, movimientos_desc_ = 0, movimiento_ = 0;
  uint32_t phase_ = 0, frames_since_reset_ = 0;
  uint32_t max_scratch_ = 0;

  // Every phase's chain once; phase and source go up together, so each phase always has the same source. Returns its
  // dispatches.
  size_t Grabar(const Pintor& pintor, uint32_t primera, DkGpuAddr marcas) {
    comandos_ = std::make_unique<Block>(device_, kListas, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    const std::vector<uint8_t> omitidos = Omitidos(cache_.graph, config_.flow_denominator);
    size_t despachos = 0;
    // The control memory (fh1_dk_memoria_control.h): deko3d would lose most of it with the generator.
    MemoriaControl::Uso uso(control_);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, device_.dispositivo());
    cmd_ = dkCmdBufCreate(&cm);
    dkCmdBufAddMemory(cmd_, comandos_->block, 0, kListas);
    dkCmdBufBarrier(cmd_, DkBarrier_Full, DkInvalidateFlags_Shader);  // the code block's address may have held another's
    inicio_ = dkCmdBufFinishList(cmd_);
    for (uint32_t phase = 0; phase < schedule_.cycle; ++phase) {
      const uint32_t k = (primera + phase) % kFuentes;
      const DkGpuAddr marca = marcas + (k * kMarcas + kMovimiento) * 16;
      dkCmdBufBarrier(cmd_, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
      dkCmdBufReportCounter(cmd_, DkCounter_Timestamp, marca);
      if (entrada_) {
        pintor.Pintar(cmd_, entrada_->image, w_, h_, Pintor::kEntrada, {dkMakeTextureHandle(k, Pintor::kLineal)});
        dkCmdBufBarrier(cmd_, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
      }
      dkCmdBufBindImageDescriptorSet(cmd_, image_set_->gpu(), image_descriptors_);
      dkCmdBufBindSamplerDescriptorSet(cmd_, sampler_set_->gpu(), backend::sampler_descriptor_count);
      const std::vector<Paso> pasos = Olas(cache_.graph, phase, omitidos);
      despachos = pasos.size();
      for (const Paso& paso : pasos) {
        if (paso.espera) {
          dkCmdBufBarrier(cmd_, DkBarrier_Primitives, paso.invalida ? uint32_t(DkInvalidateFlags_Image) : 0u);
        }
        Record(cmd_, paso.dispatch, phase, k);
      }
      dkCmdBufBarrier(cmd_, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
      dkCmdBufReportCounter(cmd_, DkCounter_Timestamp, marca + 16);
      listas_.push_back(dkCmdBufFinishList(cmd_));
    }
    return despachos;
  }

  void Record(DkCmdBuf cmd, uint32_t dispatch, uint32_t phase, uint32_t k) {
    backend::DispatchBinding binding;
    if (const auto c = backend::bind(cache_, plan_, layout_, dispatch, phase, binding); !::lsfg::succeeded(c)) {
      Fail("dispatch " + std::to_string(dispatch) + " cannot be bound (" + ErrName(c) + ")");
    }
    const DkShader* shader = &codigo_->shaders[binding.pass];
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &shader, 1);
    std::array<DkResHandle, backend::max_texture_slots> textures{};
    uint32_t texture_slots = 0;
    for (uint32_t i = 0; i < binding.texture_count; ++i) {
      const auto& t = binding.textures[i];
      const bool real = t.image < graph::history_image_count;
      textures[t.slot] = dkMakeTextureHandle(real ? fuentes_desc_ + k : t.descriptor, t.sampler);
      texture_slots = std::max(texture_slots, t.slot + 1);
    }
    if (texture_slots) {
      dkCmdBufBindTextures(cmd, DkStage_Compute, 0, textures.data(), texture_slots);
    }
    std::array<DkResHandle, backend::max_storage_slots> storages{};
    uint32_t storage_slots = 0;
    for (uint32_t i = 0; i < binding.storage_count; ++i) {
      const auto& st = binding.storages[i];
      storages[st.slot] = dkMakeImageHandle(st.image == movimiento_ ? movimientos_desc_ + k : st.descriptor);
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
  bool generado = false;  // false: not ready yet
  int interval_gen = 1;
  int interval_real = 1;
  double step_ns = 0.0;
};

struct State {
  DkQueue lsfg_queue = nullptr;
  std::unique_ptr<Pintor> pintor;
  std::unique_ptr<Block> marcas;  // kMarcas timestamps a source

  std::unique_ptr<FrameGen> gen;
  uint64_t last_ns = 0;
  double real_ema_ns = 0.0;
  uint64_t real = 0, shown = 0, report_ns = 0;
  double gpu_ms[3]{};  // by part, since the last report
  uint32_t gpu_n = 0;

  std::array<std::unique_ptr<OwnImage>, kFuentes> fuente;  // the real frames, drawn by turns; shown from here
  DkFence dibujada[kFuentes]{};                            // the presenter's queue: the source is drawn
  DkFence ready[kFuentes]{};                               // the chain's: its motion is done
  DkFence done[kFuentes]{};                                // the present queue's: its job is
  bool done_used[kFuentes]{};
  bool done_generado[kFuentes]{};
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
  bool busy[kFuentes]{};
  bool active = false;
  bool stop = false;
  std::atomic<bool> present_failed{false};
  bool rebuild_swapchain = false;  // consumed on the painting thread after Drain
  int interval_now = -1;
};

State g_state;

void Submit(DkQueue queue, DkCmdBuf cmd) {
  const DkCmdList list = dkCmdBufFinishList(cmd);
  dkQueueSubmitCommands(queue, list);
}

void PresentWorkerEntry(void*) {
  State& st = g_state;
  const auto fail = [&] {
    // A failed deko3d queue cannot be submitted to again. Release both BeginFrame
    // and Drain, including any job the painter queued while this one was in flight.
    {
      std::lock_guard lock(st.mutex);
      st.present_failed = true;
      st.jobs.clear();
      std::fill(std::begin(st.busy), std::end(st.busy), false);
    }
    st.cv.notify_all();
    REXLOG_WARN("[lsfg] presentation failed, using real frames until renderer shutdown");
  };
  // 500 ms sliding window of presented frame intervals (real + generated) for the FPS/FG overlay.
  constexpr size_t kCap = 64;
  std::array<uint32_t, kCap> dts_us{};
  size_t wr = 0, cnt = 0;
  uint64_t prev_show_ns = 0;

  for (;;) {
    Job job;
    Presentacion* cadena;
    {
      std::unique_lock lock(st.mutex);
      st.cv.wait(lock, [&] { return st.stop || !st.jobs.empty(); });
      if (st.stop && st.jobs.empty()) {
        return;
      }
      job = st.jobs.front();
      cadena = st.cadena;
    }
    const uint32_t k = job.k;
    const uint32_t w = cadena->ancho();
    const uint32_t h = cadena->alto();
    dkCmdBufClear(st.present_cmd);
    dkCmdBufAddMemory(st.present_cmd, st.present_commands->block, k * kPresentar, kPresentar);
    dkQueueWaitFence(st.present_queue, &st.ready[k]);
    const auto show = [&](int interval, bool generated) {
      if (dkQueueIsInErrorState(st.present_queue)) return false;
      const int target = dkQueueAcquireImage(st.present_queue, cadena->cadena());
      const DkGpuAddr marca = st.marcas->gpu() + (k * kMarcas + (generated ? kGenerado : kReal)) * 16;
      dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
      dkCmdBufReportCounter(st.present_cmd, DkCounter_Timestamp, marca);
      if (generated) {
        st.pintor->Pintar(st.present_cmd, cadena->Imagen(target), w, h, Pintor::kPantalla,
                          {dkMakeTextureHandle(kAnterior[k], Pintor::kLineal), dkMakeTextureHandle(k, Pintor::kLineal),
                           dkMakeTextureHandle(Pintor::kMovimientos + k, Pintor::kLineal)});
      } else {
        st.pintor->Pintar(st.present_cmd, cadena->Imagen(target), w, h, Pintor::kPantalla,
                          {dkMakeTextureHandle(k, Pintor::kExacto)});
      }
      dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Image);
      dkCmdBufReportCounter(st.present_cmd, DkCounter_Timestamp, marca + 16);
      if (dkQueueIsInErrorState(st.present_queue)) return false;
      Submit(st.present_queue, st.present_cmd);
      // PresentImage flushes the queue itself. Include the last reader's fence in
      // that submission: another flush after a failed present aborts in deko3d.
      if (!generated) dkQueueSignalFence(st.present_queue, &st.done[k], false);
      if (interval != st.interval_now) {
        dkSwapchainSetSwapInterval(cadena->cadena(), uint32_t(interval));
        st.interval_now = interval;
      }
      if (dkQueueIsInErrorState(st.present_queue)) return false;
      dkQueuePresentImage(st.present_queue, cadena->cadena(), target);
      if (dkQueueIsInErrorState(st.present_queue)) return false;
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
      return true;
    };
    if (job.generado) {
      if (!show(job.interval_gen, true)) return fail();
      const uint64_t shown_at = NowNs();
      const uint64_t until = shown_at + uint64_t(std::max(0.0, job.step_ns - 2e6));
      if (const uint64_t ahora = NowNs(); ahora < until) {
        svcSleepThread(int64_t(until - ahora));
      }
    }
    if (!show(job.interval_real, false)) return fail();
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
void EnsureQueuesAndThread(Dispositivo& disp, Compilador& compilador) {
  State& st = g_state;
  if (st.thread_started) {
    return;  // the last step
  }
  const DkDevice dev = disp.dispositivo();
  if (!st.pintor) {
    st.pintor = std::make_unique<Pintor>(disp, compilador);
  }
  if (!st.marcas) {
    st.marcas = std::make_unique<Block>(disp, kFuentes * kMarcas * 16,
                                        DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    std::memset(st.marcas->cpu(), 0, kFuentes * kMarcas * 16);
  }
  if (!st.present_commands) {
    st.present_commands = std::make_unique<Block>(disp, kFuentes * kPresentar,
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
    dkCmdBufAddMemory(st.present_cmd, st.present_commands->block, 0, kPresentar);
    dkCmdBufBarrier(st.present_cmd, DkBarrier_Full, DkInvalidateFlags_Shader);
    Submit(st.present_queue, st.present_cmd);
    dkQueueWaitIdle(st.present_queue);  // the first job takes this memory again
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
    // Retry resource or shader failures on re-enable. A faulted queue needs a new renderer.
    g_reintento.Olvidar();
    g_hold_fps.store(0, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_relaxed);
    g_shown_fps.store(0.0f, std::memory_order_relaxed);
    return false;
  }
  if (g_state.present_failed || ui_open || forza::kbd::IsKeyboardActive()) {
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
  const double measured = g_measured_gpu_ms.load(std::memory_order_relaxed);
  if (measured > 0.0) {
    return std::clamp(measured, 0.5, 15.0);
  }
  // Conservative fallback until the first measured [lsfg gpu] timestamps arrive.
  return g_quality_active.load(std::memory_order_relaxed) ? 8.5 : 5.5;
}

void Drain() {
  State& st = g_state;
  g_active.store(false, std::memory_order_relaxed);
  g_hold_fps.store(0, std::memory_order_relaxed);
  g_shown_fps.store(0.0f, std::memory_order_relaxed);
  g_measured_gpu_ms.store(0.0, std::memory_order_relaxed);
  for (bool& g : st.done_generado) g = false;
  {
    std::unique_lock lock(st.mutex);
    if (!st.active) {
      return;
    }
    st.cv.wait(lock, [&] { return st.jobs.empty(); });
    st.active = false;
  }
  if (st.present_queue) {
    if (!st.present_failed) dkQueueWaitIdle(st.present_queue);
    if (dkQueueIsInErrorState(st.present_queue)) {
      st.present_failed = true;
      // A failed present may have acquired a window buffer or queued a fence that never fires.
      st.rebuild_swapchain = true;
    }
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

bool DrainForDirectPresent() {
  Drain();
  return std::exchange(g_state.rebuild_swapchain, false);
}

DkImage* BeginFrame(Dispositivo& disp, Compilador& compilador, const Presentacion& cadena) {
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
    EnsureQueuesAndThread(disp, compilador);
    if (!st.fuente[0]) {
      std::array<std::unique_ptr<OwnImage>, kFuentes> nuevas;
      for (auto& f : nuevas) {
        f = std::make_unique<OwnImage>(disp, ow, oh);
      }
      st.fuente = std::move(nuevas);  // all or none
      for (uint32_t k = 0; k < kFuentes; ++k) {
        EscribirDescriptor(st.pintor->descriptores, k, st.fuente[k]->image);
      }
      st.pintor->Medidas(Pintor::kPantalla, ow, oh);
    }
  } catch (const Permanent& e) {
    NoteFailure(e, true);
    return nullptr;
  } catch (const std::exception& e) {
    NoteFailure(e, false);
    return nullptr;
  }
  // The job after this image's last one reads it too.
  const uint32_t k = st.next_k;
  {
    std::unique_lock lock(st.mutex);
    st.cv.wait(lock, [&] { return st.present_failed || (!st.busy[k] && !st.busy[kSiguiente[k]]); });
    if (st.present_failed) return nullptr;
  }
  // busy ends at submission. Before reading the timestamps or recording over this
  // slot's command memory, the CPU needs GPU completion too. BeginDraw's GPU wait
  // only protects the source image. dkFenceWait polls first, even with a timeout.
  if (st.done_used[k]) {
    const auto result = dkFenceWait(&st.done[k], 2'000'000'000ll);
    // deko3d also releases outstanding waits when a queue faults.
    if (result != DkResult_Success || st.present_failed) return nullptr;
  }
  return &st.fuente[k]->image;
}

void BeginDraw(DkCmdBuf cmd) {
  State& st = g_state;
  // The chains that read it ended before their jobs.
  if (const uint32_t k = kSiguiente[st.next_k]; st.done_used[k]) {
    dkCmdBufWaitFence(cmd, &st.done[k]);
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
  st.next_k = kSiguiente[k];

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
          disp, *st.pintor, gw, gh, flow, perf, st.fuente, k, st.marcas->gpu());
      st.pintor->Medidas(Pintor::kPantalla, ow, oh, st.gen->Escala() / float(gw), st.gen->Escala() / float(gh));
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

  // The last job of this source, before its timestamps are written again.
  if (st.done_used[k] && st.done_generado[k]) {
    const auto* const marca = static_cast<const volatile uint64_t*>(st.marcas->cpu()) + k * kMarcas * 2;
    bool vale = true;
    double ms[3];
    for (uint32_t i = 0; i < 3; ++i) {
      const uint64_t desde = marca[i * 4 + 1], hasta = marca[i * 4 + 3];
      ms[i] = double(dkTimestampToNs(hasta - desde)) / 1e6;
      vale = vale && desde && hasta > desde && ms[i] < 100.0;
    }
    if (vale) {
      for (uint32_t i = 0; i < 3; ++i) st.gpu_ms[i] += ms[i];
      ++st.gpu_n;
      const double overhead = ms[0] + ms[1];
      const double prev = g_measured_gpu_ms.load(std::memory_order_relaxed);
      g_measured_gpu_ms.store(prev > 0.0 ? prev * 0.85 + overhead * 0.15 : overhead, std::memory_order_relaxed);
    }
  }

  dkQueueWaitFence(st.lsfg_queue, &st.dibujada[k]);  // and with it for the last reader of the motion written here
  const bool ready = st.gen && st.gen->Submit(st.lsfg_queue);
  st.done_generado[k] = ready;
  dkQueueSignalFence(st.lsfg_queue, &st.ready[k], true);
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
  job.generado = ready;
  job.interval_real = running ? 1 : int(st.restore_interval);
  job.step_ns = std::max(st.real_ema_ns, hold_ns) / (ready ? 2.0 : 1.0);
  job.interval_gen = std::clamp(int(job.step_ns / kRefreshNs), 1, 4);
  {
    std::lock_guard lock(st.mutex);
    if (st.present_failed) return;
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
    if (st.gpu_n) {
      const double n = st.gpu_n;
      REXLOG_INFO("[lsfg gpu] ms a real frame: {:.2f} motion + {:.2f} generated picture + {:.2f} real picture = {:.2f}",
                  st.gpu_ms[0] / n, st.gpu_ms[1] / n, st.gpu_ms[2] / n,
                  (st.gpu_ms[0] + st.gpu_ms[1] + st.gpu_ms[2]) / n);
    }
    std::fill(std::begin(st.gpu_ms), std::end(st.gpu_ms), 0.0);
    st.gpu_n = 0;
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
  if (st.present_queue && !st.present_failed) {
    dkQueueWaitIdle(st.present_queue);
  }
  if (st.lsfg_queue) {
    dkQueueWaitIdle(st.lsfg_queue);
  }
  st.gen.reset();
  for (uint32_t j = 0; j < kFuentes; ++j) {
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
  st.marcas.reset();
  st.pintor.reset();
  if (st.lsfg_queue) {
    dkQueueDestroy(st.lsfg_queue);
    st.lsfg_queue = nullptr;
  }
  st.cadena = nullptr;
  st.present_failed = false;
  st.rebuild_swapchain = false;
  st.interval_now = -1;
  g_reintento.Olvidar();
  g_active.store(false, std::memory_order_relaxed);
  g_hold_fps.store(0, std::memory_order_relaxed);
  g_shown_fps.store(0.0f, std::memory_order_relaxed);
}

}  // namespace fh1::deko::lsfg
