// Minimal link-time stubs for OS/UI/logger/telemetry symbols not exercised by the GPU Decoder/Recorder bench.
// Real copy_and_swap_*, RingBuffer, Shader, and draw_util come directly from sdk-fh1nx sources.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <spdlog/logger.h>
#include <spdlog/sinks/null_sink.h>

#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/fh1_frame_dump.h>
#include <rex/graphics/pipeline/shader/interpreter.h>
#include <rex/graphics/pipeline/texture/cache.h>
#include <rex/logging.h>
#include <rex/perf/counter.h>
#include <rex/filesystem.h>
#include <rex/platform/dynlib.h>
#include <rex/system/function_dispatcher.h>
#include <rex/stream.h>
#include <rex/system/d3d_census.h>
#include <rex/system/d3d_draw.h>
#include <rex/system/d3d_program.h>
#include <rex/system/xthread.h>
#include <rex/system/xtypes.h>
#include <rex/thread/mutex.h>
#include <rex/ui/renderdoc_api.h>
#include <rex/ui/windowed_app_context.h>

// ---- Missing CVAR storage symbols (normally defined in app/src/main.cpp or runtime TUs)
REXCVAR_DEFINE_INT32(fh1_untile_height, 720, "FH1", "untiled height");
REXCVAR_DEFINE_STRING(fh1_limite_fps, "30", "FH1", "fps cap");
REXCVAR_DEFINE_BOOL(high_resolution_timer_waits, false, "Core", "timer waits");
REXCVAR_DEFINE_DOUBLE(video_mode_refresh_rate, 60.0, "Video", "refresh rate");

// ---- Fence wait globals referenced by fh1_dk_graphics.cpp
extern "C" {
std::atomic<uint64_t> g_fh1_fence_wait_calls{0};
std::atomic<uint64_t> g_fh1_fence_wait_blocks{0};
std::atomic<uint64_t> g_fh1_fence_wait_ns{0};
}

// ---- FH1 app-side profiler/overlay/video stubs (exact signatures from linker)
namespace fh1::fps_overlay {
void AlSwap(unsigned long, float, float, float, float, float, unsigned int) {}
}  // namespace fh1::fps_overlay
namespace fh1::perfil {
void AlSwap(double, double, double, double, double, unsigned long) {}
void Detalle(double, double, double) {}
}  // namespace fh1::perfil
namespace fh1::video_nativo {
void AlSwap(unsigned long) {}
}  // namespace fh1::video_nativo

// ---- rex::cvar remaining symbols
namespace rex::cvar {
void FlagRegistrar::apply_(std::function<void(FlagEntry&)> fn) {
  auto& reg = GetRegistry();
  if (!reg.empty()) {
    fn(reg.back());
  }
}
bool HasNonDefaultValue(std::string_view) { return false; }
void RegisterChangeCallback(std::string_view, ChangeCallback) {}
void UnregisterChangeCallbacks(std::string_view) {}
void UnregisterFlag(std::string_view) {}
}  // namespace rex::cvar

// ---- rex::filesystem::OpenFile + platform::DynamicLibrary
namespace rex::filesystem {
FILE* OpenFile(const std::filesystem::path& path, std::string_view mode) {
  std::string m(mode);
  return std::fopen(path.c_str(), m.c_str());
}
}  // namespace rex::filesystem

namespace rex::platform {
DynamicLibrary::~DynamicLibrary() = default;
}  // namespace rex::platform

// ---- rex::logging (null spdlog sink for zero overhead during timing)
namespace rex {
LogCategoryId RegisterLogCategory(const char*) { return LogCategoryId{0}; }
spdlog::logger* GetLoggerRaw(LogCategoryId) {
  static auto logger = spdlog::create<spdlog::sinks::null_sink_mt>("bench_null");
  return logger.get();
}
}  // namespace rex

// ---- rex::chrono::Clock static accessors
namespace rex::chrono {
uint64_t Clock::guest_tick_frequency() { return 50000000ULL; }
bool Clock::guest_time_paused() { return false; }
double Clock::guest_time_scalar() { return 1.0; }
}  // namespace rex::chrono

// ---- rex::memory remaining symbols
namespace rex::memory {
Memory::Memory() = default;
Memory::~Memory() = default;
void* Memory::RegisterPhysicalMemoryInvalidationCallback(
    std::pair<uint32_t, uint32_t> (*)(void*, uint32_t, uint32_t, bool), void*) { return nullptr; }
void Memory::UnregisterPhysicalMemoryInvalidationCallback(void*) {}
void* Memory::RegisterPhysicalMemoryAccessCallback(
    void (*)(void*, uint32_t, uint32_t, bool), void*) { return nullptr; }
void Memory::EnablePhysicalMemoryAccessCallbacks(uint32_t, uint32_t, bool, bool, bool) {}
BaseHeap::BaseHeap() = default;
BaseHeap::~BaseHeap() = default;
void BaseHeap::Dispose() {}
bool BaseHeap::Alloc(uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool BaseHeap::AllocFixed(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool BaseHeap::AllocRange(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool BaseHeap::AllocSystemHeap(uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool BaseHeap::Decommit(uint32_t, uint32_t) { return false; }
bool BaseHeap::Release(uint32_t, uint32_t*) { return false; }
bool BaseHeap::Protect(uint32_t, uint32_t, uint32_t, uint32_t*) { return false; }
std::unique_lock<std::recursive_mutex> BaseHeap::AcquireHostPageReconcileLock() const { return {}; }
VirtualHeap::VirtualHeap() = default;
VirtualHeap::~VirtualHeap() = default;
PhysicalHeap::PhysicalHeap() = default;
PhysicalHeap::~PhysicalHeap() = default;
bool PhysicalHeap::Alloc(uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool PhysicalHeap::AllocFixed(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool PhysicalHeap::AllocRange(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool PhysicalHeap::AllocSystemHeap(uint32_t, uint32_t, uint32_t, uint32_t, bool, uint32_t*) { return false; }
bool PhysicalHeap::Decommit(uint32_t, uint32_t) { return false; }
bool PhysicalHeap::Release(uint32_t, uint32_t*) { return false; }
bool PhysicalHeap::Protect(uint32_t, uint32_t, uint32_t, uint32_t*) { return false; }
std::unique_lock<std::recursive_mutex> PhysicalHeap::AcquireHostPageReconcileLock() const { return {}; }
bool PhysicalHeap::IsHostPageWriteWatched(uint32_t) const { return false; }
bool Memory::AddVirtualMappedRange(uint32_t, uint32_t, uint32_t, void*,
                                   uint32_t (*)(void*, void*, uint32_t),
                                   void (*)(void*, void*, uint32_t, uint32_t)) { return true; }
uint32_t CurrentAccessFaultVirtualAddress() { return 0; }
}  // namespace rex::memory

// ---- rex::perf / syscount stubs
namespace rex::perf {
bool CriticalPathTraceEnabled() { return false; }
int64_t CurrentThreadCpuTimeNs() {
  struct timespec ts;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return int64_t(ts.tv_sec) * 1000000000LL + int64_t(ts.tv_nsec);
}
int64_t GetTotalCounter(CounterId) { return 0; }
void TraceCriticalPath(std::string_view, int64_t, int64_t, int64_t, int64_t) {}
}  // namespace rex::perf

namespace rex::syscount {
void Census(uint32_t, uint64_t) {}
}  // namespace rex::syscount

// ---- rex::graphics stubs (only unused paths)
namespace rex::graphics {
Fh1FrameDump::Fh1FrameDump(CommandProcessor& cp, const RegisterFile& rf, memory::Memory& mem,
                           std::unique_ptr<Fh1FrameDumpMirror>, size_t, std::filesystem::path)
    : command_processor_(cp), register_file_(rf), memory_(mem) {}
Fh1FrameDump::~Fh1FrameDump() = default;
void Fh1FrameDump::OnSwap(uint64_t, uint32_t) {}
void Fh1FrameDump::RecordCopyInputs() {}
void Fh1FrameDump::RecordDrawInputs(uint32_t, const Shader&, uint32_t, uint32_t) {}
void Fh1FrameDump::RecordGpuRange(uint32_t, uint32_t) {}
void ShaderInterpreter::Execute() {}
void TextureCache::RequestMemoryReduction() {}
}  // namespace rex::graphics

// ---- rex::stream stubs
namespace rex::stream {
void ByteStream::Read(std::span<uint8_t>) {}
void ByteStream::Write(std::span<const uint8_t>) {}
}  // namespace rex::stream

// ---- rex::kernel::xboxkrnl stubs
namespace rex::system {
struct X_VIDEO_MODE;
}
namespace rex::kernel::xboxkrnl {
uint32_t VblankPerSwap() { return 2; }
void VdQueryVideoMode(rex::system::X_VIDEO_MODE*) {}
uint64_t VdSwapCount() { return 0; }
bool WaitSwapForVblank(uint64_t&, const std::atomic<bool>&) { return true; }
}  // namespace rex::kernel::xboxkrnl

// ---- rex::system stubs
namespace rex::system {
void ReportHostGpuLoss() {}
void SignalGpuWrite() {}
namespace d3d_census {
bool Lean() { return false; }
void NoteBufferWrite(uint32_t, bool, uint8_t, uint32_t) {}
void AddDecoderWindow(const DecoderWindow&) {}
void AddListDecoded(uint32_t, const ListDecoded&) {}
bool FindListBuffer(uint32_t, uint32_t*, uint8_t*, uint8_t*) { return false; }
uint8_t FindPacket(uint32_t, bool) { return 0; }
uint8_t FindSegment(uint32_t) { return 0; }
}  // namespace d3d_census
namespace d3d_draw {
const Description* FetchArena(uint32_t, uint32_t) { return nullptr; }
bool Fetch(uint32_t, Description*) { return false; }
uint32_t GetSliceMode() { return 0; }
}  // namespace d3d_draw
namespace d3d_program {
void SetMode(uint32_t) {}
void Swap() {}
}  // namespace d3d_program

// Minimal real std::thread-backed XHostThread so real 2-thread split mode runs faithfully on Linux.
namespace {
std::mutex g_thr_mu;
std::unordered_map<const XThread*, std::function<int()>> g_thr_fns;
std::unordered_map<const XThread*, std::thread> g_thr_objs;
}  // namespace

XObject::XObject(KernelState* ks, Type type)
    : kernel_state_(ks), type_(type) {}
XObject::~XObject() = default;

XThread::XThread(KernelState* ks, uint32_t stack_size, uint32_t xapi_thread_startup,
                 uint32_t start_address, uint32_t start_context, uint32_t creation_flags,
                 bool guest_thread, bool main_thread, uint32_t thread_id)
    : XObject(ks, Type::Thread),
      thread_id_(thread_id) {
  (void)stack_size; (void)xapi_thread_startup; (void)start_address; (void)start_context; (void)creation_flags;
  (void)guest_thread; (void)main_thread;
}
XThread::~XThread() = default;
void XThread::Execute() {}
void XHostThread::Execute() {}
bool XThread::Save(stream::ByteStream*) { return false; }
void XThread::Reenter(uint32_t) {}

XHostThread::XHostThread(KernelState* ks, uint32_t stack_size, uint32_t creation_flags,
                         std::function<int()> host_fn)
    : XThread(ks, stack_size, 0, 0, 0, creation_flags, false, false, 0) {
  std::lock_guard<std::mutex> lock(g_thr_mu);
  g_thr_fns[this] = std::move(host_fn);
}

X_STATUS XThread::Create() {
  std::function<int()> fn;
  {
    std::lock_guard<std::mutex> lock(g_thr_mu);
    auto it = g_thr_fns.find(this);
    if (it != g_thr_fns.end()) fn = std::move(it->second);
  }
  if (fn) {
    std::thread t([fn = std::move(fn)]() { fn(); });
    std::lock_guard<std::mutex> lock(g_thr_mu);
    g_thr_objs[this] = std::move(t);
  }
  return X_STATUS_SUCCESS;
}

XThread* XThread::GetCurrentThread() { return nullptr; }
bool XThread::IsInThread(XThread*) { return false; }
void XThread::MarkLatencyCritical() {}
void XThread::SetActiveCpu(uint8_t) {}
void XThread::set_name(std::string_view) {}

X_STATUS XObject::Wait(uint32_t, uint32_t, uint32_t, uint64_t*) {
  std::thread t;
  {
    std::lock_guard<std::mutex> lock(g_thr_mu);
    auto it = g_thr_objs.find(reinterpret_cast<const XThread*>(this));
    if (it != g_thr_objs.end()) {
      t = std::move(it->second);
      g_thr_objs.erase(it);
    }
  }
  if (t.joinable()) t.join();
  return X_STATUS_SUCCESS;
}

}  // namespace rex::system

namespace rex::runtime {
uint64_t FunctionDispatcher::ExecuteInterrupt(ThreadState*, uint32_t, uint64_t*, size_t) { return 0; }
ThreadState::~ThreadState() = default;
}  // namespace rex::runtime

// ---- rex::thread stubs (real condition-variable Event so split-thread wakeups work cleanly)
namespace rex::thread {

class BenchEvent final : public Event {
 public:
  explicit BenchEvent(bool initial) : signaled_(initial) {}
  void* native_handle() const override { return nullptr; }
  void Set() override {
    std::lock_guard<std::mutex> lock(mu_);
    signaled_ = true;
    cv_.notify_one();
  }
  void Reset() override {
    std::lock_guard<std::mutex> lock(mu_);
    signaled_ = false;
  }
  void Pulse() override {
    std::lock_guard<std::mutex> lock(mu_);
    signaled_ = true;
    cv_.notify_one();
  }
  bool WaitImpl(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mu_);
    if (!cv_.wait_for(lock, timeout, [&] { return signaled_; })) return false;
    signaled_ = false;
    return true;
  }
 private:
  std::mutex mu_;
  std::condition_variable cv_;
  bool signaled_ = false;
};

uint32_t current_thread_id() {
  return uint32_t(std::hash<std::thread::id>{}(std::this_thread::get_id()));
}
std::unique_ptr<Event> Event::CreateAutoResetEvent(bool initial_state) {
  return std::make_unique<BenchEvent>(initial_state);
}
void MaybeYield() { std::this_thread::yield(); }
void Sleep(std::chrono::microseconds dur) { std::this_thread::sleep_for(dur); }
void SleepUntil(std::chrono::steady_clock::time_point tp, std::chrono::microseconds) {
  std::this_thread::sleep_until(tp);
}
void SyncMemory() { std::atomic_thread_fence(std::memory_order_seq_cst); }
WaitResult Wait(WaitHandle* handle, bool, std::chrono::milliseconds timeout) {
  if (!handle) return WaitResult::kFailed;
  auto* ev = dynamic_cast<BenchEvent*>(handle);
  if (!ev) return WaitResult::kSuccess;
  return ev->WaitImpl(timeout) ? WaitResult::kSuccess : WaitResult::kTimeout;
}
void WaitUntil(std::chrono::steady_clock::time_point tp) { std::this_thread::sleep_until(tp); }
}  // namespace rex::thread

// ---- rex::ui stubs
namespace rex::ui {
int32_t FloatToD3D11Fixed16p8(float v) { return int32_t(v * 256.0f); }
void Presenter::RefreshGuestOutputPaintConfigFromUIThread() {}
std::unique_ptr<RenderDocAPI> RenderDocAPI::CreateIfConnected() { return nullptr; }
RenderDocAPI::~RenderDocAPI() = default;
bool WindowedAppContext::CallInUIThreadDeferred(std::function<void()> fn) { if (fn) fn(); return true; }
bool WindowedAppContext::CallInUIThreadSynchronous(std::function<void()> fn) { if (fn) fn(); return true; }
}  // namespace rex::ui
