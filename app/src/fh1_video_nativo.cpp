// FH1-nx: the movies' WMV3 decoding replaced by FFmpeg's, as nfsmw-nx's nfsmw_video_nativo.cpp (StevensND) does.
//
// The XDK's recompiled decoder (thread 880692B8) takes a whole core and about 45 ms a frame at stock clocks, so 1280x720
// movies run at 22-24 FPS whatever the codegen settings. It is the same library as in NFSMW, a later version, with
// its context's fields moved (bottom of this comment). FH1's movies are WMV3 main profile, I and P frames only.
//
//  - sub_88155498 gathers a frame's chunks through sub_88185458, the data function ([r3+4] called with r3 = [r3]), and
//    calls sub_88152228 (DecodeData), which runs [ctx+15836] on I frames (sub_881F93B0) and [ctx+15840] on P (sub_88182300).
//  - The picture goes to planes [ctx+3776/3780/3784], origin at +[ctx+220] and +[ctx+224].
//  - On finishing, both set [ctx+15628] = 0; P also sets [ctx+15600] = 1 and [ctx+15624] = ([ctx+3948], [ctx+14888] != 0 or
//    [ctx+15260] != -1).
//
// A frame FFmpeg cannot replace goes to the game's decoder, and FFmpeg waits for the next I frame.
//
// fh1_video_cpu_boost: FFmpeg alone is not enough at stock clocks (this FFmpeg has no NEON for VC-1), so the console's official boost
// runs while a movie plays.
//
// fh1_video_wmv3_nativo: false is the game's decoder. fh1_video_wmv3_comparar: the game decodes and its planes are compared
// with FFmpeg's ("[video] comparison" lines).
//
// Fields, NFSMW -> FH1: bit reader 76 -> 80, data struct 3300 -> 3376, plane offsets 216/220 -> 220/224, planes 3672 -> 3776,
// loop filter 3844 -> 3948, profile 15424 -> 15536, I and P 15708/15712 -> 15836/15840.

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/kernel/xboxkrnl/io.h>
#include <rex/logging.h>

#include "fh1_video_wmv3.h"
#include "fh1_mem_invitado.h"

extern "C" void RexSwitchApmCpuBoost(int mode);  // rex/ui/switch_apm.h

REXCVAR_DEFINE_BOOL(fh1_video_wmv3_nativo, true, "FH1",
                    "Movies: the WMV3 frames decoded by FFmpeg instead of the game's recompiled decoder (the same bytes, the "
                    "same picture buffers). false: the game's")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_video_wmv3_comparar, false, "FH1",
                    "Diagnostic: the game decodes, and its planes are compared with FFmpeg's for the same bytes")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(fh1_video_cpu_boost, false, "FH1",
                    "Movies: the console's official CPU boost (1785 MHz, the mode games use on their loading screens) while one "
                    "plays and the frame is light enough for the GPU clock it brings (76.8 MHz). Off until FFmpeg alone is measured");

REX_EXTERN(__imp__sub_88185458);
REX_EXTERN(__imp__sub_88155498);
REX_EXTERN(__imp__sub_881F93B0);
REX_EXTERN(__imp__sub_88182300);
REX_EXTERN(__imp__sub_8815BD48);

namespace fh1::video_nativo {

namespace {
std::mutex g_ruta_m;
std::string g_ruta;  // the last .wmv the game opened: movies play one at a time
}  // namespace

// The kernel's NtCreateFile observer. FH1-nx's own main replaces Pinyon Shift's application, which is what registered one.
namespace {
void ObservarApertura(std::string_view ruta) {
  if (ruta.size() < 4) {
    return;
  }
  std::string extension(ruta.substr(ruta.size() - 4));
  for (char& c : extension) {
    c = char(std::tolower(static_cast<unsigned char>(c)));
  }
  if (extension == ".wmv") {
    std::lock_guard<std::mutex> lock(g_ruta_m);
    g_ruta = ruta;
  }
}
const bool g_observador = (rex::kernel::xboxkrnl::SetGuestFileOpenObserver(&ObservarApertura), true);
}  // namespace

namespace {
std::atomic<int64_t> g_ultimo_fotograma_us{0};
int64_t AhoraUsBoost() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
}  // namespace

// Each swap, on the ring thread. The boost brings the GPU down to 76.8 MHz, 6 times slower than the 460.8 it replaces, so it needs a
// frame of under 5 ms there, and it goes off at 27 ms measured under it: what a movie over a 3D scene or a menu would take.
void AlSwap(uint64_t ultimo_gpu_ns) {
  static bool activo = false;
  static int64_t no_antes_de_us = 0;
  static double media_ms = 0.0;
  if (!REXCVAR_GET(fh1_video_cpu_boost)) {
    if (activo) {
      RexSwitchApmCpuBoost(0);
      activo = false;
    }
    return;
  }
  media_ms += (double(ultimo_gpu_ns) / 1e6 - media_ms) * 0.125;
  const int64_t ahora = AhoraUsBoost();
  const bool pelicula = ahora - g_ultimo_fotograma_us.load(std::memory_order_relaxed) < 500000;
  if (!activo && pelicula && ahora >= no_antes_de_us && media_ms < 5.0) {
    RexSwitchApmCpuBoost(1);
    activo = true;
    REXLOG_INFO("[video] CPU boost on: GPU {:.2f} ms a frame", media_ms);
  } else if (activo && (!pelicula || media_ms > 27.0)) {
    RexSwitchApmCpuBoost(0);
    activo = false;
    no_antes_de_us = pelicula ? ahora + 10000000 : 0;  // too heavy: not again for a while
    media_ms = pelicula ? media_ms / 6.0 : media_ms;
    REXLOG_INFO("[video] CPU boost off: {}", pelicula ? "the frame is too heavy for its GPU clock" : "the movie ended");
  }
}

namespace {

using video_wmv3::DescodificadorWmv3;
using video_wmv3::Fotograma;
using video_wmv3::InfoWmv;

constexpr size_t kMaxFotograma = 8 * 1024 * 1024;
constexpr uint32_t kDescodificarI = 0x881F93B0, kDescodificarP = 0x88182300;
constexpr uint32_t kLector = 80, kDatos = 3376, kOrigenY = 220, kOrigenC = 224, kPlanos = 3776, kFiltro = 3948;
constexpr uint32_t kPerfil = 15536, kFuncionI = 15836, kFuncionP = 15840;

uint32_t Leer32(const uint8_t* base, uint32_t a) {
  uint32_t v = 0;
  std::memcpy(&v, fh1::Host(base, a), sizeof(v));
  return __builtin_bswap32(v);
}
void Escribir32(uint8_t* base, uint32_t a, uint32_t valor) {
  const uint32_t v = __builtin_bswap32(valor);
  std::memcpy(fh1::Host(base, a), &v, sizeof(v));
}
int64_t AhoraUs() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
bool Activo() {
  static const bool activo = REXCVAR_GET(fh1_video_wmv3_nativo) || REXCVAR_GET(fh1_video_wmv3_comparar);
  return activo;
}

// --- The compressed frame the game asks for

struct Captura {
  uint32_t ctx = 0;
  bool quedan = false;  // the last chunk said more of the frame remains
  bool error = false;
  std::vector<uint8_t> datos;
};
Captura g_captura;
std::mutex g_captura_m;
thread_local Captura* t_captura = nullptr;  // set inside sub_88155498 on this thread

void AnotarTrozo(const uint8_t* base, uint32_t p_datos, uint32_t p_bytes, uint32_t p_quedan) {
  Captura& c = *t_captura;
  const uint32_t datos = p_datos ? Leer32(base, p_datos) : 0;
  const uint32_t bytes = p_bytes ? Leer32(base, p_bytes) : 0;
  c.quedan = p_quedan && Leer32(base, p_quedan) != 0;
  if (!bytes) {
    return;
  }
  if (datos && uint64_t(datos) + bytes <= 0x100000000ull && c.datos.size() + bytes <= kMaxFotograma) {
    c.datos.insert(c.datos.end(), fh1::Host(base, datos), fh1::Host(base, datos + bytes));
  } else {
    c.error = true;
  }
}

// Asks for the rest of the frame as the game's bit reader does (sub_88156188): its struct at [reader+44], offset 0, 4 bytes,
// "remaining" in [reader+24]. It must end up there: the end of DecodeData keeps asking while it is 1, which would swallow the
// next frame.
void CompletarFotograma(PPCContext& ctx, uint8_t* base, uint32_t obj) {
  Captura& c = *t_captura;
  const uint32_t lector = Leer32(base, obj + kLector);
  const uint32_t estructura = Leer32(base, lector + 44);
  const uint64_t r1 = ctx.r1.u64, lr = ctx.lr;
  const uint32_t sp = ctx.r1.u32 - 128;
  Escribir32(base, sp, ctx.r1.u32);  // back chain
  for (int i = 0; Leer32(base, lector + 24) != 0 && !c.error && i < 4096; ++i) {
    const size_t antes = c.datos.size();
    Escribir32(base, sp + 80, 0);
    Escribir32(base, sp + 88, 0);
    ctx.r1.u64 = sp;
    ctx.r3.u64 = estructura;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = sp + 88;
    ctx.r6.u64 = 4;
    ctx.r7.u64 = sp + 80;
    ctx.r8.u64 = lector + 24;
    __imp__sub_88185458(ctx, base);
    AnotarTrozo(base, sp + 88, sp + 80, lector + 24);
    if (c.datos.size() == antes) {
      break;
    }
  }
  ctx.r1.u64 = r1;
  ctx.lr = lr;
}

// --- The game's picture planes

struct Planos {
  uint8_t* y = nullptr;
  uint8_t* u = nullptr;
  uint8_t* v = nullptr;
  int paso_y = 0, paso_c = 0;
};

// The origin is 32 rows and columns in (16 for chroma), which gives the strides.
bool PlanosDelJuego(uint8_t* base, uint32_t obj, int ancho, Planos& p) {
  const uint32_t off_y = Leer32(base, obj + kOrigenY), off_c = Leer32(base, obj + kOrigenC);
  if (off_y < 32 || off_c < 16 || (off_y - 32) % 32 != 0 || (off_c - 16) % 16 != 0) {
    return false;
  }
  p.paso_y = int((off_y - 32) / 32);
  p.paso_c = int((off_c - 16) / 16);
  if (p.paso_y < ancho || p.paso_c < (ancho + 1) / 2) {
    return false;
  }
  p.y = fh1::Host(base, Leer32(base, obj + kPlanos) + off_y);
  p.u = fh1::Host(base, Leer32(base, obj + kPlanos + 4) + off_c);
  p.v = fh1::Host(base, Leer32(base, obj + kPlanos + 8) + off_c);
  return true;
}

void CopiarPlanos(const Fotograma& f, const Planos& g) {
  const int ancho_c = (f.ancho + 1) / 2, alto_c = (f.alto + 1) / 2;
  for (int y = 0; y < f.alto; ++y) {
    std::memcpy(g.y + int64_t(y) * g.paso_y, f.planos[0] + int64_t(y) * f.pasos[0], size_t(f.ancho));
  }
  for (int y = 0; y < alto_c; ++y) {
    std::memcpy(g.u + int64_t(y) * g.paso_c, f.planos[1] + int64_t(y) * f.pasos[1], size_t(ancho_c));
    std::memcpy(g.v + int64_t(y) * g.paso_c, f.planos[2] + int64_t(y) * f.pasos[2], size_t(ancho_c));
  }
}

// --- The movie being played

struct Pelicula {
  uint32_t obj = 0;
  std::string ruta;
  DescodificadorWmv3 dec;
  bool preparada = false;
  bool desincronizado = true;  // FFmpeg waits for an I frame
  uint64_t fotogramas = 0, nativos = 0, rechazados = 0, avisos = 0;
  int peor_y = 0;
  int64_t desde_us = 0, us_juego = 0, us_nativo = 0;
  uint64_t n_juego = 0, n_nativo = 0;
};
std::mutex g_peli_m;
std::unique_ptr<Pelicula> g_peli;

void Resumen(Pelicula& p, int64_t ahora) {
  if (!p.desde_us) {
    p.desde_us = ahora;
    return;
  }
  if (ahora - p.desde_us < 5000000) {
    return;
  }
  const double s = double(ahora - p.desde_us) / 1e6;
  REXLOG_INFO("[video] WMV3 '{}': {:.1f} frames/s | game {} at {:.2f} ms | FFmpeg {} at {:.2f} ms", p.ruta,
              double(p.n_juego + p.n_nativo) / s, p.n_juego, p.n_juego ? double(p.us_juego) / double(p.n_juego) / 1000.0 : 0.0,
              p.n_nativo, p.n_nativo ? double(p.us_nativo) / double(p.n_nativo) / 1000.0 : 0.0);
  p.desde_us = ahora;
  p.n_juego = p.n_nativo = 0;
  p.us_juego = p.us_nativo = 0;
}

void Final(const Pelicula& p) {
  REXLOG_INFO("[video] WMV3 end of '{}': {} frames, {} by FFmpeg, {} refused; comparison: worst luma difference {}", p.ruta,
              p.fotogramas, p.nativos, p.rechazados, p.peor_y);
}

// With g_peli_m held.
Pelicula& PeliculaDe(const uint8_t* base, uint32_t obj) {
  if (g_peli && g_peli->obj == obj) {
    return *g_peli;
  }
  if (g_peli) {
    Final(*g_peli);
  }
  g_peli = std::make_unique<Pelicula>();
  Pelicula& p = *g_peli;
  p.obj = obj;
  {
    std::lock_guard<std::mutex> lock(g_ruta_m);
    p.ruta = g_ruta;
  }
  InfoWmv info;
  const bool info_ok = !p.ruta.empty() && video_wmv3::LeerInfoWmv(p.ruta, info);
  const bool con_b = info_ok && info.secuencia.size() >= 4 && ((info.secuencia[3] >> 4) & 7) != 0;
  const uint32_t perfil = Leer32(base, obj + kPerfil);
  const bool config_ok = (perfil == 6 || perfil == 7) && Leer32(base, obj + kFiltro) <= 1 && !con_b &&
                         Leer32(base, obj + kFuncionI) == kDescodificarI && Leer32(base, obj + kFuncionP) == kDescodificarP;
  p.preparada = info_ok && config_ok && p.dec.Abrir(info);
  const auto& s = info.secuencia;
  REXLOG_INFO("[video] WMV3: context {:08X}, '{}' {}x{}, sequence {:02X}{:02X}{:02X}{:02X}, loop filter {}, profile {}, "
              "I {:08X}, P {:08X}: FFmpeg {}",
              obj, p.ruta, info.ancho, info.alto, s.size() > 0 ? s[0] : 0, s.size() > 1 ? s[1] : 0, s.size() > 2 ? s[2] : 0,
              s.size() > 3 ? s[3] : 0, Leer32(base, obj + kFiltro), perfil, Leer32(base, obj + kFuncionI),
              Leer32(base, obj + kFuncionP), p.preparada ? "ready" : "not used");
  return p;
}

// The context as sub_881F93B0 (I) and sub_88182300 (P) leave it.
void DejarContexto(uint8_t* base, uint32_t obj, bool intra) {
  if (!intra) {
    const bool marca = Leer32(base, obj + kFiltro) != 0 || Leer32(base, obj + 14888) != 0 ||
                       Leer32(base, obj + 15260) != 0xFFFFFFFFu;
    Escribir32(base, obj + 15624, marca ? 1 : 0);
    Escribir32(base, obj + 15600, 1);
  }
  Escribir32(base, obj + 15628, 0);
}

bool Rechazar(Pelicula& p, bool intra, const char* motivo) {
  ++p.rechazados;
  p.desincronizado = true;
  if (p.avisos++ < 10) {
    REXLOG_WARN("[video] WMV3: frame {} ({}) of '{}' goes to the game's decoder: {}", p.fotogramas, intra ? "I" : "P", p.ruta,
                motivo);
  }
  return false;
}

// true if the frame is done, r3 holding the result.
bool Sustituir(PPCContext& ctx, uint8_t* base, Pelicula& p, Captura& c, bool intra) {
  if (p.desincronizado && !intra) {
    ++p.rechazados;
    return false;
  }
  const uint32_t obj = p.obj;
  if (c.quedan || Leer32(base, Leer32(base, obj + kLector) + 24) != 0) {
    CompletarFotograma(ctx, base, obj);
  }
  if (c.quedan || c.error || c.datos.empty()) {
    return Rechazar(p, intra, "incomplete compressed frame");
  }
  const int64_t antes = AhoraUs();
  Fotograma f;
  if (!p.dec.Descodificar(c.datos.data(), c.datos.size(), intra, f)) {
    return Rechazar(p, intra, "FFmpeg does not decode it");
  }
  Planos g;
  if (f.ancho != p.dec.ancho() || f.alto != p.dec.alto() || !PlanosDelJuego(base, obj, f.ancho, g)) {
    p.preparada = false;
    return Rechazar(p, intra, "the game's planes do not fit the video");
  }
  CopiarPlanos(f, g);
  DejarContexto(base, obj, intra);
  ctx.r3.u64 = 0;
  const int64_t despues = AhoraUs();
  p.desincronizado = false;
  ++p.fotogramas;
  ++p.nativos;
  ++p.n_nativo;
  p.us_nativo += despues - antes;
  Resumen(p, despues);
  return true;
}

void Comparar(uint8_t* base, Pelicula& p, const Captura& c, bool intra) {
  if (c.quedan || c.error || c.datos.empty() || (p.desincronizado && !intra)) {
    return;
  }
  Fotograma f;
  Planos g;
  if (!p.dec.Descodificar(c.datos.data(), c.datos.size(), intra, f) || !PlanosDelJuego(base, p.obj, f.ancho, g)) {
    p.desincronizado = true;
    return;
  }
  p.desincronizado = false;
  int peor = 0;
  for (int y = 0; y < f.alto; ++y) {
    const uint8_t* a = g.y + int64_t(y) * g.paso_y;
    const uint8_t* b = f.planos[0] + int64_t(y) * f.pasos[0];
    for (int x = 0; x < f.ancho; ++x) {
      peor = std::max(peor, std::abs(int(a[x]) - int(b[x])));
    }
  }
  p.peor_y = std::max(p.peor_y, peor);
  if (p.fotogramas % 90 == 1) {
    REXLOG_INFO("[video] comparison, frame {}: luma differs by up to {}", p.fotogramas - 1, peor);
  }
}

void LlamarAlJuego(PPCContext& ctx, uint8_t* base, bool intra) {
  if (intra) {
    __imp__sub_881F93B0(ctx, base);
  } else {
    __imp__sub_88182300(ctx, base);
  }
}

void Descodificar(PPCContext& ctx, uint8_t* base, bool intra) {
  g_ultimo_fotograma_us.store(AhoraUs(), std::memory_order_relaxed);
  if (!Activo()) {
    LlamarAlJuego(ctx, base, intra);
    return;
  }
  static const bool nativo = REXCVAR_GET(fh1_video_wmv3_nativo);
  static const bool comparar = REXCVAR_GET(fh1_video_wmv3_comparar);
  const uint32_t obj = ctx.r3.u32;
  std::lock_guard<std::mutex> lock(g_peli_m);
  Pelicula& p = PeliculaDe(base, obj);
  Captura* c = t_captura && t_captura->ctx == obj ? t_captura : nullptr;
  if (nativo && !comparar && p.preparada && c && Sustituir(ctx, base, p, *c, intra)) {
    return;
  }
  const int64_t antes = AhoraUs();
  LlamarAlJuego(ctx, base, intra);
  const int64_t despues = AhoraUs();
  ++p.fotogramas;
  ++p.n_juego;
  p.us_juego += despues - antes;
  if (comparar && p.preparada && c && ctx.r3.u32 == 0) {
    Comparar(base, p, *c, intra);
  }
  Resumen(p, despues);
}

}  // namespace
}  // namespace fh1::video_nativo

// The data function: collects the chunks while a frame is being gathered.
REX_HOOK_RAW(sub_88185458) {
  using namespace fh1::video_nativo;
  if (!t_captura || ctx.r3.u32 != Leer32(base, t_captura->ctx + kDatos)) {
    __imp__sub_88185458(ctx, base);
    return;
  }
  const uint32_t p_datos = ctx.r5.u32, p_bytes = ctx.r7.u32, p_quedan = ctx.r8.u32;
  __imp__sub_88185458(ctx, base);
  AnotarTrozo(base, p_datos, p_bytes, p_quedan);
}

// A frame: r3 is the decoder's wrapper, whose +736 is the context.
REX_HOOK_RAW(sub_88155498) {
  using namespace fh1::video_nativo;
  if (!Activo() || t_captura || !ctx.r3.u32) {
    __imp__sub_88155498(ctx, base);
    return;
  }
  std::unique_lock<std::mutex> lock(g_captura_m, std::try_to_lock);
  if (!lock.owns_lock()) {
    __imp__sub_88155498(ctx, base);
    return;
  }
  g_captura.ctx = Leer32(base, ctx.r3.u32 + 736);
  g_captura.quedan = false;
  g_captura.error = false;
  g_captura.datos.clear();
  t_captura = &g_captura;
  __imp__sub_88155498(ctx, base);
  t_captura = nullptr;
}

REX_HOOK_RAW(sub_881F93B0) { fh1::video_nativo::Descodificar(ctx, base, true); }
REX_HOOK_RAW(sub_88182300) { fh1::video_nativo::Descodificar(ctx, base, false); }

// A movie's context being prepared: if it is reused, FFmpeg starts again.
REX_HOOK_RAW(sub_8815BD48) {
  using namespace fh1::video_nativo;
  if (Activo()) {
    std::lock_guard<std::mutex> lock(g_peli_m);
    if (g_peli && g_peli->obj == ctx.r3.u32) {
      Final(*g_peli);
      g_peli.reset();
    }
  }
  __imp__sub_8815BD48(ctx, base);
}
