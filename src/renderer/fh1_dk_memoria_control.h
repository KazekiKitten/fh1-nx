// FH1-nx: the control memory of a long DkCmdBuf (fh1_dk_lsfg.cpp), kept by us instead of deko3d.
//
// deko3d 0.5.0 loses memory. A command buffer keeps its control commands (compute shaders, bindings, dispatches,
// fences) in 1 KB chunks. dk::detail::CmdBuf::clear, which dkCmdBufClear and dkCmdBufDestroy use, gives back only the
// newest chunk, and the others are never freed. A list that fits in one chunk loses nothing. The frame generation's
// 100 dispatches a frame need about 14 chunks: 22 MB a minute were lost, and the heap was empty after 28 minutes.
//
// So that command buffer is made anew for every frame, and while a Uso is alive on the thread, deko3d's allocations on
// that thread come from this pool. Reiniciar() after the destroy makes every chunk ready for the next frame.

#pragma once

#include <cstddef>
#include <cstdlib>
#include <vector>

namespace fh1::deko {

class MemoriaControl {
 public:
  MemoriaControl() = default;
  MemoriaControl(const MemoriaControl&) = delete;
  MemoriaControl& operator=(const MemoriaControl&) = delete;
  ~MemoriaControl() {
    for (const Trozo& t : trozos_) std::free(t.memoria);
  }

  // Only around the calls that record, make or destroy the command buffer: what else deko3d allocated here would be
  // handed out again.
  class Uso {
   public:
    explicit Uso(MemoriaControl& m) : anterior_(actual_) { actual_ = &m; }
    ~Uso() { actual_ = anterior_; }
    Uso(const Uso&) = delete;
    Uso& operator=(const Uso&) = delete;

   private:
    MemoriaControl* anterior_;
  };

  void Reiniciar() { usados_ = 0; }

  // DkDeviceMaker's cbAlloc and cbFree, without its types. Outside a Uso they do what deko3d's own do.
  static void* Pedir(size_t alineacion, size_t bytes) {
    return actual_ ? actual_->Tomar(alineacion, bytes) : Nueva(alineacion, bytes);
  }
  static void Soltar(void* memoria) {
    if (!actual_ || !actual_->EsMia(memoria)) std::free(memoria);
  }

 private:
  struct Trozo {
    void* memoria = nullptr;
    size_t bytes = 0, alineacion = 0;
  };

  static void* Nueva(size_t alineacion, size_t bytes) {
    return std::aligned_alloc(alineacion, (bytes + alineacion - 1) & ~(alineacion - 1));
  }

  void* Tomar(size_t alineacion, size_t bytes) {
    if (usados_ == trozos_.size()) trozos_.emplace_back();
    Trozo& t = trozos_[usados_];
    if (t.bytes < bytes || t.alineacion < alineacion) {
      std::free(t.memoria);
      t = {Nueva(alineacion, bytes), bytes, alineacion};
      if (!t.memoria) {
        t = {};
        return nullptr;
      }
    }
    ++usados_;
    return t.memoria;
  }

  bool EsMia(const void* memoria) const {
    for (const Trozo& t : trozos_) {
      if (t.memoria == memoria) return true;
    }
    return false;
  }

  static inline thread_local MemoriaControl* actual_ = nullptr;
  std::vector<Trozo> trozos_;
  size_t usados_ = 0;
};

}  // namespace fh1::deko
