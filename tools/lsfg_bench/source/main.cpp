// lsfgbench: see build.sh. Each part runs 8 seconds as the game does (one real frame every two refreshes).
#include "antes.h"
#include "bench.h"

#include <cstring>
#include <malloc.h>

std::string FLAGS_fh1_lsfg_folder = "sdmc:/config/lsfg";
int32_t FLAGS_fh1_lsfg_flow = 4, FLAGS_fh1_lsfg_max_height = 720;
static bool g_calidad = false;
bool fh1::ajustes::LsfgCalidad() { return g_calidad; }

using namespace fh1::deko;
namespace {
constexpr uint32_t W = 1280, H = 720, N = 6, kFrame = W * H * 4;
Dispositivo disp;
DkMemBlock datos;  // timestamps, the pictures' descriptors
uint32_t g_pedido = 0;

std::vector<uint8_t> Leer(const char* nombre) {
  const std::string ruta = std::string("romfs:/") + nombre;
  FILE* f = fopen(ruta.c_str(), "rb");
  if (!f) return {};
  fseek(f, 0, SEEK_END);
  std::vector<uint8_t> d(ftell(f));
  rewind(f);
  if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
  fclose(f);
  return d;
}
double Clock(PcvModuleId id) {
  ClkrstSession s;
  u32 hz = 0;
  if (R_SUCCEEDED(clkrstOpenSession(&s, id, 3))) {
    clkrstGetClockRate(&s, &hz);
    clkrstCloseSession(&s);
  }
  return hz / 1e6;
}
DkImage Imagen(DkMemBlock& b, uint32_t flags) {
  DkImageLayoutMaker m;
  dkImageLayoutMakerDefaults(&m, disp.d);
  m.flags = flags;
  m.format = DkImageFormat_RGBA8_Unorm;
  m.dimensions[0] = W;
  m.dimensions[1] = H;
  DkImageLayout l;
  dkImageLayoutInitialize(&l, &m);
  b = disp.CrearBloque((dkImageLayoutGetSize(&l) + 0xFFF) & ~0xFFFull, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "");
  DkImage i;
  dkImageInitialize(&i, &l, b, 0);
  return i;
}
}  // namespace

void BenchMarca(DkCmdBuf cmd, uint32_t k, uint32_t i) {
  dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
  dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(datos) + (k * 6 + i) * 16);
}
Compilador::Resultado Compilador::Compilar(bool, std::string) {
  static const char* const nombres[] = {"kVs.dksh", "kFsReal.dksh", "kFsGenerado.dksh"};
  Resultado r;
  r.dksh = Leer(nombres[g_pedido++ % 3]);
  r.ok = !r.dksh.empty();
  return r;
}

int main() {
  romfsInit();
  freopen("sdmc:/switch/lsfgbench.txt", "w", stdout);
  setvbuf(stdout, nullptr, _IONBF, 0);
  clkrstInitialize();
  apmInitialize();
  apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, 0x92220008);  // as the game: 460.8 MHz, memory at 1331
  DkDeviceMaker dm;
  dkDeviceMakerDefaults(&dm);
  dm.cbDebug = [](void*, const char* donde, DkResult r, const char* que) {
    printf("BENCH deko3d %d in %s: %s\n", int(r), donde, que ? que : "");
    if (r != DkResult_Success) exit(1);
  };
  disp.d = dkDeviceCreate(&dm);
  DkQueueMaker qm;
  dkQueueMakerDefaults(&qm, disp.d);
  qm.flags = DkQueueFlags_Graphics;
  DkQueue cola = dkQueueCreate(&qm);
  datos = disp.CrearBloque(0x4000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, "");
  std::memset(dkMemBlockGetCpuAddr(datos), 0, 0x4000);
  DkMemBlock cmdmem = disp.CrearBloque(0x40000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, "");
  DkCmdBufMaker cm;
  dkCmdBufMakerDefaults(&cm, disp.d);
  DkCmdBuf cmd = dkCmdBufCreate(&cm);

  // The game's side: a full-screen draw of the next picture into the image it is given, with the renderer's own shaders.
  const auto vsd = Leer("kVs.dksh"), fsd = Leer("kFsReal.dksh");
  DkMemBlock codigo = disp.CrearBloque(0x10000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, "");
  DkShader sh[2];
  for (int i = 0; i < 2; ++i) {
    const auto& d = i ? fsd : vsd;
    const uint32_t* c = reinterpret_cast<const uint32_t*>(d.data());
    std::memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(codigo)) + i * 0x1000, d.data() + c[2], c[3]);
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, codigo, i * 0x1000);
    m.control = d.data();
    dkShaderInitialize(&sh[i], &m);
  }
  uint8_t* const base = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(datos));
  const DkGpuAddr gbase = dkMemBlockGetGpuAddr(datos);
  DkMemBlock crudo = disp.CrearBloque((N * kFrame + 0xFFF) & ~0xFFFu, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, "");
  {
    const auto d = Leer("frames.rgba");
    std::memcpy(dkMemBlockGetCpuAddr(crudo), d.data(), std::min<size_t>(d.size(), N * kFrame));
  }
  DkImage cuadro[N];
  DkMemBlock mem[N], memsc[3];
  dkCmdBufAddMemory(cmd, cmdmem, 0, 0x10000);
  for (uint32_t i = 0; i < N; ++i) {
    cuadro[i] = Imagen(mem[i], DkImageFlags_Usage2DEngine);
    DkImageView v;
    dkImageViewDefaults(&v, &cuadro[i]);
    dkImageDescriptorInitialize(reinterpret_cast<DkImageDescriptor*>(base + 0x1000) + i, &v, false, false);
    const DkCopyBuf o{dkMemBlockGetGpuAddr(crudo) + i * kFrame, 0, 0};
    const DkImageRect r{0, 0, 0, W, H, 1};
    dkCmdBufCopyBufferToImage(cmd, &o, &v, &r, 0);
  }
  dkQueueSubmitCommands(cola, dkCmdBufFinishList(cmd));
  dkQueueWaitIdle(cola);
  DkSampler sm;
  dkSamplerDefaults(&sm);
  dkSamplerDescriptorInitialize(reinterpret_cast<DkSamplerDescriptor*>(base + 0x2000), &sm);
  const float k[4] = {1.0f / W, 1.0f / H, 0, 0};
  std::memcpy(base + 0x3000, k, sizeof k);

  Presentacion cadena;
  const DkImage* ims[3];
  for (int i = 0; i < 3; ++i) {
    cadena.im[i] = Imagen(memsc[i], DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine);
    ims[i] = &cadena.im[i];
  }
  DkSwapchainMaker scm;
  dkSwapchainMakerDefaults(&scm, disp.d, nwindowGetDefault(), ims, 3);
  cadena.sc = dkSwapchainCreate(&scm);

  Compilador comp;
  uint32_t trabajo = 0;
  const auto vuelta = [&](bool nuevo, const char* nombre) {
    double ms[3]{}, cpu = 0;
    uint32_t n = 0;
    const uint64_t* const marca = reinterpret_cast<const uint64_t*>(base);
    uint64_t sig = armGetSystemTick();
    for (uint32_t f = 0; f < 240; ++f) {
      const uint32_t cual = (f % (2 * N - 2)) < N ? f % (2 * N - 2) : 2 * N - 2 - f % (2 * N - 2);  // forth and back
      DkImage* const d = nuevo ? lsfg::BeginFrame(disp, comp, cadena) : lsfg_antes::BeginFrame(disp, cadena);
      if (!d) {
        printf("BENCH %s: no frame generation\n", nombre);
        return;
      }
      dkCmdBufClear(cmd);
      dkCmdBufAddMemory(cmd, cmdmem, (trabajo++ % 4) * 0x10000, 0x10000);
      nuevo ? lsfg::BeginDraw(cmd) : lsfg_antes::BeginDraw(cmd);
      DkImageView v;
      dkImageViewDefaults(&v, d);
      dkCmdBufBindRenderTarget(cmd, &v, nullptr);
      const DkViewport vp{0, 0, W, H, 0, 1};
      const DkScissor sc{0, 0, W, H};
      dkCmdBufSetViewports(cmd, 0, &vp, 1);
      dkCmdBufSetScissors(cmd, 0, &sc, 1);
      DkRasterizerState rs;
      dkRasterizerStateDefaults(&rs);
      rs.cullMode = DkFace_None;
      DkColorState cs;
      dkColorStateDefaults(&cs);
      DkColorWriteState cw;
      dkColorWriteStateDefaults(&cw);
      DkDepthStencilState ds;
      dkDepthStencilStateDefaults(&ds);
      ds.depthTestEnable = ds.depthWriteEnable = false;
      dkCmdBufBindRasterizerState(cmd, &rs);
      dkCmdBufBindColorState(cmd, &cs);
      dkCmdBufBindColorWriteState(cmd, &cw);
      dkCmdBufBindDepthStencilState(cmd, &ds);
      const DkShader* par[] = {&sh[0], &sh[1]};
      dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, par, 2);
      dkCmdBufBindImageDescriptorSet(cmd, gbase + 0x1000, N);
      dkCmdBufBindSamplerDescriptorSet(cmd, gbase + 0x2000, 1);
      dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0, gbase + 0x3000, DK_UNIFORM_BUF_ALIGNMENT);
      const DkResHandle h = dkMakeTextureHandle(cual, 0);
      dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, &h, 1);
      dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
      nuevo ? lsfg::EndDraw(cmd) : lsfg_antes::EndDraw(cmd);
      dkQueueSubmitCommands(cola, dkCmdBufFinishList(cmd));
      dkQueueFlush(cola);
      const uint64_t t0 = armGetSystemTick();
      nuevo ? lsfg::SubmitFrame(disp, cadena) : lsfg_antes::SubmitFrame(disp, cadena);
      if (f > 30) cpu += double(armTicksToNs(armGetSystemTick() - t0)) / 1e6;
      sig += armNsToTicks(33'333'333);
      if (const uint64_t ya = armGetSystemTick(); sig > ya) svcSleepThread(int64_t(armTicksToNs(sig - ya)));
      if (!nuevo && f > 30) {  // the newer file reports its own
        const uint64_t* const m = marca + (f % 2) * 12;
        bool vale = true;
        double uno[3];
        for (int i = 0; i < 3; ++i) {
          uno[i] = double(dkTimestampToNs(m[i * 4 + 3] - m[i * 4 + 1])) / 1e6;
          vale = vale && m[i * 4 + 3] > m[i * 4 + 1] && uno[i] < 100;
        }
        for (int i = 0; vale && i < 3; ++i) ms[i] += uno[i];
        n += vale;
      }
    }
    if (n) printf("BENCH %s: %.2f chain + %.2f generated copy + %.2f real copy = %.2f ms of GPU a real frame\n", nombre, ms[0] / n,
                  ms[1] / n, ms[2] / n, (ms[0] + ms[1] + ms[2]) / n);
    printf("BENCH %s: CPU of the submit %.3f ms, gpu %.1f MHz, memory %.1f MHz\n", nombre, cpu / 209, Clock(PcvModuleId_GPU),
           Clock(PcvModuleId_EMC));
  };
  for (int t = 0; t < 4; ++t) {
    g_calidad = t == 2;
    FLAGS_fh1_lsfg_flow = t == 1 ? 2 : 4;
    FLAGS_fh1_lsfg_max_height = t == 3 ? 540 : 720;  // the path of a generator smaller than the screen (docked)
    static const char* const nombres[] = {"performance quarter", "performance half", "quality quarter", "540p"};
    printf("BENCH ---- %s\n", nombres[t]);
    vuelta(false, "before");
    lsfg_antes::Shutdown();
    dkQueueWaitIdle(cola);
    vuelta(true, "now");
    lsfg::Shutdown();
    dkQueueWaitIdle(cola);
  }
  printf("BENCH done\n");
  dkSwapchainDestroy(cadena.sc);
  exit(0);
}
