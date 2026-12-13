"""Internal, local-only prerequisite supervision; no HTTP/CLI launch surface.

A process group is not a security sandbox or a proof that escaped descendants
have exited. Never use these observations to complete a ledger terminal state.
The pinned native workshop is deliberately not wired to this module yet.
"""
import os
from pathlib import Path
import selectors
import signal
import stat
import subprocess
import sys
import time

MAX_LOG_BYTES = 64 * 1024
MAX_SECONDS = 10
# No network, compiler, supplied arguments, shell, installation or device I/O.
PROBE = "import sys; sys.stdout.write('meshable-private-worker-probe-v1\\n')"


def _check_log(fd):
    meta = os.fstat(fd)
    if (not stat.S_ISREG(meta.st_mode) or meta.st_uid != os.geteuid()
            or stat.S_IMODE(meta.st_mode) != 0o600 or meta.st_nlink != 1
            or meta.st_size > MAX_LOG_BYTES):
        raise ValueError('Unsafe private log')


def _check_log_leaf(fd, directory):
    _check_log(fd)
    opened = os.fstat(fd)
    named = os.stat('preflight.log', dir_fd=directory, follow_symlinks=False)
    if (opened.st_dev, opened.st_ino) != (named.st_dev, named.st_ino):
        raise ValueError('Private log identity changed')


def _run(argv, lease, observe, *, timeout=MAX_SECONDS, limit=MAX_LOG_BYTES):
    """Trusted internal argv only. The sole product caller uses the fixed probe.

    Exclusive private log, bounded combined output, monotonic time and polling.
    No wait without a deadline. Hold the group leader unreaped until signaling
    its group to avoid signaling a reused group ID. Do not claim tree exit.
    """
    if (sys.platform != 'linux' or not 0 < timeout <= MAX_SECONDS
            or not 0 < limit <= MAX_LOG_BYTES or not Path(argv[0]).is_absolute()):
        raise ValueError('Unsupported supervisor prerequisites')
    if observe()['cancel_requested']:
        return {'state':'cancel_requested', 'bytes':0, 'leader_reaped':False,
                'process_tree_exit_verified':False}
    lease._check()
    # Never overwrite previous evidence. A failed or partial attempt needs review.
    raw = os.open('preflight.log', os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                  0o600, dir_fd=lease.fd)
    used = 0
    reason = 'failed'
    proc = None
    reaped = False
    with os.fdopen(raw, 'wb', buffering=0) as log:
        _check_log_leaf(log.fileno(), lease.fd)
        os.fsync(lease.fd)
        workspace = lease.root / 'meshable-private' / 'build-jobs'
        env = {'PATH':os.defpath, 'LANG':'C', 'LC_ALL':'C', 'HOME':str(workspace),
               'TMPDIR':str(workspace), 'PYTHONNOUSERSITE':'1', 'PYTHONDONTWRITEBYTECODE':'1'}
        try:
            if observe()['cancel_requested']:
                reason = 'cancel_requested'
            else:
                # The child holds the lease if the supervisor is abruptly killed.
                # This protects the direct child, not arbitrary descendants.
                proc = subprocess.Popen(argv, cwd=workspace, env=env, stdin=subprocess.DEVNULL,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        start_new_session=True, pass_fds=(lease.lock,))
                deadline = time.monotonic() + timeout
                with selectors.DefaultSelector() as selector:
                    selector.register(proc.stdout, selectors.EVENT_READ)
                    eof = False
                    while True:
                        if observe()['cancel_requested']:
                            reason = 'cancel_requested'; break
                        remaining = deadline - time.monotonic()
                        if remaining <= 0:
                            reason = 'timed_out'; break
                        if not eof:
                            for key, _ in selector.select(min(remaining, .05)):
                                chunk = os.read(key.fd, min(8192, limit - used + 1))
                                if not chunk:
                                    selector.unregister(key.fd); eof = True; break
                                take = chunk[:limit-used]
                                if take:
                                    if log.write(take) != len(take):
                                        raise OSError('Short log write')
                                    used += len(take)
                                if len(take) != len(chunk):
                                    reason = 'output_limit'; break
                            if reason == 'output_limit': break
                        else:
                            # waitid observes without reaping the leader.
                            info = os.waitid(os.P_PID, proc.pid, os.WEXITED | os.WNOHANG | os.WNOWAIT)
                            if info is not None:
                                reason = 'exited_zero' if info.si_code == os.CLD_EXITED and info.si_status == 0 else 'failed'
                                break
                            time.sleep(min(remaining, .05))
        finally:
            if proc is not None:
                try:
                    # Even a successful leader may have left group members.
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                finally:
                    proc.stdout.close()
                    try:
                        proc.wait(timeout=2)
                        reaped = True
                    except subprocess.TimeoutExpired:
                        reason = 'exit_unconfirmed'
            _check_log_leaf(log.fileno(), lease.fd)
            os.fsync(log.fileno())
            os.fsync(lease.fd)
    lease._check()
    # Never pass raw output, paths, PIDs or a terminal-state authorization.
    return {'state':reason, 'bytes':used, 'leader_reaped':reaped,
            'process_tree_exit_verified':False}


def run_prerequisite(lease, job_id, build_id, inventory_sha256, *, revalidate, authorized=False):
    """Fixed local probe under a claimed preflight lease; no stage transition.

    The trusted caller must independently establish authority, privacy, capacity,
    and the exact source/SDK identities before any future live work. An explicit
    flag here is necessary but not sufficient evidence of such authority.
    """
    if authorized is not True or not sys.executable:
        raise ValueError('Explicit prerequisite approval required')
    def observe():
        return lease.observe(job_id, build_id, inventory_sha256, 'preflight')
    if revalidate() != (build_id, inventory_sha256):
        raise ValueError('Source identity mismatch')
    result = _run([sys.executable, '-I', '-S', '-c', PROBE], lease, observe)
    if revalidate() != (build_id, inventory_sha256):
        raise ValueError('Source changed during prerequisite')
    if observe()['cancel_requested']:
        result['state'] = 'cancel_requested'
    return result
