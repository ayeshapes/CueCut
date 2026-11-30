#!/usr/bin/env python3
"""Fail when the mock's sample instance is not a byte-for-byte copy of the engine fixture.

tests/fixtures/sample.json is the source. web/mock/data/sample-instance.json is a copy,
so the mock serves the data the engine tests load (ticket M1-18).

Usage: check_sample_sync.py [FIXTURE MOCK_COPY]
Exit status: 0 identical, 1 different, 2 a file cannot be read.
To fix a difference: cp tests/fixtures/sample.json web/mock/data/sample-instance.json
Standard library only.
"""

import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FIXTURE = ROOT / "tests" / "fixtures" / "sample.json"
MOCK_COPY = ROOT / "web" / "mock" / "data" / "sample-instance.json"


def main(argv):
    if len(argv) not in (0, 2):
        print(__doc__, file=sys.stderr)
        return 2
    fixture, mock_copy = (pathlib.Path(p) for p in argv) if argv else (FIXTURE, MOCK_COPY)
    try:
        expected = fixture.read_bytes()
        actual = mock_copy.read_bytes()
    except OSError as error:
        print(f"check_sample_sync: {error}", file=sys.stderr)
        return 2
    if expected != actual:
        print(
            f"check_sample_sync: {mock_copy} differs from {fixture}.\n"
            f"  Fix: cp {fixture} {mock_copy}",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
