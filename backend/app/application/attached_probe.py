"""Foreground, fixed harmless panel probe. No SDK, compiler or arbitrary argv.

A direct child observation is not a process-tree containment or quota proof.
The native ledger remains separate and untouched. An interrupted probe occupies
its own one-time evidence slot; no reset, retry or recovery is implicit.
"""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import selectors
import signal
import subprocess
import sys
import time

from .build_jobs import _directory, _regular

SLOT = 'attached-probe'
MARKER = b'meshable-attached-probe-v1\n'
MAX_OUTPUT = 256
WALL_SECONDS = 2
STATES = ('started', 'observed', 'failed', 'timed_out', 'output_limit', 'interrupted', 'identity_changed', 'exit_unconfirmed')
HEX = re.compile('[0-9a-f]{64}')
# No fork, network, file creation, shell, SDK or compiler. Parent-death signal
# is armed before doing work, then parent identity is checked for the setup race.
CHILD = '''import ctypes, os, resource, signal, sys
parent = int(sys.argv[1])
if ctypes.CDLL(None, use_errno=True).prctl(1, signal.SIGKILL, 0, 0, 0) != 0 or os.getppid() != parent:
    sys.exit(2)
for kind, cap in ((resource.RLIMIT_CPU, 1), (resource.RLIMIT_AS, 128*1024*1024), (resource.RLIMIT_FSIZE, 0), (resource.RLIMIT_NOFILE, 32)):
    soft, hard = resource.getrlimit(kind)
    limit = min([cap] + [v for v in (soft, hard) if v != resource.RLIM_INFINITY])
    resource.setrlimit(kind, (limit, limit))
os.nice(10)
os.write(1, b'meshable-attached-probe-v1\\n')
'''


@contextmanager
def _slot(root, create=False):
    root = Path(root)
    if not root.is_absolute() or root.resolve(strict=True) != root or sys.platform != 'linux':
        raise ValueError('Unsafe root')
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    fds = []
    try:
        r = os.open(root, flags); fds.append(r); _directory(r)
        p = os.open('meshable-private', flags, dir_fd=r); fds.append(p); _directory(p, 0o700)
        if create:
            try:
                os.mkdir(SLOT, 0o700, dir_fd=p); os.fsync(p)
            except FileExistsError:
                pass
        d = os.open(SLOT, flags, dir_fd=p); fds.append(d); _directory(d, 0o700)
        yield d
    finally:
        for fd in reversed(fds):
            os.close(fd)


def _validate(row):
    if (type(row) is not dict or set(row) != {'schema','build_id','inventory_sha256','state','elapsed_ms','direct_child_reaped'}
            or type(row['schema']) is not int or row['schema'] != 1
            or not all(isinstance(row[k], str) and HEX.fullmatch(row[k]) for k in ('build_id','inventory_sha256'))
            or row['state'] not in STATES or type(row['elapsed_ms']) is not int or not 0 <= row['elapsed_ms'] <= 10000
            or type(row['direct_child_reaped']) is not bool
            or (row['state'] == 'observed' and not row['direct_child_reaped'])
            or (row['state'] == 'started' and (row['elapsed_ms'] or row['direct_child_reaped']))):
        raise ValueError('Invalid attached probe record')
    return row


def _read(fd):
    with os.fdopen(os.open('status.json', os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd), 'rb') as f:
        _regular(f.fileno()); data = f.read(4097)
    if len(data)>4096: raise ValueError('Oversized attached probe record')
    def unique(pairs):
        out = {}
        for k,v in pairs:
            if k in out: raise ValueError('Duplicate field')
            out[k]=v
        return out
    return _validate(json.loads(data, object_pairs_hook=unique))


def _write(fd, row, *, initial=False):
    data = (json.dumps(_validate(row), sort_keys=True, separators=(',', ':'))+'\n').encode('ascii')
    # Fixed pending name is intentionally never recovered/overwritten on failure.
    name = 'status.json' if initial else 'pending.json'
    with os.fdopen(os.open(name, os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW, 0o600, dir_fd=fd), 'wb') as f:
        f.write(data); f.flush(); os.fsync(f.fileno())
    if not initial:
        os.replace(name, 'status.json', src_dir_fd=fd, dst_dir_fd=fd)
    os.fsync(fd)
    if _read(fd) != row: raise ValueError('Attached probe readback mismatch')


def _run_fixed(workspace):
    """Single foreground child in the existing session, fixed bounded output.

    No process-group signaling: never signal the panel or unrelated siblings.
    No general-purpose supervision claim; arbitrary subprocess trees prohibited.
    """
    if not sys.executable or not Path(sys.executable).is_absolute():
        raise ValueError('Missing Python executable')
    env = {'PATH':os.defpath,'LANG':'C','LC_ALL':'C','HOME':str(workspace),
           'TMPDIR':str(workspace),'PYTHONNOUSERSITE':'1','PYTHONDONTWRITEBYTECODE':'1'}
    started = time.monotonic(); deadline = started + WALL_SECONDS
    proc = None; state = 'failed'; reaped = False; output = bytearray()
    try:
        proc = subprocess.Popen([sys.executable,'-I','-S','-B','-c',CHILD,str(os.getpid())],
                                cwd=workspace,env=env,stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                                start_new_session=False,close_fds=True)
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout,selectors.EVENT_READ)
            while True:
                remaining = deadline-time.monotonic()
                if remaining <= 0: state='timed_out'; break
                if not selector.select(remaining): state='timed_out'; break
                chunk=os.read(proc.stdout.fileno(),min(128,MAX_OUTPUT-len(output)+1))
                if not chunk:
                    try:
                        rc=proc.wait(timeout=max(0,deadline-time.monotonic())); reaped=True
                        state='observed' if rc==0 and output==MARKER else 'failed'
                    except subprocess.TimeoutExpired: state='timed_out'
                    break
                output.extend(chunk)
                if len(output)>MAX_OUTPUT: state='output_limit'; break
    except (KeyboardInterrupt, InterruptedError):
        state='interrupted'
    except (OSError, ValueError):
        state='failed'
    finally:
        if proc is not None:
            if not reaped:
                try: proc.kill()
                except ProcessLookupError: pass
                try: proc.wait(timeout=1); reaped=True
                except subprocess.TimeoutExpired: state='exit_unconfirmed'
            proc.stdout.close()
    return state, min(10000,int((time.monotonic()-started)*1000)), reaped


def run(root, identity):
    """Owner CLI only; fixed probe, explicit one-time receipt, no native job."""
    if os.geteuid()==0 or sys.platform!='linux': raise ValueError('Unprivileged Linux required')
    return _run_in_slot(root, identity)


def _run_in_slot(root, identity):
    import fcntl
    root=Path(root); build, inventory=identity()
    row=_validate(dict(schema=1,build_id=build,inventory_sha256=inventory,state='started',elapsed_ms=0,direct_child_reaped=False))
    with _slot(root,create=True) as fd:
        fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
        def check_slot():
            with _slot(root) as current:
                a,b=os.fstat(fd),os.fstat(current)
                if (a.st_dev,a.st_ino)!=(b.st_dev,b.st_ino): raise ValueError('Probe slot replaced')
        check_slot()
        if os.listdir(fd): raise FileExistsError('Probe slot occupied; no replay')
        _write(fd,row,initial=True)
        state,elapsed,reaped=_run_fixed(root/'meshable-private'/SLOT)
        try:
            if identity()!=(build,inventory): state='identity_changed'
        except Exception: state='identity_changed'
        check_slot()
        if _read(fd)!=row: raise ValueError('Probe record changed')
        row.update(state=state,elapsed_ms=elapsed,direct_child_reaped=reaped)
        _write(fd,row)
    return status(root,build)


def status(root, build_id):
    """No creation or execution. Only redacted bounded status, no raw paths."""
    base={'build_authorized':False,'process_tree_exit_verified':False,'aggregate_resource_limits_verified':False}
    try:
        with _slot(root) as fd: row=_read(fd)
        if row['build_id']!=build_id: return dict(base,state='source_mismatch')
        return dict(base,state=row['state'],elapsed_ms=row['elapsed_ms'],direct_child_reaped=row['direct_child_reaped'])
    except FileNotFoundError: return dict(base,state='not_initialized')
    except (OSError,ValueError,TypeError,KeyError,RecursionError): return dict(base,state='unavailable')
