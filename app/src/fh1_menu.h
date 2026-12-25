// FH1-nx: Pinyon Shift's settings menu on the Switch (docs/superpowers/specs/2026-11-05-switch-settings-menu-design.md).
//
// On PC PinyonShiftApp creates the host UI and registers the pause menu's SETTINGS handler; that file is not part of the
// Switch build, so Fh1NxApp keeps one MenuFh1 that does both, edits the config file the build loaded (fh1nx.toml) and
// answers the SDK's controller chord bind_game_menu (pad_chord_game_menu = "LB+RB+BACK" in fh1_switch_defaults.toml;
// fh1_menu_combo).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace rex {
class ReXApp;
class Runtime;
}
namespace rex::kernel::xam {
class XamUiProvider;
}
namespace rex::ui {
class AchievementIconCache;
class ImmediateDrawer;
class Window;
}
namespace pinyon_shift::config {
class HostConfig;
}
namespace pinyon_shift::hostui {
class HostUi;
}

namespace fh1nx {

class MenuFh1 {
 public:
  // ReXApp's accessors are protected: the app hands them over.
  struct Partes {
    std::function<rex::Runtime*()> runtime;
    std::function<rex::ui::Window*()> window;
    std::function<rex::ui::ImmediateDrawer*()> drawer;
    std::function<std::filesystem::path()> game_data_root;
  };
  MenuFh1(rex::ReXApp& app, Partes partes, std::filesystem::path config_path);
  // Unregisters the chord's bind and the pause handler and releases the host UI (on the UI thread, at shutdown).
  ~MenuFh1();

  // After the app's setup: the SETTINGS handler, the chord's bind when fh1_menu_combo, the master volume.
  void Instalar();
  // UI thread: closes the open menu, or opens the settings menu (the host UI and the config on first use).
  void Alternar();
  // UI thread: turns input_right_stick_triggers on or off, saves it and says so on screen (L + R + right stick click).
  void AlternarGatillosStick();
  // UI thread: opens a Forza Live Social screen directly in HostUi (Friends/Chat/Clubs/Invites).
  void AbrirSocial(int page);
  // Before the game starts, when the kernel exists: HostUi shows the system dialogs the game opens. Without it the SDK
  // has nothing to show for the ACHIEVEMENTS row of the pause menu.
  void InstalarSistema();

 private:
  bool CargarConfig();  // fh1nx.toml as it is on the card now
  bool AsegurarHostUi();
  rex::ReXApp& app_;
  Partes partes_;
  std::filesystem::path config_path_;
  std::unique_ptr<pinyon_shift::config::HostConfig> config_;
  std::unique_ptr<rex::ui::AchievementIconCache> iconos_logros_;  // outlives the screens of host_ui_
  std::unique_ptr<pinyon_shift::hostui::HostUi> host_ui_;
  std::unique_ptr<rex::kernel::xam::XamUiProvider> dialogos_xam_;  // opens its screens on host_ui_
  bool no_disponible_ = false;  // logged once; nothing retries
  bool combo_registrado_ = false;
  int64_t ultimo_alternar_ms_ = -1;  // fh1nx::menu::AlternarFueraDeRebote
};

}  // namespace fh1nx
