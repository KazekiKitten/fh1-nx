// FH1-nx: LSFG's dispatches in waves (port 902 of renut-ultimate, its lsfg_order.h; GPL-3.0-or-later).
// The graph lists its work one pyramid level after another, so in its own order nearly every dispatch waits for the one
// before it: 84 waits a frame. A dispatch goes here into the first wave after every earlier one that wrote an image it
// reads, read an image it writes or wrote an image it writes: 41 waits, and every dispatch still sees the same texels.
// Of the 100 dispatches, FH1-nx runs 33 (Omitidos), in 20 waits.
// No deko3d: tools/tests/lsfg_olas_test.cpp checks every phase of both networks on the PC.
#pragma once

#include <lsfg/common/image_graph.hpp>
#include <lsfg/common/shader_set.hpp>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace fh1::deko::lsfg {

struct Paso {
  uint32_t dispatch = 0;
  bool espera = false;    // opens a wave: a wait before it
  bool invalida = false;  // that wait also drops the texture cache: the wave samples an image stored since the last drop
};

struct Accesos {
  std::span<const uint32_t> lee, escribe;  // image indices
};

// `g` comes from graph::build, which validates its tables.
inline Accesos AccesosDe(const ::lsfg::graph::Graph& g, uint32_t dispatch, uint32_t fase) {
  const auto& d = g.dispatches[dispatch];
  const auto& v = g.variants[d.variant_first + fase % d.variant_count];
  const uint32_t* b = g.bindings.data() + v.binding_first;
  return {{b, v.texture_count}, {b + v.texture_count, v.storage_count}};
}

// What the generated frame does without (true: not run), by dispatch:
// - "generate": the present thread blends the two frames itself (fh1_dk_lsfg.cpp).
// - "delta": a second motion field and its blend weights, two thirds of the network's texels.
// - the motion search's coarsest levels. The next level starts from their image, which stays zero, as the graph has it at
//   its own coarsest. The first level kept has cells of 64 pixels of the frame whatever the motion detail (`flujo`).
// Measured on three drives at 720p against the real middle frame (every second frame left out): PSNR and SSIM are not
// lower than with all of it. Without "beta" they are.
inline std::vector<uint8_t> Omitidos(const ::lsfg::graph::Graph& g, uint32_t flujo) {
  const int niveles = flujo >= 4 ? 4 : flujo >= 2 ? 3 : 2;
  int alfa = -1, gama = -1;
  std::vector<uint8_t> fuera;
  for (const auto& d : g.dispatches) {
    const auto nombre = ::lsfg::shaders::chain_slots()[d.slot].name;
    alfa += nombre == "alpha.0";
    gama += nombre == "gamma.0";
    fuera.push_back(nombre == "generate" || nombre.starts_with("delta") || (nombre.starts_with("alpha") && alfa < niveles) ||
                    (nombre.starts_with("gamma") && gama < niveles));
  }
  return fuera;
}

inline std::vector<Paso> Olas(const ::lsfg::graph::Graph& g, uint32_t fase, const std::vector<uint8_t>& omitidos) {
  const uint32_t n = uint32_t(g.dispatches.size());
  // The wave after the last one that wrote / read each image.
  std::vector<uint32_t> tras_escribir(g.images.size()), tras_leer(g.images.size()), ola(n), orden;
  for (uint32_t d = 0; d < n; ++d) {
    if (omitidos[d]) continue;
    orden.push_back(d);
    const Accesos a = AccesosDe(g, d, fase);
    for (const uint32_t i : a.lee) ola[d] = std::max(ola[d], tras_escribir[i]);
    for (const uint32_t i : a.escribe) ola[d] = std::max({ola[d], tras_escribir[i], tras_leer[i]});
    for (const uint32_t i : a.lee) tras_leer[i] = std::max(tras_leer[i], ola[d] + 1);
    for (const uint32_t i : a.escribe) tras_escribir[i] = ola[d] + 1;
  }
  std::stable_sort(orden.begin(), orden.end(), [&](uint32_t a, uint32_t b) { return ola[a] < ola[b]; });
  std::vector<uint8_t> sucia(g.images.size());
  std::vector<Paso> pasos;
  const uint32_t quedan = uint32_t(orden.size());
  for (uint32_t i = 0, fin; i < quedan; i = fin) {
    bool invalida = false;
    for (fin = i; fin < quedan && ola[orden[fin]] == ola[orden[i]]; ++fin) {
      for (const uint32_t im : AccesosDe(g, orden[fin], fase).lee) invalida |= sucia[im] != 0;
    }
    if (invalida) std::fill(sucia.begin(), sucia.end(), uint8_t(0));
    for (uint32_t j = i; j < fin; ++j) {
      for (const uint32_t im : AccesosDe(g, orden[j], fase).escribe) sucia[im] = 1;
      pasos.push_back({orden[j], j == i && i != 0, j == i && invalida});
    }
  }
  return pasos;
}

}  // namespace fh1::deko::lsfg
