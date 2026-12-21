"""Explicit foreground setup/build operations, fixed single-use private slots.

Fixed foreground executor; the website may invoke the current missing build. An abandoned slot
is never automatically resumed or erased; status is evidence, not process exit.
"""
from contextlib import contextmanager
import fcntl
import json
import os
from pathlib import Path
import subprocess
import secrets
import sys

from build_native_idf import ROOT, SDK_COMMIT, SDK_VERSION, sdk_observation, sdk_git_env
from hosted_native_paths import hosted_base, checked_directory
from hosted_native_process import capture
from hosted_worker_preflight import source_identity
from native_build_host import UPSTREAM, stage, workshop
from app.application.hosted_native_status import read_record, build_recovery_source, REVISION, clean_host, fresh_setup_receipt


# Narrow migration for the verified incoming v183 snapshot, not blanket permission
# to adopt arbitrary failed state or receipts from unrelated builds.
from app.application.hosted_native_status import RECOVERY_IDENTITY


def base_python_path():
    base=Path(sys._base_executable).resolve(strict=True)
    if not base.is_file() or not os.access(base,os.X_OK):
        raise ValueError('Base Python executable unavailable')
    return base


def verify_install_python(env):
    # Pinned upstream detect_python.sh tries python3 first. Verify the actual
    # selected interpreter before any SDK installer/export script is executed.
    probe='import json,sys; print(json.dumps([sys.prefix == sys.base_prefix, sys.executable, list(sys.version_info[:2])]))'
    observed=capture(['python3','-I','-c',probe],env=env,timeout=15)
    observed.check_returncode()
    plain,executable,version=json.loads(observed.stdout)
    if plain is not True or Path(executable).resolve()!=base_python_path() or version[0]!=3 or version[1]<9:
        raise ValueError('SDK requires the non-virtual base Python')


def recovery_source(setup, base):
    from app.application.hosted_native_status import recovery_source as checked
    return checked(setup,base,RECOVERY_IDENTITY)


@contextmanager
def exclusive(base):
    fd = os.open(base, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if os.path.lexists(base.parent/'update-transaction'):
            raise ValueError('Pending source update transaction')
        yield
    finally:
        os.close(fd)


def environment(setup, *, create=False):
    paths = {k: setup/v for k,v in {'HOME':'home','TMPDIR':'tmp','XDG_CACHE_HOME':'cache',
              'XDG_CONFIG_HOME':'config','XDG_DATA_HOME':'data','XDG_STATE_HOME':'state','IDF_TOOLS_PATH':'sdk-tools',
              'PIP_CACHE_DIR':'pip-cache'}.items()}
    for path in paths.values():
        if create: path.mkdir(mode=0o700)
        checked_directory(path)
    # No inherited arbitrary Git, Python, shell startup or IDF path selectors.
    env = {k:str(v) for k,v in paths.items()}
    env.update(PATH=os.pathsep.join(dict.fromkeys((str(base_python_path().parent),str(Path(sys.executable).parent),'/usr/local/bin','/usr/bin','/bin'))),
               LANG='C.UTF-8', PYTHONDONTWRITEBYTECODE='1', PYTHONNOUSERSITE='1',
               PIP_CONFIG_FILE=os.devnull, CMAKE_BUILD_PARALLEL_LEVEL='1',
               MESHABLE_HOSTED_NATIVE='1', TMP=str(paths['TMPDIR']), TEMP=str(paths['TMPDIR']))
    return sdk_git_env(env)


def write_record(path, data):
    # Atomic, append-only publication; readers never see a partial JSON file.
    tmp=path.parent/('.record-'+secrets.token_hex(16))
    try:
        with tmp.open('x', encoding='ascii') as f:
            json.dump(data,f,sort_keys=True); f.write('\n'); f.flush(); os.fsync(f.fileno())
        os.link(tmp,path)
    finally:
        tmp.unlink(missing_ok=True)
    fd=os.open(path.parent,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try: os.fsync(fd)
    finally: os.close(fd)


def nested_protection(slot):
    from app.interfaces import diagnostics
    fd=os.open(slot,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    name='meshable-probe-'+secrets.token_hex(16)+'.txt'
    marker=b'Harmless hosted native protection fixture'
    try:
        diagnostics.fixture(fd,name,marker)
        relative='/'+(slot/name).relative_to(ROOT).as_posix()
        for prefix in ('','/backend'):
            for method in ('GET','HEAD'):
                code,body=diagnostics.probe_http(prefix+relative,method=method)
                if code!=403 or marker in body or len(body)>4096 or (method=='HEAD' and body):
                    return False
        return True
    finally:
        try: os.unlink(name,dir_fd=fd)
        finally: os.close(fd)


def run(operation, *, authorized=False, protection=None):
    versioned=operation.startswith('build-') and REVISION.fullmatch(operation[6:]) is not None
    if not authorized or (not versioned and operation not in ('setup','recover-setup','build','recover-build')):
        raise ValueError('Explicit fixed owner operation required')
    if sys.platform != 'linux' or os.geteuid() == 0:
        raise ValueError('Unprivileged Linux account required')
    if protection is None:
        from app.interfaces.admin import configured_dir, candidate_protection
        # A first setup on a host set up from scratch creates the root-local
        # private folder (0700) itself; its HTTP denial is still proven first.
        protection=lambda: candidate_protection(configured_dir(create=operation=='setup'))
    identity=source_identity()
    if not protection():
        raise ValueError('Private HTTP protection not verified')
    old_umask=os.umask(0o077)
    try:
        base=hosted_base(ROOT,create=True)
        with exclusive(base):
            slot=base/({'recover-setup':'setup-recovery','recover-build':'build-recovery'}.get(operation,operation))
            setup=base/'setup'; sdk=setup/'esp-idf'
            records=base/'setup-recovery' if os.path.lexists(base/'setup-recovery') else setup
            if operation=='recover-setup':
                prior=recovery_source(setup,base)
                if not nested_protection(setup):
                    raise ValueError('Existing private setup protection not verified')
            def exact_version():
                from app.deployment import read_expected
                expected=read_expected(ROOT/'backend')
                if not expected or expected.get('project_version')!='0.1.'+operation[-3:] or expected.get('build_id')!=identity[0]:
                    raise ValueError('Explicit new build is restricted to '+operation.removeprefix('build-'))
            if (versioned or operation in ('build','recover-build')):
                checked_directory(setup)
                checked_directory(records)
                if versioned and clean_host(base):
                    # Host set up from scratch: its own completed SDK setup is
                    # the receipt; no original-host history is required.
                    receipt=fresh_setup_receipt(base)
                    exact_version()
                    if not nested_protection(setup):
                        raise ValueError('Existing setup protection not verified')
                elif (versioned or operation=='recover-build'):
                    receipt=build_recovery_source(base)
                    if versioned:
                        from app.application.hosted_native_status import owner_v188_result, checked_candidate_result
                        exact_version()
                        prior=checked_directory(base/'inspection-recovery')
                        old_work=checked_directory(base/'build-recovery')
                        if os.path.lexists(prior/'failure.json'):
                            raise ValueError('Conflicting historical completion')
                        old_result=read_record(prior/'result.json')
                        owner_v188_result(old_result)
                        checked_candidate_result(old_work,prior,old_result)
                    if not nested_protection(setup) or not nested_protection(records):
                        raise ValueError('Existing setup protection not verified')
                else:
                    receipt=read_record(records/'result.json')
                    if receipt.get('state')!='setup-complete' or receipt.get('identity')!=list(identity) or receipt.get('sdk_commit')!=SDK_COMMIT:
                        raise ValueError('Setup receipt does not match current source')
                env=environment(setup)
                if sdk.resolve(strict=True)!=sdk:
                    raise ValueError('Unsafe SDK path')
            slot.mkdir(mode=0o700)  # no replay, even after failure
            checked_directory(slot)
            current='started'
            def progress(name):
                nonlocal current
                current=name
                if source_identity()!=identity:
                    raise ValueError('Source changed during hosted operation')
                # Separate append-only markers for the fixed stage sequence.
                write_record(slot/('stage-'+name+'.json'),{'stage':name,'identity':list(identity)})
            try:
                if not nested_protection(slot):
                    raise ValueError('Nested private HTTP protection not verified')
                if operation in ('setup','recover-setup'):
                    progress('started')
                    env=environment(setup,create=operation=='setup')
                    verify_install_python(env)
                    if operation=='setup':
                        progress('sdk-acquisition')
                        stage(slot,current,['git','clone','--branch','v'+SDK_VERSION,'--recursive',UPSTREAM,str(sdk)],env)
                    else:
                        write_record(slot/'prior-failure.json',{'identity':list(identity),'prior_identity':prior['identity'],'stage':prior['stage'],'exit_code':prior['exit_code']})
                    progress('sdk-pin')
                    checked_directory(sdk)
                    observation=sdk_observation(sdk,env,slot/'sdk-pin.log')
                    progress('sdk-install')
                    stage(slot,current,['bash',str(sdk/'install.sh'),'esp32s3'],env)
                    if sdk_observation(sdk,env,slot/'sdk-pin.log')!=observation:
                        raise ValueError('SDK changed during setup')
                    result={'state':'setup-complete','identity':list(identity),'sdk_commit':SDK_COMMIT,'observation':observation}
                    if operation=='recover-setup': result['recovered_from']=prior['identity']
                else:
                    checked_directory(sdk)
                    verify_install_python(env)
                    prefix=operation[6:]+'-stage-' if versioned else ('retry-stage-' if operation=='recover-build' else 'build-stage-')
                    write_record(records/(prefix+'started.json'),{'stage':'started','identity':list(identity)})
                    observation=sdk_observation(sdk,env,records/(prefix+'sdk-check.log'))
                    if observation!=receipt.get('observation'):
                        raise ValueError('SDK differs from setup observation')
                    # The workshop requires an empty fixed build slot. Its
                    # progress evidence is kept in the separate setup directory.
                    def build_progress(name):
                        nonlocal current
                        current=name
                        if source_identity()!=identity:
                            raise ValueError('Source changed during hosted build')
                        write_record(records/(prefix+name+'.json'),{'stage':name,'identity':list(identity)})
                    result=workshop(slot,sdk=sdk,acknowledged=True,candidate=True,
                                    hosted=True,hosted_env=env,on_stage=build_progress)
                    if result.get('source_inventory_sha256')!=identity[1]:
                        raise ValueError('Workshop source inventory mismatch')
                    result=dict(result,state='candidate-review-pending',identity=list(identity))
                if source_identity()!=identity:
                    raise ValueError('Source changed before result')
                if versioned and int(operation[-3:]) >= 195:
                    from app.application.experimental_release import describe
                    result['experimental_release'] = describe(slot, result)
                write_record(slot/'result.json',result)
                return {'state':result['state'],'build_authorized':False,'flashing_enabled':bool(result.get('experimental_release'))}
            except (Exception, KeyboardInterrupt) as exc:
                failure={'state':'interrupted' if isinstance(exc,KeyboardInterrupt) else 'failed',
                         'stage':current,'identity':list(identity),
                         'exit_code':exc.returncode if isinstance(exc,subprocess.CalledProcessError) else None}
                failure['error_kind']=type(exc).__name__
                write_record(slot/'failure.json',failure)
                exc.hosted_failure=failure
                raise
    finally:
        os.umask(old_umask)
