// FH1-nx: the on-screen profiler. See fh1_perfil.h.
//
// renut-nx's window (a "Frame Time" graph of every series over the last 256 UI frames, then the current and average
// value of each, then renderer facts and the threads' CPU), with FH1's series: the game's frame (swap to swap), the
// command thread's CPU in that frame, the GPU's time and the frame limiter's sleep. FH1 has no update/draw hooks like
// Banjo's: the game's own threads are in the CPU list (XThread names).

#include "fh1_perfil.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>

#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>

#include <switch.h>

#include "imgui.h"

REXCVAR_DEFINE_BOOL(fh1_show_profiler, false, "FH1",
                    "Show the profiler window (renut-nx's): frame, command thread, GPU and limiter times, draws, and "
                    "each thread's CPU. Live (settings menu, DEVELOPER page)");

extern "C" size_t RexSwitchPerfThreadCpu(char* out, size_t cap);  // the SDK's switch_perf.cpp

namespace fh1::perfil {
namespace {

enum Serie : size_t { kFotograma, kHiloComandos, kGpu, kHueco, kEspera, kSeries };
// "GPU between frames": from the end of one frame's GPU work to the start of the next one's (the present, the
// uploads, or the GPU waiting for commands). Frame = GPU frame + GPU between frames when the GPU is the limit.
// "Command threads CPU": the busier of the decoder and the recorder with gpu_record_thread, else the one thread.
constexpr const char* kNombres[kSeries] = {"Frame (game swaps)", "Command threads CPU", "GPU frame",
                                           "GPU between frames", "Frame limiter wait"};
constexpr ImVec4 kColores[kSeries] = {
    ImVec4(0.95f, 0.95f, 0.95f, 1.0f),  // frame
    ImVec4(1.00f, 0.90f, 0.30f, 1.0f),  // command thread
    ImVec4(0.40f, 1.00f, 0.40f, 1.0f),  // GPU
    ImVec4(0.40f, 0.75f, 1.00f, 1.0f),  // GPU between frames
    ImVec4(0.55f, 0.55f, 0.55f, 1.0f),  // limiter
};

struct Valor {
  std::atomic<double> ms{0.0};
  std::atomic<bool> puesto{false};
};
std::array<Valor, kSeries> g_valores;
std::atomic<double> g_dibujos{0.0}, g_escala{1.0}, g_decodificador{-1.0}, g_grabador{-1.0}, g_sobre_50{0.0};

void Guardar(Serie s, double ms) {
  g_valores[s].ms.store(ms, std::memory_order_relaxed);
  g_valores[s].puesto.store(true, std::memory_order_relaxed);
}

// The window exists only while fh1_show_profiler is on, and asks for no continuous repaint: any dialog that does makes
// the presenter repaint at 60 Hz (60-65 presents a second for 19-26 game frames, 2026-11-10), and each present's
// swapchain acquire put a fence wait in the game's GPU queue: 12-14 ms of GPU idle a frame.
class Ventana;
rex::ui::ImGuiDrawer* g_drawer = nullptr;
Ventana* g_ventana = nullptr;

class Ventana final : public rex::ui::ImGuiDialog {
 public:
  explicit Ventana(rex::ui::ImGuiDrawer* drawer) : rex::ui::ImGuiDialog(drawer) {}
  ~Ventana() override { g_ventana = nullptr; }
  // An overlay: drawn once a game frame (with the game's present), not continuously (see ImGuiDialog).
  bool RepaintsContinuously() const override { return false; }

  void OnDraw(ImGuiIO& io) override {
    if (!REXCVAR_GET(fh1_show_profiler)) {
      Close();  // the drawer deletes it after this call
      return;
    }
    // Every series once per UI frame.
    for (size_t s = 0; s < kSeries; ++s) {
      historia_[s][indice_] = g_valores[s].puesto.load(std::memory_order_relaxed)
                                  ? float(g_valores[s].ms.load(std::memory_order_relaxed))
                                  : 0.0f;
    }
    dibujos_[indice_] = float(g_dibujos.load(std::memory_order_relaxed));
    indice_ = (indice_ + 1) % kHistoria;

    ImGui::SetNextWindowSize(ImVec2(560.0f, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 580.0f, 20.0f), ImGuiCond_FirstUseEver);
    bool abierta = true;
    if (ImGui::Begin("Profiler", &abierta)) {
      Grafica();
      ImGui::Separator();
      for (size_t s = 0; s < kSeries; ++s) {
        if (!g_valores[s].puesto.load(std::memory_order_relaxed)) {
          ImGui::TextDisabled("%-22s n/a", kNombres[s]);
          continue;
        }
        const double actual = g_valores[s].ms.load(std::memory_order_relaxed);
        const double media = Media(historia_[s]);
        ImGui::TextColored(kColores[s], "%-22s", kNombres[s]);
        ImGui::SameLine();
        if (s == kFotograma) {
          ImGui::Text("%7.2f ms  (avg %7.2f ms, %5.1f FPS)", actual, media, media > 0.0 ? 1000.0 / media : 0.0);
        } else {
          ImGui::Text("%7.2f ms  (avg %7.2f ms)", actual, media);
        }
      }
      ImGui::Separator();
      ImGui::Text("Renderer: deko3d, %.0f draws a frame", Media(dibujos_));
      if (const double dec = g_decodificador.load(std::memory_order_relaxed); dec >= 0.0) {
        ImGui::Text("Decoder %.1f ms, recorder %.1f ms of CPU a frame (two threads)", dec,
                    g_grabador.load(std::memory_order_relaxed));
      } else {
        ImGui::TextUnformatted("One command thread (gpu_record_thread off)");
      }
      ImGui::Text("Frames over 50 ms (under 20 FPS) in the last 10 s: %.0f %%",
                  g_sobre_50.load(std::memory_order_relaxed));
      const double escala = g_escala.load(std::memory_order_relaxed);
      ImGui::Text("3D resolution: %.0fx%.0f (%.0f%% of each side)", 1280.0 * escala, 720.0 * escala, escala * 100.0);

      // CPU use is measured since the previous query: once a second.
      if (io.DeltaTime > 0.0f) edad_hilos_ += io.DeltaTime;
      if (edad_hilos_ >= 1.0f || !hilos_[0]) {
        edad_hilos_ = 0.0f;
        RexSwitchPerfThreadCpu(hilos_.data(), hilos_.size());
      }
      if (hilos_[0] && ImGui::TreeNode("Thread CPU use (% of one core)")) {
        ImGui::TextUnformatted(hilos_.data());
        ImGui::TreePop();
      }
    }
    ImGui::End();
    if (!abierta) {
      rex::cvar::SetFlagByName("fh1_show_profiler", "false");
      Close();
    }
  }

 private:
  static constexpr size_t kHistoria = 256;

  static double Media(const std::array<float, kHistoria>& h) {
    double suma = 0.0;
    size_t n = 0;
    for (const float v : h) {
      if (v > 0.0f) {
        suma += v;
        ++n;
      }
    }
    return n ? suma / double(n) : 0.0;
  }

  void Grafica() {
    ImGui::TextUnformatted("Frame Time (ms)");
    const ImVec2 tam(ImGui::GetContentRegionAvail().x, 160.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + tam.x, p0.y + tam.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(20, 20, 24, 220));
    // At least 40 ms (a 30 FPS game), growing to fit.
    float tope = 40.0f;
    for (const auto& h : historia_) {
      for (const float v : h) tope = std::max(tope, std::min(v, 250.0f));
    }
    for (const float ms : {16.67f, 33.33f, 50.0f, 100.0f, 200.0f}) {
      if (ms >= tope) break;
      const float y = p1.y - (ms / tope) * tam.y;
      dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(80, 80, 90, 160));
      char etiqueta[16];
      std::snprintf(etiqueta, sizeof(etiqueta), "%.0f", ms);
      dl->AddText(ImVec2(p0.x + 2.0f, y - ImGui::GetTextLineHeight()), IM_COL32(150, 150, 160, 255), etiqueta);
    }
    for (size_t s = 0; s < kSeries; ++s) {
      if (!g_valores[s].puesto.load(std::memory_order_relaxed)) continue;
      const ImU32 color = ImGui::ColorConvertFloat4ToU32(kColores[s]);
      ImVec2 previo{};
      for (size_t i = 0; i < kHistoria; ++i) {
        const float v = std::min(historia_[s][(indice_ + i) % kHistoria], tope);
        const ImVec2 punto(p0.x + tam.x * float(i) / float(kHistoria - 1), p1.y - (v / tope) * tam.y);
        if (i) dl->AddLine(previo, punto, color, 1.5f);
        previo = punto;
      }
    }
    ImGui::Dummy(tam);
  }

  std::array<std::array<float, kHistoria>, kSeries> historia_{};
  std::array<float, kHistoria> dibujos_{};
  size_t indice_ = 0;
  std::array<char, 2048> hilos_{};
  float edad_hilos_ = 0.0f;
};

}  // namespace

void Detalle(double decodificador_ms, double grabador_ms, double sobre_50_pct) {
  g_decodificador.store(decodificador_ms, std::memory_order_relaxed);
  g_grabador.store(grabador_ms, std::memory_order_relaxed);
  g_sobre_50.store(sobre_50_pct, std::memory_order_relaxed);
}

void AlSwap(double gpu_ms, double hueco_ms, double escala, double espera_ms, double cpu_ms, uint64_t dibujos) {
  static std::chrono::steady_clock::time_point previo{};
  static uint64_t dibujos_previos = 0;
  const auto ahora = std::chrono::steady_clock::now();
  if (previo != std::chrono::steady_clock::time_point{}) {
    Guardar(kFotograma, std::chrono::duration<double, std::milli>(ahora - previo).count());
    if (cpu_ms >= 0.0) Guardar(kHiloComandos, cpu_ms);  // negative: not measured in this tree (shown as n/a)
    g_dibujos.store(double(dibujos - dibujos_previos), std::memory_order_relaxed);
  }
  Guardar(kGpu, gpu_ms);
  if (hueco_ms >= 0.0) Guardar(kHueco, hueco_ms);
  g_escala.store(escala, std::memory_order_relaxed);
  Guardar(kEspera, espera_ms);
  previo = ahora;
  dibujos_previos = dibujos;
}

namespace {
// UI thread (the settings menu's row, the window's own close button, start-up).
void Sincronizar() {
  if (g_drawer && !g_ventana && REXCVAR_GET(fh1_show_profiler)) {
    g_ventana = new Ventana(g_drawer);  // adds itself to the drawer; deleted by its own Close or by Desinstalar
  }
}
}  // namespace

void Instalar(rex::ui::ImGuiDrawer* drawer) {
  g_drawer = drawer;
  static bool registrado = false;
  if (!registrado) {
    registrado = true;
    rex::cvar::RegisterChangeCallback("fh1_show_profiler", [](std::string_view, std::string_view) { Sincronizar(); });
  }
  Sincronizar();
}

void Desinstalar() {
  delete g_ventana;  // its destructor clears g_ventana and leaves the drawer
  g_drawer = nullptr;
}

}  // namespace fh1::perfil
