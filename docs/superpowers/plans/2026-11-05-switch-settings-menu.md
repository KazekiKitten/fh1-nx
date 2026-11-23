# Switch Settings Menu Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Pinyon Shift's in-game settings menu opens on the Switch (pause menu SETTINGS row and L + R + Minus), shows
only rows that work there plus new PERFORMANCE and DEVELOPER pages, and saves to `/switch/fh1-nx/fh1nx.toml`.

**Architecture:** The Switch build's app is `Fh1NxApp` (app/src/main.cpp, a plain `rex::ReXApp`); `PinyonShiftApp`
(app/pinyon/src/pinyon_shift_app.cpp) is not compiled for the Switch, which is why nothing handles the SETTINGS row
there. A new `fh1nx::MenuFh1` (app/src/fh1_menu.cpp) does on the Switch what PinyonShiftApp::EnsureHostUi and
OpenSettingsMenu do on PC: one `HostConfig` on the loaded config path, one `HostUi`, the pause handler, a combo poller.
The FH1-nx rows are data tables (app/src/fh1_menu_filas.h) that settings_menu.cpp turns into pages.

**Tech Stack:** C++20, devkitA64 GCC 16, libnx (`PadState`), the SDK's rex::ui (Presenter, ImmediateDrawer, Window),
Pinyon Shift's hostui and config::HostConfig.

**Spec:** docs/superpowers/specs/2026-11-05-switch-settings-menu-design.md

## Global Constraints

- No FH1 file in the NRO or the repository; the host UI reads fonts and textures from `game_data_root()` at runtime.
- The PC build of settings_menu.cpp is unchanged: every Switch difference is under `#if defined(__SWITCH__)`.
- No cost while the menu is closed: the combo poller wakes at most 10 times a second and does nothing else.
- Saving edits lines in place and appends missing keys at the end; it never deletes lines (FULL race detail writes -1).
- Settings: `pinyon_shift_pause_settings` (exists) gates the SETTINGS row; new `fh1_menu_combo` (bool, default true,
  kRequiresRestart, category "FH1") gates the combo.
- The DEVELOPER page is shown in every build, public releases included.
- Builds: tell the user and wait for their go before any `cmake --build`/ninja of the Switch target; this work is one
  batched build. Commits only when the user asks.
- Ryujinx is for debugging only, never for performance numbers.

## Review Focus

- A setting whose name is the prefix of another (`fh1_mosaico_efecto_primero` and `..._verificar`): editing one must
  never touch the other. Test in Task 1.
- A commented-out line (`# fh1_dk_perfil_gpu_s = 20`) is not the setting: Get returns the live value, Set appends a
  new line. Test in Task 1.
- A player whose `game_root` is the asset pack (`game_root.nxpack`, no loose `media/ui`): HostUi::Open fails; the
  SETTINGS press and the combo must log once and leave the game running, never hang. Check in Task 4.
- The combo pressed during loading, a race or a replay: the menu opens, the game gets no pad input while it is open,
  and the press that closes it does not reach the game. Check in Task 4.
- Quitting the game with the menu open or after opening it: no crash at exit (HostUi released before the drawer and
  presenter). Check in Task 4.

---

### Task 1: HostConfig edits on fh1nx.toml (host test)

**Files:**
- Create: `tools/tests/host_config_fh1nx_test.cpp`
- Create: `tools/tests/run_host_config_fh1nx_test.sh`
- Test data: a copy of `app/fh1_switch.toml` made by the script into the scratch directory, never the staged file

**Interfaces:**
- Consumes: `pinyon_shift::config::GetValue(std::string_view text, std::string_view name) -> std::optional<std::string>`
  and `SetValue(std::string_view text, std::string_view name, std::string_view literal) -> std::string`
  (app/pinyon/src/config/host_config.h).
- Produces: nothing for later tasks; it pins the saving rules the menu relies on.

- [ ] **Step 1: Write the test** (assert-based `main`, returns 0 on success), with these cases:
  - `SetValue(t, "fh1_mosaico_efecto_primero", "false")` on a text holding both `fh1_mosaico_efecto_primero = true`
    and `fh1_mosaico_efecto_primero_verificar = 300`: the first line reads `= false`, the `_verificar` line is
    byte-identical, every `#` comment line is byte-identical, the line count is unchanged.
  - `GetValue(t, "fh1_dk_perfil_gpu_s")` on a text whose only mention is `# fh1_dk_perfil_gpu_s = 20` is nullopt, and
    `SetValue` then appends `fh1_dk_perfil_gpu_s = 0` as the last line, keeping the comment.
  - `SetValue(t, "fh1_limite_fps", "\"60\"")` then `GetValue` gives `60` (quotes removed).
  - `SetValue(t, "fh1_publico_cantidad", "-1")` on the staged-style line `fh1_publico_cantidad = 0.5`: `GetValue` gives
    `-1`.
  - The whole `app/fh1_switch.toml` read from argv[1]: setting each of the PERFORMANCE and DEVELOPER keys of Task 2's
    tables once leaves every line that does not start with one of those keys byte-identical.
- [ ] **Step 2: Write the runner**: `g++ -std=c++20 -I app/pinyon/src` the test with `app/pinyon/src/config/host_config.cpp`
  and a one-function stub of `pinyon_shift::platform::ReplaceFileAtomically` (in the test file), output in the
  session scratchpad; run it with `app/fh1_switch.toml`.
- [ ] **Step 3: Run it**: `bash tools/tests/run_host_config_fh1nx_test.sh`. Expected: `host_config fh1nx: all passed`,
  exit 0. If a case fails, the bug is in HostConfig's rules: stop and report it, do not change host_config.cpp in
  this plan without the user.

### Task 2: The FH1-nx row tables and the Switch pages

**Files:**
- Create: `app/src/fh1_menu_filas.h` (data only, no rex includes)
- Modify: `app/pinyon/src/ui/settings_menu.cpp` (Display, Graphics, Controls, Root; new Performance and Developer)
- Modify: `tools/tests/host_config_fh1nx_test.cpp` (Task 1's whole-file case reads the keys from these tables)

**Interfaces:**
- Produces, in `namespace fh1nx::menu`:
  - `struct OpcionFila { const char* etiqueta; std::array<std::pair<const char*, const char*>, 4> valores; };`
    (unused pairs `{nullptr, nullptr}`; literals as TOML, strings quoted)
  - `struct Fila { const char* etiqueta; std::array<OpcionFila, 9> opciones; };` (unused options have `etiqueta == nullptr`)
  - `inline constexpr std::array kRendimiento = {...};` the PERFORMANCE rows below, in this order
  - `struct Interruptor { const char* etiqueta; const char* cvar; };` and `inline constexpr std::array kDesarrollo = {...};`
- Consumes: `SettingsPages::Setting(std::string label, std::vector<Choice> choices)`, `Toggle(label, name, inverted)`,
  `Page(label, member)` (settings_menu.cpp).

PERFORMANCE rows (labels in the menu's capitals; values exactly these literals):

| Label | Choices: label -> {cvar = literal} |
|---|---|
| FRAME RATE LIMIT | 30 -> `fh1_limite_fps = "30"`; 60 -> `"60"`; UNLIMITED -> `"unlimited"` |
| RESOLUTION | AUTO -> `fh1_resolucion_interna = "automatico"`; 720P -> `"1280x720"`; 1080P -> `"1920x1080"`; 576P -> `"1024x576"`; SCENE 630P -> `"escena_1120x630"`; SCENE 576P -> `"escena_1024x576"`; SCENE 540P -> `"escena_960x540"` |
| ANTI-ALIASING | FXAA -> `fh1_antialiasing = "fxaa"`; OFF -> `"off"` |
| AI CAR DETAIL | RELEASE -> `fh1_coches_ia_lod_min = 2`, `fh1_coches_lod_cerca = 8.0`, `fh1_coches_lod_lejos = 13.0`, `fh1_coches_lod_muy_lejos = 25.0`; FULL -> all four `-1` |
| AI PHYSICS | FAST -> `fh1_fisica_ia_factor = 2.0`; FULL -> `1.0` |
| RACE DETAIL | REDUCED -> `fh1_publico_cantidad = 0.5`, `fh1_publico_sprites_distancia = 0.6`, `fh1_trafico_lod_distancia = 0.6`, `fh1_hierba_distancia = 0.6`; FULL -> all four `-1` |

TREE SHADOWS is `Toggle("TREE SHADOWS", "fh1_sombras_sin_vegetacion", /*inverted=*/true)` after the table rows.

DEVELOPER switches (each a `Toggle` with the cvar as its label's note): `fh1_mosaico_efecto_primero`,
`fh1_dk_mezcla_mult_saltar`, `gpu_reuse_census`, `fh1_recortes_ab`, `fh1_dk_tope_registros_ab`,
`fh1_nativo_sombra_minimo`; and two `Setting` rows: GPU PROFILE EVERY (`fh1_dk_perfil_gpu_s` OFF `0` / 20 S `20` /
60 S `60`) and FIRST TILE CHECKS (`fh1_mosaico_efecto_primero_verificar` 0 / 300).

- [ ] **Step 1: Extend Task 1's test**: its whole-file case iterates `kRendimiento` and `kDesarrollo` instead of a
  hand list, and asserts: every `Fila` has at least 2 options; no cvar appears in both tables; every label is
  upper case.
- [ ] **Step 2: Run it**: `bash tools/tests/run_host_config_fh1nx_test.sh`. Expected: compile error (no
  fh1_menu_filas.h).
- [ ] **Step 3: Write `app/src/fh1_menu_filas.h`** with the tables above.
- [ ] **Step 4: Run it again.** Expected: `host_config fh1nx: all passed`.
- [ ] **Step 5: settings_menu.cpp, under `#if defined(__SWITCH__)` only:**
  - `Display()`: leave out FULLSCREEN, MONITOR, WINDOW SIZE, VSYNC, OUTPUT SCALING, SHARPENING, the HDR rows and
    HDR CALIBRATION; keep FIELD OF VIEW, the camera rows, GAME FRAME RATE LIMIT is replaced by PERFORMANCE's row
    (leave it out), HUD.
  - `Graphics()`, `Controls()`: leave out rows whose settings are PC-only (window, SDL pads, keyboard, DualSense,
    wheel); a page left with no rows is not added to Root.
  - New `std::unique_ptr<MenuScreen> Performance()` and `Developer()` building rows from the tables
    (`Choice{label, {{cvar, literal}...}}` for each `OpcionFila`), each with `RestartNote(rows)` as its note.
  - `Root()`: PERFORMANCE right after RESUME; DEVELOPER last; MODS, TRAINER and CHEATS left out.
- [ ] **Step 6: Syntax-check settings_menu.cpp with the Switch flags** (the ninja command of its `.obj` in
  out/nx-lto-novol with `-fsyntax-only`, `-flto*`/`-fprofile-*`/`-o`/`-MD...` removed, as done for
  fh1_dk_graphics.cpp on 2026-11-05). Expected: exit 0, no errors.

### Task 3: The menu on the Switch (MenuFh1) and the combo

**Files:**
- Create: `app/src/fh1_menu.h`, `app/src/fh1_menu.cpp`
- Modify: `app/src/main.cpp` (OnConfigurePaths keeps `paths.config_path`; OnPostSetup creates and installs the menu;
  OnShutdown releases it first)
- Modify: `app/CMakeLists.txt` (fh1_menu.cpp in the Switch sources)

**Interfaces:**
- Consumes: `hostui::HostUi(rex::ReXApp&, rex::ui::Presenter&, rex::ui::ImmediateDrawer&, rex::ui::Window&,
  rex::input::InputSystem*, std::filesystem::path game_data_root)`, `HostUi::Open(std::unique_ptr<MenuScreen>) -> bool`,
  `HostUi::is_open()`, `HostUi::Close()`; `config::HostConfig(std::filesystem::path)`, `Load() -> bool`;
  `ui::CreateSettingsMenu(hostui::HostUi&, config::HostConfig&, SettingsServices = {})`;
  `PinyonShiftSetPauseSettingsHandler(std::function<void()>)` (pinyon_shift_runtime_hooks.cpp; declare it where its
  header does); `ReXApp::runtime()`, `window()`, `immediate_drawer()`, `game_data_root()`;
  `window()->app_context().CallInUIThreadDeferred(std::function<void()>)`.
- Produces, in `namespace fh1nx`:
  - `class MenuFh1 { public: MenuFh1(rex::ReXApp& app, std::filesystem::path config_path); ~MenuFh1(); void Instalar(); void Alternar(); };`
    `Instalar` registers the pause handler (calls `Alternar` through CallInUIThreadDeferred) and starts the combo
    thread when `fh1_menu_combo`; `Alternar` (UI thread) closes an open menu or opens CreateSettingsMenu, creating
    HostConfig (Load) and HostUi on first use like PinyonShiftApp::EnsureHostUi (pinyon_shift_app.cpp:842);
    the destructor stops the thread, sets the handler to nullptr and releases HostUi.

- [ ] **Step 1: Write fh1_menu.h/.cpp.** The combo thread: its own libnx `PadState` (`padInitializeDefault`,
  `padUpdate`, `padGetButtons`), every 100 ms; when L, R and Minus are all held and were not all held at the last poll,
  `CallInUIThreadDeferred([this]{ Alternar(); })`. A failed HostConfig::Load or HostUi::Open logs
  `[menu] ...: the settings menu is not available` once and returns; nothing retries every frame.
- [ ] **Step 2: Wire main.cpp**: `OnConfigurePaths` stores `paths.config_path` in a member (after
  MigrarNombresAntiguos); `OnPostSetup` makes `menu_ = std::make_unique<fh1nx::MenuFh1>(*this, config_path_)` and
  `menu_->Instalar()`; `OnShutdown` resets `menu_` before `fh1nx::pgo::Stop()`.
- [ ] **Step 3: Add `fh1_menu_combo`** (REXCVAR_DEFINE_BOOL in fh1_menu.cpp, values in Global Constraints) and a
  commented line for it in `app/fh1_switch.toml` and the staged `.local/sd/switch/fh1-nx/fh1nx.toml`.
- [ ] **Step 4: Syntax-check** fh1_menu.cpp and main.cpp with the Switch flags (as Task 2 Step 6). Expected: exit 0.

### Task 4: Build, Ryujinx check, stage

**Files:** none new; `docs/progress.md` (one section), `.local/sd/switch/fh1-nx` (staging).

- [ ] **Step 1: Tell the user the build is ready and wait for their go** (with whatever else is batched in it).
- [ ] **Step 2: Build** out/nx-lto-novol; check the 22 self-branches are the same functions as race2's
  (`tools/find_self_loops.py`), and both TexturaDk `operator[]` calls in PrepararTextura store their key slot.
- [ ] **Step 3: Ryujinx (debugging only)**, with a copy of the staged SD folder, never the user's SD card:
  - pause menu > SETTINGS opens the menu (log `ui.pause_settings.open`); L + R + Minus opens and closes it;
  - PERFORMANCE, DEVELOPER and every kept page draw, with FH1's font;
  - one change of each kind is written to the copy's fh1nx.toml in place (diff against the copy before: one line);
  - with the menu open the car does not move on pad input; the press that closes it does not open the pause menu;
  - quit from the HOME menu with the menu open: no crash in the log.
  Expected: all five hold; anything else is fixed before staging.
- [ ] **Step 4: Stage** the NRO as `fh1nx.nro` (and under its own name), the previous one as `fh1nx-prev.nro`; ELF
  to `.local/elf`; a progress.md section with the build's checks and what to try on the console.
