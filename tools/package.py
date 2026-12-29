"""Create the complete single-root deployment/review archive; no publishing."""
import argparse
from datetime import datetime, timedelta
import hashlib
from pathlib import Path
import re
from zipfile import ZipFile, ZIP_DEFLATED, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
SOURCE_FIXED = {'AGENTS.md', 'README.md', '.gitignore', '.gitattributes', '.clang-format', 'CMakeLists.txt',
                'LICENSE', 'LICENSING.md', 'TRADEMARKS.md', 'CONTRIBUTING.md', 'GOVERNANCE.md',
                'SECURITY.md', 'COMPATIBILITY.md', 'THIRD_PARTY_NOTICES.md', 'CODE_OF_CONDUCT.md',
                'GITHUB-IMPORT.md', 'HANDOFF-PROMPT.md', '.htaccess', 'passenger_wsgi.py', 'backend/.htaccess', 'docs/long-term-memory/research/creative-method-source.pdf', '.github/workflows/ci.yml',
                '.github/workflows/embedded.yml', '.github/workflows/long-runs.yml', '.github/workflows/meshable-native-compile.yml', '.github/ISSUE_TEMPLATE/device-report.yml', '.github/ISSUE_TEMPLATE/beta-tester.yml', 'firmware/tests/check_native_config.cmake'}
SOURCE_DIRS = {'firmware', 'simulator', 'backend', 'docs', '.uai', 'tools', 'agent-file-handoff'}
SOURCE_SUFFIXES = {'.md', '.uai', '.human', '.cpp', '.hpp', '.py', '.txt', '.css', '.html', '.js', '.ino', '.h'}
WEB_FIXED = {'.htaccess', 'START-HERE.md', 'DEPLOY.md', 'passenger_wsgi.py', 'requirements.txt', 'run.py', 'setup_admin.py', 'setup_diagnostics.py', 'review_candidate.py', 'verify_deployment.py', 'source_bootstrap.py', 'run_attached_probe.py', 'run_hosted_native.py', 'run_sdk_setup.py', 'run_sdk_recovery.py', 'run_inspection_recovery.py', 'run_firmware_build.py', 'run_verify_site.py', 'DEPLOYMENT-ID.txt'}
WEB_SUFFIXES = {'.py', '.css', '.html', '.js'}
# Device screenshots from the renderer (tools/ui_screens.py checks them against the firmware's drawing).
SCREEN_ASSETS = tuple(f'app/static/screen-{name}.png' for name in ('pager-welcome', 'pager-contacts', 'pager-chat', 'pager-pairing', 'pager-network', 'pager-passed-on', 'pager-unreadable', 'pager-code', 'pager-sound', 'pager-private', 'pager-invite', 'pager-device-tools', 'deck-contacts', 'deck-network', 'deck-chat', 'deck-sound', 'deck-join', 'deck-code', 'deck-private-chat', 'pager-way', 'deck-way', 'pager-channel', 'deck-channel-invitation', 'deck-kept', 'pager-delete', 'pager-time', 'pager-time-zone', 'deck-days', 'pager-check', 'pager-check-keys', 'deck-check-touch', 'pager-places', 'pager-sharing', 'deck-person', 'pager-map', 'deck-map', 'deck-places', 'pager-point', 'pager-map-giving', 'pager-maps', 'deck-map-coming', 'pager-map-continent', 'pager-map-missing', 'deck-streets', 'pager-streets', 'deck-streets-coming', 'pager-route', 'deck-route-back', 'pager-route-map', 'deck-route-astray', 'pager-map-asked', 'deck-map-for-them'))
BRAND_ASSETS = frozenset(('app/static/esptool-js-licenses.txt', 'app/static/meshable-logo.png', 'app/static/favicon-16.png', 'app/static/favicon-32.png',
                          'app/static/meshable-hero.webp', *SCREEN_ASSETS))
# The big picture of each continent, by the website's own table: name, size, digest.
# They are not in the website's own manifest, which is checked on many requests.
def continent_files():
    module = ROOT / 'backend/app/application/continents.py'
    if not module.is_file():
        return {}
    text = module.read_text(encoding='utf-8')
    table = re.search(r'^CONTINENTS = \((.*?)^\)$', text, re.S | re.M)
    rows = re.findall(r"\('[^']+', '([a-z-]+\.pmtiles)', (\d+),\s*'([0-9a-f]{64})'\)", table[1] if table else '')
    out = {}
    for name, size, digest in rows:
        path = ROOT / 'backend/continents' / name
        if not path.is_file() or path.stat().st_size != int(size) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('A continent is missing or not what continents.py says: ' + name)
        out['backend/continents/' + name] = path
    return out


SECRET_PATTERN = re.compile(rb'-----BEGIN [A-Z ]*PRIVATE KEY-----|(?:AKIA|ASIA)[A-Z0-9]{16}|gh[pousr]_[A-Za-z0-9]{30,}|(?:password|api[_-]?key|secret|token)\s*=\s*[\"\'][^\"\'\n]{8,}[\"\']', re.I)


APACHE_RULE = b'# BEGIN MESHABLE PORTABLE GUARD\n# Apache 2.4; this is not a Passenger application registration.\n# Keep hosting-managed configuration outside this block. Never publish it.\nOptions -Indexes\n<FilesMatch "(?i)(?:\\.private(?:$|[.~])|^admin-access\\.txt$|^query-reviewed\\.txt$|^\\.access-)">\n    Require all denied\n</FilesMatch>\n# Protect the full project and a standalone backend document root.\n# Public virtual URLs belong to WSGI, not to an Apache source-file handler.\nRewriteEngine On\nRewriteRule ^(?:\\.|backend(?:/|$)|app(?:/|$)|firmware(?:/|$)|simulator(?:/|$)|agent-file-handoff(?:/|$)|meshable-diagnostics(?:/|$)|meshable-private(?:/|$)|tests(?:/|$)|tools(?:/[^/]+\\.(?:py|txt)$)|docs/long-term-memory(?:/|$)) - [F,L,NC]\n# Only a harmless, random mapping fixture may be served as a raw file.\nRewriteCond %{REQUEST_FILENAME} -f\nRewriteCond %{REQUEST_URI} !^/meshable-probe-[0-9a-f]{32}\\.txt$\nRewriteRule ^ - [F,L]\n# Preserve the HTTP 403 status; never fall back to serving source or credentials.\nErrorDocument 403 "Forbidden. If a public Meshable page is unavailable, restore the hosting-managed Python application registration and restart it. Do not disable access protections."\n# END MESHABLE PORTABLE GUARD\n'

ROOT_APACHE_RULE = APACHE_RULE

def check_file(path):
    if path.is_symlink() or not path.resolve().is_relative_to(ROOT):
        raise ValueError(f'Unsafe file: {path}')
    data = path.read_bytes()
    if path.relative_to(ROOT).as_posix() in {'.htaccess', 'backend/.htaccess'}:
        # Only the reviewed, credential-free portable rule; never export local hosting configuration.
        if data != (ROOT_APACHE_RULE if path.parent == ROOT else APACHE_RULE):
            raise ValueError('Unreviewed Apache configuration; preserve host-specific rules outside canonical source')
    from research_originals import reviewed_image_false_positive
    if any(not reviewed_image_false_positive(path.relative_to(ROOT), data, m) for m in SECRET_PATTERN.finditer(data)):
        raise ValueError(f'Potential credential in {path.relative_to(ROOT)}; review before packaging')
    return data


PRIVATE_SOURCE = "docs/long-term-memory/research/creative-method-source.pdf"

def source_files(*, archival=False):
    continents = continent_files()
    for p in ROOT.rglob('*'):
        if p.is_symlink():
            raise ValueError(f'Unexpected symlink in source: {p.relative_to(ROOT)}')
        if p.is_dir():
            continue
        if not p.is_file():
            raise ValueError(f'Nonregular source entry: {p.relative_to(ROOT)}')
        rel = p.relative_to(ROOT)
        if any(part.casefold() in {'admin-access.txt', 'query-reviewed.txt', 'meshable-diagnostics', 'meshable-private'} or part.casefold().startswith(('.access-', 'meshable-probe-')) or '.private' in part.casefold() for part in rel.parts):
            raise ValueError('Restricted path in source: ' + rel.as_posix())
        if rel.as_posix().casefold() == PRIVATE_SOURCE and not archival:
            raise ValueError('Private original excluded from public root')
        if any(x in {'__pycache__', '.venv', '.git', '.pio', 'build', 'exports', '.pytest_cache'} for x in rel.parts):
            continue
        if rel.as_posix() in continents or rel.as_posix() in SOURCE_FIXED or rel.as_posix() in {'backend/' + name for name in BRAND_ASSETS} or (rel.parts[0] in SOURCE_DIRS and (p.suffix in SOURCE_SUFFIXES or p.name == '.gitkeep' or rel.as_posix() in ('firmware/native-idf/sdkconfig.defaults','firmware/native-idf/sdkconfig.deck'))):
            # Only inert placeholders may be exported from active intake.
            if rel.parts[0] == 'agent-file-handoff' and (p.name != '.gitkeep' or p.stat().st_size):
                raise ValueError('Unprocessed intake cannot be packaged')
            yield p, 'meshable-os/' + rel.as_posix()
        else:
            raise ValueError(f'Unclassified source file, explicitly review before packaging: {rel}')


def web_files():
    base = ROOT/'backend'
    for name in sorted(WEB_FIXED):
        yield base/name, name
    for p in base.rglob('*'):
        if any('.private' in part.casefold() or part.casefold() in {'admin-access.txt', 'query-reviewed.txt', 'meshable-diagnostics', 'meshable-private'} or part.casefold().startswith(('.access-', 'meshable-probe-')) for part in p.relative_to(base).parts):
            raise ValueError('Restricted path in website: ' + p.relative_to(base).as_posix())
    for p in (base/'app').rglob('*'):
        if p.is_file() and (p.suffix in WEB_SUFFIXES or p.relative_to(base).as_posix() in BRAND_ASSETS) and '__pycache__' not in p.parts:
            yield p, p.relative_to(base).as_posix()


def entry_date(data):
    """A date for one packaged file, made from its content (2020 to 2024).

    Git and other tools decide from a file's date and size whether to look
    inside it. With one fixed date for every file, a change that keeps the size
    (a version number, a checksum) was invisible after unpacking a new ZIP over
    a checkout: up to v0.1.244 the public repository kept old copies of such
    files, its memory among them. Now the same bytes always get the same date
    and changed bytes get another one; never in the future, which would confuse
    build tools, and the archive stays reproducible.
    """
    steps = int.from_bytes(hashlib.sha256(data).digest()[:6], 'big') % (5 * 365 * 43200)
    return (datetime(2020, 1, 1) + timedelta(seconds=2 * steps)).timetuple()[:6]


def write_zip(path, files):
    entries = sorted(files, key=lambda pair: pair[1])
    if not entries:
        raise ValueError('Empty archive')
    with ZipFile(path, 'w', ZIP_DEFLATED) as archive:
        for p, name in entries:
            # Metadata depends on the content alone, so packages are reproducible.
            data = check_file(p)
            info = ZipInfo(name, date_time=entry_date(data))
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)
    with ZipFile(path) as archive:
        if archive.testzip() is not None:
            raise ValueError(f'Corrupt archive: {path}')
        if archive.namelist() != [name for _, name in entries]:
            raise ValueError('Archive listing mismatch')
    return hashlib.sha256(path.read_bytes()).hexdigest()


def project_documents(version):
    """Shared root-facing public docs, generated from reviewed source templates."""
    if not re.fullmatch(r'\d+\.\d+\.\d+', version):
        raise ValueError('Invalid project version for root documentation')
    docs = {}
    for name in ('README', 'CONTRIBUTING', 'SECURITY'):
        template = check_file(ROOT/'tools'/f'public-project-{name.lower()}.md').decode('utf-8')
        if name == 'README' and template.count('@PROJECT_VERSION@') != 1:
            raise ValueError('Root README requires exactly one project version token')
        text = template.replace('@PROJECT_VERSION@', version)
        if '@PROJECT_VERSION@' in text:
            raise ValueError('Unresolved project version token')
        docs[name + '.md'] = text.encode('utf-8')
    docs['LICENSE'] = check_file(ROOT/'LICENSE')
    return docs


def verify_project_documents(payload, version):
    """Check versioned root docs and all local relative Markdown destinations."""
    for name, expected in project_documents(version).items():
        if payload.get(name) != expected:
            raise ValueError('Root documentation mismatch: ' + name)
        if not name.endswith('.md'):
            continue
        for link in re.findall(r'\]\(([^)]+)\)', expected.decode('utf-8')):
            if '://' in link or link.startswith('#'):
                continue
            target = link.split('#', 1)[0]
            if target not in payload and not any(p.startswith(target.rstrip('/') + '/') for p in payload):
                raise ValueError('Missing root documentation destination: ' + target)


def check_public_root_name(name):
    """Additional name exclusions shared by public-root screening and update preflight."""
    rel = Path(name)
    # Do not admit runtime configuration merely because it uses an allowed suffix.
    if (rel.parts[0] in {'Meshable', 'Meshable-Web', 'private', 'logs', 'sdk', 'backups'}
            or name.casefold() == '.uai/deployment-local.uai'
            or any(part.lower().startswith('.env') or part.lower() in {'credentials.json', 'admin.json', 'secrets.json'} or (part.lower() == '.htaccess' and name not in {'.htaccess', 'backend/.htaccess'}) for part in rel.parts)
            or rel.name.lower().endswith(('.pem', '.key', '.p12', '.pfx', '.log'))):
        raise ValueError('Restricted path in public root: ' + name)


def public_root_entries(*, tracked=False):
    """Screen the complete root, not the intentionally narrower source review."""
    entries = [(p, name.removeprefix('meshable-os/')) for p, name in source_files()]
    names = [name for _, name in entries]
    seen = {}
    for name in names:
        parts = name.split('/')
        if any(not part or part in {'.', '..'} or '\\' in part or ':' in part for part in parts):
            raise ValueError('Unsafe root entry')
        for index in range(1, len(parts)+1):
            prefix = '/'.join(parts[:index])
            key = prefix.casefold()
            if key in seen and seen[key] != prefix:
                raise ValueError('Case-colliding root entries')
            seen[key] = prefix
    if len(set(names)) != len(names):
        raise ValueError('Duplicate root entries')
    required = {'AGENTS.md', 'README.md', 'CMakeLists.txt', 'HANDOFF-PROMPT.md',
                '.uai/index.uai', '.uai/totem.uai', '.uai/taboo.uai', '.uai/talisman.uai',
                'backend/DEPLOYMENT-ID.txt', 'docs/long-term-memory/index.md', '.htaccess', 'passenger_wsgi.py'}
    if not required <= set(names):
        raise ValueError('Missing required public-root files')
    for path, name in entries:
        check_public_root_name(name)
        data = check_file(path)
        if data.startswith((b'PK\x03\x04', b'PK\x05\x06', b'PK\x07\x08')):
            raise ValueError('Nested ZIP content prohibited: ' + name)
    if tracked:
        verify_staged_inventory(entries)
    return entries


def verify_staged_inventory(entries):
    """Compare the actual commit index to the reviewed working-tree bytes.

    Git attributes deliberately disable text conversion for this project. A
    staged-but-overwritten credential, an unresolved merge, a gitlink or a
    staged symlink must not pass just because the working tree looks safe.
    No index modifications; only regular, stage-zero Git blobs are admitted.
    """
    import subprocess
    def git(*args):
        return subprocess.check_output(['git', '--no-optional-locks', *args], cwd=ROOT, stderr=subprocess.PIPE)
    if Path(git('rev-parse', '--show-toplevel').decode('utf-8').strip()).resolve() != ROOT.resolve():
        raise ValueError('Git root differs from canonical public root')
    object_format = git('rev-parse', '--show-object-format').decode('ascii').strip()
    if object_format not in {'sha1', 'sha256'}:
        raise ValueError('Unsupported Git object format')
    staged = {}
    for row in git('ls-files', '--stage', '-z').split(b'\0'):
        if not row:
            continue
        metadata, name_bytes = row.split(b'\t', 1)
        mode, oid, stage = metadata.decode('ascii').split()
        name = name_bytes.decode('utf-8')
        if stage != '0' or name in staged or mode not in {'100644', '100755'}:
            raise ValueError('Nonregular or unmerged staged entry: ' + name)
        staged[name] = oid
    if set(staged) != {name for _, name in entries}:
        missing = sorted({name for _, name in entries} - set(staged))
        extra = sorted(set(staged) - {name for _, name in entries})
        raise ValueError(f'Tracked paths differ from admitted public inventory (missing: {len(missing)}, extra: {len(extra)}). Review stale tracked paths and ignored files locally.')
    for path, name in entries:
        data = check_file(path)
        # Git hashes the object type and byte length before the original bytes.
        digest = hashlib.new(object_format)
        digest.update(f'blob {len(data)}\0'.encode('ascii'))
        digest.update(data)
        if digest.hexdigest() != staged[name]:
            raise ValueError('Staged bytes differ from reviewed working tree: ' + name)
    # Empty intent-to-add entries have the hash of a real empty blob but are
    # omitted from the commit. Git's invisible-in-index diff exposes them.
    if git('diff', '--name-only', '--no-ext-diff', '--no-textconv', '--ita-invisible-in-index', '-z'):
        raise ValueError('Unstaged change or intent-to-add remains in reviewed root')


def write_github_update(path, version):
    """Root-level archive of actual files, not generated duplicate source trees."""
    entries = public_root_entries()
    digest = write_zip(path, entries)
    with ZipFile(path) as archive:
        for source, name in entries:
            if archive.read(name) != source.read_bytes():
                raise ValueError('Root archive byte mismatch: ' + name)
    return digest


def verify_website_identity(version):
    # Load the canonical backend verifier without importing the WSGI app.
    import importlib.util
    spec = importlib.util.spec_from_file_location('meshable_deployment', ROOT/'backend/app/deployment.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    expected = module.verify(ROOT/'backend', version)
    names = {name for _, name in web_files()}
    if names != set(expected['files']) | {module.MANIFEST}:
        raise ValueError('Website manifest does not match exported inventory')
    return expected


def verify_website_archive(path, expected, prefix='', exact=False, *, allow_additional=False):
    """Reject ZIP drift independently of the pre-export source check."""
    import json
    with ZipFile(path) as archive:
        names = archive.namelist()
        if len(names) != len(set(names)) or archive.testzip() is not None:
            raise ValueError('Website archive duplicate or CRC failure')
        expected_names = {prefix + name for name in expected['files']} | {prefix + 'DEPLOYMENT-ID.txt'}
        actual_names = {name for name in names if name.startswith(prefix)}
        if (not expected_names <= actual_names or
                ((exact or prefix) and not allow_additional and expected_names != actual_names)):
            raise ValueError('Website archive inventory mismatch')
        if json.loads(archive.read(prefix + 'DEPLOYMENT-ID.txt')) != expected:
            raise ValueError('Website archive manifest mismatch')
        for name, digest in expected['files'].items():
            if hashlib.sha256(archive.read(prefix + name)).hexdigest() != digest:
                raise ValueError('Website archive bytes mismatch: ' + name)


def screen_public_checkout(*, ci_summary=False):
    """Same fail-closed checks, staged separately for redacted CI evidence.

    No exception text or filenames are emitted in CI summary mode; a private
    local reproduction without --ci-summary retains the detailed exception.
    """
    from verify_handoff import verify
    def stage(name, operation):
        try:
            result = operation()
        except Exception:
            if ci_summary:
                print('PUBLIC_ROOT_FAIL stage=' + name, flush=True)
                raise SystemExit(1) from None
            raise
        if ci_summary:
            print('PUBLIC_ROOT_PASS stage=' + name, flush=True)
        return result
    entries = stage('inventory_and_content', public_root_entries)
    stage('staged_blob_identity', lambda: verify_staged_inventory(entries))
    stage('handoff_and_version', verify)
    def website():
        version = re.search(r'project\(Meshable VERSION ([0-9.]+) LANGUAGES CXX\)', (ROOT/'CMakeLists.txt').read_text()).group(1)
        return verify_website_identity(version)
    stage('canonical_website_identity', website)
    return len(entries)


def main():
    from verify_handoff import verify
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--github-update', action='store_true', help='Compatibility alias; complete ZIP only')
    parser.add_argument('--check-public-root', action='store_true', help='Check tracked inventory and content; no export')
    parser.add_argument('--ci-summary', action='store_true', help='Redacted stage codes for public checkout verification')
    args = parser.parse_args()
    if args.ci_summary and not args.check_public_root:
        parser.error('--ci-summary requires --check-public-root')
    if args.check_public_root:
        count = screen_public_checkout(ci_summary=args.ci_summary)
        print(f'Public-root inventory/content and staged-blob screening passed: {count} files; not rights clearance or a secret audit.')
        return
    verify()
    source = re.search(r'project\(Meshable VERSION ([0-9.]+) LANGUAGES CXX\)', (ROOT/'CMakeLists.txt').read_text()).group(1)
    website = verify_website_identity(source)
    if args.output is None:
        parser.error('--output required for export')
    output = args.output.resolve()
    if output.is_relative_to(ROOT):
        raise ValueError('Package into a directory outside the source root')
    output.mkdir(parents=True, exist_ok=True)
    name = f'Meshable-v{source}.zip'
    checksums = [f'{write_github_update(output/name, source)}  {name}']
    # The complete archive contains the website plus tests and the rest of the
    # repository. Verify the exact embedded manifest and every declared file.
    verify_website_archive(output/name, website, prefix='backend/', exact=False, allow_additional=True)
    (output/'SHA256SUMS.txt').write_text('\n'.join(checksums)+'\n', encoding='utf-8')
    print('\n'.join(checksums))


if __name__ == '__main__':
    main()
