// FH1-nx: Switch DLC & Title Update 4 runtime manager and native HostUi Settings > DLC page.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace rex {
struct PathConfig;
class Runtime;
}  // namespace rex

namespace pinyon_shift::config {
class HostConfig;
}
namespace pinyon_shift::hostui {
class HostUi;
class MenuScreen;
}

namespace fh1nx::dlc {

struct InstalledPack {
  std::string package_id;
  std::string display_name;
  uint32_t license_mask = 0;
  bool requires_tu4 = false;
};

struct RuntimeStatus {
  bool is_tu4_build = false;
  bool tu4_files_present = false;
  std::filesystem::path update_root;
  std::filesystem::path dlc_root;
  uint32_t auto_imported_dlc = 0;
  uint32_t rejected_dlc = 0;
  bool auto_extracted_tu4 = false;
  bool pre_v4_backup_created = false;
};

// Called during OnConfigurePaths: configures Title Update 4 update_data_root (auto-extracting a raw STFS TU4
// package if placed in title-update-v4/) and, on TU4 builds, enables xex_apply_patches and moves the saves to their own
// folder, fh1nx-tu4/, copied once from the base game's.
void ConfigurePaths(rex::PathConfig& paths, const std::filesystem::path& app_folder);

// Logs which program runs (the base game or Title Update 4: each has its own ELF for crash reports) and why.
void LogProgram();

// Title Update 4 program: this start got to a running game, so it does not count as a failed one (fh1_tu4_launch_core.h).
void TitleUpdateRuns();

// Called during OnPostSetup: resolves the shared Switch DLC root (sdmc:/switch/fh1-nx/dlc or user_data_root fallback),
// auto-imports any raw Xbox 360 STFS DLC packages dropped into dlc/ or dlc/import/, sets ContentManager's marketplace
// root + hidden package list, and mounts the built-in Rally overlay on base builds when applicable.
void InitializeRuntime(rex::Runtime* runtime, const std::filesystem::path& app_folder,
                       const std::filesystem::path& user_data_root,
                       const std::filesystem::path& game_data_root);

// Lists all installed FH1 Marketplace DLC packages under the active DLC root (sorted by display name).
std::vector<InstalledPack> ListInstalledPacks();

// Current runtime status (build version, TU4 presence, DLC root, auto-import counts).
RuntimeStatus Status();

// Native HostUi screen for Settings > DLC (title update status, Treasure Map toggle, installed DLC enable/disable).
std::unique_ptr<pinyon_shift::hostui::MenuScreen> CreateDlcSettingsScreen(
    pinyon_shift::hostui::HostUi& host_ui, pinyon_shift::config::HostConfig& config);

}  // namespace fh1nx::dlc
