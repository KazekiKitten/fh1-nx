// FH1-nx: Native game CHudCombinedNotificationControl hook for Horizon World Head-to-Head
// challenges (Base disc addresses: sub_827ED4D8, sub_827E8000, sub_827E8098, sub_827EF050).
// Uses Forza Horizon's own native HUD bindings and SHOW/HIDE animations — zero ImGui.

#include "../fh1_tu4_addresses.h"
#include "challenge_hud.h"
#include "guest_memory_nx.h"

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#if FH1_IS_TITLE_UPDATE_V4

#include "live.h"

namespace forza {

void ChallengeHudShow(const std::string& title, const std::string& body, double seconds, bool log,
                      challenge_hud::Actions) {
  if (log) REXLOG_INFO("HUD: {} | {}", title, body);
  LivePushHudToast(title, body, static_cast<int>(seconds * 1000.0));
}

void ChallengeHudClear() {}

}  // namespace forza

#else

extern "C" REX_FUNC(__imp__sub_827ED4D8);
extern "C" REX_FUNC(__imp__sub_827E8000);
extern "C" REX_FUNC(__imp__sub_827E8098);
extern "C" REX_FUNC(__imp__sub_827EF050);

namespace {
using namespace forza::challenge_hud;

Mailbox g_mailbox;

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint32_t Read(uint8_t* base, uint32_t address) {
  const auto* p = forza::GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
void Write(uint8_t* base, uint32_t address, uint32_t value) {
  auto* p = forza::GuestPtr(base, address);
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(value >> (24 - i * 8));
}
void Timer(uint8_t* base, uint32_t control, float seconds) {
  uint32_t bits;
  std::memcpy(&bits, &seconds, 4);
  Write(base, control + 0xA4, bits);
}

// Guest UI thread only
uint32_t g_owner = 0;
uint64_t g_bound_revision = 0;

class Native {
 public:
  Native(const PPCContext& ctx, uint8_t* base) : ctx_(ctx), base_(base) {
    ctx_.r1.u64 = ctx.r1.u32 - 0x400;
  }
  ~Native() {
    if (scratch_) REX_KERNEL_MEMORY()->SystemHeapFree(scratch_);
  }

  uint32_t Call(uint32_t address, uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) {
    PPCFunc* fn = rex::runtime::ResolveIndirectFunction(address);
    if (!fn) return 0;
    ctx_.r3.u64 = a;
    ctx_.r4.u64 = b;
    ctx_.r5.u64 = c;
    ctx_.r6.u64 = d;
    fn(ctx_, base_);
    return ctx_.r3.u32;
  }

  bool Binding(uint32_t binding, const std::string& value) {
    if (!Call(0x82E73BB8, binding)) return false;
    if (!scratch_) scratch_ = REX_KERNEL_MEMORY()->SystemHeapAlloc(1024);
    if (!scratch_) return false;
    const auto text = Text(value);
    for (size_t i = 0; i < text.size(); ++i) {
      auto* p = forza::GuestPtr(base_, scratch_ + 16 + uint32_t(i * 2));
      p[0] = uint8_t(text[i] >> 8);
      p[1] = uint8_t(text[i]);
    }
    auto* end = forza::GuestPtr(base_, scratch_ + 16 + uint32_t(text.size() * 2));
    end[0] = end[1] = 0;
    const uint32_t object = Call(0x82C0F6C0, 16);
    if (!object) return false;
    Write(base_, object, 0x82001684);
    Write(base_, object + 4, 0);
    Write(base_, object + 8, 0);
    Write(base_, object + 12, 0);
    Call(0x82CAC2C8, object, scratch_ + 16, uint32_t(text.size()));
    Call(0x82D35328, scratch_, object);
    Call(0x82E78BA0, binding, scratch_);
    Call(0x82DE7330, scratch_);
    return true;
  }

  uint32_t Element(uint32_t control, const std::string& path) {
    if (!scratch_) scratch_ = REX_KERNEL_MEMORY()->SystemHeapAlloc(1024);
    if (!scratch_ || path.size() >= 400) return 0;
    const auto native = Read(base_, control + 0x54);
    const auto scene = Read(base_, native + 8);
    const auto engine = Call(Read(base_, Read(base_, scene) + 0x1C), scene);
    std::memcpy(forza::GuestPtr(base_, scratch_ + 544), path.c_str(), path.size() + 1);
    return Call(0x82E72E68, engine, Read(base_, native + 12), scratch_ + 544);
  }

  void Texture(uint32_t control, uint32_t material, const char* uri) {
    const auto scene = Read(base_, Read(base_, control + 0x54) + 8);
    Write(base_, scratch_ + 512, 0);
    Write(base_, scratch_ + 516, material);
    Write(base_, scratch_ + 520, scene);
    std::memcpy(forza::GuestPtr(base_, scratch_ + 544), uri, std::strlen(uri) + 1);
    Call(0x82E773F0, scratch_ + 512, scratch_ + 544, 0, 8);
  }

  void Retain(uint32_t resource) {
    if (resource) Call(Read(base_, Read(base_, resource) + 8), resource);
  }
  void Drop(uint32_t resource) {
    if (resource) Call(Read(base_, Read(base_, resource) + 12), resource);
  }

 private:
  PPCContext ctx_;
  uint8_t* base_;
  uint32_t scratch_ = 0;
};

struct Icon {
  uint32_t element = 0, model = 0, texture_slot = 0, resource = 0;
  std::array<uint32_t, 5> saved{};
};
std::array<Icon, 2> g_icons;
constexpr std::array<uint32_t, 5> kIconFields{0x0C, 0x10, 0x24, 0x28, 0xE0};

void Dirty(uint8_t* base, uint32_t model) {
  forza::GuestPtr(base, model + 0xFB)[0] |= 0xA0;
}

void RestoreIcons(Native& ui, uint8_t* base) {
  for (auto& icon : g_icons) {
    if (!icon.model) continue;
    for (size_t i = 0; i < kIconFields.size(); ++i) {
      Write(base, icon.model + kIconFields[i], icon.saved[i]);
    }
    const auto opacity = ui.Call(0x82F2DDC8, icon.element, 0x0191C315);
    if (opacity) {
      uint32_t bits = Read(base, opacity + 4);
      float value;
      std::memcpy(&value, &bits, 4);
      value *= 0.01f;
      std::memcpy(&bits, &value, 4);
      Write(base, icon.model + 0xE0, bits);
    }
    Dirty(base, icon.model);
    const auto current = Read(base, icon.texture_slot);
    if (current != icon.resource) {
      ui.Retain(icon.resource);
      Write(base, icon.texture_slot, icon.resource);
      ui.Drop(current);
    }
    ui.Drop(icon.resource);
    icon = {};
  }
}

void NoticeIcons(Native& ui, uint8_t* base, uint32_t control, Actions actions) {
  if (actions == Actions::kNone) {
    RestoreIcons(ui, base);
    return;
  }
  for (size_t i = 0; i < g_icons.size(); ++i) {
    auto& icon = g_icons[i];
    if (!icon.model) {
      const std::string path =
          std::string("parent.State.DoubleTape.Icons.") + (i ? "MailIcon" : "MiscIcon");
      const auto element = ui.Element(control, path);
      const auto material = ui.Element(control, path + ".Material8333");
      if (!element || !material) {
        RestoreIcons(ui, base);
        return;
      }
      const auto object = Read(base, Read(base, material + 4));
      const auto textures = Read(base, object + 0xDC);
      if (!textures || Read(base, object + 0xE0) <= textures) {
        RestoreIcons(ui, base);
        return;
      }
      icon.element = element;
      icon.model = Read(base, element + 4);
      icon.texture_slot = Read(base, textures) + 0xF4;
      icon.resource = Read(base, icon.texture_slot);
      for (size_t n = 0; n < kIconFields.size(); ++n) {
        icon.saved[n] = Read(base, icon.model + kIconFields[n]);
      }
      ui.Retain(icon.resource);
      ui.Texture(control, material,
                 i ? "GAME:\\Media\\UI\\Textures\\Horizon\\Controller\\B_Button.tga"
                   : "GAME:\\Media\\UI\\Textures\\Horizon\\Controller\\X_Button.tga");
    }
    const std::array<float, 5> buttons{
        i ? -37.0f : -142.0f, -14.0f, 0.23333333f, 0.23333333f,
        i && actions != Actions::kAnswer ? 0.0f : 1.0f};
    for (size_t n = 0; n < kIconFields.size(); ++n) {
      uint32_t value;
      std::memcpy(&value, &buttons[n], 4);
      Write(base, icon.model + kIconFields[n], value);
    }
    Dirty(base, icon.model);
  }
}

void Release(PPCContext& ctx, uint8_t* base, uint32_t control) {
  if (g_owner != control) return;
  Native ui(ctx, base);
  RestoreIcons(ui, base);
  g_owner = 0;
  g_bound_revision = 0;
}

void Tick(PPCContext& ctx, uint8_t* base, uint32_t control) {
  const auto now = Now();
  auto message = g_mailbox.Read(now);
  Native ui(ctx, base);
  if (!message) {
    if (g_owner == control) {
      ui.Call(0x827EB0D0, control, 0);
      Release(ctx, base, control);
    }
    return;
  }
  if (g_owner != control && Read(base, control + 0xA0) != 0) return;
  const bool start = (g_owner != control);
  if (start || g_bound_revision != message->revision) {
    const auto lines = NativeLines(*message);
    if (!ui.Binding(control + 0x6C, lines.caption) ||
        !ui.Binding(control + 0x78, lines.headline)) {
      return;
    }
    if (start) {
      ui.Call(0x827E8150, control, 0);
      const auto show = Read(base, 0x83304D68);
      ui.Call(0x82E74FC8, control, show);
      Write(base, control + 0xA0, 1);
      Write(base, control + 0xA8, 0);
      Write(base, control + 0xAC, 0);
      g_owner = control;
    }
    g_bound_revision = message->revision;
  }
  NoticeIcons(ui, base, control, message->actions);
  Timer(base, control, float(message->until - now) / 1000.0f);
}

}  // namespace

namespace forza {

void WorldChallengeHudTick(PPCContext&, uint8_t*);

void ChallengeHudShow(const std::string& title, const std::string& body, double seconds, bool log,
                      challenge_hud::Actions actions) {
  if (log) REXLOG_INFO("HUD: {} | {}", title, body);
  g_mailbox.Show(title, body, seconds, Now(), actions);
}

void ChallengeHudClear() { g_mailbox.Clear(); }

}  // namespace forza

extern "C" REX_FUNC(sub_827ED4D8) {
  const auto control = ctx.r3.u32;
  if (g_owner == control) Timer(base, control, 60.0f);
  __imp__sub_827ED4D8(ctx, base);
  forza::WorldChallengeHudTick(ctx, base);
  Tick(ctx, base, control);
}

extern "C" REX_FUNC(sub_827E8000) {
  Release(ctx, base, ctx.r3.u32);
  __imp__sub_827E8000(ctx, base);
}

extern "C" REX_FUNC(sub_827E8098) {
  Release(ctx, base, ctx.r3.u32);
  __imp__sub_827E8098(ctx, base);
}

extern "C" REX_FUNC(sub_827EF050) {
  Release(ctx, base, ctx.r3.u32);
  __imp__sub_827EF050(ctx, base);
}

#endif  // FH1_IS_TITLE_UPDATE_V4
