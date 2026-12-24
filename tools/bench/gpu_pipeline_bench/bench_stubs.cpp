// Minimal Linux runtime stubs for linking the REAL FH1-nx decoder, recorder, and renderer TUs.
#include "bench_stubs.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/system/kernel_state.h>
#include <rex/system/thread_state.h>
#include <rex/system/xthread.h>
#include <rex/system/d3d_census.h>
#include <rex/system/d3d_draw.h>
#include <rex/system/d3d_program.h>
#include <rex/system/gpu_write_signal.h>
#include <rex/chrono/clock.h>
#include <rex/ui/graphics_provider.h>

#include "fh1_ajustes_graficos.h"
#include "fh1_dk_base.h"
#include "fh1_dk_lsfg.h"
#include "fh1_dk_presentador.h"
#include "fh1_fps_overlay.h"
#include "fh1_informe_diferido.h"
#include "fh1_nativo_peticion.h"
#include "fh1_perfil.h"

// Fake libnx heap end symbol read by fh1_dk_nucleo.cpp::SitioEnElHeap()
extern "C" {
char* fake_heap_end = reinterpret_cast<char*>(~uintptr_t(0));
}

namespace {
std::filesystem::path g_shader_dir;
std::mutex g_log_mu;
bool g_capture_logs = false;
bool g_verbose_logs = false;
std::vector<std::string> g_captured_logs;
}  // namespace

namespace fh1::bench {

void SetShaderDir(const std::filesystem::path& dir) { g_shader_dir = dir; }

void SetLogCapture(bool enable) {
  std::lock_guard<std::mutex> lock(g_log_mu);
  g_capture_logs = enable;
}

void SetLogVerbose(bool verbose) {
  std::lock_guard<std::mutex> lock(g_log_mu);
  g_verbose_logs = verbose;
  fh1::deko::FijarRegistro(
      [](const char* line) {
        std::lock_guard<std::mutex> lk(g_log_mu);
        if (g_capture_logs && line) g_captured_logs.emplace_back(line);
        if (g_verbose_logs && line) std::fprintf(stderr, "%s\n", line);
      },
      []() {});
}

std::vector<std::string> TakeCapturedLogs() {
  std::lock_guard<std::mutex> lock(g_log_mu);
  std::vector<std::string> out;
  out.swap(g_captured_logs);
  return out;
}

}  // namespace fh1::bench

// ---- RexSwitch* hooks called by fh1_dk_graphics.cpp / fh1_dk_destinos.cpp / fh1_dk_nucleo.cpp
extern "C" {
bool RexSwitchPinCurrentThreadToCore(int) { return true; }
void RexSwitchSystemCoreDescribe(char* out, size_t out_len) {
  if (out && out_len) std::snprintf(out, out_len, "linux-bench host cores");
}
bool RexSwitchCoreIdleSample(int, unsigned long long*, unsigned long long*) { return false; }
void RexSwitchSampleCoreIdle(void) {}
uint32_t RexSwitchCaptureButtonPresses() { return 0; }
bool RexSwitchWantCaptureButton(bool) { return false; }
bool RexSwitchSetCurrentThreadPriorityOk(int) { return true; }
unsigned RexSwitchAppCoreMask(void) { return 0x7u; }
bool RexSwitchSetCurrentThreadMask(int, unsigned long long) { return true; }
void RexSwitchPerfCount(unsigned) {}
void RexSwitchPerfPresentQuiesce(NWindow*) {}
}  // extern "C"

// ---- FH1 app-side stubs
void Fh1NotificarDibujosFotograma(uint32_t) {}

namespace fh1::nativo {
void InformeDiferido(std::string linea) {
  std::lock_guard<std::mutex> lock(g_log_mu);
  if (g_capture_logs) g_captured_logs.push_back(linea);
  if (g_verbose_logs) std::fprintf(stderr, "[defer] %s\n", linea.c_str());
}
}  // namespace fh1::nativo

namespace fh1::guardia30 {
void Latir(double) {}
}  // namespace fh1::guardia30

namespace fh1::fps_overlay {
void AlSwap(bool, float, float, float, float, float, float, float, float, float, float, float) {}
}  // namespace fh1::fps_overlay

namespace fh1::perfil {
void AlSwap(double, double, double, int, uint64_t, uint64_t, bool) {}
void Detalle(double, double, double, double, double, double, double, double, double, double, uint64_t, uint64_t,
             uint64_t) {}
}  // namespace fh1::perfil

namespace fh1::ajustes {
void VigilarAjustesEnVivo() {}
Posproceso LeerPosproceso() { return {}; }
uint64_t VersionPosproceso() { return 0; }
bool AntialiasingFxaa() { return false; }
bool AntialiasingSmaa() { return false; }
int ResplandorCielo() { return 0; }
int TratamientoVisual() { return 0; }
ModoEscalado Escalado() { return ModoEscalado::kBilinear; }
float FsrNitidez() { return 0.0f; }
float FsrPlano() { return 0.0f; }
}  // namespace fh1::ajustes

namespace fh1::deko::lsfg {
bool Active() { return false; }
int HoldFps() { return 0; }
double EstimatedGpuOverheadMs() { return 0.0; }
}  // namespace fh1::deko::lsfg

// ---- ProveedorDeko3d (compiled with -fno-access-control so we can construct the final class without touching headers)
namespace fh1::deko {
std::unique_ptr<ProveedorDeko3d> ProveedorDeko3d::Crear() {
  std::unique_ptr<ProveedorDeko3d> p(new ProveedorDeko3d());
  p->CrearBase(true);
  return p;
}
ProveedorDeko3d::~ProveedorDeko3d() = default;
std::unique_ptr<rex::ui::Presenter> ProveedorDeko3d::CreatePresenter(rex::ui::Presenter::HostGpuLossCallback) {
  return nullptr;
}
std::unique_ptr<rex::ui::ImmediateDrawer> ProveedorDeko3d::CreateImmediateDrawer() {
  return nullptr;
}
}  // namespace fh1::deko

// ---- rex::filesystem
namespace rex::filesystem {
std::filesystem::path GetExecutableFolder() {
  return g_shader_dir.empty() ? std::filesystem::current_path() : g_shader_dir;
}
}  // namespace rex::filesystem

// ---- rex::chrono::Clock stub
namespace rex::chrono {
uint64_t Clock::QueryHostTickCount() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
}
uint64_t Clock::QueryHostTickFrequency() { return 1000000000ULL; }
uint64_t Clock::QueryGuestTickCount() { return QueryHostTickCount(); }
}  // namespace rex::chrono

// ---- rex::system stubs referenced by CommandProcessor
namespace rex::system::d3d_census {
bool Enabled() { return false; }
void NoteBufferWrite(uint32_t, uint32_t, uint32_t, uint32_t) {}
uint8_t ClassifyWriter(uint32_t) { return 0; }
}  // namespace rex::system::d3d_census

namespace rex::system::d3d_program {
bool IsList(uint32_t) { return false; }
}  // namespace rex::system::d3d_program

namespace rex::system::gpu_write_signal {
void Notify(uint32_t, uint32_t) {}
}  // namespace rex::system::gpu_write_signal

namespace rex::runtime {
ThreadState* ThreadState::Get() { return nullptr; }
}  // namespace rex::runtime
