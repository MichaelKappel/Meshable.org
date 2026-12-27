"""Compares the public repository with a delivered ZIP. Reads only.

    python tools/check_public_copy.py --zip Meshable-v0.1.252.zip
    python tools/check_public_copy.py --zip Meshable-v0.1.252.zip --repository FOLDER_OR_ADDRESS

It clones the repository without its history into a temporary folder and says
which version it holds, which files are missing or differ from the ZIP, which
were left behind by older versions, and whether anything in it could start a
run on GitHub. It needs Git and, for the public address, the network; no
account, and it never writes to the repository. This takes the place of checks
on GitHub itself, which are not used (.uai/taboo.uai).
"""

import argparse
import hashlib
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from zipfile import ZipFile

from check_release import Failed, version_of
from verify_handoff import SWITCHED_OFF

ADDRESS = "https://github.com/MichaelKappel/Meshable.org.git"
WORKFLOWS = ".github/workflows/"


def digests_of_zip(archive):
    with ZipFile(archive) as z:
        return {e.filename: hashlib.sha256(z.read(e)).hexdigest()
                for e in z.infolist() if not e.is_dir()}


def digests_of_tree(root):
    return {path.relative_to(root).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(root.rglob("*"))
            if path.is_file() and ".git" not in path.relative_to(root).parts}


def compare(delivered, public):
    """Missing in the repository, different there, and only there."""
    missing = sorted(set(delivered) - set(public))
    different = sorted(name for name in set(delivered) & set(public)
                       if delivered[name] != public[name])
    return missing, different, sorted(set(public) - set(delivered))


def startable(root):
    """Files that could start a run on GitHub."""
    folder = root / WORKFLOWS
    return [] if not folder.is_dir() else sorted(
        path.name for path in folder.iterdir()
        if path.read_text(encoding="utf-8", errors="replace") != SWITCHED_OFF)


def clone(source, target):
    """A copy with the bytes that were checked in, whatever this computer's settings."""
    quiet = {**os.environ, "GIT_TERMINAL_PROMPT": "0", "GIT_CONFIG_GLOBAL": os.devnull,
             "GIT_CONFIG_SYSTEM": os.devnull}
    result = subprocess.run(["git", "-c", "core.autocrlf=false", "clone", "-q", "--depth", "1",
                             str(source), str(target)],
                            env=quiet, capture_output=True, text=True, timeout=600)
    if result.returncode:
        raise Failed("the repository could not be read: " + result.stderr.strip()[-300:])
    said = subprocess.run(["git", "-C", str(target), "log", "-1", "--format=%h, %cI, %s"],
                          env=quiet, capture_output=True, text=True, timeout=60, check=True)
    return said.stdout.strip()


def named(what, names, out, most=20):
    if names:
        out(f"{what}: {len(names)}")
        for name in names[:most]:
            out(f"  {name}")
        if len(names) > most:
            out(f"  and {len(names) - most} more")


def check(archive, source, out=print):
    """True when the repository holds exactly what was delivered (older leftovers aside)."""
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder) / "copy"
        head = clone(source, root)
        delivered, public = digests_of_zip(archive), digests_of_tree(root)
        missing, different, left = compare(delivered, public)
        version = version_of(root) if (root / "CMakeLists.txt").is_file() else "none"
        out(f"Repository: v{version} ({head})")
        named("Missing in the repository", missing, out)
        named("Different from the ZIP", different, out)
        named("Left behind by older versions", left, out)
        runs = startable(root)
        named("Could start a run on GitHub", runs, out)
        same = not missing and not different
        out(f"{len(delivered)} delivered files: " + ("all there, unchanged." if same else "not the same."))
        return same and not runs


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--zip", type=Path, required=True, help="the delivered ZIP")
    parser.add_argument("--repository", default=ADDRESS, help="folder or address to read")
    args = parser.parse_args()
    try:
        return 0 if check(args.zip, args.repository) else 1
    except (Failed, OSError, subprocess.SubprocessError) as problem:
        print(f"Not compared: {problem}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
