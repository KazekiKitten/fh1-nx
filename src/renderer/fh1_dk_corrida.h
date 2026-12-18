// FH1-nx: bounded, warmup-excluded run frame-time window for the exact run p99 report.
//
// Every swap interval is unrounded nanoseconds. The first kCalentamientoNs after the first swap is excluded (startup,
// shader warm-up, title/load) and only the last kVentanaNs are kept, capped at kMaximo entries so memory is bounded
// regardless of run length. Percentiles are nearest-rank at ceil(q * N) on the kept durations, replicating the
// acceptance measurement over a 600 s drive.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fh1::nativo {

struct ResumenCuadros {
  size_t n = 0;
  uint64_t suma_ns = 0;
  uint64_t max_ns = 0;
  uint64_t primero_fin_ns = 0;
  uint64_t ultimo_fin_ns = 0;
  double p50_ms = 0.0, p95_ms = 0.0, p99_ms = 0.0;
};

class VentanaCuadros {
 public:
  static constexpr uint64_t kCalentamientoNs = 30'000'000'000ull;  // 30 s after the first swap
  static constexpr uint64_t kVentanaNs = 600'000'000'000ull;       // last 600 s
  static constexpr size_t kMaximo = 65536;                          // ~600 s at 109 FPS; bounds memory

  // Adds one swap interval ending at fin_ns. Returns false while in warmup or for invalid input (nothing kept).
  bool Anotar(uint64_t ns, uint64_t fin_ns, uint64_t primer_swap_ns) {
    if (ns == 0 || fin_ns < primer_swap_ns || fin_ns - primer_swap_ns < kCalentamientoNs) {
      return false;
    }
    if (buf_.empty()) {
      buf_.resize(kMaximo);
    }
    const uint64_t corte = fin_ns > kVentanaNs ? fin_ns - kVentanaNs : 0;
    while (cuenta_ && (buf_[inicio_].fin_ns < corte || cuenta_ == kMaximo)) {
      suma_ -= buf_[inicio_].ns;
      inicio_ = (inicio_ + 1) % kMaximo;
      --cuenta_;
    }
    const size_t idx = (inicio_ + cuenta_) % kMaximo;
    buf_[idx] = {ns, fin_ns};
    suma_ += ns;
    ++cuenta_;
    return true;
  }

  bool Vacia() const { return cuenta_ == 0; }
  size_t Cuenta() const { return cuenta_; }
  uint64_t SumaNs() const { return suma_; }

  // Fills out with the kept durations; nearest-rank at ceil(q * N) using unrounded ns.
  void Resumen(ResumenCuadros& out) {
    out = {};
    if (!cuenta_) {
      return;
    }
    orden_.clear();
    orden_.reserve(cuenta_);
    uint64_t max_ns = 0;
    for (size_t k = 0; k < cuenta_; ++k) {
      const uint64_t ns = buf_[(inicio_ + k) % kMaximo].ns;
      orden_.push_back(ns);
      max_ns = std::max(max_ns, ns);
    }
    const size_t n = orden_.size();
    const auto p = [&](double q) {
      const size_t rango = std::clamp<size_t>(size_t(std::ceil(q * double(n))), 1, n) - 1;
      std::nth_element(orden_.begin(), orden_.begin() + ptrdiff_t(rango), orden_.end());
      return double(orden_[rango]) / 1e6;
    };
    out.n = n;
    out.suma_ns = suma_;
    out.max_ns = max_ns;
    out.primero_fin_ns = buf_[inicio_].fin_ns;
    out.ultimo_fin_ns = buf_[(inicio_ + cuenta_ - 1) % kMaximo].fin_ns;
    out.p99_ms = p(0.99);
    out.p95_ms = p(0.95);
    out.p50_ms = p(0.50);
  }

 private:
  struct Cuadro {
    uint64_t ns = 0;
    uint64_t fin_ns = 0;
  };
  std::vector<Cuadro> buf_;
  std::vector<uint64_t> orden_;
  size_t inicio_ = 0, cuenta_ = 0;
  uint64_t suma_ = 0;
};

}  // namespace fh1::nativo
