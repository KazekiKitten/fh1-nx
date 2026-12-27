// FH1-nx - deko3d renderer: the game's textures, samplers and image descriptors. See fh1_dk_render.h.
//
// The texture cache is the Vulkan backend's (fh1_nativo_dibujos.cpp, PrepararTextura), with the same keys, mip
// rules, untiling and check intervals: a texture's guest bytes are fingerprinted, and only untiled and uploaded
// when the fingerprint changes; textures that do not change are checked less and less often, down to once every
// 32-39 frames. What deko3d removes: an image is a layout over the image heap (no allocation, no bind thread), and
// the upload is a copy recorded in the slot's pre-list.
//
// Not yet: the sampled re-check of stable textures, the per-frame check budget and the fingerprint thread (P4), and
// cubemaps made of resolved faces (P3).

#include <rex/cvar.h>
#include <rex/graphics/xenos.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>

#include <xxhash.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

#include "fh1_dk_render.h"
#include "fh1_dk_texturas_conv.h"
#include "fh1_nativo_xenos.h"

#ifndef FH1_REPLAY
REXCVAR_DECLARE(bool, pinyon_shift_fh1_shadows);  // graphics_hooks.cpp
#endif
REXCVAR_DEFINE_BOOL(fh1_dk_profundidad_como_bytes, true, "FH1",
                    "A depth resolve sampled as 8_8_8_8 gets the bytes of the Xenos's depth word, as FH1's motion blur "
                    "expects. false: the depth in every channel (wrong motion blur)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(fh1_nativo_mipmaps, true, "FH1",
                    "Renderizador nativo: sube los niveles de mip que trae el juego (como en la Xbox 360). false: solo "
                    "el nivel base, como antes de la build 136")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_nativo_anisotropico, 0, "FH1",
                     "Renderizador nativo (25/09, build 179): filtrado anisotropico de las texturas del mundo "
                     "(samplers lineales con mips). 0 = como la Xbox 360 (trilineal, borroso de lado y a lo lejos); "
                     "2, 4, 8 o 16 = mas nitido de lado, algo mas de GPU")
    .range(0, 16)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(fh1_nativo_texturas_mb_max, 512, "FH1",
                     "Renderizador nativo: MB de la cache de texturas antes de soltar las que no se usan desde hace "
                     "120 fotogramas (hasta quedar en el 75 %)")
    .range(64, 2048);
// The Vulkan path's texture checks, same names and defaults (fh1_nativo_dibujos.cpp is not in the deko3d build).
REXCVAR_DEFINE_INT32(fh1_nativo_huellas_muestreo, 16, "FH1",
                     "Renderizador nativo: las texturas ESTABLES se recomprueban con la huella de una muestra (primer y "
                     "ultimo bloque de 4 KB y 1 de cada 8, base y mips) en vez de con todos sus bytes; si la muestra "
                     "cambia se sigue por el camino completo. N = 1 de cada N recomprobaciones de cada textura sigue "
                     "siendo completa, y las 3000 primeras hacen las dos huellas: con un solo desacuerdo se apaga solo. "
                     "0 = siempre la huella completa")
    .range(0, 64);
REXCVAR_DEFINE_INT32(fh1_nativo_huellas_kb_fotograma, 6144, "FH1",
                     "Renderizador nativo: KB de memoria del invitado que las comprobaciones de texturas estables "
                     "pueden leer en un fotograma; las que no caben esperan 1-2 fotogramas (8 veces seguidas como "
                     "mucho). Reparte las comprobaciones que coincidian en el mismo fotograma. 0 = sin limite");
REXCVAR_DEFINE_INT32(fh1_nativo_huellas_intervalo_max, 512, "FH1",
                     "Renderizador nativo: intervalo maximo en fotogramas entre comprobaciones de huella para "
                     "texturas BC grandes (> 64 KB) inmutables (sin cambios previos). 32 = limite anterior")
    .range(1, 512)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace fh1::nativo {
namespace {

namespace xenos = rex::graphics::xenos;

constexpr uint16_t kSwizzleRRRR = 0;
constexpr uint16_t kSwizzleRGGG = (1 << 3) | (1 << 6) | (1 << 9);
constexpr uint16_t kSwizzleRGBA = (1 << 3) | (2 << 6) | (3 << 9);
constexpr uint16_t kSwizzleBGRA = 2 | (1 << 3) | (0 << 6) | (3 << 9);
constexpr uint64_t kFotogramasSinUsoParaSoltar = 120;
// Or the eviction takes a texture in use as idle.
static_assert(kFotogramasEnlaceMax <= kFotogramasSinUsoParaSoltar / 2);
constexpr uint32_t kDescriptoresReservados = 8;  // 0-2 empty textures, the rest free for the renderer

// The sampler's type in the constant table (D3DXPARAMETER_TYPE): what the translator declared the texture as.
bool TipoVolumen(uint16_t tipo) { return tipo == 8 || tipo == 13; }  // Texture3D, Sampler3D
bool TipoCubo(uint16_t tipo) { return tipo == 9 || tipo == 14; }     // TextureCube, SamplerCube

uint32_t Log2Bytes(uint32_t bytes) { return bytes >= 16 ? 4 : bytes >= 8 ? 3 : bytes >= 4 ? 2 : bytes >= 2 ? 1 : 0; }

// The fetch constant's swizzle through the channels the host format has (GuestToHostSwizzle; MapeoComponentes in
// the Vulkan backend). DkImageSwizzle is VkComponentSwizzle minus one.
void Swizzle(uint32_t swizzle_guest, uint16_t swizzle_host, DkImageSwizzle salida[4]) {
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t valor = (swizzle_guest >> (i * 3)) & 0x7;
    if (valor <= 3) {
      salida[i] = DkImageSwizzle(DkImageSwizzle_Red + ((swizzle_host >> (valor * 3)) & 0x7));
    } else if (valor == 4) {
      salida[i] = DkImageSwizzle_Zero;
    } else {
      salida[i] = DkImageSwizzle_One;
    }
  }
}

// The original untiling, block by block (when the block is not a power of two bytes, which no format here has).
void LeerNivelMosaicoDeSiempre(const uint8_t* origen, uint32_t pitch_bloques, uint32_t log2, uint32_t bytes, uint32_t ox,
                               uint32_t oy, uint32_t bx, uint32_t by, uint32_t bx_host, uint8_t* destino) {
  for (uint32_t y = 0; y < by; ++y) {
    for (uint32_t x = 0; x < bx; ++x) {
      const int32_t desplazamiento = DesplazamientoMosaico2D(int32_t(ox + x), int32_t(oy + y), pitch_bloques, log2);
      std::memcpy(destino + (size_t(y) * bx_host + x) * bytes, origen + desplazamiento, bytes);
    }
  }
}

}  // namespace

// Same host formats as the Vulkan backend (FormatoTexturaDe), as deko3d formats.
bool RenderDk::FormatoDe(uint32_t formato, FormatoDk& f) {
  switch (formato) {
    case 2:  // k_8
    case 8:  // k_8_A
      f = {DkImageFormat_R8_Unorm, 1, 1, 0, kSwizzleRRRR};
      return true;
    case 10:  // k_8_8
      f = {DkImageFormat_RG8_Unorm, 1, 2, 2, kSwizzleRGGG};
      return true;
    case 15:  // k_4_4_4_4 (the glyph atlas of the Chinese, Japanese and Korean fonts)
      f = {DkImageFormat_RGBA4_Unorm, 1, 2, 2, kSwizzleRGBA};
      return true;
    case 6:   // k_8_8_8_8
    case 50:  // k_8_8_8_8_AS_16_16_16_16
      f = {DkImageFormat_RGBA8_Unorm, 1, 4, 4, kSwizzleRGBA};
      return true;
    case 7:   // k_2_10_10_10
    case 54:  // k_2_10_10_10_AS_16_16_16_16
      f = {DkImageFormat_RGB10A2_Unorm, 1, 4, 4, kSwizzleRGBA};
      return true;
    case 18:  // k_DXT1
    case 51:
      f = {DkImageFormat_RGBA_BC1, 4, 8, 2, kSwizzleRGBA};
      return true;
    case 19:  // k_DXT2_3
    case 52:
      f = {DkImageFormat_RGBA_BC2, 4, 16, 2, kSwizzleRGBA};
      return true;
    case 20:  // k_DXT4_5
    case 53:
      f = {DkImageFormat_RGBA_BC3, 4, 16, 2, kSwizzleRGBA};
      return true;
    case 49:  // k_DXN
      f = {DkImageFormat_RG_BC5_Unorm, 4, 16, 2, kSwizzleRGGG};
      return true;
    case 58:  // k_DXT3A (4-bit explicit alpha, 8 B per 4x4 block; expanded to R8_Unorm on CPU)
      f = {DkImageFormat_R8_Unorm, 4, 8, 4, kSwizzleRRRR};
      return true;
    case 59:  // k_DXT5A
      f = {DkImageFormat_R_BC4_Unorm, 4, 8, 2, kSwizzleRRRR};
      return true;
    case 24:  // k_16
      f = {DkImageFormat_R16_Unorm, 1, 2, 2, kSwizzleRRRR};
      return true;
    case 25:  // k_16_16
      f = {DkImageFormat_RG16_Unorm, 1, 4, 2, kSwizzleRGGG};
      return true;
    case 26:  // k_16_16_16_16
      f = {DkImageFormat_RGBA16_Unorm, 1, 8, 2, kSwizzleRGBA};
      return true;
    case 30:  // k_16_FLOAT
      f = {DkImageFormat_R16_Float, 1, 2, 2, kSwizzleRRRR};
      return true;
    case 31:  // k_16_16_FLOAT
      f = {DkImageFormat_RG16_Float, 1, 4, 2, kSwizzleRGGG};
      return true;
    case 32:  // k_16_16_16_16_FLOAT
      f = {DkImageFormat_RGBA16_Float, 1, 8, 2, kSwizzleRGBA};
      return true;
    case 36:  // k_32_FLOAT
      f = {DkImageFormat_R32_Float, 1, 4, 4, kSwizzleRRRR};
      return true;
    case 37:  // k_32_32_FLOAT
      f = {DkImageFormat_RG32_Float, 1, 8, 4, kSwizzleRGGG};
      return true;
    case 38:  // k_32_32_32_32_FLOAT
      f = {DkImageFormat_RGBA32_Float, 1, 16, 4, kSwizzleRGBA};
      return true;
    default:
      return false;
  }
}

// FH1-nx: the host formats of a gamma or signed fetch (PrepararTextura); None if there is none.
DkImageFormat RenderDk::FormatoGamma(DkImageFormat f) {
  switch (f) {
    case DkImageFormat_RGBA8_Unorm: return DkImageFormat_RGBA8_Unorm_sRGB;
    case DkImageFormat_RGBA_BC1: return DkImageFormat_RGBA_BC1_sRGB;
    case DkImageFormat_RGBA_BC2: return DkImageFormat_RGBA_BC2_sRGB;
    case DkImageFormat_RGBA_BC3: return DkImageFormat_RGBA_BC3_sRGB;
    default: return DkImageFormat_None;
  }
}

DkImageFormat RenderDk::FormatoConSigno(DkImageFormat f) {
  switch (f) {
    case DkImageFormat_R8_Unorm: return DkImageFormat_R8_Snorm;
    case DkImageFormat_RG8_Unorm: return DkImageFormat_RG8_Snorm;
    case DkImageFormat_RGBA8_Unorm: return DkImageFormat_RGBA8_Snorm;
    case DkImageFormat_R16_Unorm: return DkImageFormat_R16_Snorm;
    case DkImageFormat_RG16_Unorm: return DkImageFormat_RG16_Snorm;
    case DkImageFormat_RGBA16_Unorm: return DkImageFormat_RGBA16_Snorm;
    case DkImageFormat_RG_BC5_Unorm: return DkImageFormat_RG_BC5_Snorm;
    case DkImageFormat_R_BC4_Unorm: return DkImageFormat_R_BC4_Snorm;
    case DkImageFormat_R16_Float: case DkImageFormat_RG16_Float: case DkImageFormat_RGBA16_Float:
    case DkImageFormat_R32_Float: case DkImageFormat_RG32_Float: case DkImageFormat_RGBA32_Float:
      return f;  // floats carry their sign
    default: return DkImageFormat_None;
  }
}

// FH1-nx: the components of a host format FormatoConSigno turns into snorm (0 for the others).
uint32_t RenderDk::CanalesDe(DkImageFormat f) {
  switch (f) {
    case DkImageFormat_R8_Unorm: case DkImageFormat_R16_Unorm: case DkImageFormat_R_BC4_Unorm: return 1;
    case DkImageFormat_RG8_Unorm: case DkImageFormat_RG16_Unorm: case DkImageFormat_RG_BC5_Unorm: return 2;
    case DkImageFormat_RGBA8_Unorm: case DkImageFormat_RGBA16_Unorm: return 4;
    default: return 0;
  }
}

// FH1-nx: biased data (2 x unorm - 1) as snorm, in host byte order (PrepararTextura): the top bit of each component
// flipped, for BC4/BC5 of each block's two endpoints. f is the snorm format the texture is created with.
void RenderDk::SesgadaAConSigno(uint8_t* datos, size_t bytes, DkImageFormat f) {
  switch (f) {
    case DkImageFormat_R8_Snorm: case DkImageFormat_RG8_Snorm: case DkImageFormat_RGBA8_Snorm:
      for (size_t i = 0; i < bytes; ++i) {
        datos[i] ^= 0x80;
      }
      break;
    case DkImageFormat_R16_Snorm: case DkImageFormat_RG16_Snorm: case DkImageFormat_RGBA16_Snorm:
      for (size_t i = 1; i < bytes; i += 2) {
        datos[i] ^= 0x80;  // little endian: the high byte
      }
      break;
    case DkImageFormat_R_BC4_Snorm:
      for (size_t i = 0; i + 8 <= bytes; i += 8) {
        datos[i] ^= 0x80;
        datos[i + 1] ^= 0x80;
      }
      break;
    case DkImageFormat_RG_BC5_Snorm:
      for (size_t i = 0; i + 16 <= bytes; i += 16) {
        datos[i] ^= 0x80;
        datos[i + 1] ^= 0x80;
        datos[i + 8] ^= 0x80;
        datos[i + 9] ^= 0x80;
      }
      break;
    default:
      break;
  }
}

// ---- Descriptors

uint32_t RenderDk::ReservarDescriptorImagen() {
  if (!descriptores_libres_.empty()) {
    const uint32_t r = descriptores_libres_.back();
    descriptores_libres_.pop_back();
    return r;
  }
  if (siguiente_descriptor_ < nucleo_.config().descriptores_imagen) {
    return siguiente_descriptor_++;
  }
  return 0;
}

void RenderDk::LiberarDescriptoresDe(uint64_t serie) {
  const auto it = vistas_por_serie_.find(serie);
  if (it == vistas_por_serie_.end()) {
    return;
  }
  auto& por_liberar = descriptores_por_liberar_[trabajo_ % descriptores_por_liberar_.size()];
  for (uint64_t clave : it->second) {
    if (const auto v = vistas_.find(clave); v != vistas_.end()) {
      por_liberar.push_back(v->second);
      cache_vistas_.Olvidar(clave, decltype(cache_vistas_)::HashDe(clave));
      vistas_.erase(v);
    }
  }
  vistas_por_serie_.erase(it);
}

void RenderDk::EscribirDescriptorImagen(uint32_t ranura, const DkImageView& vista) {
  AsegurarTrabajo();
  DkImageDescriptor d;
  dkImageDescriptorInitialize(&d, &vista, false, false);
  // In the pre-list: ordered before every draw of this submission, never under a draw that reads it (a freed slot is
  // only reused after its fence).
  dkCmdBufPushData(nucleo_.ComandosPrevios(), nucleo_.DescriptoresImagen() + DkGpuAddr(ranura) * sizeof(d), &d,
                   sizeof(d));
}

uint32_t RenderDk::VistaDe(const ImagenDk& imagen, uint32_t swizzle_guest, uint16_t swizzle_host) {
  const uint32_t clave_swz = ((swizzle_guest & 0xFFFu) << 12) | uint32_t(swizzle_host);
  if (imagen.vista_cache_serie == imagen.serie && imagen.vista_cache_swz == clave_swz &&
      imagen.vista_cache_ranura != 0) [[likely]] {
    return imagen.vista_cache_ranura;
  }
  const uint64_t clave = (imagen.serie << 24) ^ uint64_t(clave_swz);
  const uint64_t hash_vista = decltype(cache_vistas_)::HashDe(clave);
  if (const uint32_t* v = cache_vistas_.Buscar(clave, hash_vista)) {
    const uint32_t r = *v;
    imagen.vista_cache_serie = imagen.serie;
    imagen.vista_cache_swz = clave_swz;
    imagen.vista_cache_ranura = r;
    return r;
  }
  if (const auto it = vistas_.find(clave); it != vistas_.end()) {
    cache_vistas_.Poner(clave, hash_vista, &it->second);
    const uint32_t r = it->second;
    imagen.vista_cache_serie = imagen.serie;
    imagen.vista_cache_swz = clave_swz;
    imagen.vista_cache_ranura = r;
    return r;
  }
  const uint32_t ranura = ReservarDescriptorImagen();
  if (!ranura) {
    Avisar(35, "image descriptor table full");
    return 0;
  }
  DkImageView v;
  dkImageViewDefaults(&v, &imagen.imagen);
  Swizzle(swizzle_guest, swizzle_host, v.swizzle);
  if (imagen.profundidad) {
    v.dsSource = DkDsSource_Depth;
  }
  EscribirDescriptorImagen(ranura, v);
  FijarSerieRanura(ranura, imagen.rastrear_peligros ? imagen.serie : 0);
  vistas_.emplace(clave, ranura);
  vistas_por_serie_[imagen.serie].push_back(clave);
  imagen.vista_cache_serie = imagen.serie;
  imagen.vista_cache_swz = clave_swz;
  imagen.vista_cache_ranura = ranura;
  return ranura;
}

// 2D view of a single (mip, face) slice of a dynamic cubemap, letting mip-gen passes sample cubemap slices directly
// without MaterializarCaraCubo2D copies. Freed automatically with the cubemap via vistas_por_serie_[imagen.serie].
uint32_t RenderDk::VistaDeSliceCubo(const ImagenDk& imagen, uint32_t nivel, uint32_t cara, uint32_t swizzle_guest,
                                     uint16_t swizzle_host) {
  const uint32_t clave_swz = ((swizzle_guest & 0xFFFu) << 12) | uint32_t(swizzle_host);
  const uint64_t clave = (uint64_t(1) << 63) | ((imagen.serie & 0x7FFFFFFFull) << 32) |
                         ((uint64_t(nivel) & 0xFu) << 28) | ((uint64_t(cara) & 0x7u) << 24) | uint64_t(clave_swz);
  const uint64_t hash_vista = decltype(cache_vistas_)::HashDe(clave);
  if (const uint32_t* v = cache_vistas_.Buscar(clave, hash_vista)) {
    return *v;
  }
  if (const auto it = vistas_.find(clave); it != vistas_.end()) {
    cache_vistas_.Poner(clave, hash_vista, &it->second);
    return it->second;
  }
  const uint32_t ranura = ReservarDescriptorImagen();
  if (!ranura) {
    Avisar(35, "image descriptor table full");
    return 0;
  }
  DkImageView v;
  dkImageViewDefaults(&v, &imagen.imagen);
  v.type = DkImageType_2D;
  v.mipLevelOffset = uint8_t(nivel);
  v.mipLevelCount = 1;
  v.layerOffset = uint16_t(cara);
  v.layerCount = 1;
  Swizzle(swizzle_guest, swizzle_host, v.swizzle);
  EscribirDescriptorImagen(ranura, v);
  FijarSerieRanura(ranura, imagen.rastrear_peligros ? imagen.serie : 0);
  auto [it_ins, _] = vistas_.emplace(clave, ranura);
  cache_vistas_.Poner(clave, hash_vista, &it_ins->second);
  vistas_por_serie_[imagen.serie].push_back(clave);
  return ranura;
}

// The stencil of a depth image, for an unsigned sampler. Freed with its image, as VistaDe's.
uint32_t RenderDk::VistaEstencilDe(const ImagenDk& imagen) {
  const uint64_t clave = (imagen.serie << 24) ^ 0xFFFFFFu;
  const uint64_t hash_vista = decltype(cache_vistas_)::HashDe(clave);
  if (const uint32_t* v = cache_vistas_.Buscar(clave, hash_vista)) {
    return *v;
  }
  if (const auto it = vistas_.find(clave); it != vistas_.end()) {
    cache_vistas_.Poner(clave, hash_vista, &it->second);
    return it->second;
  }
  const uint32_t ranura = ReservarDescriptorImagen();
  if (!ranura) {
    Avisar(35, "image descriptor table full");
    return 0;
  }
  DkImageView v;
  dkImageViewDefaults(&v, &imagen.imagen);
  v.dsSource = DkDsSource_Stencil;
  EscribirDescriptorImagen(ranura, v);
  FijarSerieRanura(ranura, imagen.rastrear_peligros ? imagen.serie : 0);
  auto [it_ins, _] = vistas_.emplace(clave, ranura);
  cache_vistas_.Poner(clave, hash_vista, &it_ins->second);
  vistas_por_serie_[imagen.serie].push_back(clave);
  return ranura;
}

uint32_t RenderDk::VaciaDe(uint16_t tipo_shader) const {
  return TipoVolumen(tipo_shader) ? 1 : TipoCubo(tipo_shader) ? 2 : 0;
}

bool RenderDk::CrearVacias() {
  static constexpr DkImageType kTipos[3] = {DkImageType_2D, DkImageType_3D, DkImageType_Cubemap};
  for (uint32_t i = 0; i < 3; ++i) {
    ImagenDk& v = vacias_[i];
    if (!CrearImagen(v, kTipos[i], DkImageFormat_RGBA8_Unorm, 1, 1, 1, 1, 0, "empty texture")) {
      return false;
    }
    const deko::Subida s = Reservar(4 * 6, 256);
    if (!s) {
      return false;
    }
    std::memset(s.cpu, 0, 4 * 6);
    DkImageView vista;
    dkImageViewDefaults(&vista, &v.imagen);
    const DkCopyBuf origen = {s.gpu, 4, 4};
    const DkImageRect rect = {0, 0, 0, 1, 1, i == 2 ? 6u : 1u};
    dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &origen, &vista, &rect, 0);
    EscribirDescriptorImagen(i, vista);
  }
  // Slot 3: 1x1 white (1.0) 2D texture for depth-only EDRAM formats (k_24_8 / k_24_8_FLOAT) sampled before their
  // first resolve (unshadowed depth 1.0 instead of black 0.0).
  if (!CrearImagen(vacia_blanca_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, 1, 1, 1, 1, 0, "empty white texture")) {
    return false;
  }
  const deko::Subida blanca = Reservar(4, 256);
  if (!blanca) {
    return false;
  }
  std::memset(blanca.cpu, 0xFF, 4);
  DkImageView vista_blanca;
  dkImageViewDefaults(&vista_blanca, &vacia_blanca_.imagen);
  const DkCopyBuf origen_blanca = {blanca.gpu, 4, 4};
  const DkImageRect rect_blanca = {0, 0, 0, 1, 1, 1};
  dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &origen_blanca, &vista_blanca, &rect_blanca, 0);
  EscribirDescriptorImagen(3, vista_blanca);
  if (!CrearImagen(mascara_luz_, DkImageType_2D, DkImageFormat_RGBA8_Unorm, 1, 1, 1, 1, 0, "lit shadow mask")) {
    return false;
  }
  const deko::Subida luz = Reservar(4, 256);
  if (!luz) {
    return false;
  }
  static constexpr uint8_t kLuz[4] = {0xFF, 0xFF, 0x00, 0x00};
  std::memcpy(luz.cpu, kLuz, 4);
  DkImageView vista_luz;
  dkImageViewDefaults(&vista_luz, &mascara_luz_.imagen);
  const DkCopyBuf origen_luz = {luz.gpu, 4, 4};
  const DkImageRect rect_luz = {0, 0, 0, 1, 1, 1};
  dkCmdBufCopyBufferToImage(nucleo_.ComandosPrevios(), &origen_luz, &vista_luz, &rect_luz, 0);
  // Sampler 0: bilinear, clamped (the output pass).
  DkSampler s;
  dkSamplerDefaults(&s);
  s.minFilter = s.magFilter = DkFilter_Linear;
  s.wrapMode[0] = s.wrapMode[1] = s.wrapMode[2] = DkWrapMode_ClampToEdge;
  DkSamplerDescriptor d;
  dkSamplerDescriptorInitialize(&d, &s);
  dkCmdBufPushData(nucleo_.ComandosPrevios(), nucleo_.DescriptoresSampler(), &d, sizeof(d));
  siguiente_descriptor_ = kDescriptoresReservados;
  return true;
}

// The sampler of a fetch constant, as the Vulkan backend builds it (RanuraSampler), without its measurement tests.
// `puntual`: no filtering (depth textures).
uint32_t RenderDk::SamplerDe(const uint32_t* f, bool puntual) {
  const uint32_t campo_filtros = (f[3] >> 19) & 0xFFF;  // mag in 0-1, min in 2-3, mip in 4-5
  const uint32_t campo_mips = (f[4] >> 2) & 0xFF;       // minimum in 0-3, maximum in 4-7
  const uint32_t clave = ((f[0] >> 10) & 0x1FF) | (campo_filtros << 9) | (campo_mips << 21) | ((f[5] & 0x3) << 29) |
                         (puntual ? 0x80000000u : 0u);
  auto& entrada_rapida = sampler_rapido_[(clave ^ (clave >> 11) ^ (clave >> 22)) & 255u];
  if (entrada_rapida.second != 0u && entrada_rapida.first == clave) [[likely]] {
    return entrada_rapida.second - 1u;
  }
  if (const auto it = samplers_.find(clave); it != samplers_.end()) {
    entrada_rapida = {clave, it->second + 1u};
    return it->second;
  }
  if (siguiente_sampler_ >= nucleo_.config().descriptores_sampler) {
    Avisar(37, "sampler table full");
    return 0;
  }
  // The Vulkan backend's address modes: the halfway clamps as edge clamps, the mirrored ones as mirror-to-edge.
  static constexpr DkWrapMode kModos[8] = {
      DkWrapMode_Repeat,      DkWrapMode_MirroredRepeat,    DkWrapMode_ClampToEdge,   DkWrapMode_MirrorClampToEdge,
      DkWrapMode_ClampToEdge, DkWrapMode_MirrorClampToEdge, DkWrapMode_ClampToBorder, DkWrapMode_MirrorClampToEdge};
  DkSampler s;
  dkSamplerDefaults(&s);
  s.magFilter = ((f[3] >> 19) & 0x3) == 1 && !puntual ? DkFilter_Linear : DkFilter_Nearest;
  s.minFilter = ((f[3] >> 21) & 0x3) == 1 && !puntual ? DkFilter_Linear : DkFilter_Nearest;
  const uint32_t mip = (campo_filtros >> 4) & 0x3;
  s.mipFilter = mip == 1 && !puntual ? DkMipFilter_Linear : DkMipFilter_Nearest;
  s.wrapMode[0] = kModos[(f[0] >> 10) & 0x7];
  s.wrapMode[1] = kModos[(f[0] >> 13) & 0x7];
  s.wrapMode[2] = kModos[(f[0] >> 16) & 0x7];
  s.lodClampMin = float(campo_mips & 0xF);
  // With real mips, the fetch constant's maximum level limits too; a basemap filter stays on the base level.
  s.lodClampMax = mip == 2 ? s.lodClampMin + 0.25f : std::max(s.lodClampMin, float((f[4] >> 6) & 0xF));
  if ((f[5] & 0x3) == 1) {  // opaque white; otherwise transparent black
    for (auto& c : s.borderColor) {
      c.value_f = 1.0f;
    }
  }
  static const uint32_t aniso = uint32_t(std::max(0, int32_t(REXCVAR_GET(fh1_nativo_anisotropico))));
  if (aniso > 1 && s.minFilter == DkFilter_Linear && s.mipFilter == DkMipFilter_Linear &&
      s.lodClampMax > s.lodClampMin) {
    s.maxAnisotropy = float(std::min(aniso, 16u));
  }
  const uint32_t ranura = siguiente_sampler_++;
  DkSamplerDescriptor d;
  dkSamplerDescriptorInitialize(&d, &s);
  AsegurarTrabajo();
  dkCmdBufPushData(nucleo_.ComandosPrevios(), nucleo_.DescriptoresSampler() + DkGpuAddr(ranura) * sizeof(d), &d,
                   sizeof(d));
  samplers_.emplace(clave, ranura);
  entrada_rapida = {clave, ranura + 1u};
  return ranura;
}

// ---- Untiling (the Vulkan backend's LeerNivel and LeerVolumen, with the fast untiling always on: it was checked
// against the block-by-block one on the PC and the console)

bool RenderDk::LeerNivel(uint64_t direccion, bool mosaico, uint32_t pitch_bloques, uint64_t fila_bytes,
                         const FormatoDk& tf, uint32_t ox, uint32_t oy, uint32_t bx, uint32_t by, uint32_t bx_host,
                         uint8_t* destino) {
  if (!bx || !by) {
    return true;
  }
  const uint32_t log2 = Log2Bytes(tf.bytes);
  const uint64_t extremo =
      mosaico ? uint64_t(std::max<int64_t>(DesplazamientoMosaico2D(int32_t((ox + bx + 31) & ~31u),
                                                                   int32_t((oy + by + 31) & ~31u), pitch_bloques, log2),
                                           0))
              : fila_bytes * (oy + by - 1) + uint64_t(ox + bx) * tf.bytes;
  if (direccion + extremo > kMemoriaFisica) {
    return false;
  }
  const uint8_t* origen = memoria_->TranslatePhysical(uint32_t(direccion));
  if (!mosaico) {
    for (uint32_t y = 0; y < by; ++y) {
      std::memcpy(destino + size_t(y) * bx_host * tf.bytes,
                  origen + uint64_t(oy + y) * fila_bytes + uint64_t(ox) * tf.bytes, size_t(bx) * tf.bytes);
    }
    return true;
  }
  if (tf.bytes == (1u << log2)) {
    switch (log2) {
      case 0: DesenmosaicarNivel<0>(origen, pitch_bloques, ox, oy, bx, by, bx_host, destino); break;
      case 1: DesenmosaicarNivel<1>(origen, pitch_bloques, ox, oy, bx, by, bx_host, destino); break;
      case 2: DesenmosaicarNivel<2>(origen, pitch_bloques, ox, oy, bx, by, bx_host, destino); break;
      case 3: DesenmosaicarNivel<3>(origen, pitch_bloques, ox, oy, bx, by, bx_host, destino); break;
      default: DesenmosaicarNivel<4>(origen, pitch_bloques, ox, oy, bx, by, bx_host, destino); break;
    }
    return true;
  }
  LeerNivelMosaicoDeSiempre(origen, pitch_bloques, log2, tf.bytes, ox, oy, bx, by, bx_host, destino);
  return true;
}

bool RenderDk::LeerVolumen(const uint32_t* f, const FormatoDk& tf, uint32_t bloques_x, uint32_t bloques_y,
                           uint32_t fondo, uint32_t bloques_x_host, uint32_t bloques_y_host, uint32_t pitch_bloques,
                           bool mosaico, uint8_t* datos) {
  const uint64_t direccion = uint64_t((f[1] >> 12) << 12) & 0x1FFFFFFF;
  const uint32_t log2 = Log2Bytes(tf.bytes);
  const uint64_t fila = uint64_t((pitch_bloques + 31) & ~uint32_t(31)) * tf.bytes;
  const uint64_t corte = fila * ((bloques_y + 31) & ~uint32_t(31));
  const uint64_t extremo =
      mosaico ? uint64_t(std::max<int64_t>(DesplazamientoMosaico3D(int32_t((bloques_x + 31) & ~31u),
                                                                   int32_t((bloques_y + 31) & ~31u),
                                                                   int32_t((fondo + 3) & ~3u), pitch_bloques, bloques_y,
                                                                   log2),
                                           0))
              : corte * fondo;
  if (direccion + extremo > kMemoriaFisica) {
    return false;
  }
  const uint8_t* origen = memoria_->TranslatePhysical(uint32_t(direccion));
  const size_t bytes_corte = size_t(bloques_x_host) * bloques_y_host * tf.bytes;
  for (uint32_t z = 0; z < fondo; ++z) {
    for (uint32_t y = 0; y < bloques_y; ++y) {
      for (uint32_t x = 0; x < bloques_x; ++x) {
        const uint64_t desplazamiento =
            mosaico ? uint64_t(DesplazamientoMosaico3D(int32_t(x), int32_t(y), int32_t(z), pitch_bloques, bloques_y, log2))
                    : z * corte + y * fila + uint64_t(x) * tf.bytes;
        std::memcpy(datos + bytes_corte * z + (size_t(y) * bloques_x_host + x) * tf.bytes, origen + desplazamiento,
                    tf.bytes);
      }
    }
  }
  return true;
}

// ---- The texture of a fetch constant

uint32_t RenderDk::AsignarTexSlot(TexturaDk& t, uint32_t base) {
  if (t.slot_id != UINT32_MAX && t.slot_id < tex_slots_.size()) {
    TexSlot& s = tex_slots_[t.slot_id];
    s.base = base;
    s.tex = &t;
    return t.slot_id;
  }
  uint32_t id = UINT32_MAX;
  if (!tex_free_slots_.empty()) {
    id = tex_free_slots_.back();
    tex_free_slots_.pop_back();
    TexSlot& s = tex_slots_[id];
    s.gen = (s.gen + 1u) ? (s.gen + 1u) : 1u;
    s.base = base;
    s.tex = &t;
  } else {
    id = uint32_t(tex_slots_.size());
    tex_slots_.push_back({1u, base, &t});
  }
  t.slot_id = id;
  return id;
}

void RenderDk::InvalidarTexSlot(uint32_t id) noexcept {
  if (id >= tex_slots_.size()) return;
  TexSlot& s = tex_slots_[id];
  s.gen = (s.gen + 1u) ? (s.gen + 1u) : 1u;
}

void RenderDk::LiberarTexSlot(uint32_t id) noexcept {
  if (id >= tex_slots_.size()) return;
  TexSlot& s = tex_slots_[id];
  s.tex = nullptr;
  s.base = 0;
  s.gen = (s.gen + 1u) ? (s.gen + 1u) : 1u;
  tex_free_slots_.push_back(id);
}

bool RenderDk::RevalidarTexturaEnSitio(TexturaDk& t) {
  if (VuelveAUsarse(t.ultimo_uso, fotograma_)) {
    return false;  // PrepararTextura starts its checks over
  }
  if (fotograma_ < t.siguiente) {
    if (t.ultimo_uso < fotograma_) t.ultimo_uso = fotograma_;
    return true;
  }
  if (!t.con_contenido || !t.imagen.viva || t.imagen.tipo != DkImageType_2D ||
      t.ext_base == 0 || t.siguiente == 0 || t.dinamica || !memoria_) {
    return false;
  }
  const uint8_t* const crudo_base = memoria_->TranslatePhysical(t.dir_base_phys);
  if (!crudo_base) {
    return false;
  }
  uint64_t huella = HuellaBytesRapida(crudo_base, t.ext_base, 0);
  if (t.ext_mips != 0 && t.dir_mips_phys != 0) {
    const uint8_t* const crudo_mips = memoria_->TranslatePhysical(t.dir_mips_phys);
    if (!crudo_mips) {
      return false;
    }
    huella = HuellaBytesRapida(crudo_mips, t.ext_mips, huella);
  }
  if (huella != t.huella_cruda) {
    return false;
  }
  if (t.estables_seguidas < 255) {
    ++t.estables_seguidas;
  }
  uint32_t jitter = 0;
  t.intervalo = SiguienteIntervaloTextura(t.intervalo, t.dinamica, t.es_bc_grande,
                                          t.estables_seguidas, intervalo_max_huellas_, t.clave_tex, jitter);
  t.siguiente = fotograma_ + t.intervalo + jitter;
  t.fotograma = fotograma_;
  t.ultimo_uso = fotograma_;
  t.validado_entero_fotograma = fotograma_;
  return true;
}

uint32_t RenderDk::PrepararTextura(const uint32_t* f, uint16_t tipo_shader, uint32_t& ancho_out, uint32_t& alto_out,
                                   bool& puntual, uint64_t& valido_hasta, bool& es_resuelta_out, bool forzar,
                                   bool* fresco_out, uint32_t* tex_slot_id_out) {
  ancho_out = 0;  // 0 = unknown (1/size is not written)
  alto_out = 0;
  puntual = false;
  valido_hasta = fotograma_;
  es_resuelta_out = false;
  if (fresco_out) *fresco_out = false;
  if (tex_slot_id_out) *tex_slot_id_out = UINT32_MAX;
  // Non-guest-backed results (empty/unsupported placeholders and resolved images whose generation the caches check)
  // have no guest bytes that could be stale; everything else only proves fresh after a whole validation this frame.
  const auto prueba = [&](bool v) {
    if (fresco_out) *fresco_out = v;
  };
  if ((f[0] & 0x3) != uint32_t(xenos::FetchConstantType::kTexture)) {
    prueba(true);
    return VaciaDe(tipo_shader);
  }
  const uint32_t dimension = (f[5] >> 9) & 0x3;
  const bool cubo = dimension == uint32_t(xenos::DataDimension::kCube);
  const bool volumen = dimension == uint32_t(xenos::DataDimension::k3D);
  // FH1-nx: a 1D texture is a 2D one a texel high (as xenia lays it out); the translated shaders sample it with a 2D
  // sampler (the package declares no sampler1D). It was an empty texture: FH1's lighting and tone ramps are 1D.
  const bool unidimensional = dimension == uint32_t(xenos::DataDimension::k1D);
  if (TipoVolumen(tipo_shader) != volumen || TipoCubo(tipo_shader) != cubo) {
    Avisar(29, "the texture's dimension is not the one the shader declares: an empty one is used");
    prueba(true);
    return VaciaDe(tipo_shader);
  }

  const uint32_t swizzle = (f[3] >> 1) & 0xFFF;
  const uint32_t base = (f[1] >> 12) << 12;
  // FH1-nx: only a fetch that can read a resolve looks for one (sa2-nx's sa2_native_linear_fetch_not_resolved,
  // docs/enhancements.md): the Xenos resolves into tiled layouts only, and into the color, 16/32-bit and depth
  // formats, never a block-compressed one. A linear or compressed fetch at an address a resolve once wrote is a texture
  // the CPU loaded there since (the resolved texture outlives the game's memory): read from guest memory. In sa2-nx
  // such a fetch took a stale shadow map and a HUD box lost its fill.
  const uint32_t formato_fetch = f[1] & 0x3F;
  const bool comprimido = (formato_fetch >= 18 && formato_fetch <= 20) || formato_fetch == 49 ||
                          (formato_fetch >= 51 && formato_fetch <= 53) || formato_fetch == 59 ||
                          formato_fetch == 58 /* DXT3A */ || formato_fetch == 60 /* CTX1 */;
  const bool puede_ser_resuelta = ((f[0] >> 31) & 0x1) && !comprimido;
  if (!cubo && !volumen && puede_ser_resuelta) {
    const uint32_t base_phys = base & 0x1FFFFFFF;
    if (!caras_cubo_directo_.empty()) {
      if (const auto it_cubo = caras_cubo_directo_.find(base_phys); it_cubo != caras_cubo_directo_.end()) [[unlikely]] {
        const auto it_res = resueltas_.find(base_phys);
        if (it_res != resueltas_.end() && it_res->second.en_cubo_directo && !ResueltaPisada(base_phys, f)) {
          const DestinoCaraCubo dc = it_cubo->second;
          const uint32_t ancho_fetch = unidimensional ? dc.ancho : (f[2] & 0x1FFF) + 1;
          const uint32_t alto_fetch = unidimensional ? 1 : ((f[2] >> 13) & 0x1FFF) + 1;
          const int32_t ajuste = int32_t(((f[3] >> 13) & 0x3F) << 26) >> 26;
          auto it_tex = texturas_.find(dc.clave_cubo);
          if (!unidimensional && ancho_fetch == dc.ancho && alto_fetch == dc.alto &&
              dc.ancho_res >= dc.ancho && dc.alto_res >= dc.alto && ajuste + dc.sesgo == 0 &&
              it_tex != texturas_.end() && it_tex->second.imagen.viva &&
              it_tex->second.imagen.serie == dc.serie_cubo) {
            es_resuelta_out = true;
            ancho_out = dc.ancho;
            alto_out = dc.alto;
            prueba(true);
            const uint32_t ranura_slice = VistaDeSliceCubo(it_tex->second.imagen, dc.nivel, dc.cara, swizzle,
                                                           dc.intercambio_rb ? kSwizzleBGRA : kSwizzleRGBA);
            if (rastrear_slice_cubo_) {
              slice_leido_en_dibujo_ = {true, dc.clave_cubo, dc.serie_cubo, dc.nivel,
                                        dc.cara, dc.ancho, dc.alto, ranura_slice};
            }
            return ranura_slice;
          }
          MaterializarCaraCubo2D(base_phys);
        }
      }
    }
    if (const ImagenDk* resuelta = TexturaResuelta(base_phys); resuelta && !ResueltaPisada(base_phys, f)) {
      es_resuelta_out = true;
#ifndef FH1_REPLAY
      // FH1-nx: shadows off (pinyon_shift_fh1_shadows): the game stopped resolving its mask, whose last contents would
      // stay on screen. Lit, as the mask has it on lit geometry: bytes FF FF 00 00; FF in the last two channels blows
      // the car paint out to cyan or pink. A view that still resolves it (the cockpit) keeps the real one.
      if ((base & 0x1FFFFFFF) == kMascaraSombras && !REXCVAR_GET(pinyon_shift_fh1_shadows) &&
          fotograma_ > mascara_resuelta_en_ + 2) {
        ancho_out = resuelta->ancho;
        alto_out = resuelta->alto;
        prueba(true);
        return VistaDe(mascara_luz_, swizzle, resuelta->intercambio_rb ? kSwizzleBGRA : kSwizzleRGBA);
      }
#endif
      // FH1-nx: a fetch larger than the texture resolved at its base: the pieces resolved below it (ResueltaCompuesta).
      const uint32_t ancho_fetch = unidimensional ? resuelta->ancho : (f[2] & 0x1FFF) + 1;
      const uint32_t alto_fetch = unidimensional ? 1 : ((f[2] >> 13) & 0x1FFF) + 1;
      if (ancho_fetch > resuelta->ancho || alto_fetch > resuelta->alto) {
        const uint32_t pitch_texels = ((f[0] >> 22) & 0x1FF) << 5;
        if (const ImagenDk* compuesta = ResueltaCompuesta(base & 0x1FFFFFFF, ancho_fetch, alto_fetch, pitch_texels,
                                                          (f[0] >> 31) & 0x1)) {
          resuelta = compuesta;
        } else if (tamanos_avisados_.size() < 16 && tamanos_avisados_.insert(base).second) {
          REXLOG_WARN("[deko3d] fetch {:08X} of {}x{} (format {}, pitch {}, {}) samples a resolved texture of {}x{}",
                      base & 0x1FFFFFFF, ancho_fetch, alto_fetch, f[1] & 0x3F, pitch_texels,
                      (f[0] >> 31) & 0x1 ? "tiled" : "linear", resuelta->ancho, resuelta->alto);
        }
      } else if (!resuelta->EsZ() && fh1::nativo::EsRellenoDeFila(ancho_fetch, resuelta->ancho)) {
        if (const ImagenDk* recortada = ResueltaRecortada(base_phys, *resuelta, ancho_fetch)) {
          resuelta = recortada;
        }
      }
      // FH1-nx: the fetch constant's exp_adjust (dword 3, bits 13-18, signed) is not applied; a biased resolve holds
      // its values before the bias, so the pairing the game uses (resolve -2, fetch +2) comes out right. Another
      // pairing gets a copy scaled by 2^(bias + exp_adjust), made once per resolve.
      const int32_t ajuste = int32_t(((f[3] >> 13) & 0x3F) << 26) >> 26;
      const bool escalable = !resuelta->EsZ() &&
                             (resuelta->formato == DkImageFormat_RGBA16_Float ||
                              resuelta->formato == DkImageFormat_RG16_Float ||
                              resuelta->formato == DkImageFormat_R32_Float ||
                              resuelta->formato == DkImageFormat_RGBA8_Unorm ||
                              resuelta->formato == DkImageFormat_RGB10A2_Unorm);
      if (ajuste + resuelta->sesgo != 0 && escalable) {
        if (const ImagenDk* escalada = ResueltaEscalada(base & 0x1FFFFFFF, *resuelta, ajuste)) {
          resuelta = escalada;
        }
      }
      if (ajuste + resuelta->sesgo != 0) {
        Avisar(33, "a resolved texture sampled with an exp_adjust that does not undo its resolve bias");
        if (ajustes_avisados_.size() < 48 && ajustes_avisados_.insert(base | 0x80000000u).second) {
          REXLOG_WARN("[deko3d] exp_adjust {} on resolved texture {:08X} {}x{} (bias {}, guest format {})", ajuste,
                      base & 0x1FFFFFFF, resuelta->ancho, resuelta->alto, resuelta->sesgo, f[1] & 0x3F);
        }
      }
      // Resolved textures report their size like any other (without it the shadow PCF taps collapse).
      ancho_out = resuelta->ancho;
      alto_out = resuelta->alto;
      if (resuelta->EsZ()) {
        // FH1-nx: a color fetch of a depth resolve reads the raw word as bytes (the motion blur).
        static const bool como_bytes = REXCVAR_GET(fh1_dk_profundidad_como_bytes);
        if (como_bytes && (formato_fetch == 6 || formato_fetch == 50)) {
          if (resuelta->z_en_color) {
            if (const ImagenDk* z24 = DevolverProfundidad(base & 0x1FFFFFFF)) {
              resuelta = z24;
            }
          }
          if (const ImagenDk* bytes = ResueltaBytesProfundidad(base & 0x1FFFFFFF, *resuelta)) {
            puntual = true;
            ancho_out = bytes->ancho;
            alto_out = bytes->alto;
            prueba(true);
            return VistaDe(*bytes, swizzle, kSwizzleRGBA);
          }
        }
        // A depth copy (k_24_8): depth in R, which the fetch swizzle distributes; read unfiltered.
        puntual = true;
        prueba(true);
        return VistaDe(*resuelta, swizzle, kSwizzleRRRR);
      }
      // The emulation's copy swaps channels in memory (copy_dest_swap) and the fetch swizzle undoes it; here the copy
      // is image to image, so the swap goes into the host channels.
      prueba(true);
      return VistaDe(*resuelta, swizzle, resuelta->formato == DkImageFormat_R8_Unorm ? kSwizzleRRRR
                                         : resuelta->intercambio_rb                  ? kSwizzleBGRA
                                                                                     : kSwizzleRGBA);
    }
  }
  // Early fast-hit path for already-created, unchanged memory textures: avoids FormatoDe, 16-level mip layout
  // computation, std::ldexp, and sign/format classification on ~99% of cache_fetch_ misses.
  const uint32_t claves[5] = {f[0] & 0xFFC003FC, f[1], f[2],
                              ((f[4] >> 2) & 0xFFu) | (((f[3] >> 13) & 0x3Fu) << 8), f[5] >> 9};
#if defined(__aarch64__) && defined(__ARM_FEATURE_CRC32)
  const uint64_t w01 = uint64_t(claves[0]) | (uint64_t(claves[1]) << 32);
  const uint64_t w23 = uint64_t(claves[2]) | (uint64_t(claves[3]) << 32);
  uint32_t c0 = __crc32cd(0x9E3779B9u, w01);
  uint32_t c1 = __crc32cd(0x85EBCA6Bu, w23);
  c0 = __crc32cd(c0, w23);
  c1 = __crc32cd(c1, w01);
  c0 = __crc32cw(c0, claves[4]);
  c1 = __crc32cw(c1, claves[4] ^ 0xC2B2AE35u);
  const uint64_t clave = (uint64_t(c0) << 32) | uint64_t(c1);
#else
  const uint64_t clave = HuellaCorta(claves, sizeof(claves));
#endif
  const uint64_t hash_textura = decltype(cache_texturas_)::HashDe(clave);
  if (!cubo || !puede_ser_resuelta) {
    if (TexturaDk* rapida = cache_texturas_.Buscar(clave, hash_textura);
        rapida && rapida->imagen.viva &&
        ((forzar && rapida->validado_entero_fotograma == fotograma_) ||
         (!forzar && (rapida->fotograma == fotograma_ ||
                      (rapida->con_contenido && fotograma_ < rapida->siguiente &&
                       !VuelveAUsarse(rapida->ultimo_uso, fotograma_)))))) [[likely]] {
      rapida->ultimo_uso = fotograma_;
      ancho_out = rapida->imagen.ancho;
      alto_out = rapida->imagen.alto;
      valido_hasta = forzar ? fotograma_
                            : (rapida->siguiente > fotograma_
                                   ? std::min(rapida->siguiente - 1, fotograma_ + kFotogramasEnlaceMax)
                                   : fotograma_);
      if (tex_slot_id_out && !cubo && !volumen && rapida->imagen.tipo == DkImageType_2D) {
        if (rapida->slot_id == UINT32_MAX) {
          AsignarTexSlot(*rapida, base & 0x1FFFFFFF);
        }
        *tex_slot_id_out = rapida->slot_id;
      }
      prueba(rapida->validado_entero_fotograma == fotograma_);
      return VistaDe(rapida->imagen, swizzle, rapida->swizzle_host);
    }
  }
  const uint32_t formato = f[1] & 0x3F;
  FormatoDk tf;
  if (!FormatoDe(formato, tf)) {
    // Depth-only EDRAM formats (k_24_8 = 22, k_24_8_FLOAT = 23) can only be created by a depth resolve; when sampled
    // on frame 1 before the first shadow pass resolves them, return 1.0 (unshadowed white, slot 3) quietly.
    if (formato == 22 || formato == 23) {
      es_resuelta_out = true;
      if (formatos_avisados_.size() < 16 && formatos_avisados_.insert(base).second) {
        REXLOG_DEBUG("[deko3d] depth texture {:08X} {}x{} format {} sampled before first resolve; using 1.0 fallback",
                     base & 0x1FFFFFFF, (f[2] & 0x1FFF) + 1, ((f[2] >> 13) & 0x1FFF) + 1, formato);
      }
      puntual = true;
      prueba(true);
      return (!volumen && !cubo) ? 3u : VaciaDe(tipo_shader);
    }
    if (formatos_avisados_.size() < 16 && formatos_avisados_.insert(base).second) {
      REXLOG_WARN("[deko3d] texture {:08X} {}x{} format {}: no resolved texture there (format not supported from "
                  "memory)",
                  base & 0x1FFFFFFF, (f[2] & 0x1FFF) + 1, ((f[2] >> 13) & 0x1FFF) + 1, formato);
    }
    Avisar(400 + formato, "texture format not supported yet: an empty one is used");
    prueba(true);
    return VaciaDe(tipo_shader);
  }
  // size_2d: 13 + 13 bits; size_3d: 11 + 11 + 10 bits (xenos.h).
  // size_1d: 24 bits of width.
  const uint32_t ancho = unidimensional ? std::min<uint32_t>((f[2] & 0xFFFFFF) + 1, 16384)
                         : volumen      ? (f[2] & 0x7FF) + 1
                                        : (f[2] & 0x1FFF) + 1;
  const uint32_t alto = unidimensional ? 1 : volumen ? ((f[2] >> 11) & 0x7FF) + 1 : ((f[2] >> 13) & 0x1FFF) + 1;
  const uint32_t fondo = volumen ? ((f[2] >> 22) & 0x3FF) + 1 : 0;
  if (volumen && tf.bloque > 1) {
    Avisar(38, "compressed 3D texture: an empty one is used");
    prueba(true);
    return VaciaDe(tipo_shader);
  }
  const uint32_t capas = cubo ? 6 : 1;
  const uint32_t bloques_x = (ancho + tf.bloque - 1) / tf.bloque;
  const uint32_t bloques_y = (alto + tf.bloque - 1) / tf.bloque;
  const uint32_t pitch_bloques = std::max<uint32_t>((((f[0] >> 22) & 0x1FF) << 5) / tf.bloque, 1);
  // Cubemap faces are consecutive: each takes its base level with rows and columns aligned to 32 blocks and the
  // total to 4 KB (GetGuestTextureLayout).
  const uint64_t zancada_cara =
      (uint64_t((pitch_bloques + 31) & ~uint32_t(31)) * tf.bytes * ((bloques_y + 31) & ~uint32_t(31)) + 4095) &
      ~uint64_t(4095);

  // Mip levels with the rules of GetSubresourcesFromFetchConstant: no mip address, no mips; the maximum clamped to the
  // size; without the base or with a minimum above 0, the base is not read. 3D textures: base only.
  static const bool mipmaps = REXCVAR_GET(fh1_nativo_mipmaps);
  const bool mosaico = (f[0] >> 31) & 0x1;
  const uint64_t dir_base = uint64_t(base) & 0x1FFFFFFF;
  const uint64_t dir_mips = uint64_t((f[5] >> 12) & 0x1FFFF) << 12;
  const uint32_t nivel_empaquetado =
      mipmaps && !volumen && ((f[5] >> 11) & 0x1) ? NivelEmpaquetado(ancho, alto) : UINT32_MAX;
  uint32_t nivel_max = 0;
  bool leer_base = true;
  if (mipmaps && !volumen && dir_mips != 0) {
    const uint32_t tam_max = Log2Suelo(std::max(ancho, alto));
    uint32_t nivel_min = std::min((f[4] >> 2) & 0xFu, tam_max);
    nivel_max = std::max(std::min((f[4] >> 6) & 0xFu, tam_max), nivel_min);
    if (nivel_max != 0) {
      if (dir_base == 0) {
        nivel_min = std::max(nivel_min, 1u);
      }
      leer_base = nivel_min == 0;
    }
  }
  // Mip regions from dir_mips (GetGuestTextureLayout): rows of 32 blocks from the size rounded up to a power of 2
  // (and 256-byte rows if linear), layers aligned to 4 KB; the packed tail's levels share its first region.
  struct RegionMip {
    uint64_t desplazamiento = 0;
    uint64_t fila_bytes = 0;
    uint64_t zancada = 0;
    uint32_t pitch_bloques = 0;
  };
  std::array<RegionMip, 16> regiones{};
  uint64_t extension_mips = 0;
  if (nivel_max != 0) {
    const uint32_t ultima = nivel_empaquetado == 0 ? 0 : std::min(nivel_max, nivel_empaquetado);
    for (uint32_t s = nivel_empaquetado == 0 ? 0 : 1; s <= ultima; ++s) {
      RegionMip& region = regiones[s];
      const uint32_t fila_texels = std::max(std::bit_ceil(ancho) >> s, 1u);
      const uint32_t filas_texels = std::max(std::bit_ceil(alto) >> s, 1u);
      region.pitch_bloques = ((fila_texels + tf.bloque - 1) / tf.bloque + 31) & ~31u;
      region.fila_bytes = uint64_t(region.pitch_bloques) * tf.bytes;
      if (!mosaico) {
        region.fila_bytes = (region.fila_bytes + 255) & ~uint64_t(255);
      }
      const uint64_t filas_bloques = uint64_t(((filas_texels + tf.bloque - 1) / tf.bloque + 31) & ~31u);
      region.zancada = (region.fila_bytes * filas_bloques + 4095) & ~uint64_t(4095);
      region.desplazamiento = extension_mips;
      extension_mips += region.zancada * capas;
    }
    if (dir_mips + extension_mips > kMemoriaFisica) {
      nivel_max = 0;  // the mips would go past memory: base only
      extension_mips = 0;
      leer_base = true;
    }
  }
  // With the packed tail from level 0 (short side of 16 texels or less), the base does not start at its address
  // either.
  uint32_t base_ox = 0;
  uint32_t base_oy = 0;
  if (nivel_empaquetado == 0) {
    DesplazamientoEmpaquetado(ancho, alto, tf.bloque, 0, base_ox, base_oy);
  }

  // The game's dynamic cubemaps (the car's environment, the rear-view mirror's face): their faces are resolves to
  // consecutive addresses, so the guest memory never holds them. Each face is copied from its resolved texture into
  // the cube's layer once per frame, at the first draw that samples it (the Vulkan path does the same in its upload
  // command buffer, a frame later).
  if (cubo && puede_ser_resuelta) {  // FH1-nx: as for 2D (puede_ser_resuelta)
    std::array<const ImagenDk*, 6> caras{};
    bool resueltas = true;
    for (uint32_t c = 0; c < 6 && resueltas; ++c) {
      caras[c] = TexturaResuelta(uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF));
      // FH1-nx: any color format the six share. Require exact face dimensions so a stale unrelated 2D render target
      // (e.g. 512x288) that happened to share address 0 with a 64x64 static cubemap does not falsely match face 0.
      resueltas = caras[c] && !caras[c]->EsZ() && caras[c]->formato == caras[0]->formato &&
                  caras[c]->ancho == ancho && caras[c]->alto == alto;
    }
    if (!resueltas && caras[0] && !caras[0]->EsZ() && caras[0]->ancho == ancho && caras[0]->alto == alto &&
        !cubo_sin_caras_avisado_) {
      // Once: what the faces were, for a cube whose first face matched in size but the rest do not make a cube.
      cubo_sin_caras_avisado_ = true;
      for (uint32_t c = 0; c < 6; ++c) {
        const ImagenDk* cara = TexturaResuelta(uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF));
        REXLOG_WARN("[deko3d] cube {:08X} {}x{}: face {} at {:08X}: {}", base, ancho, alto, c,
                    uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF),
                    cara ? fmt::format("resolved {}x{} dk format {}{}", cara->ancho, cara->alto, int(cara->formato),
                                       cara->profundidad ? " depth" : "")
                         : std::string("not resolved"));
      }
    }
    if (!resueltas) {
      for (uint32_t c = 0; c < 6; ++c) {
        caras_cubo_memoria_.insert(uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF));
      }
    }
    if (resueltas) {
      es_resuelta_out = true;
      // FH1-nx: its mip levels too, when all six faces of each are resolved where the fetch's mip address lays them
      // out (dir_mips + the level's region + face x its stride, GetGuestTextureLayout). FH1 resolves its environment
      // cube's whole chain (256x256 to 1x1, every face of every level) and samples it with textureLod at the blur
      // level of each surface (158 cube fetches in the package): with level 0 alone every reflection was sharp.
      // Pinyon Shift's "dark world" (docs/NATIVE_PORT_BACKLOG.md, NP-12.4) began at that mip chain too.
      std::array<std::array<const ImagenDk*, 6>, kNivelesCuboResuelto> niveles_caras{};
      niveles_caras[0] = caras;
      uint32_t niveles = 1;
      const uint32_t ultimo_nivel = std::min({nivel_max, kNivelesCuboResuelto - 1,
                                              nivel_empaquetado == UINT32_MAX ? nivel_max : nivel_empaquetado});
      for (uint32_t s = 1; s <= ultimo_nivel; ++s) {
        const uint32_t w = std::max(ancho >> s, 1u), h = std::max(alto >> s, 1u);
        bool completo = true;
        for (uint32_t c = 0; c < 6 && completo; ++c) {
          const ImagenDk* m = TexturaResuelta(
              uint32_t((dir_mips + regiones[s].desplazamiento + c * regiones[s].zancada) & 0x1FFFFFFF));
          completo = m && !m->EsZ() && m->formato == caras[0]->formato && m->ancho >= w && m->alto >= h;
          niveles_caras[s][c] = m;
        }
        if (!completo) {
          break;
        }
        niveles = s + 1;
      }
      // FH1-nx: apply exp_adjust + resolve bias on resolved cubemaps, as the 2D resolved path does (ResueltaEscalada).
      // Gamma (sign 3) is ignored as on the 2D resolved path: the car shaders square the samples themselves.
      const int32_t ajuste_cubo = int32_t(((f[3] >> 13) & 0x3F) << 26) >> 26;
      const int32_t exponente_cubo = caras[0]->sesgo + ajuste_cubo;
      const bool cubo_escalable = caras[0]->formato == DkImageFormat_RGBA16_Float ||
                                  caras[0]->formato == DkImageFormat_RG16_Float ||
                                  caras[0]->formato == DkImageFormat_R32_Float ||
                                  caras[0]->formato == DkImageFormat_RGBA8_Unorm ||
                                  caras[0]->formato == DkImageFormat_RGB10A2_Unorm;
      const bool escalar_cubo = exponente_cubo != 0 && cubo_escalable;
      const DkImageFormat formato_cubo =
          (escalar_cubo &&
           (caras[0]->formato == DkImageFormat_RGBA8_Unorm || caras[0]->formato == DkImageFormat_RGB10A2_Unorm) &&
           exponente_cubo > 0)
              ? DkImageFormat_RGBA16_Float
              : caras[0]->formato;
      // FH1-nx: a named key. With the rvalue texturas_[clave ^ ...], GCC 16.1 LTO+PGO (the ct1 build of 2026-11-05 and
      // veinte4 of 2026-11-14) dropped the key's store before the node allocation, which then read a stale stack slot
      // and crashed on the first cube.
      const uint64_t clave_cubo = clave ^ 0x9E3779B97F4A7C15ull;
      const uint64_t hash_cubo = decltype(cache_texturas_)::HashDe(clave_cubo);
      TexturaDk* cubo_enc = cache_texturas_.Buscar(clave_cubo, hash_cubo);
      if (!cubo_enc) {
        cubo_enc = &texturas_[clave_cubo];
        cache_texturas_.Poner(clave_cubo, hash_cubo, cubo_enc);
      }
      TexturaDk& cubo_resuelto = *cubo_enc;
      if (cubo_resuelto.imagen.viva &&
          (cubo_resuelto.imagen.formato != formato_cubo || cubo_resuelto.imagen.niveles != niveles)) {
        if (cubo_render_directo_.activo && cubo_render_directo_.serie_cubo == cubo_resuelto.imagen.serie) {
          MaterializarCuboRenderDirecto(nullptr);
        }
        LimpiarCarasCuboDe(clave_cubo, 0);
        bytes_texturas_ -= cubo_resuelto.bytes;
        DestruirImagen(cubo_resuelto.imagen);
        cubo_resuelto = TexturaDk{};
      }
      if (!cubo_resuelto.imagen.viva) {
        // Port 730 (renut_ms_layer_resolve): UsageRender lets CopiarCarasCubo3D draw directly into each
        // cube face on the 3D engine (with exp_adjust + bias scaling inline), eliminating ResueltaEscalada
        // intermediates and both DkBarrier_Full copy-engine stalls.
        if (!CrearImagen(cubo_resuelto.imagen, DkImageType_Cubemap, formato_cubo, ancho, alto, 1, niveles,
                         DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine, "cube of resolved faces")) {
          cache_texturas_.Olvidar(clave_cubo, decltype(cache_texturas_)::HashDe(clave_cubo));
          texturas_.erase(clave_cubo);
          Avisar(32, "could not create a texture");
          prueba(true);
          return VaciaDe(tipo_shader);
        }
        const uint64_t bytes_texel = formato_cubo == DkImageFormat_RGBA16_Float ? 8 : 4;
        cubo_resuelto.bytes = uint64_t(ancho) * alto * bytes_texel * 6 * 4 / 3;
        bytes_texturas_ += cubo_resuelto.bytes;
        ++texturas_creadas_;
        REXLOG_INFO("[deko3d] cube {:08X} {}x{} from its resolved faces (dk format {}, {} levels, bias {}, exp_adjust "
                    "{}, sign {:02X}, swap {})",
                    base, ancho, alto, int(formato_cubo), niveles, caras[0]->sesgo, ajuste_cubo,
                    (f[0] >> 2) & 0xFFu, caras[0]->intercambio_rb ? 1 : 0);
      }
      // Port 730: draw dirty faces directly into cubo_resuelto.imagen slices on the 3D engine (with
      // exp_adjust + bias scale applied inline), avoiding both DkBarrier_Full stalls and intermediate 2D copies.
      std::array<CaraCubo3D, kNivelesCuboResuelto * 6> sucias_3d{};
      uint32_t n_sucias = 0;
      const bool refrescar = cubo_resuelto.fotograma != fotograma_;
      cubo_resuelto.fotograma = fotograma_;
      cubo_resuelto.ultimo_uso = fotograma_;  // or the eviction takes the reflection cube in use as idle
      const bool usar_3d = fs_copia_color_valido_ && vs_salida_valido_;
      for (uint32_t s = 0; refrescar && s < niveles; ++s) {
        const uint32_t w = std::max(ancho >> s, 1u), h = std::max(alto >> s, 1u);
        for (uint32_t c = 0; c < 6; ++c) {
          const ImagenDk* cara = niveles_caras[s][c];
          uint64_t& version = cubo_resuelto.caras_version[s * 6 + c];
          if (version == cara->version + 1) {
            continue;  // stored as version + 1, so a new cube (all 0) copies every face
          }
          const uint32_t addr_cara =
              s == 0 ? uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF)
                     : uint32_t((dir_mips + regiones[s].desplazamiento + c * regiones[s].zancada) & 0x1FFFFFFF);
          if (!caras_cubo_directo_.empty()) {
            if (const auto it_cd = caras_cubo_directo_.find(addr_cara); it_cd != caras_cubo_directo_.end()) {
              if (it_cd->second.clave_cubo != clave_cubo) {
                // A different cubemap key aliases this face address: materialize into the 2D Resuelta and blacklist.
                MaterializarCaraCubo2D(addr_cara);
              } else if (it_cd->second.serie_cubo != cubo_resuelto.imagen.serie) {
                // Same cubemap recreated with a new serie: erase stale mapping without blacklisting.
                if (const auto it_res = resueltas_.find(addr_cara); it_res != resueltas_.end()) {
                  it_res->second.en_cubo_directo = false;
                }
                caras_cubo_directo_.erase(it_cd);
                ++generacion_resueltas_;
              }
            }
          }
          version = cara->version + 1;
          if (usar_3d) {
            sucias_3d[n_sucias++] = {s, c, w, h, cara};
          } else {
            const ImagenDk* origen = cara;
            if (escalar_cubo) {
              if (const ImagenDk* escalada = ResueltaEscalada(addr_cara, *cara, ajuste_cubo);
                  escalada && escalada->formato == formato_cubo) {
                origen = escalada;
              }
            }
            if (origen->formato != formato_cubo) {
              version = 0;
              continue;
            }
            sucias_3d[n_sucias++] = {s, c, w, h, origen};
          }
        }
      }
      if (n_sucias) {
        const float escala_cubo = escalar_cubo ? std::ldexp(1.0f, exponente_cubo) : 1.0f;
        if (usar_3d && CopiarCarasCubo3D(cubo_resuelto.imagen, sucias_3d.data(), n_sucias, escala_cubo)) {
          ++cubos_refrescados_;
        } else {
          MarcarGpu(kGpuCopias);
          AntesDeTransferir();
          for (uint32_t idx = 0; idx < n_sucias; ++idx) {
            const CaraCubo3D& cs = sucias_3d[idx];
            if (cs.origen->formato != formato_cubo) {
              continue;
            }
            DkImageView destino;
            dkImageViewDefaults(&destino, &cubo_resuelto.imagen.imagen);
            destino.mipLevelOffset = uint8_t(cs.nivel);
            destino.mipLevelCount = 1;
            DkImageView origen;
            dkImageViewDefaults(&origen, &cs.origen->imagen);
            const DkImageRect a = {0, 0, 0, cs.w, cs.h, 1};
            const DkImageRect b = {0, 0, cs.cara, cs.w, cs.h, 1};
            dkCmdBufCopyImage(nucleo_.comandos(), &origen, &a, &destino, &b, 0);
            MarcarTransferencia(7, cs.origen, &cubo_resuelto.imagen, cs.w, cs.h);
          }
          ++cubos_refrescados_;
          if (g_.pase_valido) {
            MarcarGpu(categoria_pase_);
          }
        }
      }
      // Register each (nivel, cara) slice once per frame for direct-to-cubemap resolve in Copiar() when
      // exponente_cubo == 0 and formats match (skips both 2D Resuelta copies and CopiarCarasCubo3D).
      if (refrescar && usar_3d && !escalar_cubo && formato_cubo == caras[0]->formato && cubo_resuelto.imagen.viva &&
          !cubo_resuelto.imagen.comprimido) {
        LimpiarCarasCuboDe(clave_cubo, niveles);
        for (uint32_t s = 0; s < niveles; ++s) {
          const uint32_t w = std::max(ancho >> s, 1u), h = std::max(alto >> s, 1u);
          for (uint32_t c = 0; c < 6; ++c) {
            const uint32_t addr_cara =
                s == 0 ? uint32_t((dir_base + c * zancada_cara) & 0x1FFFFFFF)
                       : uint32_t((dir_mips + regiones[s].desplazamiento + c * regiones[s].zancada) & 0x1FFFFFFF);
            if (!caras_cubo_bloqueadas_.count(addr_cara)) {
              const ImagenDk* cara_res = niveles_caras[s][c];
              caras_cubo_directo_[addr_cara] = {
                  clave_cubo, cubo_resuelto.imagen.serie, uint8_t(s), uint8_t(c),
                  uint16_t(w), uint16_t(h), uint16_t(cara_res->ancho), uint16_t(cara_res->alto),
                  formato_cubo, cara_res->sesgo, cara_res->intercambio_rb};
            }
          }
        }
      }
      ancho_out = cubo_resuelto.imagen.ancho;
      alto_out = cubo_resuelto.imagen.alto;
      prueba(true);
      return VistaDe(cubo_resuelto.imagen, swizzle, caras[0]->intercambio_rb ? kSwizzleBGRA : kSwizzleRGBA);
    }
  }

  // Memory texture format, per-component signs (dword 0 bits 2-9: 0 unsigned, 1 signed, 2 biased, 3 gamma), and
  // exp_adjust (dword 3 bits 13-18, signed). Evaluated here (after resolved 2D and cubemap paths) so resolved textures
  // never falsely trigger memory-texture conversion or warnings.
  enum class ConvCpu : uint8_t { Ninguna, Dxt3a, UncompAHalf, EscalarHalf, EscalarFloat32 };
  FormatoDk tf_host = tf;
  ConvCpu conv_cpu = ConvCpu::Ninguna;
  bool sesgada = false;
  const int32_t ajuste_mem = int32_t(((f[3] >> 13) & 0x3F) << 26) >> 26;
  const float escala_mem = ajuste_mem ? std::ldexp(1.0f, ajuste_mem) : 1.0f;
  const uint8_t signos[4] = {
      uint8_t((f[0] >> 2) & 0x3u),
      uint8_t((f[0] >> 4) & 0x3u),
      uint8_t((f[0] >> 6) & 0x3u),
      uint8_t((f[0] >> 8) & 0x3u),
  };
  const uint32_t canales_uncomp = (formato == 2 || formato == 8 || formato == 24 || formato == 30 || formato == 36)
                                      ? 1u
                                  : (formato == 10 || formato == 25 || formato == 31 || formato == 37) ? 2u
                                  : (formato == 6 || formato == 50 || formato == 7 || formato == 54 || formato == 26 ||
                                     formato == 32 || formato == 38)
                                      ? 4u
                                      : 0u;
  const bool es_uncomp_16f = formato == 30 || formato == 31 || formato == 32;
  const bool es_uncomp_32f = formato == 36 || formato == 37 || formato == 38;
  const bool es_uncomp_entero = canales_uncomp != 0 && !es_uncomp_16f && !es_uncomp_32f;

  if (formato == 58) {
    // k_DXT3A: guest untiling/endian uses 4x4 8-byte blocks (tf); host image is R8_Unorm (tf_host).
    conv_cpu = ConvCpu::Dxt3a;
    tf_host = {DkImageFormat_R8_Unorm, 1, 1, 0, kSwizzleRRRR};
    if (ajuste_mem != 0) {
      Avisar(34, "a texture from memory sampled with exp_adjust: not applied");
    }
  } else if (es_uncomp_entero) {
    bool todos_cero = true, todos_uno = true, todos_dos = true;
    for (uint32_t c = 0; c < canales_uncomp; ++c) {
      todos_cero = todos_cero && (signos[c] == 0);
      todos_uno = todos_uno && (signos[c] == 1);
      todos_dos = todos_dos && (signos[c] == 2);
    }
    const DkImageFormat hw_gamma = FormatoGamma(tf.formato);
    const bool es_srgb_hw = hw_gamma != DkImageFormat_None && signos[0] == 3 && signos[1] == 3 && signos[2] == 3 &&
                            (signos[3] == 0 || signos[3] == 3);
    const DkImageFormat hw_signo = FormatoConSigno(tf.formato);
    if (ajuste_mem == 0 && todos_cero) {
      // Native hardware UNORM fast path.
    } else if (ajuste_mem == 0 && es_srgb_hw) {
      tf_host.formato = hw_gamma;
    } else if (ajuste_mem == 0 && todos_uno && hw_signo != DkImageFormat_None) {
      tf_host.formato = hw_signo;
    } else if (ajuste_mem == 0 && todos_dos && hw_signo != DkImageFormat_None && hw_signo != tf.formato) {
      tf_host.formato = hw_signo;
      sesgada = true;
    } else {
      // Promote to float16 on CPU: handles exp_adjust (e.g. RGB10A2 HDR), Xenos PWL gamma without hardware sRGB,
      // signed/biased RGB10A2, and mixed per-channel signs with zero runtime shader overhead.
      conv_cpu = ConvCpu::UncompAHalf;
      tf_host.bloque = 1;
      tf_host.unidad_orden = 0;
      tf_host.swizzle_host = tf.swizzle_host;
      if (canales_uncomp == 1) {
        tf_host.formato = DkImageFormat_R16_Float;
        tf_host.bytes = 2;
      } else if (canales_uncomp == 2) {
        tf_host.formato = DkImageFormat_RG16_Float;
        tf_host.bytes = 4;
      } else {
        tf_host.formato = DkImageFormat_RGBA16_Float;
        tf_host.bytes = 8;
      }
    }
  } else if (es_uncomp_16f || es_uncomp_32f) {
    if (ajuste_mem != 0) {
      conv_cpu = es_uncomp_16f ? ConvCpu::EscalarHalf : ConvCpu::EscalarFloat32;
    }
  } else {
    // Block-compressed formats (BC1/BC2/BC3/BC4/BC5): use hardware sRGB / SNORM where available.
    if (ajuste_mem != 0) {
      Avisar(34, "a texture from memory sampled with exp_adjust: not applied");
      if (ajustes_avisados_.size() < 48 && ajustes_avisados_.insert(base & 0x1FFFFFFF).second) {
        REXLOG_WARN("[deko3d] exp_adjust {} on texture {:08X} {}x{} format {} (sign {:02X}, dimension {})", ajuste_mem,
                    base & 0x1FFFFFFF, ancho, alto, formato, (f[0] >> 2) & 0xFF, dimension);
      }
    }
    const uint32_t signo_x = signos[0];
    if (signo_x == 3 || signo_x == 1) {
      const DkImageFormat cambiado = signo_x == 3 ? FormatoGamma(tf.formato) : FormatoConSigno(tf.formato);
      if (cambiado != DkImageFormat_None) {
        tf_host.formato = cambiado;
      } else {
        Avisar(signo_x == 3 ? 36 : 31, signo_x == 3 ? "a gamma texture in a format without sRGB: read as linear"
                                                    : "a signed texture in a format without snorm: read as unsigned");
      }
    } else if (signo_x == 2) {
      const uint32_t canales = CanalesDe(tf.formato);
      bool todos = canales != 0;
      for (uint32_t c = 0; c < canales && todos; ++c) {
        todos = signos[c] == 2;
      }
      const DkImageFormat cambiado = todos ? FormatoConSigno(tf.formato) : DkImageFormat_None;
      if (cambiado != DkImageFormat_None && cambiado != tf.formato) {
        tf_host.formato = cambiado;
        sesgada = true;
      } else {
        Avisar(40, "a biased signed texture with mixed signs or a format without snorm: read as unsigned");
      }
    }
  }

  TexturaDk* encontrada = cache_texturas_.Buscar(clave, hash_textura);
  if (!encontrada) {
    encontrada = &texturas_[clave];
    cache_texturas_.Poner(clave, hash_textura, encontrada);
  }
  TexturaDk& textura = *encontrada;
  if (VuelveAUsarse(textura.ultimo_uso, fotograma_)) {
    textura.siguiente = fotograma_;
    textura.intervalo = 1;
    textura.estables_seguidas = 0;
  }
  textura.ultimo_uso = fotograma_;
  if (!textura.imagen.viva) {
    // BC: the size in whole blocks, as the Vulkan backend (the shaders' 1/size is the host size).
    const uint32_t ancho_host = tf_host.bloque > 1 ? (ancho + 3) & ~uint32_t(3) : ancho;
    const uint32_t alto_host = tf_host.bloque > 1 ? (alto + 3) & ~uint32_t(3) : alto;
    const uint32_t niveles = std::min(nivel_max + 1, Log2Suelo(std::max(ancho_host, alto_host)) + 1);
    if (!CrearImagen(textura.imagen, cubo ? DkImageType_Cubemap : volumen ? DkImageType_3D : DkImageType_2D,
                     tf_host.formato, ancho_host, alto_host, volumen ? fondo : 1, niveles, 0, "texture")) {
      cache_texturas_.Olvidar(clave, hash_textura);
      texturas_.erase(clave);
      Avisar(32, "could not create a texture");
      prueba(true);
      return VaciaDe(tipo_shader);
    }
    textura.swizzle_host = tf_host.swizzle_host;
    for (uint32_t n = 0; n < niveles; ++n) {
      textura.bytes += uint64_t((std::max(ancho_host >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque) *
                       ((std::max(alto_host >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque) * tf_host.bytes * capas *
                       (fondo ? fondo : 1);
    }
    bytes_texturas_ += textura.bytes;
    ++texturas_creadas_;
    if (texturas_creadas_ <= 48) {
      REXLOG_INFO("[deko3d] texture {:08X} {}x{} format {} {} endian {} pitch {} swizzle {:03X}{}; levels {}", base,
                  ancho, alto, formato, mosaico ? "tiled" : "linear", (f[1] >> 6) & 0x3,
                  ((f[0] >> 22) & 0x1FF) << 5, swizzle, cubo ? " (cube)" : volumen ? " (3D)" : "", niveles);
    }
  }
  const uint32_t ranura = VistaDe(textura.imagen, swizzle, tf_host.swizzle_host);
  const uint32_t sid = AsignarTexSlot(textura, uint32_t(dir_base));
  if (tex_slot_id_out) {
    *tex_slot_id_out = sid;
  }
  // Until its next check nothing about it changes: the draws' per-fetch cache keeps the answer that long.
  auto listo = [&]() {
    valido_hasta = textura.siguiente > fotograma_ ? std::min(textura.siguiente - 1, fotograma_ + kFotogramasEnlaceMax)
                                                  : fotograma_;
    return ranura;
  };
  ancho_out = textura.imagen.ancho;
  alto_out = textura.imagen.alto;
  if (textura.fotograma == fotograma_ && (!forzar || textura.validado_entero_fotograma == fotograma_)) {
    prueba(textura.validado_entero_fotograma == fotograma_);
    return listo();  // already checked this frame (whole when the caller forces freshness)
  }
  if (!forzar && textura.con_contenido && fotograma_ < textura.siguiente) {
    prueba(false);
    return listo();
  }
  textura.fotograma = fotograma_;
  // The new guest fingerprint is committed only after the read and upload succeed: a failed read or a full upload
  // ring must not leave huella_cruda ahead of the texture's actual contents (the next check would think the stale
  // upload matched the guest bytes and publish it as fresh).
  uint64_t huella_nueva = 0;
  bool tiene_huella_nueva = false;
  // 2D and cubemaps: the guest bytes are fingerprinted before untiling; unchanged, nothing to do.
  if (!volumen) {
    const uint32_t log2_bloque = Log2Bytes(tf.bytes);
    const uint32_t bloques_x_leidos = bloques_x + base_ox;
    const uint32_t bloques_y_leidos = bloques_y + base_oy;
    const uint64_t extension_capa =
        mosaico ? uint64_t(std::max<int64_t>(DesplazamientoMosaico2D(int32_t((bloques_x_leidos - 1) & ~31u),
                                                                     int32_t((bloques_y_leidos - 1) & ~31u),
                                                                     pitch_bloques, log2_bloque),
                                             0)) +
                      (log2_bloque == 0 ? 0xA00u : log2_bloque == 1 ? 0xC00u : (0x400u << log2_bloque))
                : uint64_t(std::max(pitch_bloques, bloques_x_leidos)) * tf.bytes * (bloques_y_leidos - 1) +
                      uint64_t(bloques_x_leidos) * tf.bytes;
    const uint64_t extension = (capas - 1) * zancada_cara + extension_capa;
    if (dir_base + extension <= kMemoriaFisica) {
      if (!cubo) {
        textura.dir_base_phys = uint32_t(dir_base);
        textura.ext_base = extension;
        textura.dir_mips_phys = extension_mips ? uint32_t(dir_mips) : 0u;
        textura.ext_mips = extension_mips;
        textura.clave_tex = clave;
        textura.es_bc_grande = tf.bloque > 1 && (extension + extension_mips) > 65536;
      }
      if (muestreo_huellas_ < 0) {
        const int32_t cada = REXCVAR_GET(fh1_nativo_huellas_muestreo);
        muestreo_huellas_ = cada >= 2 ? std::min<int32_t>(cada, 64) : 0;
        presupuesto_huellas_ = uint64_t(std::max(REXCVAR_GET(fh1_nativo_huellas_kb_fotograma), 0)) * 1024;
        intervalo_max_huellas_ = uint32_t(std::clamp(REXCVAR_GET(fh1_nativo_huellas_intervalo_max), 1, 512));
        REXLOG_INFO("[deko3d] stable textures: sampled rechecks {}; budget {} KB per frame; max interval {} frames",
                    muestreo_huellas_ ? fmt::format("ON, 1 in {} whole, the first {} with both hashes",
                                                    muestreo_huellas_, kMuestrasAComprobar)
                                      : std::string("off"),
                    presupuesto_huellas_ >> 10, intervalo_max_huellas_);
      }
      // The sampled recheck (the Vulkan path's C3, fh1_nativo_huellas_muestreo): a stable texture (interval 8 or
      // more) whose sample matches is taken as unchanged; 1 in N of its rechecks is still whole, and the first
      // kMuestrasAComprobar compute both hashes. Not for textures whose sample would read more than half of their bytes.
      const uint64_t bytes_completa = extension + extension_mips;
      const uint64_t bytes_de_muestra = BytesMuestra(extension) + BytesMuestra(extension_mips);
      const bool es_bc_grande = tf.bloque > 1 && bytes_completa > 65536;
      // Proven-immutable large BC textures back off up to intervalo_max_huellas_ (default 64, jittered 0..15);
      // dynamic or small/uncompressed textures stay capped at 32 (jittered 0..7).
      auto sin_cambios = [&] {
        if (forzar) {
          // HUD/UI texture: rechecked whole next frame too.
          textura.intervalo = 1;
          textura.siguiente = fotograma_ + 1;
          return listo();
        }
        if (textura.estables_seguidas < 255) {
          ++textura.estables_seguidas;
        }
        uint32_t jitter = 0;
        textura.intervalo = SiguienteIntervaloTextura(textura.intervalo, textura.dinamica, es_bc_grande,
                                                      textura.estables_seguidas, intervalo_max_huellas_, clave, jitter);
        textura.siguiente = fotograma_ + textura.intervalo + jitter;
        return listo();
      };
      // FH1-nx: only large textures (>= 64 KB, excluding dynamic/streamed small BC buffers that rotate in place)
      // use guarded sampled rechecks; any single mismatch marks that texture dynamic and isolates its address without
      // turning off global sampling for the thousands of immutable world textures.
      const bool con_muestra = muestreo_huellas_ > 0 && !forzar && textura.con_contenido && !textura.dinamica &&
                               textura.intervalo >= 4 && bytes_completa >= 65536 &&
                               bytes_de_muestra * 2 <= bytes_completa &&
                               (bases_sin_muestra_.empty() || !bases_sin_muestra_.count(uint32_t(base)));
      const bool muestra_util = con_muestra && textura.intervalo >= 8 && textura.muestra_valida;
      const bool solo_muestra = muestra_util && muestras_comprobadas_ >= kMuestrasAComprobar &&
                                textura.muestras_seguidas + 1u < uint32_t(muestreo_huellas_);
      const uint64_t bytes_huella = solo_muestra ? bytes_de_muestra : bytes_completa + (con_muestra ? bytes_de_muestra : 0);
      // The per-frame budget: textures that doubled their interval together (one zone) are rechecked in the same
      // frame; a stable one that does not fit waits 1-2 frames (kAplazamientoMax times in a row at most). New and
      // changing textures never wait.
      if (fotograma_huellas_ != fotograma_) {
        fotograma_huellas_ = fotograma_;
        bytes_huella_fotograma_ = 0;
      }
      if (!forzar && presupuesto_huellas_ && textura.con_contenido && textura.intervalo >= 8 &&
          textura.aplazamientos < kAplazamientoMax && bytes_huella_fotograma_ > 0 &&
          bytes_huella_fotograma_ + bytes_huella > presupuesto_huellas_) {
        ++textura.aplazamientos;
        ++huellas_aplazadas_;
        textura.siguiente = fotograma_ + 1 + (clave & 1);
        prueba(false);
        return listo();
      }
      textura.aplazamientos = 0;
      bytes_huella_fotograma_ += bytes_huella;
      bytes_huella_ += bytes_huella;
      const uint8_t* const crudo_base = memoria_->TranslatePhysical(uint32_t(dir_base));
      const uint8_t* const crudo_mips = extension_mips ? memoria_->TranslatePhysical(uint32_t(dir_mips)) : nullptr;
      uint64_t muestra = 0;
      if (con_muestra) {
        muestra = HuellaMuestra(crudo_base, extension, 0);
        if (extension_mips) {
          muestra = HuellaMuestra(crudo_mips, extension_mips, muestra);
        }
      }
      const bool muestra_igual = muestra_util && muestra == textura.huella_muestra;
      if (solo_muestra && muestra_igual) {
        ++textura.muestras_seguidas;
        ++muestras_aciertos_;
        bytes_ahorrados_muestra_ += bytes_completa - bytes_de_muestra;
        prueba(false);  // a sampled check is never whole validation for HUD freshness
        return sin_cambios();
      }
      if (solo_muestra) {
        ++muestras_distintas_;  // the sample changed: now the whole hash
        bytes_huella_fotograma_ += bytes_completa;
        bytes_huella_ += bytes_completa;
      }
      uint64_t huella = HuellaBytesRapida(crudo_base, extension, 0);
      if (extension_mips) {
        huella = HuellaBytesRapida(crudo_mips, extension_mips, huella);
      }
      const bool completa_igual = textura.con_contenido && huella == textura.huella_cruda;
      if (muestra_util && !solo_muestra) {
        // The guard: this stable recheck computed both hashes.
        ++muestras_comprobadas_;
        if (muestra_igual && !completa_igual) {
          // Per-texture isolation only: textura.dinamica = true keeps this texture full-hashed forever, and
          // bases_sin_muestra_ remembers its guest base address across recreates without ever shutting off
          // sampling globally for unrelated immutable world textures.
          if (bases_sin_muestra_.size() >= kBasesSinMuestraMax) {
            bases_sin_muestra_.clear();
          }
          const bool nuevo_base = bases_sin_muestra_.insert(uint32_t(base)).second;
          if (nuevo_base && bases_sin_muestra_.size() <= 32) {
            REXLOG_WARN("[deko3d] the SAMPLE of texture {:08X} {}x{} format {} ({} KB base, {} KB mips) "
                        "missed a change the full hash saw (after {} rechecks with both): "
                        "that texture is always checked whole from now on",
                        base, ancho, alto, formato, extension >> 10, extension_mips >> 10, muestras_comprobadas_);
          }
          textura.dinamica = true;
          textura.estables_seguidas = 0;
          textura.muestra_valida = false;
        } else if (muestras_comprobadas_ == kMuestrasAComprobar) {
          REXLOG_INFO("[deko3d] hash sampling: {} rechecks with both hashes, no disagreement; staying "
                      "at 1 in {} whole",
                      muestras_comprobadas_, muestreo_huellas_);
        }
      }
      if (completa_igual) {
        if (con_muestra && muestreo_huellas_ > 0) {
          textura.huella_muestra = muestra;
          textura.muestra_valida = true;
        }
        textura.muestras_seguidas = 0;
        textura.validado_entero_fotograma = fotograma_;
        prueba(true);
        return sin_cambios();
      }
      if (textura.con_contenido) {
        textura.dinamica = true;
      }
      textura.estables_seguidas = 0;
      textura.muestra_valida = false;  // new content: its sample is taken at the next whole check
      textura.muestras_seguidas = 0;
      huella_nueva = huella;
      tiene_huella_nueva = true;
    }
  }
  // Every level, layer after layer, untiled and in host byte order.
  const ImagenDk& img = textura.imagen;
  std::array<size_t, 16> desplazamiento_nivel{};
  std::array<size_t, 16> bytes_capa_nivel{};
  size_t bytes_datos = 0;
  for (uint32_t n = 0; n < img.niveles; ++n) {
    const uint32_t bx_host = (std::max(img.ancho >> n, 1u) + tf.bloque - 1) / tf.bloque;
    const uint32_t by_host = (std::max(img.alto >> n, 1u) + tf.bloque - 1) / tf.bloque;
    desplazamiento_nivel[n] = bytes_datos;
    bytes_capa_nivel[n] = size_t(bx_host) * by_host * tf.bytes;
    bytes_datos += bytes_capa_nivel[n] * capas * (fondo ? fondo : 1);
  }
  temporal_.assign(bytes_datos, 0);
  const uint32_t bloques_x_host = (img.ancho + tf.bloque - 1) / tf.bloque;
  const uint32_t bloques_y_host = (img.alto + tf.bloque - 1) / tf.bloque;
  if (volumen) {
    if (!LeerVolumen(f, tf, bloques_x, bloques_y, fondo, bloques_x_host, bloques_y_host, pitch_bloques, mosaico,
                     temporal_.data())) {
      Avisar(33, "texture outside memory");
      prueba(!textura.con_contenido);
      return textura.con_contenido ? ranura : VaciaDe(tipo_shader);
    }
    // 3D textures have no raw fingerprint: the untiled data decides.
    const uint64_t huella = HuellaBytesRapida(temporal_.data(), temporal_.size(), 0);
    if (textura.con_contenido && huella == textura.huella_cruda) {
      if (forzar) {
        textura.intervalo = 1;
        textura.siguiente = fotograma_ + 1;
      } else {
        textura.intervalo = std::min<uint32_t>(textura.intervalo * 2, 32);
        textura.siguiente = fotograma_ + textura.intervalo;
      }
      textura.validado_entero_fotograma = fotograma_;
      prueba(true);
      return listo();
    }
    huella_nueva = huella;
    tiene_huella_nueva = true;
  } else {
    for (uint32_t c = 0; c < (leer_base ? capas : 0u); ++c) {
      if (!LeerNivel(dir_base + c * zancada_cara, mosaico, pitch_bloques,
                     uint64_t(std::max(pitch_bloques, bloques_x)) * tf.bytes, tf, base_ox, base_oy, bloques_x, bloques_y,
                     bloques_x_host, temporal_.data() + bytes_capa_nivel[0] * c)) {
        Avisar(33, "texture outside memory");
        prueba(!textura.con_contenido);
        return textura.con_contenido ? ranura : VaciaDe(tipo_shader);
      }
    }
    for (uint32_t n = 1; n < img.niveles; ++n) {
      const uint32_t s = nivel_empaquetado == 0 ? 0 : std::min(n, nivel_empaquetado);
      uint32_t ox = 0;
      uint32_t oy = 0;
      if (n >= nivel_empaquetado) {
        DesplazamientoEmpaquetado(ancho, alto, tf.bloque, n, ox, oy);
      }
      const uint32_t bx_invitado = (std::max(ancho >> n, 1u) + tf.bloque - 1) / tf.bloque;
      const uint32_t by_invitado = (std::max(alto >> n, 1u) + tf.bloque - 1) / tf.bloque;
      const uint32_t bx_host = (std::max(img.ancho >> n, 1u) + tf.bloque - 1) / tf.bloque;
      const uint32_t by_host = (std::max(img.alto >> n, 1u) + tf.bloque - 1) / tf.bloque;
      bool fuera = false;
      for (uint32_t c = 0; c < capas && !fuera; ++c) {
        fuera = !LeerNivel(dir_mips + regiones[s].desplazamiento + c * regiones[s].zancada, mosaico,
                           regiones[s].pitch_bloques, regiones[s].fila_bytes, tf, ox, oy, std::min(bx_invitado, bx_host),
                           std::min(by_invitado, by_host), bx_host,
                           temporal_.data() + desplazamiento_nivel[n] + bytes_capa_nivel[n] * c);
      }
      if (fuera) {
        Avisar(39, "mip level outside memory: left at zero");
        break;
      }
    }
  }
  const uint32_t orden = (f[1] >> 6) & 0x3;
  if (orden && (tf.unidad_orden == 2 || tf.unidad_orden == 4)) {
    CambiarOrdenBytes(temporal_.data(), temporal_.size(), tf.unidad_orden, orden);
  }
  if (sesgada) {
    SesgadaAConSigno(temporal_.data(), temporal_.size(), tf_host.formato);
  }
  const uint32_t num_capas = capas * (fondo ? fondo : 1);
  std::array<size_t, 16> desplazamiento_host{};
  std::array<size_t, 16> bytes_capa_host{};
  size_t bytes_datos_host = 0;
  for (uint32_t n = 0; n < img.niveles; ++n) {
    const uint32_t bx_h = (std::max(img.ancho >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque;
    const uint32_t by_h = (std::max(img.alto >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque;
    desplazamiento_host[n] = bytes_datos_host;
    bytes_capa_host[n] = size_t(bx_h) * by_h * tf_host.bytes;
    bytes_datos_host += bytes_capa_host[n] * num_capas;
  }
  const uint8_t* datos_subida = temporal_.data();
  switch (conv_cpu) {
    case ConvCpu::Ninguna:
      break;
    case ConvCpu::EscalarHalf:
      EscalarHalfEnSitio(temporal_.data(), temporal_.size(), escala_mem);
      break;
    case ConvCpu::EscalarFloat32:
      EscalarFloat32EnSitio(temporal_.data(), temporal_.size(), escala_mem);
      break;
    case ConvCpu::Dxt3a:
      temporal_conv_.resize(bytes_datos_host);
      for (uint32_t n = 0; n < img.niveles; ++n) {
        const uint32_t w_mip = std::max(img.ancho >> n, 1u);
        const uint32_t h_mip = std::max(img.alto >> n, 1u);
        const uint32_t bx_guest = (w_mip + tf.bloque - 1) / tf.bloque;
        const uint32_t by_guest = (h_mip + tf.bloque - 1) / tf.bloque;
        for (uint32_t c = 0; c < num_capas; ++c) {
          ConvertirDxt3aAR8(temporal_.data() + desplazamiento_nivel[n] + bytes_capa_nivel[n] * c, bx_guest, by_guest,
                            w_mip, h_mip, temporal_conv_.data() + desplazamiento_host[n] + bytes_capa_host[n] * c);
        }
      }
      datos_subida = temporal_conv_.data();
      break;
    case ConvCpu::UncompAHalf:
      temporal_conv_.resize(bytes_datos_host);
      ConvertirUncompAHalf(formato, temporal_.data(), bytes_datos / tf.bytes, signos, escala_mem,
                           reinterpret_cast<uint16_t*>(temporal_conv_.data()));
      datos_subida = temporal_conv_.data();
      break;
  }
  // To the upload ring (it may move on to the next slot: the copies and the descriptors go with the slot they were
  // recorded in, and this texture's draws come after).
  const deko::Subida subida = Reservar(uint32_t(bytes_datos_host), 256);
  if (!subida) {
    Avisar(13, "texture larger than the upload ring");
    prueba(!textura.con_contenido);
    return textura.con_contenido ? ranura : VaciaDe(tipo_shader);
  }
  std::memcpy(subida.cpu, datos_subida, bytes_datos_host);
  DkCmdBuf previos = nucleo_.ComandosPrevios();
  for (uint32_t n = 0; n < img.niveles; ++n) {
    const uint32_t bx_host = (std::max(img.ancho >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque;
    const uint32_t by_host = (std::max(img.alto >> n, 1u) + tf_host.bloque - 1) / tf_host.bloque;
    DkImageView vista;
    dkImageViewDefaults(&vista, &img.imagen);
    vista.mipLevelOffset = uint8_t(n);
    // Layers (cube faces, 3D slices) by the rectangle's z; rows and layers in bytes of the upload.
    const uint32_t fila = bx_host * tf_host.bytes;
    const DkCopyBuf origen = {subida.gpu + desplazamiento_host[n], fila, fila * by_host};
    const DkImageRect rect = {0, 0, 0, std::max(img.ancho >> n, 1u), std::max(img.alto >> n, 1u),
                              volumen ? fondo : capas};
    dkCmdBufCopyBufferToImage(previos, &origen, &vista, &rect, 0);
  }
  if (progreso_bloque_) {
    dkCmdBufBarrier(previos, DkBarrier_Full, 0);  // the timestamp after the copy engine has done the copies
    Progreso& e = MarcarProgreso(previos, 'T');
    e.a = dir_base;
    e.b = bytes_datos_host;
    e.c = uint32_t(img.formato);
    e.d = (img.ancho << 16) | img.alto;
    e.e = volumen ? fondo : capas;
    e.f = img.niveles | (uint32_t(img.tipo) << 8);
  }
  if (tiene_huella_nueva) {
    textura.huella_cruda = huella_nueva;
  }
  textura.con_contenido = true;
  textura.intervalo = 1;
  textura.siguiente = fotograma_ + 1;
  textura.validado_entero_fotograma = fotograma_;
  ++texturas_subidas_;
  bytes_subidos_ += bytes_datos_host;
  prueba(true);
  return listo();
}

// Smooth incremental eviction above a soft watermark (87.5 % memory or 80 % descriptors), freeing a small per-frame
// budget of idle textures so bulk 3,500-texture (100-181 ms) stalls do not occur mid-race. If memory or descriptors
// still cross the hard limit (100 % memory or 87.5 % descriptors), evict down below the hard limit immediately.
void RenderDk::SoltarTexturasSiHaceFalta() {
  const uint64_t limite = uint64_t(REXCVAR_GET(fh1_nativo_texturas_mb_max)) << 20;
  const uint32_t tabla = nucleo_.config().descriptores_imagen;
  const auto descriptores_en_uso = [&] { return siguiente_descriptor_ - uint32_t(descriptores_libres_.size()); };
  const uint32_t desc_ahora = descriptores_en_uso();
  const bool duro_mem = bytes_texturas_ > limite;
  const bool duro_desc = desc_ahora > tabla / 8 * 7 && fotograma_ >= siguiente_intento_descriptores_;
  // The render targets share the image heap (fh1_dk_imagenes_max_mb) with the textures. A long drive can fill it while
  // the textures are still under their own limit; targets and resolves are then refused. So idle textures also go when
  // the heap runs low: from 128 MB of room until there are 176.
  const uint64_t holgura = nucleo_.HolguraImagenes();
  poco_sitio_imagenes_ = holgura < (uint64_t(poco_sitio_imagenes_ ? 176 : 128) << 20);
  const bool suave_mem = poco_sitio_imagenes_ || bytes_texturas_ > limite / 8 * 7;
  const bool suave_desc = desc_ahora > tabla / 5 * 4 && fotograma_ >= siguiente_intento_descriptores_;
  if (!duro_mem && !duro_desc && !suave_mem && !suave_desc) {
    return;
  }
  const size_t n_cubetas = texturas_.bucket_count();
  if (!n_cubetas) {
    return;
  }
  const bool duro = duro_mem || duro_desc;
  const uint64_t objetivo_mem = duro ? (limite / 16 * 15) : poco_sitio_imagenes_ ? 0 : (limite / 16 * 13);
  const uint32_t objetivo_desc = duro ? (tabla / 16 * 13) : (tabla / 4 * 3);
  // Per-frame budget in soft mode: small enough to cost < 0.3 ms while staying ahead of city streaming (~0.5 MB/s).
  const size_t max_cubetas = duro ? n_cubetas : std::min<size_t>(n_cubetas, 256);
  const uint64_t max_soltadas = duro ? UINT64_MAX : 48;
  const uint64_t max_bytes = duro ? UINT64_MAX : (uint64_t(6) << 20);
  uint64_t soltadas = 0, bytes = 0;
  bool necesita_generacion = false;
  uint64_t a_borrar[64];
  if (cubeta_texturas_ >= n_cubetas) {
    cubeta_texturas_ = 0;
  }
  // Cap eviction age at 180 frames (~6 s). Only bump generacion_texturas_ if an evicted texture still has
  // t.siguiente >= fotograma_ (otherwise cached valido_hasta entries referencing it are already expired).
  const uint64_t umbral_inactivo =
      std::min<uint64_t>(std::max<uint64_t>(kFotogramasSinUsoParaSoltar, uint64_t(intervalo_max_huellas_) + 32u), 180u);
  // A direct resolve leaves the face's pixels in the cube alone: such a cube stays until a 2D resolve replaces them.
  const auto tiene_caras_directas = [&](const TexturaDk& t) {
    return std::any_of(caras_cubo_directo_.begin(), caras_cubo_directo_.end(), [&](const auto& cara) {
      if (cara.second.serie_cubo != t.imagen.serie) {
        return false;
      }
      const auto it_res = resueltas_.find(cara.first);
      return it_res != resueltas_.end() && it_res->second.en_cubo_directo;
    });
  };
  for (size_t paso = 0; paso < max_cubetas; ++paso) {
    const bool falta_mem = bytes_texturas_ > objetivo_mem;
    const bool falta_desc = (duro_desc || suave_desc) && descriptores_en_uso() - soltadas > objetivo_desc;
    if ((!falta_mem && !falta_desc) || soltadas >= max_soltadas || bytes >= max_bytes) {
      break;
    }
    const size_t b = cubeta_texturas_;
    if (++cubeta_texturas_ >= n_cubetas) {
      cubeta_texturas_ = 0;
    }
    size_t n_borrar = 0;
    for (auto it = texturas_.begin(b); it != texturas_.end(b); ++it) {
      const TexturaDk& t = it->second;
      if (t.fotograma != UINT64_MAX && t.ultimo_uso + umbral_inactivo < fotograma_ && !tiene_caras_directas(t)) {
        a_borrar[n_borrar++] = it->first;
        if (n_borrar == std::size(a_borrar)) {
          break;
        }
      }
    }
    for (size_t i = 0; i < n_borrar; ++i) {
      auto it = texturas_.find(a_borrar[i]);
      if (it == texturas_.end()) {
        continue;
      }
      TexturaDk& t = it->second;
      if (t.siguiente >= fotograma_) {
        necesita_generacion = true;
      }
      bytes_texturas_ -= t.bytes;
      bytes += t.bytes;
      ++soltadas;
      if (t.imagen.tipo == DkImageType_Cubemap && !caras_cubo_directo_.empty()) {
        if (cubo_render_directo_.activo && cubo_render_directo_.serie_cubo == t.imagen.serie) {
          MaterializarCuboRenderDirecto(nullptr);
        }
        LimpiarCarasCuboDe(it->first, 0);
      }
      if (t.slot_id != UINT32_MAX) {
        LiberarTexSlot(t.slot_id);
        t.slot_id = UINT32_MAX;
      }
      DestruirImagen(t.imagen);
      texturas_.erase(it);
      if (soltadas >= max_soltadas || bytes >= max_bytes) {
        break;
      }
    }
  }
  if (duro_desc && !soltadas) {
    siguiente_intento_descriptores_ = fotograma_ + 60;  // nothing idle now: no full map walk every frame
  }
  if (soltadas) {
    cache_texturas_.Vaciar();
    if (necesita_generacion) {
      ++generacion_texturas_;  // a live cached fetch entry may still reference an evicted slot
      ++generacion_resueltas_;
    }
    if (duro || bytes >= (uint64_t(4) << 20)) {
      REXLOG_INFO("[deko3d] textures: {} released ({} MB, {}{}); {} left ({} MB), {} of {} image descriptors",
                  soltadas, bytes >> 20, duro ? "hard/" : "soft/",
                  (duro_desc || (!duro_mem && !suave_mem)) ? "descriptors" : "memory", texturas_.size(),
                  bytes_texturas_ >> 20, descriptores_en_uso(), tabla);
    }
  }
}

}  // namespace fh1::nativo
