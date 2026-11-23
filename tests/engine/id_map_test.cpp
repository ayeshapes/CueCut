#include "cuecut/engine/id_map.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <type_traits>

using cuecut::engine::ActorIdx;
using cuecut::engine::IdMap;
using cuecut::engine::Result;
using cuecut::engine::SceneIdx;
using cuecut::engine::StatusCode;

// A scene map hands out SceneIdx, an actor map ActorIdx; the results do not convert.
static_assert(std::is_same_v<decltype(IdMap<SceneIdx>{}.insert("a")), Result<SceneIdx>>);
static_assert(!std::is_convertible_v<Result<SceneIdx>, Result<ActorIdx>>);

TEST(IdMap, AssignsDenseIndicesInInsertionOrder) {
    IdMap<SceneIdx> scenes;
    EXPECT_EQ(scenes.insert("S-10").value().value(), 0);
    EXPECT_EQ(scenes.insert("S-2").value().value(), 1);
    EXPECT_EQ(scenes.insert("S-33").value().value(), 2);
    EXPECT_EQ(scenes.size(), 3U);
}

TEST(IdMap, RejectsDuplicateIds) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("S-1").ok());
    ASSERT_TRUE(scenes.insert("S-2").ok());

    const auto duplicate = scenes.insert("S-1");
    ASSERT_FALSE(duplicate.ok());
    EXPECT_EQ(duplicate.status().code(), StatusCode::AlreadyExists);
    EXPECT_EQ(duplicate.status().context().value_or(""), "S-1");

    EXPECT_EQ(scenes.size(), 2U);                        // map unchanged
    EXPECT_EQ(scenes.find("S-1").value().value(), 0);    // original index kept
    EXPECT_EQ(scenes.insert("S-3").value().value(), 2);  // no index was consumed
}

TEST(IdMap, RejectsAnEmptyId) {
    IdMap<SceneIdx> scenes;
    const auto result = scenes.insert("");
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(scenes.empty());
}

TEST(IdMap, FindReturnsTheIndexOfAKnownId) {
    IdMap<ActorIdx> actors;
    ASSERT_TRUE(actors.insert("A-1").ok());
    ASSERT_TRUE(actors.insert("A-2").ok());
    const auto found = actors.find("A-2");
    ASSERT_TRUE(found.ok());
    EXPECT_EQ(found.value(), ActorIdx{1});
    EXPECT_TRUE(actors.contains("A-2"));
}

TEST(IdMap, FindReportsNotFoundForAnUnknownId) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("S-1").ok());
    const auto result = scenes.find("S-999");
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
    EXPECT_EQ(result.status().context().value_or(""), "S-999");
    EXPECT_FALSE(scenes.contains("S-999"));
}

TEST(IdMap, FindOnAnEmptyMapReportsNotFound) {
    const IdMap<SceneIdx> scenes;
    EXPECT_EQ(scenes.find("anything").status().code(), StatusCode::NotFound);
}

TEST(IdMap, ExternalIdReversesInsert) {
    IdMap<SceneIdx> scenes;
    const SceneIdx first = scenes.insert("S-10").value();
    const SceneIdx second = scenes.insert("S-2").value();
    EXPECT_EQ(scenes.external_id(first).value(), "S-10");
    EXPECT_EQ(scenes.external_id(second).value(), "S-2");
}

TEST(IdMap, ExternalIdRejectsInvalidAndOutOfRangeIndices) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("S-1").ok());
    EXPECT_EQ(scenes.external_id(SceneIdx{}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(scenes.external_id(SceneIdx{-3}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(scenes.external_id(SceneIdx{1}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(scenes.external_id(SceneIdx{1}).status().context().value_or(""), "index=1");
}

namespace {

void insert_numbered_scenes(IdMap<SceneIdx>& scenes, int count) {
    for (int i = 0; i < count; ++i) {
        const auto result = scenes.insert("scene-" + std::to_string(i));
        ASSERT_TRUE(result.ok());
        ASSERT_EQ(result.value().value(), i);
    }
}

void expect_numbered_scene_lookups(const IdMap<SceneIdx>& scenes, int count, int step) {
    for (int i = 0; i < count; i += step) {
        const std::string id = "scene-" + std::to_string(i);
        EXPECT_EQ(scenes.find(id).value().value(), i);
        EXPECT_EQ(scenes.external_id(SceneIdx{i}).value(), id);
    }
}

}  // namespace

TEST(IdMap, KeepsIndicesStableAfterManyInserts) {
    constexpr int kCount = 20000;
    IdMap<SceneIdx> scenes;  // deliberately no reserve: exercises growth and rehashing
    insert_numbered_scenes(scenes, kCount);
    ASSERT_EQ(scenes.size(), static_cast<std::size_t>(kCount));
    expect_numbered_scene_lookups(scenes, kCount, 97);
    EXPECT_EQ(scenes.find("scene-0").value().value(), 0);
    EXPECT_EQ(scenes.find("scene-19999").value().value(), kCount - 1);
}

TEST(IdMap, ReserveDoesNotChangeContentsOrIndices) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("S-1").ok());
    scenes.reserve(1000);
    EXPECT_EQ(scenes.size(), 1U);
    EXPECT_EQ(scenes.find("S-1").value().value(), 0);
    EXPECT_EQ(scenes.insert("S-2").value().value(), 1);
}

TEST(IdMap, ReservedMapKeepsIndicesStableAcrossManyInserts) {
    IdMap<ActorIdx> actors;
    actors.reserve(5000);
    for (int i = 0; i < 5000; ++i) {
        ASSERT_EQ(actors.insert("A" + std::to_string(i)).value().value(), i);
    }
    EXPECT_EQ(actors.external_id(ActorIdx{4999}).value(), "A4999");
}

TEST(IdMap, LooksUpWithoutBuildingAString) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("S-1").ok());
    const std::string_view view = "S-1";
    EXPECT_TRUE(scenes.find(view).ok());
    EXPECT_TRUE(scenes.find("S-1").ok());
    EXPECT_TRUE(scenes.find(std::string{"S-1"}).ok());
}

TEST(IdMap, DistinguishesIdsThatDifferOnlyInCase) {
    IdMap<SceneIdx> scenes;
    ASSERT_TRUE(scenes.insert("s-1").ok());
    EXPECT_TRUE(scenes.insert("S-1").ok());
    EXPECT_EQ(scenes.size(), 2U);
}
