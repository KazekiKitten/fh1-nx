// FH1-nx: host unit tests for the native Forza Horizon-styled FPS overlay (app/src/fh1_fps_overlay_core.h).
//   bash tools/tests/run_fps_overlay_test.sh

#include "fh1_fps_overlay_core.h"

#include <cmath>
#include <cstdio>

namespace {

using namespace fh1::fps_overlay;

int fallos = 0;

void Comprobar(bool condicion, const char* que) {
  if (!condicion) {
    std::fprintf(stderr, "FAIL: %s\n", que);
    ++fallos;
  }
}

bool Cerca(float a, float b, float tol = 0.15f) { return std::fabs(a - b) <= tol; }

AtlasMetricas CrearAtlasSintetico(float scale) {
  AtlasMetricas atlas{};
  atlas.scale = scale;
  atlas.white_u = 3.0f / 512.0f;
  atlas.white_v = 3.0f / 128.0f;
  auto poblar = [scale](FuenteHorneada& f, float px) {
    f.pixels_per_em = px * scale;
    f.ascent = px * 0.75f * scale;
    f.descent = px * 0.25f * scale;
    for (int c = 32; c < 127; ++c) {
      GlifoAscii& g = f.glifos[size_t(c)];
      g.valido = true;
      g.advance = (c == ' ' ? px * 0.25f : px * 0.55f) * scale;
      if (c != ' ') {
        g.width = px * 0.5f * scale;
        g.height = px * 0.75f * scale;
        g.left = 0.0f;
        g.top = -g.height;
        g.u0 = 0.1f;
        g.v0 = 0.1f;
        g.u1 = 0.2f;
        g.v1 = 0.2f;
      }
    }
  };
  poblar(atlas.display, 30.0f);
  poblar(atlas.label, 15.0f);
  return atlas;
}

void ProbarParseoModos() {
  Comprobar(ParsearModo("off") == Modo::kOff, "mode: off");
  Comprobar(ParsearModo("OFF") == Modo::kOff, "mode: OFF");
  Comprobar(ParsearModo("") == Modo::kOff, "mode: empty defaults off");
  Comprobar(ParsearModo("garbage") == Modo::kOff, "mode: unknown defaults off");
  Comprobar(ParsearModo("on") == Modo::kOn, "mode: on");
  Comprobar(ParsearModo("ON") == Modo::kOn, "mode: ON");
  Comprobar(ParsearModo("detailed") == Modo::kDetailed, "mode: detailed");
  Comprobar(ParsearModo("DETAILED") == Modo::kDetailed, "mode: DETAILED");
  Comprobar(ParsearModo("Detailed") == Modo::kDetailed, "mode: mixed-case Detailed");
  Comprobar(std::string_view(NombreModo(Modo::kOff)) == "off", "mode name: off");
  Comprobar(std::string_view(NombreModo(Modo::kOn)) == "on", "mode name: on");
  Comprobar(std::string_view(NombreModo(Modo::kDetailed)) == "detailed", "mode name: detailed");
}

void ProbarVentanaFps() {
  VentanaFps v;
  float fps = 0, ms = 0, low = 0;
  bool valid = false;

  // Empty -> invalid
  v.Calcular(0, fps, ms, low, valid);
  Comprobar(!valid && fps == 0.0f, "fps: empty window is invalid");

  // Steady 30 FPS (33.333 ms)
  uint64_t t = 1'000'000'000ull;
  for (int i = 0; i < 40; ++i) {
    v.RegistrarSwap(t);
    t += 33'333'333ull;
  }
  v.Calcular(t, fps, ms, low, valid);
  Comprobar(valid, "fps 30: valid");
  Comprobar(Cerca(fps, 30.0f, 0.05f), "fps 30: exact 30.0 FPS");
  Comprobar(Cerca(ms, 33.33f, 0.05f), "fps 30: exact 33.33 ms");
  Comprobar(Cerca(low, 30.0f, 0.05f), "fps 30: exact 30.0 1% low");

  // Long pause / load screen (2.5 s) should NOT pollute FPS or 1% low
  t += 2'500'000'000ull;
  v.RegistrarSwap(t);
  t += 33'333'333ull;
  v.RegistrarSwap(t);
  v.Calcular(t, fps, ms, low, valid);
  Comprobar(valid && Cerca(fps, 30.0f, 0.05f) && Cerca(low, 30.0f, 0.05f),
            "fps 30: >500 ms load pause filtered out");

  // Single 100 ms hitch among 64 frames -> 1% low reflects 10 FPS while average stays near 30 FPS
  v.Reiniciar();
  t = 10'000'000'000ull;
  v.RegistrarSwap(t);
  for (int i = 0; i < 63; ++i) {
    t += (i == 10) ? 100'000'000ull : 33'333'333ull;
    v.RegistrarSwap(t);
  }
  v.Calcular(t, fps, ms, low, valid);
  Comprobar(valid, "fps hitch: valid");
  Comprobar(Cerca(fps, 30.0f, 0.2f), "fps hitch: recent 500 ms average recovered to ~30 FPS");
  Comprobar(Cerca(low, 10.0f, 0.1f), "fps hitch: 1% low reports 10.0 FPS");

  // Idle staleness (>1.25 s without a swap) -> invalid / 0 FPS
  v.Calcular(t + 1'500'000'000ull, fps, ms, low, valid);
  Comprobar(!valid && fps == 0.0f, "fps idle: stale >1.25 s becomes invalid");

  // Steady 60 FPS
  v.Reiniciar();
  t = 20'000'000'000ull;
  for (int i = 0; i < 40; ++i) {
    v.RegistrarSwap(t);
    t += 16'666'667ull;
  }
  v.Calcular(t, fps, ms, low, valid);
  Comprobar(valid && Cerca(fps, 60.0f, 0.1f) && Cerca(low, 60.0f, 0.1f), "fps 60: exact 60.0 FPS");
}

void ProbarArrastre() {
  EstadoArrastre a;
  const DimensionesCaja compact = CajaParaModo(Modo::kOn);
  const DimensionesCaja detail = CajaParaModo(Modo::kDetailed);

  // Default auto top-right
  float bx = 0, by = 0;
  a.PosicionEfectiva(compact.ancho, compact.alto, bx, by);
  Comprobar(Cerca(bx, 1280.0f - 20.0f - compact.ancho, 0.01f) && Cerca(by, 20.0f, 0.01f),
            "drag: auto top-right placement");

  // Touch outside, then slide into the box -> must NOT start dragging
  PuntoToque fuera{1, 100.0f, 100.0f};
  auto r = a.Actualizar(&fuera, 1, compact.ancho, compact.alto, true);
  Comprobar(!a.arrastrando && !r.movido, "drag: outside touch ignored");
  PuntoToque deslizado{1, bx + 20.0f, by + 15.0f};
  r = a.Actualizar(&deslizado, 1, compact.ancho, compact.alto, true);
  Comprobar(!a.arrastrando && !r.movido, "drag: sliding in from outside does not grab");
  // Lift finger
  r = a.Actualizar(nullptr, 0, compact.ancho, compact.alto, true);
  Comprobar(!a.toco_fuera, "drag: lift resets toco_fuera");

  // Fresh touch inside generous padding starts drag
  PuntoToque agarre{7, bx - 10.0f, by + 10.0f};
  r = a.Actualizar(&agarre, 1, compact.ancho, compact.alto, true);
  Comprobar(a.arrastrando && r.estado_visual_cambio && !r.fin_arrastre_guardable,
            "drag: fresh touch in padding grabs");

  // Tap without moving -> release should NOT trigger disk save
  r = a.Actualizar(nullptr, 0, compact.ancho, compact.alto, true);
  Comprobar(!a.arrastrando && r.estado_visual_cambio && !r.fin_arrastre_guardable,
            "drag: tap without movement skips save");

  // Real drag with multi-touch distraction + clamping to left/bottom edges
  PuntoToque inicio{9, bx + 30.0f, by + 15.0f};
  a.Actualizar(&inicio, 1, compact.ancho, compact.alto, true);
  PuntoToque dos_dedos[2] = {{10, 600.0f, 300.0f}, {9, -50.0f, 900.0f}};
  r = a.Actualizar(dos_dedos, 2, compact.ancho, compact.alto, true);
  Comprobar(a.arrastrando && r.movido, "drag: tracks grabbed finger_id amidst multi-touch");
  Comprobar(Cerca(a.pos_x, EstadoArrastre::kMargenPantalla, 0.01f), "drag: clamped to left margin");
  Comprobar(Cerca(a.pos_y, 720.0f - EstadoArrastre::kMargenPantalla - compact.alto, 0.01f),
            "drag: clamped to bottom margin");

  // Release -> triggers save
  r = a.Actualizar(nullptr, 0, compact.ancho, compact.alto, true);
  Comprobar(!a.arrastrando && r.fin_arrastre_guardable, "drag: release after move requests save");

  // Switching to Detailed while parked at bottom-right clamps PosicionEfectiva without mutating pos_x/pos_y
  a.AplicarPosicionGuardada(1280.0f - 12.0f - compact.ancho, 720.0f - 12.0f - compact.alto);
  float dx = 0, dy = 0;
  a.PosicionEfectiva(detail.ancho, detail.alto, dx, dy);
  Comprobar(dx + detail.ancho <= 1280.0f - EstadoArrastre::kMargenPantalla + 0.01f,
            "drag: detailed mode clamped horizontally");
  Comprobar(dy + detail.alto <= 720.0f - EstadoArrastre::kMargenPantalla + 0.01f,
            "drag: detailed mode clamped vertically");

  // Opening settings menu mid-drag cancels drag cleanly and saves if moved
  a.AplicarPosicionGuardada(200.0f, 200.0f);
  PuntoToque g{3, 220.0f, 210.0f};
  a.Actualizar(&g, 1, compact.ancho, compact.alto, true);
  PuntoToque m{3, 320.0f, 260.0f};
  a.Actualizar(&m, 1, compact.ancho, compact.alto, true);
  r = a.Actualizar(&m, 1, compact.ancho, compact.alto, false);
  Comprobar(!a.arrastrando && r.estado_visual_cambio && r.fin_arrastre_guardable,
            "drag: disallowing drag mid-flight releases and persists new position");
}

void ProbarGeometria() {
  const AtlasMetricas atlas720 = CrearAtlasSintetico(1.0f);
  const AtlasMetricas atlas1080 = CrearAtlasSintetico(1.5f);
  ConstructorQuads q;

  ResumenFps res{};
  res.valid = true;
  res.fps = 29.8f;
  res.fps_1pct_low = 24.5f;
  res.frame_ms = 33.5f;
  res.gpu_ms = 27.4f;
  res.cpu_ms = 18.2f;
  res.dec_ms = 12.1f;
  res.rec_ms = 16.4f;
  res.dr_scale = 0.70f;
  res.draws = 1842;

  auto verificar_malla = [&](float rt_w, float rt_h, const char* etiqueta) {
    Comprobar(q.vertex_count() > 0 && q.index_count() > 0, etiqueta);
    Comprobar(q.vertex_count() <= ConstructorQuads::kMaxVertices, etiqueta);
    Comprobar(q.index_count() <= ConstructorQuads::kMaxIndices, etiqueta);
    Comprobar(q.index_count() % 6 == 0, etiqueta);
    for (uint32_t i = 0; i < q.index_count(); ++i) {
      Comprobar(q.indices()[i] < q.vertex_count(), "geometry: index in bounds");
    }
    for (uint32_t i = 0; i < q.vertex_count(); ++i) {
      const Vertex& v = q.vertices()[i];
      Comprobar(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.u) && std::isfinite(v.v),
                "geometry: finite vertex");
      Comprobar(v.x >= -10.0f && v.x <= rt_w + 10.0f && v.y >= -10.0f && v.y <= rt_h + 10.0f,
                "geometry: vertex inside render target");
    }
  };

  // Off emits nothing
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kOff, res, 1124.0f, 20.0f, false);
  Comprobar(q.vertex_count() == 0 && q.index_count() == 0, "geometry: off emits 0 quads");

  // Compact 720p
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kOn, res, 1124.0f, 20.0f, false);
  verificar_malla(1280.0f, 720.0f, "geometry: compact 720p");
  const uint32_t quads_compact = q.index_count() / 6;

  // Compact dragging adds 2 highlight rails (+2 quads)
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kOn, res, 1124.0f, 20.0f, true);
  Comprobar(q.index_count() / 6 == quads_compact + 2, "geometry: drag adds 2 highlight rails");

  // Detailed 1080p (split-thread + scaled DR)
  q.Reiniciar(0.0f, 0.0f, 1.5f, atlas1080);
  ConstruirGeometriaOverlay(q, atlas1080, Modo::kDetailed, res, 996.0f, 20.0f, false);
  verificar_malla(1920.0f, 1080.0f, "geometry: detailed 1080p split-thread");
  const uint32_t quads_detailed = q.index_count() / 6;
  Comprobar(quads_detailed > quads_compact && quads_detailed < ConstructorQuads::kMaxQuads,
            "geometry: detailed fits comfortably below kMaxQuads");

  // Detailed single-thread + 100% 720P + invalid FPS placeholder (offline: ping_ms = -1)
  res.dec_ms = -1.0f;
  res.dr_scale = 1.0f;
  res.ping_ms = -1;
  res.valid = false;
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kDetailed, res, 996.0f, 20.0f, false);
  verificar_malla(1280.0f, 720.0f, "geometry: detailed 720p single-thread placeholder");
  const uint32_t quads_detailed_offline = q.index_count() / 6;

  // Detailed online with live server ping expands height (+20 px) and emits Row 4 ("SERVER PING" + "<N> MS")
  const DimensionesCaja detail_off = CajaParaModo(Modo::kDetailed, false);
  const DimensionesCaja detail_on = CajaParaModo(Modo::kDetailed, true);
  Comprobar(Cerca(detail_on.ancho, detail_off.ancho, 0.01f) &&
                Cerca(detail_on.alto, detail_off.alto + 20.0f, 0.01f),
            "layout: detailed online box expands height by 20 px");
  Comprobar(Cerca(CajaParaModo(Modo::kOn, true).alto, CajaParaModo(Modo::kOn, false).alto, 0.01f),
            "layout: compact box ignores ping");

  res.valid = true;
  res.ping_ms = 42;
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kDetailed, res, 996.0f, 20.0f, false);
  verificar_malla(1280.0f, 720.0f, "geometry: detailed 720p online ping");
  const uint32_t quads_detailed_online = q.index_count() / 6;
  Comprobar(quads_detailed_online > quads_detailed_offline &&
                quads_detailed_online < ConstructorQuads::kMaxQuads,
            "geometry: detailed online ping adds row and fits below kMaxQuads");

  // Compact mode stays unchanged even if ping_ms >= 0
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kOn, res, 1124.0f, 20.0f, false);
  Comprobar(q.index_count() / 6 == quads_compact, "geometry: compact ignores ping_ms");

  // Detailed + online ping + long HUD toast together still fit inside kMaxQuads
  res.dec_ms = 12.1f;
  res.dr_scale = 0.70f;
  res.ping_ms = 185;
  q.Reiniciar(0.0f, 0.0f, 1.5f, atlas1080);
  ConstruirGeometriaOverlay(q, atlas1080, Modo::kDetailed, res, 996.0f, 20.0f, true);
  ConstruirGeometriaToast(
      q, atlas1080, "FORZA LIVE INVITE RECEIVED",
      "PLAYER GAMERTAG INVITED YOU TO A FREE ROAM SESSION IN COLORADO OPEN ONLINE MENU TO JOIN");
  verificar_malla(1920.0f, 1080.0f, "geometry: detailed online ping + toast 1080p");
  Comprobar(q.index_count() / 6 < ConstructorQuads::kMaxQuads,
            "geometry: detailed online ping + toast fits below kMaxQuads");

  // LSFG active widens card and renders "[fps]/[fg] FPS/FG" in both compact and detailed modes
  const DimensionesCaja compact_fg = CajaParaModo(Modo::kOn, false, true);
  const DimensionesCaja detail_fg = CajaParaModo(Modo::kDetailed, true, true);
  Comprobar(compact_fg.ancho > CajaParaModo(Modo::kOn, false, false).ancho,
            "layout: compact FG widens card");
  Comprobar(detail_fg.ancho > detail_on.ancho && Cerca(detail_fg.alto, detail_on.alto, 0.01f),
            "layout: detailed FG widens card without altering height");
  res.fg_active = true;
  res.fg_fps = 59.8f;
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kOn, res, 1048.0f, 20.0f, false);
  verificar_malla(1280.0f, 720.0f, "geometry: compact 720p FG");
  Comprobar(q.index_count() / 6 > quads_compact, "geometry: compact FG emits slash + FG digits");
  q.Reiniciar(0.0f, 0.0f, 1.0f, atlas720);
  ConstruirGeometriaOverlay(q, atlas720, Modo::kDetailed, res, 944.0f, 20.0f, false);
  verificar_malla(1280.0f, 720.0f, "geometry: detailed 720p FG + online ping");
  Comprobar(q.index_count() / 6 < ConstructorQuads::kMaxQuads,
            "geometry: detailed FG + online ping fits below kMaxQuads");
}

}  // namespace

int main() {
  ProbarParseoModos();
  ProbarVentanaFps();
  ProbarArrastre();
  ProbarGeometria();
  if (fallos) {
    std::fprintf(stderr, "fps_overlay_test: %d failed\n", fallos);
    return 1;
  }
  std::printf("fps_overlay_test: all passed\n");
  return 0;
}
