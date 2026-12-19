"""Fixed owner-invoked foreground build entry; current verified version by default or explicit version slot; no HTTP launcher."""
import sys
import re
from pathlib import Path


def main():
    if sys.argv[1:] not in ([],['recover-build']) and not (len(sys.argv)==2 and re.fullmatch(r'build-v(?:19[0-9]|[2-9][0-9]{2})',sys.argv[1])):
        print('{"state":"unexpected_arguments"}')
        return 2
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from run_hosted_native import main as run
    return run(sys.argv[1:] or ['build-current'])


if __name__=='__main__':
    raise SystemExit(main())
