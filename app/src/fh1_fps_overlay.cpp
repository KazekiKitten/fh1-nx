// FH1-nx: native zero-overhead Forza Horizon-styled FPS overlay. See fh1_fps_overlay.h.

#include "fh1_fps_overlay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/window.h>
#include <rex/ui/windowed_app_context.h>

#if defined(__SWITCH__)
#include <switch.h>

#include "fh1_dk_lsfg.h"
#endif

#include "config/host_config.h"
#include "live/live.h"
#include "ui/hostui/fh1_archive.h"
#include "ui/hostui/vector_font.h"

REXCVAR_DEFINE_STRING(fh1_fps_overlay, "off", "FH1",
                      "Native Forza Horizon FPS overlay: off (default), on, or detailed. Live (settings menu, "
                      "PERFORMANCE page)");
REXCVAR_DEFINE_DOUBLE(fh1_fps_overlay_x, -1.0, "FH1",
                      "FPS overlay X position in 1280x720 title coordinates (-1 = auto top-right)");
REXCVAR_DEFINE_DOUBLE(fh1_fps_overlay_y, -1.0, "FH1",
                      "FPS overlay Y position in 1280x720 title coordinates (-1 = auto top-right)");

namespace fh1::fps_overlay {
namespace {

using pinyon_shift::hostui::Fh1Archive;
using pinyon_shift::hostui::GlyphBitmap;
using pinyon_shift::hostui::VectorFont;

constexpr float kDisplayTitlePx = 30.0f;
constexpr float kLabelTitlePx = 15.0f;
// Rebuild text/quad geometry at 4 Hz (every 250 ms) during steady gameplay; drag/mode/scale changes rebuild live.
constexpr uint64_t kPeriodoTextoNs = 250'000'000ull;

// Same font members as HostUi (app/pinyon/src/ui/hostui/host_ui.cpp).
constexpr const char* kDisplayFontMembers[2] = {"eru_vector_aa.dt", "e_vector_aa.dt"};
constexpr const char* kLabelFontMembers[2] = {"bru_vector_aa.dt", "b_vector_aa.dt"};

// Exact character sets baked into the single RGBA8 atlas.
constexpr std::string_view kDisplayChars = " 0123456789.-/";
constexpr std::string_view kLabelChars =
    " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.%/-+:!?,()[]'\"_<>#@|&=";

uint64_t AhoraNs() {
#if defined(__SWITCH__)
  return armTicksToNs(armGetSystemTick());
#else
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count());
#endif
}

// ---- Cross-thread shared state (lock-free on hot paths) ----

std::atomic<uint8_t> g_modo{uint8_t(Modo::kOff)};
std::atomic<bool> g_vivo{false};
// Bumped on OFF -> active transitions so stale pre-disable swap intervals & EMA reset cleanly.
std::atomic<uint32_t> g_generacion_modo{0};
std::atomic<uint64_t> g_activado_en_ns{0};

// CVar-sourced position updates (startup load or external CVar change).
std::atomic<float> g_cvar_pos_x{-1.0f};
std::atomic<float> g_cvar_pos_y{-1.0f};
std::atomic<uint32_t> g_cvar_pos_gen{0};

// Coalesced deferred position persistence (paint thread -> UI thread), packed as (int32_t x_tenths, int32_t y_tenths).
std::atomic<uint64_t> g_guardar_pos_packed{0};
std::atomic<bool> g_guardado_pendiente{false};
std::atomic<bool> g_guardando_pos_propia{false};

uint64_t EmpaquetarPos(float x, float y) {
  const auto ix = static_cast<uint32_t>(static_cast<int32_t>(std::lround(x * 10.0f)));
  const auto iy = static_cast<uint32_t>(static_cast<int32_t>(std::lround(y * 10.0f)));
  return (uint64_t(iy) << 32) | uint64_t(ix);
}

void DesempaquetarPos(uint64_t packed, float& x_out, float& y_out) {
  const auto ix = static_cast<int32_t>(static_cast<uint32_t>(packed & 0xFFFFFFFFull));
  const auto iy = static_cast<int32_t>(static_cast<uint32_t>(packed >> 32));
  x_out = float(ix) * 0.1f;
  y_out = float(iy) * 0.1f;
}

// Rarely accessed config/window state (protected only during Configurar, Apagar, lazy font load, and drag release).
std::mutex g_config_mtx;
std::filesystem::path g_game_data_root;
std::filesystem::path g_config_path;
std::function<rex::ui::Window*()> g_obtener_ventana;

// Lock-free SPSC swap timestamp queue (producer: command/recorder thread, consumer: presenter paint thread).
constexpr uint32_t kColaTam = 64;
std::array<uint64_t, kColaTam> g_cola_swaps_ns{};
std::atomic<uint32_t> g_cola_escritura{0};
std::atomic<uint32_t> g_cola_lectura{0};

// Latest smoothed telemetry written by AlSwap (relaxed atomics: independent display scalars).
std::atomic<float> g_tel_gpu_ms{0.0f};
std::atomic<float> g_tel_cpu_ms{0.0f};
std::atomic<float> g_tel_dec_ms{-1.0f};
std::atomic<float> g_tel_rec_ms{0.0f};
std::atomic<float> g_tel_dr_scale{1.0f};
std::atomic<uint32_t> g_tel_draws{0};

// Recorder-thread-only EMA state for AlSwap.
uint32_t g_ema_gen = 0;
bool g_ema_iniciado = false;
float g_ema_gpu_ms = 0.0f;
float g_ema_cpu_ms = 0.0f;
float g_ema_dec_ms = -1.0f;
float g_ema_rec_ms = 0.0f;
float g_ema_draws = 0.0f;

void SincronizarModoDesdeCvar() {
  const Modo nuevo = ParsearModo(REXCVAR_GET(fh1_fps_overlay));
  const uint8_t previo = g_modo.load(std::memory_order_relaxed);
  if (previo == uint8_t(Modo::kOff) && nuevo != Modo::kOff) {
    g_activado_en_ns.store(AhoraNs(), std::memory_order_relaxed);
    g_generacion_modo.fetch_add(1, std::memory_order_release);
  }
  g_modo.store(uint8_t(nuevo), std::memory_order_release);
}

void SincronizarPosicionDesdeCvar() {
  if (g_guardando_pos_propia.load(std::memory_order_relaxed)) {
    return;
  }
  g_cvar_pos_x.store(float(REXCVAR_GET(fh1_fps_overlay_x)), std::memory_order_relaxed);
  g_cvar_pos_y.store(float(REXCVAR_GET(fh1_fps_overlay_y)), std::memory_order_relaxed);
  g_cvar_pos_gen.fetch_add(1, std::memory_order_release);
}

void PersistirPosicionEnHiloUi() {
  if (!g_vivo.load(std::memory_order_acquire)) {
    g_guardado_pendiente.store(false, std::memory_order_release);
    return;
  }
  g_guardado_pendiente.store(false, std::memory_order_release);
  float x = 0.0f, y = 0.0f;
  DesempaquetarPos(g_guardar_pos_packed.load(std::memory_order_acquire), x, y);
  x = std::round(x);
  y = std::round(y);

  char lit_x[32], lit_y[32];
  std::snprintf(lit_x, sizeof(lit_x), "%.1f", x);
  std::snprintf(lit_y, sizeof(lit_y), "%.1f", y);

  g_guardando_pos_propia.store(true, std::memory_order_relaxed);
  rex::cvar::SetFlagByName("fh1_fps_overlay_x", lit_x);
  rex::cvar::SetFlagByName("fh1_fps_overlay_y", lit_y);
  g_guardando_pos_propia.store(false, std::memory_order_relaxed);

  std::filesystem::path config_path;
  {
    std::lock_guard<std::mutex> lock(g_config_mtx);
    config_path = g_config_path;
  }
  if (config_path.empty()) {
    return;
  }
  if (auto text = pinyon_shift::config::ReadFile(config_path)) {
    std::string updated = pinyon_shift::config::SetValue(*text, "fh1_fps_overlay_x", lit_x);
    updated = pinyon_shift::config::SetValue(updated, "fh1_fps_overlay_y", lit_y);
    if (updated != *text) {
      if (!pinyon_shift::config::WriteAtomically(config_path, updated)) {
        REXLOG_WARN("[fps-overlay] could not save position to {}", rex::path_to_utf8(config_path));
      }
    }
  }
}

void ProgramarGuardadoPosicion(float x, float y) {
  g_guardar_pos_packed.store(EmpaquetarPos(x, y), std::memory_order_release);
  if (g_guardado_pendiente.exchange(true, std::memory_order_acq_rel)) {
    return;  // an earlier UI-thread callback is already queued and will read the latest coords
  }
  std::lock_guard<std::mutex> lock(g_config_mtx);
  if (!g_vivo.load(std::memory_order_acquire) || !g_obtener_ventana) {
    g_guardado_pendiente.store(false, std::memory_order_release);
    return;
  }
  if (rex::ui::Window* window = g_obtener_ventana()) {
    window->app_context().CallInUIThreadDeferred([] { PersistirPosicionEnHiloUi(); });
  } else {
    g_guardado_pendiente.store(false, std::memory_order_release);
  }
}

// ---- Single RGBA8 atlas packer (both game fonts + 4x4 white patch) ----

struct EmpaquetadorAtlas {
  static constexpr int kPadding = 2;
  static constexpr uint32_t kMaxHeight = 1024;

  uint32_t width = 512;
  uint32_t height = 0;
  int shelf_x = kPadding;
  int shelf_y = kPadding;
  int shelf_h = 0;
  std::vector<uint8_t> rgba;

  explicit EmpaquetadorAtlas(uint32_t w) : width(w) {
    Crecer(128);
    // Reserve a 4x4 solid white block at (1, 1)..(4, 4) for slanted/solid cards without a second texture bind.
    for (int y = 1; y <= 4; ++y) {
      for (int x = 1; x <= 4; ++x) {
        const size_t at = (size_t(y) * width + size_t(x)) * 4;
        rgba[at + 0] = 255;
        rgba[at + 1] = 255;
        rgba[at + 2] = 255;
        rgba[at + 3] = 255;
      }
    }
    shelf_x = 8;
    shelf_y = kPadding;
    shelf_h = 6;
  }

  void Crecer(uint32_t min_h) {
    uint32_t h = std::max<uint32_t>(height, 64);
    while (h < min_h && h < kMaxHeight) h *= 2;
    h = std::min(h, kMaxHeight);
    if (h <= height) return;
    std::vector<uint8_t> nuevo(size_t(width) * h * 4, 0);
    // White-transparent (255,255,255,0) like GlyphAtlas::Grow so linear filtering produces fringe-free edges.
    for (size_t i = 0; i < nuevo.size(); i += 4) {
      nuevo[i + 0] = 255;
      nuevo[i + 1] = 255;
      nuevo[i + 2] = 255;
    }
    if (!rgba.empty()) {
      std::memcpy(nuevo.data(), rgba.data(), rgba.size());
    }
    rgba = std::move(nuevo);
    height = h;
  }

  void HornearFuente(const VectorFont& font, float pixels_per_em, std::string_view chars,
                     FuenteHorneada& out) {
    out = FuenteHorneada{};
    out.pixels_per_em = pixels_per_em;
    out.ascent = font.ascent() * pixels_per_em;
    out.descent = font.descent() * pixels_per_em;

    for (char ch : chars) {
      const unsigned char c = static_cast<unsigned char>(ch);
      if (c >= 128 || out.glifos[c].valido) continue;
      const VectorFont::Glyph* glyph = font.Find(uint32_t(c));
      if (!glyph) {
        if (c == ' ') {
          out.glifos[c].advance = pixels_per_em * 0.25f;
          out.glifos[c].valido = true;
        } else if (const VectorFont::Glyph* fallback = font.Find(uint32_t('?'))) {
          glyph = fallback;
        } else {
          continue;
        }
      }
      if (!glyph) continue;
      const GlyphBitmap bmp = font.Rasterize(*glyph, pixels_per_em);
      GlifoAscii& g = out.glifos[c];
      g.advance = glyph->advance * pixels_per_em;
      g.width = float(bmp.width);
      g.height = float(bmp.height);
      g.left = float(bmp.left);
      g.top = float(bmp.top);
      g.valido = true;
      if (bmp.width > 0 && bmp.height > 0) {
        if (shelf_x + bmp.width + kPadding > int(width)) {
          shelf_x = kPadding;
          shelf_y += shelf_h + kPadding;
          shelf_h = 0;
        }
        if (uint32_t(shelf_y + bmp.height + kPadding) > height) {
          Crecer(uint32_t(shelf_y + bmp.height + kPadding));
        }
        if (uint32_t(shelf_y + bmp.height + kPadding) <= height &&
            shelf_x + bmp.width + kPadding <= int(width)) {
          const int dst_x = shelf_x;
          const int dst_y = shelf_y;
          for (int row = 0; row < bmp.height; ++row) {
            for (int col = 0; col < bmp.width; ++col) {
              const size_t at = (size_t(dst_y + row) * width + size_t(dst_x + col)) * 4;
              rgba[at + 3] = bmp.alpha[size_t(row) * size_t(bmp.width) + size_t(col)];
            }
          }
          g.u0 = float(dst_x);
          g.v0 = float(dst_y);
          g.u1 = float(dst_x + bmp.width);
          g.v1 = float(dst_y + bmp.height);
          shelf_x += bmp.width + kPadding;
          shelf_h = std::max(shelf_h, bmp.height);
        } else {
          g.width = 0.0f;
          g.height = 0.0f;
        }
      }
    }
  }

  void NormalizarUvs(FuenteHorneada& fuente) const {
    const float inv_w = 1.0f / float(width);
    const float inv_h = 1.0f / float(height);
    for (GlifoAscii& g : fuente.glifos) {
      if (g.valido && g.width > 0.0f && g.height > 0.0f) {
        g.u0 *= inv_w;
        g.v0 *= inv_h;
        g.u1 *= inv_w;
        g.v1 *= inv_h;
      }
    }
  }
};

// ---- Paint-thread-only state (Presenter Paint thread or UI thread, never concurrent) ----

struct EstadoPintado {
  bool fuentes_intentadas = false;
  bool fuentes_ok = false;
  std::optional<VectorFont> fuente_display;
  std::optional<VectorFont> fuente_label;

  AtlasMetricas atlas;
  std::vector<uint8_t> atlas_rgba;
  uint32_t atlas_w = 0;
  uint32_t atlas_h = 0;
  uint64_t atlas_version = 0;
  int32_t display_px_horneado = 0;
  int32_t label_px_horneado = 0;

  VentanaFps ventana;
  EstadoArrastre arrastre;
  ConstructorQuads quads;

  uint32_t ultima_gen_modo = 0;
  uint32_t ultima_gen_pos = 0;
  uint32_t ultima_rev_toast = 0;
  bool ultimo_toast_activo = false;
  std::string ultimo_toast_titulo;
  std::string ultimo_toast_cuerpo;
  Modo ultimo_modo = Modo::kOff;
  bool ultimo_con_ping = false;
  bool ultimo_con_fg = false;
  float ultimo_cx = -1.0f;
  float ultimo_cy = -1.0f;
  float ultimo_scale = -1.0f;
  uint64_t ultimo_refresco_ns = 0;
  bool geometria_valida = false;

  bool AsegurarFuentes() {
    if (fuentes_intentadas) return fuentes_ok;
    fuentes_intentadas = true;

    std::filesystem::path root;
    {
      std::lock_guard<std::mutex> lock(g_config_mtx);
      root = g_game_data_root;
    }
    if (root.empty()) {
      REXLOG_WARN("[fps-overlay] game_data_root is empty; cannot load Fonts.zip");
      return false;
    }
    const auto fonts_path = root / "media" / "ui" / "Fonts.zip";
    auto archive = Fh1Archive::Open(fonts_path);
    if (!archive) {
      REXLOG_WARN("[fps-overlay] cannot open {} (FPS overlay needs unpacked game_root/media/ui/Fonts.zip)",
                  rex::path_to_utf8(fonts_path));
      return false;
    }
    auto cargar = [&](const char* const (&nombres)[2], std::optional<VectorFont>& destino) {
      for (const char* nombre : nombres) {
        if (auto bytes = archive->Read(nombre)) {
          destino = VectorFont::Parse(*bytes);
          if (destino) return true;
        }
      }
      return false;
    };
    if (!cargar(kDisplayFontMembers, fuente_display) || !cargar(kLabelFontMembers, fuente_label)) {
      REXLOG_WARN("[fps-overlay] could not parse FH1 vector fonts from {}", rex::path_to_utf8(fonts_path));
      fuente_display.reset();
      fuente_label.reset();
      return false;
    }
    fuentes_ok = true;
    REXLOG_INFO("[fps-overlay] loaded game vector fonts from {}", rex::path_to_utf8(fonts_path));
    return true;
  }

  bool AsegurarAtlas(float canvas_scale) {
    const int32_t disp_px = std::max(8, int32_t(std::lround(kDisplayTitlePx * canvas_scale)));
    const int32_t lbl_px = std::max(6, int32_t(std::lround(kLabelTitlePx * canvas_scale)));
    if (atlas_version != 0 && disp_px == display_px_horneado && lbl_px == label_px_horneado) {
      return true;
    }
    const uint32_t width = canvas_scale > 1.75f ? 1024u : 512u;
    EmpaquetadorAtlas pack(width);
    AtlasMetricas metricas{};
    pack.HornearFuente(*fuente_display, float(disp_px), kDisplayChars, metricas.display);
    pack.HornearFuente(*fuente_label, float(lbl_px), kLabelChars, metricas.label);
    pack.NormalizarUvs(metricas.display);
    pack.NormalizarUvs(metricas.label);
    metricas.white_u = 3.0f / float(pack.width);
    metricas.white_v = 3.0f / float(pack.height);
    metricas.scale = canvas_scale;

    atlas = metricas;
    atlas_rgba = std::move(pack.rgba);
    atlas_w = pack.width;
    atlas_h = pack.height;
    display_px_horneado = disp_px;
    label_px_horneado = lbl_px;
    ++atlas_version;
    geometria_valida = false;
    REXLOG_INFO("[fps-overlay] baked {}x{} single font atlas (scale {:.2f}, display {}px, label {}px)",
                atlas_w, atlas_h, canvas_scale, disp_px, lbl_px);
    return true;
  }
};

EstadoPintado g_pintado;

}  // namespace

void Configurar(std::filesystem::path game_data_root, std::filesystem::path config_path,
                std::function<rex::ui::Window*()> obtener_ventana) {
  {
    std::lock_guard<std::mutex> lock(g_config_mtx);
    g_game_data_root = std::move(game_data_root);
    g_config_path = std::move(config_path);
    g_obtener_ventana = std::move(obtener_ventana);
  }
#if defined(__SWITCH__)
  // Reference-counted in libnx; initialize once on the UI thread before the paint thread polls touch.
  hidInitialize();
  hidInitializeTouchScreen();
#endif
  static bool callbacks_registrados = false;
  if (!callbacks_registrados) {
    callbacks_registrados = true;
    rex::cvar::RegisterChangeCallback(
        "fh1_fps_overlay", [](std::string_view, std::string_view) { SincronizarModoDesdeCvar(); });
    rex::cvar::RegisterChangeCallback(
        "fh1_fps_overlay_x", [](std::string_view, std::string_view) { SincronizarPosicionDesdeCvar(); });
    rex::cvar::RegisterChangeCallback(
        "fh1_fps_overlay_y", [](std::string_view, std::string_view) { SincronizarPosicionDesdeCvar(); });
  }
  SincronizarPosicionDesdeCvar();
  SincronizarModoDesdeCvar();
  g_vivo.store(true, std::memory_order_release);
}

void Apagar() {
  g_vivo.store(false, std::memory_order_release);
  g_modo.store(uint8_t(Modo::kOff), std::memory_order_relaxed);
  std::lock_guard<std::mutex> lock(g_config_mtx);
  g_obtener_ventana = nullptr;
}

bool Activo() {
  if (!g_vivo.load(std::memory_order_relaxed)) return false;
  return g_modo.load(std::memory_order_relaxed) != uint8_t(Modo::kOff) || forza::LiveHasHudToast();
}

void AlSwap(uint64_t ahora_ns, float gpu_ms, float cpu_ms, float dec_ms, float rec_ms, float dr_scale,
            uint32_t frame_draws) {
  if (g_modo.load(std::memory_order_relaxed) == uint8_t(Modo::kOff)) {
    return;
  }

  const uint32_t gen = g_generacion_modo.load(std::memory_order_acquire);
  if (gen != g_ema_gen) {
    g_ema_gen = gen;
    g_ema_iniciado = false;
  }

  // Push exact swap timestamp into the lock-free SPSC queue.
  const uint32_t w = g_cola_escritura.load(std::memory_order_relaxed);
  const uint32_t r = g_cola_lectura.load(std::memory_order_acquire);
  if (w - r < kColaTam) {
    g_cola_swaps_ns[w & (kColaTam - 1)] = ahora_ns;
    g_cola_escritura.store(w + 1, std::memory_order_release);
  }

  // Light EMA for Detailed mode timings so GPU/CPU/draws stay readable without frame-to-frame jitter.
  constexpr float kAlpha = 0.20f;
  if (!g_ema_iniciado) {
    g_ema_iniciado = true;
    g_ema_gpu_ms = gpu_ms;
    g_ema_cpu_ms = cpu_ms;
    g_ema_dec_ms = dec_ms;
    g_ema_rec_ms = rec_ms;
    g_ema_draws = float(frame_draws);
  } else {
    g_ema_gpu_ms += (gpu_ms - g_ema_gpu_ms) * kAlpha;
    g_ema_cpu_ms += (cpu_ms - g_ema_cpu_ms) * kAlpha;
    if (dec_ms >= 0.0f) {
      g_ema_dec_ms = g_ema_dec_ms >= 0.0f ? (g_ema_dec_ms + (dec_ms - g_ema_dec_ms) * kAlpha) : dec_ms;
    } else {
      g_ema_dec_ms = -1.0f;
    }
    g_ema_rec_ms += (rec_ms - g_ema_rec_ms) * kAlpha;
    g_ema_draws += (float(frame_draws) - g_ema_draws) * kAlpha;
  }

  g_tel_gpu_ms.store(g_ema_gpu_ms, std::memory_order_relaxed);
  g_tel_cpu_ms.store(g_ema_cpu_ms, std::memory_order_relaxed);
  g_tel_dec_ms.store(g_ema_dec_ms, std::memory_order_relaxed);
  g_tel_rec_ms.store(g_ema_rec_ms, std::memory_order_relaxed);
  g_tel_dr_scale.store(dr_scale, std::memory_order_relaxed);
  g_tel_draws.store(uint32_t(std::lround(std::max(0.0f, g_ema_draws))), std::memory_order_relaxed);
}

CuadroOverlay PrepararCuadro(uint32_t rt_w, uint32_t rt_h, int32_t guest_x, int32_t guest_y,
                             uint32_t guest_w, uint32_t guest_h, bool permitir_arrastre) {
  CuadroOverlay out{};
  const Modo modo = Modo(g_modo.load(std::memory_order_relaxed));
  const bool tiene_toast_hint = forza::LiveHasHudToast();
  if ((modo == Modo::kOff && !tiene_toast_hint) || !g_vivo.load(std::memory_order_acquire) || !rt_w || !rt_h) {
    return out;
  }

  if (!g_pintado.AsegurarFuentes()) {
    return out;
  }

  // Fit 1280x720 title space into the painted guest rect (exact same math as HostUi::ComputeCanvas).
  const float gw = guest_w ? float(guest_w) : float(rt_w);
  const float gh = guest_h ? float(guest_h) : float(rt_h);
  const float gx = guest_w ? float(guest_x) : 0.0f;
  const float gy = guest_w ? float(guest_y) : 0.0f;
  const float canvas_scale = std::min(gw / EstadoArrastre::kAnchoTitulo, gh / EstadoArrastre::kAltoTitulo);
  if (canvas_scale <= 0.0f) {
    return out;
  }
  const float canvas_x = gx + (gw - EstadoArrastre::kAnchoTitulo * canvas_scale) * 0.5f;
  const float canvas_y = gy + (gh - EstadoArrastre::kAltoTitulo * canvas_scale) * 0.5f;

  if (!g_pintado.AsegurarAtlas(canvas_scale)) {
    return out;
  }

  const int32_t ping_ms = (modo == Modo::kDetailed) ? forza::LiveServerPingMs() : -1;
  const bool con_ping = (modo == Modo::kDetailed && ping_ms >= 0);
#if defined(__SWITCH__)
  const bool con_fg = (modo != Modo::kOff) && fh1::deko::lsfg::Active();
  const float fg_fps = con_fg ? fh1::deko::lsfg::ShownFps() : 0.0f;
#else
  const bool con_fg = false;
  const float fg_fps = 0.0f;
#endif
  EstadoArrastre::Resultado arr{};
  const DimensionesCaja dim = CajaParaModo(modo, con_ping, con_fg);
  if (modo != Modo::kOff) {
    // Reset swap history if the overlay was turned OFF and back ON, discarding only timestamps older than activation.
    const uint32_t gen_modo = g_generacion_modo.load(std::memory_order_acquire);
    uint64_t minimo_ns = 0;
    if (gen_modo != g_pintado.ultima_gen_modo) {
      g_pintado.ultima_gen_modo = gen_modo;
      g_pintado.ventana.Reiniciar();
      minimo_ns = g_activado_en_ns.load(std::memory_order_relaxed);
      g_pintado.geometria_valida = false;
    }

    // Apply startup / external CVar position updates.
    const uint32_t gen_pos = g_cvar_pos_gen.load(std::memory_order_acquire);
    if (gen_pos != g_pintado.ultima_gen_pos) {
      g_pintado.ultima_gen_pos = gen_pos;
      g_pintado.arrastre.AplicarPosicionGuardada(g_cvar_pos_x.load(std::memory_order_relaxed),
                                                 g_cvar_pos_y.load(std::memory_order_relaxed));
      g_pintado.geometria_valida = false;
    }

    // Drain all new swap timestamps from the lock-free SPSC queue.
    uint32_t r = g_cola_lectura.load(std::memory_order_relaxed);
    const uint32_t w = g_cola_escritura.load(std::memory_order_acquire);
    while (r != w) {
      const uint64_t ts = g_cola_swaps_ns[r & (kColaTam - 1)];
      if (ts >= minimo_ns) {
        g_pintado.ventana.RegistrarSwap(ts);
      }
      ++r;
    }
    g_cola_lectura.store(r, std::memory_order_release);

    // Poll Switch touchscreen shared memory (~20 ns, no syscall) for dragging.
    std::array<PuntoToque, 16> toques{};
    size_t n_toques = 0;
#if defined(__SWITCH__)
    HidTouchScreenState touch{};
    if (hidGetTouchScreenStates(&touch, 1) != 0 && touch.count > 0) {
      const size_t n = std::min<size_t>(size_t(touch.count), toques.size());
      const float sx = float(rt_w) / EstadoArrastre::kAnchoTitulo;
      const float sy = float(rt_h) / EstadoArrastre::kAltoTitulo;
      for (size_t i = 0; i < n; ++i) {
        const float rt_x = float(touch.touches[i].x) * sx;
        const float rt_y = float(touch.touches[i].y) * sy;
        toques[n_toques++] = {
            touch.touches[i].finger_id,
            (rt_x - canvas_x) / canvas_scale,
            (rt_y - canvas_y) / canvas_scale,
        };
      }
    }
#endif
    arr = g_pintado.arrastre.Actualizar(toques.data(), n_toques, dim.ancho, dim.alto, permitir_arrastre);
    if (arr.fin_arrastre_guardable) {
      ProgramarGuardadoPosicion(g_pintado.arrastre.pos_x, g_pintado.arrastre.pos_y);
    }
  }

  const uint64_t ahora_ns = AhoraNs();
  const bool canvas_cambio = std::fabs(canvas_x - g_pintado.ultimo_cx) > 0.25f ||
                             std::fabs(canvas_y - g_pintado.ultimo_cy) > 0.25f ||
                             std::fabs(canvas_scale - g_pintado.ultimo_scale) > 0.001f;
  const bool modo_cambio = modo != g_pintado.ultimo_modo;
  const bool ping_vis_cambio = con_ping != g_pintado.ultimo_con_ping;
  const bool fg_vis_cambio = con_fg != g_pintado.ultimo_con_fg;
  const bool texto_vencido = !g_pintado.geometria_valida ||
                             (ahora_ns - g_pintado.ultimo_refresco_ns >= kPeriodoTextoNs);

  // Check Forza Live HUD toast only when revision changed, visibility flipped, or at 4 Hz for expiry.
  const uint32_t toast_rev = forza::LiveHudToastRevision();
  bool toast_cambio = (toast_rev != g_pintado.ultima_rev_toast) ||
                      (tiene_toast_hint != g_pintado.ultimo_toast_activo);
  if (toast_cambio || (tiene_toast_hint && texto_vencido)) {
    std::string t_title, t_body;
    const bool live_activo = forza::LivePeekHudToast(t_title, t_body);
    if (live_activo != g_pintado.ultimo_toast_activo || t_title != g_pintado.ultimo_toast_titulo ||
        t_body != g_pintado.ultimo_toast_cuerpo) {
      g_pintado.ultimo_toast_activo = live_activo;
      g_pintado.ultimo_toast_titulo = std::move(t_title);
      g_pintado.ultimo_toast_cuerpo = std::move(t_body);
      toast_cambio = true;
    }
    g_pintado.ultima_rev_toast = toast_rev;
  }

  if (texto_vencido || toast_cambio || arr.movido || arr.estado_visual_cambio || modo_cambio ||
      ping_vis_cambio || fg_vis_cambio || canvas_cambio) {
    g_pintado.quads.Reiniciar(canvas_x, canvas_y, canvas_scale, g_pintado.atlas);
    if (modo != Modo::kOff) {
      ResumenFps resumen{};
      g_pintado.ventana.Calcular(ahora_ns, resumen.fps, resumen.frame_ms, resumen.fps_1pct_low, resumen.valid);
      resumen.fg_active = con_fg;
      resumen.fg_fps = fg_fps;
      if (modo == Modo::kDetailed) {
        resumen.gpu_ms = g_tel_gpu_ms.load(std::memory_order_relaxed);
        resumen.cpu_ms = g_tel_cpu_ms.load(std::memory_order_relaxed);
        resumen.dec_ms = g_tel_dec_ms.load(std::memory_order_relaxed);
        resumen.rec_ms = g_tel_rec_ms.load(std::memory_order_relaxed);
        resumen.dr_scale = g_tel_dr_scale.load(std::memory_order_relaxed);
        resumen.draws = g_tel_draws.load(std::memory_order_relaxed);
        resumen.ping_ms = ping_ms;
      }

      float bx = 0.0f, by = 0.0f;
      g_pintado.arrastre.PosicionEfectiva(dim.ancho, dim.alto, bx, by);
      ConstruirGeometriaOverlay(g_pintado.quads, g_pintado.atlas, modo, resumen, bx, by,
                                g_pintado.arrastre.arrastrando);
    }
    if (g_pintado.ultimo_toast_activo) {
      ConstruirGeometriaToast(g_pintado.quads, g_pintado.atlas, g_pintado.ultimo_toast_titulo,
                              g_pintado.ultimo_toast_cuerpo);
    }

    g_pintado.ultimo_modo = modo;
    g_pintado.ultimo_con_ping = con_ping;
    g_pintado.ultimo_con_fg = con_fg;
    g_pintado.ultimo_cx = canvas_x;
    g_pintado.ultimo_cy = canvas_y;
    g_pintado.ultimo_scale = canvas_scale;
    if (texto_vencido || modo_cambio || ping_vis_cambio || fg_vis_cambio || toast_cambio) {
      g_pintado.ultimo_refresco_ns = ahora_ns;
    }
    g_pintado.geometria_valida = true;
  }

  out.dibujar = g_pintado.quads.index_count() > 0;
  out.atlas_rgba = g_pintado.atlas_rgba.empty() ? nullptr : g_pintado.atlas_rgba.data();
  out.atlas_w = g_pintado.atlas_w;
  out.atlas_h = g_pintado.atlas_h;
  out.atlas_version = g_pintado.atlas_version;
  out.vertices = g_pintado.quads.vertices();
  out.vertex_count = g_pintado.quads.vertex_count();
  out.indices = g_pintado.quads.indices();
  out.index_count = g_pintado.quads.index_count();
  return out;
}

}  // namespace fh1::fps_overlay
