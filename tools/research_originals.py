"""Exact-byte verification for the eight reviewed attachment originals.
Raw Markdown is evidence, not a source of active local-link instructions.
"""
import hashlib
import re
from pathlib import Path

RAW = Path('docs/long-term-memory/research/raw')
MANIFEST = RAW.parent / 'originals-manifest.md'


def verify_originals(root):
    folder = root / RAW
    if folder.is_symlink() or not folder.is_dir():
        raise ValueError('Unsafe or missing raw research directory')
    rows = re.findall(r'^\| (R\d\d) \| ([^|/\\]+\.md) \| (\d+) \| (\d+) \| `([a-f0-9]{64})` \|$',
                      (root / MANIFEST).read_text(encoding='utf-8'), re.M)
    if [r[0] for r in rows] != [f'R{i:02}' for i in range(1, 9)] or len({r[1] for r in rows}) != 8:
        raise ValueError('Expected unique ordered research inventory R01–R08')
    expected = {folder / r[1] for r in rows}
    if set(folder.iterdir()) != expected:
        raise ValueError('Raw research inventory differs from manifest')
    for _, name, size, figures, digest in rows:
        p = folder / name
        if p.is_symlink() or not p.is_file() or not p.resolve().is_relative_to(root.resolve()):
            raise ValueError('Unsafe raw research file')
        data = p.read_bytes()
        if len(data) != int(size) or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'Original research bytes changed: {name}')
        if len(re.findall(rb'^\[image\d+\]: <data:image/png;base64,', data, re.M)) != int(figures):
            raise ValueError(f'Original figure count changed: {name}')
    return expected


def reviewed_image_false_positive(rel, data, match):
    """Exact digest-bound regex collisions inside preserved inline PNG data.
    Never allow a new token, modified original, or different location.
    """
    from native_research import reviewed_native_image_collision
    if reviewed_native_image_collision(rel, data, match):
        return True
    from ui_research import reviewed_ui_image_collision
    if reviewed_ui_image_collision(rel, data, match):
        return True
    from variant_research import reviewed_variant_image_collision
    if reviewed_variant_image_collision(rel, data, match):
        return True
    from batch_research import reviewed_batch_image_collision
    if reviewed_batch_image_collision(rel, data, match):
        return True
    from returned_research import RAW as RETURNED_RAW
    if rel.parent == RETURNED_RAW:
        end = data.find(b'\n', match.end())
        line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
        if not re.fullmatch(rb'\[image\d+\]: <data:image/png;base64,[A-Za-z0-9+/=]+>', line):
            return False
        approved = {('Meshable OS Build and Portability.md', '8b12709a8b6d8c6dd3c5c44ed6f72e4ed4d6becd27304a9d58e52cd080fefa33', 'adbaa06682385b6d1963d09d479719d1a0f6164ad9318c373fd51ae53fd6447e', '42d1b450784484cfb37f90e94fce105abf5c4a5740334924a58c9c73b6c47fbc'), ('Meshable OS Low-Power Runtime.md', '2f00a50f1a7b16ff4aed5c59c136bddfa6c3ee1dd381662ff7d46de9d909d308', '4220853a8e26dbcc18d5453fce131e19ff5aff10b23ff5f935198d7c09f0745a', '5d36593e244702d41af5a087e9f64cef758dbf7d0a278eb6c1284356750c8834'), ('Embedded QA and Memory Integrity.md', '397bfa9fc3a25a6131b3153ec3b5568cad00db949f5d57d8d3451e281789e47f', 'cf6933003374e556c331c9750540a029c531e7d9332039b8b7488bd818525db5', '364d2a68782369b7111be777424450c5d5ecba2fc224e19069135c7f4553e18d')}
        return (rel.name, hashlib.sha256(data).hexdigest(), hashlib.sha256(line).hexdigest(), hashlib.sha256(match.group()).hexdigest()) in approved
    from hardware_research import RAW as HARDWARE_RAW
    if rel.parent == HARDWARE_RAW:
        end = data.find(b'\n', match.end())
        line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
        if not re.fullmatch(rb'\[image\d+\]: <data:image/png;base64,[A-Za-z0-9+/=]+>', line):
            return False
        approved = {('SenseCAP T1000-E Technical Analysis.md', 'e76a2e529fd7b7d8227ae896d9501be3ad331357ee8067e23778429b039c9b0c', 'db5f8b996d6faf71ce6bcf34d90c2d5aabe1202d531854dd601d4d3a7c68f0dc', '5fd5d888d6bf0816a5069da35a1bb328df5791a24cb9ced50164f4da79f8520e'), ('SenseCAP T1000-E Technical Analysis.md', 'e76a2e529fd7b7d8227ae896d9501be3ad331357ee8067e23778429b039c9b0c', 'db5f8b996d6faf71ce6bcf34d90c2d5aabe1202d531854dd601d4d3a7c68f0dc', '42e4ad23aae27b61027a3208ff73f0c5ec5ee3cf05bdf92cf8dc3c17e31d875c'), ('LILYGO T-Deck Max Analysis.md', 'cf11b021a6eeca423fd2427e15ba6d407ff1344cbfce98beee90d7b158290616', '708f0437104901821a88cd531e491c206d7f8322572adacc025b37c79449b929', 'af6730cac14121559ceb6eb819e48697d7236cb250b8f403bae1e1b370448561'), ('Elecrow ThinkNode M5 Technical Analysis.md', 'e3bbe378becc22c569896fac5b15319a487ad4fa04fb71fe5f33320edb158cea', 'c07b1ac1c2efbb7efbae44b0c897fb495680683e262e9cacbf00808fbc2b1cfe', '3e9a2e43176afab94db0fc88b77b1fcd31c7c3c629aa69efcc833a4a72b1e248'), ('Heltec LoRa V4 Touchscreen Kit.md', '672989e77a5b88a7a904902430817ef9c0cefc427f00a6d4999b417dee45d93c', '72339c17d9b0dd8bfe69efb5b89f82999aeb6502d950642a6870bcc68b9fe577', '2662333f88547b60a3fd87bddd76ecafb23873106c1733a16319529c200fc1ed')}
        return (rel.name, hashlib.sha256(data).hexdigest(), hashlib.sha256(line).hexdigest(), hashlib.sha256(match.group()).hexdigest()) in approved
    if rel != RAW / 'Meshable OS Embedded Software Architecture.md':
        return False
    if hashlib.sha256(data).hexdigest() != 'b5671d974dfbfc6b1ac3c65bfbf9707b8ba06b4ec0b5d2277caf0036ff88e12b':
        return False
    line = data[data.rfind(b'\n', 0, match.start())+1:data.find(b'\n', match.end())].rstrip(b'\r')
    return (line.startswith(b'[image2]: <data:image/png;base64,') and
            hashlib.sha256(line).hexdigest() == 'c5f0abb402f8c4e2196102c2fd8e2635cba8b04908341c602e7147d070da815f' and
            hashlib.sha256(match.group()).hexdigest() == '2b46708523a3c897f360b7fb6f68b890285d2518536687839b7e3c3d3d222f17')
