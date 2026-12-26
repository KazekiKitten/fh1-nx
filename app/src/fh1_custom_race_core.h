// FH1-nx: Custom Race core (option lists, clamping, offline gate, SQL).
// Ported from ForzaHorizon1-ReImagined/forza-recomp/src/platform/custom_race.h
// and src/platform/pause_car_access.h (GPL-3.0-or-later).
//
// No SDK dependency so tools/tests/custom_race_test.cpp compiles it directly.
// The TU4 hooks live in app/src/live/custom_race_nx.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct PPCContext;

namespace forza::custom_race {

struct ClassChoice {
  uint32_t id;        // CarClasses.Id / Data_Car.ClassID / Events.TargetClass
  const char* label;  // CarClasses code (CLASS_E ... CLASS_R1)
};
inline constexpr std::array<ClassChoice, 9> kClasses{{{1, "E"},
                                                      {2, "D"},
                                                      {3, "C"},
                                                      {4, "B"},
                                                      {5, "A"},
                                                      {6, "S"},
                                                      {7, "R3"},
                                                      {8, "R2"},
                                                      {9, "R1"}}};

struct TimeChoice {
  uint32_t seconds;  // Events.TimeOfDayStart (seconds after midnight); 0 keeps the event's
  const char* label;
};
inline constexpr std::array<TimeChoice, 7> kTimes{{{0, "EVENT DEFAULT"},
                                                   {23400, "DAWN"},
                                                   {32400, "MORNING"},
                                                   {45000, "MIDDAY"},
                                                   {55800, "AFTERNOON"},
                                                   {70200, "SUNSET"},
                                                   {86100, "MIDNIGHT"}}};

struct WeatherChoice {
  uint32_t id;  // 0 = settings default, 1..7 = Clear/Overcast/Rain/Storm/Snow/Blizzard/Dynamic
  const char* label;
};
inline constexpr std::array<WeatherChoice, 8> kWeathers{{{0, "SETTINGS DEFAULT"},
                                                         {1, "CLEAR"},
                                                         {2, "OVERCAST"},
                                                         {3, "RAIN"},
                                                         {4, "THUNDERSTORM"},
                                                         {5, "SNOW"},
                                                         {6, "BLIZZARD"},
                                                         {7, "DYNAMIC"}}};

inline constexpr uint32_t kMinOpponents = 1, kMaxOpponents = 7;
inline constexpr uint32_t kMinLaps = 1, kMaxLaps = 10;

// CareerTypeId values: 1 festival point-to-point, 2 festival circuit, 4 street race.
inline bool SupportedType(uint32_t career_type) {
  return career_type == 1 || career_type == 2 || career_type == 4;
}
inline bool IsCircuit(uint32_t career_type) { return career_type == 2; }

// Offline-only gate (upstream pause_car_access::Allowed): known Colorado free roam
// (presence == 1, region == 0) with neither an active network nor a session.
inline bool OfflineAllowed(bool known, uint32_t presence, uint32_t region, bool network,
                           bool session) {
  return known && presence == 1 && region == 0 && !network && !session;
}

struct EventInfo {
  uint32_t id = 0;
  uint32_t career_type = 0;
  uint32_t target_class = 4;
  uint32_t laps = 1;
  uint32_t drivers = 7;
  uint32_t time_of_day = 0;
};

struct Settings {
  uint32_t event = 0;
  uint32_t class_id = 4;
  uint32_t laps = 1;
  uint32_t opponents = 7;
  uint32_t time_of_day = 0;  // seconds, 0 = event default
  uint32_t weather = 0;      // 0 = settings default, 1..7 = kWeathers
};

inline uint32_t Clamp(uint32_t v, uint32_t lo, uint32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

inline Settings Sanitize(Settings s) {
  s.class_id = Clamp(s.class_id, kClasses.front().id, kClasses.back().id);
  s.laps = Clamp(s.laps, kMinLaps, kMaxLaps);
  s.opponents = Clamp(s.opponents, kMinOpponents, kMaxOpponents);
  bool listed = false;
  for (const auto& t : kTimes) listed = listed || t.seconds == s.time_of_day;
  if (!listed) s.time_of_day = 0;
  bool weather_listed = false;
  for (const auto& w : kWeathers) weather_listed = weather_listed || w.id == s.weather;
  if (!weather_listed) s.weather = 0;
  return s;
}

inline Settings Defaults(const EventInfo& e) {
  Settings s;
  s.event = e.id;
  s.class_id = e.target_class;
  s.laps = e.laps;
  s.opponents = e.drivers;
  s.time_of_day = 0;
  s.weather = 0;
  return Sanitize(s);
}

inline std::vector<std::string> DisarmStatements() {
  std::vector<std::string> sql;
  for (const char* t : {"Events", "Races", "EventParticipants", "EventRestrictions",
                        "EventRecommendedCars", "CustomRacePool", "CustomRaceDrivers"}) {
    sql.push_back(std::string("DROP TABLE IF EXISTS temp.") + t);
  }
  return sql;
}

// Written for the game's SQLite 3.6.19 (no CTEs). TEMP tables shadow the main database
// until DisarmStatements() runs. Laps only change for circuits.
inline std::vector<std::string> ArmStatements(Settings s, bool circuit) {
  s = Sanitize(s);
  const std::string e = std::to_string(s.event), c = std::to_string(s.class_id);
  const uint32_t d = s.opponents;
  std::vector<std::string> sql = DisarmStatements();
  // Read named drivers before EventParticipants is shadowed.
  sql.push_back("CREATE TEMP TABLE CustomRaceDrivers AS SELECT AIPlayerID, HorizonEventID FROM "
                "EventParticipants WHERE EventID=" + e + " ORDER BY Priority, ID");
  // Installed selectable cars of the class, shuffled (fallback to any installed car of the class).
  sql.push_back("CREATE TEMP TABLE CustomRacePool AS SELECT Id FROM Data_Car WHERE ClassID=" + c +
                " AND IsCarInstalled(Id) AND IsSelectable=1 ORDER BY RANDOM()");
  sql.push_back("INSERT INTO temp.CustomRacePool SELECT Id FROM Data_Car WHERE ClassID=" + c +
                " AND IsCarInstalled(Id) AND (SELECT COUNT(*) FROM temp.CustomRacePool)=0 "
                "ORDER BY RANDOM()");
  sql.push_back("CREATE TEMP TABLE Events AS SELECT * FROM Events");
  std::string events = "UPDATE temp.Events SET TargetClass=" + c +
                       ", NumberOfDrivers=" + std::to_string(d) +
                       ", PlayerGridPosition=CASE WHEN PlayerGridPosition>" +
                       std::to_string(d + 1) + " THEN " + std::to_string(d + 1) +
                       " ELSE PlayerGridPosition END";
  if (s.time_of_day) events += ", TimeOfDayStart=" + std::to_string(s.time_of_day);
  sql.push_back(events + " WHERE Id=" + e);
  sql.push_back("CREATE TEMP TABLE Races AS SELECT * FROM Races");
  if (circuit) {
    sql.push_back("UPDATE temp.Races SET NumLaps=" + std::to_string(s.laps) + " WHERE EventId=" + e);
  }
  // Keep the restriction row (car registration crashes without it) with an empty field mask.
  sql.push_back("CREATE TEMP TABLE EventRestrictions AS SELECT * FROM EventRestrictions");
  sql.push_back("UPDATE temp.EventRestrictions SET Value='00000000'||substr(Value,9,2) WHERE "
                "EventID=" + e);
  sql.push_back("CREATE TEMP TABLE EventParticipants AS SELECT * FROM EventParticipants WHERE "
                "EventID<>" + e);
  // Dealer lists EventRecommendedCars; replace this event's picks with buyable cars of the class.
  sql.push_back("CREATE TEMP TABLE EventRecommendedCars AS SELECT * FROM EventRecommendedCars "
                "WHERE EventID<>" + e);
  sql.push_back("INSERT INTO temp.EventRecommendedCars (EventID,CarID,FirstChoice) SELECT " + e +
                ",Id,0 FROM Data_Car WHERE ClassID=" + c +
                " AND IsSelectable=1 AND IsUnicorn=0 AND IsCarInstalled(Id) ORDER BY "
                "PerformanceIndex DESC");
  for (uint32_t n = 0; n < d; ++n) {
    const std::string k = std::to_string(n);
    sql.push_back(
        "INSERT INTO temp.EventParticipants (ID,EventID,Priority,Ordinal,ColorSequence,BucketId,"
        "HorizonEventID,AIPlayerID,LiveryLevel,TuningLevel) SELECT " +
        std::to_string(900000 + n) + "," + e + "," + k + ",p.Id," + std::to_string(n + 1) +
        ",0,COALESCE((SELECT HorizonEventID FROM temp.CustomRaceDrivers LIMIT 1),''),"
        "COALESCE((SELECT AIPlayerID FROM temp.CustomRaceDrivers WHERE rowid=" + k +
        "%(SELECT COUNT(*) FROM temp.CustomRaceDrivers)+1)," + std::to_string(n + 1) +
        "),0,0 FROM temp.CustomRacePool p WHERE p.rowid=" + k +
        "%(SELECT COUNT(*) FROM temp.CustomRacePool)+1");
  }
  return sql;
}

bool TryBind(PPCContext& ctx, uint8_t* base);
bool TryNotify(PPCContext& ctx, uint8_t* base);
bool TryDestroy(PPCContext& ctx, uint8_t* base);
bool TryInput(PPCContext& ctx, uint8_t* base);
void Tick(PPCContext& ctx, uint8_t* base);

}  // namespace forza::custom_race

namespace forza {
uint16_t CustomRacePad(uint16_t buttons);
}  // namespace forza
