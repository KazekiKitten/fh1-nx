# FH1-nx Build & Optimization Pass — `veinte57` (Wave 7 + Full Forza Live Multiplayer Suite)

## Scope & Constraints
- **Performance & Visuals (Wave 7 preserved):** Full Switch LTO + PGO (`FH1_LTO=ON`, `FH1_PGO=use`, `FH1_GUEST_VOLATILE=OFF`) preserving all Wave 7 `GPU Commands` (`packed` window/event/wait chunks, `Skip3Guard` per-run fallback) and `GPU Recorder` (`TexturaResuelta` fast cache) wins, unchanged precompiled shader pack (`deko3d_glsl.bin` + `shadercache_dksh.bin`), and **zero steady-state overhead offline or during normal driving**.
- **Full Forza Live Multiplayer Suite (Phases 1–4):** All four phases of `ForzaHorizon1-ReImagined`'s Forza Live suite ported natively to Nintendo Switch (Base-disc `0.0.0.10`), strictly using:
  - Pinyon Shift's native `HostUi` for Settings & Social screens (zero ImGui).
  - Single-draw `fh1_fps_overlay` presenter for live gameplay HUD toasts (lock-free atomic fast path when FPS overlay is off).
  - Horizon OS native `swkbd` for all sign-in key, gamertag, server/room, chat, friend search, and Xbox 360 guest keyboard prompts.
  - Low-priority (`0x33`) Switch background threads for networking and Co-op sync.

---

## Summary of Changes

### Forza Live Phases 1–4 (see [online-switch.md](online-switch.md))
1. **Phase 1 — Core Networking, Ed25519 Identity, LSP Title Services & `ONLINE` Settings:**
   - Switch `libnx` sockets + `nifm` internet check + hardware `randomGet` CSPRNG (`app/src/live/platform_socket.{h,cpp}`).
   - Ed25519 `FORZA-ED25519-V1` signing & atomic `live_identity.txt` with `swkbd` Account Key import (`ed25519.h`, `live_signing.h`, `identity.{h,cpp}`, `live_auth.{h,cpp}`).
   - UDP peer relay, TCP Winsock, `"Turn10.Horizon"` HTTP/1.1 LSP proxy, Xbox LIVE sign-in/enumerator/RSA/`XeKeys`/`swkbd` overrides via `-fno-lto` strong symbols over `sdk-fh1nx` weak symbols (`net.cpp`, `live_tcp.{h,cpp}`, `live_lsp.cpp`, `xam_signin.cpp`, `xam_enumerate.cpp`, `xam_keyboard_nx.cpp`, `xecrypt_rsa.cpp`, `xekeys.cpp`).
2. **Phase 2 — Deko3d GPU Readback, Online Photo Mode & Storefront Livery Bake:**
   - On-demand synchronous Deko3d render-target readback (`src/renderer/fh1_dk_captura.cpp`, `app/src/live/readback_wait.{h,cpp}`, `app/src/live/photo_hooks.cpp`) for Community Photos (`WorldDepth` focus), 8.3 MP 3×3 Big Shot tiles, Storefront car/design thumbnails, and CPU DXT5 livery bake — zero per-frame cost when not capturing.
   - Online Photo Mode (`app/src/live/online_photo.h`).
3. **Phase 3 — Horizon World (8-Player Free Roam), Native Social Hub, Invites & HUD Toasts:**
   - Base-disc Horizon World hooks (`lobby_buckets.cpp`, `world_drop_in.cpp`, `world_events.cpp`, `ambient_leaderboard.cpp`, `world_challenge.cpp`, `challenge_hud.cpp`).
   - Social, Chat, Clubs & Game Invites (`live_xmsg.cpp`, `xam_loader_nx.cpp`, `live_friends.cpp`, `live_invites.cpp`, `live_input_nx.cpp`, `online_ui.cpp`) with **L3 hold (600 ms)** Social shortcut and **Minus + A / B** invite prompt.
   - Lock-free gameplay HUD toasts rendered in `fh1_fps_overlay` (`app/src/live/live_hud_state.cpp`, `app/src/fh1_fps_overlay_core.h`, `app/src/fh1_fps_overlay.cpp`).
4. **Phase 4 — Co-op Festival Career Progression Sync & Map-Card Event Launcher:**
   - Native in-game Co-op Festival career sync (`app/src/live/coop_grant_core.h`, `app/src/live/coop_grant_nx.{h,cpp}`): fetches `GET /coop/results` & confirms via `POST /coop/results/applied` (Ed25519 signed), applying XP, credits (less online winnings), career results, and unlocks directly through FH1's running SQLite 3.6.19 engine (`gamedb` + `Profile0_` tables) and `ForzaProfile` accessors on the title thread (`EnqueueHostGuestTask`) — zero external `libsqlite3` dependency.
   - Base-disc Co-op Festival map-card launcher (`app/src/live/coop_map_event_nx.cpp`): loads `career_event_activations.xml` (file `150`) in Co-op Festival worlds (playlist `20`), refreshes `MapInfo` (`sub_82557F50`), and adds **Minus (Select) — START CO-OP EVENT** to `CCareerEventDescription` Details cards (and `A` on sign-up cards) via `/event <id>`.

---

## Verification
- **All host test suites (`tools/tests/run_*.sh`):** **100% PASS** across all 27+ scripts, including:
  - `run_live_phase1_test.sh` (Ed25519 RFC 8032, `FORZA-ED25519-V1`, `LspTitleStream`, identity, `swkbd` UTF-8/UTF-16BE, BigNum RSA, loopback sockets)
  - `run_live_phase2_readback_test.sh` (`6/6 PASS`)
  - `run_live_phase3_test.sh` (`6/6 PASS`)
  - `run_live_phase4_coop_test.sh` (`6/6 PASS`: credit rounding, festival/street payout, online-paid deduction, JSON round-trip, career grant & locked-event preservation, clamping)
  - `run_fps_overlay_test.sh`, `run_host_config_fh1nx_test.sh`, `run_packed_record_stream_test.sh` (Wave 7), `run_wave3_test.sh`, `run_wave4_test.sh`.
- **Final LTO+PGO Linked ELF Symbol & Routing Audit (`out/nx-lto-novol/fh1nx`):**
  - **40/40** Forza Live Base-disc `sub_*` overrides verified strong `T` (`0` unrouted `__imp__sub_*` calls in `generated/default`).
  - **16/16** key Forza Live `__imp__*` kernel/XAM overrides verified strong `T` over `librexruntime.a` weak symbols.
  - `fh1nx.nro` verified valid `HOMEBREW` / `NRO0` header.

## Staged Artifacts (`.local/sd/switch/fh1-nx/`)

| File | Size | SHA256 |
| --- | ---: | --- |
| `fh1nx.nro` | 97,351,877 B (92.8 MiB) | `d153d581b2b6af6f55d1127adc22d89534060c4d8712807cceaff7d64f49097c` |
| `deko3d_glsl.bin` | 3,978,400 B (3.8 MiB) | `974c903ad930f3079fc799079be1050977dfc304f177864d63263a4dea71909b` |
| `shadercache_dksh.bin` | 53,188,392 B (50.7 MiB) | `7c20f9555929948bfaf857ed0eb7edc0311ae87c562acaabd3d7e15af3eb5131` |
| `fh1nx.toml` | 16,161 B | `a03e9c66565fea27922b06b9f6862259e2525475caa4bed2b5c25cabe13e7030` |
