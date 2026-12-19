"""Root-local single-job ledger; no process, SDK, network or web mutation API.

The future authorized controller must establish source/SDK/permission evidence.
This module persists state, not authority or proof of process termination.
"""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import secrets
import stat
import time

PIN = '880a203ae603d08a94d06aa01e0d6761958e5e9e'
MAX_STATE = 4096
ACTIVE = ('claimed', 'preflight', 'compiling-first', 'compiling-second', 'comparing')
NEXT = dict(zip(ACTIVE, ACTIVE[1:] + ('candidate-review-pending',)))
STATES = ('queued',) + ACTIVE + ('candidate-review-pending', 'failed', 'cancelled', 'interrupted')
HEX = re.compile(r'[0-9a-f]{64}')
JOB_ID = re.compile(r'[0-9a-f]{32}')
# State critical sections are one read, write and fsync. Wait this long for
# another one to finish (a cancel request racing an observation) before
# failing; never block indefinitely.
STATE_LOCK_WAIT = 2.0
FIELDS = {'schema', 'job_id', 'source_build_id', 'sdk_commit', 'policy_revision',
          'stage', 'revision', 'cancel_requested', 'source_inventory_sha256'}


def validate(row):
    if (type(row) is not dict or set(row) != FIELDS or type(row['schema']) is not int
            or row['schema'] != 1 or type(row['policy_revision']) is not int
            or row['policy_revision'] != 1 or row['sdk_commit'] != PIN
            or not isinstance(row['job_id'], str) or not JOB_ID.fullmatch(row['job_id'])
            or not isinstance(row['source_build_id'], str) or not HEX.fullmatch(row['source_build_id'])
            or not isinstance(row['source_inventory_sha256'], str) or not HEX.fullmatch(row['source_inventory_sha256'])
            or row['stage'] not in STATES or type(row['revision']) is not int
            or not 0 <= row['revision'] <= 100 or type(row['cancel_requested']) is not bool
            or (row['stage'] == 'cancelled' and not row['cancel_requested'])
            or (row['stage'] == 'candidate-review-pending' and row['cancel_requested'])):
        raise ValueError('Invalid job ledger')
    return row


def _directory(fd, mode=None):
    m = os.fstat(fd)
    if (not stat.S_ISDIR(m.st_mode) or m.st_uid != os.geteuid()
            or (stat.S_IMODE(m.st_mode) != mode if mode is not None else bool(m.st_mode & 0o022))):
        raise ValueError('Unsafe job directory')
    return m


def _regular(fd):
    m = os.fstat(fd)
    if (not stat.S_ISREG(m.st_mode) or m.st_uid != os.geteuid()
            or stat.S_IMODE(m.st_mode) != 0o600 or m.st_nlink != 1 or m.st_size > MAX_STATE):
        raise ValueError('Unsafe job file')
    return m


@contextmanager
def _open_store(root, *, create=False):
    root = Path(root)
    if not root.is_absolute() or root.resolve(strict=True) != root or os.name != 'posix':
        raise ValueError('Unsafe root')
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    fds = []
    try:
        r = os.open(root, flags); fds.append(r); _directory(r)
        p = os.open('meshable-private', flags, dir_fd=r); fds.append(p); _directory(p, 0o700)
        if create:
            try:
                os.mkdir('build-jobs', mode=0o700, dir_fd=p)
                os.fsync(p)
            except FileExistsError:
                pass
        d = os.open('build-jobs', flags, dir_fd=p); fds.append(d); _directory(d, 0o700)
        yield d
    finally:
        for fd in reversed(fds):
            os.close(fd)


def _read(fd):
    try:
        raw = os.open('state.json', os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
    except FileNotFoundError:
        return None
    with os.fdopen(raw, 'rb') as f:
        _regular(f.fileno())
        data = f.read(MAX_STATE + 1)
    if len(data) > MAX_STATE:
        raise ValueError('Job ledger too large')
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError('Duplicate field')
            result[key] = value
        return result
    return validate(json.loads(data, object_pairs_hook=unique))


def _write(fd, row):
    validate(row)
    data = (json.dumps(row, sort_keys=True, separators=(',', ':')) + '\n').encode('ascii')
    name = '.state-' + secrets.token_hex(16)
    raw = os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=fd)
    try:
        with os.fdopen(raw, 'wb') as f:
            f.write(data); f.flush(); os.fsync(f.fileno())
        os.replace(name, 'state.json', src_dir_fd=fd, dst_dir_fd=fd)
        os.fsync(fd)
        if _read(fd) != row:
            raise ValueError('Job readback mismatch')
    finally:
        try:
            os.unlink(name, dir_fd=fd)
        except FileNotFoundError:
            pass
    return row.copy()


@contextmanager
def _state_lock(fd):
    import fcntl
    deadline = time.monotonic() + STATE_LOCK_WAIT
    while True:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            break
        except BlockingIOError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(.005)
    try:
        yield
    finally:
        fcntl.flock(fd, fcntl.LOCK_UN)


def _match(row, job_id):
    if row is None or row['job_id'] != job_id:
        raise ValueError('Job identity mismatch')
    return row


def _change(fd, row, **changes):
    return _write(fd, dict(row, revision=row['revision'] + 1, **changes))


def prepare(root, source_build_id, source_inventory_sha256):
    """Internal single-slot creation; caller must establish explicit approval.

    No live caller exists. Existing records (including terminal) are not recycled.
    """
    row = validate(dict(schema=1, job_id=secrets.token_hex(16), source_build_id=source_build_id,
                        sdk_commit=PIN, source_inventory_sha256=source_inventory_sha256, policy_revision=1, stage='queued', revision=0,
                        cancel_requested=False))
    with _open_store(root, create=True) as fd, _state_lock(fd):
        if _read(fd) is not None:
            raise FileExistsError('Job slot occupied')
        return _write(fd, row)


def request_cancel(root, job_id):
    """Durable cancellation request; active execution is NOT declared stopped."""
    with _open_store(root) as fd, _state_lock(fd):
        row = _match(_read(fd), job_id)
        if row['stage'] not in ('queued',) + ACTIVE:
            raise ValueError('Job is terminal')
        if row['cancel_requested']:
            return row.copy()
        return _change(fd, row, cancel_requested=True,
                       stage='cancelled' if row['stage'] == 'queued' else row['stage'])


class _Lease:
    def __init__(self, root, fd, lock):
        self.root, self.fd, self.lock = root, fd, lock
        self.claimed = None

    def _check(self):
        if self.fd is None:
            raise ValueError('Lease closed')
        with _open_store(self.root) as current:
            a, b = os.fstat(self.fd), os.fstat(current)
            if (a.st_dev, a.st_ino) != (b.st_dev, b.st_ino):
                raise ValueError('Job directory replaced')
        a = _regular(self.lock)
        b = os.stat('worker.lock', dir_fd=self.fd, follow_symlinks=False)
        if (a.st_dev, a.st_ino) != (b.st_dev, b.st_ino):
            raise ValueError('Worker lease replaced')

    def claim(self, job_id, source_build_id, source_inventory_sha256):
        self._check()
        with _state_lock(self.fd):
            row = _match(_read(self.fd), job_id)
            if row['stage'] != 'queued' or row['source_build_id'] != source_build_id or row['source_inventory_sha256'] != source_inventory_sha256 or row['cancel_requested']:
                raise ValueError('Job is not claimable')
            self._check()
            result = _change(self.fd, row, stage='claimed')
            self.claimed = job_id
            return result

    def observe(self, job_id, source_build_id, source_inventory_sha256, expected):
        """Read exact active state under the existing lifetime lease."""
        self._check()
        with _state_lock(self.fd):
            row = _match(_read(self.fd), job_id)
            if (self.claimed != job_id or row['source_build_id'] != source_build_id
                    or row['source_inventory_sha256'] != source_inventory_sha256
                    or row['stage'] != expected or expected not in ACTIVE):
                raise ValueError('Job observation mismatch')
            self._check()
            return row.copy()

    def advance(self, job_id, source_build_id, source_inventory_sha256, expected, target):
        self._check()
        with _state_lock(self.fd):
            row = _match(_read(self.fd), job_id)
            if (self.claimed != job_id or row['source_build_id'] != source_build_id or row['source_inventory_sha256'] != source_inventory_sha256 or row['stage'] != expected
                    or NEXT.get(expected) != target or row['cancel_requested']):
                raise ValueError('Job cannot advance')
            self._check()
            return _change(self.fd, row, stage=target)

    def stop(self, job_id, *, cancelled=False, process_tree_exited=False):
        """The future supervisor must independently establish process-tree exit."""
        self._check()
        with _state_lock(self.fd):
            row = _match(_read(self.fd), job_id)
            if (self.claimed != job_id or row['stage'] not in ACTIVE or process_tree_exited is not True
                    or (cancelled and not row['cancel_requested'])):
                raise ValueError('Termination not established')
            self._check()
            return _change(self.fd, row, stage='cancelled' if cancelled else 'failed')

    def recover(self, job_id):
        """Mark abandoned active ledger interrupted; does not prove child exit.

        Never requeues or deletes the occupied slot. Explicit later review needed.
        """
        self._check()
        with _state_lock(self.fd):
            row = _match(_read(self.fd), job_id)
            if self.claimed is not None or row['stage'] not in ACTIVE:
                raise ValueError('No interrupted active state')
            self._check()
            return _change(self.fd, row, stage='interrupted')


@contextmanager
def worker_lease(root):
    """Nonblocking lifetime exclusion, separate from short state transactions."""
    import fcntl
    with _open_store(root) as fd:
        lock = os.open('worker.lock', os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW | os.O_NONBLOCK,
                       0o600, dir_fd=fd)
        try:
            _regular(lock)
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            lease = _Lease(root, fd, lock)
            try:
                lease._check()
                yield lease
            finally:
                lease.fd = None
        finally:
            os.close(lock)


def status(root, source_build_id):
    """Read-only deployment-bound summary; not proof of the firmware inventory."""
    try:
        with _open_store(root) as fd:
            row = _read(fd)
        if row is None:
            return {'state': 'empty'}
        if row['source_build_id'] != source_build_id:
            return {'state': 'source_mismatch'}
        return {'state': row['stage'], 'revision': row['revision'],
                'cancel_requested': row['cancel_requested']}
    except FileNotFoundError:
        return {'state': 'not_initialized'}
    except (OSError, ValueError, TypeError, KeyError, RecursionError):
        return {'state': 'unavailable'}
