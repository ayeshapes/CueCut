#include "cuecut/engine/lock.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

using namespace cuecut::engine;

namespace {

SceneIdx sc(int v) { return SceneIdx{v}; }
DayIdx dy(int v) { return DayIdx{v}; }
// A time window. Interval::create is the only way to build one, so every Interval is already
// inside the day and never crosses midnight; the lock only has to refuse an EMPTY one.
Interval window(int start, int end) { return Interval::create(Minute{start}, Minute{end}).value(); }

LockSpec::Spec spec(LockKind kind, LockTarget target, LockValue value, std::string tag = "l1") {
    return LockSpec::Spec{kind, std::move(target), std::move(value), std::move(tag)};
}

StatusCode code_of(LockSpec::Spec s) { return LockSpec::create(std::move(s)).status().code(); }

}  // namespace

TEST(LockSpec, EveryKindConstructs) {
    const std::vector<LockSpec::Spec> good{
        spec(LockKind::Scene, sc(3), dy(5)),
        spec(LockKind::Day, dy(2), std::vector<SceneIdx>{sc(1), sc(4)}),
        spec(LockKind::Day, dy(2), std::vector<SceneIdx>{}),  // a day with no shooting
        spec(LockKind::Location, dy(2), LocationIdx{7}),
        spec(LockKind::Actor, ActorIdx{1}, dy(9)),
        spec(LockKind::Time, sc(3), window(480, 720)),
        spec(LockKind::Sequence, sc(3), std::int32_t{0}),
        spec(LockKind::Schedule, std::string("baseline-1"), dy(10)),
    };
    for (const LockSpec::Spec& s : good) {
        const Result<LockSpec> r = LockSpec::create(s);
        ASSERT_TRUE(r.ok()) << lock_kind_name(s.kind) << ": " << r.status().to_string();
        EXPECT_EQ(r.value().kind(), s.kind);
        EXPECT_EQ(r.value().tag(), "l1");
        EXPECT_EQ(r.value().target(), s.target);
        EXPECT_EQ(r.value().value(), s.value);
    }
}

TEST(LockSpec, KindNamesAreStable) {
    EXPECT_EQ(lock_kind_name(LockKind::Scene), "SCENE");
    EXPECT_EQ(lock_kind_name(LockKind::Schedule), "SCHEDULE");
    EXPECT_EQ(lock_kind_name(static_cast<LockKind>(99)), "UNKNOWN");
}

TEST(LockSpec, RejectsATargetOrValueOfTheWrongType) {
    EXPECT_EQ(code_of(spec(LockKind::Scene, dy(1), dy(5))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Scene, sc(1), LocationIdx{5})), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Day, dy(1), dy(5))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Location, sc(1), LocationIdx{2})),
              StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Actor, sc(1), dy(2))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Time, sc(1), std::int32_t{3})), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Sequence, sc(1), dy(3))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Schedule, sc(1), dy(3))), StatusCode::InvalidArgument);
}

TEST(LockSpec, RejectsInvalidIndices) {
    EXPECT_EQ(code_of(spec(LockKind::Scene, SceneIdx{}, dy(1))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Scene, sc(1), DayIdx{})), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Day, DayIdx{}, std::vector<SceneIdx>{})),
              StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Day, dy(1), std::vector<SceneIdx>{SceneIdx{}})),
              StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Location, dy(1), LocationIdx{})), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Actor, ActorIdx{}, dy(1))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Time, SceneIdx{}, window(0, 60))),
              StatusCode::InvalidArgument);
}

TEST(LockSpec, RejectsADayLockWithADuplicateScene) {
    EXPECT_EQ(code_of(spec(LockKind::Day, dy(1), std::vector<SceneIdx>{sc(2), sc(5), sc(2)})),
              StatusCode::InvalidArgument);
}

// A window that crosses midnight, starts before 0 or ends after 1440 can no longer be put in a
// LockSpec: Interval::create refuses to build it (time_model_test.cpp, time_ranges_test.cpp). What
// is left for the lock to check is the empty window.
TEST(LockSpec, RejectsAnEmptyTimeWindow) {
    EXPECT_EQ(code_of(spec(LockKind::Time, sc(1), window(600, 600))), StatusCode::InvalidArgument);
}

TEST(LockSpec, AcceptsATimeWindowThatReachesMidnight) {
    EXPECT_TRUE(LockSpec::create(spec(LockKind::Time, sc(1), window(1380, 1440))).ok());
}

TEST(LockSpec, RejectsANegativeSequencePosition) {
    EXPECT_EQ(code_of(spec(LockKind::Sequence, sc(1), std::int32_t{-1})),
              StatusCode::InvalidArgument);
}

TEST(LockSpec, RejectsAScheduleLockWithNoBaselineOrNothingFrozen) {
    EXPECT_EQ(code_of(spec(LockKind::Schedule, std::string(), dy(3))), StatusCode::InvalidArgument);
    EXPECT_EQ(code_of(spec(LockKind::Schedule, std::string("b"), dy(0))),
              StatusCode::InvalidArgument);
    EXPECT_TRUE(LockSpec::create(spec(LockKind::Schedule, std::string("b"), dy(1))).ok());
}

TEST(LockSpec, RejectsAnUnknownKind) {
    EXPECT_EQ(code_of(spec(static_cast<LockKind>(99), sc(1), dy(1))), StatusCode::InvalidArgument);
}

TEST(LockSpec, RejectsMalformedTagsAndNamesThemInTheError) {
    for (const char* tag : {"", "bad tag", "-x"}) {
        EXPECT_EQ(code_of(spec(LockKind::Scene, sc(1), dy(1), tag)), StatusCode::InvalidArgument)
            << tag;
    }
    const Result<LockSpec> r = LockSpec::create(spec(LockKind::Scene, sc(1), DayIdx{}, "lock.7"));
    ASSERT_FALSE(r.ok());
    EXPECT_NE(r.status().context().value_or("").find("lock.7"), std::string::npos);
}
