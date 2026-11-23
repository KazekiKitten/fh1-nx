// FH1-nx - deko3d renderer: the renderer backend (DestinosNativos) on deko3d. Switch only.
//
// One class, RenderDk, in three files:
//   fh1_dk_destinos.cpp   frames and work slots, render targets, copies (resolve and clear), the output pass with
//                           the gamma ramp, statistics;
//   fh1_dk_dibujos.cpp    each draw: shaders and their DKSH, vertex input, indices, constants, state;
//   fh1_dk_texturas.cpp   game textures (fingerprints, untiling, uploads), samplers and descriptors.
//
// What it reuses from the Vulkan backend: the PM4 reading and everything above DestinosNativos is the same code
// (fh1_nativo_sistema.cpp), and the Xbox 360 arithmetic is shared (fh1_nativo_xenos.h). The decisions of each
// draw (what is skipped, which shader variant, the framing) are the Vulkan backend's, ported as they are. What is
// not: there are no pipelines, render passes or descriptor sets. Each piece of state is emitted only when it changes,
// textures are bound as handles, and uploads and descriptor writes go in the slot's pre-list (Nucleo), which runs
// before the frame's draws, as the Vulkan path's upload command buffer does.
//
// Stage P2 (docs/HowToDeko3d.md): videos, menus, the title screen, races, and the exposure read-back to guest
// memory. Not yet: cubemaps made of resolved faces, the shadow minimum, the deferred sky, early depth variants,
// resolves without copies and occlusion queries. The log of this work is docs/deko3d-devlog.md.

#pragma once

#include <atomic>

#include <deko3d.h>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "fh1_dk_copia.h"
#include "fh1_dk_dr.h"
#include "fh1_dk_entrada.h"
#include "fh1_dk_shaders.h"
#include "fh1_dk_variante.h"
#include "fh1_dk_cache_dksh.h"
#include "fh1_dk_geometria.h"
#include "fh1_dk_nucleo.h"
#include "fh1_hash_corto.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_vertices_dedupe.h"

namespace rex::memory {
class Memory;
}

namespace fh1::deko {
class BaseDeko3d;
class Compilador;
}  // namespace fh1::deko

namespace fh1::nativo {

struct EntradaShader;

// An image of the renderer: a render target, a resolved texture or a game texture.
struct ImagenDk {
  DkImage imagen{};
  deko::BloqueImagen memoria;
  DkImageType tipo = DkImageType_2D;
  DkImageFormat formato = DkImageFormat_None;
  uint32_t ancho = 0, alto = 0;
  uint32_t capas = 1;  // 6 for a cubemap, the slices of a 3D texture
  uint32_t niveles = 1;
  bool profundidad = false;
  bool viva = false;
  // Resolved with copy_dest_swap: red and blue are swapped (the fetch constant's swizzle undoes it).
  bool intercambio_rb = false;
  // FH1-nx: a resolved texture whose copy had an exponent bias holds the values before it (RGBA16F or R32F): the game
  // samples it with the opposite exp_adjust in the fetch constant (resolve -2, fetch +2), which the renderer does not
  // apply, so together they are the identity. The bias is kept to check that pairing at the fetch.
  int32_t sesgo = 0;
  uint64_t serie = 0;  // unique per creation: the key of its descriptors
  uint64_t version = 0;  // resolved textures: goes up every time a resolve writes it (the cubemaps' faces)
  // fh1_nativo_omitir_resueltas_repetidas: the serial number of the last 3D work that wrote this image (a draw into it as
  // a target, a clear, a copy into it). It only ever goes up; 0 = never written. A copy whose source has not moved
  // since the previous one into the same image is the same copy twice.
  uint64_t escritura = 0;
  // The last copy made into this image: if the guest asks for the same region of the same source again and nothing has
  // written either image since, the image already holds those pixels and the copy is not repeated (Copiar3D).
  using UltimaCopia = fh1::nativo::UltimaCopia;
  UltimaCopia ultima_copia;
  // Render targets only, and they stay with the target when its image is swapped (IntercambiarImagenes):
  //  - contenido_invalido: a resolve without copying gave this target's image to the resolved texture at
  //    resuelta_base; if the game draws on it or resolves it again without clearing, it is brought back first.
  //  - borrado_pendiente: a depth clear asked for and not done yet. It is done right after the target is next bound
  //    for drawing, so the GPU's ZCULL data (which deko3d drops whenever another depth target is bound) starts the
  //    pass valid; or before the target is copied or swapped.
  bool contenido_invalido = false;
  uint32_t resuelta_base = 0;
  bool borrado_pendiente = false;
  float borrado_z = 1.0f;
  uint8_t borrado_estencil = 0;
  float borrado_color[4] = {};  // color targets: the last clear's value (pending or done)
  // The useful area (fh1_dk_borrar_area_util): targets are max(720, pitch) tall (1280x1280 for a 1280x720 scene,
  // 320x720 for a 256x256 cubemap face), and clears only cover the rows the game uses. alto_usado: the largest draw
  // scissor bottom or resolve y1 seen (0 = not known yet, the whole target is cleared). alto_borrado: the rows the last
  // clear covered; banda_sucia: the rows below hold what was there before it, and are cleared to the same value before
  // anything reaches them (CompletarBanda), so the result is exactly a whole clear.
  uint32_t alto_usado = 0;
  uint32_t alto_borrado = 0;
  bool banda_sucia = false;
  // fh1_msaa: samples a pixel (1, 2 or 4). A multisampled target is never sampled as a texture by the game: its resolves
  // read it with Copiar3D's multisampled shaders (fs_copia_*_ms_).
  uint32_t muestras = 1;
  // Dynamic resolution (fh1_dk_dr): ancho / alto stay the GUEST's size (every rule of the renderer reads them); the
  // image itself is escala times that (ancho_h x alto_h, set by CrearImagen). H turns a guest column or row into the
  // image's, rounded the same way for both edges of a rectangle so adjacent bands meet.
  float escala = 1.0f;
  uint32_t ancho_h = 0, alto_h = 0;
  uint32_t H(uint32_t v) const { return fh1::dr::Redondear(escala, v); }
};

// A texture the game reads from its memory, with what decides when to look at its bytes again.
inline constexpr uint32_t kNivelesCuboResuelto = 16;

struct TexturaDk {
  ImagenDk imagen;
  uint64_t huella_cruda = 0;      // XXH3 of the guest bytes (base level and mips)
  uint64_t fotograma = UINT64_MAX;  // last frame it was checked
  uint64_t siguiente = 0;           // frame of the next check
  uint32_t intervalo = 1;           // frames between checks: 1 to 32
  bool con_contenido = false;       // uploaded at least once
  // fh1_nativo_huellas_muestreo: the sample fingerprint (HuellaMuestra) of the content huella_cruda describes, and
  // how many rechecks in a row took the sample alone; the checks deferred in a row by the per-frame budget.
  uint64_t huella_muestra = 0;
  bool muestra_valida = false;
  uint32_t muestras_seguidas = 0;
  uint32_t aplazamientos = 0;
  uint64_t bytes = 0;
  // A cubemap of resolved faces: the version of each face it holds, by level (FH1-nx: its mips, level * 6 + face).
  std::array<uint64_t, 6 * 16> caras_version{};
};

// The vertex input of a vertex shader with the fetches D3D patched into it (the Vulkan backend's EntradaVertices,
// as deko3d state).
// FH1-nx: what Renut's shaders read of the framing (sa2-nx render/draw.cpp, ComputeViewportSlow): with the viewport
// transform partly or wholly off the vertex shader maps its positions from pixels itself (g_ScreenSpace), over the
// whole target; viewport_size is in guest pixels.
struct EncuadreRenut {
  bool pantalla = false;  // screen_space
  float escala[2] = {1.0f, 1.0f};
  float desplazamiento[2] = {0.0f, 0.0f};
  float tamano[2] = {0.0f, 0.0f};
};

struct EntradaVerticesDk {
  std::array<DkVtxAttribState, 16> atributos{};  // by input location; the ones not given are fixed (0)
  uint32_t n_atributos = 0;                      // up to the last location used, plus one
  struct Enlace {
    uint32_t ranura = 0;   // vertex fetch constant (0-95)
    uint32_t zancada = 0;  // bytes
  };
  std::vector<Enlace> enlaces;
  std::array<DkVtxBufferState, 16> estado_bufers{};
  // FH1-nx: by GLSL input location, what the vertex shader rebuilds (fh1_dk_entrada.h), and the table it reads
  // that from (fh1::deko::PalabraEntrada, two to a word), written after SharedConstants for each draw.
  std::array<fh1::deko::EntradaVs, 16> entradas_vs{};
  std::array<uint32_t, fh1::deko::kPalabrasTablaEntradas> tabla_entradas{};
  uint64_t clave_entradas = 0;  // fh1_dk_tabla_entradas = false: the inputs' part of the variant key (0: none)
  // FH1-nx: SharedConstants.bound_fetch by vfetchBound's input index, and the fetch slots they name (bit k of word
  // k / 32): the shader reads them through the memory window.
  std::array<std::array<uint32_t, 4>, 16> atados{};
  uint32_t ranuras_atadas[3] = {};
  struct Atributo {
    uint32_t ubicacion, enlace, offset;
  };
  std::vector<Atributo> lista;  // for the diagnostics: the position's stream
};

// FH1-nx: the host format of a guest color render target format; DkImageFormat_None if not supported yet.
DkImageFormat FormatoDestinoColor(uint32_t formato);

class RenderDk final : public DestinosNativos {
 public:
  // FH1-nx: `paquete` holds the game shaders' GLSL (fh1_dk_shaders.h); it outlives the renderer.
  RenderDk(deko::BaseDeko3d& proveedor, rex::memory::Memory* memoria, const fh1::deko::PaqueteGlsl& paquete);
  ~RenderDk() override;

  // ---- DestinosNativos (fh1_dk_destinos.cpp, except Dibujar)
  bool Copiar(const RegistrosCopia& registros) override;
  bool Presentar(rex::ui::Presenter* presentador, const TexturaSwap& swap, uint32_t ancho, uint32_t alto) override;
  void RampaGamma(const std::array<std::array<uint16_t, 3>, 256>& rampa) override;
  void EmpezarOclusion(uint32_t base) override { (void)base; }
  bool TerminarOclusion(uint32_t base, uint64_t& muestras) override {
    (void)base;
    muestras = 0;
    return false;  // not measured yet: the system answers the game with its "visible" value
  }
  void EstadisticasOclusion(uint64_t valores[5]) const override;
  bool Dibujar(const PeticionDibujo& peticion) override;  // fh1_dk_dibujos.cpp
  EstadisticasDibujos EstadisticasDeDibujos() const override;
  void EsperarSubidas() override {}  // vertices are copied on the ring thread, before Dibujar returns
  uint64_t CopiasProfundidad() const override { return copias_profundidad_; }
  uint64_t BorradosProfundidad() const override { return borrados_profundidad_; }
  void Estadisticas(uint64_t& copias, uint64_t& borrados, uint64_t& presentados, uint64_t& rechazos) const override;
  void TiempoGpu(uint64_t& nanosegundos, uint64_t& trabajos) const override;
  void InformeDeCuelgue() override;
  bool LeerResueltaEntera(uint32_t direccion, std::vector<uint8_t>& texeles, uint32_t& ancho, uint32_t& alto,
                          uint32_t& formato) override;
  std::vector<uint32_t> DireccionesResueltas() const override;
  uint64_t MarcaGpuFinalNs() const override { return 0; }
  uint64_t TrabajosMarcasPrecisas() const override { return 0; }
  void EsperasGpu(uint64_t& veces, uint64_t& nanosegundos) const override;
  void DuracionTrabajosGpu(uint64_t& veces, uint64_t& nanosegundos) const override { veces = nanosegundos = 0; }
  void CosteGrabar(uint64_t coste[6]) const override;
  void TiempoGpuPorCategoria(std::array<uint64_t, kGpuCategorias>& nanosegundos) const override {
    nanosegundos = gpu_categorias_ns_;
  }
  void EstadisticasPipeline(std::array<uint64_t, kGpuCategorias>& fragmentos,
                            std::array<uint64_t, kGpuCategorias>& vertices,
                            std::array<uint64_t, kGpuCategorias>& primitivas) const override;
  void CopiasPorTamano(std::array<uint64_t, 4>& copias, std::array<uint64_t, 4>& pixeles) const override;
  void EstadisticasPorShader(std::vector<uint64_t>& fragmentos, std::vector<uint64_t>& dibujos,
                             uint64_t& fotogramas) const override;
  void IntervalosEntreSwaps(std::array<uint64_t, kCubetasSwap>& cubetas, uint64_t& solapes,
                            double& peor_ms) const override;
  void CostePresentar(uint64_t coste[12]) const override;

 private:
  // ---- Frames and work slots (fh1_dk_destinos.cpp)
  // Opens a work slot if none is open: everything recorded goes into one.
  void AsegurarTrabajo();
  // Closes the open slot and submits it (the fence, then the pre-list and the commands).
  void CerrarTrabajo();
  // The upload ring of the slot is full: submit and continue in the next slot.
  bool CambiarDeRanura();
  // Everything the draw path remembers having emitted is forgotten: the next draw emits its state again. After a
  // new command list, a clear, a copy, the output pass.
  void OlvidarEstado();
  // Recorded before anything of a frame's first slot: what the previous frame's output sampled is read, and the
  // tiled cache stays off (deko3d never writes it: HowToDeko3d.md, section 6, item 7).
  void InicioDeTrabajo();
  // A Full barrier: transfers (copies, blits) are ordered against the 3D engine (HowToDeko3d.md, section 5.6).
  void BarreraTransferencia();
  // The barriers around copy engine transfers (copies, read-backs), only where there is a hazard: before a transfer
  // if 3D work was recorded since the last barrier, and after one before the next 3D work (HayTrabajo3D). The copy
  // engine runs its transfers one after another (non-pipelined, with flush), so transfers need nothing between them.
  void AntesDeTransferir();
  void AntesDe3D();
  bool trabajo_3d_sin_barrera_ = true;  // 3D work since the last Full barrier
  bool transferencia_sin_barrera_ = false;  // a transfer since the last Full barrier
  // A depth target's content changed behind the GPU's ZCULL data (a swap of images, a restore by copy): the next 3D
  // work invalidates it first (HowToDeko3d.md, section 6, item 6: deko3d only drops it when another address is bound).
  bool invalidar_zcull_ = false;
  // Copies on the 3D engine (Copiar3D): a resolve as a draw that reads the source with texelFetch and writes the
  // destination as a render target (depth through gl_FragDepth). The 3D engine is several times faster than the copy
  // engine (0.78 ms per Mpixel), keeps compressed images compressed, and orders against draws with Fragments barriers
  // instead of Full ones. rop_sin_barrera_: render target writes since the last barrier that made them visible to
  // sampling; copia3d_pendiente_: a copy since then, which the next draw or clear waits for.
  bool Copiar3D(const ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto, ImagenDk& destino,
                uint32_t dx, uint32_t dy, float escala = 1.0f, const DkShader* fs = nullptr, uint32_t ranura_estencil = 0);
  bool rop_sin_barrera_ = true;
  bool copia3d_pendiente_ = false;
  uint64_t copias_3d_ = 0, barreras_fragmentos_ = 0;
  DkShader fs_copia_color_{}, fs_copia_profundidad_{};
  // Dynamic resolution: a colour copy between two scales (a bilinear stretch on the 3D engine, kFsCopiaEstirada).
  DkShader fs_copia_estirada_{};
  bool fs_copia_estirada_valido_ = false;
  bool fs_copia_color_valido_ = false, fs_copia_profundidad_valido_ = false;
  // fh1_msaa: the same copies reading a multisampled source (sampler2DMS): color averaged over the samples or one of
  // them (seleccion_muestras_ = the resolve's RB_COPY_CONTROL sample select, set by Copiar), depth sample 0.
  DkShader fs_copia_color_ms_{}, fs_copia_profundidad_ms_{};
  bool fs_copia_ms_valido_ = false;
  uint32_t seleccion_muestras_ = 6;
  // The multisample state the GPU has (1, 2 or 4; 0xFF: not known, after the start of a work). Every pass or clear that
  // binds a target sets the one of its samples, every other bind (copies, the output pass) the 1x one.
  uint32_t ms_actual_ = 1;
  void FijarMuestras(uint32_t n);
  // fh1_msaa, live: the value in force (0, 2 or 4). It changes only at the end of a Swap (AplicarMsaaPedido), so a frame
  // never mixes counts. ms_usado_: the multisample state has been touched (MSAA was on at some time): until then
  // nothing is bound, as before the option existed.
  int32_t msaa_ = 0;
  bool ms_usado_ = false;
  bool fs_copia_ms_intentado_ = false;
  // The samples a pass or resolve with this RB_SURFACE_INFO has here: 1 (MSAA off, or a 1x surface), else the game's
  // count (2 or 4) at most msaa_.
  uint32_t MuestrasDeSuperficie(uint32_t rb_surface_info) const;
  // At the end of a Swap: when fh1_msaa was changed (the menu), the multisampled targets go (they are made again at
  // the new count when a pass asks for them) and the multisampled copy shaders are compiled if needed.
  void AplicarMsaaPedido();
  bool CompilarCopiasMs();
  // A multisampled target made: its single-sample twin (same base, format and pitch) is not used any more and goes at
  // the end of the next Swap (about 25 MB for the scene's), unless its image is held by a resolve without a copy.
  bool ms_gemelos_pendientes_ = false;
  void SoltarGemelos1x();
  uint64_t pases_ms_ = 0, copias_ms_ = 0;  // for the report
  deko::Subida Reservar(uint32_t bytes, uint32_t alineacion);

  // ---- Render targets and resolved textures (fh1_dk_destinos.cpp)
  ImagenDk* DestinoColor(uint32_t base, uint32_t formato, uint32_t pitch, uint32_t muestras = 1);
  ImagenDk* DestinoProfundidad(uint32_t base, uint32_t formato, uint32_t pitch, uint32_t muestras = 1);
  // The resolved texture at that address, if one exists and has content.
  const ImagenDk* TexturaResuelta(uint32_t direccion);
  struct Resuelta {
    ImagenDk imagen;
    uint32_t formato_guest = 0;
    bool escrita = false;
  };
  Resuelta* ObtenerResuelta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t formato, bool intercambio_rb,
                            bool profundidad, int32_t sesgo = 0, float escala = 1.0f);
  bool CrearImagen(ImagenDk& imagen, DkImageType tipo, DkImageFormat formato, uint32_t ancho, uint32_t alto,
                   uint32_t capas, uint32_t niveles, uint32_t flags, const char* que, uint32_t muestras = 1,
                   float escala = 1.0f);
  // Dynamic resolution (fh1_dk_destinos.cpp, "Dynamic resolution"): the scale a render target of this pitch and sample
  // count is made at now (1 for everything but the screen-sized targets), the governor at each Swap, and the targets
  // dropped when the scale changes.
  float EscalaDeClase(uint32_t pitch, uint32_t muestras) const;
  void GobernarResolucion();
  void SoltarDestinosEscalados();
  void DestruirImagen(ImagenDk& imagen);
  // A new render target starts as the Vulkan path's: color 0, depth 1 and stencil 0.
  void PrepararDestino(ImagenDk& imagen);
  bool Rectangulo(const RegistrosCopia& reg, uint32_t pitch, int32_t& x0, int32_t& y0, int32_t& x1, int32_t& y1);
  void BorrarProfundidad(const RegistrosCopia& reg, uint32_t pitch);
  void CopiarProfundidad(const RegistrosCopia& reg, uint32_t pitch, bool borrara);
  // fh1_nativo_omitir_resueltas_repetidas: true when `destino` already holds this exact copy (same source region, same
  // place, same scale, and neither image written since it was made); `guardar` remembers it as the destination's last
  // copy (Copiar3D records one after a copy it made).
  bool CopiaRepetida(const ImagenDk& origen, ImagenDk& destino, uint32_t x0, uint32_t y0, uint32_t ancho,
                     uint32_t alto, uint32_t dx, uint32_t dy, float escala, bool guardar);
  // A pending depth clear (ImagenDk::borrado_pendiente) recorded now on its own: before a copy or a swap reads it.
  void HacerBorradoPendiente(ImagenDk& destino);
  // The rows of a clear: the useful area, if known.
  uint32_t AltoDeBorrado(const ImagenDk& destino) const;
  // The clear of a bound target (index `i` among the bound colors, or depth) on rows [desde, hasta).
  void BorrarFilas(ImagenDk& destino, uint32_t i, uint32_t desde, uint32_t hasta);
  // Something is about to reach row `hasta` of a target: its useful area grows, and the rows its last clear left are
  // cleared first. `ligado`: bound in the current pass at index `i` (color) or as depth.
  void CompletarBanda(ImagenDk& destino, uint32_t hasta, bool ligado, uint32_t i);
  // The bound pass's targets (EmpezarPase), for CompletarBanda in each draw.
  std::array<ImagenDk*, 5> imagenes_pase_{};
  // fh1_nativo_frontal_perezoso: the resolve of the scene to the front buffer is not copied. The Swap paints from the
  // render target (its clear is deferred until it is bound again, after the output pass); anything that would change
  // the target first, or a draw that samples the front buffer, makes the copy then (MaterializarFrontal).
  struct Frontal {
    bool pendiente = false;
    uint32_t base = 0;
    ImagenDk* destino = nullptr;
    Resuelta* resuelta = nullptr;
    uint32_t ancho = 0, alto = 0;
  } frontal_;
  uint32_t ultimo_frontal_ = 0;       // the front buffer of the last Swap
  uint32_t frontal_obsoleta_ = 0;     // painted from its target: the texture itself was not written
  bool frontal_apagado_ = false;      // a late read showed up: copies from then on
  uint64_t frontales_ahorrados_ = 0, frontales_copiados_ = 0, bandas_completadas_ = 0;
  void MaterializarFrontal();
  // Before a target's content changes (a pass binds it, a clear, a band): the pending front copy from it is made.
  void AntesDeCambiarDestino(const ImagenDk* destino) {
    if (frontal_.pendiente && frontal_.destino == destino) {
      MaterializarFrontal();
    }
  }
  // The images (and descriptors) of a render target and a resolved texture of the same size and format change places:
  // the resolve without a copy.
  void IntercambiarImagenes(ImagenDk& destino, ImagenDk& resuelta);
  // A render target whose content went to a resolved texture in a swap gets it back (copy), before it is drawn on or
  // resolved again; or, for the shadow map's car pass while the shadow minimum is applied, a clear instead.
  void RestaurarContenido(ImagenDk& destino, bool para_resolver);

  // ---- fh1_nativo_sombra_minimo (fh1_dk_destinos.cpp), the Vulkan backend's, ported with its guards: the shadow
  // map's car pass is drawn over a cleared target instead of the world copied back (1600x1600), and the draws that
  // sample the texture with the cars take the minimum with the world's (tfetch2DSombraMin, spec bit 23). It watches
  // kSombraMinimoCiclos clean cycles before applying and switches off for the session at the first difference.
  void SombraMinimoTrasIntercambio(const ImagenDk& destino, uint32_t base, bool borrara);
  bool SombraMinimoEnVezDeRestaurar(ImagenDk& destino);
  void SombraMinimoCopiaDesde(const ImagenDk& origen);
  void SombraMinimoAntesDeBorrar(const ImagenDk& destino);
  void SombraMinimoResueltaEscrita(uint32_t base);
  void SombraMinimoDiferencia(const char* motivo, uint32_t dato);
  void SombraMinimoNoApto(const char* motivo, uint32_t dato);
  void SombraMinimoFalloCiclo(const char* motivo, uint32_t dato, bool permanente);
  bool SombraMinimoEncendido() const;
  bool PaseDeCochesSombra(const ImagenDk* profundidad, bool solo_profundidad);
  void DibujoDeCochesSombra(bool exacto, uint32_t control_z);
  uint32_t DireccionSombraCoches() const;
  const ImagenDk* CompaneraSombraCoches(bool capaz, uint32_t ps);
  enum : uint32_t { kSmLibre = 0, kSmTrasMundo = 1, kSmCoches = 2 };
  enum : uint32_t { kSmMirando = 0, kSmAplicando = 1, kSmApagada = 2 };
  uint32_t sm_estado_ = kSmLibre, sm_fase_ = kSmMirando;
  const ImagenDk* sm_destino_ciclo_ = nullptr;
  const ImagenDk* sm_destino_ = nullptr;
  uint32_t sm_mundo_ciclo_ = 0, sm_mundo_ = 0, sm_coches_ = 0;
  bool sm_ciclo_limpio_ = false, sm_ciclo_borrado_ = false, sm_mundo_reescrito_ = false, sm_encendido_ = false;
  bool sm_virtual_ = false, sm_virtual_valida_ = false;
  bool pase_coches_sombra_ = false;
  uint64_t sm_limpios_seguidos_ = 0, sm_ciclos_ = 0, sm_ciclos_aplicados_ = 0, sm_diferencias_ = 0;
  uint64_t sm_dibujos_coches_ = 0, sm_dibujos_no_exactos_ = 0, sm_lecturas_minimo_ = 0, sm_lecturas_si_misma_ = 0;
  uint64_t sm_lecturas_normales_ = 0, sm_lecturas_a_destiempo_ = 0, sm_lecturas_incapaces_ = 0;
  uint64_t intercambios_ = 0, restauraciones_ = 0, borrados_aplazados_ = 0, cubos_refrescados_ = 0;
  uint64_t informe_intercambios_ = 0, informe_restauraciones_ = 0, informe_cubos_ = 0, informe_cielos_ = 0;
  bool Rechazar(uint32_t causa, const char* texto);
  void Avisar(uint32_t causa, const char* texto);

  // ---- Read-back of small resolved textures to guest memory (fh1_dk_destinos.cpp). The game measures the
  // scene's brightness for its automatic exposure by reading the 64x64 resolves on the CPU; without them it reads
  // stale memory, takes the scene for very dark and opens the exposure all the way (washed-out image, white sky).
  // The rectangle is copied to a CPU-cached block in the same work and written to guest memory, tiled and in the
  // guest's byte order, once that work's fence has passed: the Vulkan path's LeerResuelta and EscribirLecturas.
  void LeerResuelta(const RegistrosCopia& reg, const ImagenDk& imagen, int32_t x0, int32_t y0, uint32_t dx,
                    uint32_t dy, uint32_t ancho, uint32_t alto);
  // The read-backs of work slot `ranura`, whose fence has passed.
  void EscribirLecturas(uint32_t ranura);
  // Those of the submitted works whose fence has passed, without waiting (once per frame).
  void EscribirLecturasTerminadas();
  // GPU time by category, as the Vulkan path's C2 report: a timestamp each time the category changes (a pass with
  // other targets, a copy, a clear), kMarcasPorRanura at most per work, in the core's report block. `categoria` is
  // one of kGpu* (fh1_nativo_peticion.h) or kGpuFin, the end of the work.
  void MarcarGpu(uint32_t categoria);
  // The marks of the work last recorded in slot `ranura`, once its fence has passed: time per category, the whole
  // work, and the GPU idle gap since the previous work.
  void LeerMarcasGpu(uint32_t ranura);
  struct LecturaDk {
    uint32_t offset = 0;  // in the slot's part of lectura_bloque_
    uint32_t base = 0;    // RB_COPY_DEST_BASE
    int32_t x0 = 0, y0 = 0;  // texel of the texture where the rectangle starts
    uint32_t ancho = 0, alto = 0;
    uint32_t pitch = 0, alto_destino = 0;  // RB_COPY_DEST_PITCH
    uint32_t info = 0;                     // RB_COPY_DEST_INFO
    bool congelada = false;                // recorded just after a change of scale: measured and logged, not written to the game
  };
  struct LecturasRanura {
    std::vector<LecturaDk> pendientes;
    uint64_t trabajo = 0;  // the work they were recorded in
    uint32_t usados = 0;   // bytes of the slot's part of lectura_bloque_
  };

  // ---- Output (fh1_dk_destinos.cpp)
  bool CrearShadersSalida();
  const DkShader* ShaderRampa(uint32_t variante);
  bool PintarSalida(DkImage& salida, uint32_t ancho_salida, uint32_t alto_salida, const ImagenDk& origen, uint32_t ancho,
                    uint32_t alto);
  // SMAA on the output (fh1_dk_smaa.cpp): origen (ancho x alto) smoothed into smaa_salida_.
  bool CrearShadersSmaa();
  bool CrearImagenesSmaa(uint32_t ancho, uint32_t alto);
  bool AplicarSmaa(const ImagenDk& origen, uint32_t ancho, uint32_t alto, const ImagenDk*& resultado);
  void RecalcularRampa();
  void GuardarCacheSiHaceFalta(bool ya);
  void InformePeriodico();

  // ---- The deferred sky (fh1_nativo_cielo_aplazado, fh1_dk_dibujos.cpp): the scene's sky dome, painted first on
  // an empty depth buffer and then mostly covered, is recorded after the opaque draws of its pass instead, where the
  // depth test discards what the world covers. The same image (the Vulkan path explains why), with the same guard: 90
  // frames with exactly one dome before deferring, and off for the session if two show up in one frame.
  void EmitirCieloPendiente();
  void CerrarFotogramaDeLaGuardiaDelCielo();

  // ---- Draws (fh1_dk_dibujos.cpp)
  const EntradaVerticesDk* EntradaDe(const PeticionDibujo& p);
  uint64_t ClaveEntrada(const PeticionDibujo& p) const;
  bool CalcularEntrada(const PeticionDibujo& p, EntradaVerticesDk& entrada);
  uint32_t CalcularEncuadre(const PeticionDibujo& p, uint32_t vte, uint32_t modo_sc, float viewport[6],
                            EncuadreRenut& renut, DkScissor& tijera);
  bool EmpezarPase(const uint64_t claves[5], uint32_t pitch);
  // The DKSH of a library shader for that specialization value (masked) and, for a vertex shader, the
  // interpolators it keeps. nullptr if it cannot be had (logged once).
  // `variante_ps` (pixel shaders): kVariante* flags (fh1_dk_dibujos.cpp), part of the DKSH cache key; 0 is the
  // library's shader as is.
  // FH1-nx: the DKSH of a game shader's variant: the specialization constants it declares at `valores` (the rest
  // at their defaults) and, for a vertex shader, its inputs rebuilt from the draw's table (RemapearEntradas).
  // nullptr if it cannot be compiled (logged once).
  const DkShader* ShaderDe(const EntradaShader& entrada, std::span<const fh1::deko::ConstanteEspecializacion> valores,
                           const EntradaVerticesDk* entrada_vs = nullptr, bool especulativa = false);
  const DkShader* ShaderDeLento(const EntradaShader& entrada, std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                const EntradaVerticesDk* entrada_vs, bool especulativa);
  struct UltimaBusquedaShader {
    const EntradaShader* entrada = nullptr;
    const DkShader* resultado = nullptr;
    uint64_t clave_entradas = 0;
    uint32_t n = 0;
    std::array<fh1::deko::ConstanteEspecializacion, 48> valores{};
  };
  std::array<UltimaBusquedaShader, 4> ultima_busqueda_{};
  // FH1-nx: a game shader's GLSL (from the package, by the container's hash), the constants it declares and what it
  // binds. `listo` once read; `glsl` empty if the package does not have it.
  struct InfoShader {
    bool listo = false;
    std::string glsl;
    std::vector<fh1::deko::ConstanteEspecializacion> declaradas;
    fh1::deko::UsoShader uso;
  };
  InfoShader& InfoDe(const EntradaShader& entrada);
  void RecogerCompilaciones();

  // ---- Textures, samplers and descriptors (fh1_dk_texturas.cpp)
  struct FormatoDk {
    DkImageFormat formato = DkImageFormat_None;
    uint8_t bloque = 1;        // texels per block side
    uint8_t bytes = 1;         // bytes per block
    uint8_t unidad_orden = 0;  // 0 = no byte swap, else 2 or 4 bytes
    uint16_t swizzle_host = 0;
  };
  static bool FormatoDe(uint32_t formato, FormatoDk& f);
  // FH1-nx: the host format of a gamma (sRGB) or signed (snorm) fetch of `f`; None if there is none.
  static DkImageFormat FormatoGamma(DkImageFormat f);
  static DkImageFormat FormatoConSigno(DkImageFormat f);
  static uint32_t CanalesDe(DkImageFormat f);
  static void SesgadaAConSigno(uint8_t* datos, size_t bytes, DkImageFormat f);
  // The descriptor slot of the texture a fetch constant names (0 = the empty one of that type), with what the shader
  // needs: the host size (1/size) and whether it is sampled without filtering (depth).
  // `valido_hasta`: the last frame the answer holds without asking again (a game texture until its next fingerprint
  // check; resolved textures and cubemaps, this frame only).
  uint32_t PrepararTextura(const uint32_t* f, uint16_t tipo_shader, uint32_t& ancho, uint32_t& alto, bool& puntual,
                           uint64_t& valido_hasta);
  uint32_t VistaDe(const ImagenDk& imagen, uint32_t swizzle_guest, uint16_t swizzle_host);
  uint32_t SamplerDe(const uint32_t* f, bool puntual);
  uint32_t VaciaDe(uint16_t tipo_shader) const;
  bool LeerNivel(uint64_t direccion, bool mosaico, uint32_t pitch_bloques, uint64_t fila_bytes, const FormatoDk& tf,
                 uint32_t ox, uint32_t oy, uint32_t bx, uint32_t by, uint32_t bx_host, uint8_t* destino);
  bool LeerVolumen(const uint32_t* f, const FormatoDk& tf, uint32_t bloques_x, uint32_t bloques_y, uint32_t fondo,
                   uint32_t bloques_x_host, uint32_t bloques_y_host, uint32_t pitch_bloques, bool mosaico,
                   uint8_t* datos);
  bool CrearVacias();
  uint32_t ReservarDescriptorImagen();
  void LiberarDescriptoresDe(uint64_t serie);
  void EscribirDescriptorImagen(uint32_t ranura, const DkImageView& vista);
  void SoltarTexturasSiHaceFalta();
  uint64_t siguiente_intento_descriptores_ = 0;

  deko::BaseDeko3d& proveedor_;
  const fh1::deko::PaqueteGlsl& paquete_;
  deko::Compilador& compilador_;
  rex::memory::Memory* memoria_;
  deko::Nucleo nucleo_;  // the ring thread's

  // Work slots and frames
  uint64_t trabajo_ = 0;
  uint64_t fotograma_ = 1;
  uint64_t serie_imagenes_ = 0;

  // Render targets, resolved textures
  std::unordered_map<uint64_t, ImagenDk> destinos_;
  std::unordered_map<uint64_t, ImagenDk> profundidades_;
  std::unordered_map<uint32_t, Resuelta> resueltas_;
  // FH1-nx (fh1_dk_conservar_resueltas): the resolved textures an address had before another size or format took
  // it, kept to be taken back instead of creating an image again (FH1 alternates them every frame).
  std::unordered_multimap<uint32_t, Resuelta> resueltas_aparcadas_;
  // Read-backs: kBytesLecturaRanura per work slot in one CPU-cached, GPU-uncached block
  std::vector<LecturasRanura> lecturas_;
  DkMemBlock lectura_bloque_ = nullptr;
  uint8_t* lectura_cpu_ = nullptr;
  DkGpuAddr lectura_gpu_ = 0;
  uint64_t lecturas_hechas_ = 0, lecturas_escritas_ = 0, lecturas_sin_sitio_ = 0;
  std::unordered_map<uint32_t, float> media_lectura_;  // per RB_COPY_DEST_BASE: the mean byte of its last read-back written to the game
  uint32_t lecturas_registradas_ = 0;                    // frozen read-backs logged (capped)
  // GPU time: timestamps at the start and the end of each work's command list (the pre-list's uploads before it are
  // not counted). Totals since start, as TiempoGpu gives them.
  std::vector<std::vector<uint8_t>> marcas_;  // per slot: the category starting at each timestamp
  uint64_t gpu_ns_ = 0, gpu_trabajos_ = 0;
  std::array<uint64_t, kGpuCategorias> gpu_categorias_ns_{};
  uint64_t marca_fin_previa_ = 0;  // raw end timestamp of the last work read
  std::atomic<double> hueco_gpu_ms_{0.0};  // the last gap between two works (read by the profiler window)
 public:
  double HuecoGpuMs() const override { return hueco_gpu_ms_.load(std::memory_order_relaxed); }
  double CuadrosSobre50() const override { return sobre_50_pct_.load(std::memory_order_relaxed); }
 private:
  std::atomic<double> sobre_50_pct_{0.0};
  // The report's detail (2026-11-13): draws by the bound pass's GPU category, depth-only draws outside the shadow
  // maps, and every frame's time in the interval (for its percentiles).
  std::array<uint64_t, kGpuCategorias> dibujos_cat_{}, informe_dibujos_cat_{};
  uint64_t dibujos_solo_z_ = 0, informe_solo_z_ = 0;
  std::vector<uint32_t> cuadros_us_;
  // fh1_nativo_saltar_borrados_repetidos: per image (its serie), the last clear value while nothing has been
  // drawn since (the global draw count then).
  struct EstadoBorrado {
    uint64_t valor = 0;
    uint64_t dibujos = UINT64_MAX;
    // FH1-nx: the rows that clear covered (untiled tiling clears one band at a time). A repeated clear is skipped only
    // if these rows hold the rows it asks for: each tile's resolve clears its own band with the same value and no
    // draw in between, and keyed on the target alone the second and third bands were never cleared.
    int32_t desde = 0;
    int32_t hasta = INT32_MAX;
    int32_t izquierda = 0;
    int32_t derecha = INT32_MAX;
    bool Cubre(int32_t a, int32_t b, int32_t i, int32_t d) const {
      return desde <= a && hasta >= b && izquierda <= i && derecha >= d;
    }
  };
  std::unordered_map<uint64_t, EstadoBorrado> borrado_previo_;
  uint64_t borrados_saltados_ = 0;
  // Pixel shader variants in use (report): early depth, glow natural or soft.
  uint64_t dibujos_z_temprana_ = 0, dibujos_resplandor_ = 0;
  // fh1_dk_recorte_faros: headlight pool passes cut to their light, off screen, left full screen; pixels not drawn.
  uint64_t faros_vistos_ = 0, faros_fuera_ = 0, faros_sin_recorte_ = 0, faros_pixeles_ahorrados_ = 0;

  // Textures, samplers, descriptors. Image descriptors: 0-2 the empty 2D, 3D and cube textures, then on demand.
  // A freed slot waits for the fence of the slot it was freed in.
  std::unordered_map<uint64_t, TexturaDk> texturas_;
  CacheDirecta<uint64_t, TexturaDk> cache_texturas_;  // forgets a key on erase
  uint64_t bytes_texturas_ = 0;
  // Texture checks (the Vulkan path's C3): the sampled recheck of stable textures (fh1_nativo_huellas_muestreo,
  // its guard: the first kMuestrasAComprobar stable rechecks compute both hashes) and the per-frame budget
  // (fh1_nativo_huellas_kb_fotograma). Counters are totals.
  static constexpr uint64_t kMuestrasAComprobar = 3000;
  static constexpr uint32_t kAplazamientoMax = 8;
  // Guest addresses whose sample missed a change the whole hash saw: always rechecked whole (at most this many,
  // then sampling is off for all).
  static constexpr size_t kBasesSinMuestraMax = 4;
  std::unordered_set<uint32_t> bases_sin_muestra_;
  int32_t muestreo_huellas_ = -1;  // -1: not read yet; 0: off; N: 1 in N stable rechecks is whole
  uint64_t presupuesto_huellas_ = 0;  // bytes per frame, 0 = no limit
  uint64_t fotograma_huellas_ = 0, bytes_huella_fotograma_ = 0;
  uint64_t muestras_comprobadas_ = 0, muestras_aciertos_ = 0, muestras_distintas_ = 0;
  uint64_t bytes_huella_ = 0, bytes_ahorrados_muestra_ = 0, huellas_aplazadas_ = 0;
  uint64_t informe_bytes_huella_ = 0, informe_bytes_ahorrados_muestra_ = 0, informe_muestras_aciertos_ = 0;
  uint64_t informe_huellas_aplazadas_ = 0;
  std::unordered_map<uint64_t, uint32_t> vistas_;                  // (serie, swizzles) -> descriptor
  CacheDirecta<uint64_t, uint32_t> cache_vistas_;                 // forgets a key on erase
  std::unordered_map<uint64_t, std::vector<uint64_t>> vistas_por_serie_;
  std::vector<uint32_t> descriptores_libres_;
  std::vector<std::vector<uint32_t>> descriptores_por_liberar_;  // per work slot
  uint32_t siguiente_descriptor_ = 8;
  std::unordered_map<uint32_t, uint32_t> samplers_;  // key -> descriptor
  uint32_t siguiente_sampler_ = 1;
  std::array<ImagenDk, 3> vacias_;
  ImagenDk mascara_luz_;  // FH1-nx: the shadow mask with shadows off: every pixel lit (descriptor kRanuraMascaraLuz)
  uint64_t mascara_resuelta_en_ = 0;  // the frame of the game's last resolve of the mask
  std::vector<uint8_t> temporal_;  // untiled texture levels before they go to the upload ring
  // Per fetch constant, within one frame: the slot, the size and whether it is a point sample.
  struct CacheFetch {
    std::array<uint32_t, 6> fetch{};
    uint64_t fotograma = UINT64_MAX;
    uint64_t valido_hasta = 0;
    uint64_t generacion = 0;
    uint32_t ranura = 0, sampler = 0, ancho = 0, alto = 0;
    uint16_t tipo = 0;  // FH1-nx: the dimension it was prepared for (D3DXPARAMETER_TYPE)
  };
  std::array<CacheFetch, 512> cache_fetch_{};
  uint64_t generacion_texturas_ = 1;  // goes up when a resolved texture appears or changes size

  // Shaders
  std::unordered_map<const EntradaShader*, InfoShader> info_shaders_;
  CacheDirecta<const EntradaShader*, InfoShader> cache_info_;  // fh1_hash_corto.h: never erased
  // FH1-nx: by the shader and a hash of its variant's inputs (the declared constants' values and the vertex inputs).
  struct ClaveCargado {
    const EntradaShader* entrada;
    uint64_t variante;
    bool operator==(const ClaveCargado&) const = default;
  };
  struct HashCargado {
    size_t operator()(const ClaveCargado& c) const {
      return std::hash<const void*>()(c.entrada) ^ size_t(c.variante * 0x9E3779B97F4A7C15ull);
    }
  };
  std::unordered_map<ClaveCargado, std::unique_ptr<DkShader>, HashCargado> cargados_;  // nullptr: failed
  CacheDirecta<ClaveCargado, std::unique_ptr<DkShader>> cache_cargados_;  // never erased
  // ShaderDe: the variant of a shader and a list of values, memoised (fh1_dk_variante.h).
  fh1::deko::MemoVariantes<EntradaShader> memo_variantes_;
  // FH1-nx: shaders compiling in the background, by the key of their DKSH (ShaderDe).
  std::unordered_map<ClaveCargado, uint64_t, HashCargado> esperando_compilacion_;
  deko::CacheDksh cache_;
  // FH1-nx: what the console compiled itself (its cache/fh1_dksh.bin and the compiles since), the only part saved:
  // cache_ also holds the PC's shadercache_dksh.bin (tools/dksh_precompile), ~30 MB that is never rewritten.
  deko::CacheDksh cache_propia_;
  // FH1-nx: one line per variant compiled since the last save, for cache/fh1_variants.txt (GuardarCacheSiHaceFalta):
  // "V|P <shader hash> <id>=<value>,... [<remap>,... x16]" (tools/dksh_precompile reads it).
  std::string variantes_nuevas_;
  bool cache_sucia_ = false;
  std::thread guardando_;  // writes the cache file (GuardarCacheSiHaceFalta)
  uint64_t cache_guardada_ns_ = 0;
  uint32_t compilados_en_el_acto_ = 0, compilados_en_fondo_ = 0, aciertos_cache_ = 0;
  uint64_t dibujos_esperando_shader_ = 0;
  // Specialised variants (ShaderDe `especulativa`): the GLSL of one is built on the render thread and a compile takes the
  // CPU of a core, so a frame builds a few and a few compiles are in flight; the draws use the generic shader meanwhile.
  // The first run with the p4 package queued ~600 at once (veinte39: 11-17 FPS for ten minutes, the cache cold).
  struct Diferida {
    ClaveCargado clave{nullptr, 0};
    uint64_t hasta = 0;  // the frame before which it is not asked for again
  };
  static constexpr unsigned kBitsDiferidas = 10;
  std::array<Diferida, size_t(1) << kBitsDiferidas> diferidas_{};  // variants the compile limit turned away
  uint32_t textos_especulativos_cuadro_ = 0;
  uint64_t ultima_compilacion_especulativa_ns_ = 0;
  std::unordered_set<ClaveCargado, HashCargado> recetas_anotadas_;  // variants already in variantes_nuevas_
  uint64_t compilaciones_encoladas_ = 0, compilaciones_terminadas_ = 0;
  bool cubo_sin_caras_avisado_ = false;
  // FH1-nx: textures of resolved pieces (ResueltaCompuesta), by base, and the fetches whose size is not the resolved
  // texture's that made none (logged once each).
  static constexpr uint32_t kPiezasCompuesta = 8;
  struct Compuesta {
    ImagenDk imagen;
    std::array<uint64_t, kPiezasCompuesta> versiones{};
    uint64_t fotograma = UINT64_MAX;
  };
  std::unordered_map<uint32_t, Compuesta> compuestas_;
  std::unordered_set<uint32_t> tamanos_avisados_, formatos_avisados_, copias_z_avisadas_, ajustes_avisados_;
  std::unordered_set<uint64_t> msaa_avisados_;  // FH1-nx: 4x MSAA clears drawn into a 1x target, once each
  const ImagenDk* ResueltaCompuesta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t pitch, bool mosaico);
  // FH1-nx: resolved float textures scaled for an exp_adjust that does not undo their bias (ResueltaEscalada), by
  // base and exp_adjust.
  struct Escalada {
    ImagenDk imagen;
    uint64_t serie = UINT64_MAX, version = UINT64_MAX;
  };
  std::unordered_map<uint64_t, Escalada> escaladas_;
  // The image a derived texture (ResueltaEscalada, ResueltaBytesProfundidad) is drawn into: made again when the source's size,
  // scale or the format changes, at the source's scale. `nueva`: made now. False: it could not be made.
  bool PrepararImagenDerivada(Escalada& e, DkImageFormat formato, const ImagenDk& fuente, const char* que, bool& nueva);
  // FH1-nx: a depth resolve sampled as 8_8_8_8 (ResueltaBytesProfundidad).
  std::unordered_map<uint32_t, Escalada> bytes_profundidad_;
  DkShader fs_bytes_{};
  bool fs_bytes_intentado_ = false, fs_bytes_valido_ = false;
  const ImagenDk* ResueltaBytesProfundidad(uint32_t base, const ImagenDk& fuente);
  uint32_t VistaEstencilDe(const ImagenDk& imagen);
  const ImagenDk* ResueltaEscalada(uint32_t base, const ImagenDk& fuente, int32_t ajuste);  // FH1-nx: the faces of a cube that is not made from them, logged once  // draws skipped while their shader compiles in the background
  // Background compiles (the exact vertex shader variant, while the one with every interpolator draws). The
  // worker's callback outlives this object if it has to, so its mailbox is shared.
  struct Bandeja {
    std::mutex candado;
    std::vector<std::pair<deko::CacheDksh::Clave, std::vector<uint8_t>>> hechas;
    uint32_t fallidas = 0;
  };
  std::shared_ptr<Bandeja> bandeja_ = std::make_shared<Bandeja>();
  std::unordered_map<uint64_t, bool> en_fondo_;  // keys queued (by a hash of the key)
  DkShader fs_vacio_{};
  bool fs_vacio_valido_ = false;
  // FH1-nx: Renut's host geometry shaders (point_sprite_gs.hlsl, rectangle_list_gs.hlsl) in GLSL: Xenos point lists
  // and rectangle lists, which the Maxwell rasterizer does not draw as the Xenos does.
  DkShader gs_puntos_{}, gs_rectangulos_{};
  bool gs_puntos_valido_ = false, gs_rectangulos_valido_ = false;
  void CrearShadersGeometria();

  // Vertex input (the same VS with the same patched fetches gives the same input)
  std::unordered_map<uint64_t, std::unique_ptr<EntradaVerticesDk>> entradas_;
  CacheDirecta<uint64_t, std::unique_ptr<EntradaVerticesDk>> cache_entradas_;  // never erased
  const EntradaShader* entrada_vs_ = nullptr;
  uint64_t entrada_generacion_ = UINT64_MAX;
  const EntradaVerticesDk* entrada_actual_ = nullptr;

  // What the draw path has emitted in the current command list
  struct Grabado {
    bool valido = false;
    // The vertex buffer ranges bound to each slot (bit k of vtx_mascara: slot k is known): a draw does not bind again what is
    // there (renut-nx's banjo_deko3d_vtx_dedupe). Whatever sets valido = false, or forgets g_, forgets these too.
    std::array<DkBufExtents, 16> vtx{};
    uint16_t vtx_mascara = 0;
    uint64_t pase[5] = {};
    bool pase_valido = false;
    uint32_t pase_ancho = 0, pase_alto = 0;
    uint64_t pase_serie = 0;  // goes up at every pass change (the framing cache depends on it)
    const DkShader* vs = nullptr;
    const DkShader* ps = nullptr;
    const DkShader* gs = nullptr;
    DkRasterizerState raster{};
    DkColorState color{};
    DkColorWriteState mascaras{};
    DkDepthStencilState profundidad{};
    std::array<DkBlendState, 4> mezclas{};
    float viewport[6] = {};
    bool volteado = false;
    DkScissor tijera{};
    float mezcla_constante[4] = {};
    float sesgo[2] = {};
    uint32_t stencil[2] = {};
    bool reinicio = false;
    const EntradaVerticesDk* entrada = nullptr;
    std::array<DkResHandle, 32> texturas{};
    uint32_t n_texturas = 0;
    DkGpuAddr ubo[3] = {};
    bool ventana = false;  // FH1-nx: the memory window (SSBO 15) bound
  } g_;
  // The deferred sky: its whole state as the draw left it in g_, and what g_ does not hold.
  struct CieloDk {
    Grabado estado;
    std::array<DkBufExtents, 16> bufers{};
    uint32_t n_bufers = 0;
    bool con_indices = false, indices_de_16 = false;
    DkGpuAddr indices = 0;
    DkPrimitive primitiva = DkPrimitive_Triangles;
    uint32_t n_indices = 0, vmin = 0, cuenta = 0;
  };
  CieloDk cielo_{};
  bool cielo_pendiente_ = false;
  uint32_t dibujos_en_pase_ = 0;
  uint32_t categoria_pase_ = kGpuOtros;  // the bound pass's GPU category, again after a transfer in the middle of it
  uint64_t claves_pase_previo_[5] = {};
  enum : uint32_t { kCieloMirando = 0, kCieloAplazando = 1, kCieloDescartado = 2 };
  uint32_t cielo_guardia_ = kCieloMirando;
  uint32_t cielo_guardia_en_fotograma_ = 0, cielo_guardia_max_ = 0;
  uint64_t cielo_guardia_fotogramas_ = 0, cielo_guardia_con_uno_ = 0;
  uint64_t cielo_aplazados_ = 0, cielo_emitidos_ = 0;
  // Vertex uploads already made in this work slot (the Vulkan path's DedupeVertices: exact within a work, forgotten at
  // every guest wait for the GPU, g_sincronizaciones_anillo).
  DedupeVertices dedupe_;
  uint32_t dedupe_sinc_vista_ = 0;
  // fh1_dk_perfil_gpu_s: one frame every N seconds gets a GPU timestamp right before and right after each draw
  // (that frame is slower: the GPU finishes each draw before the next), so each pass and each shader gets its own
  // time; the report names the shaders by their library fingerprint, with uam's registers and code size.
  struct DatosShaderDk {
    uint64_t huella = 0;
    uint32_t numero = 0, espec = 0, variante = 0;
    bool vertices = false;
    uint32_t registros = 0, bytes_codigo = 0, scratch = 0;
  };
  std::unordered_map<const DkShader*, DatosShaderDk> datos_shaders_;
  std::unordered_set<const DkShader*> constantes_registradas_;  // pixel shaders whose constants the variants logged
  struct MarcaPerfil {
    const DkShader* vs;
    const DkShader* ps;
    uint64_t pase;  // g_.pase_serie
    uint32_t categoria, ancho, alto;
    uint64_t color, profundidad;  // the pass keys of target 0 and depth
    uint32_t vertices;            // indices or vertices drawn
    // For the most expensive single draws: the viewport and scissor sizes, the color write masks, RB_DEPTHCONTROL,
    // the first texture (size, format, sampler key) and how many textures.
    float vp_ancho, vp_alto;
    uint32_t tijera_ancho, tijera_alto, mascaras, profundidad_control;
    uint32_t tex_ancho, tex_alto, tex_formato, tex_sampler, texturas;
    // 0: the draw. Otherwise an extra copy of the draw before it (the repeat test): 1 identical, 2 with sampler 0,
    // 3 with the empty 1x1 textures, 4 writing only target 0 (fh1_dk_perfil_variantes).
    uint32_t repeticion;
    // Not zero: a 3D engine copy (Copiar3D), timed whole (the barrier, the state, the draw): ancho/alto its size,
    // tex_ancho/tex_alto its source's size, tex_formato its source's samples, texturas 1 when it writes depth,
    // tex_sampler its exponent scale as bits (2026-11-18: where the copies' 6-8 ms a frame go).
    uint32_t copia = 0;
    // Not zero: SMAA pass `smaa` (1 edges, 2 weights, 3 blend; fh1_dk_smaa.cpp), timed whole like a copy.
    uint32_t smaa = 0;
    // A copy mark: the images' series (low 32 bits) and how many draws were made since the last copy from the same source.
    uint32_t cop_origen = 0, cop_destino = 0, cop_dibujos = 0;
  };
  static constexpr uint32_t kMarcasPerfil = 4096;
  std::vector<MarcaPerfil> perfil_marcas_;
  DkMemBlock perfil_bloque_ = nullptr;
  uint8_t* perfil_cpu_ = nullptr;
  DkGpuAddr perfil_gpu_ = 0;
  bool perfilando_ = false, perfil_pendiente_ = false;
  uint64_t perfil_fotograma_ = 0, perfil_trabajo_ = 0, perfil_ns_ = 0;
  void PerfilAlCambiarDeFotograma();
  void InformeDelPerfil();
  // FH1-nx (fh1_dk_progreso_gpu): after every draw, texture upload (in the pre-list, behind a full barrier) and
  // work start, and before every copy, the GPU writes a timestamp to its entry in a ring; when a slot fence times
  // out (fh1_dk_cuelgue_s) the log gets the events recorded around the last one the GPU finished.
  struct Progreso {
    char tipo = 0;  // D draw, T texture upload, C copy or clear, W work start
    uint64_t serie = 0, fotograma = 0, trabajo = 0;
    uint64_t a = 0, b = 0;  // D: VS and PS hashes; T: guest address, bytes; C: copy control, destination base
    uint32_t en_fotograma = 0;  // draws only
    // D: primitive, elements, repetition; T: DkImageFormat, width << 16 | height, layers or depth, levels | type << 8
    uint32_t c = 0, d = 0, e = 0, f = 0;
  };
  static constexpr uint32_t kProgreso = 8192;
  std::vector<Progreso> progreso_;
  DkMemBlock progreso_bloque_ = nullptr;
  uint8_t* progreso_cpu_ = nullptr;
  DkGpuAddr progreso_gpu_ = 0;
  uint64_t progreso_serie_ = 0, progreso_fotograma_ = 0;
  uint32_t progreso_en_fotograma_ = 0;
  Progreso& MarcarProgreso(DkCmdBuf cmd, char tipo);
  // fh1_dk_dibujos_por_trabajo: the work is closed and submitted every N draws (at a draw's start, before its
  // targets), so with fh1_dk_esperar_cada_trabajo the fence timeout names the hung work and the GPFIFO ring never
  // fills with the per-event barriers.
  uint32_t dibujos_trabajo_ = 0;
  std::unordered_set<uint64_t> saltados_vs_;  // fh1_dk_saltar_vs: the VS already logged
  uint64_t saltados_vs_cuenta_ = 0;
  void CortarTrabajoSiToca();
  void EnviarParcialSiToca();  // fh1_dk_envio_parcial
  // Colour resolves in tile bands (fh1_dk_copias_union): FH1 resolves its scene in three bands of one target into one texture
  // (1280x256, 256, 208 rows), one after another with no draw between (the host drew the whole frame in the first tile).
  // Once that chain has been seen, the first band copies all of its rows and the next two are skipped, while nothing wrote
  // the source's rows or the destination in between (draws, clears of those rows, a restore, another copy).
  bool Copiar3DBandas(const ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto, ImagenDk& destino,
                      uint32_t dx, uint32_t dy, float escala);
  void UnionBorrado(uint64_t serie, uint32_t desde, uint32_t hasta);  // a clear of rows of the image `serie`
  struct CadenaBandas {  // a chain of adjacent bands: seen (ultima_banda_, patron_) or in use (union_copia_)
    bool viva = false;
    uint64_t serie_origen = 0, serie_destino = 0;
    uint64_t dibujos = 0, version_destino = 0;
    int32_t desfase_x = 0, desfase_y = 0;
    uint32_t x0 = 0, ancho = 0;
    uint32_t y_ini = 0, y_fin = 0, alto0 = 0;  // chain rows; the first band's height
    uint32_t desde = 0, hasta = 0;             // union: the rows still valid in the source (not yet served)
    float escala = 1.0f;
    uint32_t n = 0;
  };
  CadenaBandas ultima_banda_, patron_, union_copia_;
  uint64_t copias_unidas_ = 0, informe_copias_unidas_ = 0;
  uint64_t copias_repetidas_ = 0, informe_copias_repetidas_ = 0;
  // fh1_dk_vs_especializar / fh1_dk_stencil_inerte: draws whose vertex shader got the draw's constants, draws that fell back to the
  // generic variant while it compiled, and draws whose stencil test was a no-op (in total and at the last report).
  uint64_t vs_espec_ = 0, vs_espec_esperando_ = 0, stencil_inertes_ = 0, ps_espec_ = 0, ps_espec_esperando_ = 0;
  uint64_t informe_ps_espec_ = 0, informe_ps_espec_esperando_ = 0;
  uint64_t informe_vs_espec_ = 0, informe_vs_espec_esperando_ = 0, informe_stencil_inertes_ = 0;
  uint64_t ps_recortados_ = 0, informe_ps_recortados_ = 0;  // draws given constant 901
  // The counters as of the last swap, for the hitch line (Presentar).
  uint64_t hitch_dibujos_ = 0, hitch_creadas_ = 0, hitch_subidas_ = 0, hitch_bytes_ = 0, hitch_cache_ = 0, hitch_fondo_ = 0,
           hitch_espera_ns_ = 0, hitch_copias_ = 0;
  uint64_t enlaces_vs_ = 0, enlaces_ps_ = 0, informe_enlaces_vs_ = 0, informe_enlaces_ps_ = 0;
  // fh1_nativo_omitir_resueltas_repetidas: the serial number of the last write to any image (ImagenDk::escritura).
  uint64_t escrituras_ = 0;
  // Every write into an image goes through this one (a draw, a clear, a copy, a swap): the stamp is what invalidates ImagenDk::ultima_copia.
  void Escribio(ImagenDk& imagen) { imagen.escritura = ++escrituras_; }
  // The 3D engine copies by shape since the last report (Copiar3D): kind, size, the source's size and samples -> count.
  struct ShapeCopia { uint64_t veces = 0; };
  std::unordered_map<uint64_t, ShapeCopia> censo_copias_;
  std::unordered_map<uint64_t, uint64_t> dibujos_ultima_copia_;  // source serie -> dibujados_ at its last copy (profiled frames)
  uint32_t dibujos_desde_envio_ = 0;
  uint64_t envios_parciales_ = 0, informe_envios_parciales_ = 0;
  // Copies in a row without a barrier between them (Copiar3D): the images of those since the last barrier.
  std::array<const ImagenDk*, 16> copias_cadena_{};  // per copy: its source, its destination
  std::array<std::array<uint32_t, 4>, 8> rects_cadena_{};  // per copy: the destination rectangle x, y, width, height
  uint32_t n_copias_cadena_ = 0;
  uint64_t barreras_evitadas_ = 0, informe_barreras_evitadas_ = 0;
  // Untiled tiling's resolves: the tile's band, and a resolve's clear limited to its rows (BorradoDeBanda).
  static int32_t BandaDeMosaico(const RegistrosCopia& reg);
  bool BorradoDeBanda(ImagenDk& destino, int32_t desde, int32_t hasta, int32_t izquierda = 0,
                      int32_t derecha = INT32_MAX);
  uint64_t borrados_de_banda_ = 0;
  uint64_t piezas_resueltas_ = 0;
  // fh1_dk_volcar_copia: the copies of a frame, numbered (Copiar), and the read-backs it saves.
  uint64_t copias_fotograma_ = UINT64_MAX;
  uint32_t copia_en_fotograma_ = 0;
  bool LeerImagen(const ImagenDk& imagen, std::vector<uint8_t>& texeles, uint32_t& ancho, uint32_t& alto,
                  uint32_t& formato);
  void VolcarImagen(const ImagenDk& imagen, uint32_t numero, const char* nombre);  // resolves of a piece into a texture resolved whole (Copiar)
  // A step of a work's start or end ('S'), numbered as in InformeDeCuelgue's kPasos.
  void MarcarPaso(DkCmdBuf cmd, uint32_t paso) {
    if (progreso_bloque_) {
      MarcarProgreso(cmd, 'S').c = paso;
    }
  }
  // The same after a full barrier, with fh1_dk_barrera_cada_evento: done means everything before it finished.
  // A debug barrier + mark (fh1_dk_barrera_cada_evento): ~14 calls a draw, so the test is inline and the work out of line
  // (the call and its static guard were 1.7 % of the recorder, console profile 2026-11-18).
  void MarcarPasoBarrera(uint32_t paso) {
    if (__builtin_expect(barrera_cada_evento_, 0)) {
      MarcarPasoBarreraLento(paso);
    }
  }
  void MarcarPasoBarreraLento(uint32_t paso);
  bool barrera_cada_evento_ = false;  // set once at start-up (fh1_dk_barrera_cada_evento, needs the progress block)
  // After a copy engine or 2D engine transfer: a full barrier and an 'X' mark (site, formats, size), so a transfer
  // that never ends is named. Only with fh1_dk_progreso_gpu.
  void MarcarTransferencia(uint32_t sitio, const ImagenDk* origen, const ImagenDk* destino, uint32_t ancho,
                           uint32_t alto);
  // The previous draw's textures (Dibujar reuses them when the pixel shader and its samplers' fetch words match).
  struct TexturasPrevias {
    const EntradaShader* ps = nullptr;
    uint64_t trabajo = UINT64_MAX, generacion = 0, valido_hasta = 0;
    bool toca_coches = false;
    uint32_t dir_coches = 0;
    std::array<uint32_t, 96> fetch{};
    std::array<DkResHandle, 32> texturas{};
    uint32_t n_texturas = 0;
    std::array<uint32_t, 32> inversos{};
    std::array<uint32_t, 4> tex0{};
  } texturas_previas_;
  uint64_t texturas_reusadas_ = 0, informe_texturas_reusadas_ = 0;
  // Vertex and index ranges kept across frames (fh1_dk_geometria.h, fh1_dk_geometria_mb).
  deko::AlmacenGeometria geometria_;
  deko::AlmacenGeometria::Estadisticas informe_geometria_{};
  // Ring thread time per draw by stage (ns, totals): preparation (indices, vertex ranges), textures, state, uploads and
  // the draw.
  std::array<uint64_t, 6> ns_etapas_{};  // preparing, textures, state, vertices, indices, constants and the draw
  std::array<uint64_t, 6> informe_etapas_{};
  uint64_t informe_dedupe_bytes_ = 0;
  uint64_t informe_copias_3d_ = 0, informe_barreras_fragmentos_ = 0, informe_frontales_ = 0, informe_bandas_ = 0;
  // Framing cache (generacion_encuadre and the pass)
  uint64_t encuadre_generacion_ = UINT64_MAX;
  uint64_t encuadre_pase_serie_ = UINT64_MAX;
  float encuadre_viewport_[6] = {};
  EncuadreRenut encuadre_renut_{};
  bool encuadre_primer_mosaico_ = false;
  DkScissor encuadre_tijera_{};
  uint32_t encuadre_vacio_ = 0;
  // Constants: the last upload of each block, valid within one slot
  uint64_t constantes_vs_generacion_ = UINT64_MAX, constantes_ps_generacion_ = UINT64_MAX;
  uint32_t constantes_vs_bytes_ = 0, constantes_ps_bytes_ = 0;
  DkGpuAddr constantes_vs_gpu_ = 0, constantes_ps_gpu_ = 0;
  uint64_t constantes_trabajo_ = UINT64_MAX;
  // Constants by differences (fh1_dk_constantes_por_diferencias): one block per stage and work slot, written whole
  // once when the work starts and then kept in step with the game's registers by pushing only the 16-byte registers
  // that changed (dkCmdBufPushConstants: inline in the command list, in order with the draws). The game changes a
  // few registers per draw (a world matrix) and the copy of whole blocks into uncached memory was most of the ring
  // thread's "uploads" stage. The comparison is exact (against what was pushed); the generations only decide
  // whether to compare. The deferred sky keeps whole copies: later pushes would change what it reads.
  uint64_t bloques_trabajo_ = UINT64_MAX;
  DkGpuAddr bloque_vs_ = 0, bloque_ps_ = 0, bloque_compartidas_ = 0;
  std::array<uint32_t, 1024> sombra_vs_{};  // 256 registers
  std::array<uint32_t, 1024> sombra_ps_{};  // 256 registers
  std::array<uint32_t, 384> sombra_compartidas_{};
  // FH1-nx: shader constants written and not yet compared (PeticionDibujo::constantes_sucias, EmpujarSucias).
  std::array<uint64_t, 8> constantes_pendientes_{};
  uint64_t bloque_vs_generacion_ = UINT64_MAX, bloque_ps_generacion_ = UINT64_MAX;
  uint32_t bloque_vs_cubierto_ = 0, bloque_ps_cubierto_ = 0;  // bytes compared at that generation
  uint64_t registros_empujados_ = 0, empujes_ = 0, informe_registros_empujados_ = 0, informe_empujes_ = 0;
  // FH1-nx: SharedConstants, 1488 bytes (shader_common.h), and the vertex inputs' table after it.
  static constexpr uint32_t kPalabrasCompartidas = fh1::deko::kPalabraTablaEntradas + fh1::deko::kPalabrasTablaEntradas;
  uint32_t compartidas_previas_[kPalabrasCompartidas] = {};
  bool ventana_previa_ = true;  // the last draw wrote the shared block's fetch-window words (EmpujarCompartidas)
  DkGpuAddr compartidas_gpu_ = 0;
  uint64_t compartidas_trabajo_ = UINT64_MAX;
  float pase_escala_ = 1.0f;
  // Dynamic resolution: the scale of the screen-sized targets now (escala_dr_) and what the governor wants next.
  float escala_dr_ = 1.0f;
  uint32_t dr_paso_ = 0;                // index into dr_escalas_ (0 = full)
  std::array<float, fh1::dr::kMaxPasos> dr_escalas_{};  // fh1::dr::PasosDe's table, built at the first Swap
  uint32_t dr_pasos_ = 1;
  double dr_minimo_ = -1.0;
  uint64_t dr_ultimo_cambio_ns_ = 0;
  uint64_t dr_encaja_desde_ns_ = 0;     // since when the GPU time has fitted the step above
  double dr_gpu_ms_ = 0.0;              // smoothed GPU ms a frame at the current step
  uint32_t dr_cuadros_ = 0;
  uint64_t dr_informe_ns_ = 0;
  uint64_t dr_gpu_ns_previo_ = 0, dr_ultimo_cuadro_ns_ = 0, dr_hueco_ns_previo_ = 0;
  double dr_hueco_ms_ = 0.0;  // smoothed GPU idle time between works a frame
  double dr_cuadro_ms_ = 0.0;
  uint32_t dr_cuadros_tras_cambio_ = 0;
  uint32_t dr_mantener_ = 0;             // Swaps left in which Presentar leaves the last picture on the screen after a change of scale
  uint32_t dr_lecturas_congeladas_ = 0;  // Swaps left in which the game's exposure read-backs are not refreshed after a change of scale
  double dr_espera_subir_s_ = 30.0;      // the wait before a step up that follows a step down (doubles when the step down came soon after a step up)
  bool dr_ultimo_fue_bajada_ = false;
  uint64_t dr_ultima_subida_ns_ = 0;
  uint64_t dr_aviso_holgura_ns_ = 0;

  // Output: the guest output pass and the game's gamma ramp
  DkShader vs_salida_{};
  bool vs_salida_valido_ = false;
  std::array<std::unique_ptr<DkShader>, 16> rampas_{};  // by variant: exact, grading, FXAA, sharpen
  std::array<bool, 16> rampas_intentadas_{};
  std::array<std::array<uint16_t, 3>, 256> rampa_juego_{};
  std::array<float, 256 * 4 + 8> rampa_valores_{};
  ImagenDk rampa_tabla_;     // the ramp as a 256x1 RGBA32F texture (kFsRampa)
  bool rampa_subir_ = true;   // rampa_valores_ changed: upload it before the next output pass
  uint64_t version_posproceso_ = UINT64_MAX;
  bool graduacion_ = false;
  bool rampa_gamma_ = true;
  // SMAA (fh1_dk_smaa.cpp): the three passes' shaders, the lookup textures and the targets.
  DkShader fs_smaa_[3]{};
  bool smaa_shaders_valido_ = false;
  bool smaa_fallo_ = false;  // a compile or image failure: SMAA stays off for the run
  bool smaa_tamano_avisado_ = false;
  bool smaa_subir_ = false;  // the lookup textures are uploaded in the pre-list at the first use
  uint32_t smaa_ancho_ = 0, smaa_alto_ = 0;
  ImagenDk smaa_area_, smaa_busqueda_, smaa_bordes_, smaa_pesos_, smaa_salida_, smaa_profundidad_;
  int smaa_anotado_ = -1;
  uint64_t serie_salida_ = UINT64_MAX;  // the guest output image's version, for its descriptor
  uint32_t ranura_salida_ = 3;            // image descriptor 3: the output pass's source

  // Statistics
  uint64_t copias_ = 0, borrados_ = 0, presentados_ = 0, rechazados_ = 0, dibujados_ = 0;
  uint64_t copias_profundidad_ = 0, borrados_profundidad_ = 0;
  uint64_t texturas_creadas_ = 0, texturas_subidas_ = 0, bytes_subidos_ = 0;
  uint64_t cambios_ranura_ = 0, barreras_ = 0;
  std::array<uint64_t, kCubetasSwap> cubetas_swap_{};
  double peor_swap_ms_ = 0;
  uint64_t ultimo_swap_ns_ = 0;
  uint64_t ns_grabando_ = 0;
  uint32_t cuenta_medida_ = 0;      // Dibujar times one draw in eight (ns_grabando_, ns_etapas_)
  uint64_t dibujos_medidos_ = 0, informe_dibujos_medidos_ = 0;  // the draws it timed (to the end)
  std::unordered_map<uint32_t, uint64_t> causas_;
  std::unordered_map<uint32_t, bool> avisados_;
  uint64_t informe_ns_ = 0;
  // Frame times between the report's lines (what a 30 FPS player feels: a frame over 33.3 ms is shown for 50).
  uint64_t cuadro_ns_ = 0, cuadro_max_ns_ = 0;
  uint32_t cuadros_sobre_35_ = 0, cuadros_sobre_50_ = 0, cuadros_medidos_ = 0;
  uint64_t informe_dibujos_ = 0, informe_fotogramas_ = 0;
  // The counters at the previous report: the report gives what happened in its interval
  uint64_t informe_copias_ = 0, informe_borrados_ = 0, informe_barreras_ = 0, informe_creadas_ = 0;
  uint64_t informe_subidas_ = 0, informe_bytes_subidos_ = 0, informe_ns_grabando_ = 0, informe_lecturas_ = 0;
  uint64_t informe_gpu_ns_ = 0, informe_gpu_trabajos_ = 0, informe_espera_ns_ = 0, informe_saltados_ = 0;
  uint64_t informe_z_temprana_ = 0;
  std::array<uint64_t, kGpuCategorias> informe_categorias_{};
};

std::unique_ptr<DestinosNativos> CrearDestinosDeko3d(deko::BaseDeko3d* proveedor, rex::memory::Memory* memoria,
                                                     const fh1::deko::PaqueteGlsl& paquete);

}  // namespace fh1::nativo
