// FH1-nx - deko3d renderer: the shader compile worker. See fh1_dk_compilador.h.

#include "fh1_dk_compilador.h"

#include "fh1_dk_nucleo.h"
#include "uam_api.h"

#include <switch.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <future>
#include <mutex>

namespace fh1::deko {

namespace {
#if defined(__SWITCH2__)
constexpr size_t kPila = 16u << 20;  // uam2rt: Mesa's front end, NIR and NAK
#else
constexpr size_t kPila = 8u << 20;
#endif
// FH1-nx: background compiles run at 0x3B (the lowest valid Horizon OS application priority — below
// Main 0x2B, GPU Commands/Recorder 0x2C, Render 0x2D, and audio 0x2B/0x2D; valid NPDM range is
// 0x1C..0x3B, so 0x3C fails threadCreate). Synchronous startup/blocking compiles (Compilar /
// CompilarGeometria) temporarily boost to 0x2B and jump to the front of the queue.
constexpr int kPrioridadFondo = 0x3B;
constexpr int kPrioridadUrgente = 0x2B;

// A shader that uses what the game's do (a UBO, a texture, a dynamic loop), to know at start that uam works here.
constexpr char kAutoprueba[] = R"(#version 460
layout(std140, binding = 0) uniform Bloque { vec4 v[4]; } b;
layout(binding = 0) uniform sampler2D t;
layout(location = 0) in vec4 entrada;
layout(location = 0) out vec4 salida;
void main() {
  vec4 r = texture(t, entrada.xy);
  for (int i = 0; i < int(b.v[0].x); ++i) r += b.v[1 + (i & 1)];
  salida = r * b.v[3];
}
)";
}  // namespace

struct Compilador::Datos {
  struct Tarea {
    bool vertices;
    bool geometria = false;
    bool urgente = false;  // a draw's thread blocks waiting for it (Compilar/CompilarGeometria)
    std::string glsl;
    Hecho hecho;
  };
  Thread hilo{};
  std::mutex candado;
  std::condition_variable hay_trabajo;
  std::deque<Tarea> cola;
  bool parar = false;
  uint32_t pendientes = 0;
  uint32_t urgentes_activas = 0;

  static void Bucle(void* yo) { static_cast<Datos*>(yo)->Trabajar(); }

  void ActualizarPrioridadBloqueado() {
    svcSetThreadPriority(hilo.handle, urgentes_activas > 0 ? kPrioridadUrgente : kPrioridadFondo);
  }

  void Trabajar() {
    const uint64_t t0 = AhoraNs();
    // Pixel-identical uam Maxwell codegen flags (matches tools/dksh_precompile/main.cpp):
    // 1471 (PRMT + SSBO offset + shift dist + interp cache + GVN + uniform branch + wide bone rows)
    // | 2048 | 8192 | 65536 | 8388608 (Port 163 / dmc register-pressure sinking + TryRescue > 40 GPRs)
    // | 1048576 (shared scoreboard barrier 5 for inter-block waits)
    // | 4194304 (uniform phi reconvergence SSY/SYNC elision)
    constexpr unsigned kUamBanjoFlags =
        1471u | 2048u | 8192u | 65536u | 1048576u | 4194304u | 8388608u;
    uam::setBanjoFlags(kUamBanjoFlags);
    uam::init(true);
    const uam::Result prueba = uam::compile(uam::Stage::Fragment, kAutoprueba);
    if (prueba.ok) {
      Registro("[dk] uam ready: self-test compiled in %.1f ms (%zu bytes of DKSH)", (AhoraNs() - t0) / 1e6,
               prueba.dksh.size());
    } else {
      Registro("[dk] uam: SELF-TEST FAILED: %s", prueba.log.c_str());
    }
    VaciarRegistro();
    for (;;) {
      Tarea tarea;
      {
        std::unique_lock<std::mutex> cerrojo(candado);
        hay_trabajo.wait(cerrojo, [this] { return parar || !cola.empty(); });
        if (parar) {
          break;
        }
        tarea = std::move(cola.front());
        cola.pop_front();
      }
      const uam::Stage etapa = tarea.geometria  ? uam::Stage::Geometry
                               : tarea.vertices ? uam::Stage::Vertex
                                                : uam::Stage::Fragment;
      const uint64_t inicio = AhoraNs();
      uam::Result r = uam::compile(etapa, tarea.glsl.c_str());
      const uint64_t duracion = AhoraNs() - inicio;
      tarea.hecho(Resultado{r.ok, std::move(r.dksh), std::move(r.log)});
      std::unique_lock<std::mutex> cerrojo(candado);
      --pendientes;
      if (tarea.urgente && urgentes_activas > 0) {
        --urgentes_activas;
        ActualizarPrioridadBloqueado();
      }
      if (!tarea.urgente) {
        // Duty-cycle cap for background compiles: rest twice as long as the compile took (at most 1/3 of a core
        // even if a core is idle), waking immediately if a blocking urgent compile arrives.
        const auto reposo = std::chrono::nanoseconds(std::min<uint64_t>(2 * duracion, 2'000'000'000ull));
        hay_trabajo.wait_for(cerrojo, reposo, [this] {
          return parar || urgentes_activas > 0;
        });
      }
    }
    uam::shutdown();
  }
};

Compilador::Compilador() : datos_(std::make_unique<Datos>()) {
  if (R_FAILED(threadCreate(&datos_->hilo, Datos::Bucle, datos_.get(), nullptr, kPila, kPrioridadFondo, -2)) ||
      R_FAILED(threadStart(&datos_->hilo))) {
    Fatal("[dk] could not create the shader compile thread (%zu MiB stack, priority 0x%X)", kPila >> 20, kPrioridadFondo);
  }
  // Use any idle core (including core 3 in 4-core mode; at priority 0x3B it cannot preempt audio 0x2B/0x2D,
  // Main 0x2B, GPU Commands/Recorder 0x2C, or Render 0x2D). Fall back to 0x7 in 3-core mode.
#if defined(__SWITCH2__)
  if (R_SUCCEEDED(svcSetThreadCoreMask(datos_->hilo.handle, -1, 0x3F))) {
    return;
  }
#endif
  if (R_FAILED(svcSetThreadCoreMask(datos_->hilo.handle, -1, 0xF))) {
    svcSetThreadCoreMask(datos_->hilo.handle, -1, 0x7);
  }
}

Compilador::~Compilador() {
  {
    std::lock_guard<std::mutex> cerrojo(datos_->candado);
    datos_->parar = true;
  }
  datos_->hay_trabajo.notify_all();
  threadWaitForExit(&datos_->hilo);
  threadClose(&datos_->hilo);
}

void Compilador::Encolar(bool vertices, std::string glsl, Hecho hecho, bool urgente) {
  {
    std::lock_guard<std::mutex> cerrojo(datos_->candado);
    if (urgente) {
      datos_->cola.push_front({vertices, false, true, std::move(glsl), std::move(hecho)});
      ++datos_->urgentes_activas;
      datos_->ActualizarPrioridadBloqueado();
    } else {
      datos_->cola.push_back({vertices, false, false, std::move(glsl), std::move(hecho)});
    }
    ++datos_->pendientes;
  }
  datos_->hay_trabajo.notify_one();
}

Compilador::Resultado Compilador::Compilar(bool vertices, std::string glsl) {
  std::promise<Resultado> promesa;
  std::future<Resultado> futuro = promesa.get_future();
  {
    std::lock_guard<std::mutex> cerrojo(datos_->candado);
    datos_->cola.push_front(
        {vertices, false, true, std::move(glsl), [&promesa](Resultado r) { promesa.set_value(std::move(r)); }});
    ++datos_->pendientes;
    ++datos_->urgentes_activas;
    datos_->ActualizarPrioridadBloqueado();
  }
  datos_->hay_trabajo.notify_one();
  return futuro.get();
}

uint32_t Compilador::Pendientes() const {
  std::lock_guard<std::mutex> cerrojo(datos_->candado);
  return datos_->pendientes;
}

Compilador::Resultado Compilador::CompilarGeometria(std::string glsl) {
  std::promise<Resultado> promesa;
  std::future<Resultado> futuro = promesa.get_future();
  {
    std::lock_guard<std::mutex> cerrojo(datos_->candado);
    datos_->cola.push_front(
        {false, true, true, std::move(glsl), [&promesa](Resultado r) { promesa.set_value(std::move(r)); }});
    ++datos_->pendientes;
    ++datos_->urgentes_activas;
    datos_->ActualizarPrioridadBloqueado();
  }
  datos_->hay_trabajo.notify_one();
  return futuro.get();
}

}  // namespace fh1::deko
