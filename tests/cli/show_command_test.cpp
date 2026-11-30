// `cuecut show <schedule.json> [--instance <instance.json>] [--color]` (ticket X-01,
// docs/specs/show.md). The command is run in process through run_show, with its output captured.
//
// Inputs are the violation-injection production (M4-23): tests/fixtures/violations/instance.json
// (3 days, LOC1 and LOC2, actors A_AVAIL, A_STOP, A_START, A_FREE, scenes S1 to S6) and its
// known_good.json schedule, plus the inputs and golden files in tests/fixtures/show/. Every
// expected text below is worked out by hand in the comment above it. Minutes become HH:MM by
// minutes / 60 and minutes % 60: 540 = 9 h 0 min = 09:00, 600 = 10:00, 660 = 11:00, 720 = 12:00.
#include "cuecut/cli/show_command.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

struct Outcome {
    int code = -1;
    std::string out;
    std::string err;
};

Outcome run(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    Outcome result;
    result.code = cuecut::cli::run_show(args, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

std::string fixtures(const std::string& folder, const std::string& name) {
    return (fs::path(CUECUT_FIXTURES_DIR) / folder / name).string();
}

std::string show_fixture(const std::string& name) { return fixtures("show", name); }

const std::string kInstance = fixtures("violations", "instance.json");
const std::string kKnownGood = fixtures("violations", "cases/known_good.json");

// The whole file; fails the test, naming the file, when it cannot be read.
std::string read_golden(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    EXPECT_TRUE(file.good()) << "cannot read golden file " << path;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

// A file in the test's temporary directory; the caller names it after the test.
std::string write_temp(const std::string& name, const std::string& content) {
    const fs::path path = fs::path(::testing::TempDir()) / ("cuecut_show_" + name);
    std::ofstream file(path, std::ios::binary);
    file << content;
    return path.string();
}

// ---- Golden files ---------------------------------------------------------------------------

// Day 1: S1 540-600, S5 600-660, S6 660-720 -> 09:00-10:00, 10:00-11:00, 11:00-12:00.
// Day 2: S3 540-600, S4 600-660. Day 3: S2 540-600.
// Instance: S1 at LOC1 with A_AVAIL, S5 and S6 at LOC1 with A_FREE, S3 at LOC1 with A_STOP,
// S4 at LOC1 with A_START, S2 at LOC2 with A_FREE. No slot is locked, there are no dates, and the
// file has no validator result, so there is no violations section.
TEST(ShowCommand, PrintsTheSampleProductionAsTheGoldenFile) {
    const Outcome r = run({kKnownGood, "--instance", kInstance});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.out, read_golden(show_fixture("known_good.golden.txt")));
}

// Three days, no scenes: each day is its header and "(no scenes)", a blank line between days.
TEST(ShowCommand, PrintsAnEmptyScheduleAsTheGoldenFile) {
    const Outcome r = run({show_fixture("empty.json")});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.out, read_golden(show_fixture("empty.golden.txt")));
}

// Dates "2026-03-02" and "2026-03-03" for days 1 and 2, null for day 3 (no date, no brackets).
// S5 is locked. The validator result has one violation; its message is printed as given, after
// the schedule and a blank line, under "The schedule has 1 violation:" (singular for one).
TEST(ShowCommand, PrintsDatesLockedMarkersAndViolationsAsTheGoldenFile) {
    const Outcome r = run({show_fixture("violations.json"), "--instance", kInstance});
    EXPECT_EQ(r.code, 0) << "show formats a result, it does not judge it";
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.out, read_golden(show_fixture("violations.golden.txt")));
}

// ---- Without the instance -------------------------------------------------------------------

// No instance: the file's own facts only. Location and actors are not in the file, so they are not
// printed (not guessed). 540-600 -> 09:00-10:00, 600-660 -> 10:00-11:00; S2 is locked.
TEST(ShowCommand, PrintsOnlyWhatTheScheduleFileStatesWithoutAnInstance) {
    const std::string schedule = write_temp("no_instance.json",
                                            R"({"days": [[{"scene": "S1", "start": 540, "end": 600},
                      {"scene": "S2", "start": 600, "end": 660, "locked": true}]]})");
    const Outcome r = run({schedule});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.out,
              "Day 1\n"
              "  09:00-10:00  S1\n"
              "  10:00-11:00  S2  [locked]\n");
}

// A validator result with no violations: "The schedule is valid." after the schedule.
TEST(ShowCommand, SaysTheScheduleIsValidWhenTheValidatorResultIsClean) {
    const std::string schedule = write_temp(
        "clean.json",
        R"({"days": [[]], "validator": {"valid": true, "violation_count": 0, "violations": []}})");
    EXPECT_EQ(run({schedule}).out,
              "Day 1\n"
              "  (no scenes)\n"
              "\n"
              "The schedule is valid.\n");
}

// Two violations: plural "violations", one "  - " line each, in the file's order.
TEST(ShowCommand, ListsEveryViolationInTheOrderOfTheFile) {
    const std::string schedule =
        write_temp("two_violations.json",
                   R"({"days": [[]], "validator": {"violations": [{"message": "First."},)"
                   R"( {"message": "Second."}]}})");
    EXPECT_EQ(run({schedule}).out,
              "Day 1\n"
              "  (no scenes)\n"
              "\n"
              "The schedule has 2 violations:\n"
              "  - First.\n"
              "  - Second.\n");
}

// A scene with two actors: both named, in the scene's order, joined by ", ".
TEST(ShowCommand, NamesEveryActorOfAScene) {
    const std::string instance =
        write_temp("two_actors_instance.json",
                   R"({"day_count": 1, "production_calendar": {"day_zero_weekday": "MONDAY"},
            "locations": [{"id": "L1", "availability": [{"start_day": 0, "end_day": 1}]}],
            "actors": [{"id": "A1", "availability": [{"start_day": 0, "end_day": 1}]},
                       {"id": "A2", "availability": [{"start_day": 0, "end_day": 1}]}],
            "scenes": [{"id": "X1", "location_id": "L1", "actor_ids": ["A1", "A2"],
                        "page_eighths": 8, "interior_exterior": "INTERIOR", "day_night": "DAY",
                        "duration_minutes": 60, "priority": 1}]})");
    const std::string schedule =
        write_temp("two_actors.json", R"({"days": [[{"scene": "X1", "start": 540, "end": 600}]]})");
    EXPECT_EQ(run({schedule, "--instance", instance}).out,
              "Day 1\n"
              "  09:00-10:00  X1 at L1 with A1, A2\n");
}

// ---- Time ------------------------------------------------------------------------------------

// 5 -> 0 h 5 min = 00:05. 1530 = 25 h 30 min = 25:30 (hours are not wrapped).
// 0 -> 00:00. 1439 = 23 h 59 min = 23:59.
TEST(ShowCommand, FormatsMinutesAsHoursAndMinutesWithoutWrappingPastMidnight) {
    const std::string schedule =
        write_temp("times.json", R"({"days": [[{"scene": "A", "start": 5, "end": 1530},)"
                                 R"( {"scene": "B", "start": 0, "end": 1439}]]})");
    EXPECT_EQ(run({schedule}).out,
              "Day 1\n"
              "  00:05-25:30  A\n"
              "  00:00-23:59  B\n");
}

// ---- Colour ----------------------------------------------------------------------------------

TEST(ShowCommand, PrintsNoAnsiEscapeUnlessColorIsAsked) {
    for (const std::string& schedule : {show_fixture("violations.json"), kKnownGood}) {
        const Outcome r = run({schedule, "--instance", kInstance});
        EXPECT_EQ(r.out.find('\x1b'), std::string::npos) << schedule;
    }
}

// With --color: the day header in bold, the locked marker in yellow, each violation line in red;
// the text between the escapes is the plain output. Removing every escape sequence gives the
// golden file back.
TEST(ShowCommand, ColorFlagAddsEscapesAroundHeadersLockedMarkersAndViolations) {
    const Outcome r = run({show_fixture("violations.json"), "--instance", kInstance, "--color"});
    EXPECT_EQ(r.code, 0);
    EXPECT_NE(r.out.find("\x1b[1mDay 1 (2026-03-02)\x1b[0m\n"), std::string::npos) << r.out;
    EXPECT_NE(r.out.find("with A_FREE  \x1b[33m[locked]\x1b[0m\n"), std::string::npos) << r.out;
    EXPECT_NE(r.out.find("\x1b[31m  - Scene S1 is on day 2, but actor A_AVAIL is not available "
                         "that day.\x1b[0m\n"),
              std::string::npos)
        << r.out;

    std::string stripped;
    for (std::size_t i = 0; i < r.out.size(); ++i) {
        if (r.out[i] == '\x1b') {
            i = r.out.find('m', i);  // every sequence used here ends in 'm'
            ASSERT_NE(i, std::string::npos);
        } else {
            stripped += r.out[i];
        }
    }
    EXPECT_EQ(stripped, read_golden(show_fixture("violations.golden.txt")));
}

// ---- Bad input -------------------------------------------------------------------------------

TEST(ShowCommand, ExitsOneOnWrongUsage) {
    EXPECT_EQ(run({}).code, 1);
    EXPECT_EQ(run({kKnownGood, kKnownGood}).code, 1);
    EXPECT_EQ(run({kKnownGood, "--nope"}).code, 1);
    EXPECT_EQ(run({kKnownGood, "--instance"}).code, 1);
    const Outcome r = run({});
    EXPECT_EQ(r.out, "");
    EXPECT_NE(r.err.find("usage: cuecut show <schedule.json>"), std::string::npos) << r.err;
}

TEST(ShowCommand, ExitsOneWhenAFileCannotBeRead) {
    const std::string missing =
        (fs::path(::testing::TempDir()) / "cuecut_show_no_such_file.json").string();
    const Outcome schedule = run({missing});
    EXPECT_EQ(schedule.code, 1);
    EXPECT_EQ(schedule.out, "");
    EXPECT_EQ(schedule.err, "cuecut show: cannot read " + missing + "\n");
    const Outcome instance = run({kKnownGood, "--instance", missing});
    EXPECT_EQ(instance.code, 1);
    EXPECT_EQ(instance.err, "cuecut show: cannot read " + missing + "\n");
}

TEST(ShowCommand, ExitsOneOnJsonThatDoesNotParseOrHasTheWrongShape) {
    const std::string not_json = write_temp("not_json.json", "{ \"days\": [ ");
    const Outcome r = run({not_json});
    EXPECT_EQ(r.code, 1);
    EXPECT_EQ(r.out, "");
    EXPECT_NE(r.err.find("cuecut show: " + not_json), std::string::npos) << r.err;
    EXPECT_NE(r.err.find("not valid JSON"), std::string::npos) << r.err;

    const std::vector<std::string> wrong = {
        R"({"slots": []})",                                              // no "days"
        R"({"days": [{}]})",                                             // a day is not an array
        R"({"days": [[{"start": 540, "end": 600}]]})",                   // no scene id
        R"({"days": [[{"scene": "S1", "start": 540.5, "end": 600}]]})",  // not whole minutes
        R"({"days": [[{"scene": "S1", "start": 540, "end": 600, "locked": "yes"}]]})",
        R"({"days": [[]], "dates": []})",      // dates and days differ
        R"({"days": [[]], "dates": [5]})",     // a date is not text
        R"({"days": [[]], "validator": []})",  // not an object
        R"({"days": [[]], "validator": {}})",  // no violations
        R"({"days": [[]], "validator": {"violations": [{"scene": "S1"}]}})"  // no message
    };
    for (std::size_t i = 0; i < wrong.size(); ++i) {
        SCOPED_TRACE(wrong[i]);
        const Outcome bad = run({write_temp("wrong_" + std::to_string(i) + ".json", wrong[i])});
        EXPECT_EQ(bad.code, 1);
        EXPECT_EQ(bad.out, "") << "nothing on stdout when the input is bad";
    }
}

// With an instance the file must be that instance's: 3 days, and scenes the instance has.
TEST(ShowCommand, ExitsOneWhenTheScheduleIsNotTheInstancesShape) {
    const Outcome two_days =
        run({write_temp("two_days.json", R"({"days": [[], []]})"), "--instance", kInstance});
    EXPECT_EQ(two_days.code, 1);
    const Outcome unknown =
        run({write_temp("unknown.json",
                        R"({"days": [[{"scene": "S99", "start": 540, "end": 600}], [], []]})"),
             "--instance", kInstance});
    EXPECT_EQ(unknown.code, 1);
    EXPECT_NE(unknown.err.find("S99"), std::string::npos) << unknown.err;
    const std::string not_an_instance = write_temp("not_instance.json", "this is not json");
    const Outcome bad_instance = run({kKnownGood, "--instance", not_an_instance});
    EXPECT_EQ(bad_instance.code, 1);
    EXPECT_NE(bad_instance.err.find(not_an_instance), std::string::npos) << bad_instance.err;
}

// ---- Determinism -----------------------------------------------------------------------------

TEST(ShowCommand, TheSameInputGivesByteIdenticalOutput) {
    const std::string bad = write_temp("determinism_bad.json", "{");
    for (const std::string& schedule :
         {kKnownGood, show_fixture("empty.json"), show_fixture("violations.json"), bad}) {
        for (const bool color : {false, true}) {
            SCOPED_TRACE(schedule + (color ? " --color" : ""));
            std::vector<std::string> args = {schedule, "--instance", kInstance};
            if (color) {
                args.push_back("--color");
            }
            const Outcome first = run(args);
            const Outcome second = run(args);
            const Outcome third = run(args);
            EXPECT_EQ(first.code, second.code);
            EXPECT_EQ(first.out, second.out);
            EXPECT_EQ(first.err, second.err);
            EXPECT_EQ(first.out, third.out);
            EXPECT_EQ(first.err, third.err);
        }
    }
}

}  // namespace
