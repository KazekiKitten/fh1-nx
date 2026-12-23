// FH1-nx - deko3d renderer: vertex and index data kept across frames (the geometry store).
//
// What it fixes
//   Every draw copied the [vmin..vmax] range of each vertex binding, byte-swapped, into the upload ring, and
//   converted its indices into it too: about 10 MB per frame in run 5 (1,550 draws per frame), most of the
//   5.7-6.1 us per draw of "uploads and draw" (docs/deko3d-devlog.md). The Vulkan path measured that 99 % of those
//   bytes repeat: 41-49 % within the frame, which DedupeVertices already reuses, and 51-59 % equal to what an
//   earlier frame copied (fh1_nativo_vertices_dedupe.h). This is the second half.
//
// What it does
//   A persistent block (fh1_dk_geometria_mb, CPU-uncached as the ring) holds the host form of guest ranges seen
//   in earlier frames. A range is identified by its host pointer, its guest bytes and its mode (the byte order for
//   vertices; the index format, byte order, restart and offset for indices), and its content by the XXH3 of its
//   guest bytes. A range found with the same hash is bound from the store: no copy, no byte swap, no index
//   conversion, no ring space; for indices the stored vmin/vmax also skip the scan.
//
// Why it is exact
//   - The hash is of the guest bytes at the moment the draw is recorded, which is what the ring copy reads too.
//   - Within one epoch (one work slot, one frame, no guest wait for the GPU in between) a range is hashed once and
//     trusted after that: the same argument as DedupeVertices (a title cannot rewrite a range it already referenced
//     in a frame without synchronizing). A new work, a new frame or a guest wait starts a new epoch.
//   - A stored block is never written again while the GPU may read it. A range whose content changed gets a new
//     block; the old one goes back to the free list only once the last work that bound it is done
//     (Nucleo::TrabajoTerminado, and never the work still being recorded, whose slot fence is the previous one's).
//     The block is stamped when the draw binds it (Usar), after any change of work slot the draw may cause.
//
// What it does not keep
//   - Ranges seen once: a range enters the store the second time it is seen with the same hash, so one-off data
//     (a range at a new address every frame) never fills it.
//   - Changing data: a range that changed twice in a row goes to the ring unhashed for kFotogramasVolatil frames
//     (particles, the HUD); then it is hashed again.
//   When the store is full, the ranges not used for longest go first, never one used in this frame or the last.
//
// Single thread: the ring thread.

#pragma once

#include <deko3d.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace fh1::deko {

class Nucleo;

class AlmacenGeometria {
 public:
  struct Entrada;

  struct Slot {
    uint32_t gen = 1;       // bumped on allocate, mutate, evict, and erase (never 0)
    uint32_t pad = 0;
    Entrada* entrada = nullptr;
  };

  inline const Slot* SlotDe(uint32_t id) const noexcept { return id < slots_.size() ? &slots_[id] : nullptr; }
  inline uint32_t GeneracionSlot(uint32_t id) const noexcept { return id < slots_.size() ? slots_[id].gen : 0u; }

  struct Resultado {
    Entrada* entrada = nullptr;
    DkGpuAddr gpu = 0;  // 0: not in the store, the caller uses the ring as before
    uint32_t vmin = 0, vmax = 0;  // indices: what the conversion found when it was stored
  };

  struct Estadisticas {
    uint64_t consultas = 0;
    uint64_t aciertos = 0;          // bound from the store
    uint64_t bytes_aciertos = 0;    // guest bytes not copied thanks to it
    uint64_t bytes_huella = 0;      // guest bytes hashed
    uint64_t admitidas = 0;         // ranges written into the store
    uint64_t bytes_admitidos = 0;
    uint64_t cambios = 0;           // ranges whose content changed
    uint64_t volatiles = 0;         // lookups sent to the ring unhashed (changing data)
    uint64_t sin_sitio = 0;         // admissions that did not fit even after evicting
    uint64_t desalojos = 0;         // blocks evicted to make room
    uint64_t colisiones = 0;        // two ranges on one key (the old one is dropped)
    uint64_t muestreos = 0;         // checks by sample (one phase of the lines)
    uint64_t desacuerdos = 0;       // a sample that missed a change the whole hash saw (switches sampling off)
    uint64_t confiadas = 0;         // stable ranges taken without a check, inside their interval
  };

  AlmacenGeometria() = default;
  AlmacenGeometria(const AlmacenGeometria&) = delete;
  AlmacenGeometria& operator=(const AlmacenGeometria&) = delete;

  // The block, `mb` MiB in the nucleo's device. 0 = off (Buscar always answers "not in the store"). `muestreo`:
  // stored ranges are rechecked by a rotating sample of their lines, one phase in `fases` (2..kFasesMax) a frame
  // (see Consultar).
  // `intervalo_max`: a range a check found unchanged is trusted for its next frames without one, the interval
  // doubling with each unchanged check up to this many frames (1: every frame, as before).
  void Crear(Nucleo& nucleo, uint32_t mb, bool muestreo, uint32_t fases = 8, uint32_t intervalo_max = 1);
  uint32_t intervalo_max() const { return intervalo_max_; }
  uint32_t fases() const { return fases_; }
  bool muestreo() const { return muestreo_; }
  // After the GPU is idle.
  void Destruir();
  bool activo() const { return cpu_ != nullptr; }

  // A work was opened (its number, the Nucleo's EmpezarTrabajo argument): the blocks freed earlier go back once
  // their works are done, and what was checked must be checked again.
  void NuevoTrabajo(uint64_t trabajo_abierto);
  // A new frame (the LRU clock), also a new epoch.
  void NuevoFotograma(uint64_t fotograma);
  // A guest wait for the GPU: what was checked must be checked again.
  void Olvidar() { ++epoca_; }
  uint64_t epoca() const { return epoca_; }

  // Looks the range up (`bytes` guest bytes at `datos`, its host form is `bytes_host` bytes). When it is admitted
  // now, escribir(uint8_t* destino, uint32_t& vmin, uint32_t& vmax) writes its host form into the store (in order,
  // once: the memory is CPU-uncached) and gives vmin/vmax for indices.
  static inline uint64_t ClaveDe(const uint8_t* datos, uint32_t bytes, uint64_t modo) {
    return Clave(uint64_t(reinterpret_cast<uintptr_t>(datos)), bytes, modo);
  }

  // fh1_dk_geometria_anticipar: what Consultar(datos, bytes, modo) reads first, asked for ahead so the misses overlap the
  // draw's other work (they were most of its time on the console, 2026-11-03). Results do not change. Slot: the cache
  // slot's line (call it early); Entrada: that slot's entry, when the slot already holds this range (call it later).
  void AnticiparSlotClave(uint64_t clave) const {
    if (cpu_) {
      __builtin_prefetch(&rapida_[clave & (kConjuntosRapida - 1)]);
    }
  }
  void AnticiparEntradaClave(uint64_t clave) const {
    if (!cpu_) {
      return;
    }
    const ConjuntoRapida& set = rapida_[clave & (kConjuntosRapida - 1)];
    const Entrada* e = (set.clave0 == clave) ? set.entrada0 : (set.clave1 == clave ? set.entrada1 : nullptr);
    if (e) {
      // All hot Buscar() + Usar() fields sit in bytes [0..63] of the 64-byte-aligned Entrada.
      __builtin_prefetch(e);
    }
  }
  void AnticiparSlot(const uint8_t* datos, uint32_t bytes, uint64_t modo) const {
    if (cpu_ && bytes) {
      AnticiparSlotClave(ClaveDe(datos, bytes, modo));
    }
  }
  void AnticiparEntrada(const uint8_t* datos, uint32_t bytes, uint64_t modo) const {
    if (cpu_ && bytes) {
      AnticiparEntradaClave(ClaveDe(datos, bytes, modo));
    }
  }

  template <class Escribir>
  Resultado BuscarConClave(uint64_t clave, const uint8_t* datos, uint32_t bytes, uint64_t modo, uint32_t bytes_host,
                           Escribir&& escribir, bool exacto = false) {
    if (!cpu_ || !bytes || bytes_host > bytes_total_ / 8) [[unlikely]] {
      return {};
    }
    const uint64_t direccion = uint64_t(reinterpret_cast<uintptr_t>(datos));
    const ConjuntoRapida& set = rapida_[clave & (kConjuntosRapida - 1)];
    Entrada* const hit = (set.clave0 == clave) ? set.entrada0 : (set.clave1 == clave ? set.entrada1 : nullptr);
    if (hit) [[likely]] {
      Entrada& e = *hit;
      if (e.datos == direccion && e.bytes == bytes && e.modo == modo) [[likely]] {
        if (e.epoca == epoca_) {
          ++estadisticas_.consultas;
          e.fotograma = fotograma_;
          if (e.tam) {
            ++estadisticas_.aciertos;
            estadisticas_.bytes_aciertos += bytes;
            return {&e, gpu_ + e.offset, e.vmin, e.vmax};
          }
          return {};
        }
        if (e.volatil_hasta > fotograma_) {
          ++estadisticas_.consultas;
          e.fotograma = fotograma_;
          ++estadisticas_.volatiles;
          return {};
        }
        if (e.tam && !exacto && fotograma_ <= e.confiar_hasta) {
          ++estadisticas_.consultas;
          e.fotograma = fotograma_;
          e.epoca = epoca_;
          ++estadisticas_.confiadas;
          ++estadisticas_.aciertos;
          estadisticas_.bytes_aciertos += bytes;
          return {&e, gpu_ + e.offset, e.vmin, e.vmax};
        }
      }
    }
    uint8_t* destino = nullptr;
    Resultado r = Consultar(clave, datos, bytes, modo, bytes_host, destino, exacto);
    if (destino) {
      escribir(destino, r.vmin, r.vmax);
      Admitida(r);
    }
    return r;
  }

  template <class Escribir>
  Resultado Buscar(const uint8_t* datos, uint32_t bytes, uint64_t modo, uint32_t bytes_host, Escribir&& escribir,
                   bool exacto = false) {
    if (!cpu_ || !bytes || bytes_host > bytes_total_ / 8) [[unlikely]] {
      return {};
    }
    return BuscarConClave(ClaveDe(datos, bytes, modo), datos, bytes, modo, bytes_host,
                          std::forward<Escribir>(escribir), exacto);
  }
  // The draw binds it in work `trabajo` (the one being recorded).
  void Usar(Entrada* e, uint64_t trabajo);
  // In-place trust-window revalidation for CompiledChunk: if fotograma <= e->confiar_hasta returns true;
  // otherwise hashes the guest range and advances confiar_hasta when unchanged. Returns false on mutation.
  bool RevalidarEntrada(Entrada* e, uint32_t fotograma);

  const Estadisticas& estadisticas() const { return estadisticas_; }
  DkGpuAddr gpu() const { return gpu_; }
  uint64_t bytes_usados() const { return bytes_usados_; }
  uint64_t bytes_total() const { return bytes_total_; }
  size_t entradas() const { return tabla_vivos_; }

  struct alignas(64) Entrada {
    // --- Hot cache line (bytes 0..63): every field read/written by Buscar() fast path and Usar().
    uint64_t datos = 0;            // 0..7
    uint64_t modo = 0;             // 8..15
    uint64_t epoca = 0;            // 16..23: the last epoch it was checked in
    uint64_t trabajo = 0;          // 24..31: the last work that bound its block (0: never bound)
    uint32_t bytes = 0;            // 32..35
    uint32_t offset = 0;           // 36..39: its block offset
    uint32_t tam = 0;              // 40..43: its block size (0: none)
    uint32_t vmin = 0;             // 44..47
    uint32_t vmax = 0;             // 48..51
    uint32_t fotograma = 0;        // 52..55: the last frame it was looked up in
    uint32_t volatil_hasta = 0;    // 56..59: up to this frame it goes to the ring unhashed
    uint32_t confiar_hasta = 0;    // 60..63: up to this frame it is taken without a check
    // --- Cold tail (bytes 64+): touched only on hash/recheck/mutation.
    uint64_t huella = 0;
    uint32_t cambios = 0;          // content changes in a row
    uint32_t intervalo = 1;        // frames between its checks while it does not change (fh1_dk_geometria_intervalo_max)
    uint16_t cambios_totales = 0;  // total content mutations ever observed (caps backoff for dynamic ranges)
    uint8_t vistas_iguales = 0;    // consecutive unchanged sightings before admitting to persistent store
    bool fases_validas = false;    // fases[] describe the stored content (ranges of more than fases_ lines)
    bool sin_muestra = false;      // sample missed a change on this range: always full-hash it
    uint8_t fase_muestra = 0;      // next phase to check (rotates on every check, not by frame)
    uint32_t slot_id = UINT32_MAX; // stable indirection slot index into AlmacenGeometria::slots_
    uint32_t fases[16] = {};       // the hash of each phase of its 64-byte lines (Huellas), folded to 32 bits
  };

 private:
  static constexpr uint32_t kFotogramasVolatil = 64u;
  static constexpr uint32_t kFasesMax = 16;
  static constexpr uint64_t kMuestrasGuardia = 20000;
  static constexpr uint64_t kDesacuerdosMax = 16;

  // splitmix64 of the identity: the keys are aligned host pointers, which a plain xor would cluster.
  static inline uint64_t Clave(uint64_t datos, uint32_t bytes, uint64_t modo) {
    uint64_t x = datos ^ (uint64_t(bytes) * 0x9E3779B97F4A7C15ull) ^ (modo * 0xD1B54A32D192ED03ull);
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return x;
  }

  // The whole hash of a range and, when it has more than `n` lines, the hash of each of its `n` phases into fases[].
  static uint64_t Huellas(const uint8_t* datos, uint32_t bytes, uint32_t n, uint32_t* fases);
  // The hash of one phase of `n`; adds the bytes it read to `leidos`.
  static uint32_t HuellaFase(const uint8_t* datos, uint32_t bytes, uint32_t n, uint32_t fase, uint64_t& leidos);

  Resultado Consultar(uint64_t clave, const uint8_t* datos, uint32_t bytes, uint64_t modo, uint32_t bytes_host,
                      uint8_t*& destino, bool exacto);
  void Admitida(const Resultado& r);
  // A check found it unchanged: its next interval (with deterministic per-key jitter at ceiling).
  void Estable(Entrada& e, uint64_t clave);
  bool Reservar(uint32_t bytes, Entrada& e);
  // Gives its block back: at once if no work that bound it can be running, later otherwise.
  void SoltarBloque(Entrada& e);
  void Devolver(uint32_t offset, uint32_t tam);
  void DevolverLote(const std::vector<std::pair<uint32_t, uint32_t>>& lote);
  bool Terminado(uint64_t trabajo);
  void Desalojar(uint32_t necesarios);
  void BarrerIncremental();
  uint32_t AsignarSlot(Entrada& e);
  void InvalidarSlot(uint32_t id) noexcept;
  void LiberarSlot(uint32_t id) noexcept;

  Nucleo* nucleo_ = nullptr;
  DkMemBlock bloque_ = nullptr;
  uint8_t* cpu_ = nullptr;
  DkGpuAddr gpu_ = 0;
  uint64_t bytes_total_ = 0, bytes_usados_ = 0;
  uint32_t max_libre_ = 0;
  std::vector<std::pair<uint32_t, uint32_t>> libres_;  // offset, bytes; sorted by offset
  std::vector<std::pair<uint32_t, uint32_t>> libres_tmp_;    // reusable merge buffer for DevolverLote
  std::vector<std::pair<uint32_t, uint32_t>> lote_ordenado_; // reusable sorted copy of incoming batch for DevolverLote
  std::vector<std::pair<uint32_t, uint32_t>> lote_trabajo_;  // reusable batch for NuevoTrabajo / BarrerIncremental / Desalojar
  struct Pendiente {
    uint32_t offset, tam;
    uint64_t trabajo;
  };
  std::deque<Pendiente> pendientes_;
  struct TablaHueco {
    uint64_t clave = 0;
    uint32_t idx = UINT32_MAX;
    uint8_t estado = 0;  // 0 = empty, 1 = live, 2 = tombstone
  };
  static constexpr size_t kEntradasPorBloque = 256;
  static constexpr size_t kTablaCapInicial = 65536;
  Entrada& EntradaDe(uint32_t idx) noexcept {
    return (*entradas_bloques_[idx / kEntradasPorBloque])[idx % kEntradasPorBloque];
  }
  uint32_t AlocarEntrada();
  void LiberarEntrada(uint32_t idx) noexcept;
  void RehashTabla(size_t nueva_cap);
  Entrada* BuscarOInsertar(uint64_t clave, bool& nueva);
  std::vector<std::unique_ptr<std::array<Entrada, kEntradasPorBloque>>> entradas_bloques_;
  std::vector<uint32_t> entradas_libres_;
  uint32_t entradas_usadas_ = 0;
  std::vector<TablaHueco> tabla_hash_;
  size_t tabla_vivos_ = 0;
  size_t tabla_ocupados_ = 0;  // live + tombstones
  std::vector<Slot> slots_;
  std::vector<uint32_t> free_slots_;
  struct alignas(32) ConjuntoRapida {
    uint64_t clave0 = 0;
    Entrada* entrada0 = nullptr;
    uint64_t clave1 = 0;
    Entrada* entrada1 = nullptr;
  };
  // 2-way set-associative front cache (8,192 sets x 2 ways = 16,384 entries, 256 KiB: halves Switch L2 pressure
  // while keeping both ways in one 32-byte half-cacheline).
  static constexpr size_t kConjuntosRapida = 8192;
  std::array<ConjuntoRapida, kConjuntosRapida> rapida_{};
  uint64_t epoca_ = 1;
  uint32_t fotograma_ = 1;
  uint32_t intervalo_max_ = 1;
  uint64_t trabajo_abierto_ = 0;
  uint64_t terminado_hasta_ = 0;  // every work up to this one is done
  size_t cubeta_barrido_ = 0;     // incremental bucket cursor for sweep and gentle eviction
  bool muestreo_ = false;
  uint32_t fases_ = 8;
  Estadisticas estadisticas_;
};

static_assert(offsetof(AlmacenGeometria::Entrada, confiar_hasta) + sizeof(uint32_t) <= 64,
              "AlmacenGeometria::Entrada hot fields must fit in the first 64-byte cache line");

}  // namespace fh1::deko
