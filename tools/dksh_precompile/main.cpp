// FH1-nx: the deko3d renderer's DKSH cache made on the PC, so the console does not compile the game's shaders while
// it plays (src/renderer/fh1_dk_cache_dksh.h).
//
//   dksh_precompile <deko3d_glsl.bin> <out cache> [--jobs N] [--alpha 8,7,5,0] [--list <fh1_variants.txt>]
//                   [--check <console cache>] [--limit N] [--shard K/N]
//   dksh_precompile --merge <out cache> <partial cache>...
//
// --shard K/N compiles only tasks K, K + N, ... into <out cache> (a partial cache) in this process, and --merge joins
// partial caches: the installer page (FH1-nx-installer, wasm/dksh.mjs) runs N shards in N workers (no fork in
// WebAssembly) and merges them, which gives the same file as --jobs N here.
//
// --list adds the variants a console run compiled (cache/fh1_variants.txt next to the NRO, one recipe a line, written
// by RenderDk::GuardarCacheSiHaceFalta): constants this does not enumerate, if any. Kept across package rebuilds, it
// lets the PC make them again. A vertex shader gets its table text (the renderer's default) and, for
// fh1_dk_tabla_entradas = false, the per-layout text the line names after its constants (each input's rebuild).
//
// Every shader in the package, in the variants the renderer asks for (RenderDk::ShaderDe, fh1_dk_dibujos.cpp):
//   vertex shaders: constant 908 = 0 (kValores), with the inputs rebuilt from the draw's table (RemapearEntradas),
//                   one text whatever vertex declaration the game draws it with; and with 905 = 0 too (the
//                   depth-only variant, fh1_dk_vs_solo_posicion);
//   pixel shaders:  908 = 0, 903 = the alpha function + 1 (fh1_dk_alfa_constante), 909 = early Z (0, 1).
// The alpha functions are --alpha's (default 8, 7, 5 and 0: no test, GEQUAL, which alpha to mask also becomes,
// GREATER, and the function read at run time, fh1_dk_alfa_constante = false: sa2-nx's guide, Traps, has the alpha
// pass flattening SA2's textures). All eight would make a cache too large to load on the console.
// The key is the variant text's FNV-1a 64, as on the console; duplicate texts (constants a shader does not declare)
// are compiled once.
//
// uam is not reentrant, so the work is split across --jobs child processes (fork), each with its own uam; each
// writes a partial cache and the parent merges them. --check compares every entry of a cache the console made with
// the same key's DKSH here: the PC's uam must give the console's bytes. The result goes next to the NRO as
// shadercache_dksh.bin (fh1_dk_destinos.cpp, RutaCache's fallback) or replaces cache/fh1_dksh.bin.

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "fh1_dk_shaders.h"
#include "fh1_dk_cache_dksh.h"
#include "uam_api.h"

namespace fs = std::filesystem;
using fh1::deko::ConstanteEspecializacion;
using fh1::deko::CacheDksh;

namespace {

struct Tarea {
  uint64_t clave = 0;
  bool vertices = false;
  std::string texto;
};

std::vector<uint8_t> Leer(const fs::path& ruta) {
  std::ifstream f(ruta, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

bool Escribir(const fs::path& ruta, const std::vector<uint8_t>& datos) {
  std::ofstream f(ruta, std::ios::binary | std::ios::trunc);
  f.write(reinterpret_cast<const char*>(datos.data()), std::streamsize(datos.size()));
  return bool(f);
}

double Segundos(std::chrono::steady_clock::time_point desde) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - desde).count();
}

// One child: tasks i, i + jobs, ... into a partial cache.
int Hijo(const std::vector<Tarea>& tareas, size_t primero, size_t paso, const fs::path& salida) {
  constexpr unsigned kUamBanjoFlags =
      1471u | 2048u | 8192u | 65536u | 1048576u | 4194304u | 8388608u;
  uam::setBanjoFlags(kUamBanjoFlags);
  uam::init(true);
  CacheDksh cache;
  uint32_t fallidas = 0;
  for (size_t i = primero; i < tareas.size(); i += paso) {
    const Tarea& t = tareas[i];
    const uam::Result r = uam::compile(t.vertices ? uam::Stage::Vertex : uam::Stage::Fragment, t.texto.c_str());
    if (!r.ok) {
      ++fallidas;
      if (fallidas <= 5) {
        std::fprintf(stderr, "uam: %s %016llX does not compile: %s\n", t.vertices ? "VS" : "PS",
                     (unsigned long long)t.clave, r.log.c_str());
      }
      continue;
    }
    cache.Anadir({t.clave, 0, 0}, r.dksh);
  }
  uam::shutdown();
  if (!Escribir(salida, cache.Serializar())) {
    return 1;
  }
  return fallidas ? 3 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && !std::strcmp(argv[1], "--merge")) {
    CacheDksh cache;
    std::string motivo;
    for (int i = 3; i < argc; ++i) {
      CacheDksh parte;
      if (!parte.Cargar(Leer(argv[i]), motivo)) {
        std::fprintf(stderr, "%s: %s\n", argv[i], motivo.c_str());
        return 1;
      }
      for (const auto& [clave, dksh] : parte.entradas()) {
        cache.Anadir(clave, dksh);
      }
    }
    if (!Escribir(argv[2], cache.Serializar())) {
      std::fprintf(stderr, "%s: cannot write\n", argv[2]);
      return 1;
    }
    std::printf("%s: %zu entries\n", argv[2], cache.size());
    return 0;
  }
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <deko3d_glsl.bin> <out cache> [--jobs N] [--alpha 8,7,5,0] [--list <fh1_variants.txt>] [--check <cache>] "
                 "[--limit N]\n",
                 argv[0]);
    return 2;
  }
  const fs::path ruta_paquete = argv[1], ruta_salida = argv[2];
  unsigned jobs = std::max(1u, unsigned(sysconf(_SC_NPROCESSORS_ONLN)));
  fs::path ruta_comprobar;
  std::vector<fs::path> rutas_lista;
  size_t limite = SIZE_MAX;
  long shard = -1, shards = 0;
  std::vector<uint32_t> alfas = {8, 7, 5, 0};
  for (int i = 3; i + 1 < argc; i += 2) {
    if (!std::strcmp(argv[i], "--jobs")) {
      jobs = std::max(1, std::atoi(argv[i + 1]));
    } else if (!std::strcmp(argv[i], "--list")) {
      rutas_lista.emplace_back(argv[i + 1]);
    } else if (!std::strcmp(argv[i], "--check")) {
      ruta_comprobar = argv[i + 1];
    } else if (!std::strcmp(argv[i], "--alpha")) {
      alfas.clear();
      for (const char* c = argv[i + 1]; *c;) {
        char* fin = nullptr;
        alfas.push_back(uint32_t(std::strtoul(c, &fin, 10)));
        c = *fin ? fin + 1 : fin;
      }
    } else if (!std::strcmp(argv[i], "--shard")) {
      if (std::sscanf(argv[i + 1], "%ld/%ld", &shard, &shards) != 2 || shards < 1 || shard < 0 || shard >= shards) {
        std::fprintf(stderr, "--shard takes K/N with 0 <= K < N\n");
        return 2;
      }
    } else if (!std::strcmp(argv[i], "--limit")) {
      limite = std::strtoull(argv[i + 1], nullptr, 10);
    } else {
      std::fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
  }

  fh1::deko::PaqueteGlsl paquete;
  std::string motivo;
  if (!paquete.Cargar(ruta_paquete, motivo)) {
    std::fprintf(stderr, "package: %s\n", motivo.c_str());
    return 1;
  }

  // The variants, deduplicated by key.
  std::vector<Tarea> tareas;
  std::map<uint64_t, size_t> vistas;
  size_t vs = 0, ps = 0;
  auto anadir = [&](bool vertices, std::string texto) {
    const uint64_t clave = fh1::deko::Fnv1a64(texto);
    if (vistas.emplace(clave, tareas.size()).second) {
      tareas.push_back({clave, vertices, std::move(texto)});
    }
  };
  for (const auto& e : paquete.entradas()) {
    if (vs + ps >= limite) {
      break;
    }
    const std::string glsl = paquete.Glsl(e);
    if (glsl.empty()) {
      std::fprintf(stderr, "package: %016llX is damaged\n", (unsigned long long)e.hash);
      continue;
    }
    const auto declaradas = fh1::deko::ConstantesDeclaradas(glsl);
    if (e.vertices()) {
      ++vs;
      std::string error;
      const std::string remapeado = fh1::deko::RemapearEntradas(glsl, &error);
      if (!error.empty()) {
        std::fprintf(stderr, "package: %016llX: %s\n", (unsigned long long)e.hash, error.c_str());
        continue;
      }
      const auto declaradas_rem = fh1::deko::ConstantesDeclaradas(remapeado);
      const ConstanteEspecializacion valores[] = {{908, 0}};
      anadir(true, fh1::deko::Variante(remapeado, declaradas_rem, valores));
      anadir(true, fh1::deko::Variante(glsl, declaradas, valores));  // fh1_dk_tabla_entradas = false: identity layouts
      // fh1_dk_vs_solo_posicion: the depth-only variant (905 = 0); the same text as above when 905 is not declared.
      {
        const ConstanteEspecializacion solo[] = {{908, 0}, {905, 0}};
        anadir(true, fh1::deko::Variante(remapeado, declaradas_rem, solo));
      }
      continue;
    }
    ++ps;
    for (const uint32_t alfa : alfas) {
      for (uint32_t temprana = 0; temprana <= 1; ++temprana) {
        const ConstanteEspecializacion valores[] = {{908, 0}, {903, alfa}, {909, temprana}};
        anadir(false, fh1::deko::Variante(glsl, declaradas, valores));
      }
    }
  }
  // The variants the console compiled (its cache/fh1_variants.txt): the same recipe, the same text.
  // Multiple --list files are supported; parse all lists first so legacy per-layout `entradas` tokens from any list
  // are converted to 940..955 specialization constants and crossed with all recipes for the same VS hash.
  struct RecetaLista {
    char etapa = 0;
    uint64_t hash = 0;
    std::vector<ConstanteEspecializacion> valores;
    std::vector<fh1::deko::EntradaVs> entradas;
  };
  auto igual_entradas = [](const std::vector<fh1::deko::EntradaVs>& a, const std::vector<fh1::deko::EntradaVs>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
      if (fh1::deko::PalabraEntrada(a[i]) != fh1::deko::PalabraEntrada(b[i])) return false;
    }
    return true;
  };
  std::map<uint64_t, std::vector<std::vector<fh1::deko::EntradaVs>>> entradas_por_vs;
  std::vector<std::pair<fs::path, std::vector<RecetaLista>>> listas_leidas;
  for (const fs::path& ruta_lista : rutas_lista) {
    std::ifstream f(ruta_lista);
    std::string linea;
    std::vector<RecetaLista> recetas;
    while (std::getline(f, linea)) {
      char etapa = 0;
      unsigned long long hash = 0;
      int n = 0;
      if (std::sscanf(linea.c_str(), "%c %llx %n", &etapa, &hash, &n) < 2) {
        continue;
      }
      RecetaLista r;
      r.etapa = etapa;
      r.hash = hash;
      const char* c = linea.c_str() + n;
      while (*c && *c != ' ') {
        ConstanteEspecializacion v;
        int m = 0;
        if (std::sscanf(c, "%u=%u%n", &v.id, &v.valor, &m) < 2) {
          break;
        }
        r.valores.push_back(v);
        c += m;
        if (*c == ',') {
          ++c;
        }
      }
      while (*c == ' ' || *c == ',') {
        ++c;
        unsigned remapeo = 0, empaquetado = 0, signo = 0, normalizado = 0;
        if (std::sscanf(c, "%3x%1u%1u%1u", &remapeo, &empaquetado, &signo, &normalizado) < 4) {
          break;
        }
        fh1::deko::EntradaVs ev;
        ev.remapeo = uint16_t(remapeo);
        ev.empaquetado = fh1::deko::Empaquetado(empaquetado);
        ev.con_signo = signo;
        ev.normalizado = normalizado;
        r.entradas.push_back(ev);
        c += 6;
      }
      if (etapa == 'V' && !r.entradas.empty()) {
        auto& layouts = entradas_por_vs[hash];
        const bool existe = std::any_of(layouts.begin(), layouts.end(),
                                        [&](const auto& l) { return igual_entradas(l, r.entradas); });
        if (!existe) {
          layouts.push_back(r.entradas);
        }
      }
      recetas.push_back(std::move(r));
    }
    listas_leidas.emplace_back(ruta_lista, std::move(recetas));
  }
  for (const auto& [ruta_lista, recetas] : listas_leidas) {
    size_t antes = tareas.size(), sin_shader = 0;
    for (const RecetaLista& r : recetas) {
      const auto* e = paquete.Buscar(r.hash);
      const std::string glsl = e ? paquete.Glsl(*e) : std::string();
      if (glsl.empty()) {
        ++sin_shader;
        continue;
      }
      if (r.etapa == 'V') {
        std::string error;
        const std::string remapeado = fh1::deko::RemapearEntradas(glsl, &error);
        if (error.empty()) {
          const auto decl_rem = fh1::deko::ConstantesDeclaradas(remapeado);
          anadir(true, fh1::deko::Variante(remapeado, decl_rem, r.valores));
          const bool ya_tiene_entradas = std::any_of(r.valores.begin(), r.valores.end(), [](const auto& v) {
            return v.id >= fh1::deko::kConstanteEntradas && v.id < fh1::deko::kConstanteEntradas + 16;
          });
          auto emitir_con_layout = [&](const std::vector<fh1::deko::EntradaVs>& layout) {
            std::vector<ConstanteEspecializacion> con_ent = r.valores;
            for (size_t k = 0; k < layout.size() && k < 16; ++k) {
              con_ent.push_back({fh1::deko::kConstanteEntradas + uint32_t(k), fh1::deko::PalabraEntrada(layout[k])});
            }
            anadir(true, fh1::deko::Variante(remapeado, decl_rem, con_ent));
            const bool tiene_932 = std::any_of(con_ent.begin(), con_ent.end(), [](const auto& v) { return v.id == 932; });
            if (!tiene_932) {
              con_ent.push_back({932, 5});
              anadir(true, fh1::deko::Variante(remapeado, decl_rem, con_ent));
            }
            // Synthesize depth-only (905=0) + 932=5 + 940..955 specialized variant preserving booleans/937..939/etc.
            std::vector<ConstanteEspecializacion> solo;
            solo.reserve(con_ent.size() + 2);
            bool puso_905 = false;
            for (const auto& v : con_ent) {
              if (v.id == 905) {
                if (!puso_905) {
                  solo.push_back({905, 0});
                  puso_905 = true;
                }
              } else {
                solo.push_back(v);
              }
            }
            if (!puso_905) {
              solo.push_back({905, 0});
            }
            anadir(true, fh1::deko::Variante(remapeado, decl_rem, solo));
          };
          if (!ya_tiene_entradas) {
            if (!r.entradas.empty()) {
              emitir_con_layout(r.entradas);
            } else if (const auto it = entradas_por_vs.find(r.hash); it != entradas_por_vs.end()) {
              for (const auto& layout : it->second) {
                emitir_con_layout(layout);
              }
            }
          }
        }
        error.clear();
        if (!r.entradas.empty()) {
          std::string texto = fh1::deko::Variante(glsl, fh1::deko::ConstantesDeclaradas(glsl), r.valores);
          texto = fh1::deko::RemapearEntradasFijas(texto, r.entradas, &error);
          if (error.empty()) {
            anadir(true, std::move(texto));
          } else {
            std::fprintf(stderr, "list: %016llX: %s\n", (unsigned long long)r.hash, error.c_str());
          }
        }
      } else {
        const auto decl_ps = fh1::deko::ConstantesDeclaradas(glsl);
        anadir(false, fh1::deko::Variante(glsl, decl_ps, r.valores));
        // Port 751 / veinte63: also synthesize the 909=1 (Early-Z for opaque draws) sibling of every specialized PS recipe.
        std::vector<ConstanteEspecializacion> con_ez;
        con_ez.reserve(r.valores.size() + 1);
        bool puso_909 = false;
        for (const auto& v : r.valores) {
          if (v.id == 909) {
            if (!puso_909) {
              con_ez.push_back({909, 1});
              puso_909 = true;
            }
          } else {
            con_ez.push_back(v);
          }
        }
        if (!puso_909) {
          con_ez.push_back({909, 1});
        }
        anadir(false, fh1::deko::Variante(glsl, decl_ps, con_ez));
        // Its alpha is one constant: where that passes the test the renderer asks for "no test" (903 = 8), early Z too.
        if (fh1::deko::ConstanteDeAlfa(glsl) >= 0) {
          for (auto& v : con_ez) {
            if (v.id == 903 && v.valor) {
              v.valor = 8;
            }
          }
          anadir(false, fh1::deko::Variante(glsl, decl_ps, con_ez));
        }
      }
    }
    std::printf("list %s: %zu variants, %zu new, %zu of shaders not in the package\n", ruta_lista.c_str(),
                recetas.size(), tareas.size() - antes, sin_shader);
  }
  std::printf("%zu vertex and %zu pixel shaders: %zu variants to compile with %u jobs (%s)\n", vs, ps, tareas.size(),
              jobs, fh1::deko::IdCompilador().c_str());

  if (shard >= 0) {
    // One shard in this process: the same tasks as fork's child number `shard` of `shards`.
    const auto inicio_parte = std::chrono::steady_clock::now();
    const int estado = Hijo(tareas, size_t(shard), size_t(shards), ruta_salida);
    std::printf("shard %ld/%ld: %.0f s\n", shard, shards, Segundos(inicio_parte));
    return estado == 3 ? 0 : estado;
  }

  // The compiles, in child processes.
  const auto inicio = std::chrono::steady_clock::now();
  const fs::path temporal = fs::path(ruta_salida).concat(".partes");
  fs::create_directories(temporal);
  std::vector<pid_t> hijos;
  for (unsigned j = 0; j < jobs; ++j) {
    const pid_t pid = fork();
    if (pid == 0) {
      std::_Exit(Hijo(tareas, j, jobs, temporal / ("parte" + std::to_string(j) + ".bin")));
    }
    if (pid < 0) {
      std::perror("fork");
      return 1;
    }
    hijos.push_back(pid);
  }
  bool con_fallos = false;
  for (const pid_t pid : hijos) {
    int estado = 0;
    waitpid(pid, &estado, 0);
    if (!WIFEXITED(estado) || (WEXITSTATUS(estado) != 0 && WEXITSTATUS(estado) != 3)) {
      std::fprintf(stderr, "a compile job ended badly (status %d)\n", estado);
      return 1;
    }
    con_fallos |= WEXITSTATUS(estado) == 3;
  }

  CacheDksh cache;
  for (unsigned j = 0; j < jobs; ++j) {
    CacheDksh parte;
    const fs::path ruta = temporal / ("parte" + std::to_string(j) + ".bin");
    if (!parte.Cargar(Leer(ruta), motivo)) {
      std::fprintf(stderr, "%s: %s\n", ruta.c_str(), motivo.c_str());
      return 1;
    }
    for (const auto& [clave, dksh] : parte.entradas()) {
      cache.Anadir(clave, dksh);
    }
  }
  fs::remove_all(temporal);
  size_t bytes = 0;
  for (const auto& [clave, dksh] : cache.entradas()) {
    bytes += dksh.size();
  }
  std::printf("compiled %zu of %zu in %.0f s: %.1f MB of DKSH%s\n", cache.size(), tareas.size(), Segundos(inicio),
              bytes / 1048576.0, con_fallos ? " (some did not compile: see above)" : "");

  // The console's own cache: what it compiled must be what the PC compiles.
  if (!ruta_comprobar.empty()) {
    CacheDksh consola;
    if (!consola.Cargar(Leer(ruta_comprobar), motivo)) {
      std::fprintf(stderr, "%s: %s\n", ruta_comprobar.c_str(), motivo.c_str());
      return 1;
    }
    size_t iguales = 0, distintas = 0, fuera = 0;
    for (const auto& [clave, dksh] : consola.entradas()) {
      const std::vector<uint8_t>* aqui = cache.Buscar(clave);
      if (!aqui) {
        ++fuera;
      } else if (*aqui == dksh) {
        ++iguales;
      } else {
        ++distintas;
        if (distintas <= 5) {
          std::printf("DIFFERENT: %016llX (%zu bytes on the console, %zu here)\n", (unsigned long long)clave.huella,
                      dksh.size(), aqui->size());
        }
      }
    }
    std::printf("console cache: %zu entries; %zu identical, %zu DIFFERENT, %zu not made here (remapped inputs, "
                "other variants)\n",
                consola.size(), iguales, distintas, fuera);
    // Kept as well: what the console compiled that the PC cannot enumerate.
    for (const auto& [clave, dksh] : consola.entradas()) {
      if (!cache.Buscar(clave)) {
        cache.Anadir(clave, dksh);
      }
    }
    if (distintas) {
      std::fprintf(stderr, "the PC's uam does not give the console's bytes: the cache is not written\n");
      return 1;
    }
  }

  if (!Escribir(ruta_salida, cache.Serializar())) {
    std::fprintf(stderr, "%s: cannot write\n", ruta_salida.c_str());
    return 1;
  }
  std::printf("%s: %zu entries\n", ruta_salida.c_str(), cache.size());
  return 0;
}
