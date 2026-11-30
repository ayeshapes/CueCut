// `cuecut validate <instance.json> <schedule.json>` (ticket M5-12). The command is run in process
// through run_validate, with its output captured. Exit codes: 0 valid, 1 bad input or JSON,
// 2 violations or an infeasible instance (see cli_test.cpp); 3 is an internal error and 4 is
// reserved, so none of these inputs reaches them.
//
// Inputs are the violation-injection fixtures (M4-23): instance.json, known_good.json, and
// availability_actor.json, in which S1 is shot on day index 1 when its actor, A_AVAIL, is only
// available on days 0 and 2. Day index 1 is "day 2" in text.
#include "cuecut/cli/validate_command.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct CliRun {
    int code = -1;
    std::string out;
    std::string err;
};

CliRun run(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    CliRun result;
    result.code = cuecut::cli::run_validate(args, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

std::string fixture(const std::string& relative) {
    return (fs::path(CUECUT_FIXTURES_DIR) / "violations" / relative).string();
}

const std::string kInstance = fixture("instance.json");
const std::string kKnownGood = fixture("cases/known_good.json");
const std::string kActorUnavailable = fixture("cases/availability_actor.json");

// A file in the test's temporary directory; the caller names it after the test.
std::string write_temp(const std::string& name, const std::string& content) {
    const fs::path path = fs::path(::testing::TempDir()) / ("cuecut_validate_" + name);
    std::ofstream file(path, std::ios::binary);
    file << content;
    return path.string();
}

// ---- Exit codes -----------------------------------------------------------------------------

TEST(ValidateCommand, ExitsZeroOnTheKnownGoodSample) {
    const CliRun r = run({kInstance, kKnownGood});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.out, "The schedule is valid.\n");
    EXPECT_EQ(r.err, "");
}

TEST(ValidateCommand, ExitsOneOnBadJsonInTheSchedule) {
    const std::string schedule = write_temp("bad_schedule.json", "{ \"days\": [ ");
    const CliRun r = run({kInstance, schedule});
    EXPECT_EQ(r.code, 1);
    EXPECT_EQ(r.out, "") << "nothing on stdout when the input is bad";
    EXPECT_NE(r.err.find("cuecut validate: " + schedule), std::string::npos) << r.err;
    EXPECT_NE(r.err.find("not valid JSON"), std::string::npos) << r.err;
}

TEST(ValidateCommand, ExitsOneOnBadJsonInTheInstance) {
    const std::string instance = write_temp("bad_instance.json", "this is not json");
    const CliRun r = run({instance, kKnownGood});
    EXPECT_EQ(r.code, 1);
    EXPECT_EQ(r.out, "");
    EXPECT_NE(r.err.find("cuecut validate: " + instance), std::string::npos) << r.err;
}

TEST(ValidateCommand, ExitsOneWhenAFileCannotBeRead) {
    const std::string missing =
        (fs::path(::testing::TempDir()) / "cuecut_no_such_file.json").string();
    const CliRun r = run({kInstance, missing});
    EXPECT_EQ(r.code, 1);
    EXPECT_EQ(r.out, "");
    EXPECT_EQ(r.err, "cuecut validate: cannot read " + missing + "\n");
}

TEST(ValidateCommand, ExitsOneOnAScheduleThatIsNotThisInstancesShape) {
    // Valid JSON, but two days where the instance has three, then a scene the instance lacks.
    const std::string two_days = write_temp("two_days.json", R"({"days": [[], []]})");
    EXPECT_EQ(run({kInstance, two_days}).code, 1);
    const std::string unknown_scene =
        write_temp("unknown_scene.json",
                   R"({"days": [[{"scene": "S99", "start": 540, "end": 600}], [], []]})");
    const CliRun r = run({kInstance, unknown_scene});
    EXPECT_EQ(r.code, 1);
    EXPECT_NE(r.err.find("S99"), std::string::npos) << r.err;
    const std::string no_days = write_temp("no_days.json", R"({"slots": []})");
    EXPECT_EQ(run({kInstance, no_days}).code, 1);
    const std::string fractional = write_temp(
        "fractional.json", R"({"days": [[{"scene": "S1", "start": 540.5, "end": 600}], [], []]})");
    EXPECT_EQ(run({kInstance, fractional}).code, 1) << "time is whole minutes";
}

TEST(ValidateCommand, ExitsOneOnWrongUsage) {
    EXPECT_EQ(run({}).code, 1);
    EXPECT_EQ(run({kInstance}).code, 1);
    EXPECT_EQ(run({kInstance, kKnownGood, "extra.json"}).code, 1);
    EXPECT_EQ(run({kInstance, kKnownGood, "--nope"}).code, 1);
    EXPECT_EQ(run({kInstance, kKnownGood, "--format"}).code, 1);
    EXPECT_EQ(run({kInstance, kKnownGood, "--format", "xml"}).code, 1);
    const CliRun r = run({kInstance});
    EXPECT_EQ(r.out, "");
    EXPECT_NE(r.err.find("usage: cuecut validate <instance.json> <schedule.json>"),
              std::string::npos)
        << r.err;
}

TEST(ValidateCommand, ExitsTwoOnAScheduleWithAViolation) {
    const CliRun r = run({kInstance, kActorUnavailable});
    EXPECT_EQ(r.code, 2);
    EXPECT_EQ(r.err, "");
    // One violation: S1 on day index 1 (A_AVAIL is available on days 0 and 2 only).
    EXPECT_EQ(r.out,
              "The schedule has 1 violation:\n"
              "  - Scene S1 is on day 2, but actor A_AVAIL is not available that day.\n");
}

// Six scenes, none placed: six violations, in scene order. Pins the plural and the order.
TEST(ValidateCommand, ExitsTwoAndListsEveryViolationOfAnEmptySchedule) {
    const std::string empty = write_temp("empty.json", R"({"days": [[], [], []]})");
    const CliRun r = run({kInstance, empty});
    EXPECT_EQ(r.code, 2);
    EXPECT_EQ(r.out,
              "The schedule has 6 violations:\n"
              "  - Scene S1 is not scheduled on any day.\n"
              "  - Scene S2 is not scheduled on any day.\n"
              "  - Scene S3 is not scheduled on any day.\n"
              "  - Scene S4 is not scheduled on any day.\n"
              "  - Scene S5 is not scheduled on any day.\n"
              "  - Scene S6 is not scheduled on any day.\n");
}

// ---- JSON output ----------------------------------------------------------------------------

TEST(ValidateCommand, JsonOutputForAValidScheduleExitsZero) {
    const CliRun r = run({kInstance, kKnownGood, "--format", "json"});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.out,
              "{\n"
              "  \"valid\": true,\n"
              "  \"violation_count\": 0,\n"
              "  \"violations\": []\n"
              "}\n");
}

TEST(ValidateCommand, JsonOutputForAViolationExitsTwo) {
    const CliRun r = run({kInstance, kActorUnavailable, "--format", "json"});
    EXPECT_EQ(r.code, 2);
    EXPECT_EQ(r.out,
              "{\n"
              "  \"valid\": false,\n"
              "  \"violation_count\": 1,\n"
              "  \"violations\": [\n"
              "    {\n"
              "      \"message\": \"Scene S1 is on day 2, but actor A_AVAIL is not available that "
              "day.\",\n"
              "      \"scene\": \"S1\",\n"
              "      \"tag\": \"actor-availability\"\n"
              "    }\n"
              "  ]\n"
              "}\n");
}

TEST(ValidateCommand, TextIsTheDefaultFormat) {
    EXPECT_EQ(run({kInstance, kActorUnavailable}).out,
              run({kInstance, kActorUnavailable, "--format", "text"}).out);
    // The format may come before the files.
    EXPECT_EQ(run({"--format", "json", kInstance, kKnownGood}).out,
              run({kInstance, kKnownGood, "--format", "json"}).out);
}

// ---- Determinism ----------------------------------------------------------------------------

TEST(ValidateCommand, TheSameInputGivesByteIdenticalOutput) {
    const std::string empty = write_temp("determinism_empty.json", R"({"days": [[], [], []]})");
    const std::string bad = write_temp("determinism_bad.json", "{");
    for (const std::string& schedule : {kKnownGood, kActorUnavailable, empty, bad}) {
        for (const std::string format : {"text", "json"}) {
            SCOPED_TRACE(schedule + " --format " + format);
            const CliRun first = run({kInstance, schedule, "--format", format});
            const CliRun second = run({kInstance, schedule, "--format", format});
            const CliRun third = run({kInstance, schedule, "--format", format});
            EXPECT_EQ(first.code, second.code);
            EXPECT_EQ(first.out, second.out);
            EXPECT_EQ(first.err, second.err);
            EXPECT_EQ(first.out, third.out);
            EXPECT_EQ(first.err, third.err);
        }
    }
}

}  // namespace
