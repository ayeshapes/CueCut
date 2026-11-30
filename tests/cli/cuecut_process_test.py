"""End-to-end check of the real `cuecut` executable: process exit codes, golden output and
byte-stable output across runs. The in-process tests (cli_test.cpp, show_command_test.cpp,
validate_command_test.cpp) cover the logic; this one covers main() and the process boundary.

Exit 3 (internal error) cannot be produced by any input, so it is covered in cli_test.cpp by a
command that throws. Exit 4 is reserved: this test asserts it never appears.

usage: cuecut_process_test.py <path to cuecut> <fixtures dir>
"""
import os
import subprocess
import sys
import tempfile

exe, fixtures = sys.argv[1], sys.argv[2]
failures = []


def run(*args):
    done = subprocess.run([exe, *args], capture_output=True, check=False)
    again = subprocess.run([exe, *args], capture_output=True, check=False)
    if (done.returncode, done.stdout, done.stderr) != (again.returncode, again.stdout, again.stderr):
        failures.append(f"{args}: two runs differ")
    if done.returncode == 4:
        failures.append(f"{args}: exit 4 is reserved")
    return done


def expect(args, code, stdout=None, golden=None):
    done = run(*args)
    if done.returncode != code:
        failures.append(f"{args}: exit {done.returncode}, expected {code}; stderr={done.stderr!r}")
    if golden is not None:
        with open(os.path.join(fixtures, golden), "rb") as f:
            stdout = f.read()
    if stdout is not None and done.stdout != stdout:
        failures.append(f"{args}: stdout differs from {golden or 'expected'}:\n{done.stdout!r}")
    if code == 1 and done.stdout != b"":
        failures.append(f"{args}: stdout must be empty on bad input")
    if b"\x1b" in done.stdout and "--color" not in args:
        failures.append(f"{args}: escape sequence without --color")


def fx(name):
    return os.path.join(fixtures, name)


instance = fx("violations/instance.json")
good = fx("violations/cases/known_good.json")
actor = fx("violations/cases/availability_actor.json")

# 0: valid, and show's three golden files.
expect(["validate", instance, good], 0, stdout=b"The schedule is valid.\n")
expect(["show", good, "--instance", instance], 0, golden="show/known_good.golden.txt")
expect(["show", fx("show/empty.json")], 0, golden="show/empty.golden.txt")
expect(["show", fx("show/violations.json"), "--instance", instance], 0,
       golden="show/violations.golden.txt")
expect(["validate", fx("sample.json"), fx("sample-schedule.json")], 0,
       stdout=b"The schedule is valid.\n")  # the Docker smoke test
expect(["--help"], 0)

# 2: a violated hard constraint; an infeasible instance.
expect(["validate", instance, actor], 2)
expect(["validate", fx("sample-empty-domain.json"), good], 2)
expect(["validate", fx("sample-cyclic-dependency.json"), good], 2)

# 1: usage, unreadable, malformed.
with tempfile.TemporaryDirectory() as tmp:
    bad = os.path.join(tmp, "bad.json")
    with open(bad, "w") as f:
        f.write('{ "days": [ ')
    expect([], 1)
    expect(["nope"], 1)
    expect(["validate", instance], 1)
    expect(["validate", instance, os.path.join(tmp, "missing.json")], 1)
    expect(["validate", instance, bad], 1)
    expect(["show", bad], 1)
    expect(["show", tmp], 1)  # a directory

if failures:
    print("\n".join(failures))
    sys.exit(1)
print("ok")
