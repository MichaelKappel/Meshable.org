"""Bounded diagnostic checks. No arbitrary commands, uploads or hardware access."""
import json
import os
import re
from urllib.error import URLError
from urllib.request import build_opener, HTTPRedirectHandler, ProxyHandler, Request


GITHUB_API = 'https://api.github.com/repos/MichaelKappel/Meshable.org'
LIMIT = 512 * 1024
SHA = re.compile(r'[a-f0-9]{40}(?:[a-f0-9]{24})?')
STATUSES = {'queued','in_progress','completed','requested','waiting','pending'}
CONCLUSIONS = {'success','failure','neutral','cancelled','skipped','timed_out','action_required','stale','startup_failure'}


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def public_json(suffix):
    # Fixed public API only, no supplied URL, credentials, redirects, proxies or
    # log payloads. Egress is opt-in. Default TLS certificate verification.
    if suffix not in ('/commits/main', '/actions/runs?branch=main&per_page=1'):
        raise ValueError('Unexpected GitHub request')
    request = Request(GITHUB_API + suffix, headers={'Accept':'application/vnd.github+json',
                        'User-Agent':'Meshable-read-only-diagnostics', 'X-GitHub-Api-Version':'2022-11-28'})
    opener = build_opener(ProxyHandler({}), NoRedirect())
    with opener.open(request, timeout=4) as response:
        if response.status != 200 or response.headers.get_content_type() != 'application/json':
            raise ValueError('GitHub response unavailable')
        raw = response.read(LIMIT + 1)
    if len(raw) > LIMIT:
        raise ValueError('GitHub response too large')
    return json.loads(raw)


def checked_sha(value):
    if not isinstance(value, str) or not SHA.fullmatch(value):
        raise ValueError('Invalid GitHub revision')
    return value


def github_status():
    if os.environ.get('MESHABLE_DIAGNOSTICS_GITHUB') != '1':
        return {'state':'not_enabled'}
    try:
        head = checked_sha(public_json('/commits/main')['sha'])
        result = public_json('/actions/runs?branch=main&per_page=1')
        runs = result['workflow_runs']
        if not isinstance(runs, list) or len(runs) > 1:
            raise ValueError('Unexpected workflow list')
        if not runs:
            return {'state':'observed','main_commit':head,'latest_run':None}
        run = runs[0]
        run_id, status, conclusion = run['id'], run['status'], run['conclusion']
        revision = checked_sha(run['head_sha'])
        if type(run_id) is not int or not 0 < run_id < 2**63 or status not in STATUSES or (conclusion is not None and conclusion not in CONCLUSIONS):
            raise ValueError('Invalid workflow result')
        return {'state':'observed','main_commit':head,'latest_run':{'id':run_id, 'head_commit':revision,
                'matches_main':revision == head,'status':status,'conclusion':conclusion}}
    except (URLError, OSError, ValueError, TypeError, KeyError, IndexError, RecursionError):
        return {'state':'unavailable'}


def smoke(portal, version, root, *, delegated_env=None):
    """Check loaded WSGI behavior in-process, not external HTTP/TLS/Apache."""
    accepted, detail = portal.deployment_acceptance()
    checks = {'deployment_files_match': accepted['package_match']}
    def request(path, method='GET'):
        response = []
        body = b''.join(portal({'PATH_INFO':path, 'REQUEST_METHOD':method},
                                lambda status, headers: response.extend((status,dict(headers)))))
        return response[0], response[1], body

    for key, route, expected in (
            ('health_live','/health/live',{'status':'ok'}),
            ('health_ready','/health/ready',{'status':'ready'}),
            ('source_identity','/api/v1/status',{'portal_version':version,'kind':'development-preview','documented_source_version':version}),
            ('release_lock','/api/v1/releases',portal.release_status())):
        try:
            status, headers, body = request(route)
            checks[key] = (status == '200 OK' and json.loads(body) == expected
                           and headers.get('X-Meshable-Version') == version)
        except (ValueError, TypeError, KeyError):
            checks[key] = False
    status, headers, body = request('/install')
    enabled = portal.release_status()['flashing_enabled']
    checks['installer_policy'] = status == '200 OK' and (
        ('serial=(self)' in headers.get('Permissions-Policy','') and b'id="experimental-connect"' in body) if enabled else
        ('serial=(self)' in headers.get('Permissions-Policy','') and b'id="monitor-usb"' in body
         and b'id="experimental-connect"' not in body and b'experimental-install.js' not in body))
    status, headers, body = request('/health/live','HEAD')
    checks['head_has_no_body'] = status == '200 OK' and not body
    checks['unknown_route_denied'] = request('/__meshable_diagnostic_nonexistent__')[0] == '404 Not Found'
    checks['private_file_route_denied'] = all(request(path)[0] == '404 Not Found' for path in ('/admin-access.private', '/admin-access.txt', '/admin/query-reviewed.PRIVATE', '/static/sample.private'))
    checks['public_write_denied'] = request('/api/v1/releases','POST')[0] == '405 Method Not Allowed'
    from app.application.build_host_report import passive
    result = {'build_host_observations':passive(root), 'schema':1, 'scope':'one read-only diagnostic report', 'project_version':version,
            'loaded_build_id':portal.build_id, 'current_file_build_id':detail['current_file_build_id'], 'deployment_identity_detail':detail,
            'checks':checks, 'all_local_checks_pass':all(checks.values()),
            'github':github_status(), 'flashing_enabled':enabled,
            'limitations':['In-process WSGI checks only; not external TLS, web-server access controls or deployment proof.',
                           'GitHub observation is optional and public; no authenticated CI logs or workflow dispatch.',
                           'No native build, physical hardware test, candidate access or release authority.']}

    if delegated_env is not None:
        # Called only after committed one-time diagnostic redemption; fixed
        # subprocess and HTTPS observations, no commands or supplied targets.
        from app.interfaces import diagnostics
        from app.application.build_host_report import owner_probe
        if portal.diagnostics_accepted():
            result['build_host_compatibility'] = owner_probe(root, None, site_private=diagnostics.automatic_path(delegated_env))
    return result
