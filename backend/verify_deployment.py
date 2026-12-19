"""Verify extracted Meshable-Web and (optionally) its served HTTP identity.
No writes, credentials, flash, or remote deployment. --write-manifest is for
canonical development only; never use it to bless a mixed live deployment.
"""
import argparse
import hashlib
import json
from pathlib import Path
from urllib.parse import urlsplit, urljoin
from urllib.error import HTTPError
from urllib.request import Request, build_opener, HTTPRedirectHandler
if __name__ == "__main__":
    from hashlib import sha256 as _source_sha256
    from pathlib import Path as _SourcePath
    _source_root = _SourcePath(__file__).resolve().parent
    _source_bootstrap = _source_root / 'source_bootstrap.py'
    if _source_bootstrap.is_symlink():
        raise RuntimeError('Invalid Meshable source bootstrap')
    _source_raw = _source_bootstrap.read_bytes()
    _source_namespace = {'__name__': '_meshable_source_bootstrap'}
    exec(compile(_source_raw, str(_source_bootstrap), 'exec', dont_inherit=True), _source_namespace)
    _source_namespace['install'](_source_root, _source_sha256(_source_raw).hexdigest())
from app.deployment import MANIFEST, manifest, verify, root_controls, guard_content
from app import create_app
from app.interfaces.http import PAGE_ROUTES

ROOT = Path(__file__).resolve().parent


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def check_live(expected, url):
    parts = urlsplit(url)
    if (parts.scheme != 'https' and not (parts.scheme == 'http' and parts.hostname == '127.0.0.1')) or not parts.hostname or parts.username or parts.password or parts.path not in ('', '/') or parts.query or parts.fragment:
        raise ValueError('Use an HTTPS origin or explicit http://127.0.0.1 local test origin')
    origin = url.rstrip('/')
    version, build_id = expected['project_version'], expected['build_id']
    opener = build_opener(NoRedirect())
    def get(path):
        # A build-specific query and no-cache request help expose stale proxies.
        url = origin + path + '?build=' + build_id
        headers = {'Cache-Control': 'no-cache', 'Accept-Encoding': 'identity'}
        def request(target):
            return opener.open(Request(target, headers=headers), timeout=12)
        try:
            response = request(url)
        except HTTPError as exc:
            # Only accept the exact same-origin, same-query directory-slash
            # redirect on a known page. Never follow arbitrary redirects.
            allowed = origin + path + '/?build=' + build_id
            target = urljoin(url, exc.headers.get('Location', ''))
            if (path == '/' or path not in PAGE_ROUTES or
                    exc.code not in (301, 302, 307, 308) or target != allowed):
                raise
            exc.close()
            response = request(allowed)
        with response:
            if response.status != 200 or response.headers.get('X-Meshable-Version') != version or response.headers.get('X-Meshable-Build') != build_id:
                raise ValueError('Served version/build header mismatch: ' + path)
            limit = 16*1024*1024 if path.startswith('/api/v1/experimental/') else 2_000_000
            body = response.read(limit+1)
            if len(body) > limit:
                raise ValueError('Unexpected response size: ' + path)
            return body
    local = create_app()
    if local.identity != {'project_version': version, 'build_id': build_id, 'package_match': True}:
        raise ValueError('Local application identity differs from expected package')
    ident = json.loads(get('/api/v1/deployment'))
    if ident != {'project_version': version, 'build_id': build_id, 'package_match': True}:
        raise ValueError('Running deployment does not match the extracted package')
    acceptance = json.loads(get('/api/v1/deployment/acceptance'))
    detail = acceptance.get('detail', {})
    required = ('layout_requirements_match', 'import_source_generation_matches', 'manifest_matches_disk', 'loaded_version_matches_disk', 'loaded_identity_matches_current',
                'loaded_layout_matches_current', 'loaded_content_matches_manifest', 'startup_snapshot_consistent', 'backend_guard_matches')
    if (acceptance.get('identity') != ident or acceptance.get('flashing_enabled') is not False
            or not all(detail.get(key) is True for key in required)
            or detail.get('source_snapshot_matches_manifest') is not True
            or detail.get('current_file_build_id') != build_id
            or detail.get('layout') != local.startup_detail['layout']
            or (detail.get('layout') == 'complete_project' and not all(detail.get(key) is True for key in ('root_loader_matches', 'root_guard_matches')))):
        raise ValueError('Running deployment local acceptance failed')
    status = json.loads(get('/api/v1/status'))
    if status.get('portal_version') != version or status.get('documented_source_version') != version:
        raise ValueError('Status versions do not match')
    for path, (_, content) in local.discovery_docs.items():
        if get(path) != content:
            raise ValueError('Discovery document mismatch: ' + path)
    if get('/pager-trial') != local.trial:
        raise ValueError('Pager trial bytes differ')
    for path in sorted(PAGE_ROUTES):
        html = get(path)
        if f'name="meshable-project-version" content="{version}"'.encode() not in html or f'name="meshable-build" content="{build_id}"'.encode() not in html:
            raise ValueError('Rendered page identity mismatch: ' + path)
        if html != local.page(path).encode('utf-8'):
            raise ValueError('Served page bytes differ: ' + path)
        if path != '/' and get(path + '/') != html:
            raise ValueError('Served slash alias bytes differ: ' + path)
    for name, digest in expected['files'].items():
        if name.startswith('app/static/'):
            if hashlib.sha256(get('/' + name.removeprefix('app/'))).hexdigest() != digest:
                raise ValueError('Served asset bytes differ: ' + name)
    # JSON object order is not significant. Compare the complete public deterministic APIs.
    for path in ('/api/v1/answers', '/api/v1/status', '/api/v1/devices', '/api/v1/capabilities', '/health/live', '/health/ready'):
        response = []
        body = b''.join(local({'PATH_INFO': path, 'REQUEST_METHOD': 'GET'}, lambda status, headers: response.append(status)))
        if response != ['200 OK'] or json.loads(get(path)) != json.loads(body):
            raise ValueError('Served API content differs: ' + path)
    catalog = local.release_status()
    if json.loads(get('/api/v1/releases')) != catalog:
        raise ValueError('Unexpected release or installer state')
    offer = local.experimental_release()
    if offer:
        public, manifest, parts = offer
        if json.loads(get(public['manifest'])) != manifest:
            raise ValueError('Experimental manifest mismatch')
        for entry in manifest['builds'][0]['parts']:
            if get(entry['path']) != parts[entry['path'].rsplit('/',1)[1]]:
                raise ValueError('Experimental firmware bytes mismatch')
    print('Served pages, assets, status and installer state match', version, build_id)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--url', help='Check served site; allow hosting overlays outside exact portable guards')
    parser.add_argument('--isolated-preview', action='store_true', help='Verify only an explicitly isolated local backend; no deployed URL or manifest write')
    parser.add_argument('--write-manifest', action='store_true', help='Development only: write canonical build identity')
    args = parser.parse_args(argv)
    try:
        if args.isolated_preview and (args.url or args.write_manifest):
            raise ValueError('Isolated preview is a local verification mode only')
        if args.write_manifest:
            if args.url:
                raise ValueError('Manifest generation and live checking are separate')
            (ROOT / MANIFEST).write_text(json.dumps(manifest(ROOT), indent=2, sort_keys=True)+'\n', encoding='utf-8')
        expected = verify(ROOT, isolated_preview=args.isolated_preview, host_overlay=bool(args.url))
        if args.url:
            controls = root_controls(ROOT, expected['files']['.htaccess'])
            _, backend_overlay = guard_content(ROOT / '.htaccess')
            print('Local hosted source and portable guards match', expected['project_version'], expected['build_id'])
            print('Host overlays present: root=' + str(controls['root_host_overlay_present']) + ', backend=' + str(backend_overlay) + ' (effective protection requires separate HTTP denial checks)')
            check_live(expected, args.url)
        else:
            print('Extracted website matches', expected['project_version'], expected['build_id'])
    except (OSError, ValueError) as exc:
        parser.exit(1, f'Deployment verification FAILED: {exc}\n')


if __name__ == '__main__':
    main()
