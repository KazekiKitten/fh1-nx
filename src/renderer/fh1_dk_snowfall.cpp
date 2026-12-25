// FH1-nx: weather (fh1_weather): the snowflakes in the air.
#include "fh1_dk_weather.h"

namespace {
using fh1::nativo::clima::kCommon;

}  // namespace

namespace fh1::nativo {

bool RenderDk::CrearShadersCopos() {
  LluviaDk& l = lluvia_;
  (void)l;
  (void)kCommon;
  return false;
}

void RenderDk::PintarCopos(const PaseClima& pase) {
  (void)pase;
}

}  // namespace fh1::nativo
