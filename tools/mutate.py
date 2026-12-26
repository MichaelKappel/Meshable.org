"""Mutation testing of the firmware: does a test notice when the code is wrong?

    python tools/mutate.py firmware/core/include/meshable/mesh/meshcore.hpp --tests test_meshcore,test_decoder_fuzz

Coverage says a line ran; this says whether anything checked its result. One
small bug at a time is planted in a copy of the file (a flipped comparison, an
off-by-one, `&&` for `||`, a negated condition, true for false), the named
tests are rebuilt against the copy and run. A mutant is killed when a test
fails, crashes or hangs. Survivors are printed with their line: each is either
a missing check or a change that makes no difference (equivalent), which only
a reader can tell. `--sample` picks a repeatable random subset (`--seed`);
`--coverage FILE` (from tools/coverage.py --json) skips lines no test runs.
Nothing in the working tree is changed. A map for writing tests, not a gate.
"""

import argparse
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VERSION = re.search(r"VERSION (\d+\.\d+\.\d+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))[1]
FLAGS = ["-std=c++17", "-O0", "-w", "-pthread", f'-DMESHABLE_PROJECT_VERSION="{VERSION}"']
INCLUDES = ["firmware/tests/idf_stub", "firmware/core/include", "firmware/boards/lilygo/tlora-pager-lr1121",
            "firmware/tests"]
# (what to find, what to put there). Spaces around operators keep templates,
# shifts, pointers and includes out; the tree is always clang-formatted.
RULES = [
    (r" < ", " <= "), (r" <= ", " < "), (r" > ", " >= "), (r" >= ", " > "),
    (r" == ", " != "), (r" != ", " == "), (r" && ", " || "), (r" \|\| ", " && "),
    (r" \+ 1\b", " + 2"), (r" - 1\b", " - 0"), (r" \+ ", " - "), (r" - ", " + "),
    (r"\breturn true;", "return false;"), (r"\breturn false;", "return true;"),
    (r"\bif \((?!constexpr)([^;{}]+)\) ", r"if (!(\1)) "), (r" & ", " | "),
    (r"= true;", "= false;"), (r"= false;", "= true;"), (r"\bcontinue;", "break;"),
]


def bounded():
    """In the test process: a mutant that allocates without end fails instead of filling the machine."""
    try:
        import resource
        resource.setrlimit(resource.RLIMIT_AS, (2 << 30, 2 << 30))
    except (ImportError, OSError, ValueError):
        pass


def blank(text):
    """The text with comments and literals replaced by spaces (same length)."""
    pattern = r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    return re.sub(pattern, lambda m: re.sub(r"[^\n]", " ", m[0]), text, flags=re.S)


def mutants(text, lines=None):
    """[(line, column, before, after, mutated text)] in source order."""
    code = blank(text)
    starts = [0]
    for m in re.finditer("\n", text):
        starts.append(m.end())
    out = []
    for number, start in enumerate(starts, 1):
        end = starts[number] - 1 if number < len(starts) else len(text)
        line, source = code[start:end], text[start:end]
        if lines is not None and number not in lines:
            continue
        if re.match(r"\s*(#|template|static_assert|using|namespace)", line):
            continue
        for find, put in RULES:
            for m in re.finditer(find, line):
                before = source[m.start():m.end()]
                after = re.sub(find, put, before) if "\\1" in put else put
                if after == before:
                    continue
                changed = text[:start + m.start()] + after + text[start + m.end():]
                out.append((number, m.start(), before.strip(), after.strip(), changed))
    return out


class Runner:
    def __init__(self, target, tests, limit, asan=False):
        self.guard = None if asan or os.name != "posix" else bounded  # ASan reserves terabytes
        self.flags = FLAGS + (["-fsanitize=address,undefined", "-fno-sanitize-recover=all"] if asan else [])
        self.target, self.tests, self.limit = target, tests, limit
        self.links = [str(p) for p in sorted((ROOT / "firmware/core/src").glob("*.cpp"))]
        self.temp = Path(tempfile.mkdtemp(prefix="meshable-mutate-"))

    def tree(self, name):
        """A copy of the firmware sources for one worker (headers include each other relatively)."""
        path = self.temp / name / "firmware"
        if not path.exists():
            shutil.copytree(ROOT / "firmware", path, ignore=shutil.ignore_patterns("build*", "*.png"))
        return path.parent

    def run(self, name, text):
        """'killed', 'survived', 'invalid' (does not compile)."""
        root = self.tree(name)
        (root / self.target).write_text(text, encoding="utf-8")
        cwd = root / "firmware/tests"
        for test in self.tests:
            out = root / test
            links = [str(root / Path(p).relative_to(ROOT)) for p in self.links]
            build = subprocess.run(["g++", *self.flags, *(f"-I{root / i}" for i in INCLUDES), f"{test}.cpp",
                                    *links, "-o", str(out)], cwd=cwd, capture_output=True)
            if build.returncode:
                return "invalid"
            try:
                # Output is thrown away: a mutant that prints without end once
                # filled the memory of this tool until the system stopped it.
                if subprocess.run([str(out)], cwd=cwd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                  timeout=self.limit, preexec_fn=self.guard).returncode:
                    return "killed"
            except subprocess.TimeoutExpired:
                return "killed"
        return "survived"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file")
    parser.add_argument("--tests", required=True, help="test sources without .cpp, comma separated")
    parser.add_argument("--sample", type=int, help="at most this many mutants")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--lines", help="only these lines, for example 200-340")
    parser.add_argument("--coverage", type=Path, help="JSON from tools/coverage.py")
    parser.add_argument("--asan", action="store_true", help="also catch reads and writes out of bounds (slower)")
    parser.add_argument("--timeout", type=float, default=60, help="seconds per test run")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    args = parser.parse_args(argv)
    target = Path(args.file).resolve().relative_to(ROOT)
    text = (ROOT / target).read_text(encoding="utf-8")
    lines = None
    if args.coverage:
        seen = json.loads(args.coverage.read_text()).get(target.as_posix(), {})
        lines = {int(n) for n, count in seen.items() if count}
    if args.lines:
        first, last = map(int, args.lines.split("-"))
        lines = {n for n in range(first, last + 1) if lines is None or n in lines}
    found = mutants(text, lines)
    total = len(found)
    if args.sample and total > args.sample:
        found = sorted(random.Random(args.seed).sample(found, args.sample), key=lambda m: m[:2])
    runner = Runner(target, args.tests.split(","), args.timeout, args.asan)
    try:
        if runner.run("check", text) != "survived":
            print("The unchanged file does not pass these tests; nothing measured.")
            return 2
        shares = [found[i::args.jobs] for i in range(args.jobs)]
        with ThreadPoolExecutor(args.jobs) as pool:
            work = lambda i: [(m, runner.run(f"worker{i}", m[4])) for m in shares[i]]
            results = [r for part in pool.map(work, range(args.jobs)) for r in part]
    finally:
        shutil.rmtree(runner.temp, ignore_errors=True)
    counts = {k: sum(1 for _, r in results if r == k) for k in ("killed", "survived", "invalid")}
    source = text.split("\n")
    for (line, _, before, after, _), result in sorted(results, key=lambda r: r[0][:2]):
        if result == "survived":
            print(f"{target.name}:{line}: {before} -> {after}\n      {source[line - 1].strip()}")
    valid = counts["killed"] + counts["survived"]
    print(f"{target.name}: {counts['killed']} of {valid} mutants killed ({100 * counts['killed'] / max(valid, 1):.0f}%), "
          f"{counts['survived']} survived, {counts['invalid']} did not compile; {total} possible.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
