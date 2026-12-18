// FH1-nx host LSFG shader cache preparer (GPL-3.0-or-later, using vendored lsfg-deko3d + SPIRV-Cross + host uam).
// Prepares sdmc:/config/lsfg/Cache/Deko3D/{Performance,Quality} from the user's own Lossless.dll
// and verifies the output with lsfg::cache::read + validate + backend::accept/describe/bind.

#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/layout.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/common/cache_format.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/dksh.hpp>
#include <lsfg/common/error.hpp>
#include <lsfg/common/image_graph.hpp>
#include <lsfg/common/pe_resources.hpp>
#include <lsfg/common/sha256.hpp>
#include <lsfg/common/shader_set.hpp>
#include <lsfg/common/spirv_module.hpp>

#include <spirv_glsl.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> ReadFile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) {
    throw std::runtime_error("cannot open " + p.string());
  }
  const auto sz = f.tellg();
  f.seekg(0);
  std::vector<uint8_t> out(static_cast<size_t>(sz));
  if (sz > 0 && !f.read(reinterpret_cast<char*>(out.data()), sz)) {
    throw std::runtime_error("failed reading " + p.string());
  }
  return out;
}

std::vector<uint8_t> CompileGlslWithUam(const std::string& uam_path, const std::string& glsl, const std::string& tag) {
  const fs::path tmp_dir = fs::temp_directory_path() / "fh1_lsfg_prep";
  fs::create_directories(tmp_dir);
  const fs::path in_path = tmp_dir / (tag + ".comp");
  const fs::path out_path = tmp_dir / (tag + ".dksh");
  const fs::path log_path = tmp_dir / (tag + ".log");
  {
    std::ofstream out(in_path, std::ios::binary);
    out.write(glsl.data(), static_cast<std::streamsize>(glsl.size()));
  }
  const std::string cmd = "\"" + uam_path + "\" -s comp -o \"" + out_path.string() + "\" \"" + in_path.string() +
                          "\" >\"" + log_path.string() + "\" 2>&1";
  const int rc = std::system(cmd.c_str());
  if (rc != 0 || !fs::exists(out_path)) {
    std::string err;
    if (fs::exists(log_path)) {
      auto b = ReadFile(log_path);
      err.assign(reinterpret_cast<const char*>(b.data()), b.size());
    }
    throw std::runtime_error("uam failed for " + tag + " (rc=" + std::to_string(rc) + "):\n" + err);
  }
  auto bytes = ReadFile(out_path);
  std::error_code ec;
  fs::remove(in_path, ec);
  fs::remove(out_path, ec);
  fs::remove(log_path, ec);
  return bytes;
}

bool PrepareMode(const std::vector<uint8_t>& dll_bytes, const std::vector<lsfg::pe::Resource>& resources,
                 const lsfg::shaders::ShaderSet& shader_set, const std::string& uam_path, bool performance,
                 const fs::path& out_dir) {
  using namespace lsfg;
  const char* label = performance ? "Performance" : "Quality";

  graph::Config cfg{};
  cfg.performance = performance;
  cfg.hdr = false;
  cfg.generated_frames = 1;
  cfg.flow_numerator = 1;
  cfg.flow_denominator = 4;

  cache::Contents contents{};
  cache::initialize(contents.header);
  contents.header.dll_hash = sha256(dll_bytes);
  contents.header.dll_size = dll_bytes.size();
  contents.header.shader_first_resource_id = shader_set.first_resource_id;
  contents.header.shader_block_size = shader_set.block_size;
  contents.header.shader_precision = static_cast<uint32_t>(cache::Precision::high);

  if (const auto c = graph::build(cfg, contents.graph); !succeeded(c)) {
    std::cerr << "[" << label << "] graph::build failed: " << error_name(c) << "\n";
    return false;
  }
  cache::describe(contents.header, contents.graph);

  std::vector<shaders::ModuleRequest> requests;
  if (const auto c = shaders::required_modules(shader_set, shaders::Precision::high, performance, requests);
      !succeeded(c)) {
    std::cerr << "[" << label << "] required_modules failed: " << error_name(c) << "\n";
    return false;
  }

  std::unordered_map<uint32_t, const pe::Resource*> res_by_id;
  for (const auto& r : resources) {
    if (r.type == pe::resource_type_rcdata) {
      res_by_id[r.id] = &r;
    }
  }

  std::vector<std::vector<uint8_t>> dksh_storage;
  dksh_storage.reserve(requests.size());
  contents.passes.reserve(requests.size());

  uint32_t max_gprs = 0;
  uint32_t max_scratch = 0;

  for (size_t idx = 0; idx < requests.size(); ++idx) {
    const auto& req = requests[idx];
    auto it = res_by_id.find(req.resource_id);
    if (it == res_by_id.end()) {
      std::cerr << "[" << label << "] missing resource_id " << req.resource_id << "\n";
      return false;
    }
    const auto spv_span = pe::resource_data(dll_bytes, *it->second);
    if (spv_span.size() % 4 != 0) {
      std::cerr << "[" << label << "] misaligned SPIR-V for " << req.name << "\n";
      return false;
    }
    std::vector<uint32_t> words(spv_span.size() / 4);
    std::memcpy(words.data(), spv_span.data(), spv_span.size());

    spirv::PatchSummary patch{};
    if (const auto c = spirv::patch_storage_image_format(words, spirv::ImageFormat::rgba8, patch); !succeeded(c)) {
      std::cerr << "[" << label << "] patch_storage_image_format failed for " << req.name << ": " << error_name(c)
                << "\n";
      return false;
    }

    spirv::Inventory inv{};
    if (const auto c = spirv::inspect(words, inv); !succeeded(c)) {
      std::cerr << "[" << label << "] spirv::inspect failed for " << req.name << ": " << error_name(c) << "\n";
      return false;
    }
    const auto counts = spirv::count_descriptors(inv);

    // Translate SPIR-V -> OpenGL GLSL 450 via SPIRV-Cross
    spirv_cross::CompilerGLSL compiler(words.data(), words.size());
    spirv_cross::CompilerGLSL::Options opts;
    opts.version = 450;
    opts.es = false;
    opts.vulkan_semantics = false;
    opts.separate_shader_objects = false;
    compiler.set_common_options(opts);

    // Record original SPIR-V bindings before combining image+sampler.
    const auto res = compiler.get_shader_resources();
    std::unordered_map<uint32_t, uint32_t> orig_binding;
    auto record_orig = [&](const spirv_cross::SmallVector<spirv_cross::Resource>& vec) {
      for (const auto& r : vec) {
        orig_binding[uint32_t(r.id)] = compiler.get_decoration(r.id, spv::DecorationBinding);
      }
    };
    record_orig(res.uniform_buffers);
    record_orig(res.separate_images);
    record_orig(res.separate_samplers);
    record_orig(res.storage_images);

    const spirv_cross::VariableID dummy_sampler = compiler.build_dummy_sampler_for_combined_images();
    compiler.build_combined_image_samplers();

    std::vector<cache::SlotEntry> slots;

    // 1. Uniform buffers -> contiguous slots 0..N-1
    std::vector<spirv_cross::Resource> ubos(res.uniform_buffers.begin(), res.uniform_buffers.end());
    std::sort(ubos.begin(), ubos.end(),
              [&](const auto& a, const auto& b) { return orig_binding[uint32_t(a.id)] < orig_binding[uint32_t(b.id)]; });
    uint32_t ubo_slot = 0;
    for (const auto& r : ubos) {
      const uint32_t b = orig_binding[uint32_t(r.id)];
      compiler.unset_decoration(r.id, spv::DecorationDescriptorSet);
      compiler.set_decoration(r.id, spv::DecorationBinding, ubo_slot);
      slots.push_back(cache::SlotEntry{
          .kind = static_cast<uint8_t>(cache::SlotKind::uniform_buffer),
          .slot = static_cast<uint8_t>(ubo_slot),
          .ordinal = static_cast<uint8_t>(b - shaders::binding_base_uniform_buffer),
          .sampler_ordinal = 0,
      });
      ++ubo_slot;
    }

    // 2. Combined image samplers -> contiguous texture slots 0..M-1
    auto combined = compiler.get_combined_image_samplers();
    uint32_t tex_slot = 0;
    for (const auto& cis : combined) {
      const uint32_t img_b = orig_binding.at(uint32_t(cis.image_id));
      const bool is_dummy = (dummy_sampler != 0 && cis.sampler_id == dummy_sampler);
      const uint8_t samp_ord =
          is_dummy ? cache::introduced_sampler
                   : static_cast<uint8_t>(orig_binding.at(uint32_t(cis.sampler_id)) - shaders::binding_base_sampler);
      compiler.unset_decoration(cis.combined_id, spv::DecorationDescriptorSet);
      compiler.set_decoration(cis.combined_id, spv::DecorationBinding, tex_slot);
      slots.push_back(cache::SlotEntry{
          .kind = static_cast<uint8_t>(cache::SlotKind::texture),
          .slot = static_cast<uint8_t>(tex_slot),
          .ordinal = static_cast<uint8_t>(img_b - shaders::binding_base_image),
          .sampler_ordinal = samp_ord,
      });
      ++tex_slot;
    }

    // 3. Storage images -> contiguous image slots 0..K-1
    std::vector<spirv_cross::Resource> imgs(res.storage_images.begin(), res.storage_images.end());
    std::sort(imgs.begin(), imgs.end(),
              [&](const auto& a, const auto& b) { return orig_binding[uint32_t(a.id)] < orig_binding[uint32_t(b.id)]; });
    uint32_t img_slot = 0;
    for (const auto& r : imgs) {
      const uint32_t b = orig_binding[uint32_t(r.id)];
      compiler.unset_decoration(r.id, spv::DecorationDescriptorSet);
      compiler.set_decoration(r.id, spv::DecorationBinding, img_slot);
      slots.push_back(cache::SlotEntry{
          .kind = static_cast<uint8_t>(cache::SlotKind::storage_image),
          .slot = static_cast<uint8_t>(img_slot),
          .ordinal = static_cast<uint8_t>(b - shaders::binding_base_storage_image),
          .sampler_ordinal = 0,
      });
      ++img_slot;
    }

    const std::string glsl = compiler.compile();
    const std::string tag = std::string(label) + "_" + std::to_string(idx) + "_" + std::string(req.name);
    auto dksh_bytes = CompileGlslWithUam(uam_path, glsl, tag);

    dksh::ComputeProgram prog{};
    if (const auto c = dksh::validate(dksh_bytes, prog); !succeeded(c)) {
      std::cerr << "[" << label << "] dksh::validate failed for " << req.name << ": " << error_name(c) << "\n";
      return false;
    }
    max_gprs = std::max(max_gprs, prog.gprs);
    max_scratch = std::max(max_scratch, prog.per_warp_scratch_bytes);

    cache::PassEntry entry{};
    entry.resource_id = req.resource_id;
    entry.block_index = req.block_index;
    entry.dksh_size = static_cast<uint32_t>(dksh_bytes.size());
    entry.scratch_memory_bytes = prog.per_warp_scratch_bytes;
    entry.dksh_hash = sha256(dksh_bytes);
    entry.workgroup_x = static_cast<uint16_t>(inv.local_size_x);
    entry.workgroup_y = static_cast<uint16_t>(inv.local_size_y);
    entry.workgroup_z = static_cast<uint16_t>(inv.local_size_z);
    entry.image_count = counts.separate_images;
    entry.storage_image_count = counts.storage_images;
    entry.sampler_count = counts.samplers;
    entry.uniform_buffer_count = counts.uniform_buffers;
    entry.texture_slot_count = tex_slot;
    entry.slot_count = static_cast<uint32_t>(slots.size());
    entry.register_count = prog.gprs;
    entry.shared_memory_bytes = prog.shared_memory_bytes;

    dksh_storage.push_back(std::move(dksh_bytes));
    contents.passes.push_back(cache::PassInput{
        .entry = entry,
        .slots = std::move(slots),
        .dksh = dksh_storage.back(),
    });
  }

  fs::create_directories(out_dir);
  if (const auto c = cache::write(out_dir.string(), contents); !succeeded(c)) {
    std::cerr << "[" << label << "] cache::write failed: " << error_name(c) << "\n";
    return false;
  }

  // Exact Switch runtime verification (same sequence as fh1_dk_lsfg.cpp FrameGen constructor!)
  cache::Loaded loaded{};
  if (const auto c = cache::read(out_dir.string(), loaded); !succeeded(c)) {
    std::cerr << "[" << label << "] VERIFY cache::read failed: " << error_name(c) << "\n";
    return false;
  }
  {
    std::vector<cache::PassEntry> passes;
    std::vector<cache::SlotEntry> slots;
    for (const auto& p : loaded.passes) {
      auto e = p.entry;
      e.slot_first = static_cast<uint32_t>(slots.size());
      passes.push_back(e);
      slots.insert(slots.end(), p.slots.begin(), p.slots.end());
    }
    if (const auto c = cache::validate(loaded.header, passes, slots, loaded.graph); !succeeded(c)) {
      std::cerr << "[" << label << "] VERIFY cache::validate failed: " << error_name(c) << "\n";
      return false;
    }
  }
  backend::Schedule sched{};
  if (const auto c = backend::schedule(loaded.graph, sched); !succeeded(c)) {
    std::cerr << "[" << label << "] VERIFY backend::schedule failed: " << error_name(c) << "\n";
    return false;
  }
  backend::Request req720{
      .config = cfg,
      .precision = cache::Precision::high,
      .output = {1280, 720},
      .memory_budget_bytes = 128ull * 1024 * 1024,
  };
  backend::Plan plan{};
  backend::Rejection why{};
  if (!backend::accept(loaded, req720, plan, why)) {
    std::cerr << "[" << label << "] VERIFY backend::accept(1280x720) rejected: " << why.reason << "\n";
    return false;
  }
  backend::DescriptorLayout layout{};
  if (const auto c = backend::describe(loaded.graph, layout); !succeeded(c)) {
    std::cerr << "[" << label << "] VERIFY backend::describe failed: " << error_name(c) << "\n";
    return false;
  }
  for (uint32_t d = 0; d < loaded.graph.dispatches.size(); ++d) {
    for (uint32_t phase = 0; phase < loaded.graph.dispatches[d].variant_count; ++phase) {
      backend::DispatchBinding binding{};
      if (const auto c = backend::bind(loaded, plan, layout, d, phase, binding); !succeeded(c)) {
        std::cerr << "[" << label << "] VERIFY backend::bind(d=" << d << ", phase=" << phase
                  << ") failed: " << error_name(c) << "\n";
        return false;
      }
    }
  }
  if (max_scratch > (64u << 10)) {
    std::cerr << "[" << label << "] VERIFY max_scratch " << max_scratch << " exceeds 64 KiB Switch queue limit!\n";
    return false;
  }

  std::cout << "[" << label << "] OK: " << loaded.passes.size() << " shaders, " << loaded.graph.dispatches.size()
            << " dispatches, cycle=" << sched.cycle << ", max_gprs=" << max_gprs << ", max_scratch=" << max_scratch
            << " B -> " << out_dir << "\n";
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 4) {
    std::cerr << "Usage: lsfg_prepare_host <uam> <Lossless.dll> <out_Cache_Deko3D_dir>\n";
    return 1;
  }
  try {
    const std::string uam_path = argv[1];
    const fs::path dll_path = argv[2];
    const fs::path out_root = argv[3];

    const auto dll_bytes = ReadFile(dll_path);
    lsfg::pe::ResourceTable rtable{};
    if (const auto c = lsfg::pe::enumerate_resources(dll_bytes, rtable); !lsfg::succeeded(c)) {
      std::cerr << "pe::enumerate_resources failed: " << lsfg::error_name(c) << "\n";
      return 1;
    }
    const auto& resources = rtable.resources;
    lsfg::shaders::ShaderSet shader_set{};
    if (const auto c = lsfg::shaders::identify(dll_bytes, resources, shader_set); !lsfg::succeeded(c)) {
      std::cerr << "shaders::identify failed: " << lsfg::error_name(c) << "\n";
      return 1;
    }
    std::cout << "Lossless.dll verified (" << dll_bytes.size() << " bytes): first_res=" << shader_set.first_resource_id
              << ", block_size=" << shader_set.block_size << ", low_block=" << shader_set.low_precision_block
              << ", high_block=" << shader_set.high_precision_block << "\n";

    const bool ok_perf = PrepareMode(dll_bytes, resources, shader_set, uam_path, true, out_root / "Performance");
    const bool ok_qual = PrepareMode(dll_bytes, resources, shader_set, uam_path, false, out_root / "Quality");
    return (ok_perf && ok_qual) ? 0 : 1;
  } catch (const std::exception& e) {
    std::cerr << "ERROR: " << e.what() << "\n";
    return 1;
  }
}
