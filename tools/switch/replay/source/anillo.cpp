// FH1-nx replay NRO: the dump's packets run. See anillo.h.

#include "anillo.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>

#include <rex/logging.h>

#include "fh1_dk_estado_sucio.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_shaders.h"

namespace fh1::replay {

namespace {

// Register indices (sdk-pinyon rex/graphics/register_table.inc).
constexpr uint32_t kRegSurfaceInfo = 0x2000, kRegColorInfo = 0x2001, kRegDepthInfo = 0x2002;
constexpr uint32_t kRegColor1Info = 0x2003, kRegColor2Info = 0x2004, kRegColor3Info = 0x2005;
constexpr uint32_t kRegModeControl = 0x2208;
constexpr uint32_t kRegCopyControl = 0x2318, kRegCopyDestBase = 0x2319, kRegCopyDestPitch = 0x231A;
constexpr uint32_t kRegCopyDestInfo = 0x231B;
constexpr uint32_t kRegColorClear = 0x231E, kRegColorClearLo = 0x231F, kRegDepthClear = 0x231D;
constexpr uint32_t kRegWindowOffset = 0x2080, kRegScissorTl = 0x2081, kRegScissorBr = 0x2082;
constexpr uint32_t kRegScModeCntl = 0x2205, kRegVtxCntl = 0x2302;
constexpr uint32_t kRegDrawInitiator = 0x21FC, kRegDmaBase = 0x21FA, kRegDmaSize = 0x21FB;
constexpr uint32_t kRegFetch = 0x4800;

// PM4 type 3 opcodes (xenia's xenos.h).
enum : uint32_t {
  kPm4Nop = 0x10,
  kPm4RegRmw = 0x21,
  kPm4DrawIndx = 0x22,
  kPm4ImLoad = 0x27,
  kPm4ImLoadImmediate = 0x2B,
  kPm4SetConstant = 0x2D,
  kPm4LoadAluConstant = 0x2F,
  kPm4DrawIndxBin = 0x34,
  kPm4DrawIndx2Bin = 0x35,
  kPm4DrawIndx2 = 0x36,
  kPm4SetBinMask = 0x50,
  kPm4SetBinSelect = 0x51,
  kPm4SetConstant2 = 0x55,
  kPm4SetShaderConstants = 0x56,
  kPm4SetBinMaskLo = 0x60,
  kPm4SetBinMaskHi = 0x61,
  kPm4SetBinSelectLo = 0x62,
  kPm4SetBinSelectHi = 0x63,
  kPm4XeSwap = 0x64,
};

uint32_t BaseDeConstantes(uint32_t tipo) {
  switch (tipo) {
    case 0:
      return 0x4000;  // ALU
    case 1:
      return 0x4800;  // fetch
    case 2:
      return 0x4900;  // bool
    case 3:
      return 0x4908;  // loop
    case 4:
      return 0x2000;  // registers
    default:
      return UINT32_MAX;
  }
}

}  // namespace

Anillo::Anillo(const Volcado& volcado, fh1::nativo::ShadersNativos& shaders,
               fh1::nativo::DestinosNativos& destinos, uint8_t* memoria, uint32_t alto_destilado)
    : volcado_(volcado), shaders_(shaders), destinos_(destinos), memoria_(memoria), alto_destilado_(alto_destilado) {}

void Anillo::Escribir(uint32_t indice, uint32_t valor) {
  if (indice >= registros_.size()) {
    return;
  }
  // What a write marks is what Deko3dCommandProcessor::TocarUno marks.
  if (registros_[indice] != valor) {
    if (indice >= 0x4000 && indice < 0x4800) {
      ++(indice < 0x4400 ? generacion_constantes_vs_ : generacion_constantes_ps_);
      constantes_sucias_[(indice - 0x4000) >> 8] |= uint64_t(1) << (((indice - 0x4000) >> 2) & 63);
    } else if (indice >= kRegFetch && indice < 0x48C0) {
      ++generacion_fetch_;
      fetch_sucias_ |= 1u << ((indice - kRegFetch) / 6);
    } else if (indice >= 0x4900 && indice < 0x4908) {
      ++generacion_booleanos_;
    } else if (indice >= 0x4908 && indice < 0x4928) {
      ++generacion_bucles_;
    } else if (const uint32_t m = fh1::nativo::MascaraEstadoRegistro(indice)) {
      estado_sucio_ |= m;
      if (m & fh1::nativo::kEstadoSucioEncuadre) {
        ++generacion_encuadre_;
      }
    }
  }
  registros_[indice] = valor;
}

CuentasAnillo Anillo::Reproducir() {
  cuentas_ = {};
  registros_ = volcado_.registros;
  registros_.resize(std::max<size_t>(registros_.size(), 0x5003));
  // Everything the renderer caches by generation is computed again.
  ++generacion_constantes_vs_;
  ++generacion_constantes_ps_;
  constantes_sucias_.fill(~0ull);
  ++generacion_fetch_;
  ++generacion_encuadre_;
  ++generacion_bucles_;
  ++generacion_booleanos_;
  fetch_sucias_ = ~0u;
  estado_sucio_ = fh1::nativo::kEstadoSucioTodo;
  vs_objeto_ = nullptr;
  bin_mask_ = bin_select_ = ~0ull;  // the dump's first packets set them
  vs_ = ps_ = nullptr;
  for (const Volcado::Shader& s : volcado_.shaders) {
    CargarShader(s.tipo, s.microcodigo);
  }
  const std::vector<uint32_t>& p = volcado_.paquetes;
  for (size_t i = 0; i < p.size();) {
    const uint32_t h = p[i];
    ++cuentas_.paquetes;
    switch (h >> 30) {
      case 0: {
        const uint32_t cuenta = ((h >> 16) & 0x3FFF) + 1;
        const uint32_t base = h & 0x7FFF;
        const bool uno = (h >> 15) & 0x1;
        for (uint32_t k = 0; k < cuenta && i + 1 + k < p.size(); ++k) {
          Escribir(uno ? base : base + k, p[i + 1 + k]);
        }
        i += 1 + cuenta;
        break;
      }
      case 1:
        if (i + 2 < p.size()) {
          Escribir(h & 0x7FF, p[i + 1]);
          Escribir((h >> 11) & 0x7FF, p[i + 2]);
        }
        i += 3;
        break;
      case 2:
        i += 1;
        break;
      default: {
        const uint32_t cuenta = ((h >> 16) & 0x3FFF) + 1;
        if (i + 1 + cuenta > p.size()) {
          i = p.size();
          break;
        }
        Tipo3(h, p.data() + i + 1, cuenta);
        i += 1 + cuenta;
        break;
      }
    }
  }
  return cuentas_;
}

int32_t Anillo::PaseDeMosaico() const {
  const uint32_t select = uint32_t(bin_select_);
  if (select == 0xFFFFFFFFu || !(select & 0x7FFFFFFFu)) {
    return -1;
  }
  return int32_t(__builtin_ctz(select & 0x7FFFFFFFu) / 2);
}

bool Anillo::PredicadoFuera(uint32_t cabecera, uint32_t opcode) const {
  if (!(cabecera & 0x1)) {
    return false;
  }
  // Untiled, the first tile also runs the later tiles' objects; packets predicated on one whole later tile set that
  // tile's window offset, scissors and resolve destination, and stay with their tile.
  const uint32_t bajo = uint32_t(bin_mask_);
  const uint32_t desde = bajo ? uint32_t(__builtin_ctz(bajo)) : 0;
  const bool estado_de_mosaico = (bin_mask_ & 0xFFFFFFFFull) == bin_mask_ && (bin_mask_ & ~uint64_t(3)) &&
                                 bin_mask_ == (uint64_t(3) << desde) && !(desde & 1);
  const uint64_t select =
      alto_destilado_ && PaseDeMosaico() == 0 && !estado_de_mosaico ? ~uint64_t(0) : bin_select_;
  return !(select & bin_mask_) || opcode == kPm4XeSwap;
}

void Anillo::CargarShader(uint32_t tipo, std::vector<uint32_t> microcodigo) {
  if ((tipo & 0x3) != 0) {
    ps_ = shaders_.Identificar(false, microcodigo);
    cuentas_.cargas_sin_identificar += !ps_;
    return;
  }
  const auto [it, nuevo] = vertices_.try_emplace(std::move(microcodigo));
  if (nuevo) {
    it->second.entrada = shaders_.Identificar(true, it->first);
  }
  cuentas_.cargas_sin_identificar += !it->second.entrada;
  if (vs_objeto_ != &*it) {  // the decoder drops a load of the shader already set
    vs_objeto_ = &*it;
    vs_ = it->second.entrada;
    ++generacion_vs_;
  }
}

void Anillo::Tipo3(uint32_t cabecera, const uint32_t* c, uint32_t palabras) {
  const uint32_t opcode = (cabecera >> 8) & 0x7F;
  if (PredicadoFuera(cabecera, opcode)) {
    ++cuentas_.predicados_fuera;
    return;
  }
  switch (opcode) {
    case kPm4SetConstant: {
      const uint32_t base = BaseDeConstantes((c[0] >> 16) & 0xFF);
      if (base != UINT32_MAX) {
        for (uint32_t k = 1; k < palabras; ++k) {
          Escribir(base + (c[0] & 0x7FF) + k - 1, c[k]);
        }
      }
      break;
    }
    case kPm4SetConstant2:
    case kPm4SetShaderConstants:
      for (uint32_t k = 1; k < palabras; ++k) {
        Escribir((c[0] & 0xFFFF) + k - 1, c[k]);
      }
      break;
    case kPm4LoadAluConstant: {
      if (palabras < 3) {
        break;
      }
      const uint32_t base = BaseDeConstantes((c[1] >> 16) & 0xFF);
      if (base != UINT32_MAX) {
        const uint8_t* origen = memoria_ + (c[0] & 0x1FFFFFFF);
        for (uint32_t k = 0; k < (c[2] & 0xFFF); ++k) {
          uint32_t v;
          std::memcpy(&v, origen + size_t(k) * 4, 4);
          Escribir(base + (c[1] & 0x7FF) + k, __builtin_bswap32(v));
        }
      }
      break;
    }
    case kPm4RegRmw: {
      if (palabras < 3) {
        break;
      }
      const uint32_t indice = c[0] & 0x1FFF;
      uint32_t v = registros_[indice];
      v &= (c[0] >> 31) & 0x1 ? registros_[c[1] & 0x1FFF] : c[1];
      v |= (c[0] >> 30) & 0x1 ? registros_[c[2] & 0x1FFF] : c[2];
      Escribir(indice, v);
      break;
    }
    case kPm4SetBinMaskLo:
      bin_mask_ = (bin_mask_ & 0xFFFFFFFF00000000ull) | c[0];
      break;
    case kPm4SetBinMaskHi:
      bin_mask_ = (bin_mask_ & 0xFFFFFFFFull) | (uint64_t(c[0]) << 32);
      break;
    case kPm4SetBinSelectLo:
      bin_select_ = (bin_select_ & 0xFFFFFFFF00000000ull) | c[0];
      break;
    case kPm4SetBinSelectHi:
      bin_select_ = (bin_select_ & 0xFFFFFFFFull) | (uint64_t(c[0]) << 32);
      break;
    case kPm4SetBinMask:
      if (palabras >= 2) {
        bin_mask_ = (uint64_t(c[0]) << 32) | c[1];
      }
      break;
    case kPm4SetBinSelect:
      if (palabras >= 2) {
        bin_select_ = (uint64_t(c[0]) << 32) | c[1];
      }
      break;
    case kPm4ImLoad: {
      if (palabras < 2) {
        break;
      }
      const uint32_t tamano = c[1] & 0xFFFF;
      std::vector<uint32_t> microcodigo(tamano);
      const uint8_t* origen = memoria_ + (c[0] & 0x1FFFFFFC);
      for (uint32_t k = 0; k < tamano; ++k) {
        uint32_t v;
        std::memcpy(&v, origen + size_t(k) * 4, 4);
        microcodigo[k] = __builtin_bswap32(v);
      }
      CargarShader(c[0] & 0x3, std::move(microcodigo));
      break;
    }
    case kPm4ImLoadImmediate: {
      if (palabras < 2) {
        break;
      }
      const uint32_t tamano = std::min(c[1] & 0xFFFF, palabras - 2);
      CargarShader(c[0] & 0x3, std::vector<uint32_t>(c + 2, c + 2 + tamano));
      break;
    }
    case kPm4DrawIndx:
    case kPm4DrawIndx2: {
      // DRAW_INDX starts with the visibility query word.
      const uint32_t salto = opcode == kPm4DrawIndx ? 1 : 0;
      if (palabras < salto + 1) {
        break;
      }
      const uint32_t iniciador = c[salto];
      Escribir(kRegDrawInitiator, iniciador);
      if (((iniciador >> 6) & 0x3) == 0 && palabras >= salto + 3) {  // indices in a buffer (DMA)
        Escribir(kRegDmaBase, c[salto + 1]);
        Escribir(kRegDmaSize, c[salto + 2]);
      }
      if ((registros_[kRegModeControl] & 0x7) == 6) {  // copy mode: a resolve and/or a clear
        Copiar();
      } else {
        Dibujar();
      }
      break;
    }
    case kPm4DrawIndxBin:
    case kPm4DrawIndx2Bin:
      ++cuentas_.opcodes_desconocidos;  // not in FH1's frames so far (tools/fh1_frame_stats.py)
      break;
    case kPm4XeSwap:
      Swap(c, palabras);
      break;
    default:
      break;
  }
}

void Anillo::Azar() {
  static constexpr uint16_t kEstado[] = {0x2000, 0x2001, 0x2002, 0x2003, 0x2080, 0x2081, 0x2082, 0x2102, 0x2104, 0x2105,
                                         0x210C, 0x210E, 0x210F, 0x2110, 0x2111, 0x2112, 0x2200, 0x2201, 0x2202, 0x2204,
                                         0x2205, 0x2206, 0x2208, 0x2209, 0x2280, 0x2281, 0x2293, 0x2380, 0x2381};
  const auto tirar = [](uint32_t n) {  // xorshift32
    azar_ ^= azar_ << 13;
    azar_ ^= azar_ >> 17;
    azar_ ^= azar_ << 5;
    return azar_ % n;
  };
  const auto cambiar = [&](uint32_t base, uint32_t n, bool bit) {
    std::array<uint32_t, 6> ahora{};
    std::copy_n(registros_.begin() + base, n, ahora.begin());
    auto& lista = vistos_[base];
    if (std::find(lista.begin(), lista.end(), ahora) == lista.end()) {
      if (lista.size() < 32) {
        lista.push_back(ahora);
      } else {
        lista[tirar(32)] = ahora;
      }
    }
    std::array<uint32_t, 6> otro = lista[tirar(uint32_t(lista.size()))];
    if (bit) {
      otro[0] ^= 1u << tirar(32);
    }
    for (uint32_t k = 0; k < n; ++k) {
      Escribir(base + k, otro[k]);
    }
  };
  if (tirar(4)) {
    return;
  }
  switch (tirar(5)) {
    case 0:
      cambiar(kRegFetch + tirar(16) * 6, 6, false);
      break;
    case 1:
      cambiar(0x4900 + tirar(8), 1, true);
      break;
    case 2: {  // the byte order of a vertex stream (slots 80-95, the ones the game uses)
      const uint32_t reg = kRegFetch + 161 + tirar(16) * 2;
      Escribir(reg, registros_[reg] ^ (1 + tirar(3)));
      break;
    }
    default: {
      const uint32_t reg = kEstado[tirar(uint32_t(std::size(kEstado)))];
      // A bit only where any value draws: blending, depth and stencil, alpha test, culling.
      cambiar(reg, 1, reg >= 0x2200 && reg <= 0x2205 && !tirar(4));
      break;
    }
  }
  if (!tirar(16)) {
    static constexpr uint8_t kTipos[] = {4, 6, 8, 13, 5, 1};
    Escribir(kRegDrawInitiator, (registros_[kRegDrawInitiator] & ~0x3Fu) | kTipos[tirar(6)]);
  }
}

void Anillo::Dibujar() {
  if (semilla) {
    Azar();
  }
  if (alto_destilado_) {
    // A later tile's draw: the first tile drew its objects over the whole height.
    const int32_t ventana_y = int32_t(((registros_[kRegWindowOffset] >> 16) & 0x7FFF) << 17) >> 17;
    if (ventana_y && PaseDeMosaico() != 0) {
      ++cuentas_.mosaicos_saltados;
      return;
    }
  }
  const bool solo_profundidad = (registros_[kRegModeControl] & 0x7) == 5;  // the Xenos runs no pixel shader
  if (!vs_ || (!ps_ && !solo_profundidad)) {
    ++(vs_ ? cuentas_.sin_ps : cuentas_.sin_vs);
    return;
  }
  fh1::nativo::PeticionDibujo peticion;
  peticion.registros = registros_.data();
  peticion.vs = vs_;
  peticion.ps = ps_;
  peticion.vs_microcodigo = vs_objeto_->first;
  peticion.vs_entrada_cache = &vs_objeto_->second.cache;
  peticion.vs_entrada_owner = &vs_objeto_->second.dueno;
  peticion.generacion_vs = generacion_vs_;
  peticion.generacion_constantes_vs = generacion_constantes_vs_;
  peticion.generacion_constantes_ps = generacion_constantes_ps_;
  peticion.constantes_sucias = constantes_sucias_.data();
  peticion.generacion_fetch = generacion_fetch_;
  peticion.fetch_sucias_mask = &fetch_sucias_;
  peticion.estado_sucio_mask = &estado_sucio_;
  peticion.generacion_encuadre = generacion_encuadre_;
  peticion.generacion_bucles = generacion_bucles_;
  peticion.generacion_booleanos = generacion_booleanos_;
  peticion.alto_destilado = alto_destilado_;
  peticion.primer_mosaico = alto_destilado_ && PaseDeMosaico() == 0;
  destinos_.Dibujar(peticion);
  ++cuentas_.dibujos;
}

void Anillo::Copiar() {
  fh1::nativo::RegistrosCopia r;
  r.rb_surface_info = registros_[kRegSurfaceInfo];
  r.rb_color_info[0] = registros_[kRegColorInfo];
  r.rb_color_info[1] = registros_[kRegColor1Info];
  r.rb_color_info[2] = registros_[kRegColor2Info];
  r.rb_color_info[3] = registros_[kRegColor3Info];
  r.rb_depth_info = registros_[kRegDepthInfo];
  r.rb_copy_control = registros_[kRegCopyControl];
  r.rb_copy_dest_base = registros_[kRegCopyDestBase];
  r.rb_copy_dest_pitch = registros_[kRegCopyDestPitch];
  r.rb_copy_dest_info = registros_[kRegCopyDestInfo];
  r.rb_color_clear = registros_[kRegColorClear];
  r.rb_color_clear_lo = registros_[kRegColorClearLo];
  r.rb_depth_clear = registros_[kRegDepthClear];
  r.pa_sc_window_offset = registros_[kRegWindowOffset];
  r.pa_sc_window_scissor_tl = registros_[kRegScissorTl];
  r.pa_sc_window_scissor_br = registros_[kRegScissorBr];
  r.pa_su_sc_mode_cntl = registros_[kRegScModeCntl];
  r.pa_su_vtx_cntl = registros_[kRegVtxCntl];
  // Not set: a later tile's resolve packets run in the first tile's pass too, and with the tile's own window offset
  // the other tiles' rectangles come out empty, as on the Xenos (only the current tile's piece is resolved). With
  // alto_destilado set every piece ran in every pass and overwrote the others (2026-10-25, run 34).
  r.alto_destilado = 0;
  r.fetch_vertices[0] = registros_[kRegFetch];
  r.fetch_vertices[1] = registros_[kRegFetch + 1];
  destinos_.Copiar(r);
  ++cuentas_.copias;
}

void Anillo::Swap(const uint32_t* c, uint32_t palabras) {
  // "SWAP", then the front buffer's address (xenia's ExecutePacketType3_XE_SWAP). RenderDk::Presentar takes the base
  // from the texture fetch's second word.
  fh1::nativo::TexturaSwap swap;
  std::memcpy(swap.dword, registros_.data() + kRegFetch, sizeof(swap.dword));
  if (palabras >= 2 && c[1]) {
    swap.dword[1] = c[1];
  }
  destinos_.Presentar(nullptr, swap, 0, 0);
  ++cuentas_.swaps;
}

}  // namespace fh1::replay
