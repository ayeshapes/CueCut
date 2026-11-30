#include "cuecut/engine/actor_payment_rules.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"

// M4-04: the actor working-day payment rules. Every expected number below is worked out by hand in
// the comment beside it (minor units, minutes). None is copied from the program's output.
//
// Conventions in the comments:
//   $50.00 an hour is 5000 minor units; a minute is 1/60 of an hour;
//   pay for m minutes at rate r = r * m / 60, rounded half up to a whole minor unit;
//   overtime pay for m minutes at rate r and p percent = r * m * p / (60 * 100) = r * m * p / 6000.

using cuecut::engine::ActorDayScenes;
using cuecut::engine::ActorWork;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Interval;
using cuecut::engine::Minute;
using cuecut::engine::PaymentConfigErrorCode;
using cuecut::engine::PaymentConfigResult;
using cuecut::engine::PaymentRule;
using cuecut::engine::PaymentRuleRegistry;
using cuecut::engine::Result;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

using Json = nlohmann::json;
using Code = PaymentConfigErrorCode;

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

// ---- Helpers -------------------------------------------------------------------------------

struct Span {
    int start;  // minutes since midnight
    int end;    // minutes since midnight, exclusive
};

Interval interval(Span span) {
    return Interval::create(Minute{span.start}, Minute{span.end}).value();
}

// One worked day with the scenes the actor shoots on it.
ActorDayScenes scenes_on(int day, std::initializer_list<Span> spans) {
    ActorDayScenes entry{DayIdx{day}, {}};
    for (const Span span : spans) {
        entry.scenes.push_back(interval(span));
    }
    return entry;
}

// An actor who works exactly the given days, with the scene times of each.
ActorWork work_of(std::initializer_list<ActorDayScenes> days) {
    ActorWork work{"sam", {}, {}, {}};
    for (const ActorDayScenes& entry : days) {
        work.days_worked.push_back(entry.day);
        work.scene_times.push_back(entry);
    }
    return work;
}

// An actor who works the given days and for whom no scene times are known.
ActorWork days_only(std::initializer_list<int> days, std::initializer_list<int> held = {}) {
    ActorWork work{"sam", {}, {}, {}};
    for (const int day : days) {
        work.days_worked.push_back(DayIdx{day});
    }
    for (const int day : held) {
        work.days_held.push_back(DayIdx{day});
    }
    return work;
}

PaymentRuleRegistry make_registry() {
    PaymentRuleRegistry registry;
    EXPECT_TRUE(cuecut::engine::register_actor_payment_rules(registry).ok());
    return registry;
}

// Loads `text` through the registry and prices `work` with it.
Result<CostBreakdown> price(const PaymentRuleRegistry& registry, const std::string& text,
                            const ActorWork& work) {
    const PaymentConfigResult config = registry.load_config(Json::parse(text));
    if (!config.ok()) {
        ADD_FAILURE() << text << "\n  " << config.error().message;
        return config.status();
    }
    return registry.cost(config.value(), work);
}

// The error code a config is refused with, and the field it names.
void expect_config_error(const std::string& text, Code code, const char* field) {
    const PaymentConfigResult result = make_registry().load_config(Json::parse(text));
    ASSERT_FALSE(result.ok()) << text;
    EXPECT_EQ(result.error().code, code) << text << "\n  " << result.error().message;
    EXPECT_EQ(result.error().field, field) << text;
}

void expect_line(const CostBreakdown& breakdown, std::size_t index, CostComponent component,
                 int first_day, std::int64_t minor_units) {
    ASSERT_LT(index, breakdown.lines().size());
    const auto& line = breakdown.lines()[index];
    EXPECT_EQ(line.component(), component) << "line " << index;
    EXPECT_EQ(line.resource_id(), "sam") << "line " << index;
    EXPECT_EQ(line.days(), DayRange::create(DayIdx{first_day}, DayIdx{first_day + 1}).value())
        << "line " << index;
    EXPECT_EQ(line.amount().minor_units(), minor_units) << "line " << index;
}

std::int64_t total_of(const Result<CostBreakdown>& priced) {
    EXPECT_TRUE(priced.ok()) << priced.status().to_string();
    return priced.value().total().value().minor_units();
}

StatusCode code_of(const Result<CostBreakdown>& priced) { return priced.status().code(); }

// $500.00 a day.
constexpr const char* kFlat = R"({"type":"flat_daily","currency":"USD","day_rate":50000})";
// $50.00 an hour, 8 hour minimum call.
constexpr const char* kHourly =
    R"({"type":"hourly","currency":"USD","hourly_rate":5000,"min_call_hours":8})";
// $50.00 an hour, 8 hour minimum call, time and a half (150) after 8 hours.
constexpr const char* kOvertime =
    R"({"type":"hourly_overtime","currency":"USD","hourly_rate":5000,"min_call_hours":8,
        "overtime_threshold_hours":8,"overtime_multiplier_percent":150})";

std::string overtime_config(const std::string& rate, int min_call, int threshold, int percent) {
    return R"({"type":"hourly_overtime","currency":"USD","hourly_rate":)" + rate +
           R"(,"min_call_hours":)" + std::to_string(min_call) + R"(,"overtime_threshold_hours":)" +
           std::to_string(threshold) + R"(,"overtime_multiplier_percent":)" +
           std::to_string(percent) + "}";
}

std::string hourly_config(const std::string& rate, int min_call) {
    return R"({"type":"hourly","currency":"USD","hourly_rate":)" + rate + R"(,"min_call_hours":)" +
           std::to_string(min_call) + "}";
}

}  // namespace

// ---- Registration --------------------------------------------------------------------------

TEST(ActorPaymentRules, RegistersThreeRulesThroughTheRegistry) {
    PaymentRuleRegistry registry;
    ASSERT_TRUE(cuecut::engine::register_actor_payment_rules(registry).ok());
    // Byte order: "flat_daily" < "hourly" < "hourly_overtime" ("hourly" is a prefix of the last).
    const std::vector<std::string> expected{"flat_daily", "hourly", "hourly_overtime"};
    EXPECT_EQ(registry.types(), expected);
    EXPECT_EQ(registry.size(), 3U);
    for (const std::string& type : expected) {
        const PaymentRule* rule = registry.find(type);
        ASSERT_NE(rule, nullptr) << type;
        EXPECT_EQ(rule->type(), type);
    }
}

TEST(ActorPaymentRules, TypeNamesAreTheDocumentedConstants) {
    EXPECT_EQ(cuecut::engine::kFlatDailyType, "flat_daily");
    EXPECT_EQ(cuecut::engine::kHourlyType, "hourly");
    EXPECT_EQ(cuecut::engine::kHourlyOvertimeType, "hourly_overtime");
}

TEST(ActorPaymentRules, RegisteringTwiceIsAlreadyExistsAndChangesNothing) {
    PaymentRuleRegistry registry = make_registry();
    const PaymentRule* before = registry.find("hourly");
    const Status again = cuecut::engine::register_actor_payment_rules(registry);
    EXPECT_EQ(again.code(), StatusCode::AlreadyExists);
    EXPECT_EQ(registry.size(), 3U);
    EXPECT_EQ(registry.find("hourly"), before);
}

TEST(ActorPaymentRules, ATakenTypeRegistersNoneOfTheThree) {
    // A registry that already has an "hourly" rule (any rule) takes none of the three: all or
    // nothing, so a half-registered set can never be priced with by mistake.
    class OtherHourly final : public PaymentRule {
    public:
        OtherHourly() : PaymentRule("hourly") {}

    private:
        std::optional<cuecut::engine::PaymentConfigError> check_config(
            const Json&) const noexcept override {
            return std::nullopt;
        }
        Result<CostBreakdown> price(const cuecut::engine::PaymentConfig& config,
                                    const ActorWork&) const noexcept override {
            return CostBreakdown{config.currency()};
        }
    };

    PaymentRuleRegistry registry;
    ASSERT_TRUE(registry.add(std::make_unique<OtherHourly>()).ok());
    EXPECT_EQ(cuecut::engine::register_actor_payment_rules(registry).code(),
              StatusCode::AlreadyExists);
    EXPECT_EQ(registry.size(), 1U);
    EXPECT_EQ(registry.find("flat_daily"), nullptr);
    EXPECT_EQ(registry.find("hourly_overtime"), nullptr);
}

TEST(ActorPaymentRules, AnEmptyRegistryKnowsNoneOfThem) {
    const PaymentRuleRegistry empty;
    const PaymentConfigResult result = empty.load_config(Json::parse(kFlat));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, Code::UnknownType);
}

TEST(ActorPaymentRules, SameInputGivesTheSameLinesEveryTime) {
    const PaymentRuleRegistry registry = make_registry();
    const ActorWork work = work_of({scenes_on(0, {{540, 1140}}), scenes_on(2, {{540, 1020}})});
    const Result<CostBreakdown> first = price(registry, kOvertime, work);
    const Result<CostBreakdown> second = price(registry, kOvertime, work);
    ASSERT_TRUE(first.ok());
    ASSERT_TRUE(second.ok());
    EXPECT_EQ(first.value().lines(), second.value().lines());
}

// ---- Flat daily rate -----------------------------------------------------------------------

TEST(FlatDailyRule, PaysTheDayRateForAWorkedDay) {
    const PaymentRuleRegistry registry = make_registry();
    // One day, one 9 hour scene (09:00 to 18:00): 1 day * 50000 = 50000. The hours do not matter.
    const Result<CostBreakdown> priced =
        price(registry, kFlat, work_of({scenes_on(3, {{540, 1080}})}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    ASSERT_EQ(priced.value().lines().size(), 1U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 3, 50000);
    EXPECT_EQ(priced.value().total().value().minor_units(), 50000);
}

TEST(FlatDailyRule, PaysTheSameForAShortDayAndForALongDay) {
    const PaymentRuleRegistry registry = make_registry();
    // 1 minute [0, 1) and the whole day [0, 1440): both are one worked day, 1 * 50000 = 50000.
    EXPECT_EQ(total_of(price(registry, kFlat, work_of({scenes_on(0, {{0, 1}})}))), 50000);
    EXPECT_EQ(total_of(price(registry, kFlat, work_of({scenes_on(0, {{0, 1440}})}))), 50000);
}

TEST(FlatDailyRule, PaysOneLinePerWorkedDay) {
    const PaymentRuleRegistry registry = make_registry();
    // Days 0, 1 and 5: 3 days * 50000 = 150000, as three lines of 50000.
    const Result<CostBreakdown> priced = price(registry, kFlat, days_only({0, 1, 5}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    ASSERT_EQ(priced.value().lines().size(), 3U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 50000);
    expect_line(priced.value(), 1, CostComponent::ActorWorking, 1, 50000);
    expect_line(priced.value(), 2, CostComponent::ActorWorking, 5, 50000);
    EXPECT_EQ(priced.value().total().value().minor_units(), 150000);
    EXPECT_EQ(priced.value().total_for_resource("sam").value().minor_units(), 150000);
}

TEST(FlatDailyRule, NeedsNoSceneTimes) {
    // Scene times are optional for a flat rate: the day alone is paid.
    const PaymentRuleRegistry registry = make_registry();
    EXPECT_EQ(total_of(price(registry, kFlat, days_only({7}))), 50000);
}

TEST(FlatDailyRule, DoesNotPayHeldDays) {
    // Hold pay is not a working-day rule: day 2 is held and adds nothing. 2 worked * 50000.
    const PaymentRuleRegistry registry = make_registry();
    const Result<CostBreakdown> priced = price(registry, kFlat, days_only({1, 3}, {2}));
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().lines().size(), 2U);
    EXPECT_EQ(priced.value().total().value().minor_units(), 100000);
}

TEST(FlatDailyRule, ZeroScenesCostNothing) {
    const PaymentRuleRegistry registry = make_registry();
    const Result<CostBreakdown> priced = price(registry, kFlat, days_only({}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(priced.value().total().value().minor_units(), 0);  // 0 days * 50000
}

TEST(FlatDailyRule, AZeroRateCostsNothing) {
    const PaymentRuleRegistry registry = make_registry();
    EXPECT_EQ(total_of(price(registry, R"({"type":"flat_daily","currency":"USD","day_rate":0})",
                             days_only({0, 1}))),
              0);  // 2 days * 0
}

TEST(FlatDailyRule, IsInTheCurrencyOfTheConfig) {
    const PaymentRuleRegistry registry = make_registry();
    const Result<CostBreakdown> priced = price(
        registry, R"({"type":"flat_daily","currency":"JPY","day_rate":15000})", days_only({0, 1}));
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().currency(), Currency::create("JPY").value());
    EXPECT_EQ(priced.value().total().value().minor_units(), 30000);  // 2 * 15000
}

TEST(FlatDailyRule, TheLargestRateIsFineForOneDayAndTheTotalOfTwoOverflows) {
    const PaymentRuleRegistry registry = make_registry();
    const std::string max_rate =
        R"({"type":"flat_daily","currency":"USD","day_rate":9223372036854775807})";
    EXPECT_EQ(total_of(price(registry, max_rate, days_only({0}))), kMax);  // 1 * (2^63 - 1)
    // Each day is one line of 2^63 - 1, which is a valid amount, so pricing succeeds. Their sum,
    // 2 * (2^63 - 1), does not fit in 64 bits: the breakdown reports it as an error when it is
    // totalled (money.hpp), it never wraps.
    const Result<CostBreakdown> two = price(registry, max_rate, days_only({0, 1}));
    ASSERT_TRUE(two.ok());
    EXPECT_EQ(two.value().lines().size(), 2U);
    EXPECT_EQ(two.value().total().status().code(), StatusCode::InvalidArgument);
}

TEST(FlatDailyRule, TheLargestDayIndexHasNoOneDayRangeAndIsRefused) {
    const PaymentRuleRegistry registry = make_registry();
    // Day 2^31 - 2 is the last day with a range [d, d + 1) that can be written; 2^31 - 1 is not.
    const Result<CostBreakdown> last = price(registry, kFlat, days_only({2147483646}));
    ASSERT_TRUE(last.ok()) << last.status().to_string();
    EXPECT_EQ(last.value().lines()[0].days(),
              DayRange::create(DayIdx{2147483646}, DayIdx{2147483647}).value());
    EXPECT_EQ(code_of(price(registry, kFlat, days_only({2147483647}))),
              StatusCode::InvalidArgument);
}

TEST(FlatDailyRule, RefusesABadConfigWithTheRightCode) {
    expect_config_error(R"({"type":"flat_daily","currency":"USD"})", Code::MissingField,
                        "day_rate");
    expect_config_error(R"({"type":"flat_daily","currency":"USD","day_rate":-1})",
                        Code::NegativeAmount, "day_rate");
    expect_config_error(R"({"type":"flat_daily","currency":"USD","day_rate":"500"})",
                        Code::WrongType, "day_rate");
    expect_config_error(R"({"type":"flat_daily","currency":"USD","day_rate":500.0})",
                        Code::WrongType, "day_rate");
    expect_config_error(R"({"type":"flat_daily","currency":"USD","day_rate":18446744073709551615})",
                        Code::InvalidValue, "day_rate");
    // The hourly fields belong to another rule: strict loading refuses them here.
    expect_config_error(R"({"type":"flat_daily","currency":"USD","day_rate":1,"hourly_rate":1})",
                        Code::UnknownField, "hourly_rate");
    expect_config_error(R"({"type":"flat_daily","currency":"usd","day_rate":1})",
                        Code::InvalidValue, "currency");
}

// ---- Hourly rate with a minimum call -------------------------------------------------------

TEST(HourlyRule, AnEightHourDayAtMinimumCallPaysEightHours) {
    const PaymentRuleRegistry registry = make_registry();
    // 09:00 to 17:00 = 1020 - 540 = 480 min = 8 h. Minimum call 8 h = 480 min, so 480 are billed.
    // 5000 * 480 / 60 = 2400000 / 60 = 40000 (8 h * $50.00 = $400.00).
    const Result<CostBreakdown> priced =
        price(registry, kHourly, work_of({scenes_on(0, {{540, 1020}})}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    ASSERT_EQ(priced.value().lines().size(), 1U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    EXPECT_EQ(priced.value().total().value().minor_units(), 40000);
}

TEST(HourlyRule, ADayShorterThanTheMinimumCallIsPaidTheMinimum) {
    const PaymentRuleRegistry registry = make_registry();
    // 09:00 to 14:00 = 840 - 540 = 300 min < 480: billed 480 min -> 5000 * 480 / 60 = 40000.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 840}})}))), 40000);
    // One minute [540, 541): still billed 480 min -> 40000.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 541}})}))), 40000);
}

TEST(HourlyRule, ADayLongerThanTheMinimumCallIsPaidForItsHours) {
    const PaymentRuleRegistry registry = make_registry();
    // 09:00 to 18:30 = 1110 - 540 = 570 min > 480. 5000 * 570 / 60 = 2850000 / 60 = 47500.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 1110}})}))), 47500);
}

TEST(HourlyRule, TheMinuteAfterTheMinimumCallIsPaidByTheMinute) {
    const PaymentRuleRegistry registry = make_registry();
    // 480 min exactly: 5000 * 480 / 60 = 40000.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{0, 480}})}))), 40000);
    // 479 min is below the minimum, billed 480: 40000.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{0, 479}})}))), 40000);
    // 481 min: 5000 * 481 / 60 = 2405000 / 60 = 40083.33.. -> 40083 (remainder 20, below 30).
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{0, 481}})}))), 40083);
}

TEST(HourlyRule, HoursRunFromTheFirstSceneStartToTheLastSceneEnd) {
    const PaymentRuleRegistry registry = make_registry();
    // Scenes 09:00-11:00 and 13:00-19:00: [540, 660) and [780, 1140). The actor is on call from
    // 540 to 1140 = 600 min = 10 h, lunch included. 5000 * 600 / 60 = 3000000 / 60 = 50000.
    // (Adding up only the scene lengths, 120 + 360 = 480 min, would give 40000; that is not the
    // rule.)
    EXPECT_EQ(
        total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 660}, {780, 1140}})}))),
        50000);
}

TEST(HourlyRule, ScenesThatTouchAreOneContinuousStretch) {
    const PaymentRuleRegistry registry = make_registry();
    // [540, 600) then [600, 1140): touching is allowed. 540 to 1140 = 600 min -> 50000.
    EXPECT_EQ(
        total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 600}, {600, 1140}})}))),
        50000);
}

TEST(HourlyRule, RoundsAnExactHalfUp) {
    const PaymentRuleRegistry registry = make_registry();
    // Rate 1001 ($10.01/h), no minimum call, 30 min: 1001 * 30 / 60 = 30030 / 60 = 500.5. A tie
    // rounds up: 501.
    EXPECT_EQ(
        total_of(price(registry, hourly_config("1001", 0), work_of({scenes_on(0, {{540, 570}})}))),
        501);
    // 90 min: 1001 * 90 / 60 = 90090 / 60 = 1501.5 -> 1502.
    EXPECT_EQ(
        total_of(price(registry, hourly_config("1001", 0), work_of({scenes_on(0, {{540, 630}})}))),
        1502);
}

TEST(HourlyRule, RoundsBelowHalfDownAndAboveHalfUp) {
    const PaymentRuleRegistry registry = make_registry();
    // Rate 1000, 2 min: 1000 * 2 / 60 = 2000 / 60 = 33.33.. -> 33 (remainder 20 of 60).
    EXPECT_EQ(
        total_of(price(registry, hourly_config("1000", 0), work_of({scenes_on(0, {{540, 542}})}))),
        33);
    // Rate 1000, 1 min: 1000 / 60 = 16.66.. -> 17 (remainder 40 of 60).
    EXPECT_EQ(
        total_of(price(registry, hourly_config("1000", 0), work_of({scenes_on(0, {{540, 541}})}))),
        17);
}

TEST(HourlyRule, RoundsEachDayOnItsOwnAndAddsTheRoundedDays) {
    const PaymentRuleRegistry registry = make_registry();
    // Rate 1000, no minimum, 2 min a day on two days. Each day: 2000 / 60 = 33.33 -> 33.
    // Total 33 + 33 = 66, not round(4000 / 60 = 66.67) = 67.
    const Result<CostBreakdown> priced =
        price(registry, hourly_config("1000", 0),
              work_of({scenes_on(0, {{540, 542}}), scenes_on(1, {{540, 542}})}));
    ASSERT_TRUE(priced.ok());
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 33);
    expect_line(priced.value(), 1, CostComponent::ActorWorking, 1, 33);
    EXPECT_EQ(priced.value().total().value().minor_units(), 66);
}

TEST(HourlyRule, AppliesTheMinimumCallToEachDay) {
    const PaymentRuleRegistry registry = make_registry();
    // Day 0: 300 min, billed 480 -> 40000. Day 2: 570 min -> 47500 (see above). Total 87500.
    const Result<CostBreakdown> priced = price(
        registry, kHourly, work_of({scenes_on(0, {{540, 840}}), scenes_on(2, {{540, 1110}})}));
    ASSERT_TRUE(priced.ok());
    ASSERT_EQ(priced.value().lines().size(), 2U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    expect_line(priced.value(), 1, CostComponent::ActorWorking, 2, 47500);
    EXPECT_EQ(priced.value().total().value().minor_units(), 87500);
}

TEST(HourlyRule, ZeroScenesCostNothingEvenWithAMinimumCall) {
    const PaymentRuleRegistry registry = make_registry();
    // No worked day, so no minimum call applies: 0.
    const Result<CostBreakdown> priced = price(registry, kHourly, days_only({}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(priced.value().total().value().minor_units(), 0);
}

TEST(HourlyRule, ADayWithoutSceneTimesIsRefused) {
    // Worked day 4 has no scene times: the hours are unknown, so this is not guessed.
    const PaymentRuleRegistry registry = make_registry();
    EXPECT_EQ(code_of(price(registry, kHourly, days_only({4}))), StatusCode::InvalidArgument);
    // Day 0 has times, day 1 does not.
    ActorWork partial = work_of({scenes_on(0, {{540, 1020}})});
    partial.days_worked.push_back(DayIdx{1});
    EXPECT_EQ(code_of(price(registry, kHourly, partial)), StatusCode::InvalidArgument);
}

TEST(HourlyRule, DoesNotPayHeldDays) {
    const PaymentRuleRegistry registry = make_registry();
    ActorWork work = work_of({scenes_on(0, {{540, 1020}}), scenes_on(2, {{540, 1020}})});
    work.days_held.push_back(DayIdx{1});
    // 2 worked days * 40000 = 80000; the held day adds nothing.
    EXPECT_EQ(total_of(price(registry, kHourly, work)), 80000);
}

TEST(HourlyRule, ADayFromMidnightToMidnightIsTwentyFourHours) {
    const PaymentRuleRegistry registry = make_registry();
    // [0, 1440) = 1440 min = 24 h. 5000 * 1440 / 60 = 7200000 / 60 = 120000.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{0, 1440}})}))), 120000);
}

TEST(HourlyRule, AMinimumCallOfZeroBillsOnlyTheHoursWorked) {
    const PaymentRuleRegistry registry = make_registry();
    // 60 min at $50.00/h = 5000 * 60 / 60 = 5000.
    EXPECT_EQ(
        total_of(price(registry, hourly_config("5000", 0), work_of({scenes_on(0, {{600, 660}})}))),
        5000);
}

TEST(HourlyRule, AMinimumCallOfTwentyFourHoursBillsTheWholeDay) {
    const PaymentRuleRegistry registry = make_registry();
    // One minute worked, minimum call 24 h = 1440 min: 5000 * 1440 / 60 = 120000.
    EXPECT_EQ(
        total_of(price(registry, hourly_config("5000", 24), work_of({scenes_on(0, {{600, 601}})}))),
        120000);
}

TEST(HourlyRule, TheLargestRateFitsForOneMinuteAndOverflowsForAnHour) {
    const PaymentRuleRegistry registry = make_registry();
    const std::string max_rate = hourly_config("9223372036854775807", 0);
    // One minute: (2^63 - 1) * 1 / 60 = 9223372036854775807 / 60. 60 * 153722867280912930 =
    // 9223372036854775800, remainder 7 (below 30), so it rounds down to 153722867280912930.
    EXPECT_EQ(total_of(price(registry, max_rate, work_of({scenes_on(0, {{0, 1}})}))),
              153722867280912930);
    // One hour: (2^63 - 1) * 60 does not fit in 64 bits.
    EXPECT_EQ(code_of(price(registry, max_rate, work_of({scenes_on(0, {{0, 60}})}))),
              StatusCode::InvalidArgument);
}

TEST(HourlyRule, RefusesABadConfigWithTheRightCode) {
    expect_config_error(R"({"type":"hourly","currency":"USD","min_call_hours":8})",
                        Code::MissingField, "hourly_rate");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":5000})",
                        Code::MissingField, "min_call_hours");
    expect_config_error(hourly_config("-1", 8), Code::NegativeAmount, "hourly_rate");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":"5000",
                            "min_call_hours":8})",
                        Code::WrongType, "hourly_rate");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":5000,
                            "min_call_hours":8.0})",
                        Code::WrongType, "min_call_hours");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":5000,
                            "min_call_hours":"8"})",
                        Code::WrongType, "min_call_hours");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":5000,
                            "min_call_hours":8,"overtime_threshold_hours":8})",
                        Code::UnknownField, "overtime_threshold_hours");
    expect_config_error(R"({"type":"hourly","currency":"USD","hourly_rate":5000,
                            "min_call_hours":9223372036854775808})",
                        Code::InvalidValue, "min_call_hours");
}

TEST(HourlyRule, TheMinimumCallMustBeBetweenZeroAndTwentyFourHours) {
    // A day has 24 hours, so a longer minimum call is not a call at all; a negative one is
    // nonsense.
    expect_config_error(hourly_config("5000", -1), Code::InvalidValue, "min_call_hours");
    expect_config_error(hourly_config("5000", 25), Code::InvalidValue, "min_call_hours");
    // The ends are fine.
    EXPECT_TRUE(make_registry().load_config(Json::parse(hourly_config("5000", 0))).ok());
    EXPECT_TRUE(make_registry().load_config(Json::parse(hourly_config("5000", 24))).ok());
}

// ---- Hourly rate with overtime -------------------------------------------------------------

TEST(HourlyOvertimeRule, ATenHourDayPaysTimeAndAHalfAfterEight) {
    const PaymentRuleRegistry registry = make_registry();
    // 09:00 to 19:00 = 1140 - 540 = 600 min = 10 h. Threshold 8 h = 480 min.
    //   straight: 480 min billed (the minimum call is also 480): 5000 * 480 / 60 = 40000
    //   overtime: 600 - 480 = 120 min at 150%: 5000 * 120 * 150 / 6000
    //             = 600000 * 150 / 6000 = 90000000 / 6000 = 15000   (2 h * $50.00 * 1.5 = $150.00)
    //   total:    40000 + 15000 = 55000
    const Result<CostBreakdown> priced =
        price(registry, kOvertime, work_of({scenes_on(0, {{540, 1140}})}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    ASSERT_EQ(priced.value().lines().size(), 2U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    expect_line(priced.value(), 1, CostComponent::Overtime, 0, 15000);
    EXPECT_EQ(priced.value().total().value().minor_units(), 55000);
    EXPECT_EQ(priced.value().total_for(CostComponent::ActorWorking).value().minor_units(), 40000);
    EXPECT_EQ(priced.value().total_for(CostComponent::Overtime).value().minor_units(), 15000);
    EXPECT_EQ(priced.value().total_for_resource("sam").value().minor_units(), 55000);
}

TEST(HourlyOvertimeRule, ADayExactlyAtTheThresholdHasNoOvertime) {
    const PaymentRuleRegistry registry = make_registry();
    // 09:00 to 17:00 = 480 min = the threshold. Overtime is only what is ABOVE it: 480 - 480 = 0.
    // straight 5000 * 480 / 60 = 40000; no Overtime line at all.
    const Result<CostBreakdown> priced =
        price(registry, kOvertime, work_of({scenes_on(0, {{540, 1020}})}));
    ASSERT_TRUE(priced.ok());
    ASSERT_EQ(priced.value().lines().size(), 1U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    EXPECT_EQ(priced.value().total_for(CostComponent::Overtime).value().minor_units(), 0);
    EXPECT_EQ(priced.value().total().value().minor_units(), 40000);
}

TEST(HourlyOvertimeRule, TheMinuteAfterTheThresholdIsTheFirstOvertime) {
    const PaymentRuleRegistry registry = make_registry();
    // 481 min: overtime 1 min at 150%: 5000 * 1 * 150 / 6000 = 750000 / 6000 = 125 (exact).
    // straight 40000, overtime 125, total 40125.
    const Result<CostBreakdown> priced =
        price(registry, kOvertime, work_of({scenes_on(0, {{0, 481}})}));
    ASSERT_TRUE(priced.ok());
    ASSERT_EQ(priced.value().lines().size(), 2U);
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    expect_line(priced.value(), 1, CostComponent::Overtime, 0, 125);
    EXPECT_EQ(priced.value().total().value().minor_units(), 40125);
    // One minute below the threshold: 479 min is under the minimum call too: billed 480, 40000.
    EXPECT_EQ(total_of(price(registry, kOvertime, work_of({scenes_on(0, {{0, 479}})}))), 40000);
}

TEST(HourlyOvertimeRule, ADayUnderTheMinimumCallIsPaidTheMinimumAndNoOvertime) {
    const PaymentRuleRegistry registry = make_registry();
    // 300 min < 480: straight billed 480 min -> 40000; overtime max(0, 300 - 480) = 0.
    const Result<CostBreakdown> priced =
        price(registry, kOvertime, work_of({scenes_on(0, {{540, 840}})}));
    ASSERT_TRUE(priced.ok());
    ASSERT_EQ(priced.value().lines().size(), 1U);
    EXPECT_EQ(priced.value().total().value().minor_units(), 40000);
}

TEST(HourlyOvertimeRule, AMinimumCallBelowTheThresholdAppliesToShortDays) {
    const PaymentRuleRegistry registry = make_registry();
    // Minimum call 4 h = 240 min, threshold 8 h = 480 min, rate 5000, 150%.
    const std::string config = overtime_config("5000", 4, 8, 150);
    // 180 min worked < 240: billed 240 min: 5000 * 240 / 60 = 1200000 / 60 = 20000. No overtime.
    EXPECT_EQ(total_of(price(registry, config, work_of({scenes_on(0, {{540, 720}})}))), 20000);
    // 360 min: between the minimum and the threshold: 5000 * 360 / 60 = 30000. No overtime.
    EXPECT_EQ(total_of(price(registry, config, work_of({scenes_on(0, {{540, 900}})}))), 30000);
    // 600 min: straight 480 -> 40000, overtime 120 -> 15000 (as the 10 hour day above): 55000.
    EXPECT_EQ(total_of(price(registry, config, work_of({scenes_on(0, {{540, 1140}})}))), 55000);
}

TEST(HourlyOvertimeRule, TheMultiplierIsAnIntegerPercentage) {
    const PaymentRuleRegistry registry = make_registry();
    const ActorWork ten_hours = work_of({scenes_on(0, {{540, 1140}})});  // 600 min, 120 over 480
    // 100% (straight time): 5000 * 120 * 100 / 6000 = 60000000 / 6000 = 10000. Total 50000.
    EXPECT_EQ(total_of(price(registry, overtime_config("5000", 8, 8, 100), ten_hours)), 50000);
    // 150%: 15000 (worked out above). Total 55000.
    EXPECT_EQ(total_of(price(registry, overtime_config("5000", 8, 8, 150), ten_hours)), 55000);
    // 200% (double time): 5000 * 120 * 200 / 6000 = 120000000 / 6000 = 20000. Total 60000.
    EXPECT_EQ(total_of(price(registry, overtime_config("5000", 8, 8, 200), ten_hours)), 60000);
    // 125%: 5000 * 120 * 125 / 6000 = 75000000 / 6000 = 12500. Total 52500.
    EXPECT_EQ(total_of(price(registry, overtime_config("5000", 8, 8, 125), ten_hours)), 52500);
}

TEST(HourlyOvertimeRule, RoundsTheOvertimeHalfUp) {
    const PaymentRuleRegistry registry = make_registry();
    // Rate 1001, no minimum call, threshold 8 h, 150%. 500 min worked = 480 + 20.
    //   straight: 1001 * 480 / 60 = 480480 / 60 = 8008 (exact)
    //   overtime: 1001 * 20 * 150 / 6000 = 3003000 / 6000 = 500.5, a tie, rounds up to 501
    //   total:    8008 + 501 = 8509
    const Result<CostBreakdown> priced =
        price(registry, overtime_config("1001", 0, 8, 150), work_of({scenes_on(0, {{0, 500}})}));
    ASSERT_TRUE(priced.ok());
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 8008);
    expect_line(priced.value(), 1, CostComponent::Overtime, 0, 501);
    EXPECT_EQ(priced.value().total().value().minor_units(), 8509);
}

TEST(HourlyOvertimeRule, RoundsOvertimeBelowHalfDown) {
    const PaymentRuleRegistry registry = make_registry();
    // Rate 1000, threshold 8 h = 480 min, no minimum call. Straight time for 480 min:
    // 1000 * 480 / 60 = 8000.
    // 482 min worked, 2 min over, at 133%: 1000 * 2 * 133 / 6000 = 266000 / 6000 = 44.33.. -> 44.
    EXPECT_EQ(total_of(price(registry, overtime_config("1000", 0, 8, 133),
                             work_of({scenes_on(0, {{0, 482}})}))),
              8000 + 44);
    // 481 min worked, 1 min over, at 190%: 1000 * 1 * 190 / 6000 = 190000 / 6000 = 31.66.. -> 32.
    EXPECT_EQ(total_of(price(registry, overtime_config("1000", 0, 8, 190),
                             work_of({scenes_on(0, {{0, 481}})}))),
              8000 + 32);
}

TEST(HourlyOvertimeRule, AppliesTheThresholdToEachDayOnItsOwn) {
    const PaymentRuleRegistry registry = make_registry();
    // Day 0 is 10 h: 55000 (40000 + 15000). Day 1 is 8 h: 40000. Day 2 is 6 h = 360 min: below
    // the minimum call, billed 480: 40000. Total 55000 + 40000 + 40000 = 135000.
    const Result<CostBreakdown> priced =
        price(registry, kOvertime,
              work_of({scenes_on(0, {{540, 1140}}), scenes_on(1, {{540, 1020}}),
                       scenes_on(2, {{540, 900}})}));
    ASSERT_TRUE(priced.ok());
    ASSERT_EQ(priced.value().lines().size(), 4U);  // day 0 has two lines, days 1 and 2 one each
    expect_line(priced.value(), 0, CostComponent::ActorWorking, 0, 40000);
    expect_line(priced.value(), 1, CostComponent::Overtime, 0, 15000);
    expect_line(priced.value(), 2, CostComponent::ActorWorking, 1, 40000);
    expect_line(priced.value(), 3, CostComponent::ActorWorking, 2, 40000);
    EXPECT_EQ(priced.value().total().value().minor_units(), 135000);
    EXPECT_EQ(priced.value().total_for(CostComponent::Overtime).value().minor_units(), 15000);
}

TEST(HourlyOvertimeRule, HoursRunFromTheFirstSceneStartToTheLastSceneEnd) {
    const PaymentRuleRegistry registry = make_registry();
    // Scenes [540, 660) and [780, 1140): on call 540 to 1140 = 600 min, as for the hourly rule,
    // so 120 min of overtime: 40000 + 15000 = 55000. (Scene lengths alone, 480 min, would give
    // no overtime.)
    EXPECT_EQ(
        total_of(price(registry, kOvertime, work_of({scenes_on(0, {{540, 660}, {780, 1140}})}))),
        55000);
}

TEST(HourlyOvertimeRule, ZeroScenesCostNothing) {
    const PaymentRuleRegistry registry = make_registry();
    const Result<CostBreakdown> priced = price(registry, kOvertime, days_only({}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(priced.value().total().value().minor_units(), 0);
}

TEST(HourlyOvertimeRule, AThresholdOfTwentyFourHoursNeverPaysOvertime) {
    const PaymentRuleRegistry registry = make_registry();
    // Whole day [0, 1440) = 1440 min = the threshold: no overtime. 5000 * 1440 / 60 = 120000.
    const Result<CostBreakdown> priced =
        price(registry, overtime_config("5000", 0, 24, 150), work_of({scenes_on(0, {{0, 1440}})}));
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().lines().size(), 1U);
    EXPECT_EQ(priced.value().total().value().minor_units(), 120000);
}

TEST(HourlyOvertimeRule, AThresholdOfZeroMakesEveryMinuteOvertime) {
    const PaymentRuleRegistry registry = make_registry();
    // Threshold 0, minimum call 0, 60 min at 150%: straight 0 min, overtime 60 min:
    // 5000 * 60 * 150 / 6000 = 45000000 / 6000 = 7500.
    const Result<CostBreakdown> priced =
        price(registry, overtime_config("5000", 0, 0, 150), work_of({scenes_on(0, {{600, 660}})}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    EXPECT_EQ(priced.value().total_for(CostComponent::Overtime).value().minor_units(), 7500);
    EXPECT_EQ(priced.value().total().value().minor_units(), 7500);
}

TEST(HourlyOvertimeRule, AnOverflowIsReportedNotWrapped) {
    const PaymentRuleRegistry registry = make_registry();
    // 1e17 * 480 min = 4.8e19 > 2^63 - 1 (about 9.22e18).
    EXPECT_EQ(code_of(price(registry, overtime_config("100000000000000000", 8, 8, 150),
                            work_of({scenes_on(0, {{540, 1140}})}))),
              StatusCode::InvalidArgument);
    // Straight time fits but the overtime product does not: rate 1e15, 600 min worked (120 over).
    // Straight 1e15 * 480 = 4.8e17 fits; overtime 1e15 * 120 = 1.2e17 fits, but times 150 it is
    // 1.8e19, above 2^63 - 1 (about 9.22e18).
    EXPECT_EQ(code_of(price(registry, overtime_config("1000000000000000", 8, 8, 150),
                            work_of({scenes_on(0, {{540, 1140}})}))),
              StatusCode::InvalidArgument);
}

TEST(HourlyOvertimeRule, ADayWithoutSceneTimesIsRefused) {
    const PaymentRuleRegistry registry = make_registry();
    EXPECT_EQ(code_of(price(registry, kOvertime, days_only({0}))), StatusCode::InvalidArgument);
}

TEST(HourlyOvertimeRule, RefusesABadConfigWithTheRightCode) {
    const std::string head = R"({"type":"hourly_overtime","currency":"USD","hourly_rate":5000,)";
    expect_config_error(
        R"({"type":"hourly_overtime","currency":"USD","min_call_hours":8,
            "overtime_threshold_hours":8,"overtime_multiplier_percent":150})",
        Code::MissingField, "hourly_rate");
    expect_config_error(head + R"("overtime_threshold_hours":8,"overtime_multiplier_percent":150})",
                        Code::MissingField, "min_call_hours");
    expect_config_error(head + R"("min_call_hours":8,"overtime_multiplier_percent":150})",
                        Code::MissingField, "overtime_threshold_hours");
    expect_config_error(head + R"("min_call_hours":8,"overtime_threshold_hours":8})",
                        Code::MissingField, "overtime_multiplier_percent");
    expect_config_error(head + R"("min_call_hours":8,"overtime_threshold_hours":8,
                  "overtime_multiplier_percent":1.5})",
                        Code::WrongType, "overtime_multiplier_percent");
    expect_config_error(overtime_config("-5", 8, 8, 150), Code::NegativeAmount, "hourly_rate");
    expect_config_error(head + R"("min_call_hours":8,"overtime_threshold_hours":8,
                  "overtime_multiplier_percent":150,"bonus":1})",
                        Code::UnknownField, "bonus");
    expect_config_error(head + R"("min_call_hours":8,"overtime_threshold_hours":8,
                  "overtime_multiplier_percent":9223372036854775808})",
                        Code::InvalidValue, "overtime_multiplier_percent");
}

TEST(HourlyOvertimeRule, TheMultiplierMustBeAtLeastOneHundredPercent) {
    // An "overtime" rate below the straight rate is a typo (1.5 written as 15, or 0), not a rule.
    expect_config_error(overtime_config("5000", 8, 8, 99), Code::InvalidValue,
                        "overtime_multiplier_percent");
    expect_config_error(overtime_config("5000", 8, 8, 0), Code::InvalidValue,
                        "overtime_multiplier_percent");
    expect_config_error(overtime_config("5000", 8, 8, -150), Code::InvalidValue,
                        "overtime_multiplier_percent");
    EXPECT_TRUE(make_registry().load_config(Json::parse(overtime_config("5000", 8, 8, 100))).ok());
}

TEST(HourlyOvertimeRule, TheThresholdMustBeBetweenZeroAndTwentyFourHours) {
    expect_config_error(overtime_config("5000", 0, -1, 150), Code::InvalidValue,
                        "overtime_threshold_hours");
    expect_config_error(overtime_config("5000", 0, 25, 150), Code::InvalidValue,
                        "overtime_threshold_hours");
    EXPECT_TRUE(make_registry().load_config(Json::parse(overtime_config("5000", 0, 0, 150))).ok());
    EXPECT_TRUE(
        make_registry().load_config(Json::parse(overtime_config("5000", 24, 24, 150))).ok());
}

TEST(HourlyOvertimeRule, TheMinimumCallMustBeBetweenZeroAndTheThreshold) {
    // Minimum call 9 h above a threshold of 8 h would make the first overtime hour ambiguous.
    expect_config_error(overtime_config("5000", 9, 8, 150), Code::InvalidValue, "min_call_hours");
    expect_config_error(overtime_config("5000", -1, 8, 150), Code::InvalidValue, "min_call_hours");
    expect_config_error(overtime_config("5000", 25, 24, 150), Code::InvalidValue, "min_call_hours");
    // Equal is fine: the minimum call may be the whole threshold (the case in kOvertime).
    EXPECT_TRUE(make_registry().load_config(Json::parse(overtime_config("5000", 8, 8, 150))).ok());
}

// ---- The work an actor is priced for: scene times ------------------------------------------

TEST(ActorWorkSceneTimes, ASceneOnADayThatIsNotWorkedIsRefused) {
    const PaymentRuleRegistry registry = make_registry();
    ActorWork work = work_of({scenes_on(0, {{540, 1020}})});
    work.scene_times[0].day = DayIdx{1};  // day 1 is not in days_worked
    EXPECT_EQ(code_of(price(registry, kHourly, work)), StatusCode::InvalidArgument);
    // Every rule checks it, the flat one included.
    EXPECT_EQ(code_of(price(registry, kFlat, work)), StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, DaysMustBeStrictlyIncreasing) {
    const PaymentRuleRegistry registry = make_registry();
    ActorWork out_of_order = work_of({scenes_on(0, {{540, 600}}), scenes_on(1, {{540, 600}})});
    std::swap(out_of_order.scene_times[0], out_of_order.scene_times[1]);
    EXPECT_EQ(code_of(price(registry, kFlat, out_of_order)), StatusCode::InvalidArgument);

    ActorWork repeated = work_of({scenes_on(0, {{540, 600}}), scenes_on(1, {{540, 600}})});
    repeated.scene_times[1].day = DayIdx{0};
    EXPECT_EQ(code_of(price(registry, kFlat, repeated)), StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, ADayWithNoScenesIsRefused) {
    // A worked day has at least one scene: an empty list is a bug in the caller, not a free day.
    const PaymentRuleRegistry registry = make_registry();
    ActorWork work = work_of({scenes_on(0, {{540, 600}})});
    work.scene_times[0].scenes.clear();
    EXPECT_EQ(code_of(price(registry, kFlat, work)), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(price(registry, kHourly, work)), StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, AnEmptyIntervalIsRefused) {
    const PaymentRuleRegistry registry = make_registry();
    // [600, 600) is a legal Interval but not a scene: it lasts no time.
    EXPECT_EQ(code_of(price(registry, kHourly, work_of({scenes_on(0, {{600, 600}})}))),
              StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, ScenesMustBeInOrderAndMustNotOverlap) {
    const PaymentRuleRegistry registry = make_registry();
    // Out of order: [780, 900) before [540, 600).
    EXPECT_EQ(code_of(price(registry, kHourly, work_of({scenes_on(0, {{780, 900}, {540, 600}})}))),
              StatusCode::InvalidArgument);
    // Overlap by one minute: [540, 601) and [600, 700).
    EXPECT_EQ(code_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 601}, {600, 700}})}))),
              StatusCode::InvalidArgument);
    // The same scene twice.
    EXPECT_EQ(code_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 600}, {540, 600}})}))),
              StatusCode::InvalidArgument);
    // Touching ([540, 600) then [600, 700)) is fine; priced as 160 min -> billed the 480 minimum.
    EXPECT_EQ(total_of(price(registry, kHourly, work_of({scenes_on(0, {{540, 600}, {600, 700}})}))),
              40000);
}

TEST(ActorWorkSceneTimes, AnInvalidDayIsRefused) {
    const PaymentRuleRegistry registry = make_registry();
    ActorWork work = work_of({scenes_on(0, {{540, 600}})});
    work.scene_times[0].day = DayIdx{};  // default-constructed: invalid
    EXPECT_EQ(code_of(price(registry, kFlat, work)), StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, AnEmptyActorIdIsStillRefused) {
    const PaymentRuleRegistry registry = make_registry();
    ActorWork work = work_of({scenes_on(0, {{540, 1020}})});
    work.actor_id.clear();
    EXPECT_EQ(code_of(price(registry, kHourly, work)), StatusCode::InvalidArgument);
}

TEST(ActorWorkSceneTimes, ARuleRefusesAConfigForAnotherRuleType) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfigResult flat = registry.load_config(Json::parse(kFlat));
    ASSERT_TRUE(flat.ok());
    EXPECT_EQ(registry.find("hourly")
                  ->cost(flat.value(), work_of({scenes_on(0, {{540, 1020}})}))
                  .status()
                  .code(),
              StatusCode::InvalidArgument);
}
