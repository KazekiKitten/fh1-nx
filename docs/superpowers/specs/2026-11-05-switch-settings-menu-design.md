# The Switch settings menu: design (2026-11-05)

## Intent

An in-game settings menu on the console, for players and for the developer. Players change the everyday options
without editing a file; the developer flips the test switches of each build (today hand-edited in `fh1nx.toml`)
from the couch. It looks like Forza Horizon's own pause menu.

The user's reference was JetSetRadioFuture-Unleashed-NX's menu (tabs, rows, a help panel, a button bar; their
screenshots in ~/Port/sample). They chose to build on the menu FH1-nx already inherits from Pinyon Shift instead of a
new JSRF-layout menu (see Approaches).

## Goals

- The pause menu's SETTINGS row opens the settings menu on the Switch (today it shows "Multiplayer unavailable...").
- A button combo opens it where there is no pause menu.
- Only rows that do something on the Switch are shown.
- A Performance page with the player options below; a Developer page with the test switches.
- Every change is saved to the file the Switch build reads, `/switch/fh1-nx/fh1nx.toml`, keeping its comments.

## Non-goals

- A JSRF-style tabbed layout or a help panel (approach B, not chosen).
- Shadow quality or shadow distance settings: only tree shadows on/off for now (the user, 2026-11-05).
- Touch input, the PC pages' rows, mods and the trainer on the Switch.
- Shipping any FH1 asset: the menu already reads the fonts and textures from the player's own `game_root`.

## Anti-goals

- A menu that changes a setting the running game silently ignores: a row whose setting only applies at startup says
  RESTART (the menu's existing badge).
- A save that loses the comments or the order of `fh1nx.toml`, or writes a file the Switch build never reads.
- Any cost while the menu is closed (the frame rate is the project's main problem).

## Constraints

- The public repository and releases: no FH1 file in the NRO (the menu loads them at runtime, as on PC).
- `fh1nx.toml` is the player's file from the installer (app/fh1_switch.toml + app/fh1_release.toml): unknown keys are
  added at its end, existing lines are edited in place (HostConfig::SetValue already does both).
- Builds are batched and announced before they start (the user's rule); this work goes into a big build with its
  own settings to turn it off.

## What exists today

- `app/pinyon/src/ui/hostui/`: Pinyon Shift's host UI. FH1's vector fonts (vector_font.cpp), its .xds textures
  (xds_texture.cpp) and button glyphs (pad_glyphs.cpp), drawn through rex::ui::ImmediateDrawer, which the deko3d
  build provides (src/renderer/fh1_dk_presentador.h, ProveedorDeko3d::CreateImmediateDrawer). Never seen on the
  console.
- `app/pinyon/src/ui/settings_menu.cpp` (2,187 lines): pages DISPLAY, GRAPHICS, AUDIO, CONTROLS, PROFILE (and
  ACHIEVEMENTS, MODS); rows are `Setting(label, {choice: {cvar: literal}})`, `Toggle`, `Page`; RESTART badges by the
  cvar's lifecycle; every change saved at once through config::HostConfig with a backup first.
- The pause hook: `pinyon_shift_pause_settings` (default true) renames the offline pause menu's MULTIPLAYER row to
  SETTINGS (string override, works on the console) and `PinyonShiftPauseSettingsActivate` (generated code at
  loc_82739DB0) calls the handler `PinyonShiftApp` registers (pinyon_shift_app.cpp, PinyonShiftSetPauseSettingsHandler).
  On the console the press falls through to the stock case: no "ui.pause_settings.open" event in any session log.
  The hook returns false when the cvar is off, no handler is registered, or r31's vtable is not 0x8205109C.
- HostConfig's path is `<state>/config/pinyon_shift.toml` (pinyon_shift_app.cpp:550); the Switch build loads
  `/switch/fh1-nx/fh1nx.toml` ("Loaded config" in every log).

## Approaches

- **A. Fix and extend the inherited Pinyon Shift menu (chosen).** Most of it exists and it looks exactly like FH1;
  it is a single list per page, not JSRF's layout, and uses FH1's fonts and textures from the game files.
- B. A new JSRF-style Dear ImGui menu (ImGui already draws on deko3d here) in Forza colours with the system font:
  the layout of the user's samples and no game assets, but 1,500-2,000 new lines and a second menu.
- C. Pinyon's drawing engine restyled into the JSRF layout: the most work, no gain over B.

The user picked A.

## The design

### 1. Opening it

- Why the SETTINGS press is not handled on the Switch (found while planning): the Switch build's app is `Fh1NxApp`
  (app/src/main.cpp, a plain rex::ReXApp); pinyon_shift_app.cpp is not compiled, so nothing creates the host UI or
  registers the pause handler. The fix is to do that in Fh1NxApp (plan Task 3).
- EnsureHostUi needs the presenter, the immediate drawer and the window: check each exists in the deko3d build when
  the menu opens; the host UI's textures and fonts load from `game_root`.
- A button combo for screens without a pause menu: **L + R + Minus** (my call: not used by FH1 together, and Minus
  alone is the game's Back), through the SDK's controller chord (pad_chord_game_menu), which hides those buttons from
  the game while all three are held. B on the root screen, or RESUME, closes the menu (the game, and so the chord,
  reads no input while it is open). Found in review, 2026-11-05.
- While the menu is open, the game does not see the pad (the host UI already takes input on PC; check on the Switch).

### 2. Pages on the Switch

- Hide the rows that do nothing on the console: FULLSCREEN, MONITOR, WINDOW SIZE, VSYNC, OUTPUT SCALING, SHARPENING,
  the HDR rows and HDR CALIBRATION, keyboard bindings, MODS, the trainer. One `#if` per row group (or a `switch_build`
  flag in SettingsServices), so the PC build is unchanged.
- Keep what works on the console after a check: AUDIO (master volume), FIELD OF VIEW and the camera rows,
  ACHIEVEMENTS, PROFILE (save backups) if the paths resolve on the SD card. A kept row that turns out not to work is
  hidden, not fixed, in this work.

### 3. PERFORMANCE (new page, players)

| Row | Choices | Setting(s) | Applies |
|---|---|---|---|
| FRAME RATE LIMIT | 30 / 60 / UNLIMITED | `fh1_limite_fps` | by the cvar's lifecycle |
| RESOLUTION | the allowed values of `fh1_resolucion_interna`, in plain words (AUTO, 720P, 1080P, ...) | `fh1_resolucion_interna` | most RESTART |
| ANTI-ALIASING | FXAA / OFF | `fh1_antialiasing` | lifecycle |
| AI CAR DETAIL | RELEASE (the release toml's values) / FULL (the game's) | `fh1_coches_ia_lod_min`, `fh1_coches_lod_cerca`, `fh1_coches_lod_lejos`, `fh1_coches_lod_muy_lejos` | lifecycle |
| AI PHYSICS | FAST (`fh1_fisica_ia_factor` 2) / FULL (1) | `fh1_fisica_ia_factor` | lifecycle |
| RACE DETAIL | REDUCED (the staged test values) / FULL (-1 in each: the game's own values; a save never deletes lines) | `fh1_publico_cantidad`, `fh1_publico_sprites_distancia`, `fh1_trafico_lod_distancia`, `fh1_hierba_distancia` | RESTART (they are kRequiresRestart) |
| TREE SHADOWS | ON / OFF | `fh1_sombras_sin_vegetacion` (inverted: ON = false) | lifecycle |

The exact choice values come from each cvar's `.allowed()` list and its current default; the builder reads them in
the code. A row shows CUSTOM when the file holds a value none of its choices sets (the menu does this already).

### 4. DEVELOPER (new page, the test panel)

- One row per FH1-nx test switch, ON/OFF (or its few values), with the cvar's own description as the row's note.
  Today: `fh1_mosaico_efecto_primero`, `fh1_mosaico_efecto_primero_verificar`, `fh1_dk_mezcla_mult_saltar`,
  `gpu_reuse_census`, `fh1_dk_perfil_gpu_s`, `fh1_recortes_ab`, `fh1_dk_tope_registros_ab`, `fh1_nativo_sombra_minimo`.
- New switches are added here as they are created: the list is one table in one file, so adding a row is one line.
- Last on the root screen, under its own heading, so players can ignore it. In every build, public releases
  included (the user, 2026-11-05).

### 5. Saving

- On the Switch, HostConfig's path is the file the build loaded (`/switch/fh1-nx/fh1nx.toml`), not
  `<state>/config/pinyon_shift.toml`. The backup HostConfig makes before the first save goes beside it.
- Saves edit lines in place and append missing keys at the end (existing behaviour); the comments stay.
- A save that fails (SD card full, read-only) shows the menu's error note and changes nothing.
- The schema check (EnsureSupportedConfig) lives in pinyon_shift_app.cpp, which the Switch does not build: it never
  touches `fh1nx.toml` (found while planning).

### 6. Settings to turn it off

- `pinyon_shift_pause_settings` (exists): the SETTINGS row.
- A new `fh1_menu_combo` (bool, default true): the L + R + Minus combo.

## Verification

- Host: the page tables build on the PC build unchanged (the `#if`s); a unit test of SetValue on a copy of the staged
  `fh1nx.toml` (each row's keys edited in place, comments and order kept).
- Ryujinx (debugging only): the SETTINGS row opens the menu, the combo opens and closes it, each page draws, a change
  is written to fh1nx.toml.
- Console: the user opens it from the pause menu and with the combo in free roam and in a race, changes one live and
  one RESTART setting, restarts, and the change holds.

## Left to the builder

- The plain-word labels of the resolution choices, and each row's note text (short, in the menu's capitals).
- Whether hidden PC rows use `#if` or a services flag.
- The order of the root screen's pages (DEVELOPER last is fixed).
- How the combo is read (the host UI's input path or the SDK's input system), as long as it costs nothing while the
  menu is closed.
