// GPU microbenchmark: FH1's full-screen shaders at their real sizes, each DKSH timed alone (full barriers) with
// different register counts (fewer warps in flight), the output hashed so a faster variant can be shown to be
// pixel-identical. Output: sdmc:/switch/fh1gpubench.txt. Shaders: romfs/*.dksh, made by build.sh.
#include <deko3d.h>
#include <switch.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
constexpr uint32_t W = 1280, H = 720;
DkDevice dev; DkQueue q; DkCmdBuf cmd;
DkMemBlock mCmd, mData, mCode, mImg;
uint32_t codeOff = 0, imgOff = 0;
constexpr uint32_t kCode = 4u << 20, kImg = 160u << 20, kData = 32u << 20;
// mData: 0 image descriptors, 0x4000 sampler descriptors, 0x8000 UBOs, 0x10000 timestamps, 1 MiB readback
constexpr uint32_t kSamp = 0x4000, kUbo = 0x8000, kTs = 0x10000, kRead = 1u << 20;

DkMemBlock block(uint32_t size, uint32_t flags) {
  DkMemBlockMaker m; dkMemBlockMakerDefaults(&m, dev, (size + 0xFFF) & ~0xFFFu); m.flags = flags;
  return dkMemBlockCreate(&m);
}
struct Img { DkImage i; uint32_t w, h; };
Img image(DkImageFormat f, uint32_t w, uint32_t h, uint32_t flags) {
  DkImageLayoutMaker m; dkImageLayoutMakerDefaults(&m, dev);
  m.flags = flags; m.format = f; m.dimensions[0] = w; m.dimensions[1] = h;
  DkImageLayout l; dkImageLayoutInitialize(&l, &m);
  const uint32_t a = dkImageLayoutGetAlignment(&l);
  imgOff = (imgOff + a - 1) & ~(a - 1);
  Img r; r.w = w; r.h = h; dkImageInitialize(&r.i, &l, mImg, imgOff);
  imgOff += dkImageLayoutGetSize(&l);
  if (imgOff > kImg) { printf("BENCH out of image memory\n"); fflush(stdout); }
  return r;
}
// gprs: 0 = as compiled, else the program header's register count (offset 8 of the program, dksh.h).
bool shader(DkShader& s, const char* name, uint32_t gprs = 0, uint32_t* was = nullptr) {
  char path[96]; snprintf(path, sizeof path, "romfs:/%s.dksh", name);
  FILE* f = fopen(path, "rb"); if (!f) { printf("BENCH no %s\n", path); return false; }
  fseek(f, 0, SEEK_END); std::vector<uint8_t> d(ftell(f)); rewind(f);
  const bool ok = fread(d.data(), 1, d.size(), f) == d.size(); fclose(f); if (!ok) return false;
  uint32_t* h = reinterpret_cast<uint32_t*>(d.data());  // magic, header_sz, control_sz, code_sz, programs_off, n
  uint32_t* p = reinterpret_cast<uint32_t*>(d.data() + h[4]);
  if (was) *was = p[2];
  if (gprs) p[2] = std::max(gprs, p[2]);
  const uint32_t control = h[2], code = h[3];
  codeOff = (codeOff + 0xFF) & ~0xFFu;
  memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(mCode)) + codeOff, d.data() + control, code);
  DkShaderMaker m; dkShaderMakerDefaults(&m, mCode, codeOff); m.control = d.data(); dkShaderInitialize(&s, &m);
  codeOff += code;
  return dkShaderIsValid(&s);
}
uint8_t* cpu() { return static_cast<uint8_t*>(dkMemBlockGetCpuAddr(mData)); }
DkGpuAddr gpu(uint32_t o) { return dkMemBlockGetGpuAddr(mData) + o; }

// One full-screen pass as the renderer draws it. z: 0 no depth, 1 writes it (ALWAYS), 2 tests LESS against `ref`, 3 blends,
// 4 blends with the depth test on and the stencil written, 5 blends with One/Zero.
struct Pass {
  const char* name; const char* fs; Img* t0; Img* t1; Img* zb; int z; float ref; int tex[6]; uint32_t bpp; uint32_t verts; bool clear;
};
void target(const Pass& p) {
  DkImageView v[3]; const DkImageView* vs[2]; int n = 0;
  if (p.t0) { dkImageViewDefaults(&v[0], &p.t0->i); vs[n++] = &v[0]; }
  if (p.t1) { dkImageViewDefaults(&v[1], &p.t1->i); vs[n++] = &v[1]; }
  if (p.zb) dkImageViewDefaults(&v[2], &p.zb->i);
  dkCmdBufBindRenderTargets(cmd, vs, n, p.zb ? &v[2] : nullptr);
  const Img& t = *(p.t0 ? p.t0 : p.zb);
  const DkViewport vp = {0, 0, float(t.w), float(t.h), p.z == 2 ? p.ref : 0.0f, p.z == 2 ? p.ref : 1.0f};
  const DkScissor sc = {0, 0, t.w, t.h};
  dkCmdBufSetViewports(cmd, 0, &vp, 1); dkCmdBufSetScissors(cmd, 0, &sc, 1);
}
void begin() { dkCmdBufClear(cmd); dkCmdBufAddMemory(cmd, mCmd, 0, 1u << 20); }
void submit() { dkQueueSubmitCommands(q, dkCmdBufFinishList(cmd)); dkQueueWaitIdle(q); }
void state(const Pass& p) {
  DkRasterizerState rs; dkRasterizerStateDefaults(&rs); rs.cullMode = DkFace_None;
  DkColorState cs; dkColorStateDefaults(&cs); DkColorWriteState cw; dkColorWriteStateDefaults(&cw);
  DkDepthStencilState ds; dkDepthStencilStateDefaults(&ds); ds.depthTestEnable = p.z && p.z != 3 && p.z != 5; ds.depthWriteEnable = p.z == 1;
  ds.depthCompareOp = p.z == 1 ? DkCompareOp_Always : DkCompareOp_Less;
  if (p.z == 4) {
    ds.depthCompareOp = DkCompareOp_Lequal; ds.stencilTestEnable = true;
    ds.stencilFrontPassOp = ds.stencilBackPassOp = DkStencilOp_Replace;
    dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, 0xFF, 0x40, 0xFF);
  }
  if (p.z >= 3) {
    cs.blendEnableMask = 1; DkBlendState bs; dkBlendStateDefaults(&bs);
    if (p.z == 5) dkBlendStateSetFactors(&bs, DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_Zero);
    dkCmdBufBindBlendStates(cmd, 0, &bs, 1);
  }
  dkCmdBufBindRasterizerState(cmd, &rs); dkCmdBufBindColorState(cmd, &cs); dkCmdBufBindColorWriteState(cmd, &cw);
  dkCmdBufBindDepthStencilState(cmd, &ds);
  dkCmdBufBindVtxAttribState(cmd, nullptr, 0); dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
  dkCmdBufBindImageDescriptorSet(cmd, gpu(0), 32); dkCmdBufBindSamplerDescriptorSet(cmd, gpu(kSamp), 2);
  for (int i = 0; i < 6; ++i) dkCmdBufBindTexture(cmd, DkStage_Fragment, i, dkMakeTextureHandle(p.tex[i], 0));
  for (int i = 0; i < 4; ++i) dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, i, gpu(kUbo + i * 0x1000), 0x1000);
}
uint64_t hash(Img& t, uint32_t bpp) {
  begin();
  DkImageView v; dkImageViewDefaults(&v, &t.i); const DkImageRect r = {0, 0, 0, t.w, t.h, 1};
  const DkCopyBuf b = {gpu(kRead), t.w * bpp, t.h};
  dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
  dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0); submit();
  uint64_t x = 1469598103934665603ull; const uint8_t* p = cpu() + kRead;
  for (uint32_t i = 0; i < t.w * t.h * bpp; ++i) x = (x ^ p[i]) * 1099511628211ull;
  return x;
}
// Milliseconds of one draw: the median of n, each between full barriers.
double timeDraw(DkShader& vs, DkShader& fs, const Pass& p, int n = 15) {
  begin(); state(p); target(p);
  const DkShader* sh[2] = {&vs, &fs}; dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh, 2);
  for (int i = 0; i < n; ++i) {
    if (p.clear) dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0, 0, 0, 0);
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache | DkInvalidateFlags_Zcull);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, gpu(kTs + i * 32));
    if (p.verts) {
      dkCmdBufDraw(cmd, DkPrimitive_Triangles, p.verts, 1, 0, p.verts == 48 ? 0 : 1);
    } else {  // the same fill as a clear
      if (p.t0) dkCmdBufClearColorFloat(cmd, 0, DkColorMask_RGBA, 0, 0, 0, 0);
      if (p.zb) dkCmdBufClearDepthStencil(cmd, true, 0.5f, 0, 0);
    }
    dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, gpu(kTs + i * 32 + 16));
  }
  submit();
  std::vector<double> ms;
  for (int i = 0; i < n; ++i) {
    const uint64_t* q = reinterpret_cast<uint64_t*>(cpu() + kTs + i * 32);
    ms.push_back(dkTimestampToNs(q[3] - q[1]) / 1e6);
  }
  std::sort(ms.begin(), ms.end()); return ms[n / 2];
}
void load(Img& t, const char* path, uint32_t bpp) {
  FILE* f = fopen(path, "rb"); if (!f) { printf("BENCH no %s\n", path); return; }
  if (fread(cpu() + kRead, 1, t.w * t.h * bpp, f) != t.w * t.h * bpp) printf("BENCH short %s\n", path);
  fclose(f); begin();
  DkImageView v; dkImageViewDefaults(&v, &t.i); const DkImageRect r = {0, 0, 0, t.w, t.h, 1};
  const DkCopyBuf b = {gpu(kRead), t.w * bpp, t.h}; dkCmdBufCopyBufferToImage(cmd, &b, &v, &r, 0); submit();
}
uint32_t gpuClock() {
  ClkrstSession s; u32 hz = 0;
  if (R_FAILED(clkrstInitialize())) return 0;
  if (R_SUCCEEDED(clkrstOpenSession(&s, PcvModuleId_GPU, 3))) { clkrstGetClockRate(&s, &hz); clkrstCloseSession(&s); }
  clkrstExit(); return hz;
}
}  // namespace

int main() {
  romfsInit(); freopen("sdmc:/switch/fh1gpubench.txt", "w", stdout); setvbuf(stdout, nullptr, _IONBF, 0);
  { DkDeviceMaker m; dkDeviceMakerDefaults(&m); dev = dkDeviceCreate(&m); }
  mCmd = block(1u << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  mData = block(kData, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  mCode = block(kCode, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
  mImg = block(kImg, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
  { DkQueueMaker m; dkQueueMakerDefaults(&m, dev); m.flags = DkQueueFlags_Graphics; q = dkQueueCreate(&m); }
  { DkCmdBufMaker m; dkCmdBufMakerDefaults(&m, dev); cmd = dkCmdBufCreate(&m); }
  memset(cpu(), 0, 1u << 20);
  { DkSampler s; dkSamplerDefaults(&s); s.minFilter = s.magFilter = DkFilter_Linear;
    s.wrapMode[0] = s.wrapMode[1] = DkWrapMode_ClampToEdge;
    dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(cpu() + kSamp), &s); }
  // UBO 3: texture sizes; 1: plausible pixel constants; 0: SMAA's metrics or the copies' offset and scale.
  uint32_t* ts = reinterpret_cast<uint32_t*>(cpu() + kUbo + 3 * 0x1000);
  for (int i = 0; i < 64; ++i) { ts[i * 4] = W; ts[i * 4 + 1] = H; }
  float* px = reinterpret_cast<float*>(cpu() + kUbo + 0x1000);
  for (int i = 0; i < 1024; ++i) px[i] = 0.05f + 0.9f * float((i * 37) % 101) / 101.0f;
  float* u0 = reinterpret_cast<float*>(cpu() + kUbo);

  const uint32_t F = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | DkImageFlags_HwCompression, P = DkImageFlags_Usage2DEngine;
  // Sources (descriptor number = place here), then targets.
  Img picture = image(DkImageFormat_RGBA8_Unorm, W, H, F), hdr = image(DkImageFormat_RGBA16_Float, W, H, F);
  Img depth = image(DkImageFormat_Z24S8, W, H, F), shadow = image(DkImageFormat_Z24S8, 1024, 1024, F);
  Img edges = image(DkImageFormat_RG8_Unorm, W, H, F), weights = image(DkImageFormat_RGBA8_Unorm, W, H, F);
  Img area = image(DkImageFormat_RG8_Unorm, 160, 560, P), search = image(DkImageFormat_R8_Unorm, 64, 16, P), ramp = image(DkImageFormat_RGBA8_Unorm, 256, 1, P);
  Img out = image(DkImageFormat_RGBA8_Unorm, W, H, DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine), outHdr = image(DkImageFormat_RGBA16_Float, W, H, F);
  Img copy = image(DkImageFormat_RGBA8_Unorm, W, H, F), mask = image(DkImageFormat_Z16, W, H, F), depth2 = image(DkImageFormat_Z24S8, W, H, F);
  Img small = image(DkImageFormat_RGBA16_Float, 320, 192, F), half = image(DkImageFormat_RGBA8_Unorm, 640, 360, F);
  enum { PIC, HDR, DEPTH, SHADOW, EDGES, WEIGHTS, AREA, SEARCH, RAMP };
  { Img* s[] = {&picture, &hdr, &depth, &shadow, &edges, &weights, &area, &search, &ramp};
    for (int i = 0; i < 9; ++i) { DkImageView v; dkImageViewDefaults(&v, &s[i]->i);
      dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(cpu()) + i, &v, false, false); } }
  Img raw = image(DkImageFormat_RGBA8_Unorm, W, H, P);
  { DkImageView v; dkImageViewDefaults(&v, &raw.i); dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(cpu()) + 9, &v, false, false); }
  Img ramp2 = image(DkImageFormat_RG8_Unorm, 256, 256, P), zfloat = image(DkImageFormat_R32_Float, W, H, F);
  { DkImageView v; dkImageViewDefaults(&v, &ramp2.i); dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(cpu()) + 10, &v, false, false); }
  Img zall = image(DkImageFormat_Z24S8, W, H, F);
  { DkImageView v; dkImageViewDefaults(&v, &depth2.i); dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(cpu()) + 11, &v, false, false);
    dkImageViewDefaults(&v, &zall.i); dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(cpu()) + 12, &v, false, false); }
  load(ramp2, "romfs:/ramp2.rg", 2); load(raw, "romfs:/picture.rgba", 4); load(area, "romfs:/area.rg", 2); load(search, "romfs:/search.r", 1); load(ramp, "romfs:/ramp.rgba", 4);

  DkShader vs, s;
  if (!shader(vs, "full_vsh")) return 1;
  printf("BENCH gpu %.1f MHz\n", gpuClock() / 1e6);
  auto copyUbo = [&] { for (int i = 0; i < 4; ++i) { reinterpret_cast<int*>(u0)[i] = 0; u0[4 + i] = 1.0f; } };
  auto smaaUbo = [&] { u0[0] = u0[4] = 1.0f / W; u0[1] = u0[5] = 1.0f / H; u0[2] = W; u0[3] = H; u0[6] = u0[7] = 0; };
  copyUbo();
  const Pass prep[] = {{"", "copia_color", &picture, nullptr, nullptr, 0, 0, {9}, 4, 6, false}, {"", "copia_color", &hdr, nullptr, nullptr, 0, 0, {9}, 8, 6, false},
                       {"", "copia_z", nullptr, nullptr, &depth, 1, 0, {9}, 0, 6, false}, {"", "copia_z", nullptr, nullptr, &shadow, 1, 0, {9}, 0, 6, false},
                       {"", "rampa_z", nullptr, nullptr, &zall, 1, 0, {9}, 0, 6, false}};
  for (const Pass& p : prep) { if (!shader(s, p.fs)) return 1; timeDraw(vs, s, p, 1); }
  // Each group's fastest identical variant is not kept: a pass that feeds the next runs last with its own count.
  const Pass passes[] = {
      {"copy depth->Z24", "copia_z", nullptr, nullptr, &depth2, 1, 0, {DEPTH}, 0, 6, false},
      {"copy depth->R32F", "copia_color", &zfloat, nullptr, nullptr, 0, 0, {DEPTH}, 4, 6, false},
      // fh1_dk_copias_z_r32f: one depth in 18 of the 2^24. The last two hashes must be equal: what a reader gets from
      // the depth itself, and from its copy into Z24S8.
      {"ramp depth->Z24", "copia_z", nullptr, nullptr, &depth2, 1, 0, {12}, 0, 6, false},
      {"ramp depth read", "copia_color", &zfloat, nullptr, nullptr, 0, 0, {12}, 4, 6, false},
      {"ramp Z24 copy read", "copia_color", &zfloat, nullptr, nullptr, 0, 0, {11}, 4, 6, false},
      // fh1_dk_borrados_dibujados: a full-screen fill drawn, and the clear that replaces it.
      {"fill Z draw", "plano", nullptr, nullptr, &depth2, 1, 0, {9}, 0, 6, false},
      {"fill Z clear", "plano", nullptr, nullptr, &depth2, 1, 0, {9}, 0, 0, false},
      {"fill HDR+Z draw", "plano", &outHdr, nullptr, &depth2, 1, 0, {9}, 8, 6, false},
      {"fill HDR+Z clear", "plano", &outHdr, nullptr, &depth2, 1, 0, {9}, 8, 0, false},
      {"n1194 opaque", "n1194_w7", &outHdr, nullptr, nullptr, 0, 0, {0}, 8, 6, false},
      {"n1194 blend", "n1194_w7", &outHdr, nullptr, nullptr, 3, 0, {0}, 8, 6, false},
      {"n1194 bl+Z+S late", "n1194_w7", &outHdr, nullptr, &depth2, 4, 0, {0}, 8, 6, false},
      {"n1194 bl+Z+S early", "n1194_ez", &outHdr, nullptr, &depth2, 4, 0, {0}, 8, 6, false},
      // The cars blend with an alpha of 1: does One/Zero, the same picture, save the read of the target? Equal hashes.
      {"HDR alpha 1 opaque", "copia_color", &outHdr, nullptr, nullptr, 0, 0, {PIC}, 8, 6, false},
      {"HDR alpha 1 blend", "copia_color", &outHdr, nullptr, nullptr, 3, 0, {PIC}, 8, 6, false},
      {"HDR alpha 1 1/0", "copia_color", &outHdr, nullptr, nullptr, 5, 0, {PIC}, 8, 6, false},
      {"SMAA edges ramp3", "smaa_a0", &edges, &out, &mask, 1, 0, {PIC, PIC, PIC, RAMP}, 2, 6, false},
      {"SMAA edges ramp2", "smaa_r2", &edges, &out, &mask, 1, 0, {PIC, PIC, PIC, RAMP, 10}, 2, 6, false},
      {"SMAA edges ramp0", "smaa_r0", &edges, &out, &mask, 1, 0, {PIC, PIC, PIC, RAMP}, 2, 6, false}};
  for (const Pass& p : passes) {
    if (!strncmp(p.name, "SMAA", 4)) smaaUbo(); else copyUbo();
    for (uint32_t g : {0u}) {
      codeOff = codeOff < 0x40000u ? 0x40000u : codeOff > kCode - 0x10000u ? 0x40000u : codeOff;
      DkShader fs; uint32_t was = 0;
      if (!shader(fs, p.fs, g, &was)) break;
      if (g && g <= was) continue;
      begin(); dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Shader); submit();
      const double ms = timeDraw(vs, fs, p);
      printf("BENCH %-18s gprs %3u  %.3f ms  hash %016llx\n", p.name, g ? g : was, ms, (unsigned long long)(p.t0 ? hash(*p.t0, p.bpp) ^ (p.t1 ? hash(*p.t1, 4) : 0) : 0));
    }
  }
  printf("BENCH gpu %.1f MHz\nBENCH done\n", gpuClock() / 1e6); fflush(stdout);
  svcSleepThread(500000000);
  dkQueueDestroy(q); dkCmdBufDestroy(cmd);
  for (DkMemBlock m : {mCmd, mData, mCode, mImg}) dkMemBlockDestroy(m);
  dkDeviceDestroy(dev); romfsExit(); fclose(stdout);
  return 0;
}
