// Host unit test for Custom Race core logic (app/src/fh1_custom_race_core.h).
// Ported from ForzaHorizon1-ReImagined/forza-recomp/tests/custom_race_test.cpp.
#include "fh1_custom_race_core.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace cr = forza::custom_race;

#define CHECK(x)                                            \
  do {                                                      \
    if (!(x)) {                                             \
      std::fprintf(stderr, "custom race: FAIL: %s\n", #x);  \
      std::exit(1);                                         \
    }                                                       \
  } while (false)

namespace {

bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

int Find(const std::vector<std::string>& sql, const std::string& part) {
  for (size_t i = 0; i < sql.size(); ++i)
    if (Has(sql[i], part)) return int(i);
  return -1;
}

int Count(const std::vector<std::string>& sql, const std::string& part) {
  int n = 0;
  for (const auto& s : sql) n += Has(s, part);
  return n;
}

cr::Settings Make(uint32_t cls, uint32_t laps, uint32_t opponents, uint32_t time) {
  cr::Settings s;
  s.event = 61;
  s.class_id = cls;
  s.laps = laps;
  s.opponents = opponents;
  s.time_of_day = time;
  return s;
}

void Clamping() {
  auto s = cr::Sanitize(Make(0, 0, 0, 12345));
  CHECK(s.class_id == 1 && s.laps == 1 && s.opponents == 1 && s.time_of_day == 0);
  s = cr::Sanitize(Make(99, 50, 12, 70200));
  CHECK(s.class_id == 9 && s.laps == 10 && s.opponents == 7 && s.time_of_day == 70200);
  s = cr::Sanitize(Make(5, 3, 4, 45000));
  CHECK(s.class_id == 5 && s.laps == 3 && s.opponents == 4 && s.time_of_day == 45000);

  cr::EventInfo e;
  e.id = 4;
  e.target_class = 4;
  e.laps = 2;
  e.drivers = 0;
  auto d = cr::Defaults(e);
  CHECK(d.event == 4 && d.class_id == 4 && d.laps == 2 && d.opponents == 1 && d.time_of_day == 0 &&
        d.weather == 0);

  const auto sql = cr::ArmStatements(Make(5, 0, 12, 0), true);
  CHECK(Count(sql, "INSERT INTO temp.EventParticipants") == 7);
  CHECK(Find(sql, "NumberOfDrivers=7,") >= 0);
  CHECK(Find(sql, "SET NumLaps=1 WHERE EventId=61") >= 0);
}

void Order() {
  const auto sql = cr::ArmStatements(Make(6, 3, 5, 45000), true);
  const auto drop = cr::DisarmStatements();
  CHECK(sql.size() > drop.size());
  for (size_t i = 0; i < drop.size(); ++i) CHECK(sql[i] == drop[i]);
  for (const char* t : {"Events", "Races", "EventParticipants", "EventRestrictions",
                        "EventRecommendedCars", "CustomRacePool", "CustomRaceDrivers"})
    CHECK(Find(drop, std::string("DROP TABLE IF EXISTS temp.") + t) >= 0);

  const int drivers = Find(sql, "CREATE TEMP TABLE CustomRaceDrivers");
  const int pool = Find(sql, "CREATE TEMP TABLE CustomRacePool");
  const int shadow = Find(sql, "CREATE TEMP TABLE EventParticipants");
  const int place = Find(sql, "INSERT INTO temp.EventParticipants");
  CHECK(drivers >= 0 && pool >= 0 && shadow >= 0 && place >= 0);
  CHECK(drivers < shadow && pool < place && shadow < place);
  CHECK(Count(sql, "INSERT INTO temp.EventParticipants") == 5);

  CHECK(Find(sql, "CREATE TEMP TABLE Events") < Find(sql, "UPDATE temp.Events"));
  CHECK(Find(sql, "CREATE TEMP TABLE Races") < Find(sql, "UPDATE temp.Races"));
  CHECK(Find(sql, "CREATE TEMP TABLE EventRestrictions") <
        Find(sql, "UPDATE temp.EventRestrictions"));
  CHECK(Find(sql, "CREATE TEMP TABLE EventRecommendedCars") <
        Find(sql, "INSERT INTO temp.EventRecommendedCars"));

  CHECK(Find(sql, "CREATE TEMP TABLE EventRestrictions AS SELECT * FROM EventRestrictions") >= 0);
  CHECK(Find(sql, "Value='00000000'||substr(Value,9,2) WHERE EventID=61") >= 0);
  CHECK(Find(sql, "TargetClass=6,") >= 0);
  CHECK(Find(sql, "TimeOfDayStart=45000") >= 0);
  CHECK(Find(sql, "ClassID=6") >= 0);
  CHECK(Find(sql, "WHERE Id=61") >= 0);
}

void LapsOnlyForCircuits() {
  CHECK(cr::IsCircuit(2) && !cr::IsCircuit(1) && !cr::IsCircuit(4));
  const auto circuit = cr::ArmStatements(Make(4, 5, 3, 0), true);
  const auto sprint = cr::ArmStatements(Make(4, 5, 3, 0), false);
  CHECK(Find(circuit, "UPDATE temp.Races SET NumLaps=5 WHERE EventId=61") >= 0);
  CHECK(Count(sprint, "UPDATE temp.Races") == 0);
  CHECK(Find(sprint, "CREATE TEMP TABLE Races") >= 0);
  CHECK(Count(sprint, "TimeOfDayStart") == 0);
}

void Types() {
  CHECK(cr::SupportedType(1) && cr::SupportedType(2) && cr::SupportedType(4));
  CHECK(!cr::SupportedType(0) && !cr::SupportedType(3) && !cr::SupportedType(7) &&
        !cr::SupportedType(11) && !cr::SupportedType(12));
}

void WeatherSanitization() {
  for (uint32_t id = 0; id <= 7; ++id) {
    auto s = Make(5, 3, 4, 45000);
    s.weather = id;
    CHECK(cr::Sanitize(s).weather == id);
  }
  auto s = Make(5, 3, 4, 45000);
  s.weather = 8;
  CHECK(cr::Sanitize(s).weather == 0);
  s.weather = 99;
  CHECK(cr::Sanitize(s).weather == 0);
  cr::EventInfo e;
  e.id = 7;
  CHECK(cr::Defaults(e).weather == 0);
}

void OfflineGate() {
  CHECK(cr::OfflineAllowed(true, 1, 0, false, false));
  CHECK(!cr::OfflineAllowed(false, 1, 0, false, false));
  CHECK(!cr::OfflineAllowed(true, 0, 0, false, false));
  CHECK(!cr::OfflineAllowed(true, 1, 1, false, false));
  CHECK(!cr::OfflineAllowed(true, 1, 0, true, false));
  CHECK(!cr::OfflineAllowed(true, 1, 0, false, true));
}

}  // namespace

int main() {
  Clamping();
  Order();
  LapsOnlyForCircuits();
  Types();
  WeatherSanitization();
  OfflineGate();
  std::puts("custom race: OK");
  return 0;
}
