"""Bounded foreground child output; no claim of descendant containment."""
import os
import selectors
import subprocess
import time

OUTPUT_LIMIT = 16 * 1024 * 1024
LOG_LIMIT = 64 * 1024 * 1024


def append_log(path, data):
    if path is None:
        return
    with path.open('ab') as out:
        remaining = LOG_LIMIT - out.tell()
        if len(data) > remaining:
            if remaining > 0:
                out.write(data[:remaining])
            raise ValueError('Private native log limit exceeded')
        out.write(data)


def capture(args, *, cwd=None, env=None, timeout=1200, limit=OUTPUT_LIMIT):
    """Bound combined output while draining both streams. Reap direct child only."""
    child = subprocess.Popen(args, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    streams = {child.stdout:bytearray(), child.stderr:bytearray()}
    deadline = time.monotonic() + timeout
    size = 0
    try:
        with selectors.DefaultSelector() as sel:
            for stream in streams:
                sel.register(stream, selectors.EVENT_READ)
            while sel.get_map():
                left = deadline - time.monotonic()
                if left <= 0:
                    raise subprocess.TimeoutExpired(args, timeout)
                ready = sel.select(min(left, 1))
                if not ready and child.poll() is not None:
                    raise ValueError('Child exited while output pipes remain open')
                for key, _ in ready:
                    data = os.read(key.fd, min(65536, limit-size+1))
                    if not data:
                        sel.unregister(key.fileobj)
                        continue
                    size += len(data)
                    if size > limit:
                        raise ValueError('Private child output limit exceeded')
                    streams[key.fileobj].extend(data)
        rc = child.wait(timeout=max(0.01, deadline-time.monotonic()))
        return subprocess.CompletedProcess(args, rc, bytes(streams[child.stdout]), bytes(streams[child.stderr]))
    except BaseException:
        if child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill(); child.wait(timeout=5)
        raise
    finally:
        for stream in streams: stream.close()
