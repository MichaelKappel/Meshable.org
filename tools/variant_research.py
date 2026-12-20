"""Verify the V01-V02 device-variant report intake: exact bytes only, not comprehension.

The two owner-supplied reports (2026-12-19) are preserved verbatim. Their claims
are reviewed in docs/long-term-memory/research/variant-reports-intake.md and
routed to typed owners; this check only proves the originals are the received
bytes and that the review record names each of them.
"""
import hashlib
import re
from pathlib import Path

BASE = Path('docs/long-term-memory/research')
RAW = BASE/'raw-variants'
INTAKE = BASE/'variant-reports-intake.md'
ORIGINALS = (
    ('V01', 'LILYGO_Pager_Variations_and_Firmware.md', 1071596, 4,
     'c31c3d84d2f7708f3075647aa2d3e5c131542bf4fed0d4a08fc5fed33b9e1ffc'),
    ('V02', 'LILYGO_T-Deck_C___Firmware_Compatibility.md', 879841, 3,
     'f2674fdc29982de6918f2d8cfdb71583cf23e4d9b097aa4ab81d6fd9c4213c5d'),
)


def verify_variants(root):
    root = Path(root)
    raw = root/RAW
    if raw.is_symlink() or not raw.is_dir() or {p.name for p in raw.iterdir()} != {o[1] for o in ORIGINALS}:
        raise ValueError('Device variant research inventory differs')
    intake = (root/INTAKE).read_text(encoding='utf-8')
    paths = set()
    for rid, name, size, figures, digest in ORIGINALS:
        p = raw/name
        if p.is_symlink() or not p.is_file() or not p.resolve().is_relative_to(root.resolve()):
            raise ValueError('Unsafe device variant original: '+name)
        data = p.read_bytes()
        found = len(re.findall(rb'^\[image\d+\]: <data:image/png;base64,', data, re.M))
        if (len(data), found, hashlib.sha256(data).hexdigest()) != (size, figures, digest):
            raise ValueError('Device variant original changed: '+name)
        row = f'| {rid} | {name} | {size} | {figures} | `{digest}` |'
        if intake.count(row) != 1:
            raise ValueError('Device variant intake row missing or duplicate: '+rid)
        paths.add(p)
    return paths


# Exact regex collisions inside preserved inline PNG base64 (case-insensitive
# "AKIA"/"ASIA" prefixes), bound to the original, the image line and the match.
REVIEWED_IMAGE_COLLISIONS = frozenset({
    ('LILYGO_Pager_Variations_and_Firmware.md', 'c31c3d84d2f7708f3075647aa2d3e5c131542bf4fed0d4a08fc5fed33b9e1ffc', 'c74d8e1514dfecce58e8191ca9128d441ae472c445dd02cb5b1ae9189cd0461e', 'b8b83c310110ec69ea5b62f189d263b60abf27c74a709304901043dcda721938'),
    ('LILYGO_T-Deck_C___Firmware_Compatibility.md', 'f2674fdc29982de6918f2d8cfdb71583cf23e4d9b097aa4ab81d6fd9c4213c5d', '7a5e57bc0058379db243a010ad51884d192bcbaa8a846cc51db0a9993dbac3e0', 'c5ee3f74ce2a577db7f0141d918221306779f95c2f7df7b6ab0967b64f9b3d2c'),
    ('LILYGO_T-Deck_C___Firmware_Compatibility.md', 'f2674fdc29982de6918f2d8cfdb71583cf23e4d9b097aa4ab81d6fd9c4213c5d', 'e5010e730ceba228fa7fe27232dd17e1c148d86d92d74033e34b52776cb03b5f', 'bdffa82d88fd882fc5b08185a0208b2243ba802182994379ae826e513a312617'),
    ('LILYGO_T-Deck_C___Firmware_Compatibility.md', 'f2674fdc29982de6918f2d8cfdb71583cf23e4d9b097aa4ab81d6fd9c4213c5d', 'e5010e730ceba228fa7fe27232dd17e1c148d86d92d74033e34b52776cb03b5f', 'deb8f81b73394225a80a2f6e48f71a61e341d3ab98b7c7547cc9bd8a2280a089'),
})


def reviewed_variant_image_collision(rel, data, match):
    if Path(rel).parent != RAW:
        return False
    end = data.find(b'\n', match.end())
    line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
    if not re.fullmatch(rb'\[image\d+\]: <data:image/png;base64,[A-Za-z0-9+/=]+>', line):
        return False
    key = (Path(rel).name, hashlib.sha256(data).hexdigest(), hashlib.sha256(line).hexdigest(),
           hashlib.sha256(match.group()).hexdigest())
    return key in REVIEWED_IMAGE_COLLISIONS
