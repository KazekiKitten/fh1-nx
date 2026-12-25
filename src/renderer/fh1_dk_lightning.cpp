// FH1-nx: weather (fh1_weather): a lightning bolt and the light it throws into the clouds.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersRayo() {
  LluviaDk& l = lluvia_;
  (void)l;
  (void)kCommon;
  return false;
}

void RenderDk::PintarRayo(const PaseClima& pase) {
  (void)pase;
}

}  // namespace fh1::nativo
