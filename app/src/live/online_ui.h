// FH1-nx: Native HostUi screens for Online Settings (Phase 1), Social/Friends/Chat/Clubs/Invites
// (Phase 3), and Co-op Festival Sync (Phase 4) using Pinyon Shift's HostUi & Switch native swkbd.
#pragma once

#include <memory>

#include "config/host_config.h"
#include "live/live.h"
#include "ui/hostui/host_ui.h"
#include "ui/hostui/menu.h"

namespace forza::ui {

inline constexpr const char* kPublicForzaLiveServer = "forza-reimagined.playit.plus:56677";

// Settings -> ONLINE page (MenuScreen rendered natively via HostUi).
std::unique_ptr<pinyon_shift::hostui::MenuScreen> CreateOnlineSettingsScreen(
    pinyon_shift::hostui::HostUi& host_ui, pinyon_shift::config::HostConfig& config);

// Settings -> ONLINE -> SERVERS page (native HostUi Server Browser with signed /servers.json & live ping).
std::unique_ptr<pinyon_shift::hostui::MenuScreen> CreateServerBrowserScreen(
    pinyon_shift::hostui::HostUi& host_ui, pinyon_shift::config::HostConfig& config);

// Opens a specific Social page directly (Friends, Requests, AddFriend, Blocked, Chat, Clubs, Invites).
std::unique_ptr<pinyon_shift::hostui::MenuScreen> CreateSocialScreen(
    pinyon_shift::hostui::HostUi& host_ui, LiveFriendsPage page);

}  // namespace forza::ui
