"""How deep the device's call chains go, from GCC's own numbers.

    python tools/stack_depth.py                 # portable code, on this computer
    python tools/stack_depth.py --objects DIR   # .ci files of a target build

`-fstack-usage` gives each function's frame; what overflows a stack is the sum
along a chain. v0.1.235 to v0.1.244 passed every per-function check and still
needed about 8.7 KB of an 8 KB main task stack to read back MeshCore people,
which restarted such a device over and over. This compiles
firmware/tests/stack_probe.cpp with `-fcallgraph-info=su`, adds up the deepest
chain below each `main_*` function and each worker job, and fails above a
limit that leaves room for drivers, logging and interrupts.

Calls through a pointer have no target in the graph. A virtual call is charged
the deepest portable implementation it can reach (the identity store); jobs
run on the worker's stack and are measured on their own.
"""

import argparse
import re
import subprocess
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Host frames are close to the device's (v0.1.245, the deepest chain below
# App::service: 5.8 KB here, 5.9 KB there). Main task 12,288 bytes, worker 8,192.
MAIN_LIMIT, JOB_LIMIT, TASK_LIMIT = 6500, 6000, 3500
VIRTUAL = re.compile(r"IdentityStore\d+\w*(load|save|identity)|IdentityStore\d+")
NODE = re.compile(r'node: \{ title: "([^"]*)" label: "([^"]*)"')
EDGE = re.compile(r'edge: \{ sourcename: "([^"]*)" targetname: "([^"]*)"')
SIZE = re.compile(r"(\d+) bytes \((static|dynamic)")
INDIRECT = "__indirect_call"


class Graph:
    def __init__(self, texts):
        self.size, self.calls, self.unbounded = {}, defaultdict(set), set()
        for text in texts:
            for title, label in NODE.findall(text):
                if found := SIZE.search(label):
                    self.size[title] = max(self.size.get(title, 0), int(found[1]))
                    if found[2] == "dynamic" and "dynamic,bounded" not in label:
                        self.unbounded.add(title)
            for caller, callee in EDGE.findall(text):
                self.calls[caller].add(callee)
        self.memo, self.cycles = {}, set()
        targets = [n for n in self.size if VIRTUAL.search(self.name(n))]
        self.calls[INDIRECT] = set()  # none while the implementations are measured
        depth = {n: self.deepest(n) for n in targets}
        self.memo.clear()
        self.calls[INDIRECT] = {max(targets, key=lambda n: depth[n][0])} if targets else set()

    @staticmethod
    def name(title):
        """The symbol without the file GCC puts before local ones."""
        return title.rsplit(":", 1)[-1]

    def deepest(self, node, path=()):
        """(bytes, chain) of the deepest chain that starts with `node`."""
        if node in self.memo:
            return self.memo[node]
        if node in path:
            self.cycles.add(node)
            return 0, ()
        best = (0, ())
        for callee in self.calls.get(node, ()):
            best = max(best, self.deepest(callee, (*path, node)), key=lambda r: r[0])
        result = (self.size.get(node, 0) + best[0], (node, *best[1]))
        self.memo[node] = result
        return result


def demangle(names):
    try:
        out = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True, check=True).stdout
        return out.rstrip("\n").split("\n")
    except (OSError, subprocess.CalledProcessError):
        return list(names)


def compile_probe(compiler="g++"):
    """The call graph text of the probe; None when this GCC cannot make one."""
    with tempfile.TemporaryDirectory() as temp:
        out = Path(temp) / "probe.o"
        done = subprocess.run(
            [compiler, "-std=c++17", "-Os", "-fno-exceptions", "-fcallgraph-info=su", "-c",
             f"-I{ROOT / 'firmware/core/include'}", f"-I{ROOT / 'firmware/boards/lilygo/tlora-pager-lr1121'}",
             str(ROOT / "firmware/tests/stack_probe.cpp"), "-o", str(out)], capture_output=True, text=True)
        if done.returncode:
            if "callgraph-info" in done.stderr:
                return None
            raise RuntimeError(done.stderr[-2000:])
        return out.with_suffix(".ci").read_text(encoding="utf-8", errors="replace")


def roots(graph):
    """[(title, limit)]: the probe's main_* and task_* functions and every worker job."""
    found = []
    for title in graph.size:
        name = graph.name(title)
        if re.match(r"_Z\d+main_", name):
            found.append((title, MAIN_LIMIT))
        elif re.search(r"Job3runEv$", name):
            found.append((title, JOB_LIMIT))
        elif re.match(r"_Z\d+task_", name):
            found.append((title, TASK_LIMIT))
    return sorted(found)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--objects", type=Path, help="read .ci files below this directory instead")
    parser.add_argument("--root", default="app_main", help="with --objects: the function to start from")
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args(argv)
    if args.objects:
        texts = [p.read_text(errors="replace") for p in args.objects.rglob("*.ci")]
        graph = Graph(texts)
        found = [(t, 0) for t in graph.size if graph.name(t) == args.root]
    else:
        text = compile_probe(args.compiler)
        if text is None:
            print("This compiler cannot report call graphs; nothing measured.")
            return 2
        graph = Graph([text])
        found = roots(graph)
    failed = False
    for title, limit in found:
        size, chain = graph.deepest(title)
        over = bool(limit) and size > limit
        failed |= over
        print(f"{size:6d} bytes  {demangle([graph.name(title)])[0][:90]}{'  ABOVE ' + str(limit) if over else ''}")
        if over or args.objects:
            for node, words in zip(chain, demangle([graph.name(n) for n in chain])):
                print(f"        {graph.size.get(node, 0):6d}  {words[:130]}")
    for title in sorted(graph.cycles):
        print("recursion:", demangle([graph.name(title)])[0][:120])
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
