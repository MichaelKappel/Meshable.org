"""Exact-byte intake verifier for the December 19 UI/UX research corpus (U01-U03).
Reports are inert evidence; structural inventory does not certify their claims.
Owner routes are checked for placement and provenance, not for correctness.
"""
import base64
import hashlib
import re
from pathlib import Path
from urllib.parse import quote

BASE = Path('docs/long-term-memory/research')
RAW = BASE / 'raw-ui'
MANIFEST = 'ui-research-intake.md'
SECTIONS = 'ui-research-sections.txt'
FIGURES = 'ui-research-figures.txt'
OWNER_HEADING = '## UI/UX research intake'
OWNER_ANCHOR = 'uiux-research-intake'
STATES = ('accepted-direction', 'proposal', 'open', 'conflict')
ORIGINALS = (
    ('U01', 'Small_Embedded_Screen_Best_Practices.md', 736050, 31, 8, 'fb7e949d8a7f2764ad02b3b543c0e1eb3e7dd8f6171d2be4c9d64f24588fd6c6'),
    ('U02', 'Adaptive_Embedded_Display_UI_UX.md', 607081, 24, 8, 'db7ba8e9e80cfe1e9c4631bbf4e254a60c95a42277ce73df3a453d412734de8c'),
    ('U03', 'Small_Display_Firmware_UI_UX.md', 675589, 24, 17, 'fb5d015c3b14444246b2b74d8853aa7320d2dfd8441be5613a8d4e09afa4ef88'),
)
# (file, file SHA-256, image line SHA-256, match SHA-256): pattern collisions
# inside preserved base64 PNG data, reviewed 2026-12-19. Not credentials.
IMAGE_COLLISIONS = (
    ('Small_Embedded_Screen_Best_Practices.md', 'fb7e949d8a7f2764ad02b3b543c0e1eb3e7dd8f6171d2be4c9d64f24588fd6c6',
     '9561f2dfb65721ff114b8a71baad4df3a616b41a1667f962655e104914969e8a', 'efe829e65814ec8d75e4e9024108f2ac70c5a185eea9d902a891e82bb1409671'),
)
# Route ID, owning record, status, original section anchor. The report is the ID prefix.
ROUTES = (
    ('U03-LEGIBILITY', 'style', 'open', '1-anchor-every-metric-to-physical-reality-not-pixels'),
    ('U01-TYPE', 'style', 'accepted-direction', 'visual-angle-typography-pixel-snapping-and-small-iconography'),
    ('U02-SMALLTEXT', 'style', 'accepted-direction', 'visual-angle-typography-and-millimeter-based-touch-targets'),
    ('U03-DENSITY', 'style', 'accepted-direction', 'responsive-layout-mechanics-smallest-screen-first-and-constraint-engines'),
    ('U02-TOKENS', 'style', 'accepted-direction', 'shared-design-tokens-separate-interaction-layers-and-companion-offloading'),
    ('U03-FOCUSEDIT', 'style', 'accepted-direction', 'three-layer-semantic-input-pipeline'),
    ('U01-GLANCE', 'style', 'proposal', 'glanceable-information-architecture-and-circular-layouts'),
    ('U03-MENU', 'style', 'proposal', 'flat-glanceable-information-architecture'),
    ('U02-CONFIRM', 'style', 'proposal', 'bezel-soft-keys-focus-models-menu-depth-and-preventing-mode-errors'),
    ('U03-SOFTKEY', 'style', 'proposal', 'quantitative-interaction-latency-menu-breadth-and-numeric-entry'),
    ('U03-LONGPRESS', 'style', 'accepted-direction', 'quantitative-interaction-latency-menu-breadth-and-numeric-entry'),
    ('U03-NUMERIC', 'style', 'proposal', 'quantitative-interaction-latency-menu-breadth-and-numeric-entry'),
    ('U03-OVERFLOW', 'style', 'proposal', 'typography-live-telemetry-and-overflow-policies'),
    ('U03-FEEDBACK', 'style', 'proposal', 'multimodal-haptic-and-audio-feedback'),
    ('U03-WAKE', 'constraints', 'accepted-direction', 'quantitative-interaction-latency-menu-breadth-and-numeric-entry'),
    ('U03-ISR', 'constraints', 'accepted-direction', 'clean-separation-of-firmware-state-and-presentation'),
    ('U03-SAMPLING', 'constraints', 'accepted-direction', 'three-layer-semantic-input-pipeline'),
    ('U03-PHYSICAL', 'constraints', 'accepted-direction', 'hybrid-touch-and-physical-control-coexistence'),
    ('U01-FLICKER', 'constraints', 'open', 'backlight-dimming-and-ieee-1789-2015-flicker-safety'),
    ('U03-I18N', 'constraints', 'proposal', 'localization-i18nl10n-under-tight-pixel-and-flash-budgets'),
    ('U03-TIERS', 'architecture', 'accepted-direction', '2-multi-screen-architecture-when-to-unify-when-to-tier-and-how-to-adapt'),
    ('U03-INPUT', 'architecture', 'proposal', 'three-layer-semantic-input-pipeline'),
    ('U02-STATE', 'architecture', 'proposal', 'decoupling-firmware-state-machines-from-presentation-layers'),
    ('U03-TEAR', 'architecture', 'open', 'bus-tearing-physics-and-the-portrait-to-landscape-rotation-trap'),
    ('U01-FLUSH', 'architecture', 'proposal', 'eliminating-screen-tearing-synchronization-physics'),
    ('U03-FRAMEWORK', 'stack', 'proposal', 'rendering-modes-and-embedded-gui-stack-selection'),
    ('U03-SIL', 'test-plan', 'accepted-direction', 'multi-target-simulation-headless-ci-and-the-physical-testing-mandate'),
    ('U02-HIL', 'test-plan', 'proposal', 'bridging-the-simulator-gap-hardware-in-the-loop-and-occlusion-testing'),
    ('U01-SIGNOFF', 'test-plan', 'proposal', 'pre-production-small-screen-sign-off-checklist'),
    ('U03-DISTANCE', 'open-questions', 'open', '1-anchor-every-metric-to-physical-reality-not-pixels'),
    ('U01-PANEL', 'open-questions', 'open', 'interface-selection-and-real-world-bandwidth-ceilings'),
)
ROW = re.compile(r'^\| (U0\d-[A-Z0-9]+) \| \[([a-z-]+)\]\(\.\./\.\./\.\./\.uai/([a-z-]+)\.uai#' + OWNER_ANCHOR +
                 r'\) \| (' + '|'.join(STATES) + r') \| \[(U0\d)\]\(raw-ui/([^)#]+)#([^)]+)\) \|$', re.M)
ITEM = re.compile(r'^- \*\*(U0\d-[A-Z0-9]+)\*\* \((' + '|'.join(STATES) + r')\): (.+) \[Original section\]'
                  r'\(\.\./docs/long-term-memory/research/raw-ui/([^)#]+)#([^)]+)\)\.$', re.M)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def reviewed_ui_image_collision(rel, data, match):
    if rel.parent != RAW:
        return False
    end = data.find(b'\n', match.end())
    line = data[data.rfind(b'\n', 0, match.start())+1:end if end >= 0 else len(data)].rstrip(b'\r')
    if not re.fullmatch(rb'\[image\d+\]: <data:image/png;base64,[A-Za-z0-9+/=]+>', line):
        return False
    return (rel.name, digest(data), digest(line), digest(match.group())) in IMAGE_COLLISIONS


def route_rows():
    files = {rid: name for rid, name, *_ in ORIGINALS}
    return [f'| {ident} | [{owner}](../../../.uai/{owner}.uai#{OWNER_ANCHOR}) | {state} | '
            f'[{ident[:3]}](raw-ui/{quote(files[ident[:3]])}#{anchor}) |' for ident, owner, state, anchor in ROUTES]


def verify_ui_routes(root, slugger):
    """Registry, manifest table and owning records must agree exactly."""
    root = Path(root)
    files = {rid: name for rid, name, *_ in ORIGINALS}
    idents = [r[0] for r in ROUTES]
    if len(idents) != len(set(idents)) or any(r[0][:3] not in files or r[2] not in STATES for r in ROUTES):
        raise ValueError('UI research route registry invalid or duplicate')
    slugs = {rid: slugger((root/RAW/name).read_text(encoding='utf-8')) for rid, name in files.items()}
    if any(anchor not in slugs[ident[:3]] for ident, _, _, anchor in ROUTES):
        raise ValueError('UI research route anchor missing from its original')
    manifest = (root/BASE/MANIFEST).read_text(encoding='utf-8')
    if re.findall(r'^\| U0\d-[A-Z0-9]+ \| .*$', manifest, re.M) != route_rows() or len(ROW.findall(manifest)) != len(ROUTES):
        raise ValueError('UI research route table mismatch')
    expected = {ident: (owner, state, quote(files[ident[:3]]), anchor) for ident, owner, state, anchor in ROUTES}
    found = {}
    for path in sorted((root/'.uai').glob('*.uai')):
        text = path.read_text(encoding='utf-8')
        items = ITEM.findall(text)
        loose = re.findall(r'^- \*\*U0\d-[A-Z0-9]+\*\*', text, re.M)
        if len(loose) != len(items):
            raise ValueError('Malformed UI research route in '+path.stem)
        if not items:
            if OWNER_HEADING+'\n' in text:
                raise ValueError('Empty UI research section in '+path.stem)
            continue
        if text.count(OWNER_HEADING+'\n') != 1:
            raise ValueError('UI research section heading missing or duplicate: '+path.stem)
        block = text.split(OWNER_HEADING+'\n', 1)[1].split('\n## ', 1)[0]
        for ident, state, summary, name, anchor in items:
            line = next(l for l in text.splitlines() if l.startswith(f'- **{ident}** '))
            if ident in found or ident not in expected or line not in block.splitlines():
                raise ValueError('UI research route duplicate, unknown or outside its section: '+ident)
            if expected[ident] != (path.stem, state, name, anchor):
                raise ValueError('UI research route disagrees with registry: '+ident)
            if len(summary) < 80:
                raise ValueError('UI research route lacks substance: '+ident)
            found[ident] = path.stem
    if set(found) != set(expected):
        raise ValueError('UI research route missing from owning record')
    return len(found), len(set(found.values()))


def ledgers(root):
    root = Path(root)
    folder = root / RAW
    paths = {folder/name for _, name, *_ in ORIGINALS}
    if folder.is_symlink() or not folder.is_dir() or set(folder.iterdir()) != paths:
        raise ValueError('UI research original inventory mismatch')
    rows = []
    spans = ['ID\tFirst line\tLast line\tExact span SHA256\tHeading']
    figures = ['ID\tLine\tMedia type\tDecoded bytes\tSHA256 of decoded image']
    for rid, name, size, count, fig_count, sha in ORIGINALS:
        path = folder/name
        if path.is_symlink() or not path.is_file() or not path.resolve().is_relative_to(root.resolve()):
            raise ValueError('Unsafe UI research original')
        data = path.read_bytes()
        if len(data) != size or digest(data) != sha:
            raise ValueError('UI research original bytes changed: '+name)
        lines = data.splitlines(keepends=True)
        heads = [i for i, line in enumerate(lines) if re.match(rb'^#{1,6} +', line)]
        if len(heads) != count or heads[0] != 0:
            raise ValueError('UI research heading count mismatch')
        for j, (a, b) in enumerate(zip(heads, heads[1:]+[len(lines)]), 1):
            spans.append(f'{rid}-S{j:03}\t{a+1}\t{b}\t{digest(b"".join(lines[a:b]))}\t{lines[a].decode().strip()}')
        seen = set()
        for j, line in enumerate(lines, 1):
            match = re.fullmatch(rb'\[image(\d+)\]: <data:image/([^;]+);base64,([A-Za-z0-9+/=]+)>', line.rstrip(b'\r\n'))
            if match:
                if match[1] in seen:
                    raise ValueError('Duplicate image reference')
                seen.add(match[1])
                img = base64.b64decode(match[3], validate=True)
                figures.append(f'{rid}-F{match[1].decode()}\t{j}\t{match[2].decode()}\t{len(img)}\t{digest(img)}')
        if len(seen) != fig_count:
            raise ValueError('UI research embedded figure count mismatch')
        rows.append(f'| {rid} | [{name}](raw-ui/{quote(name)}) | {size} | {count} | {fig_count} | `{sha}` |')
    return paths, rows, spans, figures


def verify_ui_research(root, slugger):
    root = Path(root)
    paths, rows, spans, figures = ledgers(root)
    manifest = (root/BASE/MANIFEST).read_text(encoding='utf-8')
    if re.findall(r'^\| U0\d \| .*$', manifest, re.M) != rows:
        raise ValueError('UI research manifest mismatch')
    for name, values in [(SECTIONS, spans), (FIGURES, figures)]:
        if (root/BASE/name).read_text(encoding='utf-8') != '\n'.join(values)+'\n':
            raise ValueError('UI research ledger mismatch: '+name)
    routes, owners = verify_ui_routes(root, slugger)
    return paths, len(spans)-1, len(figures)-1, routes, owners
