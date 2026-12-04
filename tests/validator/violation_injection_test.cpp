// Violation injection suite (ticket M4-23, docs/specs/validator.md).
//
// Every file in tests/fixtures/violations/cases/ is one hand-written schedule for the instance in
// tests/fixtures/violations/instance.json, with the violations the validator must report for it.
// A case breaks exactly one constraint; the test checks that the validator names that constraint's
// tag and no other. known_good.json breaks nothing. To cover a new constraint, add one JSON file
// to cases/ (format: docs/specs/validator.md). The files are read when the test runs, so no C++
// and no CMake change is needed.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/validator/validator.hpp"
#include "validator_fixture.hpp"

namespace {

namespace fs = std::filesystem;
using cuecut::engine::ConstraintSet;
using cuecut::engine::DayIdx;
using cuecut::engine::ProblemInstance;
using cuecut::engine::Result;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::validator::Violation;
using json = nlohmann::json;

const fs::path kViolationsDir = fs::path(CUECUT_FIXTURES_DIR) / "violations";
const fs::path kCasesDir = kViolationsDir / "cases";

// One violation as a case file states it: the constraint's tag and the scene's external id.
struct Expected {
    std::string tag;
    std::string scene;
    friend bool operator==(const Expected&, const Expected&) = default;
};

// The instance and the order of its scene ids. Scene indices are dense and follow the order of
// "scenes" in the instance file, which is how a case file's scene ids become SceneIdx.
struct Loaded {
    ProblemInstance problem;
    std::vector<std::string> scene_ids;
};

// One case file, parsed and checked for shape; the schedule is built separately.
struct CaseFile {
    std::string name;
    std::optional<std::string> constraint;  // null in the file: the case breaks nothing
    std::vector<Expected> expected;
    json days;
};

std::optional<json> read_json(const fs::path& path, std::string* text = nullptr) {
    std::ifstream in(path);
    if (!in) {
        ADD_FAILURE() << "cannot open " << path.string();
        return std::nullopt;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    json parsed = json::parse(buffer.str(), nullptr, false);
    if (parsed.is_discarded()) {
        ADD_FAILURE() << path.string() << " is not valid JSON";
        return std::nullopt;
    }
    if (text != nullptr) {
        *text = buffer.str();
    }
    return parsed;
}

std::optional<Loaded> load_instance() {
    std::string text;
    const std::optional<json> parsed = read_json(kViolationsDir / "instance.json", &text);
    if (!parsed.has_value() || !parsed->contains("scenes") || !(*parsed)["scenes"].is_array()) {
        ADD_FAILURE() << "instance.json has no \"scenes\" array";
        return std::nullopt;
    }
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(text);
    if (!loaded.ok()) {
        ADD_FAILURE() << loaded.status().to_string();
        return std::nullopt;
    }
    std::vector<std::string> ids;
    for (const json& scene : (*parsed)["scenes"]) {
        ids.push_back(scene.value("id", std::string{}));
    }
    return Loaded{std::move(loaded).value(), std::move(ids)};
}

// Shape rules for a case file. Each failure names the file and what is missing.
std::optional<CaseFile> parse_case(const fs::path& path) {
    const std::optional<json> doc = read_json(path);
    if (!doc.has_value()) {
        return std::nullopt;
    }
    CaseFile out;
    out.name = path.filename().string();
    const auto bad = [&](const std::string& why) {
        ADD_FAILURE() << out.name << ": " << why;
        return std::nullopt;
    };
    if (!doc->is_object()) {
        return bad("the top level must be an object");
    }
    if (!doc->contains("description") || !(*doc)["description"].is_string()) {
        return bad("\"description\" (string) is required");
    }
    // The hand calculation is part of the case: a case without it is not accepted.
    if (!doc->contains("calculation") || !(*doc)["calculation"].is_array() ||
        (*doc)["calculation"].empty()) {
        return bad("\"calculation\" (non-empty array of lines) is required");
    }
    if (!doc->contains("constraint") ||
        !((*doc)["constraint"].is_string() || (*doc)["constraint"].is_null())) {
        return bad(
            "\"constraint\" must be a tag string, or null for a schedule that breaks nothing");
    }
    if ((*doc)["constraint"].is_string()) {
        out.constraint = (*doc)["constraint"].get<std::string>();
    }
    if (!doc->contains("days") || !(*doc)["days"].is_array()) {
        return bad("\"days\" (array, one entry per day) is required");
    }
    out.days = (*doc)["days"];
    if (!doc->contains("expected") || !(*doc)["expected"].is_array()) {
        return bad("\"expected\" (array of {tag, scene}) is required");
    }
    for (const json& e : (*doc)["expected"]) {
        if (!e.is_object() || !e.contains("tag") || !e["tag"].is_string() || !e.contains("scene") ||
            !e["scene"].is_string()) {
            return bad("every \"expected\" entry needs a string \"tag\" and a string \"scene\"");
        }
        out.expected.push_back(
            Expected{e["tag"].get<std::string>(), e["scene"].get<std::string>()});
    }
    // A case breaks exactly one constraint: all its expected violations carry that one tag.
    if (!out.constraint.has_value() && !out.expected.empty()) {
        return bad("\"constraint\" is null but \"expected\" is not empty");
    }
    if (out.constraint.has_value() && out.expected.empty()) {
        return bad("\"constraint\" is set but nothing is expected: the case would prove nothing");
    }
    for (const Expected& e : out.expected) {
        if (out.constraint.has_value() && e.tag != *out.constraint) {
            return bad("expected tag " + e.tag + " is not the case's constraint " +
                       *out.constraint);
        }
    }
    return out;
}

// The schedule a case file describes. "days" holds one array per day; a day's array lists its
// slots in order, each {"scene": id, "start": minute, "end": minute}. Times are whole minutes.
std::optional<Schedule> build_schedule(const Loaded& loaded, const CaseFile& file) {
    const auto bad = [&](const std::string& why) {
        ADD_FAILURE() << file.name << ": " << why;
        return std::nullopt;
    };
    if (static_cast<std::int32_t>(file.days.size()) != loaded.problem.day_count()) {
        return bad("\"days\" has " + std::to_string(file.days.size()) +
                   " entries, the instance has " + std::to_string(loaded.problem.day_count()) +
                   " days");
    }
    std::map<std::string, std::int32_t> scene_index;
    for (std::size_t i = 0; i < loaded.scene_ids.size(); ++i) {
        scene_index[loaded.scene_ids[i]] = static_cast<std::int32_t>(i);
    }
    Result<Schedule> created =
        Schedule::create(loaded.problem.day_count(), loaded.problem.scene_count());
    if (!created.ok()) {
        return bad(created.status().to_string());
    }
    Schedule schedule = std::move(created).value();
    for (std::int32_t day = 0; day < loaded.problem.day_count(); ++day) {
        const json& slots = file.days[static_cast<std::size_t>(day)];
        if (!slots.is_array()) {
            return bad("day " + std::to_string(day) + " must be an array of slots");
        }
        for (const json& slot : slots) {
            if (!slot.is_object() || !slot.contains("scene") || !slot["scene"].is_string() ||
                !slot.contains("start") || !slot["start"].is_number_integer() ||
                !slot.contains("end") || !slot["end"].is_number_integer()) {
                return bad("day " + std::to_string(day) +
                           ": a slot needs a string \"scene\" and integer \"start\" and \"end\"");
            }
            const auto found = scene_index.find(slot["scene"].get<std::string>());
            if (found == scene_index.end()) {
                return bad("unknown scene id " + slot["scene"].get<std::string>());
            }
            const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{day}).size());
            const std::int32_t start = slot["start"].get<std::int32_t>();
            const std::int32_t end = slot["end"].get<std::int32_t>();
            const cuecut::engine::Status added = schedule.add_scene(
                DayIdx{day}, position, Slot{SceneIdx{found->second}, start, end, false});
            if (!added.ok()) {
                return bad("day " + std::to_string(day) + ": " + added.to_string());
            }
        }
    }
    return schedule;
}

// Case files in name order, so a failure report is the same on every machine.
std::vector<fs::path> case_paths() {
    std::vector<fs::path> paths;
    std::error_code error;
    for (fs::directory_iterator it(kCasesDir, error), end; !error && it != end;
         it.increment(error)) {
        if (it->is_regular_file() && it->path().extension() == ".json") {
            paths.push_back(it->path());
        }
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::vector<Expected> keys_of(const std::vector<Violation>& found) {
    std::vector<Expected> out;
    for (const Violation& v : found) {
        out.push_back(Expected{v.tag, v.scene_id});
    }
    return out;
}

std::string describe(const std::vector<Expected>& list) {
    std::string out = "[";
    for (const Expected& e : list) {
        out += " " + e.tag + "/" + e.scene;
    }
    return out + " ]";
}

// The validator's answer for a case, or nullopt (with a test failure) when the case cannot run.
std::optional<std::vector<Violation>> validate_case(const Loaded& loaded, const CaseFile& file) {
    const std::optional<Schedule> schedule = build_schedule(loaded, file);
    if (!schedule.has_value()) {
        return std::nullopt;
    }
    Result<std::vector<Violation>> result = cuecut::validator::validate(
        loaded.problem, cuecut::testing::validator::make_constraints(), *schedule);
    if (!result.ok()) {
        ADD_FAILURE() << file.name << ": " << result.status().to_string();
        return std::nullopt;
    }
    return std::move(result).value();
}

}  // namespace

// The acceptance case for "a known good schedule": zero violations, nothing skipped.
TEST(ViolationInjection, KnownGoodScheduleHasZeroViolations) {
    const std::optional<Loaded> loaded = load_instance();
    ASSERT_TRUE(loaded.has_value());
    const std::optional<CaseFile> file = parse_case(kCasesDir / "known_good.json");
    ASSERT_TRUE(file.has_value());
    EXPECT_FALSE(file->constraint.has_value());
    EXPECT_TRUE(file->expected.empty());

    const auto found = validate_case(*loaded, *file);
    ASSERT_TRUE(found.has_value());
    EXPECT_TRUE(found->empty()) << (found->empty() ? "" : found->front().explain);
}

// Every case reports exactly the violations its file lists (so in this order, one per cause), and
// the set of tags reported is exactly the case's one constraint: no unrelated tag.
TEST(ViolationInjection, EveryCaseReportsItsConstraintsTagAndNoUnrelatedOne) {
    const std::optional<Loaded> loaded = load_instance();
    ASSERT_TRUE(loaded.has_value());
    const std::vector<fs::path> paths = case_paths();
    ASSERT_FALSE(paths.empty()) << "no case files in " << kCasesDir.string();

    for (const fs::path& path : paths) {
        SCOPED_TRACE(path.filename().string());
        const std::optional<CaseFile> file = parse_case(path);
        if (!file.has_value()) {
            continue;
        }
        const auto found = validate_case(*loaded, *file);
        if (!found.has_value()) {
            continue;
        }
        EXPECT_EQ(keys_of(*found), file->expected)
            << "found " << describe(keys_of(*found)) << ", the file expects "
            << describe(file->expected);

        std::set<std::string> tags;
        for (const Violation& v : *found) {
            tags.insert(v.tag);
        }
        const std::set<std::string> only = file->constraint.has_value()
                                               ? std::set<std::string>{*file->constraint}
                                               : std::set<std::string>{};
        EXPECT_EQ(tags, only);
    }
}

// The guard that keeps "a case for each constraint" true: a hard constraint in the shared set with
// no case file fails here, naming the tag. Adding a constraint to the set without a case is caught.
TEST(ViolationInjection, EveryHardConstraintOfTheSetHasACase) {
    // The set itself is read, not the search's registry of evaluators: the injection suite must not
    // include hard_constraint.hpp (ADR 0008: only ValidatorAgreement does).
    const ConstraintSet constraints = cuecut::testing::validator::make_constraints();

    std::set<std::string> covered;
    for (const fs::path& path : case_paths()) {
        const std::optional<CaseFile> file = parse_case(path);
        if (file.has_value() && file->constraint.has_value()) {
            covered.insert(*file->constraint);
        }
    }
    std::size_t hard = 0;
    for (const cuecut::engine::ConstraintSpec& spec : constraints.constraints()) {
        if (!spec.is_hard()) {
            continue;
        }
        ++hard;
        EXPECT_TRUE(covered.count(spec.tag()) == 1U)
            << "no file in " << kCasesDir.string() << " breaks " << spec.tag() << "; add one";
    }
    EXPECT_EQ(hard, 8U) << "make_constraints() has AV-ACTOR, AV-LOC, CONTRACT, DEPS, DLIMIT, TURN, "
                           "DAYLIGHT and PERMIT";
    // The built-in completeness check has no entry in the set, so it is named here.
    EXPECT_TRUE(covered.count(std::string(cuecut::validator::kUnplacedTag)) == 1U)
        << "no case file for " << cuecut::validator::kUnplacedTag;
}
