// FH1-nx host unit tests for Milestone W4-A (W4-1, W4-2, W4-3).
// Verifies cubemap direct-slice self-blacklist prevention, <32px padded mip acceptance,
// n1479 direct mip-chain render eligibility & fallback materialization, ping-pong scratch
// sizing, flat 16-entry borrado_previo_ table, and wants_record_ref_fast_ gating.

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

struct DestinoCaraCubo {
  uint64_t clave_cubo = 0;
  uint64_t serie_cubo = 0;
  uint8_t nivel = 0;
  uint8_t cara = 0;
  uint16_t ancho = 0;
  uint16_t alto = 0;
  uint16_t ancho_res = 0;
  uint16_t alto_res = 0;
  int32_t sesgo = 0;
  bool intercambio_rb = false;
};

struct ResueltaStub {
  bool en_cubo_directo = false;
  bool escrita = false;
  uint64_t version = 0;
};

struct CuboStub {
  bool viva = true;
  bool comprimido = false;
  uint64_t serie = 1;
  uint32_t ancho = 256;
  uint32_t alto = 256;
  uint32_t niveles = 9;
  uint32_t formato = 32;
  std::array<uint64_t, 16 * 6> caras_version{};
};

struct CuboRenderDirecto {
  bool activo = false;
  uint64_t destino_scratch = 0;
  uint64_t clave_cubo = 0;
  uint64_t serie_cubo = 0;
  uint8_t nivel = 0;
  uint8_t cara = 0;
  uint16_t ancho = 0;
  uint16_t alto = 0;
};

struct EstadoBorrado {
  uint64_t valor = 0;
  uint64_t dibujos = UINT64_MAX;
  int32_t desde = 0;
  int32_t hasta = INT32_MAX;
  int32_t izquierda = 0;
  int32_t derecha = INT32_MAX;
  bool Cubre(int32_t a, int32_t b, int32_t i, int32_t d) const {
    return desde <= a && hasta >= b && izquierda <= i && derecha >= d;
  }
};

struct FlatBorradoTable {
  struct Entrada {
    uint64_t serie = 0;
    EstadoBorrado estado{};
  };
  static constexpr uint32_t kMax = 16;
  std::array<Entrada, kMax> datos{};
  uint32_t n = 0;
  uint32_t pos = 0;

  EstadoBorrado* Buscar(uint64_t serie) {
    for (uint32_t i = 0; i < n; ++i) {
      if (datos[i].serie == serie) return &datos[i].estado;
    }
    return nullptr;
  }
  EstadoBorrado& Poner(uint64_t serie) {
    if (EstadoBorrado* e = Buscar(serie)) return *e;
    if (n < kMax) {
      Entrada& slot = datos[n++];
      slot = {serie, {}};
      return slot.estado;
    }
    Entrada& slot = datos[pos];
    pos = (pos + 1u) % kMax;
    slot = {serie, {}};
    return slot.estado;
  }
  void Borrar(uint64_t serie) {
    for (uint32_t i = 0; i < n; ++i) {
      if (datos[i].serie == serie) {
        datos[i] = datos[--n];
        if (n == 0) {
          pos = 0;
        } else if (pos >= n) {
          pos %= n;
        }
        return;
      }
    }
  }
};

struct CubeDirectState {
  std::unordered_map<uint32_t, DestinoCaraCubo> caras;
  std::unordered_set<uint32_t> bloqueadas;
  std::unordered_map<uint32_t, ResueltaStub> resueltas;
  std::unordered_map<uint64_t, CuboStub> texturas;
  CuboRenderDirecto crd{};
  uint64_t gen_resueltas = 1;
  uint32_t materialize_2d_calls = 0;
  uint32_t materialize_crd_calls = 0;

  void LimpiarCarasCuboDe(uint64_t clave_cubo, uint32_t min_nivel = 0) {
    bool borro = false;
    for (auto it = caras.begin(); it != caras.end();) {
      if (it->second.clave_cubo == clave_cubo && it->second.nivel >= min_nivel) {
        if (auto r = resueltas.find(it->first); r != resueltas.end()) {
          r->second.en_cubo_directo = false;
        }
        it = caras.erase(it);
        borro = true;
      } else {
        ++it;
      }
    }
    if (borro) ++gen_resueltas;
  }

  void MaterializarCaraCubo2D(uint32_t base) {
    auto it = caras.find(base);
    if (it == caras.end()) return;
    caras.erase(it);
    bloqueadas.insert(base);
    ++gen_resueltas;
    ++materialize_2d_calls;
    if (auto r = resueltas.find(base); r != resueltas.end()) {
      r->second.en_cubo_directo = false;
    }
  }

  void MaterializarCrd(uint64_t dst_o_zero) {
    if (!crd.activo) return;
    if (dst_o_zero && crd.destino_scratch != dst_o_zero) return;
    crd.activo = false;
    ++materialize_crd_calls;
  }

  // Exact W4-1 refresh check: never self-blacklist same clave_cubo.
  void CheckFaceOnRefresh(uint64_t clave_cubo, uint64_t serie_cubo, uint32_t addr_cara) {
    if (auto it = caras.find(addr_cara); it != caras.end()) {
      if (it->second.clave_cubo != clave_cubo) {
        MaterializarCaraCubo2D(addr_cara);
      } else if (it->second.serie_cubo != serie_cubo) {
        if (auto r = resueltas.find(addr_cara); r != resueltas.end()) {
          r->second.en_cubo_directo = false;
        }
        caras.erase(it);
        ++gen_resueltas;
      }
    }
  }

  // Exact W4-1 fetch acceptance for <32px padded Xenos resolves.
  bool FetchSliceMatches(uint32_t addr, uint32_t ancho_fetch, uint32_t alto_fetch, int32_t ajuste,
                         bool unidimensional) const {
    auto it = caras.find(addr);
    if (it == caras.end()) return false;
    auto ir = resueltas.find(addr);
    if (ir == resueltas.end() || !ir->second.en_cubo_directo) return false;
    const DestinoCaraCubo& dc = it->second;
    auto itex = texturas.find(dc.clave_cubo);
    return !unidimensional && ancho_fetch == dc.ancho && alto_fetch == dc.alto &&
           dc.ancho_res >= dc.ancho && dc.alto_res >= dc.alto && ajuste + dc.sesgo == 0 &&
           itex != texturas.end() && itex->second.viva && itex->second.serie == dc.serie_cubo;
  }
};

void TestW41NoSelfBlacklistAndPaddedMips() {
  CubeDirectState st;
  constexpr uint64_t kCubeA = 0xAA01;
  constexpr uint64_t kCubeB = 0xBB02;
  st.texturas[kCubeA] = CuboStub{.serie = 10, .niveles = 1};

  auto register_levels = [&](uint64_t clave, uint64_t serie, uint32_t niveles) {
    st.LimpiarCarasCuboDe(clave, niveles);
    for (uint32_t s = 0; s < niveles; ++s) {
      const uint32_t w = std::max(256u >> s, 1u);
      const uint32_t w_res = std::max(w, 32u);  // Xenos pads < 32 px to 32 wide
      for (uint32_t c = 0; c < 6; ++c) {
        const uint32_t addr = 0x1C879000u + s * 0x10000u + c * 0x1000u;
        if (!st.bloqueadas.count(addr)) {
          st.caras[addr] = {clave, serie, uint8_t(s), uint8_t(c), uint16_t(w), uint16_t(w),
                            uint16_t(w_res), uint16_t(w), -4, false};
          st.resueltas[addr] = {true, true, 1};
        }
      }
    }
  };

  auto resize_cube = [&](uint64_t clave, uint64_t new_serie, uint32_t new_niveles) {
    CuboStub& tex = st.texturas[clave];
    if (st.crd.activo && st.crd.serie_cubo == tex.serie) {
      st.MaterializarCrd(0);
    }
    st.LimpiarCarasCuboDe(clave, 0);
    tex.serie = new_serie;
    tex.niveles = new_niveles;
    for (uint32_t s = 0; s < new_niveles; ++s) {
      for (uint32_t c = 0; c < 6; ++c) {
        st.CheckFaceOnRefresh(clave, new_serie, 0x1C879000u + s * 0x10000u + c * 0x1000u);
      }
    }
    register_levels(clave, new_serie, new_niveles);
  };

  // Startup sequence: 1 -> 9 -> 4 -> 1 -> 9
  register_levels(kCubeA, 10, 1);
  resize_cube(kCubeA, 11, 9);
  resize_cube(kCubeA, 12, 4);
  resize_cube(kCubeA, 13, 1);
  resize_cube(kCubeA, 14, 9);
  assert(st.bloqueadas.empty());
  assert(st.caras.size() == 54);
  assert(st.materialize_2d_calls == 0);

  // Stale entry with same clave_cubo and old serie erases cleanly without blacklisting.
  const uint32_t addr_mip0_c0 = 0x1C879000u;
  st.caras[addr_mip0_c0].serie_cubo = 999;
  st.CheckFaceOnRefresh(kCubeA, 14, addr_mip0_c0);
  assert(st.bloqueadas.empty());
  assert(!st.caras.count(addr_mip0_c0));
  assert(!st.resueltas[addr_mip0_c0].en_cubo_directo);
  register_levels(kCubeA, 14, 9);
  assert(st.caras.size() == 54);

  // Shrink without recreate drops levels >= 4 cleanly.
  register_levels(kCubeA, 14, 4);
  assert(st.caras.size() == 24);
  assert(st.bloqueadas.empty());
  register_levels(kCubeA, 14, 9);
  assert(st.caras.size() == 54);

  // Padded <32px mips 4..8 (16x16..1x1 stored in 32x16..32x1) MUST match with exp_adj=+4 (bias=-4).
  for (uint32_t s = 0; s < 9; ++s) {
    const uint32_t w = std::max(256u >> s, 1u);
    for (uint32_t c = 0; c < 6; ++c) {
      const uint32_t addr = 0x1C879000u + s * 0x10000u + c * 0x1000u;
      assert(st.FetchSliceMatches(addr, w, w, +4, false));
      // Wrong exp_adjust or wrong fetch size still rejected.
      assert(!st.FetchSliceMatches(addr, w, w, +2, false));
      assert(!st.FetchSliceMatches(addr, w + 1, w, +4, false));
      assert(!st.FetchSliceMatches(addr, w, w, +4, true));
    }
  }

  // Different cubemap aliasing addr_mip0_c0 DOES materialize & blacklist.
  st.texturas[kCubeB] = CuboStub{.serie = 20, .niveles = 1};
  st.CheckFaceOnRefresh(kCubeB, 20, addr_mip0_c0);
  assert(st.bloqueadas.count(addr_mip0_c0) == 1);
  assert(st.materialize_2d_calls == 1);

  std::printf("[wave4a_test] PASS: W4-1 no-self-blacklist, shrink cleanup, padded <32px mips, cross-cube alias\n");
}

bool DirectMipEligible(uint32_t src_nivel, uint32_t niveles, bool depth_test, bool stencil_test,
                       uint32_t rgba_mask, bool blend_direct, uint32_t win_off, uint32_t vp_x, uint32_t vp_y,
                       uint32_t vp_w, uint32_t vp_h, uint32_t sc_x, uint32_t sc_y, uint32_t sc_w, uint32_t sc_h,
                       uint32_t scratch_w, uint32_t scratch_samples, float scratch_scale, bool scratch_dirty) {
  if (src_nivel + 1 >= niveles) return false;
  if (depth_test || stencil_test || (rgba_mask & 0xFu) != 0xFu || !blend_direct || win_off != 0) return false;
  if (scratch_samples != 1 || scratch_scale != 1.0f || scratch_w > 320 || scratch_dirty) return false;
  const uint32_t mw = std::max(256u >> (src_nivel + 1u), 1u);
  const uint32_t mh = mw;
  return sc_x == 0 && sc_y == 0 && sc_w >= mw && sc_h >= mh &&
         vp_x == 0 && vp_y == 0 && vp_w == mw && vp_h == mh;
}

bool PingPongEligible(bool borrar_color, uint32_t ancho_scratch, uint32_t alto_usado, int32_t x0, int32_t y0,
                      int32_t x1, int32_t y1, uint32_t ancho_sucio, uint32_t alto_sucio) {
  (void)alto_usado;
  return borrar_color && ancho_scratch <= 512 && x0 == 0 && y0 == 0 && x1 > 0 && y1 > 0 &&
         uint32_t(x1) >= ancho_sucio && uint32_t(y1) >= alto_sucio;
}

void TestW42DirectMipAndPingPong() {
  // All 8 mip steps (0->1 .. 7->8) eligible.
  for (uint32_t s = 0; s < 8; ++s) {
    const uint32_t mw = std::max(256u >> (s + 1u), 1u);
    assert(DirectMipEligible(s, 9, false, false, 0xF, true, 0, 0, 0, mw, mw, 0, 0, mw, mw, 320, 1, 1.0f, false));
  }
  // Rejections:
  assert(!DirectMipEligible(8, 9, false, false, 0xF, true, 0, 0, 0, 1, 1, 0, 0, 1, 1, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, true, false, 0xF, true, 0, 0, 0, 128, 128, 0, 0, 128, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, true, 0xF, true, 0, 0, 0, 128, 128, 0, 0, 128, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0x7, true, 0, 0, 0, 128, 128, 0, 0, 128, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, false, 0, 0, 0, 128, 128, 0, 0, 128, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, true, 1, 0, 0, 128, 128, 0, 0, 128, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, true, 0, 0, 0, 320, 720, 0, 0, 320, 720, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, true, 0, 0, 0, 128, 128, 0, 0, 64, 128, 320, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, true, 0, 0, 0, 128, 128, 0, 0, 128, 128, 512, 1, 1.0f, false));
  assert(!DirectMipEligible(0, 9, false, false, 0xF, true, 0, 0, 0, 128, 128, 0, 0, 128, 128, 320, 2, 1.0f, false));

  // Ping-pong fix: 256x256 inside 320x720 scratch now succeeds when spare dirty rect <= 256x256.
  assert(PingPongEligible(true, 320, 720, 0, 0, 256, 256, 0, 0));
  assert(PingPongEligible(true, 320, 720, 0, 0, 256, 256, 256, 256));
  // Still blocked if spare had a larger dirty rect or no clear.
  assert(!PingPongEligible(true, 320, 720, 0, 0, 128, 128, 256, 256));
  assert(!PingPongEligible(false, 320, 720, 0, 0, 256, 256, 0, 0));

  // Fallback safety: non-matching scratch access triggers materialize; unrelated scratch does not.
  CubeDirectState st;
  st.crd = {true, 0x320, 0xAA01, 14, 1, 0, 128, 128};
  st.MaterializarCrd(0x160);
  assert(st.crd.activo && st.materialize_crd_calls == 0);
  st.MaterializarCrd(0x320);
  assert(!st.crd.activo && st.materialize_crd_calls == 1);

  std::printf("[wave4a_test] PASS: W4-2 direct mip eligibility, ping-pong 256-in-320x720, fallback safety\n");
}

void TestW43FlatBorradoAndRefFastGate() {
  FlatBorradoTable tbl;
  for (uint64_t i = 1; i <= 16; ++i) {
    tbl.Poner(i) = {i * 100, i, 0, 256, 0, 256};
  }
  assert(tbl.n == 16);
  for (uint64_t i = 1; i <= 16; ++i) {
    const EstadoBorrado* e = tbl.Buscar(i);
    assert(e && e->valor == i * 100 && e->Cubre(0, 128, 0, 128));
  }
  // 17th entry overwrites oldest (slot 0 -> serie 1).
  tbl.Poner(17) = {1700, 17, 0, 720, 0, 1280};
  assert(tbl.n == 16);
  assert(tbl.Buscar(1) == nullptr);
  assert(tbl.Buscar(17) && tbl.Buscar(17)->valor == 1700);
  // Erase middle and verify swap-remove keeps others valid.
  tbl.Borrar(8);
  assert(tbl.n == 15);
  assert(tbl.Buscar(8) == nullptr);
  assert(tbl.Buscar(17) && tbl.Buscar(16));
  // Clear-skip carry-forward across ++dibujados_ for direct mip draw.
  uint64_t dibujados = 100;
  tbl.Poner(42) = {0, dibujados, 0, 256, 0, 256};
  ++dibujados;  // direct mip draw increments dibujados_ without touching scratch
  if (EstadoBorrado* prev = tbl.Buscar(42); prev && prev->dibujos + 1 == dibujados) {
    prev->dibujos = dibujados;
  }
  assert(tbl.Buscar(42)->dibujos == dibujados && tbl.Buscar(42)->Cubre(0, 128, 0, 128));

  // wants_record_ref_fast_ gating check.
  constexpr uint32_t kHasDraws = 0x80000000u;
  uint32_t calls = 0;
  auto dispatch = [&](bool wants, uint32_t raw_count) {
    if (wants && (raw_count & kHasDraws)) ++calls;
  };
  dispatch(false, 64u | kHasDraws);
  dispatch(false, 64u);
  assert(calls == 0);
  dispatch(true, 64u);
  assert(calls == 0);
  dispatch(true, 64u | kHasDraws);
  assert(calls == 1);

  std::printf("[wave4a_test] PASS: W4-3 flat borrado_previo_ (16-entry), clear carry-forward, ref-fast gate\n");
}

void TestW5B2FlatGeometryTable() {
  struct Entrada {
    uint64_t datos = 0;
    uint32_t tam = 0;
    uint32_t fotograma = 0;
    uint32_t slot_id = UINT32_MAX;
  };
  struct Slot {
    uint32_t gen = 1;
    Entrada* entrada = nullptr;
  };
  struct TablaHueco {
    uint64_t clave = 0;
    uint32_t idx = UINT32_MAX;
    uint8_t estado = 0;
  };
  constexpr size_t kBlock = 256;
  std::vector<std::unique_ptr<std::array<Entrada, kBlock>>> bloques;
  std::vector<uint32_t> libres;
  uint32_t usadas = 0;
  std::vector<TablaHueco> tabla(1024);
  size_t vivos = 0;
  size_t ocupados = 0;
  std::vector<Slot> slots;
  std::vector<uint32_t> free_slots;
  size_t rehashes = 0;
  size_t compactions = 0;

  auto entrada_de = [&](uint32_t idx) -> Entrada& { return (*bloques[idx / kBlock])[idx % kBlock]; };
  auto asignar_slot = [&](Entrada& e) {
    uint32_t id;
    if (!free_slots.empty()) {
      id = free_slots.back();
      free_slots.pop_back();
      slots[id].entrada = &e;
      if (++slots[id].gen == 0) slots[id].gen = 1;
    } else {
      id = uint32_t(slots.size());
      slots.push_back({1u, &e});
    }
    e.slot_id = id;
    return id;
  };
  auto liberar_slot = [&](uint32_t id) {
    slots[id].entrada = nullptr;
    if (++slots[id].gen == 0) slots[id].gen = 1;
    free_slots.push_back(id);
  };
  auto rehash = [&](size_t nueva_cap) {
    if (nueva_cap == tabla.size()) {
      ++compactions;
    } else {
      ++rehashes;
    }
    std::vector<TablaHueco> nueva(nueva_cap);
    const size_t mask = nueva_cap - 1;
    for (const TablaHueco& h : tabla) {
      if (h.estado != 1) continue;
      size_t pos = size_t(h.clave) & mask;
      while (nueva[pos].estado == 1) pos = (pos + 1) & mask;
      nueva[pos] = {h.clave, h.idx, 1};
    }
    tabla.swap(nueva);
    ocupados = vivos;
  };
  auto buscar_o_insertar = [&](uint64_t clave, bool& nueva) -> Entrada* {
    if (vivos * 2 >= tabla.size()) {
      rehash(tabla.size() * 2);
    } else if (ocupados * 3 >= tabla.size() * 2) {
      rehash(tabla.size());
    }
    const size_t mask = tabla.size() - 1;
    size_t pos = size_t(clave) & mask;
    size_t primer_tombstone = SIZE_MAX;
    while (true) {
      TablaHueco& h = tabla[pos];
      if (h.estado == 1) {
        if (h.clave == clave) {
          nueva = false;
          return &entrada_de(h.idx);
        }
      } else if (h.estado == 2) {
        if (primer_tombstone == SIZE_MAX) primer_tombstone = pos;
      } else {
        const size_t dst_pos = primer_tombstone != SIZE_MAX ? primer_tombstone : pos;
        TablaHueco& dst = tabla[dst_pos];
        if (dst.estado == 0) ++ocupados;
        uint32_t idx;
        if (!libres.empty()) {
          idx = libres.back();
          libres.pop_back();
        } else {
          idx = usadas++;
          if (idx % kBlock == 0) bloques.push_back(std::make_unique<std::array<Entrada, kBlock>>());
        }
        dst = {clave, idx, 1};
        ++vivos;
        Entrada& e = entrada_de(idx);
        e = Entrada{};
        asignar_slot(e);
        nueva = true;
        return &e;
      }
      pos = (pos + 1) & mask;
    }
  };
  auto barrer = [&](uint32_t fotograma) {
    for (TablaHueco& h : tabla) {
      if (h.estado != 1) continue;
      Entrada& e = entrada_de(h.idx);
      if (!e.tam && fotograma > e.fotograma && fotograma - e.fotograma > 180u) {
        liberar_slot(e.slot_id);
        libres.push_back(h.idx);
        h.estado = 2;
        h.idx = UINT32_MAX;
        --vivos;
      }
    }
  };

  // 1. Insert 25,000 entries (forcing multiple doublings) and verify pointer stability.
  constexpr uint32_t kTotal = 25000;
  std::vector<Entrada*> ptrs(kTotal, nullptr);
  std::vector<uint32_t> gens(kTotal, 0);
  auto key_of = [](uint32_t i) -> uint64_t {
    // Include deliberate low-bit collisions (every 1024th key shares low 10 bits).
    return uint64_t(i & 1023u) | (uint64_t(i >> 10) << 16);
  };
  for (uint32_t i = 0; i < kTotal; ++i) {
    bool nueva = false;
    Entrada* e = buscar_o_insertar(key_of(i), nueva);
    assert(nueva && e);
    e->datos = 0x10000000ull + i * 64ull;
    e->tam = (i % 3 == 0) ? 128u : 0u;
    e->fotograma = 1;
    ptrs[i] = e;
    gens[i] = slots[e->slot_id].gen;
  }
  assert(vivos == kTotal);
  assert(rehashes >= 5);
  // Every pointer and slot generation remains identical after all rehashes.
  for (uint32_t i = 0; i < kTotal; ++i) {
    bool nueva = true;
    Entrada* e = buscar_o_insertar(key_of(i), nueva);
    assert(!nueva && e == ptrs[i]);
    assert(e->datos == 0x10000000ull + i * 64ull);
    assert(slots[e->slot_id].gen == gens[i]);
  }

  // 2. Sweep empty entries (tam == 0) at frame 200 -> slot gen must bump, live entries survive.
  barrer(200);
  uint32_t expected_live = 0;
  for (uint32_t i = 0; i < kTotal; ++i) {
    if (i % 3 == 0) {
      ++expected_live;
      bool nueva = true;
      Entrada* e = buscar_o_insertar(key_of(i), nueva);
      assert(!nueva && e == ptrs[i]);
      assert(slots[e->slot_id].gen == gens[i]);
    } else {
      assert(slots[ptrs[i]->slot_id].gen != gens[i]);
    }
  }
  assert(vivos == expected_live);

  // 3. Re-insert evicted keys to trigger tombstone compaction / reuse cleanly.
  for (uint32_t i = 0; i < kTotal; ++i) {
    if (i % 3 != 0) {
      bool nueva = false;
      Entrada* e = buscar_o_insertar(key_of(i), nueva);
      assert(nueva && e);
      e->datos = 0x20000000ull + i * 64ull;
      e->tam = 64u;
      e->fotograma = 201;
    }
  }
  assert(vivos == kTotal);
  (void)compactions;
  std::printf("[wave4a_test] PASS: W5-B2 flat open-addressed AlmacenGeometria (25K inserts, %zu rehashes)\n",
              rehashes);
}

// ---- W6-A1: MarcarGpu gating (1-in-16 detailed, coarse start/partial-gap/end on rest, exact total + scaled cats)
void TestW6A1MarcarGpuGating() {
  static constexpr uint32_t kGpuSombras = 0, kGpuEscena = 1, kGpuOtros = 7, kGpuHueco = 9, kGpuFin = 11, kGpuCats = 12;
  uint64_t gpu_ns = 0, gpu_trabajos = 0, gpu_trabajos_det = 0;
  std::array<uint64_t, kGpuCats> cat_ns{};
  const int32_t cada = 16;

  auto run_work = [&](uint64_t trabajo) {
    const bool detallada = (cada == 1) || (cada > 1 && (trabajo % uint64_t(cada) == 0));
    std::vector<uint8_t> marcas;
    std::vector<uint64_t> ticks;
    uint64_t now = 1000;
    auto marcar = [&](uint32_t cat) {
      if (!detallada) {
        const bool es_inicio = marcas.empty();
        const bool es_hueco = (cat == kGpuHueco);
        const bool cierra_hueco = (!marcas.empty() && marcas.back() == kGpuHueco);
        const bool es_fin = (cat == kGpuFin);
        if (!es_inicio && !es_hueco && !cierra_hueco && !es_fin) return;
      }
      if (cat != kGpuFin && !marcas.empty() && marcas.back() == cat) return;
      marcas.push_back(uint8_t(cat));
      ticks.push_back(now);
    };
    marcar(kGpuOtros);  // start
    now += 200;
    marcar(kGpuSombras);
    now += 300;
    marcar(kGpuHueco);  // before partial submit
    now += 50;          // idle gap
    marcar(kGpuOtros);  // right after barrier on non-detailed
    now += 500;
    marcar(kGpuEscena);
    now += 100;
    marcar(kGpuFin);
    if (!detallada) {
      // Only start, hueco, post-barrier close, end = 4 marks (never mid-pass Sombras/Escena!).
      assert(marcas.size() == 4);
      assert(marcas[0] == kGpuOtros && marcas[1] == kGpuHueco && marcas[2] == kGpuOtros && marcas[3] == kGpuFin);
    } else {
      assert(marcas.size() == 6);
    }
    uint64_t activo = 0;
    for (size_t i = 1; i < marcas.size(); ++i) {
      const uint64_t dt = ticks[i] - ticks[i - 1];
      if (marcas[i - 1] == kGpuHueco) {
        cat_ns[kGpuHueco] += dt;
      } else {
        if (detallada) cat_ns[marcas[i - 1]] += dt;
        activo += dt;
      }
    }
    gpu_ns += activo;
    ++gpu_trabajos;
    if (detallada) ++gpu_trabajos_det;
  };

  for (uint64_t w = 1; w <= 32; ++w) {
    run_work(w);
  }
  assert(gpu_trabajos == 32);
  assert(gpu_trabajos_det == 2);
  assert(gpu_ns == 32 * 1100);     // exact active ticks every single work (200+300+500+100)
  assert(cat_ns[kGpuHueco] == 32 * 50);  // exact idle gap every single work
  const double escala = double(gpu_trabajos) / double(gpu_trabajos_det);
  assert(uint64_t(double(cat_ns[kGpuSombras]) * escala) == 32 * 300);
  assert(uint64_t(double(cat_ns[kGpuEscena]) * escala) == 32 * 100);
  std::printf("[wave4a_test] PASS: W6-A1 MarcarGpu gating (32 works, 2 detailed, exact total & scaled cats)\n");
}

// ---- W6-A2: TexSlot lifecycle + 256-bucket intrusive page index for DrainRetiredChunks
void TestW6A2TexSlotAndBucketedDrain() {
  struct TexSlot { uint32_t gen = 1; uint32_t base = 0; void* tex = nullptr; };
  std::vector<TexSlot> slots;
  std::vector<uint32_t> free_list;
  auto alloc = [&](uint32_t base, void* tex) -> uint32_t {
    if (!free_list.empty()) {
      const uint32_t id = free_list.back();
      free_list.pop_back();
      slots[id].gen = (slots[id].gen + 1u) ? (slots[id].gen + 1u) : 1u;
      slots[id].base = base;
      slots[id].tex = tex;
      return id;
    }
    const uint32_t id = uint32_t(slots.size());
    slots.push_back({1u, base, tex});
    return id;
  };
  auto invalidate = [&](uint32_t id) {
    slots[id].gen = (slots[id].gen + 1u) ? (slots[id].gen + 1u) : 1u;
  };
  auto release = [&](uint32_t id) {
    slots[id].tex = nullptr;
    slots[id].base = 0;
    slots[id].gen = (slots[id].gen + 1u) ? (slots[id].gen + 1u) : 1u;
    free_list.push_back(id);
  };
  int dummy_a = 1, dummy_b = 2;
  const uint32_t sa = alloc(0x10000, &dummy_a);
  const uint32_t ga0 = slots[sa].gen;
  invalidate(sa);
  assert(slots[sa].gen == ga0 + 1u);
  const uint32_t ga1 = slots[sa].gen;
  release(sa);
  assert(slots[sa].tex == nullptr && slots[sa].gen == ga1 + 1u);
  const uint32_t sb = alloc(0x20000, &dummy_b);
  assert(sb == sa && slots[sb].gen == ga1 + 2u && slots[sb].tex == &dummy_b);

  // 256-bucket page index for DrainRetiredChunks
  static constexpr uint32_t kBuckets = 256, kTable = 1024;
  std::array<uint32_t, kBuckets> head;
  head.fill(UINT32_MAX);
  struct Link { uint32_t prev = UINT32_MAX, next = UINT32_MAX; };
  std::array<Link, kTable> links{};
  std::array<uintptr_t, kTable> addrs{};
  std::array<bool, kTable> live{};
  auto link_slot = [&](uint32_t idx, uintptr_t addr) {
    const uint32_t b = uint32_t(addr >> 12) & (kBuckets - 1u);
    links[idx] = {UINT32_MAX, head[b]};
    if (head[b] != UINT32_MAX) links[head[b]].prev = idx;
    head[b] = idx;
  };
  auto unlink_slot = [&](uint32_t idx, uintptr_t addr) {
    const uint32_t b = uint32_t(addr >> 12) & (kBuckets - 1u);
    if (links[idx].prev != UINT32_MAX) links[links[idx].prev].next = links[idx].next;
    else if (head[b] == idx) head[b] = links[idx].next;
    if (links[idx].next != UINT32_MAX) links[links[idx].next].prev = links[idx].prev;
    links[idx] = {};
  };
  for (uint32_t i = 0; i < 600; ++i) {
    addrs[i] = 0x20000000ull + uintptr_t(i) * 0x1000ull;
    live[i] = true;
    link_slot(i, addrs[i]);
  }
  const uintptr_t lo = 0x20000000ull + 10ull * 0x1000ull;
  const uintptr_t hi = 0x20000000ull + 13ull * 0x1000ull;
  uint32_t scanned = 0, removed = 0;
  for (uintptr_t p = lo >> 12; p <= (hi - 1u) >> 12; ++p) {
    uint32_t idx = head[uint32_t(p) & (kBuckets - 1u)];
    while (idx != UINT32_MAX) {
      ++scanned;
      const uint32_t next = links[idx].next;
      if (addrs[idx] >= lo && addrs[idx] < hi) {
        unlink_slot(idx, addrs[idx]);
        live[idx] = false;
        ++removed;
      }
      idx = next;
    }
  }
  assert(removed == 3);
  assert(scanned < 20);  // O(1) bucket scan, NOT all 600 slots!
  for (uint32_t i = 0; i < 600; ++i) {
    const bool expect_live = (addrs[i] < lo || addrs[i] >= hi);
    assert(live[i] == expect_live);
  }
  std::printf("[wave4a_test] PASS: W6-A2 TexSlot lifecycle & 256-bucket DrainRetiredChunks (scanned %u/%u)\n",
              scanned, 600u);
}

// ---- W6-A2: Scratch capture cmdbuf contract (distinct from live cmd, respects max_words)
void TestW6A2CaptureCmdBufContract() {
  struct FakeCmdBuf {
    std::vector<uint32_t> live;
    uint32_t* cap_dst = nullptr;
    uint32_t cap_max = 0;
    uint32_t cap_pos = 0;
    void begin_capture(uint32_t* storage, uint32_t max_words) {
      live.clear();  // matches libdeko3d CmdBuf::clear()
      cap_dst = storage;
      cap_max = max_words;
      cap_pos = 0;
    }
    void emit(uint32_t word) {
      if (cap_dst) {
        if (cap_pos < cap_max) cap_dst[cap_pos++] = word;
      } else {
        live.push_back(word);
      }
    }
    uint32_t end_capture() {
      const uint32_t n = cap_pos;
      cap_dst = nullptr;
      cap_max = 0;
      cap_pos = 0;
      return n;
    }
    void replay(const uint32_t* words, uint32_t n) {
      for (uint32_t i = 0; i < n; ++i) emit(words[i]);
    }
  };
  FakeCmdBuf live_cmd, scratch_cmd;
  live_cmd.emit(0x1111);
  live_cmd.emit(0x2222);
  uint32_t buf[8] = {};
  scratch_cmd.begin_capture(buf, 8);
  scratch_cmd.emit(0xAAAA);
  scratch_cmd.emit(0xBBBB);
  scratch_cmd.emit(0xCCCC);
  const uint32_t n = scratch_cmd.end_capture();
  assert(n == 3);
  assert(live_cmd.live.size() == 2);  // live_cmd untouched by scratch_cmd!
  live_cmd.replay(buf, n);
  assert(live_cmd.live.size() == 5);
  assert(live_cmd.live[2] == 0xAAAA && live_cmd.live[3] == 0xBBBB && live_cmd.live[4] == 0xCCCC);
  // Overflow guard
  scratch_cmd.begin_capture(buf, 2);
  scratch_cmd.emit(1);
  scratch_cmd.emit(2);
  scratch_cmd.emit(3);
  assert(scratch_cmd.end_capture() == 2);
  std::printf("[wave4a_test] PASS: W6-A2 scratch captura_cmdbuf_ capture/replay contract\n");
}

}  // namespace

int main() {
  TestW41NoSelfBlacklistAndPaddedMips();
  TestW42DirectMipAndPingPong();
  TestW43FlatBorradoAndRefFastGate();
  TestW5B2FlatGeometryTable();
  TestW6A1MarcarGpuGating();
  TestW6A2TexSlotAndBucketedDrain();
  TestW6A2CaptureCmdBufContract();
  std::printf("wave4a_test: PASS\n");
  return 0;
}
