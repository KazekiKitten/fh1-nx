// Milestone 0: Switch-calibrated offline Linux benchmark + canonical semantic digest verifier
// for the REAL FH1-nx GPU Decoder (sdk-fh1nx CommandProcessor + D3dListCompiler) and
// REAL GPU Recorder (Deko3dCommandProcessor + RenderDk).

#include <sched.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/graphics/command_processor.h>
#include <rex/graphics/graphics_system.h>
#include <rex/memory.h>

#include "anillo.h"
#include "bench_inspector.h"
#include "bench_stubs.h"
#include "fh1_dk_base.h"
#include "fh1_dk_graphics.h"
#include "fh1_dk_shaders.h"
#include "fh1_nativo_destinos.h"
#include "fh1_nativo_shaders.h"
#include "mock_deko3d.h"
#include "synthetic_race.h"
#include "volcado.h"

namespace fh1::nativo {
std::unique_ptr<DestinosNativos> CrearDestinosDeko3d(fh1::deko::BaseDeko3d* proveedor, rex::memory::Memory* memoria,
                                                     const fh1::deko::PaqueteGlsl& paquete);
}  // namespace fh1::nativo

namespace {

using namespace fh1::bench;

// Real Switch heavy-race baseline from logs/logs/fh1nx_002.log (1020/460.8/1331.2 MHz, 4,801 draws/frame).
struct SwitchRef {
  static constexpr double kDecoderMs = 25.7;
  static constexpr double kRecorderMs = 36.3;
  static constexpr double kDibujarUs = 6.02;
  static constexpr double kDraws = 4801.0;
  static constexpr double kStagesUs[6] = {0.86, 1.33, 1.70, 0.90, 0.08, 1.13};
};

inline uint64_t NowNs() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ULL + uint64_t(ts.tv_nsec);
}

double Percentile(std::vector<double> vals, double q) {
  if (vals.empty()) return 0.0;
  std::sort(vals.begin(), vals.end());
  const size_t idx = std::min(vals.size() - 1, size_t(std::ceil(q * double(vals.size()))) - (q > 0 ? 1 : 0));
  return vals[idx];
}

void PinCurrentThread(int core) {
  if (core < 0) return;
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(core, &set);
  if (sched_setaffinity(0, sizeof(set), &set) != 0) {
    std::fprintf(stderr, "warn: sched_setaffinity(core %d) failed\n", core);
  }
}

struct ColdLlcThrasher {
  static constexpr size_t kSize = 8u << 20;  // 8 MiB (matches Intel i7-4790 L3 cache)
  std::vector<uint8_t> buf;
  uint64_t sink = 0;

  void Init() {
    buf.assign(kSize, 0x5Au);
  }
  void Thrash() {
    if (buf.empty()) Init();
    uint64_t s = sink + 1;
    for (size_t i = 0; i < kSize; i += 64) {
      buf[i] = uint8_t(buf[i] + 1);
      s += buf[i];
    }
    sink = s;
  }
};

struct BenchConfig {
  std::string workload = "all";  // a, b, all
  std::string frames_dir = "/home/kaze/Port/FH1-nx/.local/sessions/2026-11-15-veinte17/captures";
  std::string shader_dir = "/home/kaze/Port/FH1-nx/.local/replay-staging-2026-11-17/replay";
  uint32_t a_frames = 12;
  uint32_t a_start_frame = 1558;
  uint32_t a_passes = 3;
  uint32_t b_warmup = 10;
  uint32_t b_frames = 40;
  bool cold_llc = false;
  bool churn_geo = false;
  bool churn_tex = false;
  bool compiled_chunks = false;
  bool run_split_2thread = true;
  bool isolated_only = false;
  std::vector<std::pair<std::string, std::string>> cvar_overrides;
  bool self_test_verifier = false;
  bool digest_during_timing = false;
  bool verbose = false;
  int pin_core0 = 0;
  int pin_core1 = 2;
  int d3d_list_compile = 2;
  std::string save_golden;
  std::string verify_golden;
  std::string json_out;
  std::string compare_json;
};

struct Calibration {
  double dec_scale = 1.0;
  double rec_scale = 1.0;
  double dibujar_scale = 1.0;
  double stage_scale[6] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.0};
};

struct WorkloadResult {
  bool ran = false;
  bool churn_check_failed = false;
  uint32_t frames = 0;
  double draws_per_frame = 0.0;
  double decoder_med_ms = 0.0, decoder_p95_ms = 0.0;
  double recorder_med_ms = 0.0, recorder_p95_ms = 0.0;
  double split_wall_med_ms = 0.0, split_wall_p95_ms = 0.0;
  double dibujar_us_per_draw = 0.0;
  double stage_us[6] = {};
  double outside_dibujar_ms = 0.0;
  double tex_reuse_pct = 0.0;
  double geo_mb_hashed = 0.0;
  double geo_stable_skips = 0.0;
  double copies_3d = 0.0;
  double clears = 0.0;
  double barriers = 0.0;
  double partial_submits = 0.0;
  double direct_cube_resolves = 0.0;
  double direct_cube_mips = 0.0;
  double cube_pingpongs = 0.0;
  double cmdbuf_kb = 0.0;
  double dk_calls_total = 0.0;
  double add_mem_calls = 0.0;
  double flush_cache_calls = 0.0;
  double flush_cache_kb = 0.0;
  double push_const_kb = 0.0;
  double rec_words_copied = 0.0;
  double rec_words_ref = 0.0;
  double dl_runs = 0.0, dl_replayed = 0.0, dl_compiles = 0.0;
  double dl_clean = 0.0, dl_checked = 0.0, dl_check_words = 0.0;
  double dl_packed_runs = 0.0, dl_packed_draws = 0.0, dl_packed_words_copied = 0.0;
  double dl_plan_regs = 0.0, dl_plan_elided = 0.0;
  double dl_skip3_fast = 0.0;
  double copia_epoca_deltas = 0.0;
  double wb_per_frame = 0.0, irq_per_frame = 0.0;
  double cmd_cat[static_cast<size_t>(CmdCat::kCount)] = {};
  std::vector<FrameDigest> digests;
  std::vector<SemanticOpDigest> frame0_ops;
};

struct GoldenEntry {
  std::string workload;
  uint32_t frame_idx = 0;
  uint64_t frame_hash = 0;
  uint64_t op_count = 0;
  uint64_t draw_count = 0;
};

struct GoldenFile {
  std::vector<GoldenEntry> entries;
  std::vector<SemanticOpDigest> a_f0_ops;
  std::vector<SemanticOpDigest> b_f0_ops;
};

bool SaveGolden(const std::string& path, const WorkloadResult& a, const WorkloadResult& b) {
  std::ofstream f(path);
  if (!f) return false;
  auto write_wl = [&](const char* name, const WorkloadResult& r) {
    if (!r.ran) return;
    for (uint32_t i = 0; i < r.digests.size(); ++i) {
      const auto& d = r.digests[i];
      f << "FRAME " << name << " " << i << " " << std::hex << std::setw(16) << std::setfill('0') << d.frame_hash
        << std::dec << " " << d.op_count << " " << d.draw_count << "\n";
    }
    for (const auto& op : r.frame0_ops) {
      f << "OP " << name << " 0 " << op.op_index << " " << uint32_t(op.op_kind) << " "
        << std::hex << std::setw(16) << std::setfill('0') << op.digest << std::dec << "\n";
    }
  };
  write_wl("A", a);
  write_wl("B", b);
  return true;
}

bool LoadGolden(const std::string& path, GoldenFile& out) {
  std::ifstream f(path);
  if (!f) return false;
  std::string tag;
  while (f >> tag) {
    if (tag == "FRAME") {
      GoldenEntry e;
      std::string hex;
      f >> e.workload >> e.frame_idx >> hex >> e.op_count >> e.draw_count;
      e.frame_hash = std::stoull(hex, nullptr, 16);
      out.entries.push_back(e);
    } else if (tag == "OP") {
      std::string wl, hex;
      uint32_t fi = 0, oi = 0, ok = 0;
      f >> wl >> fi >> oi >> ok >> hex;
      SemanticOpDigest op{oi, uint8_t(ok), std::stoull(hex, nullptr, 16)};
      if (wl == "A") out.a_f0_ops.push_back(op);
      else if (wl == "B") out.b_f0_ops.push_back(op);
    }
  }
  return true;
}

bool VerifyGolden(const GoldenFile& g, const WorkloadResult& a, const WorkloadResult& b) {
  bool ok = true;
  auto check_ops = [&](const char* wl, const std::vector<SemanticOpDigest>& exp,
                       const std::vector<SemanticOpDigest>& got) {
    if (exp.empty() || got.empty()) return;
    const size_t n = std::min(exp.size(), got.size());
    for (size_t i = 0; i < n; ++i) {
      if (exp[i].op_kind != got[i].op_kind || exp[i].digest != got[i].digest) {
        std::printf("GOLDEN MISMATCH [%s] frame 0 op #%u (kind exp=%u got=%u): exp=%016llx got=%016llx\n",
                    wl, exp[i].op_index, unsigned(exp[i].op_kind), unsigned(got[i].op_kind),
                    (unsigned long long)exp[i].digest, (unsigned long long)got[i].digest);
        ok = false;
        return;
      }
    }
    if (exp.size() != got.size()) {
      std::printf("GOLDEN MISMATCH [%s] frame 0 op count: exp=%zu got=%zu\n", wl, exp.size(), got.size());
      ok = false;
    }
  };

  for (const auto& e : g.entries) {
    const WorkloadResult* r = (e.workload == "A") ? &a : (e.workload == "B") ? &b : nullptr;
    if (!r || !r->ran) continue;
    if (e.frame_idx >= r->digests.size()) {
      std::printf("GOLDEN MISMATCH [%s] missing frame %u\n", e.workload.c_str(), e.frame_idx);
      ok = false;
      continue;
    }
    const auto& got = r->digests[e.frame_idx];
    if (got.frame_hash != e.frame_hash || got.op_count != e.op_count || got.draw_count != e.draw_count) {
      std::printf("GOLDEN MISMATCH [%s] frame %u: exp=(%016llx ops=%llu draws=%llu) got=(%016llx ops=%llu draws=%llu)\n",
                  e.workload.c_str(), e.frame_idx, (unsigned long long)e.frame_hash,
                  (unsigned long long)e.op_count, (unsigned long long)e.draw_count,
                  (unsigned long long)got.frame_hash, (unsigned long long)got.op_count,
                  (unsigned long long)got.draw_count);
      ok = false;
      if (e.frame_idx == 0) {
        if (e.workload == "A") check_ops("A", g.a_f0_ops, a.frame0_ops);
        else check_ops("B", g.b_f0_ops, b.frame0_ops);
      }
    }
  }
  return ok;
}

class BenchDeko3d final : public fh1::deko::BaseDeko3d {
 public:
  BenchDeko3d() { CrearBase(true); }
};

void ConfigureProductionCvars(const BenchConfig& cfg) {
  rex::cvar::SetFlagByName("gpu_record_thread", "true");
  rex::cvar::SetFlagByName("gpu_d3d_list_compile", std::to_string(cfg.d3d_list_compile));
  rex::cvar::SetFlagByName("gpu_d3d_list_watch", "2");
  rex::cvar::SetFlagByName("gpu_d3d_list_pack", "true");
  rex::cvar::SetFlagByName("gpu_depth1_tile_tape", "true");
  rex::cvar::SetFlagByName("gpu_skip_later_tiles", "3");
  rex::cvar::SetFlagByName("gpu_decode_time_callbacks", "true");
  rex::cvar::SetFlagByName("gpu_record_elide_unchanged_registers", "true");
  rex::cvar::SetFlagByName("gpu_record_fused_draw_registers", "true");
  rex::cvar::SetFlagByName("fh1_untile_height", "720");
  rex::cvar::SetFlagByName("fh1_limite_fps", "0");
  rex::cvar::SetFlagByName("fh1_dk_cuelgue_s", "0");
  rex::cvar::SetFlagByName("fh1_dk_perfil_gpu_s", "0");
  rex::cvar::SetFlagByName("fh1_dk_copias_copyengine", "false");
  rex::cvar::SetFlagByName("fh1_dk_cubo_copyengine", "false");
  rex::cvar::SetFlagByName("fh1_dk_compilar_en_fondo", "false");
  for (const auto& [k, v] : cfg.cvar_overrides) {
    rex::cvar::SetFlagByName(k, v);
  }
}

void FillGuestFromVolcado(uint8_t* guest_mem, uint32_t cap, const fh1::replay::Volcado& v) {
  for (const auto& b : v.bloques) {
    const uint32_t off = b.direccion & 0x1FFFFFFFu;
    if (uint64_t(off) + b.bytes <= cap) {
      std::memcpy(guest_mem + off, v.datos.data() + b.desplazamiento, b.bytes);
    }
  }
}

void AccumulateCounters(WorkloadResult& out, const FrameCounters& c) {
  out.cmdbuf_kb += double(c.cmdbuf_bytes) / 1024.0;
  out.dk_calls_total += double(c.TotalCmdCalls());
  out.add_mem_calls += double(c.add_mem_calls);
  out.flush_cache_calls += double(c.flush_cache_calls);
  out.flush_cache_kb += double(c.flush_cache_bytes) / 1024.0;
  out.push_const_kb += double(c.push_const_bytes) / 1024.0;
  out.clears += double(c.clears);
  out.barriers += double(c.barriers);
  for (size_t i = 0; i < static_cast<size_t>(CmdCat::kCount); ++i) {
    out.cmd_cat[i] += double(c.cmd_calls[i]);
  }
}

void NormalizeWorkload(WorkloadResult& r, const RenderDkSnapshot& r0, const RenderDkSnapshot& r1, uint32_t frames) {
  if (!frames) return;
  const double inv = 1.0 / double(frames);
  r.frames = frames;
  r.cmdbuf_kb *= inv;
  r.dk_calls_total *= inv;
  r.add_mem_calls *= inv;
  r.flush_cache_calls *= inv;
  r.flush_cache_kb *= inv;
  r.push_const_kb *= inv;
  r.clears *= inv;
  r.barriers *= inv;
  for (size_t i = 0; i < static_cast<size_t>(CmdCat::kCount); ++i) r.cmd_cat[i] *= inv;

  const uint64_t d_draws = r1.draws_emitted - r0.draws_emitted;
  const uint64_t d_med = r1.dibujos_medidos - r0.dibujos_medidos;
  const uint64_t d_tex_reuse = r1.texturas_reusadas - r0.texturas_reusadas;
  r.draws_per_frame = double(d_draws) * inv;
  if (d_med > 0) {
    r.dibujar_us_per_draw = double(r1.ns_grabando - r0.ns_grabando) / double(d_med) / 1e3;
    for (int s = 0; s < 6; ++s) {
      r.stage_us[s] = double(r1.ns_etapas[s] - r0.ns_etapas[s]) / double(d_med) / 1e3;
    }
  }
  const double dib_ms = (r.dibujar_us_per_draw * r.draws_per_frame) / 1e3;
  r.outside_dibujar_ms = std::max(0.0, r.recorder_med_ms - dib_ms);
  r.tex_reuse_pct = d_draws ? (100.0 * double(d_tex_reuse) / double(d_draws)) : 0.0;
  r.geo_mb_hashed = double(r1.geo_bytes_hashed - r0.geo_bytes_hashed) / (1024.0 * 1024.0) * inv;
  r.geo_stable_skips = double(r1.geo_stable_skips - r0.geo_stable_skips) * inv;
  r.copies_3d = double(r1.copias_3d - r0.copias_3d) * inv;
  r.partial_submits = double(r1.envios_parciales - r0.envios_parciales) * inv;
  r.direct_cube_resolves = double(r1.direct_cube_resolves - r0.direct_cube_resolves) * inv;
  r.direct_cube_mips = double(r1.direct_cube_mips - r0.direct_cube_mips) * inv;
  r.cube_pingpongs = double(r1.cube_pingpongs - r0.cube_pingpongs) * inv;
  r.copia_epoca_deltas = double(r1.copia_epoca - r0.copia_epoca) * inv;
}

WorkloadResult RunWorkloadA(const BenchConfig& cfg, fh1::deko::PaqueteGlsl& paquete,
                            fh1::nativo::ShadersNativos& shaders,
                            const std::vector<fh1::replay::Volcado>& frames,
                            uint8_t* guest_mem, ColdLlcThrasher& thrasher) {
  WorkloadResult res;
  res.ran = true;
  if (frames.empty()) return res;

  MockDeko3dState::ResetAll();
  auto mem = CreateBenchMemory(guest_mem);
  BenchDeko3d deko3d;
  fh1::replay::Anillo::OlvidarShaders();
  auto destinos = fh1::nativo::CrearDestinosDeko3d(&deko3d, mem.get(), paquete);
  constexpr uint32_t kAltoPantalla = 720;

  // 1. Warmup pass (populates AlmacenGeometria, texturas_, shaders_ caches).
  MockDeko3dState::SetDigestEnabled(false);
  for (const auto& v : frames) {
    FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, v);
    fh1::replay::Anillo anillo(v, shaders, *destinos, guest_mem, kAltoPantalla);
    const auto c = anillo.Reproducir();
    if (!c.swaps) {
      fh1::nativo::TexturaSwap swap;
      swap.dword[1] = v.frontal_direccion;
      destinos->Presentar(nullptr, swap, 0, 0);
    }
  }

  // 2. Measured steady-state passes.
  std::vector<double> frame_ms;
  frame_ms.reserve(frames.size() * cfg.a_passes);
  MockDeko3dState::SetDigestEnabled(cfg.digest_during_timing);
  ResetRenderDkTiming(destinos.get());
  const RenderDkSnapshot snap0 = SnapshotRenderDk(destinos.get());

  for (uint32_t p = 0; p < cfg.a_passes; ++p) {
    for (size_t fi = 0; fi < frames.size(); ++fi) {
      const auto& v = frames[fi];
      FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, v);
      if (cfg.cold_llc) thrasher.Thrash();
      MockDeko3dState::BeginFrame(false);
      fh1::replay::Anillo anillo(v, shaders, *destinos, guest_mem, kAltoPantalla);
      const uint64_t t0 = NowNs();
      const auto c = anillo.Reproducir();
      if (!c.swaps) {
        fh1::nativo::TexturaSwap swap;
        swap.dword[1] = v.frontal_direccion;
        destinos->Presentar(nullptr, swap, 0, 0);
      }
      const uint64_t t1 = NowNs();
      frame_ms.push_back(double(t1 - t0) / 1e6);
      AccumulateCounters(res, MockDeko3dState::GetFrameCounters());
    }
  }
  const RenderDkSnapshot snap1 = SnapshotRenderDk(destinos.get());

  res.recorder_med_ms = Percentile(frame_ms, 0.50);
  res.recorder_p95_ms = Percentile(frame_ms, 0.95);
  NormalizeWorkload(res, snap0, snap1, uint32_t(frame_ms.size()));

  // 3. Dedicated deterministic semantic digest pass on a fresh renderer + fixed 1-pass warmup
  //    (100% independent of --passes count).
  if (!cfg.save_golden.empty() || !cfg.verify_golden.empty() || cfg.self_test_verifier) {
    MockDeko3dState::ResetAll();
    auto gmem = CreateBenchMemory(guest_mem);
    BenchDeko3d gdeko;
    fh1::replay::Anillo::OlvidarShaders();
    auto gdest = fh1::nativo::CrearDestinosDeko3d(&gdeko, gmem.get(), paquete);
    MockDeko3dState::SetDigestEnabled(false);
    for (const auto& v : frames) {
      FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, v);
      fh1::replay::Anillo anillo(v, shaders, *gdest, guest_mem, kAltoPantalla);
      const auto c = anillo.Reproducir();
      if (!c.swaps) {
        fh1::nativo::TexturaSwap swap;
        swap.dword[1] = v.frontal_direccion;
        gdest->Presentar(nullptr, swap, 0, 0);
      }
    }
    MockDeko3dState::SetDigestEnabled(true);
    res.digests.clear();
    res.frame0_ops.clear();
    for (size_t fi = 0; fi < frames.size(); ++fi) {
      const auto& v = frames[fi];
      FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, v);
      MockDeko3dState::BeginFrame(fi == 0);
      fh1::replay::Anillo anillo(v, shaders, *gdest, guest_mem, kAltoPantalla);
      const auto c = anillo.Reproducir();
      if (!c.swaps) {
        fh1::nativo::TexturaSwap swap;
        swap.dword[1] = v.frontal_direccion;
        gdest->Presentar(nullptr, swap, 0, 0);
      }
      FrameDigest d = MockDeko3dState::GetFrameDigest();
      if (fi == 0) res.frame0_ops = std::move(d.ops);
      d.ops.clear();
      res.digests.push_back(std::move(d));
    }
  }
  return res;
}

bool RunSelfTestVerifier(const BenchConfig& cfg, fh1::deko::PaqueteGlsl& paquete,
                         fh1::nativo::ShadersNativos& shaders,
                         const fh1::replay::Volcado& frame0, uint8_t* guest_mem) {
  auto mem = CreateBenchMemory(guest_mem);
  auto run_once = [&](PerturbationKind pk, uint32_t draw_idx) -> std::pair<FrameDigest, uint64_t> {
    MockDeko3dState::ResetAll();
    MockDeko3dState::SetDigestEnabled(true);
    MockDeko3dState::SetPerturbation(pk, draw_idx);
    FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, frame0);
    BenchDeko3d deko3d;
    fh1::replay::Anillo::OlvidarShaders();
    auto destinos = fh1::nativo::CrearDestinosDeko3d(&deko3d, mem.get(), paquete);
    // Warmup 1 pass on frame 0 so targets/textures/shaders are active (tests full ~2,195-draw frame).
    if (pk != PerturbationKind::kNone) {
      MockDeko3dState::SetPerturbation(PerturbationKind::kNone, 0);
      MockDeko3dState::SetDigestEnabled(false);
      fh1::replay::Anillo warm(frame0, shaders, *destinos, guest_mem, 720);
      const auto wc = warm.Reproducir();
      if (!wc.swaps) {
        fh1::nativo::TexturaSwap swap;
        swap.dword[1] = frame0.frontal_direccion;
        destinos->Presentar(nullptr, swap, 0, 0);
      }
      FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, frame0);
      MockDeko3dState::SetDigestEnabled(true);
      MockDeko3dState::SetPerturbation(pk, draw_idx);
    } else {
      MockDeko3dState::SetDigestEnabled(false);
      fh1::replay::Anillo warm(frame0, shaders, *destinos, guest_mem, 720);
      const auto wc = warm.Reproducir();
      if (!wc.swaps) {
        fh1::nativo::TexturaSwap swap;
        swap.dword[1] = frame0.frontal_direccion;
        destinos->Presentar(nullptr, swap, 0, 0);
      }
      FillGuestFromVolcado(guest_mem, kGuestMemoryBytes, frame0);
      MockDeko3dState::SetDigestEnabled(true);
    }
    MockDeko3dState::BeginFrame(false);
    fh1::replay::Anillo anillo(frame0, shaders, *destinos, guest_mem, 720);
    const auto c = anillo.Reproducir();
    if (!c.swaps) {
      fh1::nativo::TexturaSwap swap;
      swap.dword[1] = frame0.frontal_direccion;
      destinos->Presentar(nullptr, swap, 0, 0);
    }
    return {MockDeko3dState::GetFrameDigest(), MockDeko3dState::PerturbationHits()};
  };

  std::printf("\n=== Verifier Self-Test (3 injected perturbations on real frame %llu) ===\n",
              (unsigned long long)frame0.fotograma);
  const auto [base_d, base_hits] = run_once(PerturbationKind::kNone, 0);
  (void)base_hits;
  const uint32_t target_draw = uint32_t(std::min<uint64_t>(base_d.draw_count / 2, 100));
  std::printf("  baseline digest: %016llx (ops=%llu, draws=%llu, target_draw=%u)\n",
              (unsigned long long)base_d.frame_hash, (unsigned long long)base_d.op_count,
              (unsigned long long)base_d.draw_count, target_draw);

  struct Case { const char* name; PerturbationKind kind; };
  const Case cases[] = {
      {"FloatConst LSB flip", PerturbationKind::kFloatConstLsb},
      {"BlendState bit flip", PerturbationKind::kBlendStateBit},
      {"TextureHandle swap", PerturbationKind::kTextureHandleSwap},
  };
  int caught = 0;
  for (const auto& cs : cases) {
    const auto [d, hits] = run_once(cs.kind, target_draw);
    const bool mismatch = (d.frame_hash != base_d.frame_hash);
    std::printf("  [%s] %s (hits=%llu, base=%016llx, got=%016llx)\n",
                (mismatch && hits > 0) ? "PASS" : "FAIL", cs.name, (unsigned long long)hits,
                (unsigned long long)base_d.frame_hash, (unsigned long long)d.frame_hash);
    if (mismatch && hits > 0) ++caught;
  }
  std::printf("  self-test result: %d/3 perturbations caught\n", caught);
  return caught == 3;
}

WorkloadResult RunWorkloadB(const BenchConfig& cfg, const fh1::replay::Volcado& seed,
                            uint8_t* guest_mem, ColdLlcThrasher& thrasher) {
  WorkloadResult res;
  res.ran = true;

  SyntheticRaceArena arena;
  if (!arena.Build(guest_mem, kGuestMemoryBytes, seed)) {
    std::fprintf(stderr, "error: failed to build synthetic heavy-race arena\n");
    res.ran = false;
    return res;
  }
  const auto& st = arena.stats();
  std::printf("\n[Workload B arena] untiled=%u, tile0=%u, issued=%u draws/frame, later_tiles=%u (skipped), "
              "DL-2.1 calls=%u (%u static, %u multi-call, %u volatile), direct_depth1=%u, copies=%u, clears=%u, "
              "scratch_wb=%u, irqs=%u, mem_writes=%u\n",
              st.untiled_draws, st.tile0_draws, st.total_draws_emitted, st.later_tile_draws,
              st.dl_calls_per_frame, st.distinct_static_lists, st.multicall_static_lists,
              st.volatile_lists, st.depth1_direct_draws, st.copy_resolve_ops, st.clear_ops,
              st.scratch_writebacks, st.interrupts, st.mem_writes);

  // ---- Pass 1: Noise-free single-thread isolated Decoder / Recorder timing ----
  {
    MockDeko3dState::ResetAll();
    MockDeko3dState::SetDigestEnabled(false);
    auto mem = CreateBenchMemory(guest_mem);
    fh1nx::Deko3dGraphicsSystem gs;
    AttachBenchProvider(&gs);
    fh1nx::Deko3dCommandProcessor cp(&gs, nullptr);
    if (!InitBenchCommandProcessor(&cp, mem.get(), st.primary_ring_addr, st.primary_ring_bytes,
                                   /*spawn_record_thread=*/false,
                                   arena.initial_regs().data(), arena.initial_regs().size())) {
      std::fprintf(stderr, "error: InitBenchCommandProcessor (isolated) failed\n");
      res.ran = false;
      return res;
    }

    // Warmup
    for (uint32_t f = 0; f < cfg.b_warmup; ++f) {
      arena.PrepareFrame(guest_mem, f);
      (void)RunPrimaryFrameIsolated(&cp, st.primary_start_word, st.primary_end_word);
    }

    // Measured steady-state frames
    std::vector<double> dec_ms, rec_ms;
    dec_ms.reserve(cfg.b_frames);
    rec_ms.reserve(cfg.b_frames);
    uint64_t words_copied = 0, words_ref = 0;
    auto* dest = GetCommandProcessorDestinos(&cp);
    ResetRenderDkTiming(dest);
    const RenderDkSnapshot r0 = SnapshotRenderDk(dest);
    const DecoderSnapshot d0 = SnapshotDecoder(&cp);
    const auto cs0 = dest->EstadisticasChunks();
    MockDeko3dState::SetDigestEnabled(cfg.digest_during_timing);

    for (uint32_t f = 0; f < cfg.b_frames; ++f) {
      arena.PrepareFrame(guest_mem, cfg.b_warmup + f);
      if (cfg.churn_geo) InjectGeometryChurn(dest, cfg.b_warmup + f);
      if (cfg.churn_tex) InjectTextureChurn(dest, cfg.b_warmup + f);
      if (cfg.cold_llc) thrasher.Thrash();
      MockDeko3dState::BeginFrame(false);
      const auto ir = RunPrimaryFrameIsolated(&cp, st.primary_start_word, st.primary_end_word);
      dec_ms.push_back(double(ir.decoder_ns) / 1e6);
      rec_ms.push_back(double(ir.recorder_ns) / 1e6);
      words_copied += ir.record_words_copied;
      words_ref += ir.record_words_ref;
      AccumulateCounters(res, MockDeko3dState::GetFrameCounters());
    }

    const RenderDkSnapshot r1 = SnapshotRenderDk(dest);
    const DecoderSnapshot d1 = SnapshotDecoder(dest ? &cp : nullptr);
    const auto cs1 = dest->EstadisticasChunks();
    if (r1.draws_emitted == r0.draws_emitted || cfg.verbose) {
      PrintRenderDkRejections(dest);
    }
    PrintCompiledChunkStats(dest);
    const uint64_t ch_hits = cs1.hits - cs0.hits;
    const uint64_t ch_misses = cs1.misses - cs0.misses;
    const uint64_t ch_expired = cs1.expired - cs0.expired;
    const uint64_t ch_draws = cs1.draws_replayed - cs0.draws_replayed;
    const double ch_hits_pf = double(ch_hits) / double(cfg.b_frames);
    const double ch_draws_pf = double(ch_draws) / double(cfg.b_frames);
    const uint64_t ch_total = ch_hits + ch_misses + ch_expired;
    const double ch_hit_rate = ch_total ? double(ch_hits) / double(ch_total) : 0.0;
    std::printf("  [CompiledChunk/%uf] built=%llu hits=%llu misses=%llu unsupported=%llu invalidated=%llu "
                "expired=%llu (sh=%llu tx=%llu rs=%llu mt=%llu geo=%llu) "
                "rs_ref=%llu mt_rev=%llu geo_rev=%llu replay_cmds=%llu "
                "ctx_mismatch=%llu draws_replayed=%llu (per frame: hits=%.1f draws=%.1f, hit_rate=%.1f%%)\n",
                cfg.b_frames,
                (unsigned long long)(cs1.built - cs0.built),
                (unsigned long long)ch_hits,
                (unsigned long long)ch_misses,
                (unsigned long long)(cs1.unsupported - cs0.unsupported),
                (unsigned long long)(cs1.invalidated - cs0.invalidated),
                (unsigned long long)ch_expired,
                (unsigned long long)(cs1.exp_sh - cs0.exp_sh),
                (unsigned long long)(cs1.exp_tx - cs0.exp_tx),
                (unsigned long long)(cs1.exp_rs - cs0.exp_rs),
                (unsigned long long)(cs1.exp_mt - cs0.exp_mt),
                (unsigned long long)(cs1.exp_geo - cs0.exp_geo),
                (unsigned long long)(cs1.rs_refreshed - cs0.rs_refreshed),
                (unsigned long long)(cs1.mt_revalidated - cs0.mt_revalidated),
                (unsigned long long)(cs1.geo_revalidated - cs0.geo_revalidated),
                (unsigned long long)(cs1.replay_cmds_draws - cs0.replay_cmds_draws),
                (unsigned long long)(cs1.ctx_mismatch - cs0.ctx_mismatch),
                (unsigned long long)ch_draws,
                ch_hits_pf, ch_draws_pf, ch_hit_rate * 100.0);
    if (cfg.churn_geo || cfg.churn_tex) {
      const bool ok = ch_hits_pf >= 1000.0 && ch_hit_rate >= 0.80;
      std::printf("  [CHURN ASSERT] %s (geo=%d tex=%d hits/f=%.1f >= 1000, hit_rate=%.1f%% >= 80%%, expired=%llu)\n",
                  ok ? "PASS" : "FAIL", int(cfg.churn_geo), int(cfg.churn_tex),
                  ch_hits_pf, ch_hit_rate * 100.0, (unsigned long long)ch_expired);
      if (!ok) res.churn_check_failed = true;
    }
    res.decoder_med_ms = Percentile(dec_ms, 0.50);
    res.decoder_p95_ms = Percentile(dec_ms, 0.95);
    res.recorder_med_ms = Percentile(rec_ms, 0.50);
    res.recorder_p95_ms = Percentile(rec_ms, 0.95);
    const double inv = 1.0 / double(cfg.b_frames);
    res.rec_words_copied = double(words_copied) * inv;
    res.rec_words_ref = double(words_ref) * inv;
    res.dl_runs = double(d1.dl_runs - d0.dl_runs) * inv;
    res.dl_replayed = double(d1.dl_replayed - d0.dl_replayed) * inv;
    res.dl_compiles = double(d1.dl_compiles - d0.dl_compiles) * inv;
    res.dl_clean = double(d1.dl_clean - d0.dl_clean) * inv;
    res.dl_checked = double(d1.dl_checked - d0.dl_checked) * inv;
    res.dl_check_words = double(d1.dl_check_words - d0.dl_check_words) * inv;
    res.dl_packed_runs = double(d1.dl_packed_runs - d0.dl_packed_runs) * inv;
    res.dl_packed_draws = double(d1.dl_packed_draws - d0.dl_packed_draws) * inv;
    res.dl_packed_words_copied = double(d1.dl_packed_words_copied - d0.dl_packed_words_copied) * inv;
    res.dl_plan_regs = double(d1.dl_plan_regs - d0.dl_plan_regs) * inv;
    res.dl_plan_elided = double(d1.dl_plan_elided - d0.dl_plan_elided) * inv;
    res.dl_skip3_fast = double(d1.dl_skip3_fast_runs - d0.dl_skip3_fast_runs) * inv;
    res.wb_per_frame = double(d1.decode_time_writebacks - d0.decode_time_writebacks) * inv;
    res.irq_per_frame = double(d1.decode_time_interrupts - d0.decode_time_interrupts) * inv;
    NormalizeWorkload(res, r0, r1, cfg.b_frames);

    // Dedicated deterministic golden digest pass on a fresh CP + fixed 4-frame warmup
    // (100% independent of --b-warmup / --b-frames).
    ShutdownBenchCommandProcessor(&cp);
    if (!cfg.save_golden.empty() || !cfg.verify_golden.empty()) {
      MockDeko3dState::ResetAll();
      auto gmem = CreateBenchMemory(guest_mem);
      fh1nx::Deko3dGraphicsSystem ggs;
      AttachBenchProvider(&ggs);
      fh1nx::Deko3dCommandProcessor gcp(&ggs, nullptr);
      if (InitBenchCommandProcessor(&gcp, gmem.get(), st.primary_ring_addr, st.primary_ring_bytes,
                                    /*spawn_record_thread=*/false,
                                    arena.initial_regs().data(), arena.initial_regs().size())) {
        MockDeko3dState::SetDigestEnabled(false);
        for (uint32_t f = 0; f < 4; ++f) {
          arena.PrepareFrame(guest_mem, f);
          (void)RunPrimaryFrameIsolated(&gcp, st.primary_start_word, st.primary_end_word);
        }
        MockDeko3dState::SetDigestEnabled(true);
        auto* gdest = GetCommandProcessorDestinos(&gcp);
        for (uint32_t f = 0; f < 4; ++f) {
          arena.PrepareFrame(guest_mem, 100 + f);
          if (cfg.churn_geo) InjectGeometryChurn(gdest, 100 + f);
          if (cfg.churn_tex) InjectTextureChurn(gdest, 100 + f);
          MockDeko3dState::BeginFrame(f == 0);
          (void)RunPrimaryFrameIsolated(&gcp, st.primary_start_word, st.primary_end_word);
          FrameDigest d = MockDeko3dState::GetFrameDigest();
          if (f == 0) res.frame0_ops = std::move(d.ops);
          d.ops.clear();
          res.digests.push_back(std::move(d));
        }
        ShutdownBenchCommandProcessor(&gcp);
      }
    }
  }

  // ---- Pass 2: Real 2-thread split wall-time measurement ----
  if (cfg.run_split_2thread && !cfg.isolated_only) {
    MockDeko3dState::ResetAll();
    MockDeko3dState::SetDigestEnabled(false);
    auto mem = CreateBenchMemory(guest_mem);
    fh1nx::Deko3dGraphicsSystem gs;
    AttachBenchProvider(&gs);
    fh1nx::Deko3dCommandProcessor cp(&gs, nullptr);
    if (InitBenchCommandProcessor(&cp, mem.get(), st.primary_ring_addr, st.primary_ring_bytes,
                                  /*spawn_record_thread=*/true,
                                  arena.initial_regs().data(), arena.initial_regs().size())) {
      for (uint32_t f = 0; f < cfg.b_warmup; ++f) {
        arena.PrepareFrame(guest_mem, f);
        RunPrimaryFrameSplit(&cp, st.primary_start_word, st.primary_end_word);
      }
      std::vector<double> wall_ms;
      wall_ms.reserve(cfg.b_frames);
      for (uint32_t f = 0; f < cfg.b_frames; ++f) {
        arena.PrepareFrame(guest_mem, cfg.b_warmup + f);
        if (cfg.cold_llc) thrasher.Thrash();
        MockDeko3dState::BeginFrame(false);
        const uint64_t t0 = NowNs();
        RunPrimaryFrameSplit(&cp, st.primary_start_word, st.primary_end_word);
        const uint64_t t1 = NowNs();
        wall_ms.push_back(double(t1 - t0) / 1e6);
      }
      res.split_wall_med_ms = Percentile(wall_ms, 0.50);
      res.split_wall_p95_ms = Percentile(wall_ms, 0.95);
      ShutdownBenchCommandProcessor(&cp);
    }
  }

  return res;
}

Calibration ComputeCalibration(const WorkloadResult& b) {
  Calibration c;
  if (b.ran && b.decoder_med_ms > 0) c.dec_scale = SwitchRef::kDecoderMs / b.decoder_med_ms;
  if (b.ran && b.recorder_med_ms > 0) c.rec_scale = SwitchRef::kRecorderMs / b.recorder_med_ms;
  if (b.ran && b.dibujar_us_per_draw > 0) c.dibujar_scale = SwitchRef::kDibujarUs / b.dibujar_us_per_draw;
  for (int s = 0; s < 6; ++s) {
    if (b.ran && b.stage_us[s] > 0) c.stage_scale[s] = SwitchRef::kStagesUs[s] / b.stage_us[s];
  }
  return c;
}

double ExtractJsonDouble(const std::string& text, const std::string& key, double fallback = 0.0) {
  const std::string pat = "\"" + key + "\":";
  const size_t pos = text.find(pat);
  if (pos == std::string::npos) return fallback;
  return std::strtod(text.c_str() + pos + pat.size(), nullptr);
}

bool LoadBaselineJson(const std::string& path, Calibration& cal, double& base_dec, double& base_rec,
                      double& base_dib, double base_stage[6], double& base_a_rec) {
  std::ifstream f(path);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string s = ss.str();
  cal.dec_scale = ExtractJsonDouble(s, "dec_scale", 1.0);
  cal.rec_scale = ExtractJsonDouble(s, "rec_scale", 1.0);
  cal.dibujar_scale = ExtractJsonDouble(s, "dibujar_scale", 1.0);
  for (int i = 0; i < 6; ++i) {
    cal.stage_scale[i] = ExtractJsonDouble(s, "stage_scale_" + std::to_string(i), 1.0);
    base_stage[i] = ExtractJsonDouble(s, "b_stage_us_" + std::to_string(i), 0.0);
  }
  base_dec = ExtractJsonDouble(s, "b_decoder_med_ms", 0.0);
  base_rec = ExtractJsonDouble(s, "b_recorder_med_ms", 0.0);
  base_dib = ExtractJsonDouble(s, "b_dibujar_us", 0.0);
  base_a_rec = ExtractJsonDouble(s, "a_recorder_med_ms", 0.0);
  return true;
}

void WriteJson(const std::string& path, const BenchConfig& cfg, const WorkloadResult& a,
               const WorkloadResult& b, const Calibration& cal) {
  std::ofstream f(path);
  if (!f) {
    std::fprintf(stderr, "error: cannot write json %s\n", path.c_str());
    return;
  }
  auto write_wl = [&](const char* pfx, const WorkloadResult& r, bool trailing_comma) {
    f << "  \"" << pfx << "_ran\": " << (r.ran ? "true" : "false") << ",\n";
    f << "  \"" << pfx << "_frames\": " << r.frames << ",\n";
    f << "  \"" << pfx << "_draws_per_frame\": " << r.draws_per_frame << ",\n";
    f << "  \"" << pfx << "_decoder_med_ms\": " << r.decoder_med_ms << ",\n";
    f << "  \"" << pfx << "_decoder_p95_ms\": " << r.decoder_p95_ms << ",\n";
    f << "  \"" << pfx << "_recorder_med_ms\": " << r.recorder_med_ms << ",\n";
    f << "  \"" << pfx << "_recorder_p95_ms\": " << r.recorder_p95_ms << ",\n";
    f << "  \"" << pfx << "_split_wall_med_ms\": " << r.split_wall_med_ms << ",\n";
    f << "  \"" << pfx << "_dibujar_us\": " << r.dibujar_us_per_draw << ",\n";
    for (int i = 0; i < 6; ++i) {
      f << "  \"" << pfx << "_stage_us_" << i << "\": " << r.stage_us[i] << ",\n";
    }
    f << "  \"" << pfx << "_outside_dibujar_ms\": " << r.outside_dibujar_ms << ",\n";
    f << "  \"" << pfx << "_tex_reuse_pct\": " << r.tex_reuse_pct << ",\n";
    f << "  \"" << pfx << "_geo_mb_hashed\": " << r.geo_mb_hashed << ",\n";
    f << "  \"" << pfx << "_geo_stable_skips\": " << r.geo_stable_skips << ",\n";
    f << "  \"" << pfx << "_copies_3d\": " << r.copies_3d << ",\n";
    f << "  \"" << pfx << "_clears\": " << r.clears << ",\n";
    f << "  \"" << pfx << "_barriers\": " << r.barriers << ",\n";
    f << "  \"" << pfx << "_partial_submits\": " << r.partial_submits << ",\n";
    f << "  \"" << pfx << "_direct_cube_resolves\": " << r.direct_cube_resolves << ",\n";
    f << "  \"" << pfx << "_direct_cube_mips\": " << r.direct_cube_mips << ",\n";
    f << "  \"" << pfx << "_cube_pingpongs\": " << r.cube_pingpongs << ",\n";
    f << "  \"" << pfx << "_cmdbuf_kb\": " << r.cmdbuf_kb << ",\n";
    f << "  \"" << pfx << "_dk_calls_total\": " << r.dk_calls_total << ",\n";
    f << "  \"" << pfx << "_add_mem_calls\": " << r.add_mem_calls << ",\n";
    f << "  \"" << pfx << "_flush_cache_calls\": " << r.flush_cache_calls << ",\n";
    f << "  \"" << pfx << "_flush_cache_kb\": " << r.flush_cache_kb << ",\n";
    f << "  \"" << pfx << "_rec_words_copied\": " << r.rec_words_copied << ",\n";
    f << "  \"" << pfx << "_rec_words_ref\": " << r.rec_words_ref << ",\n";
    f << "  \"" << pfx << "_dl_runs\": " << r.dl_runs << ",\n";
    f << "  \"" << pfx << "_dl_replayed\": " << r.dl_replayed << ",\n";
    f << "  \"" << pfx << "_dl_clean\": " << r.dl_clean << ",\n";
    f << "  \"" << pfx << "_dl_checked\": " << r.dl_checked << ",\n";
    f << "  \"" << pfx << "_dl_check_words\": " << r.dl_check_words << ",\n";
    f << "  \"" << pfx << "_dl_packed_runs\": " << r.dl_packed_runs << ",\n";
    f << "  \"" << pfx << "_dl_packed_draws\": " << r.dl_packed_draws << ",\n";
    f << "  \"" << pfx << "_dl_packed_words_copied\": " << r.dl_packed_words_copied << ",\n";
    f << "  \"" << pfx << "_dl_plan_regs\": " << r.dl_plan_regs << ",\n";
    f << "  \"" << pfx << "_dl_plan_elided\": " << r.dl_plan_elided << ",\n";
    f << "  \"" << pfx << "_dl_skip3_fast\": " << r.dl_skip3_fast << ",\n";
    f << "  \"" << pfx << "_copia_epoca_deltas\": " << r.copia_epoca_deltas << ",\n";
    f << "  \"" << pfx << "_switch_est_decoder_ms\": " << (r.decoder_med_ms * cal.dec_scale) << ",\n";
    f << "  \"" << pfx << "_switch_est_recorder_ms\": " << (r.recorder_med_ms * cal.rec_scale) << ",\n";
    f << "  \"" << pfx << "_switch_est_dibujar_us\": " << (r.dibujar_us_per_draw * cal.dibujar_scale)
      << (trailing_comma ? ",\n" : "\n");
  };
  f << std::fixed << std::setprecision(4);
  f << "{\n";
  f << "  \"cold_llc\": " << (cfg.cold_llc ? "true" : "false") << ",\n";
  f << "  \"gpu_d3d_list_compile\": " << cfg.d3d_list_compile << ",\n";
  f << "  \"dec_scale\": " << cal.dec_scale << ",\n";
  f << "  \"rec_scale\": " << cal.rec_scale << ",\n";
  f << "  \"dibujar_scale\": " << cal.dibujar_scale << ",\n";
  for (int i = 0; i < 6; ++i) {
    f << "  \"stage_scale_" << i << "\": " << cal.stage_scale[i] << ",\n";
  }
  write_wl("a", a, true);
  write_wl("b", b, false);
  f << "}\n";
}

void PrintReport(const char* name, const WorkloadResult& r, const Calibration& cal, bool has_decoder) {
  static constexpr const char* kStageNames[6] = {"setup", "textures", "state", "vertices", "indices", "const+draw"};
  std::printf("\n=== %s (%u frames, %.1f draws/frame) ===\n", name, r.frames, r.draws_per_frame);
  if (has_decoder) {
    std::printf("  Decoder (isolated):  med %.3f ms | p95 %.3f ms | Switch est %.2f ms (ref 25.70)\n",
                r.decoder_med_ms, r.decoder_p95_ms, r.decoder_med_ms * cal.dec_scale);
  }
  std::printf("  Recorder (isolated): med %.3f ms | p95 %.3f ms | Switch est %.2f ms%s\n",
              r.recorder_med_ms, r.recorder_p95_ms, r.recorder_med_ms * cal.rec_scale,
              has_decoder ? " (ref 36.30)" : "");
  if (r.split_wall_med_ms > 0) {
    std::printf("  Split 2-thread wall: med %.3f ms | p95 %.3f ms\n", r.split_wall_med_ms, r.split_wall_p95_ms);
  }
  std::printf("  RenderDk::Dibujar:   %.3f us/draw (Switch est %.2f us/draw, ref 6.02) | outside: %.3f ms/frame\n",
              r.dibujar_us_per_draw, r.dibujar_us_per_draw * cal.dibujar_scale, r.outside_dibujar_ms);
  std::printf("  6-stage breakdown:  ");
  for (int s = 0; s < 6; ++s) {
    std::printf(" %s=%.3fus(est %.2f)", kStageNames[s], r.stage_us[s], r.stage_us[s] * cal.stage_scale[s]);
  }
  std::printf("\n");
  std::printf("  Counters/frame:      dkCmdBuf=%.0f, cmdbuf=%.1f KB, cbAddMem=%.1f, flush=%.1f (%.1f KB), push=%.1f KB\n",
              r.dk_calls_total, r.cmdbuf_kb, r.add_mem_calls, r.flush_cache_calls, r.flush_cache_kb, r.push_const_kb);
  std::printf("  Render/frame:        copies3d=%.1f, clears=%.1f, barriers=%.1f, partial_submits=%.1f, "
              "copia_epoca+=%.1f, tex_reuse=%.1f%%\n"
              "  Direct cube/frame:   resolves=%.1f, mip_direct=%.1f, pingpongs=%.1f\n",
              r.copies_3d, r.clears, r.barriers, r.partial_submits, r.copia_epoca_deltas, r.tex_reuse_pct,
              r.direct_cube_resolves, r.direct_cube_mips, r.cube_pingpongs);
  std::printf("  Geometry/frame:      hashed=%.2f MB, stable_skips=%.0f\n", r.geo_mb_hashed, r.geo_stable_skips);
  if (has_decoder) {
    std::printf("  RecordBatch/frame:   copied=%.0f words, kRecordRef=%.0f words\n",
                r.rec_words_copied, r.rec_words_ref);
    std::printf("  DL-2.1/frame:        runs=%.0f, replayed=%.0f, compiles=%.2f, clean=%.0f, checked=%.0f (%.0f w), "
                "packed=%.0f (%0.f draws, %.0f w), skip3_fast=%.0f, plan_regs=%.0f (elided %.0f)\n",
                r.dl_runs, r.dl_replayed, r.dl_compiles, r.dl_clean, r.dl_checked, r.dl_check_words,
                r.dl_packed_runs, r.dl_packed_draws, r.dl_packed_words_copied, r.dl_skip3_fast,
                r.dl_plan_regs, r.dl_plan_elided);
    std::printf("  Callbacks/frame:     scratch_wb=%.1f, interrupts=%.1f\n", r.wb_per_frame, r.irq_per_frame);
  }
}

void PrintUsage(const char* argv0) {
  std::printf("Usage: %s [options]\n"
              "  --workload all|a|b\n"
              "  --frames-dir <dir>   --frames <N>   --passes <N>\n"
              "  --fuzz <seed>        workload A with random state between its draws (golden files are per seed)\n"
              "  --shader-dir <dir>\n"
              "  --b-warmup <N>       --b-frames <N>\n"
              "  --cold-llc           (thrash 8 MiB LLC between frames)\n"
              "  --churn-geo          (simulate per-frame evictions/mutations/syncs in Workload B)\n"
              "  --churn-tex          (simulate per-frame resolved swaps & unrelated texture churn)\n"
              "  --compiled-chunks    (force fh1_dk_compiled_chunks=true)\n"
              "  --isolated-only      (skip 2-thread split pass)\n"
              "  --digest-during-timing\n"
              "  --pin-core <c0>[,<c1>]\n"
              "  --gpu-d3d-list-compile <0|1|2>\n"
              "  --save-golden <file> --verify-golden <file>\n"
              "  --self-test-verifier\n"
              "  --json <file>        --compare <baseline.json>\n"
              "  --verbose\n",
              argv0);
}

}  // namespace

int main(int argc, char** argv) {
  BenchConfig cfg;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing arg for %s\n", a.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--workload") cfg.workload = next();
    else if (a == "--frames-dir") cfg.frames_dir = next();
    else if (a == "--shader-dir") cfg.shader_dir = next();
    else if (a == "--frames") cfg.a_frames = uint32_t(std::stoul(next()));
    else if (a == "--passes") cfg.a_passes = uint32_t(std::stoul(next()));
    else if (a == "--b-warmup") cfg.b_warmup = uint32_t(std::stoul(next()));
    else if (a == "--b-frames") cfg.b_frames = uint32_t(std::stoul(next()));
    else if (a == "--cold-llc") cfg.cold_llc = true;
    else if (a == "--churn-geo") cfg.churn_geo = true;
    else if (a == "--churn-tex") cfg.churn_tex = true;
    else if (a == "--compiled-chunks") {
      cfg.compiled_chunks = true;
      cfg.cvar_overrides.emplace_back("fh1_dk_compiled_chunks", "true");
    }
    else if (a == "--isolated-only") cfg.isolated_only = true;
    else if (a == "--fuzz") fh1::replay::Anillo::semilla = uint32_t(std::stoul(next()));
    else if (a == "--digest-during-timing") cfg.digest_during_timing = true;
    else if (a == "--cvar") {
      const std::string kv = next();
      const size_t eq = kv.find('=');
      if (eq != std::string::npos) {
        cfg.cvar_overrides.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
      }
    }
    else if (a == "--self-test-verifier") cfg.self_test_verifier = true;
    else if (a == "--gpu-d3d-list-compile") cfg.d3d_list_compile = std::stoi(next());
    else if (a == "--save-golden") cfg.save_golden = next();
    else if (a == "--verify-golden") cfg.verify_golden = next();
    else if (a == "--json") cfg.json_out = next();
    else if (a == "--compare") cfg.compare_json = next();
    else if (a == "--verbose") cfg.verbose = true;
    else if (a == "--pin-core") {
      const std::string v = next();
      const size_t comma = v.find(',');
      cfg.pin_core0 = std::stoi(v.substr(0, comma));
      if (comma != std::string::npos) cfg.pin_core1 = std::stoi(v.substr(comma + 1));
    } else if (a == "-h" || a == "--help") {
      PrintUsage(argv[0]);
      return 0;
    } else {
      std::fprintf(stderr, "unknown option: %s\n", a.c_str());
      PrintUsage(argv[0]);
      return 2;
    }
  }

  PinCurrentThread(cfg.pin_core0);
  SetLogVerbose(cfg.verbose);
  SetShaderDir(cfg.shader_dir);
  ConfigureProductionCvars(cfg);

  // Load real GLSL package + FH1 shader library.
  fh1::deko::PaqueteGlsl paquete;
  std::string motivo;
  if (!paquete.Cargar(std::filesystem::path(cfg.shader_dir) / "deko3d_glsl.bin", motivo)) {
    std::fprintf(stderr, "error: GLSL package load failed: %s\n", motivo.c_str());
    return 1;
  }
  fh1::nativo::ShadersNativos shaders;
  if (!shaders.Cargar(std::filesystem::path(cfg.shader_dir) / "fh1_shaders.nfsspv")) {
    std::fprintf(stderr, "error: shader library fh1_shaders.nfsspv load failed\n");
    return 1;
  }
  std::printf("FH1-nx GPU Pipeline Bench (Milestone 0) | shaders=%zu | cold_llc=%s | compile=%d | core=%d\n",
              paquete.entradas().size(), cfg.cold_llc ? "ON" : "off", cfg.d3d_list_compile, cfg.pin_core0);

  // Load real consecutive gameplay captures (.fh1frame).
  std::vector<fh1::replay::Volcado> frames;
  frames.reserve(cfg.a_frames);
  for (uint32_t i = 0; i < cfg.a_frames; ++i) {
    const std::string path = cfg.frames_dir + "/anillo1_frame_" + std::to_string(cfg.a_start_frame + i) + ".fh1frame";
    fh1::replay::Volcado v;
    if (!v.Cargar(path, motivo)) {
      std::fprintf(stderr, "error: %s\n", motivo.c_str());
      return 1;
    }
    frames.push_back(std::move(v));
  }
  std::printf("Loaded %zu real gameplay frames (%u..%u) from %s\n", frames.size(), cfg.a_start_frame,
              cfg.a_start_frame + uint32_t(frames.size()) - 1, cfg.frames_dir.c_str());

  // Allocate 512 MiB physical guest memory arena.
  auto* guest_mem = static_cast<uint8_t*>(std::aligned_alloc(4096, kGuestMemoryBytes));
  if (!guest_mem) {
    std::fprintf(stderr, "error: failed to allocate 512 MB guest memory\n");
    return 1;
  }
  std::memset(guest_mem, 0, kGuestMemoryBytes);

  if (cfg.self_test_verifier) {
    const bool ok = RunSelfTestVerifier(cfg, paquete, shaders, frames[0], guest_mem);
    std::free(guest_mem);
    return ok ? 0 : 1;
  }

  ColdLlcThrasher thrasher;
  if (cfg.cold_llc) thrasher.Init();

  WorkloadResult res_a, res_b;
  if (cfg.workload == "all" || cfg.workload == "a") {
    res_a = RunWorkloadA(cfg, paquete, shaders, frames, guest_mem, thrasher);
  }
  if (cfg.workload == "all" || cfg.workload == "b") {
    res_b = RunWorkloadB(cfg, frames[0], guest_mem, thrasher);
  }

  Calibration cal;
  double base_dec = 0, base_rec = 0, base_dib = 0, base_stage[6] = {}, base_a_rec = 0;
  const bool comparing = !cfg.compare_json.empty() &&
                         LoadBaselineJson(cfg.compare_json, cal, base_dec, base_rec, base_dib, base_stage, base_a_rec);
  if (!comparing) {
    cal = ComputeCalibration(res_b);
  }

  if (res_a.ran) PrintReport("Workload A — 12-Frame Real .fh1frame Replay", res_a, cal, false);
  if (res_b.ran) PrintReport("Workload B — Heavy-Race 3-Tile + DL-2.1 End-to-End", res_b, cal, true);

  if (comparing && res_b.ran) {
    std::printf("\n=== Comparison vs Baseline (%s) ===\n", cfg.compare_json.c_str());
    if (base_dec > 0) {
      std::printf("  Decoder:   %.3f -> %.3f ms (%.2fx) | Switch est: %.2f -> %.2f ms\n",
                  base_dec, res_b.decoder_med_ms, base_dec / std::max(1e-9, res_b.decoder_med_ms),
                  base_dec * cal.dec_scale, res_b.decoder_med_ms * cal.dec_scale);
    }
    if (base_rec > 0) {
      std::printf("  Recorder:  %.3f -> %.3f ms (%.2fx) | Switch est: %.2f -> %.2f ms\n",
                  base_rec, res_b.recorder_med_ms, base_rec / std::max(1e-9, res_b.recorder_med_ms),
                  base_rec * cal.rec_scale, res_b.recorder_med_ms * cal.rec_scale);
    }
    if (base_dib > 0) {
      std::printf("  Dibujar:   %.3f -> %.3f us/draw (%.2fx) | Switch est: %.2f -> %.2f us/draw\n",
                  base_dib, res_b.dibujar_us_per_draw, base_dib / std::max(1e-9, res_b.dibujar_us_per_draw),
                  base_dib * cal.dibujar_scale, res_b.dibujar_us_per_draw * cal.dibujar_scale);
    }
  }

  if (!cfg.json_out.empty()) {
    WriteJson(cfg.json_out, cfg, res_a, res_b, cal);
    std::printf("\nWrote JSON report: %s\n", cfg.json_out.c_str());
  }

  int exit_code = res_b.churn_check_failed ? 1 : 0;
  if (!cfg.save_golden.empty()) {
    if (SaveGolden(cfg.save_golden, res_a, res_b)) {
      std::printf("Saved golden digests: %s (A=%zu frames, B=%zu frames)\n",
                  cfg.save_golden.c_str(), res_a.digests.size(), res_b.digests.size());
    } else {
      std::fprintf(stderr, "error: failed to save golden %s\n", cfg.save_golden.c_str());
      exit_code = 1;
    }
  }
  if (!cfg.verify_golden.empty()) {
    GoldenFile gf;
    if (!LoadGolden(cfg.verify_golden, gf)) {
      std::fprintf(stderr, "error: failed to load golden %s\n", cfg.verify_golden.c_str());
      exit_code = 1;
    } else if (VerifyGolden(gf, res_a, res_b)) {
      std::printf("GOLDEN VERIFY PASS: 0 mismatches across %zu frames\n", gf.entries.size());
    } else {
      std::printf("GOLDEN VERIFY FAIL\n");
      exit_code = 1;
    }
  }

  std::free(guest_mem);
  return exit_code;
}
