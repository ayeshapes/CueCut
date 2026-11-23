#include "cuecut/engine/page_count.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

using cuecut::engine::format_page_eighths;
using cuecut::engine::parse_page_eighths;
using cuecut::engine::StatusCode;

namespace {

std::string formatted(std::int32_t eighths) { return format_page_eighths(eighths).value_or("?"); }

void expect_parses_to(std::string_view text, std::int32_t expected) {
    const auto result = parse_page_eighths(text);
    EXPECT_TRUE(result.ok()) << text;
    EXPECT_EQ(result.value_or(-1), expected) << text;
}

void expect_rejected(std::string_view text) {
    EXPECT_EQ(parse_page_eighths(text).status().code(), StatusCode::InvalidArgument)
        << "text: '" << text << "'";
}

void expect_round_trips(std::int32_t eighths) {
    EXPECT_EQ(parse_page_eighths(formatted(eighths)).value_or(-1), eighths)
        << "eighths=" << eighths << " text=" << formatted(eighths);
}

}  // namespace

TEST(FormatPageEighths, ShowsElevenEighthsAsOneAndThreeEighths) {
    EXPECT_EQ(formatted(11), "1 3/8");
}

TEST(FormatPageEighths, ShowsWholePagesWithoutAFraction) {
    EXPECT_EQ(formatted(0), "0");
    EXPECT_EQ(formatted(8), "1");
    EXPECT_EQ(formatted(16), "2");
}

TEST(FormatPageEighths, ShowsLessThanAPageAsEighthsOnly) {
    EXPECT_EQ(formatted(1), "1/8");
    EXPECT_EQ(formatted(7), "7/8");
}

TEST(FormatPageEighths, DoesNotReduceFractions) {
    EXPECT_EQ(formatted(4), "4/8");
    EXPECT_EQ(formatted(12), "1 4/8");
}

TEST(FormatPageEighths, RejectsNegativeEighths) {
    const auto result = format_page_eighths(-1);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "eighths=-1");
}

TEST(FormatPageEighths, HandlesTheLargestValue) {
    EXPECT_EQ(formatted(std::numeric_limits<std::int32_t>::max()), "268435455 7/8");
}

TEST(ParsePageEighths, ReadsEachTextForm) {
    expect_parses_to("2", 16);
    expect_parses_to("3/8", 3);
    expect_parses_to("1 3/8", 11);
    expect_parses_to("0", 0);
}

TEST(ParsePageEighths, RejectsMalformedText) {
    for (const char* text : {"", " ", "a", "-1", "1.5", "1/", "/8", "3 /8", "1  3/8", " 1 3/8",
                             "1 3/8 ", "1 3/8 4", "1 2"}) {
        expect_rejected(text);
    }
}

TEST(ParsePageEighths, RejectsFractionsThatAreNotProperEighths) {
    for (const char* text : {"0/8", "8/8", "9/8", "1/4", "3/9", "1 0/8", "1 8/8", "1 1/2"}) {
        expect_rejected(text);
    }
}

TEST(ParsePageEighths, RejectsValuesThatDoNotFitInThirtyTwoBits) {
    expect_rejected("268435456");
    expect_rejected("268435456 1/8");
    expect_rejected("99999999999999999999");
}

TEST(ParsePageEighths, AcceptsTheLargestValue) {
    expect_parses_to("268435455 7/8", std::numeric_limits<std::int32_t>::max());
    expect_parses_to("268435455", 2147483640);
}

TEST(ParsePageEighths, ReportsTheOffendingTextInTheContext) {
    EXPECT_EQ(parse_page_eighths("1/4").status().context().value_or(""), "1/4");
}

TEST(PageEighthsRoundTrip, HoldsForEveryValueUpToFourThousand) {
    for (std::int32_t eighths = 0; eighths <= 4096; ++eighths) {
        expect_round_trips(eighths);
    }
}

TEST(PageEighthsRoundTrip, HoldsAtTheLargestValue) {
    expect_round_trips(std::numeric_limits<std::int32_t>::max());
}
