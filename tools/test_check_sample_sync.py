"""Unit tests for check_sample_sync.py. Run: python3 tools/test_check_sample_sync.py"""

import pathlib
import tempfile
import unittest

import check_sample_sync as tool

ROOT = pathlib.Path(__file__).resolve().parent.parent


class CheckTest(unittest.TestCase):
    def setUp(self):
        self._dir = tempfile.TemporaryDirectory()
        self.addCleanup(self._dir.cleanup)
        self.fixture = pathlib.Path(self._dir.name) / "sample.json"
        self.mock = pathlib.Path(self._dir.name) / "sample-instance.json"

    def test_identical_files_pass(self):
        self.fixture.write_bytes(b'{"a": 1}\n')
        self.mock.write_bytes(b'{"a": 1}\n')
        self.assertEqual(tool.main([str(self.fixture), str(self.mock)]), 0)

    def test_files_that_differ_by_one_byte_fail(self):
        self.fixture.write_bytes(b'{"a": 1}\n')
        self.mock.write_bytes(b'{"a": 2}\n')
        self.assertEqual(tool.main([str(self.fixture), str(self.mock)]), 1)

    def test_a_missing_copy_fails_with_a_usage_error(self):
        self.fixture.write_bytes(b"{}\n")
        self.assertEqual(tool.main([str(self.fixture), str(self.mock)]), 2)

    def test_the_real_mock_copy_is_the_fixture(self):
        self.assertEqual(tool.main([]), 0)


if __name__ == "__main__":
    unittest.main()
