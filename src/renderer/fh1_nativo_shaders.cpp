// FH1-nx - native renderer, part C5a (see fh1_nativo_shaders.h).
//
// 2005 container format: see Leer(). All fields are big-endian.

#include "fh1_nativo_shaders.h"

#include "fh1_shader_library.h"

#include <rex/logging.h>

#include <algorithm>
#include <exception>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>

/*
 * xxHash reads with memcpy (XXH_FORCE_MEMORY_ACCESS 0). With the method it picks for GCC (1) it reads through
 * 64- and 32-bit pointers without may_alias, and GCC may move that read ahead of the store of the data being
 * hashed (strict aliasing). With that, the texture key read claves[4] before writing it and the same texture was
 * created several times (see docs/toolchain.md). Same fingerprint values; on AArch64, the same LDR.
 */
#if defined(XXH_IMPLEM_13a8737387)
#error "xxhash.h was already included with its implementation before this point: XXH_FORCE_MEMORY_ACCESS 0 would come too late"
#endif
#undef XXH_FORCE_MEMORY_ACCESS
#define XXH_FORCE_MEMORY_ACCESS 0
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace fh1::nativo {
namespace {

// Bits of a vertex fetch instruction that D3D does not touch
// (VertexFetchInstruction in XenosRecomp shader_code.h): opcode, source and
// destination registers, destination swizzle and predicate. The rest (fetch
// constant, format, stride, offset and numeric modes) comes from the declaration.
constexpr uint32_t kFetchConserva[3] = {0x0007FFFF, 0x80000FFF, 0x80000000};
// FH1-nx: FH1's Direct3D also rewrites the destination swizzle (97 of the opening frame's 123 vertex programs found
// with it cleared, 22 with it kept).
constexpr uint32_t kFetchConservaFh1[3] = {0x0007FFFF, 0x80000000, 0x80000000};

const uint32_t* Conserva(const EntradaShader& e) { return e.contenedor_fh1 ? kFetchConservaFh1 : kFetchConserva; }

// FH1-nx: the game prunes the interpolator exports its pixel shader does not read, turning their ALU instructions
// into the Xenos ALU no-op (Pinyon Shift found it for car selection; tools/fh1_frame_stats.py, matches_pruned). Such a
// load is the library program with no-ops where it differs, and the library program draws the same picture.
constexpr uint32_t kAluNop[3] = {0xC8000000, 0x00000000, 0x02000000};

// FH1-nx: Direct3D also renumbers a vertex shader's interpolator exports to the bound pixel shader's order (opening
// frame: 12 of its vertex programs). The translated shaders link the stages by semantic location, not by export
// register, so the library program draws the same picture. Such an instruction is the library's with only the export
// register changed: an ALU export (dword 0 bit 15) to an interpolator (below 16, not position 62 or point size 63)
// in the vector (bits 0-5) or scalar (8-13) destination.
bool ExportacionRenumerada(const uint32_t* a, const uint32_t* b) {
  constexpr uint32_t kDestinos = 0x3F3F;
  if (a[1] != b[1] || a[2] != b[2] || ((a[0] ^ b[0]) & ~kDestinos) || !((a[0] >> 15) & 0x1)) {
    return false;
  }
  return (a[0] & 0x30) == 0 && (b[0] & 0x30) == 0 && ((a[0] >> 8) & 0x30) == 0 && ((b[0] >> 8) & 0x30) == 0;
}

bool IgualSalvoNops(std::span<const uint32_t> cargado, std::span<const uint32_t> biblioteca) {
  if (cargado.size() != biblioteca.size()) {
    return false;
  }
  const size_t completas = cargado.size() / 3 * 3;
  for (size_t i = 0; i < completas; i += 3) {
    if (!std::equal(cargado.begin() + i, cargado.begin() + i + 3, biblioteca.begin() + i) &&
        !std::equal(cargado.begin() + i, cargado.begin() + i + 3, kAluNop) &&
        !ExportacionRenumerada(cargado.data() + i, biblioteca.data() + i)) {
      return false;
    }
  }
  return std::equal(cargado.begin() + completas, cargado.end(), biblioteca.begin() + completas);
}

// FH1-nx: most of FH1's microcodes end in 4E4Axxxx (the shader's number in its .fxobj) and 8 bytes naming the file's
// debug information (UPDBs/<id>.updb). Title Update 4 ships the car shader files again: 2,499 of its 2,530 shaders are
// the library's with other ids there, so a program that is not found is compared again without them.
bool TieneArchivo(std::span<const uint32_t> microcodigo) {
  return microcodigo.size() >= 3 && microcodigo.size() % 3 == 0 &&
         (microcodigo[microcodigo.size() - 3] >> 16) == 0x4E4A;
}

// Puts the library shader's file id into the loaded microcode; false if it has none.
bool CambiarArchivo(std::vector<uint32_t>& cargado, std::span<const uint32_t> biblioteca) {
  if (cargado.size() != biblioteca.size() || !TieneArchivo(biblioteca)) {
    return false;
  }
  std::copy(biblioteca.end() - 2, biblioteca.end(), cargado.end() - 2);
  return true;
}

// FH1-nx: the loaded microcode with its fetches put back in the container's order: at each element's position, the
// loaded fetch (among the elements' positions) whose kept dword 0 (opcode, source and destination registers) is the
// container's there. false if one has none; salida is only written when every element has its fetch.
bool EnOrdenDelContenedor(const EntradaShader& e, std::span<const uint32_t> cargado, std::vector<uint32_t>& salida) {
  std::vector<uint32_t> ordenado(cargado.begin(), cargado.end());
  uint64_t usadas = 0;
  for (const ElementoVertice& elemento : e.elementos) {
    const size_t p = size_t(elemento.instruccion) * 3;
    const uint32_t buscado = e.microcodigo[p] & Conserva(e)[0];
    bool hallada = false;
    for (size_t k = 0; k < e.elementos.size() && k < 64 && !hallada; ++k) {
      const size_t q = size_t(e.elementos[k].instruccion) * 3;
      if (((usadas >> k) & 0x1) || q + 2 >= cargado.size() || (cargado[q] & Conserva(e)[0]) != buscado) {
        continue;
      }
      std::copy(cargado.begin() + q, cargado.begin() + q + 3, ordenado.begin() + p);
      usadas |= uint64_t(1) << k;
      hallada = true;
    }
    if (!hallada) {
      return false;
    }
  }
  salida = std::move(ordenado);
  return true;
}

constexpr uint32_t kMaxAvisos = 48;

constexpr const char* kUsos[] = {"posicion", "peso",     "indices",    "normal",
                                 "tam_punto", "texcoord", "tangente",   "binormal",
                                 "teselado",  "posicion_t", "color",    "niebla",
                                 "profundidad", "muestra", "uso14",     "uso15"};

struct Contenedor {
  const std::vector<uint8_t>& o;

  bool Hay(size_t posicion, size_t bytes) const {
    return posicion <= o.size() && bytes <= o.size() - posicion;
  }
  uint32_t U32(size_t p) const {
    return uint32_t(o[p]) << 24 | uint32_t(o[p + 1]) << 16 | uint32_t(o[p + 2]) << 8 | o[p + 3];
  }
  uint16_t U16(size_t p) const { return uint16_t(uint32_t(o[p]) << 8 | o[p + 1]); }
};

// fh1_nativo_sombra_minimo. The zero-terminated string starting at `posicion` is `nombre`.
bool NombreEs(const Contenedor& c, size_t posicion, const char* nombre) {
  const size_t n = std::strlen(nombre);
  return c.Hay(posicion, n + 1) && std::memcmp(c.o.data() + posicion, nombre, n) == 0 && c.o[posicion + n] == 0;
}

// Reads what is needed from the 2005 container, which is not the one in XenosRecomp
// shader.h (that is the 2008 one): 24-byte header with signature, virtual part,
// physical part, definitions (+12), CTAB (+16) and shader header (+20). The
// microcode is the whole physical part. Reference: docs/shaders.md and
// shaders/fh1_contenedor.h (Convertir2005). Returns the reason if it cannot be
// read.
//
// FH1-nx: FH1's containers (flags 0x102A11xx) are the 2008 layout of XenosRecomp shader.h: definitions (+20) and
// shader header (+24), whose first two words place the microcode in the physical part (after the definitions'
// literals), and a vertex shader's elements after field18 words from +36. The CTAB is at +16 in both.
const char* Leer(const fh1::native::Shader& shader, EntradaShader& e) {
  const Contenedor c{shader.original};
  if (!c.Hay(0, 28)) return "contenedor demasiado corto";
  const bool fh1 = (c.U32(0) & 0xFFFFFF00) == 0x102A1100;
  const uint32_t virtuales = c.U32(4);
  const uint32_t fisicos = c.U32(8);
  const uint32_t tabla = c.U32(16);
  const uint32_t cabecera = c.U32(fh1 ? 24 : 20);
  if (cabecera >= virtuales || size_t(cabecera) + (shader.vertices ? 40 : 32) > virtuales) {
    return "shader header outside the virtual part";
  }
  const uint32_t desplazamiento = fh1 ? c.U32(cabecera) : 0;
  const uint32_t bytes = fh1 ? c.U32(cabecera + 4) : fisicos;
  if (!bytes || (bytes % 4) || desplazamiento > fisicos || bytes > fisicos - desplazamiento ||
      !c.Hay(size_t(virtuales) + desplazamiento, bytes)) {
    return "microcode outside the container";
  }

  e.vertices = shader.vertices;
  e.contenedor_fh1 = fh1;
  e.microcodigo.resize(bytes / 4);
  for (size_t i = 0; i < e.microcodigo.size(); ++i) {
    e.microcodigo[i] = c.U32(size_t(virtuales) + desplazamiento + i * 4);
  }

  if (e.vertices) {
    // List at +0x28 (FH1: +0x24), after skipping the words at +0x18; +0x1C = element count.
    const uint32_t previos = c.U32(cabecera + 24);
    const uint32_t cantidad = c.U32(cabecera + 28);
    const size_t comienzo = size_t(cabecera) + (fh1 ? 36 : 40) + size_t(previos) * 4;
    if (cantidad > 64 || previos > 1024 || comienzo + size_t(cantidad) * 4 > virtuales) {
      return "vertex elements outside the virtual part";
    }
    for (uint32_t i = 0; i < cantidad; ++i) {
      const uint32_t valor = c.U32(comienzo + size_t(i) * 4);
      ElementoVertice elemento;
      elemento.instruccion = uint16_t(valor & 0xFFF);
      elemento.uso = uint8_t((valor >> 12) & 0xF);
      elemento.indice_uso = uint8_t((valor >> 16) & 0xF);
      if ((size_t(elemento.instruccion) + 1) * 3 > e.microcodigo.size()) {
        return "a vertex element points outside the microcode";
      }
      elemento.swizzle = uint16_t(e.microcodigo[size_t(elemento.instruccion) * 3 + 1] & 0xFFF);
      e.elementos.push_back(elemento);
      for (size_t j = 0; j < 3; ++j) {
        e.microcodigo[size_t(elemento.instruccion) * 3 + j] &= Conserva(e)[j];
      }
    }
  } else {
    if (!c.Hay(cabecera + 24, 8)) return "short pixel shader header";
    e.salidas = c.U32(cabecera + 28);
  }

  // FH1-nx: the literals XenosRecomp reads from the constant registers (EntradaShader::literales). The definition
  // table (+20): five header words, then float4 definitions of two words each (register << 16 | components, offset of
  // the values in the physical part) up to a zero word.
  if (fh1) {
    const uint32_t definiciones = c.U32(20);
    if (definiciones && c.Hay(definiciones, 20)) {
      for (size_t p = size_t(definiciones) + 20; c.Hay(p, 8) && c.U32(p) != 0; p += 8) {
        const uint32_t registro = c.U32(p) >> 16;
        const uint32_t componentes = c.U32(p) & 0xFFFF;
        const uint32_t valores = c.U32(p + 4);
        for (uint32_t i = 0; i < (componentes + 3) / 4; ++i) {
          const size_t donde = size_t(virtuales) + valores + size_t(i) * 16;
          const uint32_t local = registro + i - (e.vertices ? 0 : 256);
          if (!c.Hay(donde, 16) || local >= 256) {
            break;
          }
          EntradaShader::Literal l;
          l.registro = 0x4000 + (registro + i) * 4;
          bool en_registro = false;
          for (uint32_t k = 0; k < 4; ++k) {
            l.valores[k] = c.U32(donde + k * 4);
            en_registro |= (l.valores[k] & 0xFFF) != 0;
          }
          if (en_registro) {
            e.literales.push_back(l);
          }
        }
      }
    }
  }

  // Constant table: only the samplers (register and type).
  // FH1-nx: Direct3D's own shaders, wrapped without one (tools/fh1_wrap_d3d_shaders.py), read the constant registers
  // directly: all of them may be read, and no sampler is declared.
  if (!tabla && fh1) {
    e.constantes_bytes = 256 * 16;
    e.huella = XXH3_64bits(e.microcodigo.data(), e.microcodigo.size() * sizeof(uint32_t));
    return nullptr;
  }
  if (!tabla || !c.Hay(tabla + 4, 28)) return "no constant table";
  const size_t base = size_t(tabla) + 4;
  const uint32_t constantes = c.U32(base + 12);
  const uint32_t info = c.U32(base + 16);
  if (constantes > 1024 || !c.Hay(base + info, size_t(constantes) * 20)) {
    return "constant table outside the container";
  }
  // Float registers the SPIR-V reads: the highest in the table, or up to the end of the
  // buffer if there is an array with relative indexing (XenosRecomp shader_recompiler.cpp:
  // 1172-1183: tailCount = 256 in VS and 224 in PS).
  uint32_t registros_float = 0;
  for (uint32_t i = 0; i < constantes; ++i) {
    const size_t p = base + info + size_t(i) * 20;
    if (c.U16(p + 4) == 2) {  // RegisterSet::Float4
      const uint32_t indice = c.U16(p + 6);
      const uint32_t cuantos = c.U16(p + 8);
      registros_float = std::max(registros_float, cuantos > 1 ? (e.vertices ? 256u : 224u)
                                                              : indice + 1);
    }
  }
  e.constantes_bytes = std::min<uint32_t>(std::max<uint32_t>(registros_float, 1), 256) * 16;
  // FH1-nx: the literals XenosRecomp reads from their registers (EntradaShader::literales) are read too, past the
  // constant table's registers (the video conversion's c253-c255 after its c0-c4): uploaded only up to c4, they were
  // whatever the buffer held, and the title screen's video came out white.
  for (const EntradaShader::Literal& l : e.literales) {
    const uint32_t local = (l.registro - 0x4000) / 4 - (e.vertices ? 0 : 256);
    e.constantes_bytes = std::max<uint32_t>(e.constantes_bytes, std::min<uint32_t>(local + 1, 256) * 16);
  }
  for (uint32_t i = 0; i < constantes; ++i) {
    const size_t p = base + info + size_t(i) * 20;
    if (c.U16(p + 4) != 3) continue;  // RegisterSet::Sampler
    SamplerShader sampler;
    sampler.registro = c.U16(p + 6);
    const uint32_t tipo = c.U32(p + 12);
    sampler.tipo = c.Hay(base + tipo, 4) ? c.U16(base + tipo + 2) : 0;
    // fh1_nativo_sombra_minimo. The name is at that distance from the start of the table, like the type
    // (XenosRecomp shader_recompiler.cpp: constantTableData + constantInfo->name).
    sampler.mapa_sombras = NombreEs(c, base + size_t(c.U32(p)), "SHADOWMAP_SAMPLER");
    e.samplers.push_back(sampler);
  }

  e.huella = XXH3_64bits(e.microcodigo.data(), e.microcodigo.size() * sizeof(uint32_t));
  return nullptr;
}

struct ClaveCruda {
  uint64_t huella;
  uint32_t palabras;
  bool vertices;
  bool operator==(const ClaveCruda&) const = default;
};

struct HashClaveCruda {
  size_t operator()(const ClaveCruda& c) const {
    return size_t(c.huella ^ (uint64_t(c.palabras) << 1) ^ uint64_t(c.vertices));
  }
};

}  // namespace

struct ShadersNativos::Datos {
  fh1::native::BibliotecaShaders biblioteca;
  std::vector<EntradaShader> entradas;
  std::unordered_map<const fh1::native::Shader*, uint32_t> por_shader;
  // (vertices, palabras) -> entradas candidatas.
  std::map<std::pair<bool, uint32_t>, std::vector<uint32_t>> candidatos;
  std::unordered_map<ClaveCruda, const EntradaShader*, HashClaveCruda> cache;
  std::vector<uint32_t> temporal;
  EstadisticasShaders estadisticas;
  uint32_t avisos = 0;
  bool cargada = false;
};

ShadersNativos::ShadersNativos() : datos_(std::make_unique<Datos>()) {}
ShadersNativos::~ShadersNativos() = default;

bool ShadersNativos::cargada() const {
  return datos_->cargada;
}

bool FetchCoherentes(const EntradaShader& vs, std::span<const uint32_t> parcheado) {
  if (!vs.vertices || parcheado.size() != vs.microcodigo.size()) {
    return false;
  }
  for (const ElementoVertice& elemento : vs.elementos) {
    const uint32_t registro = (vs.microcodigo[size_t(elemento.instruccion) * 3] >> 12) & 0x3F;
    bool encontrado = false;
    for (const ElementoVertice& otro : vs.elementos) {
      const uint32_t d0 = parcheado[size_t(otro.instruccion) * 3];
      if (((d0 >> 12) & 0x3F) == registro && (d0 & 0x1F) == 0) {
        encontrado = true;
        break;
      }
    }
    if (!encontrado) {
      return false;
    }
  }
  return true;
}

// fh1_nativo_sombra_minimo. The library has tfetch2DSombraMin if the pixel shader's SPIR-V contains the
// FH1_MARCA_SOMBRA_MINIMO constant from shader_common.h (a 32-bit OpConstant): nothing else uses it.
constexpr uint32_t kMarcaSombraMinimo = 0x5E3B1A84u;
static bool TieneMarcaSombraMinimo(const std::vector<uint32_t>& spirv) {
  if (spirv.size() < 5 || spirv[0] != 0x07230203u) {
    return false;
  }
  for (size_t i = 5; i < spirv.size();) {
    const uint32_t palabras = spirv[i] >> 16;
    if (palabras == 0 || i + palabras > spirv.size()) {
      return false;
    }
    if ((spirv[i] & 0xFFFF) == 43 && palabras == 4 && spirv[i + 3] == kMarcaSombraMinimo) {
      return true;
    }
    i += palabras;
  }
  return false;
}

// OpKill, OpTerminateInvocation and OpDemoteToHelperInvocation in the module. If the SPIR-V cannot be walked
// it returns 2, the conservative answer (the fragment stage is kept).
static uint32_t ContarKills(const std::vector<uint32_t>& spirv) {
  if (spirv.size() < 5 || spirv[0] != 0x07230203u) {
    return 2;
  }
  uint32_t kills = 0;
  for (size_t i = 5; i < spirv.size();) {
    const uint32_t palabras = spirv[i] >> 16;
    const uint32_t codigo = spirv[i] & 0xFFFF;
    if (palabras == 0 || i + palabras > spirv.size()) {
      return 2;
    }
    if (codigo == 252 || codigo == 4416 || codigo == 5380) {
      ++kills;
    }
    i += palabras;
  }
  return kills;
}

bool ShadersNativos::Cargar(const std::filesystem::path& archivo) {
  Datos& d = *datos_;
  try {
    d.biblioteca.Cargar(archivo);
  } catch (const std::exception& e) {
    REXLOG_WARN("[nativo] C5a: shader library not available ({}): {}", archivo.string(),
                e.what());
    return false;
  }
  const auto& shaders = d.biblioteca.shaders();
  uint32_t con_kill = 0, sin_kill = 0;
  uint32_t con_mapa_sombras = 0, con_minimo = 0;  // fh1_nativo_sombra_minimo
  d.entradas.clear();
  d.entradas.reserve(shaders.size());
  uint32_t vertex = 0, pixel = 0;
  for (uint32_t i = 0; i < shaders.size(); ++i) {
    EntradaShader e;
    e.shader = &shaders[i];
    e.numero = i;
    if (const char* motivo = Leer(shaders[i], e)) {
      REXLOG_WARN("[nativo] C5a: library container {} ignored: {}", i, motivo);
      continue;
    }
    if (!e.vertices) {
      e.kills = ContarKills(shaders[i].spirv);
      e.descarta = e.kills != 1;                // 1 = only the alpha test one
      (e.descarta ? con_kill : sin_kill) += 1;
      // fh1_nativo_sombra_minimo. Whether its SPIR-V can take the shadow map minimum.
      e.sombra_minimo = TieneMarcaSombraMinimo(shaders[i].spirv);
      for (const SamplerShader& s : e.samplers) {
        if (s.mapa_sombras) {
          ++con_mapa_sombras;
          con_minimo += e.sombra_minimo ? 1 : 0;
          break;
        }
      }
    }
    (e.vertices ? vertex : pixel) += 1;
    d.entradas.push_back(std::move(e));
  }
  d.candidatos.clear();
  d.por_shader.clear();
  std::map<std::tuple<bool, uint32_t, uint64_t>, std::vector<uint32_t>> grupos;
  for (uint32_t i = 0; i < d.entradas.size(); ++i) {
    const EntradaShader& e = d.entradas[i];
    const uint32_t palabras = uint32_t(e.microcodigo.size());
    d.candidatos[{e.vertices, palabras}].push_back(i);
    d.por_shader[e.shader] = i;
    grupos[{e.vertices, palabras, e.huella}].push_back(i);
  }
  uint32_t repetidos = 0, repetidos_distintos = 0;
  for (const auto& [clave, miembros] : grupos) {
    if (miembros.size() < 2) continue;
    ++repetidos;
    const auto& spirv = d.entradas[miembros[0]].shader->spirv;
    for (uint32_t m : miembros) {
      if (d.entradas[m].shader->spirv != spirv) {
        ++repetidos_distintos;
        break;
      }
    }
  }
  d.cache.clear();
  d.cargada = !d.entradas.empty();
  REXLOG_INFO("[nativo] C5a: library with {} shaders ({} vertex, {} pixel); {} groups with the "
              "same microcode, {} of them with different SPIR-V",
              d.entradas.size(), vertex, pixel, repetidos, repetidos_distintos);
  REXLOG_INFO("[nativo] C5a: pixel shaders that can discard pixels: {} of {} (the rest only have the "
              "alpha test's kill: with no color to write, their stage can be removed)",
              con_kill, con_kill + sin_kill);
  REXLOG_INFO("[nativo] C5a: shadow minimum (build 184): {} pixel shaders sample the shadow map "
              "(SHADOWMAP_SAMPLER) and {} have tfetch2DSombraMin{}",
              con_mapa_sombras, con_minimo,
              con_minimo && con_minimo == con_mapa_sombras
                  ? " (library with the minimum)"
                  : " (without the minimum: the shadow map is still copied as before)");
  return d.cargada;
}

const EntradaShader* ShadersNativos::Identificar(bool vertices,
                                                 std::span<const uint32_t> microcodigo) {
  Datos& d = *datos_;
  ++d.estadisticas.cargas;
  const ClaveCruda clave{XXH3_64bits(microcodigo.data(), microcodigo.size_bytes()),
                         uint32_t(microcodigo.size()), vertices};
  if (auto it = d.cache.find(clave); it != d.cache.end()) {
    return it->second;
  }
  ++d.estadisticas.distintos;

  const EntradaShader* elegido = nullptr;
  uint32_t coincidencias = 0;
  std::vector<uint32_t> propio;  // the loaded microcode with a candidate's file id
  auto buscar = [&](bool sin_archivo) {
    const auto c = d.candidatos.find({vertices, uint32_t(microcodigo.size())});
    if (c == d.candidatos.end()) {
      return;
    }
    for (uint32_t indice : c->second) {
      const EntradaShader& e = d.entradas[indice];
      if (sin_archivo && !CambiarArchivo(propio, e.microcodigo)) {
        continue;
      }
      const std::span<const uint32_t> cargado = sin_archivo ? std::span<const uint32_t>(propio) : microcodigo;
      d.temporal.assign(cargado.begin(), cargado.end());
      for (const ElementoVertice& elemento : e.elementos) {
        for (size_t j = 0; j < 3; ++j) {
          d.temporal[size_t(elemento.instruccion) * 3 + j] &= Conserva(e)[j];
        }
      }
      if (XXH3_64bits(d.temporal.data(), d.temporal.size() * sizeof(uint32_t)) != e.huella ||
          d.temporal != e.microcodigo) {
        // FH1-nx: Direct3D also reorders a declaration's fetches (by stream offset: FH1's driver hands, B1818FA8...,
        // whose six fetches came in another order than the container's); each keeps its destination register. The
        // fetches are put back where the container has the one writing the same register and compared again.
        // fh1_dk_entrada.cpp's Describir already finds each element's patched fetch by its register.
        bool reordenado = false;
        if (vertices && e.elementos.size() > 1 && EnOrdenDelContenedor(e, cargado, d.temporal)) {
          for (const ElementoVertice& elemento : e.elementos) {
            for (size_t j = 0; j < 3; ++j) {
              d.temporal[size_t(elemento.instruccion) * 3 + j] &= Conserva(e)[j];
            }
          }
          reordenado = d.temporal == e.microcodigo;
        }
        if (reordenado) {
          ++d.estadisticas.reordenados;
        } else if (!vertices || !e.contenedor_fh1 || !IgualSalvoNops(d.temporal, e.microcodigo)) {
          continue;
        } else {
          ++d.estadisticas.podados;
        }
      }
      if (!elegido) {
        elegido = &e;
      }
      ++coincidencias;
    }
  };
  buscar(false);
  if (!elegido && TieneArchivo(microcodigo)) {
    propio.assign(microcodigo.begin(), microcodigo.end());
    buscar(true);
  }

  // Vertex shaders arrive patched: a mismatch is normal.
  const bool avisar = d.avisos < kMaxAvisos && !vertices;
  if (elegido) {
    ++d.estadisticas.identificados;
    if (coincidencias > 1) {
      ++d.estadisticas.ambiguos;
    }
    if (avisar && vertices) {
      // What D3D has patched in each fetch: it becomes the vertex input.
      ++d.avisos;
      std::string detalle;
      for (const ElementoVertice& elemento : elegido->elementos) {
        const size_t p = size_t(elemento.instruccion) * 3;
        const uint32_t d0 = microcodigo[p], d1 = microcodigo[p + 1], d2 = microcodigo[p + 2];
        const uint32_t fetch = ((d0 >> 20) & 0x1F) * 3 + ((d0 >> 25) & 0x3);
        const int32_t offset = int32_t(d2 << 1) >> 9;
        detalle += fmt::format(" {}{}:f{}/fmt{}/z{}/o{}{}", kUsos[elemento.uso & 0xF],
                               elemento.indice_uso, fetch, (d1 >> 16) & 0x3F, d2 & 0xFF, offset,
                               ((d1 >> 30) & 0x1) ? "/mini" : "");
      }
      REXLOG_INFO("[nativo] C5a: VS n{} ({} words, {} matches):{}", elegido->numero,
                  microcodigo.size(), coincidencias, detalle);
    }
  } else {
    ++d.estadisticas.sin_identificar;
    if (avisar) {
      ++d.avisos;
      const auto c = d.candidatos.find({vertices, uint32_t(microcodigo.size())});
      REXLOG_WARN("[nativo] C5a: {} shader not identified: {} words, hash {:016X} "
                  "({} containers of that type and length)",
                  vertices ? "vertex" : "pixel", microcodigo.size(), clave.huella,
                  c != d.candidatos.end() ? c->second.size() : 0);
      // Diagnostics: which words change against the containers of the same
      // length (incoming / container original, without the mask).
      for (size_t k = 0; c != d.candidatos.end() && k < c->second.size() && k < 2; ++k) {
        const EntradaShader& e = d.entradas[c->second[k]];
        const auto& o = e.shader->original;
        const size_t virtuales = size_t(o[4]) << 24 | size_t(o[5]) << 16 | size_t(o[6]) << 8 | o[7];
        std::string diferencias;
        uint32_t cuantas = 0;
        for (size_t i = 0; i < microcodigo.size(); ++i) {
          uint32_t entrante = microcodigo[i];
          for (const ElementoVertice& elemento : e.elementos) {
            const size_t p = size_t(elemento.instruccion) * 3;
            if (i >= p && i < p + 3) {
              entrante &= Conserva(e)[i - p];
            }
          }
          if (entrante == e.microcodigo[i]) {
            continue;
          }
          if (++cuantas <= 24) {
            const size_t b = virtuales + i * 4;
            const uint32_t original = uint32_t(o[b]) << 24 | uint32_t(o[b + 1]) << 16 |
                                      uint32_t(o[b + 2]) << 8 | o[b + 3];
            diferencias += fmt::format(" {}:{:08X}/{:08X}", i, microcodigo[i], original);
          }
        }
        std::string fetch;
        for (const ElementoVertice& elemento : e.elementos) {
          fetch += fmt::format(" {}", elemento.instruccion);
        }
        REXLOG_WARN("[nativo] C5a:   against n{}: {} words differ; fetches at "
                    "instructions{}:{}",
                    e.numero, cuantas, fetch, diferencias);
      }
    }
  }
  d.cache.emplace(clave, elegido);
  return elegido;
}

const EntradaShader* ShadersNativos::IdentificarContenedor(
    std::span<const uint8_t> contenedor) const {
  const Datos& d = *datos_;
  if (!d.cargada) {
    return nullptr;
  }
  const fh1::native::Shader* shader = d.biblioteca.Buscar(contenedor);
  if (!shader) {
    return nullptr;
  }
  const auto it = d.por_shader.find(shader);
  return it != d.por_shader.end() ? &d.entradas[it->second] : nullptr;
}

// Entries are in library order (Cargar), with gaps where a container was skipped.
const EntradaShader* ShadersNativos::PorNumero(uint32_t numero) const {
  const Datos& d = *datos_;
  if (!d.cargada) {
    return nullptr;
  }
  const auto it = std::lower_bound(d.entradas.begin(), d.entradas.end(), numero,
                                   [](const EntradaShader& e, uint32_t n) { return e.numero < n; });
  return it != d.entradas.end() && it->numero == numero ? &*it : nullptr;
}

const char* NombreUso(uint8_t uso) {
  return kUsos[uso & 0xF];
}

EstadisticasShaders ShadersNativos::Estadisticas() const {
  return datos_->estadisticas;
}

}  // namespace fh1::nativo
