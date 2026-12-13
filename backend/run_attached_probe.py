"""Owner panel foreground probe only. Run without arguments after deployment acceptance."""
import hashlib
import importlib.util
import json
from pathlib import Path
import signal
import sys


def main():
    if len(sys.argv)!=1:
        print(json.dumps({'state':'unexpected_arguments','build_authorized':False})); return 2
    sys.dont_write_bytecode=True
    def interrupt(_signum,_frame): raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,interrupt)
    try:
        backend=Path(__file__).resolve().parent; root=backend.parent
        bootstrap=backend/'source_bootstrap.py'
        if bootstrap.is_symlink(): raise ValueError('Unsafe bootstrap')
        raw=bootstrap.read_bytes(); scope={'__name__':'_meshable_source_bootstrap'}
        exec(compile(raw,str(bootstrap),'exec',dont_inherit=True),scope)
        generation=scope['install'](backend,hashlib.sha256(raw).hexdigest())
        from app.deployment import read_expected
        # Tools participating in the native inventory are source-loaded too.
        for name in ('compile_probe','build_native_idf','hosted_worker_preflight'):
            path=root/'tools'/(name+'.py')
            if path.resolve()!=path or name in sys.modules: raise ValueError('Unsafe tool source')
            spec=importlib.util.spec_from_file_location(name,path)
            module=importlib.util.module_from_spec(spec); sys.modules[name]=module
            exec(compile(path.read_bytes(),str(path),'exec',dont_inherit=True),module.__dict__)
        from hosted_worker_preflight import source_identity
        from app.application.attached_probe import run
        def identity():
            expected=read_expected(backend)
            if not expected or any(expected['files'].get(k)!=v for k,v in generation.source_digests.items()):
                raise ValueError('Loaded source differs from manifest')
            return source_identity()
        result=run(root,identity)
    except FileExistsError:
        result={'state':'probe_slot_occupied','build_authorized':False}
    except (Exception,KeyboardInterrupt):
        result={'state':'blocked_or_interrupted','build_authorized':False}
    print(json.dumps(result,sort_keys=True))
    return 0 if result['state']=='observed' else 1


if __name__=='__main__':
    raise SystemExit(main())
