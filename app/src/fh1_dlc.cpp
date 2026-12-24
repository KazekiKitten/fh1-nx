// FH1-nx: Switch DLC & Title Update 4 runtime manager and native HostUi Settings > DLC page.

#include "fh1_dlc.h"

#include "fh1_dlc_core.h"
#include "fh1_tu4_addresses.h"
#include "fh1_tu4_launch_core.h"
#include "fh1_tu4_launcher.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <queue>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/devices/stfs_container_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/string.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>
#include <rex/system/xcontent.h>

#include "thirdparty/crypto/sha256.h"

#include "config/host_config.h"
#include "mod/mod_host.h"
#include "mod/overlay_device.h"
#include "pinyon_shift_runtime_hooks.h"
#include "save_backups.h"
#include "ui/hostui/host_ui.h"
#include "ui/hostui/menu.h"

REXCVAR_DEFINE_STRING(fh1_hidden_dlc, "", "DLC",
                      "Comma-separated FH1 Marketplace DLC package IDs to hide from the title (managed by Settings > DLC)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(fh1_dlc_root, "", "DLC",
                      "Optional override for the Marketplace DLC root folder (default: dlc/ next to the NRO)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(fh1_update_root, "", "DLC",
                      "Optional override for the Title Update 4 folder (default: title-update-v4/ next to the NRO)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// Read from fh1nx.toml before the program's own start (fh1_tu4_launcher.cpp); here for the menu and the unknown-key check.
REXCVAR_DEFINE_STRING(fh1_title_update, fh1nx::tu4::kTitleUpdateDefault, "DLC",
                      "Title Update 4: \"auto\" plays it when its files are in title-update-v4/, \"off\" is always the base "
                      "game, \"on\" also tries again after failed starts (fh1nx.toml or Settings > DLC only)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// The base game program that carries the Title Update 4 one (CMakeLists.txt).
#if defined(__SWITCH__) && !defined(__SWITCH2__) && !FH1_IS_TITLE_UPDATE_V4
#define FH1_TU4_LAUNCHER 1
#else
#define FH1_TU4_LAUNCHER 0
#endif

#if FH1_IS_TITLE_UPDATE_V4
// Keep shared fh1nx.toml / Settings menu CVars registered cleanly when base-disc native override TUs are excluded.
REXCVAR_DEFINE_DOUBLE(fh1_fisica_ia_factor, 1.0, "FH1",
                      "AI vehicle physics step factor (base-disc native override; unused on TU4)");
REXCVAR_DEFINE_INT32(fh1_audio_mezcla_hz, 48000, "FH1",
                     "FMOD mix sample rate in Hz (base-disc override; unused on TU4)");
#endif

namespace fh1nx::dlc {
namespace {

std::mutex g_status_mutex;
RuntimeStatus g_status{};
std::vector<std::string> g_boot_hidden_dlc;

std::string QuoteToml(std::string_view raw) {
  std::string out = "\"";
  for (char c : raw) {
    if (c == '\\' || c == '"') out.push_back('\\');
    out.push_back(c);
  }
  out.push_back('"');
  return out;
}

std::string UnquoteToml(std::string_view literal) {
  if (literal.size() >= 2 && literal.front() == '"' && literal.back() == '"') {
    literal = literal.substr(1, literal.size() - 2);
  }
  return std::string(literal);
}

std::string TruncateLabel(std::string text, size_t max_chars) {
  if (text.size() <= max_chars) return text;
  if (max_chars <= 3) return text.substr(0, max_chars);
  return text.substr(0, max_chars - 3) + "...";
}

std::u16string AsciiToUtf16(std::string_view s) {
  std::u16string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    out.push_back(static_cast<char16_t>(c));
  }
  return out;
}

std::string Utf16ToUtf8Basic(std::u16string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char16_t ch : s) {
    if (ch == 0) break;
    if (ch < 0x80) {
      out.push_back(static_cast<char>(ch));
    } else if (ch < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
      out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
      out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
    }
  }
  return out;
}

std::filesystem::path MarketplaceContentDir(const std::filesystem::path& root) {
  return root / "0000000000000000" / "4D5309C9" / "00000002";
}

std::filesystem::path MarketplaceHeadersDir(const std::filesystem::path& root) {
  return root / "0000000000000000" / "4D5309C9" / "Headers" / "00000002";
}

bool HasAnyDirectoryEntry(const std::filesystem::path& dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) return false;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (ec) break;
    if (entry.is_directory(ec) || entry.is_regular_file(ec)) return true;
  }
  return false;
}

std::string Sha256FileHex(const std::filesystem::path& path) {
  FILE* file = rex::filesystem::OpenFile(path, "rb");
  if (!file) return {};
  sha256::SHA256 hasher;
  constexpr size_t kChunk = 1024 * 1024;
  auto buf = std::make_unique<uint8_t[]>(kChunk);
  while (true) {
    const size_t n = std::fread(buf.get(), 1, kChunk, file);
    if (n > 0) hasher.add(buf.get(), n);
    if (n < kChunk) break;
  }
  std::fclose(file);
  uint8_t digest[32]{};
  hasher.getHash(digest);
  return BytesToUpperHex(digest, sizeof(digest));
}

bool WriteAllBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  FILE* file = rex::filesystem::OpenFile(path, "wb");
  if (!file) return false;
  const bool ok = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
  return std::fclose(file) == 0 && ok;
}

bool ReadAllBytes(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  FILE* file = rex::filesystem::OpenFile(path, "rb");
  if (!file) return false;
  std::fseek(file, 0, SEEK_END);
  const long sz = std::ftell(file);
  if (sz < 0) {
    std::fclose(file);
    return false;
  }
  std::fseek(file, 0, SEEK_SET);
  out.resize(static_cast<size_t>(sz));
  const bool ok = sz == 0 || std::fread(out.data(), 1, out.size(), file) == out.size();
  std::fclose(file);
  return ok;
}

bool ExtractStfsEntryToHost(rex::filesystem::Entry* entry, const std::filesystem::path& base_dir) {
  std::string rel = rex::string::utf8_fix_path_separators(entry->path(), '/');
  while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
  if (rel.empty()) return true;
  const std::filesystem::path rel_path = rex::to_path(rel);
  for (const auto& part : rel_path) {
    if (part == "..") return false;
  }
  const std::filesystem::path dest = base_dir / rel_path;
  std::error_code ec;
  if (entry->attributes() & rex::filesystem::kFileAttributeDirectory) {
    std::filesystem::create_directories(dest, ec);
    return !ec;
  }
  std::filesystem::create_directories(dest.parent_path(), ec);
  if (ec) return false;

  using rex::X_STATUS;
  rex::filesystem::File* in_file = nullptr;
  if (entry->Open(rex::filesystem::FileAccess::kFileReadData, &in_file) != X_STATUS_SUCCESS || !in_file) {
    return false;
  }
  FILE* out_file = rex::filesystem::OpenFile(dest, "wb");
  if (!out_file) {
    in_file->Destroy();
    return false;
  }
  constexpr size_t kBufSize = 1024 * 1024;  // 1 MiB chunk keeps Switch memory pressure low
  auto buf = std::make_unique<uint8_t[]>(kBufSize);
  size_t remaining = entry->size();
  size_t offset = 0;
  bool ok = true;
  while (remaining > 0) {
    const size_t want = std::min(remaining, kBufSize);
    size_t got = 0;
    in_file->ReadSync(std::span<uint8_t>(buf.get(), want), offset, &got);
    if (got == 0) {
      ok = false;
      break;
    }
    if (std::fwrite(buf.get(), 1, got, out_file) != got) {
      ok = false;
      break;
    }
    offset += got;
    remaining -= got;
  }
  if (std::fclose(out_file) != 0) ok = false;
  in_file->Destroy();
  return ok;
}

bool ExtractStfsTree(rex::filesystem::StfsContainerDevice& device, const std::filesystem::path& dest_dir) {
  auto* root = device.ResolvePath("");
  if (!root) return false;
  std::error_code ec;
  std::filesystem::create_directories(dest_dir, ec);
  if (ec) return false;

  std::queue<rex::filesystem::Entry*> queue;
  queue.push(root);
  while (!queue.empty()) {
    auto* entry = queue.front();
    queue.pop();
    for (auto& child : entry->children()) {
      queue.push(child.get());
    }
    if (entry != root && !ExtractStfsEntryToHost(entry, dest_dir)) {
      return false;
    }
  }
  return true;
}

uint32_t ComputeLicenseMask(const rex::filesystem::StfsHeader& header) {
  uint32_t mask = 0;
  for (size_t i = 0; i < 0x10; ++i) {
    if (header.header.licenses[i].license_flags) {
      mask |= static_cast<uint32_t>(header.header.licenses[i].license_bits);
    }
  }
  return mask;
}

bool HasAllTu4Files(const std::filesystem::path& update_dir) {
  std::error_code ec;
  for (const auto& spec : kTu4Files) {
    if (!std::filesystem::is_regular_file(update_dir / spec.guest_path, ec)) {
      return false;
    }
  }
  return true;
}

bool TryAutoExtractTu4FromDir(const std::filesystem::path& update_dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(update_dir, ec)) return false;
  for (const auto& entry : std::filesystem::directory_iterator(update_dir, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec)) continue;
    const auto candidate = entry.path();
    auto header = rex::filesystem::StfsContainerDevice::ReadPackageHeader(candidate);
    if (!header) continue;
    if (header->metadata.volume_type != rex::filesystem::XContentVolumeType::kStfs) continue;
    if (static_cast<uint32_t>(header->metadata.execution_info.title_id) != kFh1TitleId) continue;
    const auto ctype = static_cast<uint32_t>(static_cast<rex::system::XContentType>(header->metadata.content_type));
    if (ctype != kContentTypeTitleUpdate) continue;

    REXLOG_INFO("[tu4] Found raw Title Update 4 STFS package: {}", rex::path_to_utf8(candidate));
    rex::filesystem::StfsContainerDevice device("", candidate);
    if (!device.Initialize()) {
      REXLOG_ERROR("[tu4] Failed to mount STFS Title Update package: {}", rex::path_to_utf8(candidate));
      continue;
    }
    if (!ExtractStfsTree(device, update_dir)) {
      REXLOG_ERROR("[tu4] Failed to extract Title Update 4 files from {}", rex::path_to_utf8(candidate));
      continue;
    }
    if (HasAllTu4Files(update_dir)) {
      REXLOG_INFO("[tu4] Extracted Title Update 4 files into {}", rex::path_to_utf8(update_dir));
      return true;
    }
  }
  return false;
}

bool HasExistingFh1Save(const std::filesystem::path& user_root) {
  std::error_code ec;
  if (!std::filesystem::is_directory(user_root, ec)) return false;
  for (const auto& xuid_dir : std::filesystem::directory_iterator(user_root, ec)) {
    if (ec) break;
    if (!xuid_dir.is_directory(ec)) continue;
    const auto saves_dir = xuid_dir.path() / "4D5309C9" / "00000001";
    if (HasAnyDirectoryEntry(saves_dir)) return true;
  }
  return false;
}

void MaybeCreatePreV4SaveBackup(const std::filesystem::path& user_root,
                                const std::filesystem::path& app_folder,
                                RuntimeStatus& status) {
  if (user_root.empty() || app_folder.empty()) return;
  if (!HasExistingFh1Save(user_root)) return;
  const auto backup_dir = app_folder / "backups" / "pre-v4";
  std::error_code ec;
  if (std::filesystem::exists(backup_dir, ec)) return;

  if (pinyon_shift::SaveBackups::CopyProfile(user_root, backup_dir)) {
    status.pre_v4_backup_created = true;
    REXLOG_INFO("[tu4] Created automatic pre-v4 save backup at {}", rex::path_to_utf8(backup_dir));
  } else {
    REXLOG_WARN("[tu4] Could not create pre-v4 save backup at {}", rex::path_to_utf8(backup_dir));
  }
}

void AutoImportStfsDlcFromDir(const std::filesystem::path& scan_dir,
                              const std::filesystem::path& dlc_root,
                              RuntimeStatus& status) {
  std::error_code ec;
  if (!std::filesystem::is_directory(scan_dir, ec)) return;
  for (const auto& entry : std::filesystem::directory_iterator(scan_dir, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec)) continue;
    const auto candidate = entry.path();
    auto header = rex::filesystem::StfsContainerDevice::ReadPackageHeader(candidate);
    if (!header) continue;
    if (header->metadata.volume_type != rex::filesystem::XContentVolumeType::kStfs) continue;
    if (static_cast<uint32_t>(header->metadata.execution_info.title_id) != kFh1TitleId) continue;
    const auto ctype = static_cast<uint32_t>(static_cast<rex::system::XContentType>(header->metadata.content_type));
    if (ctype != kContentTypeMarketplace) continue;

    const std::string content_id = BytesToUpperHex(header->header.content_id, 20);
    const std::string package_id = CanonicalPackageId(content_id, rex::path_to_utf8(candidate.filename()));
    if (package_id.empty()) continue;

    const uint32_t license_mask = ComputeLicenseMask(*header);
    std::u16string display_name = header->metadata.display_name(rex::system::XLanguage::kEnglish);
    if (display_name.empty()) {
      if (const auto* known = FindKnownByPackageId(package_id)) {
        display_name = AsciiToUtf16(known->display_name);
      } else {
        display_name = AsciiToUtf16(package_id);
      }
    }

    const auto install_dir = MarketplaceContentDir(dlc_root) / package_id;
    const auto header_file = MarketplaceHeadersDir(dlc_root) / (package_id + ".header");

    if (std::filesystem::is_directory(install_dir, ec) && std::filesystem::is_regular_file(header_file, ec)) {
      // Already installed: merge any additional license_mask bits if this is a second license variant.
      std::vector<uint8_t> existing_bytes;
      if (ReadAllBytes(header_file, existing_bytes)) {
        if (auto parsed = ParseContentHeader(existing_bytes.data(), existing_bytes.size())) {
          const uint32_t merged = parsed->license_mask | license_mask;
          if (merged != parsed->license_mask) {
            const auto updated = SerializeContentHeader(package_id, display_name, merged);
            if (WriteAllBytes(header_file, updated)) {
              REXLOG_INFO("[dlc] Merged license mask {:08X} -> {:08X} for {}", parsed->license_mask, merged,
                          package_id);
            }
          }
        }
      }
      continue;
    }

    // Guard against the known corrupt Rally Expansion Pack dump before extracting.
    const uint64_t fsize = std::filesystem::file_size(candidate, ec);
    if (!ec && fsize == kCorruptRallySizeBytes) {
      const std::string sha = Sha256FileHex(candidate);
      if (IsKnownCorruptRallySha256(sha)) {
        ++status.rejected_dlc;
        REXLOG_ERROR(
            "[dlc] Rejected corrupt Rally Expansion Pack dump ({}): three Colorado dirt-track terrain files are "
            "damaged. Replace it with a verified copy.",
            rex::path_to_utf8(candidate.filename()));
        continue;
      }
    }

    REXLOG_INFO("[dlc] Importing STFS package '{}' ({}) from {}", Utf16ToUtf8Basic(display_name), package_id,
                rex::path_to_utf8(candidate.filename()));
    rex::filesystem::StfsContainerDevice device("", candidate);
    if (!device.Initialize()) {
      REXLOG_ERROR("[dlc] Failed to open STFS container {}", rex::path_to_utf8(candidate));
      continue;
    }
    const auto staging_dir = MarketplaceContentDir(dlc_root) / (package_id + ".staging");
    std::filesystem::remove_all(staging_dir, ec);
    ec.clear();
    if (!ExtractStfsTree(device, staging_dir)) {
      std::filesystem::remove_all(staging_dir, ec);
      REXLOG_ERROR("[dlc] Failed to extract STFS payload for {}", package_id);
      continue;
    }
    std::filesystem::remove_all(install_dir, ec);
    ec.clear();
    std::filesystem::rename(staging_dir, install_dir, ec);
    if (ec) {
      REXLOG_ERROR("[dlc] Failed to move extracted DLC {} into place: {}", package_id, ec.message());
      std::filesystem::remove_all(staging_dir, ec);
      continue;
    }
    const auto header_bytes = SerializeContentHeader(package_id, display_name, license_mask);
    if (!WriteAllBytes(header_file, header_bytes)) {
      REXLOG_ERROR("[dlc] Failed to write content header {}", rex::path_to_utf8(header_file));
      continue;
    }
    ++status.auto_imported_dlc;
    REXLOG_INFO("[dlc] Installed '{}' ({}, license {:08X})", Utf16ToUtf8Basic(display_name), package_id,
                license_mask);
  }
}

std::filesystem::path ResolveDlcRoot(const std::filesystem::path& app_folder,
                                     const std::filesystem::path& user_data_root) {
  const std::string configured = TrimAscii(REXCVAR_GET(fh1_dlc_root));
  if (!configured.empty()) {
    return rex::to_path(configured);
  }
  const auto dedicated = app_folder.empty() ? std::filesystem::path{} : (app_folder / "dlc");
  std::error_code ec;
  if (!dedicated.empty()) {
    if (HasAnyDirectoryEntry(MarketplaceContentDir(dedicated)) ||
        HasAnyDirectoryEntry(dedicated / "import") ||
        std::filesystem::is_directory(dedicated, ec)) {
      return dedicated;
    }
  }
  // Backward compatibility if a user manually copied Pinyon Shift / Xenia's user/0000000000000000/4D5309C9/00000002.
  if (!user_data_root.empty() && HasAnyDirectoryEntry(MarketplaceContentDir(user_data_root))) {
    return user_data_root;
  }
#if FH1_IS_TITLE_UPDATE_V4
  // They are not copied to Title Update 4's own save folder.
  if (HasAnyDirectoryEntry(MarketplaceContentDir(app_folder / tu4::kBaseSaves))) {
    return app_folder / tu4::kBaseSaves;
  }
#endif
  return dedicated.empty() ? user_data_root : dedicated;
}

std::vector<InstalledPack> ScanInstalledPacks(const std::filesystem::path& dlc_root) {
  std::vector<InstalledPack> packs;
  if (dlc_root.empty()) return packs;

  const auto content_dir = MarketplaceContentDir(dlc_root);
  const auto headers_dir = MarketplaceHeadersDir(dlc_root);
  std::error_code ec;
  if (!std::filesystem::is_directory(content_dir, ec)) return packs;

  for (const auto& entry : std::filesystem::directory_iterator(content_dir, ec)) {
    if (ec) break;
    if (!entry.is_directory(ec)) continue;
    const std::string pkg_id = rex::path_to_utf8(entry.path().filename());
    if (pkg_id.empty() || pkg_id.ends_with(".staging")) continue;

    InstalledPack pack;
    pack.package_id = pkg_id;

    std::vector<uint8_t> header_bytes;
    if (ReadAllBytes(headers_dir / (pkg_id + ".header"), header_bytes)) {
      if (auto parsed = ParseContentHeader(header_bytes.data(), header_bytes.size())) {
        pack.display_name = parsed->display_name;
        pack.license_mask = parsed->license_mask;
      }
    }
    if (const auto* known = FindKnownByPackageId(pkg_id)) {
      if (pack.display_name.empty()) pack.display_name = known->display_name;
      pack.requires_tu4 = known->requires_tu4;
    }
    if (pack.display_name.empty()) {
      pack.display_name = pkg_id;
    }
    packs.push_back(std::move(pack));
  }

  std::sort(packs.begin(), packs.end(), [](const InstalledPack& a, const InstalledPack& b) {
    return ToUpperAscii(a.display_name) < ToUpperAscii(b.display_name);
  });
  return packs;
}

}  // namespace

void ConfigurePaths(rex::PathConfig& paths, const std::filesystem::path& app_folder) {
  RuntimeStatus local{};
  local.is_tu4_build = (FH1_IS_TITLE_UPDATE_V4 != 0);

  std::string configured_update = TrimAscii(REXCVAR_GET(fh1_update_root));
#if FH1_IS_TITLE_UPDATE_V4
  // fh1nx.toml is only loaded after this: its folder is read here, as the launcher did.
  if (configured_update.empty()) configured_update = tu4::TomlValue(rex::path_to_utf8(paths.config_path), "fh1_update_root");
#endif
  std::filesystem::path update_dir;
  if (!configured_update.empty()) {
    update_dir = rex::to_path(configured_update);
  } else if (!app_folder.empty()) {
#if FH1_IS_TITLE_UPDATE_V4
    update_dir = app_folder / "title-update-v4";
#else
    update_dir = app_folder / "update";
#endif
  }
  local.update_root = update_dir;

#if FH1_IS_TITLE_UPDATE_V4
  if (!update_dir.empty()) {
    if (!HasAllTu4Files(update_dir)) {
      local.auto_extracted_tu4 = TryAutoExtractTu4FromDir(update_dir);
    }
    local.tu4_files_present = HasAllTu4Files(update_dir);
    paths.update_data_root = update_dir;
  }
  rex::cvar::SetFlagByName("xex_apply_patches", "true");
  if (!local.tu4_files_present) {
    REXLOG_WARN(
        "[tu4] Title Update 4 build could not find all 4 files (default.xexp, media.zip, SpeechFacade_default.xexp, "
        "XMediaFacade_default.xexp) in {}",
        rex::path_to_utf8(update_dir));
  }
  // TU4 upgrades ForzaProfile/VersionFlags one-way: it plays its own copy of the base game's saves, made by the launcher
  // before this program started, or here when fh1nx_v4.nro is started by itself. A save folder of the player's choice
  // (--user_data_root) is used as it is, after the one-time backup.
  if (!app_folder.empty() && paths.user_data_root == app_folder / tu4::kBaseSaves) {
    if (!tu4::CopyBaseSaves(rex::path_to_utf8(app_folder))) {
      REXLOG_ERROR("[tu4] The base game's saves could not be copied: Title Update 4 starts without them");
    }
    if (paths.cache_root == paths.user_data_root / "cache") paths.cache_root = app_folder / tu4::kTu4Saves / "cache";
    paths.user_data_root = app_folder / tu4::kTu4Saves;
  } else {
    MaybeCreatePreV4SaveBackup(paths.user_data_root, app_folder, local);
  }
#else
#if FH1_TU4_LAUNCHER
  // A raw Title Update 4 package is unpacked by the base game; the next start plays it (fh1_tu4_launcher.cpp).
  const std::string toml = rex::path_to_utf8(paths.config_path);
  if (!app_folder.empty() && tu4::ParseMode(tu4::TomlValue(toml, "fh1_title_update")) != tu4::Mode::kOff) {
    const std::string root = tu4::TomlValue(toml, "fh1_update_root");
    const auto tu4_dir = root.empty() ? app_folder / tu4::kUpdateFolder : rex::to_path(root);
    std::error_code ec;
    std::string why;
    if (std::filesystem::is_directory(tu4_dir, ec) && !tu4::CheckUpdateFiles(rex::path_to_utf8(tu4_dir), why)) {
      local.auto_extracted_tu4 = TryAutoExtractTu4FromDir(tu4_dir);
    }
  }
#endif
  if (!update_dir.empty()) {
    std::error_code ec;
    if (std::filesystem::is_directory(update_dir, ec)) {
      paths.update_data_root = update_dir;
    }
  }
#endif

  std::lock_guard<std::mutex> lock(g_status_mutex);
  g_status = std::move(local);
}

void LogProgram() {
#if FH1_IS_TITLE_UPDATE_V4
  REXLOG_INFO("[tu4] program: Title Update 4 (crash reports: the ELF of fh1nx_v4)");
#elif FH1_TU4_LAUNCHER
  REXLOG_INFO("[tu4] program: {}", tu4::LauncherNote());
  // The separate fh1nx_v4.nro of earlier builds wrote its saves into the base game's folder and made this backup first.
  const auto backup = rex::filesystem::GetExecutableFolder() / "backups" / "pre-v4";
  std::error_code ec;
  if (std::filesystem::is_directory(backup, ec)) {
    REXLOG_WARN("[tu4] An earlier fh1nx_v4.nro played on the base game's saves. If the base game stays on PRESS START, "
                "replace the contents of fh1nx/ with {}", rex::path_to_utf8(backup));
  }
#endif
}

void TitleUpdateRuns() {
#if FH1_IS_TITLE_UPDATE_V4
  tu4::ClearFailedStarts(rex::path_to_utf8(rex::filesystem::GetExecutableFolder()));
#endif
}

void InitializeRuntime(rex::Runtime* runtime, const std::filesystem::path& app_folder,
                       const std::filesystem::path& user_data_root,
                       const std::filesystem::path& game_data_root) {
  if (!runtime || !runtime->kernel_state()) return;
  auto* content_manager = runtime->kernel_state()->content_manager();
  if (!content_manager) return;

  const auto dlc_root = ResolveDlcRoot(app_folder, user_data_root);
  RuntimeStatus local = Status();
  local.dlc_root = dlc_root;

  if (!dlc_root.empty()) {
    AutoImportStfsDlcFromDir(dlc_root, dlc_root, local);
    AutoImportStfsDlcFromDir(dlc_root / "import", dlc_root, local);
    content_manager->SetMarketplaceRoot(dlc_root);
  }

  // Merge player-disabled DLC (fh1_hidden_dlc) with any mod-requested hidden DLC.
  std::vector<std::string> hidden = ParseHiddenDlcList(REXCVAR_GET(fh1_hidden_dlc));
  g_boot_hidden_dlc = hidden;
  for (const auto& mod_hidden : pinyon_shift::mod::HiddenDlc()) {
    hidden = SetPackageHidden(hidden, mod_hidden, true);
  }
  if (!hidden.empty()) {
    content_manager->SetHiddenMarketplacePackages(hidden);
  }

  const auto packs = ScanInstalledPacks(dlc_root);
  REXLOG_INFO("[dlc] Root: {} ({} installed pack(s), {} hidden, {} auto-imported, {} rejected)",
              rex::path_to_utf8(dlc_root), packs.size(), hidden.size(), local.auto_imported_dlc, local.rejected_dlc);

  // On base builds, if Pinyon Shift's built-in Rally adapter is prepared, mount its overlay ahead of game_root.
  // On Title Update 4 builds, Rally Expansion Pack runs natively without an adapter overlay.
  if (PinyonShiftUseBuiltinRallyAdapter() && !game_data_root.empty() && runtime->file_system()) {
    std::vector<std::filesystem::path> overlays = pinyon_shift::mod::OverlayRoots();
    overlays.push_back(PinyonShiftRallyAdapterRoot() / "game");
    constexpr const char* kGameMount = "\\Device\\Harddisk0\\Partition1";
    auto overlay = std::make_unique<pinyon_shift::mod::OverlayDevice>(kGameMount, game_data_root, std::move(overlays));
    if (overlay->Initialize() && runtime->file_system()->ReplaceDevice(std::move(overlay))) {
      REXLOG_INFO("[dlc] Mounted built-in Rally adapter overlay");
    } else {
      REXLOG_WARN("[dlc] Could not mount built-in Rally adapter overlay");
    }
  }

  std::lock_guard<std::mutex> lock(g_status_mutex);
  g_status = std::move(local);
}

std::vector<InstalledPack> ListInstalledPacks() {
  return ScanInstalledPacks(Status().dlc_root);
}

RuntimeStatus Status() {
  std::lock_guard<std::mutex> lock(g_status_mutex);
  return g_status;
}

std::unique_ptr<pinyon_shift::hostui::MenuScreen> CreateDlcSettingsScreen(
    pinyon_shift::hostui::HostUi& host_ui, pinyon_shift::config::HostConfig& config) {
  using pinyon_shift::hostui::MenuRow;
  using pinyon_shift::hostui::MenuScreen;

  const RuntimeStatus st = Status();
  const auto packs = std::make_shared<std::vector<InstalledPack>>(ListInstalledPacks());

  auto saved_hidden = [&config]() {
    const std::string raw = config.Get("fh1_hidden_dlc").value_or(REXCVAR_GET(fh1_hidden_dlc));
    return ParseHiddenDlcList(UnquoteToml(raw));
  };

  std::vector<MenuRow> rows;

  // Title Update status row.
  {
    MenuRow row;
    row.label = "GAME VERSION";
    row.value = [st] {
      if (st.is_tu4_build) {
        return std::string(st.tu4_files_present ? "TITLE UPDATE 4" : "TU4 (FILES MISSING)");
      }
      return std::string("BASE (0.0.0.10)");
    };
    rows.push_back(std::move(row));
  }

#if FH1_TU4_LAUNCHER || (FH1_IS_TITLE_UPDATE_V4 && !defined(__SWITCH2__))
  // Which program the next start runs (fh1_tu4_launcher.cpp).
  {
    MenuRow row;
    row.label = "TITLE UPDATE 4";
    row.restart_required = true;
    auto saved = [&config] {
      return tu4::ParseMode(UnquoteToml(config.Get("fh1_title_update").value_or(REXCVAR_GET(fh1_title_update))));
    };
    row.value = [saved] {
      const tu4::Mode mode = saved();
      return std::string(mode == tu4::Mode::kOff ? "OFF" : mode == tu4::Mode::kOn ? "ON" : "AUTO");
    };
    row.adjust = [&config, &host_ui, saved](int direction) {
      static constexpr const char* kValues[] = {"\"off\"", "\"auto\"", "\"on\""};  // in Mode's order
      config.Set("fh1_title_update", kValues[(int(saved()) + (direction < 0 ? 2 : 1)) % 3]);
      if (!config.Save()) {
        host_ui.ShowToast("DLC", "NOT SAVED", "COULD NOT WRITE FH1NX.TOML", nullptr);
      }
    };
    row.restart_pending = [saved, boot = tu4::ParseMode(REXCVAR_GET(fh1_title_update))] { return saved() != boot; };
    rows.push_back(std::move(row));
  }
#endif

  // Treasure Map add-on (live hot-reloadable).
  {
    MenuRow row;
    row.label = "TREASURE MAP";
    row.value = [&config] {
      const std::string saved = UnquoteToml(
          config.Get("pinyon_shift_dlc_treasure_map").value_or(rex::cvar::GetFlagByName("pinyon_shift_dlc_treasure_map")));
      return std::string((saved == "false" || saved == "0") ? "OFF" : "ON");
    };
    row.adjust = [&config, &host_ui](int) {
      const std::string cur = UnquoteToml(
          config.Get("pinyon_shift_dlc_treasure_map").value_or(rex::cvar::GetFlagByName("pinyon_shift_dlc_treasure_map")));
      const bool next = (cur == "false" || cur == "0");
      const std::string lit = next ? "true" : "false";
      config.Set("pinyon_shift_dlc_treasure_map", lit);
      rex::cvar::SetFlagByName("pinyon_shift_dlc_treasure_map", lit);
      if (!config.Save()) {
        host_ui.ShowToast("DLC", "NOT SAVED", "COULD NOT WRITE FH1NX.TOML", nullptr);
      }
    };
    rows.push_back(std::move(row));
  }

  // Summary row.
  {
    MenuRow row;
    row.label = "INSTALLED PACKS";
    row.value = [packs, saved_hidden] {
      if (packs->empty()) return std::string("NONE");
      const auto hidden = saved_hidden();
      size_t enabled = 0;
      for (const auto& p : *packs) {
        if (!IsPackageHidden(hidden, p.package_id)) ++enabled;
      }
      return std::to_string(enabled) + " / " + std::to_string(packs->size()) + " ENABLED";
    };
    rows.push_back(std::move(row));
  }

  // One toggle row per installed DLC package (requires restart to change mounted Marketplace packages).
  for (const auto& pack : *packs) {
    MenuRow row;
    std::string label = ToUpperAscii(pack.display_name);
    if (!st.is_tu4_build && pack.requires_tu4) {
      label += " [TU4]";
    }
    row.label = TruncateLabel(std::move(label), 38);
    row.restart_required = true;
    const std::string pkg_id = pack.package_id;
    row.value = [pkg_id, saved_hidden] {
      return std::string(IsPackageHidden(saved_hidden(), pkg_id) ? "DISABLED" : "ENABLED");
    };
    row.adjust = [&config, &host_ui, pkg_id, saved_hidden](int) {
      const auto cur = saved_hidden();
      const bool now_hidden = !IsPackageHidden(cur, pkg_id);
      const auto next = SetPackageHidden(cur, pkg_id, now_hidden);
      config.Set("fh1_hidden_dlc", QuoteToml(FormatHiddenDlcList(next)));
      if (!config.Save()) {
        host_ui.ShowToast("DLC", "NOT SAVED", "COULD NOT WRITE FH1NX.TOML", nullptr);
      }
    };
    row.restart_pending = [pkg_id, saved_hidden] {
      return IsPackageHidden(saved_hidden(), pkg_id) != IsPackageHidden(g_boot_hidden_dlc, pkg_id);
    };
    rows.push_back(std::move(row));
  }

  std::vector<std::function<bool()>> pending_checks;
  for (const auto& row : rows) {
    if (row.restart_pending) pending_checks.push_back(row.restart_pending);
  }
  auto note = [pending_checks, st, pack_count = packs->size()] {
    for (const auto& check : pending_checks) {
      if (check()) return std::string("RESTART THE GAME TO APPLY DLC CHANGES");
    }
    if (!st.is_tu4_build && st.auto_extracted_tu4) {
      return std::string("TITLE UPDATE 4 WAS UNPACKED: RESTART THE GAME TO PLAY IT");
    }
    if (st.rejected_dlc > 0) {
      return std::string("A CORRUPT RALLY DUMP WAS SKIPPED — SEE FH1NX.LOG");
    }
    if (pack_count == 0) {
      return std::string("USE THE INSTALLER OR DROP DLC INTO /SWITCH/FH1-NX/DLC/");
    }
    return std::string();
  };

  auto screen = std::make_unique<MenuScreen>("DLC", std::move(rows), std::move(note));
  if (st.is_tu4_build) {
    screen->set_body("Title Update 4 active, with its own saves (fh1nx-tu4/). Rally and 1000 Club run natively. "
                     "Place DLC packs in /switch/fh1-nx/dlc/ using the web installer or raw Xbox 360 STFS files.");
  } else {
    screen->set_body("Base 0.0.0.10 build. Car packs work directly; 1000 Club and native Rally require Title "
                     "Update 4: its files go in /switch/fh1-nx/title-update-v4/. Place DLC in /switch/fh1-nx/dlc/.");
  }
  return screen;
}

}  // namespace fh1nx::dlc
