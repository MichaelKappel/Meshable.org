"""Searches for input that breaks something: records, links, tags, packets, whole devices.

    python tools/fuzz.py                        # every target, a few minutes
    python tools/fuzz.py --only links,chats --runs 100000 --seed 7
    python tools/fuzz.py --replay FILE --only links

The search (tools/fuzz/engine.cpp) keeps whatever reaches new code and changes
it further, so it gets past checks that plain random changes rarely pass. The
targets (tools/fuzz/targets.cpp) say what has to hold for any input, and are
compiled with checks for memory errors and undefined behavior. It needs GCC or
Clang on Linux and nothing else. The same seed tries the same input. When
something breaks, the input is kept and the command to repeat it is printed;
turn it into a test before fixing the cause.
"""

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / "tools/fuzz"
CHECKS = ["-std=c++17", "-O1", "-g", "-fno-omit-frame-pointer", "-Wall", "-Wextra", "-Wpedantic",
          "-Werror", "-D_GLIBCXX_ASSERTIONS", "-fsanitize=address,undefined,float-cast-overflow",
          "-fno-sanitize-recover=all"]
INCLUDE = [f"-I{ROOT / 'firmware/core/include'}", f"-I{ROOT / 'firmware/tests'}"]
# A whole device is set up for each input: about 40 a second, records 10,000.
SLOW = ("meshcore-people", "meshtastic-device", "meshcore-device", "web-answers",
        "routes")


def build(folder, compiler):
    engine, targets, program = folder / "engine.o", folder / "targets.o", folder / "engine"
    for words in ([*CHECKS, "-c", SOURCES / "engine.cpp", "-o", engine],
                  [*CHECKS, "-fsanitize-coverage=trace-pc", *INCLUDE, "-c",
                   SOURCES / "targets.cpp", "-o", targets],
                  ["-fsanitize=address,undefined,float-cast-overflow", engine, targets, "-o", program]):
        subprocess.run([compiler, *map(str, words)], check=True, timeout=1200)
    return program


def names(program):
    return subprocess.run([program], check=True, capture_output=True, text=True,
                          timeout=60).stdout.split()


def search(program, target, runs, seed, keep, out=print):
    """Runs one target; True when nothing broke."""
    found = keep / f"{target}-{seed}.bin"
    result = subprocess.run([program, target, "--runs", str(runs), "--seed", str(seed),
                             "--keep", found], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace", timeout=6 * 3600)
    if result.returncode == 0:
        found.unlink(missing_ok=True)
        out(result.stdout.strip())
        return True
    out(f"{target}: broke with seed {seed}")
    out("\n".join("  " + line for line in result.stdout.splitlines()[:30]))
    out(f"  To repeat it: python tools/fuzz.py --only {target} --replay {found}")
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", help="targets, separated by commas")
    parser.add_argument("--runs", type=int, default=100000,
                        help="input per target (default 100000; a fiftieth for whole devices)")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--keep", type=Path, default=Path.cwd() / "found",
                        help="folder for what breaks something (default: found)")
    parser.add_argument("--replay", type=Path, help="try this one input again")
    parser.add_argument("--build", type=Path, help="folder for the program, kept")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temporary:
        folder = args.build or Path(temporary)
        folder.mkdir(parents=True, exist_ok=True)
        program = build(folder, os.environ.get("CXX", "g++"))
        known = names(program)
        chosen = args.only.split(",") if args.only else known
        if unknown := [name for name in chosen if name not in known]:
            parser.error(f"no target {', '.join(unknown)}; there are {', '.join(known)}")
        if args.replay:
            return max(subprocess.run([program, name, "--replay", args.replay]).returncode != 0
                       for name in chosen)
        args.keep.mkdir(parents=True, exist_ok=True)
        broken = [name for name in chosen
                  if not search(program, name, max(1, args.runs // 50) if name in SLOW else args.runs,
                                args.seed, args.keep)]
        if not any(args.keep.iterdir()):
            args.keep.rmdir()
        print(f"{len(chosen)} searches: " + (f"{len(broken)} broke something" if broken
                                             else "nothing broke"))
        return 1 if broken else 0


if __name__ == "__main__":
    sys.exit(main())
