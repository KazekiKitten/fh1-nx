// Exercise the real LSFG worker and slot handoff without the game's shader cache or a Switch.
#include "fh1_dk_lsfg.cpp"

#include <cassert>

using namespace fh1::deko;
namespace fg = fh1::deko::lsfg;

std::string FLAGS_fh1_lsfg_folder;
int32_t FLAGS_fh1_lsfg_flow = 1, FLAGS_fh1_lsfg_max_height = 720;
bool fh1::ajustes::LsfgCalidad() { return false; }
Compilador::Resultado Compilador::Compilar(bool, std::string) {
  return {true, std::vector<uint8_t>(256), ""};  // the mock only needs a control section
}

static std::string calls;
static int fail_at = 0, presents = 0, waits = 0;
static std::atomic<bool> hold{false}, failed{false};
static DkResult completion = DkResult_Success;

extern "C" bool __wrap_dkQueueIsInErrorState(DkQueue q) {
  return q == fg::g_state.present_queue && failed;
}
extern "C" void __wrap_dkQueueSignalFence(DkQueue q, DkFence*, bool) {
  if (q == fg::g_state.present_queue) calls += 'S';
}
extern "C" void __wrap_dkQueueFlush(DkQueue q) {
  assert(q != fg::g_state.present_queue);  // PresentImage already flushed it
}
extern "C" void __wrap_dkQueuePresentImage(DkQueue, DkSwapchain, int) {
  assert(!failed);
  calls += 'P';
  hold.wait(true);
  if (++presents == fail_at) failed = true;
}
extern "C" DkResult __wrap_dkFenceWait(DkFence* fence, int64_t) {
  assert(fence == &fg::g_state.done[fg::g_state.next_k]);
  ++waits;
  return completion;
}

int main() {
  Dispositivo dev;
  dev.d = dkDeviceCreate(nullptr);
  Compilador compiler;
  Presentacion sc;
  auto& st = fg::g_state;
  const auto begin = [&] { return fg::BeginFrame(dev, compiler, sc); };
  // Supply the job a completed motion pass would have produced.
  const auto enqueue = [&](bool generated) {
    std::lock_guard lock(st.mutex);
    st.cadena = &sc;
    st.active = true;
    st.busy[st.next_k] = true;
    st.jobs.push_back({st.next_k, generated});
    st.next_k = fg::kSiguiente[st.next_k];
    st.cv.notify_all();
  };

  for (int i = 0; i < 6; ++i) {
    assert(begin());
    enqueue(i >= 2);
  }
  assert(!fg::DrainForDirectPresent());
  assert(calls == "SPSPPSPPSPPSPPSP" && waits == 3);
  completion = DkResult_Timeout;
  assert(!begin());  // no reuse of the command slot
  assert(!fg::DrainForDirectPresent());
  completion = DkResult_Success;
  fg::Shutdown();

  for (int fail_on : {1, 2}) {  // generated, then real
    presents = 0;
    fail_at = fail_on;
    failed = false;
    hold = true;
    assert(fg::Planned(false) && begin());
    enqueue(true);
    assert(begin());
    enqueue(true);  // pending job must be released too
    hold = false;
    hold.notify_all();
    assert(!begin());
    fg::Drain();  // e.g. keyboard opens before the next direct present
    assert(failed && presents == fail_on && !fg::Planned(false));
    assert(st.jobs.empty() && !st.busy[0] && !st.busy[1] && !st.busy[2]);
    assert(fg::DrainForDirectPresent());
    assert(!fg::DrainForDirectPresent());
    fg::Shutdown();
  }
  dkDeviceDestroy(dev.d);
  std::puts("lsfg_present_test: all passed");
}
