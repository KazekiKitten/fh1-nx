// FH1-nx: Custom Race (TU4 only, offline only).
// Ported from ForzaHorizon1-ReImagined/forza-recomp/src/hooks/custom_race.cpp
// (GPL-3.0-or-later). Replay a won festival or street race with your own car class,
// laps (circuits), opponents (1-7) and time of day.
//
// In this tree, live/coop_map_event_nx.cpp is base-disc only (#if FH1_IS_TITLE_UPDATE_V4
// is a stub), so this file owns TU4's CCareerEventDescription, CCareerStreetRaceSelect
// and difficulty-style page hooks directly.

#include "../fh1_custom_race_core.h"
#include "../fh1_tu4_addresses.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <cstdint>

REXCVAR_DEFINE_BOOL(fh1_custom_race, false, "FH1",
                    "Custom Race (TU4, offline): Minus/SELECT on a won festival event card or "
                    "street race hub row opens a page to replay it with your own class, laps, "
                    "opponents and time of day");

#if FH1_IS_TITLE_UPDATE_V4

#include "fh1_rain_core.h"
#include "guest_memory_nx.h"
#include "live.h"

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

namespace rex::runtime {
PPCFunc* ResolveIndirectFunction(uint32_t guest_address);
}

// CCareerEventDescription (vtable 0x8204B7FC)
extern "C" REX_FUNC(__imp__sub_82733A68);  // bind (slot 5)
extern "C" REX_FUNC(__imp__sub_82738948);  // input (slot 9)
extern "C" REX_FUNC(__imp__sub_82727530);  // destructor (slot 1)
// CCareerStreetRaceSelect (vtable 0x820527AC)
extern "C" REX_FUNC(__imp__sub_82755D60);  // bind (slot 5)
extern "C" REX_FUNC(__imp__sub_827472D0);  // input (slot 9)
extern "C" REX_FUNC(__imp__sub_8275FEF8);  // notify (slot 0)
extern "C" REX_FUNC(__imp__sub_8274DF78);  // destructor (slot 1)
extern "C" REX_FUNC(__imp__sub_8275FFA8);  // okCareer (slot 57)
// Difficulty-style options screen
extern "C" REX_FUNC(__imp__sub_827303E8);  // bind
extern "C" REX_FUNC(__imp__sub_82739190);  // notify
extern "C" REX_FUNC(__imp__sub_827142C0);  // destroy
extern "C" REX_FUNC(__imp__sub_82736B08);  // input

namespace forza::custom_race {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kDescriptionVtable = 0x8204B7FC;  // ForzaUI::CCareerEventDescription
constexpr uint32_t kStreetHubVtable = 0x820527AC;    // ForzaUI::CCareerStreetRaceSelect
constexpr uint32_t kSelectedEvent = 396;             // event screen base: selected event id
constexpr uint32_t kCarCheck = 374;                  // event screen base: car check passed
constexpr uint32_t kCareerEntry = 0x82734200;        // event screen base: okCareer entry
constexpr uint32_t kCareerGlobals = 0x833CAACC;      // +0x388: current career event id
constexpr uint32_t kDatabaseHolder = 0x833CAAE4;     // game database (sub_82F1E918)
constexpr uint32_t kFooterSlotSelect = 13;           // Back_Button.tga
constexpr uint32_t kEventAccept = 0x5D;
constexpr uint32_t kEventBack = 0x60;
constexpr uint16_t kPadBack = 0x0020;  // XINPUT_GAMEPAD_BACK (Switch Minus)
constexpr uint16_t kPadA = 0x1000;     // XINPUT_GAMEPAD_A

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

// Guest scratch, allocated once on first use (never while off) and kept, so that a UI hook does not reserve and commit
// guest pages. A Ui takes a slot of its own: opening the page binds it inside the caller's guest call, which still
// reads its parameters from the outer slot.
// Slot layout: +0 out slots, +32 UTF-16BE text, +1024 names, +2048 SQL (up to 6 KB).
constexpr uint32_t kScratchSize = 8192;
constexpr uint32_t kScratchSlots = 8;
std::atomic<uint32_t> g_scratch_used{0};

uint32_t ScratchBlock() {
  static const uint32_t block =
      rex::system::kernel_state()->memory()->SystemHeapAlloc(kScratchSize * kScratchSlots, 16);
  return block;
}

uint32_t TakeScratch() {
  const uint32_t block = ScratchBlock();
  for (uint32_t i = 0; block && i < kScratchSlots; ++i) {
    if (!(g_scratch_used.fetch_or(1u << i, std::memory_order_acquire) & (1u << i))) {
      return block + i * kScratchSize;
    }
  }
  return 0;
}

void FreeScratch(uint32_t scratch) {
  if (!scratch) return;
  const uint32_t slot = (scratch - ScratchBlock()) / kScratchSize;
  g_scratch_used.fetch_and(~(1u << slot), std::memory_order_release);
}

// Guest calls on a copy of the hooked function's context; r1 and fpscr are restored after
// each call so nested calls leave the caller's frame and flush mode intact.
class Ui {
 public:
  Ui(PPCContext& ctx, uint8_t* base) : ctx_(ctx), base_(base), scratch_(TakeScratch()) {}
  ~Ui() { FreeScratch(scratch_); }
  Ui(const Ui&) = delete;
  Ui& operator=(const Ui&) = delete;
  explicit operator bool() const { return scratch_ != 0; }
  uint8_t* base() const { return base_; }
  uint32_t scratch() const { return scratch_; }
  PPCContext& context() { return ctx_; }

  uint32_t Call(uint32_t address, std::initializer_list<uint32_t> args = {}) {
    PPCFunc* fn = address ? rex::runtime::ResolveIndirectFunction(address) : nullptr;
    if (!fn) return 0;
    const uint64_t saved_r1 = ctx_.r1.u64;
    const auto saved_fpscr = ctx_.fpscr;
    unsigned i = 3;
    for (uint32_t value : args) {
      switch (i++) {
        case 3: ctx_.r3.u64 = value; break;
        case 4: ctx_.r4.u64 = value; break;
        case 5: ctx_.r5.u64 = value; break;
        case 6: ctx_.r6.u64 = value; break;
        case 7: ctx_.r7.u64 = value; break;
        case 8: ctx_.r8.u64 = value; break;
        case 9: ctx_.r9.u64 = value; break;
        default: break;
      }
    }
    fn(ctx_, base_);
    const uint32_t result = ctx_.r3.u32;
    ctx_.r1.u64 = saved_r1;
    ctx_.fpscr = saved_fpscr;
    return result;
  }

  uint32_t Virtual(uint32_t object, uint32_t offset, std::initializer_list<uint32_t> args) {
    if (!object || !Read(base_, object)) return 0;
    return Call(Read(base_, Read(base_, object) + offset), args);
  }

  void Destroy(uint32_t object) {
    if (object) Virtual(object, 0, {object, 1});
  }

  uint32_t Text(const std::string& text) {
    if (!scratch_ || text.size() > 240) return 0;
    auto* out = GuestPtr(base_, scratch_ + 32);
    for (size_t i = 0; i < text.size(); ++i) {
      out[i * 2] = 0;
      out[i * 2 + 1] = uint8_t(text[i]);
    }
    out[text.size() * 2] = out[text.size() * 2 + 1] = 0;
    const uint32_t object = Call(0x824265C8, {16});
    if (!object) return 0;
    Write(base_, object, 0x82001674);
    Write(base_, object + 4, 0);
    Write(base_, object + 8, 0);
    Write(base_, object + 12, 0);
    Call(0x82D6DE20, {object, scratch_ + 32, uint32_t(text.size())});
    Call(0x82555B90, {scratch_, object});
    return scratch_;
  }

  void Release(uint32_t text) {
    if (text) Call(0x824CEAB0, {text});
  }

  uint32_t Name(const std::string& value) {
    if (value.size() >= 1000) return 0;
    std::memcpy(GuestPtr(base_, scratch_ + 1024), value.data(), value.size());
    GuestPtr(base_, scratch_ + 1024)[value.size()] = 0;
    return scratch_ + 1024;
  }

  uint32_t Hash(const std::string& value) { return Call(0x82F354E0, {Name(value)}); }

  void Binding(uint32_t target, const std::string& label) {
    if (uint32_t text = Text(label)) {
      Call(0x82F3A728, {target, text});
      Release(text);
    }
  }

  void Field(uint32_t screen, const char* name, uint32_t binding, const std::string& text) {
    const uint32_t id = Hash(name);
    if (Call(0x82F21830, {screen, id, binding})) Binding(binding, text);
  }

  uint32_t Node(uint32_t screen, const std::string& path) {
    const uint32_t engine = Read(base_, screen + 8);
    if (!engine) return 0;
    const uint32_t access = Call(Read(base_, Read(base_, engine) + 0x1C), {engine});
    const uint32_t name = Name(path);
    return access ? Call(0x82F348B8, {access, Read(base_, screen + 0x58), name, 0}) : 0;
  }

  uint32_t Event(uint32_t screen, uint32_t input, std::initializer_list<uint32_t> codes) {
    uint32_t i = 0;
    for (uint32_t code : codes) Write(base_, scratch_ + 4 * i++, code);
    const uint32_t found = Virtual(screen, 0xA8, {screen, input, scratch_, i});
    return found ? Read(base_, found) : 0;
  }

  bool Sql(const std::string& sql, int32_t* value = nullptr) {
    if (!scratch_ || sql.size() >= kScratchSize - 2048 - 1) return false;
    const uint32_t holder = Read(base_, kDatabaseHolder);
    if (!holder) return false;
    const uint32_t wrapper = Call(0x82F1E918, {holder});
    const uint32_t db = wrapper ? Read(base_, wrapper) : 0;
    if (!db) return false;
    std::memcpy(GuestPtr(base_, scratch_ + 2048), sql.c_str(), sql.size() + 1);
    Write(base_, scratch_, 0);
    Virtual(db, 0x20, {scratch_, db, scratch_ + 2048});
    const uint32_t records = Read(base_, scratch_);
    bool row = false;
    if (records && value) {
      if (int32_t(Virtual(records, 0xB8, {records})) > 0) {
        *value = int32_t(Virtual(records, 0x90, {records, 0}));
        row = true;
      }
    }
    Call(0x824CEAB0, {scratch_});
    return value ? row : true;
  }

 private:
  PPCContext ctx_;
  uint8_t* base_;
  uint32_t scratch_ = 0;
};

std::mutex mutex;

uint32_t card = 0;
bool card_eligible = false;
EventInfo event_info;
Settings settings;

bool opening = false;
Clock::time_point opening_since{};
uint32_t page = 0;
uint32_t source = 0;
struct Row {
  uint32_t object = 0;
  int kind = 0;
  std::vector<uint32_t> values;
};
enum { kClass, kLaps, kOpponents, kTime, kWeather };
std::vector<Row> rows;
size_t selected_row = 0;

bool armed = false;
bool launch_pending = false;
Clock::time_point armed_at{};
bool page_closed = false;
Clock::time_point inject_from{}, inject_until{};
bool launched = false;
bool force_registration = false;
bool left_free_roam = false;
Clock::time_point free_roam_since{};

std::atomic<int64_t> select_pressed_ms{0};
std::atomic<int64_t> inject_from_ms{0}, inject_until_ms{0};
std::atomic<bool> card_active{false};

void StopInjecting() {
  card_active.store(false, std::memory_order_release);
  inject_from_ms.store(0, std::memory_order_release);
  inject_until_ms.store(0, std::memory_order_release);
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch())
      .count();
}

bool TakeSelectPress() {
  int64_t at = select_pressed_ms.load(std::memory_order_acquire);
  if (!at || NowMs() - at > 400) return false;
  return select_pressed_ms.compare_exchange_strong(at, 0, std::memory_order_acq_rel);
}

bool IsCard(uint8_t* base, uint32_t screen) {
  return screen && Read(base, screen) == kDescriptionVtable;
}

bool IsStreetHub(uint8_t* base, uint32_t screen) {
  return screen && Read(base, screen) == kStreetHubVtable;
}

bool IsEventScreen(uint8_t* base, uint32_t screen) {
  return IsCard(base, screen) || IsStreetHub(base, screen);
}

bool HasCareerEntry(uint8_t* base, uint32_t screen) {
  // TU4's A dispatcher (sub_82736150) checks +376 (okCareer transition); map details lacks it.
  return IsEventScreen(base, screen) && Read(base, screen + 376) != 0;
}

uint32_t ScreenEvent(uint8_t* base, uint32_t screen) {
  if (IsStreetHub(base, screen)) return Read(base, screen + kSelectedEvent);
  const uint32_t globals = Read(base, kCareerGlobals);
  return globals ? Read(base, globals + 0x388) : 0;
}

void Disarm(Ui& ui, const char* why) {
  fh1::rain::g_shared.custom_race_weather.store(0, std::memory_order_relaxed);
  if (!armed) return;
  for (const auto& sql : DisarmStatements()) ui.Sql(sql);
  armed = false;
  launched = false;
  launch_pending = false;
  force_registration = false;
  left_free_roam = false;
  StopInjecting();
  REXLOG_INFO("CUSTOM RACE: cancelled ({})", why);
}

bool Arm(Ui& ui) {
  if (!HasCareerEntry(ui.base(), card)) {
    Disarm(ui, "the card no longer has a career entry");
    return false;
  }
  bool ok = true;
  for (const auto& sql : ArmStatements(settings, IsCircuit(event_info.career_type))) {
    ok = ui.Sql(sql) && ok;
  }
  armed = true;
  armed_at = Clock::now();
  int32_t drivers = 0;
  ui.Sql("SELECT COUNT(*) FROM EventParticipants WHERE EventID=" + std::to_string(settings.event),
         &drivers);
  REXLOG_INFO("CUSTOM RACE: event {} armed: class {} laps {} opponents {} ({} placed) time {} weather {}{}",
              settings.event, settings.class_id, settings.laps, settings.opponents, drivers,
              settings.time_of_day, settings.weather, ok ? "" : " (some statements failed)");
  if (!ok || drivers <= 0) {
    Disarm(ui, "the event could not be set up");
    return false;
  }
  fh1::rain::g_shared.custom_race_weather.store(int(settings.weather), std::memory_order_relaxed);
  return true;
}

void ReadEvent(Ui& ui, uint32_t id) {
  event_info = EventInfo{};
  event_info.id = id;
  const std::string e = std::to_string(id);
  int32_t v = 0;
  if (ui.Sql("SELECT CareerTypeId FROM Events WHERE Id=" + e, &v)) event_info.career_type = v;
  if (ui.Sql("SELECT TargetClass FROM Events WHERE Id=" + e, &v)) event_info.target_class = v;
  if (ui.Sql("SELECT NumberOfDrivers FROM Events WHERE Id=" + e, &v)) event_info.drivers = v;
  if (ui.Sql("SELECT TimeOfDayStart FROM Events WHERE Id=" + e, &v)) event_info.time_of_day = v;
  if (ui.Sql("SELECT NumLaps FROM Races WHERE EventId=" + e + " ORDER BY RaceNumber", &v))
    event_info.laps = v;
}

bool Eligible(Ui& ui, uint32_t id) {
  if (!id) return false;
  const std::string e = std::to_string(id);
  int32_t style = 0, provided = 0, races = 0;
  if (!ui.Sql("SELECT CareerEventStyle FROM Events WHERE Id=" + e, &style)) return false;
  ui.Sql("SELECT PlayerCarId FROM Events WHERE Id=" + e, &provided);
  ui.Sql("SELECT COUNT(*) FROM Races WHERE EventId=" + e, &races);
  if ((style != 1 && style != 2) || provided != 0 || races != 1) return false;
  if (!SupportedType(event_info.career_type)) return false;
  uint32_t presence = 0, region = 0;
  const bool known = LiveLocalActivity(presence, region);
  const bool network = NetworkOn(), session = LiveCurrentSession().has_value();
  if (!OfflineAllowed(known, presence, region, network, session)) return false;
  const uint32_t profile = ui.Call(0x8274B680);
  if (!profile) return false;
  Write(ui.base(), ui.scratch(), 0);
  const bool found = (ui.Call(0x82522108, {profile, id, ui.scratch()}) & 0xFF) != 0;
  const uint32_t place = Read(ui.base(), ui.scratch());
  return found && place == 1;
}

void SelectPrompt(Ui& ui, uint32_t screen, const std::string& text) {
  const uint32_t footer = ui.Call(0x82746638, {screen});
  if (!footer) return;
  if (ui.Call(0x8289A960, {footer, kFooterSlotSelect}) & 0xFF) return;
  if (const uint32_t label = ui.Text(text)) {
    ui.Call(0x8289E2B0, {footer, kFooterSlotSelect, label});
    ui.Release(label);
  }
  ui.Virtual(footer + 0x6C, 0x28, {footer + 0x6C});
}

void CardFooter(Ui& ui) {
  if (card && card_eligible) SelectPrompt(ui, card, "CUSTOM RACE");
}

void Evaluate(Ui& ui, uint32_t screen) {
  uint8_t* base = ui.base();
  card = screen;
  const uint32_t id = ScreenEvent(base, screen);
  if (id || IsCard(base, screen)) {
    ReadEvent(ui, id);
  } else {
    event_info = EventInfo{};
  }
  card_eligible = id && HasCareerEntry(base, screen) && Eligible(ui, id);
  if (!card_eligible && launch_pending) {
    std::lock_guard<std::mutex> lock(mutex);
    Disarm(ui, "the rebound card has no eligible career entry");
  }
  if (card_eligible && settings.event != id) settings = Defaults(event_info);
  if (card_eligible) {
    REXLOG_INFO("CUSTOM RACE: {} for event {} (type {}, class {}, {} laps, {} drivers): offered",
                IsStreetHub(base, screen) ? "street race hub" : "title card", id,
                event_info.career_type, event_info.target_class, event_info.laps,
                event_info.drivers);
  }
}

void FollowCursor(Ui& ui, uint32_t screen) {
  if (screen != card || !IsStreetHub(ui.base(), screen)) return;
  if (launch_pending || opening || page) return;
  if (ScreenEvent(ui.base(), screen) != event_info.id) Evaluate(ui, screen);
}

std::string Label(int kind, uint32_t value) {
  switch (kind) {
    case kClass:
      for (const auto& c : kClasses)
        if (c.id == value) return c.label;
      return std::to_string(value);
    case kLaps: return std::to_string(value) + (value == 1 ? " LAP" : " LAPS");
    case kOpponents: return std::to_string(value);
    case kTime:
      for (const auto& t : kTimes)
        if (t.seconds == value) return t.label;
      return std::to_string(value);
    case kWeather:
      for (const auto& w : kWeathers)
        if (w.id == value) return w.label;
      return std::to_string(value);
  }
  return {};
}

const char* Help(int kind) {
  switch (kind) {
    case kClass:
      return "The highest car class allowed. You choose your car next; your opponents drive cars "
             "of this class.";
    case kLaps: return "Number of laps of the circuit.";
    case kOpponents: return "Number of CPU drivers on the grid, from 1 to 7. You start at the back.";
    case kTime: return "Time of day at the start. Event default keeps the event's own time.";
    case kWeather:
      return "Weather for this custom race. Settings default uses your Experimental > Race Weather setting.";
  }
  return "";
}

uint32_t& Value(int kind) {
  switch (kind) {
    case kClass: return settings.class_id;
    case kLaps: return settings.laps;
    case kOpponents: return settings.opponents;
    case kTime: return settings.time_of_day;
    default: return settings.weather;
  }
}

void BuildRows() {
  rows.clear();
  Row cls{0, kClass, {}};
  for (const auto& c : kClasses) cls.values.push_back(c.id);
  rows.push_back(cls);
  if (IsCircuit(event_info.career_type)) {
    Row laps{0, kLaps, {}};
    for (uint32_t n = kMinLaps; n <= kMaxLaps; ++n) laps.values.push_back(n);
    rows.push_back(laps);
  }
  Row opp{0, kOpponents, {}};
  for (uint32_t n = kMinOpponents; n <= kMaxOpponents; ++n) opp.values.push_back(n);
  rows.push_back(opp);
  Row tod{0, kTime, {}};
  for (const auto& t : kTimes) tod.values.push_back(t.seconds);
  rows.push_back(tod);
  Row w{0, kWeather, {}};
  for (const auto& c : kWeathers) w.values.push_back(c.id);
  rows.push_back(w);
}

uint32_t MakeChoices(Ui& ui, const Row& row) {
  const uint32_t choices = ui.Call(0x824265C8, {0x28});
  if (!choices) return 0;
  ui.Call(0x828DD2A8, {choices, uint32_t(row.values.size())});
  for (size_t j = 0; j < row.values.size(); ++j) {
    const uint32_t text = ui.Text(Label(row.kind, row.values[j]));
    ui.context().f1.f64 = 0;
    ui.Call(0x828DDCA8, {choices, uint32_t(j), text, 0, 0, 0, 1});
    ui.Release(text);
  }
  return choices;
}

void SyncRows(uint8_t* base) {
  for (const auto& row : rows) {
    if (!row.object) continue;
    const uint32_t choice = Read(base, row.object + 8);
    if (choice < row.values.size()) Value(row.kind) = row.values[choice];
  }
}

void ShiftOut(uint8_t* base, uint32_t node, float dy) {
  const uint32_t object = Read(base, node + 4);
  if (!object || Read(base, object + 4) != node) return;
  const uint32_t owner = Read(base, object);
  auto shift = [&](uint32_t address) {
    Write(base, address, std::bit_cast<uint32_t>(std::bit_cast<float>(Read(base, address)) + dy));
  };
  shift(object + 0x10);
  shift(object + 0x70);
  std::vector<uint32_t> pending{node};
  for (int guard = 0; !pending.empty() && guard < 4096; ++guard) {
    const uint32_t current = pending.back();
    pending.pop_back();
    const uint32_t rendered = Read(base, current + 4);
    if (rendered && Read(base, rendered) == owner && Read(base, rendered + 4) == current)
      shift(rendered + 0xB0);
    for (uint32_t child = Read(base, current + 0x14); child; child = Read(base, child + 0x10))
      pending.push_back(child);
  }
}

void PageFooter(Ui& ui) {
  const uint32_t footer = ui.Call(0x82746638, {page});
  if (!footer) return;
  ui.Call(0x8289A908, {footer});
  for (auto [index, label] : {std::pair{0u, "RACE"}, std::pair{1u, "BACK"}}) {
    const uint32_t text = ui.Text(label);
    ui.Call(0x8289E2B0, {footer, index, text});
    ui.Release(text);
  }
  ui.Virtual(footer + 0x6C, 0x28, {footer + 0x6C});
}

void OpenPage(Ui& ui) {
  const uint32_t params = ui.Call(0x824265C8, {0x88});
  if (!params) return;
  ui.Call(0x825A5640, {params, 0});
  const uint32_t title = ui.Text("CUSTOM RACE");
  ui.Call(0x82471820, {params + 0xC, title});
  ui.Release(title);
  Write(ui.base(), ui.scratch(), params);
  StopInjecting();
  opening = true;
  opening_since = Clock::now();
  select_pressed_ms.store(0, std::memory_order_release);
  ui.Call(0x82675B00, {card, 5, ui.scratch(), 0});
  REXLOG_INFO("CUSTOM RACE: opening the page for event {}", event_info.id);
}

using Native = void (*)(PPCContext&, uint8_t*);

void BeforeBind(PPCContext& ctx, uint8_t* base) {
  std::lock_guard<std::mutex> lock(mutex);
  if (armed && !launch_pending) {
    Ui ui(ctx, base);
    if (ui) Disarm(ui, "title card shown again");
  }
}

void AfterBind(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  Ui ui(ctx, base);
  if (!ui) return;
  Evaluate(ui, screen);
  CardFooter(ui);
}

void Input(PPCContext& ctx, uint8_t* base, uint32_t screen, Native native) {
  if (!REXCVAR_GET(fh1_custom_race) && !armed && !launch_pending) {
    native(ctx, base);
    return;
  }
  if (screen == card && IsEventScreen(base, screen) && !HasCareerEntry(base, screen)) {
    card_eligible = false;
    StopInjecting();
    if (armed) {
      Ui ui(ctx, base);
      std::lock_guard<std::mutex> lock(mutex);
      if (ui) Disarm(ui, "the card no longer has a career entry");
    }
  }
  if (!REXCVAR_GET(fh1_custom_race) || !IsEventScreen(base, screen) || screen != card) {
    native(ctx, base);
    return;
  }
  const bool street = IsStreetHub(base, screen);
  if (street) {
    Ui ui(ctx, base);
    if (ui) FollowCursor(ui, screen);
  }
  if (!card_eligible) {
    native(ctx, base);
    return;
  }
  Ui ui(ctx, base);
  if (ui && launch_pending && armed &&
      ui.Event(screen, ctx.r4.u32, {kEventAccept}) == kEventAccept) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      launch_pending = false;
      StopInjecting();
      launched = true;
      left_free_roam = false;
      force_registration = street;
      REXLOG_INFO("CUSTOM RACE: event {}: handing class {} to native career entry", settings.event,
                  settings.class_id);
    }
    native(ctx, base);
    if (force_registration) {
      const uint32_t handled = ctx.r3.u32;
      std::lock_guard<std::mutex> lock(mutex);
      Disarm(ui, "the street race hub did not enter the event");
      ctx.r3.u64 = handled;
    }
    return;
  }
  if (ui && TakeSelectPress()) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!launch_pending && !opening && !page) OpenPage(ui);
    ctx.r3.u64 = 1;
    return;
  }
  if (ui && ui.Event(screen, ctx.r4.u32, {kEventBack}) == kEventBack) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!launch_pending) Disarm(ui, "left the title card");
  }
  const uint32_t handled = (native(ctx, base), ctx.r3.u32);
  if (ui && card == screen) {
    if (street) FollowCursor(ui, screen);
    CardFooter(ui);
  }
  ctx.r3.u64 = handled;
}

void Destroyed(uint32_t screen) {
  if (screen && screen == card) {
    card = 0;
    card_eligible = false;
    StopInjecting();
  }
}

}  // namespace

bool TryBind(PPCContext& ctx, uint8_t* base) {
  if (!opening) return false;
  opening = false;
  page = ctx.r3.u32;
  Ui ui(ctx, base);
  if (!ui) return true;
  source = ui.Call(0x824265C8, {0x28});
  ui.Call(0x8267A4B0, {source});
  Write(base, page + 0x1A0, source);
  Write(base, Read(base, page + 0xA4) + 0x1C, source);
  BuildRows();
  for (size_t i = 0; i < rows.size(); ++i) {
    Row& row = rows[i];
    row.object = ui.Call(0x824265C8, {0x1C});
    if (!row.object) continue;
    for (uint32_t offset = 0; offset < 0x1C; offset += 4) Write(base, row.object + offset, 0);
    Write(base, row.object, 0x82049434);
    const char* name = row.kind == kClass ? "CAR CLASS" : row.kind == kLaps ? "LAPS"
                       : row.kind == kOpponents ? "OPPONENTS" : row.kind == kTime ? "TIME OF DAY"
                       : "WEATHER";
    const uint32_t label = ui.Text(name);
    ui.Call(0x82471820, {row.object + 0x10, label});
    ui.Release(label);
    Write(base, row.object + 0xC, uint32_t(i));
    Write(base, row.object + 4, MakeChoices(ui, row));
    const auto at = std::find(row.values.begin(), row.values.end(), Value(row.kind));
    Write(base, row.object + 8, at == row.values.end() ? 0 : uint32_t(at - row.values.begin()));
    Write(base, ui.scratch(), row.object);
    ui.Call(0x826D9C80, {source + 0x18, ui.scratch()});
  }
  SyncRows(base);
  selected_row = 0;
  ui.Call(0x827FBDD0, {page});
  ui.Call(0x82F1EC20, {page, ui.Hash("DIFFICULTY")});
  ui.Field(page, "TEXT_SCREEN_NAME", page + 0x1F4, "CUSTOM RACE");
  ui.Field(page, "TEXT_EARNINGS", page + 0x1E8, "");
  ui.Field(page, "TEXT_TITLE", page + 0x170, "CUSTOM RACE");
  ui.Field(page, "TEXT_DESCRIPTION", page + 0x17C, Help(rows.front().kind));
  for (const char* path : {"parent.Layer.Group_BLADE.Group_EARNINGS",
                           "parent.Layer.Group_BLADE.Group_MENU.BONUS_BAR"}) {
    if (const uint32_t node = ui.Node(page, path)) ShiftOut(base, node, 10000.0f);
  }
  PageFooter(ui);
  REXLOG_INFO("CUSTOM RACE: page built ({} rows)", rows.size());
  return true;
}

bool TryNotify(PPCContext& ctx, uint8_t* base) {
  if (!page || ctx.r3.u32 != page) return false;
  if (ctx.r4.u32 != 1) return true;
  Ui ui(ctx, base);
  if (!ui) return true;
  const uint32_t component = Read(base, page + 0x16C);
  if (ctx.r5.u32 == component + 8) {
    selected_row = ctx.r6.u32 < rows.size() ? ctx.r6.u32 : 0;
  } else {
    SyncRows(base);
  }
  if (!rows.empty()) ui.Binding(page + 0x17C, Help(rows[selected_row].kind));
  return true;
}

bool TryInput(PPCContext& ctx, uint8_t* base) {
  if (!page || ctx.r3.u32 != page) return false;
  Ui ui(ctx, base);
  if (!ui) return true;
  const uint32_t event = ui.Event(page, ctx.r4.u32, {kEventAccept, kEventBack});
  if (event == kEventBack) {
    std::lock_guard<std::mutex> lock(mutex);
    Disarm(ui, "back to the title card");
    ui.Call(0x827F20F0, {page});
    return true;
  }
  if (event == kEventAccept) {
    SyncRows(base);
    std::lock_guard<std::mutex> lock(mutex);
    if (!Arm(ui)) {
      ui.Binding(page + 0x17C, "This race could not be set up. Try another car class.");
      return true;
    }
    launch_pending = true;
    page_closed = false;
    ui.Call(0x827F20F0, {page});
    return true;
  }
  const uint32_t component = Read(base, page + 0x16C);
  if (component) ui.Virtual(component, 0x34, {component, ctx.r4.u32});
  SyncRows(base);
  return true;
}

bool TryDestroy(PPCContext& ctx, uint8_t* base) {
  if (!page || ctx.r3.u32 != page) return false;
  Ui ui(ctx, base);
  if (ui) {
    for (const auto& row : rows) {
      if (!row.object) continue;
      ui.Destroy(Read(base, row.object + 4));
      ui.Destroy(row.object);
    }
    if (const uint32_t s = Read(base, page + 0x1A0)) ui.Destroy(s);
    Write(base, page + 0x1A0, 0);
  }
  rows.clear();
  page = 0;
  source = 0;
  std::lock_guard<std::mutex> lock(mutex);
  if (launch_pending && card) {
    page_closed = true;
    inject_from = Clock::now() + std::chrono::milliseconds(300);
    inject_until = inject_from + std::chrono::milliseconds(150);
    const int64_t now = NowMs();
    inject_from_ms.store(now + 300, std::memory_order_release);
    inject_until_ms.store(now + 450, std::memory_order_release);
    card_active.store(true, std::memory_order_release);
  }
  return true;
}

void Tick(PPCContext& ctx, uint8_t* base) {
  // Fast exit when off and idle: no guest call, no lock, no allocation.
  if (!REXCVAR_GET(fh1_custom_race) && !opening && !launch_pending && !armed) return;
  if (!opening && !launch_pending && !armed) return;
  const auto now = Clock::now();
  if (opening && now - opening_since > std::chrono::seconds(3)) {
    opening = false;
    REXLOG_WARN("CUSTOM RACE: the page did not open");
  }
  std::lock_guard<std::mutex> lock(mutex);
  if (launch_pending && ((page_closed && now > inject_until + std::chrono::seconds(2)) ||
                         now - armed_at > std::chrono::seconds(15))) {
    Ui ui(ctx, base);
    if (ui) Disarm(ui, "the title card did not take the race");
    REXLOG_WARN("CUSTOM RACE: the title card did not receive the A hand-over");
  }
  if (!armed || !launched) return;
  uint32_t presence = 0, region = 0;
  if (!forza::LiveLocalActivity(presence, region)) return;
  if (presence != 1) {
    left_free_roam = true;
    free_roam_since = {};
  } else if (left_free_roam) {
    if (free_roam_since == Clock::time_point{}) free_roam_since = now;
    if (now - free_roam_since > std::chrono::seconds(3)) {
      Ui ui(ctx, base);
      if (ui) Disarm(ui, "back in free roam");
    }
  }
}

}  // namespace forza::custom_race

using namespace forza::custom_race;
using forza::GuestPtr;

// CCareerEventDescription bind (slot 5)
extern "C" REX_FUNC(sub_82733A68) {
  const uint32_t screen = ctx.r3.u32;
  const bool ours = (REXCVAR_GET(fh1_custom_race) || armed) && IsCard(base, screen);
  if (ours) BeforeBind(ctx, base);
  __imp__sub_82733A68(ctx, base);
  if (REXCVAR_GET(fh1_custom_race) && IsCard(base, screen)) AfterBind(ctx, base, screen);
}

// CCareerEventDescription input (slot 9)
extern "C" REX_FUNC(sub_82738948) {
  Input(ctx, base, ctx.r3.u32, __imp__sub_82738948);
}

// CCareerEventDescription destructor (slot 1)
extern "C" REX_FUNC(sub_82727530) {
  Destroyed(ctx.r3.u32);
  __imp__sub_82727530(ctx, base);
}

// CCareerStreetRaceSelect bind (slot 5)
extern "C" REX_FUNC(sub_82755D60) {
  const uint32_t screen = ctx.r3.u32;
  const bool ours = (REXCVAR_GET(fh1_custom_race) || armed) && IsStreetHub(base, screen);
  if (ours) BeforeBind(ctx, base);
  __imp__sub_82755D60(ctx, base);
  if (REXCVAR_GET(fh1_custom_race) && IsStreetHub(base, screen)) AfterBind(ctx, base, screen);
}

// CCareerStreetRaceSelect input (slot 9)
extern "C" REX_FUNC(sub_827472D0) {
  Input(ctx, base, ctx.r3.u32, __imp__sub_827472D0);
}

// CCareerStreetRaceSelect notify (slot 0)
extern "C" REX_FUNC(sub_8275FEF8) {
  const uint32_t screen = ctx.r3.u32;
  __imp__sub_8275FEF8(ctx, base);
  if (!REXCVAR_GET(fh1_custom_race) || !screen || screen != card || !IsStreetHub(base, screen))
    return;
  Ui ui(ctx, base);
  if (!ui) return;
  FollowCursor(ui, screen);
  CardFooter(ui);
}

// CCareerStreetRaceSelect okCareer (slot 57)
extern "C" REX_FUNC(sub_8275FFA8) {
  const uint32_t screen = ctx.r3.u32;
  PPCFunc* entry = nullptr;
  if (force_registration && screen && screen == card && IsStreetHub(base, screen))
    entry = rex::runtime::ResolveIndirectFunction(kCareerEntry);
  if (!entry) {
    __imp__sub_8275FFA8(ctx, base);
    return;
  }
  force_registration = false;
  GuestPtr(base, screen + kCarCheck)[0] = 1;
  ctx.r3.u64 = screen;
  entry(ctx, base);
}

// CCareerStreetRaceSelect destructor (slot 1)
extern "C" REX_FUNC(sub_8274DF78) {
  Destroyed(ctx.r3.u32);
  __imp__sub_8274DF78(ctx, base);
}

// Difficulty-style options screen hooks (no graphics_menu in FH1-nx yet).
extern "C" REX_FUNC(sub_827303E8) {
  if (TryBind(ctx, base)) return;
  __imp__sub_827303E8(ctx, base);
}

extern "C" REX_FUNC(sub_82739190) {
  if (TryNotify(ctx, base)) return;
  __imp__sub_82739190(ctx, base);
}

extern "C" REX_FUNC(sub_827142C0) {
  if (TryDestroy(ctx, base)) return;
  __imp__sub_827142C0(ctx, base);
}

extern "C" REX_FUNC(sub_82736B08) {
  if (TryInput(ctx, base)) return;
  __imp__sub_82736B08(ctx, base);
}

uint16_t forza::CustomRacePad(uint16_t buttons) {
  if (!REXCVAR_GET(fh1_custom_race) && !card_active.load(std::memory_order_relaxed))
    return buttons;
  const int64_t now = NowMs();
  const int64_t from = inject_from_ms.load(std::memory_order_acquire);
  const int64_t until = inject_until_ms.load(std::memory_order_acquire);
  if (card_active.load(std::memory_order_acquire) && from && now >= from && now < until)
    buttons |= kPadA;
  static std::atomic<uint16_t> previous{0};
  const uint16_t before = previous.exchange(buttons, std::memory_order_acq_rel);
  if ((buttons & kPadBack) && !(before & kPadBack))
    select_pressed_ms.store(now, std::memory_order_release);
  return buttons;
}

#else  // Base disc has different screen addresses; Custom Race is TU4 only.

namespace forza::custom_race {
bool TryBind(PPCContext&, uint8_t*) { return false; }
bool TryNotify(PPCContext&, uint8_t*) { return false; }
bool TryDestroy(PPCContext&, uint8_t*) { return false; }
bool TryInput(PPCContext&, uint8_t*) { return false; }
void Tick(PPCContext&, uint8_t*) {}
}  // namespace forza::custom_race

uint16_t forza::CustomRacePad(uint16_t buttons) { return buttons; }

#endif  // FH1_IS_TITLE_UPDATE_V4
