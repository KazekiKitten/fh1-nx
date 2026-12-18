// FH1-nx: host test of the hand-written SFX reverb (app/src/fh1_reverb_nativo.h) against the generated copy of
// sub_8300D580 (and its callee sub_8300C100), extracted from the generated tree by extract.py (run.sh).
//
// Random reverb states (delay lengths, latched and changed parameters, line counts 0-8, 1-12 channels, channel
// masks, dry gain on and off, in-place output, the biquad on and off) in a 4 GB guest space; each case runs the
// copy, then the native on the same memory, and compares every region the function can touch, word for word.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "fh1_reverb_nativo.h"

#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_8300D580);
FH1_IEEE_STUB(sub_8300D580)
FH1_IEEE_STUB(sub_8300C100)

namespace {

using fh1::reverb::E32;
using fh1::reverb::Ef;

// S sits 8 bytes past a 16-byte boundary, as on the console (S 4081AD38), where FMOD places the [S+500] and [S+504]
// arrays inside S, at S+0x198 and S+0xF8 (16-byte aligned there): half the cases do that, half use arrays of their own.
constexpr uint32_t kS = 0x40001008, k500 = 0x40100000, k504 = 0x40100100;
constexpr uint32_t kPre = 0x41000000, kTaps = 0x42000000, kAp1 = 0x43000000, kAp2 = 0x44000000;
constexpr uint32_t kLineas = 0x45000000, kMono = 0x50000000, kIn = 0x51000000, kOut = 0x52000000;
constexpr uint32_t kBuffer = 0x10000;  // bytes compared per buffer (the largest mask is 4095 floats)
constexpr uint32_t kPila = 0x70100000;

struct Region {
  uint32_t dir, bytes;
  const char* nombre;
};

std::vector<Region> Regiones() {
  std::vector<Region> r = {{kS - 64, 1452 + 128, "S"}, {k500, 32, "[S+500]"}, {k504, 96, "[S+504]"},
                           {kPre, kBuffer, "pre"},     {kTaps, kBuffer, "taps"}, {kAp1, kBuffer, "ap1"},
                           {kAp2, kBuffer, "ap2"},     {kMono, kBuffer, "mono"}, {kIn, 0x20000, "in"},
                           {kOut, 0x20000, "out"},     {0x8227EBA0, 0x40, "constants"}};
  for (uint32_t j = 0; j < 8; ++j) r.push_back({kLineas + j * 0x100000, kBuffer, "line"});
  return r;
}

uint8_t* g_base;

// Two NaNs count as equal: which payload and sign come out follows the compiler's operand order (the audit).
bool EsNaN(uint32_t palabra_guest) {
  const uint32_t v = __builtin_bswap32(palabra_guest);
  return (v & 0x7F800000u) == 0x7F800000u && (v & 0x007FFFFFu) != 0;
}
std::mt19937 rng(12345);

float Uni(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
uint32_t Ent(uint32_t n) { return n ? uint32_t(rng() % n) : 0; }
bool Moneda() { return rng() & 1; }

void Llenar(uint32_t dir, uint32_t bytes) {
  for (uint32_t k = 0; k < bytes; k += 4) Ef(g_base, dir + k, Uni(-1.0f, 1.0f));
}

struct Caso {
  int32_t canales;
  uint32_t marcos, mascara, out;
  double seco;
};

Caso Preparar() {
  for (const Region& r : Regiones()) Llenar(r.dir, r.bytes);
  // Half the cases decay as a real reverb does (every coefficient in 0..0.4), half take any value in -0.9..0.9.
  const bool estable = Moneda();
  for (uint32_t k = 0; k < 1452; k += 4) Ef(g_base, kS + k, estable ? Uni(0.0f, 0.4f) : Uni(-0.9f, 0.9f));
  const uint32_t s = kS;
  auto mascara = [&]() { return (1u << (6 + Ent(7))) - 1; };  // 63 .. 4095
  E32(g_base, s + 4, kMono);
  const bool dentro = Moneda();
  const bool estacionario = Moneda();
  E32(g_base, s + 500, dentro ? s + 0x198 : k500);
  E32(g_base, s + 504, dentro ? s + 0xF8 : k504);
  E32(g_base, s + 720, estacionario ? 8 : Ent(9));
  const uint32_t m = mascara();
  E32(g_base, s + 1084, kPre);
  E32(g_base, s + 1216, m);
  E32(g_base, s + 1220, Ent(m + 1));
  for (uint32_t i = 0; i < 9; ++i) {
    const uint32_t d = 1 + Ent(m);
    E32(g_base, s + 1128 + 4 * i, d);
    E32(g_base, s + 1164 + 4 * i, (estacionario || Ent(3)) ? d : 1 + Ent(m));
    E32(g_base, s + 1224 + 4 * i, Ent(m + 1));
    E32(g_base, s + 1260 + 4 * i, Ent(m + 1));
  }
  for (uint32_t i = 0; i < 8; ++i) {
    const uint32_t o = 4 * i, mi = mascara();
    E32(g_base, s + 724 + o, kLineas + i * 0x100000);
    E32(g_base, s + 924 + o, mi);
    E32(g_base, s + 956 + o, Ent(mi + 1));
    const uint32_t d = 1 + Ent(mi);
    E32(g_base, s + 788 + o, d);
    E32(g_base, s + 852 + o, 1 + Ent(mi));
    E32(g_base, s + 820 + o, (estacionario || Ent(3)) ? d : 1 + Ent(mi));
    E32(g_base, s + 988 + o, Ent(mi + 1));
    E32(g_base, s + 1020 + o, Ent(mi + 1));
    E32(g_base, s + 1052 + o, Ent(mi + 1));
    if (estacionario || Ent(3)) E32(g_base, s + 572 + o, fh1::reverb::L32(g_base, s + 508 + o));
    if (estacionario || Ent(3)) E32(g_base, s + 212 + o, fh1::reverb::L32(g_base, s + 76 + o));
  }
  const uint32_t pares[5][2] = {{660, 676}, {656, 692}, {16, 32}, {636, 652}, {696, 712}};
  for (const auto& p : pares) {
    if (estacionario || Ent(3)) E32(g_base, s + p[1], fh1::reverb::L32(g_base, s + p[0]));
  }
  if (Moneda()) Ef(g_base, s + 64, Moneda() ? 0.0f : -0.0f);
  const uint32_t mt = mascara(), ma = mascara(), mb = mascara();
  E32(g_base, s + 1296, kTaps);
  E32(g_base, s + 1360, mt);
  for (uint32_t k = 0; k < 8; ++k) E32(g_base, s + 1364 + 4 * k, Ent(mt + 1));
  E32(g_base, s + 1396, kAp1);
  E32(g_base, s + 1428, ma);
  E32(g_base, s + 1444, Ent(ma + 1));
  E32(g_base, s + 1436, Ent(ma + 1));
  E32(g_base, s + 1400, kAp2);
  E32(g_base, s + 1432, mb);
  E32(g_base, s + 1448, Ent(mb + 1));
  E32(g_base, s + 1440, Ent(mb + 1));
  static const int32_t kCanales[] = {1, 2, 2, 4, 6, 6, 8, 8, 3, 5, 12, 0};
  Caso c;
  c.canales = kCanales[Ent(12)];
  c.marcos = Ent(5) == 0 ? Ent(8) : (Moneda() ? 4 * Ent(130) : Ent(520));
  c.mascara = (rng() & 0xFFFF0000u) | (Moneda() ? 0xFFFF : (rng() & 0xFFFF));
  c.out = Ent(4) == 0 ? kIn : kOut;
  c.seco = Moneda() ? 0.0 : double(Uni(0.0f, 1.0f));
  return c;
}

void Ejecutar(PPCContext& ctx, const Caso& c, bool nativo) {
  std::memset(&ctx, 0, sizeof(ctx));
  ctx.r1.u64 = kPila;
  ctx.r3.u64 = kS;
  ctx.r4.u64 = kIn;
  ctx.r5.u64 = c.out;
  ctx.r6.s64 = c.canales;
  ctx.r7.u64 = c.marcos;
  ctx.r10.u64 = c.mascara;
  ctx.f2.f64 = c.seco;
  ctx.lr = 0x82FBE9B0;
  if (nativo) {
    fh1::reverb::Rangos r;
    if (!fh1::reverb::Rangos_(ctx, g_base, r)) {
      std::fprintf(stderr, "the native declined a valid case\n");
      std::exit(1);
    }
    fh1::reverb::Procesar(ctx, g_base);
  } else {
    __imp__sub_8300D580(ctx, g_base);
  }
}

}  // namespace

int main(int argc, char** argv) {
  const int casos = argc > 1 ? std::atoi(argv[1]) : 20000;
  void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) return 1;
  g_base = static_cast<uint8_t*>(p);
  // Populate the three .rdata VMX constants read by sub_8300C100 (folded by REX_RO_V128 on Switch).
  Ef(g_base, 0x82001120, 1.0f); Ef(g_base, 0x82001124, 1.0f); Ef(g_base, 0x82001128, 1.0f); Ef(g_base, 0x8200112C, 1.0f);
  Ef(g_base, 0x82001140, 1.0f); Ef(g_base, 0x82001144, 1.0f); Ef(g_base, 0x82001148, 0.0f); Ef(g_base, 0x8200114C, 0.0f);
  Ef(g_base, 0x82000FF0, 0.0f); Ef(g_base, 0x82000FF4, 0.0f); Ef(g_base, 0x82000FF8, 1.0f); Ef(g_base, 0x82000FFC, 1.0f);
  const std::vector<Region> regiones = Regiones();
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  uint64_t marcos = 0, finitas = 0, no_finitas = 0;
  double ns_copia = 0, ns_nativo = 0;
  for (int caso = 0; caso < casos; ++caso) {
    const Caso c = Preparar();
    std::vector<std::vector<uint8_t>> antes, copia;
    for (const Region& r : regiones) antes.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    auto t0 = std::chrono::steady_clock::now();
    Ejecutar(*ctx, c, false);
    ns_copia += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    for (const Region& r : regiones) copia.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    const uint64_t lr = ctx->lr;
    for (size_t i = 0; i < regiones.size(); ++i) std::memcpy(g_base + regiones[i].dir, antes[i].data(), regiones[i].bytes);
    t0 = std::chrono::steady_clock::now();
    Ejecutar(*ctx, c, true);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    marcos += c.marcos;
    if (c.canales > 0) {
      for (uint32_t k = 0; k < c.marcos * uint32_t(c.canales); ++k) {
        const uint32_t v = fh1::reverb::L32(g_base, c.out + 4 * k);
        ((v & 0x7F800000u) == 0x7F800000u ? no_finitas : finitas) += 1;
      }
    }
    bool bien = true;
    if (ctx->lr != lr || ctx->r1.u64 != kPila) {
      std::printf("case %d: lr %llX r1 %llX, the copy's lr %llX\n", caso, (unsigned long long)ctx->lr,
                  (unsigned long long)ctx->r1.u64, (unsigned long long)lr);
      bien = false;
    }
    for (size_t i = 0; i < regiones.size(); ++i) {
      for (uint32_t k = 0; k < regiones[i].bytes; k += 4) {
        uint32_t x, y;
        std::memcpy(&x, copia[i].data() + k, 4);
        std::memcpy(&y, g_base + regiones[i].dir + k, 4);
        if (x == y || (EsNaN(x) && EsNaN(y))) continue;
        std::printf("case %d: %s at guest %08X%s: copy %08X native %08X (%d channels, %u frames, mask %04X, "
                    "lines %u, dry %g, in place %d)\n",
                    caso, regiones[i].nombre, regiones[i].dir + k, i == 0 ? " (S + that - 0x40001008)" : "",
                    __builtin_bswap32(x), __builtin_bswap32(y), c.canales, c.marcos, c.mascara & 0xFFFF,
                    fh1::reverb::L32(g_base, kS + 720), c.seco, c.out == kIn);
        bien = false;
        break;
      }
    }
    if (!bien && ++fallos >= 10) break;
  }
  std::printf("%d cases, %llu frames (output samples: %llu finite, %llu inf or NaN): %d differing\n", casos,
              (unsigned long long)marcos, (unsigned long long)finitas, (unsigned long long)no_finitas, fallos);
  std::printf("host time a frame: copy %.1f ns, native %.1f ns (x%.2f; the copy built with volatile guest "
              "accesses as on the console)\n", ns_copia / marcos, ns_nativo / marcos, ns_copia / ns_nativo);
  return fallos ? 1 : 0;
}
