// FH1-nx replay NRO: an FH1 frame dump. See volcado.h.

#include "volcado.h"

#include <cstdio>
#include <cstring>

namespace fh1::replay {

namespace {

struct Lector {
  const std::vector<uint8_t>& d;
  size_t p = 0;
  bool ok = true;
  bool Hay(size_t n) {
    ok = ok && n <= d.size() - p;
    return ok;
  }
  uint32_t U32() {
    uint32_t v = 0;
    if (Hay(4)) {
      std::memcpy(&v, d.data() + p, 4);
      p += 4;
    }
    return v;
  }
  uint64_t U64() {
    const uint64_t bajo = U32();
    return bajo | (uint64_t(U32()) << 32);
  }
};

}  // namespace

bool Volcado::Cargar(const std::string& ruta, std::string& motivo) {
  std::vector<uint8_t> archivo;
  if (FILE* f = std::fopen(ruta.c_str(), "rb")) {
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n > 0) {
      archivo.resize(size_t(n));
      if (std::fread(archivo.data(), 1, archivo.size(), f) != archivo.size()) {
        archivo.clear();
      }
    }
    std::fclose(f);
  }
  if (archivo.size() < 16 || std::memcmp(archivo.data(), "FH1FRM01", 8) != 0) {
    motivo = archivo.empty() ? "cannot read " + ruta : ruta + " is not an FH1FRM01 dump";
    return false;
  }
  Lector l{archivo, 8};
  fotograma = l.U64();
  registros.resize(l.U32());
  if (l.Hay(registros.size() * 4)) {
    std::memcpy(registros.data(), archivo.data() + l.p, registros.size() * 4);
    l.p += registros.size() * 4;
  }
  shaders.resize(l.U32());
  for (Shader& s : shaders) {
    s.tipo = l.U32();
    s.microcodigo.resize(l.U32());
    if (l.Hay(s.microcodigo.size() * 4)) {
      std::memcpy(s.microcodigo.data(), archivo.data() + l.p, s.microcodigo.size() * 4);
      l.p += s.microcodigo.size() * 4;
    }
  }
  paquetes.resize(l.U32());
  if (l.Hay(paquetes.size() * 4)) {
    for (size_t i = 0; i < paquetes.size(); ++i) {
      uint32_t v;
      std::memcpy(&v, archivo.data() + l.p + i * 4, 4);
      paquetes[i] = __builtin_bswap32(v);
    }
    l.p += paquetes.size() * 4;
  }
  bloques.resize(l.U32());
  size_t total = 0;
  const size_t inicio_bloques = l.p;
  for (Bloque& b : bloques) {
    b.direccion = l.U32();
    b.bytes = l.U32();
    if (!l.Hay(b.bytes)) {
      break;
    }
    l.p += b.bytes;
    total += b.bytes;
  }
  // The blocks' bytes in one buffer (the dump's own buffer is let go).
  if (l.ok) {
    datos.resize(total);
    size_t p = inicio_bloques, q = 0;
    for (Bloque& b : bloques) {
      p += 8;
      std::memcpy(datos.data() + q, archivo.data() + p, b.bytes);
      b.desplazamiento = q;
      p += b.bytes;
      q += b.bytes;
    }
  }
  frontal_direccion = l.U32();
  const uint32_t bytes_frontal = l.U32();
  frontal_ancho = l.U32();
  frontal_alto = l.U32();
  frontal_formato = l.U32();
  frontal_mosaico = l.U32();
  if (bytes_frontal && l.Hay(bytes_frontal)) {
    frontal.assign(archivo.begin() + l.p, archivo.begin() + l.p + bytes_frontal);
    l.p += bytes_frontal;
  }
  if (!l.ok) {
    motivo = ruta + ": volcado cortado";
    return false;
  }
  return true;
}

}  // namespace fh1::replay
