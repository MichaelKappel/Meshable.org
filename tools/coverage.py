"""Line coverage of the firmware by the host tests (GCC gcov, no other dependencies).

    python tools/coverage.py                 # build with --coverage, run ctest, report
    python tools/coverage.py --json out.json # also write per-file, per-line results
    python tools/coverage.py --under 60      # list only files below 60 %

Header-only code is compiled into many tests; a line counts as covered when any
test ran it. Only project sources under firmware/ are reported (tests and stubs
excluded). Files with code that no test compiles have no line counts; they are
listed separately, because the total cannot include them. The report is a map
for writing tests, not a gate: no threshold fails.
"""

import argparse
import gzip
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPORTED = ("firmware/core/", "firmware/native-idf/main/", "firmware/boards/")
EXCLUDED = ("firmware/tests/",)


def run(cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


def collect(build):
    """{relative source: {line: count}} merged over every .gcda in `build`."""
    lines = defaultdict(dict)
    gcdas = [str(p) for p in Path(build).rglob("*.gcda")]
    for i in range(0, len(gcdas), 40):
        out = subprocess.run(["gcov", "--json-format", "--stdout", *gcdas[i:i + 40]],
                             capture_output=True, cwd=build).stdout
        for chunk in out.splitlines():
            if not chunk.strip():
                continue
            data = json.loads(chunk)
            for f in data.get("files", []):
                path = Path(f["file"])
                path = path if path.is_absolute() else (Path(data.get("current_working_directory", build)) / path)
                try:
                    rel = path.resolve().relative_to(ROOT).as_posix()
                except ValueError:
                    continue
                if not rel.startswith(REPORTED) or rel.startswith(EXCLUDED):
                    continue
                seen = lines[rel]
                for ln in f["lines"]:
                    n = ln["line_number"]
                    seen[n] = max(seen.get(n, 0), ln["count"])
    return lines


def uncompiled(lines):
    """Sources with function bodies that no host test compiled: [(source lines, path)]."""
    found = []
    for folder in REPORTED:
        for path in sorted((ROOT / folder).rglob("*")):
            rel = path.relative_to(ROOT).as_posix()
            if path.suffix not in (".hpp", ".cpp", ".h") or rel in lines:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            if re.search(r"\)\s*(const\s*)?(noexcept\s*)?(override\s*)?\{", text):
                found.append((text.count("\n"), rel))
    return sorted(found, reverse=True)


def report(lines, under=None, top=None):
    rows = []
    for rel, seen in lines.items():
        total = len(seen)
        hit = sum(1 for c in seen.values() if c)
        if total:
            rows.append((100.0 * hit / total, hit, total, rel))
    rows.sort()
    all_hit = sum(r[1] for r in rows)
    all_total = sum(r[2] for r in rows)
    shown = [r for r in rows if under is None or r[0] < under]
    if top:
        shown = shown[:top]
    for pct, hit, total, rel in shown:
        print(f"{pct:6.1f}%  {hit:5}/{total:<5}  {rel}")
    for count, rel in uncompiled(lines):
        print(f"   none  {count:5} source lines  {rel}  (no host test compiles it)")
    print(f"Total: {100.0 * all_hit / max(all_total, 1):.1f}% of {all_total} lines in {len(rows)} files.")
    return rows


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--json", help="write per-file, per-line results here")
    parser.add_argument("--under", type=float, help="list only files below this percentage")
    parser.add_argument("--top", type=int, help="list at most this many files, lowest first")
    parser.add_argument("--build", help="reuse this coverage build directory")
    args = parser.parse_args(argv)
    with tempfile.TemporaryDirectory(prefix="meshable-coverage-") as temp:
        build = Path(args.build or temp)
        if not (build / "build.ninja").exists():
            run(["cmake", "-S", str(ROOT), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug",
                 "-DCMAKE_CXX_FLAGS=--coverage -O0", "-DCMAKE_EXE_LINKER_FLAGS=--coverage"],
                stdout=subprocess.DEVNULL)
        for gcda in build.rglob("*.gcda"):
            gcda.unlink()
        run(["cmake", "--build", str(build), "--parallel", str(os.cpu_count() or 2)], stdout=subprocess.DEVNULL)
        run(["ctest", "--test-dir", str(build), "--output-on-failure", "-j", str(os.cpu_count() or 2)],
            stdout=subprocess.DEVNULL)
        lines = collect(build)
    report(lines, args.under, args.top)
    if args.json:
        Path(args.json).write_text(json.dumps({k: {str(n): c for n, c in sorted(v.items())}
                                               for k, v in sorted(lines.items())}, indent=0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
