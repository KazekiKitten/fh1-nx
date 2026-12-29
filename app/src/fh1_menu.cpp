// FH1-nx: the settings menu on the Switch (fh1_menu.h).

#include "fh1_menu.h"

#include "fh1_menu_filas.h"

#include <chrono>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/graphics/graphics_system.h>
#include <rex/input/input_system.h>
#include <rex/kernel/xam/ui_provider.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_icon_cache.h>
#include <rex/ui/window.h>
#include <rex/ui/windowed_app_context.h>

#include "cheats.h"
#include "config/host_config.h"
#include "live/live.h"
#include "live/online_ui.h"
#include "pinyon_shift_runtime_hooks.h"
#include "ui/achievements_menu.h"
#include "ui/hostui/host_ui.h"
#include "ui/settings_menu.h"
#include "ui/xam_dialogs.h"

REXCVAR_DECLARE(bool, input_right_stick_triggers);  // the SDK's switch_input_driver.cpp

REXCVAR_DEFINE_BOOL(fh1_menu_combo, true, "FH1",
                    "The controller chord pad_chord_game_menu (L + R + Minus) opens the settings menu anywhere; B or "
                    "RESUME closes it (the pause menu's SETTINGS row opens it too: pinyon_shift_pause_settings)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace fh1nx {

MenuFh1::MenuFh1(rex::ReXApp& app, Partes partes, std::filesystem::path config_path)
    : app_(app), partes_(std::move(partes)), config_path_(std::move(config_path)) {}

MenuFh1::~MenuFh1() {
  if (dialogos_xam_) {
    rex::kernel::xam::SetXamUiProvider(nullptr);
    dialogos_xam_.reset();
  }
  forza::SetOpenFriendsHandler(nullptr);
  if (combo_registrado_) {
    rex::ui::UnregisterBind("bind_game_menu");
  }
  rex::ui::UnregisterBind("bind_stick_triggers");
  pinyon_shift::cheats::SetAppliedCallback(nullptr);
  PinyonShiftSetPauseSettingsHandler(nullptr);
  host_ui_.reset();  // before the drawer and the presenter go
}

void MenuFh1::Instalar() {
  // The SETTINGS row is pressed on a guest thread; the menu lives on the UI thread.
  PinyonShiftSetPauseSettingsHandler([this] {
    if (rex::ui::Window* window = partes_.window()) {
      window->app_context().CallInUIThreadDeferred([this] { Alternar(); });
    }
  });
  // XamShowFriendsUI / XamShowGameInviteUI / LiveOpenFriendsPage run on guest or net threads;
  // marshal to the UI thread and open the native HostUi Social screen.
  forza::SetOpenFriendsHandler([this](forza::LiveFriendsPage page) {
    if (rex::ui::Window* window = partes_.window()) {
      const int p = int(page);
      window->app_context().CallInUIThreadDeferred([this, p] { AbrirSocial(p); });
    }
  });
  if (REXCVAR_GET(fh1_menu_combo)) {
    rex::ui::RegisterBind("bind_game_menu", "F6", "Open the settings menu", [this] {
      if (rex::ui::Window* window = partes_.window()) {
        window->app_context().CallInUIThreadDeferred([this] { Alternar(); });
      }
    });
    combo_registrado_ = true;
  }
  // The SDK's input driver presses F8 for L + R + right stick click.
  rex::ui::RegisterBind("bind_stick_triggers", "F8", "Right stick as analog triggers", [this] {
    if (rex::ui::Window* window = partes_.window()) {
      window->app_context().CallInUIThreadDeferred([this] { AlternarGatillosStick(); });
    }
  });
  pinyon_shift::ui::ApplyMasterVolume();
  rex::cvar::RegisterChangeCallback("pinyon_shift_master_volume",
                                    [](std::string_view, std::string_view) { pinyon_shift::ui::ApplyMasterVolume(); });
  // The trainer, as PinyonShiftApp sets it up: SET CREDITS works while the game runs, and a cheat that applies once is
  // cleared from fh1nx.toml, or the next start would apply it again. Called on a guest thread.
  pinyon_shift::cheats::InstallChangeLog();
  pinyon_shift::cheats::SetAppliedCallback([this](std::string_view setting) {
    rex::ui::Window* window = partes_.window();
    if (!window) return;
    window->app_context().CallInUIThreadDeferred([this, name = std::string(setting)] {
      const bool credits = name == "cheat_set_credits";
      if (credits) rex::cvar::SetFlagByName(name, "-1");
      bool saved = CargarConfig();
      // The wristband applied is the one read at the start. Another one in the file is a later choice, for the next start.
      if (saved && !credits && config_->Get(name) != rex::cvar::GetFlagByName(name)) return;
      if (saved) {
        config_->Set(name, credits ? "-1" : "\"\"");
        saved = config_->Save();
      }
      if (!saved) REXLOG_ERROR("[menu] could not clear {} in fh1nx.toml: the next start applies it again", name);
    });
  });
}

bool MenuFh1::CargarConfig() {
  if (!config_) {
    config_ = std::make_unique<pinyon_shift::config::HostConfig>(config_path_);
  }
  return config_->Load();
}

void MenuFh1::AlternarGatillosStick() {
  const char* const valor = REXCVAR_GET(input_right_stick_triggers) ? "false" : "true";
  rex::cvar::SetFlagByName("input_right_stick_triggers", valor);
  bool guardado = CargarConfig();
  if (guardado) {
    config_->Set("input_right_stick_triggers", valor);
    guardado = config_->Save();
  }
  REXLOG_INFO("[menu] input_right_stick_triggers = {}{}", valor, guardado ? "" : " (NOT saved to fh1nx.toml)");
  if (AsegurarHostUi()) {
    host_ui_->ShowToast("RIGHT STICK TRIGGERS", REXCVAR_GET(input_right_stick_triggers) ? "ON" : "OFF",
                        guardado ? "L + R + RIGHT STICK CLICK" : "COULD NOT WRITE FH1NX.TOML ON THE SD CARD", nullptr);
  }
}

bool MenuFh1::AsegurarHostUi() {
  if (no_disponible_) return false;
  auto fallar = [this](const char* por_que) {
    no_disponible_ = true;
    REXLOG_WARN("[menu] {}: the host UI is not available this session", por_que);
    return false;
  };
  rex::Runtime* runtime = partes_.runtime();
  rex::ui::Presenter* presenter =
      runtime && runtime->graphics_system() ? runtime->graphics_system()->presenter() : nullptr;
  if (!presenter || !partes_.drawer() || !partes_.window()) {
    REXLOG_WARN("[menu] presentation is not ready yet");
    return false;
  }
  if (!CargarConfig()) {
    return fallar(("cannot read " + config_path_.string()).c_str());
  }
  if (!host_ui_) {
    host_ui_ = std::make_unique<pinyon_shift::hostui::HostUi>(
        app_, *presenter, *partes_.drawer(), *partes_.window(),
        static_cast<rex::input::InputSystem*>(runtime->input_system()), partes_.game_data_root());
  }
  return true;
}

void MenuFh1::AbrirSocial(int page) {
  if (!AsegurarHostUi()) return;
  auto screen = forza::ui::CreateSocialScreen(*host_ui_, static_cast<forza::LiveFriendsPage>(page));
  if (!screen) return;
  if (host_ui_->is_open()) {
    host_ui_->Push(std::move(screen));
  } else if (!host_ui_->Open(std::move(screen))) {
    no_disponible_ = true;
    REXLOG_WARN("[menu] the game's UI fonts or textures did not load (game_root/media/ui)");
  }
}

void MenuFh1::InstalarSistema() {
  rex::Runtime* runtime = partes_.runtime();
  if (dialogos_xam_ || !runtime || !runtime->kernel_state() || !AsegurarHostUi()) return;
  // Without the fonts HostUi shows nothing and a message box would answer itself: the SDK's own boxes stay.
  std::error_code ec;
  if (const auto fuentes = partes_.game_data_root() / "media" / "ui" / "Fonts.zip";
      !std::filesystem::is_regular_file(fuentes, ec)) {
    REXLOG_WARN("[menu] no {}: the achievement list is not available", fuentes.string());
    return;
  }
  iconos_logros_ = std::make_unique<rex::ui::AchievementIconCache>(partes_.drawer(), runtime);
  dialogos_xam_ = pinyon_shift::ui::CreateXamDialogs(*host_ui_, [this, runtime] {
    return pinyon_shift::ui::CreateAchievementsScreen(
        runtime->kernel_state()->achievements(),
        [this](const rex::system::AchievementInfo& logro) { return iconos_logros_->GetIcon(logro); });
  });
  rex::kernel::xam::SetXamUiProvider(dialogos_xam_.get());
}

void MenuFh1::Alternar() {
  const int64_t ahora_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
  if (!menu::AlternarFueraDeRebote(ahora_ms, ultimo_alternar_ms_)) {
    return;
  }
  ultimo_alternar_ms_ = ahora_ms;
  if (host_ui_ && host_ui_->is_open()) {
    host_ui_->Close();
    return;
  }
  if (!AsegurarHostUi()) return;
  pinyon_shift::ui::SettingsServices services;
  services.trainer = true;  // the TRAINER row, shown while cheats are on
  if (!host_ui_->Open(pinyon_shift::ui::CreateSettingsMenu(*host_ui_, *config_, std::move(services)))) {
    no_disponible_ = true;
    REXLOG_WARN("[menu] the game's UI fonts or textures did not load (game_root/media/ui)");
  }
}

}  // namespace fh1nx
