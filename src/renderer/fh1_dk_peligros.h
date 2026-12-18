// FH1-nx - deko3d renderer: per-image RAW/WAR/WAW hazard tracking and Maxwell tiled-cache sizing.
//
// Pure, self-contained C++20 logic (no deko3d headers) so both the Switch renderer and host unit tests compile it
// directly. Tracks dynamic (UsageRender) images by their swap-proof ImagenDk::serie between fragment/full barriers,
// eliminating false fragment barriers on unrelated passes and copies while guaranteeing exact synchronization for
// draws, clears, 3D copies, and zero-copy image swaps.

#pragma once

#include <array>
#include <cstdint>

namespace fh1::nativo {

// Exact per-image hazard tracker within a single barrier epoch (reset on every DkBarrier_Fragments | Image or
// DkBarrier_Full | Image). Fixed-capacity inline sets with 64-bit bloom pre-filters: zero heap allocations, O(1) fast
// path, and conservative overflow fallback (any capacity overflow forces a barrier on the next check).
class RastreadorPeligros {
 public:
  // vinte67 (2026-12-16, full-rate env-map races): capacities raised 32->64 series / 16->64 copy rects.
  // A full-rate dynamic-cubemap refresh registers up to 54 slice copies (9 mips x 6 faces) in one barrier
  // epoch; at 16 rects the tracker overflowed on every such refresh and forced a conservative fragment
  // barrier per refresh (~89 extra fragment barriers/frame and ~1.5 ms GPU/frame at env rate 1.0 vs 1/8,
  // measured in fh1nx_002.log). Exact per-image tracking now covers a whole refresh; overflow beyond the
  // enlarged capacity still forces a barrier (conservative fallback unchanged, just rarer). Memory cost is
  // ~2 KB per tracker (4 x 64 series + 64 rects) and Contiene stays behind the bloom pre-filter.
  static constexpr uint32_t kMaxImagenes = 64;
  static constexpr uint32_t kMaxCopias = 64;

  void AlBarrera() {
    escritas_.Limpiar();
    escritas_no_copia_.Limpiar();
    escritas_copia_.Limpiar();
    leidas_.Limpiar();
    n_copias_ = 0;
    desbordado_ = false;
    ++epoca_barrera_;
    ++epoca_escritura_;
  }

  uint64_t EpocaBarrera() const { return epoca_barrera_; }
  uint64_t EpocaEscritura() const { return epoca_escritura_; }
  bool Desbordado() const { return desbordado_; }
  // vinte67: cumulative capacity-overflow events since construction (not reset by AlBarrera), so the
  // 10 s report can show whether the enlarged capacity still overflows in real frames.
  uint64_t Desbordes() const { return desbordes_; }
  bool TieneActividad() const { return desbordado_ || escritas_.n != 0 || leidas_.n != 0; }
  bool TieneEscrituras() const { return desbordado_ || escritas_.n != 0; }
  bool TieneLecturasOCopias() const { return desbordado_ || leidas_.n != 0 || escritas_copia_.n != 0; }
  bool TieneCopias() const { return n_copias_ != 0; }

  // RAW hazard: a shader draw is about to sample `serie`.
  bool RequiereBarreraLectura(uint64_t serie) const {
    if (!serie) {
      return false;
    }
    return desbordado_ || escritas_.Contiene(serie);
  }

  // WAR or copy-then-render WAW hazard: a clear or render pass is about to bind/write `serie`.
  bool RequiereBarreraEscritura(uint64_t serie) const {
    if (!serie) {
      return false;
    }
    return desbordado_ || leidas_.Contiene(serie) || escritas_copia_.Contiene(serie);
  }

  // Pass targets check: any target read since the last barrier (WAR) or written by Copiar3D (WAW/ZCULL safety).
  bool RequiereBarreraPase(const uint64_t* series, uint32_t n) const {
    if (desbordado_) {
      return true;
    }
    for (uint32_t i = 0; i < n; ++i) {
      const uint64_t s = series[i];
      if (s && (leidas_.Contiene(s) || escritas_copia_.Contiene(s))) {
        return true;
      }
    }
    return false;
  }

  // 3D copy hazard check (Copiar3D): RAW on source, WAR on destination, WAW against prior non-copy writes to
  // destination, or overlapping-rect WAW against prior Copiar3D writes to the same destination.
  bool RequiereBarreraCopia(uint64_t serie_origen, uint64_t serie_destino, uint32_t dx, uint32_t dy, uint32_t ancho,
                            uint32_t alto, bool permitir_cadena = true) const {
    if (desbordado_) {
      return true;
    }
    if (!permitir_cadena && n_copias_ > 0) {
      return true;
    }
    if (serie_origen && escritas_.Contiene(serie_origen)) {
      return true;  // RAW: source was written by a draw, clear, or earlier copy
    }
    if (serie_destino && (leidas_.Contiene(serie_destino) || escritas_no_copia_.Contiene(serie_destino))) {
      return true;  // WAR (destination was read) or WAW (destination was drawn/cleared)
    }
    if (serie_destino) {
      for (uint32_t i = 0; i < n_copias_; ++i) {
        const RectCopia& r = copias_[i];
        if (r.destino == serie_destino && dx < r.dx + r.ancho && r.dx < dx + ancho && dy < r.dy + r.alto &&
            r.dy < dy + alto) {
          return true;  // WAW: overlapping copy into the same destination
        }
      }
    }
    return false;
  }

  void RegistrarLectura(uint64_t serie) {
    if (serie && !leidas_.Anadir(serie)) {
      desbordado_ = true;
      ++desbordes_;
      ++epoca_escritura_;
    }
  }

  void RegistrarEscrituraNoCopia(uint64_t serie) {
    if (!serie) {
      return;
    }
    bool nueva = false;
    if (!escritas_.Anadir(serie, &nueva) || !escritas_no_copia_.Anadir(serie)) {
      desbordado_ = true;
      ++desbordes_;
      ++epoca_escritura_;
    } else if (nueva) {
      ++epoca_escritura_;
    }
  }

  void RegistrarCopia(uint64_t serie_origen, uint64_t serie_destino, uint32_t dx, uint32_t dy, uint32_t ancho,
                      uint32_t alto) {
    if (serie_origen && !leidas_.Anadir(serie_origen)) {
      desbordado_ = true;
      ++epoca_escritura_;
    }
    if (serie_destino) {
      bool nueva = false;
      if (!escritas_.Anadir(serie_destino, &nueva) || !escritas_copia_.Anadir(serie_destino)) {
        desbordado_ = true;
        ++desbordes_;
        ++epoca_escritura_;
      } else if (nueva) {
        ++epoca_escritura_;
      }
      if (n_copias_ < kMaxCopias) {
        copias_[n_copias_++] = {serie_destino, dx, dy, ancho, alto};
      } else {
        desbordado_ = true;
        ++desbordes_;
        ++epoca_escritura_;
      }
    }
  }

 private:
  struct ConjuntoSeries {
    uint64_t mascara = 0;
    uint32_t n = 0;
    std::array<uint64_t, kMaxImagenes> datos{};

    void Limpiar() {
      mascara = 0;
      n = 0;
    }

    bool Contiene(uint64_t serie) const {
      const uint64_t bit = uint64_t(1) << (serie & 63u);
      if ((mascara & bit) == 0) {
        return false;
      }
      for (uint32_t i = 0; i < n; ++i) {
        if (datos[i] == serie) {
          return true;
        }
      }
      return false;
    }

    bool Anadir(uint64_t serie, bool* nuevo = nullptr) {
      const uint64_t bit = uint64_t(1) << (serie & 63u);
      if ((mascara & bit) != 0) {
        for (uint32_t i = 0; i < n; ++i) {
          if (datos[i] == serie) {
            return true;
          }
        }
      }
      if (n >= kMaxImagenes) {
        return false;
      }
      datos[n++] = serie;
      mascara |= bit;
      if (nuevo) {
        *nuevo = true;
      }
      return true;
    }
  };

  struct RectCopia {
    uint64_t destino = 0;
    uint32_t dx = 0, dy = 0, ancho = 0, alto = 0;
  };

  ConjuntoSeries escritas_{};
  ConjuntoSeries escritas_no_copia_{};
  ConjuntoSeries escritas_copia_{};
  ConjuntoSeries leidas_{};
  std::array<RectCopia, kMaxCopias> copias_{};
  uint32_t n_copias_ = 0;
  bool desbordado_ = false;
  uint64_t desbordes_ = 0;
  uint64_t epoca_barrera_ = 1;
  uint64_t epoca_escritura_ = 1;
};

// Selects Maxwell GM20B tiled-cache tile dimensions (power-of-two multiples of 16 in [16, 256]).
// When `tamano_fijo == 0` (auto), targets <= 64 KB per tile inside Tegra X1's 256 KB L2 cache so color+depth
// read-modify-write traffic stays L2-resident while leaving ~192 KB for textures, shaders, and uniforms.
inline void TamanoTeselaTiledCache(uint32_t bytes_por_pixel, int32_t tamano_fijo, uint32_t& ancho_out,
                                   uint32_t& alto_out) {
  if (tamano_fijo > 0) {
    uint32_t t = 16;
    const uint32_t pedido = uint32_t(tamano_fijo);
    while (t < 256 && (t << 1) <= pedido) {
      t <<= 1;
    }
    ancho_out = t;
    alto_out = t;
    return;
  }
  if (bytes_por_pixel <= 4) {
    ancho_out = 128;
    alto_out = 128;
  } else if (bytes_por_pixel <= 8) {
    ancho_out = 128;
    alto_out = 64;
  } else if (bytes_por_pixel <= 16) {
    ancho_out = 64;
    alto_out = 64;
  } else if (bytes_por_pixel <= 32) {
    ancho_out = 64;
    alto_out = 32;
  } else {
    ancho_out = 32;
    alto_out = 32;
  }
}

}  // namespace fh1::nativo
