// FH1-nx: host unit tests for RastreadorPeligros and TamanoTeselaTiledCache (src/renderer/fh1_dk_peligros.h).

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "renderer/fh1_dk_peligros.h"

using fh1::nativo::RastreadorPeligros;
using fh1::nativo::TamanoTeselaTiledCache;

static int g_fallos = 0;

static void Comprobar(bool cond, const char* expr, int linea) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", linea, expr);
    ++g_fallos;
  }
}

#define CHECK(x) Comprobar((x), #x, __LINE__)

static void ProbarVacioYSerieCero() {
  RastreadorPeligros r;
  CHECK(!r.Desbordado());
  CHECK(!r.TieneActividad());
  CHECK(!r.TieneEscrituras());
  CHECK(!r.TieneLecturasOCopias());
  CHECK(!r.TieneCopias());
  CHECK(!r.RequiereBarreraLectura(0));
  CHECK(!r.RequiereBarreraLectura(42));
  CHECK(!r.RequiereBarreraEscritura(0));
  CHECK(!r.RequiereBarreraEscritura(42));
  const uint64_t p[2] = {0, 42};
  CHECK(!r.RequiereBarreraPase(p, 2));
  CHECK(!r.RequiereBarreraCopia(10, 20, 0, 0, 1280, 720, true));
  CHECK(!r.RequiereBarreraCopia(10, 20, 0, 0, 1280, 720, false));

  // Serie 0 (untracked static textures) must never create hazards or overflow capacity.
  for (uint32_t i = 0; i < 100; ++i) {
    r.RegistrarLectura(0);
    r.RegistrarEscrituraNoCopia(0);
  }
  CHECK(!r.Desbordado());
  CHECK(!r.TieneActividad());
  CHECK(!r.TieneEscrituras());
  CHECK(!r.TieneLecturasOCopias());
  CHECK(!r.RequiereBarreraLectura(0));
  CHECK(!r.RequiereBarreraEscritura(0));
}

static void ProbarRawWarWaw() {
  RastreadorPeligros r;

  // Draw/clear writes target 10.
  r.RegistrarEscrituraNoCopia(10);
  CHECK(r.TieneActividad());
  CHECK(r.TieneEscrituras());
  CHECK(!r.TieneLecturasOCopias());
  // RAW on sampling 10, no hazard on unrelated 11.
  CHECK(r.RequiereBarreraLectura(10));
  CHECK(!r.RequiereBarreraLectura(11));
  // Multiple draws into the same target 10 require NO barrier between them.
  const uint64_t t10[1] = {10};
  CHECK(!r.RequiereBarreraPase(t10, 1));
  CHECK(!r.RequiereBarreraEscritura(10));
  // Copy reading 10 -> RAW; copy writing 10 -> WAW; copy on unrelated 20 -> 30 -> safe!
  CHECK(r.RequiereBarreraCopia(10, 20, 0, 0, 64, 64, true));
  CHECK(r.RequiereBarreraCopia(20, 10, 0, 0, 64, 64, true));
  CHECK(!r.RequiereBarreraCopia(20, 30, 0, 0, 64, 64, true));

  // Record a draw reading dynamic texture 50 -> WAR on writing 50.
  r.RegistrarLectura(50);
  CHECK(r.TieneLecturasOCopias());
  CHECK(!r.RequiereBarreraLectura(50));
  CHECK(r.RequiereBarreraEscritura(50));
  const uint64_t t50[1] = {50};
  CHECK(r.RequiereBarreraPase(t50, 1));
  CHECK(r.RequiereBarreraCopia(60, 50, 0, 0, 64, 64, true));
  CHECK(!r.RequiereBarreraCopia(50, 60, 0, 0, 64, 64, true));  // RAR is safe!

  // Barrier resets everything.
  r.AlBarrera();
  CHECK(!r.TieneActividad());
  CHECK(!r.TieneEscrituras());
  CHECK(!r.TieneLecturasOCopias());
  CHECK(!r.RequiereBarreraLectura(10));
  CHECK(!r.RequiereBarreraEscritura(50));
  CHECK(!r.RequiereBarreraPase(t50, 1));
}

static void ProbarCopiasDisjuntasYSolapadas() {
  RastreadorPeligros r;

  // 3 disjoint bands copied from target 100 into resolved texture 200.
  CHECK(!r.RequiereBarreraCopia(100, 200, 0, 0, 1280, 240, true));
  r.RegistrarCopia(100, 200, 0, 0, 1280, 240);
  CHECK(r.TieneCopias());
  CHECK(r.TieneEscrituras());
  CHECK(r.TieneLecturasOCopias());

  // Band 1 disjoint -> no barrier with permitir_cadena = true, barrier with permitir_cadena = false.
  CHECK(!r.RequiereBarreraCopia(100, 200, 0, 240, 1280, 240, true));
  CHECK(r.RequiereBarreraCopia(100, 200, 0, 240, 1280, 240, false));
  r.RegistrarCopia(100, 200, 0, 240, 1280, 240);

  // Band 2 disjoint -> no barrier.
  CHECK(!r.RequiereBarreraCopia(100, 200, 0, 480, 1280, 240, true));
  r.RegistrarCopia(100, 200, 0, 480, 1280, 240);

  // Overlapping rect on 200 -> WAW barrier!
  CHECK(r.RequiereBarreraCopia(100, 200, 0, 239, 1280, 2, true));

  // Unrelated copy 101 -> 201 -> safe to chain without barrier!
  CHECK(!r.RequiereBarreraCopia(101, 201, 0, 0, 320, 180, true));

  // Copy reading 200 -> RAW barrier!
  CHECK(r.RequiereBarreraCopia(200, 202, 0, 0, 1280, 720, true));
  // Draw sampling 200 -> RAW barrier!
  CHECK(r.RequiereBarreraLectura(200));
  // Pass binding 100 (source of copy) -> WAR barrier!
  const uint64_t t100[1] = {100};
  CHECK(r.RequiereBarreraPase(t100, 1));
  // Pass binding 200 (dest of copy) -> copy-then-render WAW barrier!
  const uint64_t t200[1] = {200};
  CHECK(r.RequiereBarreraPase(t200, 1));
  // Pass binding unrelated target 300 -> NO barrier!
  const uint64_t t300[1] = {300};
  CHECK(!r.RequiereBarreraPase(t300, 1));
}

static void ProbarIntercambioSwapProof() {
  // Simulate IntercambiarImagenes swapping dst (serie 50) and res (serie 51).
  uint64_t dst_serie = 50;
  uint64_t res_serie = 51;
  RastreadorPeligros r;

  // Previous draws rendered to dst (50) and sampled res (51).
  r.RegistrarEscrituraNoCopia(dst_serie);
  r.RegistrarLectura(res_serie);

  // Zero-copy swap exchanges serial numbers alongside the underlying DkImage handles.
  const uint64_t tmp = dst_serie;
  dst_serie = res_serie;
  res_serie = tmp;

  // Next clear/bind of dst (now serie 51) detects WAR because 51 was sampled!
  CHECK(r.RequiereBarreraPase(&dst_serie, 1));
  // Next draw sampling res (now serie 50) detects RAW because 50 was rendered to!
  CHECK(r.RequiereBarreraLectura(res_serie));
}

static void ProbarColisionBloomYDuplicados() {
  RastreadorPeligros r;
  // 1 and 65 share the same 64-bit bloom bit (serie & 63 == 1).
  r.RegistrarEscrituraNoCopia(1);
  CHECK(r.RequiereBarreraLectura(1));
  CHECK(!r.RequiereBarreraLectura(65));

  r.RegistrarLectura(2);
  CHECK(r.RequiereBarreraEscritura(2));
  CHECK(!r.RequiereBarreraEscritura(66));

  // Repeated insertions of the same serial must be deduplicated without overflowing.
  for (uint32_t i = 0; i < 200; ++i) {
    r.RegistrarEscrituraNoCopia(1);
    r.RegistrarLectura(2);
  }
  CHECK(!r.Desbordado());
  CHECK(!r.RequiereBarreraLectura(65));
  CHECK(!r.RequiereBarreraEscritura(66));
}

static void ProbarDesbordamientoConservador() {
    // Overflow on image set capacity (kMaxImagenes).
  RastreadorPeligros r;
  for (uint32_t i = 1; i <= RastreadorPeligros::kMaxImagenes; ++i) {
    r.RegistrarEscrituraNoCopia(i);
  }
  CHECK(!r.Desbordado());
  CHECK(r.Desbordes() == 0);
  CHECK(!r.RequiereBarreraLectura(999));

  r.RegistrarEscrituraNoCopia(RastreadorPeligros::kMaxImagenes + 1);
  CHECK(r.Desbordado());
  CHECK(r.Desbordes() >= 1);
  CHECK(r.RequiereBarreraLectura(999));
  CHECK(r.RequiereBarreraEscritura(999));
  const uint64_t t999[1] = {999};
  CHECK(r.RequiereBarreraPase(t999, 1));
  CHECK(r.RequiereBarreraCopia(888, 999, 0, 0, 16, 16, true));

  r.AlBarrera();
  CHECK(!r.Desbordado());
  CHECK(!r.RequiereBarreraLectura(999));

  // Overflow on copy rect capacity (kMaxCopias).
  for (uint32_t i = 0; i < RastreadorPeligros::kMaxCopias; ++i) {
    r.RegistrarCopia(1000, 2000, 0, i * 16, 64, 16);
  }
  CHECK(!r.Desbordado());
  // The next slot below the last tracked band is disjoint, so no barrier.
  CHECK(!r.RequiereBarreraCopia(1000, 2000, 0, int(RastreadorPeligros::kMaxCopias) * 16, 64, 16, true));

  // One more copy exceeds the rect capacity: overflow -> conservative barrier on the next check.
  r.RegistrarCopia(1000, 2000, 0, int(RastreadorPeligros::kMaxCopias) * 16, 64, 16);
  CHECK(r.Desbordado());
  CHECK(r.RequiereBarreraCopia(3000, 4000, 0, 0, 16, 16, true));

  // vinte67 regression: a full-rate cubemap refresh (9 mips x 6 faces = 54 slice copies into one
  // destination from 54 distinct sources, then more unrelated tracked images) must NOT overflow the
  // enlarged capacity, and a subsequent unrelated copy must not need a barrier (the pre-vinte67
  // 16-rect overflow forced one per refresh at env rate 1.0).
  {
    RastreadorPeligros c;
    for (uint32_t s = 0; s < 9; ++s) {
      for (uint32_t cara = 0; cara < 6; ++cara) {
        c.RegistrarCopia(5000 + s * 6 + cara, 9000, int(cara * 32u + s), 0, 1, 1);
      }
    }
    CHECK(!c.Desbordado());
    // Every recorded slice rect overlaps itself, so a second copy into any (face, mip) slice hazards.
    for (uint32_t s = 0; s < 9; ++s) {
      for (uint32_t cara = 0; cara < 6; ++cara) {
        CHECK(c.RequiereBarreraCopia(7777, 9000, int(cara * 32u + s), 0, 1, 1, true));
      }
    }
    // Distinct slices (all 54) are disjoint: a fresh copy into any unused slice needs no barrier.
    for (uint32_t s = 0; s < 9; ++s) {
      CHECK(!c.RequiereBarreraCopia(7777, 9000, int(200 + s), 0, 1, 1, true));
    }
    // A disjoint rect into the same destination after the refresh needs no barrier.
    CHECK(!c.RequiereBarreraCopia(7777, 9000, 1000, 0, 8, 8, true));
    // A rect overlapping a recorded slice still hazards.
    CHECK(c.RequiereBarreraCopia(7777, 9000, 0, 0, 1, 1, true));
    // RAW: reading a slice source written by a copy still hazards.
    CHECK(c.RequiereBarreraLectura(9000));
    // WAR: writing a tracked source image still hazards.
    CHECK(c.RequiereBarreraEscritura(5000));
  }
}

static bool EsPotenciaDeDos(uint32_t v) { return v != 0 && (v & (v - 1)) == 0; }

static void ProbarTamanoTeselaTiledCache() {
  uint32_t w = 0, h = 0;
  // Auto sizing: power-of-two in [16, 256] and <= 64 KB per tile for all standard pass BPP <= 32.
  const uint32_t bpps[] = {4, 8, 12, 16, 20, 24, 32, 48, 64};
  for (uint32_t bpp : bpps) {
    TamanoTeselaTiledCache(bpp, 0, w, h);
    CHECK(EsPotenciaDeDos(w) && w >= 16 && w <= 256);
    CHECK(EsPotenciaDeDos(h) && h >= 16 && h <= 256);
    if (bpp <= 32) {
      CHECK(uint64_t(w) * h * bpp <= 65536ull);
    }
  }
  // Specific expected shapes for FH1 passes:
  // Shadow depth-only (4 B/px) -> 128x128 = 64 KB.
  TamanoTeselaTiledCache(4, 0, w, h);
  CHECK(w == 128 && h == 128);
  // 1x RGBA8 + Z24S8 (8 B/px) -> 128x64 = 64 KB.
  TamanoTeselaTiledCache(8, 0, w, h);
  CHECK(w == 128 && h == 64);
  // 1x RGBA16F (7e3 HDR scene) + Z24S8 (12 B/px) -> 64x64 = 48 KB.
  TamanoTeselaTiledCache(12, 0, w, h);
  CHECK(w == 64 && h == 64);
  // MRT RGBA16F + RGBA8 + Z24S8 (16 B/px) -> 64x64 = 64 KB.
  TamanoTeselaTiledCache(16, 0, w, h);
  CHECK(w == 64 && h == 64);
  // 2x MSAA HDR + Z (24 B/px) -> 64x32 = 48 KB.
  TamanoTeselaTiledCache(24, 0, w, h);
  CHECK(w == 64 && h == 32);
  // 4x MSAA HDR + Z (48 B/px) -> 32x32 = 48 KB.
  TamanoTeselaTiledCache(48, 0, w, h);
  CHECK(w == 32 && h == 32);

  // Fixed override clamping & power-of-two floor.
  TamanoTeselaTiledCache(12, 1, w, h);
  CHECK(w == 16 && h == 16);
  TamanoTeselaTiledCache(12, 48, w, h);
  CHECK(w == 32 && h == 32);
  TamanoTeselaTiledCache(12, 64, w, h);
  CHECK(w == 64 && h == 64);
  TamanoTeselaTiledCache(12, 192, w, h);
  CHECK(w == 128 && h == 128);
  TamanoTeselaTiledCache(12, 512, w, h);
  CHECK(w == 256 && h == 256);
}

int main() {
  ProbarVacioYSerieCero();
  ProbarRawWarWaw();
  ProbarCopiasDisjuntasYSolapadas();
  ProbarIntercambioSwapProof();
  ProbarColisionBloomYDuplicados();
  ProbarDesbordamientoConservador();
  ProbarTamanoTeselaTiledCache();
  if (g_fallos) {
    std::fprintf(stderr, "peligros_test: %d failures\n", g_fallos);
    return 1;
  }
  std::printf("peligros_test: OK\n");
  return 0;
}
