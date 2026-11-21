#include "cuecut/engine/result.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>

using cuecut::engine::Result;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

namespace {

Result<int> half_of_even(int number) {
    if (number % 2 != 0) {
        return Status::error(StatusCode::InvalidArgument, "odd number", std::to_string(number));
    }
    return number / 2;
}

}  // namespace

TEST(Result, HoldsAValueOnSuccess) {
    const Result<int> result = half_of_even(10);
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), 5);
    EXPECT_TRUE(result.status().ok());
}

TEST(Result, HoldsAStatusOnFailure) {
    const Result<int> result = half_of_even(7);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "7");
}

TEST(Result, ValueOrReturnsFallbackOnFailure) {
    EXPECT_EQ(half_of_even(7).value_or(-1), -1);
    EXPECT_EQ(half_of_even(8).value_or(-1), 4);
}

TEST(Result, ConstructedFromOkStatusBecomesInternalError) {
    const Result<int> result{Status{}};
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Internal);
}

TEST(Result, SupportsMoveOnlyValues) {
    Result<std::unique_ptr<int>> result{std::make_unique<int>(42)};
    ASSERT_TRUE(result.ok());
    const std::unique_ptr<int> taken = std::move(result).value();
    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(*taken, 42);
}

TEST(Result, ValueIsMutableThroughANonConstResult) {
    Result<std::string> result{std::string{"abc"}};
    result.value() += "d";
    EXPECT_EQ(result.value(), "abcd");
}

TEST(ResultDeathTest, ValueOnAnErrorResultTerminates) {
    const Result<int> result = half_of_even(3);
    EXPECT_DEATH_IF_SUPPORTED({ (void)result.value(); }, "");
}
