"""Compile-only native ESP32-S3 probe on a preinstalled, pinned ESP-IDF SDK.
No installation, device access, flash, monitor, format or deployment commands.
Receipts are local consistency evidence, not authenticated build attestations.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import stat
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / 'firmware/native-idf'
SDK_COMMIT = '880a203ae603d08a94d06aa01e0d6761958e5e9e'
SDK_VERSION = '5.5.6'
POLICY = {'IDF_TARGET':'esp32s3', 'IDF_COMPONENT_MANAGER':'0',
          'CCACHE_DISABLE':'1', 'SOURCE_DATE_EPOCH':'1760486400'}
CACHE_TOOLS = {'cc':'CMAKE_C_COMPILER', 'cxx':'CMAKE_CXX_COMPILER',
               'ninja':'CMAKE_MAKE_PROGRAM', 'cmake':'CMAKE_COMMAND'}
TOOL_NAMES = frozenset((*CACHE_TOOLS, 'python', 'idf'))
MAP = 'meshable_native_probe.map'
STACK_COMPONENT = 'esp-idf/main/CMakeFiles/__idf_main.dir'
STACK_UNITS = frozenset(('main.cpp', 'messaging.cpp', 'inbox.cpp', 'wire_frame.cpp', 'sealed_workspace.cpp', 'idf_sealed_probe.cpp', 'idf_bluetooth.cpp', 'idf_maps.cpp'))
STACK_LIMIT = 4 * 1024 * 1024
STACK_MODES = ('static', 'dynamic,bounded', 'dynamic')


def digest(p):
    h=hashlib.sha256()
    with p.open('rb') as f:
        for chunk in iter(lambda:f.read(1024*1024),b''): h.update(chunk)
    return h.hexdigest()


def run(args, cwd=None, env=None, log=None):
    args = [str(x) for x in args]
    if (env if env is not None else os.environ).get('MESHABLE_HOSTED_NATIVE') == '1':
        from hosted_native_process import capture, append_log
        append_log(log, ('\nCOMMAND '+json.dumps(args)+'\n').encode())
        try:
            result = capture(args, cwd=cwd, env=env)
        except (ValueError, OSError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
            append_log(log, ('\nFAILED: '+type(exc).__name__+'\n').encode())
            raise
        append_log(log, result.stdout+b'\nSTDERR:\n'+result.stderr+b'\n')
        result.check_returncode()
        return result.stdout.decode(errors='replace').rstrip('\n')
    if log is not None:
        with log.open('a') as f:
            f.write('\nCOMMAND '+json.dumps(args)+'\n')
    try:
        result = subprocess.run(args, cwd=cwd, env=env, check=True,
                                capture_output=True, text=True, errors='replace', timeout=1200)
    except (subprocess.CalledProcessError, subprocess.TimeoutExpired) as exc:
        if log is not None:
            with log.open('a') as f:
                for data in (exc.stdout, exc.stderr):
                    f.write(data.decode(errors='replace') if isinstance(data, bytes) else data or '')
                f.write('\nFAILED: '+str(exc)+'\n')
        raise
    if log is not None:
        with log.open('a') as f:
            f.write(result.stdout+'\nSTDERR:\n'+result.stderr+'\n')
    return result.stdout.rstrip('\n')


def inventory():
    from compile_probe import core_sources, board_sources
    paths = [p for _, p in core_sources()] + list(board_sources())
    paths += [p for p in PROJECT.rglob('*') if p.is_file() and
              (p.suffix in ('.h','.cpp','.hpp','.txt','.cmake','.yml','.yaml','.csv') or p.name in ('sdkconfig.defaults','sdkconfig.deck'))]
    paths += [ROOT / p for p in ('CMakeLists.txt','tools/build_native_idf.py','tools/verify_native_receipt.py',
              'tools/compile_probe.py','tools/native_flash_plan.py','tools/prepare_native_candidate.py',
              'tools/native_build_host.py','tools/inspect_native_artifacts.py','tools/public_native_summary.py',
              'backend/app/domain/flash_validation.py','backend/app/domain/candidate_review.py',
              'tools/hosted_worker_preflight.py','backend/app/application/build_jobs.py',
              'backend/app/application/build_supervisor.py','backend/app/application/attached_probe.py',
              'backend/run_attached_probe.py','tools/attached_tree_supervisor.py',
              'tools/review_native_linkage.py','tools/hosted_native_paths.py','tools/hosted_native_build.py','tools/hosted_native_process.py',
              'backend/run_hosted_native.py','backend/run_firmware_build.py','backend/run_inspection_recovery.py','backend/app/application/hosted_native_status.py')]
    for p in paths:
        if p.resolve() != p or not p.is_file():
            raise ValueError('Unsafe native source inventory path: '+str(p))
    return {p.relative_to(ROOT).as_posix(): digest(p) for p in sorted(set(paths))}


def check_outputs(build, config, *, historical=False):
    from native_flash_plan import inspect, FILES, regular
    build = Path(build).resolve(); config = Path(config)
    config = regular(config.parent.resolve(), config.name, 2*1024*1024)
    text = config.read_text()
    deck=config.parent.parent.name.startswith('build-deck-v')
    mode='OCT' if deck else 'QUAD'
    for flag in ('CONFIG_IDF_TARGET="esp32s3"', 'CONFIG_SPIRAM=y', f'CONFIG_SPIRAM_MODE_{mode}=y',
                 'CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y', 'CONFIG_APP_REPRODUCIBLE_BUILD=y', 'CONFIG_FATFS_LFN_HEAP=y', 'CONFIG_FATFS_MAX_LFN=64', 'CONFIG_FATFS_VOLUME_COUNT=1',
                 'CONFIG_MBEDTLS_AES_C=y', 'CONFIG_MBEDTLS_GCM_C=y', 'CONFIG_MBEDTLS_HKDF_C=y'):
        name=flag.split('=',1)[0]
        values=[line for line in text.splitlines() if line.startswith(name+'=') or line=='# '+name+' is not set']
        if values != [flag]:
            raise ValueError('Missing or duplicate required SDK configuration: ' + flag)
    if deck:
        if any(line.startswith('CONFIG_SPIRAM_MODE_QUAD=') and line!='CONFIG_SPIRAM_MODE_QUAD=n' for line in text.splitlines()):
            raise ValueError('Contradictory Deck PSRAM configuration')
    oct_values=[line for line in text.splitlines() if line.startswith('CONFIG_SPIRAM_MODE_OCT=') or line=='# CONFIG_SPIRAM_MODE_OCT is not set']
    if not deck and oct_values not in ([], ['# CONFIG_SPIRAM_MODE_OCT is not set'], ['CONFIG_SPIRAM_MODE_OCT=n']):
        raise ValueError('Contradictory OCT PSRAM configuration')
    app = regular(build, 'meshable_native_probe.bin', 3*1024*1024)
    elf = regular(build, 'meshable_native_probe.elf', 128*1024*1024)
    with app.open('rb') as f: a=f.read(24)
    with elf.open('rb') as f: e=f.read(52)
    if len(a) != 24 or a[0] != 0xe9 or struct.unpack_from('<H', a, 12)[0] != 9:
        raise ValueError('Invalid ESP32-S3 application image')
    if len(e) != 52 or e[:6] != b'\x7fELF\x01\x01' or struct.unpack_from('<H', e, 18)[0] != 94:
        raise ValueError('Not a little-endian 32-bit Xtensa ELF')
    inspect(build, config)
    # What the installer will read from the device. A build tree configured for
    # the other board or an older version stops here, not on someone's device.
    from app.domain.flash_validation import program_name
    from version import project_version
    expected=(project_version()+('-deck' if deck else '-pager'), 'meshable_native_probe')
    if not historical and program_name(app.read_bytes()) != expected:
        raise ValueError('Image does not name itself '+' '.join(expected))
    artifacts = {p.name: {'sha256': digest(p), 'bytes': p.stat().st_size} for p in (app, elf, config)}
    for rel in FILES.keys() | {'flasher_args.json', MAP}:
        p = regular(build, rel, 128*1024*1024 if rel == MAP else 16*1024*1024)
        artifacts[rel] = {'sha256': digest(p), 'bytes': p.stat().st_size}
    return artifacts


def stack_report(data):
    """Parse GCC -fstack-usage records; individual functions, not call chains."""
    if not data or len(data) > STACK_LIMIT:
        raise ValueError('Missing or oversized stack report')
    counts = dict.fromkeys(STACK_MODES, 0)
    maxima = dict.fromkeys(STACK_MODES, 0)
    for line in data.decode('utf-8', errors='strict').splitlines():
        fields = line.split('\t')
        if (len(fields) != 3 or not fields[0].strip() or
                not re.fullmatch(r'[0-9]{1,10}', fields[1]) or fields[2] not in counts):
            raise ValueError('Malformed GCC stack-usage record')
        size = int(fields[1]); mode = fields[2]
        if size > 0xffffffff:
            raise ValueError('Out-of-range GCC stack-usage record')
        counts[mode] += 1
        maxima[mode] = max(maxima[mode], size)
    if not sum(counts.values()):
        raise ValueError('Empty GCC stack-usage report')
    return {'counts': counts, 'max_reported_bytes': maxima}


def check_stack_reports(build):
    """Require every project component report; ignore unrelated SDK units.

    The configured GCC/CMake report layout must be observed on a real SDK host.
    Reject uncertain, duplicate or unsafe paths, rather than guessing a report.
    """
    from native_flash_plan import regular
    build = Path(build).resolve()
    component = build / STACK_COMPONENT
    if component.resolve() != component or not component.is_dir():
        raise ValueError('Missing or unsafe native stack-report component')
    result = {}
    def fail_walk(error):
        raise error
    for directory, dirs, files in os.walk(component, followlinks=False, onerror=fail_walk):
        if any((Path(directory)/d).is_symlink() for d in dirs):
            raise ValueError('Unsafe stack-report directory')
        for name in sorted(files):
            if not name.endswith('.su'):
                continue
            # GCC derives the report from the object output name; support both
            # common CMake conventions, never more than one report per unit.
            unit = name[:-3]
            if unit not in STACK_UNITS:
                unit += '.cpp'
            if unit not in STACK_UNITS or unit in result:
                raise ValueError('Unexpected or duplicate component stack report')
            rel = (Path(directory)/name).relative_to(build).as_posix()
            data = regular(build, rel, STACK_LIMIT).read_bytes()
            result[unit] = {'path': rel, 'bytes': len(data),
                            'sha256': hashlib.sha256(data).hexdigest(), **stack_report(data)}
    if set(result) != STACK_UNITS:
        raise ValueError('Incomplete native component stack reports')
    return result


def stack_summary(reports):
    # Fixed unit names and numeric values only; no function names or raw paths.
    return {unit: {key: reports[unit][key] for key in ('counts', 'max_reported_bytes')}
            for unit in sorted(STACK_UNITS)}

# Bounds for a reviewed, complete Linux checkout. No SDK scripts, filters or
# generated binaries are used to compute the tracked-file identity.
SDK_MAX_TREE_BYTES = 64 * 1024 * 1024
SDK_MAX_ENTRIES = 250_000
SDK_MAX_TRACKED_BYTES = 16 * 1024**3
SDK_MAX_DEPTH = 16


def sdk_git_env(env):
    # Inherited Git selectors/config injection must not select a different
    # object store, index, worktree or replacement ref namespace.
    return {**{k:v for k,v in env.items() if not k.startswith('GIT_')},
            'GIT_CONFIG_NOSYSTEM':'1', 'GIT_CONFIG_GLOBAL':os.devnull,
            'GIT_OPTIONAL_LOCKS':'0', 'GIT_TERMINAL_PROMPT':'0'}


def sdk_git_args(*args):
    return ['git', '--no-replace-objects', '-c', 'core.fsmonitor=false',
            '-c', 'core.untrackedCache=false', *args]


def sdk_git_records(repo, env, *args):
    if env.get('MESHABLE_HOSTED_NATIVE') == '1':
        from hosted_native_process import capture
        result=capture(sdk_git_args(*args), cwd=repo, env=env, timeout=120, limit=SDK_MAX_TREE_BYTES)
        result.check_returncode(); data=result.stdout
    else:
        data = subprocess.run(sdk_git_args(*args), cwd=repo, env=env,
                              check=True, capture_output=True, timeout=120).stdout
    if len(data)>SDK_MAX_TREE_BYTES or not data.endswith(b'\0'):
        raise ValueError('Invalid or oversized SDK Git inventory')
    return data[:-1].split(b'\0')


def sdk_leaf(repo, name):
    # Git tree paths are byte strings. Preserve spelling and reject traversal,
    # symlink ancestors and noncanonical locations before opening any leaf.
    parts=name.split(b'/')
    if any(part in (b'', b'.', b'..', b'.git') for part in parts):
        raise ValueError('Unsafe SDK tracked path')
    path=repo.joinpath(*(os.fsdecode(part) for part in parts))
    if path.parent.resolve(strict=True)!=path.parent:
        raise ValueError('Unsafe SDK tracked parent')
    return path


def sdk_stat_identity(info):
    return (info.st_dev,info.st_ino,info.st_mode,info.st_size,info.st_mtime_ns,info.st_ctime_ns)


def sdk_blob(path, mode, expected, budget):
    info=path.lstat()
    if mode==b'120000':
        if not stat.S_ISLNK(info.st_mode):
            raise ValueError('SDK tracked symlink changed')
        data=os.fsencode(os.readlink(path))
        budget[1]+=len(data)
        if budget[1]>SDK_MAX_TRACKED_BYTES:
            raise ValueError('SDK tracked byte limit exceeded')
        actual=hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()
    elif mode in (b'100644', b'100755'):
        if not stat.S_ISREG(info.st_mode) or bool(info.st_mode & stat.S_IXUSR)!=(mode==b'100755'):
            raise ValueError('SDK tracked file type or mode changed')
        budget[1]+=info.st_size
        if budget[1]>SDK_MAX_TRACKED_BYTES:
            raise ValueError('SDK tracked byte limit exceeded')
        fd=os.open(path, os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK)
        with os.fdopen(fd,'rb') as f:
            opened=os.fstat(f.fileno())
            if sdk_stat_identity(opened)!=sdk_stat_identity(info):
                raise ValueError('SDK tracked file changed before read')
            h=hashlib.sha1(b'blob '+str(info.st_size).encode()+b'\0')
            left=info.st_size
            while left:
                data=f.read(min(left,1024*1024))
                if not data: raise ValueError('SDK tracked file truncated')
                h.update(data);left-=len(data)
            if (f.read(1) or sdk_stat_identity(os.fstat(f.fileno()))!=sdk_stat_identity(opened)
                    or sdk_stat_identity(path.lstat())!=sdk_stat_identity(info)):
                raise ValueError('SDK tracked file changed during read')
            actual=h.hexdigest()
    else:
        raise ValueError('Unsupported SDK tracked file mode')
    # Git blob SHA-1 is the content identity of the pinned upstream tree, not
    # an independent signature. Do not substitute a Git-filtered file hash.
    if actual.encode()!=expected:
        raise ValueError('SDK tracked bytes differ from pinned Git tree')


def verify_sdk_tree(repo, commit, env, log, budget=None, depth=0):
    """Check actual tracked bytes, modes, index and recursive gitlink pins.

    Assumes a reviewed Git installation and exclusively owned checkout. This
    does not authenticate the upstream, inspect ignored extras/tool caches or
    establish a race-free snapshot against an adversarial concurrent writer.
    """
    if budget is None: budget=[0,0]
    if depth>SDK_MAX_DEPTH or repo.resolve(strict=True)!=repo or not repo.is_dir():
        raise ValueError('Unsafe SDK repository location or nesting')
    def git(*args): return run(sdk_git_args(*args), repo, env, log)
    if Path(git('rev-parse','--show-toplevel'))!=repo or git('rev-parse','--show-object-format')!='sha1':
        raise ValueError('SDK repository root or object format mismatch')
    if git('rev-parse','HEAD')!=commit:
        raise ValueError('SDK checkout does not match pinned release commit or gitlink')
    tree={}
    for row in sdk_git_records(repo,env,'ls-tree','-r','-z','--full-tree',commit):
        head,name=row.split(b'\t',1);mode,kind,oid=head.split(b' ')
        if name in tree or not re.fullmatch(rb'[0-9a-f]{40}',oid) or (mode,kind) not in (
                (b'100644',b'blob'),(b'100755',b'blob'),(b'120000',b'blob'),(b'160000',b'commit')):
            raise ValueError('Invalid SDK pinned tree entry')
        tree[name]=(mode,oid)
        budget[0]+=1
        if budget[0]>SDK_MAX_ENTRIES: raise ValueError('SDK tracked entry limit exceeded')
    def index():
        result={}
        for row in sdk_git_records(repo,env,'ls-files','--stage','-z'):
            head,name=row.split(b'\t',1);mode,oid,stage=head.split(b' ')
            if stage!=b'0' or name in result: raise ValueError('Invalid SDK index entry')
            result[name]=(mode,oid)
        return result
    if index()!=tree: raise ValueError('SDK index differs from pinned tree')
    for name,(mode,oid) in tree.items():
        path=sdk_leaf(repo,name)
        if mode==b'160000':
            verify_sdk_tree(path,oid.decode('ascii'),env,log,budget,depth+1)
        else:
            sdk_blob(path,mode,oid,budget)
    if git('rev-parse','HEAD')!=commit or index()!=tree:
        raise ValueError('SDK repository identity changed during verification')
    return tuple(budget)


def sdk_observation(sdk, env, log):
    env=sdk_git_env(env)
    def git(*args): return run(sdk_git_args(*args), sdk, env, log)
    if git('rev-parse','HEAD') != SDK_COMMIT:
        raise ValueError('SDK checkout does not match pinned release commit')
    if git('status','--porcelain','--untracked-files=all','--ignore-submodules=none'):
        raise ValueError('SDK checkout has tracked or untracked changes')
    subs = git('submodule','status','--recursive')
    if not subs.strip() or any(not re.fullmatch(r' [a-f0-9]{40} .+', line) for line in subs.splitlines()):
        raise ValueError('SDK submodules missing or changed')
    entries,tracked_bytes=verify_sdk_tree(sdk,SDK_COMMIT,env,log)
    if git('status','--porcelain','--untracked-files=all','--ignore-submodules=none') or git('submodule','status','--recursive')!=subs:
        raise ValueError('SDK checkout changed during tracked-byte verification')
    tools = sdk/'tools/tools.json'
    if not tools.is_file() or tools.resolve()!=tools:
        raise ValueError('Missing or unsafe SDK tools manifest')
    if log is not None:
        with log.open('a') as f: f.write(f'SDK TRACKED TREE CHECKED: {entries} entries, {tracked_bytes} bytes\n')
    return {'sdk_submodules':subs, 'sdk_tools_sha256':digest(tools)}


def selected_paths(cache, *, names=None):
    """CMake records compiler paths in generated language metadata, not always cache."""
    def text(path):
        if path.resolve(strict=True)!=path or not path.is_file() or path.stat().st_size>4*1024*1024:
            raise ValueError('Unsafe or oversized CMake metadata')
        return path.read_text().splitlines()
    lines=text(cache)
    def values(key):
        return [m[1] for line in lines if (m:=re.fullmatch(re.escape(key)+r':[^=]+=(.*)',line))]
    paths={}
    versions=[values('CMAKE_CACHE_'+part+'_VERSION') for part in ('MAJOR','MINOR','PATCH')]
    metadata=None
    if all(len(v)==1 and re.fullmatch(r'[0-9]+',v[0]) for v in versions):
        metadata=cache.parent/'CMakeFiles'/'.'.join(v[0] for v in versions)
    elif any(versions):
        raise ValueError('Invalid CMake cache version')
    if names is not None and not set(names)<=set(CACHE_TOOLS):
        raise ValueError("Unknown CMake tool selection")
    for name,key in CACHE_TOOLS.items():
        if names is not None and name not in names: continue
        observed=values(key)
        if len(observed)>1: raise ValueError('Ambiguous selected CMake tool: '+key)
        if name in ('cc','cxx') and metadata is not None:
            language='C' if name=='cc' else 'CXX'
            path=metadata/f'CMake{language}Compiler.cmake'
            if os.path.lexists(path):
                matches=[m[1] for line in text(path) if (m:=re.fullmatch(r'set\('+key+r' "([^";\\$]+)"\)',line))]
                if len(matches)!=1 or (observed and observed!=matches):
                    raise ValueError('Conflicting or ambiguous CMake compiler metadata: '+key)
                observed=matches
        if len(observed)!=1 or not Path(observed[0]).is_absolute():
            raise ValueError('Missing or ambiguous selected CMake tool: '+key)
        paths[name]=Path(observed[0])
    return paths


def selected_tools(cache, idf, env, log, *, expected=None):
    paths=selected_paths(cache)
    paths.update(python=Path(sys.executable),idf=idf)
    return observe_tools(paths,env,log,expected=expected)


EXPORTED_TOOLS = {'cc':'xtensa-esp32s3-elf-gcc', 'cxx':'xtensa-esp32s3-elf-g++',
                  'cmake':'cmake', 'ninja':'ninja'}


def cmake_executable(launcher,env,log):
    # Pip/cPanel launchers may dispatch to an entirely different native binary.
    # Ask the selected CMake itself, with a fixed private script, before configure.
    with tempfile.TemporaryDirectory(prefix='cmake-identity-',dir=log.parent if log else None) as directory:
        script=Path(directory)/'identity.cmake'
        script.write_text('message(STATUS "MESHABLE_CMAKE_COMMAND=${CMAKE_COMMAND}")\n')
        output=run([launcher,'-P',script],env=env,log=log)
    values=[m[1] for line in output.splitlines() if (m:=re.fullmatch(r'-- MESHABLE_CMAKE_COMMAND=(.+)',line))]
    if len(values)!=1 or not Path(values[0]).is_absolute():
        raise ValueError('Cannot identify actual CMake executable')
    actual=Path(values[0]).resolve(strict=True)
    if not actual.is_file() or not os.access(actual,os.X_OK):
        raise ValueError('Invalid actual CMake executable')
    return actual


def observe_tools(paths, env, log, *, expected=None):
    """Observe the same six executable identities before and after each stage."""
    if set(paths)!=TOOL_NAMES:
        raise ValueError('Incomplete executable selection')
    tools={}
    for name,raw in paths.items():
        raw=Path(raw)
        if not raw.is_absolute(): raise ValueError('Nonabsolute selected tool: '+name)
        p=raw.resolve(strict=True)
        if not p.is_file(): raise ValueError('Missing selected tool: '+name)
        before=digest(p)
        if expected is not None and before!=expected[name]['sha256']:
            raise ValueError('Exported and selected tool identities differ or drifted: '+name)
        cmd=[sys.executable,p,'--version'] if name=='idf' else [p,'--version']
        version=run(cmd, env=env, log=log)
        if name in ('cc','cxx') and run([p,'-dumpmachine'],env=env,log=log) not in ('xtensa-esp-elf','xtensa-esp32s3-elf'):
            raise ValueError('Not an Xtensa selected compiler: '+name)
        if not version or len(version)>16384 or raw.resolve(strict=True)!=p or before!=digest(p):
            raise ValueError('Selected tool changed or has invalid version: '+name)
        tools[name]={'sha256':before,'version':version}
    if tools['idf']['version']!='ESP-IDF v'+SDK_VERSION:
        raise ValueError('Unexpected SDK version')
    if expected is not None:
        require_tool_match(expected,tools)
    return tools


def exported_tools(idf, env, log, *, expected=None):
    """Resolve the reviewed SDK export's fixed tool names, not a user command."""
    paths={'python':Path(sys.executable),'idf':idf}
    for name, executable in EXPORTED_TOOLS.items():
        found=shutil.which(executable,path=env.get('PATH',os.defpath))
        if not found or not Path(found).is_absolute():
            raise ValueError('Missing or relative exported tool: '+executable)
        paths[name]=cmake_executable(Path(found),env,log) if name=='cmake' else Path(found)
    return observe_tools(paths,env,log,expected=expected)


def require_tool_match(expected, observed):
    if expected!=observed:
        raise ValueError('Exported and selected tool identities differ or drifted')


def validate_tool_evidence(tools):
    if not isinstance(tools,dict) or set(tools)!=TOOL_NAMES:
        raise ValueError('Missing selected tool inventory')
    for name,value in tools.items():
        if (not isinstance(value,dict) or set(value)!={'sha256','version'} or
                not isinstance(value['sha256'],str) or not re.fullmatch(r'[a-f0-9]{64}',value['sha256']) or
                not isinstance(value['version'],str) or not 0<len(value['version'])<=16384):
            raise ValueError('Invalid selected tool evidence: '+name)
    if tools['idf']['version']!='ESP-IDF v'+SDK_VERSION:
        raise ValueError('Selected IDF version mismatch')
    return tools


def read_preflight_tools(path, expected_sha256=None):
    from native_flash_plan import regular, unique
    path=Path(path).absolute()
    data=regular(path.parent,path.name,256*1024).read_bytes()
    actual=hashlib.sha256(data).hexdigest()
    if len(data)>256*1024 or (expected_sha256 is not None and actual!=expected_sha256):
        raise ValueError('Workshop preflight identity changed')
    return validate_tool_evidence(json.loads(data,object_pairs_hook=unique)),actual


def private_evidence(out, *, hosted=False):
    if hosted:
        from hosted_native_paths import hosted_work
        out = hosted_work(ROOT, out, leaf=Path(out).name)
        if any(out.iterdir()):
            raise ValueError('Use empty hosted evidence')
        return out
    out = Path(out).resolve()
    if not out.is_dir() or out.is_relative_to(ROOT) or any(out.iterdir()):
        raise ValueError('Use a new, empty private evidence directory outside the source tree')
    if os.name=='posix' and out.stat().st_mode & 0o077:
        raise ValueError('Restrict evidence directory to mode 700')
    return out


def sdk_preflight(log):
    sdk_path=os.environ.get('IDF_PATH')
    if not sdk_path or not shutil.which('idf.py'):
        raise ValueError('ESP-IDF is not installed/exported (IDF_PATH and idf.py required)')
    sdk=Path(sdk_path).resolve(); idf=(sdk/'tools/idf.py').resolve()
    if not idf.is_file() or Path(shutil.which('idf.py')).resolve()!=idf:
        raise ValueError('Exported idf.py does not match selected SDK')
    env=dict(os.environ, **POLICY, IDF_PATH=str(sdk))
    observation=sdk_observation(sdk,env,log)
    if run([sys.executable,idf,'--version'],env=env,log=log)!='ESP-IDF v'+SDK_VERSION:
        raise ValueError('Unexpected SDK version')
    return sdk,idf,env,observation


def preflight_only(out, *, hosted=False):
    """Inspect exported local tools; never emit a build receipt."""
    out=private_evidence(out, hosted=hosted) if hosted else private_evidence(out)
    log=out/'preflight.log'
    try:
        sdk,idf,env,observation=sdk_preflight(log)
        tools=exported_tools(idf,env,log)
        if observation!=sdk_observation(sdk,env,log):
            raise ValueError('SDK observation changed during preflight')
        require_tool_match(tools,exported_tools(idf,env,log,expected=tools))
        with (out/'preflight-tools.json').open('x') as f:
            json.dump(tools,f,indent=2,sort_keys=True);f.write('\n')
        with log.open('a') as f:f.write('PREFLIGHT OBSERVED; no compile or physical approval\n')
    except Exception as exc:
        with log.open('a') as f:f.write('\nBLOCKED OR FAILED: '+str(exc)+'\n')
        raise
    print('Exported SDK preflight observed; still requires genuine builds and receipts.')


def build_probe(out, *, expected_tools=None, hosted=False):
    out=private_evidence(out, hosted=hosted) if hosted else private_evidence(out)
    log=out/'build.log'
    try:
        sdk,idf,env,observation=sdk_preflight(log)
        before=inventory(); config=out/'sdkconfig'; build=out/'build'
        defaults=PROJECT/("sdkconfig.deck" if out.parent.name.startswith("build-deck-v") else "sdkconfig.defaults")
        command=[sys.executable,idf,'-C',PROJECT,'-B',build,'-D','IDF_TARGET=esp32s3',
                 '-D',f'SDKCONFIG={config}','-D',f'SDKCONFIG_DEFAULTS={defaults}']
        # IDF reconfigure may run compiler identification probes; check the
        # exported tools before even configuring, then verify actual CMake
        # selections before the main build. Do not trust a stale cache.
        tools=exported_tools(idf,env,log,expected=expected_tools)
        if expected_tools is not None:
            require_tool_match(expected_tools,tools)
        def revalidate(*, configured):
            if before!=inventory() or observation!=sdk_observation(sdk,env,log):
                raise ValueError('Source or SDK observation changed during build')
            require_tool_match(tools,exported_tools(idf,env,log,expected=tools))
            if configured:
                require_tool_match(tools,selected_tools(build/'CMakeCache.txt',idf,env,log,expected=tools))
        revalidate(configured=False)
        run(command+['reconfigure'],env=env,log=log)
        revalidate(configured=True)
        if hosted:
            # Use the already verified CMake selection, with explicit serial build.
            cmake = selected_paths(build/'CMakeCache.txt')['cmake'].resolve(strict=True)
            if digest(cmake) != tools['cmake']['sha256']:
                raise ValueError('Hosted CMake identity changed')
            run([cmake, '--build', build, '--parallel', '1'], env=env, log=log)
        else:
            run(command+['build'],env=env,log=log)
        revalidate(configured=True)
        for action in ('size','size-components','size-files'):
            if hosted:
                if digest(cmake)!=tools['cmake']['sha256']:
                    raise ValueError('Hosted CMake identity changed')
                run([cmake,'--build',build,'--parallel','1','--target',action],env=env,log=log)
            else:
                run(command+[action],env=env,log=log)
            revalidate(configured=True)
        receipt={'schema':3,'classification':'compile-only; no physical approval',
                 'sdk_version':SDK_VERSION,'sdk_commit':SDK_COMMIT,**observation,
                 'target':'esp32s3','policy':POLICY,'tools':tools,'sources':before,
                 'artifacts':check_outputs(build,config),'stack_usage':check_stack_reports(build),
                 'build_log_sha256':digest(log)}
        with (out/'native-receipt.json').open('x') as f:
            json.dump(receipt,f,indent=2,sort_keys=True);f.write('\n')
    except Exception as exc:
        # Preserve preflight, command failure, timeout and post-build validation diagnostics.
        with log.open('a') as f: f.write('\nBLOCKED OR FAILED: '+str(exc)+'\n')
        raise
    print('Native compile-only evidence created; no hardware validation or release approval.')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--evidence-dir',required=True,type=Path)
    parser.add_argument('--preflight-only',action='store_true',help='Inspect local exported tools; no build or receipt')
    parser.add_argument('--expected-tools',type=Path,help='Private workshop preflight record')
    parser.add_argument('--expected-tools-sha256',help='Exact workshop preflight record digest')
    parser.add_argument('--hosted',action='store_true',help='Fixed root-local hosted evidence slot only')
    args=parser.parse_args()
    if (args.expected_tools is None)!=(args.expected_tools_sha256 is None) or (args.preflight_only and args.expected_tools is not None):
        parser.error('Use both expected tool record and digest, for a build only')
    try:
        if args.preflight_only: preflight_only(args.evidence_dir, hosted=True) if args.hosted else preflight_only(args.evidence_dir)
        else:
            expected=read_preflight_tools(args.expected_tools,args.expected_tools_sha256)[0] if args.expected_tools else None
            build_probe(args.evidence_dir,expected_tools=expected,hosted=True) if args.hosted else build_probe(args.evidence_dir,expected_tools=expected)
        return 0
    except (OSError,ValueError,TypeError,KeyError,AttributeError,subprocess.SubprocessError) as exc:
        print('Native compile failed or blocked:',exc,file=sys.stderr);return 1

if __name__=='__main__':sys.exit(main())
