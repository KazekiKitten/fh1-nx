// FH1-nx - Switch 2: uam's interface (uam_api.h) over uam2rt, drako3d's shader compiler (Mesa's GLSL front end and NAK
// as a library). The Switch 1 links thirdparty/uam instead, and this file is empty there.
#if defined(__SWITCH2__)

#include "fh1_dk_uam2_glsl.h"
#include "uam_api.h"

#include <uam2rt.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

extern "C" void* __aarch64_read_tp(void);

namespace uam {
namespace {

// NAK's Rust code reads the thread pointer from tpidr_el0. libounce keeps its own in software, so the register is set
// only while the compiler runs.
class PunteroDeHilo {
 public:
  PunteroDeHilo() {
    asm volatile("mrs %0, tpidr_el0" : "=r"(previo_));
    asm volatile("msr tpidr_el0, %0" : : "r"(__aarch64_read_tp()) : "memory");
  }
  ~PunteroDeHilo() { asm volatile("msr tpidr_el0, %0" : : "r"(previo_) : "memory"); }

 private:
  uintptr_t previo_;
};

// The renderer's GLSL is written for uam: what uam2rt does not have, changed here (ampere_shaders.py does the same).
std::string Adaptar(const char* glsl) {
  std::string texto = glsl;
  // The bindless handles' macro (dkh) is in some shaders that do not use it: the extension is only asked for by them.
  static constexpr char kSinEnlace[] = "#extension GL_ARB_bindless_texture : require\n";
  if (const size_t p = texto.find(kSinEnlace); p != std::string::npos) {
    texto.erase(p, sizeof(kSinEnlace) - 1);
  }
  if (texto.find("dk_h2op") != std::string::npos) {
    const size_t version = texto.find("#version");
    const size_t fin = version == std::string::npos ? std::string::npos : texto.find('\n', version);
    texto.insert(fin == std::string::npos ? 0 : fin + 1, fh1::deko::kGlslH2op);
  }
  return texto;
}

}  // namespace

void init(bool) {
  // No uniform registers: a value that differs between a warp's lanes must not be read from one (the PC tool compiles
  // with the same setting, and IdCompilador names it).
  setenv("NAK_DEBUG", "nougpr", 1);
  const PunteroDeHilo hilo;
  uam2rtInitialize();
}

void shutdown() {}

void setBanjoFlags(unsigned) {}

Result compile(Stage stage, const char* glsl) {
  const std::string texto = Adaptar(glsl);
  size_t bytes = 0;
  char* log = nullptr;
  void* imagen = nullptr;
  {
    const PunteroDeHilo hilo;
    imagen = uam2rtCompileGlsl(texto.c_str(), static_cast<int>(stage), &bytes, &log, nullptr);
  }
  const std::unique_ptr<void, decltype(&uam2rtFree)> duena(imagen, uam2rtFree);
  const std::unique_ptr<void, decltype(&uam2rtFree)> duena_log(log, uam2rtFree);
  Result r;
  if (log) {
    r.log = log;
  }
  if (imagen && bytes) {
    const auto* datos = static_cast<const uint8_t*>(imagen);
    r.dksh.assign(datos, datos + bytes);
    r.ok = true;
  }
  return r;
}

Result compileFast(Stage stage, const char* glsl) { return compile(stage, glsl); }

}  // namespace uam

#endif  // __SWITCH2__
