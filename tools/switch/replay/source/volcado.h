// FH1-nx replay NRO: an FH1 frame dump (Pinyon Shift's FH1FRM01, sdk-pinyon src/graphics/fh1_frame_dump.cpp; read
// in Python by tools/fh1_frame_stats.py).
//
// From the swap before the dumped frame to its own swap: the register file and the active shaders at the start, every
// packet executed (indirect buffers flattened), the guest ranges the frame reads, and the front buffer the PC build
// had after the swap.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace fh1::replay {

struct Volcado {
  uint64_t fotograma = 0;
  std::vector<uint32_t> registros;  // host values, by register index
  struct Shader {
    uint32_t tipo = 0;  // xenia's ShaderType: 0 vertex, 1 pixel
    std::vector<uint32_t> microcodigo;  // host order
  };
  std::vector<Shader> shaders;
  std::vector<uint32_t> paquetes;  // host values (the file has them as the guest held them, big-endian)
  struct Bloque {
    uint32_t direccion = 0;
    uint32_t bytes = 0;
    size_t desplazamiento = 0;  // in `datos`
  };
  std::vector<Bloque> bloques;
  std::vector<uint8_t> datos;  // the blocks' bytes, as in guest memory
  // The front buffer after the swap: its guest address, and the texture fetch 0 the swap set (width, height,
  // format, tiled); its bytes, as the PC build's mirror held them.
  uint32_t frontal_direccion = 0;
  uint32_t frontal_ancho = 0, frontal_alto = 0, frontal_formato = 0, frontal_mosaico = 0;
  std::vector<uint8_t> frontal;

  // false with `motivo` if the file is not an FH1FRM01 dump or is cut short.
  bool Cargar(const std::string& ruta, std::string& motivo);
};

}  // namespace fh1::replay
