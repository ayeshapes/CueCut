#!/usr/bin/env python3
"""Convert Google Benchmark JSON output to a flat CSV.

Columns: name,iterations,time,cpu_time. The two time columns are real time
and CPU time per iteration, both normalised to nanoseconds. Aggregate rows
(mean, median, ...) are kept; their names carry the suffix. Benchmarks that
reported an error are skipped with a note on stderr.

Usage: bench_json_to_csv.py results.json [-o results.csv]
Standard library only.
"""

import argparse
import csv
import json
import sys

NS_PER_UNIT = {"ns": 1.0, "us": 1e3, "ms": 1e6, "s": 1e9}
HEADER = ["name", "iterations", "time", "cpu_time"]


class ConversionError(Exception):
    """The input is not usable Google Benchmark JSON."""


def _to_ns(value, unit, name):
    if unit not in NS_PER_UNIT:
        raise ConversionError(f"{name}: unknown time_unit {unit!r}")
    return value * NS_PER_UNIT[unit]


def convert(data):
    """Return (rows, skipped_names) for a parsed Google Benchmark JSON document."""
    if not isinstance(data, dict) or not isinstance(data.get("benchmarks"), list):
        raise ConversionError("input has no 'benchmarks' list")
    rows, skipped = [], []
    for entry in data["benchmarks"]:
        name = entry.get("name", "<unnamed>")
        if entry.get("error_occurred"):
            skipped.append(name)
            continue
        try:
            unit = entry["time_unit"]
            rows.append(
                [
                    name,
                    int(entry["iterations"]),
                    f"{_to_ns(float(entry['real_time']), unit, name):.3f}",
                    f"{_to_ns(float(entry['cpu_time']), unit, name):.3f}",
                ]
            )
        except KeyError as missing:
            raise ConversionError(f"{name}: missing field {missing}") from None
    return rows, skipped


def write_csv(rows, out):
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(HEADER)
    writer.writerows(rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("input", help="Google Benchmark JSON file")
    parser.add_argument("-o", "--output", help="CSV file to write (default: stdout)")
    args = parser.parse_args(argv)
    try:
        with open(args.input, encoding="utf-8") as handle:
            rows, skipped = convert(json.load(handle))
    except (OSError, json.JSONDecodeError, ConversionError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2
    for name in skipped:
        print(f"note: skipped {name} (error_occurred)", file=sys.stderr)
    if args.output:
        with open(args.output, "w", encoding="utf-8", newline="") as handle:
            write_csv(rows, handle)
    else:
        write_csv(rows, sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
