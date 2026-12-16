"""Fixed owner-invoked foreground build entry; fixed build, recover-build or build-v190 argument; no HTTP launcher."""
import sys
from pathlib import Path


def main():
    if sys.argv[1:] not in ([],['recover-build'],['build-v190'],['build-v191'],['build-v192'],['build-v193']):
        print('{"state":"unexpected_arguments"}')
        return 2
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from run_hosted_native import main as run
    return run(sys.argv[1:] or ['build'])


if __name__=='__main__':
    raise SystemExit(main())
