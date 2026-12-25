// FH1-nx: On-console immersive camera archive builder and overlay mounter.
// Uses Pinyon Shift's camera layers (BSD-3-Clause) and OverlayDevice so hash hooks accept the
// replaced archive/manifest. When fh1_immersive_camera is false nothing is mounted, read or written.

#include "fh1_camara_inmersiva.h"

#include "fh1_camara_core.h"
#include "fh1_tu4_addresses.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/devices/pack_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/runtime.h>

#include "mod/mod_host.h"
#include "mod/overlay_device.h"
#include "pinyon_shift_runtime_hooks.h"
#include "ui/hostui/fh1_archive.h"

REXCVAR_DEFINE_BOOL(fh1_immersive_camera, false, "FH1",
                    "Append Pinyon Shift's immersive camera layers (G-force, lean, shake, head sway) "
                    "by rebuilding CameraPhysics.xml into an overlay archive once (requires restart)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DECLARE(bool, asset_pack);

namespace fh1nx::camara {
namespace {

constexpr const char* kGameMount = "\\Device\\Harddisk0\\Partition1";
constexpr const char* kUpdateMount = "\\Device\\Harddisk0\\PartitionUpdate";
constexpr size_t kMaxXmlMemberSize = 16u * 1024u * 1024u;
constexpr size_t kMaxBaseArchiveSize = 8u * 1024u * 1024u;
constexpr size_t kMaxManifestSize = 4u * 1024u * 1024u;

bool ReadDeviceFile(rex::filesystem::Device& device, std::string_view guest_path, size_t max_bytes,
                    std::vector<uint8_t>& out, std::string& error) {
  rex::filesystem::Entry* entry = device.ResolvePath(guest_path);
  if (!entry || (entry->attributes() & rex::filesystem::kFileAttributeDirectory)) {
    error = "missing file in game data: " + std::string(guest_path);
    return false;
  }
  if (entry->size() > max_bytes) {
    error = "file too large: " + std::string(guest_path);
    return false;
  }
  using rex::X_STATUS;
  rex::filesystem::File* file = nullptr;
  const X_STATUS open_status = entry->Open(rex::filesystem::FileAccess::kFileReadData, &file);
  if (open_status != X_STATUS_SUCCESS || !file) {
    error = "cannot open file in game data: " + std::string(guest_path);
    return false;
  }
  out.resize(entry->size());
  size_t total_read = 0;
  while (total_read < out.size()) {
    size_t chunk_read = 0;
    const X_STATUS read_status = file->ReadSync(
        std::span<uint8_t>(out.data() + total_read, out.size() - total_read), total_read,
        &chunk_read);
    if (read_status != X_STATUS_SUCCESS || chunk_read == 0) {
      file->Destroy();
      out.clear();
      error = "read failed for game data: " + std::string(guest_path);
      return false;
    }
    total_read += chunk_read;
  }
  file->Destroy();
  return true;
}

std::optional<std::string> ReadTextFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return text;
}

bool WriteFileAtomic(const std::filesystem::path& final_path, std::span<const uint8_t> data,
                     std::string& error) {
  std::error_code ec;
  std::filesystem::create_directories(final_path.parent_path(), ec);
  if (ec) {
    error = "cannot create directory " + rex::path_to_utf8(final_path.parent_path()) + ": " +
            ec.message();
    return false;
  }
  std::filesystem::path part_path = final_path;
  part_path += ".part";
  {
    std::ofstream out(part_path, std::ios::binary | std::ios::trunc);
    if (!out) {
      error = "cannot open temp file " + rex::path_to_utf8(part_path);
      return false;
    }
    if (!data.empty() &&
        !out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
      error = "write failed for " + rex::path_to_utf8(part_path);
      out.close();
      std::filesystem::remove(part_path, ec);
      return false;
    }
    out.flush();
    if (!out) {
      error = "flush failed for " + rex::path_to_utf8(part_path);
      out.close();
      std::filesystem::remove(part_path, ec);
      return false;
    }
  }
  return true;
}

bool RenamePart(const std::filesystem::path& final_path, std::string& error) {
  std::filesystem::path part_path = final_path;
  part_path += ".part";
  std::error_code ec;
  std::filesystem::remove(final_path, ec);
  ec.clear();
  std::filesystem::rename(part_path, final_path, ec);
  if (ec) {
    error = "cannot rename " + rex::path_to_utf8(part_path) + " to " +
            rex::path_to_utf8(final_path) + ": " + ec.message();
    return false;
  }
  return true;
}

void RemovePartQuiet(const std::filesystem::path& final_path) {
  std::filesystem::path part_path = final_path;
  part_path += ".part";
  std::error_code ec;
  std::filesystem::remove(part_path, ec);
}

bool ExtractMemberFromStream(std::istream& in, uint64_t file_size,
                             const std::vector<CentralRecordInfo>& records,
                             std::string_view member_norm, std::vector<uint8_t>& out,
                             std::string& error) {
  const CentralRecordInfo* found = nullptr;
  for (const auto& rec : records) {
    if (NormalizeMemberName(rec.name) == member_norm) {
      found = &rec;
      break;
    }
  }
  if (!found) {
    error = "member not found in archive: " + std::string(member_norm);
    return false;
  }
  if (found->uncompressed_size > kMaxXmlMemberSize || found->compressed_size > kMaxXmlMemberSize) {
    error = "camera XML member exceeds size limit";
    return false;
  }
  uint8_t local[kLocalHeaderSize]{};
  in.clear();
  in.seekg(static_cast<std::streamoff>(found->local_offset), std::ios::beg);
  if (!in.read(reinterpret_cast<char*>(local), static_cast<std::streamsize>(kLocalHeaderSize)) ||
      ReadLe32(local) != kLocalSignature) {
    error = "bad local header for " + found->name;
    return false;
  }
  const uint64_t body_at =
      uint64_t(found->local_offset) + kLocalHeaderSize + ReadLe16(local + 26) + ReadLe16(local + 28);
  if (body_at + found->compressed_size > file_size) {
    error = "camera XML payload exceeds archive size";
    return false;
  }
  std::vector<uint8_t> compressed(found->compressed_size);
  in.seekg(static_cast<std::streamoff>(body_at), std::ios::beg);
  if (!compressed.empty() &&
      !in.read(reinterpret_cast<char*>(compressed.data()),
               static_cast<std::streamsize>(compressed.size()))) {
    error = "failed reading camera XML payload";
    return false;
  }
  if (found->method == kMethodStored) {
    out = std::move(compressed);
  } else if (found->method == kMethodXmem) {
    auto dec = pinyon_shift::hostui::DecompressXmem(compressed, found->uncompressed_size);
    if (!dec) {
      error = "XMem LZX decompression failed for " + found->name;
      return false;
    }
    out = std::move(*dec);
  } else {
    error = "unsupported compression method " + std::to_string(found->method) + " for " +
            found->name;
    return false;
  }
  if (out.size() != found->uncompressed_size || Crc32(out) != found->crc) {
    error = "CRC or size mismatch after reading " + found->name;
    out.clear();
    return false;
  }
  return true;
}

std::unique_ptr<rex::filesystem::Device> OpenGameBaseDevice(const std::filesystem::path& game_root) {
  auto abs_root = std::filesystem::absolute(game_root);
  const bool want_pack = REXCVAR_GET(asset_pack) && !REXCVAR_GET(allow_game_relative_writes) &&
                         rex::filesystem::PackDevice::Exists(abs_root);
  if (want_pack) {
    auto pack = std::make_unique<rex::filesystem::PackDevice>(kGameMount, abs_root);
    if (pack->Initialize()) {
      return pack;
    }
    REXLOG_WARN("[camera] asset pack unusable, falling back to game folder");
  }
  auto host = std::make_unique<rex::filesystem::HostPathDevice>(kGameMount, abs_root, true);
  if (host->Initialize()) {
    return host;
  }
  return nullptr;
}

void InitializeBase(rex::Runtime* runtime, const std::filesystem::path& app_folder,
                    const std::filesystem::path& game_data_root) {
  if (game_data_root.empty()) {
    REXLOG_WARN("[camera] no game data root; immersive camera disabled");
    return;
  }
  auto base_device = OpenGameBaseDevice(game_data_root);
  if (!base_device) {
    REXLOG_WARN("[camera] cannot open base game data; immersive camera disabled");
    return;
  }

  std::string error;
  std::vector<uint8_t> zip_bytes;
  if (!ReadDeviceFile(*base_device, "media\\camera.zip", kMaxBaseArchiveSize, zip_bytes, error)) {
    REXLOG_WARN("[camera] {}; immersive camera disabled", error);
    return;
  }

  std::string zip_str(reinterpret_cast<const char*>(zip_bytes.data()), zip_bytes.size());
  std::istringstream zip_in(zip_str, std::ios::binary);
  ZipStats in_stats{};
  std::vector<uint8_t> dir_bytes;
  std::vector<CentralRecordInfo> records;
  if (!ReadCentralDirectory(zip_in, zip_bytes.size(), in_stats, dir_bytes, records, error)) {
    REXLOG_WARN("[camera] base camera.zip: {}; immersive camera disabled", error);
    return;
  }

  const std::string stamp = FormatStamp(zip_bytes.size(), Fnv1a64(dir_bytes));
  const std::filesystem::path out_root = app_folder / "immersive-camera" / "base";
  const std::filesystem::path out_zip = out_root / "media" / "camera.zip";
  const std::filesystem::path out_manifest = out_root / "media" / "zipmanifest.xml";
  const std::filesystem::path stamp_path = out_root / "stamp.txt";

  std::error_code ec;
  const bool cache_valid = std::filesystem::is_regular_file(out_zip, ec) &&
                           std::filesystem::is_regular_file(out_manifest, ec) &&
                           ReadTextFile(stamp_path) == stamp;

  if (!cache_valid) {
    std::vector<uint8_t> manifest_bytes;
    if (!ReadDeviceFile(*base_device, "media\\zipmanifest.xml", kMaxManifestSize, manifest_bytes,
                        error)) {
      REXLOG_WARN("[camera] {}; immersive camera disabled", error);
      return;
    }
    std::string_view manifest_view(reinterpret_cast<const char*>(manifest_bytes.data()),
                                   manifest_bytes.size());
    const bool has_bom = manifest_view.size() >= 3 &&
                         static_cast<uint8_t>(manifest_view[0]) == 0xEF &&
                         static_cast<uint8_t>(manifest_view[1]) == 0xBB &&
                         static_cast<uint8_t>(manifest_view[2]) == 0xBF;
    if (has_bom) manifest_view.remove_prefix(3);

    if (!CheckManifestMatch(manifest_view, "media/camera.zip", in_stats, error)) {
      REXLOG_WARN("[camera] {}; immersive camera disabled", error);
      return;
    }

    std::vector<uint8_t> xml_bytes;
    if (!ExtractMemberFromStream(zip_in, zip_bytes.size(), records, "cameraphysics.xml", xml_bytes,
                                 error)) {
      REXLOG_WARN("[camera] base camera.zip: {}; immersive camera disabled", error);
      return;
    }

    std::string patched_xml;
    if (!PatchCameraPhysicsXml(
            std::string_view(reinterpret_cast<const char*>(xml_bytes.data()), xml_bytes.size()),
            /*is_tu4=*/false, patched_xml, error)) {
      REXLOG_WARN("[camera] base CameraPhysics.xml: {}; immersive camera disabled", error);
      return;
    }
    xml_bytes.clear();
    xml_bytes.shrink_to_fit();

    std::filesystem::create_directories(out_zip.parent_path(), ec);
    if (ec) {
      REXLOG_WARN("[camera] cannot create {}: {}; immersive camera disabled",
                  rex::path_to_utf8(out_zip.parent_path()), ec.message());
      return;
    }
    std::filesystem::path out_zip_part = out_zip;
    out_zip_part += ".part";
    ZipStats out_stats{};
    {
      std::ofstream out_stream(out_zip_part, std::ios::binary | std::ios::trunc);
      if (!out_stream) {
        REXLOG_WARN("[camera] cannot create {}; immersive camera disabled",
                    rex::path_to_utf8(out_zip_part));
        return;
      }
      const bool ok = RebuildZipStream(
          zip_in, zip_bytes.size(), "cameraphysics.xml",
          std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(patched_xml.data()),
                                   patched_xml.size()),
          out_stream, out_stats, error);
      out_stream.flush();
      if (!ok || !out_stream) {
        out_stream.close();
        RemovePartQuiet(out_zip);
        REXLOG_WARN("[camera] base camera.zip rebuild failed: {}; immersive camera disabled", error);
        return;
      }
    }

    std::string new_manifest;
    if (!UpdateManifest(manifest_view, "media/camera.zip", out_stats, new_manifest, error)) {
      RemovePartQuiet(out_zip);
      REXLOG_WARN("[camera] zipmanifest.xml update failed: {}; immersive camera disabled", error);
      return;
    }
    std::string manifest_final = has_bom ? std::string("\xEF\xBB\xBF") + new_manifest : new_manifest;
    if (!WriteFileAtomic(out_manifest,
                         std::span<const uint8_t>(
                             reinterpret_cast<const uint8_t*>(manifest_final.data()),
                             manifest_final.size()),
                         error) ||
        !WriteFileAtomic(stamp_path,
                         std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(stamp.data()),
                                                  stamp.size()),
                         error)) {
      RemovePartQuiet(out_zip);
      RemovePartQuiet(out_manifest);
      RemovePartQuiet(stamp_path);
      REXLOG_WARN("[camera] {}; immersive camera disabled", error);
      return;
    }
    if (!RenamePart(out_zip, error) || !RenamePart(out_manifest, error) ||
        !RenamePart(stamp_path, error)) {
      RemovePartQuiet(out_zip);
      RemovePartQuiet(out_manifest);
      RemovePartQuiet(stamp_path);
      REXLOG_WARN("[camera] {}; immersive camera disabled", error);
      return;
    }
    REXLOG_INFO("[camera] built base immersive camera overlay ({} bytes, dirstart={})",
                out_stats.dirstart + out_stats.dirsize, out_stats.dirstart);
  }

  // Keep the base Rally adapter and mod overlays if fh1_dlc mounted them: ReplaceDevice swaps the
  // whole device slot, so both must live inside one OverlayDevice.
  std::vector<std::filesystem::path> overlays;
  overlays.push_back(out_root);
  if (PinyonShiftUseBuiltinRallyAdapter()) {
    auto mod_overlays = pinyon_shift::mod::OverlayRoots();
    overlays.insert(overlays.end(), mod_overlays.begin(), mod_overlays.end());
    overlays.push_back(PinyonShiftRallyAdapterRoot() / "game");
  }

  auto overlay = std::make_unique<pinyon_shift::mod::OverlayDevice>(
      kGameMount, std::move(base_device), std::move(overlays));
  if (overlay->Initialize() && runtime->file_system()->ReplaceDevice(std::move(overlay))) {
    REXLOG_INFO("[camera] mounted base immersive camera overlay{}",
                cache_valid ? " (cached)" : "");
  } else {
    REXLOG_WARN("[camera] could not mount base immersive camera overlay");
  }
}

void InitializeTu4(rex::Runtime* runtime, const std::filesystem::path& app_folder) {
  const auto& update_root = runtime->update_data_root();
  if (update_root.empty()) {
    REXLOG_WARN("[camera] no update data root; immersive camera disabled");
    return;
  }
  const std::filesystem::path src_zip = update_root / "media.zip";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(src_zip, ec)) {
    REXLOG_WARN("[camera] missing {}; immersive camera disabled", rex::path_to_utf8(src_zip));
    return;
  }
  const uint64_t src_size = std::filesystem::file_size(src_zip, ec);
  if (ec || src_size == 0) {
    REXLOG_WARN("[camera] cannot stat {}; immersive camera disabled", rex::path_to_utf8(src_zip));
    return;
  }

  std::ifstream zip_in(src_zip, std::ios::binary);
  if (!zip_in) {
    REXLOG_WARN("[camera] cannot open {}; immersive camera disabled", rex::path_to_utf8(src_zip));
    return;
  }

  std::string error;
  ZipStats in_stats{};
  std::vector<uint8_t> dir_bytes;
  std::vector<CentralRecordInfo> records;
  if (!ReadCentralDirectory(zip_in, src_size, in_stats, dir_bytes, records, error)) {
    REXLOG_WARN("[camera] TU4 media.zip: {}; immersive camera disabled", error);
    return;
  }

  const std::string stamp = FormatStamp(src_size, Fnv1a64(dir_bytes));
  const std::filesystem::path out_root = app_folder / "immersive-camera" / "tu4";
  const std::filesystem::path out_zip = out_root / "media.zip";
  const std::filesystem::path stamp_path = out_root / "stamp.txt";

  const bool cache_valid = std::filesystem::is_regular_file(out_zip, ec) &&
                           ReadTextFile(stamp_path) == stamp;

  if (!cache_valid) {
    std::vector<uint8_t> xml_bytes;
    if (!ExtractMemberFromStream(zip_in, src_size, records, "camera\\cameraphysics.xml", xml_bytes,
                                 error)) {
      REXLOG_WARN("[camera] TU4 media.zip: {}; immersive camera disabled", error);
      return;
    }

    std::string patched_xml;
    if (!PatchCameraPhysicsXml(
            std::string_view(reinterpret_cast<const char*>(xml_bytes.data()), xml_bytes.size()),
            /*is_tu4=*/true, patched_xml, error)) {
      REXLOG_WARN("[camera] TU4 camera/cameraphysics.xml: {}; immersive camera disabled", error);
      return;
    }
    xml_bytes.clear();
    xml_bytes.shrink_to_fit();

    std::filesystem::create_directories(out_root, ec);
    if (ec) {
      REXLOG_WARN("[camera] cannot create {}: {}; immersive camera disabled",
                  rex::path_to_utf8(out_root), ec.message());
      return;
    }
    std::filesystem::path out_zip_part = out_zip;
    out_zip_part += ".part";
    ZipStats out_stats{};
    {
      std::ofstream out_stream(out_zip_part, std::ios::binary | std::ios::trunc);
      if (!out_stream) {
        REXLOG_WARN("[camera] cannot create {}; immersive camera disabled",
                    rex::path_to_utf8(out_zip_part));
        return;
      }
      const bool ok = RebuildZipStream(
          zip_in, src_size, "camera\\cameraphysics.xml",
          std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(patched_xml.data()),
                                   patched_xml.size()),
          out_stream, out_stats, error);
      out_stream.flush();
      if (!ok || !out_stream) {
        out_stream.close();
        RemovePartQuiet(out_zip);
        REXLOG_WARN("[camera] TU4 media.zip rebuild failed: {}; immersive camera disabled", error);
        return;
      }
    }
    if (!WriteFileAtomic(stamp_path,
                         std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(stamp.data()),
                                                  stamp.size()),
                         error) ||
        !RenamePart(out_zip, error) || !RenamePart(stamp_path, error)) {
      RemovePartQuiet(out_zip);
      RemovePartQuiet(stamp_path);
      REXLOG_WARN("[camera] {}; immersive camera disabled", error);
      return;
    }
    REXLOG_INFO("[camera] built TU4 immersive camera overlay ({} bytes, dirstart={})",
                out_stats.dirstart + out_stats.dirsize, out_stats.dirstart);
  }

  auto overlay = std::make_unique<pinyon_shift::mod::OverlayDevice>(
      kUpdateMount, std::filesystem::absolute(update_root),
      std::vector<std::filesystem::path>{out_root});
  if (overlay->Initialize() && runtime->file_system()->ReplaceDevice(std::move(overlay))) {
    REXLOG_INFO("[camera] mounted TU4 immersive camera overlay{}", cache_valid ? " (cached)" : "");
  } else {
    REXLOG_WARN("[camera] could not mount TU4 immersive camera overlay");
  }
}

}  // namespace

void InitializeRuntime(rex::Runtime* runtime, const std::filesystem::path& app_folder,
                       const std::filesystem::path& game_data_root) {
  if (!REXCVAR_GET(fh1_immersive_camera)) {
    return;
  }
  if (!runtime || !runtime->file_system() || app_folder.empty()) {
    REXLOG_WARN("[camera] runtime not ready; immersive camera disabled");
    return;
  }
#if FH1_IS_TITLE_UPDATE_V4
  InitializeTu4(runtime, app_folder);
#else
  InitializeBase(runtime, app_folder, game_data_root);
#endif
}

}  // namespace fh1nx::camara
