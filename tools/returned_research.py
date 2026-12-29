"""Structural intake gate for N01–N08. Never certifies research truth."""
import re
from pathlib import Path
from urllib.parse import quote

from kept_reports import digest, heading_spans, inventory, original

RAW = Path('docs/research-reports')
BASE = Path('docs/long-term-memory/research')
MANIFEST = BASE / 'returned-reports-integration.md'
LEDGER = BASE / 'returned-reports-section-ledger.txt'
NAMES = ('Meshable OS Handheld UX Design.md', 'Meshable OS Product Roadmap Research.md',
         'MeshCore, Meshtastic, Radio Policy.md', 'Meshable OS Build and Portability.md',
         'Meshable OS Low-Power Runtime.md', 'SD-First Storage Security Architecture.md',
         'Embedded QA and Memory Integrity.md', 'Meshable Website and Installer Design.md')

# Reviewed accidents of the secret scan inside preserved pictures: see kept_reports.
IMAGE_COLLISIONS = (
    ('Embedded QA and Memory Integrity.md', '397bfa9fc3a25a6131b3153ec3b5568cad00db949f5d57d8d3451e281789e47f', 'cf6933003374e556c331c9750540a029c531e7d9332039b8b7488bd818525db5', '364d2a68782369b7111be777424450c5d5ecba2fc224e19069135c7f4553e18d'),
    ('Meshable OS Build and Portability.md', '8b12709a8b6d8c6dd3c5c44ed6f72e4ed4d6becd27304a9d58e52cd080fefa33', 'adbaa06682385b6d1963d09d479719d1a0f6164ad9318c373fd51ae53fd6447e', '42d1b450784484cfb37f90e94fce105abf5c4a5740334924a58c9c73b6c47fbc'),
    ('Meshable OS Low-Power Runtime.md', '2f00a50f1a7b16ff4aed5c59c136bddfa6c3ee1dd381662ff7d46de9d909d308', '4220853a8e26dbcc18d5453fce131e19ff5aff10b23ff5f935198d7c09f0745a', '5d36593e244702d41af5a087e9f64cef758dbf7d0a278eb6c1284356750c8834'),
)


def verify_returned(root):
    root = Path(root)
    raw = root / RAW
    paths = inventory(root, RAW, NAMES, 'Returned report')
    manifest = (root/MANIFEST).read_text(encoding='utf-8')
    expected_rows = []
    expected_spans = ['Stable ID\tStart line\tEnd line\tSHA256 of exact span\tHeading']
    section_map = {}
    figures = 0
    for i, name in enumerate(NAMES, 1):
        path = raw/name
        data = original(root, path, 'returned')
        rid = f'N{i:02}'
        spans = heading_spans(data)
        count = len(re.findall(rb'data:image/[^;]+;base64,', data))
        figures += count
        expected_rows.append(f'| {rid} | [{name}](../../research-reports/{quote(name)}) | {len(data)} | {count} | {len(spans)} | `{digest(data)}` |')
        for j, (a,b,body,h) in enumerate(spans, 1):
            sid = f'{rid}-S{j:03}'
            expected_spans.append(f'{sid}\t{a}\t{b}\t{digest(body)}\t{h}')
            slug = re.sub(r'[^\w -]', '', h.lstrip('#').strip().lower()).replace(' ', '-')
            section_map[sid] = (a,b,quote(name)+'#'+slug)
    if re.findall(r'^\| N\d\d \| .*$',manifest,re.M) != expected_rows:
        raise ValueError('Returned report manifest bytes/count/hash mismatch')
    if (root/LEDGER).read_text(encoding='utf-8') != '\n'.join(expected_spans)+'\n':
        raise ValueError('Returned report section ledger mismatch')
    routes = re.findall(r'^\| (N\d\d-Q\d\d) \| (N\d\d-S\d{3}) \| (\d+)–(\d+) \| \[([\w-]+)\]\(../../../\.uai/\5\.uai#returned-research-strategies\) \| \[Source\]\(../../research-reports/([^)]+)\) \|$',manifest,re.M)
    wanted = [f'N{i:02}-Q{j:02}' for i in range(1,9) for j in range(1,5)]
    if [r[0] for r in routes] != wanted:
        raise ValueError('Returned research route inventory mismatch')
    owners = {}
    for path in (root/'.uai').glob('*.uai'):
        for line in path.read_text(encoding='utf-8').splitlines():
            m = re.match(r'^- \*\*(N\d\d-Q\d\d)\*\* ',line)
            if m:
                owners.setdefault(m[1],[]).append((path.stem,line))
    if set(owners) != set(wanted):
        raise ValueError('Returned research owner inventory mismatch')
    for rid,sid,a,b,owner,source in routes:
        if rid[:3] != sid[:3] or section_map.get(sid) != (int(a),int(b),source):
            raise ValueError('Returned route source mismatch: '+rid)
        entries = owners[rid]
        if len(entries) != 1 or entries[0][0] != owner or f'({sid}, lines {a}–{b};' not in entries[0][1] or f'[Original section](../docs/research-reports/{source})' not in entries[0][1] or ' Acceptance: ' not in entries[0][1]:
            raise ValueError('Returned route owner mismatch: '+rid)
    return paths, len(section_map), figures, len(routes)
