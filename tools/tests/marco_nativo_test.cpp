// FH1-nx: host test of fh1_marco_nativo.h against the generated copies: random and edge inputs, every byte of the
// arena compared (the guest stack below the caller's frame excepted), plus r1, r3 where it is the result, the
// non-volatile registers and the calls made.

#include "pinyon_shift_pch.h"

#include <sys/mman.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "fh1_marco_nativo.h"
#include "stubs.h"

FH1_IEEE_STUB(sub_824E3B38)
FH1_IEEE_STUB(sub_82F24848)
FH1_IEEE_STUB(sub_82D14DD8)

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t addr);
}

void PinyonShiftThrottleRenderJobs(PPCRegister&);

namespace {

constexpr uint32_t kArena = 0x40000000u, kBytes = 0x28000u;
constexpr uint32_t kPila = 0x70100000u;
constexpr uint32_t kGuarda = 0x832E2960u;
constexpr uint32_t kClaveMin = 0x834BE690u, kClaveMax = 0x834BE720u;

uint8_t* g_base;
std::mt19937 g_rng(20261224);
struct Llamada {
  uint32_t f, r3, r4, r5, r1;
  bool operator==(const Llamada&) const = default;
};
std::vector<Llamada> g_llamadas;

uint32_t R(uint32_t n) { return std::uniform_int_distribution<uint32_t>(0, n - 1)(g_rng); }
void W32(uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(g_base + a, &v, 4);
}
uint32_t R32(uint32_t a) {
  uint32_t v;
  std::memcpy(&v, g_base + a, 4);
  return __builtin_bswap32(v);
}
void Anotar(uint32_t f, PPCContext& ctx) {
  g_llamadas.push_back({f, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r1.u32});
}
void Indirecta(PPCContext& ctx, uint8_t*) { Anotar(0xFFFFFFFFu, ctx); }

int g_fallos = 0;
// Runs both on the same arena; ret: compare r3.
void Comparar(const char* nombre, PPCFunc* copia, void (*nativo)(PPCContext&, uint8_t*), const PPCContext& entrada,
              bool ret) {
  static std::vector<uint8_t> antes(kBytes), despues(kBytes);
  std::memcpy(antes.data(), g_base + kArena, kBytes);
  PPCContext a = entrada, b = entrada;
  g_llamadas.clear();
  copia(a, g_base);
  const auto llamadas = g_llamadas;
  std::memcpy(despues.data(), g_base + kArena, kBytes);
  std::memcpy(g_base + kArena, antes.data(), kBytes);
  g_llamadas.clear();
  nativo(b, g_base);
  bool ok = !std::memcmp(despues.data(), g_base + kArena, kBytes) && llamadas == g_llamadas && a.r1.u32 == b.r1.u32 &&
            uint32_t(a.lr) == uint32_t(b.lr) && (!ret || a.r3.u32 == b.r3.u32);
  for (int i = 14; i < 32; ++i) ok &= (&a.r14)[i - 14].u64 == (&b.r14)[i - 14].u64;
  if (!ok && ++g_fallos <= 5) {
    size_t k = 0;
    while (k < kBytes && despues[k] == g_base[kArena + k]) ++k;
    std::printf("%s: difference at +0x%zx, r3 %08X %08X, calls %zu %zu\n", nombre, k, a.r3.u32, b.r3.u32,
                llamadas.size(), g_llamadas.size());
  }
}

PPCContext Contexto() {
  PPCContext c{};
  for (int i = 0; i < 18; ++i) (&c.r14)[i].u64 = g_rng() & 0x7FFFFFFFu;
  c.r1.u64 = kPila;
  c.lr = 0x82500000u;
  return c;
}
void LlenarArena() {
  for (uint32_t i = 0; i < kBytes; i += 4) {
    const uint32_t v = g_rng();
    std::memcpy(g_base + kArena + i, &v, 4);
  }
}

float Peso() {
  static const float bordes[] = {0.0f, -0.0f, 1.0f, 0.5f, -1.0f, 2.0f, 1e-40f, -1e-40f, 1e-20f, 0.999999f, 999999.0f,
                                 1e6f, 1e30f, INFINITY, NAN};
  if (R(2)) return bordes[R(std::size(bordes))];
  return float(R(1u << 24)) / float(1u << 24) * (R(4) ? 1.0f : 3.0f) - (R(4) ? 0.0f : 1.0f);
}

void ProbarTablas(int n) {
  for (int i = 0; i < n; ++i) {
    LlenarArena();
    if (i & 1) std::fill_n(g_base + kArena, 0x8000, uint8_t(i & 2 ? 255 : 0));  // two saturated tables
    PPCContext c = Contexto();
    const auto dir = [&] { return kArena + R(6) * 0x4000 + R(3) * 0x40 + R(16); };  // tables may overlap the output
    c.r6.u64 = dir(), c.r7.u64 = dir(), c.r8.u64 = dir(), c.r9.u64 = dir(), c.r3.u64 = dir();
    c.r5.u64 = R(2) ? 16 : 20;
    c.r4.u64 = R(2) ? 256 : 344;
    c.f1.f64 = Peso(), c.f2.f64 = Peso(), c.f3.f64 = Peso();
    if (R(2)) c.f2.f64 = float(1.0f - float(c.f1.f64));
    W32(kGuarda, R(8) ? 1 : 0);
    Comparar("824E3B38", __imp__sub_824E3B38, fh1::marco::MezclarTablasColor, c, false);
  }
}

// The scalar identities the blend relies on, over every input.
void ProbarIdentidades() {
  for (uint32_t b = 0; b < 256; ++b) {
    const float u = std::bit_cast<float>(0x3F800000u | b), k = std::bit_cast<float>(0x47008081u);
    if (std::bit_cast<uint32_t>(std::fma(k, u, -k)) !=
        std::bit_cast<uint32_t>(float(b) * std::bit_cast<float>(0x3B808081u)))
      ++g_fallos, std::printf("unpack %u\n", b);
  }
  uint32_t malos = 0;
  for (uint32_t w = 0; w <= 0x3F800000u; ++w) {
    const float c = std::bit_cast<float>(w);
    const uint32_t copia = std::bit_cast<uint32_t>(3.0f - c * std::bit_cast<float>(0xB87F0000u)) - 0x40400000u;
    malos += copia != uint32_t(simde_mm_cvtss_si32(simde_mm_set_ss(c * 255.0f)));
  }
  if (malos) ++g_fallos, std::printf("pack: %u differences\n", malos);
}

void ProbarPropiedades(int n) {
  for (int i = 0; i < n; ++i) {
    if (!(i & 1023)) LlenarArena();
    const uint32_t nodo = kArena + 0x100 + R(64);
    const uint32_t cuenta = R(8) ? R(24) : R(256), claves = 1 + R(40);
    const uint16_t banderas = uint16_t(R(65536));
    g_base[nodo + 28] = uint8_t(banderas >> 8), g_base[nodo + 29] = uint8_t(banderas);
    g_base[nodo + 31] = uint8_t(cuenta);
    const uint32_t alta = R(4) ? 0 : 0x7FFFF00u;
    const auto valor = [&] { return R(8) ? R(9) - 4 : (R(2) ? 0x80000000u : 0x7FFFFFFFu); };
    for (uint32_t k = 0; k < cuenta; ++k) {
      W32(nodo + ((banderas & 1) ? 68 : 32) + k * 8, (alta + R(claves)) << 5 | R(32));
      W32(nodo + ((banderas & 1) ? 68 : 32) + k * 8 + 4, valor());
    }
    const auto clave = [&] { return R(16) ? alta + R(claves) : (alta + R(claves)) | 0x08000000u << R(5); };
    PPCContext c = Contexto();
    c.r3.u64 = nodo;
    c.r4.u64 = clave();
    Comparar("82F2DDC8", __imp__sub_82F2DDC8, fh1::marco::BuscarPropiedad, c, true);
    W32(kClaveMin, clave()), W32(kClaveMax, clave());
    c.r3.u64 = R(100);
    c.r4.u64 = nodo;
    c.r5.u64 = valor();
    Comparar("82F2FE00", __imp__sub_82F2FE00, fh1::marco::DentroDeLimites, c, true);
  }
}

void ProbarEstados(int n) {
  static const uint32_t bordes[] = {0x7F800001u, 0xFFC12345u, 0x00000001u, 0x80000000u, 0x7F800000u};
  for (int i = 0; i < n; ++i) {
    if (!(i & 1023)) LlenarArena();
    PPCContext c = Contexto();
    c.r3.u64 = kArena + 0x400 + R(300);
    c.r4.u64 = kArena + 0x400 + R(300);
    if (!R(8)) c.r4 = c.r3;
    if (R(2)) W32(c.r4.u32 + 64, bordes[R(std::size(bordes))]);
    Comparar("82F23088", __imp__sub_82F23088, fh1::marco::CopiarEstadoA, c, true);
    Comparar("82F231E0", __imp__sub_82F231E0, fh1::marco::CopiarEstadoB, c, true);
    const uint32_t pila = kArena + 0x1000, cuenta = R(20);
    W32(pila + 32, R(16) ? kArena + 0x1040 + R(64) : pila - 1500 + R(1500));
    W32(pila + 36, R(8) ? 20 : cuenta), W32(pila + 40, cuenta), W32(pila + 44, 0x3F800000u);
    c.r3.u64 = pila;
    c.r4.u64 = R(8) ? kArena + 0x400 + R(300) : pila - 100 + R(1600);
    Comparar("82F24848", __imp__sub_82F24848, fh1::marco::ApilarEstado, c, true);
  }
}

int g_rapidas = 0;
void ProbarCola(int n) {
  for (int i = 0; i < n; ++i) {
    if (!(i & 1023)) LlenarArena();
    const uint32_t quien = kArena + 0x100, cola = kArena + 0x200, lista = kArena + 0x400, anillo = kArena + 0x1000;
    const uint32_t tam = 64 + R(256) * 4;
    W32(quien + 4, cola);
    W32(cola, anillo), W32(cola + 4, tam);
    const uint32_t lectura = R(tam / 4 + 1) * 4, escritura = R(4) ? R(tam / 4 + 1) * 4 : lectura;
    W32(cola + 8, anillo + (R(8) ? lectura : 0)), W32(cola + 12, anillo + (R(8) ? escritura : 0));
    W32(cola + 52, lista);
    W32(lista, R(2) ? 0 : kArena + 0x500), W32(lista + 4, R(2) ? 0 : kArena + 0x500 + R(8) * 4);
    W32(cola + 60, R(2)), W32(cola + 128, g_rng()), W32(cola + 132, 0x7FFFFFFFu), W32(cola + 164, 0);
    W32(cola + 144, R(3) - 1);
    g_base[cola + 148] = R(16) == 0, g_base[cola + 149] = R(2);
    W32(cola + 172, R(4) ? (R(2) ? 0 : 5 + R(3)) : R(6));
    W32(cola + 288, kArena + 0x600), W32(kArena + 0x600, kArena + 0x640), W32(kArena + 0x640 + 68, 0x82401000u);
    W32(kArena + 0x700, kArena + 0x640), W32(kArena + 0x640, 0x82401000u);
    PPCContext c = Contexto();
    c.r3.u64 = quien;
    c.r4.u64 = R(8) ? 0x82401000u : 0x82BF9C08u;
    if (c.r4.u32 != 0x82401000u) g_base[cola + 148] = 0;
    c.r5.u64 = R(16) ? kArena + 0x800 : 0;
    c.r6.u64 = R(2);
    c.r7.u64 = R(16) ? kArena + 0x700 : 0;
    c.r8.u64 = R(3) | (R(2) ? 0x100 : 0);
    const uint32_t antes = R32(cola + 124);
    Comparar("823F4FE8", __imp__sub_823F4FE8, fh1::marco::EncolarOrden, c, false);
    g_rapidas += R32(cola + 124) != antes;
  }
}

void ProbarTexturas(int n) {
  for (int i = 0; i < n; ++i) {
    if (!(i & 255)) LlenarArena();
    const uint32_t disp = kArena + 0x100, tex = kArena + 0x5000 + R(16) * 64, vieja = kArena + 0x5000 + R(16) * 64;
    PPCContext c = Contexto();
    c.r3.u64 = disp;
    c.r4.u64 = R(26);
    c.r5.u64 = R(5) ? tex : 0;
    c.r6.u64 = uint64_t(g_rng()) << 32 | g_rng();
    for (int k = 0; k < 6; ++k) W32(tex + 28 + k * 4, g_rng());
    if (R(2)) g_base[disp + c.r4.u32 + 12356] = uint8_t(R(16)), g_base[disp + c.r4.u32 + 12382] = uint8_t(R(16));
    W32(disp + (c.r4.u32 + 3230) * 4, R(4) ? vieja : 0);
    W32(disp + 11036, R(2) ? 0 : g_rng());
    W32(disp + 11040, R(2) ? 0 : g_rng());
    W32(disp + 13928, kArena + 0x6000), W32(disp + 13932, kArena + 0x6000 + R(2) * 8);
    Comparar("82442528", __imp__sub_82442528, fh1::marco::PonerTextura, c, false);
  }
}

std::vector<uint32_t> g_celdas;
int g_triangulos = 0;
float Coordenada() {
  static const float bordes[] = {0.0f, -0.0f, 1e-40f, -1e-40f, INFINITY, -INFINITY, NAN, 1.0f, -1.0f};
  return R(6) ? float(int(R(9)) - 4) * 0.5f : bordes[R(std::size(bordes))];
}
void WF(uint32_t a, float f) { W32(a, std::bit_cast<uint32_t>(f)); }
void ProbarTriangulos(int n) {
  const uint32_t objeto = kArena + 0x100, tabla = kArena + 0x200, celdas = kArena + 0x400, tris = kArena + 0x2000;
  const uint32_t vertices = kArena + 0x8000, salida = kArena + 0x10000, caja = kArena + 0x180;
  for (int i = 0; i < n; ++i) {
    if (!(i & 63)) {
      LlenarArena();
      for (uint32_t t = 0; t < 512; ++t) {
        g_base[tris + t * 32] = uint8_t(R(4) ? 0xFF : R(256));
        if (R(4)) g_base[tris + t * 32 + 2] = 0x80;
        for (int k = 0; k < 3; ++k) W32(tris + t * 32 + 4 + k * 4, vertices + R(1024) * 16);
      }
      for (uint32_t v = 0; v < 1024 * 4; ++v) WF(vertices + v * 4, Coordenada());
    }
    W32(objeto + 12, tris), W32(objeto + 56, tabla), W32(objeto + 124, g_rng());
    for (uint32_t c = 0; c < 16; ++c) {
      const uint32_t celda = celdas + c * 128, cuenta = R(40);
      W32(tabla + c * 4, R(8) ? celda : 0);
      g_base[celda] = 0, g_base[celda + 1] = uint8_t(cuenta);
      for (uint32_t k = 0; k < cuenta; ++k) {
        const uint32_t indice = R(R(2) ? 40 : 512);
        g_base[celda + 2 + k * 2] = uint8_t(indice >> 8), g_base[celda + 3 + k * 2] = uint8_t(indice);
      }
    }
    for (int k = 0; k < 3; ++k) {
      const float a = Coordenada(), b = Coordenada();
      WF(caja + k * 4, R(8) ? std::fmin(a, b) : a), WF(caja + 16 + k * 4, R(8) ? std::fmax(a, b) : b);
    }
    g_celdas.assign(R(3) ? R(6) : 1, 0);
    for (uint32_t& c : g_celdas) c = R(16);
    PPCContext c = Contexto();
    c.r3.u64 = objeto, c.r4.u64 = caja, c.r5.u64 = R(4) ? 1000 : R(60), c.r6.u64 = salida;
    c.r7.u64 = R(4) ? 0xFF : g_rng();
    // The copy also keeps what it writes past the result: compared, since the arena is.
    Comparar("82D14DD8", __imp__sub_82D14DD8, fh1::marco::TriangulosDeCaja, c, true);
    PPCContext d = c;
    fh1::marco::TriangulosDeCaja(d, g_base);
    g_triangulos += d.r3.u32;
  }
}

void ProbarOrden(int n) {
  for (int i = 0; i < n; ++i) {
    if (!(i & 255)) LlenarArena();
    const uint32_t primero = kArena + 0x100 + R(8), cuenta = R(33), claves = 1 + R(40);
    for (uint32_t k = 0; k < cuenta; ++k) W32(primero + k * 20 + 8, R(4) ? R(claves) : g_rng());
    PPCContext c = Contexto();
    c.r3.u64 = primero;
    c.r4.u64 = primero + cuenta * 20;
    Comparar("8246A598", __imp__sub_8246A598, fh1::marco::OrdenarPorClave, c, false);
  }
}

}  // namespace

PPCFunc* rex::runtime::ResolveIndirectFunction(uint32_t) { return Indirecta; }
extern "C" REX_FUNC(__imp__sub_82462098) { Anotar(1, ctx); }
extern "C" REX_FUNC(__imp__sub_82C014C0) { Anotar(2, ctx); }
extern "C" REX_FUNC(__imp__sub_82C01530) {
  g_llamadas.push_back({3, ctx.r3.u32, 0, 0, ctx.r1.u32});  // takes r3 only; r4 and r5 are the copy's leftovers
}
extern "C" REX_FUNC(__imp__sub_82F232D8) { Anotar(4, ctx); }
extern "C" REX_FUNC(__imp__sub_82C09A68) { Anotar(5, ctx); }
extern "C" REX_FUNC(__imp__sub_82A6D640) { Anotar(6, ctx); }
extern "C" REX_FUNC(__imp__sub_829EAFB0) {
  Anotar(8, ctx);
  ctx.r3.u64 = kArena + 0x6000;
}
extern "C" REX_FUNC(__imp__sub_82C0A058) { std::memset(base + ctx.r3.u32, int(ctx.r4.u32), ctx.r5.u32); }
extern "C" REX_FUNC(__imp__sub_82D132B0) {
  Anotar(9, ctx);
  for (uint32_t i = 0; i < g_celdas.size(); ++i) W32(ctx.r6.u32 + i * 4, g_celdas[i]);
  ctx.r3.u64 = g_celdas.size();
}
extern "C" REX_FUNC(__imp__sub_8240AC00) {
  Anotar(7, ctx);
  ctx.r3.u64 = 0;  // out of memory: the caller links a null command
}
void PinyonShiftThrottleRenderJobs(PPCRegister&) {}
extern "C" REX_FUNC(sub_823F3138) { std::memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }

int main() {
  g_base = static_cast<uint8_t*>(mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE,
                                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (g_base == MAP_FAILED) return 2;
  for (uint32_t i = 0; i < 16; i += 4)  // the blend's read-only constants, which the copy loads on this host
    W32(0x8200D940u + i, 0xB87F0000u), W32(0x8222A460u + i, 0x47008081u), W32(0x82001060u + i, 0xC7008081u);
  for (const bool flush : {true, false}) {
    simde_mm_setcsr(flush ? 0x9FC0 : 0x1F80);
    if (flush) ProbarIdentidades();
    ProbarTablas(2000);
    ProbarPropiedades(150000);
    ProbarEstados(150000);
    ProbarCola(150000);
    ProbarTexturas(100000);
    ProbarTriangulos(40000);
    ProbarOrden(60000);
  }
  std::printf("marco_nativo_test: %d differences, %d queue pushes, %d triangles\n", g_fallos, g_rapidas, g_triangulos);
  return g_fallos != 0;
}
