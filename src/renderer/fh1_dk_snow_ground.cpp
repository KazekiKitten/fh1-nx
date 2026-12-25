// FH1-nx: weather (fh1_weather): snow on the ground, the road and whatever faces up, drawn over the finished scene.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersSuelo() {
  LluviaDk& l = lluvia_;
  (void)l;
  (void)kCommon;
  return false;
}

void RenderDk::PintarSuelo(const PaseClima& pase) {
  (void)pase;
}

}  // namespace fh1::nativo
