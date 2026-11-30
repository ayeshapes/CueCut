#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/instance_json.hpp"
#include "fixtures.hpp"

using cuecut::engine::DynamicBitset;
using cuecut::engine::ProblemInstance;
using cuecut::engine::Result;
using cuecut::engine::SceneIdx;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using nlohmann::json;

namespace {

std::string read_fixture(std::string_view name) {
    const std::filesystem::path path = cuecut::testing::fixture_path(name);
    std::ifstream stream(path);
    EXPECT_TRUE(stream.good()) << path;
    return std::string{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

json read_json(std::string_view name) { return json::parse(read_fixture(name)); }

Result<ProblemInstance> load_fixture(std::string_view name) {
    return cuecut::engine::load_instance_json(read_fixture(name));
}

std::vector<int> set_days(const DynamicBitset& domain) {
    std::vector<int> result;
    domain.for_each_set_bit(
        [&result](std::size_t day) { result.push_back(static_cast<int>(day)); });
    return result;
}

// The sample's scene order, S01..S12, so SceneIdx{i} is "S" + (i + 1).
constexpr int kS03 = 2;
constexpr int kS05 = 4;
constexpr int kS07 = 6;
constexpr int kS08 = 7;
constexpr int kS11 = 10;

}  // namespace

// ---- The sample --------------------------------------------------------------------------------

TEST(SampleFixture, LoadsWithZeroErrors) {
    const Result<ProblemInstance> result = load_fixture("sample.json");
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(result.value().scene_count(), 12);
    EXPECT_EQ(result.value().actors().size(), 4U);
    EXPECT_EQ(result.value().locations().size(), 3U);
    EXPECT_EQ(result.value().day_count(), 7);
}

TEST(SampleFixture, HasExactlyOneDependency) {
    const Result<ProblemInstance> result = load_fixture("sample.json");
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    std::size_t total = 0;
    for (const auto& scene : result.value().scenes()) {
        total += scene.dependencies.size();
    }
    EXPECT_EQ(total, 1U);
    // S07 (index 6) is shot after S03 (index 2).
    EXPECT_EQ(result.value().scenes()[kS07].dependencies, (std::vector<SceneIdx>{SceneIdx{kS03}}));
}

TEST(SampleFixture, LocksExactlyOneSceneToASingleDay) {
    const Result<ProblemInstance> result = load_fixture("sample.json");
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    // The instance format carries no locks (docs/specs/instance-json.md), so a locked scene is a
    // scene whose permitted dates are one day. S05 has that day, 0, which is where the mock
    // schedule locks it.
    //   S05 actors A01 (available days 0..6) and A03 (days 0..2 and 4..6); permitted {0}
    //   domain = {0..6} & {0,1,2,4,5,6} & {0} = {0}
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{kS05})), (std::vector<int>{0}));
    // No other scene is pinned to one day: every other domain has at least two days.
    for (int i = 0; i < result.value().scene_count(); ++i) {
        if (i != kS05) {
            EXPECT_GE(set_days(result.value().domain(SceneIdx{i})).size(), 2U)
                << result.value().scenes()[static_cast<std::size_t>(i)].external_id;
        }
    }
}

TEST(SampleFixture, ReachesEveryLocationAndActor) {
    const Result<ProblemInstance> result = load_fixture("sample.json");
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    std::vector<bool> location_used(result.value().locations().size(), false);
    std::vector<bool> actor_used(result.value().actors().size(), false);
    for (const auto& scene : result.value().scenes()) {
        location_used[scene.location.index()] = true;
        for (const auto actor : scene.actors) {
            actor_used[actor.index()] = true;
        }
    }
    EXPECT_EQ(location_used, (std::vector<bool>{true, true, true}));
    EXPECT_EQ(actor_used, (std::vector<bool>{true, true, true, true}));
}

// ---- The broken siblings -----------------------------------------------------------------------

TEST(SampleFixtureCyclicDependency, IsRejectedNamingTheScenesOnTheCycle) {
    const Result<ProblemInstance> result = load_fixture("sample-cyclic-dependency.json");
    ASSERT_FALSE(result.ok()) << "accepted a dependency cycle";
    const Status& status = result.status();
    EXPECT_EQ(status.code(), StatusCode::Infeasible) << status.to_string();
    // S07 depends on S03 and now S03 depends on S07. Edges run first-to-dependent: S03 -> S07 and
    // S07 -> S03. Both scenes stay behind in Kahn's algorithm; the search starts at the lowest
    // index, S03, goes to S07, and S07's edge back to S03 closes the cycle [S03, S07].
    EXPECT_EQ(status.context().value_or(""), "problem instance: cycle S03 -> S07 -> S03");
}

TEST(SampleFixtureUnknownActor, IsRejectedNamingTheSceneAndTheActor) {
    const json document = read_json("sample-unknown-actor.json");
    // S08 is scenes[7]; its second actor, A04, is replaced by A99, which is not in actors[].
    ASSERT_EQ(document["scenes"][kS08]["id"], "S08");

    const Result<ProblemInstance> result = load_fixture("sample-unknown-actor.json");
    ASSERT_FALSE(result.ok()) << "accepted an unknown actor id";
    const Status& status = result.status();
    EXPECT_EQ(status.code(), StatusCode::NotFound) << status.to_string();
    EXPECT_EQ(status.context().value_or(""), "instance JSON: scenes[7].actor_ids[1]: 'A99'");
}

TEST(SampleFixtureEmptyDomain, IsRejectedNamingTheScene) {
    const Result<ProblemInstance> result = load_fixture("sample-empty-domain.json");
    ASSERT_FALSE(result.ok()) << "accepted a scene with no feasible day";
    const Status& status = result.status();
    EXPECT_EQ(status.code(), StatusCode::Infeasible) << status.to_string();
    // S11 needs only A03, who is unavailable on day 3, and S11 is permitted only on day 3:
    //   domain = {0..6} & {0,1,2,4,5,6} & {3} = {}
    // No other scene is affected, so S11 is the only name.
    EXPECT_EQ(status.context().value_or(""), "problem instance: scenes S11");
}

// ---- The siblings stay siblings ----------------------------------------------------------------

namespace {

// The JSON Patch from the sample to a sibling, as "op path" strings, in order.
std::vector<std::string> changes(std::string_view sibling) {
    std::vector<std::string> out;
    for (const json& op : json::diff(read_json("sample.json"), read_json(sibling))) {
        out.push_back(op["op"].get<std::string>() + " " + op["path"].get<std::string>());
    }
    return out;
}

}  // namespace

TEST(SampleFixtureSiblings, DifferFromTheSampleOnlyWhereTheyAreBroken) {
    // S03 had no dependencies: S07 is appended to scenes[2].dependencies (JSON Patch writes an
    // append to an array as "/-").
    EXPECT_EQ(changes("sample-cyclic-dependency.json"),
              (std::vector<std::string>{"add /scenes/2/dependencies/-"}));
    // scenes[7].actor_ids[1] changes from A04 to A99.
    EXPECT_EQ(changes("sample-unknown-actor.json"),
              (std::vector<std::string>{"replace /scenes/7/actor_ids/1"}));
    // S11 had no date_restrictions: scenes[10] gets them.
    EXPECT_EQ(changes("sample-empty-domain.json"),
              (std::vector<std::string>{"add /scenes/10/date_restrictions"}));
}
