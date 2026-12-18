// FH1-nx: Co-op Festival map event markers and map-card launcher (Base-disc 0.0.0.10).
// Ported from ForzaHorizon1-ReImagined/forza-recomp/src/hooks/coop_map_event.cpp to Base-disc:
//   1. sub_825FC1D8: in Co-op Festival free roam (playlist 20, race type 18), refreshes MapInfo
//      (sub_82557F50) and loads file 150 (career_event_activations.xml) via sub_828BCFC0.
//   2. sub_825576D8: when a CMapEntityActivity marker (0x8201D470) for a career event activity
//      (0x82006724) has null map info (+0x40), refreshes MapInfo once per marker-count change.
//   3. CCareerEventDescription (vtable 0x8203BB7C):
//      - sub_82688F58 (bind): offers Minus/SELECT "START CO-OP EVENT" on map Details cards, or
//        replaces A on sign-up cards to start the event for the whole world via /event <id>.
//      - sub_8268DA08 (input): handles Minus/SELECT on map Details card, or A (0x5C) / blocks
//        Rivals (0x98) on sign-up card.
//      - sub_8267C898 (dtor): clears active card tracking.
//      - sub_827E7988 (footer clear): restores SELECT "START CO-OP EVENT" after the map clears
//        the Details card's footer for its own prompts.

#include "../fh1_tu4_addresses.h"
#include "guest_memory_nx.h"
#include "live.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

REXCVAR_DEFINE_BOOL(coop_map_events, true, "Network/Forza Live",
                    "Co-op Festival: show festival event markers on the map and start events "
                    "for the world from their Details card (Minus/Select)");

#if FH1_IS_TITLE_UPDATE_V4

namespace forza {
void CoopMapEventPad(uint16_t) {}
}  // namespace forza

#else

extern "C" REX_FUNC(__imp__sub_825FC1D8);
extern "C" REX_FUNC(__imp__sub_825576D8);
extern "C" REX_FUNC(__imp__sub_82688F58);
extern "C" REX_FUNC(__imp__sub_8268DA08);
extern "C" REX_FUNC(__imp__sub_8267C898);
extern "C" REX_FUNC(__imp__sub_827E7988);

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t guest_address);
}

namespace forza::coop_map_event {
namespace {

// Verified FH1 Base-disc (0.0.0.10) constants:
constexpr uint32_t kCoopPlaylist = 20;
constexpr uint32_t kRaceFreeRoamOnline = 18;
constexpr uint32_t kCareerEventFile = 150;            // Base-disc table 0x832A7728
constexpr uint32_t kCareerActivityVtable = 0x82006724;
constexpr uint32_t kActivityMarkerVtable = 0x8201D470;  // CMapEntityActivity
constexpr uint32_t kDescriptionVtable = 0x8203BB7C;     // ForzaUI::CCareerEventDescription
constexpr uint32_t kOnlineGame = 0x83305CC4;
constexpr uint32_t kModeFindGame = 7;
constexpr uint8_t kPresetFreeRoam = 7;
constexpr uint32_t kLoadActivityFile = 0x828BCFC0;
constexpr uint32_t kMapInfoOwner = 0x825F6FB0;
constexpr uint32_t kMapInfoSlot = 0x832FF0A4;
constexpr uint32_t kMapInfoRefresh = 0x82557F50;
constexpr uint32_t kMapInfoMarkers = 0xC018;
constexpr uint32_t kCareerGlobalsFn = 0x82648B50;       // +864 (0x360) = current career event id
constexpr uint32_t kCardOkCareerOffset = 372;           // Base-disc okCareer transition ptr
constexpr uint32_t kCardFooterOffset = 348;             // Base-disc footer ptr (sub_8269BE78)
constexpr uint32_t kGetFooterFn = 0x8269BE78;
constexpr uint32_t kFooterSlotVisibleFn = 0x827E79E0;
constexpr uint32_t kFooterSetPromptFn = 0x827EABF8;
constexpr uint32_t kWideTextAllocFn = 0x82C0F6C0;       // (16)
constexpr uint32_t kWideTextVtable = 0x82001684;
constexpr uint32_t kWideTextSetUtf16Fn = 0x82CAC2C8;    // (obj, utf16_be, len)
constexpr uint32_t kWideTextWrapFn = 0x82D35328;        // (out_slot, obj)
constexpr uint32_t kReleaseSmartPtrFn = 0x82DE7330;     // (slot)
constexpr uint32_t kFooterSlotSelect = 13;              // Back/Minus icon slot
constexpr uint32_t kEventAccept = 0x5C;                 // Base-disc A (TU4 0x5D - 1)
constexpr uint32_t kEventRivals = 0x98;                 // Base-disc X/Rivals (TU4 0x99 - 1)
constexpr uint16_t kPadBack = 0x0020;                   // XINPUT_GAMEPAD_BACK (Switch Minus)

uint32_t Read(uint8_t* base, uint32_t address) {
  const auto* p = GuestPtr(base, address);
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

void Write(uint8_t* base, uint32_t address, uint32_t value) {
  auto* p = GuestPtr(base, address);
  p[0] = uint8_t(value >> 24);
  p[1] = uint8_t(value >> 16);
  p[2] = uint8_t(value >> 8);
  p[3] = uint8_t(value);
}

bool Trace() {
  static const bool on = [] {
    const char* v = std::getenv("FORZA_COOP_MAP_TRACE");
    return v && *v && *v != '0';
  }();
  return on;
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

uint32_t Call(PPCContext& ctx, uint8_t* base, uint32_t address,
              std::initializer_list<uint32_t> args = {}) {
  PPCFunc* fn = address ? rex::runtime::ResolveIndirectFunction(address) : nullptr;
  if (!fn) return 0;
  PPCContext saved = ctx;
  unsigned reg = 3;
  for (uint32_t v : args) {
    switch (reg++) {
      case 3: ctx.r3.u64 = v; break;
      case 4: ctx.r4.u64 = v; break;
      case 5: ctx.r5.u64 = v; break;
      case 6: ctx.r6.u64 = v; break;
      case 7: ctx.r7.u64 = v; break;
      default: break;
    }
  }
  fn(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

uint32_t Virtual(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t offset,
                 std::initializer_list<uint32_t> args) {
  if (!obj) return 0;
  const uint32_t vt = Read(base, obj);
  if (!vt) return 0;
  return Call(ctx, base, Read(base, vt + offset), args);
}

bool IsCard(uint8_t* base, uint32_t screen) {
  return screen && Read(base, screen) == kDescriptionVtable;
}

bool CoopFreeRoam(uint8_t* base) {
  if (LiveMatchPlaylist() != kCoopPlaylist) return false;
  const uint32_t game = Read(base, kOnlineGame);
  // Base-disc online game: mode at +0x28, preset byte at +0x1B4 (kOptions + 0).
  return game && Read(base, game + 0x28) == kModeFindGame &&
         GuestPtr(base, game + 0x1B4)[0] == kPresetFreeRoam;
}

uint32_t MapInfo(PPCContext& ctx, uint8_t* base) {
  const uint32_t owner = Call(ctx, base, kMapInfoOwner);
  const uint32_t table = owner ? Read(base, owner) : 0;
  const uint32_t slot = Read(base, kMapInfoSlot);
  return table && slot < 1024 ? Read(base, table + slot * 4) : 0;
}

std::atomic<bool> g_loaded{false};
std::atomic<uint32_t> g_refreshed_count{~0u};
std::atomic<int64_t> g_select_pressed_ms{0};

bool TakeSelectPress() {
  int64_t at = g_select_pressed_ms.load(std::memory_order_acquire);
  if (!at || NowMs() - at > 450) return false;
  return g_select_pressed_ms.compare_exchange_strong(at, 0, std::memory_order_acq_rel);
}

void Refresh(PPCContext& ctx, uint8_t* base, const char* why) {
  const uint32_t info = MapInfo(ctx, base);
  if (!info) return;
  Call(ctx, base, kMapInfoRefresh, {info});
  g_refreshed_count.store(Read(base, info + kMapInfoMarkers), std::memory_order_release);
  if (Trace()) {
    REXLOG_INFO("COOP MAP: event map info refreshed ({}): {} markers", why,
                g_refreshed_count.load(std::memory_order_relaxed));
  }
}

void SetSelectPrompt(PPCContext& ctx, uint8_t* base, uint32_t screen, const char* text) {
  if (!IsCard(base, screen) || !text) return;
  const uint32_t footer = Call(ctx, base, kGetFooterFn, {screen});
  if (!footer) return;
  if (Call(ctx, base, kFooterSlotVisibleFn, {footer, kFooterSlotSelect}) & 0xFF) return;

  const size_t len = std::strlen(text);
  if (len == 0 || len > 120) return;

  auto* ks = rex::system::kernel_state();
  if (!ks || !ks->memory()) return;
  const uint32_t scratch = ks->memory()->SystemHeapAlloc(512, 16);
  if (!scratch) return;

  // scratch + 0: smart ptr slot; scratch + 32: UTF-16BE string
  Write(base, scratch, 0);
  uint8_t* utf16 = GuestPtr(base, scratch + 32);
  for (size_t i = 0; i < len; ++i) {
    utf16[i * 2] = 0;
    utf16[i * 2 + 1] = uint8_t(text[i]);
  }
  utf16[len * 2] = 0;
  utf16[len * 2 + 1] = 0;

  const uint32_t obj = Call(ctx, base, kWideTextAllocFn, {16});
  if (obj) {
    Write(base, obj, kWideTextVtable);
    Write(base, obj + 4, 0);
    Write(base, obj + 8, 0);
    Write(base, obj + 12, 0);
    Call(ctx, base, kWideTextSetUtf16Fn, {obj, scratch + 32, uint32_t(len)});
    Call(ctx, base, kWideTextWrapFn, {scratch, obj});
    Call(ctx, base, kFooterSetPromptFn, {footer, kFooterSlotSelect, scratch});
    Call(ctx, base, kReleaseSmartPtrFn, {scratch});
    Virtual(ctx, base, footer + 0x6C, 0x28, {footer + 0x6C});
  }
  ks->memory()->SystemHeapFree(scratch);
}

bool CardInputIs(PPCContext& ctx, uint8_t* base, uint32_t screen, uint32_t input, uint32_t code) {
  auto* ks = rex::system::kernel_state();
  if (!ks || !ks->memory()) return false;
  const uint32_t scratch = ks->memory()->SystemHeapAlloc(16, 16);
  if (!scratch) return false;
  Write(base, scratch, code);
  const uint32_t found = Virtual(ctx, base, screen, 0xA8, {screen, input, scratch, 1});
  const uint32_t matched = found ? Read(base, found) : 0;
  ks->memory()->SystemHeapFree(scratch);
  return matched == code;
}

// Active card state (UI thread).
uint32_t g_card = 0;
uint32_t g_card_event = 0;
bool g_card_entry = false;
int64_t g_sent_at = 0;

void StartEvent() {
  const int64_t now = NowMs();
  if (now - g_sent_at < 3000) return;
  g_sent_at = now;
  const bool sent = LiveChatCommand("/event " + std::to_string(g_card_event));
  REXLOG_INFO("COOP MAP: event {} from its {}: {}", g_card_event,
              g_card_entry ? "sign-up" : "map card", sent ? "/event sent" : "not online");
  LivePushHudToast("CO-OP EVENT",
                   sent ? ("STARTING EVENT #" + std::to_string(g_card_event)) : "NOT ONLINE", 4500);
}

}  // namespace
}  // namespace forza::coop_map_event

namespace forza {

void CoopMapEventPad(uint16_t buttons) {
  static std::atomic<uint16_t> prev{0};
  const uint16_t before = prev.exchange(buttons, std::memory_order_acq_rel);
  if ((buttons & coop_map_event::kPadBack) && !(before & coop_map_event::kPadBack)) {
    coop_map_event::g_select_pressed_ms.store(coop_map_event::NowMs(), std::memory_order_release);
  }
}

}  // namespace forza

using namespace forza::coop_map_event;

// 1. Free roam activity loader (Base-disc sub_825FC1D8, TU4 sub_826A0AC0)
extern "C" REX_FUNC(sub_825FC1D8) {
  const uint32_t loader = ctx.r3.u32;
  __imp__sub_825FC1D8(ctx, base);
  g_loaded.store(false, std::memory_order_release);
  g_refreshed_count.store(~0u, std::memory_order_release);
  if (!loader || Read(base, loader + 40) != kRaceFreeRoamOnline || !REXCVAR_GET(coop_map_events) ||
      !CoopFreeRoam(base)) {
    return;
  }
  Refresh(ctx, base, "before markers");
  Call(ctx, base, kLoadActivityFile, {Read(base, loader + 12), kCareerEventFile});
  g_loaded.store(true, std::memory_order_release);
  REXLOG_INFO("COOP MAP: loaded career_event_activations (150) for Co-op Festival world");
}

// 2. CMapEntityActivity visibility test (Base-disc sub_825576D8, TU4 sub_825CB068)
extern "C" REX_FUNC(sub_825576D8) {
  const uint32_t marker = ctx.r3.u32;
  if (g_loaded.load(std::memory_order_acquire) && marker &&
      Read(base, marker) == kActivityMarkerVtable && !Read(base, marker + 0x40)) {
    const uint32_t activity = Read(base, marker + 0x28);
    if (activity && Read(base, activity) == kCareerActivityVtable) {
      const uint32_t info = MapInfo(ctx, base);
      if (info && Read(base, info + kMapInfoMarkers) !=
                      g_refreshed_count.load(std::memory_order_acquire)) {
        Refresh(ctx, base, "new markers");
      }
    }
  }
  __imp__sub_825576D8(ctx, base);
}

// 3. CCareerEventDescription bind (Base-disc sub_82688F58, TU4 sub_82733A68)
extern "C" REX_FUNC(sub_82688F58) {
  const uint32_t screen = ctx.r3.u32;
  __imp__sub_82688F58(ctx, base);
  if (!IsCard(base, screen)) return;

  const uint32_t globals = Call(ctx, base, kCareerGlobalsFn);
  const uint32_t event = globals ? Read(base, globals + 864) : 0;
  const bool career_entry = Read(base, screen + kCardOkCareerOffset) != 0;
  const bool ours = REXCVAR_GET(coop_map_events) && event != 0 && CoopFreeRoam(base);
  if (Trace()) {
    REXLOG_INFO("COOP MAP: card {:08X} event {} ({}): {}", screen, event,
                career_entry ? "sign-up" : "map details", ours ? "co-op start" : "not ours");
  }
  if (!ours) {
    if (g_card == screen) g_card = 0;
    return;
  }
  g_card = screen;
  g_card_event = event;
  g_card_entry = career_entry;
  if (!career_entry) SetSelectPrompt(ctx, base, screen, "START CO-OP EVENT");
}

// 4. CCareerEventDescription input (Base-disc sub_8268DA08, TU4 sub_82738948)
extern "C" REX_FUNC(sub_8268DA08) {
  const uint32_t screen = ctx.r3.u32;
  const uint32_t input = ctx.r4.u32;
  if (g_card && screen == g_card && IsCard(base, screen)) {
    if (!CoopFreeRoam(base)) {
      g_card = 0;
    } else if (!g_card_entry) {
      if (TakeSelectPress()) {
        StartEvent();
        ctx.r3.u64 = 1;
        return;
      }
    } else {
      if (CardInputIs(ctx, base, screen, input, kEventAccept)) {
        StartEvent();
        ctx.r3.u64 = 1;
        return;
      }
      if (CardInputIs(ctx, base, screen, input, kEventRivals)) {
        ctx.r3.u64 = 1;
        return;
      }
    }
  }
  __imp__sub_8268DA08(ctx, base);
}

// 5. CCareerEventDescription destructor (Base-disc sub_8267C898, TU4 sub_82727530)
extern "C" REX_FUNC(sub_8267C898) {
  if (ctx.r3.u32 && ctx.r3.u32 == g_card) g_card = 0;
  __imp__sub_8267C898(ctx, base);
}

// 6. Footer clear (Base-disc sub_827E7988, TU4 sub_8289A908)
extern "C" REX_FUNC(sub_827E7988) {
  const uint32_t footer = ctx.r3.u32;
  __imp__sub_827E7988(ctx, base);
  if (g_card && !g_card_entry && footer && footer == Read(base, g_card + kCardFooterOffset)) {
    SetSelectPrompt(ctx, base, g_card, "START CO-OP EVENT");
  }
}

#endif  // FH1_IS_TITLE_UPDATE_V4
