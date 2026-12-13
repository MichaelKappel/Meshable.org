"""Local-only attached descendant-supervision experiment; no native launch API.

Run only in a dedicated, unprivileged, single-threaded Linux test process.
Subreaping, pidfds and sampled procfs accounting are not hard aggregate limits.
An abrupt supervisor death is NOT covered. Never use results as build authority.
"""
from dataclasses import dataclass
import ctypes
import os
from pathlib import Path
import resource
import signal
import stat
import sys
import time


@dataclass(frozen=True)
class Budget:
    wall_seconds: float = 1.0
    cpu_seconds: float = .2
    rss_bytes: int = 64 * 1024**2
    processes: int = 4
    storage_bytes: int = 4096
    entries: int = 16
    io_bytes: int = 4 * 1024**2


def _children(pid):
    # Some procfs implementations omit task/children. Bound the alternate
    # parent scan; never interpret inaccessible same-UID entries as absence.
    result = set(); count = 0
    with os.scandir('/proc') as entries:
        for entry in entries:
            if not entry.name.isdecimal(): continue
            count += 1
            if count > 4096: raise ValueError('proc visibility bound')
            try:
                if entry.stat(follow_symlinks=False).st_uid != os.geteuid(): continue
                child = int(entry.name)
                if _stat(child)[0] == pid: result.add(child)
            except (FileNotFoundError, ProcessLookupError):
                continue
    return result


def _stat(pid):
    fields = Path(f'/proc/{pid}/stat').read_text().rsplit(')', 1)[1].split()
    # state, ppid, ... utime/stime/cutime/cstime, ... starttime, vsize, rss.
    return int(fields[1]), int(fields[19]), sum(map(int, fields[11:15])), max(0, int(fields[21]))


def _snapshot(owner):
    pending = [(p, owner) for p in _children(owner)]
    seen = set(); ticks = rss = io = 0
    while pending:
        pid, parent = pending.pop()
        if pid in seen or len(seen) >= 32:
            raise ValueError('ambiguous or oversized process tree')
        seen.add(pid)
        ppid, identity, cpu, pages = _stat(pid)
        if ppid != parent:
            raise ValueError('process tree changed while sampling')
        data = dict(line.split(':', 1) for line in Path(f'/proc/{pid}/io').read_text().splitlines())
        io += int(data['rchar']) + int(data['wchar'])
        pending.extend((p, pid) for p in _children(pid))
        if _stat(pid)[:2] != (ppid, identity):
            raise ValueError('process identity changed while sampling')
        ticks += cpu; rss += pages * os.sysconf('SC_PAGE_SIZE')
    return len(seen), ticks / os.sysconf('SC_CLK_TCK'), rss, io


def _storage(directory, budget):
    """Bounded no-follow scan. Logical/allocated bytes are observations only."""
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    fd = os.open(directory, flags); root = os.fstat(fd)
    count = size = 0
    def visit(current):
        nonlocal count, size
        with os.scandir(current) as entries:
            for entry in entries:
                count += 1
                if count > budget.entries: return 'entry_budget'
                info = entry.stat(follow_symlinks=False)
                if info.st_dev != root.st_dev or info.st_uid != os.geteuid():
                    raise ValueError('workspace ownership or filesystem changed')
                if stat.S_ISDIR(info.st_mode):
                    child = os.open(entry.name, flags, dir_fd=current)
                    try:
                        actual = os.fstat(child)
                        if (actual.st_dev,actual.st_ino)!=(info.st_dev,info.st_ino):
                            raise ValueError('workspace directory changed')
                        reason = visit(child)
                        if reason: return reason
                    finally: os.close(child)
                elif stat.S_ISREG(info.st_mode) and info.st_nlink == 1:
                    size += max(info.st_size, info.st_blocks * 512)
                else:
                    raise ValueError('unsafe workspace leaf')
                if size > budget.storage_bytes: return 'storage_budget'
        return None
    try:
        reason = visit(fd)
        return count, size, reason
    finally: os.close(fd)



# Fixed harmless fixtures only. No external commands, SDK, network or compiler.
# The session-escape case deliberately uses setsid only in a short local test;
# it is not a proposed hosted execution strategy.
FIXTURES = {
    'normal': 'time.sleep(.05)',
    'processes': 'p=os.fork()\nif p==0: time.sleep(.3); os._exit(0)\ntime.sleep(.3)',
    'unsafe_leaf': 'os.symlink("missing", "link"); time.sleep(.3)',
    'descendant': 'p=os.fork()\nif p==0: time.sleep(.07); os._exit(0)\nos._exit(0)',
    'escape': 'p=os.fork()\nif p==0: os.setsid(); time.sleep(.5); os._exit(0)\nos._exit(0)',
    'cpu': 'end=time.monotonic()+.5\nwhile time.monotonic()<end: pass',
    'storage': 'open("payload", "wb").write(b"x"*8192); time.sleep(.2)',
    'entries': 'for i in range(20): open(str(i), "wb").close()\ntime.sleep(.2)',
    'memory': 'data=bytearray(24*1024**2); time.sleep(.3)',
    'io': 'for i in range(200):\n with open("payload", "wb") as f: f.write(b"x"*4096)\ntime.sleep(.2)',
    'sleep': 'time.sleep(.5)',
    'output': 'os.write(1,b"x"*1024); time.sleep(.2)',
}


def _kill_direct(owner):
    # pidfds identify the process rather than a reused numeric PID. Only
    # signal a child whose current parent and identity were rechecked.
    for pid in _children(owner):
        try:
            before = _stat(pid)[:2]
            if before[0] != owner:
                continue
            fd = os.pidfd_open(pid)
            try:
                if _stat(pid)[:2] == before:
                    signal.pidfd_send_signal(fd, signal.SIGKILL)
            finally:
                os.close(fd)
        except (FileNotFoundError, ProcessLookupError):
            pass


def run_local_fixture(workspace, fixture, budget=Budget(), cancel=lambda: False):
    """Dedicated local test process only. No arbitrary argv or hosted entry.

    Reap every waitable child, including orphans adopted by the subreaper.
    On failure kill direct children, then newly adopted children, until ECHILD
    or a bounded cleanup deadline. ECHILD is scoped to this surviving process.
    """
    if (sys.platform != 'linux' or os.geteuid() == 0 or not hasattr(os, 'pidfd_open')
            or not hasattr(signal, 'pidfd_send_signal') or fixture not in FIXTURES
            or not isinstance(budget, Budget) or not 0 < budget.wall_seconds <= 2
            or not 0 < budget.cpu_seconds <= 1 or not 0 < budget.rss_bytes <= 128*1024**2
            or not 0 < budget.processes <= 8 or not 0 < budget.storage_bytes <= 65536
            or not 0 < budget.entries <= 64 or not 0 < budget.io_bytes <= 16*1024**2):
        raise ValueError('Unsupported local test prerequisites')
    owner = os.getpid(); workspace = Path(workspace)
    if (not workspace.is_absolute() or workspace.resolve() != workspace
            or stat.S_IMODE(workspace.stat().st_mode) != 0o700
            or workspace.stat().st_uid != os.geteuid() or any(workspace.iterdir())
            or len(list(Path('/proc/self/task').iterdir())) != 1 or _children(owner)):
        raise ValueError('Dedicated empty private fixture required')
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(36, 1, 0, 0, 0) != 0:  # PR_SET_CHILD_SUBREAPER
        raise OSError('subreaper unavailable')
    reader, writer = os.pipe2(os.O_NONBLOCK | os.O_CLOEXEC)
    started = time.monotonic(); leader = None; leader_rc = None
    state = 'failed'; empty = False; adopted = 0; reaped_cpu = 0.0
    peaks = dict(processes=0, rss_bytes=0, cpu_seconds=0.0, io_bytes=0, storage_bytes=0, entries=0)
    output = 0; visibility_gaps = 0

    def reap():
        nonlocal empty, adopted, leader_rc, reaped_cpu
        while True:
            try:
                pid, status, usage = os.wait4(-1, os.WNOHANG)
            except ChildProcessError:
                empty = True; return
            if not pid:
                return
            reaped_cpu += usage.ru_utime + usage.ru_stime
            if pid == leader:
                leader_rc = os.waitstatus_to_exitcode(status)
            else:
                adopted += 1

    def drain():
        nonlocal output
        try:
            output += len(os.read(reader, 257))
        except BlockingIOError:
            pass
        return output <= 256

    try:
        leader = os.fork()
        if leader == 0:
            try:
                os.close(reader); os.dup2(writer, 1); os.dup2(writer, 2); os.close(writer)
                if libc.prctl(1, signal.SIGKILL, 0, 0, 0) != 0 or os.getppid() != owner:
                    os._exit(2)
                os.chdir(workspace); os.nice(10)
                for kind, cap in ((resource.RLIMIT_CPU, 1), (resource.RLIMIT_AS, 96*1024**2),
                                  (resource.RLIMIT_FSIZE, 65536), (resource.RLIMIT_NOFILE, 32)):
                    soft, hard = resource.getrlimit(kind)
                    cap = min([cap]+[x for x in (soft,hard) if x != resource.RLIM_INFINITY])
                    resource.setrlimit(kind,(cap,cap))
                exec(FIXTURES[fixture], {'os':os,'time':time})
                os._exit(0)
            except BaseException:
                os._exit(2)
        os.close(writer); writer = None
        while True:
            reap()
            if not drain(): state = 'output_budget'; break
            if cancel(): state = 'cancelled'; break
            if time.monotonic()-started >= budget.wall_seconds: state = 'wall_budget'; break
            try:
                n, cpu, rss, io = _snapshot(owner)
                entries, size, storage_reason = _storage(workspace, budget)
            except (OSError, ValueError, KeyError):
                # Sampling races are expected, but an unobservable live tree
                # cannot authorize more execution. Reap and stop, not retry.
                visibility_gaps += 1; reap()
                state = 'visibility_incomplete'; break
            values = dict(processes=n, rss_bytes=rss, cpu_seconds=reaped_cpu+cpu,
                          io_bytes=io, storage_bytes=size, entries=entries)
            for k,v in values.items(): peaks[k] = max(peaks[k],v)
            reason = storage_reason
            for k in ('processes','rss_bytes','cpu_seconds','io_bytes'):
                if values[k] > getattr(budget,k): reason = k+'_budget'; break
            if reason: state = reason; break
            if empty:
                state = 'fixture_exited' if leader_rc == 0 else 'fixture_failed'; break
            time.sleep(.01)
    except (KeyboardInterrupt, InterruptedError):
        state = 'interrupted'
    except (OSError, ValueError):
        state = 'supervisor_failed'
    finally:
        if leader != 0:
            until = time.monotonic()+1
            while not empty and time.monotonic()<until:
                reap()
                if empty: break
                try: _kill_direct(owner)
                except (OSError,ValueError): visibility_gaps += 1
                time.sleep(.01)
            reap()
            if not empty: state = 'exit_unconfirmed'
            if writer is not None: os.close(writer)
            os.close(reader)
            libc.prctl(36, 0, 0, 0, 0)
    return dict(state=state, local_waitable_children_exhausted=empty,
                leader_exit_code=leader_rc, adopted_children_reaped=adopted,
                reaped_cpu_seconds=round(reaped_cpu,6), sampled_peaks=peaks,
                visibility_gaps=visibility_gaps, build_authorized=False,
                process_tree_exit_verified=False, aggregate_resource_limits_verified=False)


# Local lifecycle candidate. A PID namespace is not resource accounting, a
# sandbox for arbitrary SDK code, or evidence of hosting support. No mounts,
# host privilege escalation, network or cgroup operations are attempted.
NAMESPACE_CHILD = '''import os,time,sys
if os.getpid()!=1 or os.geteuid()==0: sys.exit(2)
r,w=os.pipe()
p=os.fork()
if p==0:
 os.close(r); os.write(w,b'R'); os.close(w)
 time.sleep(.4); os.write(1,b'S'); os._exit(0)
os.close(w)
if os.read(r,1)!=b'R': sys.exit(2)
os.close(r); os.write(1,b'R')
if sys.argv[1]=='exit': os._exit(0)
time.sleep(.7); os._exit(3)
'''


def run_local_namespace_fixture(mode):
    """Compare init exit and outer-controller death in a local fixed fixture.

    Outer witness survives and reaps adopted children. All fixture descendants
    have finite lifetimes even if the namespace kill mechanism fails. No live
    caller, arbitrary argv, or native compiler launch path exists.
    """
    import select
    if (mode not in ('exit','controller_death') or sys.platform!='linux'
            or os.geteuid()==0 or len(list(Path('/proc/self/task').iterdir()))!=1
            or _children(os.getpid())):
        raise ValueError('Dedicated unprivileged namespace witness required')
    executable=Path('/usr/bin/unshare')
    if not executable.is_file() or executable.is_symlink():
        return {'state':'unavailable','build_authorized':False}
    libc=ctypes.CDLL(None,use_errno=True)
    if libc.prctl(36,1,0,0,0)!=0:
        return {'state':'unavailable','build_authorized':False}
    r,w=os.pipe2(os.O_CLOEXEC); owner=os.getpid(); controller=os.fork()
    if controller==0:
        try:
            os.close(r); os.dup2(w,1); os.close(w)
            # Keep the outer controller attached. Its child is the unshare
            # launcher with a parent-death signal armed before exec.
            parent=os.getpid(); launcher=os.fork()
            if launcher==0:
                if libc.prctl(1,signal.SIGKILL,0,0,0)!=0 or os.getppid()!=parent: os._exit(2)
                os.execve(str(executable),[str(executable),'--user','--map-current-user','--pid','--fork','--kill-child=SIGKILL','--',sys.executable,'-I','-S','-B','-c',NAMESPACE_CHILD,mode],
                          {'PATH':os.defpath,'LANG':'C','LC_ALL':'C'})
            _,status=os.waitpid(launcher,0)
            os._exit(0 if os.waitstatus_to_exitcode(status)==0 else 2)
        except BaseException: os._exit(2)
    os.close(w); data=bytearray(); ready=False; killed=False; eof=False; statuses=[]; empty=False
    until=time.monotonic()+2
    try:
        while time.monotonic()<until:
            if not select.select([r],[],[],min(.05,max(0,until-time.monotonic())))[0]: continue
            chunk=os.read(r,16)
            if not chunk: eof=True; break
            data.extend(chunk)
            if b'R' in data and not ready:
                ready=True
                if mode=='controller_death':
                    # Still our unreaped direct child; numeric PID cannot be
                    # recycled until wait. Do not signal an external process.
                    os.kill(controller,signal.SIGKILL); killed=True
            if len(data)>16: break
    finally:
        os.close(r)
        # All fixture processes are finite. Also bound witness cleanup, and
        # signal only direct/adopted children of this dedicated witness.
        until=time.monotonic()+1
        while time.monotonic()<until:
            try: pid,status,usage=os.wait4(-1,os.WNOHANG)
            except ChildProcessError: empty=True; break
            if pid: statuses.append((pid,os.waitstatus_to_exitcode(status)))
            else: time.sleep(.01)
        if not empty:
            until=time.monotonic()+1
            while time.monotonic()<until:
                try: _kill_direct(owner)
                except (OSError,ValueError): pass
                try: pid,status,usage=os.wait4(-1,os.WNOHANG)
                except ChildProcessError: empty=True; break
                if pid: statuses.append((pid,os.waitstatus_to_exitcode(status)))
                else: time.sleep(.01)
        libc.prctl(36,0,0,0,0)
    controller_rc=next((rc for pid,rc in statuses if pid==controller),None)
    observed=(ready and data==b'R' and eof and empty and controller_rc==(-9 if mode=='controller_death' else 0)
              and (killed if mode=='controller_death' else True))
    return dict(state='namespace_fixture_observed' if observed else 'namespace_fixture_unavailable_or_failed',
                marker_observed=ready, descendant_survival_marker=b'S' in data, outer_controller_killed=killed,
                local_waitable_children_exhausted=empty, build_authorized=False,
                aggregate_resource_limits_verified=False, process_tree_exit_verified=False)
