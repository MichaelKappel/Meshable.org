"""Read-only Linux host checkpoint/media fingerprint triage; not authentication.
Use on reviewed private offline directories, with all writers stopped. No key,
repair, restore, creation, upload, or hardware access. Advisory locks exclude
cooperating host writers only. No production key or rollback trust is implied.
"""
import argparse
from contextlib import ExitStack, contextmanager
try:
    import fcntl
except ImportError:  # Unsupported platforms fail closed.
    fcntl = None
import hashlib
import json
import os
from pathlib import Path
import stat
import sys
from backup_state import FILES, SEALED_FILES


@contextmanager
def locked(path):
    if fcntl is None or not sys.platform.startswith('linux'):
        raise ValueError('Linux host required')
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW | os.O_CLOEXEC)
    try:
        info = os.fstat(fd)
        if info.st_uid != os.geteuid() or stat.S_IMODE(info.st_mode) != 0o700:
            raise ValueError('Private mode-700 directory required')
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield fd, (info.st_dev, info.st_ino)
    finally:
        os.close(fd)


def exists(fd, name):
    try:
        os.stat(name, dir_fd=fd, follow_symlinks=False)
        return True
    except FileNotFoundError:
        return False


def read_exact(fd, name, size, private=False):
    with os.fdopen(os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC,
                           dir_fd=fd), 'rb') as stream:
        info = os.fstat(stream.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or info.st_size != size
                or info.st_uid != os.geteuid() or (private and stat.S_IMODE(info.st_mode) != 0o600)):
            raise ValueError('Invalid evidence leaf')
        data = stream.read(size + 1)
        after = os.fstat(stream.fileno())
        named = os.stat(name, dir_fd=fd, follow_symlinks=False)
        if len(data) != size or any((s.st_dev, s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns) !=
                                   (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)
                                   for s in (after, named)):
            raise ValueError('Evidence changed during inspection')
        return data


def classify_mismatch(record, expected, actual, records):
    """Only a structural hint; ciphertext headers are NOT authenticated here."""
    generation = int.from_bytes(record[24:28], 'little')
    if generation == 0xffffffff:
        return 'fingerprint-mismatch'
    next_slot = generation & 1
    peer = 1 - next_slot
    candidate = records[next_slot]
    if (actual[peer] == expected[peer] and actual[next_slot] != expected[next_slot]
            and candidate is not None and candidate[:8] == b'MSWSEAL\x01'
            and candidate[8:12] == bytes([next_slot, 0, 0, 0])
            and candidate[12:16] == (generation + 1).to_bytes(4, 'little')
            and candidate[16:32] == record[8:24]):
        return 'possible-uncommitted-successor'
    return 'fingerprint-mismatch'


def inspect_detail(checkpoint, media):
    """No keys, raw IDs, hashes, paths, plaintext, or recovery authority."""
    def result(state, reason):
        return {'state': state, 'reason': reason, 'authentication_verified': False,
                'freshness_verified': False, 'repair_authorized': False}
    try:
        with ExitStack() as stack:
            cp, ci = stack.enter_context(locked(checkpoint))
            md, mi = stack.enter_context(locked(media))
            def domain_clear():
                return (ci != mi and not exists(cp, 'checkpoint.pending')
                        and not any(exists(md, p) for p in FILES)
                        and not any(exists(cp, p) for p in FILES + SEALED_FILES)
                        and not any(exists(md, p) for p in ('checkpoint.bin', 'checkpoint.pending')))
            if not domain_clear():
                return result('unavailable', 'mixed-domain-or-pending-checkpoint')
            record = read_exact(cp, 'checkpoint.bin', 124, private=True)
            if (record[:8] != b'MSWCP\x01\x00\x00' or not any(record[8:24])
                    or hashlib.sha256(record[:92]).digest() != record[92:]):
                return result('unavailable', 'invalid-checkpoint-record')
            generation = int.from_bytes(record[24:28], 'little')
            expected = [record[28:60], record[60:92]]
            zero = bytes(32)
            if [x != zero for x in expected] != [generation >= 1, generation >= 2]:
                return result('unavailable', 'invalid-checkpoint-shape')
            def read_media():
                return [read_exact(md, leaf, 5179) if exists(md, leaf) else None for leaf in SEALED_FILES]
            records = read_media()
            actual = [hashlib.sha256(value).digest() if value is not None else zero for value in records]
            if (not domain_clear() or read_exact(cp, 'checkpoint.bin', 124, private=True) != record
                    or read_media() != records or not domain_clear()
                    or read_exact(cp, 'checkpoint.bin', 124, private=True) != record):
                return result('unavailable', 'evidence-changed')
            if actual != expected:
                return result('mismatch', classify_mismatch(record, expected, actual, records))
            return result('matching-empty' if generation == 0 else 'matching-fingerprints', 'fingerprints-match')
    except (OSError, ValueError):
        return result('unavailable', 'unreadable-or-unlocked-evidence')


def inspect(checkpoint, media):
    """Backward-compatible non-authorizing classification."""
    return inspect_detail(checkpoint, media)['state']

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkpoint', type=Path)
    parser.add_argument('media', type=Path)
    parser.add_argument('--offline', action='store_true', help='Confirm private offline stopped-writer host fixture')
    parser.add_argument('--detail', action='store_true', help='Redacted structured recovery hint; no repair')
    args = parser.parse_args()
    if not args.offline:
        parser.error('Explicit offline confirmation is required')
    detail = inspect_detail(args.checkpoint, args.media)
    status = detail['state']
    if args.detail:
        print(json.dumps(detail, sort_keys=True))
    else:
        print(f'{status}: fingerprint triage only; no authentication, freshness proof or recovery authority.')
    return 0 if status.startswith('matching-') else 1


if __name__ == '__main__':
    sys.exit(main())
