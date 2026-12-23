"""Behavior-free C++ formatting with the project's .clang-format, and the gate that keeps it.

    python tools/format_cpp.py --check    # list files clang-format would change; exit 1 if any
    python tools/format_cpp.py --write    # format them, proving only layout and comments changed
    python tools/format_cpp.py --prove A B  # compare two versions of one file

--write proves every change it makes: the file's C++ tokens before and after must be equal,
ignoring whitespace, comments and line continuations, with adjacent string literals joined
(clang-format may split a long literal into adjacent pieces, which the compiler joins again).
A file that fails the proof is left as it was and reported.

Other clang-format versions lay out code differently, so --check runs only with the major
version recorded here and otherwise skips with a note (exit 0).

Generated files are left alone: their tools regenerate or read them byte for byte.
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CLANG_FORMAT_MAJOR = 18
SOURCES = ("firmware", "simulator")
SUFFIXES = {".hpp", ".cpp", ".h", ".ino"}
# Written by tools and compared byte for byte (or read by pattern) by them.
GENERATED = {
    "firmware/core/include/meshable/ui/font_spleen_8x16.hpp",  # tools/ui_font_8x16.py
    "firmware/core/include/meshable/ui/font_spleen_12x24.hpp",
    "firmware/tests/mt_pki_vectors.hpp",  # tools/check_pki_fixture_oracle.py
    "firmware/tests/mt_direct_vectors.hpp",  # tools/check_direct_fixture_oracle.py
    "firmware/tests/vault_fixture_vector.hpp",  # tools/check_vault_fixture_oracle.py
    "firmware/tests/mc_group_vector.hpp",  # read by tools/check_mc_group_oracle.py
}

_PUNCTUATORS = sorted(
    """>>= <<= <=> ... ->* -> ++ -- << >> <= >= == != && || += -= *= /= %= &= |= ^= :: ## .*
    { } [ ] ( ) ; : ? . + - * / % ^ & | ~ ! = < > , #""".split(),
    key=len,
    reverse=True,
)
_TOKEN = re.compile(
    r"""
    (?P<space>(?:[ \t\r\n\f\v]|\\\r?\n)+)
  | (?P<comment>//(?:[^\n\\]|\\.|\\\n)*|/\*.*?\*/)
  | (?P<raw>(?:u8|u|U|L)?R"(?P<delim>[^()\\\s]{0,16})\(.*?\)(?P=delim)")
  | (?P<string>(?:u8|u|U|L)?"(?:[^"\\\n]|\\.)*")
  | (?P<char>(?:u8|u|U|L)?'(?:[^'\\\n]|\\.)*')
  | (?P<number>\.?\d(?:[eEpP][+-]|[\w.']|)*)
  | (?P<ident>[A-Za-z_]\w*)
  | (?P<punct>"""
    + "|".join(re.escape(p) for p in _PUNCTUATORS)
    + r""")
  | (?P<other>.)
    """,
    re.VERBOSE | re.DOTALL,
)
_STRING = re.compile(r'^(u8|u|U|L)?"(.*)"$', re.DOTALL)


def tokens(text):
    """C++ tokens of `text`, without whitespace or comments; adjacent string literals joined."""
    out = []
    for m in _TOKEN.finditer(text):
        kind = m.lastgroup
        if kind in ("space", "comment"):
            continue
        value = m.group(kind if kind != "delim" else "raw")
        if kind == "string" and out and out[-1][0] == "string":
            prev = _STRING.match(out[-1][1])
            cur = _STRING.match(value)
            if prev and cur and (prev.group(1) or "") == (cur.group(1) or ""):
                out[-1] = ("string", (prev.group(1) or "") + '"' + prev.group(2) + cur.group(2) + '"')
                continue
        out.append((kind, value))
    return out


def same_program(before, after):
    return tokens(before) == tokens(after)


def project_files():
    files = []
    for top in SOURCES:
        base = ROOT / top
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            rel = path.relative_to(ROOT).as_posix()
            if path.suffix in SUFFIXES and path.is_file() and rel not in GENERATED and "/build" not in rel:
                files.append(path)
    return files


def clang_format():
    exe = shutil.which("clang-format")
    if not exe:
        return None, "clang-format not installed"
    version = subprocess.run([exe, "--version"], capture_output=True, text=True).stdout
    m = re.search(r"version (\d+)\.", version)
    if not m or int(m.group(1)) != CLANG_FORMAT_MAJOR:
        return None, f"clang-format {m.group(1) if m else '?'} found; the layout is defined by {CLANG_FORMAT_MAJOR}"
    return exe, None


def formatted(exe, path):
    name = path.with_suffix(".cpp").name if path.suffix == ".ino" else path.name
    return subprocess.run(
        [exe, f"--style=file:{ROOT / '.clang-format'}", f"--assume-filename={name}"],
        input=path.read_text(encoding="utf-8"),
        capture_output=True,
        text=True,
        check=True,
    ).stdout


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--prove", nargs=2, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args(argv)

    if args.prove:
        a, b = (Path(p).read_text(encoding="utf-8") for p in args.prove)
        ok = same_program(a, b)
        print("same tokens" if ok else "tokens differ")
        return 0 if ok else 1

    exe, why = clang_format()
    if not exe:
        print(f"C++ format check skipped: {why}.")
        return 0

    changed, refused = [], []
    for path in project_files():
        before = path.read_text(encoding="utf-8")
        after = formatted(exe, path)
        if after == before:
            continue
        rel = path.relative_to(ROOT).as_posix()
        if not same_program(before, after):
            refused.append(rel)
            continue
        changed.append(rel)
        if args.write:
            path.write_text(after, encoding="utf-8")

    for rel in refused:
        print(f"tokens would change, left alone: {rel}")
    if args.write:
        print(f"Formatted {len(changed)} files; tokens unchanged in each.")
        return 1 if refused else 0
    for rel in changed:
        print(f"not formatted: {rel}")
    if changed or refused:
        print("Run: python tools/format_cpp.py --write")
        return 1
    print(f"C++ format check passed: {len(project_files())} files.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
