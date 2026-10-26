// FH1-nx replay NRO: the deko3d core alone, before the frame (fh1_replay_prueba_nucleo). Every console run hangs the
// GPU in the frame's first work with draws, at the first full barrier after them, whatever renderer feature is off;
// this climbs a ladder of minimal works with no FH1 data (a barrier, a clear, a triangle, quads, a vertex shader that
// reads a storage buffer, a depth-only pass, many varyings, the renderer's work start), each submitted alone with a
// full barrier and a 2 s fence wait, and logs each before and after: the first rung that does not finish is the
// broken piece of the core. All of them finishing puts the cause in what FH1's draws bring.

#pragma once

namespace nfsmw::deko {
class Compilador;
class Dispositivo;
}

namespace fh1::deko {
class PaqueteGlsl;
}

namespace fh1::replay {

// false if a rung did not finish (the GPU is then stuck: the caller stops).
// `paquete`: FH1's shaders, for the last rungs (the frame's first hung draw's shaders on synthetic data).
bool ProbarNucleo(nfsmw::deko::Dispositivo& disp, nfsmw::deko::Compilador& compilador,
                  const fh1::deko::PaqueteGlsl& paquete);

}  // namespace fh1::replay
