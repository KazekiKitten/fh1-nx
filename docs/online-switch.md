# Forza Live Online & Multiplayer Suite on Nintendo Switch (`FH1-nx`)

`FH1-nx` implements the complete four-phase **Forza Live** multiplayer, social, storefront, photo, Horizon World, and Co-op Festival suite from `ForzaHorizon1-ReImagined` natively on Nintendo Switch (Base-disc `0.0.0.10`), using Pinyon Shift's native `HostUi`, the single-draw `fh1_fps_overlay` HUD presenter, and the Switch's native on-screen keyboard (`swkbd`).

## Design Principles

- **Zero Offline Overhead:** When `live_server` is empty (the default), zero background network threads, sockets, or polling loops run, and offline driving/frame-pacing performance (`veinte57` LTO+PGO) is untouched.
- **Zero ImGui:** All configuration, social screens (Friends, Requests, Add Friend/Search, Blocked, Chat, Car Club, Game Invites), and Co-op sync controls use native `pinyon_shift::hostui::HostUi`. In-gameplay notifications and challenge banners render inside `fh1_fps_overlay`'s single GPU draw call.
- **Native Switch `swkbd`:** Every text/key entry (Gamertag, Server Address, Room Name, Ed25519 Account Key import, Chat messages, Friend search, Storefront search/descriptions, and Xbox 360 `XamShowKeyboardUI` guest prompts) opens Horizon OS's native software keyboard.
- **Background Thread Isolation:** All Forza Live networking and Co-op sync threads run at Switch low priority (`0x33`) so they never preempt guest simulation or Deko3d GPU recording.

---

## Phase 1: Core Networking, Crypto, Identity, LSP Title Services & Online Settings

- **Switch Networking & Entropy (`app/src/live/platform_socket.{h,cpp}`):** `libnx` `socketInitializeDefault()` + `nifmInitialize(NifmServiceType_User)` Wi-Fi/internet check + hardware Security Engine `randomGet()` CSPRNG.
- **Ed25519 Identity (`app/src/live/ed25519.h`, `app/src/live/live_signing.h`, `app/src/live/identity.{h,cpp}`, `app/src/live/live_auth.{h,cpp}`):**
  - Stored atomically in `sdmc:/switch/fh1-nx/live_identity.txt` (XUID, Gamertag, 64-hex Ed25519 seed).
  - Supports `FORZA-ED25519-V1` signed HTTP/1.1 headers and UDP hello challenges.
  - Supports importing a PC `ForzaHorizon1-ReImagined` account via `Settings > ONLINE > ACCOUNT & SIGN-IN KEY > IMPORT ACCOUNT KEY` (`XUID:64-HEX-SEED` via `swkbd`).
- **Guest Kernel Overrides (`sdk-fh1nx` weak-bridge + `-fno-lto` strong overrides):**
  - `net.cpp`, `live_tcp.{h,cpp}`, `live_lsp.cpp`: UDP peer relay + TCP Winsock + `"Turn10.Horizon"` HTTP/1.1 LSP title service proxy (Leaderboards, Rivals, Storefront, Own Server).
  - `xam_signin.cpp`, `xam_enumerate.cpp`, `xam_keyboard_nx.cpp`, `xecrypt_rsa.cpp`, `xekeys.cpp`: Xbox LIVE sign-in state, friends/content enumeration, native `swkbd` guest keyboard, BigNum RSA (`XeCryptBnQw*`), and `XeKeys*` crypto.
- **Online Settings Page (`app/src/live/online_ui.{h,cpp}`):** Accessed via Pause/Settings `ONLINE` row (or `L + R + Minus`): Status, Online Mode (Offline / Public Forza Live / Own Server), Server Address, Room, Gamertag, Account & Sign-In Key, Online Photo Mode, Accept Game Invites, L3 + R3 Social Shortcut, Co-op Career Sync, Auto Co-op Career, Co-op Map Events, and Reconnect Now.

## Phase 2: Deko3d Synchronous GPU Readback, Online Photo Mode & Storefront Livery Bake

- **On-Demand Deko3d Readback (`src/renderer/fh1_dk_captura.cpp`, `app/src/live/readback_wait.{h,cpp}`, `app/src/live/photo_hooks.cpp`):**
  - Captures GPU render targets into guest memory only on explicit photo/thumbnail/livery triggers (`WorldDepth` focus, 8.3 MP 3×3 Big Shot tiles, Storefront car/design thumbnails).
  - Zero per-frame cost during normal driving.
- **Online Photo Mode (`app/src/live/online_photo.h`):** Enables Photo Mode inside online free roam and lobbies (single-frame shutter, Big Shot disabled online).
- **Storefront Livery Bake:** CPU DXT5 compression for uploaded Storefront vinyls/paint jobs.

## Phase 3: Horizon World (8-Player Free Roam), Social Hub, Invites & HUD Toasts

- **Horizon World Hooks (Base-disc `0.0.0.10`):**
  - `lobby_buckets.cpp`: 8-player Horizon World & Co-op Festival matchmaking buckets.
  - `world_drop_in.cpp`: Seamless drop-in free roam session joining.
  - `world_events.cpp`: Server-triggered world events (`/event <id>`), AI grid filling/difficulty scaling, CPU ready handling, and re-entrant kick guard.
  - `ambient_leaderboard.cpp`: Live world ambient leaderboard sync.
  - `world_challenge.cpp` + `challenge_hud.cpp`: Head-to-Head (`X` behind another player, `X` accept / `B` decline) and Co-op challenges with native HUD lines.
- **Social, Chat & Invites:**
  - `live_xmsg.cpp`, `xam_loader_nx.cpp`, `live_friends.cpp`, `live_invites.cpp`, `live_input_nx.cpp`.
  - Hold **L3 + R3 (600 ms)** anywhere in-game to open the native `HostUi` **SOCIAL** hub (Friends, Requests, Add Friend/Search/Room Roster, Blocked, Multi-Channel Chat, Car Club, Pending Game Invites).
  - Incoming game invites prompt on the HUD: hold **Minus + A** to join or **Minus + B** to decline.
- **Gameplay HUD Toasts (`app/src/live/live_hud_state.cpp`, `app/src/fh1_fps_overlay_core.h`, `app/src/fh1_fps_overlay.cpp`):**
  - Lock-free atomic fast path (`LiveHasHudToast()` / `LiveHudToastRevision()`) renders Forza Horizon-styled HUD toasts inside the presenter's single draw call even when the FPS overlay is turned off.

## Phase 4: Co-op Festival Career Progression Sync & Map-Card Event Launcher

- **Native In-Game Co-op Career Sync (`app/src/live/coop_grant_core.h`, `app/src/live/coop_grant_nx.{h,cpp}`):**
  - Fetches `GET /coop/results` and confirms applied IDs via `POST /coop/results/applied` using Ed25519-signed HTTP/1.1 on a low-priority background thread.
  - Applies career progression directly on FH1's title thread (`pinyon_shift::mod::EnqueueHostGuestTask`) using FH1's own running SQLite 3.6.19 engine (`gamedb` + `Profile0_` tables: `Career_EventResults`, `Career_RaceResults`, `CareerEventUnlocks`, `WristbandScoring`, `Rewards_EventUnlock`) and live `ForzaProfile` accessors (`Main/Credits`, `Main/XP`, `Main/OnlineWinnings`) — no external `libsqlite3.a` and no offline save decryption needed.
  - Matches `coop_grant.py` career math 1:1 (`RoundCredits`, festival & street `Payout`, `OnlinePaid` anti-double-pay deduction, unlocked-event gating so locked events remain on the server unconfirmed, and `MAX_XP`/`MAX_CREDITS` clamping).
  - Automatically triggers after returning from a Co-op Festival event round to free roam or upon leaving a Co-op Festival world, and can also be triggered manually in `Settings > ONLINE > CO-OP CAREER SYNC`.
- **Co-op Festival Map-Card Event Launcher (`app/src/live/coop_map_event_nx.cpp`):**
  - Base-disc hooks on `sub_825FC1D8` (loads resource file `150` `career_event_activations.xml` in Co-op Festival playlist 20), `sub_825576D8` (refreshes `MapInfo` via `sub_82557F50`), `CCareerEventDescription` (`sub_82688F58`, `sub_8268DA08`, `sub_8267C898`), and footer clear (`sub_827E7988`).
  - Displays unlocked festival event markers on the Co-op Festival map and adds **Minus (Select) — START CO-OP EVENT** on any event's Details card (and overrides `A` on sign-up cards) to start the event for the entire world via `/event <id>`.

---

## Configuration (`sdmc:/switch/fh1-nx/fh1nx.toml`)

All online settings are editable in-game via `Settings > ONLINE` and persisted to `fh1nx.toml`:

```toml
live_server = "forza-reimagined.playit.plus:56677" # empty "" = offline mode
live_signin = true
live_room = ""                                     # empty = public room
gamertag = ""
forza_online_photo = true
live_accept_invites = true
live_friends_pad_shortcut = true
coop_results = true
coop_map_events = true
```
