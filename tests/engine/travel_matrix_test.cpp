#include "cuecut/engine/travel_matrix.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using cuecut::engine::Currency;
using cuecut::engine::LocationIdx;
using cuecut::engine::MissingPair;
using cuecut::engine::Money;
using cuecut::engine::Result;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;

namespace {

LocationIdx loc(int value) { return LocationIdx{value}; }
Currency usd() { return Currency::create("USD").value(); }
TravelLeg leg(int minutes, std::int64_t cost) { return TravelLeg{minutes, Money{cost, usd()}}; }
MissingPair pair(int from, int to) { return MissingPair{loc(from), loc(to)}; }

TravelMatrix make_matrix(int count) { return TravelMatrix::create(count, usd()).value(); }

// Every ordered pair with from != to, in the order missing_pairs() must report.
std::vector<MissingPair> all_pairs(int count) {
    std::vector<MissingPair> out;
    for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
            if (from != to) {
                out.push_back(pair(from, to));
            }
        }
    }
    return out;
}

}  // namespace

TEST(TravelMatrix, CreatesAnEmptyMatrixOfTheRequestedSize) {
    const TravelMatrix matrix = make_matrix(3);
    EXPECT_EQ(matrix.location_count(), 3);
    EXPECT_FALSE(matrix.is_complete());
}

TEST(TravelMatrix, AcceptsZeroLocationsAndCallsItComplete) {
    const TravelMatrix matrix = make_matrix(0);
    EXPECT_EQ(matrix.location_count(), 0);
    EXPECT_TRUE(matrix.is_complete());
    EXPECT_TRUE(matrix.missing_pairs().empty());
}

TEST(TravelMatrix, RejectsANegativeLocationCount) {
    const Result<TravelMatrix> result = TravelMatrix::create(-1, usd());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(TravelMatrix, SelfTravelIsZeroWithoutBeingStated) {
    const TravelMatrix matrix = make_matrix(3);
    for (int i = 0; i < 3; ++i) {
        const Result<TravelLeg> self = matrix.leg(loc(i), loc(i));
        ASSERT_TRUE(self.ok()) << "location " << i;
        EXPECT_EQ(self.value().duration_minutes, 0);
        EXPECT_EQ(self.value().cost, Money::zero(usd()));
        EXPECT_TRUE(matrix.has_leg(loc(i), loc(i)));
    }
}

TEST(TravelMatrix, SelfTravelIsNeverReportedMissing) {
    const TravelMatrix matrix = make_matrix(1);
    EXPECT_TRUE(matrix.missing_pairs().empty());
    EXPECT_TRUE(matrix.is_complete());
}

TEST(TravelMatrix, RejectsNonZeroSelfTravelAndKeepsItZero) {
    TravelMatrix matrix = make_matrix(2);
    EXPECT_EQ(matrix.set(loc(1), loc(1), leg(5, 0)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.set(loc(1), loc(1), leg(0, 100)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.leg(loc(1), loc(1)).value(), leg(0, 0));
}

TEST(TravelMatrix, AcceptsStatingZeroSelfTravel) {
    TravelMatrix matrix = make_matrix(2);
    EXPECT_TRUE(matrix.set(loc(0), loc(0), leg(0, 0)).ok());
    EXPECT_TRUE(matrix.set_symmetric(loc(1), loc(1), leg(0, 0)).ok());
    EXPECT_EQ(matrix.leg(loc(0), loc(0)).value(), leg(0, 0));
}

TEST(TravelMatrix, SymmetricFillSetsBothDirections) {
    TravelMatrix matrix = make_matrix(3);
    ASSERT_TRUE(matrix.set_symmetric(loc(0), loc(2), leg(45, 1250)).ok());

    EXPECT_EQ(matrix.leg(loc(0), loc(2)).value(), leg(45, 1250));
    EXPECT_EQ(matrix.leg(loc(2), loc(0)).value(), leg(45, 1250));
    // Only that pair was filled.
    EXPECT_FALSE(matrix.has_leg(loc(0), loc(1)));
    EXPECT_FALSE(matrix.has_leg(loc(1), loc(2)));
}

// Fills every unordered pair (a, b) with a < b symmetrically; the leg depends on a + b.
void fill_symmetric(TravelMatrix& matrix, int count) {
    for (int a = 0; a < count; ++a) {
        for (int b = a + 1; b < count; ++b) {
            const Status status = matrix.set_symmetric(
                loc(a), loc(b), leg(10 * (a + b), std::int64_t{100} * (a + b)));
            ASSERT_TRUE(status.ok()) << status.to_string();
        }
    }
}

bool is_symmetric(const TravelMatrix& matrix) {
    for (int a = 0; a < matrix.location_count(); ++a) {
        for (int b = a + 1; b < matrix.location_count(); ++b) {
            if (matrix.leg(loc(a), loc(b)).value() != matrix.leg(loc(b), loc(a)).value()) {
                return false;
            }
        }
    }
    return true;
}

TEST(TravelMatrix, SymmetricFillOfEveryPairCompletesTheMatrix) {
    TravelMatrix matrix = make_matrix(4);
    fill_symmetric(matrix, 4);

    EXPECT_TRUE(matrix.is_complete());
    EXPECT_TRUE(matrix.missing_pairs().empty());
    EXPECT_TRUE(is_symmetric(matrix));
    EXPECT_EQ(matrix.leg(loc(1), loc(3)).value(), leg(40, 400));
}

TEST(TravelMatrix, AsymmetricValuesKeepEachDirectionSeparate) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 500)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(0), leg(50, 800)).ok());

    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(30, 500));
    EXPECT_EQ(matrix.leg(loc(1), loc(0)).value(), leg(50, 800));
    EXPECT_TRUE(matrix.is_complete());
}

TEST(TravelMatrix, SetOneDirectionLeavesTheOtherMissing) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 500)).ok());

    EXPECT_TRUE(matrix.has_leg(loc(0), loc(1)));
    EXPECT_FALSE(matrix.has_leg(loc(1), loc(0)));
    EXPECT_EQ(matrix.missing_pairs(), std::vector<MissingPair>{pair(1, 0)});
}

TEST(TravelMatrix, AsymmetricSetOverridesOneDirectionOfASymmetricFill) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set_symmetric(loc(0), loc(1), leg(30, 500)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(0), leg(55, 900)).ok());

    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(30, 500));
    EXPECT_EQ(matrix.leg(loc(1), loc(0)).value(), leg(55, 900));
}

TEST(TravelMatrix, SymmetricFillReplacesEarlierValuesOfBothDirections) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(1, 1)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(0), leg(2, 2)).ok());
    ASSERT_TRUE(matrix.set_symmetric(loc(0), loc(1), leg(9, 90)).ok());

    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(9, 90));
    EXPECT_EQ(matrix.leg(loc(1), loc(0)).value(), leg(9, 90));
}

TEST(TravelMatrix, AZeroLegIsStatedNotMissing) {
    // Two locations on the same lot: zero minutes and zero cost, but stated.
    TravelMatrix matrix = make_matrix(2);
    EXPECT_FALSE(matrix.has_leg(loc(0), loc(1)));
    ASSERT_TRUE(matrix.set_symmetric(loc(0), loc(1), leg(0, 0)).ok());

    EXPECT_TRUE(matrix.has_leg(loc(0), loc(1)));
    EXPECT_TRUE(matrix.is_complete());
}

TEST(TravelMatrix, ReportsEveryPairMissingOnAnEmptyMatrix) {
    const TravelMatrix matrix = make_matrix(3);
    EXPECT_EQ(matrix.missing_pairs(), all_pairs(3));
    EXPECT_EQ(matrix.missing_pairs().size(), 6U);
}

TEST(TravelMatrix, MissingPairReportListsOnlyTheUnstatedPairs) {
    TravelMatrix matrix = make_matrix(3);
    ASSERT_TRUE(matrix.set_symmetric(loc(0), loc(1), leg(10, 100)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(2), leg(20, 200)).ok());
    ASSERT_TRUE(matrix.set(loc(2), loc(0), leg(30, 300)).ok());

    // Stated: 0->1, 1->0, 1->2, 2->0. Missing: 0->2 and 2->1.
    const std::vector<MissingPair> expected{pair(0, 2), pair(2, 1)};
    EXPECT_EQ(matrix.missing_pairs(), expected);
    EXPECT_FALSE(matrix.is_complete());
}

TEST(TravelMatrix, MissingPairOrderIgnoresTheOrderOfSetCalls) {
    TravelMatrix forward = make_matrix(3);
    TravelMatrix backward = make_matrix(3);
    ASSERT_TRUE(forward.set(loc(0), loc(1), leg(1, 1)).ok());
    ASSERT_TRUE(forward.set(loc(2), loc(0), leg(1, 1)).ok());
    ASSERT_TRUE(backward.set(loc(2), loc(0), leg(1, 1)).ok());
    ASSERT_TRUE(backward.set(loc(0), loc(1), leg(1, 1)).ok());

    const std::vector<MissingPair> expected{pair(0, 2), pair(1, 0), pair(1, 2), pair(2, 1)};
    EXPECT_EQ(forward.missing_pairs(), expected);
    EXPECT_EQ(backward.missing_pairs(), expected);
}

TEST(TravelMatrix, MissingPairIsAnErrorNotZero) {
    const TravelMatrix matrix = make_matrix(2);
    const Result<TravelLeg> result = matrix.leg(loc(0), loc(1));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
    // The message names the pair so a caller can log it.
    const std::string context = result.status().context().value_or("");
    EXPECT_NE(context.find("from=0, to=1"), std::string::npos) << context;
}

// Indices that are not locations of a 2-location matrix: the default (invalid)
// index, a negative one, one past the end, and one far past it.
const std::vector<LocationIdx>& bad_indices() {
    static const std::vector<LocationIdx> bad{LocationIdx{}, loc(-1), loc(2), loc(100)};
    return bad;
}

TEST(TravelMatrix, RejectsSetWithAnIndexOutsideTheMatrix) {
    TravelMatrix matrix = make_matrix(2);
    for (const LocationIdx bad : bad_indices()) {
        EXPECT_EQ(matrix.set(bad, loc(0), leg(5, 5)).code(), StatusCode::InvalidArgument);
        EXPECT_EQ(matrix.set(loc(0), bad, leg(5, 5)).code(), StatusCode::InvalidArgument);
    }
    // Nothing was written by the rejected calls.
    EXPECT_EQ(matrix.missing_pairs(), all_pairs(2));
}

TEST(TravelMatrix, RejectsSetSymmetricWithAnIndexOutsideTheMatrix) {
    TravelMatrix matrix = make_matrix(2);
    for (const LocationIdx bad : bad_indices()) {
        EXPECT_EQ(matrix.set_symmetric(bad, loc(0), leg(5, 5)).code(), StatusCode::InvalidArgument);
        EXPECT_EQ(matrix.set_symmetric(loc(0), bad, leg(5, 5)).code(), StatusCode::InvalidArgument);
    }
    EXPECT_EQ(matrix.missing_pairs(), all_pairs(2));
}

TEST(TravelMatrix, RejectsLookingUpAnIndexOutsideTheMatrix) {
    const TravelMatrix matrix = make_matrix(2);
    for (const LocationIdx bad : bad_indices()) {
        EXPECT_EQ(matrix.leg(bad, loc(0)).status().code(), StatusCode::InvalidArgument);
        EXPECT_EQ(matrix.leg(loc(0), bad).status().code(), StatusCode::InvalidArgument);
        EXPECT_FALSE(matrix.has_leg(bad, loc(0)));
        EXPECT_FALSE(matrix.has_leg(loc(0), bad));
    }
}

TEST(TravelMatrix, RejectsNegativeDurationAndCost) {
    TravelMatrix matrix = make_matrix(2);
    EXPECT_EQ(matrix.set(loc(0), loc(1), leg(-1, 100)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.set(loc(0), loc(1), leg(10, -1)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.set_symmetric(loc(0), loc(1), leg(-5, 0)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.set_symmetric(loc(0), loc(1), leg(0, -5)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.missing_pairs(), all_pairs(2));
}

TEST(TravelMatrix, FailedSetKeepsThePreviousValue) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 500)).ok());
    EXPECT_FALSE(matrix.set(loc(0), loc(1), leg(-1, 0)).ok());
    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(30, 500));
}

TEST(TravelMatrix, FailedSymmetricFillChangesNeitherDirection) {
    TravelMatrix matrix = make_matrix(2);
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 500)).ok());
    ASSERT_TRUE(matrix.set(loc(1), loc(0), leg(40, 600)).ok());

    EXPECT_FALSE(matrix.set_symmetric(loc(0), loc(1), leg(-1, 0)).ok());
    EXPECT_FALSE(matrix.set_symmetric(loc(0), loc(5), leg(1, 1)).ok());

    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(30, 500));
    EXPECT_EQ(matrix.leg(loc(1), loc(0)).value(), leg(40, 600));
}

TEST(TravelMatrix, KeepsCostsBeyondThirtyTwoBits) {
    TravelMatrix matrix = make_matrix(2);
    const std::int64_t large = std::numeric_limits<std::int64_t>::max();
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(1, large)).ok());
    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value().cost, (Money{large, usd()}));
}

TEST(TravelMatrix, SingleLocationMatrixIsComplete) {
    TravelMatrix matrix = make_matrix(1);
    EXPECT_TRUE(matrix.is_complete());
    EXPECT_EQ(matrix.leg(loc(0), loc(0)).value(), leg(0, 0));
}

// ---- Currency (M4-01) ----------------------------------------------------------------------

TEST(TravelMatrix, ReportsItsCurrency) { EXPECT_EQ(make_matrix(2).currency(), usd()); }

TEST(TravelMatrix, SelfTravelIsZeroInTheMatrixCurrency) {
    const Currency jpy = Currency::create("JPY").value();
    const TravelMatrix matrix = TravelMatrix::create(2, jpy).value();
    EXPECT_EQ(matrix.leg(loc(1), loc(1)).value().cost, Money::zero(jpy));
    EXPECT_NE(matrix.leg(loc(1), loc(1)).value().cost, Money::zero(usd()));
}

TEST(TravelMatrix, RejectsACostInAnotherCurrencyAndStaysUnchanged) {
    const Currency eur = Currency::create("EUR").value();
    TravelMatrix matrix = make_matrix(2);
    const TravelLeg euro_leg{30, Money{500, eur}};

    EXPECT_EQ(matrix.set(loc(0), loc(1), euro_leg).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.set_symmetric(loc(0), loc(1), euro_leg).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(matrix.missing_pairs(), all_pairs(2));

    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 500)).ok());
    EXPECT_FALSE(matrix.set(loc(0), loc(1), euro_leg).ok());
    EXPECT_EQ(matrix.leg(loc(0), loc(1)).value(), leg(30, 500));
}

TEST(TravelMatrix, RejectsZeroSelfTravelInAnotherCurrency) {
    // A zero in the wrong currency is still the wrong currency, not a harmless zero.
    const Currency eur = Currency::create("EUR").value();
    TravelMatrix matrix = make_matrix(2);
    EXPECT_EQ(matrix.set(loc(0), loc(0), TravelLeg{0, Money::zero(eur)}).code(),
              StatusCode::InvalidArgument);
}
