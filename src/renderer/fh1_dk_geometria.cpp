// FH1-nx - deko3d renderer: vertex and index data kept across frames. See fh1_dk_geometria.h.

#include "fh1_dk_geometria.h"

#include <xxhash.h>

#include <algorithm>
#include <cstring>

#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

#include "fh1_dk_estado_sucio.h"
#include "fh1_dk_nucleo.h"

namespace fh1::deko {

namespace {

// Blocks in 64-byte steps: fewer, larger free pieces, and every block aligned for vertex and index fetches.
constexpr uint32_t kPaso = 64;

constexpr uint32_t Redondear(uint32_t v) { return (v + kPaso - 1) & ~(kPaso - 1); }

// The content hashes of a range, in 64-byte lines: the whole range (every line, in order) and each phase p of n (the
// lines i with i % n == p, then the first and the last). A line is hashed with XXH3 and folded in with a multiply-xor
// step; the phase hashes and the whole one come from the same line hashes, so one pass gives all of them.
constexpr uint32_t kLinea = 64;

uint64_t Plegar(uint64_t h, uint64_t v) {
  h ^= v;
  h *= 0x9E3779B97F4A7C15ull;
  return h ^ (h >> 29);
}

// On arm64 a 64-byte line is hashed with 2-way interleaved CRC32C (even lanes) and CRC32 (odd lanes):
// 8 instructions (chain depth 4) instead of 16 (chain depth 8), keeping a full 64-bit dual-polynomial
// fingerprint for ~50,000 geometry lines/frame.
inline uint64_t HuellaCrc32Linea64(const uint8_t* p) {
#if defined(__ARM_FEATURE_CRC32)
  uint32_t a = ~0u, b = 0x6A09E667u ^ 64u;
  uint64_t v0, v1, v2, v3, v4, v5, v6, v7;
  std::memcpy(&v0, p + 0, 8);
  std::memcpy(&v1, p + 8, 8);
  std::memcpy(&v2, p + 16, 8);
  std::memcpy(&v3, p + 24, 8);
  std::memcpy(&v4, p + 32, 8);
  std::memcpy(&v5, p + 40, 8);
  std::memcpy(&v6, p + 48, 8);
  std::memcpy(&v7, p + 56, 8);
  a = __crc32cd(a, v0);
  b = __crc32d(b, v1);
  a = __crc32cd(a, v2);
  b = __crc32d(b, v3);
  a = __crc32cd(a, v4);
  b = __crc32d(b, v5);
  a = __crc32cd(a, v6);
  b = __crc32d(b, v7);
  return (uint64_t(a) << 32) | b;
#else
  return XXH3_64bits(p, 64);
#endif
}

inline uint64_t HuellaCrc32Par(const uint8_t* p, uint32_t n) {
#if defined(__ARM_FEATURE_CRC32)
  if (n == 64u) [[likely]] {
    return HuellaCrc32Linea64(p);
  }
  uint32_t a = ~0u, b = 0x6A09E667u ^ n;
  uint32_t k = 0;
  for (; k + 16 <= n; k += 16) {
    uint64_t v0, v1;
    std::memcpy(&v0, p + k, 8);
    std::memcpy(&v1, p + k + 8, 8);
    a = __crc32cd(a, v0);
    b = __crc32d(b, v1);
  }
  if (k + 8 <= n) {
    uint64_t v;
    std::memcpy(&v, p + k, 8);
    a = __crc32cd(a, v);
    b = __crc32d(b, v);
    k += 8;
  }
  if (k + 4 <= n) {
    uint32_t v;
    std::memcpy(&v, p + k, 4);
    a = __crc32cw(a, v);
    b = __crc32w(b, v);
    k += 4;
  }
  if (k + 2 <= n) {
    uint16_t v;
    std::memcpy(&v, p + k, 2);
    a = __crc32ch(a, v);
    b = __crc32h(b, v);
    k += 2;
  }
  if (k < n) {
    a = __crc32cb(a, p[k]);
    b = __crc32b(b, p[k]);
  }
  return (uint64_t(a) << 32) | b;
#else
  return XXH3_64bits(p, n);
#endif
}

inline uint64_t HuellaLinea(const uint8_t* datos, uint32_t bytes, uint32_t i) {
  const uint32_t inicio = i * kLinea;
  const uint32_t rem = bytes - inicio;
  if (rem >= kLinea) [[likely]] {
    return HuellaCrc32Linea64(datos + inicio);
  }
  return HuellaCrc32Par(datos + inicio, rem);
}

// The lines a check reads are asked for before the first is hashed: most are not in the cache (the geometry was
// written frames ago), and one miss at a time left the ring thread waiting on the first load of each line (half of
// Consultar's samples on the console, 2026-10-28); asked together, the misses overlap.
constexpr uint32_t kAdelanto = 8;  // lines asked for ahead of the one being hashed

void Pedir(const uint8_t* datos, uint32_t bytes, uint32_t i) {
  if (i * kLinea < bytes) {
    __builtin_prefetch(datos + i * kLinea);
  }
}

}  // namespace

uint32_t Plegar32(uint64_t h) { return uint32_t(h ^ (h >> 32)); }

uint64_t AlmacenGeometria::Huellas(const uint8_t* datos, uint32_t bytes, uint32_t n, uint32_t* fases) {
  const uint32_t lineas = (bytes + kLinea - 1) / kLinea;
  if (lineas <= n) {
    return HuellaCrc32Par(datos, bytes);  // too small for a sample to save anything; use hardware CRC32+CRC32C
  }
  uint64_t completa = 0x243F6A8885A308D3ull;
  uint64_t f[kFasesMax];
  for (uint32_t p = 0; p < n; ++p) {
    f[p] = 0x13198A2E03707344ull + p;
  }
  uint64_t primera = 0, ultima = 0;
  for (uint32_t i = 0; i < kAdelanto; ++i) {
    Pedir(datos, bytes, i);
  }
  for (uint32_t i = 0, p = 0; i < lineas; ++i, p = p + 1 == n ? 0 : p + 1) {
    Pedir(datos, bytes, i + kAdelanto);
    const uint64_t h = HuellaLinea(datos, bytes, i);
    completa = Plegar(completa, h);
    f[p] = Plegar(f[p], h);
    if (i == 0) {
      primera = h;
    }
    ultima = h;
  }
  for (uint32_t p = 0; p < n; ++p) {
    fases[p] = Plegar32(Plegar(Plegar(f[p], primera), ultima));
  }
  return completa;
}

uint32_t AlmacenGeometria::HuellaFase(const uint8_t* datos, uint32_t bytes, uint32_t n, uint32_t fase,
                                      uint64_t& leidos) {
  const uint32_t lineas = (bytes + kLinea - 1) / kLinea;
  uint64_t h = 0x13198A2E03707344ull + fase;
  Pedir(datos, bytes, 0);
  Pedir(datos, bytes, lineas - 1);
  for (uint32_t k = 0, i = fase; k < kAdelanto && i < lineas; ++k, i += n) {
    Pedir(datos, bytes, i);
  }
  for (uint32_t i = fase; i < lineas; i += n) {
    Pedir(datos, bytes, i + kAdelanto * n);
    h = Plegar(h, HuellaLinea(datos, bytes, i));
    leidos += kLinea;
  }
  leidos += 2 * kLinea;
  return Plegar32(Plegar(Plegar(h, HuellaLinea(datos, bytes, 0)), HuellaLinea(datos, bytes, lineas - 1)));
}

void AlmacenGeometria::Crear(Nucleo& nucleo, uint32_t mb, bool muestreo, uint32_t fases, uint32_t intervalo_max) {
  nucleo_ = &nucleo;
  muestreo_ = muestreo;
  intervalo_max_ = std::max<uint32_t>(intervalo_max, 1);
  fases_ = std::clamp<uint32_t>(fases, 2, kFasesMax);
  if (!mb) {
    return;
  }
  bytes_total_ = uint64_t(mb) << 20;
  bloque_ = nucleo.disp().CrearBloque(uint32_t(bytes_total_), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                                      "geometry across frames");
  cpu_ = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(bloque_));
  gpu_ = dkMemBlockGetGpuAddr(bloque_);
  libres_.assign(1, {0u, uint32_t(bytes_total_)});
  max_libre_ = uint32_t(bytes_total_);
  cubeta_barrido_ = 0;
  tabla_hash_.assign(kTablaCapInicial, {});
  tabla_vivos_ = 0;
  tabla_ocupados_ = 0;
  entradas_bloques_.clear();
  entradas_libres_.clear();
  entradas_usadas_ = 0;
  slots_.reserve(kTablaCapInicial);
}

void AlmacenGeometria::Destruir() {
  if (bloque_ && nucleo_) {
    nucleo_->disp().DestruirBloque(bloque_);
  }
  bloque_ = nullptr;
  cpu_ = nullptr;
  gpu_ = 0;
  tabla_hash_.clear();
  tabla_vivos_ = 0;
  tabla_ocupados_ = 0;
  entradas_bloques_.clear();
  entradas_libres_.clear();
  entradas_usadas_ = 0;
  slots_.clear();
  free_slots_.clear();
  rapida_.fill({});
  libres_.clear();
  libres_tmp_.clear();
  lote_ordenado_.clear();
  lote_trabajo_.clear();
  pendientes_.clear();
  bytes_usados_ = 0;
  max_libre_ = 0;
  cubeta_barrido_ = 0;
}

bool AlmacenGeometria::Terminado(uint64_t trabajo) {
  // Never the work being recorded: its slot's fence is still the one of that slot's previous work.
  if (trabajo == 0 || trabajo <= terminado_hasta_) {
    return true;
  }
  if (trabajo >= trabajo_abierto_) {
    return false;
  }
  // Opening work A waited for the fence of A - ranuras, the previous work of its slot: everything up to there is
  // done. Each of the ranuras - 1 works after it is its slot's latest, so its fence is its own. Works finish in
  // order: advance the mark while they are done.
  const uint64_t ranuras = nucleo_->config().ranuras;
  if (trabajo_abierto_ > ranuras) {
    terminado_hasta_ = std::max(terminado_hasta_, trabajo_abierto_ - ranuras);
  }
  while (terminado_hasta_ + 1 < trabajo_abierto_ && nucleo_->TrabajoTerminado(terminado_hasta_ + 1)) {
    ++terminado_hasta_;
  }
  return trabajo <= terminado_hasta_;
}

bool AlmacenGeometria::RevalidarEntrada(Entrada* e, uint32_t fotograma) {
  if (!activo() || !e || !e->tam || !e->datos || !e->bytes) {
    return false;
  }
  if (fotograma <= e->confiar_hasta) {
    e->fotograma = fotograma;
    e->epoca = epoca_;
    return true;
  }
  const uint8_t* datos = reinterpret_cast<const uint8_t*>(uintptr_t(e->datos));
  uint32_t fases[kFasesMax];
  const uint64_t huella = Huellas(datos, e->bytes, fases_, fases);
  estadisticas_.bytes_huella += e->bytes;
  if (huella != e->huella) {
    return false;
  }
  e->cambios = 0;
  const uint64_t clave = Clave(e->datos, e->bytes, e->modo);
  Estable(*e, clave);
  e->fotograma = fotograma;
  e->epoca = epoca_;
  return true;
}

void AlmacenGeometria::NuevoTrabajo(uint64_t trabajo_abierto) {
  trabajo_abierto_ = trabajo_abierto;
  ++epoca_;
  if (!activo() || pendientes_.empty()) {
    return;
  }
  lote_trabajo_.clear();
  while (!pendientes_.empty() && Terminado(pendientes_.front().trabajo)) {
    lote_trabajo_.emplace_back(pendientes_.front().offset, pendientes_.front().tam);
    pendientes_.pop_front();
  }
  // The rest may be out of order (stamped with older works): compact in one pass when something is left.
  if (!pendientes_.empty()) {
    size_t destino = 0;
    for (size_t i = 0; i < pendientes_.size(); ++i) {
      if (Terminado(pendientes_[i].trabajo)) {
        lote_trabajo_.emplace_back(pendientes_[i].offset, pendientes_[i].tam);
      } else {
        if (destino != i) {
          pendientes_[destino] = pendientes_[i];
        }
        ++destino;
      }
    }
    pendientes_.resize(destino);
  }
  if (lote_trabajo_.size() <= 4) {
    for (const auto& [off, tam] : lote_trabajo_) {
      Devolver(off, tam);
    }
  } else {
    DevolverLote(lote_trabajo_);
  }
}

void AlmacenGeometria::NuevoFotograma(uint64_t fotograma) {
  fotograma_ = uint32_t(fotograma);
  ++epoca_;
  if (activo()) {
    BarrerIncremental();
  }
}

AlmacenGeometria::Resultado AlmacenGeometria::Consultar(uint64_t clave, const uint8_t* datos, uint32_t bytes,
                                                        uint64_t modo, uint32_t bytes_host, uint8_t*& destino,
                                                        bool exacto) {
  destino = nullptr;
  if (!activo() || !bytes || bytes_host > bytes_total_ / 8) {
    return {};
  }
  ++estadisticas_.consultas;
  const uint64_t direccion = uint64_t(reinterpret_cast<uintptr_t>(datos));
  // A 2-way set-associative cache in front of the table: the same ranges come back every frame, and one 32-byte
  // half-cacheline check avoids both map node chases and direct-mapped conflict misses. The map's entries never move
  // (node-based); BarrerIncremental, the only erase, clears the matching way.
  ConjuntoRapida& set = rapida_[clave & (kConjuntosRapida - 1)];
  Entrada* encontrada = nullptr;
  bool nueva = false;
  if (set.clave0 == clave && set.entrada0) {
    encontrada = set.entrada0;
  } else if (set.clave1 == clave && set.entrada1) {
    encontrada = set.entrada1;
    std::swap(set.clave0, set.clave1);
    std::swap(set.entrada0, set.entrada1);
  } else {
    encontrada = BuscarOInsertar(clave, nueva);
    set.clave1 = set.clave0;
    set.entrada1 = set.entrada0;
    set.clave0 = clave;
    set.entrada0 = encontrada;
  }
  Entrada& e = *encontrada;
  if (!nueva && (e.datos != direccion || e.bytes != bytes || e.modo != modo)) {
    ++estadisticas_.colisiones;
    SoltarBloque(e);
    const uint32_t old_slot = e.slot_id;
    e = Entrada{};
    e.slot_id = old_slot;
    if (old_slot != UINT32_MAX) {
      InvalidarSlot(old_slot);
    } else {
      AsignarSlot(e);
    }
    nueva = true;
  }
  // HUD/UI-target draws are verified whole every frame: the sampling/trust shortcuts could return the previous
  // frame's geometry for up to 64 frames. Ranges that mutate keep their own full-hash/no-sampling backoff.
  const bool exacto_rango = exacto;
  e.fotograma = fotograma_;
  if (nueva) {
    e.datos = direccion;
    e.bytes = bytes;
    e.modo = modo;
  } else if (e.epoca == epoca_) {
    // Already checked in this epoch: its answer holds.
    if (e.tam) {
      ++estadisticas_.aciertos;
      estadisticas_.bytes_aciertos += bytes;
      return {&e, gpu_ + e.offset, e.vmin, e.vmax};
    }
    return {};
  } else if (e.volatil_hasta > fotograma_) {
    ++estadisticas_.volatiles;
    return {};
  } else if (e.tam && !exacto_rango && fotograma_ <= e.confiar_hasta) {
    // Stable: unchanged at its last checks, and inside the interval they earned (fh1_dk_geometria_intervalo_max).
    e.epoca = epoca_;
    ++estadisticas_.confiadas;
    ++estadisticas_.aciertos;
    estadisticas_.bytes_aciertos += bytes;
    return {&e, gpu_ + e.offset, e.vmin, e.vmax};
  }
  e.epoca = epoca_;
  // A stored range with its phase hashes: one in fases_ of its lines (rotating, so every line is read at least once
  // every fases_ frames) plus the first and the last. The guard: the first kMuestrasGuardia sampled checks also hash
  // everything; a single disagreement disables sampling only on that range, and global sampling stays on until
  // kDesacuerdosMax disagreements accumulate.
  if (e.tam && e.fases_validas && muestreo_ && !e.sin_muestra && !exacto_rango) {
    // Rotate by check, not by frame: a check skipped by confiar_hasta (its interval can be a multiple of fases_)
    // would otherwise land on the same phase every time and never look at the other lines.
    const uint32_t fase = uint32_t(e.fase_muestra % fases_);
    e.fase_muestra = uint8_t((e.fase_muestra + 1u) % fases_);
    uint64_t leidos = 0;
    const bool muestra_igual = HuellaFase(datos, bytes, fases_, fase, leidos) == e.fases[fase];
    estadisticas_.bytes_huella += leidos;
    ++estadisticas_.muestreos;
    if (muestra_igual && estadisticas_.muestreos > kMuestrasGuardia) {
      e.cambios = 0;
      Estable(e, clave);
      ++estadisticas_.aciertos;
      estadisticas_.bytes_aciertos += bytes;
      return {&e, gpu_ + e.offset, e.vmin, e.vmax};
    }
    if (muestra_igual) {
      uint32_t fases[kFasesMax];
      const uint64_t completa = Huellas(datos, bytes, fases_, fases);
      estadisticas_.bytes_huella += bytes;
      if (completa == e.huella) {
        e.cambios = 0;
        Estable(e, clave);
        ++estadisticas_.aciertos;
        estadisticas_.bytes_aciertos += bytes;
        return {&e, gpu_ + e.offset, e.vmin, e.vmax};
      }
      e.sin_muestra = true;
      ++estadisticas_.desacuerdos;
      if (estadisticas_.desacuerdos >= kDesacuerdosMax) {
        muestreo_ = false;
        Registro("[dk] geometry: %llu sample disagreements (last %u bytes): global sampling turned OFF (after %llu "
                 "sampled checks)",
                 static_cast<unsigned long long>(estadisticas_.desacuerdos), bytes,
                 static_cast<unsigned long long>(estadisticas_.muestreos));
      } else {
        Registro("[dk] geometry: sample of a %u-byte range missed a change (%llu/%llu): full-hashing this range only",
                 bytes, static_cast<unsigned long long>(estadisticas_.desacuerdos),
                 static_cast<unsigned long long>(kDesacuerdosMax));
      }
    }
    // The sample changed (or disagreed): the whole path below decides.
  }
  uint32_t fases[kFasesMax];
  const uint64_t huella = Huellas(datos, bytes, fases_, fases);
  estadisticas_.bytes_huella += bytes;
  const bool con_fases = (bytes + kLinea - 1) / kLinea > fases_;
  if (nueva) {
    e.huella = huella;  // first sighting: the ring this time
    e.fase_muestra = 0;
    e.fases_validas = con_fases;
    std::copy(fases, fases + fases_, e.fases);
    return {};
  }
  if (huella == e.huella) {
    if (con_fases && !e.fases_validas) {
      e.fases_validas = true;
      std::copy(fases, fases + fases_, e.fases);
    }
    e.cambios = 0;
    if (e.tam) {
      if (exacto_rango) {
        e.intervalo = 1;
        e.confiar_hasta = 0;
      } else {
        Estable(e, clave);
      }
      ++estadisticas_.aciertos;
      estadisticas_.bytes_aciertos += bytes;
      return {&e, gpu_ + e.offset, e.vmin, e.vmax};
    }
    // Require 2 consecutive unchanged re-checks (3 total sightings) before promoting into the persistent store
    // so sliding dynamic vertex buffers do not churn store allocations or bloat tabla_.
    if (e.vistas_iguales < 2u) {
      ++e.vistas_iguales;
      return {};
    }
    if (!Reservar(bytes_host, e)) {
      return {};
    }
    destino = cpu_ + e.offset;
    ++estadisticas_.admitidas;
    estadisticas_.bytes_admitidos += bytes_host;
    return {&e, gpu_ + e.offset, 0, 0};
  }
  // Changed: a new block next time it is stable; changing again, to the ring for a while.
  ++estadisticas_.cambios;
  if (e.cambios_totales < UINT16_MAX) {
    ++e.cambios_totales;
  }
  e.vistas_iguales = 0;
  e.intervalo = 1;
  e.confiar_hasta = 0;
  e.fase_muestra = 0;
  e.huella = huella;
  e.fases_validas = con_fases;
  e.sin_muestra = true;  // mutated once: always verify whole from now on
  std::copy(fases, fases + fases_, e.fases);
  InvalidarSlot(e.slot_id);
  SoltarBloque(e);
  if (++e.cambios >= 2) {
    e.volatil_hasta = fotograma_ + kFotogramasVolatil;
  }
  return {};
}

void AlmacenGeometria::Estable(Entrada& e, uint64_t clave) {
  // Checked and unchanged: its interval doubles up to intervalo_max_ (or 4 for previously mutated ranges), with
  // deterministic per-key jitter at the ceiling so thousands of ranges do not re-hash on the same frame.
  uint32_t jitter = 0;
  e.intervalo = fh1::nativo::SiguienteIntervaloGeometria(e.intervalo, e.cambios_totales, intervalo_max_, clave, jitter);
  e.confiar_hasta = e.intervalo > 1u ? fotograma_ + e.intervalo - 1u + jitter : 0u;
}

void AlmacenGeometria::Admitida(const Resultado& r) {
  r.entrada->vmin = r.vmin;
  r.entrada->vmax = r.vmax;
}

void AlmacenGeometria::Usar(Entrada* e, uint64_t trabajo) {
  if (e) {
    e->trabajo = trabajo;
  }
}

bool AlmacenGeometria::Reservar(uint32_t bytes, Entrada& e) {
  const uint32_t tam = Redondear(bytes);
  for (int pasada = 0; pasada < 2; ++pasada) {
    if (max_libre_ >= tam) {
      uint32_t mayor_visto = 0;
      for (size_t k = 0; k < libres_.size(); ++k) {
        auto& [inicio, largo] = libres_[k];
        if (largo > mayor_visto) {
          mayor_visto = largo;
        }
        if (largo < tam) {
          continue;
        }
        const uint32_t largo_antes = largo;
        e.offset = inicio;
        e.tam = tam;
        inicio += tam;
        largo -= tam;
        if (!largo) {
          libres_.erase(libres_.begin() + std::ptrdiff_t(k));
        }
        if (largo_antes == max_libre_) {
          uint32_t maximo = 0;
          for (const auto& [off, len] : libres_) {
            if (len > maximo) {
              maximo = len;
            }
          }
          max_libre_ = maximo;
        }
        bytes_usados_ += tam;
        return true;
      }
      max_libre_ = mayor_visto;
    }
    if (pasada == 0) {
      Desalojar(tam);
    }
  }
  ++estadisticas_.sin_sitio;
  return false;
}

void AlmacenGeometria::Devolver(uint32_t offset, uint32_t tam) {
  auto it = std::lower_bound(libres_.begin(), libres_.end(), std::make_pair(offset, 0u));
  const bool junta_prev = it != libres_.begin() && (it - 1)->first + (it - 1)->second == offset;
  const bool junta_sig = it != libres_.end() && offset + tam == it->first;
  uint32_t nuevo_tam = tam;
  if (junta_prev && junta_sig) {
    (it - 1)->second += tam + it->second;
    nuevo_tam = (it - 1)->second;
    libres_.erase(it);
  } else if (junta_prev) {
    (it - 1)->second += tam;
    nuevo_tam = (it - 1)->second;
  } else if (junta_sig) {
    it->first = offset;
    it->second += tam;
    nuevo_tam = it->second;
  } else {
    libres_.insert(it, {offset, tam});
  }
  if (nuevo_tam > max_libre_) {
    max_libre_ = nuevo_tam;
  }
}

void AlmacenGeometria::DevolverLote(const std::vector<std::pair<uint32_t, uint32_t>>& lote) {
  if (lote.empty()) {
    return;
  }
  // Small batches (e.g. incremental sweep or 1-8 finished blocks): insert directly into sorted libres_
  // in O(k * (log N + shift)) without touching the rest of libres_ or running a full std::sort.
  if (lote.size() <= 8) {
    for (const auto& [off, tam] : lote) {
      Devolver(off, tam);
    }
    return;
  }
  // Larger batches: sort only the k incoming blocks (O(k log k)), then linear-merge + coalesce with the
  // already-sorted libres_ (O(N + k)) into reusable libres_tmp_ (zero heap alloc/free in steady state).
  lote_ordenado_.assign(lote.begin(), lote.end());
  std::sort(lote_ordenado_.begin(), lote_ordenado_.end());
  libres_tmp_.clear();
  libres_tmp_.reserve(libres_.size() + lote_ordenado_.size());
  size_t i = 0;
  size_t j = 0;
  const size_t ni = libres_.size();
  const size_t nj = lote_ordenado_.size();
  uint32_t maximo = 0;
  const auto emitir = [&](const std::pair<uint32_t, uint32_t>& seg) {
    if (!libres_tmp_.empty() && libres_tmp_.back().first + libres_tmp_.back().second == seg.first) {
      libres_tmp_.back().second += seg.second;
    } else {
      libres_tmp_.push_back(seg);
    }
    if (libres_tmp_.back().second > maximo) {
      maximo = libres_tmp_.back().second;
    }
  };
  while (i < ni && j < nj) {
    if (libres_[i].first <= lote_ordenado_[j].first) {
      emitir(libres_[i++]);
    } else {
      emitir(lote_ordenado_[j++]);
    }
  }
  while (i < ni) {
    emitir(libres_[i++]);
  }
  while (j < nj) {
    emitir(lote_ordenado_[j++]);
  }
  libres_.swap(libres_tmp_);
  max_libre_ = maximo;
}

void AlmacenGeometria::SoltarBloque(Entrada& e) {
  if (!e.tam) {
    return;
  }
  InvalidarSlot(e.slot_id);
  bytes_usados_ -= e.tam;
  if (Terminado(e.trabajo)) {
    Devolver(e.offset, e.tam);
  } else {
    pendientes_.push_back({e.offset, e.tam, e.trabajo});
  }
  e.tam = 0;
  e.offset = 0;
  e.trabajo = 0;
}

uint32_t AlmacenGeometria::AsignarSlot(Entrada& e) {
  uint32_t id;
  if (!free_slots_.empty()) {
    id = free_slots_.back();
    free_slots_.pop_back();
    Slot& s = slots_[id];
    s.entrada = &e;
    if (++s.gen == 0) {
      s.gen = 1;
    }
  } else {
    id = uint32_t(slots_.size());
    slots_.push_back(Slot{1u, 0u, &e});
  }
  e.slot_id = id;
  return id;
}

void AlmacenGeometria::InvalidarSlot(uint32_t id) noexcept {
  if (id < slots_.size()) {
    if (++slots_[id].gen == 0) {
      slots_[id].gen = 1;
    }
  }
}

void AlmacenGeometria::LiberarSlot(uint32_t id) noexcept {
  if (id < slots_.size()) {
    Slot& s = slots_[id];
    s.entrada = nullptr;
    if (++s.gen == 0) {
      s.gen = 1;
    }
    free_slots_.push_back(id);
  }
}

uint32_t AlmacenGeometria::AlocarEntrada() {
  if (!entradas_libres_.empty()) {
    const uint32_t idx = entradas_libres_.back();
    entradas_libres_.pop_back();
    return idx;
  }
  const uint32_t idx = entradas_usadas_++;
  if (idx % kEntradasPorBloque == 0) {
    entradas_bloques_.push_back(std::make_unique<std::array<Entrada, kEntradasPorBloque>>());
  }
  return idx;
}

void AlmacenGeometria::LiberarEntrada(uint32_t idx) noexcept {
  entradas_libres_.push_back(idx);
}

void AlmacenGeometria::RehashTabla(size_t nueva_cap) {
  std::vector<TablaHueco> nueva(nueva_cap);
  const size_t mask = nueva_cap - 1;
  for (const TablaHueco& h : tabla_hash_) {
    if (h.estado != 1) {
      continue;
    }
    size_t pos = size_t(h.clave) & mask;
    while (nueva[pos].estado == 1) {
      pos = (pos + 1) & mask;
    }
    nueva[pos] = {h.clave, h.idx, 1};
  }
  tabla_hash_.swap(nueva);
  tabla_ocupados_ = tabla_vivos_;
}

AlmacenGeometria::Entrada* AlmacenGeometria::BuscarOInsertar(uint64_t clave, bool& nueva) {
  if (tabla_hash_.empty()) [[unlikely]] {
    tabla_hash_.assign(kTablaCapInicial, {});
  } else if (tabla_vivos_ * 2 >= tabla_hash_.size()) [[unlikely]] {
    RehashTabla(tabla_hash_.size() * 2);
  } else if (tabla_ocupados_ * 3 >= tabla_hash_.size() * 2) [[unlikely]] {
    RehashTabla(tabla_hash_.size());
  }
  const size_t mask = tabla_hash_.size() - 1;
  size_t pos = size_t(clave) & mask;
  size_t primer_tombstone = SIZE_MAX;
  while (true) {
    TablaHueco& h = tabla_hash_[pos];
    if (h.estado == 1) {
      if (h.clave == clave) {
        nueva = false;
        return &EntradaDe(h.idx);
      }
    } else if (h.estado == 2) {
      if (primer_tombstone == SIZE_MAX) {
        primer_tombstone = pos;
      }
    } else {
      const size_t dst_pos = (primer_tombstone != SIZE_MAX) ? primer_tombstone : pos;
      TablaHueco& dst = tabla_hash_[dst_pos];
      if (dst.estado == 0) {
        ++tabla_ocupados_;
      }
      const uint32_t idx = AlocarEntrada();
      dst.clave = clave;
      dst.idx = idx;
      dst.estado = 1;
      ++tabla_vivos_;
      Entrada& e = EntradaDe(idx);
      e = Entrada{};
      AsignarSlot(e);
      nueva = true;
      return &e;
    }
    pos = (pos + 1) & mask;
  }
}

void AlmacenGeometria::Desalojar(uint32_t necesarios) {
  // The blocks not used in this frame or the last, oldest first, until an eighth of the store (or what is needed)
  // is free again. Batch-returns freed runs in O(K log K) instead of O(N^2) per-block vector inserts.
  std::vector<std::pair<uint32_t, Entrada*>> candidatas;
  candidatas.reserve(tabla_vivos_ / 4);
  for (const TablaHueco& h : tabla_hash_) {
    if (h.estado != 1) {
      continue;
    }
    Entrada& e = EntradaDe(h.idx);
    if (e.tam && fotograma_ >= e.fotograma && fotograma_ - e.fotograma >= 2u) {
      candidatas.emplace_back(e.fotograma, &e);
    }
  }
  std::sort(candidatas.begin(), candidatas.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  const uint64_t objetivo = std::max<uint64_t>(necesarios, bytes_total_ / 8);
  uint64_t liberados = 0;
  lote_trabajo_.clear();
  for (const auto& [fotograma, e] : candidatas) {
    if (liberados >= objetivo) {
      break;
    }
    liberados += e->tam;
    ++estadisticas_.desalojos;
    InvalidarSlot(e->slot_id);
    bytes_usados_ -= e->tam;
    if (Terminado(e->trabajo)) {
      lote_trabajo_.emplace_back(e->offset, e->tam);
    } else {
      pendientes_.push_back({e->offset, e->tam, e->trabajo});
    }
    e->tam = 0;
    e->offset = 0;
    e->trabajo = 0;
    e->epoca = 0;  // the next lookup checks it again (and may admit it again)
  }
  // What was freed earlier and is done by now.
  if (!pendientes_.empty()) {
    size_t destino = 0;
    for (size_t i = 0; i < pendientes_.size(); ++i) {
      if (Terminado(pendientes_[i].trabajo)) {
        lote_trabajo_.emplace_back(pendientes_[i].offset, pendientes_[i].tam);
      } else {
        if (destino != i) {
          pendientes_[destino] = pendientes_[i];
        }
        ++destino;
      }
    }
    pendientes_.resize(destino);
  }
  DevolverLote(lote_trabajo_);
}

void AlmacenGeometria::BarrerIncremental() {
  const size_t n_huecos = tabla_hash_.size();
  if (!n_huecos) {
    return;
  }
  const uint64_t limite_suave = std::min<uint64_t>(bytes_total_ / 8 * 7, uint64_t(96) << 20);
  const bool desalojar_suave = bytes_usados_ > limite_suave || tabla_vivos_ >= 16000;
  const bool purgar_vacias = tabla_vivos_ >= 12000;
  if (!desalojar_suave && !purgar_vacias) {
    return;
  }
  if (cubeta_barrido_ >= n_huecos) {
    cubeta_barrido_ = 0;
  }
  // Scan ~1/128th of the flat open-addressed table per frame: reaps expired one-off entries once
  // tabla_vivos_ >= 12,000, and gently evicts cold blocks (> 300 frames idle, or >= 90 frames when near
  // memory cap) without stop-the-world Desalojar() stalls.
  const size_t huecos_paso = std::min<size_t>(n_huecos, std::max<size_t>(512, n_huecos / 128));
  const uint64_t presupuesto_suave = bytes_total_ / 64;
  const uint32_t edad_desalojo = bytes_usados_ > bytes_total_ / 8 * 7 ? 90u : 300u;
  uint64_t liberados_suave = 0;
  lote_trabajo_.clear();
  for (size_t paso = 0; paso < huecos_paso; ++paso) {
    const size_t b = cubeta_barrido_;
    if (++cubeta_barrido_ >= n_huecos) {
      cubeta_barrido_ = 0;
    }
    TablaHueco& h = tabla_hash_[b];
    if (h.estado != 1) {
      continue;
    }
    Entrada& e = EntradaDe(h.idx);
    if (!e.tam) {
      if (purgar_vacias && fotograma_ > e.fotograma && fotograma_ - e.fotograma > 180u) {
        const uint64_t clave = h.clave;
        ConjuntoRapida& set = rapida_[clave & (kConjuntosRapida - 1)];
        if (set.clave0 == clave) {
          set.clave0 = 0;
          set.entrada0 = nullptr;
        }
        if (set.clave1 == clave) {
          set.clave1 = 0;
          set.entrada1 = nullptr;
        }
        LiberarSlot(e.slot_id);
        LiberarEntrada(h.idx);
        h.estado = 2;
        h.idx = UINT32_MAX;
        --tabla_vivos_;
      }
    } else if (desalojar_suave && liberados_suave < presupuesto_suave && fotograma_ >= e.fotograma &&
               fotograma_ - e.fotograma >= edad_desalojo) {
      liberados_suave += e.tam;
      ++estadisticas_.desalojos;
      InvalidarSlot(e.slot_id);
      bytes_usados_ -= e.tam;
      if (Terminado(e.trabajo)) {
        lote_trabajo_.emplace_back(e.offset, e.tam);
      } else {
        pendientes_.push_back({e.offset, e.tam, e.trabajo});
      }
      e.tam = 0;
      e.offset = 0;
      e.trabajo = 0;
      e.epoca = 0;
      e.vistas_iguales = 0;
    }
  }
  if (!lote_trabajo_.empty()) {
    DevolverLote(lote_trabajo_);
  }
}

}  // namespace fh1::deko
