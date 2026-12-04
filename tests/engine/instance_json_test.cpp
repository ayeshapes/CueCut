#include "cuecut/engine/instance_json.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "fixtures.hpp"

using cuecut::engine::ActorIdx;
using cuecut::engine::DayIdx;
using cuecut::engine::DaylightWindow;
using cuecut::engine::DayNight;
using cuecut::engine::DayRange;
using cuecut::engine::DynamicBitset;
using cuecut::engine::InteriorExterior;
using cuecut::engine::Interval;
using cuecut::engine::LocationIdx;
using cuecut::engine::ProblemInstance;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::Weekday;
using nlohmann::json;

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path);
    EXPECT_TRUE(stream.good()) << path;
    return std::string{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

std::string full_text() { return read_file(cuecut::testing::fixture_path("instance/full.json")); }

// Only the required fields.
json minimal() {
    return json::parse(R"({
      "day_count": 3,
      "production_calendar": { "day_zero_weekday": "MONDAY" },
      "locations": [ { "id": "L-1", "availability": [] } ],
      "actors": [ { "id": "A-1", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
      "scenes": [ {
        "id": "S-1", "location_id": "L-1", "actor_ids": ["A-1"], "page_eighths": 8,
        "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60,
        "priority": 2
      } ]
    })");
}

ProblemInstance load(std::string_view text) {
    Result<ProblemInstance> result = cuecut::engine::load_instance_json(text);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    return std::move(result).value();
}

std::string dump(const ProblemInstance& instance) {
    const Result<std::string> result = cuecut::engine::dump_instance_json(instance);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    return result.value();
}

std::vector<int> set_days(const DynamicBitset& domain) {
    std::vector<int> result;
    domain.for_each_set_bit(
        [&result](std::size_t day) { result.push_back(static_cast<int>(day)); });
    return result;
}

// What a scene refers to and may be shot on.
auto references_and_domain(const ProblemInstance& instance, int index) {
    const Scene& scene = instance.scenes().at(static_cast<std::size_t>(index));
    return std::make_tuple(scene.external_id, scene.location, scene.actors, scene.dependencies,
                           set_days(instance.domain(SceneIdx{index})));
}

void expect_text_rejected(std::string_view text, StatusCode code, std::string_view named) {
    const Result<ProblemInstance> result = cuecut::engine::load_instance_json(text);
    ASSERT_FALSE(result.ok()) << "accepted, expected an error naming " << named;
    const Status& status = result.status();
    EXPECT_EQ(status.code(), code) << status.to_string();
    EXPECT_NE(status.context().value_or("").find(named), std::string::npos)
        << "expected '" << named << "' in: " << status.to_string();
}

// `base` with the value at `pointer` replaced (or added) must be rejected.
void expect_rejected_in(json base, const std::string& pointer, const json& value, StatusCode code,
                        std::string_view named) {
    base[json::json_pointer(pointer)] = value;
    SCOPED_TRACE(pointer + " = " + value.dump());
    expect_text_rejected(base.dump(), code, named);
}

// minimal() with the value at `pointer` replaced (or added) must be rejected.
void expect_rejected(const std::string& pointer, const json& value, StatusCode code,
                     std::string_view named) {
    expect_rejected_in(minimal(), pointer, value, code, named);
}

// minimal() plus every calendar list and both API-only fields, all consistent: day 0 is a Monday
// worked 08:00-18:00, day 1 is an exceptional 09:00-15:00, day 2 is not worked.
json with_calendar_lists() {
    json document = minimal();
    document["production_calendar"]["weekly_hours"] =
        json::parse(R"([{"weekday":"MONDAY","start_minute":480,"end_minute":1080}])");
    document["production_calendar"]["exceptional_working_days"] =
        json::parse(R"([{"day":1,"start_minute":540,"end_minute":900}])");
    document["production_calendar"]["meal_breaks"] = json::parse(
        R"([{"earliest_start_minute":720,"latest_start_minute":840,"length_minutes":45}])");
    document["calendar"] = json{{"start_date", "2026-12-07"}, {"time_zone", "Asia/Karachi"}};
    document["shooting_days"] = json::parse(R"([
      {"day":0,"working":true,"start_minute":480,"end_minute":1080},
      {"day":1,"working":true,"start_minute":540,"end_minute":900},
      {"day":2,"working":false}])");
    return document;
}

constexpr StatusCode kInvalid = StatusCode::InvalidArgument;
constexpr StatusCode kNotFound = StatusCode::NotFound;

}  // namespace

// ---- Round trip --------------------------------------------------------------------------------

TEST(InstanceJson, DumpsEveryFieldItLoaded) {
    // The fixture is hand-written in canonical form with every field set, so a dump
    // that drops, renames or changes any field differs from it.
    const std::string text = full_text();
    EXPECT_EQ(json::parse(dump(load(text))), json::parse(text));
}

TEST(InstanceJson, LoadsADumpIntoAnEqualInstance) {
    const ProblemInstance first = load(full_text());
    const std::string dumped = dump(first);
    const ProblemInstance second = load(dumped);

    EXPECT_EQ(dump(second), dumped);
    ASSERT_EQ(second.day_count(), first.day_count());
    ASSERT_EQ(second.scene_count(), first.scene_count());
    for (int i = 0; i < first.scene_count(); ++i) {
        EXPECT_EQ(references_and_domain(second, i), references_and_domain(first, i)) << i;
    }
}

TEST(InstanceJson, ResolvesIdsToArrayPositions) {
    const ProblemInstance instance = load(full_text());
    const Scene& scene = instance.scenes().at(0);
    EXPECT_EQ(scene.location, LocationIdx{1});
    EXPECT_EQ(scene.actors, (std::vector<ActorIdx>{ActorIdx{1}, ActorIdx{0}}));
    // A dependency may name a scene that comes later in the array.
    EXPECT_EQ(scene.dependencies, (std::vector<SceneIdx>{SceneIdx{1}}));
    EXPECT_EQ(scene.priority, -4);
    EXPECT_EQ(instance.actors().at(0).external_id(), "A-1");
    EXPECT_EQ(instance.actors().at(0).name(), "Mara Quinn");
    EXPECT_EQ(instance.locations().at(0).stated_setup_minutes(), 0);
    EXPECT_EQ(instance.calendar().day_zero_weekday(), Weekday::Wednesday);

    // S-1: permitted 2..9, prohibited 4, actor A-1 available 0..5 and 8..13:
    // 2 3 5 8 9. S-2: no restriction, no actors: 0..13.
    EXPECT_EQ(set_days(instance.domain(SceneIdx{0})), (std::vector<int>{2, 3, 5, 8, 9}));
    EXPECT_EQ(instance.domain(SceneIdx{1}).count(), 14U);
}

TEST(InstanceJson, NormalizesRangesOnTheWayThrough) {
    json document = minimal();
    // Out of order and touching: {2,3} + {0,2} is {0,3}.
    document["actors"][0]["availability"] =
        json::parse(R"([{"start_day":2,"end_day":3},{"start_day":0,"end_day":2}])");
    const json dumped = json::parse(dump(load(document.dump())));
    EXPECT_EQ(dumped["actors"][0]["availability"], json::parse(R"([{"start_day":0,"end_day":3}])"));
}

TEST(InstanceJson, DumpsTheCanonicalText) {
    // Hand-written, not captured from the dumper: keys sorted, two-space indent, one trailing
    // newline, empty arrays as [].
    const std::string expected = R"({
  "actors": [
    {
      "availability": [
        {
          "end_day": 3,
          "start_day": 0
        }
      ],
      "id": "A-1"
    }
  ],
  "day_count": 3,
  "locations": [
    {
      "availability": [],
      "id": "L-1"
    }
  ],
  "production_calendar": {
    "day_zero_weekday": "MONDAY"
  },
  "scenes": [
    {
      "actor_ids": [
        "A-1"
      ],
      "day_night": "DAY",
      "duration_minutes": 60,
      "id": "S-1",
      "interior_exterior": "INTERIOR",
      "location_id": "L-1",
      "page_eighths": 8,
      "priority": 2
    }
  ]
}
)";
    EXPECT_EQ(dump(load(minimal().dump())), expected);
}

TEST(InstanceJson, KeepsAPartialOrZeroValuedObjectThroughADump) {
    // Each of these differs from its absence, so a dump that leaves it out changes the instance.
    json document = minimal();
    document["scenes"][0]["daylight"] = json::object();  // a rule with both offsets 0
    document["locations"][0]["daylight"] = json::object();
    document["actors"][0]["drop_and_pickup"] = json{{"pickup_fee_ref", "FEE-1"}};  // allowed: false
    document["production_calendar"]["buffers"] = json{{"transition_minutes", 5}};
    const std::string dumped = dump(load(document.dump()));
    const json zero_daylight{{"minutes_after_sunrise", 0}, {"minutes_before_sunset", 0}};
    const json out = json::parse(dumped);
    EXPECT_EQ(out.at("scenes").at(0).at("daylight"), zero_daylight);
    EXPECT_EQ(out.at("locations").at(0).at("daylight"), zero_daylight);
    EXPECT_EQ(out.at("actors").at(0).at("drop_and_pickup"),
              (json{{"allowed", false}, {"pickup_fee_ref", "FEE-1"}}));
    EXPECT_EQ(out.at("production_calendar").at("buffers"),
              (json{{"setup_minutes", 0}, {"transition_minutes", 5}}));

    const ProblemInstance reloaded = load(dumped);
    EXPECT_TRUE(reloaded.scenes().at(0).daylight.has_value());
    EXPECT_TRUE(reloaded.locations().at(0).daylight().has_value());
    EXPECT_EQ(reloaded.actors().at(0).drop_and_pickup().pickup_fee_ref, "FEE-1");
    EXPECT_EQ(reloaded.calendar().buffers().setup_minutes, 0);
    EXPECT_EQ(reloaded.calendar().buffers().transition_minutes, 5);

    // The other half of buffers alone.
    document["production_calendar"]["buffers"] = json{{"setup_minutes", 7}};
    EXPECT_EQ(json::parse(dump(load(document.dump()))).at("production_calendar").at("buffers"),
              (json{{"setup_minutes", 7}, {"transition_minutes", 0}}));
}

TEST(InstanceJson, NormalizesTheEntityAndCalendarListsAndKeepsTheScenesOwnOrder) {
    // Each list is given out of order and with touching ranges. Availability, permit and calendar
    // lists come out sorted and merged; a scene's own lists come out as given (the spec).
    json document = minimal();
    document["day_count"] = 10;
    document["actors"][0]["availability"] = json::parse(R"([{"start_day":0,"end_day":10}])");
    document["locations"][0]["availability"] = json::parse(
        R"([{"start_day":6,"end_day":8},{"start_day":0,"end_day":2},{"start_day":2,"end_day":3}])");
    document["locations"][0]["permit"] = json::parse(R"({
      "permitted_dates": [{"start_day":7,"end_day":9},{"start_day":1,"end_day":3},{"start_day":3,"end_day":4}],
      "time_windows": [{"start_minute":600,"end_minute":700},{"start_minute":60,"end_minute":120},{"start_minute":120,"end_minute":180}]
    })");
    document["scenes"][0]["date_restrictions"] = json::parse(R"({
      "permitted": [{"start_day":5,"end_day":6},{"start_day":3,"end_day":5}],
      "prohibited": [{"start_day":9,"end_day":10},{"start_day":7,"end_day":8}]
    })");
    document["production_calendar"]["non_working_dates"] = json::parse(
        R"([{"start_day":6,"end_day":8},{"start_day":1,"end_day":2},{"start_day":2,"end_day":3}])");
    document["production_calendar"]["weekly_hours"] = json::parse(R"([
      {"weekday":"THURSDAY","start_minute":480,"end_minute":960},
      {"weekday":"MONDAY","start_minute":420,"end_minute":1020}])");
    document["production_calendar"]["exceptional_working_days"] = json::parse(R"([
      {"day":5,"start_minute":600,"end_minute":660},
      {"day":3,"start_minute":540,"end_minute":900}])");
    document["scenes"][0]["special_requirements"] = json{"zebra", "apple"};

    const json out = json::parse(dump(load(document.dump())));
    const auto days = [](int start, int end) {
        return json{{"start_day", start}, {"end_day", end}};
    };
    const auto minutes = [](int start, int end) {
        return json{{"start_minute", start}, {"end_minute", end}};
    };
    EXPECT_EQ(out.at("locations").at(0).at("availability"), (json{days(0, 3), days(6, 8)}));
    EXPECT_EQ(out.at("locations").at(0).at("permit").at("permitted_dates"),
              (json{days(1, 4), days(7, 9)}));
    EXPECT_EQ(out.at("locations").at(0).at("permit").at("time_windows"),
              (json{minutes(60, 180), minutes(600, 700)}));
    EXPECT_EQ(out.at("scenes").at(0).at("date_restrictions").at("permitted"),
              (json{days(5, 6), days(3, 5)}));
    EXPECT_EQ(out.at("scenes").at(0).at("date_restrictions").at("prohibited"),
              (json{days(9, 10), days(7, 8)}));
    EXPECT_EQ(out.at("production_calendar").at("non_working_dates"),
              (json{days(1, 3), days(6, 8)}));
    EXPECT_EQ(out.at("production_calendar").at("weekly_hours").at(0).at("weekday"), "MONDAY");
    EXPECT_EQ(out.at("production_calendar").at("weekly_hours").at(1).at("weekday"), "THURSDAY");
    EXPECT_EQ(out.at("production_calendar").at("exceptional_working_days").at(0).at("day"), 3);
    EXPECT_EQ(out.at("production_calendar").at("exceptional_working_days").at(1).at("day"), 5);
    EXPECT_EQ(out.at("scenes").at(0).at("special_requirements"), (json{"zebra", "apple"}));
}

// ---- Defaults ----------------------------------------------------------------------------------

TEST(InstanceJson, GivesMissingOptionalSceneFieldsTheirDefaults) {
    const ProblemInstance instance = load(minimal().dump());
    const Scene& scene = instance.scenes().at(0);
    EXPECT_EQ(scene.description, "");
    EXPECT_TRUE(scene.date_restrictions.permitted.empty());
    EXPECT_TRUE(scene.date_restrictions.prohibited.empty());
    EXPECT_FALSE(scene.daylight.has_value());
    EXPECT_TRUE(scene.special_requirements.empty());
    EXPECT_TRUE(scene.dependencies.empty());
}

TEST(InstanceJson, GivesMissingOptionalActorAndLocationFieldsTheirDefaults) {
    const ProblemInstance instance = load(minimal().dump());
    const auto& actor = instance.actors().at(0);
    EXPECT_EQ(actor.name(), "");
    EXPECT_FALSE(actor.contract_start().has_value());
    EXPECT_FALSE(actor.contract_stop().has_value());
    EXPECT_EQ(actor.rate_card_ref(), "");
    EXPECT_FALSE(actor.drop_and_pickup().allowed);
    EXPECT_EQ(actor.drop_and_pickup().pickup_fee_ref, "");

    const auto& location = instance.locations().at(0);
    EXPECT_EQ(location.name(), "");
    EXPECT_EQ(location.address(), "");
    EXPECT_TRUE(location.permit().permitted_dates.empty());
    EXPECT_TRUE(location.permit().time_windows.empty());
    EXPECT_FALSE(location.stated_setup_minutes().has_value());
    EXPECT_FALSE(location.daylight().has_value());
    EXPECT_EQ(location.rate_card_ref(), "");
}

TEST(InstanceJson, GivesMissingOptionalCalendarFieldsTheirDefaults) {
    const ProblemInstance instance = load(minimal().dump());
    const auto& calendar = instance.calendar();
    EXPECT_TRUE(calendar.weekly_hours().empty());
    EXPECT_TRUE(calendar.non_working_dates().empty());
    EXPECT_TRUE(calendar.exceptional_working_days().empty());
    EXPECT_TRUE(calendar.meal_breaks().empty());
    EXPECT_FALSE(calendar.max_daily_working_minutes().has_value());
    EXPECT_EQ(calendar.overtime_limit_minutes(), 0);
    EXPECT_EQ(calendar.min_turnaround_minutes(), 0);
    EXPECT_EQ(calendar.buffers().setup_minutes, 0);
    EXPECT_EQ(calendar.buffers().transition_minutes, 0);
}

TEST(InstanceJson, FillsTheMissingHalfOfAPartialObjectWithItsDefault) {
    json document = minimal();
    document["scenes"][0]["daylight"] = json::object();
    document["scenes"][0]["date_restrictions"] = json::object();
    document["actors"][0]["drop_and_pickup"] = json{{"allowed", true}};
    document["production_calendar"]["buffers"] = json{{"transition_minutes", 5}};
    const ProblemInstance instance = load(document.dump());
    const auto daylight = instance.scenes().at(0).daylight.value_or(DaylightWindow{-1, -1});
    EXPECT_EQ(daylight.minutes_after_sunrise, 0);
    EXPECT_EQ(daylight.minutes_before_sunset, 0);
    EXPECT_EQ(instance.actors().at(0).drop_and_pickup().pickup_fee_ref, "");
    EXPECT_EQ(instance.calendar().buffers().setup_minutes, 0);
    EXPECT_EQ(instance.calendar().buffers().transition_minutes, 5);
}

TEST(InstanceJson, OmitsDefaultsWhenDumping) {
    EXPECT_EQ(json::parse(dump(load(minimal().dump()))), minimal());
}

// ---- Rejections --------------------------------------------------------------------------------

TEST(InstanceJson, RejectsAnUnknownIdNamingTheField) {
    expect_rejected("/scenes/0/location_id", "L-9", kNotFound, "scenes[0].location_id: 'L-9'");
    expect_rejected("/scenes/0/actor_ids", json{"A-1", "A-9"}, kNotFound,
                    "scenes[0].actor_ids[1]: 'A-9'");
    expect_rejected("/scenes/0/dependencies", json{"S-9"}, kNotFound,
                    "scenes[0].dependencies[0]: 'S-9'");
}

TEST(InstanceJson, RejectsAWrongTypeNamingTheField) {
    expect_rejected("/day_count", "3", kInvalid, "day_count");
    expect_rejected("/scenes", json::object(), kInvalid, "scenes");
    expect_rejected("/scenes/0", 7, kInvalid, "scenes[0]");
    expect_rejected("/scenes/0/id", 1, kInvalid, "scenes[0].id");
    expect_rejected("/scenes/0/duration_minutes", 60.0, kInvalid, "scenes[0].duration_minutes");
    expect_rejected("/scenes/0/duration_minutes", true, kInvalid, "scenes[0].duration_minutes");
    expect_rejected("/scenes/0/priority", 2147483648LL, kInvalid, "scenes[0].priority");
    expect_rejected("/scenes/0/priority", -2147483649LL, kInvalid, "scenes[0].priority");
    expect_rejected("/scenes/0/priority", 18446744073709551615ULL, kInvalid, "scenes[0].priority");
    expect_rejected("/scenes/0/actor_ids", "A-1", kInvalid, "scenes[0].actor_ids");
    expect_rejected("/scenes/0/actor_ids/0", 0, kInvalid, "scenes[0].actor_ids[0]");
    expect_rejected("/scenes/0/description", nullptr, kInvalid, "scenes[0].description");
    expect_rejected("/scenes/0/interior_exterior", "INSIDE", kInvalid,
                    "scenes[0].interior_exterior");
    expect_rejected("/scenes/0/day_night", 0, kInvalid, "scenes[0].day_night");
    expect_rejected("/actors/0/availability/0/end_day", "3", kInvalid,
                    "actors[0].availability[0].end_day");
    expect_rejected("/actors/0/drop_and_pickup", json{{"allowed", "yes"}}, kInvalid,
                    "actors[0].drop_and_pickup.allowed");
    expect_rejected("/locations/0/setup_minutes", "5", kInvalid, "locations[0].setup_minutes");
    expect_rejected("/production_calendar/day_zero_weekday", "Monday", kInvalid,
                    "production_calendar.day_zero_weekday");
    expect_text_rejected("[]", kInvalid, "(root)");
}

TEST(InstanceJson, RejectsAMissingRequiredFieldNamingIt) {
    // {parent, field, the full path the error must name}: a bare field name such as "id" would
    // also match the path of an unrelated field.
    const std::vector<std::array<std::string, 3>> required{
        {"", "day_count", "day_count"},
        {"", "production_calendar", "production_calendar"},
        {"", "scenes", "scenes"},
        {"", "actors", "actors"},
        {"", "locations", "locations"},
        {"/production_calendar", "day_zero_weekday", "production_calendar.day_zero_weekday"},
        {"/locations/0", "id", "locations[0].id"},
        {"/locations/0", "availability", "locations[0].availability"},
        {"/actors/0", "id", "actors[0].id"},
        {"/actors/0", "availability", "actors[0].availability"},
        {"/actors/0/availability/0", "start_day", "actors[0].availability[0].start_day"},
        {"/scenes/0", "id", "scenes[0].id"},
        {"/scenes/0", "location_id", "scenes[0].location_id"},
        {"/scenes/0", "actor_ids", "scenes[0].actor_ids"},
        {"/scenes/0", "page_eighths", "scenes[0].page_eighths"},
        {"/scenes/0", "interior_exterior", "scenes[0].interior_exterior"},
        {"/scenes/0", "day_night", "scenes[0].day_night"},
        {"/scenes/0", "duration_minutes", "scenes[0].duration_minutes"},
        {"/scenes/0", "priority", "scenes[0].priority"},
    };
    for (const auto& [parent, field, path] : required) {
        SCOPED_TRACE(path);
        json document = minimal();
        document[json::json_pointer(parent)].erase(field);
        expect_text_rejected(document.dump(), kInvalid, path);
    }
}

TEST(InstanceJson, RejectsAMissingRequiredFieldInTheCalendarListsAndApiOnlyFields) {
    static_cast<void>(load(with_calendar_lists().dump()));  // the base document is valid
    const std::string weekly = "/production_calendar/weekly_hours/0";
    const std::string exceptional = "/production_calendar/exceptional_working_days/0";
    const std::string meal = "/production_calendar/meal_breaks/0";
    const std::vector<std::array<std::string, 3>> required{
        {weekly, "weekday", "production_calendar.weekly_hours[0].weekday"},
        {weekly, "start_minute", "production_calendar.weekly_hours[0].start_minute"},
        {weekly, "end_minute", "production_calendar.weekly_hours[0].end_minute"},
        {exceptional, "day", "production_calendar.exceptional_working_days[0].day"},
        {exceptional, "start_minute",
         "production_calendar.exceptional_working_days[0].start_minute"},
        {exceptional, "end_minute", "production_calendar.exceptional_working_days[0].end_minute"},
        {meal, "earliest_start_minute", "production_calendar.meal_breaks[0].earliest_start_minute"},
        {meal, "latest_start_minute", "production_calendar.meal_breaks[0].latest_start_minute"},
        {meal, "length_minutes", "production_calendar.meal_breaks[0].length_minutes"},
        {"/calendar", "start_date", "calendar.start_date"},
        {"/calendar", "time_zone", "calendar.time_zone"},
        {"/shooting_days/0", "day", "shooting_days[0].day"},
        {"/shooting_days/2", "working", "shooting_days[2].working"},
    };
    for (const auto& [parent, field, path] : required) {
        SCOPED_TRACE(path);
        json document = with_calendar_lists();
        document[json::json_pointer(parent)].erase(field);
        expect_text_rejected(document.dump(), kInvalid, path);
    }
    expect_rejected_in(with_calendar_lists(), "/calendar/time_zone", 5, kInvalid,
                       "calendar.time_zone");
}

TEST(InstanceJson, RejectsAnUnknownFieldNamingIt) {
    // A misspelt restriction must not be dropped silently.
    expect_rejected("/scenes/0/date_restrictions", json{{"prohibted", json::array()}}, kInvalid,
                    "scenes[0].date_restrictions.prohibted");
    expect_rejected("/travel", 1, kInvalid, "travel");
    expect_rejected("/actors/0/nmae", "x", kInvalid, "actors[0].nmae");
}

TEST(InstanceJson, RejectsADuplicateKey) {
    // The JSON parser would keep the last value and lose the restriction.
    std::string text = minimal().dump();
    const std::size_t at = text.find("\"priority\"");
    ASSERT_NE(at, std::string::npos);
    text.insert(at, "\"priority\":1,");
    expect_text_rejected(text, kInvalid, "priority");
}

TEST(InstanceJson, RejectsEmptyRangesInsteadOfDroppingThem) {
    // Dropping the only permitted range would turn a restricted permit into an open one.
    const json empty_days = json::parse(R"([{"start_day":2,"end_day":2}])");
    expect_rejected("/locations/0/permit", json{{"permitted_dates", empty_days}}, kInvalid,
                    "locations[0].permit.permitted_dates[0]");
    expect_rejected("/locations/0/permit",
                    json{{"time_windows", json::parse(R"([{"start_minute":60,"end_minute":60}])")}},
                    kInvalid, "locations[0].permit.time_windows[0]");
    expect_rejected("/actors/0/availability", empty_days, kInvalid, "actors[0].availability[0]");
    expect_rejected("/production_calendar/non_working_dates",
                    json::parse(R"([{"start_day":2,"end_day":1}])"), kInvalid,
                    "production_calendar.non_working_dates[0]");
    expect_rejected("/actors/0/availability/0/start_day", -1, kInvalid,
                    "actors[0].availability[0]");
}

TEST(InstanceJson, RejectsDuplicateEntityIds) {
    for (const std::string list : {"scenes", "actors", "locations"}) {
        SCOPED_TRACE(list);
        json document = minimal();
        document[list].push_back(document[list][0]);
        std::string field = list;
        field += "[1].id";
        expect_text_rejected(document.dump(), StatusCode::AlreadyExists, field);
    }
}

TEST(InstanceJson, PassesOnModelErrorsWithTheFieldPath) {
    json document = minimal();
    document["actors"][0]["contract_start_day"] = 2;
    document["actors"][0]["contract_stop_day"] = 1;
    expect_text_rejected(document.dump(), kInvalid, "actors[0]: actor A-1: contract_start=2");
    expect_rejected("/locations/0/setup_minutes", 1441, kInvalid, "locations[0]: location L-1");
    expect_rejected("/production_calendar/overtime_limit_minutes", -1, kInvalid,
                    "production_calendar");
    expect_rejected("/scenes/0/duration_minutes", 0, kInvalid, "duration_minutes=0");
    expect_rejected("/scenes/0/page_eighths", -1, kInvalid, "page_eighths=-1");
    expect_rejected("/scenes/0/special_requirements", json{"rain rig", ""}, kInvalid,
                    "special_requirements[1]");
}

TEST(InstanceJson, RejectsAnEmptyEntityId) {
    expect_rejected("/scenes/0/id", "", kInvalid, "scenes[0].id");
    expect_rejected("/actors/0/id", "", kInvalid, "actors[0].id");
    expect_rejected("/locations/0/id", "", kInvalid, "locations[0].id");
}

TEST(InstanceJson, RejectsABadCalendarWindowNamingTheEntry) {
    const std::string weekly = "/production_calendar/weekly_hours/0/end_minute";
    const std::string exceptional = "/production_calendar/exceptional_working_days/0/start_minute";
    // Monday 08:00-08:00 is empty; 1441 is past the end of the day; 15:00-15:00 is empty.
    expect_rejected_in(with_calendar_lists(), weekly, 480, kInvalid, "weekday=Monday");
    expect_rejected_in(with_calendar_lists(), weekly, 1441, kInvalid, "weekday=Monday");
    expect_rejected_in(with_calendar_lists(), exceptional, 900, kInvalid, "day=1");
}

TEST(InstanceJson, RejectsADayCountOutsideItsLimits) {
    expect_rejected("/day_count", -1, kInvalid, "day_count");
    expect_rejected("/day_count", 36601, kInvalid, "day_count");
}

TEST(InstanceJson, AcceptsTheLowestAndHighestDayCount) {
    // 0 and 36600 are inside the limits (ADR 0006, row 10).
    for (const int day_count : {0, 36600}) {
        SCOPED_TRACE(day_count);
        json document = minimal();
        document["day_count"] = day_count;
        document["scenes"] = json::array();
        document["actors"] = json::array();
        document["locations"] = json::array();
        const Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(document.dump());
        ASSERT_TRUE(loaded.ok()) << loaded.status().to_string();
        EXPECT_EQ(loaded.value().day_count(), day_count);
        EXPECT_EQ(json::parse(dump(loaded.value())).at("day_count"), day_count);
    }
}

TEST(InstanceJson, AcceptsASceneLongerThanADay) {
    // The draft capped duration_minutes at 1440; the engine does not (ADR 0006, row 8).
    json document = minimal();
    document["scenes"][0]["duration_minutes"] = 2000;
    EXPECT_EQ(load(document.dump()).scenes().at(0).duration_minutes, 2000);
}

TEST(InstanceJson, RejectsTextThatIsNotJson) {
    expect_text_rejected("", kInvalid, "instance JSON");
    expect_text_rejected("{\"day_count\": 3,", kInvalid, "instance JSON");
    expect_text_rejected(minimal().dump() + "x", kInvalid, "instance JSON");
    expect_text_rejected(std::string(100000, '['), kInvalid, "instance JSON");
}

// ---- API-only fields ---------------------------------------------------------------------------

TEST(InstanceJson, AcceptsAndDropsTheApiOnlyFields) {
    json document = minimal();
    document["$comment"] = "note";
    document["calendar"] = json{{"start_date", "2026-12-07"}, {"time_zone", "Asia/Karachi"}};
    // Day 0 is a Monday and no weekday has hours, so no day is worked.
    document["shooting_days"] = json::parse(R"([
      {"day":0,"date":"2026-12-07","working":false},
      {"day":1,"working":false},
      {"day":2,"working":false}])");
    EXPECT_EQ(json::parse(dump(load(document.dump()))), minimal());
}

TEST(InstanceJson, RejectsADollarCommentBelowTheTopLevel) {
    // The spec says "top level only"; elsewhere it is an unknown field.
    expect_rejected("/scenes/0/$comment", "note", kInvalid, "scenes[0].$comment");
    expect_rejected("/production_calendar/$comment", "note", kInvalid,
                    "production_calendar.$comment");
}

TEST(InstanceJson, RejectsMoreShootingDaysThanDays) {
    json document = with_calendar_lists();
    document["shooting_days"].push_back(json{{"day", 3}, {"working", false}});
    expect_text_rejected(document.dump(), kInvalid, "shooting_days");
}

TEST(InstanceJson, RejectsShootingDaysThatDisagreeWithTheCalendar) {
    // Monday 08:00-18:00 only: day 0 works, days 1 and 2 do not.
    json document = minimal();
    document["production_calendar"]["weekly_hours"] =
        json::parse(R"([{"weekday":"MONDAY","start_minute":480,"end_minute":1080}])");
    document["shooting_days"] = json::parse(R"([
      {"day":0,"working":true,"start_minute":480,"end_minute":1080},
      {"day":1,"working":false},
      {"day":2,"working":false}])");
    static_cast<void>(load(document.dump()));

    const std::vector<std::pair<std::string, std::pair<json, std::string>>> cases{
        {"/shooting_days/0/working", {false, "shooting_days[0]"}},
        {"/shooting_days/0/end_minute", {1020, "shooting_days[0].end_minute"}},
        {"/shooting_days/1/working", {true, "shooting_days[1]"}},
        {"/shooting_days/1/start_minute", {480, "shooting_days[1].start_minute"}},
        {"/shooting_days/2/day", {1, "shooting_days[2].day"}},
    };
    for (const auto& [pointer, expected] : cases) {
        SCOPED_TRACE(pointer);
        json broken = document;
        broken[json::json_pointer(pointer)] = expected.first;
        expect_text_rejected(broken.dump(), kInvalid, expected.second);
    }
    document["shooting_days"].erase(2);
    expect_text_rejected(document.dump(), kInvalid, "shooting_days");
}

TEST(InstanceJson, LoadsTheMockSampleInstance) {
    const ProblemInstance instance = load(
        read_file(cuecut::testing::fixtures_dir() / "../../web/mock/data/sample-instance.json"));
    EXPECT_EQ(instance.day_count(), 7);
    ASSERT_EQ(instance.scene_count(), 12);
    // S07 (index 6) follows S03 (index 2).
    EXPECT_EQ(instance.scenes()[6].dependencies, (std::vector<SceneIdx>{SceneIdx{2}}));
    // S11 needs only A03, who is unavailable on day 3.
    EXPECT_EQ(set_days(instance.domain(SceneIdx{10})), (std::vector<int>{0, 1, 2, 4, 5, 6}));
}

// ---- Dump errors -------------------------------------------------------------------------------

TEST(InstanceJson, RefusesToDumpAStringThatIsNotUtf8) {
    ProblemInstance::Spec spec{
        {}, {}, {}, cuecut::engine::ProductionCalendar::create({}).value(), 0};
    Scene scene;
    scene.external_id = "S-1";
    scene.description = "\xff";
    scene.location = LocationIdx{0};
    scene.duration_minutes = 1;
    cuecut::engine::Location::Spec location;
    location.external_id = "L-1";
    spec.locations = {cuecut::engine::Location::create(location).value()};
    spec.scenes = {scene};
    spec.day_count = 1;
    const Result<ProblemInstance> instance = ProblemInstance::create(std::move(spec));
    ASSERT_TRUE(instance.ok()) << instance.status().to_string();
    EXPECT_EQ(cuecut::engine::dump_instance_json(instance.value()).status().code(), kInvalid);
}

TEST(InstanceJson, RefusesToDumpWhatItCouldNotLoadBack) {
    const auto calendar = cuecut::engine::ProductionCalendar::create({}).value();
    const Result<ProblemInstance> too_long = ProblemInstance::create({{}, {}, {}, calendar, 36601});
    ASSERT_TRUE(too_long.ok());
    EXPECT_EQ(cuecut::engine::dump_instance_json(too_long.value()).status().code(), kInvalid);

    cuecut::engine::Location::Spec location;
    location.external_id = "L-1";
    const auto built = cuecut::engine::Location::create(location).value();
    const Result<ProblemInstance> twins =
        ProblemInstance::create({{}, {}, {built, built}, calendar, 1});
    ASSERT_TRUE(twins.ok());
    EXPECT_EQ(cuecut::engine::dump_instance_json(twins.value()).status().code(),
              StatusCode::AlreadyExists);
}

// ---- Sunrise and sunset ------------------------------------------------------------------------

namespace {

std::string daylight_text() {
    return read_file(cuecut::testing::fixture_path("instance/daylight.json"));
}

// minimal() plus these daylight periods.
json with_daylight(const std::string& periods) {
    json document = minimal();
    document["production_calendar"]["daylight_periods"] = json::parse(periods);
    return document;
}

}  // namespace

TEST(InstanceJsonDaylight, RoundTripsTheFixtureExactly) {
    // The fixture is hand-written in canonical form, so the dump must be the same bytes.
    const std::string text = daylight_text();
    EXPECT_EQ(dump(load(text)), text);
    EXPECT_EQ(dump(load(dump(load(text)))), text);
}

TEST(InstanceJsonDaylight, LoadsTheFixtureIntoTheCalendar) {
    const ProblemInstance instance = load(daylight_text());
    const auto& calendar = instance.calendar();
    ASSERT_EQ(calendar.daylight_periods().size(), 2U);
    // Days 0..9: sunrise 06:00 = 360, sunset 20:00 = 1200. Days 10..19: 390 and 1170.
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{9}),
              Interval::create(cuecut::engine::Minute{360}, cuecut::engine::Minute{1200}).value());
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{10}),
              Interval::create(cuecut::engine::Minute{390}, cuecut::engine::Minute{1170}).value());
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{20}), std::nullopt);
}

TEST(InstanceJsonDaylight, AnInstanceWithoutDaylightHasNoneAndDumpsNone) {
    const ProblemInstance instance = load(minimal().dump());
    EXPECT_TRUE(instance.calendar().daylight_periods().empty());
    EXPECT_EQ(instance.calendar().daylight_for_day(DayIdx{0}), std::nullopt);
    EXPECT_FALSE(json::parse(dump(instance))["production_calendar"].contains("daylight_periods"));
    // The existing full fixture has no calendar daylight and still round trips unchanged.
    const std::string full = full_text();
    EXPECT_EQ(json::parse(dump(load(full))), json::parse(full));
}

TEST(InstanceJsonDaylight, AnEmptyListIsTheSameAsAbsent) {
    const ProblemInstance instance = load(with_daylight("[]").dump());
    EXPECT_TRUE(instance.calendar().daylight_periods().empty());
    EXPECT_EQ(dump(instance), dump(load(minimal().dump())));
}

TEST(InstanceJsonDaylight, SortsThePeriodsOnTheWayThrough) {
    const std::string shuffled = with_daylight(R"([
      {"start_day":10,"end_day":20,"sunrise_minute":390,"sunset_minute":1170},
      {"start_day":0,"end_day":10,"sunrise_minute":360,"sunset_minute":1200}])")
                                     .dump();
    const json dumped = json::parse(dump(load(shuffled)));
    const json& periods = dumped["production_calendar"]["daylight_periods"];
    ASSERT_EQ(periods.size(), 2U);
    EXPECT_EQ(periods[0]["start_day"], 0);
    EXPECT_EQ(periods[1]["start_day"], 10);
}

TEST(InstanceJsonDaylight, AcceptsTheLimits) {
    // Sunrise 0, sunset 1440, and a one-minute day at the very end.
    const ProblemInstance instance = load(with_daylight(R"([
      {"start_day":0,"end_day":1,"sunrise_minute":0,"sunset_minute":1440},
      {"start_day":1,"end_day":2,"sunrise_minute":1439,"sunset_minute":1440}])")
                                              .dump());
    EXPECT_EQ(instance.calendar().daylight_periods().size(), 2U);
    EXPECT_EQ(json::parse(dump(instance)), with_daylight(R"([
      {"start_day":0,"end_day":1,"sunrise_minute":0,"sunset_minute":1440},
      {"start_day":1,"end_day":2,"sunrise_minute":1439,"sunset_minute":1440}])"));
}

TEST(InstanceJsonDaylight, RejectsBadMinutes) {
    const std::string base = "/production_calendar/daylight_periods/0/";
    const json periods =
        json::parse(R"([{"start_day":0,"end_day":5,"sunrise_minute":360,"sunset_minute":1200}])");
    json document = minimal();
    document["production_calendar"]["daylight_periods"] = periods;
    // Sunset equal to sunrise, sunset before sunrise, sunset one past the day, sunrise below 0.
    expect_rejected_in(document, base + "sunset_minute", 360, kInvalid, "days 0 to 5");
    expect_rejected_in(document, base + "sunset_minute", 359, kInvalid, "days 0 to 5");
    expect_rejected_in(document, base + "sunset_minute", 1441, kInvalid, "days 0 to 5");
    expect_rejected_in(document, base + "sunrise_minute", -1, kInvalid, "days 0 to 5");
}

TEST(InstanceJsonDaylight, RejectsBadDayRanges) {
    const std::string base = "/production_calendar/daylight_periods/0/";
    json document = minimal();
    document["production_calendar"]["daylight_periods"] =
        json::parse(R"([{"start_day":0,"end_day":5,"sunrise_minute":360,"sunset_minute":1200}])");
    expect_rejected_in(document, base + "end_day", 0, kInvalid, "daylight_periods[0]");
    expect_rejected_in(document, base + "start_day", 6, kInvalid, "daylight_periods[0]");
    expect_rejected_in(document, base + "start_day", -1, kInvalid, "daylight_periods[0]");
}

TEST(InstanceJsonDaylight, RejectsOverlappingPeriods) {
    const json document = with_daylight(R"([
      {"start_day":0,"end_day":10,"sunrise_minute":360,"sunset_minute":1200},
      {"start_day":9,"end_day":12,"sunrise_minute":360,"sunset_minute":1200}])");
    expect_text_rejected(document.dump(), kInvalid, "days 0 to 10 and days 9 to 12");
}

TEST(InstanceJsonDaylight, RejectsMissingUnknownAndMistypedFields) {
    const std::string base = "/production_calendar/daylight_periods/0/";
    json document = minimal();
    document["production_calendar"]["daylight_periods"] =
        json::parse(R"([{"start_day":0,"end_day":5,"sunrise_minute":360,"sunset_minute":1200}])");
    for (const char* name : {"start_day", "end_day", "sunrise_minute", "sunset_minute"}) {
        json missing = document;
        missing["production_calendar"]["daylight_periods"][0].erase(name);
        expect_text_rejected(missing.dump(), kInvalid, std::string("daylight_periods[0].") + name);
    }
    expect_rejected_in(document, base + "sunset", 1200, kInvalid, "daylight_periods[0].sunset");
    expect_rejected_in(document, base + "sunrise_minute", 360.5, kInvalid,
                       "daylight_periods[0].sunrise_minute");
    expect_rejected_in(document, base + "sunrise_minute", "06:00", kInvalid,
                       "daylight_periods[0].sunrise_minute");
    expect_rejected("/production_calendar/daylight_periods", 7, kInvalid,
                    "production_calendar.daylight_periods");
}
