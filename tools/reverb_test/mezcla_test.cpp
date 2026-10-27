// FH1-nx: host test of FMOD's hand-written mixing kernels (app/src/fh1_mezcla_nativo.h) against the generated copies
// of sub_82F496F8, sub_83000278 and sub_83000350, extracted by extract.py (run.sh).
//
// Random cases in a 4 GB guest space: lengths 0-300 (blocks and tails), misaligned pointers (the copies' vector
// accesses round down to 16 bytes), overlapping buffers (x = y as FMOD calls the IIR, in-place output, src = dst),
// IIR masks of whole lanes or random bits, gains that are not floats (the tails use the caller's double). Each case
// runs the copy, then the native on the same memory, and compares the whole arena word for word (two NaNs equal).

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "stubs.h"
#include "fh1_mezcla_nativo.h"

extern "C" REX_FUNC(__imp__sub_82F496F8);
extern "C" REX_FUNC(__imp__sub_83000278);
extern "C" REX_FUNC(__imp__sub_83000350);
extern "C" REX_FUNC(__imp__sub_82FCD580);
FH1_IEEE_STUB(sub_82FCD580)
FH1_IEEE_STUB(sub_82F496F8)
FH1_IEEE_STUB(sub_83000278)
FH1_IEEE_STUB(sub_83000350)

namespace {

using fh1::cpu::E32;
using fh1::cpu::Ef;

constexpr uint32_t kArena = 0x40000000, kTamArena = 0x10000;  // every buffer of a case lives in these 64 KB
constexpr uint32_t kPila = 0x70100000;

uint8_t* g_base;
fh1::cpu::MemGuest g_mem;
std::mt19937 rng(777);
float Uni(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
uint32_t Ent(uint32_t n) { return n ? uint32_t(rng() % n) : 0; }
bool Moneda() { return rng() & 1; }

// A 4-byte-aligned spot in the arena, 16-aligned more often than not.
uint32_t Sitio(uint32_t tam) {
  uint32_t a = kArena + 0x100 + Ent(kTamArena - tam - 0x200);
  a &= Ent(3) ? ~0xFu : ~0x3u;
  return a;
}

void Llenar() {
  for (uint32_t k = 0; k < kTamArena; k += 4) Ef(g_mem, kArena + k, Uni(-1.0f, 1.0f));
}

void Contexto(PPCContext& ctx) {
  std::memset(&ctx, 0, sizeof(ctx));
  ctx.r1.u64 = kPila;
  ctx.lr = 0x82FAE000;
}

struct Resultado {
  int casos = 0, fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  uint64_t unidades = 0;
};

template <typename Copia, typename Nativo>
void Caso(const char* nombre, const PPCContext& entrada, Copia copia, Nativo nativo, uint64_t unidades, Resultado& r,
          uint32_t extra = 0) {
  std::vector<uint8_t> antes(g_base + kArena, g_base + kArena + kTamArena), tras_copia;
  const uint32_t extra_antes = extra ? fh1::cpu::L32(g_mem, extra) : 0;
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  *ctx = entrada;
  auto t0 = std::chrono::steady_clock::now();
  copia(*ctx, g_base);
  r.ns_copia += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
  tras_copia.assign(g_base + kArena, g_base + kArena + kTamArena);
  const uint32_t extra_copia = extra ? fh1::cpu::L32(g_mem, extra) : 0;
  const uint64_t r3_copia = ctx->r3.u64;
  std::memcpy(g_base + kArena, antes.data(), kTamArena);
  if (extra) E32(g_mem, extra, extra_antes);
  *ctx = entrada;
  t0 = std::chrono::steady_clock::now();
  nativo(*ctx, g_base);
  r.ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
  r.unidades += unidades;
  ++r.casos;
  if (extra && fh1::cpu::L32(g_mem, extra) != extra_copia) {
    std::printf("%s case %d: guest %08X copy %08X native %08X\n", nombre, r.casos, extra, extra_copia,
                fh1::cpu::L32(g_mem, extra));
    ++r.fallos;
  }
  if (extra && ctx->r3.u64 != r3_copia) {
    std::printf("%s case %d: r3 copy %llX native %llX\n", nombre, r.casos, (unsigned long long)r3_copia,
                (unsigned long long)ctx->r3.u64);
    ++r.fallos;
  }
  for (uint32_t k = 0; k < kTamArena; k += 4) {
    uint32_t x, y;
    std::memcpy(&x, tras_copia.data() + k, 4);
    std::memcpy(&y, g_base + kArena + k, 4);
    if (x == y) continue;
    x = __builtin_bswap32(x);
    y = __builtin_bswap32(y);
    const bool nx = (x & 0x7F800000u) == 0x7F800000u && (x & 0x7FFFFFu);
    const bool ny = (y & 0x7F800000u) == 0x7F800000u && (y & 0x7FFFFFu);
    if (nx && ny) continue;
    std::printf("%s case %d: guest %08X copy %08X native %08X (r3 %08X r4 %08X r5 %08X r6 %08X r7 %08X r8 %08X "
                "r9 %08X)\n",
                nombre, r.casos, kArena + k, x, y, entrada.r3.u32, entrada.r4.u32, entrada.r5.u32, entrada.r6.u32,
                entrada.r7.u32, entrada.r8.u32, entrada.r9.u32);
    ++r.fallos;
    break;
  }
  std::free(ctx);
}

void Informe(const char* nombre, const Resultado& r, const char* unidad) {
  std::printf("%s: %d cases, %d differing; host time a %s: copy %.2f ns, native %.2f ns (x%.2f)\n", nombre, r.casos,
              r.fallos, unidad, r.ns_copia / r.unidades, r.ns_nativo / r.unidades, r.ns_copia / r.ns_nativo);
}

}  // namespace

int main(int argc, char** argv) {
  const int casos = argc > 1 ? std::atoi(argv[1]) : 20000;
  void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) return 1;
  g_base = static_cast<uint8_t*>(p);
  g_mem = {g_base};
  alignas(64) static PPCContext ctx;
  Resultado iir, mono, estereo, biquad;
  for (int c = 0; c < casos; ++c) {
    // The IIR.
    {
      Llenar();
      Contexto(ctx);
      const uint32_t n = Ent(5) == 0 ? Ent(5) : Ent(300);
      const uint32_t bytes = 16 * (n / 4 + 2) + 16;
      const uint32_t a = Sitio(176), b = Sitio(176);
      for (uint32_t blk : {a, b}) {
        for (uint32_t k = 0; k < 4; ++k) {
          const uint32_t m = Ent(4) == 0 ? uint32_t(rng()) : (Moneda() ? 0xFFFFFFFFu : 0u);
          E32(g_mem, ((blk + 48) & ~0xFu) + 4 * k, m);
        }
        for (uint32_t k = 64; k < 160; k += 4) Ef(g_mem, blk + k, Uni(-0.6f, 0.6f));
      }
      const uint32_t y = Sitio(bytes), x = Moneda() ? y : Sitio(bytes);
      const uint32_t out = Ent(4) == 0 ? y : Sitio(bytes), out2 = Ent(4) == 0 ? x : Sitio(bytes);
      ctx.r3.u64 = n;
      ctx.r4.u64 = y;
      ctx.r5.u64 = x;
      ctx.r6.u64 = out;
      ctx.r7.u64 = out2;
      ctx.r8.u64 = a;
      ctx.r9.u64 = b;
      if (fh1::mezcla::IirPuede(ctx)) Caso("sub_82F496F8", ctx, __imp__sub_82F496F8, fh1::mezcla::Iir, n, iir);
    }
    // The mixes.
    for (int estereo_ = 0; estereo_ < 2; ++estereo_) {
      Llenar();
      Contexto(ctx);
      const uint32_t n = Ent(5) == 0 ? Ent(9) : Ent(300);
      const uint32_t dst = Sitio(8 * n + 32), src = Ent(5) == 0 ? dst : Sitio(8 * n + 32);
      ctx.r3.u64 = src;
      ctx.r4.u64 = dst;
      ctx.r5.u64 = n;
      ctx.f1.f64 = Moneda() ? double(Uni(-2.0f, 2.0f)) : std::uniform_real_distribution<double>(-2, 2)(rng);
      ctx.f2.f64 = Moneda() ? double(Uni(-2.0f, 2.0f)) : std::uniform_real_distribution<double>(-2, 2)(rng);
      if (estereo_) {
        Caso("sub_83000350", ctx, __imp__sub_83000350, fh1::mezcla::Mezclar<true>, n, estereo);
      } else {
        Caso("sub_83000278", ctx, __imp__sub_83000278, fh1::mezcla::Mezclar<false>, n, mono);
      }
    }
    // The biquad: 1, 2 or other channel counts, masks with channels off, in place or not.
    {
      Llenar();
      Contexto(ctx);
      static const int32_t kCanales[] = {1, 1, 2, 2, 2, 3, 4, 5, 6, 8, 0};
      const int32_t canales = kCanales[Ent(11)];
      const uint32_t marcos = Ent(5) == 0 ? Ent(6) : Ent(200);
      const uint32_t bytes = marcos * uint32_t(canales > 0 ? canales : 0) * 4 + 16;
      const uint32_t s = Sitio(640) & ~0xFu;
      const uint32_t mascara = Ent(3) ? 0xFFFF : (rng() & 0xFFFF);
      E32(g_mem, s + 36, (mascara << 16) | (rng() & 0xFFFF));
      const float a0 = Uni(0.8f, 1.2f);
      Ef(g_mem, s + 588, a0);
      for (uint32_t o = 592; o <= 608; o += 4) Ef(g_mem, s + o, Uni(-0.45f, 0.45f));
      Ef(g_mem, fh1::mezcla::kDesnormal, Moneda() ? 1e-15f : -1e-15f);
      const uint32_t in = Sitio(bytes), out = Ent(3) == 0 ? in : Sitio(bytes);
      ctx.r3.u64 = s;
      ctx.r4.u64 = in;
      ctx.r5.u64 = out;
      ctx.r6.u64 = marcos;
      ctx.r7.s64 = canales;
      if (fh1::mezcla::BiquadPuede(ctx, g_base)) {
        Caso("sub_82FCD580", ctx, __imp__sub_82FCD580, fh1::mezcla::Biquad_, marcos, biquad,
             fh1::mezcla::kDesnormal);
      }
    }
    if (iir.fallos + mono.fallos + estereo.fallos + biquad.fallos >= 10) break;
  }
  Informe("sub_82F496F8 (IIR)", iir, "sample");
  Informe("sub_83000278 (mono mix)", mono, "frame");
  Informe("sub_83000350 (stereo mix)", estereo, "frame");
  Informe("sub_82FCD580 (biquad)", biquad, "frame");
  return iir.fallos + mono.fallos + estereo.fallos + biquad.fallos ? 1 : 0;
}
