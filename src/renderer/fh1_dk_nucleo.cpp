// FH1-nx - deko3d renderer, the core. See fh1_dk_nucleo.h.

#include "fh1_dk_nucleo.h"

#include "fh1_dk_memoria_control.h"
#include "fh1_dk_trozo.h"

#include <rex/cvar.h>

#include <malloc.h>
#include <switch.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

REXCVAR_DEFINE_BOOL(fh1_dk_subida_con_cache, true, "FH1",
                    "The upload ring (vertices, indices, constants) in CPU-cached memory, flushed before each submit "
                    "(sa2-nx measured 5,251 MB/s of writes there against 2,506 uncached). False: uncached, as before")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_BOOL(fh1_dk_comandos_con_cache, true, "FH1",
                    "Command and pre-list memory in CPU-cached memory, flushed after dkCmdBufFinishList and before "
                    "submit (ignored under FH1_DEKO3D_DEPURAR where libdeko3dd requires uncached). False: uncached")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_INT32(fh1_dk_trozo_vacio_trabajos, 1800, "FH1",
                     "Works an image chunk of the image heap must be entirely free before it is given back to deko3d (30 works a "
                     "second). A chunk made again later is a 32 MB memalign (17 ms, and the heap's holes get taken by small "
                     "allocations): with dynamic resolution the old 150 (5 s) released and made chunks again at every few changes")
    .range(30, 1000000)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_INT32(fh1_dk_imagenes_max_mb, 736, "FH1",
                     "The most the image heap (render targets, resolved and game textures) may hold in chunks, in MB. Past it an "
                     "image is not made (the draw is skipped) instead of deko3d ending the process on an out of memory: the "
                     "console died making its 33rd chunk of 32 MB with 785 MB of images in use, 2026-11-19, and the veinte28 run again at 24 chunks (23 made)")
    .range(256, 2048)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

extern "C" char* fake_heap_end;  // libnx: the end of the heap newlib's sbrk grows towards (renut-nx's plume_deko3d.cpp reads it the same way)

namespace fh1::deko {
namespace {

// The room the heap has at its top for a new memory block: what sbrk can still give, O(1). deko3d makes its blocks with
// memalign in newlib's heap and ends the process when one does not fit (renut-nx's console had 577 MB free in 170,000 small
// pieces with no 32 MB one, and carved a region for its big blocks); this says how near that is.
// On the Switch 2 malloc is libounce's mimalloc: sbrk, fake_heap_end and mallinfo say nothing of its heap (all read 0, and
// no image was ever made: the first console run was a black screen, 2026-12-22).
uint64_t SitioEnElHeap() {
#if defined(__SWITCH2__)
  return heapGetFreeSize();
#else
  const char* const brk = static_cast<const char*>(sbrk(0));
  return fake_heap_end > brk ? uint64_t(fake_heap_end - brk) : 0;
#endif
}

FuncionRegistro g_escribir = nullptr;
void (*g_vaciar)() = nullptr;

constexpr uint32_t Alinear(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

// Command memory is given to the command buffer in pieces of this size: the first at the start of each work,
// the next ones as it asks (MasMemoriaDeComandos). The report shows the use per slot in these steps.
constexpr uint32_t kTrozoComandos = 64u << 10;
// The last bytes of each piece are not given to deko3d. A command buffer made with dkCmdBufCreate has no reserved
// words, so an entry point that reserves fewer words than it writes (dkCmdBufBindVtxBuffers in 0.5.0) writes past
// the end of the piece; when the next piece starts right there, the next command overwrites those words while the
// GPU still reads them as part of the previous piece. With this gap, such words land in memory nobody reuses.
constexpr uint32_t kHolguraComandos = 256;

// deko3d's messages. Only the debug library (libdeko3dd) calls this, for every check it makes: warnings with
// DkResult_Success, and errors, after which it traps. The error is logged readably and ends the process here.
void ManejarMensaje(void*, const char* contexto, DkResult resultado, const char* mensaje) {
  if (resultado != DkResult_Success) {
    Fatal("[dk] deko3d error in %s: result %d: %s", contexto ? contexto : "?", int(resultado),
          mensaje ? mensaje : "");
  }
  static int mensajes = 0;
  if (mensajes < 200) {
    Registro("[dk] deko3d %s: %s", contexto ? contexto : "?", mensaje ? mensaje : "");
  } else if (mensajes == 200) {
    Registro("[dk] deko3d: more messages; not logged");
  }
  ++mensajes;
}

void AnadirMemoriaDeComandos(void* nucleo, DkCmdBuf cual, size_t minimo) {
  static_cast<Nucleo*>(nucleo)->MasMemoriaDeComandos(cual, minimo);
}

}  // namespace

// ---- Log

void FijarRegistro(FuncionRegistro escribir, void (*vaciar)()) {
  g_escribir = escribir;
  g_vaciar = vaciar;
}

void Registro(const char* formato, ...) {
  char linea[1024];
  va_list args;
  va_start(args, formato);
  std::vsnprintf(linea, sizeof(linea), formato, args);
  va_end(args);
  if (g_escribir) {
    g_escribir(linea);
  } else {
    std::puts(linea);
  }
}

void VaciarRegistro() {
  if (g_vaciar) {
    g_vaciar();
  } else {
    std::fflush(stdout);
  }
}

void Fatal(const char* formato, ...) {
  char linea[1024];
  va_list args;
  va_start(args, formato);
  std::vsnprintf(linea, sizeof(linea), formato, args);
  va_end(args);
  Registro("%s", linea);
  VaciarRegistro();
  std::abort();
}

// ---- Device and queue

Dispositivo::~Dispositivo() { Destruir(); }

void Dispositivo::Crear(bool zcull) {
  Registro("[dk] creating the deko3d device (origin upper left, depth 0..1)");
  VaciarRegistro();
  DkDeviceMaker dm;
  dkDeviceMakerDefaults(&dm);
  dm.cbDebug = ManejarMensaje;
#if !defined(__SWITCH2__)
  // deko3d's own two functions, except inside a MemoriaControl::Uso. drako3d keeps its own.
  dm.cbAlloc = [](void*, size_t alineacion, size_t bytes, void** salida) {
    *salida = MemoriaControl::Pedir(alineacion, bytes);
    return *salida ? DkResult_Success : DkResult_OutOfMemory;
  };
  dm.cbFree = [](void*, void* memoria) { MemoriaControl::Soltar(memoria); };
#endif
  dm.flags = DkDeviceFlags_OriginUpperLeft | DkDeviceFlags_DepthZeroToOne;
  dispositivo_ = dkDeviceCreate(&dm);

  DkQueueMaker qm;
  dkQueueMakerDefaults(&qm, dispositivo_);
  qm.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio |
             (zcull ? DkQueueFlags_EnableZcull : DkQueueFlags_DisableZcull);
  qm.commandMemorySize = 1u << 20;
  qm.flushThreshold = qm.commandMemorySize / 8;
  Registro("[dk] creating the queue: graphics, ZCULL %s", zcull ? "on" : "off");
  VaciarRegistro();
  cola_ = dkQueueCreate(&qm);
}

void Dispositivo::Destruir() {
  if (!dispositivo_) {
    return;
  }
  if (cola_) {
    std::lock_guard<std::mutex> cerrojo(candado_);
    if (!dkQueueIsInErrorState(cola_)) {
      dkQueueWaitIdle(cola_);
    }
    dkQueueDestroy(cola_);
    cola_ = nullptr;
  }
  dkDeviceDestroy(dispositivo_);
  dispositivo_ = nullptr;
}

DkMemBlock Dispositivo::CrearBloque(uint32_t bytes, uint32_t flags, const char* nombre, void* memoria) {
  const uint64_t t0 = AhoraNs();
  bytes = Alinear(bytes, DK_MEMBLOCK_ALIGNMENT);
  std::lock_guard<std::mutex> cerrojo(creaciones_);
  Registro("[dk] creating a memory block: %s, %u KiB (flags 0x%X)", nombre, bytes >> 10, flags);
  VaciarRegistro();  // a failed creation ends the process inside deko3d
  DkMemBlockMaker m;
  dkMemBlockMakerDefaults(&m, dispositivo_, bytes);
  m.flags = flags;
  m.storage = memoria;
  const DkMemBlock bloque = dkMemBlockCreate(&m);
  // A log that ends on "creating" without this line is a failed creation (deko3d ends the process then).
  Registro("[dk] created: %s%s", nombre, bloque ? "" : " (FAILED)");
  VaciarRegistro();
  bloques_creados_.fetch_add(1, std::memory_order_relaxed);
  ns_creando_bloques_.fetch_add(AhoraNs() - t0, std::memory_order_relaxed);
  return bloque;
}

void Dispositivo::DestruirBloque(DkMemBlock bloque) {
  if (bloque) {
    std::lock_guard<std::mutex> cerrojo(creaciones_);
    dkMemBlockDestroy(bloque);
  }
}

DkSwapchain Dispositivo::CrearCadena(NWindow* ventana, const DkImage* const imagenes[], uint32_t cuantas) {
  std::lock_guard<std::mutex> cerrojo(creaciones_);
  VaciarRegistro();
  DkSwapchainMaker sm;
  dkSwapchainMakerDefaults(&sm, dispositivo_, ventana ? ventana : nwindowGetDefault(), imagenes, cuantas);
  return dkSwapchainCreate(&sm);
}

void Dispositivo::DestruirCadena(DkSwapchain cadena) {
  if (cadena) {
    std::lock_guard<std::mutex> cerrojo(creaciones_);
    dkSwapchainDestroy(cadena);
  }
}

void Dispositivo::ComprobarCola(const char* antes_de) const {
  if (dkQueueIsInErrorState(cola_)) {
    Fatal("[dk] the deko3d queue is in an error state (a GPU fault) before %s", antes_de);
  }
}

void Dispositivo::Enviar(DkCmdList lista, const char* que) {
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola(que);
  dkQueueSubmitCommands(cola_, lista);
  dkQueueFlush(cola_);
}

void Dispositivo::Enviar(DkCmdList primera, DkCmdList segunda, const char* que) {
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola(que);
  dkQueueSubmitCommands(cola_, primera);
  dkQueueSubmitCommands(cola_, segunda);
  dkQueueFlush(cola_);
}

void Dispositivo::EsperarInactiva() {
  const uint64_t t0 = AhoraNs();
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola("waiting for the GPU");
  dkQueueWaitIdle(cola_);
  esperas_inactiva_.fetch_add(1, std::memory_order_relaxed);
  ns_espera_inactiva_.fetch_add(AhoraNs() - t0, std::memory_order_relaxed);
}

int Dispositivo::Adquirir(DkSwapchain cadena) {
#if defined(__SWITCH2__)
  // drako3d hands images out through VI2, and its acquire changes the state its present uses: one lock for both.
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola("acquiring a swapchain image");
  return dkQueueAcquireImage(cola_, cadena);
#else
  // The acquire may wait for the window to give an image back: without the queue lock, so the ring thread can keep
  // submitting; only the GPU wait for that image goes into the queue.
  int imagen = 0;
  DkFence valla;
  dkSwapchainAcquireImage(cadena, &imagen, &valla);
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola("waiting for a swapchain image");
  dkQueueWaitFence(cola_, &valla);
  return imagen;
#endif
}

void Dispositivo::Presentar(DkSwapchain cadena, int imagen) {
  std::lock_guard<std::mutex> cerrojo(candado_);
  ComprobarCola("presenting");
  dkQueuePresentImage(cola_, cadena, imagen);
}

// ---- One recording thread's command buffer and memory

Nucleo::~Nucleo() { Destruir(); }

DkMemBlock Nucleo::CrearBloque(uint32_t bytes, uint32_t flags, const char* nombre) {
  return disp_->CrearBloque(bytes, flags, nombre);
}

void Nucleo::Crear(Dispositivo& disp, const ConfigNucleo& config) {
  disp_ = &disp;
  config_ = config;
  config_.ranuras = std::max<uint32_t>(config_.ranuras, 1);
  config_.kb_comandos = std::max<uint32_t>(Alinear(config_.kb_comandos, kTrozoComandos >> 10), kTrozoComandos >> 10);

  DkCmdBufMaker cm;
  dkCmdBufMakerDefaults(&cm, dispositivo());
  cm.userData = this;
  cm.cbAddMem = AnadirMemoriaDeComandos;
  comandos_ = dkCmdBufCreate(&cm);
  if (config_.kb_previos) {
    config_.kb_previos = std::max<uint32_t>(Alinear(config_.kb_previos, kTrozoComandos >> 10), kTrozoComandos >> 10);
    previos_ = dkCmdBufCreate(&cm);
  }

  constexpr uint32_t kSinCacheCpu = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
  constexpr uint32_t kConCacheCpu = DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
#ifdef FH1_DEKO3D_DEPURAR
  comandos_con_cache_ = false;
#else
  comandos_con_cache_ = REXCVAR_GET(fh1_dk_comandos_con_cache);
#endif
  const uint32_t flags_comandos = comandos_con_cache_ ? kConCacheCpu : kSinCacheCpu;
  const uint32_t n = config_.ranuras;
  memoria_comandos_ = CrearBloque(n * (config_.kb_comandos << 10), flags_comandos, "command memory (per slot)");
  if (previos_) {
    memoria_previos_ =
        CrearBloque(n * (config_.kb_previos << 10), flags_comandos, "pre-list memory (per slot)");
  }
  subida_con_cache_ = REXCVAR_GET(fh1_dk_subida_con_cache);
  subida_ = CrearBloque(n * (config_.mb_subida << 20),
                        subida_con_cache_ ? kConCacheCpu : kSinCacheCpu,
                        "upload ring (per slot)");
  subida_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(subida_));
  subida_gpu_ = dkMemBlockGetGpuAddr(subida_);
  codigo_ = CrearBloque(config_.mb_codigo << 20, kSinCacheCpu | DkMemBlockFlags_Code, "shader code");
  estadisticas_.bytes_codigo_total = uint64_t(config_.mb_codigo) << 20;
  descriptores_ = CrearBloque((config_.descriptores_imagen + config_.descriptores_sampler) * 32, kSinCacheCpu,
                              "image and sampler descriptors");
  consultas_ = CrearBloque(config_.kb_consultas << 10, kSinCacheCpu, "GPU queries");
  consultas_cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(consultas_));
  consultas_gpu_ = dkMemBlockGetGpuAddr(consultas_);
  std::memset(consultas_cpu_, 0, config_.kb_consultas << 10);
  ranuras_.assign(n, Ranura{});
  AnadirTrozo(config_.mb_trozo_imagenes << 20);  // (the first chunk is never released)
  // Pre-allocate the main renderer's baseline image working set at startup so mid-race 32 MiB
  // dkMemBlockCreate + log-flush stalls (12-21 ms each in fps_race_075.log, causing up to 112 ms hitches)
  // do not happen during gameplay.
  trozos_conservados_ = 1;
  if (config_.mb_trozo_imagenes >= 32) {
    // 19 chunks = 608 MiB: 8 RT/resolve chunks (256 MiB) + 11 texture chunks (352 MiB), covering both the
    // 336 MiB texture soft-eviction watermark and the 736 - 128 = 608 MiB image-heap soft-eviction watermark.
    const uint32_t max_por_limite =
        uint32_t(std::max<int32_t>(REXCVAR_GET(fh1_dk_imagenes_max_mb), 256)) / config_.mb_trozo_imagenes;
    const uint32_t kTrozosIniciales = std::min<uint32_t>(19u, std::max<uint32_t>(1u, max_por_limite));
    constexpr uint64_t kMargenHeap = uint64_t(512) << 20;
    for (uint32_t i = 1; i < kTrozosIniciales; ++i) {
      if (SitioEnElHeap() < (uint64_t(config_.mb_trozo_imagenes) << 20) + kMargenHeap) {
        break;
      }
      if (!AnadirTrozo(config_.mb_trozo_imagenes << 20)) {
        break;
      }
    }
    // 256 MiB: the targets and resolved textures took 165 to 251 MB in a 48 minute drive.
    trozos_destinos_ = trozos_.size() > 8 ? 8 : trozos_.size() / 2;
    trozos_conservados_ = trozos_.size();
  }
  Registro("[dk] core ready: %u slots; per slot %u MiB of upload, %u KiB of commands and %u KiB of pre-list; "
           "%u MiB of code; %zu image chunks preallocated",
           n, config_.mb_subida, config_.kb_comandos, previos_ ? config_.kb_previos : 0, config_.mb_codigo,
           trozos_.size());
}

void Nucleo::Destruir() {
  if (!disp_) {
    return;
  }
  disp_->EsperarInactiva();
  if (comandos_) {
    dkCmdBufDestroy(comandos_);
  }
  if (previos_) {
    dkCmdBufDestroy(previos_);
  }
  for (Ranura& r : ranuras_) {
    for (MemoriaRanura* m : {&r.comandos, &r.previos}) {
      for (auto& [bloque, bytes] : m->desborde) {
        disp_->DestruirBloque(bloque);
      }
    }
  }
  ranuras_.clear();
  for (Trozo& t : trozos_) {
    disp_->DestruirBloque(t.bloque);  // (null for a released chunk)
    std::free(t.memoria);
  }
  trozos_.clear();
  trozos_destinos_ = 0;
  trozos_conservados_ = 1;
  reintento_trozo_ = 0;
  for (DkMemBlock b : bloques_lectura_) {
    disp_->DestruirBloque(b);
  }
  bloques_lectura_.clear();
  for (DkMemBlock b : {memoria_comandos_, memoria_previos_, subida_, codigo_, descriptores_, consultas_}) {
    if (b) {
      disp_->DestruirBloque(b);
    }
  }
  disp_ = nullptr;
  comandos_ = previos_ = nullptr;
  memoria_comandos_ = memoria_previos_ = subida_ = codigo_ = descriptores_ = consultas_ = nullptr;
}

// ---- Work slots

void Nucleo::EsperarValla(Ranura& r, uint32_t ranura, uint64_t trabajo) {
  for (int espera = 1;; ++espera) {
    if (dkFenceWait(&r.valla, 2'000'000'000ll) == DkResult_Success) {
      return;
    }
    disp_->ComprobarCola("waiting for a slot's fence");
    Registro("[dk] work %llu: the GPU has not finished slot %u's work after %d s",
             static_cast<unsigned long long>(trabajo), ranura, espera * 2);
    VaciarRegistro();
    if (config_.s_cuelgue && uint32_t(espera) * 2 >= config_.s_cuelgue) {
      if (config_.al_colgarse) {
        config_.al_colgarse();
      }
      Fatal("[dk] the GPU looks hung: slot %u's work has not finished after %d s", ranura, espera * 2);
    }
  }
}

void Nucleo::VolcarComandos(uint64_t trabajo, uint32_t palabras) const {
  const uint32_t ranura = uint32_t(trabajo % config_.ranuras);
  const Ranura& r = ranuras_[ranura];
  struct Parte {
    const char* nombre;
    DkMemBlock bloque;
    uint32_t rebanada;
    const MemoriaRanura& m;
  };
  const Parte partes[2] = {{"pre-list", memoria_previos_, config_.kb_previos << 10, r.previos},
                           {"commands", memoria_comandos_, config_.kb_comandos << 10, r.comandos}};
  for (const Parte& p : partes) {
    if (!p.bloque) {
      continue;
    }
    const uint32_t offset = ranura * p.rebanada;
    const auto* w = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(dkMemBlockGetCpuAddr(p.bloque)) +
                                                      offset);
    Registro("[dk] work %llu, slot %u, %s: GPU address %010llX, %u bytes of the slice given, %zu overflow blocks; "
             "first %u words:",
             static_cast<unsigned long long>(trabajo), ranura, p.nombre,
             static_cast<unsigned long long>(dkMemBlockGetGpuAddr(p.bloque) + offset), p.m.usados, p.m.desborde_usado,
             palabras);
    for (uint32_t i = 0; i < palabras; i += 8) {
      Registro("[dk]   %04X: %08X %08X %08X %08X %08X %08X %08X %08X", i, w[i], w[i + 1], w[i + 2], w[i + 3],
               w[i + 4], w[i + 5], w[i + 6], w[i + 7]);
    }
  }
  VaciarRegistro();
}

void Nucleo::EmpezarTrabajo(uint64_t trabajo) {
  ranura_ = uint32_t(trabajo % config_.ranuras);
  trabajo_actual_ = trabajo;
  Ranura& r = ranuras_[ranura_];
  if (r.vallada) {
    const uint64_t antes = AhoraNs();
    EsperarValla(r, ranura_, trabajo);
    ns_esperando_valla_ += AhoraNs() - antes;
  }
  for (const BloqueImagen& b : r.por_liberar) {
    DevolverAlTrozo(trozos_[size_t(b.trozo)], b.offset, b.bytes);
  }
  r.por_liberar.clear();
  SoltarTrozosVacios();
  r.subida_usada = 0;
  r.subida_publicada = 0;
  // dkCmdBufClear rewinds to the start of the last piece of memory given (deko3d 0.5.0), which belongs to another
  // slot: the slot's first piece is given again explicitly, as deko_examples' CCmdMemRing does.
  dkCmdBufClear(comandos_);
  dkCmdBufAddMemory(comandos_, memoria_comandos_, ranura_ * (config_.kb_comandos << 10),
                    kTrozoComandos - kHolguraComandos);
  r.comandos.usados = kTrozoComandos;
  r.comandos.publicados = 0;
  r.comandos.ultimo_inicio = 0;
  r.comandos.desborde_usado = 0;
  r.comandos.desborde_publicado = 0;
  if (previos_) {
    dkCmdBufClear(previos_);
    dkCmdBufAddMemory(previos_, memoria_previos_, ranura_ * (config_.kb_previos << 10),
                      kTrozoComandos - kHolguraComandos);
    r.previos.usados = kTrozoComandos;
    r.previos.publicados = 0;
    r.previos.ultimo_inicio = 0;
    r.previos.desborde_usado = 0;
    r.previos.desborde_publicado = 0;
  }
  previos_usados_ = false;
  comandos_este_trabajo_ = kTrozoComandos;
  abierto_ = true;
}

void Nucleo::MasMemoriaDeComandos(DkCmdBuf cual, size_t minimo) {
  Ranura& r = ranuras_[ranura_];
  const bool previa = cual == previos_ && previos_;
  MemoriaRanura& m = previa ? r.previos : r.comandos;
  DkMemBlock memoria = previa ? memoria_previos_ : memoria_comandos_;
  // Every piece keeps kHolguraComandos at its end that deko3d is not told about.
  const uint32_t quiero =
      Alinear(uint32_t(std::max<size_t>(minimo + kHolguraComandos, kTrozoComandos)), DK_MEMBLOCK_ALIGNMENT);
  const uint32_t rebanada = (previa ? config_.kb_previos : config_.kb_comandos) << 10;
  if (m.usados + quiero <= rebanada) {
    dkCmdBufAddMemory(cual, memoria, ranura_ * rebanada + m.usados, quiero - kHolguraComandos);
    m.ultimo_inicio = m.usados;
    m.usados += quiero;
    comandos_este_trabajo_ += quiero;
    return;
  }
  if (m.desborde_usado == 0) {
    ++estadisticas_.desbordes_comandos;
  }
  while (m.desborde_usado < m.desborde.size()) {
    const auto [bloque, bytes] = m.desborde[m.desborde_usado++];
    if (bytes >= quiero) {
      dkCmdBufAddMemory(cual, bloque, 0, bytes - kHolguraComandos);
      comandos_este_trabajo_ += bytes;
      return;
    }
  }
  const uint32_t bytes = std::max<uint32_t>(quiero, 1u << 20);
  const uint32_t flags_bloque =
      comandos_con_cache_ ? uint32_t(DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached)
                          : uint32_t(DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
  DkMemBlock bloque = CrearBloque(bytes, flags_bloque,
                                  previa ? "overflow pre-list" : "overflow command memory");
  m.desborde.push_back({bloque, bytes});
  m.desborde_usado = m.desborde.size();
  dkCmdBufAddMemory(cual, bloque, 0, bytes - kHolguraComandos);
  comandos_este_trabajo_ += bytes;
}

DkCmdList Nucleo::CerrarPrevios() {
  if (!previos_ || !previos_usados_) {
    return 0;
  }
  // Uploads (copy engine), descriptor writes and code are done and visible before comandos() runs
  dkCmdBufBarrier(previos_, DkBarrier_Full,
                  DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Shader);
  if (config_.al_cerrar_previos) {
    config_.al_cerrar_previos(previos_);
  }
  previos_usados_ = false;
  return dkCmdBufFinishList(previos_);
}

// What this slot's commands read and the CPU cache still holds, before the GPU can see those commands. A line shared
// with the next reservation is flushed again next time, since each range starts where the last one ended.
void Nucleo::PublicarSubida() {
  Ranura& r = ranuras_[ranura_];
  if (!subida_con_cache_ || r.subida_usada == r.subida_publicada) {
    return;
  }
  dkMemBlockFlushCpuCache(subida_, ranura_ * (config_.mb_subida << 20) + r.subida_publicada,
                          r.subida_usada - r.subida_publicada);
  r.subida_publicada = r.subida_usada;
}

void Nucleo::PublicarComandos(bool incluir_previos) {
  if (!comandos_con_cache_) {
    return;
  }
  Ranura& r = ranuras_[ranura_];
  auto vaciar = [this](DkMemBlock bloque, uint32_t rebanada, MemoriaRanura& m) {
    if (m.usados > m.publicados) {
      dkMemBlockFlushCpuCache(bloque, ranura_ * rebanada + m.publicados, m.usados - m.publicados);
      m.publicados = (m.desborde_usado == 0) ? m.ultimo_inicio : m.usados;
    }
    for (size_t i = m.desborde_publicado; i < m.desborde_usado; ++i) {
      dkMemBlockFlushCpuCache(m.desborde[i].first, 0, m.desborde[i].second);
    }
    if (m.desborde_usado > 0) {
      m.desborde_publicado = m.desborde_usado - 1;
    }
  };
  vaciar(memoria_comandos_, config_.kb_comandos << 10, r.comandos);
  if (incluir_previos && memoria_previos_) {
    vaciar(memoria_previos_, config_.kb_previos << 10, r.previos);
  }
}

void Nucleo::TerminarTrabajo() {
  Ranura& r = ranuras_[ranura_];
  PublicarSubida();
  const DkCmdList previa = CerrarPrevios();
  dkCmdBufSignalFence(comandos_, &r.valla, true);
  r.vallada = true;
  const DkCmdList lista = dkCmdBufFinishList(comandos_);
  PublicarComandos(previa != 0);
  if (previa) {
    disp_->Enviar(previa, lista, "submitting a work");
  } else {
    disp_->Enviar(lista, "submitting a work");
  }
  abierto_ = false;
  ++estadisticas_.trabajos;
  if (config_.esperar_cada_trabajo) {
    EsperarValla(r, ranura_, trabajo_actual_);
  }
  estadisticas_.bytes_subida += r.subida_usada;
  estadisticas_.bytes_comandos_max = std::max(estadisticas_.bytes_comandos_max, comandos_este_trabajo_);
}

void Nucleo::EnviarParcial() {
  PublicarSubida();
  const DkCmdList previa = CerrarPrevios();
  const DkCmdList lista = dkCmdBufFinishList(comandos_);
  PublicarComandos(previa != 0);
  if (previa) {
    disp_->Enviar(previa, lista, "a partial submit");
  } else {
    disp_->Enviar(lista, "a partial submit");
  }
}

bool Nucleo::TrabajoTerminado(uint64_t trabajo) {
  Ranura& r = ranuras_[trabajo % config_.ranuras];
  return !r.vallada || dkFenceWait(&r.valla, 0) == DkResult_Success;
}

Subida Nucleo::Reservar(uint32_t bytes, uint32_t alineacion) {
  Ranura& r = ranuras_[ranura_];
  const uint32_t rebanada = config_.mb_subida << 20;
  const uint32_t offset = Alinear(r.subida_usada, std::max<uint32_t>(alineacion, 4));
  if (!abierto_ || uint64_t(offset) + bytes > rebanada) {
    if (estadisticas_.subida_llena++ < 20) {
      Registro("[dk] upload: %u bytes do not fit in slot %u (%u of %u MiB used)%s", bytes, ranura_,
               r.subida_usada >> 20, config_.mb_subida, abierto_ ? "" : " (outside a work)");
    }
    return {};
  }
  r.subida_usada = offset + bytes;
  const uint32_t at = ranura_ * rebanada + offset;
  return {subida_cpu_ + at, subida_gpu_ + at};
}

uint32_t Nucleo::SubidaLibre() const {
  if (!abierto_) {
    return 0;
  }
  const uint32_t rebanada = config_.mb_subida << 20;
  const uint32_t usada = ranuras_[ranura_].subida_usada;
  return usada < rebanada ? rebanada - usada : 0;
}

DkMemBlock Nucleo::CrearBloqueLectura(uint32_t bytes, const char* nombre) {
  DkMemBlock b = CrearBloque(bytes, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached, nombre);
  bloques_lectura_.push_back(b);
  return b;
}

// ---- Image heap: first fit in chunks, frees delayed until the slot's fence

void Nucleo::RecontarTrozos() {
  estadisticas_.trozos_imagenes = 0;
  for (const Trozo& c : trozos_) {
    estadisticas_.trozos_imagenes += c.bloque != nullptr;
  }
}

uint64_t Nucleo::SitioEnElHeapBytes() { return SitioEnElHeap(); }

uint64_t Nucleo::HolguraImagenes() const {
  uint64_t maximo = uint64_t(REXCVAR_GET(fh1_dk_imagenes_max_mb)) << 20;
  if (reintento_trozo_) {  // the process heap ended before the cap: only the chunks there are count
    maximo = 0;
    for (const Trozo& t : trozos_) {
      maximo += t.bloque ? t.bytes : 0;
    }
  }
  return maximo > estadisticas_.bytes_imagenes ? maximo - estadisticas_.bytes_imagenes : 0;
}

bool Nucleo::AnadirTrozo(uint32_t bytes) {
  bytes = Alinear(bytes, DK_MEMBLOCK_ALIGNMENT);
  static const uint64_t maximo = uint64_t(REXCVAR_GET(fh1_dk_imagenes_max_mb)) << 20;
  uint64_t en_trozos = 0;
  size_t sitio = trozos_.size();
  for (size_t i = 0; i < trozos_.size(); ++i) {
    if (trozos_[i].bloque) {
      en_trozos += trozos_[i].bytes;
    } else if (sitio == trozos_.size()) {
      sitio = i;  // a released chunk's place
    }
  }
  if (en_trozos + bytes > maximo) {
    static bool avisado = false;
    if (!avisado) {
      avisado = true;
      Registro("[dk] the image heap is at its limit (%llu MB in chunks, %u KiB more asked, fh1_dk_imagenes_max_mb %llu): "
               "images are not made past it",
               (unsigned long long)(en_trozos >> 20), bytes >> 10, (unsigned long long)(maximo >> 20));
    }
    return false;
  }
  if (trabajo_actual_ < reintento_trozo_ && bytes >= reintento_bytes_) {
    return false;
  }
  // deko3d ends the process when its own memalign finds no room, so the chunk's memory is taken here and given to it: no
  // piece long enough, or too little left for the CPU side, and the creation fails softly (the caller skips the draw).
  const uint64_t sitio_heap = SitioEnElHeap();
#if defined(__SWITCH2__)
  // The allocator itself says whether the block fits with 64 MB over for the CPU side: mallinfo and sbrk read 0 there.
  void* prueba = std::aligned_alloc(DK_MEMBLOCK_ALIGNMENT, size_t(bytes) + (size_t(64) << 20));
  asm volatile("" : "+r"(prueba));  // GCC removes an allocation that is only freed, and takes it as made
  std::free(prueba);
  const bool cabe = prueba != nullptr;
  Registro("[dk] heap before image chunk %zu (%u KiB): %llu MB free of %llu%s", sitio, bytes >> 10,
           (unsigned long long)(sitio_heap >> 20), (unsigned long long)(heapGetTotalSize() >> 20),
           cabe ? "" : ", in pieces too small");
#else
  bool cabe = true;
  if (sitio_heap < uint64_t(bytes) + (uint64_t(64) << 20)) {
    const struct mallinfo mi = mallinfo();  // under malloc's lock (a few ms): only when the top is nearly gone
    const uint64_t libre_malloc = uint64_t(mi.fordblks);
    Registro("[dk] heap before image chunk %zu (%u KiB): %llu MB at the top, %llu MB free in malloc's pieces (largest unknown)", sitio,
             bytes >> 10, (unsigned long long)(sitio_heap >> 20), (unsigned long long)(libre_malloc >> 20));
    cabe = sitio_heap + libre_malloc >= uint64_t(bytes) + (uint64_t(24) << 20);
  } else {
    Registro("[dk] heap before image chunk %zu: %llu MB at the top", sitio, (unsigned long long)(sitio_heap >> 20));
  }
#endif
  Trozo t;
  t.memoria = cabe ? memalign(DK_MEMBLOCK_ALIGNMENT, bytes) : nullptr;
  if (!t.memoria) {
    static bool avisado_heap = false;
    if (!avisado_heap) {
      avisado_heap = true;
      Registro("[dk] the heap has no room for image chunk %zu: images are not made (soft failure, no abort)", sitio);
    }
    reintento_trozo_ = trabajo_actual_ + 30;
    reintento_bytes_ = bytes;
    return false;
  }
  reintento_trozo_ = 0;
  char nombre[48];
  std::snprintf(nombre, sizeof(nombre), "image chunk %zu", sitio);
  t.bloque = disp_->CrearBloque(bytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, nombre, t.memoria);
  t.bytes = bytes;
  t.max_libre = bytes;
  t.libres.push_back({0, bytes});
  if (sitio == trozos_.size()) {
    trozos_.push_back(std::move(t));
  } else {
    trozos_[sitio] = std::move(t);
  }
  RecontarTrozos();
  return true;
}

void Nucleo::SoltarTrozosVacios() {
  static const uint32_t kTrabajosVacio = uint32_t(REXCVAR_GET(fh1_dk_trozo_vacio_trabajos));
  // Retain baseline pre-allocated chunks so they are not released and re-allocated mid-race.
  const size_t min_conservados = std::max<size_t>(1, trozos_conservados_);
  for (size_t i = min_conservados; i < trozos_.size(); ++i) {
    Trozo& t = trozos_[i];
    if (!t.bloque) {
      continue;
    }
    if (!trozo::Vacio(t.libres, t.bytes)) {
      t.vacio = 0;
      continue;
    }
    if (++t.vacio < kTrabajosVacio) {
      continue;
    }
    Registro("[dk] releasing image chunk %zu (%u KiB, entirely free for %u works)", i, t.bytes >> 10, t.vacio);
    disp_->DestruirBloque(t.bloque);
    std::free(t.memoria);
    reintento_trozo_ = 0;
    t.memoria = nullptr;
    t.bloque = nullptr;
    t.max_libre = 0;
    t.libres.clear();
    t.vacio = 0;
    RecontarTrozos();
  }
}

void Nucleo::DevolverAlTrozo(Trozo& t, uint32_t offset, uint32_t bytes) {
  const uint32_t tam = trozo::Devolver(t.libres, offset, bytes);
  if (tam > t.max_libre) {
    t.max_libre = tam;
  }
}

BloqueImagen Nucleo::ReservarImagen(uint32_t bytes, uint32_t alineacion, bool destino) {
  alineacion = std::max<uint32_t>(alineacion, 256);
  bytes = Alinear(bytes, 256);
  const auto buscar = [&](size_t desde) -> BloqueImagen {
    for (size_t i = desde; i < trozos_.size(); ++i) {
      Trozo& t = trozos_[i];
      if (!t.bloque || t.max_libre < bytes) {
        continue;
      }
      uint32_t at = 0;
      if (trozo::Tomar(t.libres, bytes, alineacion, at, &t.max_libre)) {
        estadisticas_.bytes_imagenes += bytes;
        t.vacio = 0;
        return {t.bloque, at, bytes, int32_t(i)};
      }
    }
    return {};
  };
  const size_t desde = destino ? 0 : trozos_destinos_;
  BloqueImagen b = buscar(desde);
  if (!b &&
      AnadirTrozo(std::max(config_.mb_trozo_imagenes << 20, Alinear(bytes + alineacion, DK_MEMBLOCK_ALIGNMENT)))) {
    b = buscar(desde);
  }
  if (!b && desde) {
    b = buscar(0);  // no new chunk: a texture takes the targets' room rather than not being made
  }
  return b;  // empty with no room: the image is not made (the caller checks)
}

void Nucleo::LiberarImagenLuego(const BloqueImagen& bloque) {
  if (bloque.trozo < 0) {
    return;
  }
  estadisticas_.bytes_imagenes -= bloque.bytes;
  ranuras_[ranura_].por_liberar.push_back(bloque);
}

// ---- Shader code

bool Nucleo::CargarShader(DkShader& shader, std::span<const uint8_t> dksh, const char* nombre) {
  // The DKSH header (uam's dksh.h): the control section, which starts with this header and stays in CPU memory,
  // is followed by the code, which goes to code memory.
  struct Cabecera {
    uint32_t magia, bytes_cabecera, bytes_control, bytes_codigo, programas_offset, programas;
  } c;
  if (dksh.size() < sizeof(c)) {
    Registro("[dk] shader %s: %zu bytes, not a DKSH", nombre, dksh.size());
    return false;
  }
  std::memcpy(&c, dksh.data(), sizeof(c));
  if (c.magia != 0x48534B44u || c.programas != 1 || uint64_t(c.bytes_control) + c.bytes_codigo > dksh.size()) {
    Registro("[dk] shader %s: not a one-program DKSH (magic 0x%08X, %u programs)", nombre, c.magia,
             c.programas);
    return false;
  }
  const uint32_t at = Alinear(codigo_usado_, DK_SHADER_CODE_ALIGNMENT);
  if (uint64_t(at) + c.bytes_codigo > (config_.mb_codigo << 20) - DK_SHADER_CODE_UNUSABLE_SIZE) {
    Registro("[dk] code memory full: %s (%u bytes) not loaded", nombre, c.bytes_codigo);
    return false;
  }
  std::memcpy(static_cast<uint8_t*>(dkMemBlockGetCpuAddr(codigo_)) + at, dksh.data() + c.bytes_control,
              c.bytes_codigo);
  DkShaderMaker m;
  dkShaderMakerDefaults(&m, codigo_, at);
  m.control = dksh.data();
  m.programId = 0;
  dkShaderInitialize(&shader, &m);
  if (!dkShaderIsValid(&shader)) {
    Registro("[dk] shader %s: deko3d does not accept it", nombre);
    return false;
  }
  codigo_usado_ = at + c.bytes_codigo;
  estadisticas_.bytes_codigo = codigo_usado_;
  if (!codigo_aviso_ && uint64_t(codigo_usado_) * 100 >= estadisticas_.bytes_codigo_total * 85) {
    codigo_aviso_ = true;  // specialised variants (booleans, vertex constants) load beside the generic ones
    Registro("[dk] shader code memory 85 %% used (%u of %u KB): past it a shader is not loaded and its draws are lost",
             codigo_usado_ >> 10, uint32_t(estadisticas_.bytes_codigo_total >> 10));
  }
  codigo_nuevo_ = true;
  return true;
}

void Nucleo::InvalidarCodigoSiHaceFalta() {
  if (codigo_nuevo_) {
    dkCmdBufBarrier(comandos_, DkBarrier_None, DkInvalidateFlags_Shader);
    codigo_nuevo_ = false;
  }
}

DkGpuAddr Nucleo::DescriptoresImagen() const { return dkMemBlockGetGpuAddr(descriptores_); }
DkGpuAddr Nucleo::DescriptoresSampler() const {
  return dkMemBlockGetGpuAddr(descriptores_) + DkGpuAddr(config_.descriptores_imagen) * 32;
}
void Nucleo::BindDescriptores() {
  dkCmdBufBindImageDescriptorSet(comandos_, DescriptoresImagen(), config_.descriptores_imagen);
  dkCmdBufBindSamplerDescriptorSet(comandos_, DescriptoresSampler(), config_.descriptores_sampler);
}

EstadisticasNucleo Nucleo::TomarEstadisticas() {
  const EstadisticasNucleo e = estadisticas_;
  estadisticas_.trabajos = estadisticas_.bytes_subida = estadisticas_.subida_llena = 0;
  estadisticas_.bytes_comandos_max = estadisticas_.desbordes_comandos = 0;
  return e;
}

// ---- Images

void ArreglarTamanoDeTesela(DkImageLayoutMaker& m, uint32_t filas) {
  if (m.flags & (DkImageFlags_PitchLinear | DkImageFlags_CustomTileSize | DkImageFlags_UsageVideo)) {
    return;
  }
  if (m.type == DkImageType_1D || m.type == DkImageType_1DArray || m.type == DkImageType_3D ||
      m.type == DkImageType_Buffer) {
    return;  // 3D: deko3d never shrinks the depth tile at level 0
  }
  if ((m.type == DkImageType_2DMS || m.type == DkImageType_2DMSArray) &&
      (m.msMode == DkMsMode_4x || m.msMode == DkMsMode_8x)) {
    filas *= 2;  // the multisampled height
  }
  // deko3d's choice (pickTileSize of 1.5 times the height in 8-row GOBs) ...
  const uint32_t gobs = (filas + filas / 2 + 7) / 8;
  const uint32_t tesela = gobs >= 16 ? 4 : gobs >= 8 ? 3 : gobs >= 4 ? 2 : gobs >= 2 ? 1 : 0;
  // ... and the shrink its layout applies to level 0 (calcLevelOffset), which the descriptor and the engines do not
  uint32_t reducida = tesela;
  while (reducida && (8u << (reducida - 1)) >= filas) {
    --reducida;
  }
  if (reducida == tesela) {
    return;
  }
  m.flags |= DkImageFlags_CustomTileSize;
  m.tileSize = DkTileSize(reducida);
}

// ---- Presentation

extern "C" __attribute__((weak)) void RexSwitchPerfPresentQuiesce(NWindow* nw);

Presentacion::~Presentacion() { Destruir(); }

void Presentacion::Crear(Dispositivo& disp, uint32_t ancho, uint32_t alto, uint32_t intervalo, NWindow* ventana) {
  Destruir();
  disp_ = &disp;
  ventana_ = ventana ? ventana : nwindowGetDefault();
  ancho_ = ancho;
  alto_ = alto;
  intervalo_ = intervalo;
  DkImageLayoutMaker lm;
  dkImageLayoutMakerDefaults(&lm, disp.dispositivo());
  // Port 750 (renut-ultimate): drop DkImageFlags_HwCompression and enable Usage2DEngine so LSFG's 2D copy engine
  // into swapchain images never triggers the Switch GPU hang on hardware-compressed swapchain targets.
  lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine;
  lm.format = DkImageFormat_RGBA8_Unorm;
  lm.dimensions[0] = ancho;
  lm.dimensions[1] = alto;
  DkImageLayout disposicion;
  dkImageLayoutInitialize(&disposicion, &lm);
#if defined(__SWITCH2__)
  // Each image is registered with the display by itself, by pages.
  const uint32_t alineacion = std::max<uint32_t>(dkImageLayoutGetAlignment(&disposicion), DK_MEMBLOCK_ALIGNMENT);
#else
  const uint32_t alineacion = dkImageLayoutGetAlignment(&disposicion);
#endif
  const uint32_t bytes = Alinear(uint32_t(dkImageLayoutGetSize(&disposicion)), alineacion);
  Registro("[dk] creating the swapchain: %u RGBA8 images of %ux%u", kImagenes, ancho, alto);
  // Switch Frame Tap finds the swapchain as the memory map entry of exactly its size (docs/switch-frame-tap.md). The kernel
  // joins neighbouring GPU memory into one entry, so the block has memory the GPU never gets on both sides.
  constexpr uint32_t kMargen = 64u << 10;
  const uint32_t total = Alinear(kImagenes * bytes, DK_MEMBLOCK_ALIGNMENT);
#if !defined(__SWITCH2__)  // the tool is the Switch 1's
  respaldo_ = memalign(kMargen, total + 2 * kMargen);
#endif
  void* const memoria = respaldo_ ? static_cast<uint8_t*>(respaldo_) + kMargen : nullptr;  // null: deko3d's own
  memoria_ = disp.CrearBloque(total, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, "swapchain images", memoria);
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // not in the PC benchmark either, which has no system calls
  MemoryInfo info{};
  u32 pagina = 0;
  if (memoria && R_SUCCEEDED(svcQueryMemory(&info, &pagina, reinterpret_cast<u64>(memoria)))) {
    Registro("[dk] swapchain block: %u bytes, memory map entry %llu bytes (equal: Switch Frame Tap can find it)", total,
             static_cast<unsigned long long>(info.size));
  }
#endif
  const DkImage* imagenes[kImagenes];
  for (uint32_t i = 0; i < kImagenes; ++i) {
    dkImageInitialize(&imagenes_[i], &disposicion, memoria_, i * bytes);
    imagenes[i] = &imagenes_[i];
  }
  cadena_ = disp.CrearCadena(ventana_, imagenes, kImagenes);
#if defined(__SWITCH2__)
  // Every refresh, with a variable refresh rate where the screen has one (a swap interval would turn that off).
  const Result vrr = nwindowSetFrameRates(ventana_, 0, 0, true);
  Registro("[dk] variable refresh rate requested: 0x%X", vrr);
#else
  dkSwapchainSetSwapInterval(cadena_, intervalo);
#endif
}

void Presentacion::PonerIntervalo(uint32_t intervalo) {
  if (intervalo != intervalo_) {
    intervalo_ = intervalo;
    dkSwapchainSetSwapInterval(cadena_, intervalo);
  }
}

void Presentacion::Destruir() {
  if (!cadena_) {
    return;
  }
  disp_->EsperarInactiva();
  if (RexSwitchPerfPresentQuiesce) {
    RexSwitchPerfPresentQuiesce(ventana_);
  }
  disp_->DestruirCadena(cadena_);
  disp_->DestruirBloque(memoria_);
  std::free(respaldo_);
  cadena_ = nullptr;
  memoria_ = nullptr;
  respaldo_ = nullptr;
  ventana_ = nullptr;
}

int Presentacion::Adquirir() { return disp_->Adquirir(cadena_); }

namespace {
std::atomic<uint32_t> g_hz_pantalla{60};

#if defined(__SWITCH2__)
// After a present, on the thread that made it. The system changes the mode some time after the request, on docking, and
// when it wants to: the interval libounce presents with follows it. The log says each change, with VRR's state.
void MirarPantalla(NWindow* ventana) {
  u16 numerador = 0, denominador = 0;
  if (R_SUCCEEDED(nwindowGetPresentInterval(ventana, &numerador, &denominador)) && numerador && denominador) {
    g_hz_pantalla.store(std::clamp<uint32_t>(denominador / numerador, 60, 120), std::memory_order_relaxed);
  }
  static uint64_t mirado_ns = 0;
  static u32 hz_dicho = 0;
  static bool vrr_dicho = false;
  const uint64_t ahora = AhoraNs();
  if (ahora - mirado_ns < 1'000'000'000ull) {
    return;
  }
  mirado_ns = ahora;
  Vi2Display* pantalla = nullptr;
  u32 hz = 0;
  bool vrr = false;
  if (R_SUCCEEDED(nwindowGetVi2Display(ventana, &pantalla)) &&
      R_SUCCEEDED(vi2QueryDisplayRefreshRate(pantalla, &hz, &vrr)) && (hz != hz_dicho || vrr != vrr_dicho)) {
    hz_dicho = hz;
    vrr_dicho = vrr;
    Registro("[dk] the screen runs at %u Hz, variable refresh rate %s", hz, vrr ? "on" : "off");
  }
}
#endif
}  // namespace

void Presentacion::Presentar(int imagen) {
  disp_->Presentar(cadena_, imagen);
#if defined(__SWITCH2__)
  MirarPantalla(ventana_);
#endif
}

uint32_t HzDePantalla() { return g_hz_pantalla.load(std::memory_order_relaxed); }

void TamanoDePantalla(uint32_t& ancho, uint32_t& alto) {
#if defined(__SWITCH2__)
  // The console's own screen is 1920x1080 too.
  ancho = 1920;
  alto = 1080;
#else
  const bool sobremesa = appletGetOperationMode() == AppletOperationMode_Console;
  ancho = sobremesa ? 1920 : 1280;
  alto = sobremesa ? 1080 : 720;
#endif
}

}  // namespace fh1::deko
