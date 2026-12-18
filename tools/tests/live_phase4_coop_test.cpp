// Host unit tests for Phase 4 Co-op Festival career progression core (coop_grant_core.h).
#include "coop_grant_core.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace forza::coop_grant;

static int g_passed = 0;

static void TestRoundCredits() {
  assert(RoundCredits(0.0) == 0);
  assert(RoundCredits(9.99) == 0);
  assert(RoundCredits(10.0) == 10);
  assert(RoundCredits(14.0) == 14);
  assert(RoundCredits(124.0) == 120);
  assert(RoundCredits(125.0) == 130);
  assert(RoundCredits(12345.0) == 12000);
  assert(RoundCredits(12500.0) == 13000);
  assert(RoundCredits(25000.0) == 25000);
  ++g_passed;
}

static void TestPayout() {
  // Festival mode (style == 1): (cars - place + 1) / cars
  assert(Payout(10000, 1, 8, kFestivalStyle) == 10000);
  assert(Payout(10000, 2, 8, kFestivalStyle) == 8800);  // 8750 -> 8800
  assert(Payout(10000, 4, 8, kFestivalStyle) == 6300);  // 6250 -> 6300
  assert(Payout(10000, 8, 8, kFestivalStyle) == 1300);  // 1250 -> 1300
  // Street mode (style == 2): 1st=100%, 2nd=50%, 3rd=25%, 4th=0
  assert(Payout(20000, 1, 8, kStreetStyle) == 20000);
  assert(Payout(20000, 2, 8, kStreetStyle) == 10000);
  assert(Payout(20000, 3, 8, kStreetStyle) == 5000);
  assert(Payout(20000, 4, 8, kStreetStyle) == 0);
  // Invalid inputs
  assert(Payout(10000, 0, 8, kFestivalStyle) == 0);
  assert(Payout(10000, 9, 8, kFestivalStyle) == 0);
  assert(Payout(10000, 1, 1, kFestivalStyle) == 0);
  assert(Payout(10000, 1, 8, 99) == 0);
  ++g_passed;
}

static void TestOnlinePaid() {
  CoopResult r;
  r.has_winnings_before = true;
  r.winnings_before = 10000;
  r.has_winnings_after = true;
  r.winnings_after = 12500;
  auto paid = OnlinePaid(r, 15000, true, true);
  assert(paid.has_value() && *paid == 2500);

  // If after is missing, fall back to online_now
  r.has_winnings_after = false;
  paid = OnlinePaid(r, 13000, true, true);
  assert(paid.has_value() && *paid == 3000);

  // If online_now < before (different save), unknown -> nullopt
  paid = OnlinePaid(r, 5000, true, true);
  assert(!paid.has_value());

  // If winnings missing -> nullopt
  r.has_winnings_before = false;
  paid = OnlinePaid(r, 13000, true, true);
  assert(!paid.has_value());
  ++g_passed;
}

static void TestJsonRoundTrip() {
  const std::string payload = R"({
    "results": [
      {
        "id": "res-1",
        "event": 105,
        "place": 1,
        "places": 8,
        "code": "FR05",
        "host": "Driver \"A\"",
        "at": 1700000100.5,
        "until": 1702592100,
        "winnings": [50000, 52000],
        "winnings_at": 1700000300,
        "extra_ignored": {"nested": [1, 2, true, false, null]}
      },
      {
        "id": "res-2",
        "event": 209,
        "place": 3,
        "places": 6,
        "code": "SR09",
        "winnings": [52000, null]
      }
    ]
  })";
  const auto results = ParseCoopResultsJson(payload);
  assert(results.size() == 2);
  assert(results[0].id == "res-1");
  assert(results[0].event == 105);
  assert(results[0].place == 1);
  assert(results[0].places == 8);
  assert(results[0].code == "FR05");
  assert(results[0].host == "Driver \"A\"");
  assert(results[0].has_winnings_before && results[0].winnings_before == 50000);
  assert(results[0].has_winnings_after && results[0].winnings_after == 52000);
  assert(results[0].has_winnings_at);

  assert(results[1].id == "res-2");
  assert(results[1].event == 209);
  assert(results[1].place == 3);
  assert(results[1].places == 6);
  assert(results[1].has_winnings_before && results[1].winnings_before == 52000);
  assert(!results[1].has_winnings_after);

  const std::string confirmed = BuildAppliedJson({"res-1", "a\"b\\c"});
  assert(confirmed == "{\"ids\":[\"res-1\",\"a\\\"b\\\\c\"]}");
  ++g_passed;
}

static void TestApplyCareerGrants() {
  // Fake in-memory gamedb + PlayerDatabase
  std::map<int32_t, CoopEventMeta> events;
  events[105] = CoopEventMeta{1, kFestivalStyle, 10000, "FR05", {1001, 1002}, {106, 107}};
  events[106] = CoopEventMeta{2, kFestivalStyle, 15000, "FR06", {1003}, {}};
  events[209] = CoopEventMeta{2, kStreetStyle, 20000, "SR09", {2001}, {210}};
  events[300] = CoopEventMeta{3, kFestivalStyle, 25000, "FR30", {3001}, {}};  // locked!

  std::set<int32_t> unlocked = {105, 209};
  std::map<int32_t, int32_t> event_places = {{209, 2}};  // SR09 already 2nd
  std::map<int32_t, int32_t> race_places = {{2001, 2}};

  CareerStore store;
  store.lookup_event = [&](int32_t id) -> std::optional<CoopEventMeta> {
    auto it = events.find(id);
    if (it == events.end()) return std::nullopt;
    return it->second;
  };
  store.is_unlocked = [&](int32_t id) { return unlocked.count(id) != 0; };
  store.get_event_place = [&](int32_t id) -> std::optional<int32_t> {
    auto it = event_places.find(id);
    if (it == event_places.end()) return std::nullopt;
    return it->second;
  };
  store.set_event_place = [&](int32_t id, int32_t place, bool) { event_places[id] = place; };
  store.get_race_place = [&](int32_t id) -> std::optional<int32_t> {
    auto it = race_places.find(id);
    if (it == race_places.end()) return std::nullopt;
    return it->second;
  };
  store.set_race_place = [&](int32_t id, int32_t place, bool) { race_places[id] = place; };
  store.get_wristband_points = [&](int32_t level, int32_t place) -> int64_t {
    return int64_t(level) * int64_t(std::max(0, 10 - place)) * 100;
  };
  store.unlock_event = [&](int32_t id) -> bool { return unlocked.insert(id).second; };

  std::vector<CoopResult> results;
  // 1) First-time win on FR05 (unlocked): 10000 prize - 2000 online = +8000 CR, +900 XP, unlocks 106 & 107
  {
    CoopResult r;
    r.id = "r1";
    r.event = 105;
    r.place = 1;
    r.places = 8;
    r.code = "FR05";
    r.has_winnings_before = true;
    r.winnings_before = 50000;
    r.has_winnings_after = true;
    r.winnings_after = 52000;
    results.push_back(r);
  }
  // 2) Chained event 106 (unlocked BY r1 above!): 2nd place, uses online_now (53000 - 52000 = 1000)
  //    Payout(15000, 2, 8, festival) = RoundCredits(13125) = 13000; minus 1000 = 12000 CR; XP = 2*8*100 = 1600
  {
    CoopResult r;
    r.id = "r2";
    r.event = 106;
    r.place = 2;
    r.places = 8;
    r.has_winnings_before = true;
    r.winnings_before = 52000;
    results.push_back(r);
  }
  // 3) SR09 already 2nd -> finished 3rd (no improvement): unchanged & confirmed
  {
    CoopResult r;
    r.id = "r3";
    r.event = 209;
    r.place = 3;
    r.places = 8;
    results.push_back(r);
  }
  // 4) SR09 improved from 2nd to 1st, unknown winnings -> +0 CR (no double-pay), delta XP = 2*(9-8)*100 = 200, unlocks 210
  {
    CoopResult r;
    r.id = "r4";
    r.event = 209;
    r.place = 1;
    r.places = 8;
    results.push_back(r);
  }
  // 5) Locked event 300 -> waits in locked_ids and MUST NOT be in confirm_ids!
  {
    CoopResult r;
    r.id = "r5";
    r.event = 300;
    r.place = 1;
    r.places = 8;
    results.push_back(r);
  }

  const auto plan = ApplyCareerGrants(results, 1000, 50000, 53000, store, true);
  assert(plan.applied.size() == 3);
  assert(plan.unchanged_ids.size() == 1 && plan.unchanged_ids[0] == "r3");
  assert(plan.locked_ids.size() == 1 && plan.locked_ids[0] == "r5");
  assert(plan.confirm_ids.size() == 4);  // r1, r2, r3, r4 — NOT r5!
  for (const auto& cid : plan.confirm_ids) assert(cid != "r5");

  assert(plan.total_xp == 900 + 1600 + 200);
  assert(plan.total_credits == 8000 + 12000 + 0);
  assert(plan.new_xp == 1000 + 2700);
  assert(plan.new_credits == 50000 + 20000);
  assert(event_places[105] == 1 && race_places[1001] == 1 && race_places[1002] == 1);
  assert(event_places[106] == 2 && race_places[1003] == 2);
  assert(event_places[209] == 1 && race_places[2001] == 1);
  assert(unlocked.count(106) && unlocked.count(107) && unlocked.count(210));
  assert(!unlocked.count(300));

  std::string title, body;
  FormatGrantToast(plan, title, body);
  assert(title == "CO-OP CAREER SYNCED");
  assert(body.find("3 EVENTS") != std::string::npos);
  assert(body.find("+2700 XP") != std::string::npos);
  assert(body.find("+20,000 CR") != std::string::npos);
  assert(body.find("1 LOCKED") != std::string::npos);
  ++g_passed;
}

static void TestClamping() {
  CareerStore store;
  store.lookup_event = [](int32_t) {
    return CoopEventMeta{5, kFestivalStyle, 100000, "FR99", {}, {}};
  };
  store.is_unlocked = [](int32_t) { return true; };
  store.get_event_place = [](int32_t) { return std::nullopt; };
  store.set_event_place = [](int32_t, int32_t, bool) {};
  store.get_race_place = [](int32_t) { return std::nullopt; };
  store.set_race_place = [](int32_t, int32_t, bool) {};
  store.get_wristband_points = [](int32_t, int32_t) { return 5000; };
  store.unlock_event = [](int32_t) { return false; };

  CoopResult r;
  r.id = "clamp";
  r.event = 999;
  r.place = 1;
  r.places = 8;
  r.has_winnings_before = true;
  r.winnings_before = 0;
  r.has_winnings_after = true;
  r.winnings_after = 0;

  const auto plan = ApplyCareerGrants({r}, kMaxXp - 100, kMaxCredits - 500, 0, store, true);
  assert(plan.new_xp == kMaxXp);
  assert(plan.total_xp == 100);
  assert(plan.new_credits == kMaxCredits);
  assert(plan.total_credits == 500);
  ++g_passed;
}

int main() {
  TestRoundCredits();
  TestPayout();
  TestOnlinePaid();
  TestJsonRoundTrip();
  TestApplyCareerGrants();
  TestClamping();
  std::printf("live_phase4_coop_test: %d/6 PASS\n", g_passed);
  return 0;
}
