#include <benchmark/benchmark.h>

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
#include "cuecut/engine/delta_evaluator.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/location_fees.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/schedule_move.hpp"
#include "cuecut/engine/soft_profiles.hpp"
#include "cuecut/engine/travel_matrix.hpp"

// Delta evaluation against full recomputation (M5, docs/specs/delta-evaluation.md).
//
// One instance: 100 scenes, 5 actors, 4 locations, 60 days, every soft kind weighted. The same
// fixed list of random Relocate and Swap moves is priced by both ways, always from the SAME
// starting schedule (nothing is committed in the first two benchmarks), so the two do exactly the
// same work per move from one iteration to the next:
//   BM_DeltaEvaluate    DeltaEvaluator::evaluate(move)
//   BM_FullRecompute    copy the schedule, apply_move, cost() and score_soft() of the result, and
//                       the same two on the schedule before (the delta of a full recomputation is
//                       after minus before)
//   BM_FullRecomputeAfterOnly   the same without pricing the schedule before: the cost of one full
//                       evaluation plus the copy, the most favourable reading for the full way
//   BM_DeltaCommitUndo  commit(move) then undo(): what an optimizer that accepts a move pays
// Inputs use fixed seeds (ADR 0004). Moves that cost() refuses (weekend, overlapping calls of one
// actor) are left out of the list, so every benchmarked move is priced.
namespace {

using Json = nlohmann::json;
using namespace cuecut::engine;

constexpr std::int32_t kScenes = 100;
constexpr std::int32_t kDays = 60;
constexpr std::size_t kMoves = 512;
constexpr std::uint32_t kSeed = 20240607;

Currency usd() { return Currency::create("USD").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }
LocationIdx loc(int index) { return LocationIdx{index}; }
Interval interval(int a, int b) { return Interval::create(Minute{a}, Minute{b}).value(); }
DayRange days_range(int a, int b) { return DayRange::create(DayIdx{a}, DayIdx{b}).value(); }

std::shared_ptr<PaymentRuleRegistry> make_registry() {
    auto registry = std::make_shared<PaymentRuleRegistry>();
    (void)register_actor_payment_rules(*registry);
    (void)register_actor_hold_rules(*registry);
    return registry;
}

PaymentConfig load(const std::string& text) {
    return make_registry()->load_config(Json::parse(text)).value();
}

std::string flat(std::int64_t rate) {
    return R"({"type":"flat_daily","currency":"USD","day_rate":)" + std::to_string(rate) + "}";
}
std::string hold(bool paid, std::int64_t rate) {
    return R"({"type":"actor_hold","currency":"USD","paid":)" +
           std::string(paid ? "true" : "false") + R"(,"hold_day_rate":)" + std::to_string(rate) +
           "}";
}

// ANN, EVE: flat day rate, paid hold, may be released, overtime terms.  BOB: hourly.  CAL: flat,
// unpaid hold, terms.  DAN: hourly_overtime and a tiered hold.
std::vector<ActorPricing> pricing() {
    return {
        ActorPricing{ActorIdx{0}, load(flat(60000)), load(hold(true, 10000)), usd_money(4000),
                     usd_money(2000), 1, OvertimeRate{usd_money(4000), 150}},
        ActorPricing{
            ActorIdx{1},
            load(R"({"type":"hourly","currency":"USD","hourly_rate":5000,"min_call_hours":8})"),
            load(hold(true, 7500)), usd_money(0), usd_money(0), 1, std::nullopt},
        ActorPricing{ActorIdx{2}, load(flat(50000)), load(hold(false, 0)), usd_money(0),
                     usd_money(0), 1, OvertimeRate{usd_money(6000), 150}},
        ActorPricing{
            ActorIdx{3},
            load(
                R"({"type":"hourly_overtime","currency":"USD","hourly_rate":4500,"min_call_hours":6,"overtime_threshold_hours":8,"overtime_multiplier_percent":150})"),
            load(
                R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":8000,"threshold_days":2,"threshold_day_rate":5000})"),
            usd_money(0), usd_money(0), 1, std::nullopt},
        ActorPricing{ActorIdx{4}, load(flat(45000)), load(hold(true, 6000)), usd_money(1500),
                     usd_money(500), 2, OvertimeRate{usd_money(3000), 200}},
    };
}

struct Fixture {
    ProblemInstance problem;
    CostProfile profile;
    ConstraintSet constraints;
    SoftWeights weights;
    PreferredDatesParams preferred;
    Schedule baseline;
    Schedule initial;
    SoftContext context;
    std::vector<Move> moves;

    Fixture(ProblemInstance p, CostProfile pr, PreferredDatesParams prefs, Schedule base,
            Schedule start)
        : problem(std::move(p)),
          profile(std::move(pr)),
          weights(SoftWeights{5, 4, 3, 7, 2}),
          preferred(std::move(prefs)),
          baseline(std::move(base)),
          initial(std::move(start)) {
        context.preferred_dates = &preferred;
        context.baseline = &baseline;
    }
};

Schedule random_schedule(const ProblemInstance& problem, std::mt19937& rng) {
    Schedule schedule = Schedule::create(problem.day_count(), problem.scene_count()).value();
    std::vector<int> cursor(kDays, 480);
    std::vector<int> used(kDays, 0);
    for (std::int32_t i = 0; i < problem.scene_count(); ++i) {
        const int duration = problem.scenes()[static_cast<std::size_t>(i)].duration_minutes;
        for (int attempt = 0; attempt < 10000; ++attempt) {
            const int day = static_cast<int>(rng() % kDays);
            const auto d = static_cast<std::size_t>(day);
            if (!problem.calendar().is_working_day(DayIdx{day}) || used[d] >= 6 ||
                cursor[d] + duration > 1050) {
                continue;
            }
            (void)schedule.add_scene(DayIdx{day}, used[d],
                                     Slot{SceneIdx{i}, cursor[d], cursor[d] + duration, false});
            cursor[d] += duration;
            ++used[d];
            break;
        }
    }
    return schedule;
}

Move random_move(const Schedule& schedule, std::mt19937& rng) {
    const auto scenes = static_cast<std::uint32_t>(schedule.scene_count());
    if (rng() % 10 < 6) {
        const SceneIdx scene{static_cast<std::int32_t>(rng() % scenes)};
        const DayIdx to_day{static_cast<std::int32_t>(rng() % kDays)};
        auto slots = static_cast<std::int32_t>(schedule.slots_of(to_day).size());
        if (schedule.day_of(scene) == to_day) {
            --slots;
        }
        return Relocate{scene, to_day,
                        static_cast<std::int32_t>(rng() % static_cast<std::uint32_t>(slots + 1))};
    }
    const auto a = static_cast<std::int32_t>(rng() % scenes);
    auto b = static_cast<std::int32_t>(rng() % scenes);
    if (b == a) {
        b = (a + 1) % static_cast<std::int32_t>(scenes);
    }
    return Swap{SceneIdx{a}, SceneIdx{b}};
}

std::unique_ptr<Fixture> make_fixture() {
    std::mt19937 rng(kSeed);
    std::vector<Scene> scenes;
    constexpr std::array<int, 5> kDurations{60, 90, 120, 150, 180};
    for (std::int32_t i = 0; i < kScenes; ++i) {
        Scene scene;
        scene.external_id = "S" + std::to_string(i);
        scene.location = loc(static_cast<int>(rng() % 4));
        scene.duration_minutes = kDurations[rng() % kDurations.size()];
        const int cast = 1 + static_cast<int>(rng() % 3);
        for (int a = 0; a < 5 && static_cast<int>(scene.actors.size()) < cast; ++a) {
            if (rng() % 2 == 0) {
                scene.actors.emplace_back(a);
            }
        }
        scenes.push_back(std::move(scene));
    }
    const DayRange all = days_range(0, kDays);
    std::vector<Actor> actors;
    for (int a = 0; a < 5; ++a) {
        Actor::Spec spec;
        spec.external_id = "A" + std::to_string(a);
        spec.availability = {all};
        spec.drop_and_pickup.allowed = a == 0 || a == 4;
        actors.push_back(Actor::create(std::move(spec)).value());
    }
    std::vector<Location> locations;
    for (const char* id : {"STUDIO", "PARK", "DOCKS", "ISLAND"}) {
        Location::Spec spec;
        spec.external_id = id;
        spec.availability = {all};
        locations.push_back(Location::create(std::move(spec)).value());
    }
    ProductionCalendar::Spec cal;
    cal.day_zero_weekday = Weekday::Monday;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        cal.weekly_hours.push_back(WeekdayHours{weekday, interval(480, 960)});
    }
    cal.overtime_limit_minutes = 120;
    ProblemInstance problem =
        ProblemInstance::create(
            ProblemInstance::Spec{std::move(scenes), std::move(actors), std::move(locations),
                                  ProductionCalendar::create(std::move(cal)).value(), kDays})
            .value();

    TravelMatrix travel = TravelMatrix::create(4, usd()).value();
    const auto leg = [](std::int32_t m) { return TravelLeg{m, Money::zero(usd())}; };
    (void)travel.set_symmetric(loc(0), loc(1), leg(30));
    (void)travel.set_symmetric(loc(1), loc(2), leg(45));
    (void)travel.set_symmetric(loc(0), loc(2), leg(120));
    (void)travel.set_symmetric(loc(3), loc(0), leg(90));
    (void)travel.set_symmetric(loc(3), loc(1), leg(100));
    (void)travel.set_symmetric(loc(3), loc(2), leg(60));
    std::vector<LocationFee> fees{
        LocationFee{loc(0), usd_money(5000)}, LocationFee{loc(1), usd_money(3200)},
        LocationFee{loc(2), usd_money(2000)}, LocationFee{loc(3), usd_money(1000)}};
    CostProfile profile =
        CostProfile::create(CostProfile::Spec{usd(), make_registry(), pricing(), std::move(fees),
                                              std::move(travel),
                                              CompanyMoveRates{usd_money(1200), usd_money(500)}})
            .value();

    Schedule start = random_schedule(problem, rng);
    Schedule baseline = random_schedule(problem, rng);
    PreferredDatesParams preferred;
    for (std::int32_t i = 0; i < kScenes; ++i) {
        if (rng() % 5 < 2) {
            const int from = static_cast<int>(rng() % kDays);
            preferred.scenes.push_back(ScenePreferredDays{
                SceneIdx{i}, {days_range(from, std::min<int>(from + 2, kDays))}});
        }
    }
    auto fixture =
        std::make_unique<Fixture>(std::move(problem), std::move(profile), std::move(preferred),
                                  std::move(baseline), std::move(start));
    // Keep only moves cost() prices, so every benchmarked move does real work.
    while (fixture->moves.size() < kMoves) {
        const Move move = random_move(fixture->initial, rng);
        Schedule after = fixture->initial;
        if (!apply_move(after, move).ok() ||
            !cost(fixture->problem, fixture->constraints, after, fixture->profile).ok()) {
            continue;
        }
        fixture->moves.push_back(move);
    }
    return fixture;
}

const Fixture& fixture() {
    static const std::unique_ptr<Fixture> instance = make_fixture();
    return *instance;
}

DeltaEvaluator make_evaluator(const Fixture& f) {
    return DeltaEvaluator::create(f.problem, f.constraints, f.profile, f.weights, f.context,
                                  f.initial)
        .value();
}

}  // namespace

static void BM_DeltaEvaluate(benchmark::State& state) {
    const Fixture& f = fixture();
    DeltaEvaluator ev = make_evaluator(f);
    std::size_t i = 0;
    for (auto _ : state) {
        Result<Delta> delta = ev.evaluate(f.moves[i]);
        benchmark::DoNotOptimize(delta);
        i = (i + 1) % f.moves.size();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_DeltaEvaluate);

static void BM_FullRecompute(benchmark::State& state) {
    const Fixture& f = fixture();
    std::size_t i = 0;
    for (auto _ : state) {
        Result<ScheduleCost> before = cost(f.problem, f.constraints, f.initial, f.profile);
        Result<SoftScore> soft_before = score_soft(f.weights, f.initial, f.problem, f.context);
        Schedule after = f.initial;
        (void)apply_move(after, f.moves[i]);
        Result<ScheduleCost> priced = cost(f.problem, f.constraints, after, f.profile);
        Result<SoftScore> soft = score_soft(f.weights, after, f.problem, f.context);
        benchmark::DoNotOptimize(before);
        benchmark::DoNotOptimize(soft_before);
        benchmark::DoNotOptimize(priced);
        benchmark::DoNotOptimize(soft);
        i = (i + 1) % f.moves.size();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_FullRecompute);

static void BM_FullRecomputeAfterOnly(benchmark::State& state) {
    const Fixture& f = fixture();
    std::size_t i = 0;
    for (auto _ : state) {
        Schedule after = f.initial;
        (void)apply_move(after, f.moves[i]);
        Result<ScheduleCost> priced = cost(f.problem, f.constraints, after, f.profile);
        Result<SoftScore> soft = score_soft(f.weights, after, f.problem, f.context);
        benchmark::DoNotOptimize(priced);
        benchmark::DoNotOptimize(soft);
        i = (i + 1) % f.moves.size();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_FullRecomputeAfterOnly);

static void BM_DeltaCommitUndo(benchmark::State& state) {
    const Fixture& f = fixture();
    DeltaEvaluator ev = make_evaluator(f);
    std::size_t i = 0;
    for (auto _ : state) {
        Result<Delta> delta = ev.commit(f.moves[i]);
        benchmark::DoNotOptimize(delta);
        (void)ev.undo();
        i = (i + 1) % f.moves.size();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_DeltaCommitUndo);
