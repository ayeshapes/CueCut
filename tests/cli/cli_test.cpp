// The `cuecut` dispatcher and the exit-code contract (cli/README.md, "Exit codes"):
//   0 ok / valid, 1 bad input, 2 violation or infeasible instance, 3 internal error,
//   4 cancelled (reserved, never returned).
// The commands are run in process through run_cli, with their output captured. Exit 3 cannot be
// reached by any input a user can write, so it is tested with a command injected into the
// dispatcher that throws.
#include "cuecut/cli/cli.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"
#include "cuecut/cli/file_io.hpp"
#include "cuecut/engine/status.hpp"

namespace {

namespace fs = std::filesystem;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

struct Outcome {
    int code = -1;
    std::string out;
    std::string err;
};

Outcome run(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    Outcome result;
    result.code = cuecut::cli::run_cli(args, out, err);
    result.out = out.str();
    result.err = err.str();
    return result;
}

std::string fixture(const std::string& relative) {
    return (fs::path(CUECUT_FIXTURES_DIR) / relative).string();
}

const std::string kInstance = fixture("violations/instance.json");
const std::string kKnownGood = fixture("violations/cases/known_good.json");
const std::string kActorUnavailable = fixture("violations/cases/availability_actor.json");
// Well-formed instances that no schedule can satisfy: a scene with no feasible day, a cycle.
const std::string kEmptyDomain = fixture("sample-empty-domain.json");
const std::string kCycle = fixture("sample-cyclic-dependency.json");

// ---- The mapping from engine codes to exit codes ---------------------------------------------

TEST(CliExitCodes, TheNumbersAreTheContract) {
    EXPECT_EQ(cuecut::cli::kExitOk, 0);
    EXPECT_EQ(cuecut::cli::kExitBadInput, 1);
    EXPECT_EQ(cuecut::cli::kExitInfeasible, 2);
    EXPECT_EQ(cuecut::cli::kExitInternal, 3);
    EXPECT_EQ(cuecut::cli::kExitCancelled, 4);
}

TEST(CliExitCodes, AStatusMapsByItsCode) {
    using cuecut::cli::exit_code_for;
    EXPECT_EQ(exit_code_for(Status()), 0);
    for (const StatusCode code : {StatusCode::InvalidArgument, StatusCode::NotFound,
                                  StatusCode::AlreadyExists, StatusCode::IoError}) {
        EXPECT_EQ(exit_code_for(Status::error(code, "x")), 1) << static_cast<int>(code);
    }
    for (const StatusCode code : {StatusCode::ConstraintViolation, StatusCode::Infeasible}) {
        EXPECT_EQ(exit_code_for(Status::error(code, "x")), 2) << static_cast<int>(code);
    }
    EXPECT_EQ(exit_code_for(Status::error(StatusCode::Internal, "x")), 3);
    EXPECT_EQ(exit_code_for(Status::error(static_cast<StatusCode>(200), "x")), 3)
        << "a code this CLI does not know is a bug, not the caller's mistake";
}

TEST(CliExitCodes, NoStatusMapsToTheReservedCancelledCode) {
    for (int value = 0; value <= 7; ++value) {
        const auto code = static_cast<StatusCode>(value);
        const Status status =
            code == StatusCode::Ok ? Status() : Status::error(code, "x");
        EXPECT_NE(cuecut::cli::exit_code_for(status), 4) << value;
    }
}

// ---- Each exit code, through the dispatcher --------------------------------------------------

TEST(Cli, ExitsZeroForAValidSchedule) {
    const Outcome r = run({"validate", kInstance, kKnownGood});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.err, "");
}

// The Docker smoke test (.github/workflows/ci.yml) runs this exact pair; it must stay valid.
TEST(Cli, TheSampleProductionAndItsSampleScheduleAreValid) {
    const Outcome r =
        run({"validate", fixture("sample.json"), fixture("sample-schedule.json")});
    EXPECT_EQ(r.code, 0) << r.out << r.err;
    EXPECT_EQ(r.out, "The schedule is valid.\n");
}

TEST(Cli, ExitsZeroForShow) {
    const Outcome r = run({"show", kKnownGood});
    EXPECT_EQ(r.code, 0);
    EXPECT_EQ(r.err, "");
}

TEST(Cli, ExitsOneOnMalformedJsonAndUnreadableFiles) {
    const std::string bad = (fs::path(::testing::TempDir()) / "cuecut_cli_bad.json").string();
    {
        std::FILE* file = std::fopen(bad.c_str(), "wb");
        ASSERT_NE(file, nullptr);
        std::fputs("{ \"days\": [ ", file);
        std::fclose(file);
    }
    const std::string missing =
        (fs::path(::testing::TempDir()) / "cuecut_cli_no_such_file.json").string();
    for (const std::vector<std::string>& args : std::vector<std::vector<std::string>>{
             {"validate", kInstance, bad},
             {"validate", bad, kKnownGood},
             {"validate", kInstance, missing},
             {"show", bad},
             {"show", missing},
             {"show", kKnownGood, "--instance", bad},
             {"show", ::testing::TempDir()},  // a directory is not a readable file
         }) {
        SCOPED_TRACE(args.back());
        const Outcome r = run(args);
        EXPECT_EQ(r.code, 1);
        EXPECT_EQ(r.out, "") << "nothing on stdout when the input is bad";
        EXPECT_FALSE(r.err.empty());
    }
}

TEST(Cli, ExitsOneOnWrongUsage) {
    EXPECT_EQ(run({}).code, 1);
    EXPECT_EQ(run({"frobnicate"}).code, 1);
    EXPECT_EQ(run({"validate"}).code, 1);
    EXPECT_EQ(run({"show"}).code, 1);
    const Outcome none = run({});
    EXPECT_EQ(none.out, "");
    EXPECT_NE(none.err.find("usage: cuecut <command>"), std::string::npos) << none.err;
    const Outcome unknown = run({"frobnicate"});
    EXPECT_NE(unknown.err.find("unknown command 'frobnicate'"), std::string::npos) << unknown.err;
}

TEST(Cli, HelpPrintsUsageOnStdoutAndExitsZero) {
    for (const char* flag : {"--help", "-h"}) {
        const Outcome r = run({flag});
        EXPECT_EQ(r.code, 0);
        EXPECT_EQ(r.err, "");
        EXPECT_NE(r.out.find("usage: cuecut <command>"), std::string::npos);
    }
}

TEST(Cli, ExitsTwoWhenAHardConstraintIsViolated) {
    const Outcome r = run({"validate", kInstance, kActorUnavailable});
    EXPECT_EQ(r.code, 2);
    EXPECT_EQ(r.err, "");
}

TEST(Cli, ExitsTwoWhenTheInstanceIsInfeasible) {
    for (const std::string& instance : {kEmptyDomain, kCycle}) {
        SCOPED_TRACE(instance);
        const Outcome v = run({"validate", instance, kKnownGood});
        EXPECT_EQ(v.code, 2);
        EXPECT_EQ(v.out, "");
        EXPECT_NE(v.err.find("INFEASIBLE"), std::string::npos) << v.err;
        const Outcome s = run({"show", kKnownGood, "--instance", instance});
        EXPECT_EQ(s.code, 2);
        EXPECT_EQ(s.out, "");
    }
}

TEST(Cli, ExitsThreeWhenACommandThrows) {
    const std::vector<cuecut::cli::Command> commands = {
        {"std", [](const std::vector<std::string>&, std::ostream&, std::ostream&) -> int {
             throw std::runtime_error("boom");
         }},
        {"other", [](const std::vector<std::string>&, std::ostream&, std::ostream&) -> int {
             throw 42;
         }},
    };
    for (const char* name : {"std", "other"}) {
        std::ostringstream out;
        std::ostringstream err;
        EXPECT_EQ(cuecut::cli::run_cli({name}, out, err, commands), 3) << name;
        EXPECT_EQ(out.str(), "");
        EXPECT_NE(err.str().find("internal error"), std::string::npos) << err.str();
    }
    std::ostringstream out;
    std::ostringstream err;
    cuecut::cli::run_cli({"std"}, out, err, commands);
    EXPECT_NE(err.str().find("boom"), std::string::npos) << err.str();
}

TEST(Cli, PassesTheArgumentsAfterTheCommandNameToTheCommand) {
    std::vector<std::string> seen;
    const std::vector<cuecut::cli::Command> commands = {
        {"echo", [&seen](const std::vector<std::string>& args, std::ostream&, std::ostream&) {
             seen = args;
             return 0;
         }}};
    std::ostringstream out;
    std::ostringstream err;
    EXPECT_EQ(cuecut::cli::run_cli({"echo", "a", "--b"}, out, err, commands), 0);
    EXPECT_EQ(seen, (std::vector<std::string>{"a", "--b"}));
}

TEST(Cli, NoInputProducesTheReservedCancelledCode) {
    const std::vector<std::vector<std::string>> inputs = {
        {},
        {"--help"},
        {"nope"},
        {"validate", kInstance, kKnownGood},
        {"validate", kInstance, kActorUnavailable},
        {"validate", kEmptyDomain, kKnownGood},
        {"show", kKnownGood},
        {"show", "/no/such/file"},
    };
    for (const std::vector<std::string>& args : inputs) {
        EXPECT_NE(run(args).code, 4);
    }
}

// ---- Stable output ---------------------------------------------------------------------------

TEST(Cli, TheSameInputGivesByteIdenticalOutputOnTwoRuns) {
    const std::vector<std::vector<std::string>> inputs = {
        {"validate", kInstance, kKnownGood},
        {"validate", kInstance, kActorUnavailable},
        {"validate", kInstance, kActorUnavailable, "--format", "json"},
        {"validate", kEmptyDomain, kKnownGood},
        {"show", kKnownGood, "--instance", kInstance},
        {"show", fixture("show/violations.json"), "--instance", kInstance},
        {"show", fixture("show/violations.json"), "--instance", kInstance, "--color"},
        {"show", fixture("show/empty.json")},
        {"show", "/no/such/file"},
        {"bogus"},
    };
    for (const std::vector<std::string>& args : inputs) {
        SCOPED_TRACE(args.front() + " " + (args.size() > 1 ? args[1] : ""));
        const Outcome first = run(args);
        const Outcome second = run(args);
        EXPECT_EQ(first.code, second.code);
        EXPECT_EQ(first.out, second.out);
        EXPECT_EQ(first.err, second.err);
    }
}

// ---- File reading ----------------------------------------------------------------------------

TEST(CliFileIo, ReadsAnEmptyFileAsEmptyText) {
    const std::string path = (fs::path(::testing::TempDir()) / "cuecut_cli_empty.txt").string();
    std::FILE* file = std::fopen(path.c_str(), "wb");
    ASSERT_NE(file, nullptr);
    std::fclose(file);
    std::string content = "untouched";
    EXPECT_TRUE(cuecut::cli::read_file(path, content));
    EXPECT_EQ(content, "");
}

TEST(CliFileIo, RefusesADirectoryAndAMissingFileAndLeavesTheContentAlone) {
    std::string content = "untouched";
    EXPECT_FALSE(cuecut::cli::read_file(::testing::TempDir(), content));
    EXPECT_FALSE(cuecut::cli::read_file("/no/such/file", content));
    EXPECT_EQ(content, "untouched");
}

}  // namespace
