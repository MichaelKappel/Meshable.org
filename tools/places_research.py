"""The three reports on GPS, maps and sharing (P01-P03): kept byte for byte.

Name, size, figures and SHA-256 of each stand once, in the table of the
intake; this check compares the files with that table. It says nothing about
whether a report is right.
"""
import hashlib
import re
from pathlib import Path

BASE = Path('docs/long-term-memory/research')
RAW = BASE/'raw-places'
INTAKE = BASE/'places-reports-intake.md'
ROW = re.compile(r'^\| (P\d\d) \| ([A-Za-z0-9_-]+\.md) \| (\d+) \| (\d+) \| `([0-9a-f]{64})` \|$', re.M)


def verify_places(root):
    root = Path(root)
    raw = root/RAW
    rows = ROW.findall((root/INTAKE).read_text(encoding='utf-8'))
    if [r[0] for r in rows] != ['P01', 'P02', 'P03']:
        raise ValueError('The table of the places reports is not as expected')
    if raw.is_symlink() or not raw.is_dir() or {p.name for p in raw.iterdir()} != {r[1] for r in rows}:
        raise ValueError('Places reports: files and table differ')
    paths = set()
    for _, name, size, figures, digest in rows:
        path = raw/name
        if path.is_symlink() or not path.is_file():
            raise ValueError('Unsafe places report: '+name)
        data = path.read_bytes()
        found = len(re.findall(rb'^\[image\d+\]: <data:image/png;base64,', data, re.M))
        if (len(data), found, hashlib.sha256(data).hexdigest()) != (int(size), int(figures), digest):
            raise ValueError('Places report changed: '+name)
        paths.add(path)
    return paths
