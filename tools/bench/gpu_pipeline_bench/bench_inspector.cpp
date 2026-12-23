// Read-only inspector & isolated/split harness driver over REAL RenderDk and Deko3dCommandProcessor.
// Compiled with -fno-access-control so zero production headers need modification.
#include "bench_inspector.h"

#include <sys/mman.h>
#include <atomic>
#include <cstring>
#include <ctime>
#include <vector>

#include <rex/cvar.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/register_file.h>

#include "d3d_list_compiler.h"
#include "fh1_dk_graphics.h"
#include "fh1_dk_presentador.h"
#include "fh1_dk_render.h"
#include "fh1_nativo_peticion.h"

REXCVAR_DECLARE(bool, gpu_record_thread);
REXCVAR_DECLARE(bool, gpu_record_elide_unchanged_registers);
REXCVAR_DECLARE(bool, gpu_decode_compare_runs_wide);
REXCVAR_DECLARE(bool, gpu_record_merge_constant_runs);
REXCVAR_DECLARE(bool, gpu_record_coalesce_scratch);
REXCVAR_DECLARE(bool, gpu_decode_time_callbacks);
REXCVAR_DECLARE(int32_t, gpu_decode_time_max_lag);
REXCVAR_DECLARE(bool, gpu_decode_time_break_linear);

namespace fh1::bench {

namespace {
inline uint64_t NowNs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
}

// Walk a RecordBatch's flat words array using CommandProcessor's exact constants.
void CountBatchWords(const uint32_t* words, size_t count, uint64_t& copied_words, uint64_t& ref_words) {
  using CP = rex::graphics::CommandProcessor;
  size_t i = 0;
  while (i < count) {
    const uint32_t tag = words[i++];
    switch (tag) {
      case CP::kRecordRun: {
        if (i + 2 > count) { copied_words += count - (i - 1); return; }
        const uint32_t n = words[i + 1];
        i += 2;
        const size_t avail = (i + n <= count) ? n : (count - i);
        copied_words += 3 + avail;
        i += avail;
        break;
      }
      case CP::kRecordOne:
        copied_words += 3;
        i += 2;
        break;
      case CP::kRecordCall:
        copied_words += 2;
        i += 1;
        break;
      case CP::kRecordDraw:
        copied_words += 1 + CP::kDrawRecordWords;
        i += CP::kDrawRecordWords;
        break;
      case CP::kRecordLoadShader:
        copied_words += 1 + CP::kLoadShaderRecordWords;
        i += CP::kLoadShaderRecordWords;
        break;
      case CP::kRecordEventWriteShd:
        copied_words += 1 + CP::kEventWriteShdRecordWords;
        i += CP::kEventWriteShdRecordWords;
        break;
      case CP::kRecordXeSwap:
        copied_words += 1 + CP::kXeSwapRecordWords;
        i += CP::kXeSwapRecordWords;
        break;
      case CP::kRecordEventWriteZpd:
        copied_words += 1 + CP::kEventWriteZpdRecordWords;
        i += CP::kEventWriteZpdRecordWords;
        break;
      case CP::kRecordRef: {
        if (i + CP::kRecordRefWords > count) return;
        const uint32_t ref_n = words[i + 2] & 0x7FFFFFFFu;
        copied_words += 1 + CP::kRecordRefWords;
        ref_words += ref_n;
        i += CP::kRecordRefWords;
        break;
      }
      default:
        copied_words += 1;
        break;
    }
  }
}

void DrainIsolatedBatches(rex::graphics::CommandProcessor* cp, IsolatedFrameResult& res) {
  const uint64_t t2 = NowNs();
  while (true) {
    const uint32_t tail = cp->record_ring_tail_.load(std::memory_order_relaxed);
    const uint32_t head = cp->record_ring_head_.load(std::memory_order_acquire);
    if (tail == head) break;
    auto* batch = cp->record_ring_[tail & cp->kRecordRingMask];
    cp->record_ring_tail_.store(tail + 1, std::memory_order_release);
    if (!batch) continue;
    res.record_batches++;
    res.record_words_total += batch->words.size();
    CountBatchWords(batch->words.data(), batch->words.size(), res.record_words_copied, res.record_words_ref);
    cp->ExecuteRecordBatch(*batch);
    cp->record_completed_.fetch_add(1, std::memory_order_release);
    batch->words.clear();
    batch->fns.clear();
    const uint32_t rhead = cp->record_return_head_.load(std::memory_order_relaxed);
    cp->record_return_ring_[rhead & cp->kRecordRingMask] = batch;
    cp->record_return_head_.store(rhead + 1, std::memory_order_release);
  }
  const uint64_t t3 = NowNs();
  res.recorder_ns += (t3 - t2);
}

}  // namespace

RenderDkSnapshot SnapshotRenderDk(const fh1::nativo::DestinosNativos* d) {
  RenderDkSnapshot s;
  if (!d) return s;
  const auto* r = static_cast<const fh1::nativo::RenderDk*>(d);
  s.ns_grabando = r->ns_grabando_;
  s.dibujos_medidos = r->dibujos_medidos_;
  s.ns_etapas = r->ns_etapas_;
  s.texturas_reusadas = r->texturas_reusadas_;
  s.copias_3d = r->copias_3d_;
  s.copias_motor = r->copias_motor_;
  s.barreras_fragmentos = r->barreras_fragmentos_;
  s.envios_parciales = r->envios_parciales_;
  s.copia_epoca = r->copia_epoca_;
  const auto& gs = r->geometria_.estadisticas();
  s.geo_lookups = gs.consultas;
  s.geo_hits = gs.aciertos;
  s.geo_bytes_hashed = gs.bytes_huella;
  s.geo_bytes_reused = gs.bytes_aciertos;
  s.geo_bytes_stored = gs.bytes_admitidos;
  s.geo_stable_skips = gs.confiadas;
  s.geo_changes = gs.cambios;
  s.geo_ring_dynamic = gs.volatiles;
  s.draws_emitted = r->dibujados_;
  s.draws_rejected = r->rechazados_;
  s.clears = r->borrados_;
  s.copies = r->copias_;
  s.presents = r->presentados_;
  s.direct_cube_resolves = r->cubo_directo_copias_;
  s.direct_cube_mips = r->cubo_mip_directos_;
  s.cube_pingpongs = r->cubo_pingpongs_;
  return s;
}

void PrintRenderDkRejections(const fh1::nativo::DestinosNativos* d) {
  if (!d) return;
  const auto* r = static_cast<const fh1::nativo::RenderDk*>(d);
  std::printf("  [diag] dibujados=%llu rechazados=%llu copias=%llu borrados=%llu presentados=%llu causas:",
              (unsigned long long)r->dibujados_, (unsigned long long)r->rechazados_,
              (unsigned long long)r->copias_, (unsigned long long)r->borrados_,
              (unsigned long long)r->presentados_);
  for (const auto& [k, v] : r->causas_) {
    std::printf(" c%u=%llu", k, (unsigned long long)v);
  }
  std::printf("\n");
}

void PrintCompiledChunkStats(const fh1::nativo::DestinosNativos* d) {
  if (!d) return;
  const auto st = d->EstadisticasChunks();
  std::printf("  [CompiledChunk] built=%llu hits=%llu misses=%llu unsupported=%llu invalidated=%llu "
              "expired=%llu (sh=%llu tx=%llu rs=%llu mt=%llu geo=%llu) "
              "reval(rs_ref=%llu mt_rev=%llu geo_rev=%llu replay_cmds=%llu) "
              "ctx_mismatch=%llu draws_replayed=%llu reasons:",
              (unsigned long long)st.built, (unsigned long long)st.hits,
              (unsigned long long)st.misses, (unsigned long long)st.unsupported,
              (unsigned long long)st.invalidated, (unsigned long long)st.expired,
              (unsigned long long)st.exp_sh, (unsigned long long)st.exp_tx,
              (unsigned long long)st.exp_rs, (unsigned long long)st.exp_mt,
              (unsigned long long)st.exp_geo, (unsigned long long)st.rs_refreshed,
              (unsigned long long)st.mt_revalidated, (unsigned long long)st.geo_revalidated,
              (unsigned long long)st.replay_cmds_draws, (unsigned long long)st.ctx_mismatch,
              (unsigned long long)st.draws_replayed);
  for (uint32_t i = 0; i < 16; ++i) {
    if (st.unsupported_reasons[i]) {
      std::printf(" r%u=%llu", i, (unsigned long long)st.unsupported_reasons[i]);
    }
  }
  std::printf("\n");
}

void ResetRenderDkTiming(fh1::nativo::DestinosNativos* d) {
  if (!d) return;
  auto* r = static_cast<fh1::nativo::RenderDk*>(d);
  r->ns_grabando_ = 0;
  r->dibujos_medidos_ = 0;
  r->ns_etapas_.fill(0);
}

void InjectGeometryChurn(fh1::nativo::DestinosNativos* d, uint32_t frame_idx) {
  if (!d) return;
  auto* r = static_cast<fh1::nativo::RenderDk*>(d);
  // Match real Switch hardware churn (~5 evictions, ~3 mutations, ~1 collision, + guest GPU sync every frame).
  fh1::nativo::g_sincronizaciones_anillo.fetch_add(1u, std::memory_order_relaxed);
  auto& gs = r->geometria_.estadisticas_;
  gs.desalojos += 5;
  gs.cambios += 3;
  gs.colisiones += 1;
  // Also mutate a real unrelated range through AlmacenGeometria so slot_id/gen invalidation fires every frame.
  alignas(64) static uint8_t s_churn_buf[256] = {};
  std::memset(s_churn_buf, int(frame_idx & 0xFFu), sizeof(s_churn_buf));
  auto dummy_write = [](uint8_t* dst, uint32_t& vmin, uint32_t& vmax) {
    std::memcpy(dst, s_churn_buf, sizeof(s_churn_buf));
    vmin = 0;
    vmax = 1;
  };
  (void)r->geometria_.Buscar(s_churn_buf, sizeof(s_churn_buf), 0xCAFEBABE00000001ull, sizeof(s_churn_buf), dummy_write);
}

void InjectTextureChurn(fh1::nativo::DestinosNativos* d, uint32_t /*frame_idx*/) {
  if (!d) return;
  auto* r = static_cast<fh1::nativo::RenderDk*>(d);
  // Match real Switch hardware churn: 6x IntercambiarImagenes swaps/frame + unrelated texture creation/eviction.
  r->generacion_resueltas_ += 6u;
  r->generacion_texturas_ += 1u;
}

DecoderSnapshot SnapshotDecoder(const rex::graphics::CommandProcessor* cp) {
  DecoderSnapshot s;
  if (!cp) return s;
  if (cp->d3d_lists_) {
    const auto& st = cp->d3d_lists_->stats;
    s.dl_runs = st.runs;
    s.dl_replayed = st.replayed;
    s.dl_compiles = st.compiles;
    s.dl_clean = st.clean;
    s.dl_checked = st.checked;
    s.dl_check_words = st.check_words;
    s.dl_dirty = st.dirty;
    s.dl_plan_runs = st.plan_runs;
    s.dl_plan_regs = st.plan_registers;
    s.dl_plan_elided = st.plan_elided;
    s.dl_packed_runs = st.packed_runs;
    s.dl_packed_draws = st.packed_draws;
    s.dl_packed_words_copied = st.packed_words_copied;
    s.dl_packed_fallback_ops = st.packed_fallback_ops;
    s.dl_skip3_fast_runs = st.skip3_fast_runs;
    s.dl_skip3_guard_fallbacks = st.skip3_guard_fallbacks;
    for (int i = 0; i < 3; ++i) {
      s.dl_tile_draws[i] = st.tile_draws[i];
      s.dl_tile_untile_skipped[i] = st.tile_untile_skipped[i];
    }
  }
  s.decode_time_writebacks = cp->decode_time_writebacks_;
  s.decode_time_interrupts = cp->decode_time_interrupts_;
  s.decode_lag_waits = cp->decode_lag_waits_;
  s.decode_lag_max = cp->decode_lag_max_;
  s.untile_skipped_draws = cp->untile_skipped_draws_;
  s.d3d_draw_drawn = cp->d3d_draw_drawn_;
  s.d3d_draw_skipped = cp->d3d_draw_skipped_;
  for (uint32_t i = 0; i < 8; ++i) {
    s.decode_timing_ticks[i] = cp->decode_timing_ticks_[i];
    s.decode_timing_calls[i] = cp->decode_timing_calls_[i];
  }
  return s;
}

std::unique_ptr<rex::memory::Memory> CreateBenchMemory(uint8_t* physical_base) {
  auto mem = std::make_unique<rex::memory::Memory>();
  mem->physical_membase_ = physical_base;
  static uint8_t* g_virtual_arena = nullptr;
  if (!g_virtual_arena) {
    void* p = mmap(nullptr, size_t(4) << 30, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p != MAP_FAILED) g_virtual_arena = static_cast<uint8_t*>(p);
  }
  mem->virtual_membase_ = g_virtual_arena;
  return mem;
}

void AttachBenchProvider(fh1nx::Deko3dGraphicsSystem* gs) {
  if (gs) gs->provider_ = fh1::deko::ProveedorDeko3d::Crear();
}

bool InitBenchCommandProcessor(fh1nx::Deko3dCommandProcessor* cp, rex::memory::Memory* mem,
                               uint32_t ring_guest_addr, uint32_t ring_bytes, bool spawn_record_thread,
                               const uint32_t* initial_regs, size_t initial_reg_count) {
  cp->memory_ = mem;
  cp->primary_buffer_ptr_ = ring_guest_addr;
  cp->primary_buffer_size_ = ring_bytes;
  cp->read_ptr_index_ = 0;
  cp->write_ptr_index_.store(0, std::memory_order_relaxed);
  if (!cp->register_file_) {
    cp->register_file_ = new rex::graphics::RegisterFile();
  }
  if (initial_regs && initial_reg_count) {
    const size_t n = std::min<size_t>(initial_reg_count, rex::graphics::RegisterFile::kRegisterCount);
    std::memcpy(cp->register_file_->values, initial_regs, n * sizeof(uint32_t));
  }
  if (!cp->SetupContext()) return false;

  if (REXCVAR_GET(gpu_record_thread) && cp->SupportsRecordThread()) {
    if (spawn_record_thread) {
      cp->StartRecordThread();
    } else {
      // Isolated mode: exact same decoder/recorder split state, WITHOUT spawning RecordThreadMain.
      cp->decode_register_file_ = std::make_unique<rex::graphics::RegisterFile>();
      std::memcpy(cp->decode_register_file_->values, cp->register_file_->values,
                  sizeof(cp->decode_register_file_->values));
      cp->decode_extended_register_values_ = cp->extended_register_values_;
      cp->record_batch_ = std::make_unique<rex::graphics::CommandProcessor::RecordBatch>();
      cp->record_ring_head_.store(0, std::memory_order_relaxed);
      cp->record_ring_tail_.store(0, std::memory_order_relaxed);
      cp->record_recorder_sleeping_.store(0, std::memory_order_relaxed);
      cp->record_return_head_.store(0, std::memory_order_relaxed);
      cp->record_return_tail_.store(0, std::memory_order_relaxed);
      for (uint32_t i = 0; i < cp->kRecordRingSize - 1; ++i) {
        cp->record_return_ring_[i] = new rex::graphics::CommandProcessor::RecordBatch();
      }
      cp->record_return_head_.store(cp->kRecordRingSize - 1, std::memory_order_release);
      cp->record_stop_atomic_.store(false, std::memory_order_relaxed);
      cp->record_sync_waiters_atomic_.store(0, std::memory_order_relaxed);
      cp->record_published_ = 0;
      cp->record_completed_.store(0, std::memory_order_relaxed);
      cp->elide_unchanged_registers_ = REXCVAR_GET(gpu_record_elide_unchanged_registers);
      cp->compare_runs_wide_ = REXCVAR_GET(gpu_decode_compare_runs_wide);
      cp->merge_constant_runs_ = REXCVAR_GET(gpu_record_merge_constant_runs);
      cp->coalesce_scratch_ = REXCVAR_GET(gpu_record_coalesce_scratch);
      cp->decode_time_callbacks_ = REXCVAR_GET(gpu_decode_time_callbacks);
      // Isolated mode runs Decoder then Recorder sequentially; disable the async lag-guard wait
      // so >96 batches in a single 4,801-draw frame never deadlock waiting for a sleeping recorder thread.
      cp->decode_time_max_lag_ = 0;
      cp->gpu_decode_time_break_linear_ = REXCVAR_GET(gpu_decode_time_break_linear);
      cp->record_split_ = true;
    }
  }
  return true;
}

void ShutdownBenchCommandProcessor(fh1nx::Deko3dCommandProcessor* cp) {
  if (!cp) return;
  if (cp->record_split_) {
    if (cp->record_thread_) {
      cp->StopRecordThread();
    } else {
      // Clean up isolated mode's ring batches.
      cp->record_split_ = false;
      while (cp->record_ring_tail_.load(std::memory_order_relaxed) !=
             cp->record_ring_head_.load(std::memory_order_relaxed)) {
        const uint32_t t = cp->record_ring_tail_.fetch_add(1, std::memory_order_relaxed);
        delete cp->record_ring_[t & cp->kRecordRingMask];
        cp->record_ring_[t & cp->kRecordRingMask] = nullptr;
      }
      while (cp->record_return_tail_.load(std::memory_order_relaxed) !=
             cp->record_return_head_.load(std::memory_order_relaxed)) {
        const uint32_t t = cp->record_return_tail_.fetch_add(1, std::memory_order_relaxed);
        delete cp->record_return_ring_[t & cp->kRecordRingMask];
        cp->record_return_ring_[t & cp->kRecordRingMask] = nullptr;
      }
      cp->record_batch_.reset();
    }
  }
  cp->ShutdownContext();
}

fh1::nativo::DestinosNativos* GetCommandProcessorDestinos(fh1nx::Deko3dCommandProcessor* cp) {
  return cp ? cp->destinos_.get() : nullptr;
}

void RunPrimaryFrameSplit(fh1nx::Deko3dCommandProcessor* cp, uint32_t start_word, uint32_t end_word) {
  cp->read_ptr_index_ = start_word;
  cp->write_ptr_index_.store(end_word, std::memory_order_release);
  cp->ExecutePrimaryBuffer(start_word, end_word);
  cp->PublishRecordBatch();
  // Wait for recorder thread to complete all published batches for this frame.
  if (cp->record_split_) {
    std::unique_lock<std::mutex> lock(cp->record_mutex_);
    cp->record_sync_waiters_atomic_.fetch_add(1, std::memory_order_acq_rel);
    cp->record_done_.wait(lock, [&] {
      return cp->record_completed_.load(std::memory_order_acquire) == cp->record_published_;
    });
    cp->record_sync_waiters_atomic_.fetch_sub(1, std::memory_order_acq_rel);
  }
}

IsolatedFrameResult RunPrimaryFrameIsolated(fh1nx::Deko3dCommandProcessor* cp, uint32_t start_word,
                                            uint32_t end_word) {
  IsolatedFrameResult res;
  if (cp->record_split_) {
    const uint64_t t0 = NowNs();
    cp->read_ptr_index_ = start_word;
    cp->write_ptr_index_.store(end_word, std::memory_order_release);
    cp->ExecutePrimaryBuffer(start_word, end_word);
    cp->PublishRecordBatch();
    const uint64_t t1 = NowNs();
    res.decoder_ns = t1 - t0;

    DrainIsolatedBatches(cp, res);
  } else {
    const uint64_t t0 = NowNs();
    cp->read_ptr_index_ = start_word;
    cp->write_ptr_index_.store(end_word, std::memory_order_release);
    cp->ExecutePrimaryBuffer(start_word, end_word);
    const uint64_t t1 = NowNs();
    res.decoder_ns = t1 - t0;
  }
  return res;
}

}  // namespace fh1::bench
