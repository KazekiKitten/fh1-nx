// FH1-nx: what the deko3d renderer (src/renderer) takes from nfsmw-nx's runtime, which the app does not have (the
// replay NRO's tools/switch/replay/source/apoyo.cpp, for the game).

#include <string>

#include <rex/logging.h>

#include "nfsmw_informe_diferido.h"

namespace nfsmw::nativo {

// nfsmw-nx wrote its periodic report lines from a thread of its own; the merged SDK's file log already has a writer
// thread (sa2-nx's log_file_writer), so they go to the log directly.
void InformeDiferido(std::string linea) {
  REXLOG_INFO("{}", linea);
}

}  // namespace nfsmw::nativo

// nfsmw-nx's 30 fps guard (it lowered the frame limit when the game could not hold 60): FH1 runs at 30 already.
namespace nfsmw::guardia30 {
void Latir(double) {}
}  // namespace nfsmw::guardia30
