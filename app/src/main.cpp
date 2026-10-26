// Forza Horizon 1 for the Nintendo Switch (FH1-nx): the ReXGlue application object.
//
// The generated game on the merged SDK, Pinyon Shift's host code (app/pinyon) and, from Step 3, the deko3d renderer.

#include <filesystem>
#include <system_error>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/rex_app.h>

#include "pinyon_shift_init.h"

#include "fh1_dk_graphics.h"

#include "fh1_builtin_config.h"  // generated from app/fh1_switch_defaults.toml and app/fh1_switch.toml (CMake)

namespace {

class Fh1NxApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Fh1NxApp>(new Fh1NxApp(ctx, "fh1nx", PPCImageConfig));
  }

  std::string_view BuiltInConfig() const override { return kFh1BuiltInConfig; }
  std::string_view DefaultConfigFile() const override { return kFh1PlayerConfig; }

  // Step 3: the deko3d renderer is the graphics system (fh1_dk_graphics.h), so the GPU plugin is not loaded.
  // fh1_renderer = "null" keeps the SDK's null backend (gpu_plugin / gpu_backend in fh1_switch_defaults.toml).
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (fh1nx::Deko3dActivo()) {
      config.graphics = std::make_unique<fh1nx::Deko3dGraphicsSystem>();
      REXLOG_INFO("graphics: deko3d renderer");
    }
  }

  // Without --game_data_root: game_root/ next to the NRO (sdmc:/switch/fh1-nx/game_root), the folder itself or only
  // its asset pack (game_root.nxpack + .nxidx, the SDK's pack_device.h). An explicit path wins.
  void OnConfigurePaths(rex::PathConfig& paths) override {
    if (!paths.game_data_root.empty()) {
      return;
    }
    const auto folder = rex::filesystem::GetExecutableFolder();
    if (folder.empty()) {
      return;
    }
    std::error_code ec;
    auto pack = folder / "game_root";
    pack += ".nxpack";
    if (std::filesystem::is_regular_file(folder / "game_root" / "default.xex", ec) ||
        std::filesystem::is_regular_file(pack, ec)) {
      paths.game_data_root = folder / "game_root";
    }
  }
};

}  // namespace

REX_DEFINE_APP(fh1nx, Fh1NxApp::Create)
