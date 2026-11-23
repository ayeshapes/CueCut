#include "cuecut/engine/location.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <utility>
#include <vector>

using cuecut::engine::DayIdx;
using cuecut::engine::DayInterval;
using cuecut::engine::DaylightWindow;
using cuecut::engine::Location;
using cuecut::engine::MinuteWindow;
using cuecut::engine::PermitRules;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

DayInterval days(int start, int end) { return DayInterval{DayIdx{start}, DayIdx{end}}; }
MinuteWindow minutes(int start, int end) { return MinuteWindow{start, end}; }

// Minutes of day for readable tests: hm(9, 30) is 09:30.
constexpr int hm(int hour, int minute = 0) { return hour * 60 + minute; }

Location::Spec spec_with(std::vector<DayInterval> availability) {
    Location::Spec spec;
    spec.external_id = "L-1";
    spec.availability = std::move(availability);
    return spec;
}

Location make_location(Location::Spec spec) { return Location::create(std::move(spec)).value(); }

Location location_available(std::vector<DayInterval> availability) {
    return make_location(spec_with(std::move(availability)));
}

Location location_with_permit(PermitRules permit) {
    Location::Spec spec = spec_with({days(0, 100)});
    spec.permit = std::move(permit);
    return make_location(std::move(spec));
}

}  // namespace

TEST(LocationCreate, StoresTheFieldsItWasGiven) {
    Location::Spec spec = spec_with({days(2, 4)});
    spec.name = "Harbour Warehouse";
    spec.address = "12 Dock Road";
    spec.permit.permitted_dates = {days(3, 4)};
    spec.permit.time_windows = {minutes(hm(8), hm(18))};
    spec.setup_minutes = 45;
    spec.daylight = DaylightWindow{30, 60};
    spec.rate_card_ref = "RC-LOC-HARBOUR";

    const Location location = make_location(std::move(spec));
    EXPECT_EQ(location.external_id(), "L-1");
    EXPECT_EQ(location.name(), "Harbour Warehouse");
    EXPECT_EQ(location.address(), "12 Dock Road");
    EXPECT_EQ(location.availability(), (std::vector<DayInterval>{days(2, 4)}));
    EXPECT_EQ(location.permit().permitted_dates, (std::vector<DayInterval>{days(3, 4)}));
    EXPECT_EQ(location.permit().time_windows, (std::vector<MinuteWindow>{minutes(hm(8), hm(18))}));
    EXPECT_EQ(location.setup_minutes(), 45);
    ASSERT_TRUE(location.daylight().has_value());
    const DaylightWindow daylight = location.daylight().value_or(DaylightWindow{});
    EXPECT_EQ(daylight.minutes_after_sunrise, 30);
    EXPECT_EQ(daylight.minutes_before_sunset, 60);
    EXPECT_EQ(location.rate_card_ref(), "RC-LOC-HARBOUR");
}

TEST(LocationCreate, NeedsOnlyAnIdAndLeavesTheRestUnrestricted) {
    const Location location = location_available({});
    EXPECT_TRUE(location.name().empty());
    EXPECT_TRUE(location.address().empty());
    EXPECT_TRUE(location.permit().permitted_dates.empty());
    EXPECT_TRUE(location.permit().time_windows.empty());
    EXPECT_FALSE(location.daylight().has_value());
    EXPECT_TRUE(location.rate_card_ref().empty());
}

TEST(LocationCreate, RejectsAnEmptyExternalId) {
    Location::Spec spec = spec_with({days(0, 1)});
    spec.external_id.clear();
    const Result<Location> result = Location::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "external id must not be empty");
    EXPECT_EQ(result.status().context().value_or(""), "location <no id>");
}

TEST(LocationCreate, RejectsAnInvalidAvailabilityRange) {
    const Result<Location> result = Location::create(spec_with({days(1, 3), days(8, 2)}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "availability day range must satisfy 0 <= start <= end");
    EXPECT_EQ(result.status().context().value_or(""), "location L-1: start=8, end=2");
}

TEST(LocationCreate, RejectsAnInvalidPermittedDateRange) {
    Location::Spec spec = spec_with({days(0, 10)});
    spec.permit.permitted_dates = {days(5, 2)};
    const Result<Location> result = Location::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(), "permitted date day range must satisfy 0 <= start <= end");
}

TEST(LocationCreate, RejectsASetupTimeOutsideTheDay) {
    Location::Spec negative = spec_with({days(0, 1)});
    negative.setup_minutes = -1;
    const Result<Location> low = Location::create(std::move(negative));
    ASSERT_FALSE(low.ok());
    EXPECT_EQ(low.status().message(), "setup time must be between 0 and 1440 minutes");
    EXPECT_EQ(low.status().context().value_or(""), "location L-1: setup_minutes=-1");

    Location::Spec huge = spec_with({days(0, 1)});
    huge.setup_minutes = 1441;
    EXPECT_FALSE(Location::create(std::move(huge)).ok());
}

TEST(LocationCreate, AcceptsSetupTimesOfZeroAndAFullDay) {
    for (const int setup : {0, 1440}) {
        Location::Spec spec = spec_with({days(0, 1)});
        spec.setup_minutes = setup;
        EXPECT_TRUE(Location::create(std::move(spec)).ok()) << setup;
    }
}

TEST(LocationCreate, RejectsDaylightOffsetsOutsideTheDay) {
    Location::Spec spec = spec_with({days(0, 1)});
    spec.daylight = DaylightWindow{-1, 0};
    const Result<Location> result = Location::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(),
              "daylight window offsets must be between 0 and 1440 minutes");

    Location::Spec too_long = spec_with({days(0, 1)});
    too_long.daylight = DaylightWindow{0, 1441};
    EXPECT_FALSE(Location::create(std::move(too_long)).ok());
}

TEST(LocationAvailability, IsNormalizedFromOverlappingUnsortedInput) {
    const Location location = location_available(
        {days(10, 12), days(1, 4), days(3, 6), days(6, 7), days(11, 15), days(20, 20)});
    EXPECT_EQ(location.availability(), (std::vector<DayInterval>{days(1, 7), days(10, 15)}));
}

TEST(LocationIsAvailable, IsTrueOnTheFirstDayAndFalseOnTheEndDay) {
    const Location location = location_available({days(5, 8)});
    EXPECT_FALSE(location.is_available(DayIdx{4}));
    EXPECT_TRUE(location.is_available(DayIdx{5}));
    EXPECT_TRUE(location.is_available(DayIdx{7}));
    EXPECT_FALSE(location.is_available(DayIdx{8}));
}

TEST(LocationIsAvailable, IsFalseInTheGapBetweenRanges) {
    const Location location = location_available({days(1, 3), days(5, 7)});
    EXPECT_TRUE(location.is_available(DayIdx{2}));
    EXPECT_FALSE(location.is_available(DayIdx{3}));
    EXPECT_FALSE(location.is_available(DayIdx{4}));
    EXPECT_TRUE(location.is_available(DayIdx{5}));
}

TEST(LocationIsAvailable, TreatsTouchingRangesAsOne) {
    const Location location = location_available({days(1, 4), days(4, 8)});
    EXPECT_TRUE(location.is_available(DayIdx{3}));
    EXPECT_TRUE(location.is_available(DayIdx{4}));
    EXPECT_TRUE(location.is_available(DayIdx{7}));
    EXPECT_FALSE(location.is_available(DayIdx{8}));
}

TEST(LocationIsAvailable, TreatsEmptyAvailabilityAsNeverAvailable) {
    const Location location = location_available({});
    EXPECT_FALSE(location.is_available(DayIdx{0}));
    EXPECT_FALSE(location.is_available(DayIdx{100}));
}

TEST(LocationIsAvailable, TreatsASingleDayRangeAsThatDayOnly) {
    const Location location = location_available({days(6, 7)});
    EXPECT_FALSE(location.is_available(DayIdx{5}));
    EXPECT_TRUE(location.is_available(DayIdx{6}));
    EXPECT_FALSE(location.is_available(DayIdx{7}));
}

TEST(LocationIsAvailable, IsFalseForAnInvalidDay) {
    const Location location = location_available({days(0, 10)});
    EXPECT_FALSE(location.is_available(DayIdx{}));
    EXPECT_FALSE(location.is_available(DayIdx{-3}));
}

TEST(LocationIsPermitted, AllowsAnyDayAndTimeWithoutPermitRules) {
    const Location location = location_with_permit({});
    EXPECT_TRUE(location.is_permitted(DayIdx{0}, minutes(0, 1440)));
    EXPECT_TRUE(location.is_permitted(DayIdx{57}, minutes(hm(22), hm(23))));
}

TEST(LocationIsPermitted, RestrictsDatesWhenDatesAreGiven) {
    const Location location = location_with_permit({{days(10, 13), days(20, 21)}, {}});
    EXPECT_FALSE(location.is_permitted(DayIdx{9}, minutes(hm(9), hm(10))));
    EXPECT_TRUE(location.is_permitted(DayIdx{10}, minutes(hm(9), hm(10))));
    EXPECT_TRUE(location.is_permitted(DayIdx{12}, minutes(hm(9), hm(10))));
    EXPECT_FALSE(location.is_permitted(DayIdx{13}, minutes(hm(9), hm(10))));
    EXPECT_TRUE(location.is_permitted(DayIdx{20}, minutes(hm(9), hm(10))));
    EXPECT_FALSE(location.is_permitted(DayIdx{21}, minutes(hm(9), hm(10))));
}

TEST(LocationIsPermitted, RestrictsTimesWhenWindowsAreGiven) {
    const Location location = location_with_permit({{}, {minutes(hm(8), hm(18))}});
    EXPECT_TRUE(location.is_permitted(DayIdx{3}, minutes(hm(8), hm(18))));
    EXPECT_TRUE(location.is_permitted(DayIdx{3}, minutes(hm(10), hm(12))));
    EXPECT_FALSE(location.is_permitted(DayIdx{3}, minutes(hm(7, 59), hm(12))));
    EXPECT_FALSE(location.is_permitted(DayIdx{3}, minutes(hm(10), hm(18, 1))));
    EXPECT_FALSE(location.is_permitted(DayIdx{3}, minutes(hm(19), hm(20))));
}

TEST(LocationIsPermitted, NeedsBothTheDateAndTheTime) {
    const Location location = location_with_permit({{days(10, 12)}, {minutes(hm(8), hm(18))}});
    EXPECT_TRUE(location.is_permitted(DayIdx{10}, minutes(hm(9), hm(10))));
    EXPECT_FALSE(location.is_permitted(DayIdx{12}, minutes(hm(9), hm(10))));
    EXPECT_FALSE(location.is_permitted(DayIdx{10}, minutes(hm(19), hm(20))));
}

TEST(LocationIsPermitted, RequiresTheShootToFitInsideOnePermitWindow) {
    const Location location =
        location_with_permit({{}, {minutes(hm(8), hm(12)), minutes(hm(14), hm(18))}});
    EXPECT_TRUE(location.is_permitted(DayIdx{0}, minutes(hm(9), hm(12))));
    EXPECT_TRUE(location.is_permitted(DayIdx{0}, minutes(hm(14), hm(16))));
    // Spans the gap between the two windows, although both ends are inside one.
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(hm(11), hm(15))));
    // Entirely inside the gap.
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(hm(12), hm(14))));
}

TEST(LocationIsPermitted, TreatsAdjacentPermitWindowsAsOne) {
    const Location location =
        location_with_permit({{}, {minutes(hm(12), hm(17)), minutes(hm(8), hm(12))}});
    EXPECT_EQ(location.permit().time_windows, (std::vector<MinuteWindow>{minutes(hm(8), hm(17))}));
    EXPECT_TRUE(location.is_permitted(DayIdx{0}, minutes(hm(10), hm(15))));
}

TEST(LocationIsPermitted, AcceptsAWindowEndingAtMidnight) {
    const Location location = location_with_permit({{}, {minutes(hm(20), 1440)}});
    EXPECT_TRUE(location.is_permitted(DayIdx{0}, minutes(hm(21), 1440)));
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(hm(19, 59), 1440)));
}

TEST(LocationIsPermitted, IsFalseForAnEmptyOrInvalidWindowOrDay) {
    const Location location = location_with_permit({});
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(600, 600)));
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(1320, 120)));
    EXPECT_FALSE(location.is_permitted(DayIdx{0}, minutes(0, 1441)));
    EXPECT_FALSE(location.is_permitted(DayIdx{}, minutes(600, 660)));
}

TEST(LocationIsPermitted, DoesNotDependOnAvailability) {
    Location::Spec spec = spec_with({});
    spec.permit.permitted_dates = {days(0, 5)};
    const Location location = make_location(std::move(spec));
    EXPECT_FALSE(location.is_available(DayIdx{2}));
    EXPECT_TRUE(location.is_permitted(DayIdx{2}, minutes(600, 660)));
}

TEST(LocationPermitDates, AreNormalizedWithTheSharedDayRangeRules) {
    const Location location =
        location_with_permit({{days(8, 10), days(1, 4), days(4, 6), days(9, 12), days(7, 7)}, {}});
    EXPECT_EQ(location.permit().permitted_dates,
              (std::vector<DayInterval>{days(1, 6), days(8, 12)}));
}

// Decision (docs/specs/domain-model.md): a permit window that crosses midnight
// is REJECTED, never split. The split would have to land on the next day, whose
// permit may not exist, so the caller must say so explicitly.
TEST(LocationPermitWindows, RejectsAWindowThatCrossesMidnight) {
    Location::Spec spec = spec_with({days(0, 10)});
    spec.permit.time_windows = {minutes(hm(8), hm(12)), minutes(hm(22), hm(2))};
    const Result<Location> result = Location::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(),
              "permit time window: end time is before start time; a window cannot cross "
              "midnight (split it into one window per day)");
    EXPECT_EQ(result.status().context().value_or(""),
              "location L-1: time_windows[1]: start=1320, end=120");
}

TEST(LocationPermitWindows, RejectsAnEndOfZeroMeaningMidnight) {
    Location::Spec spec = spec_with({days(0, 10)});
    spec.permit.time_windows = {minutes(hm(22), 0)};
    EXPECT_FALSE(Location::create(std::move(spec)).ok());
}

TEST(LocationPermitWindows, AcceptsTheCallersOwnSplitAtMidnight) {
    Location::Spec spec = spec_with({days(0, 10)});
    spec.permit.time_windows = {minutes(hm(22), 1440), minutes(0, hm(2))};
    const Location location = make_location(std::move(spec));
    EXPECT_EQ(location.permit().time_windows,
              (std::vector<MinuteWindow>{minutes(0, hm(2)), minutes(hm(22), 1440)}));
    // Each half is a separate window on the same day, not one overnight shoot.
    EXPECT_TRUE(location.is_permitted(DayIdx{1}, minutes(hm(22), 1440)));
    EXPECT_TRUE(location.is_permitted(DayIdx{1}, minutes(0, hm(2))));
    EXPECT_FALSE(location.is_permitted(DayIdx{1}, minutes(hm(23), hm(25))));
}

TEST(LocationPermitWindows, RejectsAWindowOutsideTheDay) {
    Location::Spec spec = spec_with({days(0, 10)});
    spec.permit.time_windows = {minutes(-10, 60)};
    const Result<Location> result = Location::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(),
              "permit time window: times must be between 0 and 1440 minutes");
}

TEST(LocationSetupMinutes, DefaultsWhenNoneIsGiven) {
    const Location location = location_available({days(0, 1)});
    EXPECT_EQ(Location::kDefaultSetupMinutes, 0);
    EXPECT_EQ(location.setup_minutes(), Location::kDefaultSetupMinutes);
    EXPECT_FALSE(location.stated_setup_minutes().has_value());
}

TEST(LocationSetupMinutes, ReturnsTheStatedValue) {
    Location::Spec spec = spec_with({days(0, 1)});
    spec.setup_minutes = 90;
    const Location location = make_location(std::move(spec));
    EXPECT_EQ(location.setup_minutes(), 90);
    EXPECT_EQ(location.stated_setup_minutes(), std::optional<int>{90});
}

TEST(LocationSetupMinutes, DistinguishesAStatedZeroFromNothingStated) {
    Location::Spec spec = spec_with({days(0, 1)});
    spec.setup_minutes = 0;
    const Location stated = make_location(std::move(spec));
    EXPECT_EQ(stated.setup_minutes(), 0);
    ASSERT_TRUE(stated.stated_setup_minutes().has_value());

    // A caller with its own fallback (the calendar's) can tell the two apart.
    const Location unstated = location_available({days(0, 1)});
    EXPECT_EQ(unstated.stated_setup_minutes().value_or(30), 30);
    EXPECT_EQ(stated.stated_setup_minutes().value_or(30), 0);
}
