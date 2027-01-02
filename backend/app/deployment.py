"""Exact deployable file identity. Checksums detect drift, not authenticity."""
import hashlib
import json
import re
from pathlib import Path

FIXED = ('.htaccess', 'DEPLOY.md', 'START-HERE.md', 'passenger_wsgi.py', 'requirements.txt',
         'source_bootstrap.py', 'run_attached_probe.py', 'run_hosted_native.py', 'run_sdk_setup.py', 'run_sdk_recovery.py', 'run_inspection_recovery.py', 'run_firmware_build.py', 'run_verify_site.py', 'review_candidate.py', 'run.py', 'setup_admin.py', 'setup_diagnostics.py', 'verify_deployment.py')
SUFFIXES = frozenset(('.py', '.html', '.css', '.js'))
# Device screenshots from the renderer (tools/ui_screens.py checks them against the firmware's drawing).
# The website's pictures of a device's screen, here and nowhere else: the package takes
# this list, and tools/ui_screens.py says which screen each of them shows.
SCREEN_ASSETS = tuple(f'app/static/screen-{name}.png' for name in '''
    pager-welcome pager-contacts pager-chat pager-pairing pager-network pager-passed-on
    pager-unreadable pager-code pager-sound pager-private pager-invite pager-device-tools
    deck-contacts deck-network deck-chat deck-sound deck-join deck-code deck-private-chat
    pager-way deck-way pager-channel deck-channel-invitation deck-kept pager-delete
    pager-time pager-time-zone deck-days pager-check pager-check-keys deck-check-touch
    pager-places pager-sharing deck-person pager-map deck-map deck-places pager-point
    pager-map-giving pager-maps deck-map-coming pager-map-continent pager-map-missing
    deck-streets pager-streets deck-streets-coming pager-route deck-route-back
    pager-route-map deck-route-astray pager-map-asked deck-map-for-them
    pager-path-choose deck-path-person pager-path-map
    pager-tracker-found pager-tracker-setup deck-tracker deck-tracker-map pager-tracker-find pager-tracker-help
    pager-tracker-alarm pager-tracker-day pager-home-news
    pager-off pager-off-cable deck-off
'''.split())
BRAND_ASSETS = frozenset(('app/static/esptool-js-licenses.txt', 'app/static/meshable-logo.png', 'app/static/favicon-16.png', 'app/static/favicon-32.png',
                          'app/static/meshable-hero.webp', 'app/static/meshable-t1000e.uf2', 'app/static/t1000e-licenses.txt', *SCREEN_ASSETS))
MANIFEST = 'DEPLOYMENT-ID.txt'
# Root launcher digest participates in the backend manifest via this module.
ROOT_LOADER_SHA256 = '8e39e3e639e0b361b1ca5a5bcb52d02c55a4a61f68e5463543e34ef40d293044'
GUARD_BEGIN = b'# BEGIN MESHABLE PORTABLE GUARD\n'
GUARD_END = b'# END MESHABLE PORTABLE GUARD\n'
MAX_GUARD_BYTES = 65536
# Reviewed public package names only; never echo arbitrary hosting filenames.
PUBLIC_REPAIR_PATHS = frozenset((
    '.htaccess',
    'DEPLOY.md',
    'START-HERE.md',
    'app/__init__.py',
    'app/application/__init__.py',
    'app/application/attached_probe.py',
    'app/application/hosted_native_status.py',
    'app/application/build_host_report.py',
    'app/application/build_jobs.py',
    'app/application/build_supervisor.py',
    'app/application/capabilities.py',
    'app/application/catalog.py',
    'app/application/continents.py',
    'app/application/discovery.py',
    'app/application/experimental_release.py',
    'app/application/diagnostic_report.py',
    'app/deployment.py',
    'app/domain/private_files.py',
    'app/domain/strict_json.py',
    'app/domain/__init__.py',
    'app/domain/candidate_review.py',
    'app/domain/catalog.py',
    'app/domain/flash_validation.py',
    'app/handbook.py',
    'app/infrastructure/__init__.py',
    'app/infrastructure/catalog.py',
    'app/interfaces/__init__.py',
    'app/interfaces/admin.py',
    'app/interfaces/diagnostics.py',
    'app/interfaces/http.py',
    'app/interfaces/owner_access.py',
    'app/static/admin.js',
    'app/static/answers.js',
    'app/static/deployment-check.js',
    'app/static/diagnostic-access.js',
    'app/static/favicon-16.png',
    'app/static/favicon-32.png',
    'app/static/file-check.js',
    'app/static/flash-plan.js',
    'app/static/getting-started.js',
    'app/static/join.js',
    'app/static/installer.js',
    'app/static/device-health.js',
    'app/static/device-time.js',
    'app/static/flash-console.js',
    'app/static/device-check.js',
    'app/static/device-files.js',
    'app/static/tracker-check.js',
    'app/static/experimental-install.js',
    'app/static/esptool-js-0-7-1.js',
    'app/static/esptool-js-licenses.txt',
    'app/static/meshable-t1000e.uf2',
    'app/static/t1000e-licenses.txt',
    'app/static/learn.js',
    'app/static/card-maps.js',
    'app/static/map-maker.js',
    'app/static/map-tiles.js',
    'app/static/manual.js',
    'app/static/sounds.js',
    'app/static/owner-access.js',
    'app/static/meshable-hero.webp',
    'app/static/meshable-logo.png',
    *SCREEN_ASSETS,
    'app/static/site.css',
    'app/static/support.js',
    'app/templates/admin-setup.html',
    'app/templates/admin.html',
    'app/templates/answers.html',
    'app/templates/build-readiness.html',
    'app/templates/contribute.html',
    'app/templates/deployment-check.html',
    'app/templates/deployment.html',
    'app/templates/devices.html',
    'app/templates/disclaimer.html',
    'app/templates/doc-controls.html',
    'app/templates/doc-device.html',
    'app/templates/doc-private-networks.html',
    'app/templates/doc-developer.html',
    'app/templates/doc-getting-started.html',
    'app/templates/doc-messaging.html',
    'app/templates/doc-storage.html',
    'app/templates/docs.html',
    'app/templates/file-check.html',
    'app/templates/files.html',
    'app/templates/tracker.html',
    'app/templates/flash-plan.html',
    'app/templates/index.html',
    'app/templates/getting-started.html',
    'app/templates/install.html',
    'app/templates/install-build.html',
    'app/templates/install-practice.html',
    'app/templates/device-guide.html',
    'app/templates/install-experimental.html',
    'app/templates/install-deck.html',
    'app/templates/install-deck-ready.html',
    'app/templates/pager-trial.html',
    'app/templates/learn.html',
    'app/templates/bluetooth.html',
    'app/templates/whats-new.html',
    'app/templates/join.html',
    'app/templates/maps.html',
    'app/templates/portable-profiles.html',
    'app/templates/privacy.html',
    'app/templates/recovery.html',
    'app/templates/releases.html',
    'app/templates/status.html',
    'app/templates/support.html',
    'app/templates/terms.html',
    'app/templates/tour.html',
    'app/tour_captures.py',
    'passenger_wsgi.py',
    'requirements.txt',
    'review_candidate.py',
    'run.py',
    'run_attached_probe.py', 'run_hosted_native.py', 'run_sdk_setup.py', 'run_sdk_recovery.py', 'run_inspection_recovery.py', 'run_firmware_build.py', 'run_verify_site.py',
    'setup_admin.py',
    'setup_diagnostics.py',
    'source_bootstrap.py',
    'verify_deployment.py',
))
RETIRED_PUBLIC_PATHS = frozenset(('app/static/owner-setup.js',))


def guard_content(path):
    """Exact portable block; surrounding host configuration is NOT certified."""
    if path.is_symlink() or not path.is_file() or path.stat().st_size > MAX_GUARD_BYTES:
        raise ValueError('Missing or unsafe Apache guard')
    raw = path.read_bytes()
    if len(raw) > MAX_GUARD_BYTES:
        raise ValueError('Oversized Apache guard')
    lines = raw.splitlines(keepends=True)
    if (raw.count(GUARD_BEGIN.rstrip(b'\n')) != 1 or raw.count(GUARD_END.rstrip(b'\n')) != 1
            or lines.count(GUARD_BEGIN) != 1 or lines.count(GUARD_END) != 1):
        raise ValueError('Missing or ambiguous portable Apache guard')
    first, last = lines.index(GUARD_BEGIN), lines.index(GUARD_END)
    if first >= last:
        raise ValueError('Invalid portable Apache guard boundaries')
    block = b''.join(lines[first:last+1])
    return block, block != raw


def deployment_layout(root, *, isolated_preview=False):
    """The canonical deployment never downgrades to an isolated backend.

    Isolated preview is an explicit caller choice, not a missing-file fallback.
    A shared root decision is used by identity and diagnostic storage.
    """
    root = Path(root)
    if isolated_preview:
        return 'isolated_backend', root, True
    project = root.parent
    markers = (project / 'AGENTS.md', project / 'CMakeLists.txt',
               project / 'passenger_wsgi.py', root / 'passenger_wsgi.py')
    valid = root.name == 'backend' and all(p.is_file() and not p.is_symlink() for p in markers)
    return 'complete_project', project, valid


def root_controls(root, guard_hash, *, exact=False, isolated_preview=False):
    layout, project, valid = deployment_layout(root, isolated_preview=isolated_preview)
    if layout == 'isolated_backend':
        return {'layout': layout, 'layout_requirements_match': valid, 'root_loader_matches': None,
                'root_guard_matches': None, 'root_host_overlay_present': None}
    entry = project / 'passenger_wsgi.py'
    try:
        loader = (not entry.is_symlink() and entry.is_file()
                  and entry.stat().st_size <= 65536
                  and hashlib.sha256(entry.read_bytes()).hexdigest() == ROOT_LOADER_SHA256)
    except OSError:
        loader = False
    try:
        block, overlay = guard_content(project / '.htaccess')
        guard = hashlib.sha256(block).hexdigest() == guard_hash and (not exact or not overlay)
    except (OSError, ValueError):
        guard, overlay = False, None
    return {'layout': layout, 'layout_requirements_match': valid, 'root_loader_matches': loader,
            'root_guard_matches': guard, 'root_host_overlay_present': overlay}



def payload_files(root):
    root = Path(root)
    files = [root / name for name in FIXED]
    for path in (root / 'app').rglob('*'):
        if '__pycache__' in path.parts:
            continue
        if path.is_symlink():
            raise ValueError('Unexpected symbolic link in website')
        if path.is_file() and (path.suffix in SUFFIXES or path.relative_to(root).as_posix() in BRAND_ASSETS):
            files.append(path)
    for path in files:
        if path.is_symlink() or not path.is_file() or not path.resolve().is_relative_to(root.resolve()):
            raise ValueError('Missing or unsafe website file')
    return sorted(files)


def manifest(root, *, host_overlay=False):
    root = Path(root)
    files = {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in payload_files(root)}
    if host_overlay:
        block, _ = guard_content(root / '.htaccess')
        files['.htaccess'] = hashlib.sha256(block).hexdigest()
    version = re.search(r'^SOURCE_VERSION = "(\d+\.\d+\.\d+)"$',
                        (root / 'app/interfaces/http.py').read_text(encoding='utf-8'), re.M)
    if not version:
        raise ValueError('Missing project version')
    encoded = json.dumps(files, sort_keys=True, separators=(',', ':')).encode('ascii')
    return {'schema': 1, 'project_version': version[1], 'build_id': hashlib.sha256(encoded).hexdigest(), 'files': files}


def read_expected(root):
    try:
        path = Path(root) / MANIFEST
        if path.is_symlink() or not path.is_file() or path.stat().st_size > 131072:
            return None
        expected = json.loads(path.read_text(encoding='utf-8'))
        if not isinstance(expected, dict) or expected.get('schema') != 1:
            return None
        return expected
    except (OSError, ValueError):
        return None


def verify(root, version=None, *, isolated_preview=False, host_overlay=False):
    """Strict archive verification by default; explicit hosted guard mode for live checks."""
    if isolated_preview and host_overlay:
        raise ValueError('Hosted verification requires the complete project')
    actual = manifest(root, host_overlay=host_overlay)
    if actual != read_expected(root) or (version is not None and actual['project_version'] != version):
        raise ValueError('Website package identity mismatch; restore verified source before retrying')
    controls = root_controls(Path(root), actual['files']['.htaccess'], exact=not host_overlay, isolated_preview=isolated_preview)
    if controls['layout'] == 'complete_project':
        failed = [key for key in ('layout_requirements_match', 'root_loader_matches', 'root_guard_matches') if controls[key] is not True]
        if failed:
            raise ValueError('Root deployment controls differ from canonical source: ' + ', '.join(failed))
    return actual


def repair_details(root, expected, actual, controls):
    """Bounded repair guidance, never a deletion command or a private inventory."""
    root = Path(root)
    expected_files = expected.get('files') if isinstance(expected, dict) else None
    expected_files = expected_files if isinstance(expected_files, dict) else {}
    actual_files = actual['files'] if actual is not None else None
    missing, changed, unsafe, unexpected = [], [], [], []
    def state(base, name):
        path = base
        try:
            for part in name.split('/'):
                path = path / part
                if path.is_symlink():
                    return 'unsafe'
            if not path.exists():
                return 'missing'
            return 'file' if path.is_file() else 'unsafe'
        except OSError:
            return 'unsafe'
    def record(base, name, label, digest=None):
        observed = state(base, name)
        if observed == 'missing':
            missing.append(label)
        elif observed == 'unsafe':
            unsafe.append(label)
        elif digest is not None:
            changed.append(label)
    for name in sorted(PUBLIC_REPAIR_PATHS):
        label = 'backend/' + name
        observed = state(root, name)
        if observed == 'missing':
            missing.append(label)
        elif observed == 'unsafe':
            unsafe.append(label)
        elif name == '.htaccess':
            try:
                block, _ = guard_content(root / name)
                if expected_files.get(name) and hashlib.sha256(block).hexdigest() != expected_files[name]:
                    changed.append(label)
            except (OSError, ValueError):
                changed.append(label)
        elif name in expected_files:
            try:
                digest = actual_files.get(name) if actual_files is not None else hashlib.sha256((root / name).read_bytes()).hexdigest()
                if digest != expected_files[name]:
                    changed.append(label)
            except OSError:
                unsafe.append(label)
    for name in sorted(RETIRED_PUBLIC_PATHS):
        observed = state(root, name)
        if observed == 'file':
            unexpected.append('backend/' + name)
        elif observed == 'unsafe':
            unsafe.append('backend/' + name)
    if expected is None:
        record(root, MANIFEST, 'backend/' + MANIFEST, True)
    if controls['layout'] == 'complete_project':
        for name in ('AGENTS.md', 'CMakeLists.txt'):
            record(root.parent, name, name)
        for name, key in (('passenger_wsgi.py', 'root_loader_matches'), ('.htaccess', 'root_guard_matches')):
            if not controls[key]:
                record(root.parent, name, name, True)
    return {'missing_files': missing, 'changed_files': changed, 'unsafe_files': unsafe,
            'unexpected_files': unexpected,
            'unlisted_unexpected_count': (len(set(actual_files) - PUBLIC_REPAIR_PATHS - RETIRED_PUBLIC_PATHS) if actual_files is not None else None),
            'inventory_complete': actual_files is not None,
            'manifest_available': expected is not None,
            'instructions': 'Back up first. Remove only confirmed obsolete public files; restore missing or changed files from the verified ZIP. Preserve private runtime and host-managed Apache directives. Restart Passenger; never regenerate the live manifest to hide drift.'}


def inspect_identity(root, loaded_version, *, isolated_preview=False):
    """Return existing public identity and bounded, non-secret diagnostic facts."""
    root = Path(root)
    expected = read_expected(root)
    guard_hash = expected.get('files', {}).get('.htaccess') if isinstance(expected, dict) and isinstance(expected.get('files'), dict) else None
    controls = root_controls(root, guard_hash, isolated_preview=isolated_preview)
    detail = dict(controls, on_disk_project_version=None, manifest_matches_disk=False,
                  loaded_version_matches_disk=False, backend_guard_matches=False,
                  backend_host_overlay_present=None)
    try:
        actual = manifest(root, host_overlay=True)
        _, overlay = guard_content(root / '.htaccess')
    except (OSError, ValueError, TypeError):
        detail['file_repairs'] = repair_details(root, expected, None, controls)
        return ({'project_version': loaded_version, 'build_id': 'unavailable', 'package_match': False}, detail)
    manifest_matches = actual == expected
    version_matches = actual['project_version'] == loaded_version
    detail.update(on_disk_project_version=actual['project_version'], manifest_matches_disk=manifest_matches,
                  loaded_version_matches_disk=version_matches,
                  backend_guard_matches=actual['files']['.htaccess'] == guard_hash,
                  backend_host_overlay_present=overlay)
    root_matches = controls['layout_requirements_match'] and (controls['layout'] == 'isolated_backend' or (controls['root_loader_matches'] and controls['root_guard_matches']))
    if not (manifest_matches and version_matches and root_matches):
        detail['file_repairs'] = repair_details(root, expected, actual, controls)
    return ({'project_version': loaded_version, 'build_id': actual['build_id'],
             'package_match': bool(manifest_matches and version_matches and root_matches)}, detail)


def public_identity(root, loaded_version, *, isolated_preview=False):
    return inspect_identity(root, loaded_version, isolated_preview=isolated_preview)[0]
