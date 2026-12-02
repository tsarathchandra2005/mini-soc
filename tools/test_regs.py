#!/usr/bin/env python3
"""Unit tests for the register model, the generator and the generated C header.

Run with:  make tools-test
"""
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_regs  # noqa: E402
from regmodel import (Field, ModelBus, RegisterAccess, SpecError,  # noqa: E402
                      load_spec, parse_spec)

SPEC = gen_regs.SPEC
ROOT = gen_regs.ROOT

PERIPH_HEAD = '''
[[peripheral]]
name = "P"
base = 0x1000
size = 0x100
'''


def reg_text(name="R", offset="0x0", fields=None):
    if fields is None:
        fields = [('F', 3, 0, 'rw')]
    out = '\n[[peripheral.register]]\nname = "%s"\noffset = %s\n' % (name, offset)
    for fname, msb, lsb, access in fields:
        out += ('\n[[peripheral.register.field]]\nname = "%s"\nmsb = %s\nlsb = %s\n'
                'access = "%s"\n' % (fname, msb, lsb, access))
    return out


def spec_error(text):
    try:
        parse_spec(tomllib.loads(text))
    except SpecError as exc:
        return str(exc)
    return None


class TestField(unittest.TestCase):
    def test_mask_extract_insert(self):
        f = Field("X", 11, 8, "rw", 0, "")
        self.assertEqual(f.width, 4)
        self.assertEqual(f.mask, 0x0F00)
        self.assertEqual(f.extract(0xABCD), 0xB)
        self.assertEqual(f.insert(0xABCD, 0x3), 0xA3CD)

    def test_full_width_field(self):
        f = Field("ALL", 31, 0, "rw", 0, "")
        self.assertEqual(f.mask, 0xFFFFFFFF)
        self.assertEqual(f.insert(0x12345678, 0xDEADBEEF), 0xDEADBEEF)

    def test_insert_rejects_too_large_value(self):
        f = Field("X", 1, 0, "rw", 0, "")
        with self.assertRaises(ValueError):
            f.insert(0, 4)


class TestRealSpec(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.regmap = load_spec(SPEC)

    def test_contents(self):
        names = [p.name for p in self.regmap.peripherals]
        self.assertEqual(sorted(names), ["DMA", "SYSCON", "UART"])
        self.assertEqual(self.regmap.register("DMA_STATUS").address, 0x10001010)
        self.assertEqual(self.regmap.register("UART_STATUS").address, 0x10000004)
        self.assertEqual(self.regmap.register("SYSCON_EXIT").address, 0x00100000)

    def test_lookup(self):
        self.assertEqual(self.regmap.lookup(0x10001010).full_name, "DMA_STATUS")
        self.assertIsNone(self.regmap.lookup(0x10001014))

    def test_decode_encode(self):
        status = self.regmap.register("DMA_STATUS")
        self.assertEqual(status.decode(0b1010),
                         {"BUSY": 0, "DONE": 1, "ERROR": 0, "IRQ": 1})
        ctrl = self.regmap.register("DMA_CTRL")
        self.assertEqual(ctrl.encode(IRQ_EN=1), 0x2)
        self.assertEqual(ctrl.encode(START=1, IRQ_EN=1), 0x3)
        with self.assertRaises(KeyError):
            ctrl.encode(NOPE=1)

    def test_reset_values_are_zero(self):
        for r in self.regmap.all_registers():
            self.assertEqual(r.reset, 0, r.full_name)


class TestAccessRules(unittest.TestCase):
    def setUp(self):
        self.regmap = load_spec(SPEC)
        self.bus = ModelBus(self.regmap)
        self.regs = RegisterAccess(self.regmap, self.bus)
        self.status = self.regmap.register("DMA_STATUS").address

    def test_read_write_register(self):
        self.regs.write_raw("DMA_SRC", 0x1234)
        self.assertEqual(self.regs.read_raw("DMA_SRC"), 0x1234)
        self.assertEqual(self.regs.read("DMA_SRC"), {"ADDR": 0x1234})

    def test_write_only_field_reads_zero(self):
        self.regs.write_raw("DMA_CTRL", 0x3)
        self.assertEqual(self.regs.read_raw("DMA_CTRL"), 0x2)    # START reads 0
        self.regs.write_raw("SYSCON_EXIT", 0x5555)
        self.assertEqual(self.regs.read_raw("SYSCON_EXIT"), 0)

    def test_write_one_to_clear(self):
        self.bus.hardware_set("DMA_STATUS", DONE=1, ERROR=1)
        self.regs.write_raw("DMA_STATUS", 0x0)                    # zeros change nothing
        self.assertEqual(self.regs.read("DMA_STATUS")["DONE"], 1)
        self.assertEqual(self.regs.read("DMA_STATUS")["ERROR"], 1)
        self.regs.write_raw("DMA_STATUS", 0x2)                    # clear DONE only
        self.assertEqual(self.regs.read("DMA_STATUS")["DONE"], 0)
        self.assertEqual(self.regs.read("DMA_STATUS")["ERROR"], 1)

    def test_read_only_fields_ignore_writes(self):
        self.bus.hardware_set("DMA_STATUS", BUSY=1)
        self.regs.write_raw("DMA_STATUS", 0xFFFFFFFF)
        self.assertEqual(self.regs.read("DMA_STATUS")["BUSY"], 1)

    def test_named_write_and_modify(self):
        self.regs.write("DMA_CTRL", IRQ_EN=1)
        self.assertEqual(self.regs.read("DMA_CTRL"), {"START": 0, "IRQ_EN": 1})
        self.regs.modify("DMA_CTRL", IRQ_EN=0)
        self.assertEqual(self.regs.read("DMA_CTRL")["IRQ_EN"], 0)

    def test_unknown_address(self):
        with self.assertRaises(KeyError):
            self.bus.read32(0x12345678)


class TestValidation(unittest.TestCase):
    def test_minimal_spec_is_valid(self):
        self.assertIsNone(spec_error(PERIPH_HEAD + reg_text()))

    def test_overlapping_fields(self):
        text = PERIPH_HEAD + reg_text(fields=[("A", 3, 0, "rw"), ("B", 4, 3, "rw")])
        self.assertIn("overlaps", spec_error(text))

    def test_duplicate_offset(self):
        text = PERIPH_HEAD + reg_text("R1", "0x0") + reg_text("R2", "0x0")
        self.assertIn("two registers at offset", spec_error(text))

    def test_duplicate_register_name(self):
        text = PERIPH_HEAD + reg_text("R1", "0x0") + reg_text("R1", "0x4")
        self.assertIn("duplicate register name", spec_error(text))

    def test_unaligned_offset(self):
        self.assertIn("multiple of 4", spec_error(PERIPH_HEAD + reg_text(offset="0x2")))

    def test_offset_outside_window(self):
        self.assertIn("outside the peripheral window",
                      spec_error(PERIPH_HEAD + reg_text(offset="0x100")))

    def test_bad_access(self):
        text = PERIPH_HEAD + reg_text(fields=[("F", 3, 0, "banana")])
        self.assertIn("access", spec_error(text))

    def test_msb_below_lsb(self):
        text = PERIPH_HEAD + reg_text(fields=[("F", 0, 3, "rw")])
        self.assertIn("lsb <= msb", spec_error(text))

    def test_bit_out_of_range(self):
        text = PERIPH_HEAD + reg_text(fields=[("F", 32, 0, "rw")])
        self.assertIn("lsb <= msb <= 31", spec_error(text))

    def test_bad_name(self):
        text = PERIPH_HEAD + reg_text(name="lowercase")
        self.assertIn("upper case", spec_error(text))

    def test_reset_too_large(self):
        text = (PERIPH_HEAD + reg_text(fields=[("F", 1, 0, "rw")])
                + 'reset = 7\n')
        self.assertIn("does not fit", spec_error(text))

    def test_register_without_fields(self):
        text = PERIPH_HEAD + '\n[[peripheral.register]]\nname = "R"\noffset = 0x0\n'
        self.assertIn("at least one field", spec_error(text))

    def test_peripherals_overlap(self):
        text = (PERIPH_HEAD + reg_text()
                + '\n[[peripheral]]\nname = "Q"\nbase = 0x1080\nsize = 0x100\n'
                + reg_text())
        self.assertIn("overlap", spec_error(text))

    def test_missing_key(self):
        self.assertIn("missing 'size'",
                      spec_error('[[peripheral]]\nname = "P"\nbase = 0x0\n' + reg_text()))


class TestGenerator(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.regmap = load_spec(SPEC)

    def test_header_has_expected_lines(self):
        text = gen_regs.gen_c_header(self.regmap)
        self.assertRegex(text, r"#define DMA_STATUS_DONE_MASK\s+0x00000002u")
        self.assertRegex(text, r"#define DMA_STATUS\s+0x10001010u")
        self.assertIn("#ifndef REGS_H", text)

    def test_output_is_deterministic(self):
        self.assertEqual(gen_regs.gen_c_header(self.regmap),
                         gen_regs.gen_c_header(load_spec(SPEC)))

    def test_generated_files_are_up_to_date(self):
        for path, text in gen_regs.outputs(self.regmap).items():
            if not path.exists():
                self.skipTest("%s missing: run make regs" % path)
            self.assertEqual(path.read_text(), text, "%s is stale: run make regs" % path)

    def test_rtl_matches_spec(self):
        self.assertEqual(gen_regs.check_rtl(self.regmap, ROOT), [])

    def test_rtl_check_detects_wrong_offset(self):
        text = SPEC.read_text()
        old = 'offset = 0x10\n  rtl_name = "STAT"'
        self.assertIn(old, text)
        broken = parse_spec(tomllib.loads(text.replace(old, 'offset = 0x14\n  rtl_name = "STAT"')))
        problems = gen_regs.check_rtl(broken, ROOT)
        self.assertTrue(any("DMA_STATUS" in p and "0x14" in p for p in problems), problems)

    def test_rtl_check_detects_wrong_base(self):
        text = SPEC.read_text()
        old = "base = 0x10001000"
        self.assertIn(old, text)
        broken = parse_spec(tomllib.loads(text.replace(old, "base = 0x10002000")))
        problems = gen_regs.check_rtl(broken, ROOT)
        self.assertTrue(any(p.startswith("DMA") for p in problems), problems)


@unittest.skipUnless(shutil.which("gcc"), "gcc not available")
class TestCHeaderCompiles(unittest.TestCase):
    """Compile the generated header with a real C compiler and compare every
    value with the Python model."""

    def test_values_match_model(self):
        regmap = load_spec(SPEC)
        expected = {}
        body = []

        def add(name, value):
            expected[name] = value
            body.append('printf("%s %%u\\n", (unsigned)(%s));' % (name, name))

        for m in regmap.memories:
            add("%s_BASE" % m.name, m.base)
            add("%s_SIZE" % m.name, m.size)
            add("%s_END" % m.name, m.base + m.size)
        for p in regmap.peripherals:
            add("%s_BASE" % p.name, p.base)
            add("%s_SIZE" % p.name, p.size)
            for r in p.registers:
                add(r.full_name, r.address)
                add("%s_OFFSET" % r.full_name, r.offset)
                add("%s_RESET" % r.full_name, r.reset)
                for f in r.fields:
                    prefix = "%s_%s" % (r.full_name, f.name)
                    add(prefix + "_SHIFT", f.lsb)
                    add(prefix + "_WIDTH", f.width)
                    add(prefix + "_MASK", f.mask)
        # the helper macros
        body.append('printf("GET %u\\n", (unsigned)REGS_FIELD_GET(0xAu, DMA_STATUS_DONE));')
        expected["GET"] = 1
        body.append('printf("PUT %u\\n", (unsigned)REGS_FIELD_PUT(DMA_CTRL_IRQ_EN, 1));')
        expected["PUT"] = 2

        source = ('#include <stdio.h>\n#include "regs.h"\nint main(void) {\n'
                  + "\n".join(body) + "\nreturn 0;\n}\n")
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "regs.h").write_text(gen_regs.gen_c_header(regmap))
            (tmp / "probe.c").write_text(source)
            build = subprocess.run(["gcc", "-Wall", "-Werror", "-I", str(tmp),
                                    "-o", str(tmp / "probe"), str(tmp / "probe.c")],
                                   capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(tmp / "probe")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0)

        got = {}
        for line in run.stdout.splitlines():
            name, value = line.split()
            got[name] = int(value)
        self.assertEqual(set(got), set(expected))
        for name, value in expected.items():
            self.assertEqual(got[name], value, name)


if __name__ == "__main__":
    unittest.main(verbosity=2)
