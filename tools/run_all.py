#!/usr/bin/env python3
"""Run every test platform of the project and report one combined result.

    python3 tools/run_all.py                  run everything
    python3 tools/run_all.py --only soc,qemu  run some platforms
    python3 tools/run_all.py --skip uart      leave some out
    python3 tools/run_all.py --filter dma     pass TEST=dma to firmware platforms
    python3 tools/run_all.py --list           show the platforms

Each platform's full output is saved in build/logs/<name>.log. A summary is
written to build/results.json and build/junit.xml (the JUnit format that
continuous-integration systems display). The exit status is 0 only if every
platform that ran passed.
"""
import argparse
import json
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
FILTER_RE = re.compile(r"^[A-Za-z0-9_,]*$")


@dataclass(frozen=True)
class Platform:
    name: str
    description: str
    command: tuple
    parser: str            # exit | unittest | checks | tests | firmware
    filterable: bool = False


PLATFORMS = (
    Platform("regs", "Register specification check", ("make", "regs-check"), "exit"),
    Platform("tools", "Python unit tests", ("make", "tools-test"), "unittest"),
    Platform("host", "Test framework self-test on the host", ("make", "host-test"), "firmware", True),
    Platform("qemu", "Firmware tests on QEMU", ("make", "test-qemu"), "firmware", True),
    Platform("uart", "uart_tx testbench (Verilator)", ("make", "sim"), "checks"),
    Platform("dma", "dma_engine testbench (Verilator)", ("make", "dma-sim"), "tests"),
    Platform("dmaregs", "DMA registers: Verilog vs Python model", ("make", "dma-regs-sim"), "checks"),
    Platform("soc", "Firmware tests on the SoC (Verilator)", ("make", "test-soc"), "firmware", True),
)


@dataclass
class Result:
    platform: str
    status: str = "PASS"           # PASS | FAIL | TIMEOUT | NO MATCH | ERROR
    returncode: object = None
    seconds: float = 0.0
    passed: list = field(default_factory=list)
    failed: list = field(default_factory=list)
    detail: str = ""
    log: str = ""

    @property
    def ok(self):
        return self.status in ("PASS", "NO MATCH")


# ------------------------------------------------------------------ parsing
RE_TEST_LINE = re.compile(r"^\[(  OK  | FAIL )\] (\S+)(.*)$")
RE_CHECKS = re.compile(r"Checks: (\d+), failed: (\d+)")
RE_UNITTEST = re.compile(r"^(test\w+) \(([\w.]+)\)\s*\.\.\.\s*(ok|FAIL|ERROR|skipped.*)$")
RE_RAN = re.compile(r"^Ran (\d+) tests? in")
NO_MATCH = "no tests matched the filter"


def parse_test_lines(text):
    passed, failed = [], []
    for line in text.splitlines():
        m = RE_TEST_LINE.match(line.rstrip())
        if m:
            (passed if m.group(1) == "  OK  " else failed).append(m.group(2) + m.group(3))
    return passed, failed


def judge(platform, returncode, text, filter_given=False):
    """Decide a platform's result from its exit status and its output."""
    r = Result(platform.name, returncode=returncode)
    if returncode is None:
        r.status = "TIMEOUT"
        r.detail = "did not finish in time"
        return r

    if platform.parser in ("firmware", "tests"):
        r.passed, r.failed = parse_test_lines(text)
        if platform.parser == "firmware" and NO_MATCH in text:
            r.status = "NO MATCH" if filter_given else "FAIL"
            r.detail = NO_MATCH
            return r
        if not r.passed and not r.failed:
            r.status = "FAIL" if returncode != 0 else "ERROR"
            r.detail = "no test results found in the output"
            return r
    elif platform.parser == "unittest":
        for line in text.splitlines():
            m = RE_UNITTEST.match(line.strip())
            if m:
                parts = m.group(2).split(".")
                # Python 3.11+: "test_a (module.Class.test_a)"; older: "(module.Class)"
                cls = parts[-2] if parts[-1] == m.group(1) and len(parts) > 1 else parts[-1]
                name = "%s.%s" % (cls, m.group(1))
                if m.group(3) == "ok":
                    r.passed.append(name)
                elif m.group(3) in ("FAIL", "ERROR"):
                    r.failed.append(name)
        ran = [int(m.group(1)) for m in map(RE_RAN.match, text.splitlines()) if m]
        if not ran:
            r.status = "FAIL" if returncode != 0 else "ERROR"
            r.detail = "unittest summary not found"
            return r
        r.detail = "%d tests" % ran[-1]
    elif platform.parser == "checks":
        found = RE_CHECKS.findall(text)
        if not found:
            r.status = "FAIL" if returncode != 0 else "ERROR"
            r.detail = "check summary not found"
            return r
        total, bad = map(int, found[-1])
        r.detail = "%d checks, %d failed" % (total, bad)
        if bad:
            r.failed.append("%d of %d checks" % (bad, total))

    if returncode != 0:
        r.status = "FAIL"
        if not r.detail:
            r.detail = "exit status %d" % returncode
    elif r.failed:
        r.status = "ERROR"
        r.detail = "exit status 0 but failures were reported"
    return r


# ------------------------------------------------------------------ running
def run_platform(platform, test_filter, timeout, seed=None):
    cmd = list(platform.command)
    if platform.filterable:
        cmd.append("TEST=%s" % (test_filter or ""))
    if seed is not None:
        cmd.append("SEED=%d" % seed)
    start = time.monotonic()
    try:
        proc = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True,
                              errors="replace", timeout=timeout)
        text, code = proc.stdout, proc.returncode
    except subprocess.TimeoutExpired as exc:
        out = exc.stdout or ""
        text = out if isinstance(out, str) else out.decode(errors="replace")
        code = None
    except FileNotFoundError as exc:
        text, code = "cannot run %s: %s\n" % (cmd[0], exc), 127
    seconds = time.monotonic() - start

    result = judge(platform, code, text, filter_given=bool(test_filter))
    result.seconds = seconds
    logdir = BUILD / "logs"
    logdir.mkdir(parents=True, exist_ok=True)
    log = logdir / ("%s.log" % platform.name)
    log.write_text("$ %s\n\n%s" % (" ".join(cmd), text))
    result.log = str(log.relative_to(ROOT))
    return result, text


# ------------------------------------------------------------------ reporting
def counts(r):
    if not r.passed and not r.failed:
        return "-"
    return "%d/%d" % (len(r.passed), len(r.failed))


def print_table(results, platforms):
    desc = {p.name: p.description for p in platforms}
    rows = [("Platform", "Description", "Result", "Pass/Fail", "Time", "Notes")]
    for r in results:
        rows.append((r.platform, desc[r.platform], r.status, counts(r),
                     "%.1f s" % r.seconds, r.detail))
    widths = [max(len(row[i]) for row in rows) for i in range(len(rows[0]))]
    for i, row in enumerate(rows):
        print("  ".join(cell.ljust(widths[j]) for j, cell in enumerate(row)).rstrip())
        if i == 0:
            print("  ".join("-" * w for w in widths))


def write_json(results, path):
    data = [{
        "platform": r.platform, "status": r.status, "returncode": r.returncode,
        "seconds": round(r.seconds, 2), "passed": r.passed, "failed": r.failed,
        "detail": r.detail, "log": r.log,
    } for r in results]
    path.write_text(json.dumps(data, indent=2) + "\n")


def markdown_table(results, platforms):
    """The result table as Markdown (Day 12: shown on the GitHub Actions run page)."""
    desc = {p.name: p.description for p in platforms}
    lines = ["| Platform | Description | Result | Pass/Fail | Time | Notes |",
             "|---|---|---|---|---|---|"]
    for r in results:
        lines.append("| %s | %s | %s | %s | %.1f s | %s |" % (
            r.platform, desc[r.platform], r.status if r.ok else "**%s**" % r.status, counts(r),
            r.seconds, r.detail.replace("|", "/")))
    return "\n".join(lines) + "\n"


def write_junit(results, outputs, path):
    suites = ET.Element("testsuites")
    for r in results:
        cases = r.passed + r.failed
        suite = ET.SubElement(suites, "testsuite", name=r.platform,
                              tests=str(max(len(cases), 1)),
                              failures=str(len(r.failed) if r.failed else int(not r.ok)),
                              time="%.2f" % r.seconds)
        tail = "\n".join(outputs.get(r.platform, "").splitlines()[-40:])
        if not cases:
            case = ET.SubElement(suite, "testcase", classname=r.platform, name=r.platform)
            if not r.ok:
                ET.SubElement(case, "failure", message=r.detail or r.status).text = tail
            continue
        for name in r.passed:
            ET.SubElement(suite, "testcase", classname=r.platform, name=name)
        for name in r.failed:
            case = ET.SubElement(suite, "testcase", classname=r.platform, name=name)
            ET.SubElement(case, "failure", message="test failed").text = tail
    ET.ElementTree(suites).write(path, encoding="utf-8", xml_declaration=True)


def select(names_arg, platforms):
    if not names_arg:
        return []
    wanted = [n.strip() for n in names_arg.split(",") if n.strip()]
    known = {p.name for p in platforms}
    unknown = [n for n in wanted if n not in known]
    if unknown:
        raise SystemExit("unknown platform(s): %s (use --list)" % ", ".join(unknown))
    return wanted


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", help="comma-separated platforms to run")
    ap.add_argument("--skip", help="comma-separated platforms to leave out")
    ap.add_argument("--filter", default="",
                    help="test name fragments for firmware platforms, e.g. dma,uart")
    ap.add_argument("--seed", type=int, help="random seed for the random tests (make SEED=n)")
    ap.add_argument("--timeout", type=float, default=900, help="seconds per platform")
    ap.add_argument("--list", action="store_true", help="list platforms and exit")
    ap.add_argument("--markdown", metavar="FILE",
                    help="also append the result table in Markdown to FILE "
                         "(in GitHub Actions: $GITHUB_STEP_SUMMARY)")
    args = ap.parse_args(argv)

    if args.list:
        for p in PLATFORMS:
            print("%-6s %-42s %s%s" % (p.name, p.description, " ".join(p.command),
                                       "  [accepts --filter]" if p.filterable else ""))
        return 0
    if not FILTER_RE.match(args.filter):
        print("error: --filter may only contain letters, digits, '_' and ','")
        return 2

    only = select(args.only, PLATFORMS)
    skip = select(args.skip, PLATFORMS)
    chosen = [p for p in PLATFORMS
              if (not only or p.name in only) and p.name not in skip]
    if not chosen:
        print("error: no platforms selected")
        return 2

    results, outputs = [], {}
    for p in chosen:
        print("running %-6s %s ..." % (p.name, " ".join(p.command)), flush=True)
        r, text = run_platform(p, args.filter, args.timeout, args.seed)
        results.append(r)
        outputs[p.name] = text
        print("        %s in %.1f s" % (r.status, r.seconds), flush=True)

    print()
    print_table(results, PLATFORMS)
    for r in results:
        if not r.ok:
            print("\n---- last lines of %s (full log: %s) ----" % (r.platform, r.log))
            print("\n".join(outputs[r.platform].splitlines()[-15:]))

    BUILD.mkdir(exist_ok=True)
    write_json(results, BUILD / "results.json")
    write_junit(results, outputs, BUILD / "junit.xml")
    if args.markdown:
        with open(args.markdown, "a") as fh:
            fh.write("## Test results\n\n" + markdown_table(results, PLATFORMS) + "\n")

    ran_tests = [r for r in results if r.status != "NO MATCH"]
    all_ok = all(r.ok for r in results) and bool(ran_tests)
    passed = sum(r.ok for r in results)
    print("\nOverall: %s (%d of %d platforms passed%s)" % (
        "PASS" if all_ok else "FAIL", passed, len(results),
        "; filter \"%s\"" % args.filter if args.filter else ""))
    print("Results: build/results.json, build/junit.xml, logs in build/logs/")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main())
