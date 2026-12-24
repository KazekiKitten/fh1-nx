// Reads a Switch 2 shader cache with the renderer's own loader and checks that it has every variant of tasks.bin
// (fh1_variants.cpp's list), each one a DKSH container of the right stage.
//
//   g++ -std=c++20 -O2 -D__SWITCH2__ -Isrc/renderer -I<SDK>/thirdparty/xxHash tools/switch2/tests/check_shader_cache.cpp
//       src/renderer/fh1_dk_cache_dksh.cpp -o check_shader_cache
//   check_shader_cache <tasks.bin> <shadercache_dksh_sw2.bin>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fh1_dk_cache_dksh.h"

static std::vector<uint8_t> Read(const char* path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  const auto tasks = Read(argv[1]), file = Read(argv[2]);
  fh1::deko::CacheDksh cache;
  std::string why;
  if (!cache.Cargar(file, why)) {
    std::printf("not loaded: %s\n", why.c_str());
    return 1;
  }
  uint32_t count = 0, missing = 0, wrong = 0;
  if (tasks.size() < 16) return 2;
  std::memcpy(&count, tasks.data() + 8, 4);
  size_t at = 16;
  for (uint32_t i = 0; i < count; ++i) {
    uint64_t key;
    uint32_t stage, bytes;
    if (tasks.size() - at < 16) return std::printf("the task list is cut short\n"), 1;
    std::memcpy(&key, &tasks[at], 8);
    std::memcpy(&stage, &tasks[at + 8], 4);
    std::memcpy(&bytes, &tasks[at + 12], 4);
    if (tasks.size() - at < size_t(16) + bytes + 1) return std::printf("the task list is cut short\n"), 1;
    at += 16 + bytes + 1;
    const std::vector<uint8_t>* const found = cache.Buscar({key, 0, 0});
    if (!found) {
      ++missing;
      continue;
    }
    const std::vector<uint8_t>& dksh = *found;
    // DkshHeader: magic, header size, control size, code size, programs offset, programs. DkshProgramHeader: the type
    // (0 vertex, 1 fragment) first.
    uint32_t h[6], type;
    if (dksh.size() < sizeof(h)) {
      ++wrong;
      continue;
    }
    std::memcpy(h, dksh.data(), sizeof(h));
    if (h[4] > dksh.size() - 4) {
      ++wrong;
      continue;
    }
    std::memcpy(&type, dksh.data() + h[4], 4);
    if (h[0] != 0x48534B44u || h[5] != 1 || size_t(h[2]) + h[3] > dksh.size() || type != (stage ? 1u : 0u)) ++wrong;
  }
  std::printf("%u variants: %u missing, %u wrong\n", count, missing, wrong);
  return missing || wrong;
}
