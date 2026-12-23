// Read-only inspector over REAL RenderDk and Deko3dCommandProcessor internal counters.
// Compiled with -fno-access-control so zero production headers need modification.
#pragma once

#include <array>
#include <cstdint>
#include <memory>

namespace fh1::nativo {
class DestinosNativos;
}
namespace rex::graphics {
class CommandProcessor;
class GraphicsSystem;
}
namespace fh1nx {
class Deko3dCommandProcessor;
class Deko3dGraphicsSystem;
}
namespace rex::memory {
class Memory;
}

namespace fh1::bench {

struct RenderDkSnapshot {
  uint64_t ns_grabando = 0;
  uint64_t dibujos_medidos = 0;
  std::array<uint64_t, 6> ns_etapas = {};  // setup, textures, state, vertices, indices, constants+draw
  uint64_t texturas_reusadas = 0;
  uint64_t copias_3d = 0;
  uint64_t copias_motor = 0;
  uint64_t barreras_fragmentos = 0;
  uint64_t envios_parciales = 0;
  uint64_t olvidar_estado = 0;  // approximated by copia_epoca_ increments? read exact fields available
  uint64_t copia_epoca = 0;
  uint64_t geo_lookups = 0;
  uint64_t geo_hits = 0;
  uint64_t geo_bytes_hashed = 0;
  uint64_t geo_bytes_reused = 0;
  uint64_t geo_bytes_stored = 0;
  uint64_t geo_stable_skips = 0;
  uint64_t geo_changes = 0;
  uint64_t geo_ring_dynamic = 0;
  uint64_t tex_bytes_hashed = 0;
  uint64_t tex_bytes_saved = 0;
  uint64_t draws_emitted = 0;
  uint64_t draws_rejected = 0;
  uint64_t clears = 0;
  uint64_t copies = 0;
  uint64_t presents = 0;
  uint64_t direct_cube_resolves = 0;
  uint64_t direct_cube_mips = 0;
  uint64_t cube_pingpongs = 0;
};

struct DecoderSnapshot {
  uint64_t dl_runs = 0;
  uint64_t dl_replayed = 0;
  uint64_t dl_compiles = 0;
  uint64_t dl_clean = 0;
  uint64_t dl_checked = 0;
  uint64_t dl_check_words = 0;
  uint64_t dl_dirty = 0;
  uint64_t dl_plan_runs = 0;
  uint64_t dl_plan_regs = 0;
  uint64_t dl_plan_elided = 0;
  uint64_t dl_packed_runs = 0;
  uint64_t dl_packed_draws = 0;
  uint64_t dl_packed_words_copied = 0;
  uint64_t dl_packed_fallback_ops = 0;
  uint64_t dl_skip3_fast_runs = 0;
  uint64_t dl_skip3_guard_fallbacks = 0;
  uint64_t dl_tile_draws[3] = {};
  uint64_t dl_tile_untile_skipped[3] = {};
  uint64_t decode_time_writebacks = 0;
  uint64_t decode_time_interrupts = 0;
  uint64_t decode_lag_waits = 0;
  uint32_t decode_lag_max = 0;
  uint64_t untile_skipped_draws = 0;
  uint64_t d3d_draw_drawn = 0;
  uint64_t d3d_draw_skipped = 0;
  std::array<uint64_t, 8> decode_timing_ticks = {};
  std::array<uint64_t, 8> decode_timing_calls = {};
};

RenderDkSnapshot SnapshotRenderDk(const fh1::nativo::DestinosNativos* d);
DecoderSnapshot SnapshotDecoder(const rex::graphics::CommandProcessor* cp);
void PrintRenderDkRejections(const fh1::nativo::DestinosNativos* d);
void PrintCompiledChunkStats(const fh1::nativo::DestinosNativos* d);
void ResetRenderDkTiming(fh1::nativo::DestinosNativos* d);
// Simulates real-hardware per-frame AlmacenGeometria evictions/mutations/collisions + guest GPU syncs
// on unrelated ranges to verify CompiledChunk never suffers global-expiry thrashing.
void InjectGeometryChurn(fh1::nativo::DestinosNativos* d, uint32_t frame_idx);
// Simulates real-hardware per-frame resolved-texture swaps (IntercambiarImagenes) and unrelated
// texture creations/evictions by bumping generacion_resueltas_ and generacion_texturas_.
void InjectTextureChurn(fh1::nativo::DestinosNativos* d, uint32_t frame_idx);

inline constexpr uint32_t kGuestMemoryBytes = 512u << 20;

// Construct a rex::memory::Memory pointing directly at a host-allocated 512 MiB physical arena.
std::unique_ptr<rex::memory::Memory> CreateBenchMemory(uint8_t* physical_base);
void AttachBenchProvider(fh1nx::Deko3dGraphicsSystem* gs);

// Helper to drive Deko3dCommandProcessor directly in Workload B (without spinning up a full guest Xbox VM).
bool InitBenchCommandProcessor(fh1nx::Deko3dCommandProcessor* cp, rex::memory::Memory* mem,
                               uint32_t ring_guest_addr, uint32_t ring_bytes, bool spawn_record_thread,
                               const uint32_t* initial_regs = nullptr, size_t initial_reg_count = 0);
void ShutdownBenchCommandProcessor(fh1nx::Deko3dCommandProcessor* cp);
void RunPrimaryFrameSplit(fh1nx::Deko3dCommandProcessor* cp, uint32_t start_word, uint32_t end_word);
// Noise-free isolated mode: runs Decoder first into captured RecordBatches, returns decoder_ns,
// then runs Recorder over those batches, returns recorder_ns.
struct IsolatedFrameResult {
  uint64_t decoder_ns = 0;
  uint64_t recorder_ns = 0;
  uint64_t record_batches = 0;
  uint64_t record_words_total = 0;
  uint64_t record_words_copied = 0;
  uint64_t record_words_ref = 0;
};
IsolatedFrameResult RunPrimaryFrameIsolated(fh1nx::Deko3dCommandProcessor* cp, uint32_t start_word,
                                            uint32_t end_word);

// Direct access to the underlying DestinosNativos owned by Deko3dCommandProcessor.
fh1::nativo::DestinosNativos* GetCommandProcessorDestinos(fh1nx::Deko3dCommandProcessor* cp);

}  // namespace fh1::bench
