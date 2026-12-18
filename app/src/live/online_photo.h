// FH1-nx: Online photo mode (Base disc) - one-frame shutter in online free roam & lobbies.
#pragma once

#include <cstddef>
#include <cstdint>

namespace forza::online_photo {

// Online session types where the stock pause menu hides Photo Mode (Horizon World, lobbies, events).
constexpr bool IsOnlineType(uint32_t type) { return type == 6 || type == 13 || type == 18; }

// Where the online Photo Mode entry belongs in the Base-disc pause list: before the first of
// the post-Photo-Mode actions (5, 7, 11, 12), or at the end.
template <typename Ids>
size_t RowPosition(const Ids& ids) {
  size_t i = 0;
  for (const auto id : ids) {
    if (id == 5 || id == 7 || id == 11 || id == 12) return i;
    ++i;
  }
  return i;
}

struct Accumulation {
  bool send = true;
  uint32_t samples = 0;
};

class Shutter {
 public:
  Accumulation Request(uint32_t samples, uint32_t mode, bool camera) {
    if (mode == 1) {
      held_ = true;  // Shutter taken: hold until Photo Mode returns to the camera.
    } else if (!camera) {
      held_ = false;  // Photo Mode's own preview: back in the camera.
    } else if (held_) {
      return {false, samples};  // Suppress world camera updates that would restart the shutter.
    }
    return {true, samples > 1 ? 1u : samples};
  }
  bool Held() const { return held_; }
  void Reset() { held_ = false; }

 private:
  bool held_ = false;
};

bool Enabled();
bool Active();
void OnCameraScreen(uint32_t state);

}  // namespace forza::online_photo
