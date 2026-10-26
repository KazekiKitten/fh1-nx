// FH1-nx: what the deko3d renderer needs from its owner, without ReXGlue's UI: the device and its queue
// (Dispositivo) and the shader compile worker (Compilador).
//
// nfsmw-nx's RenderDk took the whole ProveedorDeko3d (a rex::ui::GraphicsProvider), of which it only used these two.
// With them here, the replay NRO (tools/switch/replay) runs the renderer without the SDK's presenter, and the game
// build's ProveedorDeko3d (nfsmw_dk_presentador.h) is one of these plus the presenter and the UI drawer.

#pragma once

#include <memory>

#include "nfsmw_dk_compilador.h"
#include "nfsmw_dk_nucleo.h"

namespace nfsmw::deko {

class BaseDeko3d {
 public:
  BaseDeko3d() = default;
  BaseDeko3d(const BaseDeko3d&) = delete;
  BaseDeko3d& operator=(const BaseDeko3d&) = delete;
  virtual ~BaseDeko3d() {
    compilador_.reset();
    dispositivo_.Destruir();
  }

  Dispositivo& dispositivo() { return dispositivo_; }
  Compilador& compilador() { return *compilador_; }

 protected:
  // The device (with ZCULL unless told otherwise) and the worker. A deko3d failure ends the process
  // (nfsmw_dk_nucleo.h).
  void CrearBase(bool zcull = true) {
    dispositivo_.Crear(zcull);
    compilador_ = std::make_unique<Compilador>();
  }

  Dispositivo dispositivo_;
  std::unique_ptr<Compilador> compilador_;
};

}  // namespace nfsmw::deko
