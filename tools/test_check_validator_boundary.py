"""Tests for check_validator_boundary.sh (the CI grep that keeps search out of the validator).

Each test builds a throw-away tree with an engine/validator directory, runs the checker on it
and looks at the exit code. The "adds a search header" cases are the ticket's own acceptance
test: a clean tree passes, the same tree with one forbidden include fails and names the file.
"""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
REPO = TOOLS.parent
CHECKER = TOOLS / "check_validator_boundary.sh"

CLEAN_SOURCE = """\
#include "cuecut/validator/validator.hpp"

#include <string>
#include <vector>

#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/schedule.hpp"
"""


DENY_LIST = TOOLS / "validator_deny_list.txt"


def run_checker(root, deny_list=None):
    env = dict(os.environ)
    if deny_list is not None:
        env["CUECUT_VALIDATOR_DENY_LIST"] = str(deny_list)
    return subprocess.run(
        ["bash", str(CHECKER), str(root)], capture_output=True, text=True, check=False, env=env
    )


class CheckValidatorBoundary(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="validator-boundary-")
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.dir = Path(self.tmp) / "engine" / "validator" / "src"
        self.dir.mkdir(parents=True)
        self.source = self.dir / "validator.cpp"
        self.source.write_text(CLEAN_SOURCE)

    def add_line(self, line, name="validator.cpp"):
        path = self.dir / name
        text = path.read_text() if path.exists() else ""
        path.write_text(text + line + "\n")

    def assert_fails_naming(self, line, name="validator.cpp"):
        self.add_line(line, name)
        result = run_checker(self.tmp)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(name, result.stdout + result.stderr)
        self.assertIn(line.strip(), result.stdout + result.stderr)

    # ---- passes ------------------------------------------------------------------------

    def test_a_clean_tree_passes(self):
        result = run_checker(self.tmp)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_the_real_validator_directory_passes(self):
        result = run_checker(REPO)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_an_allowed_model_header_is_not_a_false_alarm(self):
        self.add_line('#include "cuecut/engine/actor.hpp"')
        self.add_line('#  include   <cstdint>')
        self.add_line("// the search is somebody else's: only includes are checked, not comments")
        result = run_checker(self.tmp)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    # ---- fails: the ticket's acceptance test ----------------------------------------------

    def test_fails_when_a_search_header_is_added(self):
        self.assert_fails_naming('#include "cuecut/engine/search/local_search.hpp"')

    def test_fails_when_a_generator_header_is_added(self):
        self.assert_fails_naming('#include "cuecut/engine/generator/scene_generator.hpp"')

    def test_the_deny_list_names_the_future_search_directories(self):
        entries = [
            line.strip() for line in DENY_LIST.read_text().splitlines()
            if line.strip() and not line.strip().startswith("#")
        ]
        for directory in ("engine/search/", "engine/optimizer/", "engine/generator/"):
            self.assertIn(directory, entries)

    def test_fails_when_an_optimizer_header_is_added(self):
        self.assert_fails_naming('#include "cuecut/engine/optimizer/objective.hpp"')

    def test_fails_when_a_search_header_is_added_to_a_header_file(self):
        self.assert_fails_naming('#include "cuecut/search/neighbourhood.hpp"', "extra.hpp")

    def test_fails_when_search_code_is_named_without_an_include(self):
        self.assert_fails_naming("using namespace cuecut::engine::search;")

    def test_fails_for_the_shared_evaluator_registry(self):
        # The search asks the same evaluators can_place(); the validator must not share them.
        self.assert_fails_naming('#include "cuecut/engine/hard_constraint.hpp"')

    def test_fails_for_an_engine_header_that_is_not_on_the_allow_list(self):
        # A future search header with an innocent name is still refused: the list is closed.
        self.assert_fails_naming('#include "cuecut/engine/move_generator.hpp"')

    def test_fails_for_search_includes_in_angle_brackets_or_with_odd_spacing(self):
        self.assert_fails_naming("#include <cuecut/engine/search/tabu.hpp>", "a.cpp")
        self.assert_fails_naming("  #   include\t\"cuecut/engine/search/beam.hpp\"", "b.cpp")

    def test_fails_for_a_relative_include_that_reaches_outside(self):
        self.assert_fails_naming('#include "../../search/local_search.hpp"')

    def test_fails_for_a_third_party_header_outside_the_standard_library(self):
        self.assert_fails_naming('#include "spdlog/spdlog.h"')

    def test_fails_when_the_cmake_file_links_a_search_target(self):
        cmake = Path(self.tmp) / "engine" / "validator" / "CMakeLists.txt"
        cmake.write_text("target_link_libraries(cuecut_validator PUBLIC cuecut_engine cuecut_search)\n")
        result = run_checker(self.tmp)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("CMakeLists.txt", result.stdout + result.stderr)

    def test_fails_when_the_cmake_file_compiles_a_file_from_outside_the_directory(self):
        cmake = Path(self.tmp) / "engine" / "validator" / "CMakeLists.txt"
        cmake.write_text("add_library(cuecut_validator STATIC ../src/shared_rules.cpp)\n")
        result = run_checker(self.tmp)
        self.assertNotEqual(result.returncode, 0, result.stdout)

    def test_a_cmake_comment_that_names_the_search_is_not_a_false_alarm(self):
        cmake = Path(self.tmp) / "engine" / "validator" / "CMakeLists.txt"
        cmake.write_text("# Never links the search or the optimizer.\nadd_library(cuecut_validator STATIC src/validator.cpp)\n")
        result = run_checker(self.tmp)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_fails_when_there_is_no_validator_directory(self):
        # A guard that scans nothing would pass for the wrong reason.
        empty = tempfile.mkdtemp(prefix="validator-boundary-empty-")
        self.addCleanup(shutil.rmtree, empty, ignore_errors=True)
        self.assertNotEqual(run_checker(empty).returncode, 0)

    # ---- the deny-list is one file, and editing it is enough ---------------------------------

    def write_deny_list(self, text):
        path = Path(self.tmp) / "deny.txt"
        path.write_text(text)
        return path

    def test_a_new_deny_list_entry_blocks_an_otherwise_allowed_header(self):
        # schedule.hpp is a model header the validator may use; adding one line to the
        # deny-list is all it takes to forbid it. This is how a new search directory is added.
        self.add_line('#include "cuecut/engine/schedule.hpp"')
        self.assertEqual(run_checker(self.tmp).returncode, 0)
        extended = self.write_deny_list("search\n# a comment\n\n  engine/schedule.hpp  # trailing\n")
        result = run_checker(self.tmp, extended)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("deny-list", result.stdout)
        self.assertIn("engine/schedule.hpp", result.stdout)

    def test_a_new_single_word_entry_also_blocks_a_namespace_and_a_cmake_mention(self):
        deny = self.write_deny_list("planner\n")
        self.add_line("using namespace cuecut::planner::moves;", "ns.cpp")
        self.assertNotEqual(run_checker(self.tmp, deny).returncode, 0)
        (self.dir / "ns.cpp").unlink()
        cmake = Path(self.tmp) / "engine" / "validator" / "CMakeLists.txt"
        cmake.write_text("target_link_libraries(cuecut_validator PUBLIC cuecut_planner)\n")
        self.assertNotEqual(run_checker(self.tmp, deny).returncode, 0)

    def test_comments_and_blank_lines_in_the_deny_list_are_not_entries(self):
        deny = self.write_deny_list("# only a comment\n\nsearch\n")
        self.assertEqual(run_checker(self.tmp, deny).returncode, 0)

    def test_a_missing_or_empty_deny_list_is_an_error_not_a_pass(self):
        self.assertEqual(run_checker(self.tmp, Path(self.tmp) / "nope.txt").returncode, 2)
        self.assertEqual(run_checker(self.tmp, self.write_deny_list("# nothing\n\n")).returncode, 2)

    def test_the_real_tree_fails_when_a_search_header_is_added_temporarily(self):
        # Copy the real validator directory, add one search include, run the checker on the copy.
        root = Path(self.tmp) / "copy"
        shutil.copytree(REPO / "engine" / "validator", root / "engine" / "validator")
        self.assertEqual(run_checker(root).returncode, 0)
        victim = next((root / "engine" / "validator").rglob("*.cpp"))
        with victim.open("a") as handle:
            handle.write('#include "cuecut/engine/search/local_search.hpp"\n')
        result = run_checker(root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(victim.name, result.stdout + result.stderr)


if __name__ == "__main__":
    os.environ.setdefault("PYTHONDONTWRITEBYTECODE", "1")
    unittest.main()
