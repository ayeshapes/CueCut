#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <random>
#include <vector>

#include "cuecut/engine/shortest_path.hpp"

using cuecut::engine::Currency;
using cuecut::engine::LocationIdx;
using cuecut::engine::MissingPair;
using cuecut::engine::Money;
using cuecut::engine::Result;
using cuecut::engine::satisfies_triangle_inequality;
using cuecut::engine::StatusCode;
using cuecut::engine::travel_closure;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;

namespace {

LocationIdx loc(int v) { return LocationIdx{v}; }
Currency usd() { return Currency::create("USD").value(); }
TravelLeg leg(std::int32_t minutes, std::int64_t cost) {
    return TravelLeg{minutes, Money{cost, usd()}};
}
MissingPair pair(int from, int to) { return MissingPair{loc(from), loc(to)}; }

TravelMatrix make(int count) { return TravelMatrix::create(count, usd()).value(); }

void set(TravelMatrix& m, int from, int to, TravelLeg l) {
    ASSERT_TRUE(m.set(loc(from), loc(to), l).ok());
}

// Checks leg(a,c) <= leg(a,b) + leg(b,c) on both metrics for every stated triple.
void expect_triangle_inequality(const TravelMatrix& m) {
    const int n = m.location_count();
    for (int a = 0; a < n; ++a)
        for (int b = 0; b < n; ++b)
            for (int c = 0; c < n; ++c) {
                if (!m.has_leg(loc(a), loc(b)) || !m.has_leg(loc(b), loc(c))) continue;
                ASSERT_TRUE(m.has_leg(loc(a), loc(c))) << a << "->" << c << " should be stated";
                const TravelLeg ab = m.leg(loc(a), loc(b)).value();
                const TravelLeg bc = m.leg(loc(b), loc(c)).value();
                const TravelLeg ac = m.leg(loc(a), loc(c)).value();
                EXPECT_LE(ac.duration_minutes, ab.duration_minutes + bc.duration_minutes);
                EXPECT_LE(ac.cost.minor_units(), ab.cost.minor_units() + bc.cost.minor_units());
            }
}

}  // namespace

TEST(TravelClosure, FixesADeliberatelyInconsistentMatrix) {
    // Going 0 -> 2 directly says 100 minutes, but 0 -> 1 -> 2 takes 10 + 20.
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(10, 100));
    set(m, 1, 2, leg(20, 100));
    set(m, 0, 2, leg(100, 900));
    set(m, 1, 0, leg(10, 100));
    set(m, 2, 1, leg(20, 100));
    set(m, 2, 0, leg(100, 900));
    EXPECT_FALSE(satisfies_triangle_inequality(m));

    const Result<TravelMatrix> closed = travel_closure(m);
    ASSERT_TRUE(closed.ok()) << closed.status().to_string();
    EXPECT_EQ(closed.value().leg(loc(0), loc(2)).value(), leg(30, 200));
    EXPECT_EQ(closed.value().leg(loc(2), loc(0)).value(), leg(30, 200));
    EXPECT_TRUE(satisfies_triangle_inequality(closed.value()));
    expect_triangle_inequality(closed.value());
}

TEST(TravelClosure, ClosesDurationAndCostIndependently) {
    // Quickest route 0 -> 2 is via 1 (30 min, 100 cost); the direct leg is slow (100 min) but
    // cheap (5). The closed leg takes the best of each: {30, 5}, which no single route has.
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(10, 50));
    set(m, 1, 2, leg(20, 50));
    set(m, 0, 2, leg(100, 5));
    const TravelMatrix closed = travel_closure(m).value();
    EXPECT_EQ(closed.leg(loc(0), loc(2)).value(), leg(30, 5));
}

TEST(TravelClosure, CostCanImproveWhileDurationStays) {
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(10, 1));
    set(m, 1, 2, leg(10, 1));
    set(m, 0, 2, leg(5, 500));  // faster directly, dearer
    EXPECT_EQ(travel_closure(m).value().leg(loc(0), loc(2)).value(), leg(5, 2));
}

TEST(TravelClosure, LeavesAConsistentMatrixUnchanged) {
    TravelMatrix m = make(3);
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            if (a != b) {
                set(m, a, b, leg(10, 100));
            }
        }
    }
    EXPECT_TRUE(satisfies_triangle_inequality(m));
    const TravelMatrix closed = travel_closure(m).value();
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            EXPECT_EQ(closed.leg(loc(a), loc(b)).value(), m.leg(loc(a), loc(b)).value());
        }
    }
}

TEST(TravelClosure, FollowsAMultiHopChain) {
    TravelMatrix m = make(4);
    set(m, 0, 1, leg(5, 10));
    set(m, 1, 2, leg(5, 10));
    set(m, 2, 3, leg(5, 10));
    set(m, 0, 3, leg(500, 500));
    const TravelMatrix closed = travel_closure(m).value();
    EXPECT_EQ(closed.leg(loc(0), loc(3)).value(), leg(15, 30));
    // 0 -> 2 and 1 -> 3 were missing but have routes, so the closure states them.
    EXPECT_EQ(closed.leg(loc(0), loc(2)).value(), leg(10, 20));
    EXPECT_EQ(closed.leg(loc(1), loc(3)).value(), leg(10, 20));
}

TEST(TravelClosure, DirectionsAreClosedSeparately) {
    // Outbound 0 -> 1 -> 2 exists; the way back does not: 2 -> 0 stays missing.
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(10, 10));
    set(m, 1, 2, leg(10, 10));
    const TravelMatrix closed = travel_closure(m).value();
    EXPECT_EQ(closed.leg(loc(0), loc(2)).value(), leg(20, 20));
    EXPECT_FALSE(closed.has_leg(loc(2), loc(0)));
    EXPECT_FALSE(closed.has_leg(loc(1), loc(0)));
}

TEST(TravelClosure, UnreachablePairsStayMissingNotZero) {
    TravelMatrix m = make(4);
    ASSERT_TRUE(m.set_symmetric(loc(0), loc(1), leg(10, 100)).ok());
    ASSERT_TRUE(m.set_symmetric(loc(1), loc(2), leg(10, 100)).ok());
    // Location 3 is isolated.
    const TravelMatrix closed = travel_closure(m).value();
    EXPECT_FALSE(closed.is_complete());
    const std::vector<MissingPair> expected{pair(0, 3), pair(1, 3), pair(2, 3),
                                            pair(3, 0), pair(3, 1), pair(3, 2)};
    EXPECT_EQ(closed.missing_pairs(), expected);
    EXPECT_EQ(closed.leg(loc(3), loc(0)).status().code(), StatusCode::NotFound);
    EXPECT_TRUE(closed.has_leg(loc(0), loc(2)));  // reachable through 1
    EXPECT_TRUE(satisfies_triangle_inequality(closed));
}

TEST(TravelClosure, HandlesZeroOneAndTwoLocations) {
    EXPECT_TRUE(travel_closure(make(0)).value().is_complete());
    EXPECT_TRUE(travel_closure(make(1)).value().is_complete());
    const TravelMatrix two = travel_closure(make(2)).value();
    EXPECT_EQ(two.missing_pairs(), (std::vector<MissingPair>{pair(0, 1), pair(1, 0)}));
}

TEST(TravelClosure, ZeroLegsStayZero) {
    TravelMatrix m = make(2);
    ASSERT_TRUE(m.set_symmetric(loc(0), loc(1), leg(0, 0)).ok());
    EXPECT_EQ(travel_closure(m).value().leg(loc(0), loc(1)).value(), leg(0, 0));
}

TEST(TravelClosure, DoesNotChangeTheInput) {
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(10, 10));
    set(m, 1, 2, leg(10, 10));
    set(m, 0, 2, leg(99, 99));
    ASSERT_TRUE(travel_closure(m).ok());
    EXPECT_EQ(m.leg(loc(0), loc(2)).value(), leg(99, 99));
    EXPECT_FALSE(m.has_leg(loc(2), loc(0)));
}

TEST(TravelClosure, ADurationBeyondThirtyTwoBitsIsAnError) {
    constexpr std::int32_t kBig = std::numeric_limits<std::int32_t>::max();
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(kBig, 1));
    set(m, 1, 2, leg(kBig, 1));
    EXPECT_EQ(travel_closure(m).status().code(), StatusCode::InvalidArgument);
}

TEST(TravelClosure, ACostBeyondSixtyFourBitsIsAnError) {
    constexpr std::int64_t kBig = std::numeric_limits<std::int64_t>::max();
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(1, kBig));
    set(m, 1, 2, leg(1, 1));
    EXPECT_EQ(travel_closure(m).status().code(), StatusCode::InvalidArgument);
}

TEST(SatisfiesTriangleInequality, IsFalseWhenARouteExistsButThePairIsNotStated) {
    TravelMatrix m = make(3);
    set(m, 0, 1, leg(1, 1));
    set(m, 1, 2, leg(1, 1));
    EXPECT_FALSE(satisfies_triangle_inequality(m));  // 0 -> 2 is reachable but missing
}

TEST(SatisfiesTriangleInequality, IsTrueForTrivialMatrices) {
    EXPECT_TRUE(satisfies_triangle_inequality(make(0)));
    EXPECT_TRUE(satisfies_triangle_inequality(make(3)));  // nothing stated, nothing to violate
}

TEST(TravelClosure, RandomMatricesCloseToAValidIdempotentNeverWorseResult) {
    std::mt19937_64 rng(77);
    for (int round = 0; round < 40; ++round) {
        const int n = 1 + static_cast<int>(rng() % 12);
        TravelMatrix m = make(n);
        for (int a = 0; a < n; ++a) {
            for (int b = 0; b < n; ++b) {
                if (a != b && rng() % 3 != 0) {  // about a third of the pairs missing
                    set(m, a, b,
                        leg(static_cast<std::int32_t>(rng() % 200),
                            static_cast<std::int64_t>(rng() % 5000)));
                }
            }
        }
        const Result<TravelMatrix> closed = travel_closure(m);
        ASSERT_TRUE(closed.ok());
        expect_triangle_inequality(closed.value());
        EXPECT_TRUE(satisfies_triangle_inequality(closed.value())) << "round " << round;

        for (int a = 0; a < n; ++a) {
            for (int b = 0; b < n; ++b) {
                if (m.has_leg(loc(a), loc(b))) {  // stated legs are only ever improved
                    const TravelLeg before = m.leg(loc(a), loc(b)).value();
                    const TravelLeg after = closed.value().leg(loc(a), loc(b)).value();
                    EXPECT_LE(after.duration_minutes, before.duration_minutes);
                    EXPECT_LE(after.cost.minor_units(), before.cost.minor_units());
                }
            }
        }
        const TravelMatrix again = travel_closure(closed.value()).value();
        EXPECT_EQ(again.missing_pairs(), closed.value().missing_pairs());
        for (int a = 0; a < n; ++a) {
            for (int b = 0; b < n; ++b) {
                if (closed.value().has_leg(loc(a), loc(b))) {
                    EXPECT_EQ(again.leg(loc(a), loc(b)).value(),
                              closed.value().leg(loc(a), loc(b)).value());
                }
            }
        }
    }
}

TEST(TravelClosure, KeepsTheCurrencyOfTheMatrix) {
    const Currency jpy = Currency::create("JPY").value();
    TravelMatrix m = TravelMatrix::create(3, jpy).value();
    ASSERT_TRUE(m.set(loc(0), loc(1), TravelLeg{10, Money{50, jpy}}).ok());
    ASSERT_TRUE(m.set(loc(1), loc(2), TravelLeg{20, Money{70, jpy}}).ok());

    const TravelMatrix closed = travel_closure(m).value();
    EXPECT_EQ(closed.currency(), jpy);
    EXPECT_EQ(closed.leg(loc(0), loc(2)).value(), (TravelLeg{30, Money{120, jpy}}));
    EXPECT_EQ(closed.leg(loc(2), loc(2)).value().cost, Money::zero(jpy));
}
