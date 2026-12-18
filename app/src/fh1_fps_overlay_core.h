// FH1-nx: pure logic for the native Forza Horizon-styled FPS overlay (metrics, touch dragging, layout, quads).
// No Switch, deko3d, or SDK dependencies so host unit tests (tools/tests/fps_overlay_test.cpp) can verify every path.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace fh1::fps_overlay {

enum class Modo : uint8_t {
  kOff = 0,
  kOn = 1,
  kDetailed = 2,
};

// Matches rex::ui::ImmediateVertex and kVsUi in fh1_dk_presentador.cpp (20 bytes).
struct Vertex {
  float x = 0.0f;
  float y = 0.0f;
  float u = 0.0f;
  float v = 0.0f;
  uint32_t color = 0;  // RGBA8 little-endian: r | (g << 8) | (b << 16) | (a << 24)
};
static_assert(sizeof(Vertex) == 20, "Vertex must stay tightly packed for kVsUi");

constexpr uint32_t Rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 255) {
  return (r & 0xFFu) | ((g & 0xFFu) << 8) | ((b & 0xFFu) << 16) | ((a & 0xFFu) << 24);
}

// Case-insensitive parser for fh1_fps_overlay ("off" / "on" / "detailed").
inline Modo ParsearModo(std::string_view texto) {
  auto eq = [](std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
      unsigned char ca = static_cast<unsigned char>(a[i]);
      unsigned char cb = static_cast<unsigned char>(b[i]);
      if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
      if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
      if (ca != cb) return false;
    }
    return true;
  };
  if (eq(texto, "on") || eq(texto, "1") || eq(texto, "simple") || eq(texto, "true")) {
    return Modo::kOn;
  }
  if (eq(texto, "detailed") || eq(texto, "2") || eq(texto, "detail") || eq(texto, "full")) {
    return Modo::kDetailed;
  }
  return Modo::kOff;
}

inline const char* NombreModo(Modo modo) {
  switch (modo) {
    case Modo::kOn:
      return "on";
    case Modo::kDetailed:
      return "detailed";
    case Modo::kOff:
    default:
      return "off";
  }
}

// ---- Accurate sliding-window FPS & 1% low calculator (zero heap allocations) ----

struct ResumenFps {
  float fps = 0.0f;
  float fps_1pct_low = 0.0f;
  float frame_ms = 0.0f;
  float gpu_ms = 0.0f;
  float cpu_ms = 0.0f;
  float dec_ms = -1.0f;  // < 0 when single command thread
  float rec_ms = 0.0f;
  float dr_scale = 1.0f;
  uint32_t draws = 0;
  int32_t ping_ms = -1;  // < 0 when offline or disconnected
  float fg_fps = 0.0f;   // live LSFG presented FPS (real + generated) when fg_active is true
  bool fg_active = false;
  bool valid = false;
};

class VentanaFps {
 public:
  static constexpr size_t kCapacidad = 64;
  // Intervals above 500 ms are loads, HOME suspends, or pauses: do not pollute FPS / 1% low.
  static constexpr uint64_t kMaxIntervaloNs = 500'000'000ull;
  // Average FPS over the most recent 500 ms of gameplay for sub-0.1 FPS stability + fast response.
  static constexpr uint64_t kVentanaMediaUs = 500'000ull;
  // If no frame has swapped for > 1.25 s, report 0 FPS rather than freezing on the last number.
  static constexpr uint64_t kTiempoInactivoNs = 1'250'000'000ull;

  void Reiniciar() {
    ultimo_ns_ = 0;
    escritura_ = 0;
    cantidad_ = 0;
  }

  // Called once per game swap with exact monotonic nanoseconds.
  void RegistrarSwap(uint64_t ahora_ns) {
    if (ultimo_ns_ != 0 && ahora_ns > ultimo_ns_) {
      const uint64_t dt_ns = ahora_ns - ultimo_ns_;
      if (dt_ns >= 100'000ull && dt_ns <= kMaxIntervaloNs) {  // [0.1 ms .. 500 ms]
        const uint32_t dt_us = static_cast<uint32_t>((dt_ns + 500ull) / 1000ull);
        intervalos_us_[escritura_ & (kCapacidad - 1)] = dt_us;
        ++escritura_;
        if (cantidad_ < kCapacidad) ++cantidad_;
      }
    }
    ultimo_ns_ = ahora_ns;
  }

  // Computes exact sliding-window FPS, average frametime, and 1% low FPS.
  // `ahora_ns` is optional (pass 0 to skip idle staleness timeout in unit tests).
  void Calcular(uint64_t ahora_ns, float& fps_out, float& frame_ms_out, float& low_1pct_out,
                bool& valid_out) const {
    if (cantidad_ == 0 || (ahora_ns != 0 && ultimo_ns_ != 0 && ahora_ns > ultimo_ns_ &&
                           ahora_ns - ultimo_ns_ > kTiempoInactivoNs)) {
      fps_out = 0.0f;
      frame_ms_out = 0.0f;
      low_1pct_out = 0.0f;
      valid_out = false;
      return;
    }

    // 1. Sliding 500 ms window for average FPS & frame time (at least 1 frame, up to cantidad_).
    uint64_t suma_us = 0;
    uint32_t n_media = 0;
    for (size_t i = 0; i < cantidad_; ++i) {
      const size_t idx = (escritura_ - 1 - i) & (kCapacidad - 1);
      const uint32_t dt = intervalos_us_[idx];
      suma_us += dt;
      ++n_media;
      if (suma_us >= kVentanaMediaUs && n_media >= 2) break;
    }
    const double avg_us = double(suma_us) / double(n_media);
    frame_ms_out = float(avg_us / 1000.0);
    fps_out = avg_us > 0.0 ? float(1'000'000.0 / avg_us) : 0.0f;

    // 2. 1% low FPS across the full ring (up to 64 recent frames): mean of slowest ceil(1% * N) frames.
    std::array<uint32_t, kCapacidad> copia{};
    for (size_t i = 0; i < cantidad_; ++i) {
      const size_t idx = (escritura_ - 1 - i) & (kCapacidad - 1);
      copia[i] = intervalos_us_[idx];
    }
    const size_t k_lentos = std::max<size_t>(1, (cantidad_ + 99) / 100);
    const size_t corte = cantidad_ - k_lentos;
    std::nth_element(copia.begin(), copia.begin() + std::ptrdiff_t(corte),
                     copia.begin() + std::ptrdiff_t(cantidad_));
    uint64_t suma_lentos = 0;
    for (size_t i = corte; i < cantidad_; ++i) suma_lentos += copia[i];
    const double slow_us = double(suma_lentos) / double(k_lentos);
    low_1pct_out = slow_us > 0.0 ? float(1'000'000.0 / slow_us) : 0.0f;
    valid_out = true;
  }

  uint64_t ultimo_ns() const { return ultimo_ns_; }
  size_t cantidad() const { return cantidad_; }

 private:
  std::array<uint32_t, kCapacidad> intervalos_us_{};
  uint64_t ultimo_ns_ = 0;
  size_t escritura_ = 0;
  size_t cantidad_ = 0;
};

// ---- Touch drag state machine (1280x720 title space) ----

struct PuntoToque {
  uint32_t id = 0;
  float x = 0.0f;  // 1280x720 title coordinates
  float y = 0.0f;
};

struct EstadoArrastre {
  static constexpr float kAnchoTitulo = 1280.0f;
  static constexpr float kAltoTitulo = 720.0f;
  static constexpr float kMargenPantalla = 12.0f;
  static constexpr float kPaddingToque = 16.0f;  // generous touch grab margin around the pill

  // Negative values mean "auto-place flush top-right" until the user drags it.
  float pos_x = -1.0f;
  float pos_y = -1.0f;
  bool personalizado = false;

  bool arrastrando = false;
  bool toco_fuera = false;  // prevents sliding from outside into the box from starting a drag
  uint32_t dedo_id = 0;
  float agarre_dx = 0.0f;
  float agarre_dy = 0.0f;
  float inicio_x = 0.0f;
  float inicio_y = 0.0f;

  void AplicarPosicionGuardada(float x, float y) {
    if (x >= 0.0f && y >= 0.0f) {
      pos_x = x;
      pos_y = y;
      personalizado = true;
    } else {
      pos_x = -1.0f;
      pos_y = -1.0f;
      personalizado = false;
    }
  }

  void PosicionEfectiva(float box_w, float box_h, float& x_out, float& y_out) const {
    float x = personalizado ? pos_x : (kAnchoTitulo - 20.0f - box_w);
    float y = personalizado ? pos_y : 20.0f;
    Clampar(x, y, box_w, box_h);
    x_out = x;
    y_out = y;
  }

  static void Clampar(float& x, float& y, float box_w, float box_h) {
    const float max_x = std::max(kMargenPantalla, kAnchoTitulo - kMargenPantalla - box_w);
    const float max_y = std::max(kMargenPantalla, kAltoTitulo - kMargenPantalla - box_h);
    x = std::clamp(x, kMargenPantalla, max_x);
    y = std::clamp(y, kMargenPantalla, max_y);
  }

  struct Resultado {
    bool movido = false;
    bool fin_arrastre_guardable = false;
    bool estado_visual_cambio = false;  // grab/release highlight transition
  };

  Resultado Actualizar(const PuntoToque* toques, size_t n_toques, float box_w, float box_h,
                       bool permitir_arrastre) {
    Resultado r{};
    if (!permitir_arrastre) {
      if (arrastrando) {
        arrastrando = false;
        r.estado_visual_cambio = true;
        const float dx = pos_x - inicio_x;
        const float dy = pos_y - inicio_y;
        if (dx * dx + dy * dy >= 1.0f) r.fin_arrastre_guardable = true;
      }
      toco_fuera = (n_toques > 0);
      return r;
    }

    if (n_toques == 0) {
      toco_fuera = false;
      if (arrastrando) {
        arrastrando = false;
        r.estado_visual_cambio = true;
        const float dx = pos_x - inicio_x;
        const float dy = pos_y - inicio_y;
        if (dx * dx + dy * dy >= 1.0f) r.fin_arrastre_guardable = true;
      }
      return r;
    }

    if (arrastrando) {
      const PuntoToque* activo = nullptr;
      for (size_t i = 0; i < n_toques; ++i) {
        if (toques[i].id == dedo_id) {
          activo = &toques[i];
          break;
        }
      }
      if (!activo) {
        arrastrando = false;
        r.estado_visual_cambio = true;
        const float dx = pos_x - inicio_x;
        const float dy = pos_y - inicio_y;
        if (dx * dx + dy * dy >= 1.0f) r.fin_arrastre_guardable = true;
        return r;
      }
      float nx = activo->x - agarre_dx;
      float ny = activo->y - agarre_dy;
      Clampar(nx, ny, box_w, box_h);
      if (std::fabs(nx - pos_x) >= 0.25f || std::fabs(ny - pos_y) >= 0.25f) {
        pos_x = nx;
        pos_y = ny;
        personalizado = true;
        r.movido = true;
      }
      return r;
    }

    // Not currently dragging: only grab on a fresh touch inside the hit box.
    if (toco_fuera) return r;

    float bx = 0.0f, by = 0.0f;
    PosicionEfectiva(box_w, box_h, bx, by);
    for (size_t i = 0; i < n_toques; ++i) {
      const PuntoToque& t = toques[i];
      if (t.x >= bx - kPaddingToque && t.x <= bx + box_w + kPaddingToque &&
          t.y >= by - kPaddingToque && t.y <= by + box_h + kPaddingToque) {
        arrastrando = true;
        dedo_id = t.id;
        pos_x = bx;
        pos_y = by;
        personalizado = true;
        inicio_x = bx;
        inicio_y = by;
        agarre_dx = t.x - bx;
        agarre_dy = t.y - by;
        r.estado_visual_cambio = true;
        return r;
      }
    }
    toco_fuera = true;
    return r;
  }
};

// ---- Pre-baked ASCII glyph table & zero-allocation Horizon-styled quad builder ----

struct GlifoAscii {
  float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
  float width = 0.0f;    // render-target pixels
  float height = 0.0f;   // render-target pixels
  float left = 0.0f;     // render-target pixels from pen
  float top = 0.0f;      // render-target pixels from baseline
  float advance = 0.0f;  // render-target pixels
  bool valido = false;
};

struct FuenteHorneada {
  std::array<GlifoAscii, 128> glifos{};
  float ascent = 0.0f;   // render-target pixels
  float descent = 0.0f;  // render-target pixels
  float pixels_per_em = 0.0f;

  float Medir(std::string_view texto) const {
    float w = 0.0f;
    for (char ch : texto) {
      const unsigned char c = static_cast<unsigned char>(ch);
      if (c < 128 && glifos[c].valido) w += glifos[c].advance;
    }
    return w;
  }
};

struct AtlasMetricas {
  FuenteHorneada display;  // eru_vector_aa.dt (heavy italic display, ~30 title px)
  FuenteHorneada label;    // bru_vector_aa.dt (condensed slab, ~15 title px)
  float white_u = 0.0f;
  float white_v = 0.0f;
  float scale = 1.0f;
};

struct DimensionesCaja {
  float ancho = 122.0f;
  float alto = 38.0f;
};

inline DimensionesCaja CajaParaModo(Modo modo, bool con_ping = false, bool con_fg = false) {
  if (modo == Modo::kDetailed) {
    return {con_fg ? 316.0f : 264.0f, con_ping ? 128.0f : 108.0f};
  }
  return {con_fg ? 212.0f : 136.0f, 38.0f};
}

// Fixed-capacity quad geometry buffer: zero heap allocations, single draw call.
class ConstructorQuads {
 public:
  static constexpr uint32_t kMaxQuads = 768;
  static constexpr uint32_t kMaxVertices = kMaxQuads * 4;
  static constexpr uint32_t kMaxIndices = kMaxQuads * 6;

  void Reiniciar(float canvas_x, float canvas_y, float canvas_scale, const AtlasMetricas& atlas) {
    nv_ = 0;
    ni_ = 0;
    cx_ = canvas_x;
    cy_ = canvas_y;
    scale_ = canvas_scale;
    atlas_ = &atlas;
  }

  // Draws a solid or horizontal-gradient quad in 1280x720 title coordinates (with optional top-edge slant).
  void Rectangulo(float x, float y, float w, float h, uint32_t col_izq, uint32_t col_der,
                  float sesgo = 0.0f) {
    if (nv_ + 4 > kMaxVertices || ni_ + 6 > kMaxIndices) return;
    const float x0 = cx_ + x * scale_;
    const float y0 = cy_ + y * scale_;
    const float x1 = x0 + w * scale_;
    const float y1 = y0 + h * scale_;
    const float sh = sesgo * scale_;
    const float wu = atlas_->white_u;
    const float wv = atlas_->white_v;
    const uint16_t base = static_cast<uint16_t>(nv_);
    vertices_[nv_++] = {x0 + sh, y0, wu, wv, col_izq};
    vertices_[nv_++] = {x1 + sh, y0, wu, wv, col_der};
    vertices_[nv_++] = {x1, y1, wu, wv, col_der};
    vertices_[nv_++] = {x0, y1, wu, wv, col_izq};
    indices_[ni_++] = base;
    indices_[ni_++] = uint16_t(base + 1);
    indices_[ni_++] = uint16_t(base + 2);
    indices_[ni_++] = base;
    indices_[ni_++] = uint16_t(base + 2);
    indices_[ni_++] = uint16_t(base + 3);
  }

  // Draws ASCII text using a pre-baked font, snapping pen to whole render-target pixels (matching HostUi::DrawText).
  // `align`: 0.0 = left, 1.0 = right. Returns width in title pixels.
  float Texto(const FuenteHorneada& fuente, std::string_view texto, float x, float baseline,
              uint32_t color, float align = 0.0f, bool sombra = true) {
    const float w_px = fuente.Medir(texto);
    const float pen_x0 = std::round(cx_ + x * scale_ - w_px * align);
    const float pen_y0 = std::round(cy_ + baseline * scale_);
    const auto emitir = [&](float dx, float dy, uint32_t col) {
      float pen_x = pen_x0 + dx;
      const float pen_y = pen_y0 + dy;
      for (char ch : texto) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 128) continue;
        const GlifoAscii& g = fuente.glifos[c];
        if (!g.valido) continue;
        if (g.width > 0.0f && g.height > 0.0f) {
          if (nv_ + 4 > kMaxVertices || ni_ + 6 > kMaxIndices) break;
          const float x0 = std::round(pen_x) + g.left;
          const float y0 = pen_y + g.top;
          const float x1 = x0 + g.width;
          const float y1 = y0 + g.height;
          const uint16_t base = static_cast<uint16_t>(nv_);
          vertices_[nv_++] = {x0, y0, g.u0, g.v0, col};
          vertices_[nv_++] = {x1, y0, g.u1, g.v0, col};
          vertices_[nv_++] = {x1, y1, g.u1, g.v1, col};
          vertices_[nv_++] = {x0, y1, g.u0, g.v1, col};
          indices_[ni_++] = base;
          indices_[ni_++] = uint16_t(base + 1);
          indices_[ni_++] = uint16_t(base + 2);
          indices_[ni_++] = base;
          indices_[ni_++] = uint16_t(base + 2);
          indices_[ni_++] = uint16_t(base + 3);
        }
        pen_x += g.advance;
      }
    };
    if (sombra) {
      const float sd = std::max(1.0f, std::round(scale_));
      emitir(sd, sd, Rgba(0, 0, 0, 185));
    }
    emitir(0.0f, 0.0f, color);
    return scale_ > 0.0f ? (w_px / scale_) : 0.0f;
  }

  const Vertex* vertices() const { return vertices_.data(); }
  uint32_t vertex_count() const { return nv_; }
  const uint16_t* indices() const { return indices_.data(); }
  uint32_t index_count() const { return ni_; }

 private:
  std::array<Vertex, kMaxVertices> vertices_{};
  std::array<uint16_t, kMaxIndices> indices_{};
  uint32_t nv_ = 0;
  uint32_t ni_ = 0;
  float cx_ = 0.0f;
  float cy_ = 0.0f;
  float scale_ = 1.0f;
  const AtlasMetricas* atlas_ = nullptr;
};

// Builds the Forza Horizon-styled overlay geometry (single texture, single draw call).
inline void ConstruirGeometriaOverlay(ConstructorQuads& q, const AtlasMetricas& atlas, Modo modo,
                                      const ResumenFps& r, float box_x, float box_y,
                                      bool arrastrando) {
  if (modo == Modo::kOff) return;
  const bool con_ping = (modo == Modo::kDetailed && r.ping_ms >= 0);
  const bool con_fg = r.fg_active;
  const DimensionesCaja dim = CajaParaModo(modo, con_ping, con_fg);

  // Horizon palette matching app/pinyon/src/ui/hostui/host_ui.cpp.
  constexpr uint32_t kBgLeft = Rgba(8, 6, 12, 212);
  constexpr uint32_t kBgRight = Rgba(12, 9, 18, 176);
  constexpr uint32_t kBgDragLeft = Rgba(24, 8, 22, 228);
  constexpr uint32_t kBgDragRight = Rgba(18, 10, 24, 198);
  constexpr uint32_t kMagenta = Rgba(230, 0, 126, 255);
  constexpr uint32_t kMagentaGlow = Rgba(230, 0, 126, 190);
  constexpr uint32_t kOrange = Rgba(255, 138, 32, 255);
  constexpr uint32_t kCoral = Rgba(255, 76, 76, 255);
  constexpr uint32_t kWhite = Rgba(255, 255, 255, 255);
  constexpr uint32_t kLabelDim = Rgba(205, 205, 218, 185);
  constexpr uint32_t kDivider = Rgba(255, 255, 255, 42);

  // Main slanted Horizon card + signature slanted magenta accent bar on the left edge.
  constexpr float kSkew = 5.0f;
  q.Rectangulo(box_x, box_y, dim.ancho, dim.alto, arrastrando ? kBgDragLeft : kBgLeft,
               arrastrando ? kBgDragRight : kBgRight, kSkew);
  q.Rectangulo(box_x, box_y, 5.0f, dim.alto, kMagenta, kMagenta, kSkew);
  if (arrastrando) {
    // Crisp top/bottom highlight rails while the user is dragging the pill.
    q.Rectangulo(box_x + kSkew, box_y, dim.ancho, 1.5f, kMagentaGlow, kMagentaGlow, 0.0f);
    q.Rectangulo(box_x, box_y + dim.alto - 1.5f, dim.ancho, 1.5f, kMagentaGlow, kMagentaGlow, 0.0f);
  }

  const uint32_t fps_color = !r.valid         ? kLabelDim
                             : r.fps >= 28.5f ? kWhite
                             : r.fps >= 22.0f ? kOrange
                                              : kCoral;

  char buf[48];
  if (con_fg) {
    if (r.valid) {
      const float fg_val = r.fg_fps > 0.0f ? r.fg_fps : r.fps;
      std::snprintf(buf, sizeof(buf), "%.1f/%.1f", r.fps, fg_val);
    } else {
      std::snprintf(buf, sizeof(buf), "--.-/--.-");
    }
  } else if (r.valid) {
    std::snprintf(buf, sizeof(buf), "%.1f", r.fps);
  } else {
    std::snprintf(buf, sizeof(buf), "--.-");
  }

  const float fps_x = box_x + 14.0f;
  const float fps_baseline = box_y + 29.0f;
  const float fps_w = q.Texto(atlas.display, buf, fps_x, fps_baseline, fps_color, 0.0f, true);
  q.Texto(atlas.label, con_fg ? "FPS/FG" : "FPS", fps_x + fps_w + 5.0f, fps_baseline - 1.0f, kLabelDim, 0.0f, true);

  if (modo == Modo::kOn) {
    return;
  }

  // ---- Detailed mode: frametime header + 3 compact telemetry rows (+ Row 4 server ping when online) ----
  const float right_x = box_x + dim.ancho - 10.0f;
  if (r.valid) {
    std::snprintf(buf, sizeof(buf), "%.1f MS", r.frame_ms);
  } else {
    std::snprintf(buf, sizeof(buf), "--.- MS");
  }
  q.Texto(atlas.label, buf, right_x, fps_baseline - 1.0f, kWhite, 1.0f, true);

  // Thin horizontal divider
  q.Rectangulo(box_x + 11.0f, box_y + 38.0f, dim.ancho - 20.0f, 1.0f, kDivider, kDivider, 0.0f);

  const float col1_lbl = box_x + 13.0f;
  const float col1_val = box_x + (con_fg ? 152.0f : 128.0f);
  const float col2_lbl = box_x + (con_fg ? 168.0f : 142.0f);
  const float col2_val = right_x;

  // Row 1: 1% LOW | DRAWS
  const float y1 = box_y + 57.0f;
  q.Texto(atlas.label, "1% LOW", col1_lbl, y1, kLabelDim, 0.0f, true);
  if (r.valid) {
    std::snprintf(buf, sizeof(buf), "%.1f", r.fps_1pct_low);
  } else {
    std::snprintf(buf, sizeof(buf), "--.-");
  }
  const uint32_t low_color = !r.valid                  ? kLabelDim
                             : r.fps_1pct_low >= 24.0f ? kWhite
                             : r.fps_1pct_low >= 18.0f ? kOrange
                                                       : kCoral;
  q.Texto(atlas.label, buf, col1_val, y1, low_color, 1.0f, true);

  q.Texto(atlas.label, "DRAWS", col2_lbl, y1, kLabelDim, 0.0f, true);
  std::snprintf(buf, sizeof(buf), "%u", r.draws);
  q.Texto(atlas.label, buf, col2_val, y1, kWhite, 1.0f, true);

  // Row 2: GPU | CPU
  const float y2 = box_y + 77.0f;
  q.Texto(atlas.label, "GPU", col1_lbl, y2, kLabelDim, 0.0f, true);
  std::snprintf(buf, sizeof(buf), "%.1f MS", r.gpu_ms);
  q.Texto(atlas.label, buf, col1_val, y2, kWhite, 1.0f, true);

  q.Texto(atlas.label, "CPU", col2_lbl, y2, kLabelDim, 0.0f, true);
  std::snprintf(buf, sizeof(buf), "%.1f MS", r.cpu_ms);
  q.Texto(atlas.label, buf, col2_val, y2, kWhite, 1.0f, true);

  // Row 3: DEC/REC (when split) or MODE | RES (live DR scale)
  const float y3 = box_y + 97.0f;
  if (r.dec_ms >= 0.0f) {
    q.Texto(atlas.label, "D/R", col1_lbl, y3, kLabelDim, 0.0f, true);
    std::snprintf(buf, sizeof(buf), "%.1f/%.1f", r.dec_ms, r.rec_ms);
    q.Texto(atlas.label, buf, col1_val, y3, kWhite, 1.0f, true);
  } else {
    q.Texto(atlas.label, "MODE", col1_lbl, y3, kLabelDim, 0.0f, true);
    q.Texto(atlas.label, "1-THR", col1_val, y3, kWhite, 1.0f, true);
  }

  q.Texto(atlas.label, "RES", col2_lbl, y3, kLabelDim, 0.0f, true);
  const float escala = std::clamp(r.dr_scale, 0.25f, 1.0f);
  const int pct = int(std::lround(escala * 100.0f));
  const int h_res = int(std::lround(720.0f * escala));
  if (pct >= 100) {
    std::snprintf(buf, sizeof(buf), "720P");
  } else {
    std::snprintf(buf, sizeof(buf), "%dP %d%%", h_res, pct);
  }
  q.Texto(atlas.label, buf, col2_val, y3, pct < 100 ? kOrange : kWhite, 1.0f, true);

  // Row 4 (only when online & connected): SERVER PING
  if (con_ping) {
    const float y4 = box_y + 117.0f;
    q.Texto(atlas.label, "SERVER PING", col1_lbl, y4, kLabelDim, 0.0f, true);
    std::snprintf(buf, sizeof(buf), "%d MS", int(r.ping_ms));
    const uint32_t ping_color = r.ping_ms < 80 ? kWhite : r.ping_ms < 150 ? kOrange : kCoral;
    q.Texto(atlas.label, buf, col2_val, y4, ping_color, 1.0f, true);
  }
}

// Normalizes UTF-8/ASCII text for the uppercase Horizon label font atlas without allocating.
inline size_t NormalizarTextoHud(std::string_view src, char* dst, size_t dst_cap) {
  if (!dst || dst_cap == 0) return 0;
  size_t n = 0;
  bool prev_space = true;
  for (size_t i = 0; i < src.size() && n + 1 < dst_cap; ++i) {
    unsigned char c = static_cast<unsigned char>(src[i]);
    if (c < 0x20 || c >= 0x7F) {
      if (c == '\n' || c == '\r' || c == '\t') {
        if (!prev_space) {
          dst[n++] = ' ';
          prev_space = true;
        }
      }
      continue;
    }
    if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
    if (c == ' ') {
      if (prev_space) continue;
      prev_space = true;
    } else {
      prev_space = false;
    }
    dst[n++] = static_cast<char>(c);
  }
  while (n > 0 && dst[n - 1] == ' ') --n;
  dst[n] = '\0';
  return n;
}

// Builds a Forza Horizon-styled top-center HUD toast banner (for invites, friends, chat, and online notices).
// Shares the same RGBA8 font atlas and single draw call as the FPS overlay; zero heap allocations.
inline void ConstruirGeometriaToast(ConstructorQuads& q, const AtlasMetricas& atlas,
                                    std::string_view title, std::string_view body) {
  if (title.empty() && body.empty()) return;

  char title_buf[96];
  char body_buf[224];
  const size_t t_len = NormalizarTextoHud(title, title_buf, sizeof(title_buf));
  const size_t b_len = NormalizarTextoHud(body, body_buf, sizeof(body_buf));
  if (t_len == 0 && b_len == 0) return;

  const float scale = atlas.scale > 0.0f ? atlas.scale : 1.0f;
  auto medir_title = [&](std::string_view sv) -> float { return atlas.label.Medir(sv) / scale; };

  constexpr float kMaxCardW = 760.0f;
  constexpr float kMinCardW = 320.0f;
  constexpr float kPadLeft = 18.0f;
  constexpr float kPadRight = 18.0f;
  constexpr float kMaxTextW = kMaxCardW - kPadLeft - kPadRight;

  // Trim title if absurdly wide.
  std::string_view t_sv(title_buf, t_len);
  while (t_sv.size() > 8 && medir_title(t_sv) > kMaxTextW) {
    t_sv.remove_suffix(1);
  }

  // Word-wrap body into up to 2 crisp lines.
  std::string_view b_line1;
  std::string_view b_line2;
  if (b_len > 0) {
    std::string_view full(body_buf, b_len);
    if (medir_title(full) <= kMaxTextW) {
      b_line1 = full;
    } else {
      size_t split = 0;
      size_t i = 0;
      while (i < full.size()) {
        size_t next = full.find(' ', i);
        if (next == std::string_view::npos) next = full.size();
        if (medir_title(full.substr(0, next)) <= kMaxTextW) {
          split = next;
          i = (next < full.size()) ? next + 1 : full.size();
        } else {
          break;
        }
      }
      if (split == 0) {
        // Hard split a single very long token.
        split = 1;
        while (split < full.size() && medir_title(full.substr(0, split + 1)) <= kMaxTextW) {
          ++split;
        }
      }
      b_line1 = full.substr(0, split);
      size_t rem = split;
      while (rem < full.size() && full[rem] == ' ') ++rem;
      if (rem < full.size()) {
        b_line2 = full.substr(rem);
        while (b_line2.size() > 4 && medir_title(b_line2) > kMaxTextW) {
          b_line2.remove_suffix(1);
        }
      }
    }
  }

  float content_w = medir_title(t_sv);
  if (!b_line1.empty()) content_w = std::max(content_w, medir_title(b_line1));
  if (!b_line2.empty()) content_w = std::max(content_w, medir_title(b_line2));
  const float card_w = std::clamp(content_w + kPadLeft + kPadRight + 8.0f, kMinCardW, kMaxCardW);
  const float card_h = !b_line2.empty() ? 80.0f : (!b_line1.empty() ? 60.0f : 38.0f);
  const float card_x = (EstadoArrastre::kAnchoTitulo - card_w) * 0.5f;
  const float card_y = 20.0f;
  constexpr float kSkew = 6.0f;

  constexpr uint32_t kBgLeft = Rgba(8, 6, 12, 226);
  constexpr uint32_t kBgRight = Rgba(16, 10, 24, 198);
  constexpr uint32_t kMagenta = Rgba(230, 0, 126, 255);
  constexpr uint32_t kMagentaRail = Rgba(230, 0, 126, 140);
  constexpr uint32_t kOrange = Rgba(255, 148, 36, 255);
  constexpr uint32_t kWhite = Rgba(255, 255, 255, 255);

  q.Rectangulo(card_x, card_y, card_w, card_h, kBgLeft, kBgRight, kSkew);
  q.Rectangulo(card_x, card_y, 6.0f, card_h, kMagenta, kMagenta, kSkew);
  q.Rectangulo(card_x + kSkew, card_y, card_w, 1.5f, kMagentaRail, Rgba(230, 0, 126, 40), 0.0f);

  const float text_x = card_x + kPadLeft;
  if (!t_sv.empty()) {
    q.Texto(atlas.label, t_sv, text_x, card_y + 24.0f, kOrange, 0.0f, true);
  }
  if (!b_line1.empty()) {
    const float y1 = t_sv.empty() ? (card_y + 24.0f) : (card_y + 46.0f);
    q.Texto(atlas.label, b_line1, text_x, y1, kWhite, 0.0f, true);
  }
  if (!b_line2.empty()) {
    const float y2 = t_sv.empty() ? (card_y + 46.0f) : (card_y + 67.0f);
    q.Texto(atlas.label, b_line2, text_x, y2, kWhite, 0.0f, true);
  }
}

}  // namespace fh1::fps_overlay
