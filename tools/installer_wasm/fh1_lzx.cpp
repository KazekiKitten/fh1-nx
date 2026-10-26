// FH1-nx installer page: LZX decompression for WebAssembly (build_wasm.sh), with libmspack's lzxd and the parameters
// of the ReXGlue runtime (src/system/lzx.cpp, lzx_decompress): the executable's image (default.xex) and the XMem
// members of the track archives (method 21, Pinyon Shift's fh1_archive.cpp), both as one LZX stream.
//
//   fh1_lzx(input, input size, output, output size, window bits) -> 0 when exactly `output size` bytes came out
#include <algorithm>
#include <cstdlib>
#include <cstring>

#include <emscripten/emscripten.h>

extern "C" {
#include <lzx.h>
#include <mspack.h>
}

namespace {

// A memory buffer as an mspack file: reads from the input, writes into the output, never past either.
struct Buffer {
  unsigned char* data;
  size_t size;
  size_t at;
};

mspack_file* Open(mspack_system*, const char*, int) {
  return nullptr;
}

void Close(mspack_file*) {}

int Read(mspack_file* file, void* to, int bytes) {
  auto* b = reinterpret_cast<Buffer*>(file);
  const size_t n = bytes < 0 ? 0 : std::min(size_t(bytes), b->size - b->at);
  std::memcpy(to, b->data + b->at, n);
  b->at += n;
  return int(n);
}

int Write(mspack_file* file, void* from, int bytes) {
  auto* b = reinterpret_cast<Buffer*>(file);
  if (bytes < 0 || size_t(bytes) > b->size - b->at) {
    return -1;
  }
  std::memcpy(b->data + b->at, from, size_t(bytes));
  b->at += size_t(bytes);
  return bytes;
}

int Seek(mspack_file*, off_t, int) {
  return -1;
}

off_t Tell(mspack_file* file) {
  return off_t(reinterpret_cast<Buffer*>(file)->at);
}

void Message(mspack_file*, const char*, ...) {}

void* Alloc(mspack_system*, size_t bytes) {
  return std::malloc(bytes);
}

void Free(void* p) {
  std::free(p);
}

void Copy(void* from, void* to, size_t bytes) {
  std::memmove(to, from, bytes);
}

mspack_system g_system = {Open, Close, Read, Write, Seek, Tell, Message, Alloc, Free, Copy, nullptr};

}  // namespace

extern "C" EMSCRIPTEN_KEEPALIVE int fh1_lzx(unsigned char* input, size_t input_size, unsigned char* output,
                                            size_t output_size, int window_bits) {
  if (window_bits < 15 || window_bits > 21) {
    return -1;
  }
  Buffer in{input, input_size, 0};
  Buffer out{output, output_size, 0};
  lzxd_stream* stream = lzxd_init(&g_system, reinterpret_cast<mspack_file*>(&in), reinterpret_cast<mspack_file*>(&out),
                                  window_bits, 0, 0x8000, off_t(output_size), 0);
  if (!stream) {
    return -2;
  }
  // lzxd allocates its window without clearing it, and XMem streams read the window before writing all of it: on the
  // PC each member decodes in a new process, whose fresh pages are zero. A reused heap is not, so clear it here.
  std::memset(stream->window, 0, stream->window_size);
  const int status = lzxd_decompress(stream, off_t(output_size));
  lzxd_free(stream);
  return status != MSPACK_ERR_OK ? status : (out.at == output_size ? 0 : -3);
}
