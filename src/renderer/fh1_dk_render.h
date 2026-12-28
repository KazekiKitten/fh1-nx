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

#include "fh1_dk_borrado_quad.h"
#include "fh1_dk_compilador.h"
#include "fh1_dk_copia.h"
#include "fh1_dk_dr.h"
#include "fh1_dk_entrada.h"
#include "fh1_dk_estado_sucio.h"
#include "fh1_dk_shaders.h"
#include "fh1_dk_variante.h"
#include "fh1_dk_cache_dksh.h"
#include "fh1_dk_corrida.h"
#include "fh1_dk_frescura.h"
#include "fh1_dk_geometria.h"
#include "fh1_dk_nucleo.h"
#include "fh1_dk_oclusion.h"
#include "fh1_dk_peligros.h"
#include "fh1_hash_corto.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_vertices_dedupe.h"
#include "fh1_rain_core.h"
#include "fh1_storm_core.h"

namespace rex::memory {
class Memory;
}

namespace fh1::deko {
class BaseDeko3d;
class Compilador;
}  // namespace fh1::deko

// FH1-nx: per-frame draw count notification for dynamic draw-pressure micro-prop culling (fh1_cull_nativo.cpp).
void Fh1NotificarDibujosFotograma(uint32_t dibujos);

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
  bool z_en_color = false;  // R32F: a depth resolve kept as color (CopiarProfundidad); read as depth, never a target
  bool EsZ() const { return profundidad || z_en_color; }
  bool viva = false;
  // Hardware-compressed image (DkImageFlags_HwCompression or a block-compressed format): the copy engine must not
  // read or write it (it neither decodes nor respects compressed kinds; see docs/progress.md, ninth console run).
  bool comprimido = false;
  // Dynamic render target / resolved texture (UsageRender): tracked by RastreadorPeligros via serie_por_ranura_.
  // Static game textures stay false so descriptor lookups skip hazard tracking in O(1).
  bool rastrear_peligros = false;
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
  uint64_t escritura_z = 0;  // the last of them that could write depth: a draw that only tests it or writes stencil cannot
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
  bool no_intercambiar_sin_borrado = false;  // learned: a non-clearing swap on this target required RestaurarContenido
  uint8_t resuelta_indice_swap = 0;          // per-frame resolve index (0..31) that performed the non-clearing swap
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
  // Inline 1-entry VistaDe cache: avoids CacheDirecta hash + probe on repeated sampling with the same swizzle.
  mutable uint64_t vista_cache_serie = 0;
  mutable uint32_t vista_cache_swz = 0;
  mutable uint32_t vista_cache_ranura = 0;
  // Last frame this render target was bound or resolved (for idle RT cache trimming under Switch 736 MiB cap).
  uint64_t ultimo_uso_fotograma = 0;
};

// A texture the game reads from its memory, with what decides when to look at its bytes again.
inline constexpr uint32_t kNivelesCuboResuelto = 16;

struct TexturaDk {
  ImagenDk imagen;
  uint64_t huella_cruda = 0;      // XXH3 of the guest bytes (base level and mips)
  uint64_t fotograma = UINT64_MAX;  // last frame it was checked
  // Frame in which its guest bytes were last validated whole (full hash match or full upload), never set by a sampled,
  // deferred or failed check. HUD/UI passes require this to be the current frame before reusing a cached binding.
  uint64_t validado_entero_fotograma = 0;
  uint64_t ultimo_uso = 0;          // last frame it was sampled/bound (eviction uses this, not the check)
  uint64_t siguiente = 0;           // frame of the next check
  uint32_t intervalo = 1;           // frames between checks: 1 to 32
  uint16_t swizzle_host = 0;        // host channel swizzle from tf_host (for early cache-hit fast path)
  bool con_contenido = false;       // uploaded at least once
  // fh1_nativo_huellas_muestreo: the sample fingerprint (HuellaMuestra) of the content huella_cruda describes, and
  // how many rechecks in a row took the sample alone; the checks deferred in a row by the per-frame budget.
  uint64_t huella_muestra = 0;
  bool muestra_valida = false;
  bool dinamica = false;            // true if guest bytes ever mutated after initial upload
  uint8_t estables_seguidas = 0;    // consecutive unchanged checks (saturating at 255)
  uint32_t muestras_seguidas = 0;
  uint32_t aplazamientos = 0;
  uint64_t bytes = 0;
  // W6-A2: per-texture slot handle + metadata for zero-expiry in-place revalidation.
  uint32_t slot_id = UINT32_MAX;
  uint32_t dir_base_phys = 0;
  uint64_t ext_base = 0;
  uint32_t dir_mips_phys = 0;
  uint64_t ext_mips = 0;
  uint64_t clave_tex = 0;
  bool es_bc_grande = false;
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
  uint64_t hash_atributos = 0;  // layout hash of atributos[0..n_atributos)
  uint64_t hash_bufers = 0;     // layout hash of estado_bufers[0..enlaces.size())
  uint32_t mascara_fetch = 0;   // bit a set: atributos[a] is fetched (not fixed); built once with the hash above
  uint32_t id_atributos = 0;    // canonical layout ID for atributos[0..n_atributos) (0 = empty)
  uint32_t id_bufers = 0;       // canonical layout ID for estado_bufers[0..enlaces.size()) (0 = empty)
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
  void EmpezarOclusion(uint32_t base) override;
  bool TerminarOclusion(uint32_t base, uint64_t& muestras) override;
  void EstadisticasOclusion(uint64_t valores[5]) const override;
  bool Dibujar(const PeticionDibujo& peticion) override;  // fh1_dk_dibujos.cpp
  EstadisticasDibujos EstadisticasDeDibujos() const override;
  void EsperarSubidas() override {}  // vertices are copied on the ring thread, before Dibujar returns
  uint64_t CopiasProfundidad() const override { return copias_profundidad_; }
  uint64_t BorradosProfundidad() const override { return borrados_profundidad_; }
  void Estadisticas(uint64_t& copias, uint64_t& borrados, uint64_t& presentados, uint64_t& rechazos) const override;
  void TiempoGpu(uint64_t& nanosegundos, uint64_t& trabajos) const override;
  float EscalaDr() const override { return escala_dr_pub_.load(std::memory_order_relaxed); }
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

  // R6: CompiledChunk fast-path replay overrides (fh1_dk_dibujos.cpp).
  ChunkReplayOut IntentarReproducirChunk(const uint32_t* slice, uint32_t word_count, int32_t tiling_override,
                                         const ChunkReplayContext& ctx) override;
  bool EmpezarCapturaChunk(const uint32_t* slice, uint32_t word_count, int32_t tiling_override,
                           const ChunkReplayContext& ctx) override;
  void NotificarFloatWritesAntesDeDibujoChunk(uint32_t fw_begin, uint32_t fw_end,
                                              const uint64_t written_state_mask[16],
                                              const uint64_t written_high_mask[5]) override;
  bool FinalizarCapturaChunk(ChunkEndDesc&& desc) override;
  void AbortarCapturaChunk(const uint32_t* slice, uint32_t word_count, int32_t tiling_override,
                           uint32_t motivo) override;
  void CancelarCapturaChunk() override {
    captura_chunk_activa_ = false;
    captura_chunk_.abortado = false;
  }
  void InvalidarChunksEnRango(const uint32_t* base, size_t word_count) override;
  CompiledChunkStats EstadisticasChunks() const override { return chunk_stats_; }

 private:
  // ---- Frames and work slots (fh1_dk_destinos.cpp)
  // Opens a work slot if none is open: everything recorded goes into one.
  void AsegurarTrabajo();
  // Closes the open slot and submits it (the fence, then the pre-list and the commands).
  void CerrarTrabajo();
  // The upload ring of the slot is full: submit and continue in the next slot.
  bool CambiarDeRanura();
  // Everything the draw path remembers having emitted is forgotten: the next draw emits its state again. After a
  // new command list, the output pass, or a target/swap transition.
  void OlvidarEstado();
  // Targeted invalidation after clears (BindRenderTarget(s) + SetScissors + Clear* only).
  void OlvidarTrasBorrado();
  // Targeted invalidation after Copiar3D / CopiarCarasCubo3D.
  void OlvidarTrasCopia3D(bool con_tex1);
  // Recorded before anything of a frame's first slot: what the previous frame's output sampled is read, and the
  // tiled cache stays off (deko3d never writes it: HowToDeko3d.md, section 6, item 7).
  void InicioDeTrabajo();
  // A Full barrier: transfers (copies, blits) are ordered against the 3D engine (HowToDeko3d.md, section 5.6).
  void BarreraTransferencia();
  // The barriers around copy engine transfers (copies, read-backs), only where there is a hazard: before a transfer
  // if 3D work was recorded since the last barrier, and after one before the next 3D work (HayTrabajo3D). The copy
  // engine runs its transfers one after another (non-pipelined, with flush), so transfers need nothing between them.
  void AntesDeTransferir();
  void AntesDe3D(const uint64_t* destinos_escritos = nullptr, uint32_t n_destinos = 0,
                 const DkResHandle* lecturas_ps = nullptr, uint32_t n_lecturas_ps = 0,
                 const DkResHandle* lecturas_vs = nullptr, uint32_t n_lecturas_vs = 0);
  void EmitirBarreraFragmentos();
  void RegistrarLecturasPeligros(const DkResHandle* handles, uint32_t n);
  // Scoped Maxwell hardware tiled caching (fh1_dk_tiled_cache): enabled only during multi-draw 3D passes with a depth
  // target (after deferred clears) and always flushed + disabled before any barrier, clear, copy, target switch, or submit.
  void DesactivarTiledCache(bool flush = true);
  void ActivarTiledCacheSiToca(const std::array<ImagenDk*, 5>& imagenes, uint32_t n_colores, uint32_t ancho,
                               uint32_t alto);
  void ActivarTiledCache();
  bool trabajo_3d_sin_barrera_ = true;  // 3D work since the last Full barrier
  bool transferencia_sin_barrera_ = false;  // a transfer since the last Full barrier
  // A depth target's content changed behind the GPU's ZCULL data (a swap of images, a restore by copy): the next 3D
  // work invalidates it first (HowToDeko3d.md, section 6, item 6: deko3d only drops it when another address is bound).
  bool invalidar_zcull_ = false;
  // Per-image RAW/WAR/WAW hazard tracker (fh1_dk_barreras_por_imagen): replaces coarse global rop/copy booleans.
  RastreadorPeligros peligros_;
  bool barreras_por_imagen_ = true;
  bool tiled_cache_activo_ = false;
  bool pase_admite_tiled_cache_ = false;
  uint32_t pase_tile_w_ = 0, pase_tile_h_ = 0;
  uint32_t tiled_cache_w_ = 0, tiled_cache_h_ = 0;
  uint64_t pases_tiled_cache_ = 0, informe_pases_tiled_cache_ = 0;
  // Copies on the 3D engine (Copiar3D): a resolve as a draw that reads the source with texelFetch and writes the
  // destination as a render target (depth through gl_FragDepth). The 3D engine is several times faster than the copy
  // engine (0.78 ms per Mpixel), keeps compressed images compressed, and orders against draws with Fragments barriers
  // instead of Full ones. rop_sin_barrera_: render target writes since the last barrier that made them visible to
  // sampling; copia3d_pendiente_: a copy since then, which the next draw or clear waits for.
  bool Copiar3D(const ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto, ImagenDk& destino,
                uint32_t dx, uint32_t dy, float escala = 1.0f, const DkShader* fs = nullptr, uint32_t ranura_estencil = 0,
                uint32_t ancho_destino = 0, uint32_t alto_destino = 0);
  bool rop_sin_barrera_ = true;
  bool copia3d_pendiente_ = false;
  // copias_3d_: fullscreen-triangle copy draws actually issued on the 3D engine. copias_motor_: transfers actually
  // issued through the experimental copy-engine branch (fh1_dk_copias_copyengine). Their pixels are tracked apart so
  // the A/B is observable in every interval without per-copy stalls or allocations.
  uint64_t copias_3d_ = 0, copias_motor_ = 0, pixeles_copias_3d_ = 0, pixeles_copias_motor_ = 0;
  uint64_t barreras_fragmentos_ = 0;
  // vinte68: the fragment shader a Copiar3D/CopiarCarasCubo3D call bound last (CopiarCarasCubo3D always binds
  // &fs_copia_color_; Copiar3D binds the same set). The next copy call rebinds the identical fixed state only
  // when some bind has happened in between: OlvidarEstado (end of every copy/clear/pass; also at work start)
  // and every Dibujar entry (the draw path binds its own shaders/state) bump copia_epoca_, and each copy call
  // records the epoca it bound at (after its own closing OlvidarEstado). Same commands to deko3d either way;
  // the skip just restates nothing new. EmitirCieloPendiente also bumps (it binds at many entry points outside
  // Dibujar/OlvidarEstado). MSAA copies never skip (their UBO sample select can differ call to call).
  uint64_t copia_epoca_enlazada_ = 0;
  const DkShader* copia_fs_enlazado_ = nullptr;
  bool copia_color_enlazado_ = false;  // the last bind was the colour (masks != 0) variant of Copiar3D
  bool copia_ms_enlazado_ = false;     // and the MSAA sample-select UBO contents can differ (handled by never skipping when ms)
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
    uint32_t no_intercambiar_mascara = 0;  // bit k: k-th resolve of this texture in a frame needed RestaurarContenido
    uint64_t fotograma_resolucion = UINT64_MAX;
    uint8_t indice_resolucion_fotograma = 0;
    bool escrita = false;
    bool sin_r32 = false;  // read as bytes once: its copies stay Z24S8 (the stencil)
    bool en_cubo_directo = false;  // latest content resolved directly into cubemap slice (caras_cubo_directo_)
    bool pisada = false;           // the game loaded something else there since (ResueltaPisada)
    uint64_t ultima_resolucion = 0;  // frame of its last resolve
    uint32_t fotogramas_racha = 0;   // frames of its last run of resolves (EsDestinoPropio)
    uint64_t muestra_memoria = 0;    // MuestraBajoResuelta when its last run of resolves began
  };
  // Resolves are not written into guest memory (but for the read-backs, MemoriaEscrita): it changes when the game writes there.
  uint64_t MuestraBajoResuelta(uint32_t base, const Resuelta& r) const;
  void MemoriaEscrita(uint32_t base);
  bool ResueltaPisada(uint32_t base, const uint32_t* fetch);
  Resuelta* ObtenerResuelta(uint32_t base, uint32_t ancho, uint32_t alto, uint32_t formato, bool intercambio_rb,
                            bool profundidad, int32_t sesgo = 0, float escala = 1.0f, bool z_en_color = false);
  const ImagenDk* DevolverProfundidad(uint32_t base);
  const ImagenDk* AparcadaR32(uint32_t base, const ImagenDk& como) const;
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
  // The XDK's clears drawn as rectangles (fh1_dk_borrado_quad.h).
  struct BorradoDibujado {
    std::array<RectanguloBorrado, 4> rects;
    uint32_t n = 0;
    bool con_color = false, con_z = false, con_estencil = false;
    uint8_t estencil = 0;
  };
  bool LeerBorradoDibujado(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5], uint32_t mascaras,
                           uint32_t cuenta, const float escala[2], const float desplazamiento[2], float pase,
                           BorradoDibujado& b, bool z_exacta = true);
  // A depth clear at base 0 that is a colour clear on the Xenos (ValorDeAlias): done on the colour targets there.
  void BorrarColorPorAlias(const PeticionDibujo& p, uint64_t huella_ps, uint32_t cuenta, uint32_t pitch);
  // Before the draw's pass begins: how much of its targets the clear overwrites, so EmpezarPase brings back nothing that
  // a swap took from a target about to be cleared whole.
  void PreverBorradoEntero(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5], uint32_t mascaras,
                           uint32_t cuenta, float pase);
  uint32_t borrado_entero_ancho_ = 0, borrado_entero_alto_ = 0;  // host pixels from 0,0; only for one EmpezarPase
  bool borrado_entero_color_ = false, borrado_entero_z_ = false;
  // True when the draw was given to the GPU as a clear.
  bool BorradoPorRectangulos(const PeticionDibujo& p, uint64_t huella_ps, const uint64_t claves[5], uint32_t mascaras,
                             uint32_t cuenta, const float viewport[6], const EncuadreRenut& renut, const DkScissor& tijera);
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
  // High-water scissor bottom already checked against all bound targets in the current pass.
  uint32_t pase_alto_cubierto_ = 0;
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
  std::array<uint32_t, 2> ultimos_frontales_{0, 0};     // the front buffers of the last two Swaps (FH1 double-buffers)
  std::array<uint32_t, 2> frontales_obsoletas_{0, 0};   // painted from their target: textures themselves were not written
  uint64_t frontal_apagado_hasta_ = 0;                  // temporary cooldown after a late menu read (auto-resumes)
  bool FrontalApagado() const { return fotograma_ < frontal_apagado_hasta_; }
  uint64_t frontales_ahorrados_ = 0, frontales_copiados_ = 0, bandas_completadas_ = 0;
  // HUD telemetry (fh1_dk_dibujos.cpp): attempts and issued draws in format-10 HUD/UI passes, per frame and gaps
  // between frames with them. An attempt is counted at draw entry; issued only when a format-10 draw command is
  // actually emitted.
  uint64_t hud_dibujos_ = 0, hud_fotogramas_ = 0, hud_huecos_ = 0, hud_hueco_max_ = 0, hud_ultimo_fotograma_ = 0;
  uint32_t hud_min_ = UINT32_MAX, hud_max_ = 0;
  uint64_t hud_intentos_fotograma_ = 0, hud_emitidos_fotograma_ = 0, hud_emitidos_ = 0;
  uint64_t hud_fotogramas_sin_intento_ = 0, hud_fotogramas_todos_rechazados_ = 0;
  uint64_t hud_ultimo_sin_intento_ = 0, hud_ultimo_todos_rechazados_ = 0;
  uint64_t hud_ultimo_hueco_desde_ = 0, hud_ultimo_hueco_hasta_ = 0;
  // Format-10 draws that entered Dibujar but were not emitted, by exit (the all-rejected HUD frames of the
  // 2026-12-18 logs left no logged cause: Rechazar causes 13/40/41/60/61 never fired). 0 viz-kill, 1 cuenta 0,
  // 2 invisibles, 3 sin destino, 4 resets, 5 encuadre vacio, 6 entrada/ps, 7 pase.
  std::array<uint64_t, 8> hud_saltados_{};
  std::array<uint64_t, 8> informe_hud_saltados_{};
  uint64_t informe_hud_dibujos_ = 0, informe_hud_fotogramas_ = 0, informe_hud_huecos_ = 0;
  uint64_t informe_hud_emitidos_ = 0, informe_hud_sin_intento_ = 0, informe_hud_todos_rechazados_ = 0;
  uint32_t hud_lineas_sin_intento_ = 0, hud_lineas_todos_rechazados_ = 0, hud_lineas_hueco_ = 0;
  // Front-buffer source of successful paints and swaps without a source, per swap interval.
  uint64_t frontales_pintados_destino_ = 0, frontales_pintados_resuelta_ = 0, frontales_sin_fuente_ = 0;
  uint64_t informe_frontales_pintados_destino_ = 0, informe_frontales_pintados_resuelta_ = 0,
           informe_frontales_sin_fuente_ = 0;
  void AnotarDibujoHud();
  void CerrarFotogramaHud(uint64_t fotograma_cerrado);
  // Direct presentation painted from the render target without writing the resolved texture (lazy front). The record
  // lets a later sample recover the exact pixels only while the target is provably the same image and write epoch;
  // otherwise the stale resolved texture is never returned.
  struct FrontalDirecto {
    bool valido = false;
    uint32_t base = 0;
    const ImagenDk* destino_ptr = nullptr;   // painted target, verified in destinos_ before use
    const ImagenDk* resuelta_ptr = nullptr;  // resolved image it would be copied into, verified in resueltas_
    uint64_t serie_destino = 0;              // target image identity
    uint64_t escritura_destino = 0;          // target write epoch at paint time
    uint64_t serie_resuelta = 0;             // resolved image identity
    uint32_t ancho = 0, alto = 0;
    uint64_t fotograma = 0;
  };
  // FH1 double-buffers its front buffer across two addresses: keep one recoverable record per front buffer.
  std::array<FrontalDirecto, 2> frontales_directos_{};
  void OlvidarFrontalDirecto(uint32_t base);
  bool MaterializarFrontalDirecto(FrontalDirecto& d);
  bool MaterializarFrontalDirectoBase(uint32_t base);
  // Default lazy front: drop a direct record without copying, invalidating the resolved texture it pointed at so its
  // stale pixels are never returned. fh1_dk_frontal_directo_estricto keeps the eager preserve instead.
  void DescartarFrontalDirecto(FrontalDirecto& d);
  bool CopiarFrontalA(ImagenDk& origen, ImagenDk& destino, uint32_t ancho, uint32_t alto);
  void MaterializarFrontal();
  // Before a target's content changes (a pass binds it, a clear, a band): the pending front copy from it is made. A
  // directly presented front is copied eagerly only with fh1_dk_frontal_directo_estricto; by default it is dropped
  // and its resolved texture invalidated (no eager full-screen copy on target reuse).
  void AntesDeCambiarDestino(const ImagenDk* destino);
  // Before a target is destroyed, parked or has its image swapped: a direct-presented front is copied eagerly only
  // with fh1_dk_frontal_directo_estricto, otherwise dropped and invalidated, so a later sample never sees recycled
  // pixels.
  void AntesDeSoltarDestino(const ImagenDk* destino);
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
  uint64_t cubo_directo_copias_ = 0, cubo_mip_directos_ = 0, cubo_pingpongs_ = 0;
  uint64_t informe_intercambios_ = 0, informe_restauraciones_ = 0, informe_cubos_ = 0, informe_cielos_ = 0;
  uint64_t informe_cubo_directo_copias_ = 0, informe_cubo_mip_directos_ = 0, informe_cubo_pingpongs_ = 0;
  bool Rechazar(uint32_t causa, const char* texto);
  void Avisar(uint32_t causa, const char* texto);

  // ---- Read-back of small resolved textures to guest memory (fh1_dk_destinos.cpp). The game measures the
  // scene's brightness for its automatic exposure by reading the 64x64 resolves on the CPU; without them it reads
  // stale memory, takes the scene for very dark and opens the exposure all the way (washed-out image, white sky).
  // The rectangle is copied to a CPU-cached block in the same work and written to guest memory, tiled and in the
  // guest's byte order, once that work's fence has passed: the Vulkan path's LeerResuelta and EscribirLecturas.
  void LeerResuelta(const RegistrosCopia& reg, const ImagenDk& imagen, int32_t x0, int32_t y0, uint32_t dx,
                    uint32_t dy, uint32_t ancho, uint32_t alto);
  // FH1-nx Phase 2: on-demand synchronous full-resolution read-back to guest memory (Photo Mode,
  // Big Shot, Online Photo, Storefront Car/Livery Thumbnails, Livery Bake, Photo Focus WorldDepth).
  void LeerResueltaSincrona(const RegistrosCopia& reg, const ImagenDk& imagen, uint32_t base_resuelta,
                            uint32_t dx, uint32_t dy, uint32_t ancho, uint32_t alto, uint32_t pitch_destino,
                            uint32_t alto_destino);
  void LeerProfundidadSincrona(const RegistrosCopia& reg, const ImagenDk& imagen, uint32_t base_resuelta,
                               uint32_t dx, uint32_t dy, uint32_t ancho, uint32_t alto, uint32_t pitch_destino,
                               uint32_t alto_destino, bool profundidad_flotante);
  uint8_t* AsegurarBloqueLecturaSincrona(uint32_t bytes, DkGpuAddr& gpu_addr);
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
  // Asynchronous Maxwell DkCounter_SamplesPassed occlusion queries in nucleo_'s report block (after timestamps).
  void AbrirTramoOclusion();
  void CerrarTramoOclusion(bool es_final);
  void LeerOclusionesGpu(uint32_t ranura);
  void LeerOclusionesTerminadas();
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
  struct LecturaDiferida {
    DkImage imagen{};
    uint64_t serie = 0;
    uint32_t offset = 0;
    uint32_t dx = 0, dy = 0, ancho = 0, alto = 0;
  };
  std::vector<LecturaDiferida> lecturas_diferidas_;
  void EmitirLecturasDiferidas(uint64_t solo_serie = 0);

  // ---- Output (fh1_dk_destinos.cpp)
  bool CrearShadersSalida();
  const DkShader* ShaderRampa(uint32_t variante);
  const DkShader* ShaderFsrEasu(uint32_t variante);
  const DkShader* ShaderFsrRcas(uint32_t variante);
  bool PintarSalida(DkImage& salida, uint32_t ancho_salida, uint32_t alto_salida, const ImagenDk& origen, uint32_t ancho,
                    uint32_t alto);
  // Port 730 (renut_ms_layer_resolve): 3D-engine direct-to-cube-face resolve with scale (zero DkBarrier_Full).
  struct CaraCubo3D {
    uint32_t nivel = 0;
    uint32_t cara = 0;
    uint32_t w = 0;
    uint32_t h = 0;
    const ImagenDk* origen = nullptr;
  };
  bool CopiarCarasCubo3D(ImagenDk& cubo, const CaraCubo3D* caras, uint32_t n_caras, float escala);
  // Direct cubemap slice resolve: maps resolved face/mip guest addresses directly to their cubemap slice so
  // Copiar() renders straight into (cubo, nivel, cara) instead of copying 54x into 2D Resueltas + 54x again.
  struct DestinoCaraCubo {
    uint64_t clave_cubo = 0;
    uint64_t serie_cubo = 0;
    uint8_t nivel = 0;
    uint8_t cara = 0;
    uint16_t ancho = 0;
    uint16_t alto = 0;
    uint16_t ancho_res = 0;
    uint16_t alto_res = 0;
    DkImageFormat formato = DkImageFormat_None;
    int32_t sesgo = 0;
    bool intercambio_rb = false;
  };
  std::unordered_map<uint32_t, DestinoCaraCubo> caras_cubo_directo_;
  std::unordered_set<uint32_t> caras_cubo_bloqueadas_;
  // Base-level face addresses of the cubes that could be made of resolved faces and were read from memory: only a
  // resolve at one of them can turn a cached cube of memory into one of resolved faces (ObtenerResuelta).
  std::unordered_set<uint32_t> caras_cubo_memoria_;
  // W3-4: spare backing images for cubemap scratch render targets so consecutive direct-slice resolves ping-pong
  // and avoid WAR fragment barriers between CopiarCarasCubo3D's read and the next slice's clear/draw.
  struct CuboPingPong {
    ImagenDk imagen;
    uint32_t ancho_sucio = 0;  // dirty rect written into `imagen` before its last swap-out
    uint32_t alto_sucio = 0;
  };
  std::unordered_map<ImagenDk*, CuboPingPong> cubo_pingpong_;
  void SoltarCuboPingPong(const ImagenDk* destino);
  void MaterializarCaraCubo2D(uint32_t base);
  void LimpiarCarasCuboDe(uint64_t clave_cubo, uint32_t min_nivel = 0);
  // W4-2: direct-to-cubemap-slice mip-chain rendering for n1479 (eliminates scratch RT + CopiarCarasCubo3D + clear).
  struct CuboSliceLeido {
    bool valido = false;
    uint64_t clave_cubo = 0;
    uint64_t serie_cubo = 0;
    uint8_t nivel = 0;
    uint8_t cara = 0;
    uint16_t ancho = 0;
    uint16_t alto = 0;
    uint32_t ranura = 0;
  };
  struct CuboRenderDirecto {
    bool activo = false;
    ImagenDk* destino_scratch = nullptr;
    uint64_t clave_cubo = 0;
    uint64_t serie_cubo = 0;
    uint8_t nivel = 0;
    uint8_t cara = 0;
    uint16_t ancho = 0;
    uint16_t alto = 0;
  };
  CuboRenderDirecto cubo_render_directo_{};
  void MaterializarCuboRenderDirecto(const ImagenDk* destino_o_null);
  // SMAA on the output (fh1_dk_smaa.cpp): origen (ancho x alto) smoothed into smaa_salida_, or directly into
  // destino_directo (ancho_salida x alto_salida, with optional DR upscale, clamped sharpen, and inline gamma ramp and
  // saturation) to skip the extra full-screen output pass at both 1.0x and dynamic resolution.
  bool CrearShadersSmaa();
  bool CrearShadersSmaaRampa(bool con_saturacion);
  bool CrearShadersSmaaDr(bool con_rampa, bool con_nitidez, bool con_saturacion);
  bool CrearImagenesSmaa(uint32_t ancho, uint32_t alto);
  bool AplicarSmaa(const ImagenDk& origen, uint32_t ancho, uint32_t alto, const ImagenDk*& resultado,
                   DkImage* destino_directo = nullptr, uint32_t ancho_salida = 0, uint32_t alto_salida = 0,
                   bool con_rampa = false, float nitidez = 0.0f, float saturacion = 1.0f);
  // The weather (fh1_weather): fh1_dk_rain.cpp runs its pass; the ground's snow, the flakes and the lightning have their own files.
  struct ShadersClima {
    struct Taller {  // shared with the compile thread
      std::mutex candado;
      std::vector<deko::Compilador::Resultado> hechos;
      size_t cuantos = 0;
    };
    std::shared_ptr<Taller> taller;
    int estado = 0;  // 1 ready, -1 failed
  };
  struct ParteClima {
    DkShader* shader;
    bool vertices;
    std::initializer_list<const char*> glsl;  // put together in this order
  };
  // What a layer needs to draw itself, in the scene's pass. Bound for all: the constants (rain::Wet) at uniform buffer 0 of both
  // stages; fragment textures 0 the last frame's picture, 1 the scene's depth, 2 its stencil; vertex texture 0 the depth.
  struct PaseClima {
    enum class Z : uint8_t { kNada, kEscena, kDetras };  // no test; in front of the scene; behind it (over what is nearer)
    enum class Mezcla : uint8_t { kAlfa, kSuma, kDoble, kLuz };  // c*a + dst*(1-a); c + dst*a; c + dst * second output; c + dst
    struct Estencil {
      uint32_t bits = 0, valor = 0;  // none; else the bits to look at and what they have to be
      bool igual = true;             // or not to be
    };
    DkCmdBuf cmd{};
    DkViewport vp{}, vp_entera{};
    bool con_z = false;  // the depth can be sampled (not with fh1_msaa)
    const ImagenDk* escena = nullptr;
    uint32_t coches = 0;
    rain::Air aire;
    void Pintar(const DkShader& vs, const DkShader& fs, uint32_t vertices, Z prueba, Estencil estencil, Mezcla mezcla,
                bool triangulos = false) const;
  };
  bool CompilarClima(ShadersClima& g, std::span<const ParteClima> partes, const char* nombre);
  bool CrearShadersLluvia();
  bool CrearShadersEscobillas();
  bool CrearShadersSuelo();
  void PintarSuelo(const PaseClima& pase);
  bool CrearShadersCopos();
  void PintarCopos(const PaseClima& pase);
  bool CrearShadersRayo();
  void PintarRayo(const PaseClima& pase);
  void AnotarCieloLluvia(const uint32_t* registros, const uint64_t claves[5], uint32_t pitch);
  const ImagenDk* EscenaAnteriorLluvia();
  uint32_t AnotarDibujoLluvia(const uint32_t* registros, uint32_t control_profundidad, uint64_t huella_ps);
  // A stencil reference and mask register as the rain needs it: reference in bits 0-7, the bits tested in 8-15, written in 16-23.
  static uint32_t EstencilLluvia(uint32_t refmascara, uint32_t marcas) {
    if (marcas & 8u) refmascara |= rain::kRoadStencil;
    if (marcas & 16u) refmascara &= ~(rain::kRoadStencil << 8);
    if (marcas & 32u) refmascara &= ~(rain::kRoadStencil << 16);
    return refmascara;
  }
  void DibujarLluvia();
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
  bool EmpezarPase(const uint64_t claves[5], uint32_t pitch, const DkResHandle* texturas_ps = nullptr,
                   uint32_t n_texturas_ps = 0, const DkResHandle* texturas_vs = nullptr, uint32_t n_texturas_vs = 0);
  // The DKSH of a library shader for that specialization value (masked) and, for a vertex shader, the
  // interpolators it keeps. nullptr if it cannot be had (logged once).
  // `variante_ps` (pixel shaders): kVariante* flags (fh1_dk_dibujos.cpp), part of the DKSH cache key; 0 is the
  // library's shader as is.
  // FH1-nx: the DKSH of a game shader's variant: the specialization constants it declares at `valores` (the rest
  // at their defaults) and, for a vertex shader, its inputs rebuilt from the draw's table (RemapearEntradas).
  // nullptr if it cannot be compiled (logged once).
  // FH1-nx: a game shader's GLSL (from the package, by the container's hash), the constants it declares and what it
  // binds. `listo` once read; `glsl` empty if the package does not have it.
  struct InfoShader {
    struct TexturaPre {
      uint16_t tipo = 0;             // 0 = kSinPalabra (empty), else 12/13/14
      uint8_t registro = 0;          // 0..31
      uint8_t registro_sampler = 0;  // 0..31
    };
    bool listo = false;
    bool tiene_ranuras_atadas = false;  // declares boundslot constants 958..961
    bool saltar_vs = false;             // precomputed fh1_dk_saltar_vs match (InfoDe)
    bool descarta_glsl = true;          // PS has intrinsic discard beyond 903 alpha-test & 900 blend-skip
    bool escribe_z_glsl = false;        // PS writes gl_FragDepth
    int32_t constante_alfa = -1;        // PS whose alpha is one of its constants (ConstanteDeAlfa)
    bool txq_sin_normalizar = false;    // PS divides unnormalized pixel coords by textureSize (DR needs guest dims via UBO 3)
    uint16_t mascara_entradas = 0;      // bit n: declares input unpack constant 940 + n
    uint8_t n_texturas_pre = 0;
    uint32_t mascara_ranuras_tex = 0;   // union of (1<<registro)|(1<<registro_sampler) across all textures
    std::array<TexturaPre, 32> texturas_pre{};
    std::string glsl;
    std::vector<fh1::deko::ConstanteEspecializacion> declaradas;
    std::vector<uint16_t> booleanos;  // declared Xenos boolean indices (id - 1000, in [0, 255])
    fh1::deko::UsoShader uso;
  };
  InfoShader& InfoDe(const EntradaShader& entrada);
  const DkShader* ShaderDe(const EntradaShader& entrada, const InfoShader& info,
                           std::span<const fh1::deko::ConstanteEspecializacion> valores,
                           const EntradaVerticesDk* entrada_vs = nullptr, bool especulativa = false);
  const DkShader* ShaderDeLento(const EntradaShader& entrada, const InfoShader& info,
                                std::span<const fh1::deko::ConstanteEspecializacion> valores,
                                const EntradaVerticesDk* entrada_vs, bool especulativa);
  struct UltimaBusquedaShader {
    const EntradaShader* entrada = nullptr;
    const DkShader* resultado = nullptr;
    uint64_t clave_entradas = 0;
    uint32_t n = 0;
    std::array<fh1::deko::ConstanteEspecializacion, 72> valores{};
  };
  // 64-entry direct-mapped cache per (vertex/pixel, generic/speculative) kind so draws across
  // dozens of materials/variants in a frame do not thrash ShaderDe.
  std::array<std::array<UltimaBusquedaShader, 64>, 4> ultima_busqueda_{};
  // Direct-mapped draw-level VS/PS caches: bypasses valores_vs/valores_ps construction and ShaderDe
  // memcmp completely for steady-state shaders. Invalidated when RecogerCompilaciones adds new DKSH.
  struct EntradaDrawVs {
    const EntradaShader* vs = nullptr;
    const EntradaVerticesDk* entrada = nullptr;
    const DkShader* resultado = nullptr;
    uint32_t generacion = 0;
    uint32_t leidas = 0;
    uint32_t fijadas = 0, bajas = 0, altas = 0;
    uint32_t vs_inputs = ~0u;
    uint16_t bool_bits = 0;
    uint8_t flags = 0;
    uint8_t fue_espec = 0;
  };
  struct EntradaDrawPs {
    const EntradaShader* ps = nullptr;
    const DkShader* resultado = nullptr;
    uint32_t generacion = 0;
    uint32_t ceros = 0;
    uint16_t bool_bits = 0;
    uint16_t recorte = 0;
    uint8_t estado = 0;  // (alfa_fn & 0xF) | ((modo_mezcla & 0x3) << 4) | (temprana << 6) | (txq_guest << 7)
    uint8_t fue_espec = 0;
    uint16_t pad = 0;
  };
  static_assert(sizeof(EntradaDrawVs) == 56, "EntradaDrawVs compact 56-byte entry");
  static_assert(sizeof(EntradaDrawPs) == 32, "EntradaDrawPs compact 32-byte entry");
  struct EntradaDrawVsMru {
    EntradaDrawVs dvs{};
    uint64_t bool_gen = 0;
  };
  struct EntradaDrawPsMru {
    EntradaDrawPs dps{};
    uint64_t pase_serie = UINT64_MAX;
    uint64_t bool_gen = 0;
    uint32_t mascaras = UINT32_MAX;
    uint32_t mezclas[4] = {};
    uint8_t depth_write_raw = 0xFFu;
    uint8_t valido = 0;
  };
  std::array<EntradaDrawVs, 2048> cache_draw_vs_{};
  std::array<EntradaDrawPs, 2048> cache_draw_ps_{};
  std::array<EntradaDrawVsMru, 4> dvs_mru_{};
  std::array<EntradaDrawPsMru, 4> dps_mru_{};
  // Logical MRU order -> physical slot, for both draw MRUs (Wave 7-1): hits/register rotate 4 index bytes
  // instead of shifting 56 B / ~64 B entries. Physical slot reused on register is orden_[3] before rotation.
  std::array<uint8_t, 4> dvs_mru_orden_{0, 1, 2, 3};
  std::array<uint8_t, 4> dps_mru_orden_{0, 1, 2, 3};
  EntradaDrawVs ultimo_dvs_{};
  EntradaDrawVs previo_dvs_{};  // 1-entry L1 secondary before 96 KB cache_draw_vs_
  uint64_t ultimo_dvs_bool_gen_ = 0;
  // Wave 7-1: packed-boolean cache (per VS/PS span, keyed by span identity + generacion_booleanos).
  struct CacheBooleanosPlano {
    const uint16_t* datos = nullptr;
    size_t n = 0;
    uint64_t gen = 0;
    uint16_t bits = 0;
    bool valido = false;
  };
  CacheBooleanosPlano cache_bool_vs_, cache_bool_ps_;
  EntradaDrawPs ultimo_dps_{};
  EntradaDrawPs previo_dps_{};  // 1-entry L1 secondary before 64 KB cache_draw_ps_
  uint64_t ultimo_dps_pase_serie_ = UINT64_MAX;
  uint64_t ultimo_dps_bool_gen_ = 0;
  uint32_t ultimo_dps_mascaras_ = UINT32_MAX;
  uint32_t ultimo_dps_mezclas_[4] = {};
  uint32_t ultimo_dps_depth_write_raw_ = UINT32_MAX;
  bool ultimo_dps_rapido_valido_ = false;
  bool provisionales_pendientes_ = false;
  uint32_t generacion_shaders_ = 1;
  void RecogerCompilaciones();
  [[gnu::noinline, gnu::cold]] void CortarEtapaLento(uint32_t etapa, uint64_t& marca_etapa, uint64_t& espera_etapa);
  struct CacheRanuraFetch;
  [[gnu::noinline]] void ResolverRanuraFetchLento(const uint32_t* fetch, uint16_t tipo, uint64_t sgen,
                                                  CacheRanuraFetch& rf, bool forzar);
  [[gnu::noinline]] void EnlazarTexturas(const uint32_t* r, const InfoShader& info,
                                         std::array<DkResHandle, 32>& handles, uint32_t& n,
                                         uint64_t* valido_hasta_out, uint32_t* mascara_out,
                                         bool* tiene_resuelta_out, uint32_t (*txq_dims_out)[4],
                                         uint32_t& tex0_ancho, uint32_t& tex0_alto,
                                         uint32_t& tex0_formato, uint32_t& tex0_sampler,
                                         bool forzar, bool* frescas_out,
                                         uint32_t* resuelta_mask_out = nullptr,
                                         uint32_t* tex_slot_ids_out = nullptr);

  struct EntradaTexturasPs;
  [[gnu::noinline]] bool RefrescarResueltasPs(EntradaTexturasPs& e, const uint32_t* r, const InfoShader& info);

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
                           uint64_t& valido_hasta, bool& es_resuelta_out, bool forzar = false,
                           bool* fresco_out = nullptr, uint32_t* tex_slot_id_out = nullptr);
  bool RevalidarTexturaEnSitio(TexturaDk& t);
  struct TexSlot {
    uint32_t gen = 1;  // bumped on allocate, recreate/invalidate, and free (never 0)
    uint32_t base = 0; // guest physical base address (for resolved-texture aliasing check)
    TexturaDk* tex = nullptr;
  };
  const TexSlot* TexSlotDe(uint32_t id) const noexcept { return id < tex_slots_.size() ? &tex_slots_[id] : nullptr; }
  uint32_t GeneracionTexSlot(uint32_t id) const noexcept { return id < tex_slots_.size() ? tex_slots_[id].gen : 0u; }
  uint32_t AsignarTexSlot(TexturaDk& t, uint32_t base);
  void InvalidarTexSlot(uint32_t id) noexcept;
  void LiberarTexSlot(uint32_t id) noexcept;
  uint32_t VistaDe(const ImagenDk& imagen, uint32_t swizzle_guest, uint16_t swizzle_host);
  uint32_t VistaDeSliceCubo(const ImagenDk& imagen, uint32_t nivel, uint32_t cara, uint32_t swizzle_guest,
                            uint16_t swizzle_host);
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
  void RecortarDestinosSiHaceFalta();
  void RecortarResueltas();
  uint64_t siguiente_intento_descriptores_ = 0;
  uint64_t siguiente_recorte_destinos_ = 0;
  uint64_t siguiente_recorte_resueltas_ = 0;
  size_t cubeta_texturas_ = 0;  // incremental bucket cursor for smooth texture eviction
  bool poco_sitio_imagenes_ = false;  // the image heap runs low: idle textures go, whatever their own limit
  bool imagen_rechazada_ = false;  // an image was refused since the last RecortarDestinosSiHaceFalta that ran

  deko::BaseDeko3d& proveedor_;
  const fh1::deko::PaqueteGlsl& paquete_;
  deko::Compilador& compilador_;
  rex::memory::Memory* memoria_;
  deko::Nucleo nucleo_;  // the ring thread's

  // Work slots and frames
  uint64_t serie_imagenes_ = 0;

  // Render targets, resolved textures
  std::unordered_map<uint64_t, ImagenDk> destinos_;
  std::unordered_map<uint64_t, ImagenDk> profundidades_;
  // Port 593 (renut_dynamic_keep_sets): park scaled color/depth targets across DR transitions (0-alloc ping-pong).
  std::unordered_multimap<uint64_t, ImagenDk> destinos_aparcados_;
  std::unordered_multimap<uint64_t, ImagenDk> profundidades_aparcadas_;
  std::unordered_map<uint32_t, Resuelta> resueltas_;
  // 128-entry direct-mapped fast cache (positive & negative) for TexturaResuelta(); invalidated on map/escrita change.
  struct EntradaResueltaRapida {
    uint32_t direccion = 0;
    uint32_t gen = 0;
    const ImagenDk* imagen = nullptr;
  };
  std::array<EntradaResueltaRapida, 128> resueltas_rapida_{};
  uint32_t resueltas_gen_ = 1;
  void InvalidarResueltasRapida() {
    if (++resueltas_gen_ == 0) {
      resueltas_rapida_.fill({});
      resueltas_gen_ = 1;
    }
  }
  // FH1-nx (fh1_dk_conservar_resueltas): the resolved textures an address had before another size or format took
  // it, kept to be taken back instead of creating an image again (FH1 alternates them every frame).
  std::unordered_multimap<uint32_t, Resuelta> resueltas_aparcadas_;
  // Read-backs: kBytesLecturaRanura per work slot in one CPU-cached, GPU-uncached block
  std::vector<LecturasRanura> lecturas_;
  DkMemBlock lectura_bloque_ = nullptr;
  uint8_t* lectura_cpu_ = nullptr;
  DkGpuAddr lectura_gpu_ = 0;
  // FH1-nx Phase 2: lazily allocated staging block for on-demand full-res read-backs (0 bytes during normal play).
  DkMemBlock lectura_sincrona_bloque_ = nullptr;
  uint8_t* lectura_sincrona_cpu_ = nullptr;
  DkGpuAddr lectura_sincrona_gpu_ = 0;
  uint32_t lectura_sincrona_bytes_ = 0;
  uint64_t lecturas_sincronas_ = 0;
  struct CapturaPequena {
    uint64_t ultimo = 0;      // the last frame that resolved it, plus 1
    uint64_t leido = 0;       // the frame of this run that was read back, plus 1; 0: none yet
  };
  std::unordered_map<uint32_t, CapturaPequena> capturas_pequenas_;  // per base address
  std::unordered_map<uint32_t, fh1::nativo::RachaPintura> pinturas_;  // per base address: a paint job's pictures
  uint64_t pintura_hasta_ = 0;  // a paint job is being drawn before this frame: its small mips are read too
  uint64_t lecturas_hechas_ = 0, lecturas_escritas_ = 0, lecturas_sin_sitio_ = 0;
  std::unordered_map<uint32_t, float> media_lectura_;  // per RB_COPY_DEST_BASE: the mean byte of its last read-back written to the game
  uint32_t lecturas_registradas_ = 0;                    // frozen read-backs logged (capped)
  // GPU time: timestamps at the start and the end of each work's command list (the pre-list's uploads before it are
  // not counted). Totals since start, as TiempoGpu gives them.
  std::vector<std::vector<uint8_t>> marcas_;  // per slot: the category starting at each timestamp
  static constexpr uint32_t kRanurasOclusion = 3;
  static constexpr uint32_t kReportesOclusionPorRanura = 1024;  // 512 begin/end spans per slot
  EstadoOclusionDk<kRanurasOclusion, kReportesOclusionPorRanura> oclusion_;
  std::array<uint64_t, kRanurasOclusion> oclusion_trabajo_{};
  std::array<bool, kRanurasOclusion> marcas_detalladas_{};
  uint64_t gpu_ns_ = 0, gpu_trabajos_ = 0;
  uint64_t gpu_trabajos_detallados_ = 0;
  std::array<uint64_t, kGpuCategorias> gpu_categorias_ns_{};
  uint64_t marca_fin_previa_ = 0;  // raw end timestamp of the last work read
  std::atomic<double> hueco_gpu_ms_{0.0};  // the last gap between two works (read by the profiler window)
 public:
  double HuecoGpuMs() const override { return hueco_gpu_ms_.load(std::memory_order_relaxed); }
  double CuadrosSobre50() const override { return sobre_50_pct_.load(std::memory_order_relaxed); }
 private:
  std::atomic<double> sobre_50_pct_{0.0};
  // The report's detail (2026-11-13): draws by the bound pass's GPU category, depth-only draws outside the shadow
  // maps, and every frame's time in the interval (for its percentiles), unrounded nanoseconds. corrida_ keeps the
  // bounded, warmup-excluded last 600 s window for the exact nearest-rank run p99.
  std::array<uint64_t, kGpuCategorias> dibujos_cat_{}, informe_dibujos_cat_{};
  uint64_t dibujos_solo_z_ = 0, informe_solo_z_ = 0;
  std::vector<uint64_t> cuadros_ns_;
  fh1::nativo::VentanaCuadros corrida_;
  uint64_t corrida_primer_swap_ns_ = 0;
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
  struct EntradaBorradoPrevio {
    uint64_t serie = 0;
    EstadoBorrado estado{};
  };
  static constexpr uint32_t kMaxBorradoPrevio = 16;
  std::array<EntradaBorradoPrevio, kMaxBorradoPrevio> borrado_previo_{};
  uint32_t borrado_previo_n_ = 0;
  uint32_t borrado_previo_pos_ = 0;
  EstadoBorrado* BuscarBorradoPrevio(uint64_t serie) {
    for (uint32_t i = 0; i < borrado_previo_n_; ++i) {
      if (borrado_previo_[i].serie == serie) return &borrado_previo_[i].estado;
    }
    return nullptr;
  }
  EstadoBorrado& PonerBorradoPrevio(uint64_t serie) {
    if (EstadoBorrado* e = BuscarBorradoPrevio(serie)) return *e;
    if (borrado_previo_n_ < kMaxBorradoPrevio) {
      EntradaBorradoPrevio& slot = borrado_previo_[borrado_previo_n_++];
      slot = {serie, {}};
      return slot.estado;
    }
    EntradaBorradoPrevio& slot = borrado_previo_[borrado_previo_pos_];
    borrado_previo_pos_ = (borrado_previo_pos_ + 1u) % kMaxBorradoPrevio;
    slot = {serie, {}};
    return slot.estado;
  }
  void BorrarBorradoPrevio(uint64_t serie) {
    for (uint32_t i = 0; i < borrado_previo_n_; ++i) {
      if (borrado_previo_[i].serie == serie) {
        borrado_previo_[i] = borrado_previo_[--borrado_previo_n_];
        if (borrado_previo_n_ == 0) {
          borrado_previo_pos_ = 0;
        } else if (borrado_previo_pos_ >= borrado_previo_n_) {
          borrado_previo_pos_ %= borrado_previo_n_;
        }
        return;
      }
    }
  }
  uint64_t borrados_saltados_ = 0;
  uint64_t borrados_dibujados_ = 0;  // XDK clear rectangles given to the GPU as clears
  // Pixel shader variants in use (report): early depth, glow natural or soft.
  uint64_t dibujos_z_temprana_ = 0, dibujos_resplandor_ = 0;
  // fh1_dk_recorte_faros: headlight pool passes cut to their light, off screen, left full screen; pixels not drawn.
  // faros_shader_ counts every pool pass; faros_sin_recorte_ is broken down by the check that refused it.
  uint64_t faros_vistos_ = 0, faros_fuera_ = 0, faros_sin_recorte_ = 0, faros_pixeles_ahorrados_ = 0;
  uint64_t faros_con_z_ = 0;  // of the cut ones, with the depth bounds test too
  uint64_t faros_shader_ = 0, faros_gate_ = 0, faros_galleta_ = 0, faros_rampa_ = 0;
  uint64_t faros_rect_const_ = 0, faros_rect_det_ = 0, faros_rect_vte_ = 0, faros_rect_camara_ = 0,
           faros_rect_vacia_ = 0;

  // Textures, samplers, descriptors. Image descriptors: 0-2 the empty 2D, 3D and cube textures, then on demand.
  // A freed slot waits for the fence of the slot it was freed in.
  std::unordered_map<uint64_t, TexturaDk> texturas_;
  CacheDirecta<uint64_t, TexturaDk, 12> cache_texturas_;  // 4096 entries (2-way); forgets a key on erase
  std::vector<TexSlot> tex_slots_;
  std::vector<uint32_t> tex_free_slots_;
  uint64_t bytes_texturas_ = 0;
  // Texture checks (the Vulkan path's C3): the sampled recheck of stable textures (fh1_nativo_huellas_muestreo,
  // its guard: the first kMuestrasAComprobar stable rechecks compute both hashes) and the per-frame budget
  // (fh1_nativo_huellas_kb_fotograma). Counters are totals.
  static constexpr uint64_t kMuestrasAComprobar = 512;
  static constexpr uint32_t kAplazamientoMax = 8;
  // Guest addresses whose sample missed a change the whole hash saw: always rechecked whole (per-address cap;
  // pruned on texture eviction so sampling is never disabled globally).
  static constexpr size_t kBasesSinMuestraMax = 256;
  std::unordered_set<uint32_t> bases_sin_muestra_;
  int32_t muestreo_huellas_ = -1;  // -1: not read yet; 0: off; N: 1 in N stable rechecks is whole
  uint32_t intervalo_max_huellas_ = 64;  // fh1_nativo_huellas_intervalo_max
  uint64_t presupuesto_huellas_ = 0;  // bytes per frame, 0 = no limit
  uint64_t fotograma_huellas_ = 0, bytes_huella_fotograma_ = 0;
  uint64_t muestras_comprobadas_ = 0, muestras_aciertos_ = 0, muestras_distintas_ = 0;
  uint64_t bytes_huella_ = 0, bytes_ahorrados_muestra_ = 0, huellas_aplazadas_ = 0;
  uint64_t informe_bytes_huella_ = 0, informe_bytes_ahorrados_muestra_ = 0, informe_muestras_aciertos_ = 0;
  uint64_t informe_huellas_aplazadas_ = 0;
  std::unordered_map<uint64_t, uint32_t> vistas_;                  // (serie, swizzles) -> descriptor
  CacheDirecta<uint64_t, uint32_t, 11> cache_vistas_;              // 2048 entries (2-way); forgets a key on erase
  std::unordered_map<uint64_t, std::vector<uint64_t>> vistas_por_serie_;
  std::vector<uint32_t> descriptores_libres_;
  std::vector<std::vector<uint32_t>> descriptores_por_liberar_;  // per work slot
  // Per image descriptor slot: ImagenDk::serie for dynamic (UsageRender) images, 0 for static game textures.
  // ranuras_con_serie_ is a compact 1-bit-per-slot pre-filter (2 KB for 16,384 descriptors vs 128 KB for
  // serie_por_ranura_) so static textures (~95% of draw bindings) never touch serie_por_ranura_.
  std::vector<uint64_t> serie_por_ranura_;
  std::vector<uint64_t> ranuras_con_serie_;
  uint64_t ranuras_serie_epoca_ = 1;
  void FijarSerieRanura(uint32_t ranura, uint64_t serie) {
    if (ranura >= serie_por_ranura_.size()) {
      return;
    }
    if (serie_por_ranura_[ranura] == serie) {
      return;
    }
    serie_por_ranura_[ranura] = serie;
    ++ranuras_serie_epoca_;
    const uint64_t bit = uint64_t(1) << (ranura & 63u);
    if (serie) {
      ranuras_con_serie_[ranura >> 6] |= bit;
    } else {
      ranuras_con_serie_[ranura >> 6] &= ~bit;
    }
  }
  uint64_t SerieDeRanura(uint32_t ranura) const {
    if (ranura >= serie_por_ranura_.size()) [[unlikely]] {
      return 0;
    }
    if (((ranuras_con_serie_[ranura >> 6] >> (ranura & 63u)) & 1ull) == 0) [[likely]] {
      return 0;
    }
    return serie_por_ranura_[ranura];
  }
  uint32_t siguiente_descriptor_ = 8;
  std::unordered_map<uint32_t, uint32_t> samplers_;
  // 256-entry L1-resident direct-mapped sampler cache (.second = ranura + 1, 0 = empty).
  std::array<std::pair<uint32_t, uint32_t>, 256> sampler_rapido_{};  // key -> descriptor
  uint32_t siguiente_sampler_ = 1;
  std::array<ImagenDk, 3> vacias_;
  ImagenDk vacia_blanca_;  // slot 3: 1x1 white (1.0) 2D texture for unresolved depth formats (k_24_8 / k_24_8_FLOAT)
  ImagenDk mascara_luz_;  // FH1-nx: the shadow mask with shadows off: every pixel lit (descriptor kRanuraMascaraLuz)
  uint64_t mascara_resuelta_en_ = 0;  // the frame of the game's last resolve of the mask
  std::vector<uint8_t> temporal_;       // untiled texture levels before they go to the upload ring
  std::vector<uint8_t> temporal_conv_;  // CPU-converted texels (DXT3A->R8, exp_adjust/gamma/mixed-sign->16F)
  // Ports 654/658/712 (renut_draw_hot_line): all per-draw switches packed onto ONE 64-byte cache line
  // refreshed at startup and once per Swap (zero scattered static-const BSS lines or per-draw REXCVAR_GET).
  struct alignas(64) DrawHot {
    int32_t voltear_y = 0;
    int32_t volcar_copia = -1;
    int32_t sombras_sesgo_const = 0;
    int32_t sombras_sesgo_pend = 0;
    int32_t tiled_cache_min_dibujos = 8;
    uint8_t tabla_entradas = 1;
    uint8_t compilar_en_fondo = 1;
    uint8_t anticipar_geometria = 1;
    uint8_t saltar_invisibles = 1;
    uint8_t omitir_cull_ambos = 1;
    uint8_t sin_ps_sin_color = 1;
    uint8_t ps_solo_alfa = 1;
    uint8_t sombras_sin_veg = 0;
    uint8_t lejanas_sin_veg = 0;
    uint8_t alias_mascara = 1;
    uint8_t recorte_faros = 1;
    uint8_t aplazar_cielo = 1;
    uint8_t stencil_inerte = 1;
    uint8_t solo_posicion = 1;
    uint8_t especializar_vs = 1;
    uint8_t especializar_entradas = 1;
    uint8_t booleanos_constantes = 1;
    uint8_t salidas_vs = 1;
    uint8_t z_temprana = 1;
    uint8_t z_temprana_opacos = 1;
    uint8_t alfa_constante = 1;
    uint8_t recorte_salidas = 1;
    uint8_t mezcla_salto = 1;
    uint8_t enlace_parcial = 1;
    uint8_t por_diferencias = 1;
    uint8_t por_sucias = 1;
    uint8_t perfil_variantes = 0;
    uint8_t perfil_barrera = 0;
    uint8_t cubo_mip_directo = 1;
  };
  static_assert(sizeof(DrawHot) <= 64, "DrawHot must fit in one 64-byte Cortex-A57 L1D cache line");
  DrawHot hot_{};
  void RefrescarCalientes();

  // Per fetch constant, within one frame: 4-way set-associative 2K memo (164 KiB, fits cleanly in L2).
  struct CacheFetch {
    std::array<uint32_t, 6> fetch{};
    uint64_t fotograma = UINT64_MAX;
    uint64_t valido_hasta = 0;
    uint64_t generacion = 0;
    uint64_t generacion_resueltas = 0;
    uint32_t ranura = 0, sampler = 0, ancho = 0, alto = 0;
    uint32_t tex_slot_id = UINT32_MAX;
    uint16_t tipo = 0;  // FH1-nx: the dimension it was prepared for (D3DXPARAMETER_TYPE)
    bool es_resuelta = false;
    // Frame in which the bound texture passed whole current-frame validation (resolved/empty results count as proven by
    // their generation); a HUD/UI hit requires this to be the current frame.
    uint64_t validado_entero = 0;
  };
  static constexpr size_t kCacheFetchSets = 512;  // 512 x 4 = 2,048 entries (~164 KiB)
  struct CacheFetchSet {
    CacheFetch vias[4]{};
    uint8_t victima = 0;
  };
  std::unique_ptr<CacheFetchSet[]> cache_fetch_sets_;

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
  // `ancho`: its width; 0, the source's.
  bool PrepararImagenDerivada(Escalada& e, DkImageFormat formato, const ImagenDk& fuente, const char* que, bool& nueva,
                              uint32_t ancho = 0);
  std::unordered_map<uint32_t, Escalada> recortadas_;  // by base (ResueltaRecortada)
  const ImagenDk* ResueltaRecortada(uint32_t base, const ImagenDk& fuente, uint32_t ancho);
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
  DkShader gs_estrellas_{};  // points of one size whose pixel shader reads TEXCOORD0 alone: the 9096 stars
  bool gs_estrellas_valido_ = false;
  void CrearShadersGeometria();

  // Vertex input (the same VS with the same patched fetches gives the same input)
  std::unordered_map<uint64_t, std::unique_ptr<EntradaVerticesDk>> entradas_;
  std::unordered_map<uint64_t, std::vector<const EntradaVerticesDk*>> dedupe_atributos_;
  std::unordered_map<uint64_t, std::vector<const EntradaVerticesDk*>> dedupe_bufers_;
  uint32_t sig_id_atributos_ = 1;
  uint32_t sig_id_bufers_ = 1;
  CacheDirecta<uint64_t, std::unique_ptr<EntradaVerticesDk>, 11> cache_entradas_;  // 2048 entries (2-way); never erased
  const EntradaShader* entrada_vs_ = nullptr;
  uint64_t entrada_generacion_ = UINT64_MAX;
  const EntradaVerticesDk* entrada_actual_ = nullptr;

  // What the draw path has emitted in the current command list. Hot fields (touched on every draw) come first so
  // they sit in the first cache lines; cold/large arrays follow.
  struct Grabado {
    bool valido = false;
    bool pase_valido = false;
    uint16_t vtx_mascara = 0;
    uint64_t pase_serie = 0;  // goes up at every pass change (the framing cache depends on it)
    const DkShader* vs = nullptr;
    const DkShader* ps = nullptr;
    const DkShader* gs = nullptr;
    // Packed fixed state (Wave 7-1): raw_raster legitimately uses bits 0..4 ((modo_sc&7)|8|16), raw_color_mask
    // bits 0..19 ((c_mask<<16)|(mascaras&0xFFFF)), raw_ds_flags bits 0..2, plus reinicio and
    // viewport_primer_mosaico -- 5+20+3+1+1 = 30 bits, no overlap/truncation. Any component holding the
    // UINT32_MAX "unknown" sentinel (OlvidarTrasCopia3D) packs to UINT64_MAX, which no legitimate state equals.
    uint64_t raw_estado_fijo = UINT64_MAX;
    uint64_t texturas_ps_version = 0;  // EntradaTexturasPs::version bound on DkStage_Fragment when valido
    uint64_t viewport_pase_serie = UINT64_MAX;
    DkGpuAddr ubo[3] = {};
    DkGpuAddr ubo_compartidas_fs = 0;
    DkGpuAddr ubo_compartidas_gs = 0;
    DkGpuAddr idx_dir = 0;       // bound index buffer GPU VA (0 = unknown/unbound)
    uint32_t idx_fmt = UINT32_MAX;  // bound DkIdxFormat (UINT32_MAX = unknown)
    const EntradaVerticesDk* entrada = nullptr;
    uint32_t vs_inputs_actual = ~0u;     // vs_inputs mask of currently bound g_.vs
    uint32_t vs_inputs_atributos = ~0u;  // masked attribute set currently bound on the GPU
    DkScissor tijera{};
    uint32_t viewport_alto_destilado = 0;
    bool sesgo_valido = false;
    float sesgo[2] = {};
    float sesgo_clamp = 0.0f;
    // Raw guest inputs for fast state-diff skip when g_.valido is true (veinte44).
    uint32_t raw_raster = 0;
    uint32_t raw_color_mask = 0;
    uint32_t raw_ds_flags = 0;
    uint32_t raw_ds_ctrl = 0;
    bool reinicio = false;
    uint32_t pase_ancho = 0, pase_alto = 0;
    bool viewport_primer_mosaico = false;
    // Cold/remaining fields.
    DkGpuAddr ventana_base = 0;  // FH1-nx: the memory window (SSBO 15) base address bound (0 = none)
    uint32_t n_texturas = 0;
    uint32_t n_texturas_vs = 0;
    bool volteado = false;
    uint32_t raw_mezclas[4] = {};
    uint32_t raw_mezcla_constante[4] = {};
    float raw_viewport[6] = {};
    // The vertex buffer ranges bound to each slot (bit k of vtx_mascara: slot k is known): a draw does not bind again what is
    // there (renut-nx's banjo_deko3d_vtx_dedupe). Whatever sets valido = false, or forgets g_, forgets these too.
    std::array<DkBufExtents, 16> vtx{};
    uint64_t pase[5] = {};
    DkRasterizerState raster{};
    DkColorState color{};
    DkColorWriteState mascaras{};
    DkDepthStencilState profundidad{};
    std::array<DkBlendState, 4> mezclas{};
    float viewport[6] = {};
    float mezcla_constante[4] = {};
    uint32_t stencil[2] = {};
    std::array<DkResHandle, 32> texturas{};
    std::array<DkResHandle, 16> texturas_vs{};
    // Consecutive-draw vertex stream memo (valid while corresponding bit of vtx_mascara is set & epoca matches).
    std::array<const uint8_t*, 16> vtx_datos{};
    std::array<uint32_t, 16> vtx_bytes{};
    std::array<uint32_t, 16> vtx_orden{};
    std::array<uint64_t, 16> vtx_epoca{};
    static uint64_t EmpaquetarEstadoFijo(uint32_t rr, uint32_t cm, uint32_t ds, bool re, bool pm) {
      if (rr == UINT32_MAX || cm == UINT32_MAX || ds == UINT32_MAX) return UINT64_MAX;
      return uint64_t(rr & 0x1Fu) | (uint64_t(cm & 0xFFFFFu) << 5) | (uint64_t(ds & 0x1Fu) << 25) |
             (uint64_t(re ? 1u : 0u) << 30) | (uint64_t(pm ? 1u : 0u) << 31);
    }
    void RefrescarEstadoFijo() {
      raw_estado_fijo = EmpaquetarEstadoFijo(raw_raster, raw_color_mask, raw_ds_flags, reinicio, viewport_primer_mosaico);
    }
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
    bool hud = false;  // this deferred draw came from a format-10 HUD/UI pass (counts as an issued HUD draw)
  };
  CieloDk cielo_{};
  uint64_t claves_pase_previo_[5] = {};
  enum : uint32_t { kCieloMirando = 0, kCieloAplazando = 1, kCieloDescartado = 2 };
  uint32_t cielo_guardia_ = kCieloMirando;
  uint32_t cielo_guardia_en_fotograma_ = 0, cielo_guardia_max_ = 0;
  uint64_t cielo_guardia_fotogramas_ = 0, cielo_guardia_con_uno_ = 0;
  uint64_t cielo_aplazados_ = 0, cielo_emitidos_ = 0;
  // W6-A3: sky guard rejection diagnostics (exposed in InformePeriodico when guard != passed).
  uint64_t cielo_ps_visto_ = 0;
  uint64_t cielo_rej_cat_ = 0, cielo_rej_opaco_ = 0, cielo_rej_z_ = 0, cielo_rej_stencil_ = 0;
  uint64_t cielo_rej_salidas_ = 0, cielo_rej_idx_ = 0, cielo_rej_dib0_ = 0, cielo_rej_ocl_ = 0;
  // Vertex uploads already made in this work slot (the Vulkan path's DedupeVertices: exact within a work, forgotten at
  // every guest wait for the GPU, g_sincronizaciones_anillo).
  DedupeVertices dedupe_;
  // fh1_dk_perfil_gpu_s: one frame every N seconds gets a GPU timestamp right before and right after each draw
  // (that frame is slower: the GPU finishes each draw before the next), so each pass and each shader gets its own
  // time; the report names the shaders by their library fingerprint, with uam's registers and code size.
  struct DatosShaderDk {
    uint64_t huella = 0;
    uint32_t numero = 0, espec = 0, variante = 0;
    bool vertices = false;
    uint32_t registros = 0, bytes_codigo = 0, scratch = 0;
    uint32_t vs_inputs = ~0u;  // DKSH SPH imap_generic_vector mask of generic vertex attributes actually read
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
    // Not zero: a copy timed whole (the barrier, the state, the draw or transfer). 1 = 3D engine draw (Copiar3D),
    // 2 = experimental copy-engine transfer (fh1_dk_copias_copyengine). ancho/alto its size,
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
  void EnviarParcialSiToca(bool cambio_pase);  // fh1_dk_envio_parcial
  // Colour resolves in tile bands (fh1_dk_copias_union): FH1 resolves its scene in three bands of one target into one texture
  // (1280x256, 256, 208 rows), one after another with no draw between (the host drew the whole frame in the first tile).
  // Once that chain has been seen, the first band copies all of its rows and the next two are skipped, while nothing wrote
  // the source's rows or the destination in between (draws, clears of those rows, a restore, another copy).
  bool Copiar3DBandas(ImagenDk& origen, uint32_t x0, uint32_t y0, uint32_t ancho, uint32_t alto, ImagenDk& destino,
                      uint32_t dx, uint32_t dy, float escala = 1.0f, bool borrara = false,
                      bool puede_intercambiar = false, bool* intercambio = nullptr, uint32_t base_destino = 0,
                      bool puede_frontal = false, bool* frontal_diferido = nullptr,
                      bool puede_intercambiar_sin_borrado = false, const ImagenDk* resto = nullptr);
  bool EsContinuacionIntercambioSinBorrado(const ImagenDk& origen, const ImagenDk& destino, uint32_t x0, uint32_t y0,
                                           uint32_t ancho, uint32_t alto, uint32_t dx, uint32_t dy, float escala,
                                           bool borrara) const;
  void UnionBorrado(uint64_t serie, uint32_t desde, uint32_t hasta);  // a clear of rows of the image `serie`
  void OlvidarBandasDe(const ImagenDk* imagen, bool conservar_patrones = false);
  struct CadenaBandas {  // a chain of adjacent bands: seen (ultima_banda_, patron_) or in use (union_copia_)
    bool viva = false;
    ImagenDk* origen_ptr = nullptr;
    ImagenDk* destino_ptr = nullptr;
    uint32_t base_destino = 0;  // guest resolved address: survives parking/unparking in resueltas_aparcadas_
    uint32_t ancho_img = 0, alto_img = 0;
    DkImageFormat formato_img = DkImageFormat_None;
    float escala_img = 1.0f;
    uint32_t ancho_dst = 0, alto_dst = 0;
    DkImageFormat formato_dst = DkImageFormat_None;
    float escala_dst = 1.0f;
    bool todos_borran = false;  // true iff every band seen in this chain cleared the target
    bool alguno_borra = false;  // true iff any band seen in this chain cleared the target
    bool intercambio = false;   // union_copia_: true if band 0 swapped images instead of copying
    bool intercambio_sin_borrado = false;  // union_copia_: true if band 0 swapped without clear (contenido_invalido)
    bool frontal = false;       // union_copia_: true if band 0 deferred the front buffer via frontal_
    uint64_t serie_origen = 0, serie_destino = 0;
    uint64_t dibujos = 0, version_destino = 0;
    int32_t desfase_x = 0, desfase_y = 0;
    uint32_t x0 = 0, ancho = 0;
    uint32_t y_ini = 0, y_fin = 0, alto0 = 0;  // chain rows; the first band's height
    uint32_t desde = 0, hasta = 0;             // union: the rows still valid in the source (not yet served)
    float escala = 1.0f;
    uint32_t n = 0;
  };
  static constexpr uint32_t kPatronesBandas = 8;
  std::array<CadenaBandas, 2> ultima_banda_{}, union_copia_{};  // 0: color, 1: depth
  std::array<std::array<CadenaBandas, kPatronesBandas>, 2> patron_{};  // up to 8 chains per lane (e.g. two depth targets -> 1DAC5000)
  std::array<uint32_t, 2> patron_cursor_{0, 0};
  uint64_t copias_unidas_ = 0, informe_copias_unidas_ = 0;
  uint64_t copias_repetidas_ = 0, informe_copias_repetidas_ = 0;
  // fh1_nativo_reintentar_swap_fotogramas: no_intercambiar_mascara is a heuristic learned once per resolved texture and
  // resolve slot (a slot that needed a restore stopped swapping for good). Menus/loads set it on slots that gameplay
  // later uses for different resolves, leaving them copying full-frame every frame; clearing it every N frames retries
  // the zero-copy swap (a truly bad slot pays one restore copy per retry, bounded to one per N frames per slot).
  uint64_t mask_reintento_fotograma_ = 0;
  // Full-frame colour resolve census: how many were seen, swapped whole, or copied and why (blocking condition).
  uint64_t res_completas_ = 0, res_completas_swap_ = 0, res_completas_lee_ = 0, res_completas_formato_ = 0;
  uint64_t res_completas_mascara_ = 0, res_completas_sinborrado_ = 0, res_completas_otras_ = 0;
  // P3 diagnostic: bounded log when RestaurarContenido learns a no_intercambiar_mascara bit (new bit or 600 frames).
  uint64_t aviso_mascara_fotograma_ = UINT64_MAX;
  uint64_t informe_res_completas_ = 0, informe_res_completas_swap_ = 0, informe_res_completas_lee_ = 0;
  uint64_t informe_res_completas_formato_ = 0, informe_res_completas_mascara_ = 0, informe_res_completas_sinborrado_ = 0;
  uint64_t informe_res_completas_otras_ = 0;
  // fh1_dk_vs_especializar / fh1_dk_stencil_inerte: draws whose vertex shader got the draw's constants, draws that fell back to the
  // generic variant while it compiled, and draws whose stencil test was a no-op (in total and at the last report).
  uint64_t vs_espec_ = 0, vs_espec_esperando_ = 0, stencil_inertes_ = 0, ps_espec_ = 0, ps_espec_esperando_ = 0;
  uint64_t informe_ps_espec_ = 0, informe_ps_espec_esperando_ = 0;
  uint64_t informe_vs_espec_ = 0, informe_vs_espec_esperando_ = 0, informe_stencil_inertes_ = 0;
  uint64_t ps_recortados_ = 0, informe_ps_recortados_ = 0;  // draws given constant 901
  // The counters as of the last swap, for the hitch line (Presentar).
  uint64_t hitch_dibujos_ = 0, hitch_creadas_ = 0, hitch_subidas_ = 0, hitch_bytes_ = 0, hitch_cache_ = 0, hitch_fondo_ = 0,
           hitch_espera_ns_ = 0, hitch_copias_ = 0;
  uint64_t hitch_tex_hash_ = 0, hitch_geo_hash_ = 0;
  uint64_t hitch_bloques_ = 0, hitch_bloques_ns_ = 0;
  uint64_t hitch_wait_idle_ = 0, hitch_wait_idle_ns_ = 0;
  uint64_t ultimo_swap_fin_ns_ = 0, primer_trabajo_cuadro_ns_ = 0;
  uint32_t hitch_sync_n_ = 0, hitch_sync_base_ = 0, hitch_sync_w_ = 0, hitch_sync_h_ = 0, hitch_sync_fmt_ = 0;
  uint64_t hitch_sync_ns_ = 0, hitch_sync_max_ns_ = 0;
  uint64_t enlaces_vs_ = 0, enlaces_ps_ = 0, informe_enlaces_vs_ = 0, informe_enlaces_ps_ = 0;
  // Every write into an image goes through this one (a draw, a clear, a copy, a swap): the stamp is what invalidates ImagenDk::ultima_copia.
  void Escribio(ImagenDk& imagen, bool con_z = true) {
    imagen.escritura = ++escrituras_;
    if (con_z) {
      imagen.escritura_z = escrituras_;
    }
  }
  // The 3D engine copies by shape since the last report (Copiar3D): flat 32-entry table (Port 638b, zero unordered_map).
  static constexpr uint32_t kMaxFormasCopia = 32;
  std::array<uint64_t, kMaxFormasCopia> censo_copias_forma_{};
  std::array<uint64_t, kMaxFormasCopia> censo_copias_veces_{};
  uint32_t censo_copias_n_ = 0;
  std::unordered_map<uint64_t, uint64_t> dibujos_ultima_copia_;  // source serie -> dibujados_ at its last copy (profiled frames)
  uint32_t dibujos_desde_envio_ = 0;
  bool primer_envio_parcial_pendiente_ = true;
  uint64_t envios_parciales_ = 0, informe_envios_parciales_ = 0;
  // Copies in a row without a barrier between them (Copiar3D): the images of those since the last barrier.
  std::array<const ImagenDk*, 16> copias_cadena_{};  // per copy: its source, its destination
  std::array<std::array<uint32_t, 4>, 8> rects_cadena_{};  // per copy: the destination rectangle x, y, width, height
  uint32_t n_copias_cadena_ = 0;
  uint64_t barreras_evitadas_ = 0, informe_barreras_evitadas_ = 0;
  // vinte67: RastreadorPeligros capacity-overflow events (cumulative) and their report snapshot.
  uint64_t informe_desbordes_peligros_ = 0;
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
  // After a copy engine or 2D engine transfer: a full barrier and an 'X' mark (site, formats, size), so a transfer
  // that never ends is named. Only with fh1_dk_progreso_gpu.
  void MarcarTransferencia(uint32_t sitio, const ImagenDk* origen, const ImagenDk* destino, uint32_t ancho,
                           uint32_t alto);
  struct CacheAtribEnmascarados {
    const EntradaVerticesDk* entrada = nullptr;
    uint32_t drop_mask = 0;
    uint32_t pad = 0;
    DkVtxAttribState atributos[32]{};
  };
  static constexpr uint32_t kCacheAtribEnmascarados = 32;
  std::array<CacheAtribEnmascarados, kCacheAtribEnmascarados> cache_atrib_enmascarados_{};
  // Two-level PS texture cache: 4-way set-associative (256 sets x 4 ways) per-PS + active-fetch handle table
  // validated by per-slot fetch_slot_gen_[32] (driven by PeticionDibujo::fetch_sucias_mask), backed by a 32-slot
  // L1-hot per-slot texture/sampler cache so changing 1 diffuse slot never re-hashes the other 5 slots. Keyed by
  // the PS pointer and a hash of its active fetch constants, with the exact fetch words stored and compared.
  static constexpr uint32_t kMaxFetchPsCache = 16;
  struct alignas(64) EntradaTexturasPs {
    const EntradaShader* ps = nullptr;
    uint64_t trabajo = UINT64_MAX;  // work of its last use (UINT64_MAX: free way)
    // The memory textures hold until valido_hasta; the resolved ones only for fotograma_resueltas and
    // generacion_resueltas (RefrescarResueltasPs looks those up again, alone).
    uint64_t generacion = 0, generacion_resueltas = 0, valido_hasta = 0, fotograma_resueltas = 0;
    uint64_t epoca_guardada = 0;
    uint64_t validado_entero = 0;  // frame in which every bound texture passed whole validation (HUD reuse proof)
    uint32_t mascara_ranuras = 0;  // bit r: texture/sampler fetch slot r (0..31) read by ps
    uint32_t resuelta_mask = 0;    // bit k: handles[k] resolved from a dynamic/resolved texture
    uint32_t n_texturas = 0;
    bool tiene_resuelta = false;
    std::array<uint32_t, 4> tex0{};
    uint64_t version = 0;
    uint64_t peligro_ok_escritura = 0;
    uint64_t peligro_ok_ranuras = 0;
    uint64_t peligro_reg_barrera = 0;
    uint64_t peligro_reg_ranuras = 0;
    std::array<DkResHandle, 32> texturas{};
    std::array<std::array<uint32_t, 6>, kMaxFetchPsCache> fetch{};  // exact fetch words of active slots, compacted
    std::array<uint32_t, 32> tex_slot_ids{};
  };
  // FH1-nx: 1024 entries, kept across frames (a race frame has several hundred materials).
  static constexpr uint32_t kSetsTexturasPs = 256;  // the top 8 bits of the hash
  static constexpr uint32_t kViasTexturasPs = 4;
  struct ConjuntoTexturasPs {
    // The probe reads only this line: each way is 11 lines away from the next.
    std::array<uint64_t, kViasTexturasPs> claves{};  // hash of the way's fetch constants (`fetch` has the exact words)
    uint8_t victima = 0;
    std::array<EntradaTexturasPs, kViasTexturasPs> vias{};
  };
  std::array<ConjuntoTexturasPs, kSetsTexturasPs> cache_texturas_ps_{};
  // Wave 7-1: 4-entry pointer MRU (index-tracked, never an EntradaTexturasPs struct copy on hit).
  // tp_ps_mru_[0] mirrors ultimo_tp_ps_; entries validated exactly like the 2-entry path.
  std::array<EntradaTexturasPs*, 4> tp_ps_mru_{};
  uint8_t tp_ps_mru_n_ = 0;
  uint64_t texturas_ps_version_ = 0;
  uint64_t peligros_pase_escrito_barrera_ = 0;
  uint64_t peligros_pase_escrito_serie_ = UINT64_MAX;
  struct CacheRanuraFetch {
    uint64_t slot_gen = UINT64_MAX;
    uint64_t generacion = 0;
    uint64_t generacion_resueltas = 0;
    uint64_t valido_hasta = 0;
    uint32_t ranura = 0, sampler = 0, ancho = 0, alto = 0;
    uint32_t formato = 0;
    uint32_t tex_slot_id = UINT32_MAX;
    uint16_t tipo = 0;
    bool es_resuelta = false;
    uint64_t validado_entero = 0;  // frame in which the bound texture passed whole validation (HUD reuse proof)
    uint64_t sampler_solo_gen = UINT64_MAX;
    uint32_t sampler_solo = 0;
  };
  std::array<CacheRanuraFetch, 32> cache_ranura_fetch_{};
  std::array<uint64_t, 32> fetch_slot_gen_{};
  // Vertex and index ranges kept across frames (fh1_dk_geometria.h, fh1_dk_geometria_mb).
  deko::AlmacenGeometria geometria_;
  deko::AlmacenGeometria::Estadisticas informe_geometria_{};
  // Ring thread time per draw by stage (ns, totals): preparation (indices, vertex ranges), textures, state, uploads and
  // the draw.
  std::array<uint64_t, 6> ns_etapas_{};  // preparing, textures, state, vertices, indices, constants and the draw
  std::array<uint64_t, 6> informe_etapas_{};
  // FH1-nx vinte66: the same sampled stage totals split by the bound pass's GPU category, so the report can price
  // each pass on the ring thread (recorder CPU), not only on the GPU. Stage 0 (preparation) runs before
  // EmpezarPase sets categoria_pase_, so it is attributed to the previous draw's pass (a minor share, ~1 us/draw).
  // dibujos_medidos_cat_ counts the sampled draws that reached the final cut, per category, for normalization.
  std::array<uint64_t, kGpuCategorias> ns_cat_{}, informe_ns_cat_{};
  std::array<uint64_t, kGpuCategorias> dibujos_medidos_cat_{}, informe_medidos_cat_{};
  uint64_t informe_dedupe_bytes_ = 0;
  uint64_t informe_copias_3d_ = 0, informe_copias_motor_ = 0, informe_pixeles_copias_3d_ = 0,
           informe_pixeles_copias_motor_ = 0;
  uint64_t informe_barreras_fragmentos_ = 0, informe_frontales_ = 0, informe_bandas_ = 0;
  // Framing cache (generacion_encuadre and the pass)
  uint64_t encuadre_generacion_ = UINT64_MAX;
  uint64_t encuadre_pase_serie_ = UINT64_MAX;
  uint32_t encuadre_alto_destilado_ = 0;
  float encuadre_viewport_[6] = {};
  EncuadreRenut encuadre_renut_{};
  bool encuadre_primer_mosaico_ = false;
  DkScissor encuadre_tijera_{};
  uint32_t encuadre_vacio_ = 0;
  // Dirty-group fixed-function state accumulator (drained from PeticionDibujo::estado_sucio_mask at Dibujar entry
  // so skipped/early-returned draws never lose a register write; cleared only after state sync).
  uint32_t estado_sucio_pendiente_ = kEstadoSucioTodo;
  uint64_t estado_epoca_ = 1;
  // Inline translation caches for the fixed-function state structs (pure functions of the raw guest registers, so
  // they never need invalidation): (raw_color_mask, rm0..3) -> color/write/blend states and
  // (raw_ds_flags, raw_ds_ctrl) -> depth/stencil state.
  struct CacheEstadoColor {
    uint32_t raw_color_mask = 0;
    uint32_t rm[4] = {};
    DkColorState color{};
    DkColorWriteState mascaras{};
    std::array<DkBlendState, 4> mezclas{};
    uint32_t n_colores = 0;
    bool valido = false;
  };
  static constexpr uint32_t kCacheEstadoColor = 32;
  std::array<CacheEstadoColor, kCacheEstadoColor> cache_estado_color_{};
  struct CacheEstadoProfundidad {
    uint32_t raw_ds_flags = 0;
    uint32_t raw_ds_ctrl = 0;
    DkDepthStencilState estado{};
    bool valido = false;
  };
  static constexpr uint32_t kCacheEstadoProfundidad = 16;
  std::array<CacheEstadoProfundidad, kCacheEstadoProfundidad> cache_estado_profundidad_{};
  float sesgo_previo_[2] = {};
  bool sesgo_con_previo_ = false;
  bool sesgo_valido_ = false;
  uint32_t sesgo_tipo_previo_ = UINT32_MAX;
  bool sesgo_sombras_previo_ = false;
  int32_t sesgo_cvar_const_ = 0;
  int32_t sesgo_cvar_pend_ = 0;
  bool stencil_inerte_valido_ = false;
  bool stencil_inerte_previo_ = false;
  bool stencil_inerte_con_z_ = false;
  bool stencil_inerte_poligonal_ = false;
  bool inv_cache_valido_ = false;
  bool inv_cache_inutil_ = false;
  bool inv_cache_alfa_nunca_ = false;
  uint32_t inv_cache_mascaras_ = 0;
  // Render-target key/mask/scale reuse cache in Dibujar() (Patch 0340 -> deko3d).
  // Invalidated on kEstadoSucioDestinos, OlvidarEstado(), DR scale change, or MSAA change.
  bool rt_cache_valido_ = false;
  uint8_t rt_cache_ps_salidas_ = 0;
  uint32_t rt_cache_modo_edram_ = 0;
  uint32_t rt_cache_pitch_ = 0;
  uint32_t rt_cache_mascaras_ = 0;
  uint32_t rt_cache_muestras_ = 1;
  bool rt_cache_hay_destino_ = false;
  bool rt_cache_destino_sombras_ = false;
  float rt_cache_escala_muestras_ = 1.0f;
  float rt_cache_escala_dr_ = 1.0f;
  uint64_t rt_cache_claves_[5] = {};
  // Dirty tracking for SharedConstants fields in Dibujar.
  uint64_t compartidas_encuadre_gen_ = UINT64_MAX;
  uint64_t compartidas_pase_serie_ = UINT64_MAX;
  uint32_t compartidas_alto_destilado_ = 0;
  bool compartidas_primer_mosaico_ = false;
  float compartidas_pase_escala_ = -1.0f;
  uint32_t compartidas_alfa_ref_raw_ = UINT32_MAX;
  uint32_t compartidas_color_ctrl_raw_ = UINT32_MAX;
  bool compartidas_alfa_valido_ = false;
  uint64_t compartidas_bool_gen_ = UINT64_MAX;
  static constexpr uint8_t kCompSucioRango512 = 1u << 0;   // [512, 576): booleans, alpha ref/fn, screen offset/scale
  static constexpr uint8_t kCompSucioRango960 = 1u << 1;   // [960, 976): pantalla, bytes_fetch
  static constexpr uint8_t kCompSucioVmin = 1u << 2;       // [1040, 1056): teselado/vmin (single 16B vec4)
  static constexpr uint8_t kCompSucioPuntos = 1u << 3;     // [1312, 1328): point sprites (single 16B vec4)
  static constexpr uint8_t kCompSucioRango1328 = 1u << 4;  // [1328, 1344): viewport size, res scale, flt_max
  static constexpr uint8_t kCompSucioBaseTodo = 0x1Fu;
  uint8_t compartidas_sucias_ = kCompSucioBaseTodo;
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
  // What every draw reads or writes, together: these were spread over 1.5 MB of this object, a cache line (or two)
  // each, and evicted from the 2-way L1 between draws. Keep big or rarely used members out of here.
  alignas(64) uint64_t trabajo_ = 0;
  uint64_t fotograma_ = 1;
  uint64_t generacion_texturas_ = 1;  // goes up when a new resolved address appears or memory textures are evicted
  uint32_t pisadas_ = 0;  // ResueltaPisada: how many, for its log lines
  uint64_t generacion_resueltas_ = 1;  // goes up when an existing resolved texture swaps image or changes swizzle
  EntradaTexturasPs* ultimo_tp_ps_ = nullptr;  // 1-entry MRU fast path before the 4-way probe
  EntradaTexturasPs* previo_tp_ps_ = nullptr;  // 2nd MRU slot for A/B material alternation
  uint64_t fetch_epoca_ = 1;
  uint64_t fetch_gen_vista_ = UINT64_MAX;
  CuboSliceLeido slice_leido_en_dibujo_{};
  bool rastrear_slice_cubo_ = false;
  bool captura_chunk_activa_ = false;  // captura_chunk_ holds a capture in progress
  bool cielo_pendiente_ = false;
  bool barrera_cada_evento_ = false;  // set once at start-up (fh1_dk_barrera_cada_evento, needs the progress block)
  bool ventana_previa_ = true;  // the last draw wrote the shared block's fetch-window slots (EmpujarCompartidas)
  // HUD/UI draws (target format k_2_10_10_10_AS_10_10_10_10): verify their geometry and textures every frame, since
  // those buffers and atlases are rewritten in place by Scaleform without a guest sync.
  bool exigir_frescas_ = false;
  bool compartidas_puntos_escritos_ = false;
  uint32_t dibujos_en_pase_ = 0;
  uint32_t categoria_pase_ = kGpuOtros;  // the bound pass's GPU category, again after a transfer in the middle of it
  uint32_t ventana_n_escritas_ = 0;
  float pase_escala_ = 1.0f;
  // FH1-nx: shader constants written and not yet compared (PeticionDibujo::constantes_sucias, EmpujarSucias).
  std::array<uint64_t, 8> constantes_pendientes_{};
  const EntradaVerticesDk* compartidas_entrada_previa_ = nullptr;
  const EntradaVerticesDk* sombra_entrada_previa_ = nullptr;
  const EntradaVerticesDk* compartidas_atados_previos_ = nullptr;
  const EntradaVerticesDk* sombra_atados_previos_ = nullptr;
  uint64_t compartidas_bucles_generacion_ = UINT64_MAX;
  uint64_t sombra_bucles_generacion_ = UINT64_MAX;
  // Shader literal overlay state in sombra_vs_/sombra_ps_ (avoids register_file mutate+restore double-dirtying).
  const EntradaShader* lit_vs_actual_ = nullptr;
  const EntradaShader* lit_ps_actual_ = nullptr;
  std::array<uint64_t, 4> lit_vs_mask_{};
  std::array<uint64_t, 4> lit_ps_mask_{};
  uint64_t registros_empujados_ = 0, empujes_ = 0, texturas_reusadas_ = 0, dibujados_ = 0;
  uint64_t copia_epoca_ = 1;
  // fh1_nativo_omitir_resueltas_repetidas: the serial number of the last write to any image (ImagenDk::escritura).
  uint64_t escrituras_ = 0;
  uint32_t cuenta_medida_ = 0;      // Dibujar times one draw in eight (ns_grabando_, ns_etapas_)
  uint32_t dedupe_sinc_vista_ = 0;
  float escala_dr_ = 1.0f;          // the scale of the screen-sized targets now (dynamic resolution)
  uint64_t informe_registros_empujados_ = 0, informe_empujes_ = 0, informe_texturas_reusadas_ = 0;
  alignas(16) std::array<uint32_t, 1024> sombra_vs_{};  // 256 registers
  alignas(16) std::array<uint32_t, 1024> sombra_ps_{};  // 256 registers
  alignas(16) std::array<uint32_t, 384> sombra_compartidas_{};
  uint64_t bloque_vs_generacion_ = UINT64_MAX, bloque_ps_generacion_ = UINT64_MAX;
  uint32_t bloque_vs_cubierto_ = 0, bloque_ps_cubierto_ = 0;  // bytes compared at that generation
  // FH1-nx: SharedConstants, 1488 bytes (shader_common.h), and the vertex inputs' table after it.
  // Kept on the renderer (zero-initialised once) instead of zeroing 1.5 KB on the stack every draw; only the
  // conditional fields (points, fetch window slots, bound fetches) are cleared when they transition back to unused.
  static constexpr uint32_t kPalabrasCompartidas = fh1::deko::kPalabraTablaEntradas + fh1::deko::kPalabrasTablaEntradas;
  alignas(16) uint32_t compartidas_[kPalabrasCompartidas] = {};
  std::array<uint8_t, 96> ventana_ranuras_escritas_{};
  uint32_t compartidas_previas_[kPalabrasCompartidas] = {};
  DkGpuAddr compartidas_gpu_ = 0;
  uint64_t compartidas_trabajo_ = UINT64_MAX;
  // Dynamic resolution: the scale of the screen-sized targets now (escala_dr_) and what the governor wants next.
  float dr_escala_previa_ = 1.0f;
  std::atomic<float> escala_dr_pub_{1.0f};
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
  std::array<std::unique_ptr<DkShader>, 32> rampas_{};  // by variant: exact, grading, FXAA, sharpen, ramp-table
  std::array<bool, 32> rampas_intentadas_{};
  // Port 728 (renut-ultimate): FSR 1 Lite (EASU) & Full (EASU + RCAS) shaders & intermediate targets.
  // Variant bits: bit 0 = RAMPA, bit 1 = GRADUACION.
  std::array<std::unique_ptr<DkShader>, 4> fsr_easu_{};
  std::array<bool, 4> fsr_easu_intentadas_{};
  std::array<std::unique_ptr<DkShader>, 4> fsr_rcas_{};
  std::array<bool, 4> fsr_rcas_intentadas_{};
  ImagenDk fsr_intermedia_{};  // output-sized RGBA8 between EASU and RCAS (FSR 1 Full only)
  ImagenDk fxaa_salida_{};     // DR-sized RGBA8 when FXAA + FSR 1 are both active
  int escalado_anotado_ = -1;
  std::array<std::array<uint16_t, 3>, 256> rampa_juego_{};
  std::array<float, 256 * 4 + 8> rampa_valores_{};
  std::array<uint8_t, 256 * 4> rampa_u8_{};  // RGBA8 packed ramp table (1 KB = 16 cache lines)
  ImagenDk rampa_tabla_;                     // the ramp as a 256x1 RGBA8 texture (kFsRampa)
  bool rampa_subir_ = true;                    // rampa_valores_ changed: upload it before the next output pass
  bool rampa_identidad_ = true;                // true when the LUT is an exact 8-bit identity (RAMPA 0)
  uint64_t version_posproceso_ = UINT64_MAX;
  bool graduacion_ = false;
  bool rampa_gamma_ = true;
  // SMAA (fh1_dk_smaa.cpp): the three passes' shaders, the lookup textures and the targets.
  DkShader fs_smaa_[3]{};
  // passes 0 and 2 with inline gamma ramp for direct-to-output fusion at 1.0x; [1]: and saturation
  DkShader fs_smaa_rampa_[2][3]{};
  DkShader fs_smaa_dr_bordes_{};  // pass 0 without colour copy (edges + depth mask only) for DR-fused output
  // pass 2 at output resolution: index = (rampa ? 1 : 0) | (nitidez ? 2 : 0) | (saturacion ? 4 : 0)
  DkShader fs_smaa_dr_mezcla_[8]{};
  bool smaa_shaders_valido_ = false;
  bool smaa_rampa_valido_[2]{};
  bool smaa_rampa_fallo_[2]{};
  bool smaa_dr_bordes_valido_ = false;
  bool smaa_dr_bordes_fallo_ = false;
  bool smaa_dr_mezcla_valido_[8]{};
  bool smaa_dr_mezcla_fallo_[8]{};
  bool smaa_fallo_ = false;  // a compile or image failure: SMAA stays off for the run
  bool smaa_tamano_avisado_ = false;
  bool smaa_subir_ = false;  // the lookup textures are uploaded in the pre-list at the first use
  uint32_t smaa_ancho_ = 0, smaa_alto_ = 0;
  ImagenDk smaa_area_, smaa_busqueda_, smaa_bordes_, smaa_pesos_, smaa_salida_, smaa_profundidad_;
  int smaa_anotado_ = -1;
  // The weather (fh1_dk_rain.cpp).
  struct LluviaDk {
    DkShader vs_gota{}, fs_gota{}, vs_entero{}, fs_calzada{}, fs_agua{}, fs_coche{}, vs_salpicadura{}, fs_salpicadura{}, vs_estela{},
        fs_estela{}, vs_lente{}, fs_lente{}, fs_parabrisas{}, fs_escobillas{}, fs_espejo{}, vs_parabrisas{}, fs_celdas{},
        fs_hoyos{};
    DkShader vs_suelo{}, fs_suelo{}, vs_copo{}, fs_copo{}, vs_rayo{}, fs_rayo{}, vs_resplandor{}, fs_resplandor{};
    ShadersClima shaders, suelo, copos, relampago, limpiaparabrisas;
    uint32_t rayo = 0;       // the last lightning's number
    double rayo_pie[3] = {};  // where it stands
    ImagenDk agua;    // the wet road, half as wide and high
    ImagenDk espejo;  // the scene without the wipers' blades, for the next frame's wet road
    uint64_t espejo_fotograma = 0;  // when that was drawn
    ImagenDk celdas;  // what the drops' cells need this frame
    ImagenDk hoyos;   // where puddles stand, drawn once
    rain::Traffic trafico;
    rain::Glass cristal;
    rain::Wipers escobillas;
    uint32_t escena_base = 0;    // where the game resolves the scene's colour
    bool espera_escena = false;  // the scene pass has ended and that resolve has not come yet
    double segundos = 0.0;
    alignas(16) uint8_t bloque[sizeof(rain::Wet)]{};  // filled here, then copied: the upload memory is not cached
  };
  LluviaDk lluvia_;
  const uint32_t* lluvia_registros_ = nullptr;  // not null: this pass drew the sky and gets rain at its first resolve
  uint64_t lluvia_claves_[5] = {};
  uint64_t lluvia_fotograma_ = 0, lluvia_ns_ = 0;
  rain::Fall lluvia_caida_;
  bool lluvia_anotada_ = false, lluvia_camara_avisada_ = false;
  uint64_t serie_salida_ = UINT64_MAX;  // the guest output image's version, for its descriptor
  uint32_t ranura_salida_ = 3;            // image descriptor 3: the output pass's source

  // Statistics
  uint64_t copias_ = 0, borrados_ = 0, presentados_ = 0, rechazados_ = 0;
  // Swap outcomes kept apart from the swap intervals (cuadros_*): successful paints, failed paints (the presenter
  // called but nothing painted), held swaps (DR settle), and swaps with no paint attempt.
  uint64_t intervalos_swap_ = 0, presentados_fallidos_ = 0, cuadros_mantenidos_ = 0, cuadros_sin_pintar_ = 0;
  uint64_t dibujados_ultimo_swap_ = 0;
  uint64_t copias_profundidad_ = 0, borrados_profundidad_ = 0;
  uint64_t texturas_creadas_ = 0, texturas_subidas_ = 0, bytes_subidos_ = 0;
  uint64_t cambios_ranura_ = 0, barreras_ = 0;
  std::array<uint64_t, kCubetasSwap> cubetas_swap_{};
  double peor_swap_ms_ = 0;
  uint64_t ultimo_swap_ns_ = 0;
  uint64_t ns_grabando_ = 0;
  uint64_t dibujos_medidos_ = 0, informe_dibujos_medidos_ = 0;  // the draws it timed (to the end)
  std::unordered_map<uint32_t, uint64_t> causas_;
  std::unordered_map<uint32_t, bool> avisados_;
  uint64_t informe_ns_ = 0;
  // Frame times between the report's lines (what a 30 FPS player feels: a frame over 33.3 ms is shown for 50).
  uint64_t cuadro_ns_ = 0, cuadro_max_ns_ = 0;
  uint32_t cuadros_sobre_35_ = 0, cuadros_sobre_50_ = 0, cuadros_medidos_ = 0;
  uint64_t informe_dibujos_ = 0, informe_fotogramas_ = 0;
  uint64_t informe_intervalos_swap_ = 0, informe_presentados_ = 0, informe_presentados_fallidos_ = 0,
           informe_cuadros_mantenidos_ = 0, informe_cuadros_sin_pintar_ = 0;
  // The counters at the previous report: the report gives what happened in its interval
  uint64_t informe_copias_ = 0, informe_borrados_ = 0, informe_barreras_ = 0, informe_creadas_ = 0;
  uint64_t informe_subidas_ = 0, informe_bytes_subidos_ = 0, informe_ns_grabando_ = 0, informe_lecturas_ = 0;
  uint64_t informe_gpu_ns_ = 0, informe_gpu_trabajos_ = 0, informe_gpu_trabajos_detallados_ = 0,
           informe_espera_ns_ = 0, informe_saltados_ = 0;
  uint64_t informe_z_temprana_ = 0;
  std::array<uint64_t, kGpuCategorias> informe_categorias_{};

  // ---- R6 / W6-A2: CompiledChunk cache & capture state (fh1_dk_dibujos.cpp)
  // 8,192-slot open-addressed linear-probing table of 32-byte slots with 256-bucket page index
  // for O(1) bucketed DrainRetiredChunks().
  static constexpr uint32_t kChunkTableSize = 8192;
  static constexpr uint32_t kChunkTableMask = kChunkTableSize - 1u;
  static constexpr uint32_t kChunkPageBuckets = 256;
  static constexpr uint32_t kChunkPageMask = kChunkPageBuckets - 1u;
  static constexpr uint32_t kMaxChunkTexturas = 16;
  struct GeoSlotRef {
    uint32_t slot_id = UINT32_MAX;
    uint32_t gen = 0;
  };
  struct TexSlotRef {
    uint32_t slot_id = UINT32_MAX;
    uint32_t gen = 0;
  };
  struct ChunkResolvedTexRef {
    uint16_t draw_idx = 0;
    uint16_t tex_offset = 0;
    uint16_t tipo = 0;
    uint8_t reg_slot = 0;
    uint8_t reg_sampler_slot = 0;
    uint32_t fetch[6] = {};
    uint32_t sampler_fetch[6] = {};
  };
  struct ChunkVtxBinding {
    DkBufExtents buf{};
    const uint8_t* datos = nullptr;
    uint32_t bytes = 0;
    uint32_t orden = 0;
    GeoSlotRef geo{};
  };
  struct CompiledDraw {
    // Shaders & constant read masks
    const DkShader* vs = nullptr;
    const DkShader* fs = nullptr;
    const EntradaShader* vs_lit = nullptr;
    const EntradaShader* ps_lit = nullptr;
    uint32_t vs_inputs_dibujo = ~0u;
    uint32_t vs_const_bytes = 0;
    uint32_t ps_const_bytes = 0;
    uint64_t lee_vs_const[4] = {};
    uint64_t lee_ps_const[4] = {};
    // Slice float writes occurring right before this draw
    uint32_t fw_begin = 0;
    uint32_t fw_end = 0;
    // Compact offsets into parent CompiledChunk pools
    uint16_t vtx_begin = 0;
    uint16_t vtx_count = 0;
    uint16_t tex_begin = 0;
    uint16_t tex_count = 0;
    uint16_t masked_attrib_begin = 0;
    // Fixed state
    DkRasterizerState raster{};
    DkColorState color{};
    DkColorWriteState mascaras{};
    DkDepthStencilState profundidad{};
    std::array<DkBlendState, 4> mezclas{};
    float viewport[6] = {};
    float raw_viewport[6] = {};
    DkScissor tijera{};
    float mezcla_constante[4] = {};
    uint32_t raw_mezcla_constante[4] = {};
    float sesgo[2] = {};
    uint32_t stencil[2] = {};
    uint32_t raw_raster = 0;
    uint32_t raw_color_mask = 0;
    uint32_t raw_mezclas[4] = {};
    uint32_t raw_ds_flags = 0;
    uint32_t raw_ds_ctrl = 0;
    // Vertex input
    const EntradaVerticesDk* entrada = nullptr;
    uint32_t drop_mask = 0;
    uint32_t eff_inputs = 0;
    // Index buffer & draw call
    uint32_t idx_fmt = UINT32_MAX;
    DkGpuAddr idx_gpu = 0;
    GeoSlotRef idx_geo{};
    DkPrimitive primitiva = DkPrimitive_Triangles;
    uint32_t n_indices = 0;
    uint32_t cuenta = 0;
    uint32_t vmin = 0;
    uint64_t tp_ps_version = 0;
    // SharedConstants deltas
    uint32_t bool_words[8] = {};
    uint32_t alfa_ref_bits = 0;
    uint32_t raw_alfa_ref = 0;
    uint32_t raw_color_ctrl = 0;
    float renut_despl[2] = {};
    float renut_escala[2] = {};
    float renut_tamano[2] = {};
    uint8_t n_colores = 0;
    uint8_t alfa_fn = 7;
    // Flags: bit 0=has_ps, 1=skipped, 2=con_indices, 3=con_sesgo, 4=con_z,
    //        5=reinicio, 6=volteado, 7=tiene_resuelta, 8=vs_const_din, 9=ps_const_din,
    //        10=renut_pantalla
    uint16_t flags = 0;
    uint32_t cap_begin = 0;
    uint16_t cap_words = 0;
    uint8_t cap_mode = 0;  // 0=none, 1=vtx+idx+draw (draw 0), 2=delta state+vtx+idx+draw (draw i>0)
    uint32_t max_necesarios = 0;
  };
  static constexpr uint16_t kCDHasPs = 1u << 0;
  static constexpr uint16_t kCDSkipped = 1u << 1;
  static constexpr uint16_t kCDConIndices = 1u << 2;
  static constexpr uint16_t kCDConSesgo = 1u << 3;
  static constexpr uint16_t kCDConZ = 1u << 4;
  static constexpr uint16_t kCDReinicio = 1u << 5;
  static constexpr uint16_t kCDVolteado = 1u << 6;
  static constexpr uint16_t kCDTieneResuelta = 1u << 7;
  static constexpr uint16_t kCDVsConstDin = 1u << 8;
  static constexpr uint16_t kCDPsConstDin = 1u << 9;
  static constexpr uint16_t kCDRenutPantalla = 1u << 10;
  enum class ChunkState : uint8_t { kEmpty = 0, kCompiled = 1, kUnsupported = 2, kTombstone = 3 };
  struct CompiledChunk {
    ChunkState state = ChunkState::kEmpty;
    uint32_t retry_after_frame = 0;  // 0 = permanent unsupported; else re-attempt capture at this frame
    const uint32_t* slice = nullptr;
    uint32_t word_count = 0;
    int32_t tiling_override = INT32_MIN;
    uint32_t alto_destilado = 0;
    // Pass & renderer validity guards
    uint64_t entry_pase_claves[5] = {};
    float entry_pase_escala = 1.0f;
    uint32_t entry_msaa = 1;
    uint64_t generacion_shaders = 0;
    uint64_t generacion_texturas = 0;
    uint64_t generacion_resueltas = 0;
    uint64_t min_tex_valido_hasta = UINT64_MAX;
    uint32_t min_geo_valido_hasta = UINT32_MAX;
    bool tiene_resuelta = false;
    bool es_provisional = false;
    uint32_t max_necesarios = 0;
    // Entry shader & register preconditions
    bool loads_vs_before_first_draw = false;
    bool loads_ps_before_first_draw = false;
    bool loads_vs = false;
    bool loads_ps = false;
    void* entry_vs = nullptr;
    void* entry_ps = nullptr;
    void* end_vs = nullptr;
    void* end_ps = nullptr;
    uint32_t end_estado_sucio_mask = 0;
    uint32_t end_fetch_sucias_mask = 0;
    bool writes_vs_const = false;
    bool writes_ps_const = false;
    bool writes_bool = false;
    bool writes_loop = false;
    bool writes_encuadre = false;
    uint32_t tail_fw_begin = 0;
    uint32_t tail_fw_end = 0;
    // Fast-path epoch bypass over entry_ext_regs: when no touched state group, fetch slot, or bool gen
    // changed since verified_*, skip the entire entry_ext_regs scan in ~2 ns.
    uint32_t ext_estado_mask = 0;
    uint32_t ext_fetch_mask = 0;
    uint64_t verified_estado_epoca = 0;
    uint64_t verified_fetch_epoca = 0;
    uint64_t verified_bool_gen = UINT64_MAX;
    bool ext_checks_bool = false;
    static constexpr uint32_t kExtInlineCap = 32;
    static constexpr uint32_t kGeoInlineCap = 8;
    static constexpr uint32_t kTexInlineCap = 8;
    uint32_t ext_inline_count = 0;
    uint32_t geo_inline_count = 0;
    uint32_t tex_inline_count = 0;
    bool cmd_capture_done = false;
    ChunkStateReg ext_inline[kExtInlineCap]{};
    GeoSlotRef geo_inline[kGeoInlineCap]{};
    TexSlotRef tex_inline[kTexInlineCap]{};
    std::vector<ChunkStateReg> ext_overflow;
    std::vector<ChunkStateReg> entry_ext_regs;
    std::vector<ChunkStateReg> end_state_regs;
    std::vector<ChunkFloatWrite> float_writes;
    std::vector<ChunkVtxBinding> vtx_bindings;
    std::vector<DkResHandle> tex_handles;
    std::vector<DkVtxAttribState> masked_attribs_pool;
    std::vector<GeoSlotRef> geo_unique;
    std::vector<TexSlotRef> tex_unique;
    std::vector<ChunkResolvedTexRef> resolved_tex_refs;
    std::vector<uint32_t> captured_cmd_words;
    std::vector<CompiledDraw> draws;
  };
  struct ChunkCaptureState {
    bool abortado = false;
    uint32_t motivo = 0;
    uint32_t fw_begin = 0;
    uint32_t fw_end = 0;
    uint64_t written_state_mask[16] = {};
    uint64_t written_high_mask[5] = {};
    uint64_t pase_inicial[5] = {};
    uint64_t pase_serie_inicial = UINT64_MAX;
    uint64_t trabajo_inicial = UINT64_MAX;
    uint32_t envios_inicial = 0;
    uint32_t dibujos_en_pase_inicial = 0;
    uint64_t vs_esperando_inicial = 0;
    uint64_t ps_esperando_inicial = 0;
    uint32_t entry_msaa = 1;
    float entry_pase_escala = 1.0f;
    std::vector<uint32_t> ext_reg_seen;
    CompiledChunk temp;
  };
  static inline uint32_t HashChunkSlot(const uint32_t* slice, uint32_t word_count, int32_t tiling_override) {
    uint64_t h = uint64_t(uintptr_t(slice)) * 0x9E3779B97F4A7C15ull;
    h ^= uint64_t(word_count) * 0xBF58476D1CE4E5B9ull;
    h ^= uint64_t(uint32_t(tiling_override)) * 0x94D049BB133111EBull;
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    return uint32_t(h) & kChunkTableMask;
  }
  struct ChunkSlot {
    const uint32_t* slice = nullptr;
    std::unique_ptr<CompiledChunk> data;
    uint32_t word_count = 0;
    int32_t tiling_override = INT32_MIN;
    uint32_t retry_after_frame = 0;
    ChunkState state = ChunkState::kEmpty;
    uint8_t fail_count = 0;
    uint8_t pad[2]{};
  };
  static_assert(sizeof(ChunkSlot) == 32, "ChunkSlot must fit two per 64-byte cache line");
  ChunkSlot* FindChunkSlot(const uint32_t* slice, uint32_t word_count, int32_t tiling_override);
  ChunkSlot* AllocChunkSlot(const uint32_t* slice, uint32_t word_count, int32_t tiling_override);
  void RegistrarExtRegChunk(uint32_t reg, const uint32_t* regs);
  void CapturarDibujoChunk(bool skipped, const uint32_t* r, const PeticionDibujo& p,
                           const EntradaShader* ps, const InfoShader* info_ps,
                           const DkShader* vs, const DkShader* fs, uint32_t vs_inputs_dibujo,
                           const EntradaVerticesDk* entrada, uint32_t drop_mask, uint32_t eff_inputs,
                           const std::array<DkBufExtents, 16>& bufers,
                           const std::array<const uint8_t*, 16>& vtx_datos,
                           const std::array<uint32_t, 16>& vtx_bytes,
                           const std::array<uint32_t, 16>& vtx_orden,
                           const std::array<deko::AlmacenGeometria::Entrada*, 16>& vtx_geo,
                           bool con_indices, uint32_t idx_fmt, DkGpuAddr idx_gpu,
                           deko::AlmacenGeometria::Entrada* idx_geo, DkPrimitive primitiva,
                           uint32_t n_indices, uint32_t cuenta, uint32_t vmin,
                           const DkResHandle* texturas_ptr, uint32_t n_texturas,
                           const uint32_t* tex_slot_ids_ptr, uint32_t resuelta_mask,
                           const EntradaTexturasPs* tp_ps, bool tiene_resuelta,
                           uint64_t min_tex_valido_hasta, uint32_t raw_raster, uint32_t raw_color_mask,
                           const uint32_t raw_mezclas[4], uint32_t raw_ds_flags, uint32_t raw_ds_ctrl,
                           uint32_t n_colores, bool con_sesgo, const float sesgo[2],
                           bool con_z, const uint32_t stencil[2], bool reinicio,
                           const float raw_viewport[6], const float viewport[6], bool volteado,
                           const DkScissor& tijera, const uint32_t raw_mezcla_constante[4],
                           const float mezcla_constante[4], const EncuadreRenut& renut,
                           uint32_t raw_alfa_ref, uint32_t raw_color_ctrl, bool repetible,
                           uint32_t max_necesarios);
  struct ChunkPageLink {
    uint32_t prev = UINT32_MAX;
    uint32_t next = UINT32_MAX;
  };
  void LinkChunkPage(uint32_t slot_idx, const uint32_t* slice);
  void UnlinkChunkPage(uint32_t slot_idx, const uint32_t* slice);
  void RebuildChunkPageLinks();
  void DrainRetiredChunks();
  DkCmdBuf captura_cmdbuf_{};
  std::mutex chunks_mutex_;
  std::atomic<uint32_t> chunks_retirados_pendientes_{0};
  std::vector<std::pair<uintptr_t, uintptr_t>> chunks_retirados_;
  std::array<ChunkSlot, kChunkTableSize> chunks_compilados_{};
  std::array<uint32_t, kChunkPageBuckets> chunk_page_head_{};
  std::array<ChunkPageLink, kChunkTableSize> chunk_page_links_{};
  uint32_t chunks_live_ = 0;
  uint32_t chunks_tombstones_ = 0;
  ChunkCaptureState captura_chunk_{};
  mutable CompiledChunkStats chunk_stats_{};
  uint64_t informe_chunk_hits_ = 0;
  uint64_t informe_chunk_draws_ = 0;
  uint64_t informe_chunk_built_ = 0;
  uint64_t informe_chunk_expired_ = 0;
  uint64_t informe_chunk_ctx_mismatch_ = 0;
  uint64_t informe_chunk_unsupported_ = 0;
  uint64_t informe_chunk_invalidated_ = 0;
  uint64_t informe_chunk_exp_sh_ = 0;
  uint64_t informe_chunk_exp_tx_ = 0;
  uint64_t informe_chunk_exp_rs_ = 0;
  uint64_t informe_chunk_exp_mt_ = 0;
  uint64_t informe_chunk_exp_geo_ = 0;
  uint64_t informe_chunk_rs_refreshed_ = 0;
  uint64_t informe_chunk_mt_revalidated_ = 0;
  uint64_t informe_chunk_geo_revalidated_ = 0;
  uint64_t informe_chunk_replay_cmds_draws_ = 0;
  uint64_t informe_chunk_reasons_[16] = {};
};

std::unique_ptr<DestinosNativos> CrearDestinosDeko3d(deko::BaseDeko3d* proveedor, rex::memory::Memory* memoria,
                                                     const fh1::deko::PaqueteGlsl& paquete);

}  // namespace fh1::nativo
