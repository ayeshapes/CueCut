#include "cuecut/engine/delta_evaluator.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/actor_hold_rules.hpp"
#include "cuecut/engine/actor_payment_rules.hpp"
#include "cuecut/engine/company_moves.hpp"
#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/cost_evaluator.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/location_fees.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/schedule_move.hpp"
#include "cuecut/engine/soft_constraint.hpp"
#include "cuecut/engine/soft_profiles.hpp"
#include "cuecut/engine/travel_matrix.hpp"

using cuecut::engine::Actor;
using cuecut::engine::ActorIdx;
using cuecut::engine::ActorPricing;
using cuecut::engine::apply_move;
using cuecut::engine::builtin_profiles;
using cuecut::engine::CompanyMoveRates;
using cuecut::engine::ConstraintSet;
using cuecut::engine::cost;
using cuecut::engine::CostComponent;
using cuecut::engine::CostProfile;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Delta;
using cuecut::engine::DeltaEvaluator;
using cuecut::engine::Interval;
using cuecut::engine::kCostComponents;
using cuecut::engine::Location;
using cuecut::engine::LocationFee;
using cuecut::engine::LocationIdx;
using cuecut::engine::Minute;
using cuecut::engine::Money;
using cuecut::engine::Move;
using cuecut::engine::OvertimeRate;
using cuecut::engine::PaymentConfig;
using cuecut::engine::PaymentRuleRegistry;
using cuecut::engine::PreferredDatesParams;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Relocate;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::ScheduleCost;
using cuecut::engine::score_soft;
using cuecut::engine::Slot;
using cuecut::engine::SoftContext;
using cuecut::engine::SoftKind;
using cuecut::engine::SoftScore;
using cuecut::engine::SoftWeights;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::Swap;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;
using cuecut::engine::Weekday;
using cuecut::engine::WeekdayHours;

using Json = nlohmann::json;

// M5: delta evaluation. Two kinds of evidence:
//   1. Hand-worked cases on the main scenario of cost_evaluator_test.cpp (numbers worked out in the
//      comments beside them, never copied from the program's output).
//   2. An oracle: for thousands of seeded random moves on three different instances the delta must
//      equal cost(after) - cost(before) for every component and score_soft(after) -
//      score_soft(before), exactly, whether the move is legal or not.
//
// The main scenario (see cost_evaluator_test.cpp for the full derivation), USD minor units:
//   calendar: day 0 is a Monday, Monday to Friday 08:00-16:00, at most 120 minutes overtime;
//   locations 0 STUDIO 1 PARK 2 DOCKS 3 ISLAND; actors 0 ANN 1 BOB 2 CAL;
//   S0 STUDIO {ANN,BOB} day 0 [480,600)   S1 PARK {ANN,BOB} day 0 [600,720)
//   S2 PARK {CAL} day 1 [480,780)         S3 DOCKS {CAL} day 1 [780,1050)
//   S4 STUDIO {ANN,BOB} day 2 [480,600)
//   cost by component: working 250000, hold 7500, pickup 6000, location 18400,
//   company move 2500, overtime 13500; total 297900.

namespace {

constexpr int kStudio = 0;
constexpr int kPark = 1;
constexpr int kDocks = 2;
constexpr int kIsland = 3;
constexpr int kAnn = 0;
constexpr int kBob = 1;
constexpr int kCal = 2;

Currency usd() { return Currency::create("USD").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }
LocationIdx loc(int index) { return LocationIdx{index}; }

Interval interval(int start, int end) {
    return Interval::create(Minute{start}, Minute{end}).value();
}

DayRange days_range(int start, int end) {
    return DayRange::create(DayIdx{start}, DayIdx{end}).value();
}

// ---- The pricing -------------------------------------------------------------------------------

std::shared_ptr<PaymentRuleRegistry> make_registry() {
    auto registry = std::make_shared<PaymentRuleRegistry>();
    EXPECT_TRUE(cuecut::engine::register_actor_payment_rules(*registry).ok());
    EXPECT_TRUE(cuecut::engine::register_actor_hold_rules(*registry).ok());
    return registry;
}

PaymentConfig load(const std::string& text) {
    const auto config = make_registry()->load_config(Json::parse(text));
    EXPECT_TRUE(config.ok()) << config.status().to_string() << " in " << text;
    return config.value();
}

std::string flat_json(std::int64_t day_rate) {
    return R"({"type":"flat_daily","currency":"USD","day_rate":)" + std::to_string(day_rate) + "}";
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

std::string hold_json(bool paid, std::int64_t rate) {
    return R"({"type":"actor_hold","currency":"USD","paid":)" +
           std::string(paid ? "true" : "false") + R"(,"hold_day_rate":)" + std::to_string(rate) +
           "}";
}

std::string tiered_hold_json(std::int64_t rate, int threshold_days, std::int64_t tier_rate) {
    return R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":)" +
           std::to_string(rate) + R"(,"threshold_days":)" + std::to_string(threshold_days) +
           R"(,"threshold_day_rate":)" + std::to_string(tier_rate) + "}";
}

// Five actors; a world uses the first `actor_count` of them.
//   ANN flat 60000 (or `ann_day_rate`), hold 10000, pickup 4000+2000, terms 4000 at 150, releasable
//   BOB hourly 5000 min call 8 h, hold 7500, no terms (the hourly rule pays overtime), kept
//   CAL flat 50000, hold unpaid, terms 6000 at 150, kept
//   DAN hourly_overtime 4500 min 6 h threshold 8 h 150 percent, tiered hold, no terms, kept
//   EVE flat 45000, hold 6000, pickup 1500+500, release from 2 days, terms 3000 at 200, releasable
ActorPricing pricing_of(int actor, std::int64_t ann_day_rate) {
    switch (actor) {
        case kAnn:
            return ActorPricing{ActorIdx{kAnn},
                                load(flat_json(ann_day_rate)),
                                load(hold_json(true, 10000)),
                                usd_money(4000),
                                usd_money(2000),
                                1,
                                OvertimeRate{usd_money(4000), 150}};
        case kBob:
            return ActorPricing{ActorIdx{kBob},
                                load(hourly_json(5000, 8)),
                                load(hold_json(true, 7500)),
                                usd_money(0),
                                usd_money(0),
                                1,
                                std::nullopt};
        case kCal:
            return ActorPricing{ActorIdx{kCal},
                                load(flat_json(50000)),
                                load(hold_json(false, 0)),
                                usd_money(0),
                                usd_money(0),
                                1,
                                OvertimeRate{usd_money(6000), 150}};
        case 3:
            return ActorPricing{ActorIdx{3},
                                load(hourly_overtime_json(4500, 6, 8, 150)),
                                load(tiered_hold_json(8000, 2, 5000)),
                                usd_money(0),
                                usd_money(0),
                                1,
                                std::nullopt};
        default:
            return ActorPricing{ActorIdx{4},
                                load(flat_json(45000)),
                                load(hold_json(true, 6000)),
                                usd_money(1500),
                                usd_money(500),
                                2,
                                OvertimeRate{usd_money(3000), 200}};
    }
}

bool releasable(int actor) { return actor == kAnn || actor == 4; }

// ---- The world ---------------------------------------------------------------------------------

struct SceneSpec {
    int location;
    std::vector<int> actors;
    int duration = 60;
};

struct WorldOptions {
    int variant = 0;  // 0: main-like, 1: five actors and every soft kind, 2: sparse soft weights
    std::int32_t day_count = 10;
    bool island_connected = true;
    std::int64_t ann_day_rate = 60000;
    std::uint32_t seed = 1;
};

struct Placed {
    int day;
    int scene;
    int start;
    int end;
};

// Everything one evaluator borrows, kept at a stable address (the evaluator holds pointers).
struct World {
    ProblemInstance problem;
    CostProfile profile;
    ConstraintSet constraints;
    SoftWeights weights;
    PreferredDatesParams preferred;
    Schedule baseline;
    Schedule initial;
    SoftContext context;

    World(ProblemInstance p, CostProfile pr, SoftWeights w, PreferredDatesParams prefs,
          Schedule base, Schedule start)
        : problem(std::move(p)),
          profile(std::move(pr)),
          weights(w),
          preferred(std::move(prefs)),
          baseline(std::move(base)),
          initial(std::move(start)) {
        context.preferred_dates = &preferred;
        context.baseline = &baseline;
    }
};

ProductionCalendar make_calendar(Weekday day_zero) {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = day_zero;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        spec.weekly_hours.push_back(WeekdayHours{weekday, interval(480, 960)});
    }
    spec.overtime_limit_minutes = 120;
    return ProductionCalendar::create(std::move(spec)).value();
}

TravelMatrix make_travel(bool island_connected) {
    const auto leg = [](std::int32_t minutes) { return TravelLeg{minutes, Money::zero(usd())}; };
    TravelMatrix matrix = TravelMatrix::create(4, usd()).value();
    EXPECT_TRUE(matrix.set_symmetric(loc(kStudio), loc(kPark), leg(30)).ok());
    EXPECT_TRUE(matrix.set_symmetric(loc(kPark), loc(kDocks), leg(45)).ok());
    EXPECT_TRUE(matrix.set_symmetric(loc(kStudio), loc(kDocks), leg(120)).ok());
    if (island_connected) {
        EXPECT_TRUE(matrix.set_symmetric(loc(kIsland), loc(kStudio), leg(90)).ok());
        EXPECT_TRUE(matrix.set_symmetric(loc(kIsland), loc(kPark), leg(100)).ok());
        EXPECT_TRUE(matrix.set_symmetric(loc(kIsland), loc(kDocks), leg(60)).ok());
    }
    return matrix;
}

ProblemInstance make_problem(const std::vector<SceneSpec>& specs, const WorldOptions& options,
                             int actor_count, Weekday day_zero) {
    std::vector<Scene> scenes;
    for (std::size_t i = 0; i < specs.size(); ++i) {
        Scene scene;
        scene.external_id = "S" + std::to_string(i);
        scene.location = loc(specs[i].location);
        scene.duration_minutes = specs[i].duration;
        for (const int actor : specs[i].actors) {
            scene.actors.emplace_back(actor);
        }
        scenes.push_back(std::move(scene));
    }
    const DayRange all = days_range(0, options.day_count);
    std::vector<Actor> actors;
    for (int a = 0; a < actor_count; ++a) {
        Actor::Spec spec;
        spec.external_id = "A" + std::to_string(a);
        spec.availability = {all};
        spec.drop_and_pickup.allowed = releasable(a);
        actors.push_back(Actor::create(std::move(spec)).value());
    }
    std::vector<Location> locations;
    for (const char* id : {"STUDIO", "PARK", "DOCKS", "ISLAND"}) {
        Location::Spec spec;
        spec.external_id = id;
        spec.availability = {all};
        locations.push_back(Location::create(std::move(spec)).value());
    }
    return ProblemInstance::create(
               ProblemInstance::Spec{std::move(scenes), std::move(actors), std::move(locations),
                                     make_calendar(day_zero), options.day_count})
        .value();
}

CostProfile make_profile(int actor_count, const WorldOptions& options) {
    std::vector<ActorPricing> actors;
    for (int a = 0; a < actor_count; ++a) {
        actors.push_back(pricing_of(a, options.ann_day_rate));
    }
    std::vector<LocationFee> fees;
    const std::array<std::int64_t, 4> amounts{5000, 3200, 2000, 1000};
    for (int l = 0; l < 4; ++l) {
        fees.push_back(LocationFee{loc(l), usd_money(amounts[static_cast<std::size_t>(l)])});
    }
    return CostProfile::create(CostProfile::Spec{usd(), make_registry(), std::move(actors),
                                                 std::move(fees),
                                                 make_travel(options.island_connected),
                                                 CompanyMoveRates{usd_money(1200), usd_money(500)}})
        .value();
}

Schedule schedule_of(const ProblemInstance& problem, std::initializer_list<Placed> placed) {
    Schedule schedule = Schedule::create(problem.day_count(), problem.scene_count()).value();
    for (const Placed& p : placed) {
        const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{p.day}).size());
        const Status status = schedule.add_scene(DayIdx{p.day}, position,
                                                 Slot{SceneIdx{p.scene}, p.start, p.end, false});
        EXPECT_TRUE(status.ok()) << status.to_string();
    }
    return schedule;
}

// A complete random schedule: every scene on a random working day, slots laid out one after the
// other from 08:00 (at most six a day, nothing after 17:30), so the day is within the overtime
// limit and the schedule prices.
Schedule random_schedule(const ProblemInstance& problem, std::mt19937& rng) {
    const std::int32_t day_count = problem.day_count();
    Schedule schedule = Schedule::create(day_count, problem.scene_count()).value();
    std::vector<int> cursor(static_cast<std::size_t>(day_count), 480);
    std::vector<int> used(static_cast<std::size_t>(day_count), 0);
    const auto fits = [&](int day, int duration) {
        const auto d = static_cast<std::size_t>(day);
        return problem.calendar().is_working_day(DayIdx{day}) && used[d] < 6 &&
               cursor[d] + duration <= 1050;
    };
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        const int duration = problem.scenes()[static_cast<std::size_t>(i)].duration_minutes;
        std::optional<int> chosen;
        for (int attempt = 0; attempt < 300 && !chosen; ++attempt) {
            const int day = static_cast<int>(rng() % static_cast<std::uint32_t>(day_count));
            if (fits(day, duration)) {
                chosen = day;
            }
        }
        for (int day = 0; day < day_count && !chosen; ++day) {
            if (fits(day, duration)) {
                chosen = day;
            }
        }
        EXPECT_TRUE(chosen.has_value()) << "no room for scene " << i;
        if (!chosen) {
            continue;
        }
        const auto d = static_cast<std::size_t>(*chosen);
        const Status status = schedule.add_scene(
            DayIdx{*chosen}, used[d], Slot{SceneIdx{i}, cursor[d], cursor[d] + duration, false});
        EXPECT_TRUE(status.ok()) << status.to_string();
        cursor[d] += duration;
        ++used[d];
    }
    return schedule;
}

SoftWeights weights_of(int variant) {
    switch (variant) {
        case 0:
            return builtin_profiles()[0].weights;  // Budget Saver: days 6, location 3, idle 6
        case 1:
            return SoftWeights{5, 4, 3, 7, 2};  // every kind
        default:
            return SoftWeights{0, 5, 0, 3, 0};  // location grouping and preferred dates only
    }
}

Weekday day_zero_of(int variant) {
    return variant == 0 ? Weekday::Monday : (variant == 1 ? Weekday::Wednesday : Weekday::Saturday);
}

std::unique_ptr<World> make_world(const std::vector<SceneSpec>& specs, const WorldOptions& options,
                                  std::optional<Schedule> initial = std::nullopt) {
    const int actor_count = options.variant == 0 ? 3 : 5;
    ProblemInstance problem =
        make_problem(specs, options, actor_count, day_zero_of(options.variant));
    std::mt19937 rng(options.seed);
    Schedule start = initial ? std::move(*initial) : random_schedule(problem, rng);
    Schedule baseline = random_schedule(problem, rng);
    PreferredDatesParams preferred;
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        if (rng() % 5 < 2) {
            const int from =
                static_cast<int>(rng() % static_cast<std::uint32_t>(options.day_count));
            const int length = 1 + static_cast<int>(rng() % 3);
            preferred.scenes.push_back(cuecut::engine::ScenePreferredDays{
                SceneIdx{i}, {days_range(from, std::min<int>(from + length, options.day_count))}});
        }
    }
    return std::make_unique<World>(std::move(problem), make_profile(actor_count, options),
                                   weights_of(options.variant), std::move(preferred),
                                   std::move(baseline), std::move(start));
}

std::vector<SceneSpec> random_scenes(int count, int actor_count, std::mt19937& rng) {
    constexpr std::array<int, 5> kDurations{60, 90, 120, 150, 180};
    std::vector<SceneSpec> specs;
    for (int i = 0; i < count; ++i) {
        SceneSpec spec;
        spec.location = static_cast<int>(rng() % 4);
        spec.duration = kDurations[rng() % kDurations.size()];
        const int cast = 1 + static_cast<int>(rng() % 3);
        for (int a = 0; a < actor_count && static_cast<int>(spec.actors.size()) < cast; ++a) {
            if (rng() % 2 == 0) {
                spec.actors.push_back(a);
            }
        }
        specs.push_back(std::move(spec));
    }
    return specs;
}

// The main scenario of cost_evaluator_test.cpp.
std::unique_ptr<World> main_world() {
    WorldOptions options;
    options.island_connected = false;  // as there: nobody can get to or from ISLAND
    const std::vector<SceneSpec> specs = {{kStudio, {kAnn, kBob}},
                                          {kPark, {kAnn, kBob}},
                                          {kPark, {kCal}},
                                          {kDocks, {kCal}},
                                          {kStudio, {kAnn, kBob}}};
    ProblemInstance problem = make_problem(specs, options, 3, Weekday::Monday);
    // Durations as the main scenario lays them out: S0 120, S1 120, S2 300, S3 270, S4 120.
    Schedule schedule = schedule_of(problem, {{0, 0, 480, 600},
                                              {0, 1, 600, 720},
                                              {1, 2, 480, 780},
                                              {1, 3, 780, 1050},
                                              {2, 4, 480, 600}});
    Schedule baseline = schedule;
    return std::make_unique<World>(std::move(problem), make_profile(3, options), weights_of(0),
                                   PreferredDatesParams{}, std::move(baseline),
                                   std::move(schedule));
}

DeltaEvaluator make_evaluator(const World& w) {
    Result<DeltaEvaluator> created = DeltaEvaluator::create(w.problem, w.constraints, w.profile,
                                                            w.weights, w.context, w.initial);
    EXPECT_TRUE(created.ok()) << created.status().to_string();
    return std::move(created).value();
}

// ---- Full pricing: the oracle ------------------------------------------------------------------

struct Full {
    ScheduleCost cost;
    SoftScore soft;
};

Result<Full> full_of(const World& w, const Schedule& schedule) {
    Result<ScheduleCost> priced = cost(w.problem, w.constraints, schedule, w.profile);
    if (!priced.ok()) {
        return priced.status();
    }
    Result<SoftScore> scored = score_soft(w.weights, schedule, w.problem, w.context);
    if (!scored.ok()) {
        return scored.status();
    }
    return Full{std::move(priced).value(), std::move(scored).value()};
}

std::int64_t component_of(const Full& full, CostComponent component) {
    return full.cost.monetary.total_for(component).value().minor_units();
}

std::int64_t total_of(const Full& full) { return full.cost.monetary.total().value().minor_units(); }

struct Tally {
    int priced = 0;
    int errors = 0;
    int money_changed = 0;
    int soft_changed = 0;
    int committed = 0;
};

// Prices `move` with the evaluator and with two full evaluations; every difference is a failure.
// The evaluator must be unchanged afterwards. Returns the delta when the move was priced.
std::optional<Delta> check_move(DeltaEvaluator& ev, const World& w, const Move& move, Tally& tally,
                                const std::string& label) {
    const DeltaEvaluator snapshot = ev;
    Schedule after = ev.schedule();
    const Result<Move> applied = apply_move(after, move);
    Result<Delta> got = ev.evaluate(move);
    EXPECT_TRUE(ev == snapshot) << label << ": evaluate changed the evaluator";

    if (!applied.ok()) {
        EXPECT_FALSE(got.ok()) << label;
        if (!got.ok()) {
            EXPECT_EQ(got.status().code(), applied.status().code()) << label;
        }
        ++tally.errors;
        return std::nullopt;
    }
    const Result<Full> before_full = full_of(w, ev.schedule());
    EXPECT_TRUE(before_full.ok()) << label << ": " << before_full.status().to_string();
    const Result<Full> after_full = full_of(w, after);
    if (!before_full.ok()) {
        return std::nullopt;
    }
    if (!after_full.ok()) {
        EXPECT_FALSE(got.ok()) << label << ": cost refuses the moved schedule, evaluate priced it";
        if (!got.ok()) {
            EXPECT_EQ(got.status().code(), after_full.status().code())
                << label << ": " << got.status().to_string();
        }
        ++tally.errors;
        return std::nullopt;
    }
    EXPECT_TRUE(got.ok()) << label << ": " << got.status().to_string();
    if (!got.ok()) {
        return std::nullopt;
    }
    const Delta& delta = got.value();
    const Full& b = before_full.value();
    const Full& a = after_full.value();

    bool money_changed = false;
    for (const CostComponent component : kCostComponents) {
        const std::int64_t expected = component_of(a, component) - component_of(b, component);
        EXPECT_EQ(delta.of(component).minor_units(), expected)
            << label << ": component " << static_cast<int>(component);
        money_changed = money_changed || expected != 0;
    }
    EXPECT_EQ(delta.total.minor_units(), total_of(a) - total_of(b)) << label << ": total";

    EXPECT_EQ(delta.soft.lines.size(), a.soft.lines.size()) << label;
    EXPECT_EQ(a.soft.lines.size(), b.soft.lines.size()) << label;
    bool soft_changed = false;
    for (std::size_t i = 0; i < delta.soft.lines.size() && i < a.soft.lines.size(); ++i) {
        const auto& line = delta.soft.lines[i];
        EXPECT_EQ(line.kind, a.soft.lines[i].kind) << label;
        EXPECT_EQ(line.weight, a.soft.lines[i].weight) << label;
        EXPECT_EQ(line.raw_delta, a.soft.lines[i].raw - b.soft.lines[i].raw)
            << label << ": raw " << static_cast<int>(line.kind);
        EXPECT_EQ(line.weighted_delta, a.soft.lines[i].weighted - b.soft.lines[i].weighted)
            << label << ": weighted " << static_cast<int>(line.kind);
        soft_changed = soft_changed || line.raw_delta != 0;
    }
    EXPECT_EQ(delta.soft.total.points, a.soft.total.points - b.soft.total.points)
        << label << ": soft total";

    ++tally.priced;
    tally.money_changed += money_changed ? 1 : 0;
    tally.soft_changed += soft_changed ? 1 : 0;
    return std::move(got).value();
}

// The evaluator's totals and caches equal a full evaluation of its own schedule.
void expect_matches_full(const DeltaEvaluator& ev, const World& w, const std::string& label) {
    const Result<Full> full = full_of(w, ev.schedule());
    ASSERT_TRUE(full.ok()) << label << ": " << full.status().to_string();
    for (const CostComponent component : kCostComponents) {
        EXPECT_EQ(ev.total_of(component).minor_units(), component_of(full.value(), component))
            << label << ": component " << static_cast<int>(component);
    }
    EXPECT_EQ(ev.total().minor_units(), total_of(full.value())) << label;
    EXPECT_EQ(ev.penalty().points, full.value().soft.total.points) << label;
    for (const auto& line : full.value().soft.lines) {
        EXPECT_EQ(ev.raw_points(line.kind), line.raw)
            << label << ": " << static_cast<int>(line.kind);
    }
    const Status consistent = ev.check_consistency();
    EXPECT_TRUE(consistent.ok()) << label << ": " << consistent.to_string();
}

// A random move on the evaluator's current schedule. Legal or not.
Move random_move(const Schedule& schedule, std::mt19937& rng) {
    const auto scenes = static_cast<std::uint32_t>(schedule.scene_count());
    const auto day_count = static_cast<std::uint32_t>(schedule.day_count());
    if (rng() % 10 < 6) {
        const SceneIdx scene{static_cast<std::int32_t>(rng() % scenes)};
        const DayIdx to_day{static_cast<std::int32_t>(rng() % day_count)};
        auto slots = static_cast<std::int32_t>(schedule.slots_of(to_day).size());
        if (schedule.day_of(scene) == to_day) {
            --slots;  // positions count the day without the scene
        }
        return Relocate{scene, to_day,
                        static_cast<std::int32_t>(rng() % static_cast<std::uint32_t>(slots + 1))};
    }
    const auto a = static_cast<std::int32_t>(rng() % scenes);
    auto b = static_cast<std::int32_t>(rng() % scenes);
    if (b == a) {
        b = static_cast<std::int32_t>((static_cast<std::uint32_t>(a) + 1) % scenes);
    }
    return Swap{SceneIdx{a}, SceneIdx{b}};
}

struct Config {
    const char* name;
    WorldOptions options;
    int scenes;
};

std::vector<Config> configs() {
    std::vector<Config> result;
    result.push_back(
        {"variant 0: 3 actors, Budget Saver, 10 scenes, 12 days", {0, 12, true, 60000, 11}, 10});
    result.push_back(
        {"variant 1: 5 actors, every soft kind, 18 scenes, 21 days", {1, 21, true, 60000, 22}, 18});
    result.push_back(
        {"variant 2: 5 actors, sparse weights, 30 scenes, 35 days", {2, 35, true, 60000, 33}, 30});
    return result;
}

std::unique_ptr<World> world_of(const Config& config) {
    std::mt19937 rng(config.options.seed * 7919U);
    const int actor_count = config.options.variant == 0 ? 3 : 5;
    return make_world(random_scenes(config.scenes, actor_count, rng), config.options);
}

}  // namespace

// ---- Hand-worked cases on the main scenario ----------------------------------------------------

TEST(DeltaEvaluator, StartsFromTheFullCostOfTheMainScenario) {
    // Components worked out in cost_evaluator_test.cpp: 250000 + 7500 + 6000 + 18400 + 2500 +
    // 13500.
    const auto world = main_world();
    const DeltaEvaluator ev = make_evaluator(*world);
    EXPECT_EQ(ev.total_of(CostComponent::ActorWorking).minor_units(), 250000);
    EXPECT_EQ(ev.total_of(CostComponent::ActorHold).minor_units(), 7500);
    EXPECT_EQ(ev.total_of(CostComponent::ActorPickupFee).minor_units(), 6000);
    EXPECT_EQ(ev.total_of(CostComponent::Location).minor_units(), 18400);
    EXPECT_EQ(ev.total_of(CostComponent::CompanyMove).minor_units(), 2500);
    EXPECT_EQ(ev.total_of(CostComponent::Overtime).minor_units(), 13500);
    EXPECT_EQ(ev.total().minor_units(), 297900);
    // Budget Saver: shooting days 3 (days 0, 1, 2); location grouping: STUDIO on days 0 and 2 = 1
    // extra, PARK on days 0 and 1 = 1 extra, DOCKS 0 = 2; idle gaps: no actor waits = 0.
    EXPECT_EQ(ev.raw_points(SoftKind::ShootingDays), 3);
    EXPECT_EQ(ev.raw_points(SoftKind::LocationGrouping), 2);
    EXPECT_EQ(ev.raw_points(SoftKind::ActorIdleGaps), 0);
    // Weighted 3*6 + 2*3 + 0*6 = 24.
    EXPECT_EQ(ev.penalty().points, 24);
    EXPECT_TRUE(ev.check_consistency().ok());
}

TEST(DeltaEvaluator, ReloactingToAnotherEmptyDayChangesNothing) {
    // S4 (STUDIO, ANN and BOB, [480,600)) goes from day 2 to day 3 (Thursday), where nothing is.
    // Day 2 held one STUDIO call and day 3 holds the same one:
    //   working: ANN 60000 + BOB 40000 on one day either way             0
    //   hold/pickup: the gap days between worked days are the same (day 1 is the only shooting day
    //     between day 0 and the new last day, as before)                  0
    //   location: STUDIO 5000 leaves day 2 and arrives on day 3           0
    //   company move: one scene on the day, no move either way            0
    //   overtime: 120 minutes on call, none                               0
    // Soft: shooting days 3 -> 3, STUDIO still on two days, nobody waits.
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const Result<Delta> delta = ev.evaluate(Relocate{SceneIdx{4}, DayIdx{3}, 0});
    ASSERT_TRUE(delta.ok()) << delta.status().to_string();
    for (const CostComponent component : kCostComponents) {
        EXPECT_EQ(delta.value().of(component).minor_units(), 0) << static_cast<int>(component);
    }
    EXPECT_EQ(delta.value().total.minor_units(), 0);
    ASSERT_EQ(delta.value().soft.lines.size(), 3U);
    for (const auto& line : delta.value().soft.lines) {
        EXPECT_EQ(line.raw_delta, 0) << static_cast<int>(line.kind);
    }
    EXPECT_EQ(delta.value().soft.total.points, 0);
}

TEST(DeltaEvaluator, ReloactingOntoAShootingDayClosesAGap) {
    // S4 (ANN and BOB, [480,600)) goes from day 2 to day 1, last in the day (position 2).
    // Before: ANN and BOB work days 0 and 2, with day 1 (a shooting day) between them.
    // After:  ANN and BOB work days 0 and 1, with no day between.
    //   ActorWorking: ANN 60000 a day, two days either way; BOB's day 1 call is 120 minutes,
    //     billed at the 480-minute minimum = 40000, as day 2 was.                      0
    //   ActorHold:    BOB's gap of one day (7500) is gone                              -7500
    //   ActorPickupFee: ANN's released gap (4000 + 2000) is gone                       -6000
    //   Location:     day 2 loses STUDIO (-5000), day 1 gains STUDIO (+5000)           0
    //   Overtime:     CAL's day 1 is unchanged [480,1050) = 90 over, ANN and BOB are
    //     on call 120 minutes: nothing else                                            0
    //   CompanyMove:  day 1 gets a third scene in the order PARK, DOCKS, STUDIO: not
    //     derived by hand here (the order inside a day is the cost model's rule); it is
    //     compared with a full pricing below.
    // Soft (Budget Saver 6/3/6): shooting days 3 -> 2 = -1 point, weighted -6;
    //   STUDIO is on days 0 and 1 now (1 extra), PARK on days 0 and 1 (1 extra): 2 -> 2 = 0;
    //   nobody waits between two calls on one day: 0. Total -6.
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const Move move = Relocate{SceneIdx{4}, DayIdx{1}, 2};
    const Result<Delta> delta = ev.evaluate(move);
    ASSERT_TRUE(delta.ok()) << delta.status().to_string();
    EXPECT_EQ(delta.value().of(CostComponent::ActorWorking).minor_units(), 0);
    EXPECT_EQ(delta.value().of(CostComponent::ActorHold).minor_units(), -7500);
    EXPECT_EQ(delta.value().of(CostComponent::ActorPickupFee).minor_units(), -6000);
    EXPECT_EQ(delta.value().of(CostComponent::Location).minor_units(), 0);
    EXPECT_EQ(delta.value().of(CostComponent::Overtime).minor_units(), 0);
    ASSERT_EQ(delta.value().soft.lines.size(), 3U);
    EXPECT_EQ(delta.value().soft.lines[0].kind, SoftKind::ShootingDays);
    EXPECT_EQ(delta.value().soft.lines[0].raw_delta, -1);
    EXPECT_EQ(delta.value().soft.lines[0].weighted_delta, -6);
    EXPECT_EQ(delta.value().soft.lines[1].raw_delta, 0);
    EXPECT_EQ(delta.value().soft.lines[2].raw_delta, 0);
    EXPECT_EQ(delta.value().soft.total.points, -6);
    Tally tally;
    EXPECT_TRUE(check_move(ev, *world, move, tally, "close a gap").has_value());
}

TEST(DeltaEvaluator, LowersTheLocationGroupingWhenALocationLosesADay) {
    // S2 (PARK, CAL, [480,780)) goes from day 1 to day 0, last in the day (position 2). PARK was
    // used on days 0 (S1) and 1 (S2): 1 extra day. Now PARK is used on day 0 only: 0 extra.
    // STUDIO stays on days 0 and 2 (1 extra) and DOCKS on day 1 (0): raw 2 -> 1, delta -1,
    // weighted -3. Day 1 keeps S3, so the shooting days stay 3 (delta 0); CAL waits for nobody.
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const Move move = Relocate{SceneIdx{2}, DayIdx{0}, 2};
    const Result<Delta> delta = ev.evaluate(move);
    ASSERT_TRUE(delta.ok()) << delta.status().to_string();
    ASSERT_EQ(delta.value().soft.lines.size(), 3U);
    EXPECT_EQ(delta.value().soft.lines[0].raw_delta, 0);
    EXPECT_EQ(delta.value().soft.lines[1].kind, SoftKind::LocationGrouping);
    EXPECT_EQ(delta.value().soft.lines[1].raw_delta, -1);
    EXPECT_EQ(delta.value().soft.lines[1].weighted_delta, -3);
    Tally tally;
    EXPECT_TRUE(check_move(ev, *world, move, tally, "location loses a day").has_value());
}

TEST(DeltaEvaluator, CommitAppliesTheMoveAndUndoPutsEverythingBack) {
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const DeltaEvaluator original = ev;
    const std::uint64_t original_hash = ev.schedule().hash();

    const Move move = Relocate{SceneIdx{4}, DayIdx{1}, 2};
    const Result<Delta> evaluated = ev.evaluate(move);
    ASSERT_TRUE(evaluated.ok());
    const Result<Delta> committed = ev.commit(move);
    ASSERT_TRUE(committed.ok());
    EXPECT_TRUE(committed.value() == evaluated.value());
    EXPECT_EQ(ev.undo_depth(), 1U);
    EXPECT_EQ(ev.schedule().day_of(SceneIdx{4}), std::optional<DayIdx>{DayIdx{1}});
    // 297900 - 7500 - 6000 plus the company-move delta of the third scene on day 1.
    EXPECT_EQ(ev.total().minor_units(), 297900 + committed.value().total.minor_units());
    EXPECT_EQ(ev.total_of(CostComponent::ActorHold).minor_units(), 0);
    EXPECT_EQ(ev.total_of(CostComponent::ActorPickupFee).minor_units(), 0);
    expect_matches_full(ev, *world, "after commit");

    ASSERT_TRUE(ev.undo().ok());
    EXPECT_EQ(ev.undo_depth(), 0U);
    EXPECT_TRUE(ev == original);
    EXPECT_EQ(ev.schedule().hash(), original_hash);
    EXPECT_EQ(ev.total().minor_units(), 297900);
    expect_matches_full(ev, *world, "after undo");
}

TEST(DeltaEvaluator, UndoWithNothingToUndoIsNotFound) {
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const Status status = ev.undo();
    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::NotFound);
}

TEST(DeltaEvaluator, PricesMovesThatEmptyOrFillADayAndSwapsOnOneDayOrTwo) {
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    Tally tally;
    const std::vector<std::pair<std::string, Move>> moves = {
        {"empties day 2", Relocate{SceneIdx{4}, DayIdx{1}, 0}},
        {"fills the unused day 4", Relocate{SceneIdx{0}, DayIdx{4}, 0}},
        {"empties day 2 and fills day 4", Relocate{SceneIdx{4}, DayIdx{4}, 0}},
        {"moves a scene to the place it has", Relocate{SceneIdx{1}, DayIdx{0}, 1}},
        {"swaps two scenes of one day", Swap{SceneIdx{0}, SceneIdx{1}}},
        {"swaps two scenes of two days", Swap{SceneIdx{0}, SceneIdx{4}}},
        {"swaps the scenes of two actors' days", Swap{SceneIdx{2}, SceneIdx{1}}},
    };
    for (const auto& [label, move] : moves) {
        EXPECT_TRUE(check_move(ev, *world, move, tally, label).has_value()) << label;
    }
    EXPECT_EQ(tally.errors, 0);
}

TEST(DeltaEvaluator, StillPricesAMoveThatBreaksTimeOrderOrOverlaps) {
    // S2 (CAL, [480,780)) goes to the front of day 0, where S0 is at [480,600): the slots overlap.
    // Legality is the validator's question, not this one (schedule_move.hpp): the move is priced.
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    Tally tally;
    EXPECT_TRUE(
        check_move(ev, *world, Relocate{SceneIdx{2}, DayIdx{0}, 0}, tally, "overlap").has_value());
    EXPECT_EQ(tally.priced, 1);
}

// ---- Errors ------------------------------------------------------------------------------------

TEST(DeltaEvaluator, ReturnsTheCodesOfApplyMoveForBadMovesAndChangesNothing) {
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const DeltaEvaluator snapshot = ev;
    const std::vector<Move> bad = {
        Relocate{SceneIdx{0}, DayIdx{10}, 0},  // day past the horizon
        Relocate{SceneIdx{0}, DayIdx{-1}, 0},  // negative day
        Relocate{SceneIdx{0}, DayIdx{1}, 99},  // position past the end
        Relocate{SceneIdx{0}, DayIdx{1}, -1},  // negative position
        Relocate{SceneIdx{5}, DayIdx{1}, 0},   // scene outside the universe
        Relocate{SceneIdx{-1}, DayIdx{1}, 0},  // invalid scene
        Swap{SceneIdx{0}, SceneIdx{0}},        // a scene with itself
        Swap{SceneIdx{0}, SceneIdx{9}},        // second scene outside the universe
    };
    for (std::size_t i = 0; i < bad.size(); ++i) {
        Schedule copy = ev.schedule();
        const Result<Move> applied = apply_move(copy, bad[i]);
        ASSERT_FALSE(applied.ok()) << i;
        const Result<Delta> evaluated = ev.evaluate(bad[i]);
        ASSERT_FALSE(evaluated.ok()) << i;
        EXPECT_EQ(evaluated.status().code(), applied.status().code()) << i;
        const Result<Delta> committed = ev.commit(bad[i]);
        ASSERT_FALSE(committed.ok()) << i;
        EXPECT_EQ(committed.status().code(), applied.status().code()) << i;
        EXPECT_TRUE(ev == snapshot) << i;
    }
    EXPECT_EQ(ev.undo_depth(), 0U);
}

TEST(DeltaEvaluator, RefusesAMoveOntoADayTheCalendarDoesNotWork) {
    // Day 5 is a Saturday: cost() refuses a scene on it (ConstraintViolation), so evaluate does
    // too, and nothing changes. A hard limit of the calendar is never priced away (ADR 0016).
    const auto world = main_world();
    DeltaEvaluator ev = make_evaluator(*world);
    const DeltaEvaluator snapshot = ev;
    const Move move = Relocate{SceneIdx{4}, DayIdx{5}, 0};
    Schedule after = ev.schedule();
    ASSERT_TRUE(apply_move(after, move).ok());
    const Result<ScheduleCost> full =
        cost(world->problem, world->constraints, after, world->profile);
    ASSERT_FALSE(full.ok());
    EXPECT_EQ(full.status().code(), StatusCode::ConstraintViolation);

    const Result<Delta> evaluated = ev.evaluate(move);
    ASSERT_FALSE(evaluated.ok());
    EXPECT_EQ(evaluated.status().code(), StatusCode::ConstraintViolation);
    EXPECT_FALSE(ev.commit(move).ok());
    EXPECT_TRUE(ev == snapshot);
}

TEST(DeltaEvaluator, ReturnsNotFoundForACompanyMoveWithNoRoute) {
    // ISLAND has no route to STUDIO. S0 (STUDIO) is alone on day 0 and S1 (ISLAND) alone on day 1.
    // Putting S1 on day 0 needs a company move STUDIO -> ISLAND: cost() says NotFound, so does
    // evaluate.
    WorldOptions options;
    options.island_connected = false;
    ProblemInstance problem =
        make_problem({{kStudio, {kAnn}}, {kIsland, {kBob}}}, options, 3, Weekday::Monday);
    Schedule schedule = schedule_of(problem, {{0, 0, 480, 540}, {1, 1, 480, 540}});
    Schedule baseline = schedule;
    World world(std::move(problem), make_profile(3, options), weights_of(0), PreferredDatesParams{},
                std::move(baseline), std::move(schedule));
    DeltaEvaluator ev = make_evaluator(world);
    const DeltaEvaluator snapshot = ev;
    const Move move = Relocate{SceneIdx{1}, DayIdx{0}, 1};
    Schedule after = ev.schedule();
    ASSERT_TRUE(apply_move(after, move).ok());
    const Result<ScheduleCost> full = cost(world.problem, world.constraints, after, world.profile);
    ASSERT_FALSE(full.ok());
    EXPECT_EQ(full.status().code(), StatusCode::NotFound);
    const Result<Delta> evaluated = ev.evaluate(move);
    ASSERT_FALSE(evaluated.ok());
    EXPECT_EQ(evaluated.status().code(), StatusCode::NotFound);
    EXPECT_TRUE(ev == snapshot);
}

TEST(DeltaEvaluator, ReturnsInvalidArgumentWhenAnAmountWouldOverflowAndChangesNothing) {
    // ANN's day rate is 6 * 10^18. Both scenes on day 0: one paid day, 6 * 10^18 + fees fits in
    // int64 (max 9.22 * 10^18). Moving S1 to day 1 makes two paid days, 1.2 * 10^19: no longer
    // fits. cost() says InvalidArgument; evaluate must say the same and never wrap.
    WorldOptions options;
    options.ann_day_rate = 6'000'000'000'000'000'000;
    ProblemInstance problem =
        make_problem({{kStudio, {kAnn}}, {kStudio, {kAnn}}}, options, 3, Weekday::Monday);
    Schedule schedule = schedule_of(problem, {{0, 0, 480, 540}, {0, 1, 540, 600}});
    Schedule baseline = schedule;
    World world(std::move(problem), make_profile(3, options), weights_of(0), PreferredDatesParams{},
                std::move(baseline), std::move(schedule));
    DeltaEvaluator ev = make_evaluator(world);
    const DeltaEvaluator snapshot = ev;
    const Move move = Relocate{SceneIdx{1}, DayIdx{1}, 0};
    Schedule after = ev.schedule();
    ASSERT_TRUE(apply_move(after, move).ok());
    const Result<ScheduleCost> full = cost(world.problem, world.constraints, after, world.profile);
    ASSERT_FALSE(full.ok());
    EXPECT_EQ(full.status().code(), StatusCode::InvalidArgument);
    const Result<Delta> evaluated = ev.evaluate(move);
    ASSERT_FALSE(evaluated.ok());
    EXPECT_EQ(evaluated.status().code(), StatusCode::InvalidArgument);
    EXPECT_FALSE(ev.commit(move).ok());
    EXPECT_TRUE(ev == snapshot);
    EXPECT_TRUE(ev.check_consistency().ok());
}

TEST(DeltaEvaluator, CreateReturnsTheErrorsOfCostForAnUnusableSchedule) {
    const auto world = main_world();
    // An incomplete schedule: S4 is not placed.
    Schedule incomplete = world->initial;
    ASSERT_TRUE(incomplete.remove_scene(SceneIdx{4}).ok());
    const Result<DeltaEvaluator> missing =
        DeltaEvaluator::create(world->problem, world->constraints, world->profile, world->weights,
                               world->context, incomplete);
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.status().code(), StatusCode::ConstraintViolation);

    // A schedule over another number of days is not this instance's.
    const Schedule other =
        Schedule::create(world->problem.day_count() + 1, world->problem.scene_count()).value();
    const Result<DeltaEvaluator> wrong = DeltaEvaluator::create(
        world->problem, world->constraints, world->profile, world->weights, world->context, other);
    ASSERT_FALSE(wrong.ok());
    const Result<ScheduleCost> full =
        cost(world->problem, world->constraints, other, world->profile);
    ASSERT_FALSE(full.ok());
    EXPECT_EQ(wrong.status().code(), full.status().code());
}

// ---- The oracle --------------------------------------------------------------------------------

TEST(DeltaEvaluator, DeltaEqualsFullCostAfterMinusBeforeOnSeededRandomMoves) {
    // 3 instances x 2000 moves = 6000 random moves, legal or not. About half are committed so the
    // walk visits many different states; every move is compared with two full evaluations.
    constexpr int kMovesPerInstance = 2000;
    Tally total;
    for (const Config& config : configs()) {
        const auto world = world_of(config);
        DeltaEvaluator ev = make_evaluator(*world);
        std::mt19937 rng(config.options.seed);
        Tally tally;
        for (int i = 0; i < kMovesPerInstance; ++i) {
            const Move move = random_move(ev.schedule(), rng);
            const std::string label = std::string(config.name) + ", move " + std::to_string(i);
            const std::optional<Delta> delta = check_move(ev, *world, move, tally, label);
            if (delta.has_value() && rng() % 2 == 0) {
                const Result<Delta> committed = ev.commit(move);
                ASSERT_TRUE(committed.ok()) << label << ": " << committed.status().to_string();
                EXPECT_TRUE(committed.value() == *delta)
                    << label << ": commit differs from evaluate";
                ++tally.committed;
                if (tally.committed % 25 == 0) {
                    expect_matches_full(ev, *world, label);
                }
            }
        }
        expect_matches_full(ev, *world, std::string(config.name) + ", end");
        // The comparison is not vacuous: many moves are priced (the rest are refused by cost() too:
        // a weekend, or one actor on two overlapping calls), many change money and many soft.
        EXPECT_GT(tally.priced, kMovesPerInstance * 2 / 5) << config.name;
        EXPECT_GT(tally.money_changed, kMovesPerInstance / 4) << config.name;
        EXPECT_GT(tally.soft_changed, kMovesPerInstance / 8) << config.name;
        EXPECT_GT(tally.committed, kMovesPerInstance / 5) << config.name;
        total.priced += tally.priced;
        total.errors += tally.errors;
    }
    EXPECT_GE(total.priced + total.errors, 5000);
}

TEST(DeltaEvaluator, OnlyKindsWithAWeightHaveASoftLine) {
    // Variant 2 weighs LocationGrouping and PreferredDates only: two lines, in SoftKind order.
    Config config = configs()[2];
    const auto world = world_of(config);
    DeltaEvaluator ev = make_evaluator(*world);
    std::mt19937 rng(5);
    const Result<Delta> delta = ev.evaluate(random_move(ev.schedule(), rng));
    ASSERT_TRUE(delta.ok());
    ASSERT_EQ(delta.value().soft.lines.size(), 2U);
    EXPECT_EQ(delta.value().soft.lines[0].kind, SoftKind::LocationGrouping);
    EXPECT_EQ(delta.value().soft.lines[1].kind, SoftKind::PreferredDates);
    EXPECT_EQ(ev.raw_points(SoftKind::ShootingDays), 0);
    EXPECT_EQ(ev.raw_points(SoftKind::ActorIdleGaps), 0);
    EXPECT_EQ(ev.raw_points(SoftKind::ScheduleDisruption), 0);
}

// ---- Undo --------------------------------------------------------------------------------------

TEST(DeltaEvaluator, UndoingARandomWalkRestoresEveryIntermediateStateExactly) {
    for (const Config& config : configs()) {
        const auto world = world_of(config);
        DeltaEvaluator ev = make_evaluator(*world);
        const DeltaEvaluator initial = ev;
        std::mt19937 rng(config.options.seed + 100);
        std::vector<DeltaEvaluator> saved;  // the evaluator before each commit
        for (int attempt = 0; attempt < 5000 && saved.size() < 50; ++attempt) {
            saved.push_back(ev);
            if (!ev.commit(random_move(ev.schedule(), rng)).ok()) {
                saved.pop_back();
                continue;
            }
            const Status consistent = ev.check_consistency();
            ASSERT_TRUE(consistent.ok()) << config.name << ": " << consistent.to_string();
        }
        ASSERT_EQ(saved.size(), 50U) << config.name;
        ASSERT_EQ(ev.undo_depth(), 50U);
        for (std::size_t k = saved.size(); k-- > 0;) {
            ASSERT_TRUE(ev.undo().ok()) << config.name << " step " << k;
            ASSERT_TRUE(ev == saved[k])
                << config.name << ": state differs after undoing step " << k;
            ASSERT_TRUE(ev.check_consistency().ok()) << config.name << " step " << k;
        }
        EXPECT_TRUE(ev == initial) << config.name;
        EXPECT_EQ(ev.undo_depth(), 0U);
        expect_matches_full(ev, *world, std::string(config.name) + ", fully unwound");
    }
}

TEST(DeltaEvaluator, CommitThenUndoIsTheIdentityForAThousandMoves) {
    const Config config = configs()[1];
    const auto world = world_of(config);
    DeltaEvaluator ev = make_evaluator(*world);
    std::mt19937 rng(77);
    int undone = 0;
    for (int i = 0; i < 1000; ++i) {
        const DeltaEvaluator before = ev;
        const Move move = random_move(ev.schedule(), rng);
        if (!ev.commit(move).ok()) {
            ASSERT_TRUE(ev == before) << "a failed commit changed the evaluator, move " << i;
            continue;
        }
        ASSERT_TRUE(ev.undo().ok()) << i;
        ASSERT_TRUE(ev == before) << "commit then undo is not the identity, move " << i;
        ++undone;
        // Walk on every fifth move so the starting states differ.
        if (i % 5 == 0) {
            ASSERT_TRUE(ev.commit(move).ok());
        }
    }
    EXPECT_GT(undone, 400);
    expect_matches_full(ev, *world, "after the walk");
}

TEST(DeltaEvaluator, CopiesAreIndependent) {
    const auto world = main_world();
    DeltaEvaluator a = make_evaluator(*world);
    DeltaEvaluator b = a;
    ASSERT_TRUE(a.commit(Relocate{SceneIdx{4}, DayIdx{1}, 2}).ok());
    EXPECT_FALSE(a == b);
    EXPECT_EQ(b.undo_depth(), 0U);
    EXPECT_EQ(b.total().minor_units(), 297900);
    ASSERT_TRUE(a.undo().ok());
    EXPECT_TRUE(a == b);
}
