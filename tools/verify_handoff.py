"""Local, dependency-free checks for the selected Meshable handoff profile."""
import hashlib
import re
from pathlib import Path
from urllib.parse import unquote

from version import mismatches as version_mismatches

ROOT = Path(__file__).resolve().parents[1]
URL = 'https://uaix.org/en-us/tools/ai-memory-package-wizard/?memory=docs-folder&file-handoff=1&loops=1'
REQUIRED = set('startup-packet memory-maintenance identity world-context totem taboo talisman index system-profile receiver-brief context overview constraints progress decisions memory stack architecture coding-standards operations test-plan owners agent-instructions open-questions risk-register style credential-inventory file-handoff intake-outcome-ledger next-actions agent-pickup long-term-memory report-synthesis next-recursive-prompt'.split())


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def verify_report_source(data):
    """Check the original supplied body separately from the appended metadata."""
    marker = b'\n\n## Repository intake metadata\n'
    body, sep, meta = data.rpartition(marker)
    require(bool(sep), 'Missing source report metadata')
    size = re.findall(rb'^original_bytes: ([0-9]+)$', meta, re.M)
    digest = re.findall(rb'^original_sha256: ([a-f0-9]{64})$', meta, re.M)
    require(len(size) == len(digest) == 1, 'Missing or duplicate source metadata')
    require(int(size[0]) == len(body), 'Original report length changed')
    require(hashlib.sha256(body).hexdigest().encode() == digest[0], 'Original report body changed')


def heading_slugs(text):
    headings = re.findall(r'^#{1,6}\s+(.+)$', text, re.M)
    return {re.sub(r'[^\w -]', '', h.strip().lower()).replace(' ', '-') for h in headings}


def verify_version_transition(root, version):
    """Check minimal previous-version evidence; no historical prompt execution.

    The digest identifies the incoming archive observed at handoff, not an
    independent attestation of an archive that is not present in this root.
    """
    prompt = (root/'.uai/next-recursive-prompt.uai').read_text()
    paths = re.findall(r'^version_evidence: (\S+)$', prompt, re.M)
    require(len(paths) == 1 and not re.search(r'^version_predecessor:', prompt, re.M),
            'Missing, duplicate or obsolete version evidence')
    relative = Path('docs/long-term-memory/research/version-transition.txt')
    previous = root / relative
    require(paths == [relative.as_posix()] and previous.is_file()
            and not previous.is_symlink() and previous.resolve() == root.resolve() / relative,
            'Unsafe or missing version evidence')
    match = re.fullmatch(r'previous_version: ((?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*))\n'
                         r'(?:previous_archive_sha256: [a-f0-9]{64}\n|previous_part_1_sha256: [a-f0-9]{64}\nprevious_part_2_sha256: [a-f0-9]{64}\nprevious_combined_manifest_sha256: [a-f0-9]{64}\n)', previous.read_text(encoding='utf-8'))
    require(match is not None, 'Invalid minimal version evidence')
    require(tuple(map(int, version.split('.'))) > tuple(map(int, match.group(1).split('.'))),
            'Source version must advance over predecessor')


def verify_current_versions(root):
    """Guard current identity, not dated evidence or protected anchors."""
    cmake = (root/'CMakeLists.txt').read_text()
    match = re.search(r'project\(Meshable VERSION ([0-9]+\.[0-9]+\.[0-9]+) LANGUAGES CXX\)', cmake)
    require(match is not None, 'Missing canonical CMake project version')
    version = match.group(1)
    version_pattern = r'(?<![\d.])\d+\.\d+\.\d+(?!\d|\.\d)'
    http = (root/'backend/app/interfaces/http.py').read_text()
    source_match = re.findall(r'^SOURCE_VERSION = "([0-9.]+)"$', http, re.M)
    portal_assignments = re.findall(r'^PREVIEW_VERSION\s*=\s*(.+)$', http, re.M)
    require(source_match == [version] and portal_assignments == ['SOURCE_VERSION'],
            'Website and firmware version mismatch: expected shared version ' + version)
    for name in ('identity','world-context','progress','receiver-brief','agent-pickup','next-recursive-prompt'):
        content = (root/'.uai'/f'{name}.uai').read_text()
        # Only SDK versions are independent of the shared project version.
        versions = set(re.findall(version_pattern,content)) - {'3.3.0', '5.5.6'}
        require(version in content and versions == ({version} - {'3.3.0', '5.5.6'}), f'Stale active version in {name}: {versions}; expected {version}')
    # Every literal copy of the version (tools/version.py COPIES) agrees with CMake.
    stale = version_mismatches(root)
    require(not stale, 'Stale version copies: ' + '; '.join(stale))
    require('Meshable-v{source}.zip' in (root/'tools/package.py').read_text(), 'Stale archive name in tools/package.py')
    verify_ledger_header(root, version)
    verify_import_header(root, version)
    verify_version_transition(root, version)


def verify_ledger_header(root, version):
    header = (root/'.uai/long-term-memory.uai').read_text().split("stable_id:", 1)[0]
    require(re.findall(r"Current ledger: Meshable OS ([0-9.]+)", header) == [version], "Stale durable ledger header")

def verify_import_header(root, version):
    header = (root/'GITHUB-IMPORT.md').read_text().splitlines()[0]
    require(re.findall(r"^# Meshable v([0-9.]+) —", header) == [version], "Stale GitHub import header")


def verify_active_public_policy(root):
    """Prevent known stale active claims; historical evidence remains untouched."""
    protected = {'totem.uai', 'taboo.uai', 'talisman.uai', 'long-term-memory.uai'}
    records = [p for p in (root/'.uai').glob('*.uai') if p.name not in protected]
    for path in records:
        text = path.read_text(encoding='utf-8')
        for stale in ('Receipt v2 only for current source', 'Owner will publish and update GitHub when an actual flashable candidate is ready', 'the owner defers publication until a verified flashable candidate', 'Retain all 38 required CTest cases', 'preserve 40 required Linux CTest names'):
            require(stale not in text, f'Stale active policy in {path.name}: {stale}')
        require(not re.search(r'MichaelKappel/Meshable(?=[\s,)/]|$)', text), f'Stale repository identity in {path.name}')
    verify_nothing_runs_on_github(root)


# The only thing a file under .github/workflows may say (.uai/taboo.uai).
SWITCHED_OFF = '''# Switched off. Nothing of this project runs on GitHub (owner's rule of
# 2026-12-26, .uai/taboo.uai). Unpacking a ZIP over the repository deletes
# nothing, so this notice takes the place of the old file; it has no trigger
# that starts by itself and no step to run. The file may be deleted.
# How the project is checked: python tools/check_release.py
name: Switched off
on:
  workflow_dispatch:
permissions: {}
jobs:
  nothing:
    if: false
    runs-on: ubuntu-latest
    steps:
      - run: exit 0
'''


def verify_nothing_runs_on_github(root):
    """The owner's rule of 2026-12-26: no GitHub run, and nobody forgets it again."""
    for path in sorted((root/'.github/workflows').glob('*')):
        require(path.read_text(encoding='utf-8') == SWITCHED_OFF,
                f'{path.name} could start a run on GitHub, which .uai/taboo.uai forbids')
    taboo = (root/'.uai/taboo.uai').read_text(encoding='utf-8')
    require('Protected no-GitHub-runs rule' in taboo, 'The no-GitHub-runs rule is missing from .uai/taboo.uai')


def verify_execution_logs(root):
    """Validate preserved execution evidence; never interpret it as a rerun."""
    base = root/'docs/long-term-memory/reports/evidence'
    rows = re.findall(r'^\| (\d+\.\d+\.\d+) \| \[([A-Z0-9-]+\.txt)\]\((v[\d.]+/[A-Z0-9-]+\.txt)\) \| ([a-f0-9]{64}) \| [^|]+ \|$',
                      (base/'README.md').read_text(), re.M)
    seen=set()
    for version, name, relative, digest in rows:
        require(relative==f'v{version}/{name}' and relative not in seen, 'Invalid or duplicate evidence log path')
        file=base/relative
        require(file.is_file() and not file.is_symlink() and file.resolve().is_relative_to(base.resolve()), 'Missing or unsafe evidence log')
        require(hashlib.sha256(file.read_bytes()).hexdigest()==digest, 'Evidence log digest mismatch: '+relative)
        seen.add(relative)
    actual={p.relative_to(base).as_posix() for p in base.rglob('*.txt') if p.is_file()}
    require(bool(seen) and seen==actual, 'Incomplete execution log inventory')
    return len(seen)


PRIVATE_ORIGINAL = Path("docs/long-term-memory/research/creative-method-source.pdf")
PRIVATE_ORIGINAL_SHA256 = "9ca404a37e05fefd588e715d9bcf6371d00a4c9dba725c59d499bb10b4b417e5"


def verify_private_original(root, *, archival=False):
    path = root / PRIVATE_ORIGINAL
    if archival:
        require(path.is_file() and not path.is_symlink() and path.resolve().is_relative_to(root.resolve())
                and hashlib.sha256(path.read_bytes()).hexdigest() == PRIVATE_ORIGINAL_SHA256,
                "Owner-supplied creative methodology source missing or changed")
    else:
        require(not path.exists() and not path.is_symlink(),
                "Private creative methodology source must be absent from public root")


# What a new session reads first must say what is true now, once. Rounds are
# described in docs/long-term-memory/implementation-history/version-record.md.
# (On 2026-12-24 these records still told a reader to obtain an SDK and never
# to flash, months of work after both had changed.) Sizes in bytes.
CURRENT_LIMITS = {'progress': 16000, 'next-actions': 16000, 'next-recursive-prompt': 16000, 'startup-packet': 8000,
                  'agent-pickup': 6000, 'receiver-brief': 6000, 'identity': 4000, 'world-context': 4000,
                  'overview': 4000, 'context': 6000, 'memory': 3000}
RETIRED_CLAIMS = ('Both SDKs absent', 'Keep repository private until review', 'No owner flash yet', 'physical boot prohibition',
                  'forbid physical boot', 'never flash current diagnostic', 'native interoperability remains unimplemented',
                  'protocol engines and physical authorization absent', 'Actual SDK compatibility unverified',
                  'no actual cross-compile yet', 'installer locked until approved evidence',
                  'no full shutdown command')
# How the paragraphs began that repeated a proof in every record it touched, one per
# round. The rules stand in architecture/device-tools-contracts.md (2026-12-30).
REPEATED_PROOF = re.compile(r'^(?:Historical/retained evidence|Retained [a-z0-9 ,/-]*(?:milestone|evidence|boundary)\b)', re.M)


def verify_current_records(root):
    """Short current records, one list of next steps, no retired claims."""
    memory = root/'.uai'
    for name, limit in CURRENT_LIMITS.items():
        size = len((memory/f'{name}.uai').read_bytes())
        require(size <= limit, f'{name}.uai is too long for a current record: {size} bytes, limit {limit}; '
                               'move what past rounds did to the version record')
    require(not re.search(r'^v\d{3} next', (memory/'next-actions.uai').read_text(encoding='utf-8'), re.M),
            'next-actions.uai keeps one list; edit it instead of adding a paragraph per version')
    for path in sorted(memory.glob('*.uai')):
        text = path.read_text(encoding='utf-8')
        for claim in RETIRED_CLAIMS:
            require(claim not in text, f'Retired claim in {path.name}: {claim}')
        again = REPEATED_PROOF.search(text)
        require(again is None, f'{path.name} repeats a proof that has its own document: {again and again.group()}')


def verify(*, archival=False):
    verify_current_versions(ROOT)
    verify_current_records(ROOT)
    verify_active_public_policy(ROOT)
    log_count=verify_execution_logs(ROOT)
    verify_private_original(ROOT, archival=archival)
    memory = ROOT / '.uai'
    require((ROOT/'HANDOFF-PROMPT.md').read_bytes() == (memory/'next-recursive-prompt.uai').read_bytes(),
            'Standalone and embedded recursive prompts differ')
    actual = {p.stem for p in memory.glob('*.uai')}
    require(REQUIRED <= actual, f'Missing records: {REQUIRED - actual}')
    index = (memory / 'index.uai').read_text(encoding='utf-8')
    startup = index.split('## Required startup order')[1].split('## Conditional')[0]
    order = re.findall(r'^\d+\. \[[^\]]+\]\(([^)]+)\.uai\)$', startup, re.M)
    require(len(order) == len(set(order)) and set(order) == actual - {'startup-packet'}, 'Incomplete or duplicate startup order')
    require(order[:6] == ['memory-maintenance', 'identity', 'world-context', 'totem', 'taboo', 'talisman'], 'Protected anchors not loaded early')
    for path in [ROOT/'AGENTS.md', memory/'readme.human', memory/'agent-pickup.uai']:
        require(URL in path.read_text(encoding='utf-8'), f'Exact update URL missing: {path}')
    files = [ROOT/'AGENTS.md', ROOT/'README.md', ROOT/'backend/DEPLOY.md', memory/'readme.human', *memory.rglob('*.uai'), *(ROOT/'docs').rglob('*.md'), *(ROOT/'firmware').rglob('*.md')]
    from research_originals import verify_originals
    raw_originals = verify_originals(ROOT)
    from hardware_research import verify_hardware
    hardware_originals, hardware_sections, hardware_focused, hardware_figures = verify_hardware(ROOT)
    raw_originals |= hardware_originals
    from returned_research import verify_returned
    returned, returned_spans, returned_figures, returned_routes = verify_returned(ROOT)
    raw_originals |= returned
    from native_research import verify_native_research
    native_originals, native_spans, native_figures = verify_native_research(ROOT)
    raw_originals |= native_originals
    from ui_research import verify_ui_research
    ui_originals, ui_spans, ui_figures, ui_routes, ui_owners = verify_ui_research(ROOT, heading_slugs)
    raw_originals |= ui_originals
    from variant_research import verify_variants
    variant_originals = verify_variants(ROOT)
    raw_originals |= variant_originals
    from batch_research import verify_batch
    batch_originals = verify_batch(ROOT)
    raw_originals |= batch_originals
    from places_research import verify_places
    raw_originals |= verify_places(ROOT)
    files = [p for p in files if p not in raw_originals]
    from research_routes import verify_routes
    topic_count, owner_count = verify_routes(ROOT, heading_slugs)
    from research_sections import verify_sections
    section_count, focused_count = verify_sections(ROOT)
    links = 0
    slug_cache = {}  # Per-verification cache; originals are immutable during this check.
    for path in files:
        text = path.read_text(encoding='utf-8')
        require(bool(text.strip()), f'Empty record: {path}')
        if path.parent == memory and path.suffix == '.uai':
            require(f'record: dualmesh.{path.stem}' in text, f'Wrong record identity: {path}')
        for link in re.findall(r'\[[^\]]+\]\(([^)]+)\)', text):
            if '://' in link:
                continue
            target, _, anchor = link.partition('#')
            p = (path.parent / unquote(target)).resolve() if target else path
            require(p.is_relative_to(ROOT) and p.exists(), f'Broken link: {path.name} -> {link}')
            if anchor:
                if p not in slug_cache:
                    slug_cache[p] = heading_slugs(p.read_text(encoding='utf-8'))
                slugs = slug_cache[p]
                require(anchor in slugs, f'Broken anchor: {path.name} -> {link}')
            links += 1
    ledger = (memory/'long-term-memory.uai').read_text(encoding='utf-8')
    pointers = re.findall(r'^stable_id: (\S+)\npath: (\S+)\nsha256: ([a-f0-9]{64})$', ledger, re.M)
    require(len(pointers) >= 6 and len({p[0] for p in pointers}) == len(pointers), 'Missing or duplicate durable pointers')
    for stable_id, path, digest in pointers:
        target = ROOT/path
        require(target.resolve().is_relative_to(ROOT) and target.is_file(), f'Bad pointer {stable_id}')
        require(hashlib.sha256(target.read_bytes()).hexdigest() == digest, f'Stale pointer {stable_id}')
        require('../../../.uai/long-term-memory.uai' in target.read_text(), f'Missing durable backlink {stable_id}')
    durable = ROOT/'docs/long-term-memory'
    expected = {p.relative_to(ROOT).as_posix() for p in durable.rglob('*.md')
                if p not in {durable/'README.md', durable/'index.md'} | raw_originals}
    require({p[1] for p in pointers} == expected and len(pointers) == len(expected),
            'Missing or duplicate durable document coverage')
    for name in ('pager-feature-report.md', 'pager-ecosystem-report.md'):
        verify_report_source((durable/'reports'/name).read_bytes())
    intake = ROOT/'agent-file-handoff' 
    require(set(p.name for p in intake.iterdir()) == {'Content', 'Improvement'}, 'Misplaced root intake file or folder')
    for bucket in intake.iterdir():
        require(bucket.is_dir() and not bucket.is_symlink(), f'Unsafe intake path: {bucket}')
        require({p.name for p in bucket.iterdir()} <= {'.gitkeep'}, f'Unprocessed intake: {bucket}')
        for p in bucket.iterdir():
            require(p.is_file() and not p.is_symlink() and p.stat().st_size == 0, f'Non-inert placeholder: {p}')
    mode = 'Private archival' if archival else 'Public root (private original intentionally absent)'
    print(f'{mode}: handoff checks passed: {len(actual)} active records, {links} local links, {len(pointers)} checksummed durable pointers; 8 original engineering reports and {len(hardware_originals)} hardware originals ({hardware_figures} inline PNGs, {hardware_sections} spans, {hardware_focused} focused); {topic_count} research topics in {owner_count} owning records; {section_count} inventoried research spans, {focused_count} non-triage dispositions; {log_count} exact execution logs; 8 returned originals ({returned_figures} inline figures, {returned_spans} spans, {returned_routes} routes); {len(native_originals)} native research originals ({native_spans} spans, {native_figures} embedded figures); {len(ui_originals)} UI/UX research originals ({ui_spans} spans, {ui_figures} figures, {ui_routes} routes in {ui_owners} owners); {len(variant_originals)} device-variant originals; {len(batch_originals)} research batch 1c44 originals; structural checks only; intake placeholder-only.')


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archival', action='store_true', help='Require exact private original; never a public check')
    verify(archival=parser.parse_args().archival)
