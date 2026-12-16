"""Fixed owner panel operations; no HTTP execution or automatic restart."""
import sys
import json
import hashlib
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
    if len(sys.argv)!=1:
        print('Unexpected arguments')
        return 2
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    import runpy
    script=Path(__file__).resolve().with_name('verify_deployment.py')
    sys.argv=[str(script),'--url','https://meshable.org']
    runpy.run_path(str(script),run_name='__main__')
    return 0


if __name__=='__main__':
    raise SystemExit(main())
