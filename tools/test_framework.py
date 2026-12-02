#!/usr/bin/env python3
"""Tests for the C test framework (fw/common/test.h) and for tools/run_all.py.

The framework is compiled for the host with fw/host/hal.h, so its behaviour
(filtering, failure counting, exit status) is checked without any simulator.
Run with:  make tools-test
"""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_all  # noqa: E402

ROOT = run_all.ROOT
SELFTEST = ROOT / "fw" / "host" / "selftest.c"


def build_and_run(tmp, *defines):
    exe = Path(tmp) / "selftest"
    cmd = ["gcc", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
           "-I", str(ROOT / "fw" / "host"), "-I", str(ROOT / "fw" / "common")]
    cmd += list(defines) + [str(SELFTEST), "-o", str(exe)]
    build = subprocess.run(cmd, capture_output=True, text=True)
    if build.returncode != 0:
        raise AssertionError("build failed:\n" + build.stderr)
    run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
    return run.returncode, run.stdout


@unittest.skipUnless(shutil.which("gcc"), "gcc not available")
class TestFramework(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def test_all_pass(self):
        code, out = build_and_run(self.tmp.name)
        self.assertEqual(code, 0, out)
        self.assertIn("[======] 4 run, 0 failed", out)
        self.assertIn("RESULT: PASS", out)
        passed, failed = run_all.parse_test_lines(out)
        self.assertEqual(len(passed), 4)
        self.assertEqual(failed, [])

    def test_failures_are_counted_and_reported(self):
        code, out = build_and_run(self.tmp.name, "-DSELFTEST_FAILING")
        self.assertEqual(code, 1, out)
        self.assertIn("[ FAIL ] test_deliberate_failure", out)
        self.assertIn("got 0x00000001 expected 0x00000002", out)
        self.assertIn("FAIL: 1 == 2  (", out)              # the plain CHECK form
        self.assertIn("[ FAIL ] test_no_checks (no checks)", out)
        self.assertIn("[======] 6 run, 2 failed", out)
        self.assertIn("RESULT: FAIL", out)
        passed, failed = run_all.parse_test_lines(out)
        self.assertEqual(len(passed), 4)
        self.assertEqual(len(failed), 2)

    def test_filter_selects_by_fragment(self):
        code, out = build_and_run(self.tmp.name, '-DTEST_FILTER="contains"')
        self.assertEqual(code, 0, out)
        self.assertIn("[======] 1 run, 0 failed", out)
        self.assertIn('filter "contains"', out)

    def test_filter_with_several_fragments(self):
        code, out = build_and_run(self.tmp.name, '-DTEST_FILTER="contains,selected"')
        self.assertEqual(code, 0, out)
        self.assertIn("[======] 2 run, 0 failed", out)

    def test_filter_can_skip_a_failing_test(self):
        code, out = build_and_run(self.tmp.name, "-DSELFTEST_FAILING",
                                  '-DTEST_FILTER="checks_pass"')
        self.assertEqual(code, 0, out)
        self.assertNotIn("test_deliberate_failure", out)

    def test_filter_matching_nothing_fails(self):
        code, out = build_and_run(self.tmp.name, '-DTEST_FILTER="nomatch"')
        self.assertEqual(code, 1, out)
        self.assertIn(run_all.NO_MATCH, out)


def plat(parser, filterable=False):
    return run_all.Platform("x", "x", ("true",), parser, filterable)


class TestJudge(unittest.TestCase):
    FW_PASS = "[ RUN  ] test_a\n[  OK  ] test_a\n[  OK  ] test_b\nRESULT: PASS\n"
    FW_FAIL = "[  OK  ] test_a\n[ FAIL ] test_b\nRESULT: FAIL\n"

    def test_firmware_pass(self):
        r = run_all.judge(plat("firmware"), 0, self.FW_PASS)
        self.assertEqual(r.status, "PASS")
        self.assertEqual(r.passed, ["test_a", "test_b"])

    def test_firmware_fail(self):
        r = run_all.judge(plat("firmware"), 2, self.FW_FAIL)
        self.assertEqual(r.status, "FAIL")
        self.assertEqual(r.failed, ["test_b"])

    def test_failure_with_exit_zero_is_an_error(self):
        r = run_all.judge(plat("firmware"), 0, self.FW_FAIL)
        self.assertEqual(r.status, "ERROR")

    def test_no_results_with_exit_zero_is_an_error(self):
        r = run_all.judge(plat("firmware"), 0, "Hello\n")
        self.assertEqual(r.status, "ERROR")

    def test_timeout(self):
        r = run_all.judge(plat("firmware"), None, "")
        self.assertEqual(r.status, "TIMEOUT")
        self.assertFalse(r.ok)

    def test_no_match_is_ok_only_with_a_filter(self):
        text = "RESULT: FAIL (%s)\n" % run_all.NO_MATCH
        self.assertEqual(run_all.judge(plat("firmware"), 2, text, True).status, "NO MATCH")
        self.assertTrue(run_all.judge(plat("firmware"), 2, text, True).ok)
        self.assertEqual(run_all.judge(plat("firmware"), 2, text, False).status, "FAIL")

    def test_uart_testbench_lines_are_not_test_names(self):
        text = ("[  OK  ] send 0x00 -> got 0x00, frame = 160 cycles\n"
                "\nChecks: 65, failed: 0\n")
        r = run_all.judge(plat("checks"), 0, text)
        self.assertEqual(r.status, "PASS")
        self.assertEqual(r.detail, "65 checks, 0 failed")

    def test_checks_summary_with_failures(self):
        r = run_all.judge(plat("checks"), 1, "Checks: 65, failed: 3\n")
        self.assertEqual(r.status, "FAIL")
        self.assertEqual(r.failed, ["3 of 65 checks"])

    def test_unittest_output(self):
        text = ("test_a (test_regs.TestX.test_a) ... ok\n"
                "test_b (test_regs.TestX.test_b) ... FAIL\n"
                "test_c (test_regs.TestX.test_c) ... skipped 'no gcc'\n"
                "----------------------------------------------------------------------\n"
                "Ran 3 tests in 0.1s\n\nFAILED (failures=1, skipped=1)\n")
        r = run_all.judge(plat("unittest"), 1, text)
        self.assertEqual(r.status, "FAIL")
        self.assertEqual(r.passed, ["TestX.test_a"])
        self.assertEqual(r.failed, ["TestX.test_b"])

    def test_unittest_output_older_python_format(self):
        text = "test_a (test_regs.TestX) ... ok\nRan 1 test in 0.0s\n\nOK\n"
        r = run_all.judge(plat("unittest"), 0, text)
        self.assertEqual(r.status, "PASS")
        self.assertEqual(r.passed, ["TestX.test_a"])

    def test_exit_status_only(self):
        self.assertEqual(run_all.judge(plat("exit"), 0, "anything").status, "PASS")
        self.assertEqual(run_all.judge(plat("exit"), 1, "anything").status, "FAIL")

    def test_platform_names_are_unique(self):
        names = [p.name for p in run_all.PLATFORMS]
        self.assertEqual(len(names), len(set(names)))

    def test_markdown_table(self):
        ok = run_all.Result("soc", "PASS", passed=["a", "b"])
        bad = run_all.Result("dma", "FAIL", failed=["c"], detail="exit status 1 | x")
        text = run_all.markdown_table([ok, bad], run_all.PLATFORMS)
        lines = text.strip().split("\n")
        self.assertEqual(len(lines), 4)                 # header, separator, two rows
        self.assertIn("| soc |", lines[2])
        self.assertIn("| 2/0 |", lines[2])
        self.assertIn("**FAIL**", lines[3])             # failures stand out
        self.assertNotIn("1 | x", lines[3])             # a '|' in a note cannot break the table


if __name__ == "__main__":
    unittest.main(verbosity=2)
