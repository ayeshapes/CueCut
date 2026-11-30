#include "cuecut/engine/crew.hpp"

#include <gtest/gtest.h>

#include <utility>
#include <vector>

using cuecut::engine::Crew;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }

Crew::Spec spec_with(std::vector<DayRange> availability) {
    Crew::Spec spec;
    spec.external_id = "C-1";
    spec.availability = std::move(availability);
    return spec;
}

}  // namespace

TEST(CrewCreate, StoresTheFieldsItWasGiven) {
    Crew::Spec spec = spec_with({days(2, 4)});
    spec.rate_card_ref = "RC-GRIP";
    const Result<Crew> result = Crew::create(std::move(spec));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().external_id(), "C-1");
    EXPECT_EQ(result.value().availability(), (std::vector<DayRange>{days(2, 4)}));
    EXPECT_EQ(result.value().rate_card_ref(), "RC-GRIP");
}

TEST(CrewCreate, AcceptsNoAvailabilityAndNoRateCard) {
    const Result<Crew> result = Crew::create(spec_with({}));
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().availability().empty());
    EXPECT_TRUE(result.value().rate_card_ref().empty());
}

TEST(CrewCreate, NormalizesAvailability) {
    const Result<Crew> result =
        Crew::create(spec_with({days(10, 12), days(1, 4), days(3, 6), days(11, 15)}));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().availability(), (std::vector<DayRange>{days(1, 6), days(10, 15)}));
}

TEST(CrewCreate, RejectsAnEmptyExternalId) {
    Crew::Spec spec = spec_with({days(0, 1)});
    spec.external_id.clear();
    const Result<Crew> result = Crew::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "external id must not be empty");
}
