"""Owner deployment operation: verify the served site, then build a missing current version. No HTTP execution."""
import sys
import json
import hashlib
import os
import subprocess
from pathlib import Path


def update_transaction():
    import os, stat
    sys.dont_write_bytecode=True
    result={'state':'update-transaction-blocked','reason':'invalid_arguments'}
    try:
        op=sys.argv[1]; version=sys.argv[2]; checksum=sys.argv[3]
        confirmation={'update-apply':'maintenance-confirmed','update-rollback':'maintenance-confirmed',
                      'update-abandon':'maintenance-confirmed','update-close':'served-review-confirmed'}
        if op=='update-status':
            if len(sys.argv)!=4: raise ValueError('Unexpected arguments')
        elif op not in confirmation or sys.argv[4:]!=[confirmation[op]]: raise ValueError('Explicit confirmation required')
        script=Path(__file__).absolute(); root=script.parents[1]
        if script.resolve(strict=True)!=script or script.relative_to(root).as_posix()!='backend/run_verify_site.py' or sys.platform!='linux' or os.geteuid()==0:
            raise ValueError('Canonical unprivileged owner entry required')
        # Recovery must remain executable during mixed source identity and must
        # not import application code or stale bytecode from the interrupted tree.
        module=root/'tools/hosted_update_transaction.py'
        for p in (script,module):
            st=p.lstat()
            if p.resolve(strict=True)!=p or not stat.S_ISREG(st.st_mode) or st.st_uid!=os.geteuid() or st.st_mode&0o022 or st.st_nlink!=1:
                raise ValueError('Unsafe recovery source')
        scope={'__name__':'_meshable_update_transaction'}
        exec(compile(module.read_bytes(),str(module),'exec',dont_inherit=True),scope)
        try:
            if op=='update-apply':
                sys.path[:0]=[str(root/'tools'),str(root/'backend')]
                bootstrap=root/'backend/source_bootstrap.py'
                if bootstrap.is_symlink(): raise ValueError('Unsafe bootstrap')
                raw=bootstrap.read_bytes(); loader={'__name__':'_meshable_source_bootstrap'}
                exec(compile(raw,str(bootstrap),'exec',dont_inherit=True),loader)
                loader['install'](root/'backend',hashlib.sha256(raw).hexdigest())
                from hosted_native_build import nested_protection
                result=scope['apply'](root,version,checksum,maintenance=True,protection=nested_protection)
            elif op=='update-status': result=scope['status'](root,version,checksum)
            elif op=='update-rollback': result=scope['rollback'](root,version,checksum,maintenance=True)
            elif op=='update-abandon': result=scope['abandon'](root,version,checksum,maintenance=True)
            else: result=scope['close'](root,version,checksum,served_review=True)
        except scope['TransactionBlocked'] as exc:
            result={'state':'update-transaction-blocked','reason':str(exc)}
    except BlockingIOError:
        result={'state':'operation_busy'}
    except (Exception,KeyboardInterrupt) as exc:
        result={'state':'update-transaction-blocked','error_kind':type(exc).__name__}
    result.update(build_authorized=False,flashing_enabled=False)
    print(json.dumps(result,sort_keys=True))
    return int(result['state'] in ('update-transaction-blocked','operation_busy'))


def _verify_live(root, *, quiet=False):
    return subprocess.run([sys.executable,'-B',str(root/'backend'/'verify_deployment.py'),
                           '--url','https://meshable.org'],
                          stdout=subprocess.DEVNULL if quiet else None,
                          stderr=subprocess.DEVNULL if quiet else None).returncode


def _build_revision(root, revision, *, quiet=False):
    # Fresh interpreter is necessary: the native entry installs its own
    # immutable application import snapshot. Never detach this child.
    return subprocess.run([sys.executable,'-B',str(root/'backend'/'run_hosted_native.py'),
                           'build-'+revision],
                          stdout=subprocess.DEVNULL if quiet else None,
                          stderr=subprocess.DEVNULL if quiet else None).returncode


def ensure_current_build(root, *, scheduled=False):
    """Only build an unbuilt, exact deployed revision with the preserved SDK."""
    from app.deployment import read_expected
    from app.application.hosted_native_status import console_report, deployed_revision
    expected=read_expected(root/'backend')
    revision=deployed_revision(expected,expected.get('build_id') if expected else None)
    if not revision:
        if not scheduled: print(json.dumps({'state':'deployment_identity_unavailable'}))
        return 1
    if scheduled:
        base=root/'meshable-private'/'hosted-native'
        # Cheap no-op for a completed, active or failed slot. The exclusive
        # executor lock is authoritative if a slot appears after this check.
        if os.path.lexists(base/('build-'+revision)) or os.path.lexists(base.parent/'update-transaction'):
            return 0
    report=console_report(root,expected['build_id'])
    if report.get('experimental_available'):
        if not scheduled: print(json.dumps({'state':'already_available','version':expected['project_version']}))
        return 0
    current=report.get('current_build',{}).get('state')
    if (current=='not_started' and report.get('operation_lock')=='free_at_observation'
            and report.get('source_update',{}).get('state')=='not_observed'
            and report.get('next_entry')=='run_firmware_build.py'):
        if scheduled and _verify_live(root,quiet=True)!=0:
            print('Meshable scheduled build deferred: live deployment identity not verified.')
            return 1
        if read_expected(root/'backend')!=expected:
            print('Meshable build deferred: deployment changed during verification.')
            return 1
        if not scheduled: print(json.dumps({'state':'building_missing_version','version':expected['project_version']}),flush=True)
        code=_build_revision(root,revision,quiet=scheduled)
        if scheduled and code: print('Meshable scheduled build did not complete; see the owner build console.')
        return code
    if not scheduled: print(json.dumps({'state':'no_new_build_started','current_build':current,
                                         'next_action':report.get('next_action')}))
    return 0


def main():
    if len(sys.argv)>1 and sys.argv[1] in ('update-apply','update-status','update-rollback','update-abandon','update-close'):
        return update_transaction()
    if len(sys.argv)==4 and sys.argv[1]=='update-preflight':
        sys.dont_write_bytecode=True
        root=Path(__file__).resolve().parents[1]
        sys.path.insert(0,str(root/'tools'))
        sys.path.insert(0,str(root/'backend'))
        try:
            bootstrap=root/'backend/source_bootstrap.py'
            if bootstrap.is_symlink(): raise ValueError('Unsafe bootstrap')
            raw=bootstrap.read_bytes(); scope={'__name__':'_meshable_source_bootstrap'}
            exec(compile(raw,str(bootstrap),'exec',dont_inherit=True),scope)
            scope['install'](root/'backend',hashlib.sha256(raw).hexdigest())
            from hosted_update_preflight import preflight, Blocked
            try:
                result=preflight(root,sys.argv[2],sys.argv[3])
            except Blocked as exc:
                result={'state':'update-preflight-blocked','reason':str(exc)}
        except BlockingIOError:
            result={'state':'operation_busy'}
        except (Exception, KeyboardInterrupt) as exc:
            result={'state':'update-preflight-blocked','error_kind':type(exc).__name__}
        print(json.dumps(result,sort_keys=True))
        return 0 if result['state']=='update-preflight-complete' else 1
    if sys.argv[1:] not in ([],['--verify-only'],['--auto-build']):
        print('Unexpected arguments')
        return 2
    sys.dont_write_bytecode=True
    root=Path(__file__).resolve().parents[1]
    scheduled=sys.argv[1:]==['--auto-build']
    if sys.argv[1:]==['--verify-only']:
        return _verify_live(root)
    # For scheduled and interactive build reconciliation alike, load a
    # fresh canonical generation; live verification and compiling each run
    # as their own attached child, so no duplicate import bootstrap.
    try:
        sys.path.insert(0,str(root/'backend'))
        bootstrap=root/'backend/source_bootstrap.py'
        if bootstrap.is_symlink(): raise ValueError('Unsafe bootstrap')
        raw=bootstrap.read_bytes(); scope={'__name__':'_meshable_source_bootstrap'}
        exec(compile(raw,str(bootstrap),'exec',dont_inherit=True),scope)
        generation=scope['install'](root/'backend',hashlib.sha256(raw).hexdigest())
        from app.deployment import read_expected
        expected=read_expected(root/'backend')
        if not expected or any(expected.get('files',{}).get(k)!=v for k,v in generation.source_digests.items()):
            raise ValueError('Loaded source differs from manifest')
        if not scheduled:
            code=_verify_live(root)
            if code: return code
            if read_expected(root/'backend')!=expected:
                print('Meshable deployment changed during verification.')
                return 1
        return ensure_current_build(root,scheduled=scheduled)
    except (Exception,KeyboardInterrupt):
        print('Meshable build reconciliation unavailable; check the owner build console.')
        return 1



if __name__=='__main__':
    raise SystemExit(main())
