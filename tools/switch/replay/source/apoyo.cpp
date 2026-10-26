// FH1-nx replay NRO: what the renderer takes from nfsmw-nx's runtime and ReXGlue, without them: the log, the deferred
// reports, the executable's folder and the graphics settings (the game's defaults: no post-processing, no FXAA).

#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>

#include "nfsmw_ajustes_graficos.h"
#include "nfsmw_nativo_peticion.h"

namespace fh1::replay {

void LogLine(char level, const std::string& line) {
  static std::mutex mutex;
  static FILE* f = std::fopen("sdmc:/switch/fh1-nx/replay/log.txt", "w");
  std::lock_guard<std::mutex> lock(mutex);
  if (f) {
    std::fprintf(f, "%c %s\n", level, line.c_str());
    std::fflush(f);
  }
}

}  // namespace fh1::replay

namespace nfsmw::nativo {

void InformeDiferido(std::string linea) { fh1::replay::LogLine('I', linea); }

}  // namespace nfsmw::nativo

namespace rex::filesystem {

// Where the renderer keeps its DKSH cache (RutaCache) and looks for the PC tool's.
std::filesystem::path GetExecutableFolder() { return "sdmc:/switch/fh1-nx/replay"; }

}  // namespace rex::filesystem

namespace nfsmw::ajustes {

Posproceso LeerPosproceso() { return {}; }
uint64_t VersionPosproceso() { return 0; }
bool AntialiasingFxaa() { return false; }
int ResplandorCielo() { return 0; }
int TratamientoVisual() { return 0; }

}  // namespace nfsmw::ajustes

// The game build's profiler and 30 fps guard (nfsmw-nx's runtime): nothing to do in the replay.
extern "C" void RexSwitchPerfCount(unsigned) {}
namespace nfsmw::guardia30 {
void Latir(double) {}
}  // namespace nfsmw::guardia30
