#pragma once

#include <functional>
#include <memory>

namespace rex::system {
class AchievementManager;
struct AchievementInfo;
}

namespace rex::ui {
class ImmediateTexture;
}

namespace pinyon_shift::hostui {
class MenuScreen;
}

namespace pinyon_shift::ui {

using AchievementIcon =
    std::function<rex::ui::ImmediateTexture*(const rex::system::AchievementInfo&)>;

// The title's achievements (NP-5.3): one row per achievement with its
// gamerscore, dimmed while it is locked, the focused one's description under
// the list, and the unlocked count and gamerscore in the title. `icon` gives
// a row its picture; without it the rows have none.
std::unique_ptr<hostui::MenuScreen> CreateAchievementsScreen(
    const rex::system::AchievementManager& achievements, AchievementIcon icon = nullptr);

}  // namespace pinyon_shift::ui
