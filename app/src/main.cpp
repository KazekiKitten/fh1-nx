// Forza Horizon 1 for the Nintendo Switch (FH1-nx): the ReXGlue application object.
//
// The generated game on the merged SDK, Pinyon Shift's host code (app/pinyon) and, from Step 3, the deko3d renderer.

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/device_assignment.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/ui/imgui_dialog.h>

#include "pinyon_shift_init.h"

#include "fh1_dk_graphics.h"
#include "fh1_ajustes_graficos.h"
#include "fh1_camara_inmersiva.h"
#include "fh1_ctb_triggers.h"
#include "fh1_dlc.h"
#include "fh1_re_fixes.h"
#include "fh1_pgo.h"
#include "fh1_menu.h"
#include "fh1_fps_overlay.h"
#include "fh1_orphan_funcs.h"
#include "fh1_perfil.h"
#include "fh1_code_blocks.h"
#include "fh1_small_alloc.h"
#include "fh1_system_language.h"
#include "fh1_thread_entries.h"
#include "fh1_tu4_addresses.h"
#include "fh1_tu4_launch_core.h"
#include "cheats.h"
#include "ui/music.h"
#include "live/live.h"

#include "fh1_builtin_config.h"  // generated from app/fh1_switch_defaults.toml and app/fh1_switch.toml (CMake)

#if defined(__SWITCH__)
REXCVAR_DECLARE(std::string, switch_guest_priority_entries);
REXCVAR_DECLARE(std::string, switch_system_core_entries);
REXCVAR_DECLARE(uint32_t, switch_system_core_guest_entry);
#endif

#if defined(__SWITCH__) && !defined(__SWITCH2__)  // FollowSystemLanguage
#include <switch.h>
REXCVAR_DECLARE(uint32_t, user_language);
REXCVAR_DECLARE(uint32_t, user_country);
#endif

#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 port has no fault to recover from
#include <rex/cvar.h>
REXCVAR_DEFINE_BOOL(fh1_prefetch_selftest, true, "FH1",
                    "Run one intentional faulting speculative read at startup to verify rex_spec_load exception "
                    "handling (set false on Ryujinx)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
extern "C" uint32_t RexSpecLoadSelfTest(void);
// The game runs on handled faults, and libnx hands none to the program while a debugger is attached unless this is set.
// Switch Frame Tap and Atmosphere's cheats attach as one. "used": the SDK reads it from assembly, which LTO cannot see.
extern "C" {
__attribute__((used)) uint32_t __nx_exception_ignoredebug = 1;
}
#endif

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
    // Every controller plays as user 0, the only one signed in (as PinyonShiftApp::OnPreSetup does): with the SDK's
    // one user a pad, a Pro Controller connected beside the handheld's Joy-Cons was user 1 and got NO GAMER PROFILES.
    config.input_factory = [base = config.input_factory](bool tool_mode) {
      auto input = base(tool_mode);
      if (auto* system = dynamic_cast<rex::input::InputSystem*>(input.get())) {
        system->SetDeviceAssignment(std::make_unique<rex::input::SharedAssignment>());
      }
      return input;
    };
  }

  // Without --game_data_root: game_root/ next to the NRO (sdmc:/switch/fh1-nx/game_root), the folder itself or only
  // its asset pack (game_root.nxpack + .nxidx, the SDK's pack_device.h). An explicit path wins.
  void OnConfigurePaths(rex::PathConfig& paths) override {
    MigrarNombresAntiguos(paths.config_path);
    config_path_ = paths.config_path;  // the settings menu edits the file this build loads (fh1nx.toml)
    const auto folder = rex::filesystem::GetExecutableFolder();
    if (paths.game_data_root.empty() && !folder.empty()) {
      std::error_code ec;
      auto pack = folder / "game_root";
      pack += ".nxpack";
      if (std::filesystem::is_regular_file(folder / "game_root" / "default.xex", ec) ||
          std::filesystem::is_regular_file(pack, ec)) {
        paths.game_data_root = folder / "game_root";
      }
    }
    // Configure Title Update 4 update_data_root (xex_apply_patches + own save folder on TU4 builds).
    fh1nx::dlc::ConfigurePaths(paths, folder);
    own_saves_ = paths.user_data_root;
    // Cheats play a copy of this version's saves (as PinyonShiftApp::OnConfigurePaths does). Without the copy they stay
    // off, and the player's own saves are used. fh1nx.toml is only loaded after this, so the setting is read from it here.
    if (pinyon_shift::cheats::Requested() ||
        fh1nx::tu4::TomlValue(rex::path_to_utf8(config_path_), "pinyon_shift_cheats") == "true") {
      if (const std::string modded = fh1nx::tu4::CheatSaves(rex::path_to_utf8(own_saves_)); !modded.empty()) {
        paths.user_data_root = rex::to_path(modded);
        pinyon_shift::cheats::SetProfileIsolated();
      }
    }
  }

  // The PGO-instrumented build (FH1_PGO=generate) saves its counts to pgo/ every 2 minutes, when the game loses focus
  // (HOME menu: it may be closed from there) and at exit. Nothing in other builds.
  void OnPostSetup() override {
    fh1nx::RegisterOrphanFunctions(runtime()->function_dispatcher());
    fh1nx::PatchMotionBlurStencilThreshold();
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    if (REXCVAR_GET(fh1_prefetch_selftest)) {
      const uint32_t v = RexSpecLoadSelfTest();
      REXLOG_INFO("[prefetch] RexSpecLoadSelfTest -> 0x{:08X} ({})", v,
                  v == 0 ? "speculative load handler active" : "unexpected");
    }
#endif
    REXLOG_INFO("{}", fh1::code_blocks::Note());
    fh1::small_alloc::Enable();
    fh1nx::pgo::Start();
    fh1nx::ctb::Start();  // analog L2/R2 through Controller ToolBox, if the console has it
    // Marketplace DLC root, raw STFS auto-import, hidden DLC filter, and base Rally adapter overlay. The player's own
    // saves: packs installed there are not copied to the cheats' profile.
    fh1nx::dlc::InitializeRuntime(runtime(), rex::filesystem::GetExecutableFolder(), own_saves_, game_data_root());
    // Immersive camera overlay (fh1_immersive_camera, on by default).
    fh1nx::camara::InitializeRuntime(runtime(), rex::filesystem::GetExecutableFolder(),
                                     game_data_root());
    // Native Forza Horizon-styled FPS overlay (fh1_fps_overlay.h): single draw in the presenter, touch-draggable.
    fh1::fps_overlay::Configurar(game_data_root(), config_path_, [this] { return window(); });
    // Pinyon Shift's settings menu: the pause menu's SETTINGS row and L + R + Minus (fh1_menu.h).
    menu_ = std::make_unique<fh1nx::MenuFh1>(
        *this,
        fh1nx::MenuFh1::Partes{[this] { return runtime(); }, [this] { return window(); },
                               [this] { return immediate_drawer(); }, [this] { return game_data_root(); }},
        config_path_);
    menu_->Instalar();
    // Your music: the host music player (pinyon_shift_music* settings, AUDIO page), decoded on its own thread and
    // mixed into SwitchAudioSystem's audout output; its cvar callbacks run on the UI thread.
    pinyon_shift::music::Install([this](std::function<void()> task) {
      if (window()) window()->app_context().CallInUIThreadDeferred(std::move(task));
    });
  }
  // renut-nx's profiler window (fh1_show_profiler, the settings menu's DEVELOPER page).
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override { fh1::perfil::Instalar(drawer); }
  void OnPreLaunchModule() override {
    if (menu_) menu_->InstalarSistema();
  }
  void OnWindowFocusChanged(bool focused) override {
    if (!focused) {
      fh1nx::pgo::DumpNow();
    } else {
      forza::LiveResumed(1.0);
    }
  }
  void OnShutdown() override {
    fh1nx::dlc::TitleUpdateRuns();  // closed by the player, however early
    pinyon_shift::music::Shutdown();  // stops the player thread before the audio system and cvar registry go
    forza::LiveShutdown();
    fh1::fps_overlay::Apagar();
    menu_.reset();  // its host UI before the presenter and the drawer go
    fh1::perfil::Desinstalar();  // before the drawer the window removes itself from
    fh1nx::pgo::Stop();
    fh1nx::ctb::Stop();
  }

  void OnPostInitLogging() override {
    fh1nx::dlc::LogProgram();
    TranslateThreadSettings();
    FollowSystemLanguage();
    fh1::ajustes::PedirPerfilGpu();
    if (claves_migradas_) {
      REXLOG_INFO("config: {} setting(s) renamed from nfsmw_ to fh1_ in {}", claves_migradas_,
                  rex::path_to_utf8(migrado_.filename()));
    }
    if (pinyon_shift::cheats::Enabled()) {
      REXLOG_INFO("cheats: on, playing the modded profile {}", rex::path_to_utf8(user_data_root()));
    } else if (pinyon_shift::cheats::Requested()) {
      REXLOG_ERROR("cheats: off, {} could not be copied to the modded profile (SD card full?)",
                   rex::path_to_utf8(own_saves_));
    }
  }

 private:
  // fh1nx.toml may hold the other program's thread addresses (fh1_thread_entries.h). Before the first guest thread, when
  // the SDK reads them.
  static void TranslateThreadSettings() {
#if defined(__SWITCH__)
    constexpr bool kTu4 = FH1_IS_TITLE_UPDATE_V4;
    for (auto* list : {&REXCVAR_GET(switch_guest_priority_entries), &REXCVAR_GET(switch_system_core_entries)}) {
      if (std::string own = fh1nx::TranslateThreadEntries(*list, kTu4); own != *list) {
        REXLOG_INFO("threads: {} -> {} (fh1nx.toml has the other version's addresses)", *list, own);
        *list = std::move(own);
      }
    }
    auto& mixer = REXCVAR_GET(switch_system_core_guest_entry);
    mixer = fh1nx::TranslateThreadEntry(mixer, kTu4);
#endif
  }
  // Until the player chooses a language (PROFILE page, fh1nx.toml), the game takes the console's; it was always
  // English. Not saved, so a later change of the console's language counts too.
  static void FollowSystemLanguage() {
#if defined(__SWITCH__) && !defined(__SWITCH2__)
    const bool chosen = rex::cvar::GetFlagSource("user_language") != rex::cvar::Source::kDefault ||
                        rex::cvar::GetFlagSource("user_country") != rex::cvar::Source::kDefault;
    u64 letters = 0;  // LanguageCode: up to 8 letters in a u64, the rest zeros
    Result rc = setInitialize();
    if (R_SUCCEEDED(rc)) {
      rc = setGetSystemLanguage(&letters);
      setExit();
    }
    if (R_FAILED(rc)) REXLOG_WARN("language: the console did not say its own (0x{:X})", rc);
    char code[sizeof(letters) + 1] = {};
    std::memcpy(code, &letters, sizeof(letters));
    const auto [language, country] =
        fh1nx::StartLanguage({REXCVAR_GET(user_language), REXCVAR_GET(user_country)}, chosen, code);
    REXCVAR_GET(user_language) = language;
    REXCVAR_GET(user_country) = country;
    REXLOG_INFO("language: console \"{}\", {} -> user_language {}, user_country {}", code,
                chosen ? "the player's choice" : "no choice", language, country);
#endif
  }
  // The renderer's settings were named nfsmw_* (from nfsmw-nx) until 2026-10-26 and are fh1_* now. A player's
  // fh1nx.toml with the old keys is rewritten once, before the SDK reads it, so their values carry over.
  void MigrarNombresAntiguos(const std::filesystem::path& archivo) {
    std::error_code ec;
    if (archivo.empty() || !std::filesystem::is_regular_file(archivo, ec)) {
      return;
    }
    std::ifstream entrada(archivo, std::ios::binary);
    std::string texto{std::istreambuf_iterator<char>(entrada), std::istreambuf_iterator<char>()};
    entrada.close();
    static constexpr std::string_view kAntiguo = "nfsmw_";
    size_t linea = 0;
    uint32_t cambios = 0;
    while (linea < texto.size()) {
      size_t clave = texto.find_first_not_of(" \t", linea);
      if (clave != std::string::npos && texto.compare(clave, kAntiguo.size(), kAntiguo) == 0) {
        texto.replace(clave, kAntiguo.size(), "fh1_");
        ++cambios;
      }
      const size_t fin = texto.find('\n', linea);
      linea = fin == std::string::npos ? texto.size() : fin + 1;
    }
    if (!cambios) {
      return;
    }
    std::ofstream salida(archivo, std::ios::binary | std::ios::trunc);
    salida.write(texto.data(), std::streamsize(texto.size()));
    claves_migradas_ = cambios;
    migrado_ = archivo;
  }

  uint32_t claves_migradas_ = 0;
  std::filesystem::path migrado_;
  std::filesystem::path config_path_;
  std::filesystem::path own_saves_;  // user_data_root without cheats
  std::unique_ptr<fh1nx::MenuFh1> menu_;
};

}  // namespace

REX_DEFINE_APP(fh1nx, Fh1NxApp::Create)
