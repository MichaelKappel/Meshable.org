"""Private candidate intake. No release promotion or serial transport."""
import base64
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import secrets
import tempfile
import fcntl
import stat
import time
import subprocess
import sys
from zipfile import ZipFile, ZIP_STORED
from app.domain.flash_validation import LIMIT, unpack_candidate
from app.domain.candidate_review import bounded_file, inspect_bundle, verify_review, key_bytes, MAX_BUNDLE, MAX_REVIEW

MAX_UPLOAD = LIMIT+65540
ITERATIONS = 600000
MAX_CANDIDATES = 8
ID = re.compile(r'[a-f0-9]{32}')
APP_ROOT = Path(__file__).resolve().parents[2]


def verifier(value, salt):
    return hashlib.pbkdf2_hmac('sha256',value.encode('ascii'),salt,ITERATIONS).hex()


PRIVATE_DIRECTORY = 'meshable-private'


def candidate_root():
    from app.interfaces.diagnostics import site_root
    return site_root()


def configured_dir(*, create=False):
    """Only the fixed site-root private directory; never follow a legacy external path."""
    try:
        root = candidate_root()
        p = root / PRIVATE_DIRECTORY
        value = os.environ.get('MESHABLE_ADMIN_DIR')
        if value is not None and value != str(p):
            return None
        if (os.name != 'posix' or root.resolve(strict=True) != root
                or root.stat().st_uid != os.geteuid() or root.stat().st_mode & 0o022
                or p.resolve() != p):
            return None
        if create:
            p.mkdir(mode=0o700, exist_ok=True)
        if not p.is_dir() or p.stat().st_uid != os.geteuid() or p.stat().st_mode & 0o777 != 0o700:
            return None
        return p
    except (OSError, ValueError, RuntimeError):
        return None


def candidate_protection(base):
    """Fresh harmless public control and private ordinary-file GET/HEAD denial.

    No candidate data is sent, no redirect is accepted, no cached proof authorizes use.
    """
    from app.interfaces import diagnostics
    try:
        if base is None or configured_dir() != base:
            return False
        root = candidate_root()
        with diagnostics.locked(base) as fd:
            rootfd = os.open(root, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
            created = []
            try:
                name = 'meshable-probe-' + secrets.token_hex(16) + '.txt'
                marker = ('Meshable harmless candidate protection fixture ' + name).encode('ascii')
                for parent in (rootfd, fd):
                    diagnostics.fixture(parent, name, marker)
                    created.append(parent)
                if diagnostics.probe_http('/' + name) != (200, marker):
                    return False
                for method in ('GET', 'HEAD'):
                    status, body = diagnostics.probe_http('/' + PRIVATE_DIRECTORY + '/' + name, method=method)
                    if status != 403 or marker in body or len(body) > 4096 or (method == 'HEAD' and body):
                        return False
                diagnostics.check_dir(fd, base)
                return configured_dir() == base
            finally:
                try:
                    for parent in created:
                        os.unlink(name, dir_fd=parent)
                finally:
                    os.close(rootfd)
    except (OSError, ValueError, RuntimeError, diagnostics.http.client.HTTPException):
        return False


def config(path):
    file = path/'admin.json'
    if not file.is_file() or file.is_symlink() or file.stat().st_size>4096 or (os.name=='posix' and file.stat().st_mode & 0o077):
        raise ValueError('Invalid admin configuration')
    obj=json.loads(file.read_text())
    if not isinstance(obj,dict) or set(obj)!={'schema','salt','verifier'} or type(obj['schema']) is not int or obj['schema']!=1 or not re.fullmatch('[a-f0-9]{32}',obj['salt']) or not re.fullmatch('[a-f0-9]{64}',obj['verifier']):
        raise ValueError('Invalid admin configuration')
    return obj


def owner_configured():
    """Public setup reports only a boolean; never expose filesystem details."""
    try:
        base = configured_dir()
        return base is not None and bool(config(base))
    except (OSError, ValueError, TypeError, KeyError):
        return False


def authorized(env, obj):
    raw=env.get('HTTP_AUTHORIZATION','')
    if len(raw)>512 or not raw.startswith('Basic '):
        return False
    try:
        user, sep, value=base64.b64decode(raw[6:],validate=True).decode('ascii').partition(':')
        return user=='admin' and sep==':' and 32<=len(value)<=128 and hmac.compare_digest(verifier(value,bytes.fromhex(obj['salt'])),obj['verifier'])
    except (ValueError, UnicodeError):
        return False


def secure(env):
    if env.get('wsgi.url_scheme')=='https':
        return True
    host=env.get('HTTP_HOST','')
    return env.get('meshable.local_development') is True and env.get('REMOTE_ADDR') in ('127.0.0.1','::1') and re.fullmatch(r'(localhost|127\.0\.0\.1|\[::1\])(:\d+)?',host,re.I) is not None


def receive_bytes(env, limit, operation):
    expected=env.get('wsgi.url_scheme','')+'://'+env.get('HTTP_HOST','')
    if env.get('HTTP_ORIGIN')!=expected or env.get('HTTP_X_MESHABLE_ADMIN')!=operation or env.get('CONTENT_TYPE')!='application/octet-stream':
        raise PermissionError('Same-origin upload required')
    length=int(env.get('CONTENT_LENGTH','0'))
    if not 0<length<=limit:
        raise ValueError('Upload exceeds limit or missing length')
    raw=env['wsgi.input'].read(length)
    if len(raw)!=length:
        raise ValueError('Incomplete upload')
    return raw


def receive(env):
    return unpack_candidate(receive_bytes(env, MAX_UPLOAD, 'candidate-v1'))


def store_bundle(base, raw):
    # Revalidate the exact bytes that will be persisted; never rezip an imported bundle.
    details = inspect_bundle(raw)
    lock=base/'.upload-lock'
    try:
        lock.mkdir(mode=0o700)
    except FileExistsError:
        raise ValueError('Upload in progress or interrupted; operator review required')
    try:
        if len(list(base.glob('candidate-*.zip')))>=MAX_CANDIDATES:
            raise ValueError('Candidate storage full; remove old candidates privately')
        name='candidate-'+secrets.token_hex(16)+'.zip'
        fd,tmp=tempfile.mkstemp(prefix='.candidate-',dir=base)
        try:
            with os.fdopen(fd,'wb') as stream:
                stream.write(raw)
                stream.flush()
                os.fsync(stream.fileno())
            os.link(tmp,base/name)  # never overwrite an existing candidate
        finally:
            os.unlink(tmp)
        return name,details['sha256']
    finally:
        lock.rmdir()


def store(base, plan, files):
    from io import BytesIO
    stream=BytesIO()
    with ZipFile(stream,'w',ZIP_STORED) as z:
        z.writestr('flash-plan.json',json.dumps(plan,indent=2,sort_keys=True)+'\n')
        for fname,data in files.items(): z.writestr(fname,data)
    return store_bundle(base,stream.getvalue())[0]


def list_candidates(base):
    return sorted(p.name for p in base.glob('candidate-*.zip') if p.is_file() and not p.is_symlink() and ID.fullmatch(p.name[10:-4]))



def candidate_details(base, name):
    if name not in list_candidates(base):
        raise FileNotFoundError('Unknown candidate')
    raw=bounded_file(base/name,MAX_BUNDLE)
    details=inspect_bundle(raw)
    key=base/'review-public.der'
    review=base/(name+'.review.json')
    details['review_status']='unsigned'
    details['review_key_sha256']=None
    if key.exists() or key.is_symlink():
        try:
            details['review_key_sha256']=hashlib.sha256(key_bytes(key)).hexdigest()
            if review.exists() or review.is_symlink():
                details['review_key_sha256']=verify_review(bounded_file(review,MAX_REVIEW),details,key)
                details['review_status']='signature_valid'
        except (ValueError,OSError,TypeError,RecursionError):
            details['review_status']='invalid_or_unavailable'
    elif review.exists() or review.is_symlink():
        details['review_status']='invalid_or_unavailable'
    details['flashing_enabled']=False
    return raw,details


def store_review(base,name,raw):
    _,details=candidate_details(base,name)
    fingerprint=verify_review(raw,details,base/'review-public.der')
    # Create exactly once; never replace evidence, even if later found invalid.
    fd,tmp=tempfile.mkstemp(prefix='.review-',dir=base)
    try:
        with os.fdopen(fd,'wb') as stream:
            stream.write(raw)
            stream.flush()
            os.fsync(stream.fileno())
        os.link(tmp,base/(name+'.review.json'))
    finally:
        os.unlink(tmp)
    return fingerprint

def _web_marker(path, build_id, *, create=False):
    """Small immutable identity-bound timestamp; never read compiler output."""
    if create:
        fd,tmp=tempfile.mkstemp(prefix='.web-clock-',dir=path.parent)
        try:
            with os.fdopen(fd,'wb') as stream:
                stream.write(build_id.encode('ascii'));stream.flush();os.fsync(stream.fileno())
            os.link(tmp,path)
        finally: os.unlink(tmp)
        return
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
    with os.fdopen(fd,'rb') as stream:
        info=os.fstat(stream.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid!=os.geteuid()
                or stat.S_IMODE(info.st_mode)!=0o600 or info.st_nlink!=1
                or info.st_size!=64 or stream.read(65)!=build_id.encode('ascii')):
            raise ValueError('Invalid web build marker')
        return int(info.st_mtime*1000)


def _lock_held(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:
        try: fcntl.flock(fd,fcntl.LOCK_SH|fcntl.LOCK_NB); return False
        except BlockingIOError: return True
    finally: os.close(fd)


def public_firmware_status(*, build_id, offer, deck=False):
    """Read-only shared clock for this deployment; no private paths/logs."""
    from app.application.hosted_native_status import (deployed_revision, safe_dir, read_record, BUILD_STAGES,
                                                      revision_build_status, revision_records, builder_setup_state,
                                                      stage_diagnosis, PUBLIC_BUILD_FAILURES)
    from app.deployment import read_expected
    answer={'state':'not_ready','version':None,'started_at_ms':None,'ended_at_ms':None}
    def result(state, start=None, end=None, reason=None):
        return dict(answer,state=state,started_at_ms=start,ended_at_ms=end,reason=reason,server_time_ms=int(time.time()*1000))
    try:
        root=candidate_root()
        expected=read_expected(root/'backend')
        revision=deployed_revision(expected,build_id)
        if deck and revision: revision="deck-"+revision
        if not revision: return result('not_ready')
        answer['version']=expected['project_version']
        # Path-free reason so the installer can say what the host still needs.
        setup_state=builder_setup_state(root)
        if setup_state: return result('not_ready',reason=setup_state)
        private=configured_dir()
        if private is None: return result('not_ready',reason='private_storage_unavailable')
        base=safe_dir(private/'hosted-native')
        slot=base/('build-'+revision); claim=base/('web-build-'+revision)
        if os.path.lexists(base.parent/'update-transaction'): return result('not_ready')
        start=None; web_active=False; web_end=None; web_state=None
        if os.path.lexists(claim):
            safe_dir(claim)
            web_active=_lock_held(claim)
            try: start=_web_marker(claim/'started',build_id)
            except FileNotFoundError: pass
            for name in ('failed','completed'):
                if os.path.lexists(claim/name):
                    if web_end is not None: raise ValueError('Conflicting web build outcome')
                    web_end=_web_marker(claim/name,build_id);web_state=name
        if os.path.lexists(slot):
            safe_dir(slot)
            records=revision_records(base)
            marker=records/(revision+'-stage-started.json')
            try:
                row=read_record(marker)
                if row['identity'][0]!=build_id or row.get('stage')!='started':
                    return result('not_ready')
                if start is None: start=int(marker.stat().st_mtime*1000)
            except FileNotFoundError: pass
            terminal=[name for name in ('failure.json','result.json') if os.path.lexists(slot/name)]
            if len(terminal)>1: return result('not_ready')
            if terminal:
                path=slot/terminal[0];row=read_record(path)
                if row['identity'][0]!=build_id: return result('not_ready')
                end=int(path.stat().st_mtime*1000)
                if terminal[0]=='failure.json':
                    reason=None
                    if row.get('stage') in BUILD_STAGES:
                        answer['stage']=row['stage']
                        try: reason=(stage_diagnosis(slot,row['stage']) or {}).get('reason')
                        except (OSError,ValueError): reason=None
                    return result('failed' if row.get('state')=='failed' else 'interrupted',start,end,
                                  reason if reason in PUBLIC_BUILD_FAILURES else None)
                if row.get('state')!='candidate-review-pending': return result('not_ready')
                if offer(): return result('available',start,end)
                reason='runtime_not_eligible' if not row.get('experimental_release') else 'release_verification_failed'
                return result('built_not_installable',start,end,reason)
            if start is not None and (_lock_held(base) or web_active):
                progress=revision_build_status(base,build_id,active=True,revision=revision)
                if progress.get('stage') in BUILD_STAGES:
                    answer['stage']=progress['stage']
                return result('in_progress',start)
            return result('interrupted',start,web_end)
        if web_end is not None:
            if web_state=='completed' and offer(): return result('available',start,web_end)
            return result('built_not_installable' if web_state=='completed' else 'failed',start,web_end,
                          'no_verified_candidate' if web_state=='completed' else None)
        if web_active and start is not None: return result('in_progress',start)
        if os.path.lexists(claim): return result('interrupted',start)
        if _lock_held(base): return result('not_ready')
        return result('not_started')
    except (OSError,ValueError,TypeError,KeyError,RuntimeError,OverflowError):
        return result('not_ready')


def public_firmware_request(env, *, build_accepted, build_id, offer, deck=False):
    """One fixed, synchronous missing-version build; no credentials or user inputs.

    The public request can only claim the exact currently deployed source.
    Private setup, existing executor lock and append-only build evidence remain
    authoritative; no public candidate access, SDK installation or replay.
    """
    def result(status,state):
        return status,'application/json; charset=utf-8',json.dumps({'state':state}).encode(),[('Cache-Control','no-store')]
    if env.get('REQUEST_METHOD')!='POST':
        return result('405 Method Not Allowed','post_required')
    from app.interfaces.diagnostics import canonical
    if (not canonical(env) or env.get('HTTP_ORIGIN')!='https://meshable.org'
            or env.get('HTTP_X_MESHABLE_BUILD')!='current-v1'
            or env.get('CONTENT_TYPE')!='application/octet-stream'
            or env.get('CONTENT_LENGTH')!='7'):
        return result('403 Forbidden','same_origin_required')
    if env['wsgi.input'].read(7)!=b'current':
        return result('400 Bad Request','invalid_request')
    try:
        from app.application.hosted_native_status import console_report, deployed_revision, safe_dir
        from app.deployment import read_expected
        root=candidate_root()
        expected=read_expected(root/'backend')
        revision=deployed_revision(expected,build_id)
        if deck and revision: revision="deck-"+revision
        private=configured_dir()
        if not revision or private is None:
            return result('200 OK','not_ready')
        base=safe_dir(private/'hosted-native')
        slot=base/('build-'+revision)
        claim=base/('web-build-'+revision)
        if os.path.lexists(base.parent/'update-transaction'):
            return result('200 OK','not_ready')
        if os.path.lexists(slot):
            return result('200 OK','available' if offer() else 'recorded')
        if os.path.lexists(claim):
            return result('200 OK','requested')
        if not build_accepted():
            return result('503 Service Unavailable','deployment_not_ready')
        report=console_report(root,build_id,deck=True) if deck else console_report(root,build_id)
        if (report.get('current_build',{}).get('state')!='not_started'
                or report.get('operation_lock')!='free_at_observation'
                or report.get('source_update',{}).get('state')!='not_observed'
                or report.get('next_entry')!='run_firmware_build.py'):
            return result('200 OK','not_ready')
        if read_expected(root/'backend')!=expected or not build_accepted():
            return result('503 Service Unavailable','deployment_not_ready')
        # Atomic one-use claim across all browsers/workers, even if hosting
        # disconnects before the executor creates its own slot.
        try: claim.mkdir(mode=0o700)
        except FileExistsError: return result('200 OK','requested')
        fd=os.open(claim,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            _web_marker(claim/'started',build_id,create=True)
            if os.path.lexists(slot) or os.path.lexists(base.parent/'update-transaction'):
                _web_marker(claim/'failed',build_id,create=True)
                return result('200 OK','requested')
            # Attached foreground child: no thread, queue, shell, daemon or
            # nested WSGI call. The child rechecks all build/SDK/privacy gates.
            try:
                code=subprocess.run([sys.executable,'-B',str(root/'backend'/'run_hosted_native.py'),
                                     'build-'+revision],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode
            except OSError:
                _web_marker(claim/'failed',build_id,create=True)
                raise
            _web_marker(claim/('completed' if code==0 else 'failed'),build_id,create=True)
            if offer():
                return result('200 OK','available')
            return result('200 OK','recorded' if code==0 else 'not_completed')
        finally: os.close(fd)
    except (OSError,ValueError,TypeError,KeyError,RuntimeError):
        return result('503 Service Unavailable','not_ready')


def handle(env, page, report=None, *, setup_page=None, build_accepted=None, build_id=None):
    """Return status, media type, body, additional headers; no public write routes."""
    def result(status, obj, headers=()):
        return status,'application/json; charset=utf-8',json.dumps(obj).encode(),list(headers)
    def unconfigured():
        if (setup_page is not None and env.get('PATH_INFO') == '/admin'
                and env.get('REQUEST_METHOD') in ('GET','HEAD') and secure(env)):
            html, state = setup_page()
            # No candidate controls, candidate configuration details, or owner authority.
            return '200 OK', 'text/html; charset=utf-8', html.encode(), [('X-Meshable-Diagnostics-Setup', state)]
        return result('503 Service Unavailable',{'error':'admin_not_configured'})
    from app.interfaces import owner_access
    if not secure(env):
        return result('403 Forbidden',{'error':'https_required'})
    base = None
    obj = None
    try:
        base = configured_dir()
        if base is not None:
            try:
                obj = config(base)  # Existing explicitly configured legacy access only.
            except (OSError,ValueError,TypeError,KeyError):
                pass
    except (OSError,ValueError,TypeError,KeyError):
        pass
    session = owner_access.authorized(env, build_accepted, build_id)
    if not session:
        if obj is None:
            return unconfigured()
        if not authorized(env,obj):
            return result('401 Unauthorized',{'error':'authentication_required'},[('WWW-Authenticate','Basic realm="Meshable private admin", charset="UTF-8"')])
    path, method=env.get('PATH_INFO'),env.get('REQUEST_METHOD')
    try:
        if path=='/admin' and method in ('GET','HEAD'):
            return '200 OK','text/html; charset=utf-8',page.replace('<!-- CANDIDATE_BEGIN -->', '<div id="candidate-controls">' if base is not None else '<div id="candidate-controls" hidden>').replace('<!-- CANDIDATE_END -->', '</div>').replace('<!-- OWNER_SESSION_CONTROL -->', '<button id="owner-logout" type="button">Sign out</button>' if session else '<p>Legacy configured authentication.</p>').replace('<!-- CANDIDATE_STORAGE_STATE -->', 'Root-local candidate directory configured. Fresh external protection checks are required for candidate operations.' if base is not None else 'Private build storage is not ready. Run backend/run_sdk_setup.py once in the hosting panel (Execute python script); it creates the protected meshable-private/ directory inside this project root and installs the build tools. Remove any obsolete MESHABLE_ADMIN_DIR override; never use an external directory.').encode(),[]
        if path=='/admin/api/diagnostics' and method=='GET' and report is not None:
            try:
                return result('200 OK', report())
            except Exception:
                return result('503 Service Unavailable', {'error':'report_unavailable'})
        if path in ('/admin/api/hosted-native-status','/admin/api/hosted-native-report') and method in ('GET','HEAD'):
            if not session:
                return result('403 Forbidden',{'error':'owner_session_required'})
            if build_accepted is None or not build_accepted():
                return result('503 Service Unavailable',{'error':'deployment_not_accepted'})
            from app.application.hosted_native_status import console_report
            report=console_report(candidate_root(),build_id) if base is not None else {'setup':{'state':'unavailable'},'build':{'state':'unavailable'}}
            return result('200 OK',dict(report,flashing_enabled=False,build_authorized=False),
                          [('Cache-Control','no-store'),('Content-Disposition','attachment; filename=meshable-build-report.json')] if path.endswith('-report') else [('Cache-Control','no-store')])
        if path=='/admin/api/build-host' and method=='POST':
            if receive_bytes(env, 5, 'build-host-v1') != b'check':
                raise ValueError('Unexpected probe request')
            if build_accepted is None or not build_accepted():
                return result('503 Service Unavailable', {'error':'deployment_not_accepted'})
            from app.application.build_host_report import owner_probe
            if session:
                from app.interfaces import diagnostics
                base = configured_dir(create=True)
                probe = owner_probe(candidate_root(), base, site_private=diagnostics.automatic_path(env),
                                    candidate_protected=candidate_protection(base), verify_tools=True)
                from app.application.build_jobs import status as job_status
                probe['private_job_ledger'] = (job_status(candidate_root(), build_id)
                    if probe.get('candidate_http_denial_verified') and probe.get('temporary_write_readback') == 'observed'
                    else {'state': 'protection_unverified'})
                from app.application.attached_probe import status as attached_status
                probe['attached_panel_probe'] = (attached_status(candidate_root(), build_id)
                    if probe.get('candidate_http_denial_verified') and probe.get('temporary_write_readback') == 'observed'
                    else {'state': 'protection_unverified'})
                if not build_accepted():
                    return result('503 Service Unavailable', {'error':'deployment_not_accepted'})
                probe['deployment_build_id'] = build_id
                return result('200 OK', probe)
            return result('200 OK', owner_probe(candidate_root(), base, candidate_protected=candidate_protection(base)))
        if base is None:
            return result('503 Service Unavailable', {'error':'candidate_storage_not_configured'})
        if (path.startswith('/admin/api/candidate') or path == '/admin/api/bundles' or path.startswith('/admin/download/')) and (build_accepted is None or not build_accepted() or not candidate_protection(base)):
            return result('503 Service Unavailable',{'error':'candidate_http_denial_unverified'})
        if path=='/admin/api/candidates' and method in ('GET','HEAD'):
            return result('200 OK',{'candidates':list_candidates(base),'flashing_enabled':False})
        if (path.startswith('/admin/api/candidate') or path == '/admin/api/bundles' or path.startswith('/admin/download/')) and (build_accepted is None or not build_accepted() or not candidate_protection(base)):
            return result('503 Service Unavailable',{'error':'candidate_http_denial_unverified'})
        if path=='/admin/api/candidates' and method=='POST':
            plan, files=receive(env)
            name=store(base,plan,files)
            return result('201 Created',{'candidate':name,'flashing_enabled':False})
        if path=='/admin/api/bundles' and method=='POST':
            raw=receive_bytes(env,MAX_BUNDLE,'bundle-v1')
            name,digest=store_bundle(base,raw)
            return result('201 Created',{'candidate':name,'sha256':digest,'flashing_enabled':False})
        if path.startswith('/admin/api/candidate/'):
            name=path.removeprefix('/admin/api/candidate/')
            if method in ('GET','HEAD'):
                _,details=candidate_details(base,name)
                return result('200 OK',details)
            if method=='POST':
                raw=receive_bytes(env,MAX_REVIEW,'review-v1')
                key=store_review(base,name,raw)
                return result('201 Created',{'review_key_sha256':key,'flashing_enabled':False})
        if path.startswith('/admin/download/') and method in ('GET','HEAD'):
            name=path.removeprefix('/admin/download/')
            raw,_=candidate_details(base,name)
            return '200 OK','application/zip',raw,[('Content-Disposition',f'attachment; filename="{name}"')]
        return result('404 Not Found',{'error':'not_found'})
    except FileNotFoundError:
        return result('404 Not Found',{'error':'not_found_or_review_key_missing'})
    except FileExistsError:
        return result('409 Conflict',{'error':'review_already_exists'})
    except PermissionError:
        return result('403 Forbidden',{'error':'upload_not_authorized'})
    except (ValueError,TypeError,KeyError,UnicodeError,OverflowError,RecursionError):
        return result('400 Bad Request',{'error':'candidate_invalid_or_storage_full'})
    except OSError:
        return result('503 Service Unavailable',{'error':'private_storage_unavailable'})
