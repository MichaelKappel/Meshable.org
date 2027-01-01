"""The project version: one source, the copies that must stay literal, and the bump.

CMakeLists.txt holds the version. Code that can read it does: tests, tools and
the compile probe call project_version(). A few copies cannot read it and stay
literal: the firmware header (compiled by ESP-IDF on its own), the website
constant, the Arduino bring-up sketch, the issue template, the README and
GitHub import headings and the active memory records. COPIES lists them;
tools/verify_handoff.py fails when one disagrees, and `set` changes them all.

    python tools/version.py                      # print the version
    python tools/version.py set 0.1.239 --previous-archive SHA256

`set` also records the previous version and the incoming archive's SHA-256 in
docs/long-term-memory/research/version-transition.txt. The next prompt is
narrative and is edited by hand.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
_VERSION = r"\d+\.\d+\.\d+"
_CMAKE = re.compile(r"^project\(Meshable VERSION (" + _VERSION + r") LANGUAGES CXX\)$", re.M)

# (path, pattern whose group 1 is a copy of the version, copies expected)
COPIES = (
    ("CMakeLists.txt", _CMAKE.pattern, 1),
    ("firmware/core/include/meshable/version.hpp", r'version_text\[\] = "(' + _VERSION + r')";', 1),
    ("backend/app/interfaces/http.py", r'^SOURCE_VERSION = "(' + _VERSION + r')"$', 1),
    ("firmware/boards/lilygo/tlora-pager-lr1121/bringup/bringup.ino", r"MESHABLE BRINGUP (" + _VERSION + r") \|", 2),
    (".github/ISSUE_TEMPLATE/device-report.yml", r'^      placeholder: "(' + _VERSION + r')"$', 1),
    ("README.md", r"^# Meshable OS — v(" + _VERSION + r") development handoff", 1),
    ("GITHUB-IMPORT.md", r"^# Meshable v(" + _VERSION + r") —", 1),
)
# The same version as numbers, for contact cards.
TUPLE = ("firmware/core/include/meshable/version.hpp", r"firmware_version\{(\d+), (\d+), (\d+)\}")
# Active memory records quote the version in prose. What they say of the version
# before, as of a round or a source, stays with it, in the short form of old versions.
MEMORY = ("identity", "world-context", "progress", "receiver-brief", "agent-pickup", "long-term-memory")
TRANSITION = "docs/long-term-memory/research/version-transition.txt"


def project_version(root=ROOT):
    match = _CMAKE.search((Path(root) / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not match:
        raise ValueError("CMakeLists.txt has no project(Meshable VERSION x.y.z LANGUAGES CXX)")
    return match.group(1)


def revision(version=None):
    """The build slot name for a version: 0.1.239 -> v239."""
    return "v" + (version or project_version()).rsplit(".", 1)[1]


def quoted(text, old, new):
    """A record's text for the new version, without giving it the old one's history."""
    past = re.escape(old)
    text = re.sub(rf"(^source_identity: |^- \*\*)v{past}\b", rf"\g<1>{revision(old)}", text, flags=re.M)
    text = re.sub(rf"\bv{past}(?= \(\d{{4}}-)", revision(old), text)
    return re.sub(rf"{past}(?!\d)", new, text)


def mismatches(root=ROOT):
    """Copies that disagree with CMakeLists.txt, as readable lines."""
    root = Path(root)
    version = project_version(root)
    problems = []
    for path, pattern, count in COPIES:
        found = re.findall(pattern, (root / path).read_text(encoding="utf-8"), re.M)
        if found != [version] * count:
            problems.append(f"{path}: {found or 'no copy'}; expected {version}")
    found = re.findall(TUPLE[1], (root / TUPLE[0]).read_text(encoding="utf-8"))
    if found != [tuple(version.split("."))]:
        problems.append(f"{TUPLE[0]} firmware_version: {found}; expected {version}")
    return problems


def set_version(new, previous_archive, root=ROOT):
    root = Path(root)
    if not re.fullmatch(_VERSION, new):
        raise ValueError(f"not a version: {new}")
    if not re.fullmatch(r"[0-9a-f]{64}", previous_archive):
        raise ValueError("--previous-archive needs the incoming archive's SHA-256")
    old = project_version(root)
    if tuple(map(int, new.split("."))) <= tuple(map(int, old.split("."))):
        raise ValueError(f"{new} is not newer than {old}")
    problems = mismatches(root)
    if problems:
        raise ValueError("copies already disagree:\n" + "\n".join(problems))

    def swap(match):
        return match.group(0).replace(match.group(1), new)

    for path, pattern, count in COPIES:
        file = root / path
        text, n = re.subn(pattern, swap, file.read_text(encoding="utf-8"), flags=re.M)
        if n != count:
            raise ValueError(f"{path}: expected {count} copies, found {n}")
        file.write_text(text, encoding="utf-8")
    file = root / TUPLE[0]
    numbers = ", ".join(new.split("."))
    file.write_text(re.sub(TUPLE[1], f"firmware_version{{{numbers}}}", file.read_text(encoding="utf-8")),
                    encoding="utf-8")
    for name in MEMORY:
        file = root / ".uai" / f"{name}.uai"
        file.write_text(quoted(file.read_text(encoding="utf-8"), old, new), encoding="utf-8")
    (root / TRANSITION).write_text(
        f"previous_version: {old}\nprevious_archive_sha256: {previous_archive}\n", encoding="utf-8")
    return old


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command")
    bump = sub.add_parser("set", help="change the version everywhere it is copied")
    bump.add_argument("version")
    bump.add_argument("--previous-archive", required=True, metavar="SHA256")
    sub.add_parser("check", help="list copies that disagree with CMakeLists.txt")
    args = parser.parse_args(argv)
    if args.command == "set":
        old = set_version(args.version, args.previous_archive)
        print(f"{old} -> {args.version}: {len(COPIES)} files, the firmware tuple and {len(MEMORY)} memory records. "
              "Edit the next prompt by hand.")
        return 0
    if args.command == "check":
        problems = mismatches()
        for line in problems:
            print(line)
        print("Version copies agree." if not problems else "Run: python tools/version.py set ...")
        return 1 if problems else 0
    print(project_version())
    return 0


if __name__ == "__main__":
    sys.exit(main())
