"""Fixed root-local hosted build paths; offline callers retain their original guard."""
import os
from pathlib import Path
import stat
import re


def checked_directory(path, *, private=True):
    path = Path(path)
    if not path.is_absolute() or path.resolve(strict=True) != path:
        raise ValueError('Unsafe hosted directory identity')
    info = path.stat(follow_symlinks=False)
    if (not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid()
            or (stat.S_IMODE(info.st_mode) != 0o700 if private else info.st_mode & 0o022)):
        raise ValueError('Unsafe hosted directory ownership or permissions')
    return path


def hosted_base(root, *, create=False):
    root = checked_directory(root, private=False)
    private = checked_directory(root / 'meshable-private')
    base = private / 'hosted-native'
    if create:
        base.mkdir(mode=0o700, exist_ok=True)
    return checked_directory(base)


def hosted_work(root, path, *, leaf=None):
    base = hosted_base(root)
    path=Path(path)
    expected=path.parent if leaf is not None else path
    if expected.parent!=base or (expected.name not in ('build','build-recovery') and not re.fullmatch(r'build-(?:deck-)?v(?:19[0-9]|[2-9][0-9]{2})',expected.name)):
        raise ValueError('Unknown hosted build slot')
    if leaf is not None:
        if leaf not in ('preflight', 'first', 'second', 'candidate'):
            raise ValueError('Unknown hosted evidence leaf')
        checked_directory(expected)
        expected = expected / leaf
    if Path(path) != expected:
        raise ValueError('Hosted evidence must use the fixed private build slot')
    return checked_directory(expected)
