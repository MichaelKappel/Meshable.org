"""Private file owner capability, distinct from the shareable diagnostic token.

One revocable session per site, bounded absolute lifetime. No new build or
release operations. Owner fragments are exchanged by a same-origin POST, not a URL query.
"""
import hashlib
import hmac
import json
import os
import secrets
import time
from app.domain import private_files
from app.interfaces import diagnostics as access

SESSION = 'owner-session.private'
COOKIE = '__Host-MeshableOwner'
TTL = access.TTL


def digest(value):
    return hashlib.sha256(value.encode('ascii')).hexdigest()


def enabled(fd):
    return (os.environ.get('MESHABLE_DIAGNOSTICS_AUTO') != '0'
            and not access.pending(fd))


def read_session(fd):
    value = json.loads(private_files.read(SESSION, 512, dir_fd=fd))
    if (not isinstance(value, dict) or set(value) != {'session', 'owner', 'build', 'issued', 'expires'}
            or any(not isinstance(value[k], str) or not access.TOKEN.fullmatch(value[k]) for k in ('session', 'owner', 'build'))
            or type(value['issued']) is not int or type(value['expires']) is not int
            or value['expires'] - value['issued'] != TTL):
        raise ValueError('Invalid session state')
    return value


def write_session(fd, path, value):
    private_files.replace(SESSION, json.dumps(value, sort_keys=True).encode('ascii'), dir_fd=fd,
                          temporary=access.TEMPORARY, still_there=lambda: access.check_dir(fd, path))
    if read_session(fd) != value:
        raise ValueError('Session readback failed')


def cookie(value='', age=0):
    return f'{COOKIE}={value}; Path=/; Secure; HttpOnly; SameSite=Lax; Max-Age={age}'


def supplied_cookie(env):
    raw = env.get('HTTP_COOKIE', '')
    if len(raw) > 8192:
        return None
    matches = [x.strip().partition('=')[2] for x in raw.split(';') if x.strip().partition('=')[0] == COOKIE]
    return matches[0] if len(matches) == 1 and access.TOKEN.fullmatch(matches[0]) else None


def valid_locked(fd, env, build):
    value = supplied_cookie(env)
    if value is None or not enabled(fd):
        return False
    state = read_session(fd)
    owner, oi, oe = access.read_state(fd, access.OWNER_NAME)
    now = int(time.time())
    return (oi <= now < oe and state['issued'] <= now < state['expires']
            and state['build'] == build and hmac.compare_digest(state['owner'], digest(owner))
            and hmac.compare_digest(state['session'], digest(value)))


def authorized(env, accepted, build):
    if not access.canonical(env) or not supplied_cookie(env) or accepted is None:
        return False
    try:
        access.require_accepted(accepted)
        path = access.automatic_path(env)
        with access.locked(path) as fd:
            return valid_locked(fd, env, build) and accepted()
    except (OSError, ValueError, UnicodeError, TypeError, KeyError, OverflowError, RuntimeError):
        return False


def handle(env, accepted, build):
    def error(status, code):
        return status, 'application/json; charset=utf-8', json.dumps({'error': code}).encode(), []
    if not access.canonical(env):
        return error('403 Forbidden', 'canonical_https_required')
    method = env.get('REQUEST_METHOD')
    if env.get('QUERY_STRING') or any(env.get(h) for h in ('HTTP_SEC_PURPOSE', 'HTTP_PURPOSE', 'HTTP_X_MOZ')):
        return error('403 Forbidden', 'explicit_navigation_required')
    if method == 'GET':
        page = b'<!doctype html><html lang="en"><meta charset="utf-8"><title>Meshable owner access</title><h1>Meshable owner access</h1><p id="owner-access-status">Opening private owner access. JavaScript is required.</p><p><a href="/admin/setup">Return to setup</a></p><script src="/static/owner-access.js" defer></script></html>'
        return '200 OK', 'text/html; charset=utf-8', page, []
    if (method != 'POST' or env.get('HTTP_ORIGIN') != access.ORIGIN
            or env.get('HTTP_X_MESHABLE_ADMIN') != 'owner-access-v1'
            or env.get('CONTENT_TYPE') != 'application/octet-stream'
            or env.get('CONTENT_LENGTH') != '64'):
        return error('403 Forbidden', 'explicit_navigation_required')
    try:
        supplied = env['wsgi.input'].read(64).decode('ascii')
    except (KeyError, OSError, UnicodeError):
        return error('403 Forbidden', 'invalid_or_expired_access')
    if not access.TOKEN.fullmatch(supplied):
        return error('403 Forbidden', 'invalid_or_expired_access')
    try:
        access.require_accepted(accepted)
        path = access.automatic_path(env)
        with access.locked(path) as fd:
            if not enabled(fd):
                return error('503 Service Unavailable', 'owner_access_unavailable')
            token, issued, expires = access.read_state(fd, access.OWNER_NAME)
            if not (issued <= int(time.time()) < expires and hmac.compare_digest(token, supplied)):
                return error('403 Forbidden', 'invalid_or_expired_access')
            access.begin_proof(fd)
            access.verify_http_denial(fd, path)
            access.require_accepted(accepted)
            now = int(time.time())
            if not issued <= now < expires:
                return error('403 Forbidden', 'invalid_or_expired_access')
            access.replace(fd, path, now, access.OWNER_NAME)
            owner, _, _ = access.read_state(fd, access.OWNER_NAME)
            session = secrets.token_hex(32)
            write_session(fd, path, {'session': digest(session), 'owner': digest(owner), 'build': build,
                                    'issued': now, 'expires': now + TTL})
            access.finish_proof(fd)
        return '303 See Other', 'text/plain; charset=utf-8', b'', [('Location', '/admin'), ('Set-Cookie', cookie(session, TTL))]
    except access.SetupBlocked as exc:
        return error('503 Service Unavailable', 'deployment_identity_mismatch' if str(exc) == 'deployment_identity_mismatch' else 'owner_access_unavailable')
    except (OSError, ValueError, UnicodeError, TypeError, KeyError, OverflowError, RuntimeError):
        return error('503 Service Unavailable', 'owner_access_unavailable')


def logout(env, accepted, build):
    if (not access.canonical(env) or env.get('REQUEST_METHOD') != 'POST'
            or env.get('HTTP_ORIGIN') != access.ORIGIN or env.get('HTTP_X_MESHABLE_ADMIN') != 'logout-v1'):
        return '403 Forbidden', 'application/json; charset=utf-8', b'{"error":"logout_not_authorized"}', []
    try:
        access.require_accepted(accepted)
        path = access.automatic_path(env)
        with access.locked(path) as fd:
            if not valid_locked(fd, env, build):
                raise ValueError('Invalid session')
            os.unlink(SESSION, dir_fd=fd); os.fsync(fd)
        return '200 OK', 'application/json; charset=utf-8', b'{"signed_out":true}', [('Set-Cookie', cookie())]
    except (OSError, ValueError, UnicodeError, TypeError, KeyError, OverflowError, RuntimeError):
        return '403 Forbidden', 'application/json; charset=utf-8', b'{"error":"logout_not_authorized"}', [('Set-Cookie', cookie())]
