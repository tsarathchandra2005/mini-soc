#!/usr/bin/env python3
"""Unit tests for tools/mutate.py (Day 11). Run with:  make tools-test

These tests do not run any simulation; they check the mutant list and the
decision logic, so they take well under a second.
"""
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mutate  # noqa: E402


class TestMutantList(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mutants = mutate.load_mutants()

    def test_list_is_not_empty_and_ids_unique(self):
        ids = [m.id for m in self.mutants]
        self.assertGreaterEqual(len(ids), 10)
        self.assertEqual(len(ids), len(set(ids)))

    def test_every_mutant_still_matches_its_file_exactly_once(self):
        # load_mutants already raises otherwise; this states the rule explicitly.
        for m in self.mutants:
            text = (mutate.ROOT / m.file).read_text()
            self.assertEqual(text.count(m.find), 1, m.id)

    def test_mutants_only_touch_hardware(self):
        for m in self.mutants:
            self.assertTrue(m.file.startswith("rtl/"), m.id)
            self.assertNotEqual(m.file, "rtl/picorv32.v", "third-party core is not ours to test")

    def test_apply_changes_only_the_copy(self):
        m = self.mutants[0]
        original = (mutate.ROOT / m.file).read_text()
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / m.file
            dest.parent.mkdir(parents=True)
            shutil.copy(mutate.ROOT / m.file, dest)
            new = mutate.apply_mutant(m, tmp)
            self.assertNotEqual(new, original)
            self.assertIn(m.replace, new)
            self.assertEqual(dest.read_text(), new)
        self.assertEqual((mutate.ROOT / m.file).read_text(), original)


class TestValidation(unittest.TestCase):
    def load(self, body, files=None):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in (files or {"rtl/a.v": "x = 1;\ny = 2;\n"}).items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text(text)
            spec = root / "m.toml"
            spec.write_text(body)
            return mutate.load_mutants(spec, root)

    ENTRY = ('[[mutant]]\nid = "%s"\nfile = "rtl/a.v"\ndescription = "d"\n'
             "find = '''%s'''\nreplace = '''%s'''\n")

    def test_valid(self):
        self.assertEqual(len(self.load(self.ENTRY % ("a", "x = 1;", "x = 0;"))), 1)

    def test_text_not_found(self):
        with self.assertRaises(mutate.MutantError):
            self.load(self.ENTRY % ("a", "z = 9;", "z = 0;"))

    def test_text_found_twice(self):
        with self.assertRaises(mutate.MutantError):
            self.load(self.ENTRY % ("a", " = ", " == "))

    def test_duplicate_id(self):
        with self.assertRaises(mutate.MutantError):
            self.load(self.ENTRY % ("a", "x = 1;", "x = 0;") + self.ENTRY % ("a", "y = 2;", "y = 0;"))

    def test_bad_id(self):
        with self.assertRaises(mutate.MutantError):
            self.load(self.ENTRY % ("Bad-Id", "x = 1;", "x = 0;"))

    def test_no_change(self):
        with self.assertRaises(mutate.MutantError):
            self.load(self.ENTRY % ("a", "x = 1;", "x = 1;"))


class TestClassify(unittest.TestCase):
    PASS = {"platform": "soc", "status": "PASS", "failed": []}

    def test_all_pass_is_survived(self):
        self.assertEqual(mutate.classify([self.PASS], 0)[0], "SURVIVED")

    def test_a_failure_kills(self):
        bad = {"platform": "dma", "status": "FAIL", "failed": ["test_x"]}
        status, platforms, tests = mutate.classify([self.PASS, bad], 1)
        self.assertEqual((status, platforms, tests), ("KILLED", ["dma"], ["dma:test_x"]))

    def test_timeout_kills(self):
        self.assertEqual(mutate.classify([], None)[0], "KILLED")

    def test_no_results_is_an_error(self):
        self.assertEqual(mutate.classify([], 2)[0], "ERROR")

    def test_pass_with_bad_exit_is_an_error(self):
        self.assertEqual(mutate.classify([self.PASS], 1)[0], "ERROR")

    def test_score(self):
        outs = [mutate.Outcome("a", "KILLED"), mutate.Outcome("b", "SURVIVED"),
                mutate.Outcome("c", "ERROR")]
        self.assertEqual(mutate.score(outs), (1, 2))


if __name__ == "__main__":
    unittest.main(verbosity=2)
