// The program header Title Update 4 leaves behind: a .xex file's header with its .xexp's header patch applied, as the
// SDK's XexModule::ApplyPatch does. The post-codegen passes read the import records' addresses from it
// (tools/ro_constants.py --xex): TU4 moves them, so the base game's header would let a load of a kernel variable be
// folded into a constant. The output holds the header only.
//
//   tu4_header <base.xex> <patch.xexp> <header out>      (tools/switch/setup_tu4_codegen.py builds and runs it)
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

extern "C" {
#include <mspack.h>
#include <lzx.h>
}

using Bytes = std::vector<uint8_t>;

[[noreturn]] static void Fail(const char* what) {
  std::fprintf(stderr, "tu4_header: %s\n", what);
  std::exit(1);
}
static Bytes Read(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) Fail(path);
  return Bytes(std::istreambuf_iterator<char>(f), {});
}
static uint32_t U32(const Bytes& d, size_t at) {
  if (at + 4 > d.size()) Fail("read past the end");
  return uint32_t(d[at]) << 24 | d[at + 1] << 16 | d[at + 2] << 8 | d[at + 3];
}
static uint32_t U16(const Bytes& d, size_t at) { return U32(d, at) >> 16; }
static uint32_t Optional(const Bytes& xex, uint32_t key) {
  for (uint32_t i = 0; i < U32(xex, 20); ++i)
    if (U32(xex, 24 + 8 * i) == key) return U32(xex, 28 + 8 * i);
  Fail("an optional header is missing");
}

struct Memory {
  uint8_t* data;
  size_t size, at;
};
static int MemRead(mspack_file* f, void* to, int n) {
  auto* m = reinterpret_cast<Memory*>(f);
  if (size_t(n) > m->size - m->at) n = int(m->size - m->at);
  std::memcpy(to, m->data + m->at, n);
  m->at += n;
  return n;
}
static int MemWrite(mspack_file* f, void* from, int n) {
  auto* m = reinterpret_cast<Memory*>(f);
  if (size_t(n) > m->size - m->at) n = int(m->size - m->at);
  std::memcpy(m->data + m->at, from, n);
  m->at += n;
  return n;
}

int main(int argc, char** argv) {
  if (argc != 4) Fail("usage: tu4_header <base.xex> <patch.xexp> <header out>");
  const Bytes base = Read(argv[1]), patch = Read(argv[2]);
  if (U32(base, 0) != 0x58455832 || U32(patch, 0) != 0x58455832) Fail("not a XEX2 file");
  Bytes header(base.begin(), base.begin() + U32(base, 8));
  const uint32_t window = U32(patch, Optional(patch, 0x3FF) + 8);  // the LZX window, from the patch file

  const uint32_t d = Optional(patch, 0x5FF);
  const uint32_t target = U32(patch, d + 0x30), src = U32(patch, d + 0x34), n = U32(patch, d + 0x38),
                 dst = U32(patch, d + 0x3C);
  if (src || !target) Fail("a header patch of a kind not seen in Title Update 4");
  (void)n, (void)dst;
  header.resize(target > header.size() ? target : header.size());

  mspack_system sys{};
  sys.read = MemRead;
  sys.write = MemWrite;
  sys.alloc = [](mspack_system*, size_t bytes) { return std::calloc(bytes, 1); };
  sys.free = std::free;
  sys.copy = [](void* from, void* to, size_t bytes) { std::memcpy(to, from, bytes); };
  int bits = 0;
  while ((1u << bits) < window) ++bits;

  for (uint32_t p = d + 0x4C, end = d + U32(patch, d); p + 12 <= end;) {
    const uint32_t from = U32(patch, p), to = U32(patch, p + 4), size = U16(patch, p + 8), packed = U16(patch, p + 10);
    if (!from && !to && !size && !packed) break;
    if (size_t(from) + size > header.size() || size_t(to) + size > header.size()) Fail("a record outside the header");
    p += 12;
    if (packed == 0) {
      std::memset(&header[to], 0, size);
    } else if (packed == 1) {
      std::memmove(&header[to], &header[from], size);
    } else {
      if (p + packed > end) Fail("a record past the end of the patch");
      Bytes out(size);
      Memory in{const_cast<uint8_t*>(&patch[p]), packed, 0}, to_mem{out.data(), size, 0};
      lzxd_stream* lzx = lzxd_init(&sys, reinterpret_cast<mspack_file*>(&in), reinterpret_cast<mspack_file*>(&to_mem),
                                   bits, 0, 0x8000, size, 0);
      if (!lzx) Fail("lzxd_init");
      std::memcpy(lzx->window + window - size, &header[from], size);
      lzx->ref_data_size = window;
      if (lzxd_decompress(lzx, size) || to_mem.at != size) Fail("the LZX data does not unpack");
      lzxd_free(lzx);
      std::memcpy(&header[to], out.data(), size);
      p += packed;
    }
  }
  header.resize(target);
  if (U32(header, 0) != 0x58455832) Fail("the patched header is not a XEX2 header");
  std::ofstream(argv[3], std::ios::binary).write(reinterpret_cast<char*>(header.data()), header.size());
}
