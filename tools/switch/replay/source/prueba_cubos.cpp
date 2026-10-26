// FH1-nx replay NRO: texture uploads alone (prueba_cubos.h).

#include "prueba_cubos.h"

#include <deko3d.h>

#include <cstdint>
#include <cstring>

#include <rex/logging.h>

#include "nfsmw_dk_nucleo.h"

namespace fh1::replay {

namespace {

constexpr uint32_t kLado = 256;
constexpr uint32_t kBytesImagenes = 8u << 20;
constexpr uint32_t kBytesSubida = 2u << 20;  // the largest case (a 256x256 RGBA8 cube) reads 1.5 MB
constexpr uint32_t kBytesComandos = 64u << 10;

struct Caso {
  const char* nombre;
  DkImageType tipo;
  DkImageFormat formato;
  bool por_cara;  // one copy per layer (view layerOffset/layerCount) instead of one copy of every layer
};

// From the one most like the frame's working uploads to the frame's hung one.
constexpr Caso kCasos[] = {
    {"2D BC1 (like the frame's uploads that finish)", DkImageType_2D, DkImageFormat_RGBA_BC1, false},
    {"2D RGBA8", DkImageType_2D, DkImageFormat_RGBA8_Unorm, false},
    {"RGBA8 cube, one copy of 6 layers", DkImageType_Cubemap, DkImageFormat_RGBA8_Unorm, false},
    {"BC1 cube, one copy per face", DkImageType_Cubemap, DkImageFormat_RGBA_BC1, true},
    {"BC1 cube, one copy of 6 layers (the frame's case)", DkImageType_Cubemap, DkImageFormat_RGBA_BC1, false},
};

}  // namespace

bool ProbarSubidas(nfsmw::deko::Dispositivo& disp) {
  const DkDevice dev = disp.dispositivo();
  DkMemBlock imagenes = disp.CrearBloque(kBytesImagenes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image,
                                         "upload test: images");
  DkMemBlock subida = disp.CrearBloque(kBytesSubida, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                                       "upload test: data");
  DkMemBlock comandos = disp.CrearBloque(kBytesComandos, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached,
                                         "upload test: commands");
  auto* datos = static_cast<uint8_t*>(dkMemBlockGetCpuAddr(subida));
  for (uint32_t i = 0; i < kBytesSubida; ++i) {
    datos[i] = uint8_t(i * 7 + (i >> 9));
  }
  DkCmdBufMaker cm;
  dkCmdBufMakerDefaults(&cm, dev);
  DkCmdBuf cmd = dkCmdBufCreate(&cm);

  bool ok = true;
  for (const Caso& c : kCasos) {
    const bool cubo = c.tipo == DkImageType_Cubemap;
    const bool bc = c.formato == DkImageFormat_RGBA_BC1;
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev);
    m.type = c.tipo;
    m.format = c.formato;
    m.dimensions[0] = kLado;
    m.dimensions[1] = kLado;
    m.dimensions[2] = cubo ? 6 : 1;
    m.mipLevels = 1;
    DkImageLayout disposicion;
    dkImageLayoutInitialize(&disposicion, &m);
    const uint64_t bytes = dkImageLayoutGetSize(&disposicion);
    if (bytes > kBytesImagenes) {
      REXLOG_ERROR("[test] {}: {} bytes do not fit", c.nombre, bytes);
      continue;
    }
    DkImage imagen;
    dkImageInitialize(&imagen, &disposicion, imagenes, 0);

    const uint32_t capas = cubo ? 6 : 1;
    const uint32_t fila = bc ? (kLado / 4) * 8 : kLado * 4;
    const uint32_t capa = fila * (bc ? kLado / 4 : kLado);
    if (uint64_t(capa) * capas > kBytesSubida) {
      REXLOG_ERROR("[test] {}: the upload does not fit in the data block", c.nombre);
      continue;
    }
    dkCmdBufClear(cmd);
    dkCmdBufAddMemory(cmd, comandos, 0, kBytesComandos);
    const DkGpuAddr origen = dkMemBlockGetGpuAddr(subida);
    if (c.por_cara) {
      for (uint32_t z = 0; z < capas; ++z) {
        DkImageView vista;
        dkImageViewDefaults(&vista, &imagen);
        vista.layerOffset = uint16_t(z);
        vista.layerCount = 1;
        const DkCopyBuf o = {origen + DkGpuAddr(z) * capa, fila, capa};
        const DkImageRect rect = {0, 0, 0, kLado, kLado, 1};
        dkCmdBufCopyBufferToImage(cmd, &o, &vista, &rect, 0);
      }
    } else {
      DkImageView vista;
      dkImageViewDefaults(&vista, &imagen);
      const DkCopyBuf o = {origen, fila, capa};
      const DkImageRect rect = {0, 0, 0, kLado, kLado, capas};
      dkCmdBufCopyBufferToImage(cmd, &o, &vista, &rect, 0);
    }
    // As the renderer's pre-list: a full barrier after the copies, then the fence.
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
    DkFence valla{};
    dkCmdBufSignalFence(cmd, &valla, true);
    REXLOG_INFO("[test] {}: image of {} bytes, {} layers, submitting", c.nombre, bytes, capas);
    disp.Enviar(dkCmdBufFinishList(cmd), "the upload test");
    const DkResult r = dkFenceWait(&valla, 2'000'000'000ll);
    if (r != DkResult_Success) {
      REXLOG_ERROR("[test] {}: did NOT finish in 2 s (result {}, queue in error: {})", c.nombre, int(r),
                   disp.EnError() ? "yes" : "no");
      ok = false;
      break;
    }
    if (disp.EnError()) {
      // The fence passes, but the queue is in error: a fault the barrier did not wait for (a copy engine one).
      REXLOG_ERROR("[test] {}: finished, but the queue is left in error (a GPU fault)", c.nombre);
      ok = false;
      break;
    }
    REXLOG_INFO("[test] {}: finished", c.nombre);
  }
  if (ok) {
    dkCmdBufDestroy(cmd);
    disp.DestruirBloque(comandos);
    disp.DestruirBloque(subida);
    disp.DestruirBloque(imagenes);
  }
  return ok;
}

}  // namespace fh1::replay
