"""Bring the derived parts of the project memory in step with their sources.

    python tools/sync_memory.py           # list what is out of step; exit 1 if anything is
    python tools/sync_memory.py --write   # refresh it

Derived, so never edited by hand: the SHA-256 of every durable document in the
pointer ledger (.uai/long-term-memory.uai), the version whose round changed it
(`source_identity`), and HANDOFF-PROMPT.md, the copy of
.uai/next-recursive-prompt.uai. What the records say is still the work of
whoever changed the project; tools/verify_handoff.py checks the result.
"""
import argparse
import hashlib
from pathlib import Path
import re
import sys

from version import project_version, revision

ROOT = Path(__file__).resolve().parents[1]
POINTER = re.compile(r'^path: (\S+)\nsha256: ([a-f0-9]{64})$((?:\n(?!source_identity: ).+)*)(\nsource_identity: .+)?', re.M)


def sync(root, write=False):
    """The list of what differed (and, with `write`, was refreshed)."""
    changed = []
    ledger = root/'.uai/long-term-memory.uai'
    text = ledger.read_text(encoding='utf-8')

    def digest(match):
        target = root/match[1]
        if not target.is_file():
            raise ValueError(f'The ledger points to a missing file: {match[1]}')
        actual = hashlib.sha256(target.read_bytes()).hexdigest()
        source = match[4] or ''
        if actual != match[2]:
            changed.append(match[1])
            source = source and f'\nsource_identity: {revision(project_version(root))} workspace'
        return f'path: {match[1]}\nsha256: {actual}{match[3]}{source}'

    fresh = POINTER.sub(digest, text)
    prompt = (root/'.uai/next-recursive-prompt.uai').read_bytes()
    copy = root/'HANDOFF-PROMPT.md'
    if not copy.is_file() or copy.read_bytes() != prompt:
        changed.append(copy.name)
        if write:
            copy.write_bytes(prompt)
    if write and fresh != text:
        ledger.write_text(fresh, encoding='utf-8', newline='\n')
    return changed


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args(argv)
    changed = sync(ROOT, args.write)
    for name in changed:
        print(('refreshed ' if args.write else 'out of step: ') + name)
    if not changed:
        print('Ledger digests and the handoff prompt are in step.')
    return 0 if args.write or not changed else 1


if __name__ == '__main__':
    sys.exit(main())
