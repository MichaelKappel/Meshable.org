"""Exact-byte verification for the eight reviewed attachment originals.
Raw Markdown is evidence, not a source of active local-link instructions.
"""
import re
from pathlib import Path

from kept_reports import known_collision, verify_table

RAW = Path('docs/long-term-memory/research/raw')
MANIFEST = RAW.parent / 'originals-manifest.md'
IMAGE_COLLISIONS = (('Meshable OS Embedded Software Architecture.md', 'b5671d974dfbfc6b1ac3c65bfbf9707b8ba06b4ec0b5d2277caf0036ff88e12b', 'c5f0abb402f8c4e2196102c2fd8e2635cba8b04908341c602e7147d070da815f', '2b46708523a3c897f360b7fb6f68b890285d2518536687839b7e3c3d3d222f17'),)


def verify_originals(root):
    rows = re.findall(r'^\| (R\d\d) \| ([^|/\\]+\.md) \| (\d+) \| (\d+) \| `([a-f0-9]{64})` \|$',
                      (root / MANIFEST).read_text(encoding='utf-8'), re.M)
    if [r[0] for r in rows] != [f'R{i:02}' for i in range(1, 9)] or len({r[1] for r in rows}) != 8:
        raise ValueError('Expected unique ordered research inventory R01–R08')
    return {path for path, _ in verify_table(root, RAW, MANIFEST, rows, 'Research').values()}


def reviewed_image_false_positive(rel, data, match):
    """Exact digest-bound regex collisions inside preserved inline PNG data.
    Never allow a new token, modified original, or different location.
    """
    import batch_research, hardware_research, native_research, returned_research, ui_research, variant_research
    known = {RAW: IMAGE_COLLISIONS, **{module.RAW: module.IMAGE_COLLISIONS for module in (
        batch_research, hardware_research, native_research, returned_research, ui_research, variant_research)}}
    return Path(rel).parent in known and known_collision(data, match, Path(rel).name, known[Path(rel).parent])
