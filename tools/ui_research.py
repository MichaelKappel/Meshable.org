"""Exact-byte intake verifier for the December 19 UI/UX research corpus (U01-U03).
Reports are inert evidence; structural inventory does not certify their claims.
Owner routes are checked for placement and provenance, not for correctness.
"""
import re
from pathlib import Path
from urllib.parse import quote

from kept_reports import ledgers, own_block, verify_ledgers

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
        block = own_block(text, OWNER_HEADING, path.stem, 'UI research section')
        for ident, state, summary, name, anchor in items:
            line = next(l for l in text.splitlines() if l.startswith(f'- **{ident}** '))
            if ident in found or ident not in expected or line not in block:
                raise ValueError('UI research route duplicate, unknown or outside its section: '+ident)
            if expected[ident] != (path.stem, state, name, anchor):
                raise ValueError('UI research route disagrees with registry: '+ident)
            if len(summary) < 80:
                raise ValueError('UI research route lacks substance: '+ident)
            found[ident] = path.stem
    if set(found) != set(expected):
        raise ValueError('UI research route missing from owning record')
    return len(found), len(set(found.values()))


def verify_ui_research(root, slugger):
    root = Path(root)
    paths, rows, spans, figures = ledgers(root, RAW, ORIGINALS, 'UI research')
    verify_ledgers(root/BASE, MANIFEST, r'^\| U0\d \| .*$', rows, [(SECTIONS, spans), (FIGURES, figures)], 'UI research')
    routes, owners = verify_ui_routes(root, slugger)
    return paths, len(spans)-1, len(figures)-1, routes, owners
