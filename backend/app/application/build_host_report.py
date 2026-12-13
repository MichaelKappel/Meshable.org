"""Bounded same-host compatibility observations, never SDK installation or build.
Only an authenticated explicit POST or redeemed diagnostic capability runs the fixed child processes. No supplied
commands, paths, hostnames, environment, logs, or executable output are returned.
"""
import hashlib
import os
import re
import selectors
import signal
import stat
import time
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import sysconfig
import tempfile

TOOLS = ('git', 'cmake', 'ninja', 'bash', 'make', 'gcc', 'g++', 'python3',
         'xtensa-esp32s3-elf-gcc', 'xtensa-esp-elf-gcc', 'xtensa-esp-elf-g++', 'idf.py')
HOSTS = ('github.com', 'dl.espressif.com')
TLS_PROBE = """import http.client, sys
c = http.client.HTTPSConnection(sys.argv[1], timeout=2)
try:
    c.request('HEAD', '/')
    r = c.getresponse()
    sys.exit(0 if 100 <= r.status <= 599 else 1)
finally:
    c.close()
"""


def python_tool_observations():
    """Report discovery in the active Python scripts directory, not execution."""
    scripts = sysconfig.get_path('scripts')
    return {tool: bool(scripts and Path(scripts).is_absolute() and
                       shutil.which(tool, path=scripts)) for tool in ('cmake', 'ninja')}


def passive(root):
    """No process launch, egress, directory creation or device enumeration."""
    arch = platform.machine().lower()
    sdk = os.environ.get('IDF_PATH')
    try:
        free_mib = shutil.disk_usage(root).free // (1024 * 1024)
    except OSError:
        free_mib = None
    try:
        import resource
        limits = {}
        for name in ('AS', 'CPU', 'FSIZE', 'NPROC', 'NOFILE'):
            value = getattr(resource, 'RLIMIT_' + name, None)
            if value is not None:
                soft, _ = resource.getrlimit(value)
                limits[name] = 'unlimited' if soft == resource.RLIM_INFINITY else soft
    except (ImportError, OSError, ValueError):
        limits = None
    try:
        sdk_hint = bool(sdk and Path(sdk).is_absolute() and (Path(sdk)/'export.sh').is_file())
    except (OSError, ValueError):
        sdk_hint = False
    return {'linux': sys.platform == 'linux',
            'architecture': arch if arch in ('x86_64', 'aarch64', 'arm64', 'i686') else 'other',
            'unprivileged': hasattr(os, 'geteuid') and os.geteuid() != 0,
            'python': '.'.join(map(str, sys.version_info[:3])),
            'tools_on_path': {tool: shutil.which(tool) is not None for tool in TOOLS},
            'tools_in_python_scripts': python_tool_observations(),
            'sdk_export_hint': sdk_hint, 'source_filesystem_free_mib': free_mib,
            'process_soft_limits': limits,
            'limitations': ['PATH discovery is not executable or SDK identity verification.',
                            'Filesystem space and process limits do not establish hosting quota or sustained build capacity.']}


def _child(code, *args, timeout):
    if not sys.executable or not Path(sys.executable).is_absolute():
        return 'unavailable'
    try:
        result = subprocess.run([sys.executable, '-I', '-S', '-c', code, *args],
                                cwd='/', env={'PATH': os.defpath, 'LANG': 'C'},
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, timeout=timeout, check=False)
        return 'observed' if result.returncode == 0 else 'failed'
    except subprocess.TimeoutExpired:
        return 'timed_out'
    except (OSError, ValueError):
        return 'unavailable'


def _tool_identity(path):
    # Identity of the selected launcher, not its transitive dependencies.
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW), 'rb') as stream:
        meta = os.fstat(stream.fileno())
        if not stat.S_ISREG(meta.st_mode) or not 0 < meta.st_size <= 64 * 1024 * 1024:
            raise ValueError('Invalid tool launcher')
        digest = hashlib.sha256()
        remaining = meta.st_size
        while remaining:
            data = stream.read(min(remaining, 65536))
            if not data:
                raise ValueError('Launcher changed')
            digest.update(data)
            remaining -= len(data)
        if stream.read(1):
            raise ValueError('Launcher changed')
        return digest.hexdigest()


def _bounded_version(path, storage, scripts, timeout=3):
    # Fixed argument, private cwd, bounded output, monotonic deadline. Keep the
    # leader unreaped until group cleanup, even on success. No context-manager
    # wait or unbounded cleanup wait on a failed launcher.
    env = {'PATH': str(scripts) + os.pathsep + os.defpath, 'LANG': 'C',
           'LC_ALL': 'C', 'HOME': str(storage), 'TMPDIR': str(storage),
           'PYTHONDONTWRITEBYTECODE': '1', 'PYTHONNOUSERSITE': '1'}
    deadline = time.monotonic() + timeout
    proc = subprocess.Popen([str(path), '--version'], cwd=storage, env=env,
                            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout, selectors.EVENT_READ)
            output = bytearray()
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not selector.select(remaining):
                    raise subprocess.TimeoutExpired('version', timeout)
                chunk = os.read(proc.stdout.fileno(), 4097 - len(output))
                if not chunk:
                    break
                output.extend(chunk)
                if len(output) > 4096:
                    raise ValueError('Output limit')
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise subprocess.TimeoutExpired('version', timeout)
            info = os.waitid(os.P_PID, proc.pid, os.WEXITED | os.WNOHANG | os.WNOWAIT)
            if info is not None:
                if info.si_code != os.CLD_EXITED or info.si_status != 0:
                    raise ValueError('Tool failed')
                return bytes(output)
            time.sleep(min(remaining, .02))
    finally:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        finally:
            proc.stdout.close()
            proc.wait(timeout=1)


def _read_kernel_text(path, limit):
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError('Kernel observation exceeds bound')
    return data.decode('ascii')


def _cgroup_observations(proc, mount):
    """Classify v1/v2/hybrid membership; inspect only canonical v2 mount.
    No mkdir, writes, signals or raw paths.

    Current-group limits are not effective hierarchical limits or account quotas.
    Access checks are hints, never proof of delegated child creation/containment.
    Reject ambiguous namespace/mount mappings rather than guessing.
    """
    membership = _read_kernel_text(proc / 'cgroup', 16384).splitlines()
    unified = []
    legacy_ids = set()
    for line in membership:
        fields = line.split(':', 2)
        if len(fields) != 3:
            raise ValueError('Invalid membership')
        hierarchy, controllers, location = fields
        if (not re.fullmatch(r'[0-9]{1,10}', hierarchy) or
                not location.startswith('/') or '..' in Path(location).parts or
                '\\' in location or any(ord(c) < 32 for c in location)):
            raise ValueError('Invalid membership')
        if hierarchy == '0' and not controllers:
            unified.append(location)
        elif (int(hierarchy) > 0 and hierarchy not in legacy_ids and
              re.fullmatch(r'[A-Za-z0-9_=,-]+', controllers)):
            legacy_ids.add(hierarchy)
        else:
            raise ValueError('Invalid membership')
    if len(unified) > 1:
        raise ValueError('Ambiguous unified membership')
    if not unified:
        if not legacy_ids:
            return {'state': 'not_detected'}
        if _read_kernel_text(proc / 'cgroup', 16384).splitlines() != membership:
            return {'state': 'membership_changed'}
        return {'state': 'membership_observed', 'membership_kind': 'v1'}
    membership_kind = 'hybrid' if legacy_ids else 'v2'
    member = Path(unified[0])
    if not member.is_absolute() or '..' in member.parts or '\\' in unified[0]:
        raise ValueError('Invalid membership')
    entries = []
    for line in _read_kernel_text(proc / 'mountinfo', 262144).splitlines():
        left, sep, right = line.partition(' - ')
        fields, fs = left.split(), right.split()
        if sep and len(fields) >= 6 and len(fs) >= 3 and fs[0] == 'cgroup2' and fields[4] == str(mount):
            entries.append((fields, fs))
    if len(entries) != 1:
        return {'state': 'mapping_unverified', 'membership_kind': membership_kind}
    fields, fs = entries[0]
    # Only unescaped root mount mapping is accepted. Non-root mounts can hide
    # ancestor limits or map namespace-relative paths differently.
    if fields[3] != '/':
        return {'state': 'mapping_unverified', 'membership_kind': membership_kind}
    base = mount / member.relative_to('/')
    if base.resolve(strict=True) != base or not base.is_dir():
        return {'state': 'mapping_unverified', 'membership_kind': membership_kind}
    kind = _read_kernel_text(base / 'cgroup.type', 64).strip()
    if kind not in ('domain', 'domain threaded', 'domain invalid', 'threaded'):
        raise ValueError('Unknown cgroup type')
    readonly = 'ro' in fields[5].split(',') or 'ro' in fs[2].split(',')
    def writable(name):
        leaf = base / name
        return not readonly and leaf.is_file() and not leaf.is_symlink() and os.access(leaf, os.W_OK)
    def limit(name):
        try:
            value = _read_kernel_text(base / name, 128).strip()
            if value == 'max': return 'max'
            if re.fullmatch(r'[0-9]{1,20}', value): return int(value)
        except (OSError, ValueError):
            pass
        return None
    cpu = None
    try:
        values = _read_kernel_text(base / 'cpu.max', 128).split()
        if (len(values) == 2 and (values[0] == 'max' or re.fullmatch(r'[0-9]{1,20}', values[0]))
                and re.fullmatch(r'[0-9]{1,20}', values[1]) and int(values[1]) > 0):
            cpu = {'quota_us': 'max' if values[0] == 'max' else int(values[0]), 'period_us': int(values[1])}
    except (OSError, ValueError):
        pass
    row = {'state': 'observed', 'membership_kind': membership_kind, 'group_type': kind, 'mount_read_only': readonly,
           'directory_write_hint': not readonly and os.access(base, os.W_OK | os.X_OK),
           'procs_write_hint': writable('cgroup.procs'),
           'subtree_control_write_hint': writable('cgroup.subtree_control'),
           'kill_interface_present': (base / 'cgroup.kill').is_file(),
           'events_interface_present': (base / 'cgroup.events').is_file(),
           'current_group_limits': {'memory_max_bytes': limit('memory.max'),
                                    'pids_max': limit('pids.max'), 'cpu_max': cpu}}
    # Recheck membership to avoid attributing a stale group to this process.
    if _read_kernel_text(proc / 'cgroup', 16384).splitlines() != membership:
        return {'state': 'membership_changed'}
    return row


def containment_observations():
    if sys.platform != 'linux':
        return {'state': 'unsupported'}
    try:
        return _cgroup_observations(Path('/proc/self'), Path('/sys/fs/cgroup'))
    except (OSError, ValueError):
        return {'state': 'unavailable'}


def executable_observations(storage):
    """Owner-only fixed version probes. Never expose paths or raw output."""
    results = {}
    scripts = Path(sysconfig.get_path('scripts') or '.')
    for tool, pattern in (('cmake', rb'cmake version ([0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3})'),
                          ('ninja', rb'([0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3})(?:\.git\.kitware\.jobserver-pipe-[0-9]{1,3})?')):
        row = results[tool] = {'state': 'not_detected'}
        try:
            if not scripts.is_absolute():
                continue
            # Prefer the active interpreter's scripts; never accept a relative PATH match.
            selected = shutil.which(tool, path=str(scripts))
            source = 'python_scripts'
            if not selected:
                absolute_path = os.pathsep.join(
                    p for p in os.environ.get('PATH', '').split(os.pathsep) if Path(p).is_absolute())
                selected = shutil.which(tool, path=absolute_path) if absolute_path else None
                source = 'path'
            if not selected or not Path(selected).is_absolute():
                continue
            path = Path(selected).resolve(strict=True)
            row.update(state='detected', source=source)
            before = _tool_identity(path)
            output = _bounded_version(path, storage, scripts)
            match = re.fullmatch(pattern, output.splitlines()[0] if output else b'')
            if not match or _tool_identity(path) != before or Path(selected).resolve(strict=True) != path:
                raise ValueError('Unexpected or changed launcher')
            base_version = match[1].decode('ascii')
            version = match[0].decode('ascii') if tool == 'ninja' else base_version
            parts = tuple(map(int, base_version.split('.')))
            compatible = ((3, 24, 0) <= parts < (4, 0, 0) if tool == 'cmake'
                          else (1, 11, 0) <= parts < (2, 0, 0))
            row.update(state='version_observed', version=version,
                       launcher_sha256=before, requirements_range_matches=compatible)
        except subprocess.TimeoutExpired:
            row['state'] = 'timed_out'
        except (OSError, ValueError, IndexError):
            row['state'] = 'failed'
    return results


def owner_probe(root, base, *, site_private=None, candidate_protected=False, verify_tools=False):
    """Short explicit owner test. No build or persistent workspace is created."""
    observations = passive(root)
    private = False
    try:
        project, storage = Path(root).resolve(strict=True), Path(base).resolve(strict=True)
        private = (storage == Path(base) and storage.is_dir()
                   and storage == project / 'meshable-private'
                   and not storage.stat().st_mode & 0o077
                   and hasattr(os, 'geteuid') and storage.stat().st_uid == os.geteuid())
    except (OSError, ValueError, TypeError):
        pass
    write = 'not_attempted'
    space = None
    if private and candidate_protected:
        try:
            space = shutil.disk_usage(storage).free // (1024 * 1024)
            with tempfile.TemporaryFile(dir=storage) as stream:
                stream.write(b'meshable-host-probe-v1'); stream.flush(); stream.seek(0)
                write = 'observed' if stream.read(64) == b'meshable-host-probe-v1' else 'failed'
        except OSError:
            write = 'failed'
    site_write = 'not_attempted'
    if site_private is not None:
        from app.interfaces import diagnostics
        try:
            path = diagnostics.private_path(str(site_private))
            with diagnostics.locked(path) as fd:
                if diagnostics.pending(fd):
                    raise ValueError('Protection suspended')
                with tempfile.TemporaryFile(dir=path) as stream:
                    stream.write(b'meshable-site-probe-v1'); stream.flush(); stream.seek(0)
                    site_write = 'observed' if stream.read(64) == b'meshable-site-probe-v1' else 'failed'
                diagnostics.check_dir(fd, path)
        except (OSError, ValueError):
            site_write = 'failed'
    child = _child('raise SystemExit(0)', timeout=2)
    network = {host: _child(TLS_PROBE, host, timeout=4) if child == 'observed' else 'not_attempted'
               for host in HOSTS}
    tools = (executable_observations(storage) if verify_tools and private and candidate_protected
             and write == 'observed' and child == 'observed' and sys.platform == 'linux'
             else {tool: {'state': 'not_attempted'} for tool in ('cmake', 'ninja')})
    containment = (containment_observations() if verify_tools and private and candidate_protected
                   and write == 'observed' and child == 'observed' else {'state': 'not_attempted'})
    return {'schema': 1, 'scope': 'same-host build prerequisites only', 'host': observations,
            'containment_observations': containment,
            'tool_executable_observations': tools,
            'worker_execution_verified': False,
            'candidate_directory_outside_source': False, 'candidate_directory_inside_root': private,
            'candidate_http_denial_verified': bool(private and candidate_protected), 'private_filesystem_free_mib': space,
            'temporary_write_readback': write, 'site_private_temporary_write_readback': site_write, 'fixed_python_child': child,
            'direct_tls_http_response': network, 'build_authorized': False, 'flashing_enabled': False,
            'limitations': ['A response from a fixed HTTPS host is not proof of SDK or tool downloads.',
                            'Candidate HTTP proof is bounded to harmless canonical GET/HEAD fixtures; no comprehensive external privacy, background worker, account quotas, compiler execution, SDK pin, or native build verified.',
                            'Version output and launcher digest do not attest dependencies, package provenance or compiler execution.',
                            'Cgroup observations are read-only current-group hints, not delegated containment, effective hierarchical limits, provider permission or process-tree exit proof.',
                            'No SDK installed, firmware generated, release changed, or device accessed.']}
