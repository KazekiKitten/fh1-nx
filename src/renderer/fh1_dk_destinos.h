// FH1-nx - deko3d renderer: the renderer backend of the graphics system (DestinosNativos) on deko3d. Switch only.
//
// fh1_nativo_sistema.cpp reads the game's command ring and hands every draw, copy (resolve and clear) and Swap to
// a DestinosNativos (fh1_nativo_destinos.h); the Vulkan one is fh1_nativo_destinos.cpp. This is the deko3d
// one, on the ring thread with its own Nucleo.
//
// The implementation is RenderDk (fh1_dk_render.h): render targets, copies and the output pass in
// fh1_dk_destinos.cpp, draws in fh1_dk_dibujos.cpp, textures in fh1_dk_texturas.cpp.

#pragma once

#include <memory>

#include "fh1_nativo_destinos.h"

namespace fh1::deko {
class ProveedorDeko3d;
}

namespace fh1::nativo {

std::unique_ptr<DestinosNativos> CrearDestinosDeko3d(fh1::deko::ProveedorDeko3d* proveedor,
                                                     rex::memory::Memory* memoria);

}  // namespace fh1::nativo
