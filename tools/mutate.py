#!/usr/bin/env python3
"""Day 11: measure how good the tests are by injecting bugs on purpose.

Every mutant in tools/mutants.toml is one deliberate bug in the Verilog. For
each mutant this script

  1. copies the project into a temporary folder (the real files are never
     touched),
  2. applies the one change,
  3. runs the hardware-related test platforms with tools/run_all.py,
  4. records whether any test failed ("killed") or none did ("survived").

Before any mutant, the unchanged copy is run as a baseline; if the baseline
fails, the scores would mean nothing, so the script stops.

    python3 tools/mutate.py                   all mutants
    python3 tools/mutate.py --list            show the mutants
    python3 tools/mutate.py --only dma_wstrb_src,uart_stop_bit_low
    python3 tools/mutate.py --jobs 8          run eight mutants at a time
    python3 tools/mutate.py --fail-under 90   exit 1 if the score is below 90 percent

Reports: build/mutation/report.md, build/mutation/report.json, and the full
run_all.py output of every mutant in build/mutation/<id>.log.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import tomllib
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SPEC = ROOT / "tools" / "mutants.toml"
OUTDIR = ROOT / "build" / "mutation"
# Platforms that exercise the Verilog. QEMU, the host and the Python unit tests
# do not depend on rtl/, so running them for every mutant would only cost time.
PLATFORMS = "regs,uart,dma,dmaregs,soc"
ID_RE = re.compile(r"^[a-z][a-z0-9_]*$")
COPY_IGNORE = shutil.ignore_patterns("build", ".git", "__pycache__", "*.pdf", "*.vcd")


class MutantError(Exception):
    """The mutant list is invalid or no longer matches the source files."""


@dataclass(frozen=True)
class Mutant:
    id: str
    file: str
    description: str
    find: str
    replace: str
    note: str = ""            # optional: what is known about this mutant (shown in the report)


@dataclass
class Outcome:
    id: str
    status: str                       # KILLED | SURVIVED | ERROR
    seconds: float = 0.0
    killed_by: list = field(default_factory=list)   # failing platforms
    failed_tests: list = field(default_factory=list)
    detail: str = ""


# ------------------------------------------------------------------ the mutant list
def load_mutants(path=SPEC, root=ROOT):
    with open(path, "rb") as fh:
        data = tomllib.load(fh)
    mutants, seen = [], set()
    for i, raw in enumerate(data.get("mutant", [])):
        where = "mutant %d" % (i + 1)
        for key in ("id", "file", "description", "find", "replace"):
            if not isinstance(raw.get(key), str) or not raw[key]:
                raise MutantError("%s: missing or empty '%s'" % (where, key))
        if not isinstance(raw.get("note", ""), str):
            raise MutantError("%s: 'note' must be text" % where)
        m = Mutant(**{k: raw[k] for k in ("id", "file", "description", "find", "replace")},
                   note=raw.get("note", ""))
        if not ID_RE.match(m.id):
            raise MutantError("%s: bad id %r" % (where, m.id))
        if m.id in seen:
            raise MutantError("duplicate mutant id %r" % m.id)
        if m.find == m.replace:
            raise MutantError("%s: find and replace are identical" % m.id)
        seen.add(m.id)
        source = root / m.file
        if not source.is_file():
            raise MutantError("%s: file %s does not exist" % (m.id, m.file))
        count = source.read_text().count(m.find)
        if count != 1:
            raise MutantError("%s: the text to replace occurs %d times in %s (must be exactly once)"
                              % (m.id, count, m.file))
        mutants.append(m)
    if not mutants:
        raise MutantError("no mutants in %s" % path)
    return mutants


def apply_mutant(m, root):
    """Change the copy in `root`. Returns the changed file's new text."""
    path = Path(root) / m.file
    text = path.read_text()
    if text.count(m.find) != 1:
        raise MutantError("%s: text to replace not found exactly once" % m.id)
    new = text.replace(m.find, m.replace)
    path.write_text(new)
    return new


# ------------------------------------------------------------------ running
def classify(results, returncode):
    """From run_all.py's results.json entries to (status, failing platforms, failing tests)."""
    if returncode is None:
        return "KILLED", ["timeout"], []
    if not results:
        return "ERROR", [], []
    bad = [r for r in results if r["status"] not in ("PASS", "NO MATCH")]
    if not bad:
        return ("SURVIVED" if returncode == 0 else "ERROR"), [], []
    tests = ["%s:%s" % (r["platform"], t) for r in bad for t in r.get("failed", [])]
    return "KILLED", [r["platform"] for r in bad], tests


def run_copy(mutant, keep=False, timeout=900):
    """Run one mutant (or the baseline when mutant is None) in a fresh copy."""
    name = mutant.id if mutant else "baseline"
    tmp = Path(tempfile.mkdtemp(prefix="mutant_%s_" % name))
    start = time.monotonic()
    try:
        work = tmp / "mini-soc"
        shutil.copytree(ROOT, work, ignore=COPY_IGNORE)
        if mutant:
            apply_mutant(mutant, work)
        cmd = [sys.executable, "tools/run_all.py", "--only", PLATFORMS, "--timeout", "300"]
        try:
            proc = subprocess.run(cmd, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  text=True, errors="replace", timeout=timeout)
            output, code = proc.stdout, proc.returncode
        except subprocess.TimeoutExpired as exc:
            output, code = (exc.stdout or b"").decode(errors="replace"), None
        results_file = work / "build" / "results.json"
        results = json.loads(results_file.read_text()) if results_file.exists() else []
        status, platforms, tests = classify(results, code)
        OUTDIR.mkdir(parents=True, exist_ok=True)
        (OUTDIR / ("%s.log" % name)).write_text(output)
        detail = "" if status != "ERROR" else "run_all.py gave no usable result (see log)"
        return Outcome(name, status, time.monotonic() - start, platforms, tests, detail)
    finally:
        if keep:
            print("  kept %s" % tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)


# ------------------------------------------------------------------ reporting
def score(outcomes):
    counted = [o for o in outcomes if o.status in ("KILLED", "SURVIVED")]
    killed = sum(o.status == "KILLED" for o in counted)
    return killed, len(counted)


def report_markdown(mutants, outcomes, baseline_seconds):
    by_id = {m.id: m for m in mutants}
    killed, total = score(outcomes)
    pct = 100.0 * killed / total if total else 0.0
    lines = ["# Mutation report", "",
             "Mutation score: **%d of %d mutants killed (%.0f%%)**. Baseline passed in %.0f s." % (
                 killed, total, pct, baseline_seconds), "",
             "| Mutant | File | Bug | Result | Caught by |", "|---|---|---|---|---|"]
    for o in outcomes:
        m = by_id[o.id]
        caught = ", ".join(o.killed_by) or "-"
        lines.append("| `%s` | %s | %s | %s | %s |" % (o.id, m.file, m.description, o.status, caught))
    survivors = [o for o in outcomes if o.status == "SURVIVED"]
    if survivors:
        lines += ["", "## Survivors", "",
                  "Every survivor needs an explanation: either a missing test, or a change that does "
                  "not alter behaviour the specification cares about (an equivalent mutant).", ""]
        for o in survivors:
            m = by_id[o.id]
            lines.append("- `%s`: %s%s" % (o.id, m.description,
                                            " **Known:** " + m.note if m.note else " **Not yet explained.**"))
    return "\n".join(lines) + "\n"


def print_table(mutants, outcomes):
    by_id = {m.id: m for m in mutants}
    w = max(len(o.id) for o in outcomes)
    print("%-*s  %-8s  %6s  %s" % (w, "Mutant", "Result", "Time", "Caught by"))
    print("%s  %s  %s  %s" % ("-" * w, "-" * 8, "-" * 6, "-" * 30))
    for o in outcomes:
        print("%-*s  %-8s  %5.0fs  %s" % (w, o.id, o.status, o.seconds, ", ".join(o.killed_by) or "-"))
    for o in outcomes:
        if o.status == "SURVIVED":
            m = by_id[o.id]
            print("  survivor %s: %s" % (o.id, m.description))
            print("    %s" % (("known: " + m.note) if m.note else "NOT YET EXPLAINED: add a test or a note"))


# ------------------------------------------------------------------ main
def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="store_true", help="list the mutants and exit")
    ap.add_argument("--only", help="comma-separated mutant ids")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) // 2)),
                    help="mutants run at the same time")
    ap.add_argument("--keep", action="store_true", help="keep the temporary copies for debugging")
    ap.add_argument("--fail-under", type=float, default=0.0,
                    help="exit 1 if the score (percent) is below this")
    args = ap.parse_args(argv)

    try:
        mutants = load_mutants()
    except MutantError as exc:
        print("error: %s" % exc)
        return 2
    if args.list:
        for m in mutants:
            print("%-26s %-18s %s" % (m.id, m.file, m.description))
        return 0
    if args.only:
        wanted = [x.strip() for x in args.only.split(",") if x.strip()]
        unknown = sorted(set(wanted) - {m.id for m in mutants})
        if unknown:
            print("error: unknown mutant(s): %s (use --list)" % ", ".join(unknown))
            return 2
        mutants = [m for m in mutants if m.id in wanted]

    print("baseline: running the unchanged project ...", flush=True)
    base = run_copy(None, keep=args.keep)
    if base.status != "SURVIVED":            # "survived" = every test passed
        print("baseline FAILED (%s); fix the tests before measuring mutants. Log: %s"
              % (", ".join(base.killed_by) or base.detail, OUTDIR / "baseline.log"))
        return 2
    print("baseline passed in %.0f s; %d mutants, %d at a time" % (base.seconds, len(mutants), args.jobs),
          flush=True)

    def one(m):
        o = run_copy(m, keep=args.keep)
        print("  %-26s %s" % (m.id, o.status), flush=True)
        return o

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        outcomes = list(pool.map(one, mutants))

    print()
    print_table(mutants, outcomes)
    killed, total = score(outcomes)
    pct = 100.0 * killed / total if total else 0.0
    errors = [o.id for o in outcomes if o.status == "ERROR"]
    OUTDIR.mkdir(parents=True, exist_ok=True)
    (OUTDIR / "report.md").write_text(report_markdown(mutants, outcomes, base.seconds))
    (OUTDIR / "report.json").write_text(json.dumps({
        "killed": killed, "total": total, "score_percent": round(pct, 1),
        "mutants": [o.__dict__ for o in outcomes]}, indent=2) + "\n")
    print("\nMutation score: %d of %d killed (%.0f%%)%s" % (
        killed, total, pct, "; errors: " + ", ".join(errors) if errors else ""))
    print("Report: build/mutation/report.md (logs: build/mutation/<id>.log)")
    if errors:
        return 1
    return 1 if pct < args.fail_under else 0


if __name__ == "__main__":
    sys.exit(main())
