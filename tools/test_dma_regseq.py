#!/usr/bin/env python3
"""Unit tests for tools/dma_regseq.py (Day 9b). Run with:  make tools-test"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dma_regseq  # noqa: E402
from regmodel import load_spec  # noqa: E402

SRC, DST, LEN, CTRL, STATUS = 0x00, 0x04, 0x08, 0x0C, 0x10
BUSY, DONE, ERROR, IRQ = 1, 2, 4, 8
START, IRQ_EN = 1, 2


class TestDmaRegModel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.regmap = load_spec(dma_regseq.SPEC)

    def setUp(self):
        self.m = dma_regseq.DmaRegModel(self.regmap)

    def test_reset_values_are_zero(self):
        for off in range(0, dma_regseq.WINDOW, 4):
            self.assertEqual(self.m.read(off), 0, "offset 0x%02x" % off)

    def test_read_write_registers(self):
        self.m.write(SRC, 0x12345678)
        self.m.write(LEN, 0xFFFFFFFF)
        self.assertEqual(self.m.read(SRC), 0x12345678)
        self.assertEqual(self.m.read(LEN), 0xFFFFFFFF)

    def test_start_reads_back_as_zero(self):
        self.m.write(CTRL, START | IRQ_EN)
        self.assertEqual(self.m.read(CTRL), IRQ_EN)

    def test_zero_length_start_sets_done(self):
        self.m.write(CTRL, START)
        self.assertEqual(self.m.read(STATUS), DONE)

    def test_irq_follows_enable_and_done(self):
        self.m.write(CTRL, START | IRQ_EN)
        self.assertEqual(self.m.read(STATUS), DONE | IRQ)
        self.m.write(CTRL, 0)                       # IRQ_EN off: IRQ drops, DONE stays
        self.assertEqual(self.m.read(STATUS), DONE)
        self.m.write(CTRL, IRQ_EN)                  # on again without a start
        self.assertEqual(self.m.read(STATUS), DONE | IRQ)

    def test_nonzero_length_start_sets_error_and_clears_done(self):
        self.m.write(CTRL, START)                   # DONE = 1 first
        self.m.write(LEN, 16)
        self.m.write(CTRL, START)
        self.assertEqual(self.m.read(STATUS), ERROR)

    def test_write_one_to_clear(self):
        self.m.write(LEN, 4)
        self.m.write(CTRL, START)                   # ERROR = 1
        self.m.write(LEN, 0)
        self.m.write(CTRL, START)                   # DONE = 1, ERROR still 1
        self.assertEqual(self.m.read(STATUS), DONE | ERROR)
        self.m.write(STATUS, 0)                     # writing zeros clears nothing
        self.assertEqual(self.m.read(STATUS), DONE | ERROR)
        self.m.write(STATUS, DONE | BUSY | IRQ)     # only DONE is cleared
        self.assertEqual(self.m.read(STATUS), ERROR)
        self.m.write(STATUS, 0xFFFFFFFF)
        self.assertEqual(self.m.read(STATUS), 0)

    def test_unused_offsets_read_zero_and_ignore_writes(self):
        self.m.write(0x14, 0xFFFFFFFF)
        self.assertEqual(self.m.read(0x14), 0)
        self.assertEqual(self.m.read(SRC), 0)


class TestGenerator(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.regmap = load_spec(dma_regseq.SPEC)

    def test_same_seed_same_sequence(self):
        a, _ = dma_regseq.generate(5, 300, self.regmap)
        b, _ = dma_regseq.generate(5, 300, self.regmap)
        self.assertEqual(a, b)

    def test_different_seed_different_sequence(self):
        a, _ = dma_regseq.generate(5, 300, self.regmap)
        b, _ = dma_regseq.generate(6, 300, self.regmap)
        self.assertNotEqual(a, b)

    def test_sequence_exercises_the_interesting_events(self):
        lines, events = dma_regseq.generate(1, 3000, self.regmap)
        self.assertGreater(events["start_len0"], 0)
        self.assertGreater(events["start_error"], 0)
        self.assertGreater(events["irq_high"], 0)
        self.assertEqual(len(lines), 1 + 3000 + dma_regseq.WINDOW // 4)

    def test_line_format(self):
        lines, _ = dma_regseq.generate(2, 50, self.regmap)
        for line in lines[1:]:
            op, off, val = line.split()
            self.assertIn(op, ("R", "W"))
            self.assertEqual(len(off), 2)
            self.assertEqual(len(val), 8)
            int(off, 16), int(val, 16)


if __name__ == "__main__":
    unittest.main(verbosity=2)
