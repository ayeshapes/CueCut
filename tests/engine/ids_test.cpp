#include "cuecut/engine/ids.hpp"

#include <gtest/gtest.h>

#include <concepts>
#include <type_traits>
#include <unordered_map>

using cuecut::engine::ActorIdx;
using cuecut::engine::CrewIdx;
using cuecut::engine::DayIdx;
using cuecut::engine::EquipmentIdx;
using cuecut::engine::IdxHash;
using cuecut::engine::LocationIdx;
using cuecut::engine::SceneIdx;

// Compile-time checks: different index kinds cannot be mixed by accident.
// If one of these stops compiling, the type safety of ids is broken.
namespace {

template <typename A, typename B>
concept Comparable = requires(A a, B b) { a == b; };

static_assert(!std::is_same_v<SceneIdx, ActorIdx>);
static_assert(!std::is_convertible_v<SceneIdx, ActorIdx>);
static_assert(!std::is_constructible_v<ActorIdx, SceneIdx>);
static_assert(!std::is_assignable_v<SceneIdx&, ActorIdx>);
static_assert(!Comparable<SceneIdx, ActorIdx>);
static_assert(Comparable<SceneIdx, SceneIdx>);

// No implicit conversion from or to plain integers.
static_assert(!std::is_convertible_v<int, SceneIdx>);
static_assert(!std::is_convertible_v<SceneIdx, int>);
static_assert(std::is_constructible_v<SceneIdx, int>);  // explicit only

// All six kinds are pairwise distinct types.
static_assert(!std::is_same_v<SceneIdx, LocationIdx>);
static_assert(!std::is_same_v<CrewIdx, EquipmentIdx>);
static_assert(!std::is_same_v<DayIdx, SceneIdx>);
static_assert(!std::is_convertible_v<DayIdx, EquipmentIdx>);

}  // namespace

TEST(Idx, DefaultConstructedIsInvalid) {
    const SceneIdx idx;
    EXPECT_FALSE(idx.valid());
    EXPECT_EQ(idx.value(), -1);
}

TEST(Idx, ExplicitConstructionHoldsTheValue) {
    const ActorIdx idx{7};
    EXPECT_TRUE(idx.valid());
    EXPECT_EQ(idx.value(), 7);
    EXPECT_EQ(idx.index(), 7U);
}

TEST(Idx, ZeroIsValidAndNegativeIsNot) {
    EXPECT_TRUE(SceneIdx{0}.valid());
    EXPECT_FALSE(SceneIdx{-5}.valid());
}

TEST(Idx, ComparesWithinTheSameKind) {
    EXPECT_EQ(SceneIdx{3}, SceneIdx{3});
    EXPECT_NE(SceneIdx{3}, SceneIdx{4});
    EXPECT_LT(SceneIdx{3}, SceneIdx{4});
    EXPECT_GE(SceneIdx{4}, SceneIdx{4});
}

TEST(IdxHash, MakesAnIdxUsableAsAnUnorderedMapKey) {
    std::unordered_map<SceneIdx, int, IdxHash> durations;
    durations.emplace(SceneIdx{2}, 90);
    durations.emplace(SceneIdx{5}, 45);
    EXPECT_EQ(durations.at(SceneIdx{2}), 90);
    EXPECT_EQ(durations.count(SceneIdx{3}), 0U);
}
