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
constexpr size_t kPila = 8u << 20;
// FH1-nx: 0x2B, one above the default 0x2C of the game's threads. At 0x3B it never ran in a race: the guest threads
// and the render thread busy-wait on every core at 0x2C, and Horizon does not give a lower priority any time (one
// background compile finished in two minutes; the cars and the deer were never drawn). Compiles are rare once the
// PC's cache is on the card (tools/dksh_precompile), so preempting a game thread for one is the smaller cost.
constexpr int kPrioridad = 0x2B;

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
    bool urgente = false;  // a draw's thread waits for it (Compilar): no rest after it
    std::string glsl;
    Hecho hecho;
  };
  Thread hilo{};
  std::mutex candado;
  std::condition_variable hay_trabajo;
  std::deque<Tarea> cola;
  bool parar = false;
  uint32_t pendientes = 0;

  static void Bucle(void* yo) { static_cast<Datos*>(yo)->Trabajar(); }

  void Trabajar() {
    const uint64_t t0 = AhoraNs();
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
      if (!tarea.urgente) {
        // The share of a core a background compile may use: after each one the thread rests twice as long as it ran (a third
        // of a core at most; veinte41 ran 18 of 45 minutes at 100 % of core 0, the game's main thread's, with 22 FPS against 26
        // and hitches), up to 2 s, and not at all once a thread waits for a compile.
        const auto reposo = std::chrono::nanoseconds(std::min<uint64_t>(2 * duracion, 2'000'000'000ull));
        hay_trabajo.wait_for(cerrojo, reposo, [this] {
          if (parar) return true;
          for (const Tarea& t : cola) {
            if (t.urgente) return true;
          }
          return false;
        });
      }
    }
    uam::shutdown();
  }
};

Compilador::Compilador() : datos_(std::make_unique<Datos>()) {
  if (R_FAILED(threadCreate(&datos_->hilo, Datos::Bucle, datos_.get(), nullptr, kPila, kPrioridad, -2)) ||
      R_FAILED(threadStart(&datos_->hilo))) {
    Fatal("[dk] could not create the shader compile thread (8 MiB stack, priority 0x%X)", kPrioridad);
  }
  // Any of the three cores the game uses (created with -2 it sat on core 0, the main thread's, whatever the others did).
  svcSetThreadCoreMask(datos_->hilo.handle, -1, 0x7);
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
    datos_->cola.push_back({vertices, false, urgente, std::move(glsl), std::move(hecho)});
    ++datos_->pendientes;
  }
  datos_->hay_trabajo.notify_one();
}

Compilador::Resultado Compilador::Compilar(bool vertices, std::string glsl) {
  std::promise<Resultado> promesa;
  std::future<Resultado> futuro = promesa.get_future();
  {
    std::lock_guard<std::mutex> cerrojo(datos_->candado);
    datos_->cola.push_back({vertices, false, true, std::move(glsl), [&promesa](Resultado r) { promesa.set_value(std::move(r)); }});
    ++datos_->pendientes;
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
    datos_->cola.push_back({false, true, true, std::move(glsl), [&promesa](Resultado r) { promesa.set_value(std::move(r)); }});
    ++datos_->pendientes;
  }
  datos_->hay_trabajo.notify_one();
  return futuro.get();
}

}  // namespace fh1::deko
