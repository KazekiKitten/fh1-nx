// FH1-nx: the shader variants the Switch 2 build needs, as text for the Ampere compiler (tools/switch2/shaders).
//
//   fh1_variants <deko3d_glsl.bin> <out folder> [--cache <Switch 1 shadercache_dksh.bin>]
//
// Writes <out>/tasks.bin: "FH1T", version 1, count, 0; then per task {u64 key, u32 stage (0 vertex, 4 fragment),
// u32 text bytes} and the NUL-terminated text. The variants are tools/dksh_precompile's (the ones RenderDk::ShaderDe
// asks for). --cache only reports how many of a Switch 1 cache's keys they cover: a cache holds each variant's key
// (FNV-1a of its text) and its Maxwell machine code, neither of which gives the text back. The variants it has beyond
// these are specialised with values from the game's draws; the console compiles them when they are first drawn.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "fh1_dk_shaders.h"

using fh1::deko::ConstanteEspecializacion;

namespace {
struct Task {
  uint64_t key;
  bool vertex;
  std::string text;
};

std::vector<uint8_t> Read(const char* path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

// The keys of an "NFDK" cache (src/renderer/fh1_dk_cache_dksh.h), whatever compiler made it.
std::set<uint64_t> CacheKeys(const std::vector<uint8_t>& d) {
  std::set<uint64_t> keys;
  uint32_t n = 0;
  if (d.size() < 32 || std::memcmp(d.data(), "NFDK", 4) != 0) return keys;
  std::memcpy(&n, d.data() + 16, 4);
  for (uint32_t i = 0; i < n && 32 + (i + 1) * 24ull <= d.size(); ++i) {
    uint64_t k;
    std::memcpy(&k, d.data() + 32 + i * 24ull, 8);
    keys.insert(k);
  }
  return keys;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: fh1_variants <deko3d_glsl.bin> <out folder> [--cache <shadercache_dksh.bin>]\n");
    return 2;
  }
  std::set<uint64_t> wanted;
  for (int i = 3; i + 1 < argc; i += 2) {
    if (!std::strcmp(argv[i], "--cache")) wanted = CacheKeys(Read(argv[i + 1]));
  }
  fh1::deko::PaqueteGlsl package;
  std::string why;
  if (!package.Cargar(Read(argv[1]), why)) {
    std::fprintf(stderr, "%s: %s\n", argv[1], why.c_str());
    return 1;
  }
  std::vector<Task> tasks;
  std::set<uint64_t> seen;
  auto add = [&](bool vertex, std::string text) {
    const uint64_t key = fh1::deko::Fnv1a64(text);
    if (seen.insert(key).second) tasks.push_back({key, vertex, std::move(text)});
  };
  std::map<uint32_t, uint32_t> declared_vs, declared_ps;
  for (const auto& e : package.entradas()) {
    const std::string glsl = package.Glsl(e);
    if (glsl.empty()) {
      std::fprintf(stderr, "%016llX is damaged\n", (unsigned long long)e.hash);
      return 1;
    }
    const auto declared = fh1::deko::ConstantesDeclaradas(glsl);
    for (const auto& c : declared) ++(e.vertices() ? declared_vs : declared_ps)[c.id];
    if (e.vertices()) {
      std::string error;
      const std::string remapped = fh1::deko::RemapearEntradas(glsl, &error);
      if (!error.empty()) {
        std::fprintf(stderr, "%016llX: %s\n", (unsigned long long)e.hash, error.c_str());
        continue;
      }
      const auto declared_remapped = fh1::deko::ConstantesDeclaradas(remapped);
      const ConstanteEspecializacion values[] = {{908, 0}};
      const ConstanteEspecializacion depth_only[] = {{908, 0}, {905, 0}};
      add(true, fh1::deko::Variante(remapped, declared_remapped, values));
      add(true, fh1::deko::Variante(remapped, declared_remapped, depth_only));
      continue;
    }
    for (const uint32_t alpha : {8u, 7u, 5u, 0u}) {
      for (const uint32_t early : {0u, 1u}) {
        const ConstanteEspecializacion values[] = {{908, 0}, {903, alpha}, {909, early}};
        add(false, fh1::deko::Variante(glsl, declared, values));
      }
    }
  }
  size_t vertex = 0, bytes = 0, known = 0;
  for (const Task& t : tasks) {
    vertex += t.vertex;
    bytes += t.text.size();
    known += wanted.count(t.key);
  }
  std::printf("%zu shaders: %zu variants (%zu vertex, %zu pixel), %.1f MB of GLSL; %zu of the cache's %zu keys\n",
              package.entradas().size(), tasks.size(), vertex, tasks.size() - vertex, bytes / 1048576.0, known, wanted.size());
  for (const auto* m : {&declared_vs, &declared_ps}) {
    std::printf(m == &declared_vs ? "vertex constants:" : "pixel constants:");
    for (const auto& [id, n] : *m) std::printf(" %u(%u)", id, n);
    std::printf("\n");
  }
  std::ofstream f(std::string(argv[2]) + "/tasks.bin", std::ios::binary);
  const uint32_t header[4] = {0x54314846u, 1, uint32_t(tasks.size()), 0};
  f.write(reinterpret_cast<const char*>(header), 16);
  for (const Task& t : tasks) {
    const uint32_t stage_size[2] = {t.vertex ? 0u : 4u, uint32_t(t.text.size())};
    f.write(reinterpret_cast<const char*>(&t.key), 8);
    f.write(reinterpret_cast<const char*>(stage_size), 8);
    f.write(t.text.c_str(), std::streamsize(t.text.size() + 1));
  }
  return f ? 0 : 1;
}
