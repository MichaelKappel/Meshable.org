"""The three reports on GPS, maps and sharing (P01-P03): kept byte for byte.

Name, size, figures and SHA-256 of each stand once, in the table of the
intake; this check compares the files with that table. It says nothing about
whether a report is right.
"""
import re
from pathlib import Path

from kept_reports import verify_table

BASE = Path('docs/long-term-memory/research')
RAW = BASE/'raw-places'
INTAKE = BASE/'places-reports-intake.md'
ROW = re.compile(r'^\| (P\d\d) \| ([A-Za-z0-9_-]+\.md) \| (\d+) \| (\d+) \| `([0-9a-f]{64})` \|$', re.M)


def verify_places(root):
    root = Path(root)
    rows = ROW.findall((root/INTAKE).read_text(encoding='utf-8'))
    if [r[0] for r in rows] != ['P01', 'P02', 'P03']:
        raise ValueError('The table of the places reports is not as expected')
    return {path for path, _ in verify_table(root, RAW, INTAKE, rows, 'Places report').values()}
