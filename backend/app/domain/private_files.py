"""Small files that belong to this account alone (v0.1.262).

Every private record of the website is read and written here: never through a
link, never a pipe or a device, never with other permissions or a second name,
never more than expected. A name is a path, or stands in the folder `dir_fd`.
"""
from contextlib import contextmanager
import os
from pathlib import Path
import secrets
import stat

READ = os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_NONBLOCK', 0)
WRITE_NEW = os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, 'O_NOFOLLOW', 0)


def check(info, limit, *, modes=(0o600,)):
    """What fstat says about a private file; raises when it is not one."""
    if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.geteuid() or info.st_nlink != 1
            or stat.S_IMODE(info.st_mode) not in modes or info.st_size > limit):
        raise ValueError('Not a private file of this account')
    return info


@contextmanager
def opened(name, limit, *, dir_fd=None, modes=(0o600,)):
    """The open file and what fstat says about it."""
    with os.fdopen(os.open(name, READ, dir_fd=dir_fd), 'rb') as stream:
        yield stream, check(os.fstat(stream.fileno()), limit, modes=modes)


def read(name, limit, **where):
    with opened(name, limit, **where) as (stream, _):
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError('Private file grew while it was read')
    return data


def write_new(name, data, *, dir_fd=None):
    """Creates the file; the caller flushes the folder."""
    with os.fdopen(os.open(name, WRITE_NEW, 0o600, dir_fd=dir_fd), 'wb') as stream:
        stream.write(data)
        stream.flush()
        os.fsync(stream.fileno())


def replace(name, data, *, dir_fd, temporary, still_there=lambda: None):
    """Puts the whole file in place at once. `temporary` is the start and the
    end of a name of its own; `still_there` raises when the folder changed."""
    first, last = temporary
    own = first + secrets.token_hex(16) + last
    try:
        write_new(own, data, dir_fd=dir_fd)
        still_there()
        os.replace(own, name, src_dir_fd=dir_fd, dst_dir_fd=dir_fd)
        os.fsync(dir_fd)
        still_there()
    finally:
        try:
            os.unlink(own, dir_fd=dir_fd)
        except FileNotFoundError:
            pass


def check_folder(fd, mode=None):
    info = os.fstat(fd)
    if (not stat.S_ISDIR(info.st_mode) or info.st_uid != os.geteuid()
            or (stat.S_IMODE(info.st_mode) != mode if mode is not None else bool(info.st_mode & 0o022))):
        raise ValueError('Not a private folder of this account')


@contextmanager
def folder(root, name, *, create=False):
    """meshable-private/<name> below the site's root, opened step by step."""
    root = Path(root)
    if not root.is_absolute() or root.resolve(strict=True) != root or os.name != 'posix':
        raise ValueError('Unsafe root')
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    fds = []

    def enter(path, mode=None, **where):
        fds.append(os.open(path, flags, **where))
        check_folder(fds[-1], mode)
        return fds[-1]
    try:
        private = enter('meshable-private', 0o700, dir_fd=enter(root))
        if create:
            try:
                os.mkdir(name, 0o700, dir_fd=private)
                os.fsync(private)
            except FileExistsError:
                pass
        yield enter(name, 0o700, dir_fd=private)
    finally:
        for fd in reversed(fds):
            os.close(fd)
