#include "cuecut/engine/actor.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <utility>
#include <vector>

using cuecut::engine::Actor;
using cuecut::engine::DayIdx;
using cuecut::engine::DayInterval;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

DayInterval days(int start, int end) { return DayInterval{DayIdx{start}, DayIdx{end}}; }

Actor::Spec spec_with(std::vector<DayInterval> availability) {
    Actor::Spec spec;
    spec.external_id = "A-1";
    spec.availability = std::move(availability);
    return spec;
}

Actor make_actor(Actor::Spec spec) { return Actor::create(std::move(spec)).value(); }

Actor actor_available(std::vector<DayInterval> availability) {
    return make_actor(spec_with(std::move(availability)));
}

Actor actor_with_contract(std::optional<int> start, std::optional<int> stop) {
    Actor::Spec spec = spec_with({days(0, 100)});
    if (start.has_value()) {
        spec.contract_start = DayIdx{*start};
    }
    if (stop.has_value()) {
        spec.contract_stop = DayIdx{*stop};
    }
    return make_actor(std::move(spec));
}

}  // namespace

TEST(ActorCreate, StoresTheFieldsItWasGiven) {
    Actor::Spec spec = spec_with({days(2, 4)});
    spec.contract_start = DayIdx{1};
    spec.contract_stop = DayIdx{9};
    spec.rate_card_ref = "RC-UNION-A";
    spec.drop_and_pickup.allowed = true;
    spec.drop_and_pickup.pickup_fee_ref = "FEE-PICKUP";

    const Actor actor = make_actor(std::move(spec));
    EXPECT_EQ(actor.external_id(), "A-1");
    EXPECT_EQ(actor.contract_start(), std::optional<DayIdx>{DayIdx{1}});
    EXPECT_EQ(actor.contract_stop(), std::optional<DayIdx>{DayIdx{9}});
    EXPECT_EQ(actor.rate_card_ref(), "RC-UNION-A");
    EXPECT_TRUE(actor.drop_and_pickup().allowed);
    EXPECT_EQ(actor.drop_and_pickup().pickup_fee_ref, "FEE-PICKUP");
}

TEST(ActorCreate, DefaultsToNoDropAndPickupAndNoContractLimit) {
    const Actor actor = actor_available({days(0, 1)});
    EXPECT_FALSE(actor.drop_and_pickup().allowed);
    EXPECT_TRUE(actor.drop_and_pickup().pickup_fee_ref.empty());
    EXPECT_FALSE(actor.contract_start().has_value());
    EXPECT_FALSE(actor.contract_stop().has_value());
}

TEST(ActorCreate, RejectsAnEmptyExternalId) {
    Actor::Spec spec = spec_with({days(0, 1)});
    spec.external_id.clear();
    const Result<Actor> result = Actor::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "external id must not be empty");
}

TEST(ActorCreate, RejectsAnInvalidAvailabilityRange) {
    const Result<Actor> result = Actor::create(spec_with({days(1, 3), days(8, 2)}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "actor A-1: start=8, end=2");
}

TEST(ActorCreate, RejectsAContractThatStopsBeforeItStarts) {
    Actor::Spec spec = spec_with({days(0, 10)});
    spec.contract_start = DayIdx{5};
    spec.contract_stop = DayIdx{4};
    const Result<Actor> result = Actor::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(), "contract stop must not be before contract start");
}

TEST(ActorCreate, RejectsAnInvalidContractDay) {
    Actor::Spec bad_start = spec_with({days(0, 10)});
    bad_start.contract_start = DayIdx{-1};
    EXPECT_EQ(Actor::create(std::move(bad_start)).status().message(),
              "contract start must be a valid day");

    Actor::Spec bad_stop = spec_with({days(0, 10)});
    bad_stop.contract_stop = DayIdx{};
    EXPECT_EQ(Actor::create(std::move(bad_stop)).status().message(),
              "contract stop must be a valid day");
}

TEST(ActorCreate, AcceptsAOneDayContract) {
    EXPECT_TRUE(Actor::create([] {
                    Actor::Spec spec = spec_with({days(0, 10)});
                    spec.contract_start = DayIdx{5};
                    spec.contract_stop = DayIdx{5};
                    return spec;
                }())
                    .ok());
}

TEST(ActorAvailability, IsNormalizedFromOverlappingUnsortedInput) {
    const Actor actor = actor_available(
        {days(10, 12), days(1, 4), days(3, 6), days(6, 7), days(11, 15), days(20, 20)});
    EXPECT_EQ(actor.availability(), (std::vector<DayInterval>{days(1, 7), days(10, 15)}));
}

TEST(ActorAvailability, IsUnchangedWhenAlreadyNormalized) {
    const std::vector<DayInterval> normalized{days(1, 3), days(5, 9)};
    EXPECT_EQ(actor_available(normalized).availability(), normalized);
}

TEST(ActorIsAvailable, IsTrueOnTheFirstDayAndFalseOnTheEndDay) {
    const Actor actor = actor_available({days(5, 8)});
    EXPECT_FALSE(actor.is_available(DayIdx{4}));
    EXPECT_TRUE(actor.is_available(DayIdx{5}));
    EXPECT_TRUE(actor.is_available(DayIdx{7}));
    EXPECT_FALSE(actor.is_available(DayIdx{8}));
}

TEST(ActorIsAvailable, IsFalseInTheGapBetweenRanges) {
    const Actor actor = actor_available({days(1, 3), days(5, 7)});
    EXPECT_TRUE(actor.is_available(DayIdx{2}));
    EXPECT_FALSE(actor.is_available(DayIdx{3}));
    EXPECT_FALSE(actor.is_available(DayIdx{4}));
    EXPECT_TRUE(actor.is_available(DayIdx{5}));
}

TEST(ActorIsAvailable, WorksOnADayInsideAMergedRange) {
    const Actor actor = actor_available({days(1, 4), days(4, 8)});
    EXPECT_TRUE(actor.is_available(DayIdx{3}));
    EXPECT_TRUE(actor.is_available(DayIdx{4}));
    EXPECT_TRUE(actor.is_available(DayIdx{7}));
    EXPECT_FALSE(actor.is_available(DayIdx{8}));
}

TEST(ActorIsAvailable, TreatsEmptyAvailabilityAsNeverAvailable) {
    const Actor actor = actor_available({});
    EXPECT_TRUE(actor.availability().empty());
    EXPECT_FALSE(actor.is_available(DayIdx{0}));
    EXPECT_FALSE(actor.is_available(DayIdx{100}));
    EXPECT_FALSE(actor.next_available_day(DayIdx{0}).has_value());
}

TEST(ActorIsAvailable, TreatsOnlyEmptyRangesAsNeverAvailable) {
    const Actor actor = actor_available({days(4, 4)});
    EXPECT_TRUE(actor.availability().empty());
    EXPECT_FALSE(actor.is_available(DayIdx{4}));
}

TEST(ActorIsAvailable, IsFalseForAnInvalidDay) {
    const Actor actor = actor_available({days(0, 10)});
    EXPECT_FALSE(actor.is_available(DayIdx{}));
    EXPECT_FALSE(actor.is_available(DayIdx{-3}));
}

TEST(ActorIsWithinContract, IncludesBothContractEdges) {
    const Actor actor = actor_with_contract(10, 20);
    EXPECT_FALSE(actor.is_within_contract(DayIdx{9}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{10}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{15}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{20}));
    EXPECT_FALSE(actor.is_within_contract(DayIdx{21}));
}

TEST(ActorIsWithinContract, IsOpenEndedWithoutAStopDay) {
    const Actor actor = actor_with_contract(10, std::nullopt);
    EXPECT_FALSE(actor.is_within_contract(DayIdx{9}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{10}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{5000}));
}

TEST(ActorIsWithinContract, IsOpenFromTheStartWithoutAStartDay) {
    const Actor actor = actor_with_contract(std::nullopt, 20);
    EXPECT_TRUE(actor.is_within_contract(DayIdx{0}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{20}));
    EXPECT_FALSE(actor.is_within_contract(DayIdx{21}));
}

TEST(ActorIsWithinContract, HasNoLimitWithoutContractDays) {
    const Actor actor = actor_with_contract(std::nullopt, std::nullopt);
    EXPECT_TRUE(actor.is_within_contract(DayIdx{0}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{9999}));
}

TEST(ActorIsWithinContract, CoversExactlyOneDayForAOneDayContract) {
    const Actor actor = actor_with_contract(7, 7);
    EXPECT_FALSE(actor.is_within_contract(DayIdx{6}));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{7}));
    EXPECT_FALSE(actor.is_within_contract(DayIdx{8}));
}

TEST(ActorIsWithinContract, IsFalseForAnInvalidDay) {
    const Actor actor = actor_with_contract(std::nullopt, std::nullopt);
    EXPECT_FALSE(actor.is_within_contract(DayIdx{}));
}

TEST(ActorIsWithinContract, IsIndependentOfAvailability) {
    Actor::Spec spec = spec_with({days(0, 5)});
    spec.contract_start = DayIdx{0};
    spec.contract_stop = DayIdx{50};
    const Actor actor = make_actor(std::move(spec));
    EXPECT_TRUE(actor.is_within_contract(DayIdx{30}));
    EXPECT_FALSE(actor.is_available(DayIdx{30}));
}

TEST(ActorNextAvailableDay, ReturnsTheDayItselfWhenAvailable) {
    const Actor actor = actor_available({days(5, 8)});
    EXPECT_EQ(actor.next_available_day(DayIdx{5}), std::optional<DayIdx>{DayIdx{5}});
    EXPECT_EQ(actor.next_available_day(DayIdx{7}), std::optional<DayIdx>{DayIdx{7}});
}

TEST(ActorNextAvailableDay, SkipsForwardToTheStartOfTheNextRange) {
    const Actor actor = actor_available({days(1, 3), days(10, 12)});
    EXPECT_EQ(actor.next_available_day(DayIdx{3}), std::optional<DayIdx>{DayIdx{10}});
    EXPECT_EQ(actor.next_available_day(DayIdx{9}), std::optional<DayIdx>{DayIdx{10}});
}

TEST(ActorNextAvailableDay, ReturnsTheFirstDayBeforeAllAvailability) {
    const Actor actor = actor_available({days(5, 8)});
    EXPECT_EQ(actor.next_available_day(DayIdx{0}), std::optional<DayIdx>{DayIdx{5}});
}

TEST(ActorNextAvailableDay, ReturnsNothingAfterTheLastRange) {
    const Actor actor = actor_available({days(5, 8)});
    EXPECT_FALSE(actor.next_available_day(DayIdx{8}).has_value());
    EXPECT_FALSE(actor.next_available_day(DayIdx{500}).has_value());
}

TEST(ActorNextAvailableDay, ReturnsNothingForAnInvalidDay) {
    const Actor actor = actor_available({days(0, 10)});
    EXPECT_FALSE(actor.next_available_day(DayIdx{}).has_value());
}

TEST(ActorNextAvailableDay, ReturnsTheLastAvailableDayOfARange) {
    const Actor actor = actor_available({days(5, 8), days(20, 22)});
    EXPECT_EQ(actor.next_available_day(DayIdx{7}), std::optional<DayIdx>{DayIdx{7}});
    EXPECT_EQ(actor.next_available_day(DayIdx{8}), std::optional<DayIdx>{DayIdx{20}});
}
