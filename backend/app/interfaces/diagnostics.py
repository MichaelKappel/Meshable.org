"""Single-use diagnostic capability. Never grants candidate or release authority.

POSIX local filesystem only. Hosting must separately protect request body logs, legacy URL query logs,
private directory reachability, TLS, caching, rate limits and clock accuracy.
"""
from contextlib import contextmanager
from datetime import datetime, timezone
import hmac
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import stat
import time

from app.interfaces.admin import APP_ROOT

PATH = '/admin/access'
ORIGIN = 'https://meshable.org'
NAME = 'admin-access.private'
LEGACY_NAME = 'admin-access.txt'
OWNER_NAME = 'owner-access.private'
OWNER_PATH = '/admin/owner-access'
OWNER_STATE = re.compile(r'Meshable owner access\nURL: https://meshable\.org/admin/owner-access#token=([0-9a-f]{64})\nIssued: ([0-9]{1,12})\nExpires: ([0-9]{1,12})\nExpires UTC: ([^\n]{1,40})\n')
LEGACY_OWNER_STATE = re.compile(OWNER_STATE.pattern.replace('#token=', r'\?token='))
TTL = 900
RETRY_SECONDS = 30
AUTO_DIRECTORY = 'meshable-diagnostics'
REVIEW_NAME = 'query-reviewed.private'
PENDING_NAME = 'protection-pending.private'
REVIEW_CONTENT = b'meshable-diagnostics-query-reviewed-v1'
# File Manager editors may save without an end-of-line or with LF/CRLF.
REVIEW_VARIANTS = (REVIEW_CONTENT, REVIEW_CONTENT + b'\n', REVIEW_CONTENT + b'\r\n')
REVIEW_MAX = len(REVIEW_CONTENT) + 2
TOKEN = re.compile(r'[0-9a-f]{64}')
STATE = re.compile(r'Meshable read-only diagnostics\nURL: https://meshable\.org/admin/access#token=([0-9a-f]{64})\nIssued: ([0-9]{1,12})\nExpires: ([0-9]{1,12})\nExpires UTC: ([^\n]{1,40})\n')

LEGACY_DIAGNOSTIC_STATE = re.compile(STATE.pattern.replace('#token=', r'\?token='))

class LegacyDiagnosticState(ValueError):
    """Old query-bearing diagnostic link must be replaced before use."""


class LegacyOwnerState(ValueError):
    """Old query-bearing owner link must be replaced before use."""


class SetupBlocked(ValueError):
    """Allowlisted non-secret status code; never include a filesystem path."""


def site_root():
    from app.deployment import deployment_layout
    _, root, valid = deployment_layout(APP_ROOT)
    if not valid:
        raise SetupBlocked('deployment_identity_mismatch')
    return root


def private_path(value):
    root = site_root()
    path = root / AUTO_DIRECTORY
    if os.name != 'posix' or not value or Path(value) != path:
        raise SetupBlocked('site_directory_only')
    info = root.stat(follow_symlinks=False)
    if (root.resolve(strict=True) != root or not stat.S_ISDIR(info.st_mode)
            or info.st_uid != os.geteuid() or info.st_mode & 0o022
            or path.resolve() != path):
        raise SetupBlocked('unsafe_site_directory')
    admin = os.environ.get('MESHABLE_ADMIN_DIR')
    if admin:
        other = Path(admin).resolve()
        if path.is_relative_to(other) or other.is_relative_to(path):
            raise SetupBlocked('candidate_directory_overlap')
    return path


def automatic_path(env):
    # The deployed WSGI root is the only storage location. Never inspect the
    # account home, trust DOCUMENT_ROOT as a write destination, or migrate
    # credentials from an earlier external directory.
    path = site_root() / AUTO_DIRECTORY
    configured = os.environ.get('MESHABLE_DIAGNOSTICS_DIR')
    if configured is not None and configured != str(path):
        raise SetupBlocked('external_configuration_disabled')
    return private_path(str(path))


def probe_http(url_path, *, method='GET'):
    # Fixed canonical host, verified TLS, no proxy env, cookies, credentials,
    # redirects, user-supplied URL, or query string. The body is bounded.
    conn = http.client.HTTPSConnection('meshable.org', timeout=3)
    try:
        conn.request(method, url_path, headers={'Cache-Control': 'no-cache, no-store',
                                              'Accept-Encoding': 'identity'})
        with conn.getresponse() as response:
            return response.status, response.read(4097)
    finally:
        conn.close()


def fixture(fd, name, marker):
    file = os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                   0o600, dir_fd=fd)
    try:
        # The test content is intentionally public/non-secret. Make it readable
        # to Apache so root denial is not simply a mode-600 permission failure.
        with os.fdopen(file, 'wb') as stream:
            stream.write(marker)
            stream.flush()
            os.fchmod(stream.fileno(), 0o644)
    except BaseException:
        os.unlink(name, dir_fd=fd)
        raise


def verify_http_denial(fd, path):
    """Fresh positive mapping control and two negative controls, no secrets.

    A 404, timeout, redirect, unexpected body, or ambiguous mapping is not proof.
    A single-worker host that cannot complete a self-request fails closed.
    """
    check_dir(fd, path)
    root = site_root()
    rootfd = os.open(root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    created = []
    try:
        rootinfo = os.fstat(rootfd)
        current = root.stat(follow_symlinks=False)
        if (rootinfo.st_dev, rootinfo.st_ino) != (current.st_dev, current.st_ino):
            raise SetupBlocked('unsafe_site_directory')
        prefix = 'meshable-probe-' + secrets.token_hex(16)
        marker = ('Meshable harmless HTTP protection fixture ' + prefix).encode('ascii')
        public = prefix + '.txt'
        private = prefix + '.private'
        for parent, name in ((rootfd, public), (rootfd, private), (fd, private)):
            fixture(parent, name, marker)
            created.append((parent, name))
        try:
            status, body = probe_http('/' + public)
            if status != 200 or body != marker:
                raise SetupBlocked('http_mapping_unverified')
            for url in ('/' + private, '/' + AUTO_DIRECTORY + '/' + private):
                status, body = probe_http(url)
                if status != 403 or marker in body or len(body) > 4096:
                    raise SetupBlocked('private_http_denial_unverified')
        except (OSError, http.client.HTTPException):
            raise SetupBlocked('http_probe_unavailable') from None
        check_dir(fd, path)
        if site_root() != root or private_path(str(path)) != path:
            raise SetupBlocked('deployment_identity_mismatch')
        current = root.stat(follow_symlinks=False)
        if (rootinfo.st_dev, rootinfo.st_ino) != (current.st_dev, current.st_ino):
            raise SetupBlocked('unsafe_site_directory')
    finally:
        cleanup_failed = False
        try:
            for parent, name in reversed(created):
                try:
                    os.unlink(name, dir_fd=parent)
                except OSError:
                    cleanup_failed = True
        finally:
            os.close(rootfd)
        if cleanup_failed:
            raise SetupBlocked('unavailable')


def reviewed_file(fd):
    # An explicit owner assertion, not automatic certification of upstream logs.
    try:
        file = os.open(REVIEW_NAME, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
    except FileNotFoundError:
        return False
    with os.fdopen(file, 'rb') as stream:
        info = os.fstat(stream.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.geteuid()
                or info.st_nlink != 1 or stat.S_IMODE(info.st_mode) not in (0o600, 0o644)
                or info.st_size not in {len(value) for value in REVIEW_VARIANTS}):
            return False
        return stream.read(REVIEW_MAX + 1) in REVIEW_VARIANTS


def canonical(env):
    return env.get('wsgi.url_scheme') == 'https' and env.get('HTTP_HOST') == 'meshable.org'


SETUP_MESSAGES = {
    'deployment_identity_mismatch': 'Setup is suspended: the complete project or worker generation does not match. Restore the verified project and restart Passenger.',
    'not_attempted': 'Not checked on this request. Open this page on canonical HTTPS to initialize.',
    'canonical_https_required': 'Setup did not run: the application did not receive canonical HTTPS for meshable.org. Check Passenger HTTPS mapping.',
    'storage_unavailable': 'The site-local diagnostic directory could not be created or safely opened. Check application ownership and permissions in File Manager.',
    'disabled': 'Diagnostic setup is disabled by configuration.',
    'external_configuration_disabled': 'An old external diagnostics setting is present. It is not used; remove that setting in the hosting panel.',
    'site_directory_only': 'Only the deployed site directory is supported.',
    'unsafe_site_directory': 'The site directory is not safely owned or contains an unsafe path.',
    'candidate_directory_overlap': 'Diagnostic storage overlaps owner candidate storage.',
    'http_mapping_unverified': 'The public harmless HTTP fixture was not served exactly. Site-to-URL mapping could not be verified.',
    'private_http_denial_unverified': 'HTTP 403 denial of a harmless .private fixture could not be verified. Check the active .htaccess rules.',
    'http_probe_unavailable': 'The server could not complete its own HTTPS protection probe. No credentials generated or rotated; any previous token is suspended.',
    'unavailable': 'Private storage, clock, permissions, locking or fixture cleanup failed. Reload or ask the hosting administrator.',
    'review_required': 'Last HTTP protection checks passed. Owner access is ready in File Manager without a review marker. Only delegated query-link sharing requires the separate query-log review. Fresh protection is checked at redemption.',
    'ready': 'Last HTTP protection checks passed. Both private access files are ready without a manual review marker. Open the current links from File Manager. Fresh protection is checked at redemption.',
    'retry_later': 'Previous protection attempt was interrupted or failed; tokens remain suspended. Automatic retry is limited to once every 30 seconds. Reload after the retry interval.',
    'busy': 'Another request is checking protection or rotating access. Refresh the page; no additional probe was started.',
    'review_disabled': 'Owner access is ready in File Manager. Delegated diagnostic redemption is disabled by the hosting review setting.',
}


def require_accepted(accepted):
    if accepted is not None and not accepted():
        raise SetupBlocked('deployment_identity_mismatch')


def automatic_refresh(env, *, accepted=None):
    if (env.get('REQUEST_METHOD') != 'GET'
            or env.get('HTTP_SEC_PURPOSE') or env.get('HTTP_PURPOSE') or env.get('HTTP_X_MOZ')):
        return 'not_attempted'
    if not canonical(env):
        return 'canonical_https_required'
    if os.environ.get('MESHABLE_DIAGNOSTICS_AUTO') == '0':
        return 'disabled'
    try:
        require_accepted(accepted)
        path = automatic_path(env)
        try:
            path.mkdir(mode=0o700, exist_ok=True)
        except OSError:
            raise SetupBlocked('storage_unavailable') from None
        with locked(path) as fd:
            # Under the same cross-process lock as issuance and redemption.
            # Ordinary visits do not touch protection state for valid tokens.
            # No cached proof authorizes a redemption or a new token.
            if pending(fd):
                stamp = os.stat(PENDING_NAME, dir_fd=fd, follow_symlinks=False).st_mtime
                if time.time() < stamp + RETRY_SECONDS:
                    return 'retry_later'
            try:
                _, issued, expires = read_state(fd)
            except (FileNotFoundError, LegacyDiagnosticState):
                needs_proof = True
            else:
                now = int(time.time())
                if now < issued:
                    raise ValueError('Clock regression requires owner review')
                needs_proof = pending(fd) or now >= expires
            try:
                os.stat(LEGACY_NAME, dir_fd=fd, follow_symlinks=False)
            except FileNotFoundError:
                pass
            else:
                needs_proof = True
            try:
                _, owner_issued, owner_expires = read_state(fd, OWNER_NAME)
                if int(time.time()) < owner_issued:
                    raise ValueError('Owner clock regression')
                needs_proof = needs_proof or int(time.time()) >= owner_expires
            except (FileNotFoundError, LegacyOwnerState):
                needs_proof = True
            if needs_proof:
                provision_locked(fd, path, refresh_expired=True, accepted=accepted)
            enabled = os.environ.get('MESHABLE_DIAGNOSTICS_QUERY_REVIEWED')
            if enabled not in (None, '1'):
                return 'review_disabled'
            return 'ready'
    except BlockingIOError:
        return 'busy'
    except SetupBlocked as exc:
        return str(exc) if str(exc) in SETUP_MESSAGES else 'unavailable'
    except (OSError, ValueError, UnicodeError, OverflowError, KeyError, ImportError, RuntimeError, TypeError):
        return 'unavailable'

def check_dir(fd, path):
    actual = os.fstat(fd)
    current = path.stat(follow_symlinks=False)
    if (not stat.S_ISDIR(actual.st_mode) or stat.S_IMODE(actual.st_mode) != 0o700
            or actual.st_uid != os.geteuid() or path.resolve() != path
            or (actual.st_dev, actual.st_ino) != (current.st_dev, current.st_ino)):
        raise ValueError('Private diagnostics directory invalid or changed')


@contextmanager
def locked(path):
    # Nonblocking process-wide filesystem lock; no mutable lockfile to replace.
    import fcntl
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        check_dir(fd, path)
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        check_dir(fd, path)
        yield fd
    finally:
        os.close(fd)


def utc(value):
    return datetime.fromtimestamp(value, timezone.utc).isoformat(timespec='seconds')


def read_state(fd, name=NAME):
    # Open nonblocking to avoid hangs on a substituted FIFO; validate the opened inode.
    file = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
    with os.fdopen(file, 'rb') as stream:
        info = os.fstat(stream.fileno())
        if (not stat.S_ISREG(info.st_mode) or stat.S_IMODE(info.st_mode) != 0o600
                or info.st_uid != os.geteuid() or info.st_nlink != 1 or info.st_size > 512):
            raise ValueError('Private diagnostics file invalid')
        raw = stream.read(513)
    text = raw.decode('ascii')
    match = (OWNER_STATE if name == OWNER_NAME else STATE).fullmatch(text)
    if name == OWNER_NAME and not match and LEGACY_OWNER_STATE.fullmatch(text):
        raise LegacyOwnerState('Legacy query-bearing owner link')
    if name != OWNER_NAME and not match and LEGACY_DIAGNOSTIC_STATE.fullmatch(text):
        raise LegacyDiagnosticState('Legacy query-bearing diagnostic link')
    if not match:
        raise ValueError('Private diagnostics state invalid')
    token, issued, expires, label = match.groups()
    issued, expires = int(issued), int(expires)
    if expires-issued != TTL or label != utc(expires):
        raise ValueError('Private diagnostics timestamp invalid')
    return token, issued, expires


def replace(fd, path, now, name=NAME):
    token = secrets.token_hex(32)
    expires = now + TTL
    label, route = ('Meshable owner access', OWNER_PATH) if name == OWNER_NAME else ('Meshable read-only diagnostics', PATH)
    separator = '#'
    text = (f'{label}\nURL: {ORIGIN}{route}{separator}token={token}\n'
            f'Issued: {now}\nExpires: {expires}\nExpires UTC: {utc(expires)}\n')
    temp = '.access-' + secrets.token_hex(16) + '.private'
    file = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=fd)
    try:
        with os.fdopen(file, 'wb') as stream:
            stream.write(text.encode('ascii'))
            stream.flush()
            os.fsync(stream.fileno())
        check_dir(fd, path)
        os.replace(temp, name, src_dir_fd=fd, dst_dir_fd=fd)
        os.fsync(fd)
        check_dir(fd, path)
        if read_state(fd, name) != (token, now, expires):
            raise ValueError('Private diagnostics readback failed')
    finally:
        try:
            os.unlink(temp, dir_fd=fd)
        except FileNotFoundError:
            pass


def pending(fd):
    try:
        info = os.stat(PENDING_NAME, dir_fd=fd, follow_symlinks=False)
    except FileNotFoundError:
        return False
    if (not stat.S_ISREG(info.st_mode) or stat.S_IMODE(info.st_mode) != 0o600
            or info.st_uid != os.geteuid() or info.st_nlink != 1 or info.st_size != 0):
        raise ValueError('Invalid protection pending marker')
    return True


def begin_proof(fd):
    # Persist the fail-closed marker before the network probe. A crash or
    # observed denial failure must not revive a possibly exposed old token.
    previous = pending(fd)
    if not previous:
        file = os.open(PENDING_NAME, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                       0o600, dir_fd=fd)
        try:
            os.fsync(file)
        finally:
            os.close(file)
        os.fsync(fd)
    # Record attempt time under the lock, including retries. A crashed or
    # failed request retains the marker and cannot cause an unbounded probe loop.
    now = time.time()
    os.utime(PENDING_NAME, (now, now), dir_fd=fd, follow_symlinks=False)
    marker = os.open(PENDING_NAME, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
    try:
        os.fsync(marker)
    finally:
        os.close(marker)
    os.fsync(fd)
    return previous


def finish_proof(fd):
    if not pending(fd):
        raise ValueError('Missing protection pending marker')
    os.unlink(PENDING_NAME, dir_fd=fd)
    os.fsync(fd)


def provision(value, *, rotate=False, refresh_expired=False, accepted=None):
    require_accepted(accepted)
    path = private_path(value)
    # Never chmod or repair an existing path; locked() validates identity/mode.
    try:
        path.mkdir(mode=0o700, exist_ok=True)
    except OSError:
        raise SetupBlocked('storage_unavailable') from None
    with locked(path) as fd:
        return provision_locked(fd, path, rotate=rotate, refresh_expired=refresh_expired, accepted=accepted)


def provision_locked(fd, path, *, rotate=False, refresh_expired=False, accepted=None):
    require_accepted(accepted)
    recovery = begin_proof(fd)
    verify_http_denial(fd, path)
    require_accepted(accepted)
    now = int(time.time())
    try:
        read_state(fd, LEGACY_NAME)
    except LegacyDiagnosticState:
        legacy = True
    except FileNotFoundError:
        legacy = False
    else:
        legacy = True
    try:
        _, issued, expires = read_state(fd)
    except (FileNotFoundError, LegacyDiagnosticState):
        changed = True
    else:
        if now < issued:
            raise ValueError('Clock regression requires owner review')
        changed = rotate or recovery or legacy or (refresh_expired and now >= expires)
        if not changed and not refresh_expired:
            # Protection passed; an accidental CLI repeat cannot revoke an
            # otherwise valid token merely because no rotation was requested.
            finish_proof(fd)
            raise ValueError('Existing state; explicitly rotate')
    if changed or legacy:
        replace(fd, path, now)
    # Owner token has independent scope and expiry. Recovery rotates both
    # scopes; existing sessions are bound to the current owner token digest.
    try:
        _, oi, oe = read_state(fd, OWNER_NAME)
        if now < oi:
            raise ValueError('Owner clock regression')
        owner_changed = recovery or rotate or now >= oe
    except (FileNotFoundError, LegacyOwnerState):
        owner_changed = True
    if owner_changed:
        replace(fd, path, now, OWNER_NAME)
    if legacy:
        os.unlink(LEGACY_NAME, dir_fd=fd)
        os.fsync(fd)
    finish_proof(fd)
    return changed or legacy

def redeem(value, supplied, *, require_review=False, accepted=None):
    require_accepted(accepted)
    path = private_path(value)
    with locked(path) as fd:
        if require_review and not reviewed_file(fd):
            raise PermissionError('Owner hosting review required')
        if pending(fd):
            raise ValueError('Protection proof requires fresh provisioning')
        # Refuse partially migrated state, even if the new token exists.
        try:
            os.stat(LEGACY_NAME, dir_fd=fd, follow_symlinks=False)
        except FileNotFoundError:
            pass
        else:
            raise ValueError('Legacy diagnostic state requires migration')
        token, issued, expires = read_state(fd)
        now = int(time.time())
        if not (issued <= now < expires and hmac.compare_digest(token, supplied)):
            return False
        # Commit replacement before any report is generated or returned. Uncertain
        # writes fail closed; the owner can retrieve the next URL or review state.
        begin_proof(fd)
        verify_http_denial(fd, path)
        require_accepted(accepted)
        # Probe takes time; do not consume a capability that expired during it.
        now = int(time.time())
        if not issued <= now < expires:
            return False
        replace(fd, path, now)
        finish_proof(fd)
        return True


def handle(env, report, *, accepted=None):
    def result(status, obj, extra=()):
        return status, 'application/json; charset=utf-8', json.dumps(obj, sort_keys=True).encode(), list(extra)
    # Browser fragment is never sent in the request target. Legacy query
    # clients retain their explicit review requirement; no implicit bypass.
    method = env.get('REQUEST_METHOD')
    query = env.get('QUERY_STRING', '')
    if method not in ('GET', 'POST'):
        return result('405 Method Not Allowed', {'error':'get_or_post_required'}, [('Allow','GET, POST')])
    if not canonical(env):
        return result('403 Forbidden', {'error':'canonical_https_required'})
    if env.get('HTTP_SEC_PURPOSE') or env.get('HTTP_PURPOSE') or env.get('HTTP_X_MOZ'):
        return result('403 Forbidden', {'error':'prefetch_not_allowed'})
    review = os.environ.get('MESHABLE_DIAGNOSTICS_QUERY_REVIEWED')
    if os.environ.get('MESHABLE_DIAGNOSTICS_AUTO') == '0' or review not in (None, '1'):
        return result('503 Service Unavailable', {'error':'diagnostics_not_enabled', 'message':'An explicit hosting configuration disables delegated access. Check setup.', 'setup':'/admin/setup'})
    if method == 'GET' and not query:
        page = b'<!doctype html><html lang="en"><meta charset="utf-8"><title>Meshable diagnostics</title><h1>Meshable diagnostics</h1><p id="diagnostic-access-status">Opening the private diagnostic report. JavaScript is required.</p><pre id="diagnostic-access-report"></pre><p><a href="/admin/setup">Return to setup</a></p><script src="/static/diagnostic-access.js" defer></script></html>'
        return '200 OK', 'text/html; charset=utf-8', page, []
    if method == 'POST':
        if (query or env.get('HTTP_ORIGIN') != ORIGIN
                or env.get('HTTP_X_MESHABLE_ADMIN') != 'diagnostic-access-v1'
                or env.get('CONTENT_TYPE') != 'application/octet-stream'
                or env.get('CONTENT_LENGTH') != '64'):
            return result('403 Forbidden', {'error':'explicit_navigation_required'})
        try:
            supplied = env['wsgi.input'].read(64).decode('ascii')
        except (KeyError, OSError, UnicodeError):
            return result('403 Forbidden', {'error':'invalid_or_expired_access'})
        require_review = False
    else:
        if len(query) != 70 or not query.startswith('token='):
            return result('403 Forbidden', {'error':'invalid_or_expired_access'})
        supplied = query[6:]
        require_review = review is None
    if not TOKEN.fullmatch(supplied):
        return result('403 Forbidden', {'error':'invalid_or_expired_access'})
    try:
        require_accepted(accepted)
        value = str(automatic_path(env))
    except SetupBlocked as exc:
        return result('503 Service Unavailable', {'error': 'deployment_identity_mismatch' if str(exc) == 'deployment_identity_mismatch' else 'diagnostics_unavailable'})
    except (OSError, ValueError, UnicodeError, OverflowError, KeyError, ImportError, RuntimeError, TypeError):
        return result('503 Service Unavailable', {'error':'diagnostics_unavailable'})
    try:
        if not redeem(value, supplied, require_review=require_review, accepted=accepted):
            return result('403 Forbidden', {'error':'invalid_or_expired_access'})
    except SetupBlocked as exc:
        return result('503 Service Unavailable', {'error': 'deployment_identity_mismatch' if str(exc) == 'deployment_identity_mismatch' else 'diagnostics_unavailable'})
    except PermissionError:
        return result('503 Service Unavailable', {'error':'legacy_query_review_required', 'message':'Refresh setup and open the new fragment-based link from admin-access.private. No manual marker is needed for that link.', 'setup':'/admin/setup'})
    except LegacyDiagnosticState:
        return result('503 Service Unavailable', {'error':'legacy_diagnostic_link', 'message':'Refresh setup and reopen admin-access.private to obtain a replacement link.', 'setup':'/admin/setup'})
    except (FileNotFoundError, ValueError, UnicodeError, OverflowError, OSError, RuntimeError):
        return result('503 Service Unavailable', {'error':'diagnostics_unavailable'})
    try:
        return result('200 OK', report())
    except Exception:
        # Deliberately do not log or return exception text, request or credentials.
        return result('503 Service Unavailable', {'error':'report_unavailable_token_consumed'})
