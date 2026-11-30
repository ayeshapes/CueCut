#include "cuecut/engine/drop_and_pickup.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <vector>

// M4-06: drop and pickup. Every expected number below is worked out by hand in the comment beside
// it (minor units, whole days). None is copied from the program's output.
//
// Conventions in the comments:
//   rate 500 is the hold day rate, fee 700 the pickup fee (proposal 7.7), unless a test says so;
//   a gap of length n costs n * rate when held and fee + restart when released;
//   release is permitted when allowed and n >= min_release_days; a tie is held;
//   "day d" is a day index and a hold line covers the single day [d, d + 1).

using cuecut::engine::CostComponent;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::DropAndPickupInput;
using cuecut::engine::DropAndPickupPlan;
using cuecut::engine::GapChoice;
using cuecut::engine::GapDecision;
using cuecut::engine::Money;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }

std::vector<DayIdx> days_of(std::initializer_list<int> values) {
    std::vector<DayIdx> days;
    for (const int value : values) {
        days.push_back(DayIdx{value});
    }
    return days;
}

// Every day from `first` to `last`, both inclusive, is a shooting day.
std::vector<DayIdx> every_day(int first, int last) {
    std::vector<DayIdx> days;
    for (int day = first; day <= last; ++day) {
        days.push_back(DayIdx{day});
    }
    return days;
}

// Sam, USD, release allowed, minimum release 3, rate 500, fee 700, no re-start cost: the proposal
// 7.7 setup. Production shoots on every day 0 to 30 unless a test replaces `shooting_days`.
DropAndPickupInput sam(std::initializer_list<int> worked) {
    return DropAndPickupInput{"sam", days_of(worked),   every_day(0, 30),  true,
                              3,     Money{500, usd()}, Money{700, usd()}, Money::zero(usd())};
}

Result<DropAndPickupPlan> plan(const DropAndPickupInput& input) {
    return cuecut::engine::plan_drop_and_pickup(input);
}

// The plan, or a reported failure and nullopt, so one failing case does not end the whole run.
std::optional<DropAndPickupPlan> plan_ok(const DropAndPickupInput& input) {
    Result<DropAndPickupPlan> result = plan(input);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    if (!result.ok()) {
        return std::nullopt;
    }
    return std::move(result).value();
}

std::int64_t total_of(const DropAndPickupPlan& result) { return result.total.minor_units(); }

std::int64_t breakdown_total(const DropAndPickupPlan& result) {
    const Result<Money> total = result.breakdown.total();
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

std::vector<DayIdx> held_days_of(const DropAndPickupPlan& result) { return result.held_days(); }

StatusCode code_of(const DropAndPickupInput& input) { return plan(input).status().code(); }

// ---- A tiny seeded generator for the property test ------------------------------------------
//
// SplitMix64, written out here: the standard distributions differ between standard libraries (ADR
// 0004), so a seed would not reproduce the same cases everywhere. The constants are the published
// ones.
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    std::uint64_t next() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    // A value in [0, bound), by rejection so there is no modulo bias.
    std::uint64_t below(std::uint64_t bound) {
        const std::uint64_t limit = std::numeric_limits<std::uint64_t>::max() -
                                    (std::numeric_limits<std::uint64_t>::max() % bound);
        std::uint64_t value = next();
        while (value >= limit) {
            value = next();
        }
        return value % bound;
    }

    // A value in [low, high], both inclusive.
    std::int64_t between(std::int64_t low, std::int64_t high) {
        return low + static_cast<std::int64_t>(below(static_cast<std::uint64_t>(high - low + 1)));
    }

private:
    std::uint64_t state_;
};

}  // namespace

// ---- Nothing to decide ----------------------------------------------------------------------

TEST(DropAndPickup, NoWorkingDaysHasNoGapsAndCostsNothing) {
    // No working days: no pair of working days, so no gap and no line. Total 0.
    const auto result = plan_ok(sam({}));
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->gaps.empty());
    EXPECT_TRUE(result->breakdown.empty());
    EXPECT_EQ(total_of(*result), 0);
    EXPECT_EQ(result->total.currency(), usd());
    EXPECT_TRUE(result->held_days().empty());
}

TEST(DropAndPickup, OneWorkingDayHasNoGapsAndCostsNothing) {
    // One working day has nothing before or after it that is between two working days. Total 0,
    // however many shooting days there are before and after it.
    const auto result = plan_ok(sam({7}));
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->gaps.empty());
    EXPECT_TRUE(result->breakdown.empty());
    EXPECT_EQ(total_of(*result), 0);
}

TEST(DropAndPickup, ConsecutiveWorkingDaysHaveNoGap) {
    // Days 4 and 5 are consecutive shooting days: no shooting day strictly between them, so the
    // gap would have length 0, which is not a gap. Total 0.
    const auto result = plan_ok(sam({4, 5}));
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->gaps.empty());
    EXPECT_EQ(total_of(*result), 0);
}

TEST(DropAndPickup, WorkingDaysFarApartWithNoShootingDayBetweenThemHaveNoGap) {
    // Shooting days 2 and 5 only: days 3 and 4 are not shot, so nothing lies between 2 and 5 on
    // the shooting calendar and the length is 0. Total 0.
    DropAndPickupInput input = sam({2, 5});
    input.shooting_days = days_of({2, 5});
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->gaps.empty());
    EXPECT_EQ(total_of(*result), 0);
}

// ---- Hand-computed gaps (proposal 7.7) ------------------------------------------------------

TEST(DropAndPickup, GapBelowTheMinimumIsHeldAtTheHoldCost) {
    // Option A: works day 1 and day 4, so the gap is days 2 and 3: length 2.
    // Minimum release 3: 2 < 3, release not permitted, held: 2 * 500 = 1000.
    const auto result = plan_ok(sam({1, 4}));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    const GapDecision& gap = result->gaps[0];
    EXPECT_EQ(gap.after_day, DayIdx{1});
    EXPECT_EQ(gap.before_day, DayIdx{4});
    EXPECT_EQ(gap.days, days_of({2, 3}));
    EXPECT_EQ(gap.length, 2);
    EXPECT_FALSE(gap.release_permitted);
    EXPECT_EQ(gap.hold_cost.minor_units(), 1000);  // 2 * 500
    EXPECT_FALSE(gap.release_cost.has_value());
    EXPECT_EQ(gap.choice, GapChoice::Hold);
    EXPECT_EQ(gap.amount.minor_units(), 1000);
    EXPECT_EQ(total_of(*result), 1000);
    EXPECT_EQ(breakdown_total(*result), 1000);
}

TEST(DropAndPickup, GapAtTheMinimumIsReleasedWhenThePickupFeeIsLower) {
    // Option B: works day 1 and day 5, so the gap is days 2, 3 and 4: length 3.
    // 3 >= 3, permitted. Hold 3 * 500 = 1500, release 700 + 0 = 700. 700 < 1500: released.
    const auto result = plan_ok(sam({1, 5}));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    const GapDecision& gap = result->gaps[0];
    EXPECT_EQ(gap.length, 3);
    EXPECT_TRUE(gap.release_permitted);
    EXPECT_EQ(gap.hold_cost.minor_units(), 1500);  // 3 * 500
    ASSERT_TRUE(gap.release_cost.has_value());
    EXPECT_EQ(gap.release_cost->minor_units(), 700);  // 700 + 0
    EXPECT_EQ(gap.choice, GapChoice::Release);
    EXPECT_EQ(gap.amount.minor_units(), 700);
    EXPECT_EQ(total_of(*result), 700);
    EXPECT_TRUE(held_days_of(*result).empty());
}

TEST(DropAndPickup, ReleasedGapHasOnePickupFeeLineOverTheWholeGap) {
    // Same gap as above, days 2 to 4. One ACTOR_PICKUP_FEE line for Sam over [2, 5) of 700; no
    // hold line, since nobody is held; no re-start line, since the re-start cost is 0.
    const auto result = plan_ok(sam({1, 5}));
    ASSERT_TRUE(result.has_value());
    const auto& lines = result->breakdown.lines();
    ASSERT_EQ(lines.size(), 1U);
    EXPECT_EQ(lines[0].component(), CostComponent::ActorPickupFee);
    EXPECT_EQ(lines[0].resource_id(), "sam");
    EXPECT_EQ(lines[0].days(), DayRange::create(DayIdx{2}, DayIdx{5}).value());
    EXPECT_EQ(lines[0].amount().minor_units(), 700);
    EXPECT_EQ(breakdown_total(*result), 700);
}

TEST(DropAndPickup, HeldGapHasOneHoldLinePerShootingDay) {
    // Gap days 2 and 3, held at 500 a day: ACTOR_HOLD [2, 3) 500 and ACTOR_HOLD [3, 4) 500.
    // Sum 500 + 500 = 1000.
    const auto result = plan_ok(sam({1, 4}));
    ASSERT_TRUE(result.has_value());
    const auto& lines = result->breakdown.lines();
    ASSERT_EQ(lines.size(), 2U);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int day = 2 + static_cast<int>(i);
        EXPECT_EQ(lines[i].component(), CostComponent::ActorHold) << "line " << i;
        EXPECT_EQ(lines[i].resource_id(), "sam") << "line " << i;
        EXPECT_EQ(lines[i].days(), DayRange::create(DayIdx{day}, DayIdx{day + 1}).value())
            << "line " << i;
        EXPECT_EQ(lines[i].amount().minor_units(), 500) << "line " << i;
    }
    EXPECT_EQ(breakdown_total(*result), 1000);
    EXPECT_EQ(held_days_of(*result), days_of({2, 3}));
}

TEST(DropAndPickup, LongerGapIsReleasedAndCostsOneFeeWhateverItsLength) {
    // Gap days 2 to 5: length 4. Hold 4 * 500 = 2000, release 700. Released, 700: the fee is not
    // multiplied by the length.
    const auto result = plan_ok(sam({1, 6}));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    EXPECT_EQ(result->gaps[0].length, 4);
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*result), 700);
}

// ---- The minimum release length: the interval boundary --------------------------------------

TEST(DropAndPickup, MinimumReleaseLengthIsTheFirstReleasableLength) {
    // Minimum 3, fee 0 so that release would win on any length if it were permitted.
    // Hold is 500 a day, so release (0) is strictly cheaper than holding for every length >= 1.
    //   length 2 (works 0 and 3): 2 < 3, not permitted, held: 2 * 500 = 1000
    //   length 3 (works 0 and 4): 3 >= 3, permitted, released: 0
    //   length 4 (works 0 and 5): 4 >= 3, permitted, released: 0
    DropAndPickupInput below = sam({0, 3});
    below.pickup_fee = Money::zero(usd());
    DropAndPickupInput at = sam({0, 4});
    at.pickup_fee = Money::zero(usd());
    DropAndPickupInput above = sam({0, 5});
    above.pickup_fee = Money::zero(usd());

    const auto r_below = plan_ok(below);
    const auto r_at = plan_ok(at);
    const auto r_above = plan_ok(above);
    ASSERT_TRUE(r_below.has_value() && r_at.has_value() && r_above.has_value());
    EXPECT_EQ(r_below->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*r_below), 1000);
    EXPECT_EQ(r_at->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*r_at), 0);
    EXPECT_EQ(r_above->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*r_above), 0);
}

TEST(DropAndPickup, GapShorterThanTheMinimumIsHeldEvenWhenReleaseIsFree) {
    // Minimum 5. A gap of 4 days (works 0 and 5) cannot be released: 4 < 5. A free pickup (fee 0)
    // and a free re-start would be cheaper than the hold 4 * 500 = 2000, and are still not allowed.
    // Held: 2000, and no release cost is recorded.
    DropAndPickupInput input = sam({0, 5});
    input.min_release_days = 5;
    input.pickup_fee = Money::zero(usd());
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    EXPECT_FALSE(result->gaps[0].release_permitted);
    EXPECT_FALSE(result->gaps[0].release_cost.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 2000);  // 4 * 500
}

TEST(DropAndPickup, MinimumOfOneLetsAGapOfOneDayBeReleased) {
    // Minimum 1, fee 300: the gap is day 2 (works 1 and 3), length 1. Hold 1 * 500 = 500,
    // release 300. 300 < 500: released, 300.
    DropAndPickupInput input = sam({1, 3});
    input.min_release_days = 1;
    input.pickup_fee = Money{300, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*result), 300);
}

TEST(DropAndPickup, MinimumRaisedPastAGapHoldsAGapThatWasReleased) {
    // Spec worked value "min_release_days 4": B's gap has length 3, 3 < 4, not permitted.
    // Held: 3 * 500 = 1500 (instead of the 700 it costs at minimum 3).
    DropAndPickupInput input = sam({1, 5});
    input.min_release_days = 4;
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 1500);
}

TEST(DropAndPickup, MinimumLoweredToTwoReleasesTheTwoDayGap) {
    // Spec worked value "min_release_days 2": A's gap has length 2, 2 >= 2, permitted.
    // Hold 2 * 500 = 1000, release 700: released, 700.
    DropAndPickupInput input = sam({1, 4});
    input.min_release_days = 2;
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*result), 700);
}

TEST(DropAndPickup, NotAllowedMeansEveryGapIsHeldWhateverItsLength) {
    // release_allowed false: no gap is permitted, even a long one with a free pickup.
    // Gap days 2 to 9 (works 1 and 10): length 8, held: 8 * 500 = 4000.
    DropAndPickupInput input = sam({1, 10});
    input.release_allowed = false;
    input.pickup_fee = Money::zero(usd());
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(result->gaps[0].release_permitted);
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 4000);  // 8 * 500
}

// ---- Tie-breaking: a tie is held ------------------------------------------------------------

TEST(DropAndPickup, TieBetweenHoldAndReleaseIsHeld) {
    // Fee 1500, rate 500, gap of 3 (works 1 and 5): hold 3 * 500 = 1500, release 1500 + 0 = 1500.
    // Equal: the rule is that a tie is held. The amount is 1500 either way, so the recorded
    // choice and the lines are what show it: ACTOR_HOLD lines, and no pickup fee.
    DropAndPickupInput input = sam({1, 5});
    input.pickup_fee = Money{1500, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->gaps[0].release_permitted);
    EXPECT_EQ(result->gaps[0].hold_cost.minor_units(), 1500);
    ASSERT_TRUE(result->gaps[0].release_cost.has_value());
    EXPECT_EQ(result->gaps[0].release_cost->minor_units(), 1500);
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 1500);
    EXPECT_EQ(held_days_of(*result), days_of({2, 3, 4}));
    EXPECT_EQ(result->breakdown.lines().size(), 3U);  // three hold lines, 3 * 500
    EXPECT_EQ(result->breakdown.total_for(CostComponent::ActorPickupFee).value().minor_units(), 0);
}

TEST(DropAndPickup, TieIncludingTheRestartCostIsHeld) {
    // Fee 1000 + re-start 500 = 1500 against hold 3 * 500 = 1500: a tie, held.
    DropAndPickupInput input = sam({1, 5});
    input.pickup_fee = Money{1000, usd()};
    input.restart_cost = Money{500, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].release_cost->minor_units(), 1500);  // 1000 + 500
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 1500);
}

TEST(DropAndPickup, OneMinorUnitBelowTheTieIsReleasedAndOneAboveIsHeld) {
    // Gap of 3, hold 1500. Fee 1000 + re-start 499 = 1499 < 1500: released, 1499.
    // Fee 1000 + re-start 501 = 1501 > 1500: held, 1500.
    DropAndPickupInput below = sam({1, 5});
    below.pickup_fee = Money{1000, usd()};
    below.restart_cost = Money{499, usd()};
    DropAndPickupInput above = below;
    above.restart_cost = Money{501, usd()};

    const auto r_below = plan_ok(below);
    const auto r_above = plan_ok(above);
    ASSERT_TRUE(r_below.has_value() && r_above.has_value());
    EXPECT_EQ(r_below->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*r_below), 1499);
    EXPECT_EQ(r_above->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*r_above), 1500);
}

TEST(DropAndPickup, HoldRateAroundTheBreakEvenMatchesTheSpecValues) {
    // Spec worked values, gap of 3, fee 700: rate 233 holds 3 * 233 = 699 < 700: held, 699.
    // Rate 234 holds 3 * 234 = 702 > 700: released, 700. (Rate 233.33... is the break-even.)
    DropAndPickupInput low = sam({1, 5});
    low.hold_day_rate = Money{233, usd()};
    DropAndPickupInput high = sam({1, 5});
    high.hold_day_rate = Money{234, usd()};

    const auto r_low = plan_ok(low);
    const auto r_high = plan_ok(high);
    ASSERT_TRUE(r_low.has_value() && r_high.has_value());
    EXPECT_EQ(r_low->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*r_low), 699);
    EXPECT_EQ(r_high->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*r_high), 700);
}

TEST(DropAndPickup, ZeroCostReleaseOfAFreeHoldIsAHold) {
    // Hold rate 0 and fee 0: both cost 0, a tie, so held (0). The actor is not "released" just
    // because releasing is also free.
    DropAndPickupInput input = sam({1, 5});
    input.hold_day_rate = Money::zero(usd());
    input.pickup_fee = Money::zero(usd());
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 0);
}

// ---- Re-start cost --------------------------------------------------------------------------

TEST(DropAndPickup, RestartCostIsAddedToThePickupFeeAndHasItsOwnLine) {
    // Gap of 3 (works 1 and 5): hold 3 * 500 = 1500. Release 700 + 300 = 1000 < 1500: released.
    // Two ACTOR_PICKUP_FEE lines over [2, 5): 700 (the fee) then 300 (the re-start cost). 1000.
    DropAndPickupInput input = sam({1, 5});
    input.restart_cost = Money{300, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(result->gaps[0].release_cost->minor_units(), 1000);  // 700 + 300
    EXPECT_EQ(total_of(*result), 1000);
    const auto& lines = result->breakdown.lines();
    ASSERT_EQ(lines.size(), 2U);
    EXPECT_EQ(lines[0].component(), CostComponent::ActorPickupFee);
    EXPECT_EQ(lines[0].amount().minor_units(), 700);
    EXPECT_EQ(lines[1].component(), CostComponent::ActorPickupFee);
    EXPECT_EQ(lines[1].amount().minor_units(), 300);
    EXPECT_EQ(lines[1].days(), DayRange::create(DayIdx{2}, DayIdx{5}).value());
    EXPECT_NE(lines[0].note(), lines[1].note());
    EXPECT_EQ(breakdown_total(*result), 1000);
}

TEST(DropAndPickup, RestartCostCanMakeHoldingCheaper) {
    // Gap of 3: hold 1500. Fee 700 + re-start 900 = 1600 > 1500: held, 1500. Without the re-start
    // cost the same gap is released at 700.
    DropAndPickupInput input = sam({1, 5});
    input.restart_cost = Money{900, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 1500);
}

TEST(DropAndPickup, FreePickupStillMakesALineSoTheReleaseCanBeSeen) {
    // Fee 0, re-start 0, gap of 3: release costs 0 < 1500, released. One ACTOR_PICKUP_FEE line of
    // 0 over [2, 5), so a released gap is visible in the breakdown. No re-start line (it is 0).
    DropAndPickupInput input = sam({1, 5});
    input.pickup_fee = Money::zero(usd());
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    const auto& lines = result->breakdown.lines();
    ASSERT_EQ(lines.size(), 1U);
    EXPECT_EQ(lines[0].component(), CostComponent::ActorPickupFee);
    EXPECT_EQ(lines[0].amount().minor_units(), 0);
    EXPECT_EQ(total_of(*result), 0);
}

// ---- Several gaps, and the shooting calendar ------------------------------------------------

TEST(DropAndPickup, EachGapIsDecidedOnItsOwn) {
    // Works 0, 3, 5, 10 with every day shot. Minimum 3, rate 500, fee 700.
    //   gap 1: days 1, 2 (between 0 and 3), length 2 < 3, held: 2 * 500 = 1000
    //   gap 2: day 4 (between 3 and 5), length 1 < 3, held: 1 * 500 = 500
    //   gap 3: days 6, 7, 8, 9 (between 5 and 10), length 4: hold 2000, release 700: released, 700
    // Total 1000 + 500 + 700 = 2200. ACTOR_HOLD lines: 3 days * 500 = 1500; ACTOR_PICKUP_FEE 700.
    const auto result = plan_ok(sam({0, 3, 5, 10}));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 3U);
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(result->gaps[0].amount.minor_units(), 1000);
    EXPECT_EQ(result->gaps[1].choice, GapChoice::Hold);
    EXPECT_EQ(result->gaps[1].amount.minor_units(), 500);
    EXPECT_EQ(result->gaps[2].choice, GapChoice::Release);
    EXPECT_EQ(result->gaps[2].amount.minor_units(), 700);
    EXPECT_EQ(result->gaps[2].days, days_of({6, 7, 8, 9}));
    EXPECT_EQ(total_of(*result), 2200);  // 1000 + 500 + 700
    EXPECT_EQ(breakdown_total(*result), 2200);
    EXPECT_EQ(result->breakdown.total_for(CostComponent::ActorHold).value().minor_units(), 1500);
    EXPECT_EQ(result->breakdown.total_for(CostComponent::ActorPickupFee).value().minor_units(),
              700);
    EXPECT_EQ(held_days_of(*result), days_of({1, 2, 4}));
}

TEST(DropAndPickup, DaysBeforeTheFirstAndAfterTheLastWorkingDayCostNothing) {
    // Works 10 and 12; shooting days 0 to 30. The only gap is day 11 (length 1, held, 500).
    // Days 0 to 9 and 13 to 30 are in no gap: the total is 500, not more.
    const auto result = plan_ok(sam({10, 12}));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    EXPECT_EQ(total_of(*result), 500);  // 1 * 500
}

TEST(DropAndPickup, AGapCountsShootingDaysNotCalendarDays) {
    // Shooting days 0, 1, 2, 5, 6, 7, 8 (days 3 and 4 are a weekend). Works 0 and 8.
    // The gap is the shooting days strictly between: 1, 2, 5, 6, 7: length 5, not 7 (8 - 0 - 1).
    // 5 >= 3, permitted. Hold 5 * 500 = 2500, release 700: released, 700.
    // The line spans the whole stretch [1, 8), weekend included.
    DropAndPickupInput input = sam({0, 8});
    input.shooting_days = days_of({0, 1, 2, 5, 6, 7, 8});
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->gaps.size(), 1U);
    EXPECT_EQ(result->gaps[0].days, days_of({1, 2, 5, 6, 7}));
    EXPECT_EQ(result->gaps[0].length, 5);
    EXPECT_EQ(result->gaps[0].hold_cost.minor_units(), 2500);  // 5 * 500
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Release);
    EXPECT_EQ(total_of(*result), 700);
    ASSERT_EQ(result->breakdown.lines().size(), 1U);
    EXPECT_EQ(result->breakdown.lines()[0].days(), DayRange::create(DayIdx{1}, DayIdx{8}).value());
}

TEST(DropAndPickup, AWeekendShortensAGapBelowTheMinimum) {
    // Shooting days 0, 1, 4, 5 (days 2 and 3 not shot). Works 0 and 5: the gap is days 1 and 4,
    // length 2 (calendar distance 4 days). 2 < 3: held, 2 * 500 = 1000.
    DropAndPickupInput input = sam({0, 5});
    input.shooting_days = days_of({0, 1, 4, 5});
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].length, 2);
    EXPECT_EQ(result->gaps[0].choice, GapChoice::Hold);
    EXPECT_EQ(total_of(*result), 1000);
    // The hold lines are on the shooting days only: [1, 2) and [4, 5).
    ASSERT_EQ(result->breakdown.lines().size(), 2U);
    EXPECT_EQ(result->breakdown.lines()[1].days(), DayRange::create(DayIdx{4}, DayIdx{5}).value());
}

// ---- The maximum and overflow ---------------------------------------------------------------

TEST(DropAndPickup, LargestRepresentableHoldCostIsExact) {
    // Rate int64 max, a gap of 1 day (works 1 and 3), release not allowed: hold 1 * max = max.
    // It fits exactly: total max, no error, no wrap.
    DropAndPickupInput input = sam({1, 3});
    input.release_allowed = false;
    input.hold_day_rate = Money{kMax, usd()};
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(total_of(*result), kMax);
}

TEST(DropAndPickup, HoldCostThatDoesNotFitIsAnErrorEvenWhenReleaseIsCheaper) {
    // Rate int64 max and a gap of 2 days: 2 * max overflows. Not clamped, not skipped because the
    // release (700) would win: the cost of the option cannot be known, so InvalidArgument.
    DropAndPickupInput input = sam({1, 4});
    input.min_release_days = 1;
    input.hold_day_rate = Money{kMax, usd()};
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, TotalThatDoesNotFitIsAnError) {
    // Two gaps of 1 day (works 1, 3, 5), minimum 1. Rate max: hold = max; fee 2^62 =
    // 4611686018427387904, so release = 2^62 < max and each gap is released at 2^62. Total 2 * 2^62
    // = 2^63 = max + 1: does not fit, InvalidArgument.
    DropAndPickupInput input = sam({1, 3, 5});
    input.min_release_days = 1;
    input.hold_day_rate = Money{kMax, usd()};
    input.pickup_fee = Money{std::int64_t{1} << 62, usd()};
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, ReleaseCostThatDoesNotFitIsAnError) {
    // Fee max and re-start 1: fee + re-start = max + 1 does not fit. InvalidArgument.
    DropAndPickupInput input = sam({1, 5});
    input.pickup_fee = Money{kMax, usd()};
    input.restart_cost = Money{1, usd()};
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, LongestGapOfTheDayIndexRangeIsPriced) {
    // Works day 0 and day 100000: 99999 shooting days between. Hold 99999 * 500 = 49999500;
    // release 700: released, 700. Large, not special.
    DropAndPickupInput input = sam({0, 100000});
    input.shooting_days = every_day(0, 100000);
    const auto result = plan_ok(input);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->gaps[0].length, 99999);
    EXPECT_EQ(result->gaps[0].hold_cost.minor_units(), 49999500);  // 99999 * 500
    EXPECT_EQ(total_of(*result), 700);
}

// ---- Invalid input --------------------------------------------------------------------------

TEST(DropAndPickup, EmptyActorIdIsInvalid) {
    DropAndPickupInput input = sam({1, 5});
    input.actor_id = "";
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, EmptyActorIdIsInvalidEvenWithNoGaps) {
    DropAndPickupInput input = sam({});
    input.actor_id = "";
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, MinimumReleaseLengthBelowOneIsInvalid) {
    DropAndPickupInput zero = sam({1, 5});
    zero.min_release_days = 0;
    DropAndPickupInput negative = sam({1, 5});
    negative.min_release_days = -1;
    EXPECT_EQ(code_of(zero), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(negative), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, NegativeAmountsAreInvalid) {
    DropAndPickupInput rate = sam({1, 5});
    rate.hold_day_rate = Money{-1, usd()};
    DropAndPickupInput fee = sam({1, 5});
    fee.pickup_fee = Money{-1, usd()};
    DropAndPickupInput restart = sam({1, 5});
    restart.restart_cost = Money{-1, usd()};
    EXPECT_EQ(code_of(rate), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(fee), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(restart), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, MixedCurrenciesAreInvalid) {
    DropAndPickupInput fee = sam({1, 5});
    fee.pickup_fee = Money{700, eur()};
    DropAndPickupInput restart = sam({1, 5});
    restart.restart_cost = Money::zero(eur());
    EXPECT_EQ(code_of(fee), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(restart), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, InvalidInputIsRefusedEvenWhenThereAreNoGaps) {
    // One working day has no gap, but a negative rate is still a bad input, not silently unused.
    DropAndPickupInput input = sam({3});
    input.hold_day_rate = Money{-5, usd()};
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, WorkingDaysThatAreNotStrictlyIncreasingAreInvalid) {
    EXPECT_EQ(code_of(sam({5, 1})), StatusCode::InvalidArgument);  // decreasing
    EXPECT_EQ(code_of(sam({1, 1})), StatusCode::InvalidArgument);  // repeated
}

TEST(DropAndPickup, InvalidDayIndexIsInvalid) {
    DropAndPickupInput worked = sam({});
    worked.days_worked = {DayIdx{}};  // default-constructed: -1
    DropAndPickupInput shooting = sam({1, 5});
    shooting.shooting_days = {DayIdx{-1}, DayIdx{1}, DayIdx{5}};
    EXPECT_EQ(code_of(worked), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(shooting), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, ShootingDaysThatAreNotStrictlyIncreasingAreInvalid) {
    DropAndPickupInput unsorted = sam({1, 5});
    unsorted.shooting_days = days_of({1, 5, 3});
    DropAndPickupInput repeated = sam({1, 5});
    repeated.shooting_days = days_of({1, 3, 3, 5});
    EXPECT_EQ(code_of(unsorted), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(repeated), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, WorkingDayThatIsNotAShootingDayIsInvalid) {
    DropAndPickupInput input = sam({1, 5});
    input.shooting_days = days_of({1, 2, 3, 4});  // day 5 is not shot
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

TEST(DropAndPickup, ASingleWorkingDayThatIsNotShotIsInvalid) {
    DropAndPickupInput input = sam({9});
    input.shooting_days = days_of({1, 2});
    EXPECT_EQ(code_of(input), StatusCode::InvalidArgument);
}

// ---- Determinism ----------------------------------------------------------------------------

TEST(DropAndPickup, SameInputGivesTheSamePlan) {
    const DropAndPickupInput input = sam({0, 3, 5, 10, 20});
    const auto first = plan_ok(input);
    const auto second = plan_ok(input);
    ASSERT_TRUE(first.has_value() && second.has_value());
    ASSERT_EQ(first->gaps.size(), second->gaps.size());
    for (std::size_t i = 0; i < first->gaps.size(); ++i) {
        EXPECT_EQ(first->gaps[i].choice, second->gaps[i].choice) << "gap " << i;
        EXPECT_EQ(first->gaps[i].amount, second->gaps[i].amount) << "gap " << i;
        EXPECT_EQ(first->gaps[i].days, second->gaps[i].days) << "gap " << i;
    }
    EXPECT_EQ(first->total, second->total);
    EXPECT_EQ(first->breakdown.lines(), second->breakdown.lines());
}

// ---- The dynamic program against brute force ------------------------------------------------

namespace {

struct BruteGap {
    std::int64_t length;
    bool permitted;
};

// Every gap of `input`, found the slow way: for each pair of adjacent working days, count the
// shooting days strictly between them. No shared code with the engine.
std::vector<BruteGap> brute_gaps(const DropAndPickupInput& input) {
    std::vector<BruteGap> gaps;
    for (std::size_t i = 1; i < input.days_worked.size(); ++i) {
        const int low = input.days_worked[i - 1].value();
        const int high = input.days_worked[i].value();
        const auto length =
            std::count_if(input.shooting_days.begin(), input.shooting_days.end(),
                          [&](DayIdx day) { return day.value() > low && day.value() < high; });
        if (length > 0) {
            gaps.push_back({length, input.release_allowed && length >= input.min_release_days});
        }
    }
    return gaps;
}

struct BruteResult {
    std::int64_t best_total;
    // Among the cheapest combinations, the fewest releases.
    int fewest_releases;
};

// Tries every hold-or-release combination (a bit set in `mask` releases that gap), skips the ones
// that release a gap that may not be released, and returns the cheapest total.
BruteResult brute_force(const std::vector<BruteGap>& gaps, std::int64_t rate, std::int64_t fee,
                        std::int64_t restart) {
    BruteResult best{std::numeric_limits<std::int64_t>::max(), 0};
    for (std::uint32_t mask = 0; mask < (std::uint32_t{1} << gaps.size()); ++mask) {
        std::int64_t total = 0;
        int releases = 0;
        bool legal = true;
        for (std::size_t g = 0; g < gaps.size(); ++g) {
            if ((mask >> g) & 1U) {
                if (!gaps[g].permitted) {
                    legal = false;
                    break;
                }
                total += fee + restart;
                ++releases;
            } else {
                total += gaps[g].length * rate;
            }
        }
        if (!legal) {
            continue;
        }
        if (total < best.best_total ||
            (total == best.best_total && releases < best.fewest_releases)) {
            best = {total, releases};
        }
    }
    return best;
}

constexpr std::uint64_t kDefaultSeed = 0xC0FFEE2026ULL;
constexpr int kCases = 3000;

std::uint64_t property_seed() {
    // CUECUT_PROPERTY_SEED reproduces a logged run. Parsed with strtoull: no exceptions.
    if (const char* text = std::getenv("CUECUT_PROPERTY_SEED"); text != nullptr && *text != '\0') {
        return std::strtoull(text, nullptr, 0);
    }
    return kDefaultSeed;
}

}  // namespace

TEST(DropAndPickup, DynamicProgramMatchesBruteForceOverEveryHoldOrReleaseCombination) {
    const std::uint64_t seed = property_seed();
    // The seed is logged, and kept in the test report, so a failure can be replayed with
    // CUECUT_PROPERTY_SEED=<seed>.
    std::cout << "[ seed     ] DropAndPickup property test seed = " << seed << "\n";
    RecordProperty("seed", std::to_string(seed));

    SplitMix64 rng(seed);
    for (int c = 0; c < kCases; ++c) {
        // Each case has its own seed, so one failing case can be replayed alone.
        const std::uint64_t case_seed = rng.next();
        SCOPED_TRACE("seed=" + std::to_string(seed) + " case=" + std::to_string(c) +
                     " case_seed=" + std::to_string(case_seed));
        SplitMix64 g(case_seed);

        // Shooting days: day 0 to 40, each shot with probability 3/4.
        std::vector<DayIdx> shooting;
        for (int day = 0; day <= 40; ++day) {
            if (g.below(4) != 0) {
                shooting.push_back(DayIdx{day});
            }
        }
        // Working days: walk along the shooting days, jumping 1 to 9 shooting days at a time, so
        // adjacent working days are at most 8 shooting days apart: a gap is 0 to 8 days. At most
        // 9 working days, so at most 8 gaps and 256 combinations.
        DropAndPickupInput input = sam({});
        input.shooting_days = shooting;
        const std::size_t worked_count = static_cast<std::size_t>(g.between(0, 9));
        std::size_t at = static_cast<std::size_t>(g.below(4));
        while (input.days_worked.size() < worked_count && at < shooting.size()) {
            input.days_worked.push_back(shooting[at]);
            at += static_cast<std::size_t>(g.between(1, 9));
        }

        // Small rates, so that ties between hold and release are common.
        const std::int64_t rate = g.between(0, 20);
        const std::int64_t fee = g.between(0, 60);
        const std::int64_t restart = g.between(0, 30);
        input.release_allowed = g.below(5) != 0;  // 4 in 5
        input.min_release_days = static_cast<std::int32_t>(g.between(1, 6));
        input.hold_day_rate = Money{rate, usd()};
        input.pickup_fee = Money{fee, usd()};
        input.restart_cost = Money{restart, usd()};

        const std::vector<BruteGap> gaps = brute_gaps(input);
        const BruteResult expected = brute_force(gaps, rate, fee, restart);

        const auto result = plan_ok(input);
        ASSERT_TRUE(result.has_value());
        ASSERT_EQ(result->gaps.size(), gaps.size());

        // The cheapest total, and the same in the breakdown.
        const std::int64_t want = gaps.empty() ? 0 : expected.best_total;
        EXPECT_EQ(total_of(*result), want);
        EXPECT_EQ(breakdown_total(*result), want);

        // The plan is legal, prices each gap as its choice says, and is the tie-break winner:
        // among the cheapest combinations it releases the fewest gaps.
        int releases = 0;
        std::int64_t summed = 0;
        for (std::size_t i = 0; i < gaps.size(); ++i) {
            const GapDecision& gap = result->gaps[i];
            EXPECT_EQ(gap.length, gaps[i].length) << "gap " << i;
            EXPECT_EQ(gap.release_permitted, gaps[i].permitted) << "gap " << i;
            if (gap.choice == GapChoice::Release) {
                EXPECT_TRUE(gaps[i].permitted) << "gap " << i << " released but not permitted";
                EXPECT_EQ(gap.amount.minor_units(), fee + restart) << "gap " << i;
                ++releases;
            } else {
                EXPECT_EQ(gap.amount.minor_units(), gaps[i].length * rate) << "gap " << i;
            }
            summed += gap.amount.minor_units();
        }
        EXPECT_EQ(summed, want);
        if (!gaps.empty()) {
            EXPECT_EQ(releases, expected.fewest_releases);
        }
    }
}
