// FH1-nx installer page: XenosRecomp's translation step alone, for WebAssembly (build_wasm.sh).
//
//   fh1_hlsl <input folder> <output folder> <shader_common.h>
//
// The same scan and translation as XenosRecomp's main.cpp in the Renut build (RENUT_RECOMP): every file of the input
// folder is searched for containers (flags 0x102A11xx, words 0x1C and 0x20 zero, a match skips its size, anything
// else four bytes), one shader per XXH3-64 of the container. For each it writes <vs|ps>_<HASH>.hlsl, the text
// XenosRecomp hands DXC, and one line of index.txt:
//
//   <vs|ps>_<HASH> <bound inputs>
//
// the bound inputs as tools/deko3d_shader_package.py reads them from the shader cache file ("k:usage.index,..." or
// "-"), and the container itself as c/<HASH>.bin (tools/fh1_shader_library.py's input). DXC runs in its own module
// (dxc_web.cpp); a shader the translator rejects is listed in failed.txt.
#include "shader_recompiler.h"

#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <emscripten/emscripten.h>

namespace {

std::vector<uint8_t> ReadAll(const std::filesystem::path& path) {
  std::vector<uint8_t> data;
  FILE* f = std::fopen(path.string().c_str(), "rb");
  if (!f) {
    return data;
  }
  std::fseek(f, 0, SEEK_END);
  const long size = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  data.resize(size > 0 ? size_t(size) : 0);
  if (!data.empty() && std::fread(data.data(), 1, data.size(), f) != data.size()) {
    data.clear();
  }
  std::fclose(f);
  return data;
}

bool WriteAll(const std::filesystem::path& path, const std::string& text) {
  FILE* f = std::fopen(path.string().c_str(), "wb");
  if (!f) {
    return false;
  }
  const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
  return std::fclose(f) == 0 && ok;
}

}  // namespace

extern "C" {

// XXH3-64 of a buffer as 16 upper-case hex digits (the container and package keys), for the page's JavaScript.
EMSCRIPTEN_KEEPALIVE void fh1_xxh3_hex(const uint8_t* data, size_t size, char* out) {
  std::snprintf(out, 17, "%016llX", static_cast<unsigned long long>(XXH3_64bits(data, size)));
}

}  // extern "C"

int main(int argc, char** argv) {
  if (argc < 4) {
    std::printf("usage: fh1_hlsl <input folder> <output folder> <shader_common.h>\n");
    return 1;
  }
  const std::filesystem::path input = argv[1];
  const std::filesystem::path output = argv[2];
  const std::vector<uint8_t> common = ReadAll(argv[3]);
  if (common.empty()) {
    std::printf("cannot read %s\n", argv[3]);
    return 1;
  }
  const std::string_view include(reinterpret_cast<const char*>(common.data()), common.size());
  std::filesystem::create_directories(output / "c");

  // The files stay loaded: each shader points into the file it was first found in, as in main.cpp.
  std::vector<std::vector<uint8_t>> files;
  struct Found {
    const uint8_t* data;
    size_t size;
  };
  std::map<XXH64_hash_t, Found> shaders;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(input)) {
    if (entry.is_directory()) {
      continue;
    }
    std::vector<uint8_t> data = ReadAll(entry.path());
    const size_t size = data.size();
    bool found = false;
    for (size_t i = 0; size > sizeof(ShaderContainer) && i < size - sizeof(ShaderContainer) - 1;) {
      const auto* container = reinterpret_cast<const ShaderContainer*>(data.data() + i);
      const size_t container_size = container->virtualSize + container->physicalSize;
      if ((container->flags & 0xFFFFFF00) == 0x102A1100 && container_size <= size - i && container->field1C == 0 &&
          container->field20 == 0) {
        if (shaders.try_emplace(XXH3_64bits(container, container_size), Found{data.data() + i, container_size}).second) {
          found = true;
        }
        i += container_size;
      } else {
        i += sizeof(uint32_t);
      }
    }
    if (found) {
      files.push_back(std::move(data));
    }
  }

  std::string index, failed;
  size_t done = 0;
  for (const auto& [hash, found] : shaders) {
    ShaderRecompiler recompiler;
    const std::string hex = fmt::format("{:016X}", hash);
    if (!WriteAll(output / "c" / (hex + ".bin"), std::string(reinterpret_cast<const char*>(found.data), found.size))) {
      std::printf("cannot write container %s\n", hex.c_str());
      return 1;
    }
    try {
      recompiler.recompile(found.data, include);
    } catch (const std::exception& error) {
      failed += fmt::format("{} {}\n", hex, error.what());
      continue;
    }
    const std::string stem = (recompiler.isPixelShader ? "ps_" : "vs_") + hex;
    if (!WriteAll(output / (stem + ".hlsl"), recompiler.out)) {
      std::printf("cannot write %s\n", stem.c_str());
      return 1;
    }
    std::string bound;
    for (size_t k = 0; k < recompiler.vertexInputs.size(); ++k) {
      const auto& in = recompiler.vertexInputs[k];
      if (in.flags & 4) {
        bound += fmt::format("{}{}:{}.{}", bound.empty() ? "" : ",", k, in.usage, in.usageIndex);
      }
    }
    index += stem + ' ' + (bound.empty() ? "-" : bound) + '\n';
    if (++done % 250 == 0) {
      std::printf("translated %zu/%zu\n", done, shaders.size());
      std::fflush(stdout);
    }
  }
  if (!WriteAll(output / "index.txt", index) || !WriteAll(output / "failed.txt", failed)) {
    return 1;
  }
  std::printf("translated %zu shaders, %zu rejected\n", done, shaders.size() - done);
  return 0;
}
