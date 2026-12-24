// FH1-nx: the game shaders' GLSL package and their variants. See fh1_dk_shaders.h.

#include "fh1_dk_shaders.h"

#include <zstd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fh1::deko {

namespace {

#pragma pack(push, 1)
struct Cabecera {
  char magia[4];
  uint32_t version, cuenta, diccionario, tabla, datos, reservado[2];
};
#pragma pack(pop)
static_assert(sizeof(Cabecera) == 32, "tools/deko3d_shader_package.py's header");

constexpr char kDefine[] = "#define SPIRV_CROSS_CONSTANT_ID_";

}  // namespace

PaqueteGlsl::~PaqueteGlsl() { Vaciar(); }

void PaqueteGlsl::Vaciar() {
  ZSTD_freeDCtx(contexto_);
  ZSTD_freeDDict(diccionario_);
  contexto_ = nullptr;
  diccionario_ = nullptr;
  datos_ = nullptr;
  entradas_ = {};
  archivo_.clear();
}

bool PaqueteGlsl::Cargar(std::vector<uint8_t> archivo, std::string& motivo) {
  std::lock_guard<std::mutex> bloqueo(mutex_);
  Vaciar();
  if (archivo.size() < sizeof(Cabecera)) {
    motivo = "too short";
    return false;
  }
  Cabecera c;
  std::memcpy(&c, archivo.data(), sizeof(c));
  const uint64_t fin_tabla = uint64_t(c.tabla) + uint64_t(c.cuenta) * sizeof(Entrada);
  if (std::memcmp(c.magia, "BDKG", 4) != 0 || c.version != 1) {
    motivo = "not a BDKG version 1 GLSL package";
    return false;
  }
  if (sizeof(Cabecera) + uint64_t(c.diccionario) > archivo.size() || fin_tabla > archivo.size() ||
      c.datos > archivo.size() || c.tabla % alignof(Entrada) != 0) {
    motivo = "header out of bounds";
    return false;
  }
  const auto* entradas = reinterpret_cast<const Entrada*>(archivo.data() + c.tabla);
  for (uint32_t i = 0; i < c.cuenta; ++i) {
    if (uint64_t(c.datos) + entradas[i].desplazamiento + entradas[i].comprimido > archivo.size() ||
        (i && entradas[i - 1].hash >= entradas[i].hash)) {
      motivo = "entry " + std::to_string(i) + " out of bounds or out of order";
      return false;
    }
  }
  archivo_ = std::move(archivo);
  entradas_ = {reinterpret_cast<const Entrada*>(archivo_.data() + c.tabla), c.cuenta};
  datos_ = archivo_.data() + c.datos;
  diccionario_ = c.diccionario ? ZSTD_createDDict(archivo_.data() + sizeof(Cabecera), c.diccionario) : nullptr;
  contexto_ = ZSTD_createDCtx();
  if (!contexto_ || (c.diccionario && !diccionario_)) {
    Vaciar();
    motivo = "zstd could not create the context or the dictionary";
    return false;
  }
  return true;
}

bool PaqueteGlsl::Cargar(const std::filesystem::path& ruta, std::string& motivo) {
  FILE* f = std::fopen(ruta.string().c_str(), "rb");
  if (!f) {
    motivo = "cannot open " + ruta.string();
    return false;
  }
  std::vector<uint8_t> archivo;
  if (std::fseek(f, 0, SEEK_END) == 0) {
    const long n = std::ftell(f);
    if (n > 0 && std::fseek(f, 0, SEEK_SET) == 0) {
      archivo.resize(size_t(n));
      if (std::fread(archivo.data(), 1, archivo.size(), f) != archivo.size()) {
        archivo.clear();
      }
    }
  }
  std::fclose(f);
  if (archivo.empty()) {
    motivo = "cannot read " + ruta.string();
    return false;
  }
  return Cargar(std::move(archivo), motivo);
}

const PaqueteGlsl::Entrada* PaqueteGlsl::Buscar(uint64_t hash) const {
  const auto it = std::lower_bound(entradas_.begin(), entradas_.end(), hash,
                                   [](const Entrada& e, uint64_t h) { return e.hash < h; });
  return it != entradas_.end() && it->hash == hash ? &*it : nullptr;
}

std::string PaqueteGlsl::Glsl(const Entrada& e) const {
  std::string texto(e.bytes, '\0');
  std::lock_guard<std::mutex> bloqueo(mutex_);
  if (!contexto_) {
    return {};
  }
  const size_t n = diccionario_
                       ? ZSTD_decompress_usingDDict(contexto_, texto.data(), texto.size(), datos_ + e.desplazamiento,
                                                    e.comprimido, diccionario_)
                       : ZSTD_decompressDCtx(contexto_, texto.data(), texto.size(), datos_ + e.desplazamiento,
                                             e.comprimido);
  if (ZSTD_isError(n) || n != e.bytes) {
    return {};
  }
  if (e.vertices()) {
    CorregirVfetchMiniSobrescrito(texto);
  } else {
    CorregirIndiceCuboEnBucle(texto);
  }
  return texto;
}

bool CorregirIndiceCuboEnBucle(std::string& glsl) {
  constexpr std::string_view kInicio = "[2] = vec3[](";
  const size_t decl = glsl.find(kInicio);
  if (decl == std::string::npos || glsl.find("for (") == std::string::npos) {
    return false;
  }
  const size_t antes = glsl.find_last_of(' ', decl);
  if (antes == std::string::npos) {
    return false;
  }
  const std::string acceso = glsl.substr(antes + 1, decl - antes - 1) + "[";
  bool cambiado = false;
  for (size_t p = glsl.find(acceso, decl + kInicio.size()); p != std::string::npos; p = glsl.find(acceso, p)) {
    const size_t ini = p + acceso.size();
    const size_t fin = glsl.find(']', ini);
    if (fin == std::string::npos) {
      break;
    }
    const std::string indice = glsl.substr(ini, fin - ini);
    if (indice.find_first_not_of("0123456789u") == std::string::npos) {
      p = fin;  // a literal index is inside the array
      continue;
    }
    const std::string nuevo = "(" + indice + ") & 1u";
    glsl.replace(ini, indice.size(), nuevo);
    p = ini + nuevo.size();
    cambiado = true;
  }
  return cambiado;
}

bool CorregirVfetchMiniSobrescrito(std::string& glsl) {
  if (glsl.find("g_DkAddressWindow._m0[") == std::string::npos) {
    return false;
  }
  // Collect line spans [start, end) (excluding '\n').
  struct Linea {
    size_t ini;
    size_t fin;
  };
  std::vector<Linea> lineas;
  lineas.reserve(384);
  for (size_t p = 0; p < glsl.size();) {
    const size_t nl = glsl.find('\n', p);
    const size_t fin = nl == std::string::npos ? glsl.size() : nl;
    lineas.push_back({p, fin});
    if (nl == std::string::npos) break;
    p = nl + 1;
  }
  auto sv_linea = [&](size_t i) -> std::string_view {
    return std::string_view(glsl).substr(lineas[i].ini, lineas[i].fin - lineas[i].ini);
  };
  struct Reemplazo {
    size_t pos;
    size_t len;
    std::string nuevo;
  };
  std::vector<Reemplazo> reemplazos;
  std::string base_full;
  std::string idx_full;
  size_t linea_full = SIZE_MAX;
  constexpr std::string_view kMin = "min((";
  constexpr std::string_view kFullMid = " + (uint(int(floor(";
  constexpr std::string_view kMiniMid = " + (uint((int(floor(";
  for (size_t i = 0; i < lineas.size(); ++i) {
    const std::string_view l = sv_linea(i);
    // Track vfetch_full address: min((<base> + (uint(int(floor(<idx>)) *
    if (const size_t pm = l.find(kMin); pm != std::string_view::npos) {
      const size_t pf = l.find(kFullMid, pm + kMin.size());
      if (pf != std::string_view::npos) {
        const size_t pi = pf + kFullMid.size();
        const size_t pe = l.find(")) * ", pi);
        if (pe != std::string_view::npos && pe > pi) {
          base_full = std::string(l.substr(pm + kMin.size(), pf - (pm + kMin.size())));
          idx_full = std::string(l.substr(pi, pe - pi));
          linea_full = i;
          continue;
        }
      }
    }
    // Look for overwritten index scalar right after a vfetch_full unpack:
    //   vec4 <v> = ...unpackHalf2x16(...);
    //   float <w> = <v>.x;
    //   uint <addr> = min((<base_full> + (uint((int(floor(<w>)) * <stride>) + <off>) * 4u)), ...);
    if (linea_full == SIZE_MAX || i <= linea_full || i - linea_full > 20 || i == 0 || i + 1 >= lineas.size()) {
      continue;
    }
    const size_t pf = l.find("float _");
    if (pf == std::string_view::npos) {
      continue;
    }
    const size_t peq = l.find(" = _", pf + 6);
    if (peq == std::string_view::npos) {
      continue;
    }
    const std::string_view w = l.substr(pf + 6, peq - (pf + 6));
    const std::string_view rhs = l.substr(peq + 3);
    if (rhs.size() < 4 || rhs.substr(rhs.size() - 3) != ".x;") {
      continue;
    }
    const std::string_view v = rhs.substr(0, rhs.size() - 3);
    const std::string_view prev = sv_linea(i - 1);
    const std::string decl_v = std::string("vec4 ") + std::string(v) + " = ";
    if (prev.find(decl_v) == std::string_view::npos || prev.find("unpackHalf2x16(") == std::string_view::npos) {
      continue;
    }
    const std::string_view nxt = sv_linea(i + 1);
    const std::string patron =
        std::string(kMin) + base_full + std::string(kMiniMid) + std::string(w) + ")) * ";
    const size_t pm_nxt = nxt.find(patron);
    if (pm_nxt == std::string_view::npos) {
      continue;
    }
    const size_t w_pos_rel = pm_nxt + kMin.size() + base_full.size() + kMiniMid.size();
    reemplazos.push_back({lineas[i + 1].ini + w_pos_rel, w.size(), idx_full});
  }
  if (reemplazos.empty()) {
    return false;
  }
  for (auto it = reemplazos.rbegin(); it != reemplazos.rend(); ++it) {
    glsl.replace(it->pos, it->len, it->nuevo);
  }
  return true;
}

std::vector<ConstanteEspecializacion> ConstantesDeclaradas(std::string_view glsl) {
  std::vector<ConstanteEspecializacion> r;
  const std::string texto(glsl);  // strtoul needs the terminator
  for (size_t p = 0; (p = texto.find(kDefine, p)) != std::string::npos;) {
    p += sizeof(kDefine) - 1;
    char* fin = nullptr;
    const uint32_t id = uint32_t(std::strtoul(texto.c_str() + p, &fin, 10));
    const uint32_t valor = uint32_t(std::strtoul(fin, nullptr, 0));
    r.push_back({id, valor});
  }
  // A shader may define one in more than one place (a pass's #ifndef default and a variant's define): the first,
  // as the preprocessor keeps it.
  std::stable_sort(r.begin(), r.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
  r.erase(std::unique(r.begin(), r.end(), [](const auto& a, const auto& b) { return a.id == b.id; }), r.end());
  return r;
}

int32_t ConstanteDeAlfa(std::string_view glsl) {
  static constexpr std::string_view kLlamada = "dk_alpha_pass(g_UboShared.v[34u].w, ";
  static constexpr std::string_view kConstante = "g_UboPixel.v[";
  size_t p = glsl.find(kLlamada);
  if (p == std::string_view::npos || glsl.find(kLlamada, p + 1) != std::string_view::npos) {
    return -1;
  }
  std::string_view resto = glsl.substr(p + kLlamada.size());
  if (!resto.starts_with(kConstante)) {
    return -1;
  }
  resto.remove_prefix(kConstante.size());
  uint32_t registro = 0;
  size_t n = 0;
  for (; n < resto.size() && n < 3 && resto[n] >= '0' && resto[n] <= '9'; ++n) {
    registro = registro * 10 + uint32_t(resto[n] - '0');
  }
  resto.remove_prefix(n);
  // "57u].x," : nothing after the component but the call's next argument.
  if (!n || registro > 255 || resto.size() < 5 || !resto.starts_with("u].") || resto[4] != ',') {
    return -1;
  }
  const size_t componente = std::string_view("xyzw").find(resto[3]);
  return componente == std::string_view::npos ? -1 : int32_t(registro * 4 + componente);
}

uint64_t Fnv1a64(std::string_view texto) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (const char c : texto) {
    h = (h ^ uint8_t(c)) * 0x100000001b3ull;
  }
  return h;
}

std::string Variante(std::string_view glsl, std::span<const ConstanteEspecializacion> declaradas,
                     std::span<const ConstanteEspecializacion> valores, uint64_t* clave) {
  std::string defines;
  for (const ConstanteEspecializacion& d : declaradas) {
    for (const ConstanteEspecializacion& v : valores) {
      if (v.id == d.id && v.valor != d.valor) {
        char linea[64];
        std::snprintf(linea, sizeof(linea), "%s%u %uu\n", kDefine, d.id, v.valor);
        defines += linea;
        break;
      }
    }
  }
  std::string texto;
  const size_t nl = glsl.find('\n');
  if (defines.empty() || nl == std::string_view::npos) {
    texto = glsl;
  } else {
    texto.reserve(glsl.size() + defines.size());
    texto.append(glsl.substr(0, nl + 1));
    texto += defines;
    texto.append(glsl.substr(nl + 1));
  }
  if (clave) {
    *clave = Fnv1a64(texto);
  }
  return texto;
}

namespace {

// The packed formats' decoders, as xenia's shader interpreter decodes them (with the unsigned components shifted
// down to bit 0). Signed fractions clamp at -1: the fetch's signed_rf_mode 0, the only one FH1's fetches use.
constexpr char kDesempaquetar[] = R"(vec4 fh1_desempaquetar(uint v, uvec3 bits, uvec3 desde, bool con_signo, bool normalizado)
{
    vec3 r;
    if (con_signo) {
        ivec3 s = ivec3(uvec3(v) << (uvec3(32u) - bits - desde)) >> ivec3(uvec3(32u) - bits);
        r = vec3(s);
        if (normalizado) r = max(vec3(-1.0), r / vec3((uvec3(1u) << (bits - uvec3(1u))) - uvec3(1u)));
    } else {
        r = vec3((uvec3(v) >> desde) & ((uvec3(1u) << bits) - uvec3(1u)));
        if (normalizado) r /= vec3((uvec3(1u) << bits) - uvec3(1u));
    }
    return vec4(r, 1.0);
}
)";

// The input rebuild: c the input's code (from compile-time constant 940 + n when != 65536u, else the runtime table),
// 0 (the identity) leaves the input as the attribute gave it. The packed formats arrive as one 32-bit float (deko3d
// has no attribute for them) whose bits are the element. Each input is rebuilt once, at the top of main(); when
// specialized, uam constant-folds the entire unpack/swizzle tree down to 0 instructions for identity inputs.
constexpr char kTablaEntradas[] = R"(float fh1_componente(vec4 v, uint d, float propio)
{
    return d == 0u ? v.x : d == 1u ? v.y : d == 2u ? v.z : d == 3u ? v.w : d == 4u ? 0.0 : d == 5u ? 1.0 : propio;
}

vec4 fh1_entrada(vec4 v, uint n, uint fijo)
{
    uint c = fijo != 65536u ? fijo : ((g_UboShared.v[93u + (n >> 3u)][(n >> 1u) & 3u] >> ((n & 1u) * 16u)) & 0xFFFFu);
    if (c == 0u) return v;
    uint p = (c >> 12u) & 3u;
    if (p != 0u) {
        bool a = p == 1u;
        v = fh1_desempaquetar(floatBitsToUint(v.x), a ? uvec3(11u, 11u, 10u) : uvec3(10u, 11u, 11u),
                              a ? uvec3(0u, 11u, 22u) : uvec3(0u, 10u, 21u), (c & 0x4000u) != 0u, (c & 0x8000u) != 0u);
    }
    uint r = (c & 0xFFFu) ^ 0xFFFu;
    return vec4(fh1_componente(v, r & 7u, v.x), fh1_componente(v, (r >> 3u) & 7u, v.y),
                fh1_componente(v, (r >> 6u) & 7u, v.z), fh1_componente(v, (r >> 9u) & 7u, v.w));
}
)";

constexpr std::string_view kBloqueCompartido = "    uvec4 v[93];\n} g_UboShared;\n";

}  // namespace

uint32_t PalabraEntrada(const EntradaVs& e) {
  return uint32_t(e.remapeo ^ kRemapeoIdentidad) | (uint32_t(e.empaquetado) << 12) | (uint32_t(e.con_signo) << 14) |
         (uint32_t(e.normalizado && e.empaquetado != Empaquetado::kNinguno) << 15);
}

std::string RemapearEntradas(std::string_view glsl, std::string* error) {
  std::string r(glsl);
  std::string constantes;  // specialization constants 940 + n (default 65536u = runtime table)
  std::string lecturas;    // the rebuilds, at the top of main()
  for (uint32_t n = 0; n < 16; ++n) {
    const std::string clave = "layout(location = " + std::to_string(n) + ") in vec4 ";
    // Inputs only: an output at the same location reads "out".
    const size_t inicio = r.find(clave);
    const size_t fin_nombre = inicio == std::string::npos ? std::string::npos : r.find(';', inicio + clave.size());
    if (fin_nombre == std::string::npos) {
      continue;
    }
    const std::string nombre = r.substr(inicio + clave.size(), fin_nombre - inicio - clave.size());
    const std::string num = std::to_string(n);
    const std::string id = std::to_string(kConstanteEntradas + n);
    r.replace(inicio, fin_nombre + 1 - inicio, clave + nombre + "_fh1;\nvec4 " + nombre + ";");
    constantes += "#ifndef SPIRV_CROSS_CONSTANT_ID_" + id + "\n#define SPIRV_CROSS_CONSTANT_ID_" + id + " " +
                  std::to_string(kEntradaDinamica) + "u\n#endif\nconst uint g_fh1Entrada" + num +
                  " = SPIRV_CROSS_CONSTANT_ID_" + id + ";\n";
    lecturas += "    " + nombre + " = fh1_entrada(" + nombre + "_fh1, " + num + "u, g_fh1Entrada" + num + ");\n";
  }
  if (lecturas.empty()) {
    return r;
  }
  // The table after the block's 93 registers, and its reader after the block it reads.
  const size_t bloque = r.find(kBloqueCompartido);
  constexpr std::string_view kMain = "void main()\n{\n";
  const size_t main = r.find(kMain);
  if (bloque == std::string::npos || main == std::string::npos || main < bloque) {
    if (error) {
      *error = "inputs but no g_UboShared of 93 registers or no main() after it";
    }
    return std::string(glsl);
  }
  r.insert(main + kMain.size(), lecturas);
  r.replace(bloque, kBloqueCompartido.size(),
            std::string("    uvec4 v[") + std::to_string(93 + kPalabrasTablaEntradas / 4) + "];\n} g_UboShared;\n\n" +
                constantes + kDesempaquetar + "\n" + kTablaEntradas);
  return r;
}

std::string RemapearEntradasFijas(std::string_view glsl, std::span<const EntradaVs> entradas, std::string* error) {
  std::string r(glsl);
  bool con_desempaquetar = false;
  for (size_t n = 0; n < entradas.size(); ++n) {
    const EntradaVs& e = entradas[n];
    if (e.Identidad()) {
      continue;
    }
    const std::string clave = "layout(location = " + std::to_string(n) + ") in vec4 ";
    const size_t inicio = r.find(clave);
    const size_t fin_nombre = inicio == std::string::npos ? std::string::npos : r.find(';', inicio + clave.size());
    if (fin_nombre == std::string::npos) {
      if (error) {
        *error = "no vec4 input at location " + std::to_string(n);
      }
      return std::string(glsl);
    }
    const std::string nombre = r.substr(inicio + clave.size(), fin_nombre - inicio - clave.size());
    const std::string propio = nombre + "_fh1";
    std::string valor = propio;
    std::string declaracion = "layout(location = " + std::to_string(n) + ") in ";
    if (e.empaquetado != Empaquetado::kNinguno) {
      const bool a = e.empaquetado == Empaquetado::k10_11_11;
      valor = std::string("fh1_desempaquetar(") + propio + (a ? ", uvec3(11u, 11u, 10u), uvec3(0u, 11u, 22u), "
                                                              : ", uvec3(10u, 11u, 11u), uvec3(0u, 10u, 21u), ") +
              (e.con_signo ? "true, " : "false, ") + (e.normalizado ? "true)" : "false)");
      declaracion += "uint " + propio + ";";
      con_desempaquetar = true;
    } else {
      declaracion += "vec4 " + propio + ";";
    }
    std::string expresion;
    if (e.remapeo == kRemapeoIdentidad) {
      expresion = valor;
    } else {
      expresion = "vec4(";
      for (uint32_t c = 0; c < 4; ++c) {
        const uint32_t d = (e.remapeo >> (c * 3)) & 0x7;
        expresion += c ? ", " : "";
        if (d == 4) {
          expresion += "0.0";
        } else if (d == 5) {
          expresion += "1.0";
        } else {
          expresion += "(" + valor + ")." + "xyzw"[d <= 3 ? d : c];
        }
      }
      expresion += ")";
    }
    r.replace(inicio, fin_nombre + 1 - inicio, declaracion + "\n#define " + nombre + " " + expresion);
  }
  if (con_desempaquetar) {
    // Ahead of the first input declaration: after the #version and #extension lines, before any use.
    const size_t primera = r.find("layout(location = ");
    r.insert(primera == std::string::npos ? r.size() : primera, kDesempaquetar);
  }
  return r;
}

std::vector<uint32_t> UbicacionesRenut(std::string_view glsl) {
  std::vector<uint32_t> r;
  const size_t linea = glsl.find("// banjo-dk ");
  if (linea == std::string_view::npos) {
    return r;
  }
  const size_t fin = glsl.find('\n', linea);
  const std::string_view l = glsl.substr(linea, fin == std::string_view::npos ? std::string_view::npos : fin - linea);
  const size_t vin = l.find(" vin=");
  if (vin == std::string_view::npos) {
    return r;
  }
  const std::string_view lista = l.substr(vin + 5, l.find(' ', vin + 5) - (vin + 5));
  for (size_t p = 0; p < lista.size();) {
    const size_t coma = std::min(lista.find(',', p), lista.size());
    r.push_back(uint32_t(std::strtoul(std::string(lista.substr(p, coma - p)).c_str(), nullptr, 10)));
    p = coma + 1;
  }
  return r;
}

int32_t UbicacionRenut(uint8_t uso, uint8_t indice) {
  // DeclUsage: 0 Position, 1 BlendWeight, 2 BlendIndices, 3 Normal, 5 TexCoord, 6 Tangent, 7 Binormal, 10 Color.
  switch (uso) {
    case 0:
      return indice <= 4 ? int32_t(indice) : -1;
    case 3:
      return indice == 0 ? 5 : indice == 1 ? 23 : -1;
    case 6:
      return indice == 0 ? 6 : -1;
    case 7:
      return indice == 0 ? 7 : -1;
    case 5:
      return indice <= 3 ? 8 + int32_t(indice) : indice <= 10 ? 12 + int32_t(indice) : -1;
    case 10:
      return indice <= 1 ? 12 + int32_t(indice) : -1;
    case 1:
      return indice == 0 ? 14 : -1;
    case 2:
      return indice == 0 ? 15 : -1;
    default:
      return -1;
  }
}

bool LeerUso(std::string_view glsl, UsoShader& uso) {
  uso = {};
  const size_t linea = glsl.find("// banjo-dk ");
  if (linea == std::string_view::npos) {
    return false;
  }
  const size_t fin = glsl.find('\n', linea);
  const std::string_view l = glsl.substr(linea, fin == std::string_view::npos ? std::string_view::npos : fin - linea);
  auto campo = [&](std::string_view clave) -> std::string {
    const size_t k = l.find(clave);
    if (k == std::string_view::npos) {
      return {};
    }
    const size_t v = k + clave.size();
    const size_t e = l.find(' ', v);
    return std::string(l.substr(v, e == std::string_view::npos ? std::string_view::npos : e - v));
  };
  uso.ubos = uint32_t(std::strtoul(campo(" ubo=").c_str(), nullptr, 16));
  uso.ssbos = uint32_t(std::strtoul(campo(" ssbo=").c_str(), nullptr, 16));
  uso.txq = uint32_t(std::strtoul(campo(" txq=").c_str(), nullptr, 16));
  // texb=k:texture:sampler,... in binding order
  const std::string texb = campo(" texb=");
  for (size_t p = 0; p < texb.size();) {
    const size_t coma = std::min(texb.find(',', p), texb.size());
    unsigned k = 0, t = 0, s = 0;
    if (std::sscanf(texb.substr(p, coma - p).c_str(), "%u:%u:%u", &k, &t, &s) == 3 && k == uso.texturas.size()) {
      uso.texturas.push_back({uint16_t(t), uint16_t(s)});
    }
    p = coma + 1;
  }
  uso.entradas = UbicacionesRenut(glsl);
  // The varying locations it declares (plume_deko3d.cpp, createShader).
  static constexpr std::string_view kUbicacion = "\nlayout(location = ";
  for (size_t p = 0; (p = glsl.find(kUbicacion, p)) != std::string_view::npos;) {
    p += kUbicacion.size();
    const size_t cierre = glsl.find(')', p);
    if (cierre == std::string_view::npos) {
      break;
    }
    const unsigned long n = std::strtoul(std::string(glsl.substr(p, cierre - p)).c_str(), nullptr, 10);
    // An interpolation qualifier may come first ("centroid in": katamari-nx's black screen, when those inputs were left
    // out of the mask the vertex shader's constant 905 is made from).
    std::string_view resto = glsl.substr(cierre + 2 <= glsl.size() ? cierre + 2 : glsl.size());
    for (bool otra = true; otra;) {
      otra = false;
      for (const std::string_view calificador : {"centroid ", "sample ", "noperspective ", "flat ", "smooth "}) {
        if (resto.starts_with(calificador)) {
          resto.remove_prefix(calificador.size());
          otra = true;
        }
      }
    }
    if (cierre + 1 >= glsl.size() || glsl[cierre + 1] != ' ') {
      continue;
    }
    if (n < 32 && resto.starts_with("in ")) {
      uso.lee |= 1u << n;
    } else if (n < 32 && resto.starts_with("out ")) {
      uso.escribe |= 1u << n;
    }
  }
  // The vertex fetch slots it reads by literal index: g_UboShared.v[36u..59u], one component (.x) or the whole vector.
  static constexpr std::string_view kCompartidas = "g_UboShared.v[";
  for (size_t p = 0; (p = glsl.find(kCompartidas, p)) != std::string_view::npos;) {
    p += kCompartidas.size();
    char* fin = nullptr;
    const std::string resto(glsl.substr(p, 8));
    const unsigned long v = std::strtoul(resto.c_str(), &fin, 10);
    if (fin != resto.c_str() && *fin == 'u' && fin[1] == ']' && v >= 66 && v < 82) {
      uso.lee_atados = true;  // g_BoundFetch(0..15)
    }
    if (fin == resto.c_str() || *fin != 'u' || fin[1] != ']' || v < 36 || v >= 60) {
      continue;  // another vector, or a computed index (vfetchBound's slot, from the draw)
    }
    const size_t tras = p + size_t(fin - resto.c_str()) + 2;
    uint32_t componentes = 0xF;
    if (tras + 1 < glsl.size() && glsl[tras] == '.') {
      componentes = 0;
      for (size_t q = tras + 1; q < glsl.size() && q < tras + 5; ++q) {
        const size_t c = std::string_view("xyzw").find(glsl[q]);
        if (c == std::string_view::npos) {
          break;
        }
        componentes |= 1u << c;
      }
    }
    for (uint32_t c = 0; c < 4; ++c) {
      if ((componentes >> c) & 0x1) {
        const uint32_t k = uint32_t(v - 36) * 4 + c;
        uso.ranuras_fetch[k / 32] |= 1u << (k % 32);
      }
    }
  }
  // The bound inputs (tools/deko3d_shader_package.py): "// fh1-bound=<input>:<usage>.<index>,...".
  static constexpr std::string_view kAtados = "\n// fh1-bound=";
  if (const size_t a = glsl.find(kAtados); a != std::string_view::npos) {
    const size_t fin = glsl.find('\n', a + 1);
    const std::string lista(glsl.substr(a + kAtados.size(), fin == std::string_view::npos ? std::string_view::npos
                                                                                          : fin - a - kAtados.size()));
    for (size_t p = 0; p < lista.size();) {
      const size_t coma = std::min(lista.find(',', p), lista.size());
      unsigned i = 0, u = 0, k = 0;
      if (std::sscanf(lista.substr(p, coma - p).c_str(), "%u:%u.%u", &i, &u, &k) == 3) {
        uso.atados.push_back({uint8_t(i), uint8_t(u), uint8_t(k)});
      }
      p = coma + 1;
    }
  }
  static constexpr std::string_view kCero = "\n// banjo-vszero=0x";
  if (const size_t z = glsl.find(kCero); z != std::string_view::npos) {
    uso.escribe_cero = uint32_t(std::strtoul(std::string(glsl.substr(z + kCero.size(), 8)).c_str(), nullptr, 16));
  }
  // Float constant registers read by literal index: g_UboVertex.v[Nu] / g_UboPixel.v[Nu].
  // Any non-literal index marks const_dinamico = true and sets all 256 bits conservatively.
  for (const std::string_view prefijo : {std::string_view("g_UboVertex.v["), std::string_view("g_UboPixel.v[")}) {
    for (size_t p = 0; (p = glsl.find(prefijo, p)) != std::string_view::npos;) {
      p += prefijo.size();
      uint32_t v = 0;
      size_t q = p;
      while (q < glsl.size() && glsl[q] >= '0' && glsl[q] <= '9') {
        v = v * 10u + uint32_t(glsl[q] - '0');
        ++q;
      }
      const bool es_literal = (q > p) &&
                              ((q < glsl.size() && glsl[q] == ']') ||
                               (q + 1 < glsl.size() && glsl[q] == 'u' && glsl[q + 1] == ']'));
      if (es_literal && v < 256u) {
        uso.lee_const[v >> 6] |= 1ull << (v & 63u);
      } else {
        uso.const_dinamico = true;
        uso.lee_const[0] = uso.lee_const[1] = uso.lee_const[2] = uso.lee_const[3] = ~0ull;
        break;
      }
    }
    if (uso.const_dinamico) {
      break;
    }
  }
  return true;
}

}  // namespace fh1::deko
