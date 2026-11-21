"""Unit tests for bench_json_to_csv.py. Run: python3 tools/test_bench_json_to_csv.py"""

import csv
import io
import json
import os
import pathlib
import tempfile
import unittest

import bench_json_to_csv as tool

ROOT = pathlib.Path(__file__).resolve().parent.parent
SAMPLE = ROOT / "tests" / "fixtures" / "bench" / "sample_benchmark.json"


def load_sample():
    with open(SAMPLE, encoding="utf-8") as handle:
        return json.load(handle)


class ConvertTest(unittest.TestCase):
    def test_normalises_times_to_nanoseconds(self):
        rows, _ = tool.convert(load_sample())
        by_name = {row[0]: row for row in rows}
        self.assertEqual(by_name["BM_SceneEndMinute"], ["BM_SceneEndMinute", 1000000, "12.500", "12.250"])
        self.assertEqual(by_name["BM_SlowThing/64"], ["BM_SlowThing/64", 100, "2500000.000", "2000000.000"])
        self.assertEqual(by_name["BM_SlowThing/64_mean"], ["BM_SlowThing/64_mean", 3, "3000.000", "1500.000"])

    def test_skips_benchmarks_that_reported_an_error(self):
        rows, skipped = tool.convert(load_sample())
        self.assertEqual(skipped, ["BM_Broken"])
        self.assertNotIn("BM_Broken", [row[0] for row in rows])

    def test_rejects_input_without_a_benchmarks_list(self):
        with self.assertRaises(tool.ConversionError):
            tool.convert({"context": {}})

    def test_rejects_an_unknown_time_unit(self):
        data = {"benchmarks": [{"name": "x", "iterations": 1, "real_time": 1, "cpu_time": 1, "time_unit": "fortnight"}]}
        with self.assertRaises(tool.ConversionError):
            tool.convert(data)

    def test_rejects_a_missing_field(self):
        data = {"benchmarks": [{"name": "x", "iterations": 1, "time_unit": "ns"}]}
        with self.assertRaises(tool.ConversionError):
            tool.convert(data)


class WriteCsvTest(unittest.TestCase):
    def test_writes_the_header_then_one_line_per_row(self):
        rows, _ = tool.convert(load_sample())
        out = io.StringIO()
        tool.write_csv(rows, out)
        parsed = list(csv.reader(io.StringIO(out.getvalue())))
        self.assertEqual(parsed[0], ["name", "iterations", "time", "cpu_time"])
        self.assertEqual(len(parsed), 1 + 3)


class MainTest(unittest.TestCase):
    def test_writes_the_output_file_and_returns_zero(self):
        with tempfile.TemporaryDirectory() as tmp:
            target = os.path.join(tmp, "out.csv")
            self.assertEqual(tool.main([str(SAMPLE), "-o", target]), 0)
            with open(target, encoding="utf-8") as handle:
                self.assertTrue(handle.read().startswith("name,iterations,time,cpu_time\n"))

    def test_returns_nonzero_for_a_missing_input_file(self):
        self.assertEqual(tool.main(["/nonexistent/results.json"]), 2)


if __name__ == "__main__":
    unittest.main()
