// FH1-nx replay NRO: texture uploads alone, before the frame (fh1_replay_prueba_cubos). The second console run hung
// the GPU on the frame's only cubemap upload (a 256x256 BC1 cube, one copy of 6 layers, the first command of its
// work); this uploads synthetic textures one at a time, each in its own submission with a 2 s fence wait, and logs
// each before and after: the first one that does not finish is the one that hangs.

#pragma once

namespace nfsmw::deko {
class Dispositivo;
}

namespace fh1::replay {

// false if one did not finish (the GPU is then stuck: the caller stops).
bool ProbarSubidas(nfsmw::deko::Dispositivo& disp);

}  // namespace fh1::replay
