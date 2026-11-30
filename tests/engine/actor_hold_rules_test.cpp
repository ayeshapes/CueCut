#include "cuecut/engine/actor_hold_rules.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/actor_payment_rules.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"

// M4-05: actor hold rules. Every expected number below is worked out by hand in the comment beside
// it (minor units, whole days). None is copied from the program's output.
//
// Conventions in the comments:
//   $100.00 a hold day is 10000 minor units (the base rate B); $150.00 is 15000 (the tier rate T);
//   a threshold of N means hold days 1..N of a run pay B and hold day N+1 onwards pay T;
//   a "run" is the hold days between the same two adjacent worked days, numbered from 1;
//   "day d" is a day index; a hold line covers the single day [d, d + 1).

using cuecut::engine::ActorWork;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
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

// An actor who works the `worked` days and is held on the `held` days. No contract window, no
// scene times.
ActorWork sam(std::initializer_list<int> worked, std::initializer_list<int> held) {
    ActorWork work{"sam", {}, {}, {}};
    for (const int day : worked) {
        work.days_worked.push_back(DayIdx{day});
    }
    for (const int day : held) {
        work.days_held.push_back(DayIdx{day});
    }
    return work;
}

// The same actor with a contract window; each side is inclusive and optional.
ActorWork sam_under_contract(std::initializer_list<int> worked, std::initializer_list<int> held,
                             std::optional<int> start, std::optional<int> stop) {
    ActorWork work = sam(worked, held);
    if (start.has_value()) {
        work.contract_start = DayIdx{*start};
    }
    if (stop.has_value()) {
        work.contract_stop = DayIdx{*stop};
    }
    return work;
}

PaymentRuleRegistry make_registry() {
    PaymentRuleRegistry registry;
    EXPECT_TRUE(cuecut::engine::register_actor_payment_rules(registry).ok());
    EXPECT_TRUE(cuecut::engine::register_actor_hold_rules(registry).ok());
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

Result<CostBreakdown> price(const std::string& text, const ActorWork& work) {
    return price(make_registry(), text, work);
}

// The error code a config is refused with, and the field it names.
void expect_config_error(const std::string& text, Code code, const char* field) {
    const PaymentConfigResult result = make_registry().load_config(Json::parse(text));
    ASSERT_FALSE(result.ok()) << text;
    EXPECT_EQ(result.error().code, code) << text << "\n  " << result.error().message;
    EXPECT_EQ(result.error().field, field) << text;
}

// The total of a priced breakdown. A failure is reported and gives a value no test expects, rather
// than terminating the whole test run (value() on an error does that).
std::int64_t total_of(const Result<CostBreakdown>& priced) {
    constexpr std::int64_t kNotPriced = std::numeric_limits<std::int64_t>::min();
    EXPECT_TRUE(priced.ok()) << priced.status().to_string();
    if (!priced.ok()) {
        return kNotPriced;
    }
    const Result<cuecut::engine::Money> total = priced.value().total();
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : kNotPriced;
}

StatusCode code_of(const Result<CostBreakdown>& priced) { return priced.status().code(); }

// What one hold line must be: the day and the amount.
struct Pay {
    int day;
    std::int64_t minor_units;
};

// The breakdown has exactly these lines, in this order, each an ACTOR_HOLD line for Sam over the
// single day [day, day + 1).
void expect_hold_lines(const Result<CostBreakdown>& priced, std::initializer_list<Pay> expected) {
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    const auto& lines = priced.value().lines();
    ASSERT_EQ(lines.size(), expected.size());
    std::size_t i = 0;
    for (const Pay& pay : expected) {
        EXPECT_EQ(lines[i].component(), CostComponent::ActorHold) << "line " << i;
        EXPECT_EQ(lines[i].resource_id(), "sam") << "line " << i;
        EXPECT_EQ(lines[i].days(), DayRange::create(DayIdx{pay.day}, DayIdx{pay.day + 1}).value())
            << "line " << i;
        EXPECT_EQ(lines[i].amount().minor_units(), pay.minor_units) << "line " << i;
        ++i;
    }
}

// $100.00 a hold day, paid, no threshold.
constexpr const char* kPlain =
    R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":10000})";
// $100.00 a hold day, and $150.00 a day beyond the third consecutive hold day (N = 3).
constexpr const char* kTiered =
    R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":10000,
        "threshold_days":3,"threshold_day_rate":15000})";
// The same terms as kTiered, but the hold is unpaid.
constexpr const char* kUnpaidTiered =
    R"({"type":"actor_hold","currency":"USD","paid":false,"hold_day_rate":10000,
        "threshold_days":3,"threshold_day_rate":15000})";

// $100.00 a hold day and $150.00 beyond the `threshold_days`-th consecutive hold day.
std::string tiered_after(const std::string& threshold_days) {
    return R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":10000,
              "threshold_days":)" +
           threshold_days + R"(,"threshold_day_rate":15000})";
}

// $500.00 a worked day, for the tests that price work and hold together.
constexpr const char* kFlat = R"({"type":"flat_daily","currency":"USD","day_rate":50000})";

}  // namespace

// ---- Registration --------------------------------------------------------------------------

TEST(ActorHoldRegistration, RegistersOneRuleThroughTheRegistry) {
    PaymentRuleRegistry registry;
    ASSERT_TRUE(cuecut::engine::register_actor_hold_rules(registry).ok());
    EXPECT_EQ(registry.size(), 1U);
    const PaymentRule* rule = registry.find("actor_hold");
    ASSERT_NE(rule, nullptr);
    EXPECT_EQ(rule->type(), "actor_hold");
}

TEST(ActorHoldRegistration, TheTypeNameIsTheDocumentedConstant) {
    EXPECT_EQ(cuecut::engine::kActorHoldType, "actor_hold");
}

TEST(ActorHoldRegistration, SitsNextToTheWorkingDayRules) {
    // Byte order: "actor_hold" < "flat_daily" < "hourly" < "hourly_overtime".
    const PaymentRuleRegistry registry = make_registry();
    const std::vector<std::string> expected{"actor_hold", "flat_daily", "hourly",
                                            "hourly_overtime"};
    EXPECT_EQ(registry.types(), expected);
}

TEST(ActorHoldRegistration, RegisteringTwiceIsAlreadyExistsAndChangesNothing) {
    PaymentRuleRegistry registry = make_registry();
    const PaymentRule* before = registry.find("actor_hold");
    EXPECT_EQ(cuecut::engine::register_actor_hold_rules(registry).code(),
              StatusCode::AlreadyExists);
    EXPECT_EQ(registry.size(), 4U);
    EXPECT_EQ(registry.find("actor_hold"), before);
}

TEST(ActorHoldRegistration, ATakenTypeIsAlreadyExists) {
    class OtherHold final : public PaymentRule {
    public:
        OtherHold() : PaymentRule("actor_hold") {}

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
    ASSERT_TRUE(registry.add(std::make_unique<OtherHold>()).ok());
    const PaymentRule* before = registry.find("actor_hold");
    EXPECT_EQ(cuecut::engine::register_actor_hold_rules(registry).code(),
              StatusCode::AlreadyExists);
    EXPECT_EQ(registry.size(), 1U);
    EXPECT_EQ(registry.find("actor_hold"), before);
}

TEST(ActorHoldRegistration, WorkingDayRulesStillRegisterAfterTheHoldRule) {
    // Registration order does not matter: neither call refuses the other's types.
    PaymentRuleRegistry registry;
    ASSERT_TRUE(cuecut::engine::register_actor_hold_rules(registry).ok());
    ASSERT_TRUE(cuecut::engine::register_actor_payment_rules(registry).ok());
    EXPECT_EQ(registry.size(), 4U);
}

// ---- One hold day, two ---------------------------------------------------------------------

TEST(ActorHoldRule, OneHoldDayPaysTheHoldRate) {
    // Works day 1 and day 3, held day 2: one hold day.
    // 1 * 10000 = 10000.
    const Result<CostBreakdown> priced = price(kPlain, sam({1, 3}, {2}));
    expect_hold_lines(priced, {{2, 10000}});
    EXPECT_EQ(total_of(priced), 10000);
}

TEST(ActorHoldRule, TwoHoldDaysPayTheHoldRateTwice) {
    // Works day 1 and day 4, held days 2 and 3: two hold days, one run of two.
    // 2 * 10000 = 20000. Two lines, one per day.
    const Result<CostBreakdown> priced = price(kPlain, sam({1, 4}, {2, 3}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}});
    EXPECT_EQ(total_of(priced), 20000);
}

TEST(ActorHoldRule, TwoHoldDaysBelowAThresholdOfThreeStayAtTheBaseRate) {
    // The same two days under kTiered (N = 3): positions 1 and 2 are both within the threshold.
    // 2 * 10000 = 20000; the tier rate is never used.
    EXPECT_EQ(total_of(price(kTiered, sam({1, 4}, {2, 3}))), 20000);
}

TEST(ActorHoldRule, HoldDaysNeedNotBeNextToEachOtherInIndex) {
    // Works days 1 and 9; the caller lists held days 2, 3, 6 and 7 (days 4 and 5 are not hold
    // days, say a weekend). Nothing is worked between day 1 and day 9, so the four days are one
    // run: positions 1, 2, 3, 4. With N = 3: 3 * 10000 + 1 * 15000 = 30000 + 15000 = 45000.
    const Result<CostBreakdown> priced = price(kTiered, sam({1, 9}, {2, 3, 6, 7}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}, {6, 10000}, {7, 15000}});
    EXPECT_EQ(total_of(priced), 45000);
}

// ---- A hold that crosses the threshold -----------------------------------------------------

TEST(ActorHoldRule, HoldDaysBeyondTheThresholdPayTheHigherRate) {
    // Works day 1 and day 7, held days 2 to 6: a run of five. N = 3.
    //   positions 1, 2, 3 at B: 3 * 10000 = 30000
    //   positions 4, 5   at T: 2 * 15000 = 30000
    //   total 30000 + 30000 = 60000
    const Result<CostBreakdown> priced = price(kTiered, sam({1, 7}, {2, 3, 4, 5, 6}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}, {4, 10000}, {5, 15000}, {6, 15000}});
    EXPECT_EQ(total_of(priced), 60000);
}

TEST(ActorHoldRule, AHoldExactlyAtTheThresholdPaysOnlyTheBaseRate) {
    // Held days 2, 3, 4: a run of exactly N = 3. "Beyond N" starts at day N + 1, so there is none.
    // 3 * 10000 = 30000.
    const Result<CostBreakdown> priced = price(kTiered, sam({1, 5}, {2, 3, 4}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}, {4, 10000}});
    EXPECT_EQ(total_of(priced), 30000);
}

TEST(ActorHoldRule, TheDayAfterTheThresholdIsTheFirstAtTheHigherRate) {
    // Held days 2 to 5: a run of four, one more than N = 3.
    // 3 * 10000 + 1 * 15000 = 30000 + 15000 = 45000.
    const Result<CostBreakdown> priced = price(kTiered, sam({1, 6}, {2, 3, 4, 5}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}, {4, 10000}, {5, 15000}});
    EXPECT_EQ(total_of(priced), 45000);
}

TEST(ActorHoldRule, AThresholdOfOneMakesEveryDayAfterTheFirstHigher) {
    // N = 1, held days 2, 3, 4: 1 * 10000 + 2 * 15000 = 10000 + 30000 = 40000.
    const Result<CostBreakdown> priced = price(tiered_after("1"), sam({1, 5}, {2, 3, 4}));
    expect_hold_lines(priced, {{2, 10000}, {3, 15000}, {4, 15000}});
    EXPECT_EQ(total_of(priced), 40000);
}

TEST(ActorHoldRule, TheRunCountStartsAgainAfterAWorkedDay) {
    // N = 2. Works days 1, 4 and 7. Held 2, 3 (between 1 and 4) and 5, 6 (between 4 and 7): two
    // separate runs of two, each within the threshold.
    //   run 1: 10000 + 10000 = 20000
    //   run 2: 10000 + 10000 = 20000
    //   total 40000
    // (If the count carried over, days 5 and 6 would be positions 3 and 4 and pay 15000 each:
    // 20000 + 30000 = 50000. That is the wrong answer.)
    const Result<CostBreakdown> priced = price(tiered_after("2"), sam({1, 4, 7}, {2, 3, 5, 6}));
    expect_hold_lines(priced, {{2, 10000}, {3, 10000}, {5, 10000}, {6, 10000}});
    EXPECT_EQ(total_of(priced), 40000);
}

TEST(ActorHoldRule, EachRunCrossesTheThresholdOnItsOwn) {
    // N = 2. Works days 1, 5 and 9. Held 2, 3, 4 (run of 3) and 6, 7, 8 (run of 3).
    //   each run: 2 * 10000 + 1 * 15000 = 20000 + 15000 = 35000
    //   total 2 * 35000 = 70000
    const Result<CostBreakdown> priced =
        price(tiered_after("2"), sam({1, 5, 9}, {2, 3, 4, 6, 7, 8}));
    expect_hold_lines(priced,
                      {{2, 10000}, {3, 10000}, {4, 15000}, {6, 10000}, {7, 10000}, {8, 15000}});
    EXPECT_EQ(total_of(priced), 70000);
}

TEST(ActorHoldRule, ATierRateBelowTheBaseRateIsAllowed) {
    // The rule does not insist that the tier is "higher": a contract may step a hold down.
    // N = 1, B = 10000, T = 5000: 10000 + 5000 + 5000 = 20000 for three held days.
    const std::string config =
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":10000,
            "threshold_days":1,"threshold_day_rate":5000})";
    EXPECT_EQ(total_of(price(config, sam({1, 5}, {2, 3, 4}))), 20000);
}

TEST(ActorHoldRule, ATierRateEqualToTheBaseRateChangesNothing) {
    // B = T = 10000: 4 * 10000 = 40000 whatever N is.
    const std::string config =
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":10000,
            "threshold_days":2,"threshold_day_rate":10000})";
    EXPECT_EQ(total_of(price(config, sam({1, 6}, {2, 3, 4, 5}))), 40000);
}

// ---- Unpaid hold ---------------------------------------------------------------------------

TEST(ActorHoldRule, AnUnpaidHoldCostsNothing) {
    // paid = false: the rate (10000) and the tier (15000) are ignored. Four held days cost 0 and
    // there are no lines at all.
    const Result<CostBreakdown> priced = price(kUnpaidTiered, sam({1, 6}, {2, 3, 4, 5}));
    ASSERT_TRUE(priced.ok()) << priced.status().to_string();
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(total_of(priced), 0);
}

TEST(ActorHoldRule, AnUnpaidHoldWithoutAThresholdCostsNothing) {
    const std::string config =
        R"({"type":"actor_hold","currency":"USD","paid":false,"hold_day_rate":10000})";
    const Result<CostBreakdown> priced = price(config, sam({1, 4}, {2, 3}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(total_of(priced), 0);
}

TEST(ActorHoldRule, APaidHoldAtAZeroRateCostsZeroButStillHasALinePerHoldDay) {
    // paid = true at rate 0: the hold is paid, and what it pays is 0. 2 * 0 = 0.
    const std::string config =
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":0})";
    const Result<CostBreakdown> priced = price(config, sam({1, 4}, {2, 3}));
    expect_hold_lines(priced, {{2, 0}, {3, 0}});
    EXPECT_EQ(total_of(priced), 0);
}

// ---- The contract window -------------------------------------------------------------------

TEST(ActorHoldRule, AHoldDayBeforeTheContractStartIsIgnored) {
    // Contract from day 5. Works days 3 and 9, held days 4 to 8. Day 4 is before the contract, so
    // it is not a hold day: it costs nothing and is not counted. Days 5, 6, 7, 8 are the run:
    // positions 1, 2, 3, 4. N = 3: 3 * 10000 + 1 * 15000 = 30000 + 15000 = 45000.
    // (If day 4 counted towards the run, days 5 to 8 would be positions 2 to 5 and pay
    // 2 * 10000 + 2 * 15000 = 50000. That is the wrong answer.)
    const Result<CostBreakdown> priced =
        price(kTiered, sam_under_contract({3, 9}, {4, 5, 6, 7, 8}, 5, std::nullopt));
    expect_hold_lines(priced, {{5, 10000}, {6, 10000}, {7, 10000}, {8, 15000}});
    EXPECT_EQ(total_of(priced), 45000);
}

TEST(ActorHoldRule, AHoldDayAfterTheContractStopIsIgnored) {
    // Contract to day 7. Works days 1 and 10, held days 7, 8, 9. Only day 7 is inside:
    // 1 * 10000 = 10000.
    const Result<CostBreakdown> priced =
        price(kPlain, sam_under_contract({1, 10}, {7, 8, 9}, std::nullopt, 7));
    expect_hold_lines(priced, {{7, 10000}});
    EXPECT_EQ(total_of(priced), 10000);
}

TEST(ActorHoldRule, AHoldEntirelyOutsideTheContractCostsNothing) {
    // Contract days 5 to 6. Works days 1 and 10, held days 2, 3, 8, 9: none is inside.
    // 0 hold days, 0 cost, no lines.
    const Result<CostBreakdown> priced =
        price(kPlain, sam_under_contract({1, 10}, {2, 3, 8, 9}, 5, 6));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(total_of(priced), 0);
}

TEST(ActorHoldRule, TheContractWindowIsInclusiveAtBothEnds) {
    // Contract days 4 to 6. Works days 1 and 9, held days 3, 4, 5, 6, 7.
    // Day 3 is before, day 7 is after; days 4, 5, 6 are in: 3 * 10000 = 30000.
    const Result<CostBreakdown> priced =
        price(kPlain, sam_under_contract({1, 9}, {3, 4, 5, 6, 7}, 4, 6));
    expect_hold_lines(priced, {{4, 10000}, {5, 10000}, {6, 10000}});
    EXPECT_EQ(total_of(priced), 30000);
}

TEST(ActorHoldRule, TheDayBeforeTheStartAndTheDayAfterTheStopAreJustOutside) {
    // Contract start 5: held day 4 is out (one before), day 5 is in: 10000.
    EXPECT_EQ(total_of(price(kPlain, sam_under_contract({1, 8}, {4, 5}, 5, std::nullopt))), 10000);
    // Contract stop 5: held day 5 is in, day 6 is out (one after): 10000.
    EXPECT_EQ(total_of(price(kPlain, sam_under_contract({1, 8}, {5, 6}, std::nullopt, 5))), 10000);
}

TEST(ActorHoldRule, AOneDayContractCoversExactlyThatDay) {
    // Start = stop = 5. Held days 4, 5, 6: only day 5 is inside: 10000.
    const Result<CostBreakdown> priced = price(kPlain, sam_under_contract({1, 8}, {4, 5, 6}, 5, 5));
    expect_hold_lines(priced, {{5, 10000}});
}

TEST(ActorHoldRule, WithNoContractEveryHoldDayCounts) {
    // No start, no stop: the actor has no contract limit. 3 * 10000 = 30000.
    EXPECT_EQ(
        total_of(price(kPlain, sam_under_contract({0, 4}, {1, 2, 3}, std::nullopt, std::nullopt))),
        30000);
}

TEST(ActorHoldRule, AWholeContractCoveringTheHoldChangesNothing) {
    // Contract days 0 to 100 covers held days 2, 3: 2 * 10000 = 20000, the same as with none.
    EXPECT_EQ(total_of(price(kPlain, sam_under_contract({1, 4}, {2, 3}, 0, 100))), 20000);
}

// ---- What is a hold day --------------------------------------------------------------------

TEST(ActorHoldRule, ADayBeforeTheFirstWorkedDayIsNotAHoldDay) {
    // Works days 5 and 6; held day 2 is before the first worked day: 0.
    EXPECT_EQ(total_of(price(kPlain, sam({5, 6}, {2}))), 0);
}

TEST(ActorHoldRule, ADayAfterTheLastWorkedDayIsNotAHoldDay) {
    // Works days 5 and 6; held day 9 is after the last worked day: 0.
    EXPECT_EQ(total_of(price(kPlain, sam({5, 6}, {9}))), 0);
}

TEST(ActorHoldRule, OnlyTheDaysBetweenTwoWorkedDaysArePaid) {
    // Works days 3 and 6; held 1 (before), 4, 5 (between), 8 (after): 2 * 10000 = 20000.
    const Result<CostBreakdown> priced = price(kPlain, sam({3, 6}, {1, 4, 5, 8}));
    expect_hold_lines(priced, {{4, 10000}, {5, 10000}});
    EXPECT_EQ(total_of(priced), 20000);
}

TEST(ActorHoldRule, AnActorWithNoWorkedDaysHasNoHoldDays) {
    // Nothing is worked, so no day lies between two worked days: 0.
    const Result<CostBreakdown> priced = price(kPlain, sam({}, {2, 3}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
}

TEST(ActorHoldRule, AnActorWithOneWorkedDayHasNoHoldDays) {
    // One worked day has no "between": 0, whatever is listed as held on either side.
    EXPECT_EQ(total_of(price(kPlain, sam({5}, {3, 7}))), 0);
}

TEST(ActorHoldRule, NothingWorkedAndNothingHeldCostsNothing) {
    const Result<CostBreakdown> priced = price(kPlain, sam({}, {}));
    ASSERT_TRUE(priced.ok());
    EXPECT_TRUE(priced.value().empty());
    EXPECT_EQ(total_of(priced), 0);
}

TEST(ActorHoldRule, WorkedDaysWithNoHoldCostNothing) {
    // Works days 1, 2, 3 back to back: no gap, no hold day.
    EXPECT_EQ(total_of(price(kPlain, sam({1, 2, 3}, {}))), 0);
}

TEST(ActorHoldRule, DoesNotPayWorkedDays) {
    // The hold rule prices hold days only; worked days are the working-day rules' business.
    // Held day 2 only: 1 * 10000 = 10000, not 3 * 10000.
    const Result<CostBreakdown> priced = price(kPlain, sam({1, 3}, {2}));
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().total_for(CostComponent::ActorWorking).value().minor_units(), 0);
}

TEST(ActorHoldRule, IgnoresSceneTimes) {
    // Scene times belong to the hourly rules. Giving them changes nothing here: 10000.
    ActorWork work = sam({1, 3}, {2});
    cuecut::engine::ActorDayScenes day1{DayIdx{1}, {}};
    day1.scenes.push_back(
        cuecut::engine::Interval::create(cuecut::engine::Minute{540}, cuecut::engine::Minute{600})
            .value());
    work.scene_times.push_back(day1);
    EXPECT_EQ(total_of(price(kPlain, work)), 10000);
}

// ---- Limits --------------------------------------------------------------------------------

TEST(ActorHoldRule, TheLargestRateIsFineForOneDayAndTheTotalOfTwoOverflows) {
    const std::string max_rate =
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":9223372036854775807})";
    EXPECT_EQ(total_of(price(max_rate, sam({1, 3}, {2}))), kMax);  // 1 * (2^63 - 1)
    // Two lines of 2^63 - 1 are each valid; their sum 2 * (2^63 - 1) does not fit in 64 bits, so
    // the total is an error and never wraps (money.hpp).
    const Result<CostBreakdown> two = price(max_rate, sam({1, 4}, {2, 3}));
    ASSERT_TRUE(two.ok());
    EXPECT_EQ(two.value().lines().size(), 2U);
    EXPECT_EQ(two.value().total().status().code(), StatusCode::InvalidArgument);
}

TEST(ActorHoldRule, TheLargestThresholdIsNeverReached) {
    // N = 2^63 - 1 is accepted; no run is that long, so every day pays B: 3 * 10000 = 30000.
    EXPECT_EQ(total_of(price(tiered_after("9223372036854775807"), sam({1, 5}, {2, 3, 4}))), 30000);
}

TEST(ActorHoldRule, TheLargestHoldDayThatCanBeBetweenWorkedDaysIsPriced) {
    // Works day 0 and day 2^31 - 1 (the largest day index); held day 2^31 - 2, whose one-day range
    // [2^31 - 2, 2^31 - 1) can be written: 1 * 10000 = 10000.
    const Result<CostBreakdown> priced = price(kPlain, sam({0, 2147483647}, {2147483646}));
    expect_hold_lines(priced, {{2147483646, 10000}});
}

TEST(ActorHoldRule, TheLargestDayIndexAsAHoldDayIsNeverBetweenWorkedDays) {
    // Day 2^31 - 1 has no one-day range, but nothing can lie after it, so it can never be a hold
    // day and is ignored rather than refused: 0.
    EXPECT_EQ(total_of(price(kPlain, sam({0}, {2147483647}))), 0);
}

TEST(ActorHoldRule, AThousandHoldDaysArePricedByTheirPosition) {
    // Works day 0 and day 1001, held days 1 to 1000: one run of 1000. N = 3.
    //   positions 1..3    at B: 3 * 10000 = 30000
    //   positions 4..1000 at T: 997 * 15000 = 14955000
    //   total 30000 + 14955000 = 14985000
    ActorWork work = sam({0, 1001}, {});
    for (int day = 1; day <= 1000; ++day) {
        work.days_held.push_back(DayIdx{day});
    }
    const Result<CostBreakdown> priced = price(kTiered, work);
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().lines().size(), 1000U);
    EXPECT_EQ(total_of(priced), 14985000);
}

TEST(ActorHoldRule, IsInTheCurrencyOfTheConfig) {
    // JPY has no minor unit beyond the yen: 2 * 3000 = 6000.
    const std::string config =
        R"({"type":"actor_hold","currency":"JPY","paid":true,"hold_day_rate":3000})";
    const Result<CostBreakdown> priced = price(config, sam({1, 4}, {2, 3}));
    ASSERT_TRUE(priced.ok());
    EXPECT_EQ(priced.value().currency(), cuecut::engine::Currency::create("JPY").value());
    EXPECT_EQ(total_of(priced), 6000);
}

TEST(ActorHoldRule, SameInputGivesTheSameLinesEveryTime) {
    const PaymentRuleRegistry registry = make_registry();
    const ActorWork work = sam_under_contract({3, 9}, {4, 5, 6, 7, 8}, 5, std::nullopt);
    const Result<CostBreakdown> first = price(registry, kTiered, work);
    const Result<CostBreakdown> second = price(registry, kTiered, work);
    ASSERT_TRUE(first.ok());
    ASSERT_TRUE(second.ok());
    EXPECT_EQ(first.value().lines(), second.value().lines());
}

// ---- Work and hold together ----------------------------------------------------------------

TEST(ActorHoldRule, WorkingPayAndHoldPayAddUpWithoutOverlap) {
    // Works days 1 and 4, held 2 and 3. The flat rule pays worked days only; the hold rule pays
    // held days only; adding the two breakdowns prices the actor.
    //   work: 2 * 50000 = 100000    hold: 2 * 10000 = 20000    total 120000
    const PaymentRuleRegistry registry = make_registry();
    const ActorWork work = sam({1, 4}, {2, 3});
    const Result<CostBreakdown> working = price(registry, kFlat, work);
    const Result<CostBreakdown> holding = price(registry, kPlain, work);
    ASSERT_TRUE(working.ok());
    ASSERT_TRUE(holding.ok());
    const Result<CostBreakdown> both = cuecut::engine::add(working.value(), holding.value());
    ASSERT_TRUE(both.ok());
    EXPECT_EQ(both.value().total_for(CostComponent::ActorWorking).value().minor_units(), 100000);
    EXPECT_EQ(both.value().total_for(CostComponent::ActorHold).value().minor_units(), 20000);
    EXPECT_EQ(both.value().total().value().minor_units(), 120000);
}

// ---- Bad configs ---------------------------------------------------------------------------

TEST(ActorHoldRule, RefusesAMissingFieldWithTheRightCode) {
    // Fields are checked in the order paid, hold_day_rate, threshold_days, threshold_day_rate.
    expect_config_error(R"({"type":"actor_hold","currency":"USD"})", Code::MissingField, "paid");
    expect_config_error(R"({"type":"actor_hold","currency":"USD","paid":true})", Code::MissingField,
                        "hold_day_rate");
    expect_config_error(R"({"type":"actor_hold","currency":"USD","hold_day_rate":10000})",
                        Code::MissingField, "paid");
}

TEST(ActorHoldRule, RefusesAWrongKindOfValueWithTheRightCode) {
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":"true","hold_day_rate":10000})",
        Code::WrongType, "paid");
    expect_config_error(R"({"type":"actor_hold","currency":"USD","paid":1,"hold_day_rate":10000})",
                        Code::WrongType, "paid");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":"10000"})",
        Code::WrongType, "hold_day_rate");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":100.5})",
        Code::WrongType, "hold_day_rate");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_days":2.5,"threshold_day_rate":2})",
        Code::WrongType, "threshold_days");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_days":"3","threshold_day_rate":2})",
        Code::WrongType, "threshold_days");
    // null is not "absent": an optional field is either left out or has its kind.
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_days":null,"threshold_day_rate":2})",
        Code::WrongType, "threshold_days");
}

TEST(ActorHoldRule, RefusesANegativeAmountWithTheRightCode) {
    expect_config_error(R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":-1})",
                        Code::NegativeAmount, "hold_day_rate");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_days":3,"threshold_day_rate":-1})",
        Code::NegativeAmount, "threshold_day_rate");
    // An unpaid config is checked like any other: the rate is ignored when pricing, not when
    // loading.
    expect_config_error(R"({"type":"actor_hold","currency":"USD","paid":false,"hold_day_rate":-1})",
                        Code::NegativeAmount, "hold_day_rate");
}

TEST(ActorHoldRule, RefusesAnIntegerBeyondInt64WithTheRightCode) {
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":18446744073709551615})",
        Code::InvalidValue, "hold_day_rate");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_days":18446744073709551615,"threshold_day_rate":2})",
        Code::InvalidValue, "threshold_days");
}

TEST(ActorHoldRule, TheThresholdMustBeAtLeastOneDay) {
    // 0 would make every hold day a tier day: that is just a different base rate. Below 0 means
    // nothing.
    for (const char* bad : {"0", "-1", "-9223372036854775807"}) {
        expect_config_error(tiered_after(bad), Code::InvalidValue, "threshold_days");
    }
    // 1 is the smallest threshold, and it loads.
    EXPECT_TRUE(make_registry().load_config(Json::parse(tiered_after("1"))).ok());
}

TEST(ActorHoldRule, TheThresholdAndItsRateComeTogether) {
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,"threshold_days":3})",
        Code::MissingField, "threshold_day_rate");
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_day_rate":2})",
        Code::MissingField, "threshold_days");
    // A pair that is incomplete is reported before its value is range-checked.
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,"threshold_days":0})",
        Code::MissingField, "threshold_day_rate");
}

TEST(ActorHoldRule, RefusesAFieldItDoesNotDeclare) {
    // Strict loading: a misspelled threshold must not silently price without one.
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,
            "threshold_day":3,"threshold_day_rate":2})",
        Code::UnknownField, "threshold_day");
    // A field of another rule.
    expect_config_error(
        R"({"type":"actor_hold","currency":"USD","paid":true,"hold_day_rate":1,"day_rate":1})",
        Code::UnknownField, "day_rate");
}

TEST(ActorHoldRule, RefusesABadCurrency) {
    expect_config_error(
        R"({"type":"actor_hold","currency":"usd","paid":true,"hold_day_rate":10000})",
        Code::InvalidValue, "currency");
}

TEST(ActorHoldRule, ARuleRefusesAConfigForAnotherRuleType) {
    const PaymentRuleRegistry registry = make_registry();
    const PaymentConfigResult flat = registry.load_config(Json::parse(kFlat));
    ASSERT_TRUE(flat.ok());
    EXPECT_EQ(registry.find("actor_hold")->cost(flat.value(), sam({1, 3}, {2})).status().code(),
              StatusCode::InvalidArgument);
}

// ---- The contract window of ActorWork ------------------------------------------------------

TEST(ActorWorkContractWindow, ADayThatIsNotValidIsRefused) {
    ActorWork bad_start = sam({1, 3}, {2});
    bad_start.contract_start = DayIdx{};  // default-constructed: invalid
    EXPECT_EQ(code_of(price(kPlain, bad_start)), StatusCode::InvalidArgument);

    ActorWork negative_stop = sam({1, 3}, {2});
    negative_stop.contract_stop = DayIdx{-1};
    EXPECT_EQ(code_of(price(kPlain, negative_stop)), StatusCode::InvalidArgument);
}

TEST(ActorWorkContractWindow, AStopBeforeTheStartIsRefused) {
    // Start 5, stop 4: the contract would end the day before it begins.
    EXPECT_EQ(code_of(price(kPlain, sam_under_contract({1, 8}, {2}, 5, 4))),
              StatusCode::InvalidArgument);
}

TEST(ActorWorkContractWindow, AStopOnTheStartDayIsAOneDayContractAndIsFine) {
    EXPECT_TRUE(price(kPlain, sam_under_contract({1, 8}, {2}, 5, 5)).ok());
}

TEST(ActorWorkContractWindow, EitherSideMayBeOpen) {
    EXPECT_TRUE(price(kPlain, sam_under_contract({1, 8}, {2}, 5, std::nullopt)).ok());
    EXPECT_TRUE(price(kPlain, sam_under_contract({1, 8}, {2}, std::nullopt, 5)).ok());
    EXPECT_TRUE(price(kPlain, sam_under_contract({1, 8}, {2}, std::nullopt, std::nullopt)).ok());
}

TEST(ActorWorkContractWindow, EveryRuleChecksIt) {
    // The check lives in the work validation every rule runs, the flat one included.
    EXPECT_EQ(code_of(price(kFlat, sam_under_contract({1, 8}, {2}, 5, 4))),
              StatusCode::InvalidArgument);
}

TEST(ActorWorkContractWindow, AWorkingDayRuleDoesNotUseTheWindow) {
    // Whether work is inside the contract is a hard constraint for the validator; a pay rule
    // prices the days it is given. Worked day 1 is outside the contract [10, 20] and still pays
    // the flat rate: 1 * 50000 = 50000.
    EXPECT_EQ(total_of(price(kFlat, sam_under_contract({1}, {}, 10, 20))), 50000);
}
