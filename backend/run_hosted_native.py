"""Fixed foreground entry: one setup or build operation; no web-server thread."""
import json
import hashlib
from pathlib import Path
import signal
import re
import sys


def main(argv=None):
    argv=sys.argv[1:] if argv is None else argv
    if len(argv)!=1 or (argv[0] not in ('setup','recover-setup','build','recover-build','build-current') and not re.fullmatch(r'build-(?:deck-)?v(?:19[0-9]|[2-9][0-9]{2})',argv[0])):
        print(json.dumps({'state':'explicit_fixed_operation_required'})); return 2
    sys.dont_write_bytecode=True
    root=Path(__file__).resolve().parents[1]
    sys.path.insert(0,str(root/'tools'))
    sys.path.insert(0,str(root/'backend'))
    def interrupt(_signum,_frame): raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,interrupt)
    try:
        bootstrap=root/'backend/source_bootstrap.py'
        if bootstrap.is_symlink(): raise ValueError('Unsafe bootstrap')
        raw=bootstrap.read_bytes(); scope={'__name__':'_meshable_source_bootstrap'}
        exec(compile(raw,str(bootstrap),'exec',dont_inherit=True),scope)
        generation=scope['install'](root/'backend',hashlib.sha256(raw).hexdigest())
        from app.deployment import read_expected
        expected=read_expected(root/'backend')
        if not expected or any(expected['files'].get(k)!=v for k,v in generation.source_digests.items()):
            raise ValueError('Loaded source differs from manifest')
        from hosted_native_build import run
        operation=argv[0]
        if operation=='build-current':
            from app.application.hosted_native_status import deployed_revision
            revision=deployed_revision(expected,expected['build_id'])
            if not revision: raise ValueError('Unsupported deployed version')
            operation='build-'+revision
        result=run(operation,authorized=True)
    except FileExistsError:
        result={'state':'slot_occupied'}
    except BlockingIOError:
        result={'state':'operation_busy'}
    except (Exception, KeyboardInterrupt) as exc:
        failure=getattr(exc,'hosted_failure',None)
        result=({'state':failure['state'],'stage':failure['stage'],'exit_code':failure['exit_code'],'error_kind':failure['error_kind']}
                if failure else {'state':'interrupted' if isinstance(exc,KeyboardInterrupt) else 'blocked_or_failed','error_kind':type(exc).__name__})
    print(json.dumps(result,sort_keys=True))
    return 0 if result['state'] in ('setup-complete','candidate-review-pending') else 1


if __name__=='__main__':
    raise SystemExit(main())
