#include "cuecut/engine/status.hpp"

#include <gtest/gtest.h>

using cuecut::engine::code_name;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

TEST(Status, DefaultConstructedIsOk) {
    const Status status;
    EXPECT_TRUE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::Ok);
    EXPECT_TRUE(status.message().empty());
    EXPECT_FALSE(status.context().has_value());
    EXPECT_EQ(status.to_string(), "OK");
}

TEST(Status, ErrorCarriesCodeMessageAndContext) {
    const Status status = Status::error(StatusCode::NotFound, "no such scene", "scene 12");
    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::NotFound);
    EXPECT_EQ(status.message(), "no such scene");
    EXPECT_EQ(status.context().value_or(""), "scene 12");
}

TEST(Status, ErrorWithoutContextHasNoContext) {
    const Status status = Status::error(StatusCode::Infeasible, "no schedule");
    EXPECT_FALSE(status.context().has_value());
}

TEST(Status, ErrorWithOkCodeBecomesInternalError) {
    const Status status = Status::error(StatusCode::Ok, "should not happen");
    EXPECT_FALSE(status.ok());
    EXPECT_EQ(status.code(), StatusCode::Internal);
}

TEST(Status, ToStringIncludesCodeNameMessageAndContext) {
    EXPECT_EQ(Status::error(StatusCode::InvalidArgument, "bad minute", "start=-1").to_string(),
              "INVALID_ARGUMENT: bad minute (start=-1)");
    EXPECT_EQ(Status::error(StatusCode::Internal, "oops").to_string(), "INTERNAL: oops");
}

TEST(Status, CopyIsIndependentOfTheOriginal) {
    Status original = Status::error(StatusCode::AlreadyExists, "duplicate id", "scene 3");
    const Status copy = original;
    original = Status{};
    EXPECT_EQ(copy.code(), StatusCode::AlreadyExists);
    EXPECT_EQ(copy.message(), "duplicate id");
}

// Error codes are a stable contract (docs/specs/errors.md). If this test fails you
// changed a published value: revert it, and add new codes at the end instead.
TEST(StatusCode, NumericValuesAreStable) {
    EXPECT_EQ(static_cast<int>(StatusCode::Ok), 0);
    EXPECT_EQ(static_cast<int>(StatusCode::InvalidArgument), 1);
    EXPECT_EQ(static_cast<int>(StatusCode::NotFound), 2);
    EXPECT_EQ(static_cast<int>(StatusCode::AlreadyExists), 3);
    EXPECT_EQ(static_cast<int>(StatusCode::ConstraintViolation), 4);
    EXPECT_EQ(static_cast<int>(StatusCode::Infeasible), 5);
    EXPECT_EQ(static_cast<int>(StatusCode::Internal), 6);
    EXPECT_EQ(static_cast<int>(StatusCode::IoError), 7);
}

TEST(CodeName, NamesAreStable) {
    EXPECT_EQ(code_name(StatusCode::Ok), "OK");
    EXPECT_EQ(code_name(StatusCode::InvalidArgument), "INVALID_ARGUMENT");
    EXPECT_EQ(code_name(StatusCode::NotFound), "NOT_FOUND");
    EXPECT_EQ(code_name(StatusCode::AlreadyExists), "ALREADY_EXISTS");
    EXPECT_EQ(code_name(StatusCode::ConstraintViolation), "CONSTRAINT_VIOLATION");
    EXPECT_EQ(code_name(StatusCode::Infeasible), "INFEASIBLE");
    EXPECT_EQ(code_name(StatusCode::Internal), "INTERNAL");
    EXPECT_EQ(code_name(StatusCode::IoError), "IO_ERROR");
}

TEST(CodeName, UnknownValueIsReportedAsUnknown) {
    EXPECT_EQ(code_name(static_cast<StatusCode>(200)), "UNKNOWN");
}
