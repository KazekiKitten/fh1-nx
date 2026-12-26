// lsfg_bench: the least of the renderer that fh1_dk_lsfg.cpp (this tree's and an older one) needs to run by itself.
#pragma once
#include <deko3d.h>
#include <switch.h>

#include <cstdint>
#include <cstdio>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

template <class... A>
void BenchLog(std::format_string<A...> f, A&&... a) {
  std::printf("%s\n", std::format(f, std::forward<A>(a)...).c_str());
  std::fflush(stdout);
}
#define REXLOG_INFO(...) BenchLog(__VA_ARGS__)
#define REXLOG_WARN(...) BenchLog(__VA_ARGS__)
#define REXCVAR_DECLARE(t, n) extern t FLAGS_##n
#define REXCVAR_GET(n) FLAGS_##n

namespace rex::filesystem {
struct Carpeta { std::string generic_string() const { return "sdmc:/switch"; } };
inline Carpeta GetExecutableFolder() { return {}; }
}  // namespace rex::filesystem
namespace forza::kbd { inline bool IsKeyboardActive() { return false; } }

namespace fh1::ajustes {
enum class ModoLsfg : int { kOff, k30x2, k25x2, k20x2 };
inline ModoLsfg LsfgModo() { return ModoLsfg::k30x2; }
bool LsfgCalidad();
}  // namespace fh1::ajustes

namespace fh1::deko {
class Dispositivo {
 public:
  DkDevice d = nullptr;
  DkDevice dispositivo() const { return d; }
  DkMemBlock CrearBloque(uint32_t bytes, uint32_t flags, const char*, void* memoria = nullptr) {
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, d, bytes);
    m.flags = flags;
    m.storage = memoria;
    return dkMemBlockCreate(&m);
  }
  void DestruirBloque(DkMemBlock b) { if (b) dkMemBlockDestroy(b); }
};
class Nucleo {
 public:
  static uint64_t SitioEnElHeapBytes() { return 1ull << 30; }
};
class Presentacion {
 public:
  DkSwapchain sc = nullptr;
  DkImage im[3];
  uint32_t w = 1280, h = 720;
  DkImage& Imagen(int i) { return im[i]; }
  DkSwapchain cadena() const { return sc; }
  uint32_t ancho() const { return w; }
  uint32_t alto() const { return h; }
  uint32_t intervalo() const { return 0; }
  bool creada() const { return true; }
};
class Compilador {  // uam is not in the bench: build.sh compiled the file's own shaders, in the order it asks for them
 public:
  struct Resultado { bool ok = false; std::vector<uint8_t> dksh; std::string log; };
  Resultado Compilar(bool vertices, std::string glsl);
};
}  // namespace fh1::deko
