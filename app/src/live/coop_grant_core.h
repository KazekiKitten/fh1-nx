// FH1-nx: Pure, SDK-free Co-op Festival career progression grant core.
// Ported 1:1 from ForzaHorizon1-ReImagined/launcher/forza_launcher/coop_grant.py so
// Nintendo Switch can apply Co-op Festival results directly through FH1's own live
// SQLite engine + ForzaProfile accessors without external sqlite3 or offline save parsing.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace forza::coop_grant {

inline constexpr size_t kMaxResults = 50;
inline constexpr int64_t kMaxCredits = 999'999'999;
inline constexpr int64_t kMaxXp = 2'147'483'647;
inline constexpr int kFestivalStyle = 1;
inline constexpr int kStreetStyle = 2;

struct CoopResult {
  std::string id;
  int32_t event = 0;
  int32_t place = 0;
  int32_t places = 0;
  std::string code;
  std::string host;
  double at = 0.0;
  double until = 0.0;
  bool has_winnings_before = false;
  int64_t winnings_before = 0;
  bool has_winnings_after = false;
  int64_t winnings_after = 0;
  bool has_winnings_at = false;
  double winnings_at = 0.0;
};

struct CoopEventMeta {
  int32_t level = 0;
  int32_t style = 0;
  int64_t cash_prize = 0;
  std::string code;
  std::vector<int32_t> race_ids;
  std::vector<int32_t> unlock_event_ids;
};

struct CoopGrantChange {
  int32_t event = 0;
  std::string code;
  int32_t place = 0;
  int32_t old_place = 0;  // 0 = not previously raced
  int64_t xp = 0;
  int64_t credits = 0;
  std::vector<int32_t> unlocked;
  bool has_online = false;
  int64_t online = 0;
};

struct CoopGrantPlan {
  std::vector<CoopGrantChange> applied;
  std::vector<std::string> unchanged_ids;
  std::vector<std::string> locked_ids;
  std::vector<std::string> confirm_ids;  // settled + unchanged IDs to confirm with server
  int64_t total_xp = 0;
  int64_t total_credits = 0;
  int64_t new_xp = 0;
  int64_t new_credits = 0;
};

// ---- Career payout & credit rounding rules (FH1 Base/TU4) ----

// Matches sub_826984E8 (coop_grant.py:round_credits):
// Below 10 -> 0; otherwise rounded to two significant figures.
inline int64_t RoundCredits(double value) {
  if (!(value >= 10.0) || !std::isfinite(value)) return 0;
  const double exp10 = std::floor(std::log10(value)) - 1.0;
  const double step = std::pow(10.0, exp10);
  if (!(step > 0.0)) return 0;
  return int64_t(std::floor(value / step + 0.5) * step);
}

// Matches sub_8269BA50 (coop_grant.py:payout):
// Street mode (style == 2): TopThreeFinish (1st 100%, 2nd 50%, 3rd 25%, else 0).
// Festival mode (style == 1): (cars - place + 1) / cars.
inline int64_t Payout(int64_t cash, int32_t place, int32_t cars, int32_t style) {
  if (cash <= 0 || cars <= 1 || place < 1 || place > cars) return 0;
  double share = 0.0;
  if (style == kStreetStyle) {
    if (place == 1) {
      share = 1.0;
    } else if (place == 2) {
      share = 0.5;
    } else if (place == 3) {
      share = 0.25;
    } else {
      return 0;
    }
  } else if (style == kFestivalStyle) {
    share = double(cars - place + 1) / double(cars);
  } else {
    return 0;
  }
  return RoundCredits(double(cash) * share);
}

// Matches coop_grant.py:online_paid:
// Computes what the online round itself already paid into Main/OnlineWinnings.
// Returns std::nullopt if unknown (in which case prize is 0 so we never double-pay).
inline std::optional<int64_t> OnlinePaid(const CoopResult& r, std::optional<int64_t> online_now,
                                         bool after_ok = true, bool now_ok = true) {
  if (!r.has_winnings_before) return std::nullopt;
  if (r.has_winnings_after && after_ok && r.winnings_after >= r.winnings_before) {
    return r.winnings_after - r.winnings_before;
  }
  if (online_now.has_value() && now_ok && *online_now >= r.winnings_before) {
    return *online_now - r.winnings_before;
  }
  return std::nullopt;
}

// ---- Minimal rock-solid JSON parser/serializer for /coop/results ----

namespace detail {

class JsonCursor {
 public:
  explicit JsonCursor(std::string_view s) : s_(s) {}

  void SkipWs() {
    while (pos_ < s_.size() &&
           (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
      ++pos_;
    }
  }

  bool Eof() {
    SkipWs();
    return pos_ >= s_.size();
  }

  char Peek() {
    SkipWs();
    return pos_ < s_.size() ? s_[pos_] : '\0';
  }

  bool Consume(char c) {
    SkipWs();
    if (pos_ < s_.size() && s_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool ParseString(std::string& out) {
    SkipWs();
    if (pos_ >= s_.size() || s_[pos_] != '"') return false;
    ++pos_;
    out.clear();
    while (pos_ < s_.size()) {
      const char c = s_[pos_++];
      if (c == '"') return true;
      if (c == '\\') {
        if (pos_ >= s_.size()) return false;
        const char esc = s_[pos_++];
        switch (esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            if (pos_ + 4 > s_.size()) return false;
            unsigned cp = 0;
            for (int i = 0; i < 4; ++i) {
              const char h = s_[pos_++];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= unsigned(h - '0');
              else if (h >= 'a' && h <= 'f') cp |= unsigned(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= unsigned(h - 'A' + 10);
              else return false;
            }
            if (cp < 0x80) {
              out.push_back(char(cp));
            } else if (cp < 0x800) {
              out.push_back(char(0xC0 | (cp >> 6)));
              out.push_back(char(0x80 | (cp & 0x3F)));
            } else {
              out.push_back(char(0xE0 | (cp >> 12)));
              out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
              out.push_back(char(0x80 | (cp & 0x3F)));
            }
            break;
          }
          default: out.push_back(esc); break;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool ParseNull() {
    SkipWs();
    if (s_.substr(pos_, 4) == "null") {
      pos_ += 4;
      return true;
    }
    return false;
  }

  bool ParseInt64(int64_t& out) {
    SkipWs();
    const size_t start = pos_;
    if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
      pos_ = start;
      return false;
    }
    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    if (pos_ < s_.size() && (s_[pos_] == '.' || s_[pos_] == 'e' || s_[pos_] == 'E')) {
      // Float, not integer
      pos_ = start;
      return false;
    }
    const std::string token(s_.substr(start, pos_ - start));
    try {
      out = std::stoll(token);
      return true;
    } catch (...) {
      pos_ = start;
      return false;
    }
  }

  bool ParseDouble(double& out) {
    SkipWs();
    const size_t start = pos_;
    if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
      pos_ = start;
      return false;
    }
    while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    if (pos_ < s_.size() && s_[pos_] == '.') {
      ++pos_;
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    const std::string token(s_.substr(start, pos_ - start));
    try {
      out = std::stod(token);
      return true;
    } catch (...) {
      pos_ = start;
      return false;
    }
  }

  bool SkipValue(int depth = 0) {
    if (depth > 32) return false;
    SkipWs();
    if (pos_ >= s_.size()) return false;
    const char c = s_[pos_];
    if (c == '"') {
      std::string dummy;
      return ParseString(dummy);
    }
    if (c == '{') {
      ++pos_;
      if (Consume('}')) return true;
      for (;;) {
        std::string key;
        if (!ParseString(key) || !Consume(':') || !SkipValue(depth + 1)) return false;
        if (Consume('}')) return true;
        if (!Consume(',')) return false;
      }
    }
    if (c == '[') {
      ++pos_;
      if (Consume(']')) return true;
      for (;;) {
        if (!SkipValue(depth + 1)) return false;
        if (Consume(']')) return true;
        if (!Consume(',')) return false;
      }
    }
    if (s_.substr(pos_, 4) == "true") {
      pos_ += 4;
      return true;
    }
    if (s_.substr(pos_, 5) == "false") {
      pos_ += 5;
      return true;
    }
    if (s_.substr(pos_, 4) == "null") {
      pos_ += 4;
      return true;
    }
    double num = 0.0;
    return ParseDouble(num);
  }

 private:
  std::string_view s_;
  size_t pos_ = 0;
};

inline bool ParseResultObject(JsonCursor& cur, CoopResult& out) {
  if (!cur.Consume('{')) return false;
  out = CoopResult{};
  if (cur.Consume('}')) return true;
  for (;;) {
    std::string key;
    if (!cur.ParseString(key) || !cur.Consume(':')) return false;
    if (key == "id") {
      if (!cur.ParseString(out.id)) {
        if (!cur.SkipValue()) return false;
      }
    } else if (key == "event") {
      int64_t v = 0;
      if (cur.ParseInt64(v)) out.event = int32_t(v);
      else if (!cur.SkipValue()) return false;
    } else if (key == "place") {
      int64_t v = 0;
      if (cur.ParseInt64(v)) out.place = int32_t(v);
      else if (!cur.SkipValue()) return false;
    } else if (key == "places") {
      int64_t v = 0;
      if (cur.ParseInt64(v)) out.places = int32_t(v);
      else if (!cur.SkipValue()) return false;
    } else if (key == "code") {
      if (!cur.ParseString(out.code)) {
        if (!cur.SkipValue()) return false;
      }
    } else if (key == "host") {
      if (!cur.ParseString(out.host)) {
        if (!cur.SkipValue()) return false;
      }
    } else if (key == "at") {
      double v = 0.0;
      if (cur.ParseDouble(v)) out.at = v;
      else if (!cur.SkipValue()) return false;
    } else if (key == "until") {
      double v = 0.0;
      if (cur.ParseDouble(v)) out.until = v;
      else if (!cur.SkipValue()) return false;
    } else if (key == "winnings_at") {
      double v = 0.0;
      if (cur.ParseDouble(v)) {
        out.has_winnings_at = true;
        out.winnings_at = v;
      } else if (!cur.SkipValue()) {
        return false;
      }
    } else if (key == "winnings") {
      if (cur.Consume('[')) {
        if (!cur.Consume(']')) {
          int64_t before = 0;
          if (cur.ParseInt64(before)) {
            out.has_winnings_before = true;
            out.winnings_before = before;
          } else if (!cur.SkipValue()) {
            return false;
          }
          if (cur.Consume(',')) {
            int64_t after = 0;
            if (cur.ParseInt64(after)) {
              out.has_winnings_after = true;
              out.winnings_after = after;
            } else if (!cur.ParseNull() && !cur.SkipValue()) {
              return false;
            }
          }
          while (cur.Consume(',')) {
            if (!cur.SkipValue()) return false;
          }
          if (!cur.Consume(']')) return false;
        }
      } else if (!cur.SkipValue()) {
        return false;
      }
    } else {
      if (!cur.SkipValue()) return false;
    }
    if (cur.Consume('}')) return true;
    if (!cur.Consume(',')) return false;
  }
}

}  // namespace detail

inline std::vector<CoopResult> ParseCoopResultsJson(std::string_view json) {
  std::vector<CoopResult> out;
  detail::JsonCursor cur(json);
  if (!cur.Consume('{')) return out;
  if (cur.Consume('}')) return out;
  for (;;) {
    std::string key;
    if (!cur.ParseString(key) || !cur.Consume(':')) break;
    if (key == "results" && cur.Consume('[')) {
      if (!cur.Consume(']')) {
        for (;;) {
          if (cur.Peek() == '{') {
            CoopResult item;
            if (!detail::ParseResultObject(cur, item)) return out;
            if (out.size() < kMaxResults) out.push_back(std::move(item));
          } else {
            if (!cur.SkipValue()) return out;
          }
          if (cur.Consume(']')) break;
          if (!cur.Consume(',')) return out;
        }
      }
    } else {
      if (!cur.SkipValue()) break;
    }
    if (cur.Consume('}')) break;
    if (!cur.Consume(',')) break;
  }
  return out;
}

inline std::string JsonEscape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 2);
  out.push_back('"');
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          static constexpr char kHex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(kHex[(c >> 4) & 0xF]);
          out.push_back(kHex[c & 0xF]);
        } else {
          out.push_back(char(c));
        }
        break;
    }
  }
  out.push_back('"');
  return out;
}

inline std::string BuildAppliedJson(const std::vector<std::string>& ids) {
  std::string out = "{\"ids\":[";
  for (size_t i = 0; i < ids.size(); ++i) {
    if (i > 0) out.push_back(',');
    out += JsonEscape(ids[i]);
  }
  out += "]}";
  return out;
}

// ---- Functional Career Grant Engine (mirrors coop_grant.py:career) ----

struct CareerStore {
  std::function<std::optional<CoopEventMeta>(int32_t event_id)> lookup_event;
  std::function<bool(int32_t event_id)> is_unlocked;
  std::function<std::optional<int32_t>(int32_t event_id)> get_event_place;
  std::function<void(int32_t event_id, int32_t place, bool existed)> set_event_place;
  std::function<std::optional<int32_t>(int32_t race_id)> get_race_place;
  std::function<void(int32_t race_id, int32_t place, bool existed)> set_race_place;
  std::function<int64_t(int32_t level, int32_t place)> get_wristband_points;
  std::function<bool(int32_t event_id)> unlock_event;  // returns true if newly inserted
};

inline CoopGrantPlan ApplyCareerGrants(const std::vector<CoopResult>& results, int64_t xp,
                                       int64_t credits, std::optional<int64_t> online_now,
                                       const CareerStore& store, bool now_ok = true) {
  CoopGrantPlan plan;
  const int64_t start_xp = std::clamp<int64_t>(xp, 0, kMaxXp);
  const int64_t start_credits = std::clamp<int64_t>(credits, 0, kMaxCredits);
  int64_t cur_xp = start_xp;
  int64_t cur_credits = start_credits;
  std::set<int32_t> settled_events;

  const size_t limit = std::min(results.size(), kMaxResults);
  for (size_t i = 0; i < limit; ++i) {
    const CoopResult& r = results[i];
    const int32_t cars = r.places > 0 ? r.places : 8;
    const auto meta = (r.event > 0) ? store.lookup_event(r.event) : std::nullopt;
    if (!meta.has_value() || r.place < 1 || cars < 1 || r.place > cars || cars > 8 ||
        (meta->style != kFestivalStyle && meta->style != kStreetStyle)) {
      if (!r.id.empty()) plan.unchanged_ids.push_back(r.id);
      continue;
    }
    if (!store.is_unlocked(r.event)) {
      if (!r.id.empty()) plan.locked_ids.push_back(r.id);
      continue;
    }
    const auto old_opt = store.get_event_place(r.event);
    if (old_opt.has_value() && *old_opt >= 1 && *old_opt <= r.place) {
      if (!r.id.empty()) plan.unchanged_ids.push_back(r.id);
      continue;
    }

    // Update Career_RaceResults for each race of the event.
    for (int32_t race_id : meta->race_ids) {
      const auto stored = store.get_race_place(race_id);
      if (!stored.has_value()) {
        store.set_race_place(race_id, r.place, false);
      } else if (!(*stored >= 1 && *stored <= r.place)) {
        store.set_race_place(race_id, r.place, true);
      }
    }

    // Update Career_EventResults.
    store.set_event_place(r.event, r.place, old_opt.has_value());

    // Wristband XP delta for the improvement.
    const int64_t new_pts = store.get_wristband_points(meta->level, r.place);
    const int64_t old_pts =
        old_opt.has_value() ? store.get_wristband_points(meta->level, *old_opt) : 0;
    const int64_t gained_xp = std::max<int64_t>(0, new_pts - old_pts);

    // Prize minus online winnings already paid by the online race.
    const auto online = OnlinePaid(r, online_now, true, now_ok);
    const int64_t prize =
        online.has_value()
            ? std::max<int64_t>(0, Payout(meta->cash_prize, r.place, cars, meta->style) - *online)
            : 0;

    cur_xp = std::min<int64_t>(kMaxXp, cur_xp + gained_xp);
    cur_credits = std::min<int64_t>(kMaxCredits, cur_credits + prize);

    CoopGrantChange change;
    change.event = r.event;
    change.code = !r.code.empty() ? r.code : (!meta->code.empty() ? meta->code : std::to_string(r.event));
    change.place = r.place;
    change.old_place = old_opt.value_or(0);
    change.xp = gained_xp;
    change.credits = prize;
    change.has_online = online.has_value();
    change.online = online.value_or(0);
    for (int32_t unlock_id : meta->unlock_event_ids) {
      if (store.unlock_event(unlock_id)) change.unlocked.push_back(unlock_id);
    }
    settled_events.insert(r.event);
    plan.applied.push_back(std::move(change));
  }

  // Confirm all results that were either unchanged or belong to an applied event.
  // Locked results are intentionally NOT confirmed so they stay on the server until unlocked.
  std::set<std::string> unchanged_set(plan.unchanged_ids.begin(), plan.unchanged_ids.end());
  for (size_t i = 0; i < limit; ++i) {
    const CoopResult& r = results[i];
    if (r.id.empty()) continue;
    if (unchanged_set.count(r.id) || settled_events.count(r.event)) {
      plan.confirm_ids.push_back(r.id);
    }
  }

  plan.new_xp = cur_xp;
  plan.new_credits = cur_credits;
  plan.total_xp = cur_xp - start_xp;
  plan.total_credits = cur_credits - start_credits;
  return plan;
}

inline std::string FormatCreditsShort(int64_t cr) {
  std::string s = std::to_string(cr);
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (i > 0 && (s.size() - i) % 3 == 0) out.push_back(',');
    out.push_back(s[i]);
  }
  return out;
}

inline void FormatGrantToast(const CoopGrantPlan& plan, std::string& title, std::string& body) {
  if (!plan.applied.empty()) {
    title = "CO-OP CAREER SYNCED";
    body = std::to_string(plan.applied.size()) +
           (plan.applied.size() == 1 ? " EVENT" : " EVENTS");
    if (plan.total_xp > 0) body += "  +" + std::to_string(plan.total_xp) + " XP";
    if (plan.total_credits > 0) body += "  +" + FormatCreditsShort(plan.total_credits) + " CR";
    if (!plan.locked_ids.empty()) {
      body += "  (" + std::to_string(plan.locked_ids.size()) + " LOCKED)";
    }
  } else if (!plan.locked_ids.empty()) {
    title = "CO-OP RESULTS WAITING";
    body = std::to_string(plan.locked_ids.size()) +
           (plan.locked_ids.size() == 1 ? " LOCKED EVENT WAITING" : " LOCKED EVENTS WAITING");
  } else {
    title = "CO-OP CAREER";
    body = "UP TO DATE";
  }
}

}  // namespace forza::coop_grant
