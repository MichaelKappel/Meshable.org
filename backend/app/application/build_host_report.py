"""Bounded same-host compatibility observations, never SDK installation or build.
Only an authenticated explicit POST or redeemed diagnostic capability runs the fixed child processes. No supplied
commands, paths, hostnames, environment, logs, or executable output are returned.
"""
import os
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


def owner_probe(root, base, *, site_private=None):
    """Short explicit owner test. No build or persistent workspace is created."""
    observations = passive(root)
    private = False
    try:
        project, storage = Path(root).resolve(strict=True), Path(base).resolve(strict=True)
        private = (storage == Path(base) and storage.is_dir()
                   and not storage.is_relative_to(project) and not project.is_relative_to(storage)
                   and not storage.stat().st_mode & 0o077
                   and hasattr(os, 'geteuid') and storage.stat().st_uid == os.geteuid())
    except (OSError, ValueError, TypeError):
        pass
    write = 'not_attempted'
    space = None
    if private:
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
    return {'schema': 1, 'scope': 'same-host build prerequisites only', 'host': observations,
            'candidate_directory_outside_source': private, 'private_filesystem_free_mib': space,
            'temporary_write_readback': write, 'site_private_temporary_write_readback': site_write, 'fixed_python_child': child,
            'direct_tls_http_response': network, 'build_authorized': False, 'flashing_enabled': False,
            'limitations': ['A response from a fixed HTTPS host is not proof of SDK or tool downloads.',
                            'No external web privacy, background worker, account quotas, compiler execution, SDK pin, or native build verified.',
                            'No SDK installed, firmware generated, release changed, or device accessed.']}
