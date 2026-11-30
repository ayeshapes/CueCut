#include "cuecut/engine/cost_breakdown.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using cuecut::engine::add;
using cuecut::engine::component_name;
using cuecut::engine::ComponentDelta;
using cuecut::engine::ComponentTotal;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::CostDiff;
using cuecut::engine::CostLine;
using cuecut::engine::CostLineSpec;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::diff;
using cuecut::engine::kCostComponents;
using cuecut::engine::Money;
using cuecut::engine::ResourceDelta;
using cuecut::engine::ResourceTotal;
using cuecut::engine::Result;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::subtract;

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }
Currency jpy() { return Currency::create("JPY").value(); }

Money usd_amount(std::int64_t minor) { return Money{minor, usd()}; }

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }

CostLineSpec spec(CostComponent component, const std::string& resource, int start, int end,
                  std::int64_t minor, const std::string& note = "") {
    return CostLineSpec{component, resource, days(start, end), usd_amount(minor), note};
}

void add_line(CostBreakdown& breakdown, CostLineSpec line) {
    const Status status = breakdown.add_line(std::move(line));
    ASSERT_TRUE(status.ok()) << status.to_string();
}

// A hand-built breakdown. Totals, worked out by hand:
//
//   component        lines                          total
//   ActorWorking     sam 50000 + 50000, ana 80000   180000
//   ActorHold        sam 50000                       50000
//   ActorPickupFee   sam 70000                       70000
//   Location         stage1 120000, beach 300000    420000
//   CompanyMove      beach 45000                     45000
//   Overtime         ana 12000                       12000
//                                                   -------
//                                                   777000
//
//   resource   lines                                  total
//   ana        working 80000 + overtime 12000          92000
//   beach      location 300000 + move 45000           345000
//   sam        working 100000 + hold 50000 + pickup    220000
//   stage1     location 120000                        120000
//                                                     ------
//                                                     777000
CostBreakdown hand_built() {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::ActorWorking, "sam", 0, 1, 50000, "Sam works day 1"));
    add_line(b, spec(CostComponent::ActorWorking, "sam", 1, 2, 50000, "Sam works day 2"));
    add_line(b, spec(CostComponent::ActorWorking, "ana", 0, 1, 80000, "Ana works day 1"));
    add_line(b, spec(CostComponent::ActorHold, "sam", 2, 4, 50000, "Sam held for 2 days"));
    add_line(b, spec(CostComponent::ActorPickupFee, "sam", 4, 5, 70000, "Sam picked up again"));
    add_line(b, spec(CostComponent::Location, "stage1", 0, 2, 120000, "Stage 1 for 2 days"));
    add_line(b, spec(CostComponent::Location, "beach", 2, 3, 300000, "Beach for a day"));
    add_line(b, spec(CostComponent::CompanyMove, "beach", 2, 3, 45000, "Move to the beach"));
    add_line(b, spec(CostComponent::Overtime, "ana", 0, 1, 12000, "Ana overtime on day 1"));
    return b;
}

// `hand_built()` after a change: Sam is released (no hold line), Ana's overtime grows by 8000,
// and a second stage costs 30000.
CostBreakdown hand_built_changed() {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::ActorWorking, "sam", 0, 1, 50000));
    add_line(b, spec(CostComponent::ActorWorking, "sam", 1, 2, 50000));
    add_line(b, spec(CostComponent::ActorWorking, "ana", 0, 1, 80000));
    add_line(b, spec(CostComponent::ActorPickupFee, "sam", 4, 5, 70000));
    add_line(b, spec(CostComponent::Location, "stage1", 0, 2, 120000));
    add_line(b, spec(CostComponent::Location, "beach", 2, 3, 300000));
    add_line(b, spec(CostComponent::Location, "stage2", 5, 6, 30000));
    add_line(b, spec(CostComponent::CompanyMove, "beach", 2, 3, 45000));
    add_line(b, spec(CostComponent::Overtime, "ana", 0, 1, 20000));
    return b;
}

ComponentTotal component_total(CostComponent component, std::int64_t minor) {
    return ComponentTotal{component, usd_amount(minor)};
}

ResourceTotal resource_total(const std::string& id, std::int64_t minor) {
    return ResourceTotal{id, usd_amount(minor)};
}

}  // namespace

// ---- Empty breakdown -----------------------------------------------------------------------

TEST(CostBreakdown, EmptyBreakdownHasNoLinesAndAZeroTotalInItsCurrency) {
    const CostBreakdown empty{jpy()};
    EXPECT_TRUE(empty.empty());
    EXPECT_TRUE(empty.lines().empty());
    EXPECT_EQ(empty.currency(), jpy());
    ASSERT_TRUE(empty.total().ok());
    EXPECT_EQ(empty.total().value(), Money::zero(jpy()));
}

TEST(CostBreakdown, EmptyBreakdownHasNoComponentOrResourceTotals) {
    const CostBreakdown empty{usd()};
    ASSERT_TRUE(empty.component_totals().ok());
    EXPECT_TRUE(empty.component_totals().value().empty());
    ASSERT_TRUE(empty.resource_totals().ok());
    EXPECT_TRUE(empty.resource_totals().value().empty());
}

TEST(CostBreakdown, EmptyBreakdownTotalsAreZeroForAnyComponentOrResource) {
    const CostBreakdown empty{usd()};
    for (const CostComponent component : kCostComponents) {
        EXPECT_EQ(empty.total_for(component).value(), Money::zero(usd()));
    }
    EXPECT_EQ(empty.total_for_resource("sam").value(), Money::zero(usd()));
}

TEST(CostBreakdown, EmptyBreakdownsAddSubtractAndDiffToNothing) {
    const CostBreakdown a{usd()};
    const CostBreakdown b{usd()};
    EXPECT_TRUE(add(a, b).value().empty());
    EXPECT_TRUE(subtract(a, b).value().empty());

    const CostDiff d = diff(a, b).value();
    EXPECT_EQ(d.before_total, Money::zero(usd()));
    EXPECT_EQ(d.after_total, Money::zero(usd()));
    EXPECT_EQ(d.total_delta, Money::zero(usd()));
    EXPECT_TRUE(d.components.empty());
    EXPECT_TRUE(d.resources.empty());
}

// ---- Lines ---------------------------------------------------------------------------------

TEST(CostBreakdown, KeepsLinesInTheOrderTheyWereAddedWithAllTheirFields) {
    const CostBreakdown b = hand_built();
    ASSERT_EQ(b.lines().size(), 9U);
    const CostLine& first = b.lines().front();
    EXPECT_EQ(first.component(), CostComponent::ActorWorking);
    EXPECT_EQ(first.resource_id(), "sam");
    EXPECT_EQ(first.days(), days(0, 1));
    EXPECT_EQ(first.amount(), usd_amount(50000));
    EXPECT_EQ(first.note(), "Sam works day 1");
    EXPECT_EQ(b.lines().back().component(), CostComponent::Overtime);
    EXPECT_EQ(b.lines()[3].days(), days(2, 4));  // a day range, not only a single day
}

TEST(CostBreakdown, AcceptsNegativeAndZeroAmountsAndAnEmptyNote) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::Location, "stage1", 0, 1, -500, ""));
    add_line(b, spec(CostComponent::Location, "stage1", 1, 2, 0, ""));
    EXPECT_EQ(b.total().value(), usd_amount(-500));
}

TEST(CostBreakdown, RejectsALineInAnotherCurrencyAndStaysUnchanged) {
    CostBreakdown b = hand_built();
    const std::vector<CostLine> before = b.lines();

    const Status status = b.add_line(CostLineSpec{CostComponent::ActorWorking, "sam", days(0, 1),
                                                  Money{50000, eur()}, "wrong currency"});
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(b.lines(), before);
    EXPECT_EQ(b.total().value(), usd_amount(777000));
}

TEST(CostBreakdown, RejectsAZeroAmountInAnotherCurrencyToo) {
    // A zero is not a wildcard: it has a currency like any other amount.
    CostBreakdown b{usd()};
    const Status status = b.add_line(
        CostLineSpec{CostComponent::Location, "stage1", days(0, 1), Money::zero(jpy()), ""});
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(b.empty());
}

TEST(CostBreakdown, CurrencyErrorNamesBothCurrencies) {
    CostBreakdown b{usd()};
    const Status status = b.add_line(
        CostLineSpec{CostComponent::Location, "stage1", days(0, 1), Money{1, jpy()}, ""});
    const std::string context = status.context().value_or("");
    EXPECT_NE(context.find("USD"), std::string::npos) << context;
    EXPECT_NE(context.find("JPY"), std::string::npos) << context;
}

TEST(CostBreakdown, RejectsAnEmptyResourceIdAnEmptyDayRangeAndAnUnknownComponent) {
    CostBreakdown b{usd()};
    EXPECT_EQ(b.add_line(spec(CostComponent::Location, "", 0, 1, 100)).code(),
              StatusCode::InvalidArgument);
    EXPECT_EQ(b.add_line(spec(CostComponent::Location, "stage1", 3, 3, 100)).code(),
              StatusCode::InvalidArgument);
    EXPECT_EQ(b.add_line(spec(static_cast<CostComponent>(99), "stage1", 0, 1, 100)).code(),
              StatusCode::InvalidArgument);
    EXPECT_TRUE(b.empty());
}

TEST(CostBreakdown, ComponentNamesAreStable) {
    EXPECT_EQ(component_name(CostComponent::ActorWorking), "ACTOR_WORKING");
    EXPECT_EQ(component_name(CostComponent::ActorHold), "ACTOR_HOLD");
    EXPECT_EQ(component_name(CostComponent::ActorPickupFee), "ACTOR_PICKUP_FEE");
    EXPECT_EQ(component_name(CostComponent::Location), "LOCATION");
    EXPECT_EQ(component_name(CostComponent::CompanyMove), "COMPANY_MOVE");
    EXPECT_EQ(component_name(CostComponent::Overtime), "OVERTIME");
    EXPECT_EQ(component_name(static_cast<CostComponent>(99)), "UNKNOWN");
}

TEST(CostBreakdown, ComponentValuesAreStable) {
    EXPECT_EQ(static_cast<int>(CostComponent::ActorWorking), 0);
    EXPECT_EQ(static_cast<int>(CostComponent::ActorHold), 1);
    EXPECT_EQ(static_cast<int>(CostComponent::ActorPickupFee), 2);
    EXPECT_EQ(static_cast<int>(CostComponent::Location), 3);
    EXPECT_EQ(static_cast<int>(CostComponent::CompanyMove), 4);
    EXPECT_EQ(static_cast<int>(CostComponent::Overtime), 5);
}

// ---- Totals on a hand-built breakdown ------------------------------------------------------

TEST(CostBreakdown, TotalIsTheSumOfEveryLine) {
    EXPECT_EQ(hand_built().total().value(), usd_amount(777000));
}

TEST(CostBreakdown, TotalsByComponent) {
    const CostBreakdown b = hand_built();
    EXPECT_EQ(b.total_for(CostComponent::ActorWorking).value(), usd_amount(180000));
    EXPECT_EQ(b.total_for(CostComponent::ActorHold).value(), usd_amount(50000));
    EXPECT_EQ(b.total_for(CostComponent::ActorPickupFee).value(), usd_amount(70000));
    EXPECT_EQ(b.total_for(CostComponent::Location).value(), usd_amount(420000));
    EXPECT_EQ(b.total_for(CostComponent::CompanyMove).value(), usd_amount(45000));
    EXPECT_EQ(b.total_for(CostComponent::Overtime).value(), usd_amount(12000));
}

TEST(CostBreakdown, ComponentTotalsListEveryComponentInEnumeratorOrder) {
    const std::vector<ComponentTotal> expected{
        component_total(CostComponent::ActorWorking, 180000),
        component_total(CostComponent::ActorHold, 50000),
        component_total(CostComponent::ActorPickupFee, 70000),
        component_total(CostComponent::Location, 420000),
        component_total(CostComponent::CompanyMove, 45000),
        component_total(CostComponent::Overtime, 12000),
    };
    EXPECT_EQ(hand_built().component_totals().value(), expected);
}

TEST(CostBreakdown, ComponentTotalsOmitComponentsWithNoLines) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::Overtime, "ana", 0, 1, 100));
    add_line(b, spec(CostComponent::ActorWorking, "ana", 0, 1, 900));
    const std::vector<ComponentTotal> expected{
        component_total(CostComponent::ActorWorking, 900),
        component_total(CostComponent::Overtime, 100),
    };
    EXPECT_EQ(b.component_totals().value(), expected);
}

TEST(CostBreakdown, AComponentWhoseLinesSumToZeroIsStillListed) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::Location, "stage1", 0, 1, 500));
    add_line(b, spec(CostComponent::Location, "stage1", 1, 2, -500));
    const std::vector<ComponentTotal> expected{component_total(CostComponent::Location, 0)};
    EXPECT_EQ(b.component_totals().value(), expected);
}

TEST(CostBreakdown, TotalsByResource) {
    const CostBreakdown b = hand_built();
    EXPECT_EQ(b.total_for_resource("ana").value(), usd_amount(92000));
    EXPECT_EQ(b.total_for_resource("beach").value(), usd_amount(345000));
    EXPECT_EQ(b.total_for_resource("sam").value(), usd_amount(220000));
    EXPECT_EQ(b.total_for_resource("stage1").value(), usd_amount(120000));
    EXPECT_EQ(b.total_for_resource("nobody").value(), Money::zero(usd()));
}

TEST(CostBreakdown, ResourceTotalsAreSortedByIdAndAddUpToTheTotal) {
    const std::vector<ResourceTotal> expected{
        resource_total("ana", 92000),
        resource_total("beach", 345000),
        resource_total("sam", 220000),
        resource_total("stage1", 120000),
    };
    EXPECT_EQ(hand_built().resource_totals().value(), expected);
}

TEST(CostBreakdown, ResourceIdsAreMatchedExactly) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::ActorWorking, "Sam", 0, 1, 100));
    add_line(b, spec(CostComponent::ActorWorking, "sam", 0, 1, 200));
    EXPECT_EQ(b.total_for_resource("sam").value(), usd_amount(200));
    EXPECT_EQ(b.total_for_resource("Sam").value(), usd_amount(100));
    EXPECT_EQ(b.resource_totals().value().size(), 2U);
}

TEST(CostBreakdown, TotalsOfAZeroExponentCurrencyStayInThatCurrency) {
    CostBreakdown b{jpy()};
    ASSERT_TRUE(b.add_line(CostLineSpec{CostComponent::Location, "stage1", days(0, 1),
                                        Money{1500, jpy()}, ""})
                    .ok());
    ASSERT_TRUE(
        b.add_line(CostLineSpec{CostComponent::Overtime, "ana", days(0, 1), Money{250, jpy()}, ""})
            .ok());
    EXPECT_EQ(b.total().value(), (Money{1750, jpy()}));
}

TEST(CostBreakdown, TotalOverflowIsAnErrorNotAWrap) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::Location, "stage1", 0, 1, kMax));
    add_line(b, spec(CostComponent::Location, "stage2", 0, 1, 1));

    EXPECT_EQ(b.total().status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(b.total_for(CostComponent::Location).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(b.component_totals().status().code(), StatusCode::InvalidArgument);
    // Different resources: each resource's own total is fine, the grand total is not.
    EXPECT_EQ(b.total_for_resource("stage1").value(), usd_amount(kMax));
    EXPECT_TRUE(b.resource_totals().ok());
}

TEST(CostBreakdown, TotalForRejectsAnUnknownComponent) {
    EXPECT_EQ(CostBreakdown{usd()}.total_for(static_cast<CostComponent>(99)).status().code(),
              StatusCode::InvalidArgument);
}

// ---- add and subtract ----------------------------------------------------------------------

TEST(CostBreakdown, AddJoinsTheLinesOfBothInOrder) {
    const CostBreakdown a = hand_built();
    const CostBreakdown b = hand_built_changed();
    const CostBreakdown sum = add(a, b).value();

    ASSERT_EQ(sum.lines().size(), a.lines().size() + b.lines().size());
    EXPECT_EQ(sum.lines().front(), a.lines().front());
    EXPECT_EQ(sum.lines()[a.lines().size()], b.lines().front());
    EXPECT_EQ(sum.lines().back(), b.lines().back());
    EXPECT_EQ(sum.currency(), usd());
}

TEST(CostBreakdown, AddTotalsAreTheSumOfTheTotals) {
    const CostBreakdown a = hand_built();
    const CostBreakdown b = hand_built_changed();
    const CostBreakdown sum = add(a, b).value();

    EXPECT_EQ(sum.total().value(), usd_amount(777000 + 765000));
    EXPECT_EQ(sum.total_for(CostComponent::ActorHold).value(), usd_amount(50000));
    EXPECT_EQ(sum.total_for(CostComponent::Overtime).value(), usd_amount(12000 + 20000));
    EXPECT_EQ(sum.total_for_resource("sam").value(), usd_amount(220000 + 170000));
    EXPECT_EQ(sum.total_for_resource("stage2").value(), usd_amount(30000));
}

TEST(CostBreakdown, AddLeavesBothOperandsUnchanged) {
    const CostBreakdown a = hand_built();
    const CostBreakdown b = hand_built_changed();
    const std::vector<CostLine> a_lines = a.lines();
    const std::vector<CostLine> b_lines = b.lines();
    ASSERT_TRUE(add(a, b).ok());
    ASSERT_TRUE(subtract(a, b).ok());
    EXPECT_EQ(a.lines(), a_lines);
    EXPECT_EQ(b.lines(), b_lines);
}

TEST(CostBreakdown, AddWithAnEmptyBreakdownChangesNothing) {
    const CostBreakdown a = hand_built();
    EXPECT_EQ(add(a, CostBreakdown{usd()}).value().lines(), a.lines());
    EXPECT_EQ(add(CostBreakdown{usd()}, a).value().lines(), a.lines());
}

TEST(CostBreakdown, AddAllowsATotalThatOnlyOverflowsWhenAsked) {
    // Joining lines adds no money, so it cannot overflow; the total reports it.
    CostBreakdown a{usd()};
    CostBreakdown b{usd()};
    add_line(a, spec(CostComponent::Location, "stage1", 0, 1, kMax));
    add_line(b, spec(CostComponent::Location, "stage1", 1, 2, kMax));
    const Result<CostBreakdown> sum = add(a, b);
    ASSERT_TRUE(sum.ok());
    EXPECT_EQ(sum.value().total().status().code(), StatusCode::InvalidArgument);
}

TEST(CostBreakdown, SubtractTotalsAreTheDifferenceOfTheTotals) {
    const CostBreakdown a = hand_built();
    const CostBreakdown b = hand_built_changed();
    const CostBreakdown difference = subtract(a, b).value();

    EXPECT_EQ(difference.total().value(), usd_amount(777000 - 765000));
    EXPECT_EQ(difference.total_for(CostComponent::ActorHold).value(), usd_amount(50000));
    EXPECT_EQ(difference.total_for(CostComponent::Location).value(), usd_amount(420000 - 450000));
    EXPECT_EQ(difference.total_for(CostComponent::Overtime).value(), usd_amount(12000 - 20000));
    EXPECT_EQ(difference.total_for_resource("stage2").value(), usd_amount(-30000));
}

TEST(CostBreakdown, SubtractAppendsTheOtherLinesAsCredits) {
    const CostBreakdown a = hand_built();
    const CostBreakdown b = hand_built_changed();
    const CostBreakdown difference = subtract(a, b).value();

    ASSERT_EQ(difference.lines().size(), a.lines().size() + b.lines().size());
    const CostLine& credit = difference.lines()[a.lines().size()];
    const CostLine& original = b.lines().front();
    EXPECT_EQ(credit.component(), original.component());
    EXPECT_EQ(credit.resource_id(), original.resource_id());
    EXPECT_EQ(credit.days(), original.days());
    EXPECT_EQ(credit.note(), original.note());
    EXPECT_EQ(credit.amount(), usd_amount(-original.amount().minor_units()));
}

TEST(CostBreakdown, SubtractingABreakdownFromItselfTotalsZero) {
    const CostBreakdown a = hand_built();
    const CostBreakdown difference = subtract(a, a).value();
    EXPECT_EQ(difference.total().value(), Money::zero(usd()));
    for (const CostComponent component : kCostComponents) {
        EXPECT_EQ(difference.total_for(component).value(), Money::zero(usd()));
    }
    EXPECT_EQ(difference.total_for_resource("sam").value(), Money::zero(usd()));
}

TEST(CostBreakdown, SubtractingFromAnEmptyBreakdownNegatesEverything) {
    const CostBreakdown negative = subtract(CostBreakdown{usd()}, hand_built()).value();
    EXPECT_EQ(negative.total().value(), usd_amount(-777000));
    EXPECT_EQ(negative.total_for(CostComponent::Location).value(), usd_amount(-420000));
}

TEST(CostBreakdown, SubtractFailsWhenANegationOverflows) {
    CostBreakdown b{usd()};
    add_line(b, spec(CostComponent::Location, "stage1", 0, 1, kMin));
    EXPECT_EQ(subtract(CostBreakdown{usd()}, b).status().code(), StatusCode::InvalidArgument);
}

TEST(CostBreakdown, AddSubtractAndDiffRejectDifferentCurrencies) {
    const CostBreakdown dollars{usd()};
    const CostBreakdown euros{eur()};
    EXPECT_EQ(add(dollars, euros).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(subtract(dollars, euros).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(diff(dollars, euros).status().code(), StatusCode::InvalidArgument);
}

// ---- diff ----------------------------------------------------------------------------------

TEST(CostBreakdown, DiffOfTwoBreakdownsListsWhatChangedByComponent) {
    const CostDiff d = diff(hand_built(), hand_built_changed()).value();

    EXPECT_EQ(d.before_total, usd_amount(777000));
    EXPECT_EQ(d.after_total, usd_amount(765000));
    EXPECT_EQ(d.total_delta, usd_amount(-12000));

    // Unchanged components (working, pickup fee, company move) are left out.
    const std::vector<ComponentDelta> expected{
        ComponentDelta{CostComponent::ActorHold, usd_amount(50000), usd_amount(0),
                       usd_amount(-50000)},
        ComponentDelta{CostComponent::Location, usd_amount(420000), usd_amount(450000),
                       usd_amount(30000)},
        ComponentDelta{CostComponent::Overtime, usd_amount(12000), usd_amount(20000),
                       usd_amount(8000)},
    };
    EXPECT_EQ(d.components, expected);
}

TEST(CostBreakdown, DiffOfTwoBreakdownsListsWhatChangedByResource) {
    const CostDiff d = diff(hand_built(), hand_built_changed()).value();

    // beach and stage1 are unchanged; the rest are sorted by id. stage2 is new, so it was 0.
    const std::vector<ResourceDelta> expected{
        ResourceDelta{"ana", usd_amount(92000), usd_amount(100000), usd_amount(8000)},
        ResourceDelta{"sam", usd_amount(220000), usd_amount(170000), usd_amount(-50000)},
        ResourceDelta{"stage2", usd_amount(0), usd_amount(30000), usd_amount(30000)},
    };
    EXPECT_EQ(d.resources, expected);
}

TEST(CostBreakdown, DiffInTheOtherDirectionNegatesEveryDelta) {
    const CostDiff forward = diff(hand_built(), hand_built_changed()).value();
    const CostDiff backward = diff(hand_built_changed(), hand_built()).value();

    EXPECT_EQ(backward.total_delta, usd_amount(12000));
    ASSERT_EQ(backward.components.size(), forward.components.size());
    for (std::size_t i = 0; i < forward.components.size(); ++i) {
        EXPECT_EQ(backward.components[i].component, forward.components[i].component);
        EXPECT_EQ(backward.components[i].delta.minor_units(),
                  -forward.components[i].delta.minor_units());
    }
    ASSERT_EQ(backward.resources.size(), forward.resources.size());
    for (std::size_t i = 0; i < forward.resources.size(); ++i) {
        EXPECT_EQ(backward.resources[i].resource_id, forward.resources[i].resource_id);
        EXPECT_EQ(backward.resources[i].delta.minor_units(),
                  -forward.resources[i].delta.minor_units());
    }
}

TEST(CostBreakdown, DiffOfABreakdownWithItselfIsEmpty) {
    const CostDiff d = diff(hand_built(), hand_built()).value();
    EXPECT_EQ(d.before_total, usd_amount(777000));
    EXPECT_EQ(d.after_total, usd_amount(777000));
    EXPECT_EQ(d.total_delta, Money::zero(usd()));
    EXPECT_TRUE(d.components.empty());
    EXPECT_TRUE(d.resources.empty());
}

TEST(CostBreakdown, DiffAgainstEmptyShowsEverythingAppearing) {
    const CostDiff d = diff(CostBreakdown{usd()}, hand_built()).value();
    EXPECT_EQ(d.total_delta, usd_amount(777000));
    EXPECT_EQ(d.components.size(), 6U);
    EXPECT_EQ(d.resources.size(), 4U);
    EXPECT_EQ(d.resources.front(),
              (ResourceDelta{"ana", usd_amount(0), usd_amount(92000), usd_amount(92000)}));
}

TEST(CostBreakdown, DiffIgnoresChangesThatLeaveATotalTheSame) {
    // Same total, spread over different days and lines: nothing changed in money.
    CostBreakdown before{usd()};
    CostBreakdown after{usd()};
    add_line(before, spec(CostComponent::Location, "stage1", 0, 2, 1000));
    add_line(after, spec(CostComponent::Location, "stage1", 0, 1, 400));
    add_line(after, spec(CostComponent::Location, "stage1", 5, 6, 600));
    const CostDiff d = diff(before, after).value();
    EXPECT_TRUE(d.components.empty());
    EXPECT_TRUE(d.resources.empty());
}

TEST(CostBreakdown, DiffOverflowIsAnErrorNotAWrap) {
    CostBreakdown high{usd()};
    CostBreakdown low{usd()};
    add_line(high, spec(CostComponent::Location, "stage1", 0, 1, kMax));
    add_line(low, spec(CostComponent::Location, "stage1", 0, 1, kMin));
    EXPECT_EQ(diff(high, low).status().code(), StatusCode::InvalidArgument);
}
