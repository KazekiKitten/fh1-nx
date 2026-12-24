// FH1-nx: host test of the hand-written tyre forces (app/src/fh1_fisica_nativo.h) against the generated copy of
// sub_82D21DB0, extracted from the generated tree by extract.py (run.sh).
//
// Random wheels in a 4 GB guest space: the wheel's fields as singles over several ranges (zero, small, large,
// negative), the two block switches (O+6328, O+6324) and the byte at O+6660 on and off, a zero normal vector now and
// then (the vrsqrtefp guard), the game data's curve table (0x834AA384) and constant (0x82000D28) random too. Each case
// runs the copy, then the native on the same memory, and compares every byte either can write: the whole wheel, the
// two output vectors and the caller's parameter words (r1+20..+40).
//
// Every test of a native that reads the wheel or car struct compares the whole guest pages it works in, and that the
// copy gives back the registers it must, FPSCR included; a third of the cases carry edge values (fisica_comun.h).
// run.sh --tu4 builds the same test against Title Update 4's copies: the offsets come from fh1_fisica_nativo_campos.h.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <chrono>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "fh1_fisica_nativo.h"

#include "fisica_comun.h"
#include "stubs.h"

extern "C" REX_FUNC(__imp__sub_82D21DB0);
FH1_IEEE_STUB(sub_82D21DB0)
extern "C" REX_FUNC(__imp__sub_82D2B168);
FH1_IEEE_STUB(sub_82D2B168)
extern "C" REX_FUNC(__imp__sub_82D2F070);
FH1_IEEE_STUB(sub_82D2F070)
extern "C" REX_FUNC(__imp__sub_82D1D4E8);
extern "C" REX_FUNC(__imp__sub_82D123D0);
extern "C" REX_FUNC(__imp__sub_82D145B8);
FH1_IEEE_STUB(sub_82D145B8)
extern "C" REX_FUNC(rexcrt_memcpy) { std::memcpy(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }
FH1_IEEE_STUB(sub_82D1D4E8)
extern "C" REX_FUNC(__imp__sub_82D2EC70);
FH1_IEEE_STUB(sub_82D2EC70)
FH1_IEEE_STUB(sub_82D123D0)
PPCFunc* rex::runtime::ResolveIndirectFunction(uint32_t destino) {
  std::fprintf(stderr, "indirect call to %08X outside the test's table\n", destino);
  std::abort();
}

namespace {

constexpr uint32_t kO = 0x40002000, kTam = fh1::fisica::Coche(10512) + 16;
constexpr uint32_t kPila = 0x70100000, kA = kPila + 144, kB = kPila + 160;
constexpr uint32_t kTabla = FH1_ADDR(0x834AA384u), kK = 0x82000D28;

uint8_t* g_base;
std::mt19937 rng(4242);

float Uni(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
uint32_t Ent(uint32_t n) { return n ? uint32_t(rng() % n) : 0; }

void Ef(uint32_t dir, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  fh1::fisica::Store32(g_base + dir, u);
}

uint32_t g_extremos = 0;  // one value in this many is an edge value; 0: none
void Extremos() {
  static constexpr uint32_t kUno[] = {0, 0, 0, 0, 512, 6};
  g_extremos = kUno[Ent(6)];
}

float Valor() {
  if (g_extremos && Ent(g_extremos) == 0) return prueba::ValorExtremo(rng());
  switch (Ent(8)) {
    case 0: return 0.0f;
    case 1: return Uni(-1.0f, 1.0f);
    case 2: return Uni(-1000.0f, 1000.0f);
    case 3: return Uni(0.0f, 1.0f);
    case 4: return -Uni(0.0f, 1.0f);
    case 5: return Uni(-1e-3f, 1e-3f);
    default: return Uni(-50.0f, 50.0f);
  }
}

void Preparar() {
  for (uint32_t k = 0; k < kTam; k += 4) Ef(kO + k, Valor());
  if (Ent(6) == 0) {
    for (uint32_t k = 0; k < 16; k += 4) Ef(kO + 192 + k, 0.0f);  // a zero normal: the guarded rsqrt
  }
  fh1::fisica::Store32(g_base + kO + 6328, Ent(2) ? 0 : 1 + Ent(5));
  fh1::fisica::Store32(g_base + kO + 6324, Ent(2) ? 0 : 1 + Ent(5));
  g_base[kO + 6660] = Ent(2) ? 0 : uint8_t(1 + Ent(200));
  float t0 = Uni(-2.0f, 2.0f), t1 = Uni(-2.0f, 2.0f);
  if (Ent(4) == 0) t1 = t0;  // a flat curve: a zero divisor
  Ef(kTabla, t0);
  Ef(kTabla + 4, t1);
  Ef(kTabla + 8, Uni(-1.0f, 2.0f));
  Ef(kTabla + 12, Uni(-1.0f, 2.0f));
  Ef(kK, Ent(3) == 0 ? 1.0f : Uni(0.0f, 2.0f));
  for (uint32_t k = 0; k < 64; k += 4) fh1::fisica::Store32(g_base + kPila - 16 + k, rng());
  for (uint32_t k = 0; k < 1024; k += 4) fh1::fisica::Store32(g_base + kPila - 1024 + k, rng());
}

using fh1::fisica::Coche;
using fh1::fisica::kPasoRueda;
using fh1::fisica::Rueda;
using prueba::EsNaN;

// Calls the copy as the game does and checks what it gives back.
template <class F>
bool LlamarCopia(F* copia, PPCContext& ctx, const char* nombre, int caso, double& ns) {
  prueba::MarcarNoVolatiles(ctx);
  const prueba::NoVolatiles antes(ctx);
  const uint32_t modo = prueba::ModoFP();
  const auto t0 = std::chrono::steady_clock::now();
  copia(ctx, g_base);
  ns += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
  const prueba::NoVolatiles despues(ctx);
  if (antes == despues && modo == prueba::ModoFP()) return true;
  std::printf("%s case %d: the copy changed a register (byte %zu of the saved ones) or the FP mode\n", nombre, caso,
              antes.Distinto(despues));
  return false;
}

struct Region {
  uint32_t dir, bytes;
  const char* nombre;
};
const Region kRegiones[] = {{kO, 0x3000, "car"}, {kA, 16, "force"}, {kB, 16, "torque"}, {kPila + 16, 32, "caller area"}};

}  // namespace

// sub_82D2B168, the moving averages: random cars and samples, the index byte 0-3; every byte of the car compared.
int ProbarMedias(int casos) {
  constexpr uint32_t kCoche = 0x40020000, kTamCoche = 0x3000, kMuestras = 0x40050008;  // r4 8 bytes past 16
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  for (int caso = 0; caso < casos; ++caso) {
    Extremos();
    for (uint32_t k = 0; k < kTamCoche; k += 4) Ef(kCoche + k, Valor());
    for (uint32_t k = 0; k < 288; k += 4) Ef((kMuestras & ~0xFu) + k, Valor());
    g_base[kCoche + 5820] = uint8_t(Ent(4));
    std::vector<uint8_t> antes(g_base + kCoche, g_base + kCoche + kTamCoche);
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kPila;
    ctx->r3.u64 = kCoche;
    ctx->r4.u64 = kMuestras;
    if (!LlamarCopia(__imp__sub_82D2B168, *ctx, "averages", caso, ns_copia)) return 1;
    std::vector<uint8_t> copia(g_base + kCoche, g_base + kCoche + kTamCoche);
    std::memcpy(g_base + kCoche, antes.data(), kTamCoche);
    fh1::fisica::Regiones2B168 m;
    if (!fh1::fisica::Resolver2B168(g_base, kCoche, kMuestras, m)) {
      std::fprintf(stderr, "averages: the native declined a valid case\n");
      return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    fh1::fisica::MediasRuedas(m, kMuestras);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    for (uint32_t k = 0; k < kTamCoche; k += 4) {
      uint32_t x, y;
      std::memcpy(&x, copia.data() + k, 4);
      std::memcpy(&y, g_base + kCoche + k, 4);
      if (x == y || (EsNaN(x) && EsNaN(y))) continue;
      std::printf("averages case %d: car +%u: copy %08X native %08X (index %u)\n", caso, k, __builtin_bswap32(x),
                  __builtin_bswap32(y), antes[5820]);
      ++fallos;
      break;
    }
    if (fallos >= 10) break;
  }
  std::printf("moving averages: %d cases: %d differing; host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n",
              casos, fallos, ns_copia / casos, ns_nativo / casos, ns_copia / ns_nativo);
  return fallos;
}

// sub_82D2F070, the impulse between two bodies: random contacts and bodies (sometimes the same body twice), the
// flags on and off; the contact, the record and both bodies compared.
int ProbarImpulso(int casos) {
  constexpr uint32_t kC = 0x40060000, kRec = kC + 5424, kCuerpo0 = 0x40080000, kCuerpo1 = 0x40090008;
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  const Region regiones[] = {{kC, 0x2000, "contact"}, {kCuerpo0, 0x1000, "body 0"}, {kCuerpo1 & ~0xFFFu, 0x1000, "body 1"}};
  for (int caso = 0; caso < casos; ++caso) {
    Extremos();
    for (const Region& r : regiones) {
      for (uint32_t k = 0; k < r.bytes; k += 4) Ef(r.dir + k, Valor());
    }
    const uint32_t c1 = Ent(5) == 0 ? kCuerpo0 : kCuerpo1;
    fh1::fisica::Store32(g_base + kRec, kCuerpo0);
    fh1::fisica::Store32(g_base + kRec + 4, c1);
    g_base[kC + 5803] = Ent(2) ? 0 : 1;
    g_base[kCuerpo0 + Rueda(796)] = Ent(2) ? 0 : 1;
    g_base[kCuerpo1 + Rueda(796)] = Ent(2) ? 0 : 1;
    Ef(0x82000E40, Ent(2) ? 0.0f : Valor());
    std::vector<std::vector<uint8_t>> antes, copia;
    for (const Region& r : regiones) antes.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kPila;
    ctx->r3.u64 = kC;
    ctx->r4.u64 = kRec;
    if (!LlamarCopia(__imp__sub_82D2F070, *ctx, "impulse", caso, ns_copia)) return 1;
    for (const Region& r : regiones) copia.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    for (size_t i = 0; i < std::size(regiones); ++i) std::memcpy(g_base + regiones[i].dir, antes[i].data(), regiones[i].bytes);
    fh1::fisica::Regiones2F070 m;
    if (!fh1::fisica::Resolver2F070(g_base, kC, kRec, m)) {
      std::fprintf(stderr, "impulse: the native declined a valid case\n");
      return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    fh1::fisica::ImpulsoCuerpos(m);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    bool bien = true;
    for (size_t i = 0; i < std::size(regiones) && bien; ++i) {
      for (uint32_t k = 0; k < regiones[i].bytes; k += 4) {
        uint32_t x, y;
        std::memcpy(&x, copia[i].data() + k, 4);
        std::memcpy(&y, g_base + regiones[i].dir + k, 4);
        if (x == y || (EsNaN(x) && EsNaN(y))) continue;
        std::printf("impulse case %d: %s +%u: copy %08X native %08X (same body %d)\n", caso, regiones[i].nombre, k,
                    __builtin_bswap32(x), __builtin_bswap32(y), c1 == kCuerpo0);
        bien = false;
        break;
      }
    }
    if (!bien && ++fallos >= 10) break;
  }
  std::printf("impulse: %d cases: %d differing; host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n", casos,
              fallos, ns_copia / casos, ns_nativo / casos, ns_copia / ns_nativo);
  return fallos;
}

// sub_82D1D4E8, the frame separation: random frames and records, r4 0-3; f1 compared (bit for bit, NaNs equal).
int ProbarSeparacion(int casos) {
  constexpr uint32_t kR3 = 0x400A0000;
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  for (int caso = 0; caso < casos; ++caso) {
    Extremos();
    for (uint32_t k = 0; k < 208; k += 4) Ef(kR3 - 2752 + k, Valor());
    const uint32_t r4 = Ent(4);
    for (uint32_t k = 0; k < Rueda(1008); k += 4) Ef(kR3 + r4 * kPasoRueda + 3936 + k, Valor());
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kPila;
    ctx->r3.u64 = kR3;
    ctx->r4.u64 = r4;
    const prueba::Memoria memoria{{{kR3 - 0x1000, 0x4000}}};
    const std::vector<uint8_t> antes = memoria.Foto(g_base);
    if (!LlamarCopia(__imp__sub_82D1D4E8, *ctx, "separation", caso, ns_copia)) return 1;
    const double copia = ctx->f1.f64;
    fh1::fisica::Regiones1D4E8 m;
    if (!fh1::fisica::Resolver1D4E8(g_base, kR3, r4, m)) {
      std::fprintf(stderr, "separation: the native declined a valid case\n");
      return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    const double nativo = fh1::fisica::SeparacionMarco(m);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    if (!memoria.Igual(g_base, antes, "separation", caso)) return 1;  // neither writes any
    if (std::memcmp(&copia, &nativo, 8) != 0 && !(std::isnan(copia) && std::isnan(nativo))) {
      std::printf("separation case %d: copy %.9g native %.9g\n", caso, copia, nativo);
      if (++fallos >= 10) break;
    }
  }
  std::printf("separation: %d cases: %d differing; host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n", casos,
              fallos, ns_copia / casos, ns_nativo / casos, ns_copia / ns_nativo);
  return fallos;
}

// sub_82D123D0, the box planes: random planes and point; both vectors and r3 compared.
int ProbarPlanos(int casos) {
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  constexpr uint32_t kP = kPila + 512, kN = kPila + 528;
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  const auto doble = [] {
    uint32_t a, b;
    const float x = Valor(), y = Valor();
    std::memcpy(&a, &x, 4);
    std::memcpy(&b, &y, 4);
    return (uint64_t(a) << 32) | b;
  };
  for (int caso = 0; caso < casos; ++caso) {
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kPila;
    ctx->r3.u64 = doble(); ctx->r4.u64 = doble(); ctx->r5.u64 = doble(); ctx->r6.u64 = doble();
    ctx->r7.u64 = doble(); ctx->r8.u64 = doble(); ctx->r9.u64 = doble(); ctx->r10.u64 = doble();
    for (int k = 0; k < 4; ++k) ctx->v1.f32[k] = Valor();
    fh1::fisica::Store32(g_base + kPila + 100, kP);
    fh1::fisica::Store32(g_base + kPila + 108, kN);
    auto t0 = std::chrono::steady_clock::now();
    const fh1::fisica::ResultadoPlanos r = fh1::fisica::Planos(*ctx);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    uint8_t p[16], n[16];
    fh1::fisica::StoreV(p, r.punto);
    fh1::fisica::StoreV(n, r.normal);
    t0 = std::chrono::steady_clock::now();
    __imp__sub_82D123D0(*ctx, g_base);
    ns_copia += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    bool bien = ctx->r3.s64 == r.r3;
    for (int k = 0; k < 16 && bien; k += 4) {
      const uint32_t a = fh1::fisica::Load32(p + k), b = fh1::fisica::Load32(g_base + kP + k);
      const uint32_t c = fh1::fisica::Load32(n + k), d = fh1::fisica::Load32(g_base + kN + k);
      bien = (a == b || (EsNaN(a) && EsNaN(b))) && (c == d || (EsNaN(c) && EsNaN(d)));
    }
    if (!bien) {
      std::printf("planes case %d: r3 copy %lld native %lld\n", caso, (long long)ctx->r3.s64, (long long)r.r3);
      if (++fallos >= 10) break;
    }
  }
  std::printf("planes: %d cases: %d differing; host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n", casos, fallos,
              ns_copia / casos, ns_nativo / casos, ns_copia / ns_nativo);
  return fallos;
}

// sub_82D2EC70, the contact load around a virtual call: the call goes to a callee of the test's own (in the dispatch
// table at the slot of the address the car's object names), which returns an f1 from the vector it gets at r6, writes
// that vector, flips the car's byte at +5803 and changes the car's +192. The car, the wheel, both outputs, the
// records, the frame the callee saw and the registers the copy hands back are compared.
constexpr uint32_t kDestinoFalso = 0x82D30000;
PPCFunc** Ranura(uint32_t destino) {
  return reinterpret_cast<PPCFunc**>(g_base + fh1::fisica::kImagenBase + fh1::fisica::kImagenTam +
                                     (uint64_t(destino - uint32_t(fh1::fisica::kCodigoBase)) * 2));
}
extern "C" void CalleeFalso(PPCContext& ctx, uint8_t* base) {
  uint8_t* v = base + ctx.r6.u32;
  const double x = fh1::fisica::LoadF(v + 4), y = fh1::fisica::LoadF(base + ctx.r5.u32 + 8);
  ctx.f1.f64 = double(float(x * 1.5 - y + double(ctx.r4.u32)));
  fh1::fisica::StoreF(v + 4, ctx.f1.f64 * 0.25);
  const uint32_t coche = ctx.r3.u32 - 2768;
  base[coche + 5803] ^= 1;
  fh1::fisica::StoreF(base + coche + 192, x);
  ctx.r3.u64 = 0x1234;
  ctx.f0.f64 = 7.0;
}

int ProbarCarga(int casos) {
  constexpr uint32_t kCoche = 0x400B0000, kRueda = 0x400C0000, kA2 = 0x400D0004, kB2 = 0x400D0108,
                     kRegistros = 0x400E0000, kObjeto = 0x400F0000, kVtabla = 0x400F1000, kSp = 0x70200000;
  *Ranura(kDestinoFalso) = CalleeFalso;
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  auto* ctx2 = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  const Region regiones[] = {{kCoche, 0x3000, "car"},
                             {kRueda, 0x1000, "wheel"},
                             {kA2 & ~0xFFFu, 0x1000, "force and torque"},
                             {kRegistros, 0x1000, "records"},
                             {kSp - 288 + 112, 64, "frame"}};
  for (int caso = 0; caso < casos; ++caso) {
    Extremos();
    for (const Region& r : regiones) {
      for (uint32_t k = 0; k < r.bytes; k += 4) Ef(r.dir + k, Valor());
    }
    fh1::fisica::Store32(g_base + kCoche + 2768, kObjeto);
    fh1::fisica::Store32(g_base + kObjeto + 576, kDestinoFalso);
    fh1::fisica::Store32(g_base + kRueda + Rueda(800), Ent(4));
    g_base[kCoche + 5803] = Ent(2) ? 0 : 1;
    g_base[kRueda + Rueda(796)] = Ent(4) ? 1 : 0;
    g_base[kRueda + 432] = Ent(2) ? 0 : 1;
    if (Ent(2)) Ef(kRueda + 724, Uni(0.0f, 0.01f));
    Ef(FH1_ADDR(0x834AA248u) + 732, Valor());
    if (caso % 16 == 0) {  // at rest: the last fnmsubs is exactly zero, and which zero is up to how the compiler fuses it
      for (uint32_t k = 0; k < Rueda(1008); k += 4) Ef(kRueda + k, 0.0f);
      Ef(kRueda + Rueda(880), 1.0f);
      for (uint32_t k = 0; k < 2768; k += 4) Ef(kCoche + k, 0.0f);
    }
    std::vector<std::vector<uint8_t>> antes, copia;
    for (const Region& r : regiones) antes.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kSp;
    ctx->r3.u64 = kCoche;
    ctx->r4.u64 = kA2;
    ctx->r5.u64 = kB2;
    ctx->r6.u64 = kRegistros;
    ctx->r7.u64 = kRueda;
    ctx->r24.u64 = 0x24;
    ctx->r31.u64 = 0x31;
    ctx->f31.f64 = 3.5;
    ctx->v126.u32[0] = 0x126;
    ctx->v127.u32[1] = 0x127;
    ctx->lr = 0x82D2E000;
    prueba::MarcarNoVolatiles(*ctx);
    std::memcpy(ctx2, ctx, sizeof(*ctx));
    const uint32_t modo_fp = prueba::ModoFP();
    auto t0 = std::chrono::steady_clock::now();
    __imp__sub_82D2EC70(*ctx, g_base);
    ns_copia += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    for (const Region& r : regiones) copia.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    for (size_t i = 0; i < std::size(regiones); ++i) std::memcpy(g_base + regiones[i].dir, antes[i].data(), regiones[i].bytes);
    fh1::fisica::Regiones2EC70 m;
    if (!fh1::fisica::Resolver2EC70(g_base, *ctx2, m)) {
      std::fprintf(stderr, "contact load: the native declined a valid case\n");
      return 1;
    }
    t0 = std::chrono::steady_clock::now();
    double fin[6];
    fh1::fisica::CargaContacto(*ctx2, g_base, m, fin);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    bool bien = prueba::NoVolatiles(*ctx) == prueba::NoVolatiles(*ctx2) && modo_fp == prueba::ModoFP();
    if (!bien) std::printf("contact load case %d: the saved registers or the FP mode differ\n", caso);
    for (size_t i = 0; i < std::size(regiones) && bien; ++i) {
      for (uint32_t k = 0; k < regiones[i].bytes; k += 4) {
        uint32_t x, y;
        std::memcpy(&x, copia[i].data() + k, 4);
        std::memcpy(&y, g_base + regiones[i].dir + k, 4);
        if (x == y || (EsNaN(x) && EsNaN(y))) continue;
        std::printf("contact load case %d: %s +%u: copy %08X native %08X\n", caso, regiones[i].nombre, k,
                    __builtin_bswap32(x), __builtin_bswap32(y));
        std::printf("   native f0 %g f6 %g f11 %g f12 %g f13 %g f31 %g | copy f0 %g f6 %g f11 %g f12 %g f13 %g\n", fin[0],
                    fin[1], fin[2], fin[3], fin[4], fin[5], ctx->f0.f64, ctx->f6.f64, ctx->f11.f64, ctx->f12.f64,
                    ctx->f13.f64);
        bien = false;
        break;
      }
    }
    struct {
      const char* nombre;
      const void* a;
      const void* b;
      size_t n;
    } regs[] = {{"r1", &ctx->r1, &ctx2->r1, 8},       {"r3", &ctx->r3, &ctx2->r3, 8},
                {"r24", &ctx->r24, &ctx2->r24, 8},    {"r25", &ctx->r25, &ctx2->r25, 8},
                {"r28", &ctx->r28, &ctx2->r28, 8},    {"r31", &ctx->r31, &ctx2->r31, 8},
                {"f1", &ctx->f1, &ctx2->f1, 8},       {"f31", &ctx->f31, &ctx2->f31, 8},
                {"v126", &ctx->v126, &ctx2->v126, 16}, {"v127", &ctx->v127, &ctx2->v127, 16}};
    for (const auto& r : regs) {
      if (bien && std::memcmp(r.a, r.b, r.n) != 0) {
        std::printf("contact load case %d: register %s differs\n", caso, r.nombre);
        bien = false;
      }
    }
    if (!bien && ++fallos >= 10) break;
  }
  std::printf("contact load: %d cases: %d differing; host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n", casos,
              fallos, ns_copia / casos, ns_nativo / casos, ns_copia / ns_nativo);
  return fallos;
}

// sub_82D145B8, the box contact: a random box object, point and collector; the native's "contact" against whether the
// copy called the collector's two members (callees of the test's own that count their calls), and r3 without one.
constexpr uint32_t kMiembro4 = 0x82D31000, kMiembro8 = 0x82D32000;
int g_llamadas_4 = 0, g_llamadas_8 = 0;
extern "C" void Miembro4(PPCContext& ctx, uint8_t*) { ++g_llamadas_4; ctx.r3.u64 = 0x5678; }
extern "C" void Miembro8(PPCContext& ctx, uint8_t*) { ++g_llamadas_8; ctx.r3.u64 = 1; }

int ProbarChoque(int casos) {
  constexpr uint32_t kCaja = 0x40200000, kPunto = 0x40210000, kColector = 0x40220000, kVtabla = 0x40221000,
                     kSp = 0x70300000;
  *Ranura(kMiembro4) = Miembro4;
  *Ranura(kMiembro8) = Miembro8;
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0, contactos = 0, lados[4] = {};
  double ns_copia = 0, ns_nativo = 0;
  for (int caso = 0; caso < casos; ++caso) {
    const int forma = Ent(4);
    for (uint32_t k = 0; k < 320; k += 4) Ef(kCaja + k, Valor());
    for (uint32_t k = 0; k < 48; k += 4) Ef(kPunto + k, Valor());
    if (forma == 1) {
      // A box-like object: unit planes with small offsets, a near-identity matrix, a small point.
      for (uint32_t k = 16; k < 80; k += 16) {
        Ef(kCaja + k, Uni(-2.0f, 2.0f));
        for (uint32_t j = 4; j < 16; j += 4) Ef(kCaja + k + j, Uni(-1.0f, 1.0f));
      }
      for (uint32_t k = 176; k < 240; k += 4) Ef(kCaja + k, Uni(-1.0f, 1.0f));
      for (uint32_t k = 16; k < 32; k += 4) Ef(kPunto + k, Uni(-3.0f, 3.0f));
    } else if (forma == 2) {
      for (uint32_t k = 0; k < 320; k += 4) Ef(kCaja + k, Uni(-1.0f, 1.0f));
      for (uint32_t k = 0; k < 48; k += 4) Ef(kPunto + k, Uni(-1.0f, 1.0f));
    }
    if (Ent(8) == 0) Ef(kPunto + 28, std::numeric_limits<float>::quiet_NaN());
    if (Ent(16) == 0) Ef(kCaja + 16 + 4 * Ent(16), std::numeric_limits<float>::infinity());
    fh1::fisica::Store32(g_base + kCaja + 160, kPunto);
    fh1::fisica::Store32(g_base + kColector, kVtabla);
    fh1::fisica::Store32(g_base + kVtabla + 4, kMiembro4);
    fh1::fisica::Store32(g_base + kVtabla + 8, kMiembro8);
    for (uint32_t k = 0; k < 16; k += 4) {
      Ef(0x834A9900u + k, Valor());
      Ef(FH1_ADDR(0x834A9930u) + k, Ent(2) ? 0.01f : Valor());
    }
    for (uint32_t k = 0; k < 512; k += 4) fh1::fisica::Store32(g_base + kSp - 512 + k, rng());
    fh1::fisica::Regiones145B8 m;
    if (!fh1::fisica::Resolver145B8(g_base, kCaja, kSp, m)) {
      std::fprintf(stderr, "the box contact native declined a valid case\n");
      return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    const fh1::fisica::Choque145B8 c = fh1::fisica::ChoqueCaja(m);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kSp;
    ctx->r3.u64 = kCaja;
    ctx->r4.u64 = kColector;
    ctx->lr = 0x82D15000;
    g_llamadas_4 = g_llamadas_8 = 0;
    t0 = std::chrono::steady_clock::now();
    __imp__sub_82D145B8(*ctx, g_base);
    ns_copia += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    const bool contacto_copia = g_llamadas_4 == 1 && g_llamadas_8 == 1;
    const bool bien = (g_llamadas_4 == g_llamadas_8) && contacto_copia == c.contacto &&
                      (contacto_copia || ctx->r3.s64 == c.r3) && ctx->r1.u64 == kSp;
    contactos += contacto_copia;
    ++lados[c.r3 >= 0 && c.r3 <= 2 ? int(c.r3) : 3];
    if (!bien) {
      std::printf("box contact case %d (shape %d): copy %d/%d calls, native %s; r3 copy %lld native %lld\n", caso, forma,
                  g_llamadas_4, g_llamadas_8, c.contacto ? "contact" : "none", (long long)ctx->r3.s64, (long long)c.r3);
      if (++fallos >= 10) break;
    }
  }
  std::printf("box contact: %d cases (%d contacts; sides 0/1/2/other %d/%d/%d/%d): %d differing; host time a call: copy "
              "%.1f ns, native %.1f ns (x%.2f)\n",
              casos, contactos, lados[0], lados[1], lados[2], lados[3], fallos, ns_copia / casos, ns_nativo / casos,
              ns_copia / ns_nativo);
  return fallos;
}

int main(int argc, char** argv) {
  const int casos = argc > 1 ? std::atoi(argv[1]) : 20000;
  void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) return 1;
  g_base = static_cast<uint8_t*>(p);
  madvise(p, 1ull << 32, MADV_NOHUGEPAGE);  // for PaginasDeMas
  auto* ctx = static_cast<PPCContext*>(std::aligned_alloc(64, sizeof(PPCContext)));
  int fallos = 0;
  double ns_copia = 0, ns_nativo = 0;
  uint64_t ramas[4] = {};
  for (int caso = 0; caso < casos; ++caso) {
    Extremos();
    Preparar();
    std::vector<std::vector<uint8_t>> antes, copia;
    for (const Region& r : kRegiones) antes.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->r1.u64 = kPila;
    ctx->r3.u64 = kO;
    ctx->r4.u64 = kA;
    ctx->r5.u64 = kB;
    ctx->lr = 0x82D2E000;
    if (!LlamarCopia(__imp__sub_82D21DB0, *ctx, "tyre forces", caso, ns_copia)) return 1;
    for (const Region& r : kRegiones) copia.emplace_back(g_base + r.dir, g_base + r.dir + r.bytes);
    for (size_t i = 0; i < std::size(kRegiones); ++i) {
      std::memcpy(g_base + kRegiones[i].dir, antes[i].data(), kRegiones[i].bytes);
    }
    fh1::fisica::Regiones21DB0 m;
    if (!fh1::fisica::Resolver21DB0(g_base, kO, kA, kB, kPila, m)) {
      std::fprintf(stderr, "the native declined a valid case\n");
      return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    double fin[13];
    const double fin_copia[] = {ctx->f0.f64, ctx->f1.f64, ctx->f2.f64, ctx->f3.f64, ctx->f4.f64, ctx->f5.f64,
                                ctx->f6.f64, ctx->f7.f64, ctx->f8.f64, ctx->f9.f64, ctx->f10.f64, ctx->f11.f64,
                                ctx->f12.f64};
    const fh1::fisica::Neumatico r = fh1::fisica::FuerzasNeumatico(m, fin);
    fh1::fisica::Escribir21DB0(m, kO, kA, kB, r);
    ns_nativo += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    ramas[(fh1::fisica::Load32(g_base + kO + 6328) == 0) + 2 * (fh1::fisica::Load32(g_base + kO + 6324) == 0)]++;
    bool bien = true;
    for (size_t i = 0; i < std::size(kRegiones) && bien; ++i) {
      for (uint32_t k = 0; k < kRegiones[i].bytes; k += 4) {
        uint32_t x, y;
        std::memcpy(&x, copia[i].data() + k, 4);
        std::memcpy(&y, g_base + kRegiones[i].dir + k, 4);
        if (x == y || (EsNaN(x) && EsNaN(y))) continue;
        std::printf("case %d: %s +%u: copy %08X native %08X (6328 %u, 6324 %u, 6660 %u)\n", caso, kRegiones[i].nombre,
                    k, __builtin_bswap32(x), __builtin_bswap32(y), fh1::fisica::Load32(g_base + kO + 6328),
                    fh1::fisica::Load32(g_base + kO + 6324), g_base[kO + 6660]);
        for (int k2 = 0; k2 < 13; ++k2) {
          if (std::memcmp(&fin[k2], &fin_copia[k2], 8) != 0) {
            std::printf("    f%d: copy %.9g native %.9g\n", k2, fin_copia[k2], fin[k2]);
          }
        }
        bien = false;
        break;
      }
    }
    if (!bien && ++fallos >= 10) break;
  }
  std::printf("tyre forces: %d cases (blocks off/off %llu, 361 only %llu, 441 only %llu, both %llu): %d differing\n",
              casos, (unsigned long long)ramas[0], (unsigned long long)ramas[1], (unsigned long long)ramas[2],
              (unsigned long long)ramas[3], fallos);
  std::printf("host time a call: copy %.1f ns, native %.1f ns (x%.2f)\n", ns_copia / casos, ns_nativo / casos,
              ns_copia / ns_nativo);
  const int fallos_medias = ProbarMedias(casos);
  const int fallos_impulso = ProbarImpulso(casos);
  const int fallos_separacion = ProbarSeparacion(casos);
  const int fallos_carga = ProbarCarga(casos);
  g_extremos = 0;
  const int fallos_planos = ProbarPlanos(casos);
  const int fallos_choque = ProbarChoque(casos);
  const int de_mas = prueba::PaginasDeMas(
      g_base, {{kO, 0x3000},          {0x40020000, 0x3000},  {0x40050000, 0x1000},   {0x40060000, 0x2000},
               {0x40080000, 0x1000},  {0x40090000, 0x1000},  {0x4009F000, 0x4000},   {0x400B0000, 0x3000},
               {0x400C0000, 0x1000},  {0x400D0000, 0x1000},  {0x400E0000, 0x1000},   {0x400F0000, 0x2000},
               {0x40200000, 0x1000},  {0x40210000, 0x1000},  {0x40220000, 0x2000},   {kPila - 0x1000, 0x2000},
               {0x701FF000, 0x2000},  {0x702FF000, 0x2000},  {0x82000000, 0x1000},   {0x834A9000, 0x2000},
               {FH1_ADDR(0x834A9930u) & ~0xFFFu, 0x1000},    {FH1_ADDR(0x834AA248u) & ~0xFFFu, 0x1000},
               {uint32_t(fh1::fisica::kImagenBase + fh1::fisica::kImagenTam), 0x2000000}});
  return (fallos || fallos_medias || fallos_impulso || fallos_separacion || fallos_carga || fallos_planos || fallos_choque || de_mas) ? 1 : 0;
}
