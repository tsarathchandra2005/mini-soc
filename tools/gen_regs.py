#!/usr/bin/env python3
"""Generate register headers and documentation from tools/regs.toml.

    python3 tools/gen_regs.py            write all generated files
    python3 tools/gen_regs.py --check    verify the files are up to date and
                                         that the Verilog matches the spec
"""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from regmodel import SpecError, load_spec  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
SPEC = ROOT / "tools" / "regs.toml"
OUT_C = ROOT / "fw" / "soc" / "regs.h"
OUT_V = ROOT / "rtl" / "soc_regs.vh"
OUT_MD = ROOT / "docs" / "registers.md"


# ------------------------------------------------------------------ C header
def _define(lines, name, value, comment=""):
    text = "#define %-34s %s" % (name, value)
    if comment:
        text += "  /* %s */" % comment
    lines.append(text)


def hex32(value):
    return "0x%08Xu" % value


def gen_c_header(regmap):
    L = []
    L.append("/*")
    L.append(" * GENERATED FILE - DO NOT EDIT.")
    L.append(" * Source of truth: tools/regs.toml")
    L.append(" * Generator:       tools/gen_regs.py")
    L.append(" */")
    L.append("#ifndef REGS_H")
    L.append("#define REGS_H")
    L.append("")
    L.append("#include <stdint.h>")

    for m in regmap.memories:
        L.append("")
        L.append("/* ---- Memory: %s. %s */" % (m.name, m.description))
        _define(L, "%s_BASE" % m.name, hex32(m.base))
        _define(L, "%s_SIZE" % m.name, hex32(m.size))
        _define(L, "%s_END" % m.name, hex32(m.base + m.size), "first address after the region")

    for p in regmap.peripherals:
        L.append("")
        L.append("/* ======== %s: %s ======== */" % (p.name, p.description))
        _define(L, "%s_BASE" % p.name, hex32(p.base))
        _define(L, "%s_SIZE" % p.name, hex32(p.size))
        for r in p.registers:
            L.append("")
            L.append("/* %s (offset 0x%02X): %s */" % (r.full_name, r.offset, r.description))
            _define(L, "%s_OFFSET" % r.full_name, hex32(r.offset))
            _define(L, r.full_name, hex32(r.address), "address")
            _define(L, "%s_RESET" % r.full_name, hex32(r.reset))
            for f in r.fields:
                prefix = "%s_%s" % (r.full_name, f.name)
                _define(L, prefix + "_SHIFT", "%du" % f.lsb)
                _define(L, prefix + "_WIDTH", "%du" % f.width)
                _define(L, prefix + "_MASK", hex32(f.mask),
                        "%s: %s" % (f.access, f.description))

    L.append("")
    L.append("/* Helpers. Examples:")
    L.append(" *   REGS_FIELD_GET(status, DMA_STATUS_DONE)")
    L.append(" *   REGS_FIELD_PUT(DMA_CTRL_IRQ_EN, 1)")
    L.append(" */")
    L.append("#define REGS_FIELD_GET(value, name) ((((uint32_t)(value)) & name##_MASK) >> name##_SHIFT)")
    L.append("#define REGS_FIELD_PUT(name, v)     ((((uint32_t)(v)) << name##_SHIFT) & name##_MASK)")
    L.append("")
    L.append("#endif /* REGS_H */")
    return "\n".join(L) + "\n"


# ------------------------------------------------------------------ Verilog
def gen_verilog_header(regmap):
    L = []
    L.append("// GENERATED FILE - DO NOT EDIT.")
    L.append("// Source of truth: tools/regs.toml   Generator: tools/gen_regs.py")
    L.append("`ifndef SOC_REGS_VH")
    L.append("`define SOC_REGS_VH")
    for m in regmap.memories:
        L.append("")
        L.append("// Memory %s" % m.name)
        L.append("`define %s_BASE 32'h%08X" % (m.name, m.base))
        L.append("`define %s_SIZE 32'h%08X" % (m.name, m.size))
    for p in regmap.peripherals:
        L.append("")
        L.append("// %s: %s" % (p.name, p.description))
        L.append("`define %s_BASE 32'h%08X" % (p.name, p.base))
        L.append("`define %s_SIZE 32'h%08X" % (p.name, p.size))
        for r in p.registers:
            L.append("`define %s_OFFSET 32'h%08X" % (r.full_name, r.offset))
            for f in r.fields:
                L.append("`define %s_%s_MSB %d" % (r.full_name, f.name, f.msb))
                L.append("`define %s_%s_LSB %d" % (r.full_name, f.name, f.lsb))
    L.append("")
    L.append("`endif")
    return "\n".join(L) + "\n"


# ------------------------------------------------------------------ Markdown
def gen_markdown(regmap):
    L = []
    L.append("# Register map: %s" % regmap.soc_name)
    L.append("")
    L.append("*Generated from `tools/regs.toml` by `tools/gen_regs.py`. Do not edit.*")
    L.append("")
    L.append("Access types: `rw` read-write, `ro` read-only, `wo` write-only (reads 0), "
             "`w1c` write one to clear.")
    for m in regmap.memories:
        L.append("")
        L.append("## Memory %s" % m.name)
        L.append("")
        L.append("Base `0x%08X`, size `0x%08X`. %s" % (m.base, m.size, m.description))
    for p in regmap.peripherals:
        L.append("")
        L.append("## %s" % p.name)
        L.append("")
        L.append("%s" % p.description)
        L.append("")
        L.append("Base address `0x%08X`, window size `0x%X`." % (p.base, p.size))
        L.append("")
        L.append("| Offset | Register | Reset | Description |")
        L.append("|---|---|---|---|")
        for r in p.registers:
            L.append("| 0x%02X | %s | 0x%08X | %s |" % (r.offset, r.name, r.reset, r.description))
        for r in p.registers:
            L.append("")
            L.append("### %s (0x%08X)" % (r.full_name, r.address))
            L.append("")
            L.append("| Bits | Field | Access | Reset | Description |")
            L.append("|---|---|---|---|---|")
            for f in sorted(r.fields, key=lambda f: -f.msb):
                bits = "%d" % f.msb if f.msb == f.lsb else "%d:%d" % (f.msb, f.lsb)
                L.append("| %s | %s | %s | 0x%X | %s |" % (bits, f.name, f.access, f.reset, f.description))
    return "\n".join(L) + "\n"


# ------------------------------------------------------------------ RTL check
RE_OFFSET = re.compile(r"\bR_([A-Z0-9_]+)\s*=\s*\d+'h([0-9A-Fa-f_]+)")
RE_WINDOW = re.compile(r"sel_(\w+)\s*=\s*\(\s*b_addr\[31:(\d+)\]\s*==\s*\d+'h([0-9A-Fa-f_]+)\s*\)")
RE_EXACT = re.compile(r"sel_(\w+)\s*=\s*\(\s*b_addr\s*==\s*\d+'h([0-9A-Fa-f_]+)\s*\)")


def _rtl_texts(root):
    rtl = root / "rtl"
    texts = []
    for path in sorted(rtl.glob("*.v")):
        if path.name == "picorv32.v":
            continue
        texts.append(path.read_text())
    return "\n".join(texts)


def check_rtl(regmap, root):
    """Compare register offsets and address decoding in the Verilog with the spec."""
    problems = []
    text = _rtl_texts(root)
    if not text:
        return ["no Verilog files found in rtl/"]

    rtl_offsets = {name: int(val.replace("_", ""), 16) for name, val in RE_OFFSET.findall(text)}
    for r in regmap.all_registers():
        if r.rtl_name is None:
            continue
        if r.rtl_name not in rtl_offsets:
            problems.append("%s: Verilog has no constant R_%s" % (r.full_name, r.rtl_name))
        elif rtl_offsets[r.rtl_name] != r.offset:
            problems.append("%s: spec offset 0x%02X but Verilog R_%s is 0x%02X"
                            % (r.full_name, r.offset, r.rtl_name, rtl_offsets[r.rtl_name]))

    windows = {}
    for name, low, val in RE_WINDOW.findall(text):
        windows[name] = (int(val.replace("_", ""), 16) << int(low), 1 << int(low))
    exact = {name: int(val.replace("_", ""), 16) for name, val in RE_EXACT.findall(text)}

    for p in regmap.peripherals:
        sel = p.rtl_select
        if sel in windows:
            base, size = windows[sel]
            if base != p.base or size != p.size:
                problems.append("%s: spec base 0x%08X size 0x%X but Verilog decodes base 0x%08X size 0x%X"
                                % (p.name, p.base, p.size, base, size))
        elif sel in exact:
            if exact[sel] != p.base:
                problems.append("%s: spec base 0x%08X but Verilog decodes 0x%08X"
                                % (p.name, p.base, exact[sel]))
        else:
            problems.append("%s: no address decode 'sel_%s' found in the Verilog" % (p.name, sel))

    for m in regmap.memories:
        sel = m.name.lower()
        if sel not in windows:
            problems.append("%s: no address decode 'sel_%s' found in the Verilog" % (m.name, sel))
        else:
            base, size = windows[sel]
            if base != m.base or size != m.size:
                problems.append("%s: spec base 0x%08X size 0x%X but Verilog decodes base 0x%08X size 0x%X"
                                % (m.name, m.base, m.size, base, size))
    return problems


# ------------------------------------------------------------------ main
def outputs(regmap):
    return {
        OUT_C: gen_c_header(regmap),
        OUT_V: gen_verilog_header(regmap),
        OUT_MD: gen_markdown(regmap),
    }


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true",
                    help="verify generated files and the Verilog instead of writing")
    ap.add_argument("--spec", default=str(SPEC), help="specification file")
    args = ap.parse_args(argv)

    try:
        regmap = load_spec(args.spec)
    except SpecError as exc:
        print("error: %s" % exc)
        return 1
    except FileNotFoundError:
        print("error: cannot open %s" % args.spec)
        return 1

    files = outputs(regmap)

    if args.check:
        bad = 0
        for path, text in files.items():
            rel = path.relative_to(ROOT)
            if not path.exists():
                print("MISSING  %s (run: make regs)" % rel)
                bad += 1
            elif path.read_text() != text:
                print("STALE    %s (run: make regs)" % rel)
                bad += 1
            else:
                print("ok       %s is up to date" % rel)
        problems = check_rtl(regmap, ROOT)
        for prob in problems:
            print("MISMATCH %s" % prob)
        if not problems:
            print("ok       Verilog matches the specification")
        bad += len(problems)
        print("check %s" % ("FAILED" if bad else "passed"))
        return 1 if bad else 0

    for path, text in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        print("wrote %s" % path.relative_to(ROOT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
