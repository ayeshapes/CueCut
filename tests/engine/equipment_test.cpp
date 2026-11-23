#include "cuecut/engine/equipment.hpp"

#include <gtest/gtest.h>

#include <utility>
#include <vector>

using cuecut::engine::DayIdx;
using cuecut::engine::DayInterval;
using cuecut::engine::Equipment;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;

namespace {

DayInterval days(int start, int end) { return DayInterval{DayIdx{start}, DayIdx{end}}; }

Equipment::Spec spec_with(std::vector<DayInterval> availability) {
    Equipment::Spec spec;
    spec.external_id = "E-1";
    spec.availability = std::move(availability);
    return spec;
}

}  // namespace

TEST(EquipmentCreate, StoresTheFieldsItWasGiven) {
    Equipment::Spec spec = spec_with({days(2, 4)});
    spec.rate_card_ref = "RC-CAMERA";
    spec.capacity = 3;
    const Result<Equipment> result = Equipment::create(std::move(spec));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().external_id(), "E-1");
    EXPECT_EQ(result.value().availability(), (std::vector<DayInterval>{days(2, 4)}));
    EXPECT_EQ(result.value().rate_card_ref(), "RC-CAMERA");
    EXPECT_EQ(result.value().capacity(), 3);
}

TEST(EquipmentCreate, DefaultsToOneUnit) {
    const Result<Equipment> result = Equipment::create(spec_with({}));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().capacity(), 1);
    EXPECT_TRUE(result.value().availability().empty());
}

TEST(EquipmentCreate, NormalizesAvailability) {
    const Result<Equipment> result =
        Equipment::create(spec_with({days(10, 12), days(1, 4), days(3, 6), days(11, 15)}));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().availability(), (std::vector<DayInterval>{days(1, 6), days(10, 15)}));
}

TEST(EquipmentCreate, RejectsAnEmptyExternalId) {
    Equipment::Spec spec = spec_with({days(0, 1)});
    spec.external_id.clear();
    const Result<Equipment> result = Equipment::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "external id must not be empty");
}

TEST(EquipmentCreate, RejectsACapacityBelowOne) {
    for (const int capacity : {0, -2}) {
        Equipment::Spec spec = spec_with({days(0, 1)});
        spec.capacity = capacity;
        const Result<Equipment> result = Equipment::create(std::move(spec));
        ASSERT_FALSE(result.ok()) << capacity;
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
        EXPECT_EQ(result.status().message(), "capacity must be at least 1");
        EXPECT_EQ(result.status().context().value_or(""),
                  "equipment E-1: capacity=" + std::to_string(capacity));
    }
}

TEST(EquipmentCreate, RejectsAnInvalidAvailabilityRange) {
    const Result<Equipment> result = Equipment::create(spec_with({days(1, 3), days(8, 2)}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "equipment E-1: start=8, end=2");
}
