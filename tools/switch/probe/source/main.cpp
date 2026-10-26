// FH1-nx GPU budget probe (docs/plan.md, step 1.2).
//
// Loads sdmc:/switch/fh1-nx/probe/fh1probe.bin (tools/fh1_probe_pack.py: the DKSH of the pixel shaders one FH1 race
// frame loads), asks for the stock performance configuration 0x92220008 (CPU 1020 MHz, GPU 460.8 MHz, memory
// 1331.2 MHz, handheld), and draws each pixel shader over a full 1280x720 RGBA16F target with dummy textures and
// constants, timed with GPU timestamps. Writes sdmc:/switch/fh1-nx/probe/results.txt and returns to the menu.
//
// What it measures: the GPU cost of one full-screen pass of each shader. It is not the frame's cost (that needs the
// replay, step 1.3: real coverage, real textures, real constants), but it shows which shaders are expensive, checks
// that the console's uam output runs, and checks the clocks a homebrew program gets.

#include <switch.h>
#include <deko3d.h>

#include <algorithm>
#include <cinttypes>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <sys/stat.h>

namespace {

constexpr const char* kPackPath = "sdmc:/switch/fh1-nx/probe/fh1probe.bin";
constexpr const char* kResultPath = "sdmc:/switch/fh1-nx/probe/results.txt";
constexpr uint32_t kWidth = 1280, kHeight = 720;
constexpr uint32_t kRepeats = 4;           // full-screen draws per timed shader
constexpr uint32_t kPerformanceConfig = 0x92220008;  // GPU 460.8 MHz, EMC 1331.2 MHz (nfsmw-nx platform-notes.md)
// The GM20B's timestamp counter advances once every 625/384 ns (nfsmw-nx measuring.md: x1.627 against wall clock).
constexpr double kTimestampNs = 625.0 / 384.0;
// Translated shaders read float constants at binding 0 (vertex) / 1 (pixel), 256 vectors, and the shared constants at
// binding 2: FH1-nx's 93 vectors (thirdparty/reblue-XenosRecomp shader_common.h, RENUT_SHARED_VECTORS).
constexpr uint32_t kFloatUboBytes = 256 * 16;
constexpr uint32_t kSharedUboBytes = 93 * 16;
constexpr uint32_t kMaxSlots = 32;

struct PackEntry {
  uint64_t hash;
  uint32_t dksh_offset, dksh_size;
  uint32_t mask_2d, mask_cube, mask_3d;
  uint32_t uses;
};

struct Timing {
  uint64_t hash;
  uint32_t uses;
  double ms;
};

FILE* g_log;

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void Log(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  if (g_log) {
    vfprintf(g_log, fmt, args);
    fflush(g_log);
  }
  va_end(args);
}

std::vector<uint8_t> ReadFile(const char* path) {
  std::vector<uint8_t> data;
  FILE* f = fopen(path, "rb");
  if (!f) return data;
  fseek(f, 0, SEEK_END);
  data.resize(size_t(ftell(f)));
  rewind(f);
  if (fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
  fclose(f);
  return data;
}

uint32_t Align(uint32_t value, uint32_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }

uint32_t ReadClock(PcvModuleId module) {
  ClkrstSession session;
  uint32_t hz = 0;
  if (R_SUCCEEDED(clkrstOpenSession(&session, module, 3))) {
    clkrstGetClockRate(&session, &hz);
    clkrstCloseSession(&session);
  }
  return hz;
}

// Simple bump allocator over one memory block.
struct Arena {
  DkMemBlock block{};
  uint32_t size = 0, used = 0;
  void Create(DkDevice device, uint32_t bytes, uint32_t flags) {
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, device, Align(bytes, DK_MEMBLOCK_ALIGNMENT));
    maker.flags = flags;
    block = dkMemBlockCreate(&maker);
    size = Align(bytes, DK_MEMBLOCK_ALIGNMENT);
  }
  uint32_t Take(uint32_t bytes, uint32_t alignment) {
    used = Align(used, alignment);
    const uint32_t offset = used;
    used += bytes;
    return used <= size ? offset : UINT32_MAX;
  }
  uint8_t* Cpu(uint32_t offset) const { return static_cast<uint8_t*>(dkMemBlockGetCpuAddr(block)) + offset; }
  DkGpuAddr Gpu(uint32_t offset) const { return dkMemBlockGetGpuAddr(block) + offset; }
};

class Probe {
 public:
  bool Run();

 private:
  bool LoadShader(DkShader& shader, const void* code, uint32_t size);
  void InitImage(DkImage& image, DkImageType type, DkImageFormat format, uint32_t w, uint32_t h, uint32_t d,
                 uint32_t flags);
  void FillImage(DkImage& image, DkImageType type, uint32_t w, uint32_t h, uint32_t layers);
  double TimePass(const DkShader& pixel, uint32_t mask_2d, uint32_t mask_cube, uint32_t mask_3d);

  DkDevice device_{};
  DkQueue queue_{};
  DkCmdBuf cmdbuf_{};
  Arena code_, cmd_, data_, images_;
  DkShader vertex_{}, base_{};
  DkImage target_{}, tex2d_{}, texcube_{}, tex3d_{};
  uint32_t ubo_vs_ = 0, ubo_ps_ = 0, ubo_shared_ = 0, reports_ = 0;
  uint32_t image_descriptors_ = 0, sampler_descriptors_ = 0;
};

bool Probe::LoadShader(DkShader& shader, const void* code, uint32_t size) {
  const uint32_t offset = code_.Take(size, DK_SHADER_CODE_ALIGNMENT);
  if (offset == UINT32_MAX || offset + size + DK_SHADER_CODE_UNUSABLE_SIZE > code_.size) return false;
  memcpy(code_.Cpu(offset), code, size);
  DkShaderMaker maker;
  dkShaderMakerDefaults(&maker, code_.block, offset);
  dkShaderInitialize(&shader, &maker);
  return dkShaderIsValid(&shader);
}

void Probe::InitImage(DkImage& image, DkImageType type, DkImageFormat format, uint32_t w, uint32_t h, uint32_t d,
                      uint32_t flags) {
  DkImageLayoutMaker maker;
  dkImageLayoutMakerDefaults(&maker, device_);
  maker.type = type;
  maker.flags = flags;
  maker.format = format;
  maker.dimensions[0] = w;
  maker.dimensions[1] = h;
  maker.dimensions[2] = d;
  DkImageLayout layout;
  dkImageLayoutInitialize(&layout, &maker);
  const uint32_t offset = images_.Take(uint32_t(dkImageLayoutGetSize(&layout)), dkImageLayoutGetAlignment(&layout));
  dkImageInitialize(&image, &layout, images_.block, offset);
}

// Noise, so sampling walks the texture like real content would (an RGBA8 texture costs more bandwidth than FH1's
// DXT1, so this errs on the slow side).
void Probe::FillImage(DkImage& image, DkImageType type, uint32_t w, uint32_t h, uint32_t layers) {
  const uint32_t bytes = w * h * layers * 4;
  const uint32_t staging = data_.Take(bytes, 256);
  uint32_t seed = 0x1234567u;
  auto* p = reinterpret_cast<uint32_t*>(data_.Cpu(staging));
  for (uint32_t i = 0; i < bytes / 4; ++i) {
    seed = seed * 1664525u + 1013904223u;
    p[i] = seed;
  }
  DkImageView view;
  dkImageViewDefaults(&view, &image);
  DkCopyBuf src{data_.Gpu(staging), 0, 0};
  DkImageRect rect{0, 0, 0, w, h, layers};
  dkCmdBufCopyBufferToImage(cmdbuf_, &src, &view, &rect, 0);
  (void)type;
}

double Probe::TimePass(const DkShader& pixel, uint32_t mask_2d, uint32_t mask_cube, uint32_t mask_3d) {
  const DkShader* shaders[] = {&vertex_, &pixel};
  dkCmdBufBindShaders(cmdbuf_, DkStageFlag_GraphicsMask, shaders, 2);
  // Image descriptors: 0 = 2D, 1 = cube, 2 = 3D; one sampler.
  for (uint32_t slot = 0; slot < kMaxSlots; ++slot) {
    const uint32_t bit = 1u << slot;
    int image = (mask_cube & bit) ? 1 : (mask_3d & bit) ? 2 : (mask_2d & bit) ? 0 : -1;
    if (image >= 0) dkCmdBufBindTexture(cmdbuf_, DkStage_Fragment, slot, dkMakeTextureHandle(uint32_t(image), 0));
  }
  const uint32_t report = reports_;
  dkCmdBufBarrier(cmdbuf_, DkBarrier_Full, 0);
  dkCmdBufReportCounter(cmdbuf_, DkCounter_Timestamp, data_.Gpu(report));
  for (uint32_t i = 0; i < kRepeats; ++i) dkCmdBufDraw(cmdbuf_, DkPrimitive_Triangles, 3, 1, 0, 0);
  dkCmdBufBarrier(cmdbuf_, DkBarrier_Full, 0);
  dkCmdBufReportCounter(cmdbuf_, DkCounter_Timestamp, data_.Gpu(report + 16));
  DkFence fence{};
  dkCmdBufSignalFence(cmdbuf_, &fence, true);
  dkQueueSubmitCommands(queue_, dkCmdBufFinishList(cmdbuf_));
  dkQueueFlush(queue_);
  if (dkFenceWait(&fence, 2'000'000'000LL) != DkResult_Success) return -1.0;
  dkCmdBufClear(cmdbuf_);
  cmd_.used = 0;
  dkCmdBufAddMemory(cmdbuf_, cmd_.block, 0, cmd_.size);
  // Each report is 16 bytes: the counter value, then the timestamp.
  const uint64_t t0 = *reinterpret_cast<const uint64_t*>(data_.Cpu(report + 8));
  const uint64_t t1 = *reinterpret_cast<const uint64_t*>(data_.Cpu(report + 24));
  return double(t1 - t0) * kTimestampNs / 1e6 / kRepeats;
}

bool Probe::Run() {
  std::vector<uint8_t> pack = ReadFile(kPackPath);
  if (pack.size() < 12 || memcmp(pack.data(), "FH1P0001", 8) != 0) {
    Log("missing or invalid %s (make it with tools/fh1_probe_pack.py)\n", kPackPath);
    return false;
  }
  uint32_t count;
  memcpy(&count, pack.data() + 8, 4);
  std::vector<PackEntry> entries(count);
  memcpy(entries.data(), pack.data() + 12, count * sizeof(PackEntry));
  Log("pack: %u pixel shaders\n", count);

  DkDeviceMaker device_maker;
  dkDeviceMakerDefaults(&device_maker);
  device_maker.flags = DkDeviceFlags_OriginUpperLeft | DkDeviceFlags_DepthZeroToOne;
  device_ = dkDeviceCreate(&device_maker);
  DkQueueMaker queue_maker;
  dkQueueMakerDefaults(&queue_maker, device_);
  queue_maker.flags = DkQueueFlags_Graphics;
  queue_ = dkQueueCreate(&queue_maker);

  code_.Create(device_, 4 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
  cmd_.Create(device_, 1 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  data_.Create(device_, 16 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  images_.Create(device_, 64 << 20, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
  DkCmdBufMaker cmdbuf_maker;
  dkCmdBufMakerDefaults(&cmdbuf_maker, device_);
  cmdbuf_ = dkCmdBufCreate(&cmdbuf_maker);
  dkCmdBufAddMemory(cmdbuf_, cmd_.block, 0, cmd_.size);

  std::vector<uint8_t> vsh = ReadFile("romfs:/shaders/probe_vsh.dksh");
  std::vector<uint8_t> fsh = ReadFile("romfs:/shaders/base_fsh.dksh");
  if (vsh.empty() || fsh.empty() || !LoadShader(vertex_, vsh.data(), uint32_t(vsh.size())) ||
      !LoadShader(base_, fsh.data(), uint32_t(fsh.size()))) {
    Log("could not load the probe's own shaders\n");
    return false;
  }

  // Render target: RGBA16F, the host format of FH1's 2_10_10_10_FLOAT scene surface (Pinyon Shift's frame contract).
  InitImage(target_, DkImageType_2D, DkImageFormat_RGBA16_Float, kWidth, kHeight, 1,
            DkImageFlags_UsageRender | DkImageFlags_HwCompression);
  InitImage(tex2d_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, 512, 512, 1, 0);
  InitImage(texcube_, DkImageType_Cubemap, DkImageFormat_RGBA8_Unorm, 128, 128, 6, 0);
  InitImage(tex3d_, DkImageType_3D, DkImageFormat_RGBA8_Unorm, 16, 16, 16, 0);
  FillImage(tex2d_, DkImageType_2D, 512, 512, 1);
  FillImage(texcube_, DkImageType_Cubemap, 128, 128, 6);
  FillImage(tex3d_, DkImageType_3D, 16, 16, 16);

  // Descriptors.
  image_descriptors_ = data_.Take(3 * sizeof(DkImageDescriptor), DK_IMAGE_DESCRIPTOR_ALIGNMENT);
  sampler_descriptors_ = data_.Take(sizeof(DkSamplerDescriptor), DK_SAMPLER_DESCRIPTOR_ALIGNMENT);
  DkImage* textures[] = {&tex2d_, &texcube_, &tex3d_};
  for (int i = 0; i < 3; ++i) {
    DkImageView view;
    dkImageViewDefaults(&view, textures[i]);
    dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(data_.Cpu(image_descriptors_)) + i, &view,
                                false, false);
  }
  DkSampler sampler;
  dkSamplerDefaults(&sampler);
  sampler.minFilter = DkFilter_Linear;
  sampler.magFilter = DkFilter_Linear;
  sampler.mipFilter = DkMipFilter_Linear;
  for (auto& mode : sampler.wrapMode) mode = DkWrapMode_Repeat;
  dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(data_.Cpu(sampler_descriptors_)), &sampler);

  // Constants: floats at 0.5, shared constants zero except what keeps the shaders on their normal path.
  ubo_vs_ = data_.Take(kFloatUboBytes, DK_UNIFORM_BUF_ALIGNMENT);
  ubo_ps_ = data_.Take(kFloatUboBytes, DK_UNIFORM_BUF_ALIGNMENT);
  ubo_shared_ = data_.Take(kSharedUboBytes, DK_UNIFORM_BUF_ALIGNMENT);
  for (uint32_t offset : {ubo_vs_, ubo_ps_}) {
    auto* f = reinterpret_cast<float*>(data_.Cpu(offset));
    for (uint32_t i = 0; i < kFloatUboBytes / 4; ++i) f[i] = 0.5f;
  }
  uint8_t* shared = data_.Cpu(ubo_shared_);
  memset(shared, 0, kSharedUboBytes);
  auto put_u32 = [&](uint32_t offset, uint32_t value) { memcpy(shared + offset, &value, 4); };
  auto put_f32 = [&](uint32_t offset, float value) { memcpy(shared + offset, &value, 4); };
  put_f32(552, 0.0f);           // g_AlphaThreshold
  put_u32(556, 7);              // g_AlphaTestFunc: ALWAYS (no pixel discarded by the test)
  put_f32(1328, float(kWidth));  // g_ViewportSize
  put_f32(1332, float(kHeight));
  put_f32(1336, 1.0f);          // g_ResolutionScale
  reports_ = data_.Take(64, 16);

  DkImageView target_view;
  dkImageViewDefaults(&target_view, &target_);
  dkCmdBufBindRenderTarget(cmdbuf_, &target_view, nullptr);
  DkViewport viewport{0.0f, 0.0f, float(kWidth), float(kHeight), 0.0f, 1.0f};
  DkScissor scissor{0, 0, kWidth, kHeight};
  dkCmdBufSetViewports(cmdbuf_, 0, &viewport, 1);
  dkCmdBufSetScissors(cmdbuf_, 0, &scissor, 1);
  DkRasterizerState rasterizer;
  dkRasterizerStateDefaults(&rasterizer);
  rasterizer.cullMode = DkFace_None;
  DkColorState color;
  dkColorStateDefaults(&color);
  DkColorWriteState color_write;
  dkColorWriteStateDefaults(&color_write);
  DkDepthStencilState depth;
  dkDepthStencilStateDefaults(&depth);
  depth.depthTestEnable = false;
  depth.depthWriteEnable = false;
  dkCmdBufBindRasterizerState(cmdbuf_, &rasterizer);
  dkCmdBufBindColorState(cmdbuf_, &color);
  dkCmdBufBindColorWriteState(cmdbuf_, &color_write);
  dkCmdBufBindDepthStencilState(cmdbuf_, &depth);
  dkCmdBufBindImageDescriptorSet(cmdbuf_, data_.Gpu(image_descriptors_), 3);
  dkCmdBufBindSamplerDescriptorSet(cmdbuf_, data_.Gpu(sampler_descriptors_), 1);
  for (DkStage stage : {DkStage_Vertex, DkStage_Fragment}) {
    dkCmdBufBindUniformBuffer(cmdbuf_, stage, 0, data_.Gpu(ubo_vs_), kFloatUboBytes);
    dkCmdBufBindUniformBuffer(cmdbuf_, stage, 1, data_.Gpu(ubo_ps_), kFloatUboBytes);
    dkCmdBufBindUniformBuffer(cmdbuf_, stage, 2, data_.Gpu(ubo_shared_), kSharedUboBytes);
  }
  dkCmdBufClearColorFloat(cmdbuf_, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 1.0f);

  // Warm up (and finish the uploads above) with the baseline shader.
  const double base_ms = TimePass(base_, 0, 0, 0);
  Log("baseline full-screen pass (one write a pixel): %.3f ms\n", TimePass(base_, 0, 0, 0));
  (void)base_ms;

  std::vector<Timing> results;
  uint32_t failed = 0;
  for (const PackEntry& entry : entries) {
    if (uint64_t(entry.dksh_offset) + entry.dksh_size > pack.size()) {
      ++failed;
      continue;
    }
    DkShader pixel{};
    const uint32_t saved = code_.used;
    if (!LoadShader(pixel, pack.data() + entry.dksh_offset, entry.dksh_size)) {
      Log("ps_%016" PRIX64 ": DKSH not valid\n", entry.hash);
      ++failed;
      code_.used = saved;
      continue;
    }
    // Shader code loaded between submissions: invalidate the shader caches before it runs.
    dkCmdBufBarrier(cmdbuf_, DkBarrier_None, DkInvalidateFlags_Shader);
    const double ms = TimePass(pixel, entry.mask_2d, entry.mask_cube, entry.mask_3d);
    if (ms < 0) {
      Log("ps_%016" PRIX64 ": GPU timeout\n", entry.hash);
      ++failed;
      break;
    }
    results.push_back({entry.hash, entry.uses, ms});
    code_.used = saved;  // reuse the code space
  }

  std::sort(results.begin(), results.end(), [](const Timing& a, const Timing& b) { return a.ms > b.ms; });
  double sum = 0, weighted = 0;
  for (const Timing& r : results) {
    sum += r.ms;
    weighted += r.ms * r.uses;
  }
  Log("\n%zu shaders timed, %u failed\n", results.size(), failed);
  Log("sum of one full-screen pass of each: %.2f ms; weighted by loads in the frame: %.1f ms (an upper bound "
      "far above the frame: most draws cover a small part of the screen)\n", sum, weighted);
  Log("\nfull-screen ms   loads  shader\n");
  for (const Timing& r : results) Log("%10.3f  %6u  ps_%016" PRIX64 "\n", r.ms, r.uses, r.hash);

  dkQueueWaitIdle(queue_);
  dkCmdBufDestroy(cmdbuf_);
  images_.used = 0;
  dkMemBlockDestroy(images_.block);
  dkMemBlockDestroy(data_.block);
  dkMemBlockDestroy(cmd_.block);
  dkMemBlockDestroy(code_.block);
  dkQueueDestroy(queue_);
  dkDeviceDestroy(device_);
  return true;
}

}  // namespace

int main(int, char**) {
  romfsInit();
  mkdir("sdmc:/switch/fh1-nx", 0777);
  mkdir("sdmc:/switch/fh1-nx/probe", 0777);
  g_log = fopen(kResultPath, "w");
  Log("FH1-nx GPU probe 0.1.0\n");

  apmInitialize();
  clkrstInitialize();
  ApmPerformanceMode mode = ApmPerformanceMode_Invalid;
  apmGetPerformanceMode(&mode);
  uint32_t original = 0;
  const bool have_original = R_SUCCEEDED(apmGetPerformanceConfiguration(mode, &original));
  Log("performance mode %d (0 handheld, 1 docked), configuration 0x%08X\n", int(mode), original);
  if (mode == ApmPerformanceMode_Normal) {
    const ::Result rc = apmSetPerformanceConfiguration(mode, kPerformanceConfig);
    Log("asked for 0x%08X: %s\n", kPerformanceConfig, R_SUCCEEDED(rc) ? "accepted" : "refused");
    svcSleepThread(1'500'000'000LL);  // the change is not immediate (nfsmw-nx platform-notes.md, Clocks)
  } else {
    Log("docked: the probe is meant for handheld; clocks left as they are\n");
  }
  Log("clocks: CPU %.1f MHz, GPU %.1f MHz, memory %.1f MHz\n", ReadClock(PcvModuleId_CpuBus) / 1e6,
      ReadClock(PcvModuleId_GPU) / 1e6, ReadClock(PcvModuleId_EMC) / 1e6);

  Probe probe;
  const bool ok = probe.Run();

  if (have_original && mode == ApmPerformanceMode_Normal) apmSetPerformanceConfiguration(mode, original);
  clkrstExit();
  apmExit();
  Log("%s\n", ok ? "done" : "failed");
  if (g_log) fclose(g_log);
  romfsExit();
  return 0;
}
