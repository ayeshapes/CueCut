#include "cuecut/engine/cost_evaluator.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/actor_hold_rules.hpp"
#include "cuecut/engine/actor_payment_rules.hpp"
#include "cuecut/engine/company_moves.hpp"
#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/location_fees.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/travel_matrix.hpp"

// M4-10: the full schedule cost. Every expected number below is worked out by hand in the comment
// beside it (minor units, whole minutes and days). None is copied from the program's output.
//
// The world, unless a test says otherwise (USD, minor units):
//
//   calendar: day 0 is a Monday; Monday to Friday work 08:00 to 16:00 = [480, 960), so the regular
//     day is 480 minutes, no meal, no cap; at most 120 minutes of overtime, so a day may be at most
//     600 minutes long. Day 5 and day 6 (Saturday, Sunday) are not worked. The horizon is 10 days
//     (day 0 to day 9, Monday to Wednesday of the week after).
//   locations: 0 STUDIO, 1 PARK, 2 DOCKS, 3 ISLAND (nobody can get there or back)
//   fees per day a location is used: STUDIO 5000, PARK 3200, DOCKS 2000, ISLAND 1000
//   travel (both ways): STUDIO-PARK 30 min, PARK-DOCKS 45 min, STUDIO-DOCKS 120 min stated (the
//     closure is 30 + 45 = 75, not used here)
//   company moves: 1200 an hour (20 a minute) and 500 fixed, so a move of m minutes is 20 m + 500:
//     30 min -> 600 + 500 = 1100;  45 min -> 900 + 500 = 1400.
//   actors: 0 ANN, 1 BOB, 2 CAL, all available on every day.
//     ANN: flat_daily 60000 a day; hold 10000 a day; a pickup costs 4000 + a re-start 2000 = 6000;
//          may be released; overtime terms 4000 an hour at 150 percent.
//     BOB: hourly 5000 an hour, minimum call 8 hours (so a day is paid at least 5000 * 480 / 60 =
//          40000); hold 7500 a day; may NOT be released; no overtime terms (the hourly rule pays
//          every minute on call itself).
//     CAL: flat_daily 50000 a day; never held (hold unpaid); overtime terms 6000 an hour at 150.
//
// A scene's index is its position in the list of scenes; the scene is called "S<index>".
//
// THE MAIN SCENARIO (used by most tests). Five scenes over three shooting days:
//   S0 STUDIO {ANN, BOB}  day 0 [480, 600)
//   S1 PARK   {ANN, BOB}  day 0 [600, 720)
//   S2 PARK   {CAL}       day 1 [480, 780)
//   S3 DOCKS  {CAL}       day 1 [780, 1050)
//   S4 STUDIO {ANN, BOB}  day 2 [480, 600)
//
//   Working pay
//     ANN works day 0 and day 2: 2 * 60000                                  = 120000
//     BOB works day 0 and day 2: each day on call [480, 720) = 240 min and [480, 600) = 120 min,
//       both under the 480 minimum call, so each is billed 480 min: 5000 * 480 / 60 = 40000;
//       2 * 40000                                                           =  80000
//     CAL works day 1: 1 * 50000                                            =  50000
//     ACTOR_WORKING                                                           250000
//   Hold pay
//     Day 1 is a shooting day (CAL's), so it is a gap for ANN and for BOB: 1 day each.
//     BOB may not be released: held, 1 * 7500                                =   7500
//     ANN may be released: hold would be 1 * 10000 = 10000, release is 4000 + 2000 = 6000,
//       strictly cheaper, so ANN is released and has no hold line.
//     ACTOR_HOLD                                                                7500
//   Pickup
//     ANN's released gap: fee 4000 + re-start 2000                            =   6000
//     ACTOR_PICKUP_FEE                                                          6000
//   Location fees (one per location and day used)
//     day 0: STUDIO 5000 + PARK 3200 = 8200; day 1: PARK 3200 + DOCKS 2000 = 5200;
//     day 2: STUDIO 5000; 8200 + 5200 + 5000                                  =  18400
//     LOCATION                                                                 18400
//   Company moves
//     day 0 STUDIO -> PARK 30 min: 1100; day 1 PARK -> DOCKS 45 min: 1400     =   2500
//     COMPANY_MOVE                                                              2500
//   Overtime
//     day 1 runs [480, 1050) = 570 min, 90 over the 480 regular day (allowed: at most 120).
//     CAL is on call the whole day: 90 min over: 6000 * 90 * 150 / 6000 = 81,000,000 / 6000 = 13500
//     ANN's longest day is 240 min and BOB's 240 min: neither is over.
//     OVERTIME                                                                 13500
//
//   Total: 250000 + 7500 + 6000 + 18400 + 2500 + 13500                        = 297900

using cuecut::engine::Actor;
using cuecut::engine::ActorIdx;
using cuecut::engine::ActorPricing;
using cuecut::engine::ActorWork;
using cuecut::engine::CompanyMoveRates;
using cuecut::engine::ConstraintSet;
using cuecut::engine::ConstraintSpec;
using cuecut::engine::ConstraintType;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::CostLine;
using cuecut::engine::CostLineSpec;
using cuecut::engine::CostProfile;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::FieldKind;
using cuecut::engine::FieldSpec;
using cuecut::engine::Interval;
using cuecut::engine::Location;
using cuecut::engine::LocationFee;
using cuecut::engine::LocationIdx;
using cuecut::engine::Minute;
using cuecut::engine::Money;
using cuecut::engine::OvertimeRate;
using cuecut::engine::PaymentConfig;
using cuecut::engine::PaymentConfigError;
using cuecut::engine::PaymentConfigResult;
using cuecut::engine::PaymentRule;
using cuecut::engine::PaymentRuleRegistry;
using cuecut::engine::PenaltyTotal;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::ScheduleCost;
using cuecut::engine::Slot;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::Strength;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;
using cuecut::engine::Weekday;
using cuecut::engine::WeekdayHours;

using Json = nlohmann::json;

namespace {

constexpr int kStudio = 0;
constexpr int kPark = 1;
constexpr int kDocks = 2;
constexpr int kIsland = 3;
constexpr int kAnn = 0;
constexpr int kBob = 1;
constexpr int kCal = 2;
constexpr int kDays = 10;
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }
LocationIdx loc(int index) { return LocationIdx{index}; }

Interval interval(int start, int end) {
    return Interval::create(Minute{start}, Minute{end}).value();
}

// ---- The calendar ------------------------------------------------------------------------------

ProductionCalendar::Spec weekday_calendar() {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        spec.weekly_hours.push_back(WeekdayHours{weekday, interval(480, 960)});
    }
    spec.overtime_limit_minutes = 120;
    return spec;
}

// ---- The payment configs -----------------------------------------------------------------------

std::shared_ptr<PaymentRuleRegistry> make_registry() {
    auto registry = std::make_shared<PaymentRuleRegistry>();
    EXPECT_TRUE(cuecut::engine::register_actor_payment_rules(*registry).ok());
    EXPECT_TRUE(cuecut::engine::register_actor_hold_rules(*registry).ok());
    return registry;
}

PaymentConfig load(const std::string& text) {
    const PaymentConfigResult config = make_registry()->load_config(Json::parse(text));
    EXPECT_TRUE(config.ok()) << config.status().to_string() << " in " << text;
    return config.value();
}

std::string flat_json(std::int64_t day_rate, const std::string& currency = "USD") {
    return R"({"type":"flat_daily","currency":")" + currency + R"(","day_rate":)" +
           std::to_string(day_rate) + "}";
}

std::string hourly_json(std::int64_t rate, int min_call_hours) {
    return R"({"type":"hourly","currency":"USD","hourly_rate":)" + std::to_string(rate) +
           R"(,"min_call_hours":)" + std::to_string(min_call_hours) + "}";
}

std::string hourly_overtime_json(std::int64_t rate, int min_call_hours, int threshold_hours,
                                 int percent) {
    return R"({"type":"hourly_overtime","currency":"USD","hourly_rate":)" + std::to_string(rate) +
           R"(,"min_call_hours":)" + std::to_string(min_call_hours) +
           R"(,"overtime_threshold_hours":)" + std::to_string(threshold_hours) +
           R"(,"overtime_multiplier_percent":)" + std::to_string(percent) + "}";
}

std::string hold_json(bool paid, std::int64_t rate, const std::string& currency = "USD") {
    return R"({"type":"actor_hold","currency":")" + currency + R"(","paid":)" +
           (paid ? "true" : "false") + R"(,"hold_day_rate":)" + std::to_string(rate) + "}";
}

std::string tiered_hold_json(std::int64_t rate, int threshold_days, std::int64_t tier_rate) {
    return R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":)" +
           std::to_string(rate) + R"(,"threshold_days":)" + std::to_string(threshold_days) +
           R"(,"threshold_day_rate":)" + std::to_string(tier_rate) + "}";
}

// ---- A pricing rule that exists only here ------------------------------------------------------

// Pays `amount` as an OVERTIME line on every worked day: a working-day rule that prices overtime
// itself, under a type name the profile does not know, so only `cost` can notice.
class OvertimeEveryDayRule final : public PaymentRule {
public:
    OvertimeEveryDayRule() : PaymentRule("overtime_every_day") {}

private:
    [[nodiscard]] std::optional<PaymentConfigError> check_config(
        const Json& config) const noexcept override {
        static const std::array<FieldSpec, 1> fields{FieldSpec{"amount", FieldKind::Amount, true}};
        return cuecut::engine::check_fields(config, std::span<const FieldSpec>{fields});
    }

    [[nodiscard]] Result<CostBreakdown> price(const PaymentConfig& config,
                                              const ActorWork& work) const noexcept override {
        CostBreakdown breakdown{config.currency()};
        const std::optional<Money> amount = config.amount("amount");
        if (!amount.has_value()) {
            return Status::error(StatusCode::Internal, "the config has no amount");
        }
        for (const DayIdx day : work.days_worked) {
            const DayRange range = DayRange::create(day, DayIdx{day.value() + 1}).value();
            const Status status = breakdown.add_line(CostLineSpec{
                CostComponent::Overtime, work.actor_id, range, *amount, "test overtime"});
            if (!status.ok()) {
                return status;
            }
        }
        return breakdown;
    }
};

// ---- The pricing of the three actors -----------------------------------------------------------

ActorPricing ann_pricing() {
    return ActorPricing{ActorIdx{kAnn},
                        load(flat_json(60000)),
                        load(hold_json(true, 10000)),
                        usd_money(4000),
                        usd_money(2000),
                        1,
                        OvertimeRate{usd_money(4000), 150}};
}

ActorPricing bob_pricing() {
    return ActorPricing{ActorIdx{kBob},
                        load(hourly_json(5000, 8)),
                        load(hold_json(true, 7500)),
                        usd_money(0),
                        usd_money(0),
                        1,
                        std::nullopt};
}

ActorPricing cal_pricing() {
    return ActorPricing{ActorIdx{kCal},
                        load(flat_json(50000)),
                        load(hold_json(false, 0)),
                        usd_money(0),
                        usd_money(0),
                        1,
                        OvertimeRate{usd_money(6000), 150}};
}

LocationFee fee(int location, std::int64_t minor_units) {
    return LocationFee{loc(location), usd_money(minor_units)};
}

std::vector<LocationFee> world_fees() {
    return {fee(kStudio, 5000), fee(kPark, 3200), fee(kDocks, 2000), fee(kIsland, 1000)};
}

TravelLeg leg(std::int32_t minutes) { return TravelLeg{minutes, Money::zero(usd())}; }

TravelMatrix world_travel(std::int32_t location_count = 4) {
    TravelMatrix matrix = TravelMatrix::create(location_count, usd()).value();
    EXPECT_TRUE(matrix.set_symmetric(loc(kStudio), loc(kPark), leg(30)).ok());
    EXPECT_TRUE(matrix.set_symmetric(loc(kPark), loc(kDocks), leg(45)).ok());
    EXPECT_TRUE(matrix.set_symmetric(loc(kStudio), loc(kDocks), leg(120)).ok());
    return matrix;
}

CompanyMoveRates world_rates() { return CompanyMoveRates{usd_money(1200), usd_money(500)}; }

CostProfile::Spec world_spec() {
    return CostProfile::Spec{
        usd(),        make_registry(), {ann_pricing(), bob_pricing(), cal_pricing()},
        world_fees(), world_travel(),  world_rates()};
}

CostProfile profile_of(CostProfile::Spec spec) {
    Result<CostProfile> made = CostProfile::create(std::move(spec));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

CostProfile world_profile() { return profile_of(world_spec()); }

// ---- The instance and the schedule -------------------------------------------------------------

struct SceneSpec {
    int location;
    std::vector<int> actors;
};

struct InstanceOptions {
    bool ann_may_be_released = true;
    std::optional<int> ann_contract_start;
    std::int32_t day_count = kDays;
};

Location make_location(std::string id) {
    Location::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = {DayRange::create(DayIdx{0}, DayIdx{kDays}).value()};
    return Location::create(std::move(spec)).value();
}

Actor make_actor(std::string id, bool may_be_released, std::optional<int> contract_start) {
    Actor::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = {DayRange::create(DayIdx{0}, DayIdx{kDays}).value()};
    spec.drop_and_pickup.allowed = may_be_released;
    if (contract_start.has_value()) {
        spec.contract_start = DayIdx{*contract_start};
    }
    return Actor::create(std::move(spec)).value();
}

ProblemInstance make_instance(const std::vector<SceneSpec>& scene_specs,
                              const InstanceOptions& options = {}) {
    std::vector<Scene> scenes;
    for (std::size_t i = 0; i < scene_specs.size(); ++i) {
        Scene scene;
        scene.external_id = "S" + std::to_string(i);
        scene.location = loc(scene_specs[i].location);
        scene.duration_minutes = 60;
        for (const int actor : scene_specs[i].actors) {
            scene.actors.emplace_back(actor);
        }
        scenes.push_back(std::move(scene));
    }
    std::vector<Actor> actors;
    actors.push_back(make_actor("ANN", options.ann_may_be_released, options.ann_contract_start));
    actors.push_back(make_actor("BOB", false, std::nullopt));
    actors.push_back(make_actor("CAL", false, std::nullopt));
    std::vector<Location> locations;
    for (const char* id : {"STUDIO", "PARK", "DOCKS", "ISLAND"}) {
        locations.push_back(make_location(id));
    }
    ProblemInstance::Spec spec{std::move(scenes), std::move(actors), std::move(locations),
                               ProductionCalendar::create(weekday_calendar()).value(),
                               options.day_count};
    return ProblemInstance::create(std::move(spec)).value();
}

// One scene placed on a day at [start, end).
struct Placed {
    int day;
    int scene;
    int start;
    int end;
};

// Slots are appended to their day in the order given, whatever their times.
Schedule make_schedule(std::int32_t scene_count, std::initializer_list<Placed> placed,
                       std::int32_t day_count = kDays) {
    Schedule schedule = Schedule::create(day_count, scene_count).value();
    for (const Placed& p : placed) {
        const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{p.day}).size());
        const Status status = schedule.add_scene(DayIdx{p.day}, position,
                                                 Slot{SceneIdx{p.scene}, p.start, p.end, false});
        EXPECT_TRUE(status.ok()) << status.to_string();
    }
    return schedule;
}

std::vector<SceneSpec> main_scenes() {
    return {{kStudio, {kAnn, kBob}},
            {kPark, {kAnn, kBob}},
            {kPark, {kCal}},
            {kDocks, {kCal}},
            {kStudio, {kAnn, kBob}}};
}

ProblemInstance main_instance(const InstanceOptions& options = {}) {
    return make_instance(main_scenes(), options);
}

Schedule main_schedule() {
    return make_schedule(5, {{0, 0, 480, 600},
                             {0, 1, 600, 720},
                             {1, 2, 480, 780},
                             {1, 3, 780, 1050},
                             {2, 4, 480, 600}});
}

// ---- Running and reading the cost --------------------------------------------------------------

const ConstraintSet& no_constraints() {
    static const ConstraintSet empty;
    return empty;
}

Result<ScheduleCost> run(const ProblemInstance& instance, const Schedule& schedule,
                         const CostProfile& profile) {
    return cuecut::engine::cost(instance, no_constraints(), schedule, profile);
}

// The cost. When pricing fails the failure is reported and the result is empty, so the assertions
// that follow fail too instead of reading a result that is not there.
ScheduleCost cost_of(const ProblemInstance& instance, const Schedule& schedule,
                     const CostProfile& profile) {
    Result<ScheduleCost> result = run(instance, schedule, profile);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    if (!result.ok()) {
        return ScheduleCost{CostBreakdown{usd()}, PenaltyTotal{}};
    }
    return std::move(result).value();
}

std::int64_t total_of(const ScheduleCost& cost) {
    const Result<Money> total = cost.monetary.total();
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

std::int64_t component_total(const ScheduleCost& cost, CostComponent component) {
    const Result<Money> total = cost.monetary.total_for(component);
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

std::int64_t resource_total(const ScheduleCost& cost, std::string_view resource) {
    const Result<Money> total = cost.monetary.total_for_resource(resource);
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

std::vector<CostLine> lines_of(const ScheduleCost& cost, CostComponent component) {
    std::vector<CostLine> found;
    for (const CostLine& line : cost.monetary.lines()) {
        if (line.component() == component) {
            found.push_back(line);
        }
    }
    return found;
}

std::string context_of(const Status& status) { return status.context().value_or(std::string{}); }

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

void expect_fails(const Result<ScheduleCost>& result, StatusCode code) {
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), code) << result.status().to_string();
}

void expect_pricing_found(const CostProfile& profile, int actor) {
    const ActorPricing* found = profile.find_actor(ActorIdx{actor});
    ASSERT_NE(found, nullptr) << "actor " << actor;
    EXPECT_EQ(found->actor, ActorIdx{actor});
}

struct ExpectedLine {
    CostComponent component;
    const char* resource;
    int first_day;
    std::int64_t amount;
};

void expect_line(const CostLine& line, const ExpectedLine& expected, std::size_t index) {
    EXPECT_EQ(line.component(), expected.component) << "line " << index;
    EXPECT_EQ(line.resource_id(), expected.resource) << "line " << index;
    EXPECT_EQ(line.days().start(), DayIdx{expected.first_day}) << "line " << index;
    EXPECT_EQ(line.days().end(), DayIdx{expected.first_day + 1}) << "line " << index;
    EXPECT_EQ(line.amount(), usd_money(expected.amount)) << "line " << index;
}

void expect_one_day_line(const CostLine& line, std::string_view resource, int day,
                         std::int64_t amount) {
    EXPECT_EQ(line.resource_id(), resource);
    EXPECT_EQ(line.days().start(), DayIdx{day});
    EXPECT_EQ(line.days().end(), DayIdx{day + 1});
    EXPECT_EQ(line.amount(), usd_money(amount));
}

bool any_line_for(const std::vector<CostLine>& lines, std::string_view resource) {
    return std::ranges::any_of(
        lines, [resource](const CostLine& line) { return line.resource_id() == resource; });
}

// The soft OVERTIME and COMPANY_MOVES constraints, which the money already prices.
ConstraintSet soft_constraints() {
    ConstraintSet constraints;
    for (const auto& [type, tag] : {std::pair{ConstraintType::Overtime, "ot"},
                                    std::pair{ConstraintType::CompanyMoves, "moves"}}) {
        ConstraintSpec::Spec spec;
        spec.type = type;
        spec.strength = Strength::Soft;
        spec.params = cuecut::engine::NoParams{};
        spec.weight = 5;
        spec.tag = tag;
        Result<ConstraintSpec> made = ConstraintSpec::create(std::move(spec));
        EXPECT_TRUE(made.ok()) << made.status().to_string();
        EXPECT_TRUE(constraints.add(std::move(made).value()).ok());
    }
    return constraints;
}

void expect_create_fails(CostProfile::Spec spec, StatusCode code) {
    const Result<CostProfile> made = CostProfile::create(std::move(spec));
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), code) << made.status().to_string();
}

}  // namespace

// ==== CostProfile =============================================================================

TEST(CostProfile, CreateAcceptsTheWorldAndFindsEveryPricing) {
    const CostProfile profile = world_profile();
    EXPECT_EQ(profile.currency(), usd());
    expect_pricing_found(profile, kAnn);
    expect_pricing_found(profile, kBob);
    expect_pricing_found(profile, kCal);
    EXPECT_EQ(profile.find_actor(ActorIdx{3}), nullptr);  // there is no fourth pricing
    EXPECT_EQ(profile.find_actor(ActorIdx{}), nullptr);   // an invalid index is not found
    EXPECT_NE(profile.registry().find("flat_daily"), nullptr);
}

TEST(CostProfile, CreateAcceptsAnEmptyProfile) {
    // No actors, no fees, no locations: nothing to price, nothing to refuse.
    const Result<CostProfile> made = CostProfile::create(CostProfile::Spec{
        usd(), make_registry(), {}, {}, TravelMatrix::create(0, usd()).value(), world_rates()});
    EXPECT_TRUE(made.ok()) << made.status().to_string();
}

TEST(CostProfile, PricingsGivenInAnyOrderAreFoundByActorIndex) {
    CostProfile::Spec spec = world_spec();
    spec.actors = {cal_pricing(), ann_pricing(), bob_pricing()};
    const CostProfile profile = profile_of(std::move(spec));
    expect_pricing_found(profile, kAnn);
    expect_pricing_found(profile, kBob);
    expect_pricing_found(profile, kCal);
}

TEST(CostProfile, WorkingRulePricesOvertimeOnlyForAnActorWithNoTerms) {
    // BOB has no terms: his hourly rule pays the overtime. ANN has terms: the calendar prices it.
    // An actor the profile does not have is not one whose rule prices anything.
    const CostProfile profile = world_profile();
    EXPECT_TRUE(profile.working_rule_prices_overtime(ActorIdx{kBob}));
    EXPECT_FALSE(profile.working_rule_prices_overtime(ActorIdx{kAnn}));
    EXPECT_FALSE(profile.working_rule_prices_overtime(ActorIdx{kCal}));
    EXPECT_FALSE(profile.working_rule_prices_overtime(ActorIdx{3}));
    EXPECT_FALSE(profile.working_rule_prices_overtime(ActorIdx{}));
}

TEST(CostProfile, CreateRejectsANullRegistry) {
    CostProfile::Spec spec = world_spec();
    spec.registry = nullptr;
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsAnInvalidActorIndex) {
    // A default ActorIdx is -1, which is not a position in any vector.
    CostProfile::Spec spec = world_spec();
    spec.actors[0].actor = ActorIdx{};
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsALocationFeeForAnInvalidIndex) {
    CostProfile::Spec spec = world_spec();
    spec.locations.push_back(LocationFee{LocationIdx{}, usd_money(100)});
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsANegativePickupFeeButAcceptsZero) {
    // -1 is below zero: refused. 0 is the boundary: a free pickup is allowed (CAL has one).
    CostProfile::Spec negative = world_spec();
    negative.actors[0].pickup_fee = usd_money(-1);
    expect_create_fails(std::move(negative), StatusCode::InvalidArgument);

    CostProfile::Spec zero = world_spec();
    zero.actors[0].pickup_fee = usd_money(0);
    EXPECT_TRUE(CostProfile::create(std::move(zero)).ok());
}

TEST(CostProfile, CreateRejectsANegativeRestartCostButAcceptsZero) {
    CostProfile::Spec negative = world_spec();
    negative.actors[0].restart_cost = usd_money(-1);
    expect_create_fails(std::move(negative), StatusCode::InvalidArgument);

    CostProfile::Spec zero = world_spec();
    zero.actors[0].restart_cost = usd_money(0);
    EXPECT_TRUE(CostProfile::create(std::move(zero)).ok());
}

TEST(CostProfile, CreateRejectsAPickupFeeAndARestartCostInAnotherCurrency) {
    // The profile is USD; a 4000 fee in EUR is not converted, it is refused. So is a re-start cost.
    CostProfile::Spec fee_in_eur = world_spec();
    fee_in_eur.actors[0].pickup_fee = Money{4000, eur()};
    expect_create_fails(std::move(fee_in_eur), StatusCode::InvalidArgument);

    CostProfile::Spec restart_in_eur = world_spec();
    restart_in_eur.actors[0].restart_cost = Money{2000, eur()};
    expect_create_fails(std::move(restart_in_eur), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsMinReleaseDaysBelowOneButAcceptsOne) {
    CostProfile::Spec zero = world_spec();
    zero.actors[0].min_release_days = 0;
    expect_create_fails(std::move(zero), StatusCode::InvalidArgument);

    CostProfile::Spec negative = world_spec();
    negative.actors[0].min_release_days = -3;
    expect_create_fails(std::move(negative), StatusCode::InvalidArgument);

    CostProfile::Spec one = world_spec();
    one.actors[0].min_release_days = 1;
    EXPECT_TRUE(CostProfile::create(std::move(one)).ok());
}

TEST(CostProfile, CreateRejectsConfigsInAnotherCurrency) {
    // A working config and a hold config in EUR, in a USD profile.
    CostProfile::Spec working = world_spec();
    working.actors[0].working = load(flat_json(60000, "EUR"));
    expect_create_fails(std::move(working), StatusCode::InvalidArgument);

    CostProfile::Spec hold = world_spec();
    hold.actors[0].hold = load(hold_json(true, 10000, "EUR"));
    expect_create_fails(std::move(hold), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsAHoldConfigThatIsNotAnActorHoldConfig) {
    // A flat_daily config where the hold rule belongs.
    CostProfile::Spec spec = world_spec();
    spec.actors[0].hold = load(flat_json(10000));
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsAnOvertimeMultiplierBelow100ButAccepts100) {
    // 99 percent pays less than straight time: refused. 100 is straight time: the boundary.
    CostProfile::Spec below = world_spec();
    below.actors[0].overtime = OvertimeRate{usd_money(4000), 99};
    expect_create_fails(std::move(below), StatusCode::InvalidArgument);

    CostProfile::Spec at = world_spec();
    at.actors[0].overtime = OvertimeRate{usd_money(4000), 100};
    EXPECT_TRUE(CostProfile::create(std::move(at)).ok());
}

TEST(CostProfile, CreateRejectsANegativeOvertimeRateAndOneInAnotherCurrency) {
    CostProfile::Spec negative = world_spec();
    negative.actors[0].overtime = OvertimeRate{usd_money(-1), 150};
    expect_create_fails(std::move(negative), StatusCode::InvalidArgument);

    CostProfile::Spec in_eur = world_spec();
    in_eur.actors[0].overtime = OvertimeRate{Money{4000, eur()}, 150};
    expect_create_fails(std::move(in_eur), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsOvertimeTermsWithARuleThatAlreadyPaysTheOvertime) {
    // `hourly` pays every minute on call, `hourly_overtime` prices overtime itself: with terms as
    // well the same minutes would be paid twice.
    CostProfile::Spec hourly = world_spec();
    hourly.actors[0].working = load(hourly_json(5000, 8));
    expect_create_fails(std::move(hourly), StatusCode::InvalidArgument);

    CostProfile::Spec hourly_overtime = world_spec();
    hourly_overtime.actors[0].working = load(hourly_overtime_json(5000, 8, 8, 150));
    expect_create_fails(std::move(hourly_overtime), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsNoOvertimeTermsWithARuleThatLeavesTheOvertimeFree) {
    // flat_daily prices no overtime, so an actor with no terms would work overtime for nothing.
    CostProfile::Spec spec = world_spec();
    spec.actors[0].overtime = std::nullopt;
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateAcceptsNoTermsForARuleThatPricesItsOwnOvertime) {
    // BOB (hourly) already has none; here hourly_overtime has none either.
    CostProfile::Spec spec = world_spec();
    spec.actors[1].working = load(hourly_overtime_json(5000, 8, 8, 150));
    EXPECT_TRUE(CostProfile::create(std::move(spec)).ok());
}

TEST(CostProfile, CreateRejectsTwoPricingsForOneActorNamingTheIndex) {
    CostProfile::Spec spec = world_spec();
    spec.actors.push_back(bob_pricing());  // BOB (index 1) is given twice
    const Result<CostProfile> made = CostProfile::create(std::move(spec));
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::AlreadyExists);
    EXPECT_TRUE(contains(context_of(made.status()), "1")) << context_of(made.status());
}

TEST(CostProfile, CreateRejectsTwoFeesForOneLocation) {
    CostProfile::Spec spec = world_spec();
    spec.locations.push_back(fee(kPark, 100));  // PARK (index 1) is given twice
    expect_create_fails(std::move(spec), StatusCode::AlreadyExists);
}

TEST(CostProfile, CreateRejectsALocationFeeInAnotherCurrency) {
    CostProfile::Spec spec = world_spec();
    spec.locations[0] = LocationFee{loc(kStudio), Money{5000, eur()}};
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateRejectsMoveRatesInAnotherCurrencyOrNegative) {
    CostProfile::Spec in_eur = world_spec();
    in_eur.move_rates = CompanyMoveRates{Money{1200, eur()}, Money{500, eur()}};
    expect_create_fails(std::move(in_eur), StatusCode::InvalidArgument);

    CostProfile::Spec negative_rate = world_spec();
    negative_rate.move_rates = CompanyMoveRates{usd_money(-1), usd_money(500)};
    expect_create_fails(std::move(negative_rate), StatusCode::InvalidArgument);

    CostProfile::Spec negative_fixed = world_spec();
    negative_fixed.move_rates = CompanyMoveRates{usd_money(1200), usd_money(-1)};
    expect_create_fails(std::move(negative_fixed), StatusCode::InvalidArgument);
}

TEST(CostProfile, CreateReportsATravelMatrixWhoseClosureDoesNotFit) {
    // Locations 0 to 1 and 1 to 2 are 2^31 - 1 minutes each; the closure 0 to 2 would be
    // 2 * (2^31 - 1) = 2^32 - 2 minutes, which does not fit in 32 bits.
    constexpr std::int32_t kLongest = std::numeric_limits<std::int32_t>::max();
    TravelMatrix matrix = TravelMatrix::create(3, usd()).value();
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(kLongest)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(2), leg(kLongest)).ok());
    CostProfile::Spec spec = world_spec();
    spec.locations = {fee(0, 1)};
    spec.travel = std::move(matrix);
    expect_create_fails(std::move(spec), StatusCode::InvalidArgument);
}

// ==== Pricing a whole schedule: the main scenario ===============================================

TEST(CostEvaluator, PricesTheMainScenarioAtItsHandWorkedTotal) {
    // 250000 + 7500 + 6000 + 18400 + 2500 + 13500 = 297900 (see the table at the top).
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    EXPECT_EQ(total_of(cost), 297900);
}

TEST(CostEvaluator, SplitsTheMainScenarioIntoItsSixComponents) {
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    EXPECT_EQ(component_total(cost, CostComponent::ActorWorking), 250000);  // 120000+80000+50000
    EXPECT_EQ(component_total(cost, CostComponent::ActorHold), 7500);       // BOB, day 1
    EXPECT_EQ(component_total(cost, CostComponent::ActorPickupFee), 6000);  // ANN: 4000 + 2000
    EXPECT_EQ(component_total(cost, CostComponent::Location), 18400);       // 8200+5200+5000
    EXPECT_EQ(component_total(cost, CostComponent::CompanyMove), 2500);     // 1100 + 1400
    EXPECT_EQ(component_total(cost, CostComponent::Overtime), 13500);       // CAL, 90 min

    const auto totals = cost.monetary.component_totals();
    ASSERT_TRUE(totals.ok());
    EXPECT_EQ(totals.value().size(), 6U);  // every component has at least one line
}

TEST(CostEvaluator, ChargesEachResourceWhatItIsOwed) {
    // ANN: 120000 working + 6000 pickup = 126000.      BOB: 80000 + 7500 hold = 87500.
    // CAL: 50000 + 13500 overtime = 63500.
    // STUDIO: 2 * 5000 = 10000.  PARK: 2 * 3200 + the move TO it 1100 = 7500.
    // DOCKS: 2000 + the move TO it 1400 = 3400.
    // 126000 + 87500 + 63500 + 10000 + 7500 + 3400 = 297900.
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    EXPECT_EQ(resource_total(cost, "ANN"), 126000);
    EXPECT_EQ(resource_total(cost, "BOB"), 87500);
    EXPECT_EQ(resource_total(cost, "CAL"), 63500);
    EXPECT_EQ(resource_total(cost, "STUDIO"), 10000);
    EXPECT_EQ(resource_total(cost, "PARK"), 7500);
    EXPECT_EQ(resource_total(cost, "DOCKS"), 3400);
}

TEST(CostEvaluator, OrdersTheLinesByActorThenLocationThenMovesThenOvertime) {
    // The documented order: per actor by index (working, hold, pickup), then the location fees by
    // day and location, the company moves, and the overtime.
    const std::vector<ExpectedLine> expected{
        {CostComponent::ActorWorking, "ANN", 0, 60000},   // ANN works day 0
        {CostComponent::ActorWorking, "ANN", 2, 60000},   // and day 2
        {CostComponent::ActorPickupFee, "ANN", 1, 4000},  // released over day 1: fee
        {CostComponent::ActorPickupFee, "ANN", 1, 2000},  // and re-start cost
        {CostComponent::ActorWorking, "BOB", 0, 40000},   // 5000 * 480 / 60
        {CostComponent::ActorWorking, "BOB", 2, 40000},   //
        {CostComponent::ActorHold, "BOB", 1, 7500},       // held on day 1
        {CostComponent::ActorWorking, "CAL", 1, 50000},   //
        {CostComponent::Location, "STUDIO", 0, 5000},     // day 0: STUDIO before PARK
        {CostComponent::Location, "PARK", 0, 3200},       //
        {CostComponent::Location, "PARK", 1, 3200},       // day 1: PARK before DOCKS
        {CostComponent::Location, "DOCKS", 1, 2000},      //
        {CostComponent::Location, "STUDIO", 2, 5000},     // day 2
        {CostComponent::CompanyMove, "PARK", 0, 1100},    // moved TO PARK on day 0
        {CostComponent::CompanyMove, "DOCKS", 1, 1400},   // moved TO DOCKS on day 1
        {CostComponent::Overtime, "CAL", 1, 13500},       // 90 min over on day 1
    };
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    const auto& lines = cost.monetary.lines();
    ASSERT_EQ(lines.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        expect_line(lines[i], expected[i], i);
    }
}

TEST(CostEvaluator, TheLinesSumToTheTotalAndTheTotalIsInTheProfilesCurrency) {
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    std::int64_t sum = 0;
    for (const CostLine& line : cost.monetary.lines()) {
        sum += line.amount().minor_units();
    }
    EXPECT_EQ(sum, 297900);
    EXPECT_EQ(cost.monetary.currency(), usd());
}

TEST(CostEvaluator, TheReleasedGapIsPricedAsPickupAndRestartAndNeverAsHold) {
    // ANN's day 1 is released: two pickup lines over [1, 2), and no hold line for ANN. Holding
    // would have cost 10000, so the program's own hold lines must not be copied as well.
    const ScheduleCost cost = cost_of(main_instance(), main_schedule(), world_profile());
    const std::vector<CostLine> pickups = lines_of(cost, CostComponent::ActorPickupFee);
    ASSERT_EQ(pickups.size(), 2U);
    expect_one_day_line(pickups[0], "ANN", 1, 4000);
    expect_one_day_line(pickups[1], "ANN", 1, 2000);
    EXPECT_FALSE(any_line_for(lines_of(cost, CostComponent::ActorHold), "ANN"));
}

TEST(CostEvaluator, ThePenaltyIsEmptyAndSoftConstraintsDoNotChangeTheMoney) {
    // Nothing scores a soft constraint until v0.5, and what has a price is never also a penalty:
    // the soft OVERTIME and COMPANY_MOVES constraints leave the 297900 as it is.
    const ConstraintSet constraints = soft_constraints();
    const Result<ScheduleCost> result =
        cuecut::engine::cost(main_instance(), constraints, main_schedule(), world_profile());
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(total_of(result.value()), 297900);
    EXPECT_TRUE(result.value().penalty.empty());
    EXPECT_EQ(result.value().penalty.points, 0);
}

// ==== Empty, one element ========================================================================

TEST(CostEvaluator, AnEmptyInstanceAndScheduleCostNothing) {
    // No scene, no day: no actor works, no location is used. 0, no lines, an empty penalty.
    const ProblemInstance instance = make_instance({}, InstanceOptions{true, std::nullopt, 0});
    const Schedule schedule = make_schedule(0, {}, 0);
    const ScheduleCost cost = cost_of(instance, schedule, world_profile());
    EXPECT_TRUE(cost.monetary.empty());
    EXPECT_EQ(total_of(cost), 0);
    EXPECT_TRUE(cost.penalty.empty());
}

TEST(CostEvaluator, DaysWithNoSceneCostNothing) {
    // A horizon of 10 days and no scene: nothing to price. 0.
    const ProblemInstance instance = make_instance({});
    const Schedule schedule = make_schedule(0, {});
    const ScheduleCost cost = cost_of(instance, schedule, world_profile());
    EXPECT_TRUE(cost.monetary.empty());
    EXPECT_EQ(total_of(cost), 0);
}

TEST(CostEvaluator, OneSceneIsOneWorkingLineAndOneLocationLine) {
    // ANN alone at STUDIO on day 0 for an hour: 60000 flat, plus the STUDIO fee 5000. No gap, no
    // move (one scene), no overtime (60 min on call). 60000 + 5000 = 65000.
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 540}});
    const ScheduleCost cost = cost_of(instance, schedule, world_profile());
    EXPECT_EQ(total_of(cost), 65000);
    ASSERT_EQ(cost.monetary.lines().size(), 2U);
    EXPECT_EQ(cost.monetary.lines()[0].component(), CostComponent::ActorWorking);
    EXPECT_EQ(cost.monetary.lines()[1].component(), CostComponent::Location);
}

TEST(CostEvaluator, AnActorWithNoSceneNeedsNoPricing) {
    // BOB and CAL are in the instance, in no scene, and have no pricing in this profile. Only ANN
    // works: 60000 + the STUDIO fee 5000 = 65000.
    CostProfile::Spec spec = world_spec();
    spec.actors = {ann_pricing()};
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 540}});
    EXPECT_EQ(total_of(cost_of(instance, schedule, profile_of(std::move(spec)))), 65000);
}

TEST(CostEvaluator, ASceneWithNoActorCostsOnlyItsLocation) {
    // No actor: nothing to pay but the PARK fee, 3200.
    const ProblemInstance instance = make_instance({{kPark, {}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 540}});
    const ScheduleCost cost = cost_of(instance, schedule, world_profile());
    EXPECT_EQ(total_of(cost), 3200);
    EXPECT_EQ(cost.monetary.lines().size(), 1U);
}

// ==== Hold or release ===========================================================================

TEST(CostEvaluator, AnActorWhoMayNotBeReleasedIsHeldForTheGap) {
    // ANN may not be released: the gap (day 1) is held at 10000, there is no pickup.
    // Main total 297900 - 6000 (pickup) + 10000 (ANN's hold) = 301900.
    const ScheduleCost cost = cost_of(main_instance(InstanceOptions{false, std::nullopt, kDays}),
                                      main_schedule(), world_profile());
    EXPECT_EQ(total_of(cost), 301900);
    EXPECT_EQ(component_total(cost, CostComponent::ActorHold), 17500);  // BOB 7500 + ANN 10000
    EXPECT_TRUE(lines_of(cost, CostComponent::ActorPickupFee).empty());
}

TEST(CostEvaluator, AGapShorterThanMinReleaseDaysIsHeldAndOneAtTheMinimumIsReleased) {
    // ANN's gap is 1 day. With min_release_days 2: 1 < 2, release not permitted, held at 10000:
    // 297900 - 6000 + 10000 = 301900. With min_release_days 1: 1 >= 1, permitted, and 6000 < 10000
    // so released: 297900.
    CostProfile::Spec two = world_spec();
    two.actors[0].min_release_days = 2;
    const ScheduleCost held = cost_of(main_instance(), main_schedule(), profile_of(std::move(two)));
    EXPECT_EQ(total_of(held), 301900);
    EXPECT_TRUE(lines_of(held, CostComponent::ActorPickupFee).empty());

    const ScheduleCost released = cost_of(main_instance(), main_schedule(), world_profile());
    EXPECT_EQ(total_of(released), 297900);
}

TEST(CostEvaluator, AGapIsHeldWhenReleasingCostsTheSameAndReleasedOnlyWhenStrictlyCheaper) {
    // The release costs 4000 + 2000 = 6000 over a 1-day gap, so the hold rate decides:
    //   5999: hold 5999 < 6000 -> held, 5999 in ActorHold for ANN
    //   6000: hold 6000 = 6000 -> a tie goes to hold, 6000 in ActorHold for ANN
    //   6001: hold 6001 > 6000 -> released, ANN has no hold line and 6000 of pickup
    const auto ann_hold = [](std::int64_t rate) {
        CostProfile::Spec spec = world_spec();
        spec.actors[0].hold = load(hold_json(true, rate));
        const ScheduleCost cost =
            cost_of(main_instance(), main_schedule(), profile_of(std::move(spec)));
        return std::pair{resource_total(cost, "ANN"),
                         component_total(cost, CostComponent::ActorPickupFee)};
    };
    // ANN's own working pay is 120000.
    EXPECT_EQ(ann_hold(5999), (std::pair<std::int64_t, std::int64_t>{120000 + 5999, 0}));
    EXPECT_EQ(ann_hold(6000), (std::pair<std::int64_t, std::int64_t>{120000 + 6000, 0}));
    EXPECT_EQ(ann_hold(6001), (std::pair<std::int64_t, std::int64_t>{120000 + 6000, 6000}));
}

TEST(CostEvaluator, AnUnpaidHoldCostsNothingAndNeverBeatsARelease) {
    // ANN's hold is unpaid: holding costs 0, which is never beaten by a release of 6000, so no
    // pickup and no hold line. 297900 - 6000 (pickup) = 291900.
    CostProfile::Spec spec = world_spec();
    spec.actors[0].hold = load(hold_json(false, 10000));
    const ScheduleCost cost =
        cost_of(main_instance(), main_schedule(), profile_of(std::move(spec)));
    EXPECT_EQ(total_of(cost), 291900);
    EXPECT_TRUE(lines_of(cost, CostComponent::ActorPickupFee).empty());
    EXPECT_EQ(component_total(cost, CostComponent::ActorHold), 7500);  // BOB's only
}

TEST(CostEvaluator, AGapCountsShootingDaysSoAWeekendIsNotPartOfIt) {
    // ANN works Thursday (day 3) and Monday (day 7); CAL shoots on Friday (day 4). Saturday and
    // Sunday are not shooting days, so the gap is the one shooting day, day 4: length 1.
    // ANN's hold rate is 4000: hold 1 * 4000 = 4000 < release 6000, so HELD (had the weekend
    // counted, the gap would be 3 days, 12000 > 6000, and ANN would be released).
    //   ANN working 2 * 60000 = 120000; ANN hold 4000; CAL working 50000;
    //   STUDIO used on days 3, 4 and 7: 3 * 5000 = 15000; no move, no overtime.
    //   120000 + 4000 + 50000 + 15000 = 189000
    const ProblemInstance instance =
        make_instance({{kStudio, {kAnn}}, {kStudio, {kCal}}, {kStudio, {kAnn}}});
    const Schedule schedule =
        make_schedule(3, {{3, 0, 480, 540}, {4, 1, 480, 540}, {7, 2, 480, 540}});
    CostProfile::Spec spec = world_spec();
    spec.actors[0].hold = load(hold_json(true, 4000));
    const ScheduleCost cost = cost_of(instance, schedule, profile_of(std::move(spec)));
    EXPECT_EQ(total_of(cost), 189000);
    const std::vector<CostLine> holds = lines_of(cost, CostComponent::ActorHold);
    ASSERT_EQ(holds.size(), 1U);
    EXPECT_EQ(holds[0].resource_id(), "ANN");
    EXPECT_EQ(holds[0].days().start(), DayIdx{4});
    EXPECT_TRUE(lines_of(cost, CostComponent::ActorPickupFee).empty());
}

TEST(CostEvaluator, TieredHoldPayIsPricedByTheRuleWhenTheActorMayNotBeReleased) {
    // All at STUDIO. ANN works day 0 and day 3; CAL works day 1 and day 2, so ANN's gap is two
    // shooting days. ANN may not be released and his hold is tiered: base 10000, and after the
    // first hold day 20000.
    //   hold: day 1 at position 1 = 10000, day 2 at position 2 = 20000        = 30000
    //   ANN working 2 * 60000 = 120000; CAL working 2 * 50000 = 100000
    //   STUDIO used on 4 days: 4 * 5000 = 20000
    //   120000 + 30000 + 100000 + 20000 = 270000
    const ProblemInstance instance =
        make_instance({{kStudio, {kAnn}}, {kStudio, {kCal}}, {kStudio, {kCal}}, {kStudio, {kAnn}}},
                      InstanceOptions{false, std::nullopt, kDays});
    const Schedule schedule =
        make_schedule(4, {{0, 0, 480, 540}, {1, 1, 480, 540}, {2, 2, 480, 540}, {3, 3, 480, 540}});
    CostProfile::Spec spec = world_spec();
    spec.actors[0].hold = load(tiered_hold_json(10000, 1, 20000));
    const ScheduleCost cost = cost_of(instance, schedule, profile_of(std::move(spec)));
    EXPECT_EQ(total_of(cost), 270000);
    EXPECT_EQ(component_total(cost, CostComponent::ActorHold), 30000);
}

TEST(CostEvaluator, ATieredHoldRuleOnAnActorWhoMayBeReleasedIsInvalidArgument) {
    // The program compares one flat hold cost with the pickup; a tiered hold would make that
    // comparison wrong, so it is refused rather than decided on the wrong number.
    const ProblemInstance instance =
        make_instance({{kStudio, {kAnn}}, {kStudio, {kCal}}, {kStudio, {kCal}}, {kStudio, {kAnn}}});
    const Schedule schedule =
        make_schedule(4, {{0, 0, 480, 540}, {1, 1, 480, 540}, {2, 2, 480, 540}, {3, 3, 480, 540}});
    CostProfile::Spec spec = world_spec();
    spec.actors[0].hold = load(tiered_hold_json(10000, 1, 20000));
    const Result<ScheduleCost> result = run(instance, schedule, profile_of(std::move(spec)));
    expect_fails(result, StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(context_of(result.status()), "ANN")) << context_of(result.status());
}

TEST(CostEvaluator, TheActorsContractWindowReachesTheHoldRule) {
    // ANN's contract starts on day 2, so ANN's held day 1 is outside it and costs nothing. (ANN
    // also works day 0, before the contract: that is a hard constraint for the validator, and
    // pricing does not police it. It is here only so that a hold day lies outside the window.)
    // ANN may not be released: held, but the hold rule ignores day 1.
    //   ANN working 2 * 60000 = 120000; BOB 80000 + hold 7500; CAL 50000; no ANN hold.
    //   250000 + 7500 (BOB's hold only) + 18400 + 2500 + 13500 = 291900
    const ScheduleCost cost =
        cost_of(main_instance(InstanceOptions{false, 2, kDays}), main_schedule(), world_profile());
    EXPECT_EQ(total_of(cost), 291900);
    EXPECT_EQ(component_total(cost, CostComponent::ActorHold), 7500);
}

// ==== Overtime: counted once ====================================================================

TEST(CostEvaluator, ADayAtTheOvertimeLimitIsPriced) {
    // S3 now ends at 1080: day 1 is [480, 1080) = 600 min = 480 + 120, exactly the limit, allowed.
    // CAL is 120 min over: 6000 * 120 * 150 / 6000 = 108,000,000 / 6000 = 18000.
    // 297900 - 13500 + 18000 = 302400
    const Schedule schedule = make_schedule(5, {{0, 0, 480, 600},
                                                {0, 1, 600, 720},
                                                {1, 2, 480, 780},
                                                {1, 3, 780, 1080},
                                                {2, 4, 480, 600}});
    const ScheduleCost cost = cost_of(main_instance(), schedule, world_profile());
    EXPECT_EQ(total_of(cost), 302400);
    EXPECT_EQ(component_total(cost, CostComponent::Overtime), 18000);
}

TEST(CostEvaluator, ADayOneMinutePastTheOvertimeLimitIsAConstraintViolation) {
    // [480, 1081) = 601 min > 600: a hard limit of the calendar, never priced.
    const Schedule schedule = make_schedule(5, {{0, 0, 480, 600},
                                                {0, 1, 600, 720},
                                                {1, 2, 480, 780},
                                                {1, 3, 780, 1081},
                                                {2, 4, 480, 600}});
    const Result<ScheduleCost> result = run(main_instance(), schedule, world_profile());
    expect_fails(result, StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(context_of(result.status()), "day=1")) << context_of(result.status());
}

TEST(CostEvaluator, AShootingDayTheCalendarDoesNotWorkIsAConstraintViolation) {
    // Day 5 is a Saturday: the calendar has no hours that day.
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(1, {{5, 0, 480, 540}});
    const Result<ScheduleCost> result = run(instance, schedule, world_profile());
    expect_fails(result, StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(context_of(result.status()), "day=5")) << context_of(result.status());
}

TEST(CostEvaluator, AnActorWhoseHourlyRulePaysEveryMinuteHasNoCalendarOvertimeLine) {
    // BOB (hourly 5000, min call 8 h, no terms) is on call [480, 1020) = 540 min on day 0, both
    // scenes at STUDIO. The hourly rule pays every minute on call at straight time:
    // 5000 * 540 / 60 = 45000. The day is 60 min over, but BOB's overtime is not priced a second
    // time by the calendar. STUDIO once: 5000. 45000 + 5000 = 50000, and no OVERTIME line.
    const ProblemInstance instance = make_instance({{kStudio, {kBob}}, {kStudio, {kBob}}});
    const Schedule schedule = make_schedule(2, {{0, 0, 480, 720}, {0, 1, 900, 1020}});
    const ScheduleCost cost = cost_of(instance, schedule, world_profile());
    EXPECT_EQ(total_of(cost), 50000);
    EXPECT_TRUE(lines_of(cost, CostComponent::Overtime).empty());
}

TEST(CostEvaluator, AnActorWhoseRulePricesOvertimeItselfIsPaidItOnce) {
    // BOB is hourly_overtime (5000 an hour, minimum call 8 h, threshold 8 h, 150 percent), no
    // terms, on call [480, 1080) = 600 min (the day limit exactly).
    //   straight: 5000 * 480 / 60 = 40000
    //   overtime: 5000 * 120 * 150 / 6000 = 90,000,000 / 6000 = 15000, one OVERTIME line
    //   STUDIO: 5000.   40000 + 15000 + 5000 = 60000
    // The calendar's own overtime for the day (120 min) is not priced for BOB: it would be 30000.
    CostProfile::Spec spec = world_spec();
    spec.actors[1].working = load(hourly_overtime_json(5000, 8, 8, 150));
    const ProblemInstance instance = make_instance({{kStudio, {kBob}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 1080}});
    const ScheduleCost cost = cost_of(instance, schedule, profile_of(std::move(spec)));
    EXPECT_EQ(total_of(cost), 60000);
    ASSERT_EQ(lines_of(cost, CostComponent::Overtime).size(), 1U);
    EXPECT_EQ(component_total(cost, CostComponent::Overtime), 15000);
}

TEST(CostEvaluator, ARuleThatEmitsOvertimeForAnActorWithCalendarTermsIsInvalidArgument) {
    // A rule of a type the profile cannot know about prices overtime itself AND the actor has
    // terms, so the calendar would price it too: the same minutes twice. `cost` refuses.
    auto registry = make_registry();
    ASSERT_TRUE(registry->add(std::make_unique<OvertimeEveryDayRule>()).ok());
    CostProfile::Spec spec = world_spec();
    spec.registry = registry;
    // `load` uses a registry that does not have the rule, so the config is made with this one.
    const PaymentConfigResult config = registry->load_config(
        Json::parse(R"({"type":"overtime_every_day","currency":"USD","amount":7000})"));
    ASSERT_TRUE(config.ok());
    spec.actors[0].working = config.value();
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 540}});
    const Result<ScheduleCost> result = run(instance, schedule, profile_of(std::move(spec)));
    expect_fails(result, StatusCode::InvalidArgument);
    EXPECT_TRUE(contains(context_of(result.status()), "ANN")) << context_of(result.status());
}

// ==== Errors ====================================================================================

TEST(CostEvaluator, ScenesThatAreNotPlacedAreAConstraintViolationNamingEveryOne) {
    // S3 and S4 are in no day: two scenes. The cost of a partial schedule is not a number.
    const Schedule schedule =
        make_schedule(5, {{0, 0, 480, 600}, {0, 1, 600, 720}, {1, 2, 480, 780}});
    const Result<ScheduleCost> result = run(main_instance(), schedule, world_profile());
    expect_fails(result, StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(result.status().message(), "2")) << result.status().message();
    EXPECT_TRUE(contains(context_of(result.status()), "S3")) << context_of(result.status());
    EXPECT_TRUE(contains(context_of(result.status()), "S4")) << context_of(result.status());
    EXPECT_FALSE(contains(context_of(result.status()), "S2")) << context_of(result.status());
}

TEST(CostEvaluator, AHardViolationIsReportedBeforeAMissingPricing) {
    // S4 is not placed AND BOB has no pricing: the hard constraint comes first.
    CostProfile::Spec spec = world_spec();
    spec.actors = {ann_pricing(), cal_pricing()};
    const Schedule schedule =
        make_schedule(5, {{0, 0, 480, 600}, {0, 1, 600, 720}, {1, 2, 480, 780}, {1, 3, 780, 1050}});
    expect_fails(run(main_instance(), schedule, profile_of(std::move(spec))),
                 StatusCode::ConstraintViolation);
}

TEST(CostEvaluator, AScheduleWithAnotherNumberOfScenesOrDaysIsInvalidArgument) {
    // The instance has 5 scenes and 10 days.
    const CostProfile profile = world_profile();
    expect_fails(run(main_instance(), make_schedule(6, {}), profile), StatusCode::InvalidArgument);
    expect_fails(run(main_instance(), make_schedule(5, {}, 9), profile),
                 StatusCode::InvalidArgument);
}

TEST(CostEvaluator, ActorsWithASceneAndNoPricingAreNotFoundAndAllAreCounted) {
    // The profile has only CAL. ANN and BOB are in scenes with no pricing: two actors, the first
    // by index is ANN. CAL's own day does not hide them.
    CostProfile::Spec spec = world_spec();
    spec.actors = {cal_pricing()};
    const Result<ScheduleCost> result =
        run(main_instance(), main_schedule(), profile_of(std::move(spec)));
    expect_fails(result, StatusCode::NotFound);
    EXPECT_TRUE(contains(result.status().message(), "2")) << result.status().message();
    EXPECT_TRUE(contains(context_of(result.status()), "ANN")) << context_of(result.status());
}

TEST(CostEvaluator, APricingForAnActorTheInstanceDoesNotHaveIsNotFound) {
    // The instance has actors 0 to 2; a pricing for index 3 is for another project.
    CostProfile::Spec spec = world_spec();
    ActorPricing stranger = cal_pricing();
    stranger.actor = ActorIdx{3};
    spec.actors.push_back(stranger);
    expect_fails(run(main_instance(), main_schedule(), profile_of(std::move(spec))),
                 StatusCode::NotFound);
}

TEST(CostEvaluator, ALocationInUseWithNoFeeIsNotFound) {
    // DOCKS is used on day 1 and the profile has no fee for it.
    CostProfile::Spec spec = world_spec();
    spec.locations = {fee(kStudio, 5000), fee(kPark, 3200), fee(kIsland, 1000)};
    const Result<ScheduleCost> result =
        run(main_instance(), main_schedule(), profile_of(std::move(spec)));
    expect_fails(result, StatusCode::NotFound);
    EXPECT_TRUE(contains(context_of(result.status()), "DOCKS")) << context_of(result.status());
}

TEST(CostEvaluator, AFeeForALocationTheInstanceDoesNotHaveIsNotFound) {
    // The instance has locations 0 to 3; a fee for index 4 is for another project.
    CostProfile::Spec spec = world_spec();
    spec.locations.push_back(fee(4, 100));
    expect_fails(run(main_instance(), main_schedule(), profile_of(std::move(spec))),
                 StatusCode::NotFound);
}

TEST(CostEvaluator, ACompanyMoveWithNoRouteIsNotFound) {
    // STUDIO then ISLAND on one day, and nothing joins ISLAND: never a free move.
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}, {kIsland, {kAnn}}});
    const Schedule schedule = make_schedule(2, {{0, 0, 480, 540}, {0, 1, 540, 600}});
    const Result<ScheduleCost> result = run(instance, schedule, world_profile());
    expect_fails(result, StatusCode::NotFound);
    EXPECT_TRUE(contains(context_of(result.status()), "ISLAND")) << context_of(result.status());
}

TEST(CostEvaluator, ATravelMatrixThatDoesNotCoverTheInstancesLocationsIsInvalidArgument) {
    // The matrix has 3 locations, the instance 4.
    CostProfile::Spec spec = world_spec();
    spec.travel = world_travel(3);
    expect_fails(run(main_instance(), main_schedule(), profile_of(std::move(spec))),
                 StatusCode::InvalidArgument);
}

TEST(CostEvaluator, ARuleThatRefusesAnActorsDaysIsInvalidArgument) {
    // ANN is in S0 [480, 600) and S1 [570, 720) on day 0: the two overlap by 30 minutes, which no
    // payment rule accepts.
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}, {kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(2, {{0, 0, 480, 600}, {0, 1, 570, 720}});
    expect_fails(run(instance, schedule, world_profile()), StatusCode::InvalidArgument);
}

TEST(CostEvaluator, ATotalOfExactlyInt64MaxIsAcceptedAndOneMoreIsInvalidArgument) {
    // ANN works one day at STUDIO. The fee is 5000, so a day rate of kMax - 5000 gives exactly
    // (kMax - 5000) + 5000 = kMax, which fits; a day rate of kMax - 4999 gives kMax + 1, which does
    // not and is refused, never wrapped.
    const ProblemInstance instance = make_instance({{kStudio, {kAnn}}});
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 540}});

    CostProfile::Spec at_max = world_spec();
    at_max.actors[0].working = load(flat_json(kMax - 5000));
    const ScheduleCost fits = cost_of(instance, schedule, profile_of(std::move(at_max)));
    EXPECT_EQ(total_of(fits), kMax);

    CostProfile::Spec past_max = world_spec();
    past_max.actors[0].working = load(flat_json(kMax - 4999));
    expect_fails(run(instance, schedule, profile_of(std::move(past_max))),
                 StatusCode::InvalidArgument);
}

// ==== Determinism ===============================================================================

TEST(CostEvaluator, TheResultDoesNotDependOnTheOrderThePricingsAndFeesWereGiven) {
    // The same pricings and fees, given backwards, price the same schedule to the same lines
    // (ADR 0004).
    CostProfile::Spec backwards = world_spec();
    backwards.actors = {cal_pricing(), bob_pricing(), ann_pricing()};
    backwards.locations = {fee(kIsland, 1000), fee(kDocks, 2000), fee(kPark, 3200),
                           fee(kStudio, 5000)};
    const ScheduleCost a = cost_of(main_instance(), main_schedule(), world_profile());
    const ScheduleCost b =
        cost_of(main_instance(), main_schedule(), profile_of(std::move(backwards)));
    EXPECT_EQ(a.monetary.lines(), b.monetary.lines());
    EXPECT_EQ(total_of(a), 297900);
    EXPECT_EQ(total_of(b), 297900);
}

TEST(CostEvaluator, PricingTheSameScheduleTwiceWithOneProfileGivesTheSameCost) {
    // One profile is read-only and may be shared: nothing is left behind by the first run.
    const CostProfile profile = world_profile();
    const ScheduleCost first = cost_of(main_instance(), main_schedule(), profile);
    const ScheduleCost second = cost_of(main_instance(), main_schedule(), profile);
    EXPECT_EQ(first.monetary.lines(), second.monetary.lines());
    EXPECT_EQ(first.penalty, second.penalty);
}

TEST(CostEvaluator, AMoveFollowsTheRunningOrderOfTheDayNotTheOrderOfTheScenes) {
    // Day 0 holds S0 [480, 600) and S1 [600, 720), here appended S1 first. The company move
    // follows running order, so it now goes PARK -> STUDIO: 30 min, 1100, charged TO STUDIO. ANN
    // and BOB are on call [480, 720) either way: the working pay is unchanged, and so are the
    // location fees. Only the move's destination moves.
    const Schedule reordered = make_schedule(5, {{0, 1, 600, 720},
                                                 {0, 0, 480, 600},
                                                 {1, 2, 480, 780},
                                                 {1, 3, 780, 1050},
                                                 {2, 4, 480, 600}});
    const ScheduleCost cost = cost_of(main_instance(), reordered, world_profile());
    EXPECT_EQ(total_of(cost), 297900);  // PARK -> STUDIO and STUDIO -> PARK are both 30 min
    const std::vector<CostLine> moves = lines_of(cost, CostComponent::CompanyMove);
    ASSERT_EQ(moves.size(), 2U);
    EXPECT_EQ(moves[0].resource_id(), "STUDIO");
}
