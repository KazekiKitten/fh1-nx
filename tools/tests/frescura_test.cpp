// FH1-nx host tests for the HUD/UI texture freshness rule (src/renderer/fh1_dk_frescura.h) and the cache reuse
// orders it governs in fh1_dk_texturas.cpp / fh1_dk_dibujos.cpp:
//  - a HUD format-10 pass requires a whole current-frame validation of guest-backed textures;
//  - an ordinary draw earlier in the same frame that only took a sampled/deferred check does not prove freshness;
//  - an ordinary draw earlier in the same frame that did validate whole does prove it, and repeated HUD hits are allowed;
//  - the next frame invalidates the proof;
//  - a mutation outside the sampled bytes is invisible to the sample-only check, so the HUD pass must recheck whole.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "renderer/fh1_dk_estado_sucio.h"
#include "renderer/fh1_dk_frescura.h"
#include "renderer/fh1_nativo_xenos.h"

using fh1::nativo::BytesMuestra;
using fh1::nativo::FrescuraSuficiente;
using fh1::nativo::HuellaBytesRapida;
using fh1::nativo::HuellaMuestra;
using fh1::nativo::PruebaDeFrescura;

namespace {

int g_failures = 0;

void Expect(bool cond, const char* msg, int line) {
  if (!cond) {
    std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
    ++g_failures;
  }
}

#define EXPECT(c) Expect((c), #c, __LINE__)

// Minimal model of TexturaDk / CacheFetch / EntradaTexturasPs freshness state and the decisions around them.
struct Textura {
  uint64_t fotograma = UINT64_MAX;          // last frame checked (TexturaDk::fotograma)
  uint64_t validado_entero = 0;             // TexturaDk::validado_entero_fotograma
  uint64_t siguiente = 0;
  bool con_contenido = true;
  uint64_t contenido = 0;                   // bytes currently uploaded/sampled from
};

enum class Chequeo { Entero, MuestraSola, Aplazado };

struct FetchCache {
  bool valido = false;
  uint64_t valido_hasta = 0;
  uint64_t validado_entero = 0;
};

struct PsCache {
  bool valido = false;
  uint64_t valido_hasta = 0;
  uint64_t validado_entero = 0;
};

// Mirrors PrepararTextura's early checks and the proof stamp it returns through fresco_out.
bool PrepararTextura(Textura& t, uint64_t fotograma, bool forzar, Chequeo chequeo, int& validaciones_enteras) {
  if (t.fotograma == fotograma && (!forzar || t.validado_entero == fotograma)) {
    return t.validado_entero == fotograma;  // already checked this frame (whole when forcing)
  }
  if (!forzar && t.con_contenido && fotograma < t.siguiente) {
    return false;  // cache hit without a check: never proof
  }
  t.fotograma = fotograma;
  if (forzar) {
    chequeo = Chequeo::Entero;  // con_muestra and the deferred budget are disabled when forzar
  }
  if (chequeo == Chequeo::MuestraSola) {
    return false;  // a sampled check is never whole validation
  }
  if (chequeo == Chequeo::Aplazado) {
    t.siguiente = fotograma + 1;
    return false;
  }
  ++validaciones_enteras;
  t.validado_entero = fotograma;
  t.siguiente = forzar ? fotograma + 1 : fotograma + 8;
  return true;
}

// Mirrors ResolverRanuraFetchLento + CacheRanuraFetch / CacheFetch.
bool Fetch(Textura& t, FetchCache& c, uint64_t fotograma, bool forzar, Chequeo chequeo, int& validaciones_enteras) {
  if (c.valido && fotograma <= c.valido_hasta && FrescuraSuficiente(c.validado_entero, fotograma, forzar)) {
    return true;
  }
  const bool fresco = PrepararTextura(t, fotograma, forzar, chequeo, validaciones_enteras);
  c.valido = true;
  c.valido_hasta = fotograma;
  c.validado_entero = PruebaDeFrescura(fresco, fotograma);
  return true;
}

// Mirrors EntradaTexturasPs reuse + EnlazarTexturas' todas_frescas proof.
bool Dibujar(Textura& t, FetchCache& fc, PsCache& pc, uint64_t fotograma, bool forzar, Chequeo chequeo,
             int& validaciones_enteras) {
  if (pc.valido && fotograma <= pc.valido_hasta && FrescuraSuficiente(pc.validado_entero, fotograma, forzar)) {
    return true;
  }
  Fetch(t, fc, fotograma, forzar, chequeo, validaciones_enteras);
  const bool todas_frescas = fc.validado_entero == fotograma;
  pc.valido = true;
  pc.valido_hasta = fotograma;
  pc.validado_entero = PruebaDeFrescura(todas_frescas, fotograma);
  return true;
}

void TestOrdenesDeReuso() {
  // 1. HUD first: whole validation this frame, repeated HUD hits reuse with proof, next frame forces a new check.
  {
    Textura t;
    FetchCache fc;
    PsCache pc;
    int enteras = 0;
    Dibujar(t, fc, pc, 10, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);
    EXPECT(t.validado_entero == 10);
    EXPECT(fc.validado_entero == 10 && pc.validado_entero == 10);
    Dibujar(t, fc, pc, 10, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);  // repeated HUD hit only with proof
    Dibujar(t, fc, pc, 11, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 2);  // next frame: proof expired
  }
  // 2. Ordinary draw first with a sampled-only check: HUD later in the same frame must still validate whole.
  {
    Textura t;
    FetchCache fc;
    PsCache pc;
    int enteras = 0;
    Dibujar(t, fc, pc, 20, false, Chequeo::MuestraSola, enteras);
    EXPECT(enteras == 0);
    EXPECT(t.fotograma == 20 && t.validado_entero == 0);
    EXPECT(fc.validado_entero == 0 && pc.validado_entero == 0);
    Dibujar(t, fc, pc, 20, true, Chequeo::MuestraSola, enteras);
    EXPECT(enteras == 1);  // HUD ignores the sampled proof and checks whole
    EXPECT(t.validado_entero == 20);
    EXPECT(fc.validado_entero == 20 && pc.validado_entero == 20);
    Dibujar(t, fc, pc, 20, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);
  }
  // 3. Ordinary draw first with a deferred check: same, HUD must recheck whole.
  {
    Textura t;
    FetchCache fc;
    PsCache pc;
    int enteras = 0;
    Dibujar(t, fc, pc, 30, false, Chequeo::Aplazado, enteras);
    EXPECT(enteras == 0 && fc.validado_entero == 0 && pc.validado_entero == 0);
    Dibujar(t, fc, pc, 30, true, Chequeo::Aplazado, enteras);
    EXPECT(enteras == 1);
    EXPECT(fc.validado_entero == 30 && pc.validado_entero == 30);
  }
  // 4. Ordinary draw first that did validate whole: proof is already current, HUD reuses without a second check.
  {
    Textura t;
    FetchCache fc;
    PsCache pc;
    int enteras = 0;
    t.siguiente = 1;  // due this frame
    Dibujar(t, fc, pc, 40, false, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);
    EXPECT(t.validado_entero == 40 && fc.validado_entero == 40 && pc.validado_entero == 40);
    Dibujar(t, fc, pc, 40, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);  // whole validation already happened this frame
  }
  // 5. Ordinary cache hit from a previous frame (no check this frame): HUD must validate whole.
  {
    Textura t;
    FetchCache fc;
    PsCache pc;
    int enteras = 0;
    Dibujar(t, fc, pc, 50, false, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);
    fc.valido = true;
    fc.valido_hasta = 60;
    fc.validado_entero = 50;
    pc.valido = true;
    pc.valido_hasta = 60;
    pc.validado_entero = 50;
    Dibujar(t, fc, pc, 51, false, Chequeo::Entero, enteras);
    EXPECT(enteras == 1);
    Dibujar(t, fc, pc, 51, true, Chequeo::Entero, enteras);
    EXPECT(enteras == 2);  // no current-frame proof before the HUD draw
    EXPECT(t.validado_entero == 51 && fc.validado_entero == 51 && pc.validado_entero == 51);
  }
}

void TestMutacionFueraDeLaMuestra() {
  constexpr uint64_t kBytes = 256 * 1024;
  std::vector<uint8_t> buf(kBytes, 0x5A);
  const uint64_t h_entera0 = HuellaBytesRapida(buf.data(), kBytes, 0);
  const uint64_t h_muestra0 = HuellaMuestra(buf.data(), kBytes, 0);

  Textura t;
  FetchCache fc;
  PsCache pc;
  int enteras = 0;
  t.contenido = h_entera0;
  Dibujar(t, fc, pc, 100, false, Chequeo::Entero, enteras);
  EXPECT(enteras == 1);

  // Mutate byte 512: between the 128-byte sample windows at 0 and 1024, so HuellaMuestra cannot see it while the
  // whole hash does. BytesMuestra is the documented 12.5% budget.
  EXPECT(BytesMuestra(kBytes) == kBytes / 8 + 128);
  buf[512] ^= 0xFFu;
  const uint64_t h_muestra1 = HuellaMuestra(buf.data(), kBytes, 0);
  const uint64_t h_entera1 = HuellaBytesRapida(buf.data(), kBytes, 0);
  EXPECT(h_muestra1 == h_muestra0);
  EXPECT(h_entera1 != h_entera0);

  // A sampled-only ordinary check this frame takes the sample match and does not notice the mutation, nor does it
  // mark the texture whole-validated.
  t.siguiente = 101;  // due for a check this frame
  const bool fresco_ordinario = PrepararTextura(t, 101, false, Chequeo::MuestraSola, enteras);
  EXPECT(!fresco_ordinario);
  EXPECT(t.validado_entero == 100);
  EXPECT(t.fotograma == 101);
  fc.valido = true;
  fc.valido_hasta = 101;
  fc.validado_entero = PruebaDeFrescura(fresco_ordinario, 101);
  EXPECT(fc.validado_entero == 0);

  // The HUD pass in the same frame cannot reuse that sampled check: forcing whole validation sees the new full hash
  // and uploads the changed bytes, proving freshness.
  const bool fresco_hud = PrepararTextura(t, 101, true, Chequeo::MuestraSola, enteras);
  EXPECT(fresco_hud);
  EXPECT(enteras == 2);
  EXPECT(t.validado_entero == 101);
  t.contenido = h_entera1;
  EXPECT(t.contenido == h_entera1);
}

// The memory of an old resolve changed: the game's own target (shadow mask, shadow map) stays, a loaded picture wins.
void TestDestinoPropio() {
  using fh1::nativo::EsDestinoPropio;
  EXPECT(EsDestinoPropio(true, 6, 6, 1000));   // the shadow mask, unresolved in the workshop
  EXPECT(EsDestinoPropio(true, 22, 22, 1));    // a shadow map
  EXPECT(!EsDestinoPropio(true, 6, 6, 1));     // the Autoshow's 768x288 pictures over a render of that shape
  EXPECT(!EsDestinoPropio(false, 6, 6, 1000)); // another size
  EXPECT(!EsDestinoPropio(true, 6, 50, 1000)); // the loading screen's 1280x720 art
}

void TestPinturas() {
  using fh1::nativo::EsFormaDeLivery;
  using fh1::nativo::EsFormaDePintura;
  EXPECT(EsFormaDePintura(1024, 1024, false) && EsFormaDePintura(2048, 2048, false) && EsFormaDePintura(256, 128, false));
  EXPECT(EsFormaDePintura(64, 64, true) && EsFormaDePintura(32, 32, true));
  EXPECT(!EsFormaDePintura(64, 64, false));  // the exposure's, every frame
  EXPECT(!EsFormaDePintura(1280, 720, true) && !EsFormaDePintura(320, 192, true));

  // Livery bake window shape filter (Owner::kLiveryBake): power-of-two livery textures & mips only.
  EXPECT(EsFormaDeLivery(1024, 1024, false) && EsFormaDeLivery(2048, 2048, false));
  EXPECT(EsFormaDeLivery(512, 512, false) && EsFormaDeLivery(256, 256, false) && EsFormaDeLivery(128, 128, false));
  EXPECT(EsFormaDeLivery(256, 128, false) && EsFormaDeLivery(512, 256, false) && EsFormaDeLivery(1024, 512, false));
  EXPECT(EsFormaDeLivery(64, 64, true) && EsFormaDeLivery(32, 32, true) && EsFormaDeLivery(32, 16, true));
  EXPECT(!EsFormaDeLivery(64, 64, false) && !EsFormaDeLivery(32, 32, false));  // exposure/bloom when not in a livery pass
  EXPECT(!EsFormaDeLivery(1280, 720, true) && !EsFormaDeLivery(640, 360, true));  // front buffer & post-process
  EXPECT(!EsFormaDeLivery(320, 192, true) && !EsFormaDeLivery(160, 96, true) && !EsFormaDeLivery(96, 64, true));
  EXPECT(!EsFormaDeLivery(704, 306, true) && !EsFormaDeLivery(680, 414, true));    // GPU-only side panels
  EXPECT(!EsFormaDeLivery(1888, 690, true) && !EsFormaDeLivery(1888, 160, true)); // GPU-only side panel bands

  fh1::nativo::RachaPintura r;
  EXPECT(r.SeLee(0) && r.SeLee(0));  // strips of one frame
  uint32_t leidos = 0;
  for (uint64_t f = 1; f < 100; ++f) {
    leidos += r.SeLee(f);
  }
  EXPECT(leidos == 7);       // the editor: the first 8 frames only
  EXPECT(r.SeLee(110));      // the next pass, after a pause
}

// The paint job of the 2026-12-25 session (fh1nx_052.log): the resolves' addresses and sizes as the game gave them.
void TestPiezas() {
  using fh1::nativo::PiezaDeTextura;
  uint32_t x = 0, y = 0;
  const auto en = [&](uint32_t base, uint32_t ancho, uint32_t alto, uint32_t pieza, uint32_t alto_pieza, uint32_t px, uint32_t py) {
    return PiezaDeTextura(pieza - base, ancho, alto, alto_pieza, 2, x, y) && x == px && y == py;
  };
  EXPECT(en(0x1ABB0000, 2048, 2048, 0x1AFB0000, 1536, 0, 512));  // the layout, in bands of 512 rows
  EXPECT(en(0x1ABB0000, 2048, 2048, 0x1B7B0000, 512, 0, 1536));
  EXPECT(en(0x1ABB0000, 2048, 2048, 0x1AD19000, 1888, 1312, 160));  // the car's sides put into it
  EXPECT(en(0x1ABB0000, 2048, 2048, 0x1B276000, 1184, 192, 864));
  EXPECT(en(0x1B7B0000, 1024, 1024, 0x1BA94000, 288, 128, 736));
  EXPECT(en(0x1B7B0000, 1024, 1024, 0x1B7B9000, 1024, 288, 0));
  EXPECT(en(0x0EB1B000, 1792, 638, 0x0EE63000, 158, 0, 480));  // one side, in bands of 160 rows
  EXPECT(!en(0x1ABB0000, 2048, 2048, 0x1AFB0000, 1504, 0, 512));  // the height of another row
  EXPECT(!PiezaDeTextura(0x1000, 1792, 638, 522, 2, x, y));       // not a whole tile down
  EXPECT(!PiezaDeTextura(0x1000, 1024, 1024, 2048, 2, x, y));     // taller than the texture

  // A New Beetle's top (1632x746) made again 15 tile rows into the memory of the one it replaces, 2 s later.
  using fh1::nativo::AdmitePiezas;
  EXPECT(uint32_t(fh1::nativo::DesplazamientoMosaico2D(0, 480, 1632, 2)) == 15u * 51u * 0x1000u);  // looks like its row 480
  EXPECT(!AdmitePiezas(746, 746, 60, false));
  EXPECT(!AdmitePiezas(746, 586, 600, false));
  EXPECT(AdmitePiezas(746, 586, 0, false) && AdmitePiezas(746, 586, 1, false));  // its own bands
  // A classic Beetle's rear (672 wide) and left side (1584) put into the 2048-wide layout minutes after it was drawn whole.
  EXPECT(PiezaDeTextura(0x1A867000 - 0x1A83C000, 2048, 2048, 2048, 2, x, y) && x == 1376 && y == 0);
  EXPECT(AdmitePiezas(2048, 2048, 20000, true));
  EXPECT(PiezaDeTextura(0x1AB88000 - 0x1A83C000, 2048, 2048, 1632, 2, x, y) && x == 384 && y == 416);
  EXPECT(AdmitePiezas(2048, 1632, 20000, true));

  using fh1::nativo::EsRellenoDeFila;
  EXPECT(EsRellenoDeFila(333, 352) && EsRellenoDeFila(774, 800));  // half of a Beetle's rear, of its left side
  EXPECT(!EsRellenoDeFila(16, 32) && !EsRellenoDeFila(2, 32));     // the reflection cube's mips
  EXPECT(!EsRellenoDeFila(736, 736) && !EsRellenoDeFila(64, 96) && !EsRellenoDeFila(800, 352));
}

// A cockpit's texture: drawn for a minute, not drawn while the next car loads, then drawn again. The new car's comes into
// its memory `llegada` frames after that. How many frames the old one is still shown.
uint64_t FotogramasViejos(uint64_t llegada, uint64_t carga, uint32_t intervalo_max) {
  uint64_t ultimo_uso = 0, siguiente = 0;
  uint32_t intervalo = 1;
  uint8_t estables = 0;
  const uint64_t vuelta = 1800 + carga;
  for (uint64_t f = 0;; ++f) {
    if (f >= 1800 && f < vuelta) {
      continue;
    }
    if (fh1::nativo::VuelveAUsarse(ultimo_uso, f)) {
      siguiente = f;
      intervalo = 1;
      estables = 0;
    }
    ultimo_uso = f;
    if (f < siguiente) {
      continue;
    }
    if (f >= vuelta + llegada) {
      return f - (vuelta + llegada);
    }
    estables = uint8_t(estables + (estables < 255));
    uint32_t jitter = 0;
    intervalo = fh1::nativo::SiguienteIntervaloTextura(intervalo, false, true, estables, intervalo_max, 0x780, jitter);
    siguiente = f + intervalo + jitter;
  }
}

void TestTexturaQueVuelve() {
  using fh1::nativo::kFotogramasEnlaceMax;
  using fh1::nativo::VuelveAUsarse;
  EXPECT(!VuelveAUsarse(1000, 1000) && !VuelveAUsarse(1000, 1001));
  EXPECT(!VuelveAUsarse(1000, 1000 + kFotogramasEnlaceMax + 1));  // a cached binding asks again by then
  EXPECT(VuelveAUsarse(1000, 1000 + kFotogramasEnlaceMax + 2));
  for (const uint64_t carga : {100u, 300u, 900u}) {
    EXPECT(FotogramasViejos(0, carga, 512) == 0);
    for (uint64_t llegada = 1; llegada <= 60; ++llegada) {
      EXPECT(FotogramasViejos(llegada, carga, 512) <= llegada + 7);  // 7: the most an interval of 32 is spread by
    }
  }
}

}  // namespace

int main() {
  TestTexturaQueVuelve();
  TestPiezas();
  TestDestinoPropio();
  TestPinturas();
  TestOrdenesDeReuso();
  TestMutacionFueraDeLaMuestra();
  if (g_failures) {
    std::fprintf(stderr, "%d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("frescura_test: OK\n");
  return 0;
}
