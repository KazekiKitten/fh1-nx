// FH1-nx: host unit tests for Wave 3 optimizations (dirty-group state bitmask,
// early pass-boundary partial submits, immutable texture/geometry backoff & jitter,
// and lost-wakeup-free SleepIdle/WakeRenderIdle concurrency protocol).

#include "renderer/fh1_dk_estado_sucio.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace {

using namespace fh1::nativo;

int g_fallos = 0;

void Comprobar(bool ok, const char* expr, int linea) {
  if (!ok) {
    std::fprintf(stderr, "FAIL wave3_test.cpp:%d: %s\n", linea, expr);
    ++g_fallos;
  }
}

#define CHECK(expr) Comprobar((expr), #expr, __LINE__)

void TestEstadoSucio() {
  // Out-of-range registers must return 0.
  CHECK(MascaraEstadoRegistro(0x0000u) == 0u);
  CHECK(MascaraEstadoRegistro(0x1FFFu) == 0u);
  CHECK(MascaraEstadoRegistro(0x2400u) == 0u);
  CHECK(MascaraEstadoRegistro(0x4000u) == 0u);
  CHECK(MascaraEstadoRegistro(0xFFFFFFFFu) == 0u);

  // Per-draw VGT / SQ / non-state registers in [0x2000, 0x23FF] MUST return 0
  // (especially must NEVER set kEstadoSucioEncuadre).
  const uint32_t no_estado[] = {
      0x2006u, 0x2007u, 0x2100u, 0x2101u, 0x2102u, 0x2103u,
      0x2180u, 0x2181u, 0x2182u, 0x21FAu, 0x21FBu, 0x21FCu, 0x2207u,
      0x2300u, 0x2301u, 0x23FFu,
  };
  for (uint32_t reg : no_estado) {
    CHECK(MascaraEstadoRegistro(reg) == 0u);
  }

  // Exact single-group registers.
  CHECK(MascaraEstadoRegistro(0x2000u) == kEstadoSucioDestinos);  // RB_SURFACE_INFO
  CHECK(MascaraEstadoRegistro(0x2001u) == kEstadoSucioDestinos);  // RB_COLOR_INFO
  CHECK(MascaraEstadoRegistro(0x2003u) == kEstadoSucioDestinos);  // RB_COLOR1_INFO
  CHECK(MascaraEstadoRegistro(0x2004u) == kEstadoSucioDestinos);  // RB_COLOR2_INFO
  CHECK(MascaraEstadoRegistro(0x2005u) == kEstadoSucioDestinos);  // RB_COLOR3_INFO
  CHECK(MascaraEstadoRegistro(0x2002u) == (kEstadoSucioRaster | kEstadoSucioDestinos));  // RB_DEPTH_INFO
  for (uint32_t reg = 0x2380u; reg <= 0x2383u; ++reg) {
    CHECK(MascaraEstadoRegistro(reg) == kEstadoSucioRaster);  // PA_SU_POLY_OFFSET_*
  }

  CHECK(MascaraEstadoRegistro(0x2104u) == (kEstadoSucioMezcla | kEstadoSucioDestinos));  // RB_COLOR_MASK
  CHECK(MascaraEstadoRegistro(0x2201u) == kEstadoSucioMezcla);  // RB_BLENDCONTROL0
  CHECK(MascaraEstadoRegistro(0x2208u) == (kEstadoSucioMezcla | kEstadoSucioDestinos));  // RB_MODECONTROL
  CHECK(MascaraEstadoRegistro(0x2209u) == kEstadoSucioMezcla);  // RB_BLENDCONTROL1
  CHECK(MascaraEstadoRegistro(0x220Au) == kEstadoSucioMezcla);  // RB_BLENDCONTROL2
  CHECK(MascaraEstadoRegistro(0x220Bu) == kEstadoSucioMezcla);  // RB_BLENDCONTROL3

  for (uint32_t reg = 0x2105u; reg <= 0x2108u; ++reg) {
    CHECK(MascaraEstadoRegistro(reg) == kEstadoSucioMezclaConst);  // RB_BLEND_RED..ALPHA
  }

  CHECK(MascaraEstadoRegistro(0x210Cu) == kEstadoSucioProfundidad);  // RB_STENCILREFMASK_BF
  CHECK(MascaraEstadoRegistro(0x210Du) == kEstadoSucioProfundidad);  // RB_STENCILREFMASK
  CHECK(MascaraEstadoRegistro(0x2200u) == (kEstadoSucioProfundidad | kEstadoSucioDestinos));  // RB_DEPTHCONTROL

  CHECK(MascaraEstadoRegistro(0x210Eu) == kEstadoSucioAlfa);  // RB_ALPHA_REF
  CHECK(MascaraEstadoRegistro(0x2202u) == kEstadoSucioAlfa);  // RB_COLORCONTROL

  CHECK(MascaraEstadoRegistro(0x200Eu) == kEstadoSucioEncuadre);  // PA_SC_SCREEN_SCISSOR_TL
  CHECK(MascaraEstadoRegistro(0x200Fu) == kEstadoSucioEncuadre);  // PA_SC_SCREEN_SCISSOR_BR
  CHECK(MascaraEstadoRegistro(0x2080u) == kEstadoSucioEncuadre);  // PA_SC_WINDOW_OFFSET
  CHECK(MascaraEstadoRegistro(0x2081u) == kEstadoSucioEncuadre);  // PA_SC_WINDOW_SCISSOR_TL
  CHECK(MascaraEstadoRegistro(0x2082u) == kEstadoSucioEncuadre);  // PA_SC_WINDOW_SCISSOR_BR
  for (uint32_t reg = 0x210Fu; reg <= 0x2114u; ++reg) {
    CHECK(MascaraEstadoRegistro(reg) == kEstadoSucioEncuadre);  // PA_CL_VPORT_*
  }
  CHECK(MascaraEstadoRegistro(0x2206u) == kEstadoSucioEncuadre);  // PA_CL_VTE_CNTL
  CHECK(MascaraEstadoRegistro(0x2302u) == kEstadoSucioEncuadre);  // PA_SU_VTX_CNTL

  // Dual-group registers.
  CHECK(MascaraEstadoRegistro(0x2204u) == (kEstadoSucioRaster | kEstadoSucioEncuadre));  // PA_CL_CLIP_CNTL
  CHECK(MascaraEstadoRegistro(0x2205u) == (kEstadoSucioRaster | kEstadoSucioEncuadre));  // PA_SU_SC_MODE_CNTL

  // Range classification.
  CHECK(MascaraEstadoRango(0x2205u, 0x2204u) == 0u);  // inverted range
  CHECK(MascaraEstadoRango(0x0000u, 0x1FFFu) == 0u);  // below window
  CHECK(MascaraEstadoRango(0x2400u, 0x5000u) == 0u);  // above window
  CHECK(MascaraEstadoRango(0x21FAu, 0x21FCu) == 0u);  // draw initiator run
  CHECK(MascaraEstadoRango(0x2104u, 0x2108u) == (kEstadoSucioMezcla | kEstadoSucioMezclaConst | kEstadoSucioDestinos));
  CHECK(MascaraEstadoRango(0x210Cu, 0x2114u) == (kEstadoSucioProfundidad | kEstadoSucioAlfa | kEstadoSucioEncuadre));
  CHECK(MascaraEstadoRango(0x1FF0u, 0x200Fu) == (kEstadoSucioRaster | kEstadoSucioEncuadre | kEstadoSucioDestinos));
  CHECK(MascaraEstadoRango(0x2000u, 0x2005u) == (kEstadoSucioRaster | kEstadoSucioDestinos));
  CHECK(MascaraEstadoRango(0x2000u, 0x23FFu) == kEstadoSucioTodo);
  CHECK(MascaraEstadoRango(0x0000u, 0xFFFFu) == kEstadoSucioTodo);
}

void TestEnvioParcial() {
  // Disabled when cada == 0.
  CHECK(!DebeEnviarParcial(0, true, 0, 500, true));
  CHECK(!DebeEnviarParcial(5000, true, 0, 500, true));
  CHECK(!DebeEnviarParcial(5000, false, 0, 500, false));

  // First kick (cada = 1500, primero = 500): early kick ONLY on pass boundary.
  CHECK(!DebeEnviarParcial(499, true, 1500, 500, true));
  CHECK(DebeEnviarParcial(500, true, 1500, 500, true));
  CHECK(!DebeEnviarParcial(500, false, 1500, 500, true));
  CHECK(!DebeEnviarParcial(1500, false, 1500, 500, true));
  CHECK(!DebeEnviarParcial(2999, false, 1500, 500, true));
  CHECK(DebeEnviarParcial(3000, false, 1500, 500, true));  // hard cap cada * 2

  // Subsequent kicks (es_primero = false): wait for cada on pass boundary or cada * 2 hard cap.
  CHECK(!DebeEnviarParcial(500, true, 1500, 500, false));
  CHECK(!DebeEnviarParcial(1499, true, 1500, 500, false));
  CHECK(DebeEnviarParcial(1500, true, 1500, 500, false));
  CHECK(!DebeEnviarParcial(1500, false, 1500, 500, false));
  CHECK(DebeEnviarParcial(3000, false, 1500, 500, false));

  // primero == 0 or primero >= cada disables early kick cleanly.
  CHECK(!DebeEnviarParcial(500, true, 1500, 0, true));
  CHECK(DebeEnviarParcial(1500, true, 1500, 0, true));
  CHECK(!DebeEnviarParcial(1499, true, 1500, 2000, true));
  CHECK(DebeEnviarParcial(1500, true, 1500, 2000, true));
}

void TestBackoffTexturas() {
  uint32_t jitter = 99;
  const uint64_t clave = 0x123456789ABCDE80ull;  // (clave >> 7) & 15 == 0xD (13), & 7 == 5

  // Proven-immutable large BC after 6 stable checks reaches 64 with 0..15 jitter.
  uint32_t iv = 1;
  for (uint8_t s = 1; s <= 5; ++s) {
    iv = SiguienteIntervaloTextura(iv, false, true, s, 64, clave, jitter);
  }
  CHECK(iv == 32u);
  CHECK(jitter == 5u);  // capped at 32 before 6 consecutive stable checks

  iv = SiguienteIntervaloTextura(iv, false, true, 6, 64, clave, jitter);
  CHECK(iv == 64u);
  CHECK(jitter == 13u);  // reaches 64 with wider 0..15 jitter

  // Dynamic texture stays capped at 32 with 0..7 jitter even with estables_seguidas >= 6.
  iv = SiguienteIntervaloTextura(32, true, true, 10, 64, clave, jitter);
  CHECK(iv == 32u);
  CHECK(jitter == 5u);

  // Small / uncompressed texture stays capped at 32 with 0..7 jitter.
  iv = SiguienteIntervaloTextura(32, false, false, 10, 64, clave, jitter);
  CHECK(iv == 32u);
  CHECK(jitter == 5u);

  // Below ceiling: jitter is 0.
  iv = SiguienteIntervaloTextura(4, false, true, 10, 64, clave, jitter);
  CHECK(iv == 8u);
  CHECK(jitter == 0u);

  // Custom low cap (1 or 16).
  iv = SiguienteIntervaloTextura(1, false, true, 10, 1, clave, jitter);
  CHECK(iv == 1u);
  CHECK(jitter == 0u);

  iv = SiguienteIntervaloTextura(8, false, true, 10, 16, clave, jitter);
  CHECK(iv == 16u);
  CHECK(jitter == 0u);
}

void TestBackoffGeometria() {
  uint32_t jitter = 99;
  const uint64_t clave = 0xDEADBEEF00000380ull;  // (clave >> 7) & 7 == 7, & 3 == 3

  // intervalo_max == 1: trust nothing.
  CHECK(SiguienteIntervaloGeometria(1, 0, 1, clave, jitter) == 1u);
  CHECK(jitter == 0u);

  // Immutable range (cambios_totales == 0), intervalo_max == 16: doubles 1->2->4->8->16.
  uint32_t iv = 1;
  iv = SiguienteIntervaloGeometria(iv, 0, 16, clave, jitter);
  CHECK(iv == 2u && jitter == 0u);
  iv = SiguienteIntervaloGeometria(iv, 0, 16, clave, jitter);
  CHECK(iv == 4u && jitter == 0u);
  iv = SiguienteIntervaloGeometria(iv, 0, 16, clave, jitter);
  CHECK(iv == 8u && jitter == 0u);
  iv = SiguienteIntervaloGeometria(iv, 0, 16, clave, jitter);
  CHECK(iv == 16u && jitter == 7u);

  // Verify jitter distributes across all 8 buckets for distinct keys.
  uint32_t seen_mask = 0;
  for (uint64_t i = 0; i < 8; ++i) {
    uint32_t j = 0;
    const uint32_t res = SiguienteIntervaloGeometria(16, 0, 16, i << 7, j);
    CHECK(res == 16u && j == uint32_t(i));
    seen_mask |= (1u << j);
  }
  CHECK(seen_mask == 0xFFu);

  // Previously mutated range (cambios_totales > 0) capped at 4 with 0..3 jitter.
  iv = 1;
  iv = SiguienteIntervaloGeometria(iv, 1, 16, clave, jitter);
  CHECK(iv == 2u && jitter == 0u);
  iv = SiguienteIntervaloGeometria(iv, 1, 16, clave, jitter);
  CHECK(iv == 4u && jitter == 3u);
  iv = SiguienteIntervaloGeometria(iv, 5, 16, clave, jitter);
  CHECK(iv == 4u && jitter == 3u);

  // intervalo_max == 2 -> ceiling 2 with 0..1 jitter.
  iv = SiguienteIntervaloGeometria(1, 0, 2, 1ull << 7, jitter);
  CHECK(iv == 2u && jitter == 1u);
}

// Mirrors the exact seq_cst epoch + waiter-count + condition_variable protocol in
// app/pinyon/src/guest_native/title_waits.cpp (SleepIdle / WakeRenderIdle).
struct RenderWakeProtocol {
  std::mutex mtx;
  std::condition_variable cv;
  std::atomic<uint64_t> epoch{0};
  std::atomic<uint32_t> waiters{0};
  std::atomic<bool>* aviso_listo = nullptr;

  void Wake() {
    epoch.fetch_add(1, std::memory_order_seq_cst);
    if (waiters.load(std::memory_order_seq_cst) != 0) {
      {
        std::lock_guard<std::mutex> lk(mtx);
      }
      cv.notify_all();
    }
  }

  // Returns true if woken by Wake(), false if timed out.
  bool SleepUntilWakeOrTimeout(std::chrono::microseconds timeout) {
    const uint64_t seen = epoch.load(std::memory_order_seq_cst);
    waiters.fetch_add(1, std::memory_order_seq_cst);
    bool woken = false;
    if (epoch.load(std::memory_order_seq_cst) != seen) {
      woken = true;
    } else {
      // Test-only handshake: signal readiness only once the waiter is registered
      // (waiters incremented, epoch re-checked), so the producer cannot race ahead
      // of registration and turn the test into a harness-side lost wakeup.
      if (aviso_listo) {
        aviso_listo->store(true, std::memory_order_release);
      }
      std::unique_lock<std::mutex> lk(mtx);
      woken = cv.wait_for(lk, timeout, [&] {
        return epoch.load(std::memory_order_seq_cst) != seen;
      });
    }
    waiters.fetch_sub(1, std::memory_order_relaxed);
    return woken;
  }
};

void TestRenderIdleWakeProtocol() {
  RenderWakeProtocol proto;

  // Fast-path wake with zero waiters increments epoch without blocking.
  proto.Wake();
  CHECK(proto.epoch.load() == 1u);
  CHECK(proto.waiters.load() == 0u);

  // Stress test: 2000 rapid producer/consumer wakes with 50 ms fallback timeout.
  // Any lost wakeup would stall 50 ms and trigger a timeout failure.
  constexpr int kRounds = 2000;
  std::atomic<bool> ready{false};
  proto.aviso_listo = &ready;
  std::atomic<int> woken_count{0};
  std::atomic<int> timeout_count{0};

  std::thread sleeper([&] {
    for (int i = 0; i < kRounds; ++i) {
      if (proto.SleepUntilWakeOrTimeout(std::chrono::milliseconds(50))) {
        woken_count.fetch_add(1, std::memory_order_relaxed);
      } else {
        timeout_count.fetch_add(1, std::memory_order_relaxed);
      }
    }
  });

  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kRounds; ++i) {
    while (!ready.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    ready.store(false, std::memory_order_relaxed);
    proto.Wake();
  }
  sleeper.join();
  proto.aviso_listo = nullptr;
  const auto elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

  CHECK(woken_count.load() == kRounds);
  CHECK(timeout_count.load() == 0);
  CHECK(proto.waiters.load() == 0u);
  CHECK(elapsed_ms < 2000);  // 2000 wakes should finish in a few ms, never anywhere near 2s
}

}  // namespace

int main() {
  TestEstadoSucio();
  TestEnvioParcial();
  TestBackoffTexturas();
  TestBackoffGeometria();
  TestRenderIdleWakeProtocol();
  if (g_fallos) {
    std::fprintf(stderr, "wave3_test: %d failures\n", g_fallos);
    return 1;
  }
  std::printf("wave3_test: PASS\n");
  return 0;
}
