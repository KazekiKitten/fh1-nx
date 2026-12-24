// FH1-nx: bit-exact test of fh1_publico_nativo.h, the first loop of sub_82E08A00 (the crowd's shadow blobs). The whole
// generated function runs twice on the same random block: once with the generated loop, once with the native one behind
// sub_82441048. Everything it writes outside its dead stack, and every call it makes, has to be the same.
//   publico_test <decoded base image> [cases]
#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "fh1_publico_nativo.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_82E08A00);
extern "C" REX_FUNC(__imp__sub_82DF77A0);
extern "C" REX_FUNC(__imp__sub_823F0E78);
extern "C" REX_FUNC(__imp__sub_82441048);
FH1_IEEE_STUB(sub_82E08A00)
FH1_IEEE_STUB(sub_82DF77A0)
FH1_IEEE_STUB(sub_82441048)
FH1_IEEE_STUB(sub_823F0E78)

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t) { std::abort(); }
}  // namespace rex::runtime

namespace {
constexpr uint32_t kZona = 0x40000000u, kPila = 0x70100000u;
constexpr uint32_t kModelo = kZona, kCaja = kZona + 0x400u, kDatos = kZona + 0x500u, kPartes = kZona + 0x1000u,
                   kVista = kZona + 0x20000u, kMesh = kZona + 0x21000u, kTabla = kZona + 0x22000u,
                   kHuesos = kZona + 0x24000u, kAnim = kZona + 0x40000u, kGente = kZona + 0x60000u,
                   kGrupos = kZona + 0x70000u, kLista = kZona + 0x80000u, kTamano = 0x80000u + 0x50000u;
constexpr uint32_t kUsados = kLista + 0x40000u - 22064u + 15804u;

bool g_nativo = false;
uint32_t g_azar = 0;
std::vector<uint32_t> g_llamadas;

void W32(uint8_t* b, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(b + a, &v, 4);
}
void Wf(uint8_t* b, uint32_t a, float f) { W32(b, a, std::bit_cast<uint32_t>(f)); }
uint32_t R32(const uint8_t* b, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, b + a, 4);
  return __builtin_bswap32(v);
}
void Anotar(PPCContext& ctx, uint8_t* base, uint32_t tipo) {
  for (uint32_t v : {tipo, ctx.r3.u32, uint32_t(ctx.f1.u64), uint32_t(ctx.f1.u64 >> 32)}) g_llamadas.push_back(v);
  if (tipo != 1) for (uint32_t v : {ctx.r4.u32, ctx.r5.u32, ctx.r6.u32}) g_llamadas.push_back(v);
  if (tipo == 2) for (uint32_t k = 0; k < 16; k += 4) g_llamadas.push_back(R32(base, ctx.r4.u32 + k));
}
}  // namespace

extern "C" {
volatile unsigned long long g_rex_flush_flow_checked = 0;
void RexFlushFlowMismatch(int) noexcept { std::abort(); }
REX_FUNC(sub_82441048) {
  if (g_nativo && uint32_t(ctx.lr) == 0x82E08BB0u) return fh1::publico::ClasificarBloque(ctx, base);
  __imp__sub_82441048(ctx, base);
}
REX_FUNC(sub_82DF77A0) { __imp__sub_82DF77A0(ctx, base); }
REX_FUNC(sub_823F0E78) { __imp__sub_823F0E78(ctx, base); }
REX_FUNC(__imp__sub_82462A60) { ctx.r3.u64 = kMesh; }
REX_FUNC(__imp__sub_82A7FDC0) { ctx.r3.u64 = (g_azar = g_azar * 1103515245u + 12345u) >> 17; }
REX_FUNC(__imp__sub_82CFC760) { ctx.r3.u64 = (g_azar = g_azar * 1103515245u + 12345u) >> 9; }
REX_FUNC(__imp__sub_82DFE498) { Anotar(ctx, base, 1); }
REX_FUNC(__imp__sub_82DF79C8) { Anotar(ctx, base, 2); }
REX_FUNC(__imp__sub_82DF7AC0) { Anotar(ctx, base, 3); }
}
void PinyonShiftCrowdStepBegin(PPCRegister&) {}
void PinyonShiftCrowdStepRandom(PPCRegister&) {}
void PinyonShiftCrowdStepLooping(PPCRegister&) {}

int main(int argc, char** argv) {
  const int casos = argc > 2 ? std::atoi(argv[2]) : 20000;
  uint8_t* base = static_cast<uint8_t*>(mmap(nullptr, 0x100000000ull, PROT_READ | PROT_WRITE,
                                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  std::FILE* f = argc > 1 ? std::fopen(argv[1], "rb") : nullptr;
  if (base == MAP_FAILED || f == nullptr || std::fread(base + 0x82000000u, 1, 0x1620000u, f) < 0x1000000u) {
    std::fprintf(stderr, "no decoded base image\n");
    return 2;
  }
  std::fclose(f);

  std::mt19937 g(1234);
  auto real = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(g); };
  auto preparar = [&](uint32_t gente, bool resto) {
    for (uint32_t a = kZona; a < kZona + kTamano; a += 4) W32(base, a, 0);
    const float cx = real(-5000, 5000), cy = real(-50, 300), cz = real(-5000, 5000);
    const float lado = real(5, 120), mx = cx + real(-250, 250), mz = cz + real(-250, 250), my = cy + real(-10, 5);
    base[kModelo + 52] = 1;
    W32(base, kModelo + 4, kCaja);
    W32(base, kModelo + 60, g());
    W32(base, kModelo + 124, kDatos);
    if (resto) W32(base, kModelo + 148, kAnim), W32(base, kModelo + 152, kPartes);
    for (uint32_t d : {kCaja, kDatos}) {
      Wf(base, d, mx), Wf(base, d + 4, my), Wf(base, d + 8, mz);
      Wf(base, d + 16, mx + lado), Wf(base, d + 20, my + real(0, 8)), Wf(base, d + 24, mz + lado);
    }
    // sub_82441048's box: the block's, in its own layout (minimum at +16, maximum at +32).
    Wf(base, kCaja + 16, mx), Wf(base, kCaja + 20, my), Wf(base, kCaja + 24, mz);
    Wf(base, kCaja + 32, mx + lado), Wf(base, kCaja + 36, my + 8), Wf(base, kCaja + 40, mz + lado);
    W32(base, kDatos + 32, gente), W32(base, kDatos + 36, kGente);
    const uint32_t grupos = resto ? g() % 6 : 0;
    W32(base, kDatos + 40, grupos), W32(base, kDatos + 44, kGrupos);
    for (uint32_t a = kGente; a < kGente + gente * 12; a += 4) W32(base, a, g());
    for (uint32_t i = 0; i < gente; ++i) {
      if (g() % 3 == 0) base[kGente + i * 12 + 7] = 0;
      if (g() % 64 == 0) W32(base, kGente + i * 12, g() % 2 ? 0u : 0xFFFFFFFFu);
    }
    for (uint32_t a = kAnim; a < kAnim + 0x10000u; a += 4) W32(base, a, g());
    for (uint32_t i = 0; i < 6; ++i) {  // looping groups: some have no bounds of their own (word 0)
      W32(base, kGrupos + i * 12, g() % 2 ? 0 : kCaja + 16), W32(base, kGrupos + i * 12 + 4, g()), W32(base, kGrupos + i * 12 + 8, g());
      for (uint32_t k = 0; k < 80; k += 4) W32(base, kPartes + i * 80 + k, g());
      for (uint32_t k = 0; k < 12; k += 4) Wf(base, kPartes + i * 80 + k, (k == 0 ? cx : k == 4 ? cy : cz) + real(-60, 60));
    }
    // Six planes round the camera, pointing out, as the game's: a frustum turned by a random angle.
    const float giro = real(-3.2f, 3.2f), abre = real(0.3f, 0.9f), fz = std::sin(giro), fx = std::cos(giro);
    const float planos[6][3] = {{-fz * std::cos(abre) - fx * std::sin(abre), 0, fx * std::cos(abre) - fz * std::sin(abre)},
                                {fz * std::cos(abre) - fx * std::sin(abre), 0, -fx * std::cos(abre) - fz * std::sin(abre)},
                                {-fx * 0.4f, 0.9f, -fz * 0.4f}, {-fx * 0.4f, -0.9f, -fz * 0.4f}, {-fx, 0, -fz}, {fx, 0, fz}};
    for (uint32_t k = 0; k < 6; ++k) {
      const float x = planos[k][0], y = planos[k][1], z = planos[k][2];
      const uint32_t p = kVista + 1728 + k * 16;
      Wf(base, p, x), Wf(base, p + 4, y), Wf(base, p + 8, z);
      Wf(base, p + 12, -(x * cx + y * cy + z * cz) - (k == 5 ? 600.0f : 0.0f));
      if (g() % 16 == 0) Wf(base, p + 4 * (g() % 3), g() % 2 ? 0.0f : -0.0f);
    }
    Wf(base, kVista + 1888, cx), Wf(base, kVista + 1892, cy), Wf(base, kVista + 1896, cz);
    for (uint32_t k = 0; k < 16; k += 4) {
      Wf(base, 0x834ACA60u + k, g() % 4 ? real(-2, 2) : -0.0f), Wf(base, 0x834AD420u + k, g() % 4 ? real(-2, 2) : 0.0f);
    }
    W32(base, kMesh + 184, kTabla), W32(base, kMesh + 300, kHuesos);
    for (uint32_t i = 0; i < 256; ++i) W32(base, kTabla + i * 8 + 4, 1 + g() % 200);
    for (uint32_t i = 0; i < 256; ++i)
      for (uint32_t k = 140; k < 152; k += 4) Wf(base, kHuesos + i * 156 + k, g() % 4 ? real(-1, 1) : 0.0f);
    W32(base, kUsados, g() % 4 == 0 ? 1250 - g() % 40 : g() % 1000);
  };
  auto correr = [&](bool nativo) {
    static PPCContext ctx;
    std::memset(static_cast<void*>(&ctx), 0, sizeof(ctx));
    g_nativo = nativo;
    g_azar = 77;
    ctx.r1.u64 = kPila, ctx.r3.u64 = kModelo, ctx.r4.u64 = kVista, ctx.r7.u64 = kLista;
    ctx.f1.f64 = 0.033;
    __imp__sub_82E08A00(ctx, base);
  };

  std::vector<uint8_t> inicio(kTamano), copia(kTamano);
  uint64_t puestos = 0, llenas = 0, llamadas = 0;
  for (int c = 0; c < casos; ++c) {
    preparar(1 + g() % 140, true);
    const uint32_t antes = R32(base, kUsados);
    std::memcpy(inicio.data(), base + kZona, kTamano);
    // The same garbage under both runs: a stack word only one of them writes would show.
    for (uint32_t a = kPila - 0x1000u; a < kPila; a += 4) W32(base, a, 0x42000000u + (a & 0xFFFu) * 7u);
    g_llamadas.clear();
    correr(false);
    const auto esperadas = g_llamadas;
    std::memcpy(copia.data(), base + kZona, kTamano);
    puestos += R32(base, kUsados) - antes, llenas += R32(base, kUsados) == 1250u, llamadas += esperadas.size();
    std::memcpy(base + kZona, inicio.data(), kTamano);
    for (uint32_t a = kPila - 0x1000u; a < kPila; a += 4) W32(base, a, 0x42000000u + (a & 0xFFFu) * 7u);
    g_llamadas.clear();
    correr(true);
    if (std::memcmp(copia.data(), base + kZona, kTamano) != 0 || g_llamadas != esperadas) {
      std::printf("case %d differs: list %u -> %u, generated %u; calls %zu, generated %zu\n", c, antes,
                  R32(base, kUsados), R32(copia.data(), kUsados - kZona), g_llamadas.size(), esperadas.size());
      for (uint32_t k = 0, vistos = 0; k < kTamano && vistos < 8; k += 4)
        if (R32(copia.data(), k) != R32(base, kZona + k))
          ++vistos, std::printf("  +%05X generated %08X native %08X\n", k, R32(copia.data(), k), R32(base, kZona + k));
      return 1;
    }
  }
  std::printf("%d cases equal: %llu people listed, list full %llu times, %llu words of calls\n", casos,
              static_cast<unsigned long long>(puestos), static_cast<unsigned long long>(llenas),
              static_cast<unsigned long long>(llamadas));
  if (puestos == 0 || llenas == 0 || llamadas == 0) return 1;

  double ns[2] = {};
  uint64_t personas = 0;
  for (int c = 0; c < 400; ++c) {
    preparar(68, false);
    W32(base, kUsados, 0);
    personas += 68 * 50;
    for (int v = 0; v < 2; ++v) {
      const auto t = std::chrono::steady_clock::now();
      for (int r = 0; r < 50; ++r) W32(base, kUsados, 0), correr(v != 0);
      ns[v] += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count();
    }
  }
  std::printf("this PC, a person: generated %.1f ns, native %.1f ns\n", ns[0] / personas, ns[1] / personas);
  return 0;
}
